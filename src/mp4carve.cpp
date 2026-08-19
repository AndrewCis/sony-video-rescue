#include "mp4carve.h"

#include <algorithm>
#include <fstream>

#include "file.h"
#include "mp4.h"
#include "profile.h"
#include "rsv.h"
#include "track.h"

extern "C" {
#include <libavcodec/avcodec.h>
}

using namespace std;

namespace {

inline uint32_t be32(const uchar* p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
inline uint64_t be64(const uchar* p) {
	return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4);
}

// jsonEscape / jsonEscapeBytes viven ahora en common.cpp (los usan tambien los
// informes de tolerancia de rsv.cpp).

bool isPrintable4(const uchar* p) {
	for (int i = 0; i < 4; i++)
		if (p[i] < 0x20 || p[i] > 0x7e) return false;
	return true;
}

// Solo boxes que pueden aparecer en el NIVEL SUPERIOR de un fichero. La lista corta es
// deliberada: es lo que corta el recorrido cuando el fichero se acaba y empiezan datos
// ajenos, en vez de tragarse media imagen siguiendo basura que parece un box.
bool isKnownTopLevel(const string& t) {
	static const char* known[] = {
		"ftyp", "moov", "mdat", "free", "skip", "wide", "uuid", "pnot",
		"moof", "mfra", "meta", "pdin", "styp", "sidx", "ssix", "prft", "emsg", nullptr
	};
	for (int i = 0; known[i]; i++)
		if (t == known[i]) return true;
	return false;
}

struct Beacon {
	off_t off;
	std::string type;
};

// Recorre la cadena de boxes desde una baliza y rellena el candidato.
//
// Si la cadena se rompe (el caso normal: el 'moov' fue sobrescrito y donde deberia
// haber una cabecera hay ceros o datos ajenos) NO se abandona el fichero: se busca la
// siguiente baliza valida y se sigue desde ahi, igual que hacen los caminos Sony y TS.
// Sin esto, un moov machacado — que es la averia mas comun — esconderia el mdat entero
// y el clip no aparecería en el censo pese a estar completo en el disco.

// ¿Este candidato es en realidad un fichero DENTRO de un ZIP?
//
// Nace del caso mas caro del proyecto. c0888, el clip mas grande del rescate (2,5 GB), estuvo
// nueve dias dado por perdido: el censo lo marco "SOSPECHOSO: 'ftyp' sin alinear", el tallador
// lo saco cortado y el recorrido de NALs daba 28 unidades para 2,34 GB. Todo el mundo lo leyo
// como video roto. No lo estaba: era la entrada 'escena-d.MOV' de un ZIP, comprimida con
// deflate. Inflandola sale entera —2.671.716.907 bytes, con su moov— y decodifica sin un solo
// error.
//
// Por que el 'ftyp' aparece 78 bytes despues de la cabecera del ZIP: 30 de cabecera local + 11
// del nombre + 32 de campo extra + 5 de la primera cabecera de bloque 'stored' de deflate. Y de
// ahi sale, sin margen, el "offset ni multiplo de 4" que hacia saltar la alarma de alineacion:
// 78 mod 4 = 2. La alarma acertaba (el fichero NO empieza ahi) y no sabia decir por que.
//
// La diferencia practica es todo: un candidato que no empieza donde parece no se sabe que
// hacer con el, pero uno que esta dentro de un ZIP se DESEMPAQUETA, no se repara. Los "5 bytes
// de basura cada 16 KB" que reventaban el recorrido son cabeceras de bloque stored, no dano.
//
// Medido sobre el censo real: 1 de 1015 candidatos. No urge por volumen — urge porque cuando
// pasa se pierde un clip entero y encima parece una averia de video.
bool zipEntryBefore(FileRead& file, off_t cand, string* name_out) {
	const off_t VENTANA = 1024;
	const off_t beg = cand > VENTANA ? cand - VENTANA : 0;
	const size_t n = (size_t)(cand - beg);
	if (n < 34) return false;
	vector<uchar> buf(n);
	try {
		file.seek(beg);
		file.readChar((char*)buf.data(), n);
	} catch (...) { return false; }

	// Se busca hacia atras: interesa la cabecera MAS CERCANA al candidato, no la primera.
	for (off_t i = (off_t)n - 30; i >= 0; i--) {
		if (buf[i] != 'P' || buf[i + 1] != 'K' || buf[i + 2] != 3 || buf[i + 3] != 4) continue;
		const int metodo = buf[i + 8] | (buf[i + 9] << 8);
		const int nlen   = buf[i + 26] | (buf[i + 27] << 8);
		const int elen   = buf[i + 28] | (buf[i + 29] << 8);
		if (nlen <= 0 || nlen > 255) continue;
		if ((off_t)i + 30 + nlen > (off_t)n) continue;
		// El candidato tiene que caer DESPUES de donde empiezan los datos de la entrada; si
		// cae antes, esa cabecera ZIP no lo explica y seria una coincidencia de cuatro bytes.
		const off_t datos = beg + i + 30 + nlen + elen;
		if (datos > cand) continue;
		if (name_out) {
			string s;
			for (int k = 0; k < nlen; k++) {
				const uchar ch = buf[i + 30 + k];
				s += (ch >= 0x20 && ch < 0x7f) ? (char)ch : '?';
			}
			*name_out = s + (metodo == 8 ? " (deflate)" : metodo == 0 ? " (sin comprimir)" : "");
		}
		return true;
	}
	return false;
}
void walkBoxes(FileRead& file, off_t image_size, const vector<Beacon>& beacons, Mp4Candidate& c) {
	const off_t RESYNC_WINDOW = 64 * 1024 * 1024;
	const int MAX_RESYNC = 8;

	off_t pos = c.off;
	int boxes = 0, resyncs = 0;
	while (pos + 8 <= image_size) {
		const uchar* h = nullptr;
		int want = (int)min<off_t>(16, image_size - pos);
		try { h = file.getPtrAt(pos, want); } catch (...) { h = nullptr; }

		bool valid = h && isPrintable4(h + 4);
		string type = valid ? string((const char*)h + 4, 4) : string();
		if (valid && !isKnownTopLevel(type)) valid = false;
		if (valid && boxes > 0 && type == "ftyp") break;   // aqui empieza OTRO fichero

		uint64_t size = 0;
		int hdr = 8;
		if (valid) {
			size = be32(h);
			if (size == 1) {                       // largesize de 64 bits
				if (want < 16) valid = false;
				else { size = be64(h + 8); hdr = 16; }
			} else if (size == 0) {                // "hasta el final del fichero"
				// Legitimo solo si este es de verdad el ultimo fichero de la imagen.
				// Se registra como reclamacion sin validar, igual que el truncado.
				if (c.claim_from < 0) { c.open_ended = true; c.claim_from = pos; }
				size = (uint64_t)(image_size - pos);
			}
			if (valid && size < (uint64_t)hdr) valid = false;
		}

		if (!valid) {
			// resincronizar en la siguiente baliza dentro de la ventana
			if (resyncs >= MAX_RESYNC) break;
			off_t next = -1;
			string next_type;
			for (const auto& b : beacons) {
				if (b.off <= pos) continue;
				if (b.off - pos > RESYNC_WINDOW) break;
				next = b.off; next_type = b.type; break;
			}
			if (next < 0) break;
			if (next_type == "ftyp") break;        // lo siguiente ya es otro fichero
			// Lo que se intenta puentear es la CABECERA destruida. Una vez consumido el
			// mdat el fichero se ha acabado: lo unico que puede venir legitimamente
			// despues es un 'moov' al final. Si lo siguiente es otro 'mdat', pertenece al
			// fichero de al lado — sin esta regla un candidato se tragaba al siguiente
			// (219 MB en vez de 108 en el banco).
			if (c.has_mdat && next_type != "moov") break;
			c.gap_bytes += next - pos;
			pos = next;
			resyncs++;
			continue;
		}

		if (type == "moov") c.has_moov = true;
		if (type == "mdat") { c.has_mdat = true; c.mdat_size = (off_t)size; }

		if ((uint64_t)(image_size - pos) < size) {
			// el box declara mas bytes de los que quedan: fichero cortado por el borde
			// de la imagen, o un TAMANO OBSOLETO (su fichero fue sobrescrito). Se apunta
			// donde empezo la reclamacion: de aqui en adelante nada esta validado.
			c.truncated = true;
			if (c.claim_from < 0) c.claim_from = pos;
			pos = image_size;
			boxes++;
			break;
		}
		pos += (off_t)size;
		boxes++;
		if (boxes > 100000) break;                // salvaguarda contra bucles patologicos
	}
	c.end = pos;
	c.boxes = boxes;
	c.resyncs = resyncs;
}

}  // namespace

