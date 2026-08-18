#include "profile.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "file.h"
#include "mp4.h"
#include "mp4meta.h"
#include "rsv.h"
#include "rsv_ts.h"
#include "track.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

using namespace std;
namespace fs = std::filesystem;

namespace {

// Lector JSON minimo, deliberadamente tonto: solo tiene que leer los ficheros que
// escribimos nosotros, que son planos y bien formados. No es un parser general y no
// pretende serlo — si algun dia los perfiles vienen de fuera, hay que cambiarlo por uno
// de verdad en vez de estirar este.
string jsonStr(const string& doc, const string& key, const string& def = "") {
	const string k = "\"" + key + "\"";
	size_t p = doc.find(k);
	if (p == string::npos) return def;
	p = doc.find(':', p + k.size());
	if (p == string::npos) return def;
	p = doc.find('"', p);
	if (p == string::npos) return def;
	string out;
	for (size_t i = p + 1; i < doc.size(); i++) {
		if (doc[i] == '\\' && i + 1 < doc.size()) { out += doc[i + 1]; i++; continue; }
		if (doc[i] == '"') break;
		out += doc[i];
	}
	return out;
}

double jsonNum(const string& doc, const string& key, double def = 0, size_t from = 0) {
	const string k = "\"" + key + "\"";
	size_t p = doc.find(k, from);
	if (p == string::npos) return def;
	p = doc.find(':', p + k.size());
	if (p == string::npos) return def;
	p++;
	while (p < doc.size() && (doc[p] == ' ' || doc[p] == '\t')) p++;
	size_t end = p;
	while (end < doc.size() && (isdigit((unsigned char)doc[end]) || doc[end] == '-' || doc[end] == '+' || doc[end] == '.' || doc[end] == 'e' || doc[end] == 'E')) end++;
	if (end == p) return def;
	try { return stod(doc.substr(p, end - p)); } catch (...) { return def; }
}

// jsonNum devuelve un double y las fichas las escribe CUALQUIERA: un '(int)' sobre un
// double fuera de rango es comportamiento indefinido, y en la practica da el valor mas
// negativo del tipo. Medido con una ficha hostil: width 1e30 -> -2147483648,
// profile_bytes 1e30 -> -9223372036854775808 (impreso como "-8796093022208 MB").
//
// Y la consecuencia no es cosmetica: la criba dura de resolucion de matchProfile es
// 'if (target.width > 0 && e.fp.width > 0)', asi que un width NEGATIVO se la salta — y esa
// criba es justo la que evita el caso de la pantalla gris (trampa 62). O sea que una ficha
// con un numero absurdo desactiva la proteccion en vez de descartarse.
//
// Se acota ademas con rangos de sentido comun: por debajo de eso, el valor no vale y es
// mejor un 0 (que simplemente no puntua) que un numero que miente.
int jsonInt(const string& doc, const string& key, int lo, int hi, size_t from = 0) {
	const double v = jsonNum(doc, key, 0, from);
	if (!(v == v)) return 0;                       // NaN
	if (v < (double)lo || v > (double)hi) return 0;
	return (int)v;
}

off_t jsonOff(const string& doc, const string& key, size_t from = 0) {
	const double v = jsonNum(doc, key, 0, from);
	if (!(v == v)) return 0;
	if (v < 0 || v > 9.0e18) return 0;
	return (off_t)v;
}

// El nombre del codec del contenedor -> familia comparable
string codecFamily(const string& name) {
	if (name == "hvc1" || name == "hev1" || name == "hevc") return "hevc";
	if (name == "avc1" || name == "avc3" || name == "h264") return "h264";
	return name;
}

// Marcas de ftyp que NO identifican nada porque las usa medio mundo. 'qt  ' entra aqui,
// y costo verlo: es QuickTime, y lo escriben Canon, Apple y cualquier cosa que pase por
// un editor. Tratarla como distintiva hacia que 440 candidatos empataran a 15 puntos y la
// eleccion automatica devolviera cinco cualesquiera con cara de haber decidido algo.
bool isGenericBrand(const string& b) {
	return b.empty() || b == "isom" || b == "mp42" || b == "mp41" || b == "iso2" ||
	       b == "avc1" || b == "qt  " || b == "M4V " || b == "3gp4";
}

// Indice del censo escrito en el nombre por '-extract' ("..._c0876_...") o -1.
//
// Vale como senal de verdad: los ficheros contiguos EN EL DISCO son casi siempre de la
// misma camara y la misma sesion, porque se grabaron seguidos. Es la pista que se uso a
// mano para elegir la referencia de los dieciseis clips rotos del rescate real, y es
// gratis — ya esta en el nombre.
int censusIndexFromName(const string& path) {
	const string name = myBasename(path);
	size_t p = name.rfind("_c");
	while (p != string::npos) {
		if (p + 6 <= name.size()) {
			bool digits = true;
			for (int k = 2; k < 6; k++) if (!isdigit((unsigned char)name[p + k])) { digits = false; break; }
			if (digits) { try { return stoi(name.substr(p + 2, 4)); } catch (...) { return -1; } }
		}
		if (p == 0) break;
		p = name.rfind("_c", p - 1);
	}
	return -1;
}

bool isAudioCodec(const string& n) {
	return n == "mp4a" || n == "twos" || n == "sowt" || n == "lpcm" || n == "in24" ||
	       n == "in32" || n == "raw " || n == "ac-3" || n == "ec-3" || n == "alac" ||
	       n == "samr" || n == "aac";
}

// Cuenta marcadores de unidad de acceso (AUD) en un bloque. Se aceptan los cuatro
// sabores vistos de verdad: AVCC (longitud delante) y Annex-B (start code), para H.264 y
// para HEVC. Un AUD marca el principio de un fotograma, asi que contarlos da fotogramas
// sin necesidad de entender el flujo ni de tener indice.
// La CARGA del AUD tiene forma obligatoria y es lo que separa un marcador de verdad de
// una coincidencia: son 3 bits de primary_pic_type, luego el bit de parada a 1 y ceros.
// O sea (tipo << 5) | 0x10, y por tanto los cinco bits bajos valen SIEMPRE 0x10.
inline bool audPayloadOk(uchar b) { return (b & 0x1F) == 0x10; }

size_t countAudMarkers(const uchar* p, size_t len) {
	size_t n = 0;
	for (size_t i = 0; i + 7 <= len; i++) {
		if (p[i] || p[i + 1] || p[i + 2]) continue;      // los tres primeros son cero
		const uchar a = p[i + 3], b = p[i + 4];
		// Sin validar la carga esto contaba basura como fotogramas, y no poco: medido
		// sobre C2490 (Sony HEVC), en una ventana de 4 MB salian 48 supuestos AUD de
		// H.264 Annex-B —CERO de ellos con carga valida— frente a los 14 HEVC reales.
		// Resultado: 66 KB por fotograma declarados contra 305 KB reales, y con eso la
		// autocomprobacion gritaba "solo se recuperaron 432 de ~1994" sobre una
		// reparacion PERFECTA. Un aviso que salta siempre se aprende a ignorar, y
		// entonces ya no avisa del caso de verdad.
		if (a == 0x02 && b == 0x09) { if (audPayloadOk(p[i + 5])) n++; }        // H.264 AVCC
		else if (a == 0x01 && b == 0x09) { if (audPayloadOk(p[i + 5])) n++; }   // H.264 Annex-B
		// En HEVC la cabecera de NAL son DOS bytes (0x46 0x01), asi que la carga va en +6
		else if (a == 0x03 && b == 0x46) { if (audPayloadOk(p[i + 6])) n++; }   // HEVC AVCC
		else if (a == 0x01 && b == 0x46) { if (audPayloadOk(p[i + 6])) n++; }   // HEVC Annex-B
	}
	return n;
}

}  // namespace

