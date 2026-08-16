#include "extract.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>

#include "file.h"
#include "mp4carve.h"
#include "mp4meta.h"

using namespace std;
namespace fs = std::filesystem;

namespace {

// --- lectura del censo -----------------------------------------------------------
//
// El .mp4map.json lo escribe mp4ScanImage() con un clip por linea, asi que no hace
// falta un parser de JSON de verdad: basta con buscar cada clave. Se lee el censo YA
// HECHO en vez de re-escanear porque escanear 599 GB son horas, y el censo no cambia.

bool jsonNum(const string& line, const string& key, long long* out) {
	string k = "\"" + key + "\":";
	size_t p = line.find(k);
	if (p == string::npos) return false;
	p += k.size();
	while (p < line.size() && line[p] == ' ') p++;
	bool neg = p < line.size() && line[p] == '-';
	if (neg) p++;
	if (p >= line.size() || !isdigit((unsigned char)line[p])) return false;
	long long v = 0;
	while (p < line.size() && isdigit((unsigned char)line[p])) v = v * 10 + (line[p++] - '0');
	*out = neg ? -v : v;
	return true;
}

bool jsonStr(const string& line, const string& key, string* out) {
	string k = "\"" + key + "\":";
	size_t p = line.find(k);
	if (p == string::npos) return false;
	p = line.find('"', p + k.size());
	if (p == string::npos) return false;
	size_t q = line.find('"', p + 1);
	if (q == string::npos) return false;
	*out = line.substr(p + 1, q - p - 1);
	return true;
}

bool jsonBool(const string& line, const string& key) {
	string k = "\"" + key + "\": true";
	return line.find(k) != string::npos;
}

struct CensusClip {
	int index = 0;
	off_t off = 0, end = 0, bytes = 0;
	string brand, note;
	bool has_moov = false, truncated = false, rooted_at_mdat = false;
	off_t gap_bytes = 0;
};

// Parte un texto en lineas SIN usar streams. Aguanta \n y \r\n, y devuelve tambien la
// ultima linea aunque no acabe en salto — un mapa de clonado interrumpido a mitad de
// escritura termina asi, y perder esa linea seria perder el ultimo tramo del disco.
vector<string> splitLines(const string& s) {
	vector<string> out;
	size_t a = 0;
	while (a <= s.size()) {
		size_t b = s.find('\n', a);
		if (b == string::npos) {
			if (a < s.size()) out.push_back(s.substr(a));
			break;
		}
		size_t end = b;
		if (end > a && s[end - 1] == '\r') end--;
		out.push_back(s.substr(a, end - a));
		a = b + 1;
	}
	return out;
}

vector<CensusClip> readCensus(const string& path, off_t* image_bytes) {
	vector<CensusClip> out;
	// readWholeFile y no ifstream: en Windows los streams de MinGW abren con el fopen
	// ESTRECHO y una ruta con tilde o eñe falla en silencio. Es la trampa 51, ya arreglada
	// en el resto del proyecto y reintroducida aqui. Medido: con el MISMO censo byte a
	// byte, 'imagen.img' leia 1 clip y 'imagén.img' respondia "no se pudo leer el censo".
	string doc;
	if (!readWholeFile(path, doc)) return out;
	for (const string& line : splitLines(doc)) {
		long long v = 0;
		if (image_bytes && jsonNum(line, "image_bytes", &v)) *image_bytes = (off_t)v;
		if (line.find("\"index\":") == string::npos || line.find("\"off\":") == string::npos) continue;
		CensusClip c;
		if (!jsonNum(line, "index", &v)) continue;  c.index = (int)v;
		if (!jsonNum(line, "off", &v)) continue;    c.off = (off_t)v;
		if (!jsonNum(line, "end", &v)) continue;    c.end = (off_t)v;
		if (jsonNum(line, "bytes", &v)) c.bytes = (off_t)v; else c.bytes = c.end - c.off;
		if (jsonNum(line, "gap_bytes", &v)) c.gap_bytes = (off_t)v;
		jsonStr(line, "brand", &c.brand);
		jsonStr(line, "note", &c.note);
		c.has_moov = jsonBool(line, "has_moov");
		c.truncated = jsonBool(line, "truncated");
		c.rooted_at_mdat = jsonBool(line, "rooted_at_mdat");
		out.push_back(c);
	}
	return out;
}

// --- mapa del clonado ------------------------------------------------------------
//
// Formato de clonar.ps1: "<offset_en_el_disco> <tamano> <estado>", con estados
// '+' leido bien, '-' fallo, '?' pendiente, 'z' salio todo ceros (sospechoso).
// Todo lo que no sea '+' cuenta como ilegible: '?' porque nunca se leyo y 'z' porque
// un disco moribundo devuelve ceros en vez de un error (nos paso: el primer GB clonado
// salio vacio y parecia correcto).

struct BadRange { off_t beg, end; };

vector<BadRange> readDamageMap(const string& path, off_t* origin_io) {
	vector<BadRange> bad;
	string doc;
	if (!readWholeFile(path, doc)) return bad;   // trampa 51: nunca por stream estrecho
	off_t min_off = -1;
	vector<pair<off_t, off_t>> raw;
	for (const string& line : splitLines(doc)) {
		long long a = 0, b = 0;
		char st = 0;
		if (sscanf(line.c_str(), "%lld %lld %c", &a, &b, &st) != 3) continue;
		if (min_off < 0 || (off_t)a < min_off) min_off = (off_t)a;
		if (st == '+') continue;
		raw.push_back({(off_t)a, (off_t)a + (off_t)b});
	}
	off_t origin = (*origin_io >= 0) ? *origin_io : (min_off > 0 ? min_off : 0);
	*origin_io = origin;

	for (auto& r : raw) bad.push_back({r.first - origin, r.second - origin});
	sort(bad.begin(), bad.end(), [](const BadRange& a, const BadRange& b) { return a.beg < b.beg; });
	// fundir los contiguos: el mapa los escribe bloque a bloque y sin esto la busqueda
	// binaria tendria que recorrer miles de tramos pegados
	vector<BadRange> merged;
	for (auto& r : bad) {
		if (!merged.empty() && r.beg <= merged.back().end) merged.back().end = max(merged.back().end, r.end);
		else merged.push_back(r);
	}
	return merged;
}

off_t badBytesIn(const vector<BadRange>& bad, off_t beg, off_t end) {
	if (bad.empty() || end <= beg) return 0;
	// primer tramo que puede solapar: el ultimo cuyo comienzo sea < end
	auto it = lower_bound(bad.begin(), bad.end(), beg,
	                      [](const BadRange& r, off_t v) { return r.end <= v; });
	off_t total = 0;
	for (; it != bad.end() && it->beg < end; ++it)
		total += min(end, it->end) - max(beg, it->beg);
	return total;
}

// --- nombres ---------------------------------------------------------------------

string idxTag(int i) {
	char buf[16];
	snprintf(buf, sizeof(buf), "c%04d", i);
	return string(buf);
}

// El porcentaje va al NOMBRE DEL FICHERO, asi que no puede llevar caracteres que las
// herramientas interpreten. Nada de '%' (cmd.exe lo usa para variables) y nada de
// corchetes: PowerShell trata '[' y ']' en -Path como CLASES DE CARACTERES, asi que un
// 'Remove-Item "...[incompleto].MP4"' no borra nada y no da error. Se descubrio a la
// mala intentando limpiar tres extracciones a medias.
string pctText(off_t bad, off_t total) {
	if (total <= 0) return "0pct";
	double p = 100.0 * (double)bad / (double)total;
	char buf[24];
	// por debajo del 1% un entero mentiria (redondea a 0 o infla a 1): un decimal
	snprintf(buf, sizeof(buf), p < 1.0 ? "%.1fpct" : "%.0fpct", p);
	return string(buf);
}

struct Verdict {
	string tag;        // sufijo para el nombre, vacio si esta limpio
	string word;       // para el informe
	bool needs_repair = false;
};

Verdict judge(const CensusClip& c, off_t bad, off_t denom) {
	bool structure_ok = c.has_moov && !c.truncated && !c.rooted_at_mdat && c.gap_bytes == 0;
	Verdict v;
	// El sospechoso se dice EN EL NOMBRE. Llamarlo "incompleto" como a los demas invita a
	// intentar repararlo, que es justo lo que costo horas en el caso real.
	if (c.note.find("SOSPECHOSO") != string::npos) {
		v.word = "sospechoso";
		v.tag = "_sospechoso";
		v.needs_repair = true;
		return v;
	}
	if (structure_ok && bad == 0) { v.word = "limpio"; return v; }
	if (structure_ok)             { v.word = "con huecos"; v.tag = "_huecos-" + pctText(bad, denom); return v; }
	v.needs_repair = true;
	if (bad == 0) { v.word = "estructura incompleta"; v.tag = "_incompleto"; return v; }
	v.word = "DANADO";
	v.tag = "_DANADO-" + pctText(bad, denom);
	return v;
}

string buildName(const CensusClip& c, const MediaMeta& m, const Verdict& v) {
	string n = m.when.empty() ? "sin-fecha" : m.when;
	string cam = m.cameraLabel();
	if (!cam.empty()) n += "_" + cam;
	if (m.width > 0 && m.height > 0) n += "_" + to_string(m.width) + "x" + to_string(m.height);
	n += "_" + idxTag(c.index);
	n += v.tag;
	n += m.extension();
	return n;
}

// --- espacio ---------------------------------------------------------------------

off_t freeBytes(const string& dir) {
	std::error_code ec;
	auto s = fs::space(fs::u8path(dir), ec);
	if (ec) return 0;
	return (off_t)s.available;
}

// Un fichero de la biblioteca lleva su indice del censo en el nombre ("..._c0876_...").
// Devuelve "cNNNN" o vacio.
//
// OJO con los ACOMPANANTES: junto a cada video quedan ficheros auxiliares con el MISMO
// nombre mas un sufijo — '.clipmap.json' de '-rsv-scan', '.report.json' de la
// reparacion... y llevan la misma etiqueta. Sin filtrarlos, un .json de 0 bytes tapa a su
// MP4 de 192 MB y la comprobacion lo declara TRUNCADO. Lo destapo la primera corrida
// sobre la biblioteca real; con el banco sintetico no podia salir, porque ahi no hay
// acompanantes.
string libraryTag(const fs::path& p) {
	string ext = p.extension().string();
	for (auto& ch : ext) ch = (char)tolower((unsigned char)ch);
	if (ext == ".json" || ext == ".csv" || ext == ".txt" || ext == ".log" ||
	    ext == ".xml" || ext == ".md" || ext == ".bak") return "";
	const string name = p.filename().string();
	size_t q = name.find("_c");
	while (q != string::npos) {
		// Se leen TODOS los digitos, no cinco caracteres fijos. idxTag escribe "c%04d",
		// que son CUATRO MINIMO, no cuatro exactos: a partir del clip 10000 escribe
		// "c10000" y un substr(.,5) devolvia "c1000", que no casa nunca. El sintoma seria
		// '-verify' diciendo FALTA sobre ficheros que estan, y —peor— la reanudacion de
		// '-extract' sin reconocerlos y volviendo a extraer 2 GB que ya estaban bien.
		// Para 0..9999 el resultado es identico al de antes, asi que no cambia ningun
		// nombre existente.
		size_t d = q + 2;
		while (d < name.size() && isdigit((unsigned char)name[d])) d++;
		if (d - (q + 2) >= 4) return name.substr(q + 1, d - (q + 1));
		q = name.find("_c", q + 1);
	}
	return "";
}

string csvQuote(const string& s) {
	string r = "\"";
	for (char c : s) { if (c == '"') r += "\"\""; else r += c; }
	r += "\"";
	return r;
}

}  // namespace

