#include "extract.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>

#include "census.h"
#include "file.h"
#include "fsnames.h"
#include "mp4carve.h"
#include "mp4meta.h"

// Para poner en el fichero de salida la fecha de grabacion. En Windows hace falta la
// version ancha ('_wutime64'): el nombre puede llevar caracteres que no existen en la
// pagina de codigos del sistema, y la version estrecha falla en silencio con ellos.
#ifdef _WIN32
#include <sys/utime.h>
#else
#include <utime.h>
#endif

using namespace std;
namespace fs = std::filesystem;

namespace {

// Los lectores del censo y del mapa del clonado viven ahora en census.{h,cpp}: los
// necesitan tambien '-recovery-plan' y el clonador en C++, y dos copias divergen.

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

// v0.5 — el nombre ORIGINAL, cuando el sistema de ficheros lo tenia apuntado.
//
// Tres cosas que NO hace, y las tres a proposito:
//  - No inventa. Sin entrada del sistema de ficheros devuelve vacio y quien llama cae al
//    nombre descriptivo. Un "C0996.MP4" fabricado con el indice del censo seria plausible
//    y falso.
//  - No pierde el aviso de dano. Si el veredicto trae etiqueta ("_DANADO-48pct") se le
//    pega ANTES de la extension: un fichero roto tiene que anunciarse en el nombre aunque
//    se llame como se llamaba, o alguien lo dara por bueno.
//  - No pisa. Dos tarjetas distintas pueden traer las dos un "C0001.MP4"; el que llama
//    desambigua con el indice del censo, que es unico por construccion.
string originalName(const FsEntry& e, const Verdict& v) {
	if (e.name.empty()) return string();
	string base = e.name, ext;
	const size_t dot = base.rfind('.');
	if (dot != string::npos && dot + 1 < base.size() && base.size() - dot <= 6) {
		ext = base.substr(dot);
		base = base.substr(0, dot);
	}
	return base + v.tag + ext;
}

// Convierte "AAAA-MM-DD_HH-MM-SS" (lo que trae MediaMeta::when) a segundos desde 1970.
// Devuelve 0 si no cuadra, que aqui significa "no se toca la fecha del fichero".
int64_t epochFromWhen(const string& w) {
	int Y = 0, M = 0, D = 0, h = 0, mi = 0, s = 0;
	if (sscanf(w.c_str(), "%4d-%2d-%2d_%2d-%2d-%2d", &Y, &M, &D, &h, &mi, &s) != 6) return 0;
	if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31) return 0;
	int y = Y - (M <= 2);
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = (unsigned)(y - era * 400);
	const unsigned doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	const int64_t days = era * 146097 + (int64_t)doe - 719468;
	return days * 86400 + h * 3600 + mi * 60 + s;
}

// De "hora de pared" a instante real.
//
// Ni el 'mvhd' de una camara ni una entrada exFAT de tarjeta traen zona horaria: lo que
// guardan es lo que MARCABA EL RELOJ, hora local de donde se estaba grabando. Y el
// explorador de ficheros enseña las fechas en hora local. Asi que si el epoch se calcula
// contando esos componentes como si fueran UTC, la fecha del fichero sale corrida las horas
// que tenga la zona: medido en el banco, se grabo a las 23:29 y el fichero decia 18:29.
//
// Esto reinterpreta los mismos componentes como locales. Con exFAT declarando zona valida
// (tz_known) no hace falta: ahi el instante ya es absoluto.
int64_t wallToEpoch(int64_t as_utc) {
	if (as_utc <= 0) return as_utc;
	time_t t = (time_t)as_utc;
	struct tm g;
#ifdef _WIN32
	if (gmtime_s(&g, &t) != 0) return as_utc;
#else
	if (gmtime_r(&t, &g) == nullptr) return as_utc;
#endif
	g.tm_isdst = -1;   // que decida el sistema si esa fecha caia en horario de verano
	const time_t real = mktime(&g);
	return (real == (time_t)-1) ? as_utc : (int64_t)real;
}