off_t measureBytesPerFrameRange(const string& filename, off_t beg, off_t end) {
	const size_t WINDOW = 4 * 1024 * 1024;
	const size_t MIN_MARKERS = 12;
	if (end - beg < 1024 * 1024) return 0;
	FILE* f = my_open(filename.c_str(), "rb");
	if (!f) return 0;
	vector<uchar> buf(WINDOW);
	off_t result = 0;
	const double puntos[] = {0.25, 0.5, 0.75};
	for (double frac : puntos) {
		off_t start = beg + (off_t)((end - beg) * frac);
		if (end - start < 1024 * 1024) continue;
		if (fseeko(f, start, SEEK_SET) != 0) break;
		size_t cap = to_size_t(min<off_t>((off_t)WINDOW, end - start));
		size_t got = fread(buf.data(), 1, cap, f);
		if (got < 1024 * 1024) continue;
		size_t n = countAudMarkers(buf.data(), got);
		if (n >= MIN_MARKERS) { result = (off_t)(got / n); break; }
	}
	fclose(f);
	return result;
}

off_t measureBytesPerFrame(const string& filename) {
	// 4 MB por ventana, no 16: incluso el video mas pesado visto en el caso real (256 KB
	// por fotograma, 4K de reflex) deja 16 marcadores ahi. Con 16 MB, una eleccion
	// automatica de referencia sobre 120 candidatos tardaba 5 minutos leyendo 5,8 GB.
	const size_t WINDOW = 4 * 1024 * 1024;
	const size_t MIN_MARKERS = 12;   // menos que esto es ruido, no una medida

	// FILE* crudo y no FileRead, por lo mismo que readHeaderSignals: FileRead lee 15 MB
	// al construirse y otros 15 en cada posicionamiento, asi que una ventana de 4 MB
	// costaba 30. Aqui se lee exactamente lo que se pide.
	FILE* f = my_open(filename.c_str(), "rb");
	if (!f) return 0;
	off_t size = 0;
	if (fseeko(f, 0, SEEK_END) == 0) size = ftello(f);
	if (size < 256 * 1024) { fclose(f); return 0; }

	// Se muestrea a un cuarto, a la mitad y a tres cuartos, NUNCA solo al principio: ahi
	// suele haber ftyp+moov (Canon mete 256 KB de indice delante) o el primer trozo de
	// audio, y la cuenta saldria absurda.
	const double puntos[] = {0.25, 0.5, 0.75};
	vector<uchar> buf(WINDOW);
	off_t result = 0;
	for (double frac : puntos) {
		off_t start = (off_t)(size * frac);
		if (size - start < 1024 * 1024) continue;
		if (fseeko(f, start, SEEK_SET) != 0) break;
		size_t got = fread(buf.data(), 1, buf.size(), f);
		if (got < 1024 * 1024) continue;
		size_t n = countAudMarkers(buf.data(), got);
		if (n >= MIN_MARKERS) { result = (off_t)(got / n); break; }
	}
	fclose(f);
	return result;
}

string makerFromHeader(const string& head) {
	// El orden importa: primero las mas especificas. 'Canon' aparece tambien dentro de
	// ficheros de otras marcas que arrastran miniaturas o metadatos prestados.
	static const struct { const char* sig; const char* name; } firmas[] = {
		{"GoPro", "GoPro"}, {"GPRO", "GoPro"}, {"HERO", "GoPro"},
		{"DJI", "DJI"}, {"Xiaomi", "Xiaomi"}, {"insta360", "Insta360"},
		{"Canon", "Canon"}, {"NIKON", "Nikon"}, {"SONY", "Sony"}, {"Panasonic", "Panasonic"},
		{"Apple", "Apple"}, {"samsung", "Samsung"}, {"Android", "Android"},
		{nullptr, nullptr}
	};
	for (int i = 0; firmas[i].sig; i++)
		if (head.find(firmas[i].sig) != string::npos) return firmas[i].name;
	return "";
}

// Lee la cabecera una sola vez y devuelve marca del ftyp y fabricante. Importa: en un
// directorio de mil clips en un disco mecanico, abrir cada fichero DOS veces (una para la
// marca y otra para el fabricante) es el doble de posicionamientos de cabezal, y eso es
// lo que se paga, no los bytes.
bool readHeaderSignals(const string& path, string* brand, string* maker) {
	// OJO: aqui NO se usa FileRead. Su constructor lee 15 MB de golpe (file.cpp:59), asi
	// que "leer la cabecera" de 559 candidatos son 8,4 GB en vez de 35 MB — medido: 150 s
	// de los 159 que tardaba la eleccion automatica de referencia se iban en esto.
	FILE* f = my_open(path.c_str(), "rb");
	if (!f) return false;
	vector<uchar> head(64 * 1024);
	size_t want = fread(head.data(), 1, head.size(), f);
	fclose(f);
	if (want < 64) return false;
	string s((const char*)head.data(), want);
	if (brand) {
		brand->clear();
		if (want >= 12 && head[4] == 'f' && head[5] == 't' && head[6] == 'y' && head[7] == 'p')
			brand->assign((const char*)head.data() + 8, 4);
	}
	if (maker) *maker = makerFromHeader(s);
	return true;
}

string sniffMaker(const string& filename) {
	string maker;
	readHeaderSignals(filename, nullptr, &maker);
	return maker;
}