int extractLibrary(const string& image, const ExtractOpts& opts) {
	// --- censo --------------------------------------------------------------------
	const string census_path = image + ".mp4map.json";
	off_t image_bytes = 0;
	vector<CensusClip> clips = readCensus(census_path, &image_bytes);
	if (clips.empty()) {
		logg(E, "no se pudo leer el censo ", census_path, "\n");
		logg(I, "genera el censo primero:  untrunc -mp4-scan ", image, "\n");
		return 1;
	}
	logg(I, "censo: ", clips.size(), " clips leidos de ", census_path, "\n");

	// --- mapa del clonado (opcional) ----------------------------------------------
	string map_path = opts.damage_map;
	if (map_path.empty()) {
		string guess = image + ".mapa.txt";
		if (FileRead::alreadyExists(guess)) map_path = guess;
	}
	vector<BadRange> bad;
	off_t origin = opts.map_origin;
	if (!map_path.empty()) {
		bad = readDamageMap(map_path, &origin);
		off_t bad_total = 0;
		for (auto& r : bad) bad_total += r.end - r.beg;
		logg(I, "mapa del clonado: ", map_path, "\n");
		logg(I, "  origen de la imagen en el disco: ", origin, " bytes (",
		     origin / (1024 * 1024), " MB); ", bad.size(), " tramos ilegibles, ",
		     bad_total / (1024 * 1024), " MB\n");
	} else {
		logg(W, "sin mapa del clonado: no se podra medir el dano REAL de cada video\n");
		logg(W, "  (el censo solo comprueba la estructura; un video puede tener el moov "
		        "intacto y estar agujereado por dentro)\n");
	}

	// --- destinos -----------------------------------------------------------------
	vector<string> dests = opts.dests;
	if (dests.empty()) {
		logg(E, "hace falta al menos un destino: -dst <dir>\n");
		return 1;
	}
	for (const string& d : dests) {
		std::error_code ec;
		fs::create_directories(fs::u8path(d), ec);
		if (!isdir(d)) { logg(E, "el destino no existe y no se pudo crear: ", d, "\n"); return 1; }
	}

	// --- cuentas antes de tocar nada ----------------------------------------------
	off_t want_bytes = 0;
	int want_count = 0;
	for (const auto& c : clips) {
		if (!opts.only.empty() && !opts.only.count(c.index)) continue;
		want_bytes += c.bytes;
		want_count++;
	}
	off_t usable = 0;
	logg(I, "\n=== espacio ===\n");
	for (const string& d : dests) {
		off_t f = freeBytes(d);
		off_t u = max<off_t>(0, f - opts.reserve_bytes);
		usable += u;
		logg(I, "  ", d, ": ", f / (1024 * 1024 * 1024), " GB libres -> ",
		     u / (1024 * 1024 * 1024), " GB utilizables (reserva ",
		     opts.reserve_bytes / (1024 * 1024 * 1024), " GB)\n");
	}
	logg(I, "  a extraer: ", want_count, " clips, ", want_bytes / (1024 * 1024 * 1024), " GB\n");
	if (usable < want_bytes) {
		logg(W, "  FALTAN ", (want_bytes - usable) / (1024 * 1024 * 1024),
		     " GB. Se extraera lo que quepa y al final se dira que falto;\n");
		logg(W, "  anade otro destino con '-dst-more <dir>' y vuelve a lanzarlo: lo ya "
		        "extraido se salta solo.\n");
	}

	// --- lo ya extraido (reanudacion) ---------------------------------------------
	// La clave es la etiqueta 'cNNNN' del nombre, no el nombre entero: el sufijo de dano
	// puede cambiar si se relee el disco y se rehace el mapa, y aun asi el fichero
	// extraido sigue siendo el mismo rango de bytes.
	map<string, off_t> already;
	{
		// Cada destino puede tener su propio 'para-reparar/', porque los rotos van al
		// destino que tenga hueco igual que los sanos.
		vector<string> scan = dests;
		for (const string& d : dests) { scan.push_back(d + "/para-reparar"); scan.push_back(d + "/sospechosos"); }
		for (const string& d : scan) {
			std::error_code ec;
			if (!fs::exists(fs::u8path(d), ec)) continue;
			for (const auto& e : fs::directory_iterator(fs::u8path(d), ec)) {
				if (ec) break;
				if (!e.is_regular_file()) continue;
				string tag = libraryTag(e.path());
				if (tag.empty()) continue;
				// Si dos ficheros comparten etiqueta, manda el MAYOR: el pequeno sera un
				// acompanante o un resto a medias, nunca el video bueno.
				off_t sz = (off_t)e.file_size();
				auto it = already.find(tag);
				if (it == already.end() || sz > it->second) already[tag] = sz;
			}
		}
	}
	if (!already.empty()) logg(I, "reanudacion: ya hay ", already.size(), " clips extraidos en el destino\n");

	// --- extraccion ---------------------------------------------------------------
	FileRead img(image);
	if (image_bytes == 0) image_bytes = img.length();

	// Se compone en memoria y se escribe al final con writeWholeFile (trampa 51: un
	// ofstream sobre una ruta con tilde falla en silencio y el informe no aparece).
	// Son ~200 KB para 1015 clips: no hay razon para complicarlo.
	ostringstream csv;
	if (csv) {
		// Decimales con PUNTO a proposito: en cultura espanola una coma decimal hace que
		// al releer el CSV "3,910.2" se convierta en 39102 (nos paso con estado-videos.csv).
		csv << "indice,offset,bytes,MB,fecha,origen_fecha,camara,resolucion,vcodec,acodec,"
		       "segundos,muestras_video,marca_ftyp,MB_ilegible,pct_ilegible,MB_ilegible_bruto,MB_datos,"
		       "veredicto,fichero\n";
	}

	size_t dest_i = 0;
	int done = 0, skipped = 0, failed = 0, no_space = 0;
	off_t written = 0;
	int clean = 0, holes = 0, broken = 0, suspect = 0, rescued_by_payload = 0;

	for (const auto& c : clips) {
		if (!opts.only.empty() && !opts.only.count(c.index)) continue;

		MediaMeta m = readMediaMeta(img, c.off, c.end);
		if (m.brand.empty()) m.brand = c.brand;

		// Bytes ilegibles en TODO el rango del fichero...
		off_t bad_raw = badBytesIn(bad, c.off, c.end);
		// ...y los que caen donde de verdad hay muestras. La diferencia es relleno: el
		// 'mdat' que la camara sobredimensiono y dejo a cero. Sin esta distincion, en
		// el caso real cientos de videos sanos salian marcados "con huecos" porque el
		// clonador registro como sospechosos los megas de ceros previos al 'moov'.
		off_t bad_pay = bad_raw;
		off_t denom = c.bytes;
		if (m.payload_known && !c.rooted_at_mdat) {
			bad_pay = 0;
			for (const auto& r : m.payload) {
				off_t a = c.off + r.first, b = c.off + r.second;
				if (a < c.off) a = c.off;
				if (b > c.end) b = c.end;
				if (b > a) bad_pay += badBytesIn(bad, a, b);
			}
			denom = m.payload_bytes > 0 ? m.payload_bytes : c.bytes;
		}

		Verdict v = judge(c, bad_pay, denom);
		if (v.word == "limpio") clean++;
		else if (v.word == "con huecos") holes++;
		else if (v.word == "sospechoso") suspect++;
		else broken++;
		if (bad_raw > 0 && bad_pay == 0) rescued_by_payload++;

		string name = buildName(c, m, v);

		// Buscar un destino con hueco, empezando por el actual. Vale TAMBIEN para los
		// rotos: mandarlos siempre al primer destino sin mirar el espacio es una bomba
		// de relojeria — en el caso real eran 17 GB en un disco con 297 libres y colaba,
		// pero una biblioteca con la proporcion al reves llenaria el disco y las escrituras
		// fallarian una a una sin que el reparto entre destinos llegara a actuar.
		size_t tried = 0;
		while (tried < dests.size()) {
			off_t f = freeBytes(dests[dest_i]);
			if (f - c.bytes >= opts.reserve_bytes) break;
			logg(I, "destino ", dests[dest_i], " lleno (", f / (1024 * 1024 * 1024),
			     " GB libres); pasando al siguiente\n");
			dest_i = (dest_i + 1) % dests.size();
			tried++;
		}
		if (tried >= dests.size()) {
			logg(W, "clip ", c.index, " (", c.bytes / (1024 * 1024), " MB): SIN ESPACIO en ningun destino\n");
			no_space++;
			if (csv) csv << c.index << "," << c.off << "," << c.bytes << ","
			             << (c.bytes / (1024 * 1024)) << "," << csvQuote(m.when) << ","
			             << csvQuote(m.when_src) << "," << csvQuote(m.cameraLabel()) << ","
			             << m.width << "x" << m.height << "," << csvQuote(m.vcodec) << ","
			             << csvQuote(m.acodec) << "," << (long long)m.seconds << ","
			             << m.video_samples << "," << csvQuote(m.brand) << ","
			             << (bad_pay / (1024 * 1024)) << ","
			             << csvQuote(pctText(bad_pay, denom)) << "," << (bad_raw / (1024 * 1024))
			             << "," << (m.payload_bytes / (1024 * 1024)) << ","
			             << csvQuote(v.word) << "," << csvQuote("(sin espacio)") << "\n";
			continue;
		}
		string dir = dests[dest_i];
		if (v.needs_repair) {
			// Los sospechosos van APARTE de los reparables. Mezclarlos hace perder el
			// tiempo: en el caso real, 5 de los 16 "rotos" no eran ficheros sino la
			// palabra 'mdat' salida por azar, y se intentaron reparar durante horas.
			dir += (c.note.find("SOSPECHOSO") != string::npos) ? "/sospechosos" : "/para-reparar";
			if (!opts.dry_run) { std::error_code ec; fs::create_directories(fs::u8path(dir), ec); }
		}
		string out_path = dir + "/" + name;

		string tag = idxTag(c.index);
		auto prev = already.find(tag);
		bool skip = prev != already.end() && prev->second == c.bytes;

		if (csv) {
			csv << c.index << "," << c.off << "," << c.bytes << "," << (c.bytes / (1024 * 1024)) << ","
			    << csvQuote(m.when) << "," << csvQuote(m.when_src) << "," << csvQuote(m.cameraLabel()) << ","
			    << m.width << "x" << m.height << "," << csvQuote(m.vcodec) << "," << csvQuote(m.acodec) << ","
			    << (long long)m.seconds << "," << m.video_samples << "," << csvQuote(m.brand) << "," << (bad_pay / (1024 * 1024)) << ","
			    << csvQuote(pctText(bad_pay, denom)) << "," << (bad_raw / (1024 * 1024)) << ","
			    << (m.payload_bytes / (1024 * 1024)) << "," << csvQuote(v.word) << ","
			    << csvQuote(name) << "\n";
		}

		if (opts.dry_run) {
			logg(I, "[", c.index, "] ", (c.bytes / (1024 * 1024)), " MB  ", name,
			     (v.needs_repair ? "   -> para-reparar/" : ""), "\n");
			done++;
			continue;
		}
		if (skip) { skipped++; continue; }

		if (!mp4ExtractRange(image, c.off, c.end, out_path)) {
			logg(W, "clip ", c.index, ": no se pudo escribir ", out_path, "\n");
			failed++;
			continue;
		}
		written += c.bytes;
		done++;
		logg(I, "[", done, "/", want_count, "] ", (c.bytes / (1024 * 1024)), " MB  ", name, "\n");
	}

	logg(I, "\n=== resumen ===\n");
	logg(I, "  limpios       : ", clean, "\n");
	logg(I, "  con huecos    : ", holes, "\n");
	logg(I, "  para reparar  : ", broken, "\n");
	if (suspect) {
		logg(W, "  SOSPECHOSOS   : ", suspect, "  (en sospechosos/: su 'mdat' no cae en un sector, "
			"asi que puede que no sean ficheros)\n");
		logg(I, "                  para salir de dudas: '-repair-auto <dir_de_sanos> <fichero>'. "
		        "Un fantasma da CERO paquetes de video con cualquier referencia.\n");
	}
	if (rescued_by_payload)
		logg(I, "  (", rescued_by_payload, " tenian bytes ilegibles SOLO en el relleno del "
		        "mdat, fuera de toda muestra: cuentan como limpios)\n");
	if (opts.dry_run) {
		logg(I, "  (ensayo: no se escribio ningun video)\n");
	} else {
		logg(I, "  extraidos     : ", done, "  (", written / (1024 * 1024 * 1024), " GB)\n");
		if (skipped)  logg(I, "  ya estaban    : ", skipped, "\n");
		if (failed)   logg(W, "  fallaron      : ", failed, "\n");
		if (no_space) logg(W, "  sin espacio   : ", no_space, "  <- anade un destino y relanza\n");
	}
	if (writeWholeFile(image + ".extract.csv", csv.str()))
		logg(I, "  informe       : ", image, ".extract.csv\n");
	else
		logg(W, "  no se pudo escribir el informe ", image, ".extract.csv\n");
	return no_space > 0 ? 1 : 0;
}

