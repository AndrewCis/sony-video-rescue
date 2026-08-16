#include "mp4meta.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <ctime>
#include <map>
#include <vector>

#include "file.h"

using namespace std;

namespace {

inline uint32_t be32(const uchar* p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
inline uint64_t be64(const uchar* p) {
	return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4);
}
inline uint16_t be16(const uchar* p) { return (uint16_t)((p[0] << 8) | p[1]); }

bool printable4(const uchar* p) {
	for (int i = 0; i < 4; i++) {
		// (c)day, (c)mak... llevan 0xA9 en el primer byte: es un tipo de box legitimo
		if (i == 0 && p[0] == 0xA9) continue;
		if (p[i] < 0x20 || p[i] > 0x7e) return false;
	}
	return true;
}

struct Box {
	string type;
	const uchar* body = nullptr;   // primer byte del contenido
	size_t len = 0;                // bytes de contenido
};

// Recorre los hijos de un contenedor ya cargado en memoria y llama a `fn(box)`.
// Tolerante a proposito: en cuanto una cabecera no tiene sentido, para. Preferimos
// perder el resto de un moov roto a seguir un tamano basura y leer fuera del buffer.
//
// `check_type` = false para los hijos de 'ilst': ahi el tipo del box NO es texto sino
// el indice (1, 2, 3...) dentro de la tabla 'keys', asi que exigir que sea imprimible
// cortaria el recorrido en el primer item. Solo se relaja donde el tamano del padre ya
// acota la lectura.
template <bool check_type = true, class F>
void forEachChild(const uchar* p, size_t len, F fn) {
	if (len < 8) return;
	size_t off = 0;
	int guard = 0;
	while (off <= len - 8 && ++guard < 4096) {
		uint64_t size = be32(p + off);
		int hdr = 8;
		if (check_type && !printable4(p + off + 4)) break;
		if (size == 1) {
			if (len - off < 16) break;
			size = be64(p + off + 8);
			hdr = 16;
		} else if (size == 0) {
			size = len - off;             // "hasta el final del contenedor"
		}
		// RESTA, nunca suma. Con 'off + size > len' un largesize de 64 bits cercano a
		// 2^64 hace que la suma DE LA VUELTA, la comprobacion pase, y b.len salga enorme:
		// el siguiente que lea el box se sale del buffer y mata el proceso. Y lo mata en
		// '-dry-run', el modo que presume de no tocar nada: un solo clip con el moov
		// pisado tumbaba la extraccion de los otros 1014. Un fichero corrupto es hostil
		// por definicion y sus campos de tamano son lo primero que hay que desconfiar.
		// Asi es como ya estaba escrito en mp4carve.cpp:129.
		if (size < (uint64_t)hdr || size > (uint64_t)(len - off)) break;
		Box b;
		b.type.assign((const char*)p + off + 4, 4);
		b.body = p + off + hdr;
		b.len = (size_t)size - hdr;
		if (!fn(b)) return;
		off += (size_t)size;
	}
}

// --- fechas ---------------------------------------------------------------------

// El tiempo MP4 cuenta segundos desde 1904-01-01; unix desde 1970-01-01.
const int64_t MP4_EPOCH_OFFSET = 2082844800LL;

bool plausible(int64_t unix_s) {
	return unix_s > 631152000LL      // 1990-01-01: antes de eso no habia camaras asi
	    && unix_s < 4102444800LL;    // 2100-01-01
}

string formatWhen(int64_t unix_s) {
	if (!plausible(unix_s)) return "";
	time_t t = (time_t)unix_s;
	struct tm g;
#ifdef _WIN32
	if (gmtime_s(&g, &t) != 0) return "";
#else
	if (!gmtime_r(&t, &g)) return "";
#endif
	char buf[32];
	snprintf(buf, sizeof(buf), "%04d-%02d-%02d_%02d-%02d-%02d",
	         g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
	return string(buf);
}

// "2023-06-15T14:32:05-0500", "2023-06-15T14:32:05.000000Z", "2023:06:15 14:32:05"...
// Se coge la hora TAL CUAL la escribio la camara y se ignora el huso: es la hora que
// marcaba el reloj de la camara, que es justo la que sirve para nombrar.
string parseDateString(const string& s) {
	int n[6] = {0, 0, 0, 0, 0, 0};
	int k = 0;
	size_t i = 0;
	while (i < s.size() && k < 6) {
		if (s[i] >= '0' && s[i] <= '9') {
			int v = 0, digits = 0;
			while (i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < (k == 0 ? 4 : 2)) {
				v = v * 10 + (s[i] - '0');
				i++; digits++;
			}
			n[k++] = v;
		} else {
			// el separador de la fraccion de segundo y del huso corta la lectura
			if (k >= 6 || (k == 6)) break;
			i++;
		}
	}
	if (k < 6) return "";
	if (n[0] < 1990 || n[0] > 2100 || n[1] < 1 || n[1] > 12 || n[2] < 1 || n[2] > 31) return "";
	if (n[3] > 23 || n[4] > 59 || n[5] > 60) return "";
	char buf[32];
	snprintf(buf, sizeof(buf), "%04d-%02d-%02d_%02d-%02d-%02d", n[0], n[1], n[2], n[3], n[4], n[5]);
	return string(buf);
}

// Un campo de texto de 'udta' viene en dos sabores y hay que aguantar los dos:
//   QuickTime : [len:2][idioma:2][texto]
//   iTunes    : un sub-box 'data' con [version+flags:4][locale:4][texto]
string readTextBox(const Box& b) {
	if (b.len == 0) return "";
	if (b.len > 8 && memcmp(b.body + 4, "data", 4) == 0) {
		uint32_t sz = be32(b.body);
		if (sz >= 16 && sz <= b.len) return string((const char*)b.body + 16, sz - 16);
	}
	if (b.len > 4) {
		uint16_t l = be16(b.body);
		if (l > 0 && (size_t)l + 4 <= b.len) return string((const char*)b.body + 4, l);
	}
	// ultimo recurso: el contenido entero, si parece texto
	string s((const char*)b.body, b.len);
	for (char c : s) if ((unsigned char)c < 0x09) return "";
	return s;
}

string trim(const string& s) {
	size_t a = s.find_first_not_of(" \t\r\n");
	if (a == string::npos) return "";
	size_t b = s.find_last_not_of(" \t\r\n");
	return s.substr(a, b - a + 1);
}

// --- recorrido del moov ----------------------------------------------------------

struct Ctx {
	MediaMeta* m;
	bool tables_broken = false;   // alguna pista tenia tablas ilegibles: no fiarse del payload
	bool want_samples = false;    // rellenar m->vsamples / vkeyframes / nal_length_size
	// Apple/GoPro/DJI guardan los metadatos en moov/meta con nombres largos: el box
	// 'keys' lista los nombres y cada item de 'ilst' se identifica por su POSICION en
	// esa lista. Sin cruzar las dos tablas los valores no significan nada.
	vector<string> keys;
	map<int, string> ilst_vals;
};

// Reconstruye los rangos de bytes que las tablas de una pista reclaman de verdad.
// Devuelve false si las tablas no estan o no cuadran: en ese caso el llamante debe
// medir sobre el fichero entero (conservador) en vez de fiarse de una lista incompleta.
bool chunkRanges(const vector<off_t>& stco, const vector<uint32_t>& stsz_tab,
                 uint32_t stsz_const, uint32_t stsz_count,
                 const vector<array<uint32_t, 2>>& stsc,   // {primer_chunk (1-based), muestras_por_chunk}
                 vector<pair<off_t, off_t>>* out) {
	if (stco.empty() || stsc.empty()) return false;
	if (stsz_const == 0 && stsz_tab.empty()) return false;

	size_t sample = 0;
	size_t sc_i = 0;
	for (size_t ch = 0; ch < stco.size(); ch++) {
		uint32_t chunk_no = (uint32_t)ch + 1;
		while (sc_i + 1 < stsc.size() && stsc[sc_i + 1][0] <= chunk_no) sc_i++;
		uint32_t spc = stsc[sc_i][1];
		if (spc == 0 || spc > 1000000) return false;
		off_t bytes = 0;
		if (stsz_const) {
			bytes = (off_t)spc * stsz_const;
			sample += spc;
		} else {
			for (uint32_t k = 0; k < spc; k++) {
				if (sample >= stsz_tab.size()) break;
				bytes += stsz_tab[sample++];
			}
		}
		if (bytes <= 0) continue;
		out->push_back({stco[ch], stco[ch] + bytes});
	}
	(void)stsz_count;
	return !out->empty();
}

// Igual que chunkRanges pero MUESTRA A MUESTRA, no trozo a trozo. Es la verdad conocida
// contra la que se mide el segmentador de NALs: dentro de un trozo las muestras van
// pegadas una detras de otra, asi que el offset de cada una es el del trozo mas la suma
// de las anteriores DE ESE trozo.
bool sampleRows(const vector<off_t>& stco, const vector<uint32_t>& stsz_tab,
                uint32_t stsz_const,
                const vector<array<uint32_t, 2>>& stsc,
                vector<MediaMeta::SampleRow>* out) {
	if (stco.empty() || stsc.empty()) return false;
	if (stsz_const == 0 && stsz_tab.empty()) return false;

	size_t sample = 0;
	size_t sc_i = 0;
	for (size_t ch = 0; ch < stco.size(); ch++) {
		uint32_t chunk_no = (uint32_t)ch + 1;
		while (sc_i + 1 < stsc.size() && stsc[sc_i + 1][0] <= chunk_no) sc_i++;
		uint32_t spc = stsc[sc_i][1];
		if (spc == 0 || spc > 1000000) return false;
		off_t at = stco[ch];
		for (uint32_t k = 0; k < spc; k++) {
			uint32_t sz;
			if (stsz_const) {
				sz = stsz_const;
			} else {
				if (sample >= stsz_tab.size()) break;
				sz = stsz_tab[sample];
			}
			sample++;
			out->push_back({at, sz});
			at += sz;
		}
	}
	return !out->empty();
}

void walkStbl(const Box& stbl, Ctx& c, const string& handler, int* samples) {
	vector<off_t> stco;
	vector<uint32_t> stsz_tab;
	uint32_t stsz_const = 0, stsz_count = 0;
	vector<array<uint32_t, 2>> stsc;
	bool tables_ok = true;

	// Techo de seguridad: una cabecera corrupta puede declarar 4.000 millones de
	// entradas. Con 4 M de trozos ya estamos MUY por encima de cualquier grabacion real.
	const uint32_t MAX_ENTRIES = 4u * 1024 * 1024;

	forEachChild(stbl.body, stbl.len, [&](const Box& b) {
		if (b.type == "stsd" && b.len >= 16) {
			string fmt((const char*)b.body + 12, 4);
			if (handler == "vide" && c.m->vcodec.empty()) c.m->vcodec = fmt;
			else if (handler == "soun" && c.m->acodec.empty()) c.m->acodec = fmt;
			// El byte que el camino clasico nunca lee. Se busca 'avcC' dentro del stsd
			// y se coge su quinto byte: 6 bits reservados a 1 + lengthSizeMinusOne.
			if (c.want_samples && handler == "vide" && c.m->nal_length_size == 0) {
				for (size_t k = 12; k + 9 <= b.len; k++) {
					if (memcmp(b.body + k, "avcC", 4) != 0) continue;
					const uchar* cfg = b.body + k + 4;
					if (cfg[0] != 1) break;              // configurationVersion
					if ((cfg[4] & 0xFC) != 0xFC) break;  // los 6 bits reservados van a 1
					c.m->nal_length_size = (cfg[4] & 0x03) + 1;

					// Y de paso el primer SPS, que vive justo detras. El 'avcC' es:
					//   [0] version  [1..3] perfil/nivel  [4] 111111+lengthSizeMinusOne
					//   [5] 111+numOfSequenceParameterSets  [6..7] longitud del SPS
					//   [8..] el SPS, empezando por su cabecera de NAL (0x67)
					// Se comprueba que la cabecera sea de verdad un SPS antes de creersela:
					// esto lee ficheros que pueden estar rotos.
					if (k + 4 + 8 > b.len) break;
					if ((cfg[5] & 0x1F) == 0) break;              // no declara ningun SPS
					{
						const size_t sps_len = ((size_t)cfg[6] << 8) | cfg[7];
						if (sps_len < 5 || k + 4 + 8 + sps_len > b.len) break;
						if ((cfg[8] & 0x1F) != 7) break;          // no es un NAL de tipo SPS
						c.m->sps_nal.assign(cfg + 8, cfg + 8 + sps_len);
					}
					break;
				}
			}
		} else if (b.type == "stss" && b.len >= 8) {
			if (c.want_samples && handler == "vide") {
				uint32_t n = be32(b.body + 4);
				if (n <= 4u * 1024 * 1024 && 8 + (size_t)n * 4 <= b.len) {
					for (uint32_t k = 0; k < n; k++) {
						uint32_t s = be32(b.body + 8 + 4 * k);
						if (s > 0) c.m->vkeyframes.push_back(s - 1);   // el stss es 1-based
					}
				}
			}
		} else if (b.type == "stsz" && b.len >= 12) {
			stsz_const = be32(b.body + 4);
			stsz_count = be32(b.body + 8);
			*samples = (int)stsz_count;
			if (stsz_const == 0) {
				if (stsz_count > MAX_ENTRIES || 12 + (size_t)stsz_count * 4 > b.len) tables_ok = false;
				else {
					stsz_tab.reserve(stsz_count);
					for (uint32_t k = 0; k < stsz_count; k++) stsz_tab.push_back(be32(b.body + 12 + 4 * k));
				}
			}
		} else if (b.type == "stsc" && b.len >= 8) {
			uint32_t n = be32(b.body + 4);
			if (n > MAX_ENTRIES || 8 + (size_t)n * 12 > b.len) tables_ok = false;
			else for (uint32_t k = 0; k < n; k++)
				stsc.push_back({be32(b.body + 8 + 12 * k), be32(b.body + 12 + 12 * k)});
		} else if (b.type == "stco" && b.len >= 8) {
			uint32_t n = be32(b.body + 4);
			if (n > MAX_ENTRIES || 8 + (size_t)n * 4 > b.len) tables_ok = false;
			else for (uint32_t k = 0; k < n; k++) stco.push_back((off_t)be32(b.body + 8 + 4 * k));
			if (*samples == 0) *samples = (int)n;
		} else if (b.type == "co64" && b.len >= 8) {
			uint32_t n = be32(b.body + 4);
			if (n > MAX_ENTRIES || 8 + (size_t)n * 8 > b.len) tables_ok = false;
			else for (uint32_t k = 0; k < n; k++) stco.push_back((off_t)be64(b.body + 8 + 8 * k));
			if (*samples == 0) *samples = (int)n;
		}
		return true;
	});

	if (!tables_ok) { c.tables_broken = true; return; }
	vector<pair<off_t, off_t>> r;
	if (chunkRanges(stco, stsz_tab, stsz_const, stsz_count, stsc, &r))
		c.m->payload.insert(c.m->payload.end(), r.begin(), r.end());
	else
		c.tables_broken = true;

	if (c.want_samples && handler == "vide" && c.m->vsamples.empty()) {
		vector<MediaMeta::SampleRow> rows;
		if (sampleRows(stco, stsz_tab, stsz_const, stsc, &rows)) {
			c.m->vsamples.swap(rows);
			c.m->vsamples_known = true;
		}
	}
}

void walkTrak(const Box& trak, Ctx& c) {
	string handler;
	int samples = 0;
	uint32_t timescale = 0;
	uint64_t duration = 0;
	int w = 0, h = 0;

	forEachChild(trak.body, trak.len, [&](const Box& b) {
		if (b.type == "tkhd" && b.len >= 8) {
			int ver = b.body[0];
			size_t wo = (ver == 1) ? 88 : 76;    // ancho y alto, en coma fija 16.16
			if (b.len >= wo + 8) {
				w = (int)(be32(b.body + wo) >> 16);
				h = (int)(be32(b.body + wo + 4) >> 16);
			}
		} else if (b.type == "mdia") {
			forEachChild(b.body, b.len, [&](const Box& d) {
				if (d.type == "hdlr" && d.len >= 12) {
					handler.assign((const char*)d.body + 8, 4);
				} else if (d.type == "mdhd" && d.len >= 8) {
					int ver = d.body[0];
					if (ver == 1 && d.len >= 32) { timescale = be32(d.body + 20); duration = be64(d.body + 24); }
					else if (d.len >= 20)        { timescale = be32(d.body + 12); duration = be32(d.body + 16); }
				} else if (d.type == "minf") {
					forEachChild(d.body, d.len, [&](const Box& e) {
						if (e.type == "stbl") walkStbl(e, c, handler, &samples);
						return true;
					});
				}
				return true;
			});
		}
		return true;
	});

	// hdlr aparece DESPUES de tkhd pero ANTES de stbl, asi que para cuando se leyo el
	// stsd el handler ya es correcto. Lo que falta es asignar la geometria.
	if (handler == "vide") {
		if (w > 0 && h > 0 && c.m->width == 0) { c.m->width = w; c.m->height = h; }
		if (samples > c.m->video_samples) c.m->video_samples = samples;
		if (timescale > 0 && duration > 0) {
			double secs = (double)duration / timescale;
			if (secs > c.m->seconds) c.m->seconds = secs;
			if (samples > 1 && secs > 0.001) c.m->fps = samples / secs;
		}
	}
}

void walkMeta(const uchar* body, size_t len, Ctx& c) {
	// 'meta' es FullBox en ISO-BMFF (4 bytes de version+flags delante de los hijos) y
	// box normal en QuickTime. Se distingue mirando si el primer hijo empieza en 0 o en 4.
	size_t skip = 0;
	if (len >= 12 && !printable4(body + 4) && printable4(body + 8)) skip = 4;
	if (len <= skip) return;
	const uchar* p = body + skip;
	size_t l = len - skip;

	forEachChild(p, l, [&](const Box& b) {
		if (b.type == "keys" && b.len >= 8) {
			uint32_t n = be32(b.body + 4);
			size_t off = 8;
			for (uint32_t i = 0; i < n && off + 8 <= b.len; i++) {
				uint32_t sz = be32(b.body + off);
				if (sz < 8 || off + sz > b.len) break;
				c.keys.push_back(string((const char*)b.body + off + 8, sz - 8));
				off += sz;
			}
		} else if (b.type == "ilst") {
			int idx = 0;
			forEachChild<false>(b.body, b.len, [&](const Box& item) {
				idx++;
				string val;
				forEachChild(item.body, item.len, [&](const Box& d) {
					if (d.type == "data" && d.len > 8) val = trim(string((const char*)d.body + 8, d.len - 8));
					return val.empty();
				});
				if (!val.empty()) {
					// el tipo del item es el indice (1-based) dentro de 'keys' cuando el
					// handler es 'mdta'; si no, es un nombre tipo (c)day y se trata aparte
					uint32_t as_num = be32((const uchar*)item.type.data());
					if (as_num >= 1 && as_num <= c.keys.size()) c.ilst_vals[(int)as_num] = val;
					else if (item.type == "\xA9" "day" && c.m->when.empty()) {
						string w = parseDateString(val);
						if (!w.empty()) { c.m->when = w; c.m->when_src = "(c)day"; }
					} else if (item.type == "\xA9" "mak" && c.m->make.empty()) c.m->make = val;
					else if (item.type == "\xA9" "mod" && c.m->model.empty()) c.m->model = val;
					else if (item.type == "\xA9" "swr" && c.m->software.empty()) c.m->software = val;
				}
				return true;
			});
		}
		return true;
	});

	for (const auto& kv : c.ilst_vals) {
		if (kv.first < 1 || (size_t)kv.first > c.keys.size()) continue;
		const string& name = c.keys[kv.first - 1];
		const string& val = kv.second;
		if (name.find("creationdate") != string::npos && c.m->when.empty()) {
			string w = parseDateString(val);
			if (!w.empty()) { c.m->when = w; c.m->when_src = "quicktime.creationdate"; }
		} else if (name.find("make") != string::npos && c.m->make.empty()) c.m->make = val;
		else if (name.find("model") != string::npos && c.m->model.empty()) c.m->model = val;
		else if (name.find("software") != string::npos && c.m->software.empty()) c.m->software = val;
	}
}

void walkUdta(const Box& udta, Ctx& c) {
	forEachChild(udta.body, udta.len, [&](const Box& b) {
		if (b.type == "meta") { walkMeta(b.body, b.len, c); return true; }
		string val = trim(readTextBox(b));
		if (val.empty()) return true;
		if (b.type == "\xA9" "day") {
			string w = parseDateString(val);
			if (!w.empty() && c.m->when.empty()) { c.m->when = w; c.m->when_src = "(c)day"; }
		}
		else if (b.type == "\xA9" "mak" || b.type == "\xA9" "MAK") { if (c.m->make.empty()) c.m->make = val; }
		else if (b.type == "\xA9" "mod" || b.type == "\xA9" "MOD") { if (c.m->model.empty()) c.m->model = val; }
		else if (b.type == "\xA9" "swr") { if (c.m->software.empty()) c.m->software = val; }
		return true;
	});
}

void walkMoov(const vector<uchar>& moov, MediaMeta& m, bool want_samples) {
	Ctx c;
	c.m = &m;
	c.want_samples = want_samples;
	int64_t mvhd_unix = 0;

	forEachChild(moov.data(), moov.size(), [&](const Box& b) {
		if (b.type == "mvhd" && b.len >= 8) {
			int ver = b.body[0];
			uint64_t creation = 0;
			if (ver == 1 && b.len >= 28) creation = be64(b.body + 4);
			else if (b.len >= 20)        creation = be32(b.body + 4);
			if (creation > 0) mvhd_unix = (int64_t)creation - MP4_EPOCH_OFFSET;
		} else if (b.type == "trak") {
			walkTrak(b, c);
		} else if (b.type == "udta") {
			walkUdta(b, c);
		} else if (b.type == "meta") {
			walkMeta(b.body, b.len, c);
		}
		return true;
	});

	// La cadena de texto (si la hay) gana: lleva la hora local explicita de la camara.
	// El mvhd es el respaldo universal — no falta casi nunca, pero unas camaras lo
	// escriben en UTC y otras en local, y no hay forma de saber cual desde el fichero.
	if (m.when.empty()) {
		string w = formatWhen(mvhd_unix);
		if (!w.empty()) { m.when = w; m.when_src = "mvhd"; }
	}

	// Una foto (CR3 de Canon, HEIC) tambien es un ISO-BMFF con pista de imagen: se
	// distingue por el NUMERO DE MUESTRAS, no por la duracion ni por el tamano. Un CR3
	// declara 1 segundo de duracion —es la convencion para una imagen fija— asi que
	// filtrar por duracion los toma por video y les pone extension .CRM, con la que
	// ningun visor los abre. Una pelicula de verdad tiene cientos de muestras.
	if (m.video_samples > 0 && m.video_samples <= 2) m.is_still = true;

	// Ordenar y fundir los rangos de las distintas pistas: en un MP4 van entrelazados
	// (video, audio, metadatos, video, audio...) y sin fundir la lista tendria decenas
	// de miles de tramos diminutos.
	if (!c.tables_broken && !m.payload.empty()) {
		sort(m.payload.begin(), m.payload.end());
		vector<pair<off_t, off_t>> merged;
		for (auto& r : m.payload) {
			if (!merged.empty() && r.first <= merged.back().second)
				merged.back().second = max(merged.back().second, r.second);
			else merged.push_back(r);
		}
		m.payload.swap(merged);
		for (auto& r : m.payload) m.payload_bytes += r.second - r.first;
		m.payload_known = true;
	} else {
		m.payload.clear();
		m.payload_bytes = 0;
		m.payload_known = false;
	}
}

}  // namespace

string MediaMeta::cameraLabel() const {
	// Solo se pone camara cuando de verdad se sabe cual. 'mp42', 'isom', 'qt  ' y demas
	// son marcas de CONTENEDOR, no de fabricante: medio mundo las usa. Meterlas en el
	// nombre daria 737 ficheros llamados "..._mp42_..." sin haber informado de nada
	// (y para 'qt  ' la extension .MOV ya lo dice).
	string s;
	if (!model.empty()) s = model;
	else if (!make.empty()) s = make;
	else if (brand == "XAVC") s = "Sony";
	else if (brand == "crx ") s = "Canon";
	else return "";

	// Un nombre de fichero no aguanta lo que aguanta un campo de metadatos: fuera
	// separadores de ruta, comodines y espacios.
	string r;
	for (char ch : s) {
		unsigned char u = (unsigned char)ch;
		if (u < 0x20 || u > 0x7e) continue;
		if (strchr("\\/:*?\"<>|", ch)) continue;
		r += (ch == ' ') ? '-' : ch;
	}
	while (r.size() && r.back() == '-') r.pop_back();
	if (r.size() > 32) r.resize(32);
	return r;
}

string MediaMeta::extension() const {
	if (brand == "crx ") return is_still ? ".CR3" : ".CRM";
	if (brand == "qt  ") return ".MOV";
	if (brand == "heic" || brand == "mif1") return ".HEIC";
	return ".MP4";
}

MediaMeta readMediaMeta(FileRead& img, off_t beg, off_t end, bool want_samples) {
	MediaMeta m;
	// Un moov de camara son cientos de KB; el tope evita que una cabecera corrupta que
	// declare 4 GB nos haga reservar 4 GB.
	const off_t MAX_MOOV = 96 * 1024 * 1024;

	off_t pos = beg;
	int guard = 0;
	while (pos + 8 <= end && ++guard < 4096) {
		const uchar* h = nullptr;
		int want = (int)min<off_t>(16, end - pos);
		try { h = img.getPtrAt(pos, want); } catch (...) { h = nullptr; }
		if (!h || !printable4(h + 4)) break;

		string type((const char*)h + 4, 4);
		uint64_t size = be32(h);
		int hdr = 8;
		if (size == 1) {
			if (want < 16) break;
			size = be64(h + 8);
			hdr = 16;
		} else if (size == 0) {
			size = (uint64_t)(end - pos);
		}
		if (size < (uint64_t)hdr || pos + (off_t)size > end) break;

		if (type == "ftyp" && size >= 12 && m.brand.empty()) {
			const uchar* f = img.getPtrAt(pos, (int)min<uint64_t>(size, 64));
			if (f) m.brand.assign((const char*)f + 8, 4);
		} else if (type == "moov") {
			off_t body = (off_t)size - hdr;
			if (body > 0 && body <= MAX_MOOV) {
				vector<uchar> buf((size_t)body);
				try {
					img.seek(pos + hdr);
					img.readChar((char*)buf.data(), (size_t)body);
					m.has_moov = true;
					walkMoov(buf, m, want_samples);
				} catch (...) {
					// moov ilegible: se devuelve lo poco que se supo (marca del ftyp)
				}
			}
			break;   // el moov es lo unico que interesa; el mdat son gigas que no hay que tocar
		}
		pos += (off_t)size;
	}
	return m;
}