MediaFingerprint probeFingerprint(const string& filename) {
	MediaFingerprint fp;

	// --- 1. camino facil: el fichero conserva su indice ----------------------
	// Se acepta "unhealthy" a proposito: interesa sacar lo que haya, no repararlo.
	try {
		Mp4 m;
		g_mp4 = &m;
		mute();
		m.parseOk(filename, true);
		if (m.has_moov_) {
			fp.container = "iso-bmff";
			fp.brand = m.ftyp_;
			fp.from_moov = true;
			fp.how = "leido del moov";
			for (Track& t : m.tracks_) {
				const string& n = t.codec_.name_;
				AVCodecParameters* cp = t.codec_.av_codec_params_;
				if (t.handler_type_ == "vide" && fp.vcodec.empty()) {
					fp.vcodec = codecFamily(n);
					if (cp) { fp.width = cp->width; fp.height = cp->height; }
					int dur = t.constant_duration_ > 0 ? t.constant_duration_
					        : (!t.times_.empty() ? t.times_[0] : 0);
					if (dur > 0 && t.timescale_ > 0) fp.fps = (double)t.timescale_ / dur;
				} else if ((t.handler_type_ == "soun" || isAudioCodec(n)) && fp.acodec.empty()) {
					fp.acodec = n;
					if (cp && cp->sample_rate > 0) fp.sample_rate = cp->sample_rate;
					else if (t.timescale_ > 0) fp.sample_rate = t.timescale_;
				}
			}
		}
	} catch (...) {
		// sin moov o ilegible: se sigue por los datos
	}
	// El unmute que faltaba. El mute() de arriba no tenia pareja en NINGUN camino —ni el
	// normal ni el del catch—, asi que libav se quedaba mudo para el RESTO del proceso: una
	// funcion de diagnostico apagaba los avisos del decodificador de todo lo que viniera
	// despues. Se nota sobre todo en '-repair-auto', que llama a esto por cada candidato
	// antes de reparar de verdad.
	//
	// Aviso para quien venga: mute() NO silencia el logg del proyecto (la macro solo mira
	// g_log_mode, nunca g_muted), solo baja el nivel de libav y enciende una bandera que se
	// consulta en tres sitios de mp4.cpp. Silencia menos de lo que su nombre promete.
	unmute();
	g_mp4 = nullptr;

	// --- 2. firma del MODO de grabacion --------------------------------------
	// Vale con y sin moov, y es EL discriminador cuando dos perfiles coinciden en codec
	// y resolucion pero se grabaron en modos distintos: fue la causa raiz del audio
	// destrozado (ver BITACORA §6).
	try { fp.gop_bytes = measureFileGopBytes(filename); } catch (...) { fp.gop_bytes = 0; }
	// Firma del modo GENERAL, y firma de fabricante. Se calculan siempre, con moov o sin
	// el: son justo las dos senales que sobreviven cuando el indice se perdio.
	fp.bytes_per_frame = measureBytesPerFrame(filename);
	fp.maker = sniffMaker(filename);
	if (fp.gop_bytes > 0 && fp.container.empty()) {
		fp.container = "sony-rsv";
		fp.how = "balizas rtmd (sin moov)";
	}

	// --- 3. sin indice: olfatear los datos -----------------------------------
	if (!fp.from_moov) {
		// El 'ftyp' esta en el byte 0 y sobrevive aunque el moov se pierda. Su marca no
		// es gran cosa en general ('isom' lo usa medio mundo), pero algunas identifican
		// familia de camara directamente — 'XAVC' es Sony.
		try {
			FileRead f(filename);
			if (f.length() > 16) {
				f.seek(0);
				const uchar* h = f.getPtr(12);
				if (h && h[4] == 'f' && h[5] == 't' && h[6] == 'y' && h[7] == 'p') {
					fp.container = "iso-bmff";
					fp.brand.assign((const char*)h + 8, 4);
					fp.how = ss("ftyp '", fp.brand, "' (el moov se perdio)");
				}
			}
		} catch (...) {}

		// MPEG-TS?
		try {
			FileRead f(filename);
			size_t want = to_size_t(min<off_t>(f.length(), 4 * 1024 * 1024));
			if (want > 4096) {
				vector<uchar> head(want);
				f.seek(0);
				f.readChar((char*)head.data(), want);
				TsGrid grid = detectTsPacketSize(head.data(), head.size());
				if (grid.ok()) {
					fp.container = "mpeg-ts";
					fp.how = ss("reticula TS de ", grid.stride, " bytes");
				}
			}
		} catch (...) {}

		if (fp.vcodec.empty() || fp.width == 0) {
			RawVideoHint h;
			try { h = sniffRawVideoParams(filename); } catch (...) {}   // las otras sondas tambien tragan
			if (h.ok) {
				if (fp.vcodec.empty()) fp.vcodec = h.is_hevc ? "hevc" : "h264";
				if (h.width > 0) { fp.width = h.width; fp.height = h.height; }
				if (fp.container.empty()) fp.container = "iso-bmff";
				if (fp.how.empty() || !fp.from_moov)
					fp.how = ss("SPS encontrado en los datos (", h.sps_hits, " coincidencias)");
			}
		}
	}
	return fp;
}

void printFingerprint(const MediaFingerprint& fp, const string& label) {
	// OJO: cada logg() antepone su propio "Info: ", asi que una linea hay que componerla
	// ENTERA antes de imprimirla. Encadenando varios logg salia
	// "video : hevcInfo:   3840x2160Info:   23.976 fps" — ilegible, y ademas rompia al
	// que intenta leerlo (la GUI parsea esta salida para decir que formato detecto).
	logg(I, label, ":\n");
	logg(I, "  contenedor : ", fp.container.empty() ? "(desconocido)" : fp.container,
		fp.brand.empty() ? "" : ss(" (ftyp '", fp.brand, "')"), "\n");

	string v = fp.vcodec.empty() ? "(desconocido)" : fp.vcodec;
	if (fp.width > 0) v += ss("  ", fp.width, "x", fp.height);
	if (fp.fps > 0) v += ss("  ", fp.fps, " fps");
	logg(I, "  video      : ", v, "\n");

	string a = fp.acodec.empty() ? "(desconocido)" : fp.acodec;
	if (fp.sample_rate > 0) a += ss("  ", fp.sample_rate, " Hz");
	logg(I, "  audio      : ", a, "\n");

	if (fp.gop_bytes > 0) logg(I, "  modo (GOP) : ~", fp.gop_bytes / 1024, " KB por bloque\n");
	if (fp.bytes_per_frame > 0)
		logg(I, "  modo (peso): ~", fp.bytes_per_frame / 1024, " KB por fotograma\n");
	if (!fp.maker.empty()) logg(I, "  fabricante : ", fp.maker, " (firma en la cabecera)\n");
	logg(I, "  origen     : ", fp.how.empty() ? "(nada reconocible)" : fp.how, "\n");
}

vector<ProfileEntry> loadProfileLibrary(const string& dir) {
	vector<ProfileEntry> out;
	error_code ec;
	if (!fs::is_directory(fs::u8path(dir), ec)) {
		logg(W, "no es un directorio: ", dir, "\n");
		return out;
	}
	for (const auto& de : fs::directory_iterator(fs::u8path(dir), ec)) {
		if (ec) break;
		if (!de.is_regular_file()) continue;
		const string p = de.path().u8string();
		// sufijo sin distinguir mayusculas: en Windows "Perfil.PROFILE.JSON" es el
		// mismo fichero y antes quedaba invisible
		if (p.size() < 13) continue;
		string suffix = p.substr(p.size() - 13);
		for (auto& ch : suffix) ch = (char)tolower((unsigned char)ch);
		if (suffix != ".profile.json") continue;

		ProfileEntry e;
		e.json_path = p;
		e.name = de.path().filename().u8string();
		e.name = e.name.substr(0, e.name.size() - 13);

		// readWholeFile va por my_open (UTF-16 en Windows): con ifstream, una ruta con
		// tildes o enie fallaba el open y el diagnostico mentia ("ficha vacia" con la
		// ficha perfecta). Ahora ademas se distingue "no se pudo leer" de "vacia".
		string doc;
		if (!readWholeFile(p, doc)) { e.problem = "no se pudo leer la ficha"; out.push_back(e); continue; }
		if (doc.empty()) { e.problem = "ficha vacia"; out.push_back(e); continue; }

		e.fp.brand = jsonStr(doc, "ftyp");
		e.fp.container = "iso-bmff";
		e.fp.from_moov = true;
		e.bytes = jsonOff(doc, "profile_bytes");
		e.fp.gop_bytes = jsonOff(doc, "gop_bytes");
		e.fp.bytes_per_frame = jsonOff(doc, "bytes_per_frame");
		e.fp.maker = jsonStr(doc, "maker");

		// las pistas se listan una por linea; se recorre el array a mano
		size_t pos = doc.find("\"tracks\"");
		while (pos != string::npos) {
			pos = doc.find('{', pos);
			if (pos == string::npos) break;
			size_t end = doc.find('}', pos);
			if (end == string::npos) break;
			const string tr = doc.substr(pos, end - pos + 1);
			const string codec = jsonStr(tr, "codec");
			const string handler = jsonStr(tr, "handler");
			if (handler == "vide" && e.fp.vcodec.empty()) {
				e.fp.vcodec = codecFamily(codec);
				e.fp.width = jsonInt(tr, "width", 16, 16384);
				e.fp.height = jsonInt(tr, "height", 16, 16384);
				e.fp.fps = jsonNum(tr, "fps");
				if (e.fp.fps <= 0) {   // fichas antiguas sin el campo
					double ts = jsonNum(tr, "timescale"), cd = jsonNum(tr, "constant_duration");
					if (ts > 0 && cd > 0) e.fp.fps = ts / cd;
				}
			} else if ((handler == "soun" || isAudioCodec(codec)) && e.fp.acodec.empty()) {
				e.fp.acodec = codec;
				e.fp.sample_rate = jsonInt(tr, "sample_rate", 1, 768000);
			}
			pos = end + 1;
			if (doc.find('{', pos) == string::npos || doc.find(']', pos) < doc.find('{', pos)) break;
		}

		// el .MP4 hermano es el perfil de verdad; sin el la ficha no sirve de nada
		const string base = p.substr(0, p.size() - 5);   // quita ".json"
		for (const char* ext : {".MP4", ".mp4", ".MOV", ".mov"}) {
			const string cand = base + ext;
			if (FileRead::alreadyExists(cand)) { e.media_path = cand; break; }
		}
		if (e.media_path.empty()) e.problem = "falta el .MP4 hermano";
		else {
			e.usable = true;
			// fichas antiguas sin estos campos: se miden sobre la marcha, que es barato y
			// evita que una biblioteca vieja se quede sin las senales que mas discriminan
			if (e.fp.gop_bytes <= 0) {
				try { e.fp.gop_bytes = measureFileGopBytes(e.media_path); } catch (...) {}
			}
			if (e.fp.bytes_per_frame <= 0) e.fp.bytes_per_frame = measureBytesPerFrame(e.media_path);
			if (e.fp.maker.empty()) e.fp.maker = sniffMaker(e.media_path);
		}
		e.fp.how = "ficha del perfil";
		out.push_back(e);
	}
	sort(out.begin(), out.end(),
	     [](const ProfileEntry& a, const ProfileEntry& b) { return a.name < b.name; });
	return out;
}

