#include "nalfind.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>

#include "avc1/nal.h"
#include "avc1/nal-slice.h"
#include "avc1/sps-info.h"
#include "file.h"
#include "mp4meta.h"

using namespace std;

namespace {

// Lectura de cabecera de NAL PURA y SILENCIOSA. No se reutiliza NalInfo a proposito por
// dos razones que importan aqui: (a) escribe en el log, y esto se llama byte a byte en
// la busqueda —serian millones de lineas—; y (b) obedece a g_ignore_forbidden_nal_bit,
// una global que se enciende segun la marca del fichero, y un detector que cambia de
// criterio segun quien lo llamo no sirve para medir nada.
struct RawNal {
	uint32_t len = 0;      // bytes del cuerpo, sin el prefijo
	uint32_t total = 0;    // prefijo + cuerpo
	int type = 0;
	int ref_idc = 0;
	bool ok = false;
};

inline bool plausibleNalType(int t) {
	// 0 = no especificado (basura), 13 = SPS-ext, 14/15/20 = extensiones SVC/MVC que
	// ninguna camara de consumo escribe, 16-18 y 21-31 reservados. Aceptar solo lo que
	// una camara emite de verdad es justo lo que hace que la cadena discrimine.
	return (t >= 1 && t <= 13) || t == 19;
}

inline bool isVcl(int t) {
	return t == NAL_SLICE || t == NAL_DPA || t == NAL_DPB || t == NAL_DPC ||
	       t == NAL_IDR_SLICE || t == NAL_AUXILIARY_SLICE;
}

// Un NAL que puede ABRIR una unidad de acceso. Medido en las dos familias reales: la
// primera muestra es [SPS][PPS][IDR] en banda.
inline bool canOpenAu(int t) {
	return t == NAL_SPS || t == NAL_PPS || t == NAL_SEI || t == NAL_AUD ||
	       t == NAL_IDR_SLICE || t == NAL_SLICE;
}

inline bool isPrefixNal(int t) {
	return t == NAL_SPS || t == NAL_PPS || t == NAL_SEI || t == NAL_AUD || t == NAL_SPS_EXT;
}

// SliceInfo::decode lee golombs y bits SIN comprobar limites: si se le da un NAL de dos
// bytes se sale del cuerpo y lee lo que haya detras. En getSizeAvc1 eso pasa inadvertido
// porque los NALs vienen de un fichero con indice; aqui vienen de datos hostiles. El
// propio untrunc avisa por debajo de 8 bytes ("very short NAL-unit"), asi que ese es el
// suelo: por debajo no se pregunta al slice y se usa la regla degradada.
const uint32_t MIN_SLICE_BYTES = 9;

RawNal readNal(const uchar* p, size_t avail, int length_size) {
	RawNal n;
	if (length_size < 1 || length_size > 4) return n;
	if (avail < (size_t)length_size + 1) return n;

	uint32_t len = 0;
	for (int i = 0; i < length_size; i++) len = (len << 8) | p[i];

	// Un NAL de 0 bytes no existe, y uno que no cabe tampoco. La comprobacion va por
	// RESTA: con longitudes cercanas al maximo de 32 bits, 'length_size + len > avail'
	// desborda y deja pasar justo el caso que se queria cortar (trampa 74).
	if (len == 0) return n;
	if (len > avail - (size_t)length_size) return n;

	const uchar h = p[length_size];
	if (h & 0x80) return n;              // forbidden_zero_bit: si esta puesto, no es un NAL
	const int type = h & 0x1F;
	if (!plausibleNalType(type)) return n;

	n.len = len;
	n.total = (uint32_t)length_size + len;
	n.type = type;
	n.ref_idc = h >> 5;
	n.ok = true;
	return n;
}

}  // namespace

int avcLengthSizeFromConfig(const uchar* avcc, size_t len) {
	if (!avcc || len < 5) return 0;
	if (avcc[0] != 1) return 0;             // configurationVersion
	if ((avcc[4] & 0xFC) != 0xFC) return 0; // los 6 bits altos son reservados y van a 1
	return (avcc[4] & 0x03) + 1;
}