// Pone la fecha de grabacion en el fichero ya escrito. Que falle NO es motivo para dar el
// clip por fallido: el video esta entero, lo que no se pudo es adornar su ficha.
bool stampDate(const string& path, int64_t epoch) {
	if (epoch <= 0) return false;
#ifdef _WIN32
	struct __utimbuf64 t;
	t.actime = (__time64_t)epoch;
	t.modtime = (__time64_t)epoch;
	return _wutime64(to_utf16(path.c_str()).c_str(), &t) == 0;
#else
	struct utimbuf t;
	t.actime = (time_t)epoch;
	t.modtime = (time_t)epoch;
	return utime(path.c_str(), &t) == 0;
#endif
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

	// v0.5 — los nombres que el sistema de ficheros tenia apuntados.
	//
	// El emparejamiento es POR OFFSET EXACTO y ademas se exige que cuadre el TAMANO. Los
	// dos, no uno: el offset solo puede coincidir por casualidad si dos entradas apuntan al
	// mismo cluster (pasa, con restos de directorios viejos), y el tamano solo es una
	// coincidencia debil. Juntos son practicamente imposibles de acertar por azar — medido
	// sobre el rescate real: los 38 clips que emparejaron cuadraban en las dos columnas.
	map<off_t, FsEntry> fs_by_off;
	// Igual que con el mapa del clonado: si no lo pidieron a mano pero esta al lado de la
	// imagen, se usa. Obligar a escribir la ruta de un fichero que '-fs-names' acaba de
	// dejar ahi mismo es la clase de friccion que hace que una funcion no se use nunca.
	string fs_map_path = opts.fs_map;
	if (fs_map_path.empty()) {
		string guess = image + ".fsnames.csv";
		if (FileRead::alreadyExists(guess)) {
			fs_map_path = guess;
			logg(I, "encontrado el mapa del sistema de ficheros al lado de la imagen: ",
			     guess, "\n");
		}
	}
	if (!fs_map_path.empty()) {
		vector<FsEntry> fse = readFsNames(fs_map_path);
		int with_off = 0;
		for (size_t i = 0; i < fse.size(); i++) {
			if (fse[i].is_dir || fse[i].disk_off < 0) continue;
			// Los offsets del sistema de ficheros son del DISCO y los del censo de la
			// IMAGEN. Sin esta resta los dos numeros son correctos y no casan jamas.
			const off_t in_img = fse[i].disk_off - (origin > 0 ? origin : 0);
			if (in_img < 0) continue;
			fs_by_off[in_img] = fse[i];
			with_off++;
		}
		if (fse.empty())
			logg(W, "no se pudo leer ", fs_map_path, ": se seguira con los nombres descriptivos\n");
		else
			logg(I, "nombres del sistema de ficheros: ", fse.size(), " entradas leidas, ",
			     with_off, " con offset utilizable\n");
	} else if (opts.naming_original) {
		logg(W, "se pidio el nombre original pero no hay mapa del sistema de ficheros:\n");
		logg(W, "  hazlo primero con '-fs-names <imagen>' y pasalo con '-fs-map <csv>'.\n");
		logg(W, "  Sin el, TODOS los ficheros saldran con el nombre descriptivo.\n");
	}
	int named_original = 0, stamped = 0, fs_exact = 0, fs_near = 0;
	// Cuanto puede diferir el tamano del censo del que dice el sistema de ficheros y seguir
	// siendo el mismo fichero. 1 MiB = 4 clusters de los grandes: por encima de eso ya no es
	// "el censo redondeo", es otro fichero. Medido: la separacion real es 0 o <= 3 clusters,
	// sin nada en medio, asi que el umbral no esta al borde de nada.
	const off_t kFsSizeSlack = 1LL << 20;
	// Dos tarjetas distintas pueden traer las dos un "C0001.MP4". Se lleva la cuenta de los
	// nombres ya usados para no pisar un video con otro: perder un clip por un choque de
	// nombres seria el peor final posible para una funcion que existe para nombrarlos bien.
	std::set<std::string> used_names;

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

		// v0.5 — si el sistema de ficheros sabia como se llamaba, se usa ese nombre.
		//
		// El emparejamiento exige offset EXACTO Y tamano exacto. Y aunque el modo elegido
		// sea el descriptivo, la entrada se busca igual: de ella sale tambien la FECHA DE
		// GRABACION, que es mejor dato que el 'mvhd' (el mvhd puede venir sin zona horaria
		// o directamente vacio en un fichero roto).
		const FsEntry* fse = nullptr;
		{
			auto it = fs_by_off.find(c.off);
			if (it != fs_by_off.end()) {
				const off_t fs_bytes = (off_t)it->second.bytes;
				const off_t diff = fs_bytes > c.bytes ? fs_bytes - c.bytes : c.bytes - fs_bytes;
				if (diff == 0) {
					fse = &it->second;
					fs_exact++;
				} else if (diff <= kFsSizeSlack) {
					// El censo mide de baliza a baliza y redondea a cluster; el sistema de
					// ficheros guarda el tamano EXACTO. Medido sobre el rescate real: de 368
					// clips emparejados por offset, 362 cuadran al byte y los otros 6 se
					// separan 1, 3 y 1,27 clusters — nada entre medias. Y esos 6 son
					// precisamente LOS PACIENTES ROTOS, o sea los que mas falta hacia
					// nombrar. Exigir tamano exacto los dejaba fuera a los seis.
					fse = &it->second;
					fs_near++;
					logg(I, "clip ", c.index, " (", fse->name, "): el disco decia ", fs_bytes,
					     " bytes y el censo tiene ", c.bytes, " (", (fs_bytes > c.bytes ? "faltan " : "sobran "),
					     diff, "). Es el mismo fichero; el tamano bueno es el del disco.\n");
				}
			}
		}
		if (fse && opts.naming_original) {
			string orig = originalName(*fse, v);
			if (!orig.empty()) {
				// Dos tarjetas distintas pueden traer las dos un "C0001.MP4". Solo se
				// desambigua cuando de verdad choca: meterle el indice a todos convertiria
				// el nombre original en otro nombre descriptivo mas.
				if (used_names.count(orig)) {
					const size_t dot = orig.rfind('.');
					const string b = (dot == string::npos) ? orig : orig.substr(0, dot);
					const string e = (dot == string::npos) ? string() : orig.substr(dot);
					orig = b + "_" + idxTag(c.index) + e;
					logg(W, "clip ", c.index, ": ya habia un fichero llamado asi; sale como ",
					     orig, "\n");
				}
				used_names.insert(orig);
				name = orig;
				named_original++;
			}
		}

		// La fecha va SIEMPRE que se sepa, la mande el sistema de ficheros o el 'moov'. Es
		// lo que hace que la carpeta se ordene igual que se ordenaba en la camara, que es
		// justo lo que se pierde al carvear.
		int64_t stamp = 0;
		if (opts.stamp_dates) {
			bool absolute = false;
			if (fse && fse->created > 0) { stamp = fse->created; absolute = fse->tz_known; }
			else if (fse && fse->modified > 0) { stamp = fse->modified; absolute = fse->tz_known; }
			else stamp = epochFromWhen(m.when);   // el 'mvhd' de camara es hora de pared
			// Solo se reinterpreta cuando la marca NO traia zona horaria. Si exFAT la
			// declaraba, el instante ya es absoluto y tocarlo lo corre al reves.
			if (!absolute) stamp = wallToEpoch(stamp);
		}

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
		// La fecha va DESPUES de escribir: si se pone antes, la propia escritura la pisa.
		// Que falle no invalida el clip — el video esta entero — asi que solo se cuenta.
		if (stamp > 0 && stampDate(out_path, stamp)) stamped++;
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
		if (named_original)
			logg(I, "  con su NOMBRE ORIGINAL: ", named_original, " de ", done,
			     "  (los demas no tenian entrada en el sistema de ficheros y salen con el "
			     "nombre descriptivo)\n");
		if (fs_near)
			logg(I, "  de esos, ", fs_near, " emparejaron por posicion pero con el tamano algo "
			        "distinto del que dice el censo: son ficheros a los que les falta trozo, y "
			        "el tamano BUENO es el que guardaba el disco\n");
		if (stamped)
			logg(I, "  con su FECHA de grabacion: ", stamped, "\n");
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