// Puntuacion. La idea: el codec y la resolucion son CRIBAS (si no casan, el perfil es
// inservible y da igual lo demas); el modo de grabacion y el audio son AFINADO, que es
// lo que decide entre dos perfiles de la misma camara. Se puntua sobre 100 y se explica
// cada componente, para que el usuario pueda discutir la eleccion en vez de tragarsela.
int matchProfile(const vector<ProfileEntry>& lib, const MediaFingerprint& target,
                 bool explain, string* why) {
	// Cuantas senales utiles se sacaron del fichero roto. Si son CERO no hay nada que
	// puntuar: elegir "el que mas puntos saque" seria inventarse una respuesta. Pasa de
	// verdad, y por una razon estructural: en un MP4 'hvc1' los conjuntos de parametros
	// viven SOLO en el hvcC del moov, asi que un fichero sin moov no se puede identificar
	// por su video (se comprobo: cero start codes en los datos). Sony y MPEG-TS si se
	// identifican sin moov, porque sus balizas estan repartidas por todo el fichero.
	int signals = 0;
	if (!target.vcodec.empty()) signals++;
	if (target.width > 0) signals++;
	if (!target.acodec.empty()) signals++;
	if (target.gop_bytes > 0) signals++;
	if (target.bytes_per_frame > 0) signals++;
	if (!target.maker.empty()) signals++;
	// una marca de ftyp DISTINTIVA cuenta como senal; 'isom'/'mp42' los usa medio mundo
	// y no distinguen nada
	if (!target.brand.empty() && !isGenericBrand(target.brand)) signals++;
	if (signals == 0) {
		int only = -1, usable = 0;
		for (size_t i = 0; i < lib.size(); i++) if (lib[i].usable) { only = (int)i; usable++; }
		logg(W, "no se pudo identificar el fichero: sin moov y sin parametros en los datos\n");
		if (usable == 1) {
			logg(W, "la biblioteca solo tiene un perfil ('", lib[only].name,
				"'); se usa ese, pero NO esta comprobado que corresponda\n");
			if (why) *why = ss(lib[only].name, " (unico perfil disponible; sin verificar)");
			return only;
		}
		logg(I, "con ", usable, " perfiles no hay forma de elegir. Lo que ayudaria: reparar "
			"primero con '-mp4-carve' o indicar la referencia a mano\n");
		if (why) *why = "fichero no identificable";
		return -1;
	}

	struct Scored { int idx; double score; string detail; };
	vector<Scored> scored;

	for (size_t i = 0; i < lib.size(); i++) {
		const ProfileEntry& e = lib[i];
		if (!e.usable) continue;
		double score = 0;
		string det;

		// codec: criba dura
		if (!target.vcodec.empty() && !e.fp.vcodec.empty()) {
			if (target.vcodec != e.fp.vcodec) { det = "codec distinto"; scored.push_back({(int)i, -1, det}); continue; }
			score += 40; det += "codec+40 ";
		} else {
			score += 10; det += "codec? +10 ";   // desconocido: no premia, pero no mata
		}

		// resolucion: criba dura cuando se conoce en ambos lados
		if (target.width > 0 && e.fp.width > 0) {
			if (target.width == e.fp.width && target.height == e.fp.height) { score += 25; det += "res+25 "; }
			else { det = "resolucion distinta"; scored.push_back({(int)i, -1, det}); continue; }
		}

		// fps
		if (target.fps > 0 && e.fp.fps > 0) {
			double r = target.fps / e.fp.fps;
			if (r > 0.98 && r < 1.02) { score += 10; det += "fps+10 "; }
			else det += "fps~ ";
		}

		// audio
		if (!target.acodec.empty() && !e.fp.acodec.empty()) {
			if (target.acodec == e.fp.acodec) {
				score += 10; det += "audio+10 ";
				// la frecuencia solo suma si el codec ya casa: 48 kHz coincide en casi
				// todo, y premiarla con codecs distintos solo mete ruido
				if (target.sample_rate > 0 && target.sample_rate == e.fp.sample_rate) { score += 5; det += "sr+5 "; }
			} else det += "audio!= ";
		}

		// marca del ftyp: floja en general, decisiva cuando es propietaria ('XAVC')
		if (!target.brand.empty() && !e.fp.brand.empty() && target.brand == e.fp.brand) {
			bool distinctive = !isGenericBrand(target.brand);
			score += distinctive ? 15 : 3;
			det += distinctive ? ss("marca '", target.brand, "'+15 ") : "marca+3 ";
		}

		// MODO de grabacion: el desempate que importa de verdad entre perfiles de la
		// misma camara (ver BITACORA §6: una referencia de otro modo destroza el audio)
		if (target.gop_bytes > 0 && e.fp.gop_bytes > 0) {
			double r = (double)target.gop_bytes / (double)e.fp.gop_bytes;
			if (r < 1) r = 1 / r;
			if (r < 1.15)      { score += 20; det += ss("modo+20 (x", r, ") "); }
			else if (r < 1.5)  { score += 8;  det += ss("modo+8 (x", r, ") "); }
			else               { det += ss("modo lejano (x", r, ") "); }
		}

		// PESO POR FOTOGRAMA: criba DURA, y esta es la leccion cara. Una referencia de la
		// misma camara, el mismo firmware y la misma hora puede seguir siendo la
		// equivocada: GoPro y DJI graban un proxy de baja resolucion junto a cada toma.
		// Medido: 93 KB/f la version buena, 5,5 KB/f el proxy — un factor 17. Repararlo
		// con la referencia equivocada da un fichero que ABRE y sale todo gris, que es
		// peor que uno que no abre, porque parece que funciono.
		if (target.bytes_per_frame > 0 && e.fp.bytes_per_frame > 0) {
			double r = (double)target.bytes_per_frame / (double)e.fp.bytes_per_frame;
			if (r < 1) r = 1 / r;
			if (r > 2.5) {
				det = ss("peso por fotograma x", r, " (¿proxy de baja resolucion?)");
				scored.push_back({(int)i, -1, det});
				continue;
			}
			if (r < 1.3)      { score += 25; det += ss("peso+25 (x", r, ") "); }
			else if (r < 1.8) { score += 10; det += ss("peso+10 (x", r, ") "); }
			else              { det += ss("peso flojo (x", r, ") "); }
		}

		// Fabricante por firma en la cabecera: no distingue modos, pero descarta camaras
		// enteras cuando no hay nada mas.
		if (!target.maker.empty() && !e.fp.maker.empty()) {
			if (target.maker == e.fp.maker) { score += 12; det += ss("fabricante ", target.maker, "+12 "); }
			else { det = ss("otro fabricante (", e.fp.maker, ")"); scored.push_back({(int)i, -1, det}); continue; }
		}
		scored.push_back({(int)i, score, det});
	}

	sort(scored.begin(), scored.end(),
	     [](const Scored& a, const Scored& b) { return a.score > b.score; });

	if (explain) {
		logg(I, "candidatos (", scored.size(), "):\n");
		for (const auto& s : scored) {
			if (s.score < 0) logg(I, "  [descartado] ", lib[s.idx].name, ": ", s.detail, "\n");
			else logg(I, "  ", (int)s.score, " pts  ", lib[s.idx].name, "   ", s.detail, "\n");
		}
	}
	if (scored.empty() || scored[0].score < 30) {
		if (why) *why = "ningun perfil compatible";
		return -1;
	}
	if (why) *why = ss(lib[scored[0].idx].name, " (", (int)scored[0].score, " pts: ", scored[0].detail, ")");
	// un empate cerrado merece decirse: la eleccion no es obvia
	if (scored.size() > 1 && scored[1].score >= 0 && scored[0].score - scored[1].score < 10)
		logg(W, "empate cerrado con '", lib[scored[1].idx].name, "' (",
			(int)scored[1].score, " pts): si el resultado no convence, prueba con ese\n");
	return scored[0].idx;
}