vector<Mp4Candidate> mp4ScanImage(const string& filename) {
	FileRead file(filename);
	const off_t file_size = file.length();

	// '-range' tambien vale AQUI. Antes solo lo miraba el camino de reparacion
	// (mp4.cpp), asi que sobre una imagen de 643 GB no habia forma de escanear solo la
	// zona que interesa: '-recovery-plan' te decia exactamente que tramo merece la pena
	// y luego el censo se leia el disco entero igual. Con un disco moribundo eso no es
	// una molestia, son horas irrepetibles.
	//
	// El fin se acota al tamano real y el principio nunca pasa del fin: un rango
	// disparatado escanea de menos, no se sale del fichero.
	off_t scan_beg = 0, scan_end = file_size;
	if (g_range_start != kRangeUnset || g_range_end != kRangeUnset) {
		if (g_range_start > 0) scan_beg = min(g_range_start, file_size);
		if (g_range_end > 0 && g_range_end != numeric_limits<int64_t>::max())
			scan_end = min<off_t>(g_range_end, file_size);
		if (scan_end < scan_beg) scan_end = scan_beg;
		logg(I, "scanning ", filename, " (", file_size, " bytes), SOLO el rango ",
		     scan_beg, ":", scan_end, " (", scan_end - scan_beg, " bytes)\n");
	} else {
		logg(I, "scanning ", filename, " (", file_size, " bytes) for generic MP4/MOV headers\n");
	}

	// Barrido byte a byte, no cada 512: el 'ftyp' si cae en el limite del cluster, pero
	// el 'mdat' esta DENTRO del fichero (en el banco, en el offset 3.159.184) y buscarlo
	// solo en posiciones alineadas no lo encuentra nunca. El coste se controla con un
	// discriminador de un byte: el tipo de box empieza en +4, asi que solo las
	// posiciones cuyo byte +4 sea 'f' o 'm' llegan a compararse enteras.
	const size_t CHUNK = 64 * 1024 * 1024;
	const size_t OVERLAP = 32;   // una cabecera puede caer a caballo entre dos bloques
	vector<uchar> buf(CHUNK + OVERLAP);

	// Balizas: no solo el 'ftyp' del principio. Cuando la cabecera del fichero fue
	// sobrescrita (la averia mas comun) lo unico que queda es el 'mdat', y ahi es donde
	// estan los datos; sin buscarlo tambien, un clip entero pasaria desapercibido.
	vector<Beacon> beacons;
	vector<pair<off_t, string>> ftyps;   // offset + major_brand
	off_t pos = scan_beg;
	while (pos < scan_end) {
		size_t to_read = to_size_t(min<off_t>((off_t)CHUNK, scan_end - pos));
		file.seek(pos);
		file.readChar((char*)buf.data(), to_read);

		for (size_t i = 0; i + 16 <= to_read; i++) {
			const uchar* p = buf.data() + i;
			if (p[4] != 'f' && p[4] != 'm') continue;   // descarte barato: 'ftyp', 'mdat', 'moov'
			if (!isPrintable4(p + 4)) continue;
			string type((const char*)p + 4, 4);
			if (type != "ftyp" && type != "mdat" && type != "moov") continue;
			const off_t abs = pos + to_int64(i);
			uint64_t sz = be32(p);
			if (sz == 1) sz = be64(p + 8);

			if (type == "ftyp") {
				if (sz < 12 || sz > 1024) continue;      // un ftyp real son 16-40 bytes
				if (!isPrintable4(p + 8)) continue;      // major_brand legible
				ftyps.push_back({abs, string((const char*)p + 8, 4)});
				beacons.push_back({abs, type});
			} else if (type == "mdat") {
				// un mdat de video son megabytes; el umbral evita que la palabra "mdat"
				// suelta dentro de datos ajenos genere candidatos fantasma
				if (sz != 0 && sz < 1024 * 1024) continue;
				beacons.push_back({abs, type});
			} else if (type == "moov") {
				if (sz < 8 || sz > 256ull * 1024 * 1024) continue;
				beacons.push_back({abs, type});
			}
		}
		// El corte mira el final DEL RANGO, no el del fichero. Mirarlo mal no da un
		// resultado equivocado: da un BUCLE INFINITO. Cuando el tramo que queda es menor
		// que el solape, 'to_read - OVERLAP' sale cero o negativo y 'pos' deja de avanzar;
		// con el corte por 'file_size' esa ultima vuelta solo ocurre si el rango acaba antes
		// del fichero, o sea justo en el caso que este cambio venia a permitir.
		if (pos + to_int64(to_read) >= scan_end) break;
		if (to_read <= OVERLAP) break;   // cinturon: sin esto 'pos' podria no avanzar
		pos += to_int64(to_read) - to_int64(OVERLAP);
	}
	sort(beacons.begin(), beacons.end(),
	     [](const Beacon& a, const Beacon& b) { return a.off < b.off; });
	// el solape entre bloques puede haber registrado la misma baliza dos veces
	beacons.erase(unique(beacons.begin(), beacons.end(),
	                     [](const Beacon& a, const Beacon& b) { return a.off == b.off; }),
	              beacons.end());
	sort(ftyps.begin(), ftyps.end());
	ftyps.erase(unique(ftyps.begin(), ftyps.end()), ftyps.end());

	if (beacons.empty()) {
		logg(W, "no MP4 structures ('ftyp'/'mdat'/'moov') found in the image\n");
		logg(I, "if the recordings are Sony XAVC use '-rsv-scan', if they are MPEG-TS/M2TS use '-ts-scan'\n");
		return {};
	}

	// Arrancar un candidato en cada baliza de arranque (ftyp preferido, mdat si el
	// fichero perdio la cabecera) y descartar las que caen dentro de otro candidato: un
	// 'ftyp' o un 'mdat' pueden aparecer tambien DENTRO del mdat de otro fichero (un
	// video adjunto, una miniatura, o pura coincidencia).
	vector<Mp4Candidate> clips;
	off_t covered_until = -1;
	int rejected_unaligned = 0;
	for (const auto& b : beacons) {
		if (b.off < covered_until) continue;
		if (b.type != "ftyp" && b.type != "mdat") continue;
		// Un candidato que arranca en un 'mdat' es el caso peligroso: 'mdat' son cuatro
		// letras ASCII y aparecen por azar dentro de los datos de cualquier fichero, con
		// un campo de tamano que a veces sale plausible. El filtro que los separa no esta
		// en el formato sino en la GEOMETRIA DEL DISCO: un sector son 512 bytes, asi que
		// nada real empieza en un offset que no sea multiplo de 512 — y el mdat de un
		// fichero real cuelga de un comienzo de fichero alineado a cluster, con delante
		// un ftyp/moov de tamano tambien redondeado.
		//
		// Medido en el rescate real: los 5 candidatos "sin cabecera" NO estaban alineados
		// ni a 512 (12.069.836.450, 17.097.171.477, 521.199.996.385...) mientras que TODOS
		// los reales caian en 64 KB o 1 MB. Eran fantasmas, y costaron horas de
		// reparaciones imposibles antes de que la alineacion lo delatara.
		//
		// Se aplica TAMBIEN a los 'ftyp', y ahi el argumento es MAS fuerte, no menos: un
		// 'ftyp' es el byte 0 de un fichero, y un fichero empieza donde el sistema le dio
		// sitio, o sea en un limite de cluster. Al reves de lo que se penso al principio.
		// Lo destapo el clip c888 del rescate: 'ftyp' valido, marca legible, y un offset
		// que no era multiplo ni de 4. No reparaba con ninguna referencia porque el
		// fichero no empezaba ahi.
		//
		// LIMITE HONESTO, y esta medido en el banco: la senal no es concluyente. Un
		// fichero REAL que perdiera ftyp y moov deja su mdat en
		// comienzo_de_cluster + tamano_del_indice, que casi nunca cae en multiplo de 512.
		// Asi que "sin alinear" incluye tanto a los fantasmas como a esos.
		//
		// Se probo una segunda senal —"¿hay marcadores de fotograma ahi dentro?"— y NO
		// FUNCIONA: un 'mdat' aparecido por azar vive DENTRO de otro video, asi que a su
		// alrededor siempre hay fotogramas. Queda descartada.
		//
		// Por eso esto MARCA y no descarta, no avanza la cobertura (no puede ocultar
		// nada) y el aviso dice las dos posibilidades. La confirmacion es barata y la da
		// la reparacion: un fantasma sale con CERO paquetes de video con cualquier
		// referencia. Ese fue exactamente el sintoma en el caso real.
		const bool unaligned_mdat = ((b.off % 512) != 0);
		if (unaligned_mdat) rejected_unaligned++;
		Mp4Candidate c;
		c.off = b.off;
		c.rooted_at_mdat = (b.type == "mdat");
		for (const auto& f : ftyps) if (f.first == b.off) { c.brand = f.second; break; }
		walkBoxes(file, file_size, beacons, c);
		if (!c.has_mdat || c.end - c.off < 1024 * 1024) continue;   // sin datos no hay nada que rescatar
		// La cobertura solo avanza sobre bytes VALIDADOS box a box. Un tamano que no se
		// pudo comprobar (truncado o size==0) es solo una reclamacion: si tapara la
		// imagen entera, un solo mdat con tamano obsoleto haria desaparecer del censo
		// todos los ficheros posteriores (hallazgo confirmado de la auditoria).
		const bool claimed = (c.truncated || c.open_ended) && c.claim_from >= 0;
		// Un SOSPECHOSO no tapa nada. Marcarlo en vez de descartarlo conserva la
		// evidencia, pero si ademas avanzara la cobertura ocultaria los ficheros que
		// vienen detras — y eso es peor que el problema original. Medido en el banco: un
		// 'mdat' plantado por azar reclamaba 8 MB y hacia desaparecer del censo el clip
		// real siguiente. Un candidato del que se duda no puede decidir por los demas.
		if (!unaligned_mdat) covered_until = claimed ? c.claim_from + 16 : c.end;
		if (unaligned_mdat) {
			// Antes de decir solo "no empieza aqui", mirar si hay una explicacion concreta
			// detras: una entrada de ZIP. Ver zipEntryBefore — es el caso c0888.
			string zip_name;
			if (zipEntryBefore(file, c.off, &zip_name)) {
				c.note = "DENTRO DE UN ZIP: entrada '" + zip_name + "'. NO se repara, se "
				         "DESEMPAQUETA — el fichero esta entero ahi dentro y tallarlo lo corta";
			} else {
				c.note = c.rooted_at_mdat
					? "SOSPECHOSO: 'mdat' sin alinear a sector; puede ser azar dentro de otros datos, o un fichero que perdio ftyp y moov"
					: "SOSPECHOSO: 'ftyp' sin alinear a sector; un fichero real empieza en un limite de cluster, asi que este no empieza aqui";
			}
		}
		else if (c.rooted_at_mdat) c.note = "sin cabecera: solo datos, necesita referencia";
		else if (!c.has_moov)      c.note = "sin moov: necesita reconstruccion con referencia";
		else if (c.gap_bytes > 0)  c.note = "cabecera danada, resincronizado en el mdat";
		else if (c.truncated)      c.note = "moov presente pero el fichero se corta";
		else                       c.note = "completo: deberia abrirse tal cual";
		clips.push_back(c);
	}

	// Acotar cada reclamacion sin validar con el clip siguiente: extraer [off,
	// image_size) por un tamano mentiroso podia arrastrar decenas de GB ajenos.
	for (size_t i = 0; i + 1 < clips.size(); i++) {
		auto& c = clips[i];
		if ((c.truncated || c.open_ended) && c.end > clips[i + 1].off) {
			logg(I, "clip en ", c.off, ": su tamano declarado invadia al vecino; acotado de ",
				c.end, " a ", clips[i + 1].off, "\n");
			c.end = clips[i + 1].off;
			if (c.mdat_size > c.end - c.off) c.mdat_size = c.end - c.off;
		}
	}

	logg(I, "found ", clips.size(), " generic MP4 candidate(s) (", ftyps.size(),
		" 'ftyp' + ", beacons.size() - ftyps.size(), " mdat/moov beacons)\n");
	if (rejected_unaligned) {
		logg(W, rejected_unaligned, " candidato(s) marcados SOSPECHOSOS: su 'mdat' no cae en un "
			"multiplo de 512 (un sector), asi que o es la palabra 'mdat' aparecida por azar dentro "
			"de otros datos, o un fichero que perdio ftyp Y moov.\n");
		logg(I, "  como salir de dudas, barato: reparalos con '-repair-auto'. Si es un fantasma "
		        "saldra con CERO paquetes de video con cualquier referencia.\n");
	}
	for (size_t i = 0; i < clips.size(); i++) {
		const auto& c = clips[i];
		logg(I, "  [", i, "] off=", c.off, " size=", (c.end - c.off) / (1024 * 1024), " MB brand='",
			c.brand, "' moov=", (c.has_moov ? "si" : "NO"), " mdat=", c.mdat_size / (1024 * 1024),
			" MB boxes=", c.boxes, (c.resyncs ? ss(" resync=", c.resyncs, " (", c.gap_bytes, " B ilegibles)") : string("")),
			(c.truncated ? " CORTADO" : ""), " -> ", c.note, "\n");
	}

	const string map_path = filename + ".mp4map.json";
	ostringstream out;   // en memoria; se escribe por my_open (rutas con tildes)
	{
		out << "{\n  \"image\": \"" << jsonEscape(filename) << "\",\n";
		out << "  \"image_bytes\": " << file_size << ",\n";
		out << "  \"ftyp_hits\": " << ftyps.size() << ",\n";
		out << "  \"beacons\": " << beacons.size() << ",\n";
		out << "  \"clips\": [\n";
		for (size_t i = 0; i < clips.size(); i++) {
			const auto& c = clips[i];
			out << "    {\"index\": " << i << ", \"off\": " << c.off << ", \"end\": " << c.end
			    << ", \"bytes\": " << (c.end - c.off) << ", \"brand\": \"" << jsonEscapeBytes(c.brand)
			    << "\", \"has_moov\": " << (c.has_moov ? "true" : "false")
			    << ", \"has_mdat\": " << (c.has_mdat ? "true" : "false")
			    << ", \"mdat_bytes\": " << c.mdat_size
			    << ", \"truncated\": " << (c.truncated ? "true" : "false")
			    << ", \"boxes\": " << c.boxes
			    << ", \"resyncs\": " << c.resyncs
			    << ", \"gap_bytes\": " << c.gap_bytes
			    << ", \"rooted_at_mdat\": " << (c.rooted_at_mdat ? "true" : "false")
			    << ", \"note\": \"" << c.note << "\"}" << (i + 1 < clips.size() ? "," : "") << "\n";
		}
		out << "  ]\n}\n";
		if (writeWholeFile(map_path, out.str()))
			logg(I, "census written to ", map_path, "\n");
		else
			logg(W, "no se pudo escribir el censo: ", map_path, "\n");
	}
	return clips;
}

