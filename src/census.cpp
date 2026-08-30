#include "census.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <memory>
#include <vector>

#include "file.h"

using namespace std;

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

vector<CensusClip> readCensus(const string& path, off_t* image_bytes) {
	vector<CensusClip> out;
	// readWholeFile y no ifstream: en Windows los streams de MinGW abren con el fopen
	// ESTRECHO y una ruta con tilde o eñe falla en silencio. Es la trampa 51, ya arreglada
	// en el resto del proyecto y reintroducida una vez aqui. Medido: con el MISMO censo
	// byte a byte, 'imagen.img' leia 1 clip y 'imagén.img' respondia "no se pudo leer el
	// censo".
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

vector<BadRange> readDamageMap(const string& path, off_t* origin_io, int* lines_ok,
                               off_t* domain_end, off_t* domain_beg) {
	vector<BadRange> bad;
	if (lines_ok) *lines_ok = 0;
	string doc;
	if (!readWholeFile(path, doc)) return bad;   // trampa 51: nunca por stream estrecho
	off_t min_off = -1;
	off_t max_end = 0;
	if (domain_end) *domain_end = 0;
	if (domain_beg) *domain_beg = 0;
	vector<pair<off_t, off_t>> raw;
	for (const string& line : splitLines(doc)) {
		long long a = 0, b = 0;
		char st = 0;
		// HEXADECIMAL TAMBIEN, QUE ES COMO LO ESCRIBE ddrescue.
		//
		// "%lld" no entiende "0x100000": lee 0, se para en la 'x' y sscanf devuelve 1 en vez
		// de 3, o sea que la linea se descarta entera. Con el mapa de este rescate no se noto
		// nunca porque clonar.ps1 lo escribe en decimal, pero un mapfile de ddrescue —el
		// formato mas extendido que existe— habria salido con CERO tramos malos. Y un mapa
		// vacio no se lee como "no lo supe entender": se lee como "no hay ningun dano", que
		// es el error mas peligroso posible aqui, porque se presenta como buena noticia.
		//
		// Y NO SE ARREGLA CON "%lli", que era lo obvio. Medido antes de darlo por bueno:
		//
		//   "0x00100000"  %lld -> no lee nada   %lli -> 1048576   (bien)
		//   "00000016"    %lld -> 16            %lli -> 14        (MAL: lo toma por OCTAL)
		//
		// Un mapa con los offsets alineados a ancho fijo —que es una forma normalisima de
		// volcarlos— se leeria con numeros equivocados, plausibles y sin un solo aviso. Eso
		// es peor que el problema que se venia a arreglar. Asi que se parte a mano: hex solo
		// si lo pide con "0x", y decimal en todos los demas casos, nunca octal.
		{
			char s1[64] = {0}, s2[64] = {0};
			if (sscanf(line.c_str(), "%63s %63s %c", s1, s2, &st) != 3) continue;
			char* fin1 = nullptr;
			char* fin2 = nullptr;
			const bool h1 = s1[0] == '0' && (s1[1] == 'x' || s1[1] == 'X');
			const bool h2 = s2[0] == '0' && (s2[1] == 'x' || s2[1] == 'X');
			a = strtoll(h1 ? s1 + 2 : s1, &fin1, h1 ? 16 : 10);
			b = strtoll(h2 ? s2 + 2 : s2, &fin2, h2 ? 16 : 10);
			// Si sobra texto detras del numero, la linea no es lo que parece.
			if (fin1 == s1 || fin2 == s2 || *fin1 || *fin2) continue;
		}
		if (lines_ok) (*lines_ok)++;
		if (min_off < 0 || (off_t)a < min_off) min_off = (off_t)a;
		// EL DOMINIO SE MIDE SOBRE TODAS LAS LINEAS, tambien las buenas.
		//
		// Hace falta para poder responder "¿este mapa habla de este fichero?", y tiene que
		// contar los tramos '+' porque si no, un mapa cuyo dano esta todo ANTES del video
		// —caso perfectamente legitimo— pareceria no cubrirlo. El dominio es lo que el
		// clonador MIRO, no lo que encontro roto.
		if ((off_t)a + (off_t)b > max_end) max_end = (off_t)a + (off_t)b;
		if (st == '+') continue;
		raw.push_back({(off_t)a, (off_t)a + (off_t)b});
	}
	off_t origin = (*origin_io >= 0) ? *origin_io : (min_off > 0 ? min_off : 0);
	*origin_io = origin;
	// El dominio son DOS numeros, no uno. Con el origen deducido el principio cae en 0 y da
	// igual, pero con '--map-origin' explicito el mapa puede describir un tramo que empieza
	// muy lejos del cero — y entonces mirar solo el final no distingue nada.
	if (domain_beg) *domain_beg = (min_off > 0) ? min_off - origin : 0;
	if (domain_end) *domain_end = (max_end > origin) ? max_end - origin : 0;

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

// --- regiones a cero ----------------------------------------------------------------

ZeroScan scanZeroHoles(const string& path, off_t min_run) {
	ZeroScan z;
	if (min_run <= 0) min_run = 64 * 1024;

	unique_ptr<FileRead> fp;
	try { fp.reset(new FileRead(path)); } catch (...) { return z; }
	FileRead& f = *fp;
	z.file_len = f.length();
	if (z.file_len <= 0) return z;

	const size_t BUF = 1u << 20;
	vector<uchar> buf(BUF);
	off_t pos = 0;
	off_t run_start = -1, run_len = 0;

	// El tramo puede cruzar la frontera del buffer, asi que el estado vive FUERA del bucle
	// de lectura. Contarlos por buffer daria tramos de exactamente 1 MB siempre, que es
	// justo el numero que se quiere medir — y saldria bien por accidente en este caso y mal
	// en cuanto el rescate hubiera leido con otro tamano.
	auto cerrar = [&]() {
		if (run_start >= 0 && run_len >= min_run) {
			ZeroHole h;
			h.off = run_start;
			h.len = run_len;
			h.tail = (run_start + run_len >= z.file_len);
			z.holes.push_back(h);
			z.total += run_len;
			if (!h.tail) z.inside += run_len;
		}
		run_start = -1;
		run_len = 0;
	};

	try {
		while (pos < z.file_len) {
			const size_t want = (size_t)min<off_t>((off_t)BUF, z.file_len - pos);
			f.seek(pos);
			f.readChar((char*)buf.data(), want);
			for (size_t i = 0; i < want; i++) {
				if (buf[i] == 0) {
					if (run_start < 0) { run_start = pos + (off_t)i; run_len = 0; }
					run_len++;
				} else {
					cerrar();
				}
			}
			pos += (off_t)want;
		}
	} catch (...) {}
	cerrar();

	// La ALINEACION comun de los tramos. Es lo que delata el tamano de bloque con el que se
	// leyo el disco, y por tanto que esto es dano de lectura y no un cero cualquiera: si
	// TODOS los agujeros empiezan en multiplo de 1 MB, no es casualidad.
	//
	// Se calcula sobre los que estan en medio: el del final suele ser relleno de la camara y
	// no tiene por que respetar ninguna frontera.
	off_t common = 0;
	for (const ZeroHole& h : z.holes) {
		if (h.tail) continue;
		off_t a = 1;
		while (a < (off_t)(1 << 24) && (h.off % (a * 2)) == 0) a *= 2;
		common = common ? min(common, a) : a;
	}
	if (common >= 4096) z.align = common;
	return z;
}

void printZeroScan(const ZeroScan& z) {
	if (z.file_len <= 0) return;
	if (z.holes.empty()) {
		logg(I, "regiones a cero: ninguna de mas de 64 KB (el fichero se leyo entero)\n");
		return;
	}

	// Un tramo al final NO es automaticamente relleno, y decirlo era el error de la primera
	// version: sobre un clip cuyo propio nombre declara un 48 % de dano, anunciaba "58,96 MB
	// (48,34 %) ... probablemente relleno de la camara". Ninguna camara rellena 59 MB.
	//
	// El relleno legitimo del 'mdat' es pequeno —lo mas grande medido en este proyecto fueron
	// 3 MB— asi que por encima de 8 MB o del 10 % del fichero, lo que hay es disco que no se
	// pudo leer. Por debajo no se puede distinguir por el tamano, y entonces se dice que no
	// se puede distinguir en vez de elegir la respuesta agradable.
	const off_t GRANDE = 8LL * 1024 * 1024;
	auto esRelleno = [&](const ZeroHole& h) {
		return h.tail && h.len < GRANDE && h.len < z.file_len / 10;
	};

	off_t ilegible = 0;
	for (const ZeroHole& h : z.holes) if (!esRelleno(h)) ilegible += h.len;

	const double pct = 100.0 * (double)z.total / (double)z.file_len;
	logg(I, "regiones a cero: ", (int)z.holes.size(), " tramo(s), ",
	     z.total / (1024.0 * 1024), " MB (", pct, " % del fichero)\n");
	if (z.align)
		logg(I, "  empiezan en multiplo de ", z.align / 1024, " KB: esa es la huella de un "
		        "rescate que leyo el disco por bloques de ese tamano y escribio ceros donde no "
		        "pudo leer\n");

	const size_t n = min(z.holes.size(), (size_t)12);
	for (size_t i = 0; i < n; i++) {
		const ZeroHole& h = z.holes[i];
		logg(I, "  ", h.off, " .. ", h.off + h.len, "  (", h.len / (1024.0 * 1024), " MB)",
		     !h.tail ? "  <- EN MEDIO, con datos buenos a los dos lados"
		             : (esRelleno(h) ? "  <- al final y pequeno: relleno del 'mdat' o los"
		                               " ultimos bloques ilegibles, por el tamano no se distingue"
		                             : "  <- al final, y demasiado grande para ser relleno"),
		     "\n");
	}
	if (z.holes.size() > n)
		logg(I, "  ... y ", (int)(z.holes.size() - n), " tramo(s) mas\n");

	if (ilegible > 0) {
		logg(W, "  ", ilegible / (1024.0 * 1024), " MB que el disco NO pudo leer. Ahi es donde "
		        "salen los cortes de sonido y los fotogramas rotos, y es exactamente lo que "
		        "habria que releer si el disco vuelve a conectarse\n");
		if (z.inside > 0)
			logg(W, "  de esos, ", z.inside / (1024.0 * 1024), " MB estan EN MEDIO: esos no se "
			        "notan al final del video sino en mitad de la reproduccion\n");
	} else {
		// No es lo mismo "no lo hay" que "no se puede afirmar". Un tramo pequeno al final
		// cabe en las dos explicaciones, y elegir la agradable seria justo lo que este
		// proyecto lleva toda la vida evitando (trampa 93).
		logg(I, "  ninguno se puede AFIRMAR que sea dano de lectura — que no es lo mismo que "
		        "decir que no lo hay: un tramo pequeno al final cabe en las dos "
		        "explicaciones y por el tamano no se decide\n");
	}
}