void indexProfileLibrary(const string& dir) {
	auto lib = loadProfileLibrary(dir);
	if (lib.empty()) {
		logg(W, "no hay perfiles en ", dir, " (se buscan ficheros *.profile.json)\n");
		logg(I, "crea uno con: untrunc -profile-save <fichero_sano.mp4>\n");
		return;
	}
	logg(I, "biblioteca de perfiles en ", dir, ": ", lib.size(), " ficha(s)\n");
	for (const auto& e : lib) {
		if (!e.usable) { logg(W, "  [X] ", e.name, ": ", e.problem, "\n"); continue; }
		// la linea se compone ENTERA: cada logg antepone su "Info: " (misma trampa que
		// printFingerprint — la fila salia troceada con "Info:" en medio)
		string row = ss("  [", e.fp.vcodec, "] ", e.name, "  ", e.fp.width, "x", e.fp.height);
		if (e.fp.fps > 0) row += ss(" @", e.fp.fps, "fps");
		row += ss("  audio ", e.fp.acodec.empty() ? "?" : e.fp.acodec);
		if (e.fp.gop_bytes > 0) row += ss("  modo ~", e.fp.gop_bytes / 1024, "KB");
		if (e.fp.bytes_per_frame > 0) row += ss("  ~", e.fp.bytes_per_frame / 1024, "KB/f");
		if (!e.fp.maker.empty()) row += ss("  ", e.fp.maker);
		row += ss("  (", e.bytes >> 20, " MB)");
		logg(I, row, "\n");
	}

	const string out_path = dir + "/library.json";
	ostringstream out;   // se compone en memoria y se escribe por my_open (rutas con tildes)
	out << "{\n  \"kind\": \"untrunc profile library\",\n  \"profiles\": [\n";
	bool first = true;
	for (const auto& e : lib) {
		if (!e.usable) continue;
		if (!first) out << ",\n";
		first = false;
		out << "    {\"name\": \"" << jsonEscape(e.name) << "\", \"vcodec\": \"" << jsonEscapeBytes(e.fp.vcodec)
		    << "\", \"width\": " << e.fp.width << ", \"height\": " << e.fp.height
		    << ", \"fps\": " << e.fp.fps << ", \"acodec\": \"" << jsonEscapeBytes(e.fp.acodec)
		    << "\", \"sample_rate\": " << e.fp.sample_rate
		    << ", \"gop_bytes\": " << e.fp.gop_bytes
		    << ", \"bytes\": " << e.bytes << "}";
	}
	out << "\n  ]\n}\n";
	if (!writeWholeFile(out_path, out.str())) { logg(W, "no se pudo escribir ", out_path, "\n"); return; }
	logg(I, "indice: ", out_path, "\n");
}

// Decodificacion real. Comprobar un perfil mirando el moov NO basta: el perfil
// defectuoso de C2490 declaraba los 276 fotogramas correctos, con las duraciones
// correctas, y aun asi 11 de ellos no decodificaban ("Error splitting the input into NAL
// units"). Lo unico que lo detecta es decodificar de verdad.
int decodeCountFrames(const string& path, int* errors, int max_frames, double max_seconds,
                      vector<double>* err_secs) {
	if (errors) *errors = 0;
	const auto t0 = chrono::steady_clock::now();
	AVFormatContext* fmt = nullptr;
	if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return -1;
	if (avformat_find_stream_info(fmt, nullptr) < 0) { avformat_close_input(&fmt); return -1; }

	int vs = -1;
	for (unsigned i = 0; i < fmt->nb_streams; i++)
		if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) { vs = (int)i; break; }
	if (vs < 0) { avformat_close_input(&fmt); return -1; }

	const AVCodec* dec = avcodec_find_decoder(fmt->streams[vs]->codecpar->codec_id);
	AVCodecContext* ctx = dec ? avcodec_alloc_context3(dec) : nullptr;
	// Sin decirle la base de tiempos del flujo, 'best_effort_timestamp' sale SIEMPRE vacio y
	// los fotogramas rotos no saben decir en que segundo estan. Es un detalle de libav que no
	// da error: simplemente devuelve AV_NOPTS_VALUE y quien lo llame se cree que el fichero
	// no traia marcas de tiempo.
	if (ctx) ctx->pkt_timebase = fmt->streams[vs]->time_base;
	if (!ctx || avcodec_parameters_to_context(ctx, fmt->streams[vs]->codecpar) < 0 ||
	    avcodec_open2(ctx, dec, nullptr) < 0) {
		if (ctx) avcodec_free_context(&ctx);
		avformat_close_input(&fmt);
		return -1;
	}

	AVPacket* pkt = av_packet_alloc();
	AVFrame* frm = av_frame_alloc();
	int frames = 0, errs = 0;
	const double fps = av_q2d(fmt->streams[vs]->avg_frame_rate);
	const AVRational tb = fmt->streams[vs]->time_base;

	// Apunta EN QUE SEGUNDO cayo un fotograma roto. Tres intentos de mas preciso a mas
	// robusto, porque los dos primeros pueden venir vacios: a libav hay que declararle la
	// base de tiempos y aun asi no siempre rellena 'best_effort_timestamp'. El tercero
	// —contar fotogramas y dividir por los fps— no falla nunca.
	//
	// Va en una lambda porque hay TRES sitios que cuentan un error, y la primera version
	// solo apuntaba la posicion en dos de ellos. El resultado fue el peor posible para un
	// diagnostico: contaba "errores 5" y no decia ni uno solo donde, sin que nada fallara.
	auto note = [&](int64_t ts_a, int64_t ts_b) {
		if (!err_secs || err_secs->size() >= 32) return;
		const int64_t ts = (ts_a != AV_NOPTS_VALUE) ? ts_a : ts_b;
		if (ts != AV_NOPTS_VALUE) err_secs->push_back(ts * av_q2d(tb));
		else if (fps > 0) err_secs->push_back((double)frames / fps);
	};
	if (pkt && frm) {
		while (av_read_frame(fmt, pkt) >= 0) {
			if (pkt->stream_index == vs) {
				int ret = avcodec_send_packet(ctx, pkt);
				// EAGAIN NO ES UN ERROR DEL FICHERO. Significa que el decodificador tiene la
				// cola llena y hay que sacarle fotogramas antes de darle mas; contarlo como
				// error —y encima TIRAR el paquete, que es lo que hacia— seria inventar
				// fallos en ficheros sanos y perder fotogramas buenos. Es el uso correcto de
				// la API.
				//
				// HONESTIDAD SOBRE ESTO: se escribio sospechando que explicaba los "errores
				// 1-5" que salian en los clips reconstruidos, y NO era eso — las cifras
				// salieron identicas despues del cambio. Se deja porque es correcto, no
				// porque haya arreglado nada medible aqui.
				if (ret == AVERROR(EAGAIN)) {
					while (avcodec_receive_frame(ctx, frm) >= 0) {
						frames++;
						if (frm->decode_error_flags) { errs++; note(frm->best_effort_timestamp, frm->pts); }
						av_frame_unref(frm);
					}
					ret = avcodec_send_packet(ctx, pkt);
				}
				if (ret < 0) {
					errs++;
					// Un paquete que el decodificador ni siquiera acepta no llega a producir
					// fotograma, asi que aqui el sitio hay que sacarlo del PAQUETE. Sin esto
					// los errores mas graves —justo los que no dan imagen— eran los unicos
					// que se quedaban sin decir donde estaban.
					note(pkt->pts, AV_NOPTS_VALUE);
				}
				while (avcodec_receive_frame(ctx, frm) >= 0) {
					frames++;
					if (frm->decode_error_flags) {
						errs++;
						// DONDE falla, no solo cuantas veces. Un recuento sin sitio obliga a
						// mirarse el fichero entero para encontrar el fallo que te acaban de
						// describir por telefono; con el segundo se va directo. Se guardan
						// unos pocos: para saber en que tramo esta el destrozo sobran.
						note(frm->best_effort_timestamp, frm->pts);
					}
					av_frame_unref(frm);
				}
			}
			av_packet_unref(pkt);
			// Basta una MUESTRA: para saber si un fichero sale gris no hace falta
			// decodificar 4 GB. El corte por reloj es el importante — ver la cabecera.
			if (max_frames > 0 && frames >= max_frames) break;
			if (max_seconds > 0 &&
			    chrono::duration<double>(chrono::steady_clock::now() - t0).count() > max_seconds) break;
		}
		avcodec_send_packet(ctx, nullptr);
		while (avcodec_receive_frame(ctx, frm) >= 0) { frames++; av_frame_unref(frm); }
	}
	if (frm) av_frame_free(&frm);
	if (pkt) av_packet_free(&pkt);
	avcodec_free_context(&ctx);
	avformat_close_input(&fmt);
	if (errors) *errors = errs;
	return frames;
}