bool mp4ExtractRange(const string& image, off_t beg, off_t end, const string& out_path) {
	// El contrato es "devuelve false si no pudo": FileRead lanza ante un error de
	// lectura (sector ilegible de una imagen de disco moribundo — el caso de uso
	// central), y sin este catch la excepcion se saltaba al driver y abortaba la
	// extraccion de TODOS los clips restantes, no solo la de este.
	// El FILE* va en un guardia RAII y NO suelto, y esto costo una regresion medida: al
	// cambiar 'ofstream' (que se cierra solo al desenrollar la pila) por un FILE* crudo
	// abierto dentro del try, los dos catch de abajo salian SIN cerrarlo. Cada clip
	// ilegible fugaba un descriptor, y al llegar a ~507 el my_open empieza a devolver NULL
	// y el rescate deja de escribir NADA — ni siquiera los clips que estan en zona
	// perfectamente legible. Es decir: "unos cuantos clips no se pudieron leer" se
	// convierte en "a partir del clip N no se salva nada", justo en el flujo de 1015
	// clips de un disco moribundo. Se declara ANTES del buffer de 16 MB para cubrir
	// tambien un bad_alloc de la reserva.
	// Ademas BORRA el fichero a medias si la extraccion no llega a buen puerto. Si no, al
	// fallar queda un fichero de 0 bytes con la etiqueta 'cNNNN' correcta, y esa etiqueta
	// es la que usan la reanudacion de '-extract' y '-verify' (trampas 49 y 73): un resto
	// vacio tapando al video de verdad.
	struct FileGuard {
		FILE* f = nullptr;
		std::string path;
		bool committed = false;
		~FileGuard() {
			if (f) fclose(f);
			if (!committed && !path.empty()) remove(path.c_str());
		}
		int close() { int r = f ? fclose(f) : 0; f = nullptr; return r; }
	} out;
	out.path = out_path;

	try {
		if (end <= beg) return false;
		FileRead in(image);
		if (beg < 0 || end > in.length()) return false;
		// my_open y no ofstream: en Windows los streams de MinGW abren con el fopen
		// ESTRECHO, asi que extraer a una carpeta con tilde o eñe fallaba EN SILENCIO —
		// y esta funcion es la que escribe los videos, o sea que el rescate entero se
		// perdia sin un error claro. Trampa 51.
		out.f = my_open(out_path.c_str(), "wb");
		if (!out.f) return false;

		const size_t CHUNK = 16 * 1024 * 1024;
		vector<char> buf(CHUNK);
		off_t pos = beg;
		while (pos < end) {
			size_t n = to_size_t(min<off_t>((off_t)CHUNK, end - pos));
			in.seek(pos);
			in.readChar(buf.data(), n);
			if (fwrite(buf.data(), 1, n, out.f) != n) return false;
			pos += to_int64(n);
		}
		// El cierre se comprueba: con un disco lleno el fallo puede aparecer AQUI, al
		// vaciar el ultimo bloque, y no en ninguna escritura anterior.
		if (out.close() != 0) return false;
		out.committed = true;
		return true;
	} catch (const std::exception& e) {
		logg(W, "extraccion fallida (", e.what(), "): ", out_path, "\n");
		return false;
	} catch (...) {
		logg(W, "extraccion fallida: ", out_path, "\n");
		return false;
	}
}