// --- Comprobacion de una biblioteca ya extraida --------------------------------------
int verifyLibrary(const string& image, const vector<string>& dirs) {
	off_t image_bytes = 0;
	vector<CensusClip> clips = readCensus(image + ".mp4map.json", &image_bytes);
	if (clips.empty()) {
		logg(E, "no se pudo leer el censo ", image, ".mp4map.json\n");
		return 1;
	}
	if (dirs.empty()) { logg(E, "hace falta al menos un directorio: -dst <dir>\n"); return 1; }

	// Indice de lo que hay en disco, por etiqueta cNNNN. Se recorre tambien
	// para-reparar/ y sospechosos/, que son parte de la biblioteca.
	map<string, pair<off_t, string>> found;
	vector<string> scan = dirs;
	for (const string& d : dirs) { scan.push_back(d + "/para-reparar"); scan.push_back(d + "/sospechosos"); }
	for (const string& d : scan) {
		std::error_code ec;
		if (!fs::exists(fs::u8path(d), ec)) continue;
		for (const auto& e : fs::directory_iterator(fs::u8path(d), ec)) {
			if (ec) break;
			if (!e.is_regular_file()) continue;
			string tag = libraryTag(e.path());
			if (tag.empty()) continue;
			off_t sz = (off_t)e.file_size();
			auto it = found.find(tag);
			if (it == found.end() || sz > it->second.first)
				found[tag] = {sz, e.path().filename().string()};
		}
	}

	int ok = 0, truncated = 0, missing = 0, oversize = 0;
	off_t lost_bytes = 0;
	vector<string> problems;
	for (const auto& c : clips) {
		string tag = idxTag(c.index);
		auto it = found.find(tag);
		if (it == found.end()) {
			missing++;
			lost_bytes += c.bytes;
			if (problems.size() < 40) problems.push_back(ss("  FALTA      c", c.index, "  ", c.bytes / (1024 * 1024), " MB"));
			continue;
		}
		off_t have = it->second.first;
		if (have == c.bytes) { ok++; continue; }
		if (have < c.bytes) {
			truncated++;
			lost_bytes += c.bytes - have;
			if (problems.size() < 40)
				problems.push_back(ss("  TRUNCADO   c", c.index, "  ", have / (1024 * 1024), " de ",
					c.bytes / (1024 * 1024), " MB  (", it->second.second, ")"));
		} else {
			// mas grande que el censo: no es un fallo de extraccion sino un fichero
			// REPARADO puesto en la carpeta, o un homonimo. Se dice, no se cuenta como error.
			oversize++;
		}
	}

	logg(I, "\n=== comprobacion de la biblioteca ===\n");
	logg(I, "  censo         : ", clips.size(), " clips\n");
	logg(I, "  tamano exacto : ", ok, "\n");
	if (truncated) logg(W, "  TRUNCADOS     : ", truncated, "\n");
	if (missing)   logg(W, "  FALTAN        : ", missing, "\n");
	if (oversize)  logg(I, "  mas grandes   : ", oversize, "  (probablemente reparados, no es un fallo)\n");
	if (lost_bytes) logg(W, "  bytes sin extraer: ", lost_bytes / (1024 * 1024), " MB\n");
	for (const string& p : problems) logg(W, p, "\n");
	if (problems.size() >= 40) logg(W, "  (lista recortada a 40)\n");
	if (!truncated && !missing) logg(I, "  todo cuadra: cada fichero pesa exactamente lo que dice el censo\n");
	else logg(W, "  relanza '-extract' con los mismos destinos: lo bueno se salta solo y rehace lo demas\n");
	return (truncated || missing) ? 1 : 0;
}