// --- Autoverificacion de una reparacion --------------------------------------------
//
// Dos preguntas, y las dos las puede contestar el programa solo:
//
//  1. "¿Salio todo?"  Se estima cuantos fotogramas HABIA en el fichero roto (tamano
//     entre peso por fotograma) y se compara con los que declara el resultado. En el
//     rescate real un clip Sony salio con 111 fotogramas de 1770 y el numero paso
//     desapercibido durante una hora; esta comprobacion lo habria gritado.
//
//  2. "¿Se ve?"  Se decodifica una MUESTRA del resultado. Un fichero puede abrir, tener
//     el numero correcto de fotogramas y ser una pantalla gris de punta a punta — paso
//     con un clip GoPro reparado con la referencia de otra resolucion, y lo descubrio el
//     usuario en VLC, no el programa. El decodificador ya lo estaba diciendo.
RepairCheck verifyRepairOutput(const string& out_path, const string& damaged, bool full) {
	RepairCheck c;

	// 1. cuantos fotogramas habia
	if (!damaged.empty()) {
		off_t bpf = measureBytesPerFrame(damaged);
		if (bpf > 0) {
			try {
				FileRead d(damaged);
				c.expected_frames = d.length() / bpf;
			} catch (...) {}
		}
	}

	// 2. cuantos declara el resultado (lectura ligera del moov, sin libavformat)
	try {
		FileRead o(out_path);
		MediaMeta m = readMediaMeta(o, 0, o.length());
		c.frames_declared = m.video_samples;
	} catch (...) {}

	// 3. cuantos decodifican de verdad. Muestra corta y con tope de reloj: el fallo que
	// esto caza —un fichero que abre y se ve gris— sale en TODOS los fotogramas, no en el
	// numero 300. Con la referencia equivocada fueron 400 errores de 400.
	mute();
	int errs = 0;
	// Con 'full' no hay tope: se decodifica el fichero entero. Es lo unico que ve el dano
	// que esta EN MEDIO — la muestra corta se lo salta por construccion.
	int dec = full ? decodeCountFrames(out_path, &errs, 0, 0, &c.error_secs)
	               : decodeCountFrames(out_path, &errs, 60, 4.0, &c.error_secs);
	unmute();
	c.opened = dec >= 0;
	c.frames_decoded = dec > 0 ? dec : 0;
	c.decode_errors = errs;
	c.decoded_all = full;

	// "el resultado" solo es cierto DESPUES de reparar. Cuando esto corre sobre un fichero
	// suelto ('-check ese-video.mov') no hay ningun resultado: hay un fichero que alguien
	// quiere mirar, y llamarlo "resultado" le hace creer que esta juzgando una reparacion
	// que nunca ocurrio. Es el mismo criterio que ya se aplicaba mas abajo al quitar el
	// "sospecha de referencia equivocada" cuando no hay referencia de la que sospechar.
	const string sujeto = damaged.empty() ? "este fichero" : "el resultado";

	// veredicto
	if (!c.opened) {
		c.verdict = sujeto + " NO se puede abrir";
		c.worrying = true;
	} else if (c.frames_decoded == 0) {
		c.verdict = "abre pero no decodifica ni un fotograma";
		c.worrying = true;
	} else if (c.decode_errors > c.frames_decoded / 10) {
		// El "sospecha de referencia equivocada" solo tiene sentido DESPUES de reparar.
		// Cuando esto corre sobre un fichero suelto ('-check') no hay ninguna referencia de
		// la que sospechar, y ese texto mandaba a buscar una causa que no existe. Lo que
		// dice el dato ahi es otra cosa: cuantos fotogramas del fichero estan rotos.
		if (damaged.empty())
			c.verdict = ss("decodifica con errores: ", c.decode_errors, " fotogramas rotos de ",
				c.frames_decoded, " leidos");
		else
			c.verdict = ss("decodifica con errores (", c.decode_errors, " en ", c.frames_decoded,
				" fotogramas): sospecha de referencia equivocada");
		c.worrying = true;
	} else if (c.expected_frames > 0 && c.frames_declared > 0 &&
	           c.frames_declared < c.expected_frames * 3 / 4) {
		c.verdict = ss("solo se recuperaron ", c.frames_declared, " de ~", c.expected_frames,
			" fotogramas que habia");
		c.worrying = true;
	} else {
		c.verdict = sujeto + " abre y decodifica limpio";
	}
	return c;
}