AvcWalk avcWalk(const uchar* data, size_t len, off_t base,
                const SpsInfo* sps, int length_size, size_t max_units, int size_ratio,
                uint32_t* learned_io) {
	AvcWalk w;
	w.length_size = length_size;
	w.used_sps = (sps != nullptr && sps->is_ok);

	if (!data || len == 0) { w.stop = "sin datos"; return w; }
	if (length_size < 1 || length_size > 4) { w.stop = "prefijo de longitud invalido"; return w; }

	size_t rel = 0;
	int nal_index = 0;

	// Estado de la unidad de acceso en curso.
	bool open = false;             // hay una unidad empezada
	size_t au_start = 0;
	int au_nals = 0;
	bool au_key = false;
	bool seen_vcl = false;
	SliceInfo prev_slice;
	size_t pending_prefix = numeric_limits<size_t>::max();
	int pending_prefix_nals = 0;

	// Arma un NalInfo con lo ya validado, para poder preguntarle al slice. No se llama a
	// parseNal: eso volveria a leer la cabecera, escribiria en el log y consultaria las
	// globales que este modulo evita a proposito.
	auto sliceOf = [&](size_t at, const RawNal& n) {
		NalInfo ni;
		ni.length_ = n.total;
		ni.ref_idc_ = n.ref_idc;
		ni.nal_type_ = n.type;
		ni.data_ = data + at + length_size + 1;
		ni.is_ok = true;
		return SliceInfo(ni, *sps);
	};
	auto canAskSlice = [&](const RawNal& n) {
		return w.used_sps && n.len >= MIN_SLICE_BYTES;
	};

	// Tope aprendido del propio fichero (ver la cabecera). Se calcula una sola vez, con las
	// primeras unidades ya cerradas, y a partir de ahi no se vuelve a tocar: si se
	// recalculara con lo que va entrando, una unidad monstruosa subiria el listón y dejaría
	// pasar la siguiente.
	const size_t APRENDER_CON = 12;
	uint32_t max_nal = learned_io ? *learned_io : 0;
	auto learnLimit = [&]() {
		if (size_ratio <= 0 || max_nal || w.units.size() < APRENDER_CON) return;
		vector<uint32_t> v;
		v.reserve(w.units.size());
		for (const AvcUnit& u : w.units) v.push_back(u.size);
		sort(v.begin(), v.end());
		const uint32_t median = v[v.size() / 2];
		if (median == 0) return;
		// Techo por si la mediana sale minuscula en un flujo raro: nunca por debajo de 1 MB,
		// para no cortar un keyframe legitimo.
		max_nal = max<uint32_t>((uint32_t)size_ratio * median, 1u * 1024 * 1024);
		if (learned_io) *learned_io = max_nal;
	};

	auto closeAu = [&](size_t end_rel) {
		if (!open) return;
		AvcUnit u;
		u.off = base + (off_t)au_start;
		u.size = (uint32_t)(end_rel - au_start);
		u.keyframe = au_key;
		u.nals = au_nals;
		if (u.size > 0) w.units.push_back(u);
		open = false;
		au_nals = 0;
		au_key = false;
		seen_vcl = false;
		prev_slice = SliceInfo();
		pending_prefix = numeric_limits<size_t>::max();
		pending_prefix_nals = 0;
	};

	while (rel < len) {
		RawNal n = readNal(data + rel, len - rel, length_size);
		if (!n.ok) {
			w.bad_at_nal = nal_index;
			w.stop = (len - rel < (size_t)length_size + 1)
			         ? "fin de los datos a mitad de cabecera"
			         : "cabecera de NAL invalida o longitud fuera de rango";
			break;
		}

		// El tope aprendido. Va ANTES de cualquier otra cosa: un NAL que no puede ser un
		// fotograma de este fichero no debe abrir ni cerrar nada, solo cortar el recorrido
		// para que el llamante se reenganche.
		learnLimit();
		if (max_nal && n.len > max_nal) {
			w.bad_at_nal = nal_index;
			w.stop = ss("NAL de ", n.len, " bytes: imposible en este fichero (tope aprendido ",
			            max_nal, ")");
			break;
		}

		const bool vcl = isVcl(n.type);
		bool start_new = false;
		size_t new_start = rel;

		if (!open) {
			start_new = true;
		} else if (n.type == NAL_AUD && seen_vcl) {
			start_new = true;
		} else if (vcl) {
			if (seen_vcl) {
				if (canAskSlice(n)) {
					// Con SPS utilizable se pregunta al slice; es lo unico que distingue
					// dos slices de la MISMA imagen de dos imagenes distintas.
					SliceInfo si = sliceOf(rel, n);
					start_new = (!si.is_ok || si.isInNewFrame(prev_slice));
					if (si.is_ok) prev_slice = si;
				} else {
					// Sin SPS utilizable (o NAL demasiado corto para preguntarle):
					// 1 NAL VCL = 1 unidad de acceso. Es lo que miden de verdad las dos
					// familias sin AUD (1 muestra = 1 NAL), y errar por aqui parte de
					// MAS, no de menos: preferible a coser dos imagenes en una.
					start_new = true;
				}
			}
			if (start_new && pending_prefix != numeric_limits<size_t>::max() &&
			    pending_prefix < rel) {
				// SPS/PPS/SEI que preceden a la imagen pertenecen a ESTA unidad, no a la
				// anterior: la unidad empieza en el prefijo.
				new_start = pending_prefix;
			}
		} else if (seen_vcl && isPrefixNal(n.type)) {
			if (pending_prefix == numeric_limits<size_t>::max()) {
				pending_prefix = rel;
				pending_prefix_nals = 0;
			}
			pending_prefix_nals++;
		}

		if (start_new) {
			// Los NALs de prefijo se le RESTAN a la unidad que se cierra antes de cerrarla:
			// si no, quedarian contados dos veces (en la vieja por haberlos recorrido y en
			// la nueva por habersela empezado en ellos).
			const int carried = (new_start < rel) ? pending_prefix_nals : 0;
			au_nals -= carried;
			closeAu(new_start);
			if (max_units && w.units.size() >= max_units) {
				w.consumed = (off_t)new_start;
				w.stop = "tope de unidades alcanzado";
				return w;
			}
			open = true;
			au_start = new_start;
			// Los NALs de prefijo que se le quitaron a la unidad anterior pasan a esta.
			au_nals = carried;
			au_key = false;
			seen_vcl = false;
			prev_slice = SliceInfo();
			pending_prefix = numeric_limits<size_t>::max();
			pending_prefix_nals = 0;

			if (vcl && canAskSlice(n)) {
				SliceInfo si = sliceOf(rel, n);
				if (si.is_ok) prev_slice = si;
			}
		}

		au_nals++;
		if (n.type == NAL_IDR_SLICE) au_key = true;
		if (vcl) {
			seen_vcl = true;
			pending_prefix = numeric_limits<size_t>::max();
			pending_prefix_nals = 0;
		}

		rel += n.total;
		nal_index++;
	}

	if (open) closeAu(rel);
	w.consumed = (off_t)rel;
	if (w.stop.empty()) w.stop = "fin";
	return w;
}

