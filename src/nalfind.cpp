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

	// "Fin de secuencia" (10) y "fin de flujo" (11) NO TIENEN CUERPO: la norma les da RBSP
	// vacio, o sea que el NAL entero es su byte de cabecera. Uno de 77 bytes no existe.
	//
	// Esto no es purismo. Sin la comprobacion, el relleno de alineacion de una camara mas el
	// prefijo de la muestra siguiente formaban justo eso —"NAL de tipo 11 con 77 bytes"— y
	// el recorrido se lo tragaba dentro de la muestra anterior: 345.640 bytes donde el
	// indice declaraba 345.559, exactamente 81 de mas. Y lo peor no era el byte de mas sino
	// que, al leerse SIN fallar, nunca se disparaba el salto de relleno y el fichero no
	// llegaba a enterarse de que alineaba. Un fichero de 26.580 muestras se quedaba en 0.
	if ((type == 10 || type == 11) && len > 2) return n;

	n.len = len;
	n.total = (uint32_t)length_size + len;
	n.type = type;
	n.ref_idc = h >> 5;
	n.ok = true;
	return n;
}

// Relleno de alineacion entre muestras. Hay camaras que empiezan cada muestra en un
// multiplo de 8 o de 16 y rellenan el hueco con ceros: medido en la familia de 720p de
// esta biblioteca, TODAS las muestras empiezan en multiplo de 8 y entre una y la
// siguiente hay hasta 7 bytes a cero.
//
// Sin tolerarlo el recorrido se corta en CADA muestra (el prefijo de longitud sale 0) y,
// peor todavia, la cadena de validacion no puede encadenar nunca, porque dos NALs
// seguidos no son contiguos. Medido antes de esto: 1 muestra reconocida de 414.
//
// Lo que hace que no invente comienzos: solo se saltan CEROS, y solo si justo detras hay
// un NAL que valida. Ceros largos dentro de un NAL no existen — los bytes anti-emulacion
// estan justamente para que no aparezcan.
const size_t MAX_PAD = 15;

// Y lo que hace que esto no sea un colador: detras del relleno no basta con UN NAL que
// valide, tiene que arrancar una CADENA. Con un solo NAL esto empeoraba las cosas en vez
// de arreglarlas — medido: el Sony que ya cuadraba (1.560 de 1.560) bajaba a 30. La razon
// es que donde de verdad se acaba un bloque de video hay ceros y despues audio, y dentro
// del audio siempre aparece algun byte que vale como cabecera por puro azar; el recorrido
// se colaba dentro en vez de parar y reengancharse, que es lo correcto.
//
// La cadena es la misma medida de la cabecera de este fichero: 1 NAL -> falsos positivos,
// 2 o 3 -> cero.
const int PAD_CHAIN = 3;

// Y el segundo filtro, que es el que de verdad separa un caso del otro: el relleno tiene
// que dejar el cursor en una FRONTERA DE ALINEACION. Eso no es una heuristica, es lo que
// literalmente esta pasando — la camara empieza cada muestra en un multiplo de 8 y rellena
// hasta ahi. Donde el recorrido se colaba (dentro del audio entrelazado) el sitio en que
// los bytes vuelven a valer como cabecera no tiene por que caer en multiplo de nada.
const off_t PAD_ALIGN = 8;

// ¿Arranca en 'p' una cadena de 'chain' NALs? Se tolera el mismo relleno alineado entre
// eslabones, porque en las camaras que alinean NINGUN par de NALs llega a ser contiguo y
// sin esto la cadena no podria completarse jamas.
bool chainsHere(const uchar* p, size_t avail, int length_size, int chain, off_t abs_at) {
	size_t at = 0;
	for (int i = 0; i < chain; i++) {
		// En un fichero que alinea, TODOS sus NALs empiezan en frontera; si el cursor no
		// esta en una, lo que hay delante es relleno y se salta hasta la siguiente.
		//
		// Ojo, esto NO es lo mismo que "si no se puede leer un NAL, prueba a saltar
		// relleno": medido en un 720p real, en el offset 517127 el byte de relleno mas el
		// prefijo de verdad formaban un NAL PERFECTAMENTE VALIDO (tipo SPS, 295 bytes) que
		// no existe. Leerlo primero y saltar solo al fallar seguia el falso y descartaba la
		// muestra entera. Cuando se sabe que el fichero alinea, la frontera manda sobre lo
		// que parezca leerse en medio.
		// (El bucle da como mucho PAD_ALIGN-1 vueltas: para en la frontera.)
		while ((abs_at + (off_t)at) % PAD_ALIGN) {
			if (at >= avail) return true;                 // se acabaron los datos
			if (p[at] != 0) return false;                 // el relleno tiene que ser ceros
			at++;
		}
		RawNal n = readNal(p + at, avail - at, length_size);
		if (!n.ok) return false;
		at += n.total;
		if (at >= avail) return true;   // se acabaron los datos: cuenta lo encadenado
	}
	return true;
}