void printRepairCheck(const RepairCheck& c) {
	// La linea se compone entera: cada logg antepone su "Info: " (misma trampa que
	// printFingerprint).
	string s = "comprobacion: ";
	if (c.expected_frames > 0) s += ss(c.frames_declared, " fotogramas de ~", c.expected_frames, " que habia; ");
	// Se DICE que no se pudo estimar, en vez de callar la mitad de la comprobacion. Pasa
	// de verdad: si el flujo no lleva suficientes marcadores de fotograma en la ventana
	// muestreada no hay con que comparar, y una comprobacion a medias que no se anuncia
	// se lee como una comprobacion completa.
	else if (c.frames_declared > 0) s += ss(c.frames_declared, " fotogramas (no se pudo estimar cuantos habia); ");
	// "(muestra)" solo si de verdad fue una muestra. Se deducia de "60 o mas fotogramas",
	// asi que '-check-full' anunciaba como MUESTRA una pasada completa: "decodificados
	// 4447+ (muestra)" sobre un fichero de 4.447 fotogramas leidos enteros. Etiquetar de
	// provisional un dato firme es el error simetrico de la trampa 88, y hace desconfiar
	// justo de la comprobacion que costo minutos.
	s += ss("decodificados ", c.frames_decoded,
		(c.decoded_all ? " (el fichero ENTERO)" : (c.frames_decoded >= 60 ? "+ (muestra)" : "")),
		", errores ", c.decode_errors);
	logg(I, s, "\n");
	// Y DONDE, no solo cuantos. Con "errores 5" a secas hay que mirarse el fichero entero
	// para encontrarlos; con el segundo se va directo, y ademas se puede contrastar lo que
	// alguien VE con lo que el programa MIDE — que es justo lo que hacia falta cuando el
	// decodificador decia "limpio" y el ojo veia artefactos.
	if (!c.error_secs.empty()) {
		string w = "  fotogramas rotos en el segundo ";
		const size_t n = min(c.error_secs.size(), (size_t)8);
		for (size_t i = 0; i < n; i++) w += ss(i ? ", " : "", c.error_secs[i]);
		if (c.error_secs.size() > n) w += ss(" y ", (int)(c.error_secs.size() - n), " mas");
		logg(I, w, "\n");
	}
	if (c.worrying) {
		logg(W, "AVISO: ", c.verdict, "\n");
		logg(W, "  que probar: otra referencia (mira '-fingerprint' de las dos: el peso por "
		        "fotograma debe parecerse), o '-rsv-carve' si el fichero perdio el indice\n");
	} else {
		logg(I, c.verdict, "\n");
	}
}

// Intenta la reparacion EN SECO (sin escribir) con una referencia y devuelve cuantos
// fotogramas de video salen. -1 si ni siquiera pudo intentarlo.
//
// Es la unica prueba que no se puede falsear: da igual lo que digan las marcas y las
// huellas, si la referencia no vale no salen fotogramas. Es cara —lee el fichero roto
// entero— asi que solo se usa cuando la huella no ha sabido decidir.
static int trialRepairFrames(const string& ref, const string& broken) {
	// Guardar TRES banderas a mano no bastaba: parseOk enciende otras cinco segun la marca
	// del fichero (CAEP, XAVC), needDynStats pega g_use_chunk_stats por su cortocircuito y
	// Codec::twos_is_sowt es un static de clase. Con eso, el resultado de "la unica prueba
	// que no se puede falsear" dependia del ORDEN en que se probaran los candidatos — y las
	// banderas se filtraban despues a la reparacion de verdad.
	GlobalStateGuard guard;
	int frames = -1;
	try {
		g_dont_write = true;
		g_search_mdat = true;
		g_check_result = false;   // sin autocomprobacion: no hay fichero que comprobar
		Mp4 m;
		g_mp4 = &m;
		mute();
		// accept_unhealthy = true, y NO es un capricho: sin el, parseOk llama a
		// logg(ET,...) (mp4.cpp:186) cuando la referencia no tiene moov, y ET termina con
		// exit(1). exit NO es una excepcion, asi que el catch(...) de abajo ni se entera:
		// UN solo fichero sin moov en el directorio de sanos mataba '-ref-auto' y
		// '-repair-auto' enteros. Y la biblioteca real esta llena de ellos POR
		// CONSTRUCCION — la trampa 49 documenta que un fallo de escritura de '-extract'
		// deja el fichero a medias con su etiqueta correcta.
		m.parseOk(ref, true);
		if (!m.has_moov_) {
			// sin indice no ensena patrones: no sirve de referencia, pero se descarta
			// diciendolo en vez de tumbar el proceso
			unmute();
			g_mp4 = nullptr;

			return -1;
		}
		m.repair(broken);
		unmute();
		frames = 0;
		for (Track& t : m.tracks_)
			if (t.handler_type_ == "vide") frames = max(frames, (int)t.getNumSamples());
	} catch (...) {
		unmute();
	}
	g_mp4 = nullptr;



	return frames;
}