off_t avcFindStart(const uchar* data, size_t len, off_t base,
                   int length_size, int chain, uint32_t max_nal) {
	if (!data || len == 0) return -1;
	if (length_size < 1 || length_size > 4) return -1;
	if (chain < 1) chain = 1;

	const size_t min_room = (size_t)length_size + 1;
	if (len < min_room) return -1;

	for (size_t i = 0; i + min_room <= len; i++) {
		RawNal first = readNal(data + i, len - i, length_size);
		if (!first.ok) continue;
		if (max_nal && first.len > max_nal) continue;
		// El primero ademas tiene que poder ABRIR una unidad: reengancharse a mitad de
		// imagen deja un fotograma cortado que decodifica basura, y basura que parece
		// valida es peor que un hueco (freeze beats glitch).
		if (!canOpenAu(first.type)) continue;

		size_t at = i;
		int linked = 0;
		bool ok = true;
		for (int k = 0; k < chain; k++) {
			RawNal n = readNal(data + at, len - at, length_size);
			if (!n.ok) { ok = false; break; }
			if (max_nal && n.len > max_nal) { ok = false; break; }
			at += n.total;
			linked++;
			if (at >= len) break;   // se acabaron los datos: cuenta lo encadenado
		}
		if (!ok || linked < chain) {
			// Si se agotaron los datos antes de completar la cadena no se puede afirmar
			// nada: mejor no devolver un candidato que no se pudo comprobar.
			continue;
		}
		return base + (off_t)i;
	}
	return -1;
}