// Cuantos bytes de relleno hay que saltar en 'p' para dar con video de verdad. 0 = no hay
// ninguno que valga (o no habia relleno).
size_t zeroPad(const uchar* p, size_t avail, int length_size, off_t abs_at) {
	for (size_t k = 1; k <= MAX_PAD && k < avail; k++) {
		if (p[k - 1] != 0) return 0;                      // el relleno tiene que ser todo ceros
		if ((abs_at + (off_t)k) % PAD_ALIGN) continue;    // no cae en frontera: no es relleno
		if (chainsHere(p + k, avail - k, length_size, PAD_CHAIN, abs_at + (off_t)k)) return k;
	}
	return 0;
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
                uint32_t* learned_io, bool* aligned_io, uint32_t* min_io) {
	AvcWalk w;
	w.length_size = length_size;
	w.used_sps = (sps != nullptr && sps->is_ok);
	// ¿Consta ya que este fichero alinea sus muestras? Ver la cabecera de nalfind.h.
	bool aligned = aligned_io && *aligned_io;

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
	uint32_t min_nal = min_io ? *min_io : 0;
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
		// Y EL SUELO, que faltaba. El techo protege de tragarse medio fichero como si fuera
		// un fotograma; el suelo protege del error simetrico y mas dificil de ver: aceptar un
		// comienzo falso que produce "fotogramas" ridiculos.
		//
		// Medido en un .MOV real: en el primer reenganche la busqueda cayo dentro del PCM casi
		// en silencio, donde tres NALs falsos de 260 B encadenaban perfectamente. La mediana de
		// las 30 unidades ya recorridas era 6.809 B — el falso media 1/26 de eso. El recorrido
		// siguio, metio tres unidades fantasma y dejo TODO corrido tres posiciones: 30 muestras
		// correctas de 1.926, con un recorrido de aspecto sanisimo.
		//
		// Se usa mediana/8 y no algo mas estricto porque un fotograma pequeno de verdad existe
		// (una escena quieta comprime muchisimo). Un octavo deja pasar eso y corta lo absurdo.
		min_nal = median / 8;
		if (min_io) *min_io = min_nal;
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

	// Fin del ultimo NAL de verdad, que NO es lo mismo que 'rel' cuando se ha saltado
	// relleno: la unidad se cierra aqui, para que su tamano sea el que declara el indice y
	// no ese mas el relleno que venia detras.
	size_t last_nal_end = 0;

	while (rel < len) {
		// Si ya consta que el fichero alinea, el relleno se salta ANTES de intentar leer.
		// Hacerlo despues no vale: el relleno mas el prefijo siguiente pueden formar un NAL
		// que se lee perfectamente y no existe, y entonces no hay fallo que dispare el
		// salto. Es exactamente lo que descartaba una muestra entera en la familia de 720p.
		if (aligned) {
			while ((base + (off_t)rel) % PAD_ALIGN && rel < len && data[rel] == 0) {
				rel++;
				w.padding++;
			}
			if (rel >= len) break;
		}

		RawNal n = readNal(data + rel, len - rel, length_size);
		if (!n.ok) {
			// Puede ser relleno de alineacion, no el final del video. Se salta y se
			// reintenta UNA vez; si detras tampoco hay NAL, entonces si se corta.
			// Ojo con condicionar esto a que haya una unidad abierta: el recorrido va por
			// ventanas y cada ventana ARRANCA justo donde se rompio la anterior, o sea
			// exactamente encima del relleno. Con "solo si hay unidad abierta" el relleno
			// de la primera muestra no se saltaba nunca y el fichero entero se recorria a
			// base de reenganches a ciegas. No hace falta la condicion: quien protege de
			// tragarse basura es la cadena y la frontera de alineacion, no el estado.
			const size_t pad = zeroPad(data + rel, len - rel, length_size, base + (off_t)rel);
			if (pad) {
				w.padding += pad;
				rel += pad;
				// Queda constancia: a partir de aqui la frontera manda sobre lo que parezca
				// leerse en medio, en esta ventana y en las siguientes.
				aligned = true;
				if (aligned_io) *aligned_io = true;
				n = readNal(data + rel, len - rel, length_size);
			}
		}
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
					//
					// El campo que decide es 'first_mb_in_slice': vale 0 SOLO en el primer
					// trozo de una imagen, y va subiendo en los siguientes. En la struct
					// estaba escrito como "//unused" y era justamente el bueno.
					//
					// Preguntarlo asi tiene una propiedad que importa: en una camara de un
					// slice por imagen TODOS valen 0, o sea que se corta en cada NAL — que
					// es exactamente la regla degradada. Encender esto NO PUEDE empeorar a
					// las camaras que ya salian bien, solo arregla las de varios slices.
					//
					// (isInNewFrame se conserva detras como red: si un stream reordena sus
					// slices, first_mb deja de ser 0 en el primero y la comparacion clasica
					// —frame_num, pps_id, IDR— sigue estando ahi para cortar.)
					SliceInfo si = sliceOf(rel, n);
					start_new = (!si.is_ok || si.first_mb <= 0 || si.isInNewFrame(prev_slice));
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
			// La unidad se cierra en el ultimo NAL de verdad, nunca detras del relleno.
			// (Sin relleno last_nal_end == rel y esto es exactamente lo de antes.)
			closeAu(min(new_start, last_nal_end ? last_nal_end : new_start));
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
		}

		au_nals++;
		if (n.type == NAL_IDR_SLICE) au_key = true;
		if (vcl) {
			// La PRIMERA imagen-NAL de la unidad tiene que quedar registrada igual que las
			// demas. Antes no lo estaba, y solo se notaba cuando la unidad empezaba por un
			// AUD: el corte lo disparaba el AUD, o sea que el primer slice entraba por aqui
			// sin pasar por la comparacion, prev_slice se quedaba en blanco, y el SEGUNDO
			// slice se comparaba contra un SliceInfo vacio — que dice idr_pic_flag=0 frente
			// al 1 de verdad, o sea "otra imagen", o sea un corte de mas.
			//
			// Medido en un Sony 1080p de 4 slices por imagen: 3.120 unidades donde su indice
			// declaraba 1.560. Justo el doble, y siempre el doble: partia cada imagen en
			// [slice 1] y [slices 2,3,4].
			if (!seen_vcl && canAskSlice(n)) {
				SliceInfo si = sliceOf(rel, n);
				if (si.is_ok) prev_slice = si;
			}
			seen_vcl = true;
			pending_prefix = numeric_limits<size_t>::max();
			pending_prefix_nals = 0;
		}

		rel += n.total;
		last_nal_end = rel;
		nal_index++;
	}

	if (open) closeAu(last_nal_end ? last_nal_end : rel);
	w.consumed = (off_t)rel;
	if (w.stop.empty()) w.stop = "fin";
	return w;
}

