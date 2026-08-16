#include "census.h"

#include <algorithm>
#include <cstdio>
#include <cctype>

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