// --- Eleccion automatica de referencia ----------------------------------------------
vector<RefCandidate> rankReferences(const string& dir, const string& broken, int max_measure) {
	vector<RefCandidate> out;
	error_code ec;
	if (!fs::is_directory(fs::u8path(dir), ec)) {
		logg(W, "no es un directorio: ", dir, "\n");
		return out;
	}

	MediaFingerprint t = probeFingerprint(broken);
	printFingerprint(t, ss("huella del fichero roto (", myBasename(broken), ")"));
	if (t.bytes_per_frame <= 0 && t.gop_bytes <= 0 && t.maker.empty() && t.brand.empty()) {
		logg(W, "del fichero roto no se pudo sacar NINGUNA senal: elegir referencia seria "
		        "adivinar. Indicala a mano.\n");
		return out;
	}

	// Paso 1: criba con 64 KB por fichero. Barato incluso con mil candidatos.
	struct Cand { string path; string brand, maker; off_t bytes; int idx = -1; };
	vector<Cand> pass1;
	const int broken_idx = censusIndexFromName(broken);
	for (const auto& de : fs::directory_iterator(fs::u8path(dir), ec)) {
		if (ec) break;
		if (!de.is_regular_file()) continue;
		const string p = de.path().u8string();
		string ext = de.path().extension().u8string();
		for (auto& ch : ext) ch = (char)tolower((unsigned char)ch);
		if (ext != ".mp4" && ext != ".mov" && ext != ".m4v") continue;
		if (p == broken) continue;
		Cand c;
		c.path = p;
		c.bytes = (off_t)de.file_size();
		if (c.bytes < 1024 * 1024) continue;         // un perfil util pesa MB, no KB
		readHeaderSignals(p, &c.brand, &c.maker);    // una sola apertura por fichero
		c.idx = censusIndexFromName(p);
		// criba dura: fabricante distinto NO sirve de referencia
		if (!t.maker.empty() && !c.maker.empty() && t.maker != c.maker) continue;
		pass1.push_back(c);
	}
	logg(I, "candidatos tras la criba por fabricante/marca: ", pass1.size(), "\n");
	if (pass1.empty()) return out;

	// Se prefieren los que comparten marca de ftyp DISTINTIVA, y luego los mas grandes:
	// una referencia corta ensena menos patrones (medido: 12 MB -> 391 frames,
	// 48 MB -> 408, que es el resultado de la referencia completa de 108 MB).
	const bool t_brand_distinctive = !t.brand.empty() && !isGenericBrand(t.brand);
	// El orden decide QUE se mide, y medir cuesta. Primero los que coinciden en
	// fabricante (un fichero sin firma sobrevive a la criba, pero no es una pista);
	// luego los que comparten marca distintiva; a igualdad, los mas grandes, porque una
	// referencia corta ensena menos patrones. Sin este orden, con 234 supervivientes se
	// median 48 ficheros de varios GB sin firma antes de llegar a los 20 que si casaban:
	// 176 segundos para acabar eligiendo lo mismo.
	sort(pass1.begin(), pass1.end(), [&](const Cand& a, const Cand& b) {
		bool ma = !t.maker.empty() && a.maker == t.maker;
		bool mb = !t.maker.empty() && b.maker == t.maker;
		if (ma != mb) return ma;
		bool ba = t_brand_distinctive && a.brand == t.brand;
		bool bb = t_brand_distinctive && b.brand == t.brand;
		if (ba != bb) return ba;
		// VECINDAD en el disco: cuando las senales del contenido no distinguen —y con los
		// .MOV sin AUD no distinguen nada— esto es lo unico que queda, y es buena pista:
		// los clips contiguos se grabaron seguidos, con la misma camara y el mismo modo.
		if (broken_idx >= 0 && a.idx >= 0 && b.idx >= 0) {
			int da = abs(a.idx - broken_idx), db = abs(b.idx - broken_idx);
			if (da != db) return da < db;
		}
		return a.bytes > b.bytes;
	});
	if ((int)pass1.size() > max_measure) {
		logg(I, "se miden los ", max_measure, " mejores (de ", pass1.size(), "): medir el peso "
			"por fotograma cuesta lectura, y los descartados eran los menos parecidos\n");
		pass1.resize(max_measure);
	}

	// Paso 2: peso por fotograma. Es el que distingue el modo de grabacion, y sin el se
	// elige el proxy de baja resolucion de la misma camara (BITACORA trampa 62).
	for (const Cand& c : pass1) {
		RefCandidate r;
		r.path = c.path;
		double score = 0;
		string why;
		if (t_brand_distinctive && c.brand == t.brand) { score += 15; why += ss("marca ", c.brand, " "); }
		if (!t.maker.empty() && c.maker == t.maker) { score += 12; why += ss(c.maker, " "); }

		off_t bpf = measureBytesPerFrame(c.path);
		if (t.bytes_per_frame > 0 && bpf > 0) {
			double ratio = (double)t.bytes_per_frame / (double)bpf;
			if (ratio < 1) ratio = 1 / ratio;
			if (ratio > 2.5) continue;               // otro modo: no sirve, y engana
			if (ratio < 1.3)      { score += 40; why += ss("peso x", ratio, " "); }
			else if (ratio < 1.8) { score += 20; why += ss("peso x", ratio, " "); }
			else                  { score += 5;  why += ss("peso x", ratio, " "); }
		} else if (t.bytes_per_frame > 0 || bpf > 0) {
			why += "peso solo medible en un lado ";
		}

		if (t.gop_bytes > 0) {
			off_t g = 0;
			try { g = measureFileGopBytes(c.path); } catch (...) {}
			if (g > 0) {
				double ratio = (double)t.gop_bytes / (double)g;
				if (ratio < 1) ratio = 1 / ratio;
				if (ratio < 1.15) { score += 25; why += ss("modo rtmd x", ratio, " "); }
				else if (ratio < 1.5) { score += 10; why += ss("modo rtmd x", ratio, " "); }
			}
		}
		// Vecindad: pequena, porque es circunstancial (dos clips seguidos PUEDEN ser de
		// camaras distintas), pero decisiva cuando no hay nada mas.
		int cand_idx = censusIndexFromName(c.path);
		if (broken_idx >= 0 && cand_idx >= 0) {
			int d = abs(cand_idx - broken_idx);
			if (d <= 3)       { score += 12; why += ss("vecino d=", d, " "); }
			else if (d <= 12) { score += 5;  why += ss("cerca d=", d, " "); }
		}
		// Se conservan aunque no puntuen: con los .MOV sin AUD ninguna senal del
		// contenido sirve, y devolver "no hay candidatos" seria peor que dejar que la
		// prueba de reparacion decida. Un 0 aqui no dice "no vale", dice "no se sabe".
		r.score = score;
		r.why = why;
		out.push_back(r);
		if (score <= 0) continue;
		// Con cinco candidatos comparables al mejor ya hay de sobra: se repara con el
		// primero y quedan cuatro de repuesto si la autoverificacion protesta. Seguir
		// midiendo es leer gigas para ordenar una cola que nadie va a usar.
		//
		// El umbral es RELATIVO al mejor visto, no un numero fijo: con un fijo de 55 esto
		// no disparaba nunca en el caso real (los buenos sacaban 47 porque el fichero
		// roto estaba danado y su peso por fotograma salia inflado) y se median los 48.
		double best = 0;
		for (const auto& x : out) best = max(best, x.score);
		int strong = 0;
		for (const auto& x : out) if (x.score >= best * 0.85) strong++;
		if (strong >= 5) {
			logg(I, "cinco candidatos comparables al mejor: se deja de medir\n");
			break;
		}
	}

	sort(out.begin(), out.end(),
	     [](const RefCandidate& a, const RefCandidate& b) { return a.score > b.score; });
	if (out.size() > 8) out.resize(8);

	// --- Paso 3: si la huella no ha sabido decidir, PROBAR ---------------------------
	//
	// Hay familias enteras donde la huella se queda muda: los .MOV sin AUD no dan peso
	// por fotograma, y si ademas la marca del ftyp es generica ('qt  ') todos los
	// candidatos empatan. Devolver ese empate como si fuera una eleccion es fingir. Lo
	// que si funciona es intentar la reparacion en seco con cada uno y contar los
	// fotogramas que salen: es exactamente lo que se hizo a mano en el rescate real, y
	// separo 323 fotogramas (referencia buena) de 30 (referencia mala) sin ambiguedad.
	//
	// Cuesta leer el fichero roto una vez por candidato, asi que solo se hace cuando hace
	// falta y con los cuatro primeros.
	bool tied = out.size() > 1 && (out[0].score - out.back().score) < 1.0;
	bool weak = out.empty() || out[0].score < 30;
	if ((tied || weak) && out.size() > 1) {
		logg(I, "la huella no distingue (", (weak ? "senales debiles" : "empate"),
			"): se prueba la reparacion en seco\n");
		// Se prueba de cuatro en cuatro y se ESCALA si ninguna saca fotogramas. Rendirse
		// a los cuatro seria dejarse material: en el caso real, la referencia que funciono
		// para un clip estaba en la posicion 1 y para otro no aparecio hasta la 6. Cada
		// tanda cuesta leer el fichero roto, asi que tampoco se prueban las cuarenta.
		const size_t LOTE = 4, MAX_PRUEBAS = 12;
		size_t probados = 0;
		bool alguno = false;
		while (probados < out.size() && probados < MAX_PRUEBAS) {
			size_t hasta = min(probados + LOTE, min(out.size(), MAX_PRUEBAS));
			for (size_t i = probados; i < hasta; i++) {
				int frames = trialRepairFrames(out[i].path, broken);
				out[i].score += frames > 1 ? 100.0 + frames : 0.0;
				out[i].why += ss("prueba ", (frames >= 0 ? to_string(frames) : string("fallo")), " fotogramas ");
				logg(I, "  ", myBasename(out[i].path), " -> ",
					(frames >= 0 ? ss(frames, " fotogramas") : string("no pudo")), "\n");
				if (frames > 1) alguno = true;
			}
			probados = hasta;
			if (alguno) break;
			if (probados < min(out.size(), MAX_PRUEBAS))
				logg(I, "  ninguna saco fotogramas; se amplia la busqueda\n");
		}
		sort(out.begin(), out.end(),
		     [](const RefCandidate& a, const RefCandidate& b) { return a.score > b.score; });
		if (out[0].score < 100) {
			logg(W, "NINGUN candidato saco fotogramas. O el fichero no es video, o su camara "
			        "no escribe marcadores de fotograma (los .MOV de Canon no) y este motor "
			        "todavia no sabe trocearla.\n");
		}
	}
	return out;
}