off_t avcFindStart(const uchar* data, size_t len, off_t base,
                   int length_size, int chain, uint32_t max_nal, bool aligned, uint32_t min_nal) {
	if (!data || len == 0) return -1;
	if (length_size < 1 || length_size > 4) return -1;
	if (chain < 1) chain = 1;

	const size_t min_room = (size_t)length_size + 1;
	if (len < min_room) return -1;

	for (size_t i = 0; i + min_room <= len; i++) {
		// Si consta que el fichero alinea sus muestras, un comienzo que no cae en frontera
		// no es un comienzo. Ademas de descartar candidatos falsos esto mira 8 veces menos
		// sitios, o sea que el reenganche tambien va mas rapido.
		if (aligned && (base + (off_t)i) % PAD_ALIGN) continue;
		RawNal first = readNal(data + i, len - i, length_size);
		if (!first.ok) continue;
		if (max_nal && first.len > max_nal) continue;
		// El suelo: un comienzo cuyo primer NAL es una fraccion ridicula de lo que mide un
		// fotograma en ESTE fichero no es un comienzo. Ver la cabecera de nalfind.h.
		//
		// PERO SOLO SI ES UN NAL DE IMAGEN. Los de prefijo (AUD, SPS, PPS, SEI) son
		// legitimamente diminutos —un AUD son 2 bytes— y muchas camaras empiezan cada muestra
		// justo con uno. Aplicarles el suelo rechaza el comienzo VERDADERO y deja que el
		// reenganche caiga en el NAL siguiente: medido, exactamente 6 bytes tarde (los 4 del
		// prefijo de longitud mas los 2 del AUD) en cada muestra, en un fichero donde el suelo
		// salia de 59 KB porque sus fotogramas son de 478 KB.
		if (min_nal && isVcl(first.type) && first.len < min_nal) continue;
		// El primero ademas tiene que poder ABRIR una unidad: reengancharse a mitad de
		// imagen deja un fotograma cortado que decodifica basura, y basura que parece
		// valida es peor que un hueco (freeze beats glitch).
		if (!canOpenAu(first.type)) continue;

		size_t at = i;
		int linked = 0;
		bool ok = true;
		for (int k = 0; k < chain; k++) {
			// Con alineacion conocida, la frontera manda: se salta el relleno ANTES de leer,
			// no despues de fallar. Es lo que costo una muestra entera en el 720p — el byte
			// de relleno mas el prefijo siguiente formaban un NAL que se leia perfectamente
			// y no existia, asi que la cadena lo seguia, se rompia dos NALs mas alla y el
			// comienzo BUENO quedaba descartado.
			if (aligned) {
				while ((base + (off_t)at) % PAD_ALIGN && at < len && data[at] == 0) at++;
				if (at >= len) break;
			}
			RawNal n = readNal(data + at, len - at, length_size);
			if (!n.ok) {
				// El mismo relleno de alineacion que tolera el recorrido. Si no se tolerara
				// aqui, en las camaras que alinean sus muestras NINGUN comienzo podria
				// validarse: dos NALs seguidos no llegan a ser contiguos nunca.
				const size_t pad = zeroPad(data + at, len - at, length_size, base + (off_t)at);
				if (pad) n = readNal(data + at + pad, len - at - pad, length_size);
				if (!n.ok) { ok = false; break; }
				at += pad;
			}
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

// --- el SPS, leido entero -----------------------------------------------------------
//
// Por que no se reutiliza SpsInfo::decode(): ese salta directamente de 'sps_id' a
// 'log2_max_frame_num_minus4', y en los perfiles HIGH (profile_idc 100 y compania) entre
// medias hay un bloque entero — formato de croma, profundidad de bits y, si toca, las
// listas de escalado. Saltarselo desplaza TODO lo que viene despues, asi que
// log2_max_frame_num y poc_type salen mal, y con ellos el ancho en bits con el que se lee
// 'frame_num' en la cabecera de cada slice. Y 'frame_num' es exactamente el campo que
// dice si dos slices son la misma imagen.
//
// Las dos camaras de esta biblioteca graban en perfil High, o sea el caso que faltaba.
//
// Se escribe aparte a proposito: SpsInfo lo comparte el camino clasico de reparacion, que
// ya esta medido y verificado, y esto es una funcion nueva para el segmentador. Cambiar
// el que usan los dos habria puesto en juego lo que ya funciona.

// Deshace los bytes anti-emulacion (00 00 03 -> 00 00) y deja relleno a cero al final,
// para que los lectores de bits —que no comprueban limites— no se salgan del buffer.
vector<uchar> toRbsp(const uchar* nal, size_t len) {
	vector<uchar> r;
	if (len <= 1) return r;
	r.reserve(len);
	for (size_t i = 1; i < len; i++) {          // el 1 salta la cabecera del NAL
		if (i + 2 < len && nal[i] == 0 && nal[i + 1] == 0 && nal[i + 2] == 3) {
			r.push_back(0);
			r.push_back(0);
			i += 2;                             // se descarta el 0x03
		} else {
			r.push_back(nal[i]);
		}
	}
	r.resize(r.size() + 64, 0);
	return r;
}

bool isHighProfile(int p) {
	switch (p) {
	case 100: case 110: case 122: case 244: case 44:
	case 83: case 86: case 118: case 128:
	case 138: case 139: case 134: case 135:
		return true;
	default:
		return false;
	}
}

// Consume una lista de escalado. El valor no interesa; lo que importa es dejar el
// cursor de bits en su sitio, porque todo lo que viene detras se lee desde ahi.
void skipScalingList(const uchar*& p, int& off, int n) {
	int last = 8, next = 8;
	for (int j = 0; j < n; j++) {
		if (next != 0) {
			const int k = readGolomb(p, off);            // delta_scale, en se(v)
			if (k < 0) return;
			const int delta = (k % 2) ? (k + 1) / 2 : -((k + 1) / 2);
			next = (last + delta + 256) % 256;
		}
		last = (next == 0) ? last : next;
	}
}

bool decodeSpsFull(const vector<uchar>& nal, SpsInfo& out) {
	if (nal.size() < 5) return false;
	vector<uchar> rbsp = toRbsp(nal.data(), nal.size());
	if (rbsp.size() < 64 + 4) return false;

	const uchar* p = rbsp.data();
	int off = 0;

	const int profile_idc = (int)readBits(8, p, off);
	readBits(8, p, off);                 // constraint_set flags + reserved
	readBits(8, p, off);                 // level_idc
	if (readGolomb(p, off) < 0) return false;   // seq_parameter_set_id

	int chroma_format_idc = 1;
	if (isHighProfile(profile_idc)) {
		chroma_format_idc = readGolomb(p, off);
		if (chroma_format_idc < 0 || chroma_format_idc > 3) return false;
		if (chroma_format_idc == 3) readBits(1, p, off);   // separate_colour_plane_flag
		if (readGolomb(p, off) < 0) return false;          // bit_depth_luma_minus8
		if (readGolomb(p, off) < 0) return false;          // bit_depth_chroma_minus8
		readBits(1, p, off);                               // qpprime_y_zero_transform_bypass
		if (readBits(1, p, off)) {                         // seq_scaling_matrix_present_flag
			const int lists = (chroma_format_idc != 3) ? 8 : 12;
			for (int i = 0; i < lists; i++) {
				if (readBits(1, p, off))
					skipScalingList(p, off, (i < 6) ? 16 : 64);
			}
		}
	}

	const int log2_frame_num_minus4 = readGolomb(p, off);
	if (log2_frame_num_minus4 < 0 || log2_frame_num_minus4 > 12) return false;
	out.log2_max_frame_num = log2_frame_num_minus4 + 4;

	out.poc_type = readGolomb(p, off);
	if (out.poc_type == 0) {
		const int log2_poc_minus4 = readGolomb(p, off);
		if (log2_poc_minus4 < 0 || log2_poc_minus4 > 12) return false;
		out.log2_max_poc_lsb = log2_poc_minus4 + 4;
	} else if (out.poc_type == 1) {
		readBits(1, p, off);                 // delta_pic_order_always_zero_flag
		readGolomb(p, off);                  // offset_for_non_ref_pic
		readGolomb(p, off);                  // offset_for_top_to_bottom_field
		const int cycle = readGolomb(p, off);
		if (cycle < 0 || cycle > 255) return false;
		for (int i = 0; i < cycle; i++) readGolomb(p, off);
	} else if (out.poc_type != 2) {
		return false;
	}

	if (readGolomb(p, off) < 0) return false;   // max_num_ref_frames
	readBits(1, p, off);                        // gaps_in_frame_num_value_allowed_flag
	if (readGolomb(p, off) < 0) return false;   // pic_width_in_mbs_minus1
	if (readGolomb(p, off) < 0) return false;   // pic_height_in_map_units_minus1
	out.frame_mbs_only_flag = readBits(1, p, off) != 0;

	// Ultimo cinturon: si el cursor se ha salido del SPS de verdad, lo leido no vale.
	if ((size_t)(p - rbsp.data()) > rbsp.size() - 64) return false;
	out.is_ok = true;
	return true;
}

}  // namespace

int avcWalkReport(const string& path, off_t start_at, int chain, AvcFileWalk* out,
                  const string& ref_path) {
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
	// El SPS: solo se usa si sale del propio fichero. Con uno de otra camara SliceInfo
	// puede partir de mas o de menos, y eso es peor que la regla degradada.
	//
	// Hasta el barrido de la biblioteca entera esto se quedaba VACIO, y nadie lo noto
	// porque los ficheros de prueba eran todos de un slice por imagen. Con 434 ficheros
	// sanos delante el patron salto solo: familias enteras con el recorrido multiplo
	// EXACTO del indice (6.240 = 1.560 x 4). Sembrarlo desde el propio 'avcC' es lo que
	// convierte "1 NAL VCL = 1 fotograma" en "1 IMAGEN = 1 fotograma".
	SpsInfo sps;
	string sps_src = "del propio avcC";
	if (!meta.sps_nal.empty()) {
		try { decodeSpsFull(meta.sps_nal, sps); } catch (...) { sps.is_ok = false; }
	}
	// Y si el roto no tiene 'moov' —que es el caso normal al reparar— se le pide prestado a
	// la referencia. Ver la cabecera de nalfind.h: aqui es legitimo porque el contrato ya
	// exige un clip sano DE LA MISMA CAMARA.
	if (!sps.is_ok && !ref_path.empty()) {
		try {
			FileRead rf(ref_path);
			MediaMeta rm = readMediaMeta(rf, 0, rf.length(), true);
			if (!rm.sps_nal.empty() && decodeSpsFull(rm.sps_nal, sps))
				sps_src = "prestado de la referencia";
		} catch (...) { sps.is_ok = false; }
	}
	if (sps.is_ok) {
		logg(I, "  SPS: log2_max_frame_num=", sps.log2_max_frame_num,
		     " poc_type=", sps.poc_type, " log2_max_poc_lsb=", sps.log2_max_poc_lsb,
		     " frame_mbs_only=", sps.frame_mbs_only_flag ? "si" : "NO (imagenes por campos)",
		     "\n");
	}
	if (sps.is_ok) {
		logg(I, "  cabecera de slice: si, SPS ", sps_src,
		     " (se distinguen los slices de una misma imagen)\n");
	} else {
		logg(I, "  cabecera de slice: NO, ",
		     meta.sps_nal.empty() ? "no se encontro el SPS" : "el SPS no se pudo decodificar",
		     " — se corta 1 NAL de imagen = 1 fotograma: exacto en una camara de un slice"
		     " por imagen, parte de mas si usa varios\n");
	}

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


	vector<AvcUnit> units;
	vector<AvcGap> gaps;
	off_t at = start;
	size_t win = WIN0;
	string stop = "fin";
	off_t bad_at = -1;
	bool truncated_list = false;
	int reengages = 0;
	off_t skipped = 0;
	const int MAX_REENGAGES = 10000;
	uint32_t learned_max = 0;   // el tope se aprende una vez y sobrevive a las ventanas
	uint32_t learned_min = 0;   // y el SUELO, que es su simetrico (ver avcFindStart)
	bool aligned = false;       // idem: que el fichero alinea sus muestras (ver nalfind.h)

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
		                    20, &learned_max, &aligned, &learned_min);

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
					                             length_size, chain, learned_max, aligned, learned_min);
					if (v == cand) { found = cand; predicho = true; }
				}
			}

			// 2) Y si no, buscar. Desde el byte SIGUIENTE, no desde 'at': si el recorrido
			//    acaba de fracasar justo ahi, volver a proponer ese mismo offset es un
			//    bucle — y era un bucle real, no teorico.
			//
			//    LA CADENA SUBE UN ESLABON CUANDO NO HAY PREDICCION. Sin salto aprendido, esta
			//    busqueda es el UNICO guardia: si acepta un comienzo falso, no hay nada detras
			//    que lo desmienta. Y eso pasa sobre todo en el PRIMER reenganche, que por
			//    construccion nunca esta cubierto — learned_gap vale 0 porque no se ha visto
			//    ningun salto todavia.
			//
			//    Medido sobre los 434 sanos: seis ficheros fallaban asi, y los seis con la
			//    misma firma — "30 de N", o sea que perdian el hilo justo tras el primer
			//    bloque de entrelazado. Con un eslabon mas, los seis cuadran.
			//
			//    Y por que NO se sube la cadena en general, que fue lo primero que se probo:
			//    con cadena 4 en todas partes se ganan esos seis pero se pierden CUATRO, y se
			//    pierden por el otro extremo — avcFindStart descarta el candidato si se acaban
			//    los datos antes de completar la cadena (ver su comentario), asi que un eslabon
			//    mas es mas fragil justo en la COLA. Tres de los cuatro perdian exactamente 3
			//    muestras, las ultimas. Subirla solo donde no hay red se queda con lo bueno de
			//    las dos: 374 -> 380, sin perder ninguno.
			if (found < 0) {
				const size_t from = 1;
				found = (want > from)
				        ? avcFindStart(buf.data() + from, want - from, at + (off_t)from,
				                       length_size, chain, learned_max, aligned, learned_min)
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
				// Se ANOTA lo que se salta, no solo se cuenta. Este hueco es casi siempre la
				// otra pista entrelazada, o sea el audio, y el audio PCM no se puede buscar
				// por su cuenta: no tiene marcadores, cualquier byte vale. Saber donde NO
				// esta el video es la unica forma de saber donde esta el.
				AvcGap g;
				g.off = at;
				g.size = gap;
				g.after_units = (int)units.size();
				gaps.push_back(g);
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
		out->gaps = gaps;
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
		// Con '-v', las primeras unidades una a una. Sin esto, cuando el recorrido se
		// desalinea solo se ve el veredicto ("2 de 414") y hay que adivinar DONDE se torcio;
		// con la lista al lado del indice se ve en un vistazo si falta una unidad, si sobra
		// o si estan corridas. Es el dato que hizo falta cada vez que algo no cuadraba.
		if (units.size() > 1) {
			const size_t n = min<size_t>(units.size(), 8);
			for (size_t k = 0; k < n; k++)
				logg(V, "    unidad ", k, ": off ", units[k].off, " size ", units[k].size,
				     " nals ", units[k].nals, units[k].keyframe ? " (keyframe)" : "", "\n");
			// Y las ULTIMAS, que es donde suele estar el destrozo: un fichero truncado tiene
			// su cola justo ahi, y una unidad rara al final no la ve nadie mirando el
			// principio.
			if (units.size() > 2 * n) {
				logg(V, "    ...\n");
				for (size_t k = units.size() - n; k < units.size(); k++)
					logg(V, "    unidad ", k, ": off ", units[k].off, " size ", units[k].size,
					     " nals ", units[k].nals, units[k].keyframe ? " (keyframe)" : "", "\n");
			}
		}

		// La mediana global no vale para juzgar una unidad suelta: un keyframe pesa varias
		// veces lo que una unidad normal, asi que una "grande" puede ser perfectamente sana.
		// Hay que comparar cada cosa con las de su clase.
		{
			vector<uint32_t> k_sz, p_sz;
			for (const AvcUnit& u : units) (u.keyframe ? k_sz : p_sz).push_back(u.size);
			auto med = [](vector<uint32_t>& v) -> uint32_t {
				if (v.empty()) return 0;
				sort(v.begin(), v.end());
				return v[v.size() / 2];
			};
			const uint32_t mk = med(k_sz), mp = med(p_sz);
			if (mk && mp)
				logg(I, "  mediana: ", human((off_t)mk), " por keyframe y ", human((off_t)mp),
				     " por el resto (", (int)k_sz.size(), " y ", (int)p_sz.size(),
				     " unidades)\n");
		}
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
	// EL VEREDICTO CUANDO NO HAY CON QUE COMPARAR — condicion 1 de la 1.0.
	//
	// Sin 'moov' no existe la verdad del fichero, y ese es justo el caso en el que se
	// repara: el recorrido es lo unico que hay. Hasta aqui el programa decia "no se pudo
	// comprobar" y devolvia 0, o sea "bien" — que es cierto y no ayuda. Un recorrido que
	// perdio el hilo produce un fichero que ABRE Y SE VE, con la mitad de los fotogramas,
	// y nadie se entera.
	//
	// No se puede saber si acerto. SI se puede decir si hay SENALES DE QUE NO, y esas se
	// estan midiendo ya. Los tres umbrales salen de los recorridos buenos del rescate real
	// (c0909: 92 reenganches en 2.789 unidades y 3,9 % saltado; c0912: 26 en 810 y 1,9 %)
	// y de la firma de los que fallaban (30 unidades de 1.926, o sea mas del 90 % de cola
	// sin recorrer). Estan puestos lejos de los dos, para que no chille con lo normal ni
	// calle con lo roto.
	if (!meta.vsamples_known || meta.vsamples.empty()) {
		logg(W, "sin tabla de muestras: no se pudo comprobar contra la verdad del fichero\n");

		vector<string> senales;

		// LO QUE QUEDA SIN RECORRER AL PRINCIPIO, que se paso en el primer intento.
		//
		// Se miraba solo la cola, y probando el caso NEGATIVO aparecio el otro lado:
		// forzando el comienzo a la mitad del fichero, el recorrido llega limpiamente hasta
		// el final —reenganches normales, poco saltado, sin cola— y el veredicto lo daba
		// por bueno. Y en cierto modo lo es: no perdio el hilo. Simplemente se dejo atras
		// la mitad del video, que para quien va a reparar es igual de grave.
		//
		// El video de un .MOV empieza cerca del principio: ftyp, wide y la cabecera del
		// mdat son unos pocos KB. Arrancar mas alla del 10 % significa que la busqueda no
		// encontro el comienzo verdadero y se engancho a lo primero que le cuadro.
		if (total > 0 && start * 10 > total)
			senales.push_back(ss("el recorrido empieza en el ", (int)(start * 100 / total),
			                     " % del fichero (offset ", start, "): todo lo anterior se "
			                     "queda fuera, y el video de un .MOV empieza en los primeros KB"));

		const off_t cola = (total > 0 && at < total) ? total - at : 0;
		if (total > 0 && cola * 10 > total)
			senales.push_back(ss("queda sin recorrer el ", (int)(cola * 100 / total),
			                     " % del fichero (", human(cola), "): el recorrido se paro "
			                     "antes de llegar al final"));
		if (units.size() >= 10 && reengages * 10 > (int)units.size())
			senales.push_back(ss(reengages, " reenganches para ", (int)units.size(),
			                     " unidades, uno cada ", (int)units.size() / reengages,
			                     ": lo normal en un fichero entrelazado es uno cada 30"));
		if (total > 0 && skipped * 10 > total * 3)
			senales.push_back(ss("se salto el ", (int)(skipped * 100 / total),
			                     " % del fichero (", human(skipped), "): el audio y los "
			                     "metadatos de un .MOV rondan el 5 %"));
		if (!units.empty() && units.size() < 10)
			senales.push_back(ss("solo ", (int)units.size(), " unidades en todo el fichero"));

		if (units.empty()) {
			logg(W, "y no se encontro NI UNA unidad: aqui no hay video que recorrer\n");
			return 1;
		}
		if (senales.empty()) {
			logg(I, "el recorrido no da senales de haber perdido el hilo: llego al final, "
			        "reenganchó lo normal y no se salto medio fichero\n");
			logg(I, "  (eso NO es lo mismo que estar bien — sin 'moov' no hay con que "
			        "comprobarlo, solo se descartan los sintomas conocidos)\n");
			return 0;
		}
		logg(W, "OJO: este recorrido tiene senales de haber perdido el hilo\n");
		for (const string& s : senales) logg(W, "  - ", s, "\n");
		logg(W, "  lo que produzca puede abrir y verse y aun asi faltarle la mitad. Prueba "
		        "con otra referencia de la MISMA camara y modo, o mira el log de arriba\n");
		return 1;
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