// --- diagnostico -------------------------------------------------------------------

namespace {

// El recorrido va por trozos con ventana deslizante: un fichero de estos son gigas y no
// caben en memoria, pero un fotograma 4K son ~2,4 MB, asi que con 16 MB entran varios
// enteros. Si un solo NAL no cabe en la ventana, la ventana crece en vez de rendirse.
const size_t WIN0 = 16u * 1024 * 1024;
const size_t WIN_MAX = 256u * 1024 * 1024;
const size_t MAX_UNITS_KEPT = 400000;

inline uint32_t rdBe32(const uchar* p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

string human(off_t b) {
	if (b >= 1024LL * 1024 * 1024) return ss(b / (1024.0 * 1024 * 1024), " GB");
	if (b >= 1024 * 1024) return ss(b / (1024.0 * 1024), " MB");
	if (b >= 1024) return ss(b / 1024.0, " KB");
	return ss(b, " B");
}

}  // namespace

int avcWalkReport(const string& path, off_t start_at, int chain, AvcFileWalk* out) {
	unique_ptr<FileRead> fp;
	try {
		fp.reset(new FileRead(path));
	} catch (...) {
		logg(E, "no se pudo abrir: ", path, "\n");
		return 1;
	}
	FileRead& f = *fp;
	const off_t total = f.length();

	MediaMeta meta;
	try { meta = readMediaMeta(f, 0, total, true); } catch (...) {}

	int length_size = meta.nal_length_size ? meta.nal_length_size : 4;
	logg(I, "fichero: ", path, " (", human(total), ")\n");
	if (meta.has_moov) {
		logg(I, "  moov: ", meta.vcodec.empty() ? string("?") : meta.vcodec,
		     " ", meta.width, "x", meta.height,
		     ", muestras de video declaradas: ", (int)meta.vsamples.size(),
		     ", keyframes: ", (int)meta.vkeyframes.size(), "\n");
	} else {
		logg(I, "  sin 'moov': no hay verdad conocida contra la que contrastar\n");
	}
	logg(I, "  prefijo de longitud: ", length_size, " bytes",
	     meta.nal_length_size ? " (leido del avcC)" : " (por defecto: el avcC no se pudo leer)", "\n");

	if (!meta.vcodec.empty() && meta.vcodec != "avc1" && meta.vcodec != "AVC1") {
		logg(W, "  la pista de video es '", meta.vcodec,
		     "', no 'avc1': este recorrido es de H.264\n");
	}

	// De donde arrancar.
	off_t start = start_at;
	string start_src = "indicado a mano";
	if (start < 0) {
		if (meta.vsamples_known && !meta.vsamples.empty()) {
			start = meta.vsamples[0].off;
			start_src = "primera muestra del indice";
		} else {
			// Sin indice hay que buscar. Se empieza detras de la cabecera del 'mdat' si
			// se encuentra, y si no, desde el principio.
			off_t from = 0;
			try {
				const uchar* h = f.getPtrAt(0, 16);
				if (h) {
					uint64_t sz = rdBe32(h);
					if (memcmp(h + 4, "ftyp", 4) == 0 && sz >= 8 && (off_t)sz < total) from = (off_t)sz;
				}
			} catch (...) {}
			size_t win = (size_t)min<off_t>(WIN0, total - from);
			vector<uchar> buf(win);
			try {
				f.seek(from);
				f.readChar((char*)buf.data(), win);
			} catch (...) { win = 0; }
			start = win ? avcFindStart(buf.data(), win, from, length_size, chain) : -1;
			start_src = ss("buscado con cadena de ", chain);
			if (start < 0) {
				logg(E, "  no se encontro ningun comienzo de fotograma en los primeros ",
				     human((off_t)win), "\n");
				return 1;
			}
		}
	}
	logg(I, "  arranque: ", start, " (", start_src, ")\n");

	// El SPS: solo se usa si sale del propio fichero. Con uno de otra camara SliceInfo
	// puede partir de mas o de menos, y eso es peor que la regla degradada.
	SpsInfo sps;
	// (v0.4 paso 9: de momento no se siembra desde la referencia; el recorrido degradado
	//  es el que miden las dos familias reales, 1 NAL VCL = 1 unidad de acceso.)

	vector<AvcUnit> units;
	off_t at = start;
	size_t win = WIN0;
	string stop = "fin";
	off_t bad_at = -1;
	bool truncated_list = false;
	int reengages = 0;
	off_t skipped = 0;
	const int MAX_REENGAGES = 10000;
	uint32_t learned_max = 0;   // el tope se aprende una vez y sobrevive a las ventanas

	// EL SALTO APRENDIDO. Un fichero de camara entrelaza sus pistas con un ciclo REGULAR:
	// medido byte a byte en un Canon, [PCM 192.192][tmcd 120][8 ceros][30 fotogramas] y
	// vuelta a empezar. Asi que el hueco entre el final de un bloque de video y el
	// comienzo del siguiente es casi siempre EL MISMO — en un fichero real de 5148
	// muestras, 212 de 214 reenganches saltaron exactamente 192.288 bytes.
	//
	// Por que importa: buscar a ciegas acepta el PRIMER sitio que encadena, y dentro de
	// datos de audio eso puede ocurrir antes del sitio bueno. Medido: un solo reenganche
	// cayo 3.844 bytes antes de tiempo, metio una "unidad" de 3.844 bytes donde la mediana
	// son 133 KB, y a partir de ahi TODO quedo corrido una posicion — 72 muestras
	// correctas de 5148. Un error que no se ve, que es el peor.
	//
	// La solucion no es afinar la busqueda sino no tener que buscar: se predice el sitio y
	// se COMPRUEBA. Si la prediccion encadena, se usa; si no, se busca como antes. Predecir
	// sin comprobar seria peor que buscar.
	off_t learned_gap = 0;
	int gap_hits = 0;
	// Basta UN salto observado para empezar a predecir, y no es imprudencia: lo que hace
	// segura la prediccion es que se COMPRUEBA igual que cualquier otro candidato, no el
	// numero de veces que se haya visto. Si el offset predicho no encadena, se descarta y
	// se busca como siempre — no se pierde nada por intentarlo.
	//
	// Y exigir mas confirmaciones tenia un coste real: con tres, el fichero que fallaba se
	// desalineaba en el TERCER reenganche, o sea justo antes de que la prediccion se
	// activara. La proteccion llegaba tarde por esperar a estar segura.
	const int GAP_CONFIRMS = 1;

	while (at < total) {
		size_t want = (size_t)min<off_t>((off_t)win, total - at);
		vector<uchar> buf;
		try {
			buf.resize(want);
			f.seek(at);
			f.readChar((char*)buf.data(), want);
		} catch (...) { stop = "no se pudo leer del fichero"; bad_at = at; break; }

		AvcWalk w = avcWalk(buf.data(), want, at, sps.is_ok ? &sps : nullptr, length_size, 0,
		                    20, &learned_max);

		const bool at_eof = (at + (off_t)want >= total);
		if (w.units.empty()) {
			if (!at_eof && win < WIN_MAX) { win *= 2; continue; }  // un NAL mas grande que la ventana

			// Aqui no hay video que recorrer. Puede ser el final, o puede ser un trozo de
			// OTRA pista entrelazada en medio (audio PCM, timecode) o una region ilegible.
			// Reengancharse es justamente lo que el motor no sabia hacer sin marcadores.
			//
			// La busqueda arranca en el byte SIGUIENTE, no en 'at': si el recorrido acaba
			// de fracasar justo ahi, volver a proponer ese mismo offset es un bucle — y era
			// un bucle real, no teorico: la busqueda devolvia el mismo comienzo falso y el
			// recorrido se rendia con "no se pudo avanzar". Asi el avance esta garantizado.
			off_t found = -1;
			bool predicho = false;

			// 1) Primero la PREDICCION, si el salto ya se ha repetido lo suficiente. Se
			//    comprueba exactamente igual que un candidato encontrado a mano: si el
			//    offset predicho no encadena, no vale y se busca.
			if (learned_gap > 0 && gap_hits >= GAP_CONFIRMS) {
				const off_t cand = at + learned_gap;
				const size_t rel = (size_t)learned_gap;
				if (cand < total && rel < want) {
					const off_t v = avcFindStart(buf.data() + rel, want - rel, cand,
					                             length_size, chain, learned_max);
					if (v == cand) { found = cand; predicho = true; }
				}
			}

			// 2) Y si no, buscar. Desde el byte SIGUIENTE, no desde 'at': si el recorrido
			//    acaba de fracasar justo ahi, volver a proponer ese mismo offset es un
			//    bucle — y era un bucle real, no teorico.
			if (found < 0) {
				const size_t from = 1;
				found = (want > from)
				        ? avcFindStart(buf.data() + from, want - from, at + (off_t)from,
				                       length_size, chain, learned_max)
				        : -1;
			}

			if (found > at && reengages < MAX_REENGAGES) {
				const off_t gap = found - at;
				// El salto solo se "aprende" de los encontrados a mano: contar tambien los
				// predichos seria confirmarse a si mismo.
				if (!predicho) {
					if (learned_gap == gap) gap_hits++;
					else { learned_gap = gap; gap_hits = 1; }
				}
				logg(V, "  reenganche", predicho ? " (predicho)" : "", ": ", at, " -> ", found,
				     " (", human(gap), " saltados)\n");
				skipped += gap;
				reengages++;
				at = found;
				win = WIN0;
				continue;
			}
			stop = found == at ? "no se pudo avanzar desde el reenganche" : w.stop;
			bad_at = at;
			break;
		}

		// La ultima unidad de la ventana puede estar cortada por el borde: se descarta y
		// se reintenta desde su offset, salvo que sea el final del fichero de verdad.
		size_t take = w.units.size();
		if (!at_eof && take > 1) take--;

		for (size_t k = 0; k < take; k++) {
			if (units.size() < MAX_UNITS_KEPT) units.push_back(w.units[k]);
			else truncated_list = true;
		}
		off_t next = w.units[take - 1].off + (off_t)w.units[take - 1].size;
		if (next <= at) { stop = "el recorrido no avanza"; bad_at = at; break; }
		at = next;
		stop = w.stop;

		// OJO: 'at_eof' significa que la VENTANA llega al final del fichero, no que ya se
		// haya recorrido todo. Salir aqui era el fallo: dejaba sin intentar el reenganche
		// justo en el ultimo tramo, que es donde estan los trozos de audio entrelazados.
		// Quien decide el final es 'while (at < total)'.
		win = WIN0;   // la ventana vuelve a su tamano normal tras un fotograma gigante
	}

	// Lo encontrado, para quien quiera CONSTRUIR con ello y no solo mirarlo. Se entrega
	// antes de imprimir nada: asi la reparacion trabaja con lo mismo que el usuario ve.
	if (out) {
		out->units = units;
		out->start = start;
		out->reengages = reengages;
		out->skipped = skipped;
		out->stop = stop;
		out->length_size = length_size;
	}

	off_t bytes = 0;
	int keys = 0;
	for (const AvcUnit& u : units) { bytes += u.size; if (u.keyframe) keys++; }

	logg(I, "recorrido: ", (int)units.size(), " unidades de acceso, ", keys,
	     " keyframes, ", human(bytes), "\n");
	logg(I, "  paro por: ", stop, bad_at >= 0 ? ss(" (en el offset ", bad_at, ")") : string(""), "\n");
	if (reengages)
		logg(I, "  reenganches: ", reengages, " (", human(skipped),
		     " saltados: otra pista entrelazada, relleno o region ilegible)\n");
	if (truncated_list)
		logg(W, "  la lista se corto en ", (int)MAX_UNITS_KEPT, " unidades\n");
	if (!units.empty()) {
		vector<uint32_t> sizes;
		sizes.reserve(units.size());
		for (const AvcUnit& u : units) sizes.push_back(u.size);
		sort(sizes.begin(), sizes.end());
		const uint32_t median = sizes[sizes.size() / 2];
		const uint32_t biggest = sizes.back();

		logg(I, "  media: ", human(bytes / (off_t)units.size()), " por unidad, mediana ",
		     human((off_t)median), ", mayor ", human((off_t)biggest), "\n");
		logg(I, "  primera: off ", units.front().off, " size ", units.front().size,
		     units.front().keyframe ? " (keyframe)" : "", "\n");
		if (total > 0 && at < total)
			logg(I, "  sin recorrer al final: ", human(total - at), "\n");

		// SEGUNDO DETECTOR DE FANTASMAS, independiente de la alineacion (trampa 70).
		//
		// Un fotograma pesa lo que pesa un fotograma. Medido aqui mismo: 4K ALL-I da una
		// mediana de ~406 KB y el mayor no llega a 2,3 MB. Cuando la MEDIANA sale en
		// decenas de MB, lo que se leyo no son longitudes de NAL sino bytes que por azar
		// valian como cabecera, y eso significa que ahi no empieza ninguna grabacion.
		//
		// El techo es deliberadamente generoso —mas de diez veces un keyframe 4K— porque
		// esto solo tiene que separar "video" de "no es video", no afinar. Y se mira la
		// MEDIANA, no la dispersion: en un fantasma TODA la distribucion es absurda, asi
		// que comparar el mayor con la mediana no lo ve (medido en c0888: mediana 81 MB,
		// mayor 243 MB, o sea una razon de 3, que parece sanisima).
		const off_t TECHO_UNIDAD = 32LL * 1024 * 1024;
		if ((off_t)median > TECHO_UNIDAD) {
			logg(W, "  SOSPECHOSO: la unidad mediana pesa ", human((off_t)median),
			     " — ningun fotograma pesa eso\n");
			logg(W, "  el recorrido no arranco donde empieza un fichero de verdad;"
			        " comprueba la alineacion del 'ftyp' (BITACORA trampa 70)\n");
		} else if (median > 0 && biggest / median >= 20) {
			logg(W, "  aviso: la unidad mayor es ", biggest / median,
			     " veces la mediana; revisa si ahi hay datos de otra pista\n");
		}
	}

	// El contraste, que es a lo que vino.
	if (!meta.vsamples_known || meta.vsamples.empty()) {
		logg(W, "sin tabla de muestras: no se pudo comprobar contra la verdad del fichero\n");
		return units.empty() ? 1 : 0;
	}

	// Solo se comparan las muestras que caen en la zona recorrida.
	vector<MediaMeta::SampleRow> truth;
	for (const auto& r : meta.vsamples) if (r.off >= start) truth.push_back(r);

	size_t n = min(truth.size(), units.size());
	size_t exact = 0;
	long long first_bad = -1;
	for (size_t i = 0; i < n; i++) {
		if (units[i].off == truth[i].off && units[i].size == truth[i].size) exact++;
		else if (first_bad < 0) first_bad = (long long)i;
	}

	const bool perfect = (units.size() == truth.size() && exact == truth.size());
	logg(perfect ? I : W, "contraste con el indice: ", (int)exact, " de ", (int)truth.size(),
	     " muestras identicas (offset Y tamano)", perfect ? " — CUADRA" : "", "\n");
	if (!perfect) {
		if (units.size() != truth.size())
			logg(W, "  el indice declara ", (int)truth.size(), " y el recorrido encontro ",
			     (int)units.size(), "\n");
		if (first_bad >= 0) {
			size_t i = (size_t)first_bad;
			logg(W, "  primera discrepancia en la muestra ", (int)i, ":\n");
			logg(W, "    indice:    off ", truth[i].off, " size ", truth[i].size, "\n");
			logg(W, "    recorrido: off ", units[i].off, " size ", units[i].size, "\n");
		}
	}

	// Los keyframes tambien, que es lo que alimenta el 'stss' (trampa 76).
	if (!meta.vkeyframes.empty()) {
		size_t base_i = meta.vsamples.size() - truth.size();
		size_t key_hit = 0, key_total = 0;
		for (uint32_t k : meta.vkeyframes) {
			if (k < base_i) continue;
			size_t i = k - base_i;
			if (i >= units.size()) continue;
			key_total++;
			if (units[i].keyframe) key_hit++;
		}
		if (key_total)
			logg(key_hit == key_total ? I : W, "  keyframes: ", (int)key_hit, " de ",
			     (int)key_total, " reconocidos como IDR\n");
	}

	return perfect ? 0 : 1;
}