// ---------------------------------------------------------------------------
// Perfil de camara (v0.2 Fase 2, ultimo pendiente).
//
// Un perfil NO es un JSON con parametros: es un MP4 corto y valido de la misma camara
// y el mismo modo de grabacion. La razon es estructural — parseHealthy() abre la
// referencia con avformat_open_input() POR RUTA, y genDynPatterns() aprende los
// patrones de los BYTES REALES del fichero sano (muestrea ~100 transiciones de chunk
// con getFragment). Un perfil sin datos no podria alimentar ese aprendizaje.
//
// La consecuencia practica se midio en el banco (HEVC 4K ~48 Mbps, clip de 18 s /
// 108 MB), reparando el mismo GP2 con perfiles de distinto tamano:
//   12 MB (1.8 s) -> 391 frames y aviso de DTS no monotono
//   24 MB (3.6 s) -> 391 frames, igual
//   48 MB (8 s)   -> 408 frames LIMPIO = EXACTAMENTE el resultado de la referencia
//                    completa de 108 MB
// Es decir: un perfil util pesa MB, no KB. Quien monte una biblioteca de perfiles debe
// contar con alojar unos segundos de video real por camara y modo, no un fichero de
// texto. A cambio no hace falta ningun codigo de carga nuevo: un perfil se pasa como
// referencia igual que cualquier fichero sano.
//
// Este JSON es el acompanante del perfil: lo que un emparejador necesita para elegir
// el perfil correcto ante un fichero roto, sin abrir todos los perfiles.
void Mp4::writeProfileJson(const string& path, const string& source, off_t profile_bytes) {
	ostringstream out;   // en memoria; se escribe por my_open (rutas con tildes)

	out << "{\n";
	out << "  \"kind\": \"untrunc camera profile\",\n";
	out << "  \"note\": \"el perfil es el .MP4 hermano de este fichero; se pasa como referencia\",\n";
	out << "  \"source\": \"" << jsonEscape(source) << "\",\n";
	out << "  \"profile_bytes\": " << profile_bytes << ",\n";
	// Firma del MODO de grabacion. Es el campo que decide entre dos perfiles de la MISMA
	// camara con el mismo codec y la misma resolucion — y equivocarse ahi es lo que
	// destrozaba el audio (BITACORA §6). Se mide sobre el fichero original, no sobre el
	// recorte, porque el recorte podria no tener balizas suficientes.
	off_t gop_bytes = 0;
	try { gop_bytes = measureFileGopBytes(source); } catch (...) {}
	out << "  \"gop_bytes\": " << gop_bytes << ",\n";
	// Firma del MODO general y firma de fabricante: son las dos senales que sobreviven en
	// un fichero sin indice, asi que son justo las que el emparejador necesita. Ver
	// BITACORA trampa 62: sin 'bytes_per_frame' se elige el proxy de baja resolucion de
	// la misma camara y el resultado abre... en gris.
	out << "  \"bytes_per_frame\": " << measureBytesPerFrame(source) << ",\n";
	out << "  \"maker\": \"" << jsonEscape(sniffMaker(source)) << "\",\n";
	out << "  \"ftyp\": \"" << ftyp_ << "\",\n";
	out << "  \"tracks\": [\n";
	for (size_t i = 0; i < tracks_.size(); i++) {
		Track& t = tracks_[i];
		// fps explicito: no se puede derivar de la ficha, porque tras la reparacion las
		// duraciones van POR MUESTRA y 'constant_duration' vale -1
		double fps = 0;
		{
			int dur = t.constant_duration_ > 0 ? t.constant_duration_
			        : (!t.times_.empty() ? t.times_[0] : 0);
			if (dur > 0 && t.timescale_ > 0) fps = (double)t.timescale_ / dur;
		}
		out << "    {\"codec\": \"" << jsonEscapeBytes(t.codec_.name_) << "\""
		    << ", \"handler\": \"" << jsonEscapeBytes(t.handler_type_) << "\""
		    << ", \"timescale\": " << t.timescale_
		    << ", \"constant_duration\": " << t.constant_duration_
		    << ", \"fps\": " << fps
		    << ", \"samples\": " << t.getNumSamples();
		if (AVCodecParameters* cp = t.codec_.av_codec_params_) {
			if (cp->width > 0)  out << ", \"width\": " << cp->width;
			if (cp->height > 0) out << ", \"height\": " << cp->height;
			if (cp->sample_rate > 0) out << ", \"sample_rate\": " << cp->sample_rate;
			if (cp->bit_rate > 0) out << ", \"bit_rate\": " << cp->bit_rate;
		}
		out << "}" << (i + 1 < tracks_.size() ? "," : "") << "\n";
	}
	out << "  ]\n}\n";
	if (!writeWholeFile(path, out.str())) { logg(W, "no se pudo escribir ", path, "\n"); return; }
	logg(I, "metadatos del perfil: ", path, "\n");
}
