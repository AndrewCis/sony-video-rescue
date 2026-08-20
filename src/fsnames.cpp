#include "fsnames.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

#include "common.h"
#include "file.h"

using namespace std;

namespace {

uint16_t le16(const uchar* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t le32(const uchar* p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
uint64_t le64(const uchar* p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }

// Dias desde 1970-01-01 para una fecha civil. Se hace a mano en vez de con mktime porque
// mktime aplica la zona horaria LOCAL de quien ejecuta el programa: la misma imagen
// analizada en Quito y en Madrid daria dos fechas distintas para el mismo fichero.
int64_t daysFromCivil(int y, unsigned m, unsigned d) {
	y -= m <= 2;
	const int64_t era = (y >= 0 ? y : y - 399) / 400;
	const unsigned yoe = (unsigned)(y - era * 400);
	const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + (int64_t)doe - 719468;
}

// Marca de tiempo de exFAT: el formato de DOS de toda la vida, con dos extras.
//   'ms10' son centesimas de segundo (0-199, o sea hasta 2 s) y solo existe para la
//   creacion y la modificacion.
//   'tz' es el desfase horario: bit 7 dice si vale, y los 7 de abajo son cuartos de hora
//   en complemento a 2. Si no vale, la hora es local y no hay forma de saber cual: se
//   devuelve tal cual, que es lo unico honesto.
int64_t exfatTime(uint32_t t, uint8_t ms10, uint8_t tz, bool* tz_known = nullptr) {
	if (tz_known) *tz_known = (tz & 0x80) != 0;
	if (t == 0) return 0;
	const int sec = (int)(t & 0x1F) * 2;
	const int mi  = (int)((t >> 5) & 0x3F);
	const int hr  = (int)((t >> 11) & 0x1F);
	const int day = (int)((t >> 16) & 0x1F);
	const int mon = (int)((t >> 21) & 0x0F);
	const int yr  = (int)((t >> 25) & 0x7F) + 1980;
	if (mon < 1 || mon > 12 || day < 1 || day > 31 || hr > 23 || mi > 59 || sec > 59)
		return 0;
	int64_t e = daysFromCivil(yr, (unsigned)mon, (unsigned)day) * 86400 + hr * 3600 + mi * 60 + sec;
	if (ms10 <= 199) e += ms10 / 100;
	if (tz & 0x80) {
		int q = tz & 0x7F;
		if (q & 0x40) q -= 0x80;      // complemento a 2 de 7 bits
		e -= (int64_t)q * 15 * 60;    // el desfase se RESTA para llegar a UTC
	}
	return e;
}

// El checksum que exFAT guarda en la primera entrada del conjunto, sobre todos los bytes
// del conjunto menos los dos del propio checksum.
//
// EL DETALLE QUE HACE QUE ESTO FUNCIONE CON FICHEROS BORRADOS: al borrar, exFAT apaga el
// bit 7 del byte de tipo de cada entrada (0x85 -> 0x05, 0xC0 -> 0x40, 0xC1 -> 0x41) y NO
// recalcula el checksum. O sea que el checksum guardado sigue siendo el de los bytes
// ORIGINALES. Si se comprueba tal cual, ninguna entrada borrada pasa — y las entradas que
// nos interesan son justamente esas, porque los videos se borraron. Por eso 'restore'
// vuelve a encender ese bit antes de sumar.
uint16_t setChecksum(const uchar* p, size_t bytes, bool restore) {
	uint16_t chk = 0;
	for (size_t i = 0; i < bytes; i++) {
		if (i == 2 || i == 3) continue;   // los dos bytes del checksum no cuentan
		uchar b = p[i];
		if (restore && (i % 32) == 0) b = (uchar)(b | 0x80);
		chk = (uint16_t)(((chk & 1) ? 0x8000 : 0) + (chk >> 1) + b);
	}
	return chk;
}

// UTF-16LE a UTF-8. Los nombres de camara son ASCII, pero la tarjeta pudo pasar por un Mac
// (en el caso real paso: hay ficheros '._C0415.MP4') y un nombre con acentos no tiene por
// que romper nada.
void appendUtf8(string& out, uint32_t cp) {
	if (cp < 0x80) {
		out += (char)cp;
	} else if (cp < 0x800) {
		out += (char)(0xC0 | (cp >> 6));
		out += (char)(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		out += (char)(0xE0 | (cp >> 12));
		out += (char)(0x80 | ((cp >> 6) & 0x3F));
		out += (char)(0x80 | (cp & 0x3F));
	} else {
		out += (char)(0xF0 | (cp >> 18));
		out += (char)(0x80 | ((cp >> 12) & 0x3F));
		out += (char)(0x80 | ((cp >> 6) & 0x3F));
		out += (char)(0x80 | (cp & 0x3F));
	}
}

// Un nombre que sale de un disco NO se puede usar tal cual para escribir un fichero. Estos
// bytes los ha escrito otro programa hace anos y pueden estar medio pisados; un '..' o una
// barra en el sitio equivocado escribe FUERA del destino. Se limpia siempre, aunque el
// nombre venga de una entrada con checksum bueno: el checksum dice que la entrada esta
// entera, no que su contenido sea inofensivo.
string sanitize(const string& raw) {
	string s;
	for (size_t i = 0; i < raw.size(); i++) {
		uchar c = (uchar)raw[i];
		if (c < 0x20 || c == 0x7F) continue;                      // controles
		if (strchr("/\\:*?\"<>|", (char)c) != nullptr) { s += '_'; continue; }
		s += (char)c;
	}
	while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
	while (!s.empty() && s.front() == ' ') s.erase(s.begin());
	if (s == "." || s == "..") s.clear();
	if (s.size() > 200) s.resize(200);
	return s;
}

string isoTime(int64_t e) {
	if (e <= 0) return "";
	int64_t days = e / 86400, rem = e % 86400;
	if (rem < 0) { rem += 86400; days--; }
	// inversa de daysFromCivil
	int64_t z = days + 719468;
	const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
	const unsigned doe = (unsigned)(z - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const int64_t y = (int64_t)yoe + era * 400;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	const unsigned d = doy - (153 * mp + 2) / 5 + 1;
	const unsigned m = mp + (mp < 10 ? 3 : -9);
	char buf[32];
	snprintf(buf, sizeof(buf), "%04lld-%02u-%02u_%02u-%02u-%02u",
	         (long long)(y + (m <= 2 ? 1 : 0)), m, d,
	         (unsigned)(rem / 3600), (unsigned)((rem / 60) % 60), (unsigned)(rem % 60));
	return string(buf);
}

string csvQ(const string& s) {
	string o = "\"";
	for (size_t i = 0; i < s.size(); i++) {
		if (s[i] == '"') o += '"';
		o += s[i];
	}
	o += '"';
	return o;
}

}  // namespace

off_t ExfatGeom::clusterOffset(uint64_t n) const {
	if (!ok || n < 2) return -1;
	if (cluster_count && n - 2 >= (uint64_t)cluster_count) return -1;
	return part_at + (off_t)((uint64_t)heap_off + (n - 2) * cluster_sectors) * (off_t)sector_size;
}

ExfatGeom findExfatBoot(FileRead& f, off_t search_beg, off_t search_end) {
	ExfatGeom g;
	const off_t size = f.length();
	if (search_end <= 0 || search_end > size) search_end = size;
	if (search_beg < 0) search_beg = 0;

	// El boot sector de una particion cae SIEMPRE en un limite de sector, y en la practica
	// en uno de 512 B. Buscar la firma byte a byte encuentra ademas cualquier "EXFAT   "
	// que salga por azar dentro de un video, que sobre 599 GB no es una hipotesis.
	const size_t CHUNK = 16 * 1024 * 1024;
	const size_t OVERLAP = 512;
	vector<uchar> buf(CHUNK + OVERLAP);
	off_t pos = search_beg - (search_beg % 512);

	while (pos < search_end) {
		size_t to_read = to_size_t(min<off_t>((off_t)(CHUNK + OVERLAP), search_end - pos));
		if (to_read < 512) break;
		f.seek(pos);
		f.readChar((char*)buf.data(), to_read);
		for (size_t i = 0; i + 512 <= to_read; i += 512) {
			const uchar* p = buf.data() + i;
			if (memcmp(p + 3, "EXFAT   ", 8) != 0) continue;
			// Los campos tienen que ser coherentes entre si; una firma suelta no basta.
			const uint32_t sec_shift = p[0x6C], clu_shift = p[0x6D];
			if (sec_shift < 9 || sec_shift > 12) continue;
			if (clu_shift > 25 - sec_shift) continue;
			const uint32_t heap = le32(p + 0x58), count = le32(p + 0x5C), root = le32(p + 0x60);
			const uint32_t fat_o = le32(p + 0x50), fat_l = le32(p + 0x54);
			if (!heap || !count || root < 2) continue;
			if (fat_o < 24 || fat_o + fat_l > heap) continue;
			g.ok = true;
			g.part_at = pos + to_int64(i);
			g.fat_off = fat_o;
			g.fat_len = fat_l;
			g.heap_off = heap;
			g.cluster_count = count;
			g.root_cluster = root;
			g.sector_size = 1u << sec_shift;
			g.cluster_sectors = 1u << clu_shift;
			logg(I, "particion exFAT en el offset ", g.part_at, " de la imagen: ",
			     g.sector_size, " B por sector, ", g.clusterBytes() / 1024,
			     " KiB por cluster, raiz en el cluster ", g.root_cluster, "\n");
			return g;
		}
		if (to_read <= OVERLAP) break;
		pos += to_int64(to_read) - to_int64(OVERLAP);
	}
	logg(W, "no se encontro ninguna particion exFAT en la imagen\n");
	return g;
}

vector<FsEntry> scanExfatEntries(FileRead& f, const ExfatGeom& geom, off_t beg, off_t end) {
	vector<FsEntry> out;
	const off_t size = f.length();
	if (end <= 0 || end > size) end = size;
	if (beg < 0) beg = 0;

	// Las entradas van alineadas a 32 B dentro del cluster, y los clusters cuelgan del heap.
	// La alineacion se hace a 32 ABSOLUTOS, no relativa al principio de la particion.
	//
	// POR QUE, y lo que costo la version anterior. El primer intento hacia dos cosas con
	// 'part_at': alinear a el, y usarlo como PRINCIPIO del barrido. Lo segundo es un fallo
	// grave y silencioso:
	//
	//   - Cuando el fichero que se barre NO contiene la particion —el caso normal con
	//     '-fs-geom', donde la geometria sale de otro trozo del clon— 'part_at' puede caer
	//     mas alla del final del fichero, y entonces NO SE BARRE NADA. Sin error: cero
	//     entradas, que es indistinguible de "no habia ninguna". El banco lo caza con un
	//     clon partido en dos: la entrada exclusiva del segundo trozo desaparecia.
	//   - Y cuando si cabe, se salta todo lo que hay antes. En el clon real eso son los
	//     primeros 210 MB del fichero grande.
	//
	// Alinear a 32 absolutos es equivalente y no depende de nada: 'part_at' esta alineado a
	// sector (512 B) y los clusters tambien, o sea que todo multiplo de 32 dentro de la
	// particion sigue siendolo contado desde el principio del fichero — siempre que el clon
	// empiece en un multiplo de 32, que lo cumple cualquiera hecho por bloques.
	off_t pos = beg - (beg % 32);

	const size_t CHUNK = 64 * 1024 * 1024;
	const size_t OVERLAP = 19 * 32;   // un conjunto son como mucho 1 + 1 + 17 entradas
	vector<uchar> buf(CHUNK + OVERLAP);

	off_t hits = 0, checked = 0;
	int last_pct = -1;
	while (pos < end) {
		size_t to_read = to_size_t(min<off_t>((off_t)(CHUNK + OVERLAP), end - pos));
		if (to_read < OVERLAP) break;
		f.seek(pos);
		f.readChar((char*)buf.data(), to_read);

		for (size_t i = 0; i + OVERLAP <= to_read; i += 32) {
			const uchar* p = buf.data() + i;
			// Descarte barato: el tipo de la primera entrada. 0x85 en uso, 0x05 borrada.
			const uchar t0 = p[0];
			if (t0 != 0x85 && t0 != 0x05) continue;
			const uchar sec_count = p[1];
			if (sec_count < 2 || sec_count > 18) continue;
			const uchar t1 = p[32];
			if (t1 != 0xC0 && t1 != 0x40) continue;
			const uchar t2 = p[64];
			if (t2 != 0xC1 && t2 != 0x41) continue;
			checked++;

			const size_t bytes = (size_t)(sec_count + 1) * 32;
			if (i + bytes > to_read) continue;
			const bool deleted = (t0 == 0x05);
			const uint16_t want = le16(p + 2);
			if (setChecksum(p, bytes, deleted) != want) continue;

			// A partir de aqui la entrada esta INTACTA, no solo "tiene la pinta".
			const uchar* st = p + 32;
			const uchar name_len = st[3];
			if (name_len == 0 || name_len > 255) continue;
			const uint32_t first_cl = le32(st + 20);
			const uint64_t data_len = le64(st + 24);
			const uint64_t valid_len = le64(st + 8);

			string raw;
			size_t got = 0;
			for (size_t e = 2; e <= sec_count && got < name_len; e++) {
				const uchar* ne = p + e * 32;
				if (ne[0] != 0xC1 && ne[0] != 0x41) break;
				for (size_t c = 2; c < 32 && got < name_len; c += 2, got++) {
					uint32_t cp = le16(ne + c);
					if (cp == 0) { got = name_len; break; }
					if (cp >= 0xD800 && cp < 0xDC00 && c + 2 < 32) {
						uint32_t lo = le16(ne + c + 2);
						if (lo >= 0xDC00 && lo < 0xE000) {
							cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
							c += 2; got++;
						}
					}
					appendUtf8(raw, cp);
				}
			}
			FsEntry fe;
			fe.name = sanitize(raw);
			if (fe.name.empty()) continue;
			fe.bytes = data_len;
			fe.valid_bytes = valid_len;
			fe.first_cluster = first_cl;
			fe.disk_off = geom.ok ? geom.clusterOffset(first_cl) : -1;
			fe.created = exfatTime(le32(p + 8), p[20], p[22], &fe.tz_known);
			fe.modified = exfatTime(le32(p + 12), p[21], p[23]);
			fe.deleted = deleted;
			fe.contiguous = (st[1] & 0x02) != 0;
			fe.is_dir = (le16(p + 4) & 0x10) != 0;
			fe.entry_at = pos + to_int64(i);
			out.push_back(fe);
			hits++;
		}
		if (to_read <= OVERLAP) break;
		pos += to_int64(to_read) - to_int64(OVERLAP);

		const int pct = end > beg ? (int)((pos - beg) * 100 / (end - beg)) : 100;
		if (pct != last_pct && pct % 10 == 0) {
			logg(I, "  ", pct, "%  (", hits, " entradas)\n");
			last_pct = pct;
		}
	}
	logg(I, "candidatos con la forma correcta: ", checked, "; de esos, con el checksum bueno: ",
	     hits, "\n");
	return out;
}

int fsNamesReport(const string& image, off_t map_origin, const string& geom_from) {
	// map_origin llega a -1 cuando nadie lo pidio. Tratarlo como un numero de verdad resta
	// uno a cada offset y produce una columna entera desplazada un byte: pequena, silenciosa
	// y suficiente para que ningun emparejamiento cuadre nunca.
	if (map_origin < 0) map_origin = 0;

	FileRead f(image);
	logg(I, "buscando el sistema de ficheros dentro de ", image, " (", f.length(), " bytes)\n");

	ExfatGeom geom;
	if (!geom_from.empty()) {
		// El boot sector vive en otro fichero (el primer GiB del clon). Se lee de ahi y se
		// usa aqui: la geometria es del DISCO, no del trozo que se este barriendo.
		try {
			FileRead gf(geom_from);
			geom = findExfatBoot(gf);
			if (geom.ok)
				logg(I, "geometria tomada de ", geom_from, "\n");
		} catch (...) {
			logg(W, "no se pudo abrir ", geom_from, " para leer la geometria\n");
		}
	} else {
		geom = findExfatBoot(f);
	}
	if (!geom.ok) {
		logg(W, "sin particion exFAT no se puede convertir un 'primer cluster' en un offset:\n");
		logg(W, "  las entradas se listan igual, pero SIN offset, asi que no se pueden\n");
		logg(W, "  emparejar con el censo. Si el principio del disco esta en otro fichero\n");
		logg(W, "  (el clonador parte el primer GiB), pasalo con '-fs-geom <fichero>'.\n");
	}

	off_t beg = 0, end = f.length();
	if (g_range_start != kRangeUnset && g_range_start > 0) beg = min<off_t>(g_range_start, end);
	if (g_range_end != kRangeUnset && g_range_end > 0 &&
	    g_range_end != numeric_limits<int64_t>::max())
		end = min<off_t>(g_range_end, f.length());
	if (end < beg) end = beg;

	vector<FsEntry> all = scanExfatEntries(f, geom, beg, end);

	// EL FICHERO DE LA GEOMETRIA TAMBIEN TIENE ENTRADAS, y no barrerlo pierde nombres.
	//
	// El clonador parte el disco en dos: el primer GiB por un lado y el resto por otro. La
	// particion exFAT arranca dentro del primero, asi que ese trozo se pasa con '-fs-geom'
	// para poder convertir clusters en offsets... y hasta ahora se leia SOLO su boot
	// sector. Pero ahi dentro tambien hay entradas de directorio — el directorio raiz vive
	// justo despues del boot sector— y esas son las de los ficheros mas antiguos.
	//
	// MEDIDO sobre el clon real: barrer tambien el primer GiB aporta 38 nombres, y NINGUNO
	// de ellos aparecia ya en los del fichero grande. La cobertura pasa de 368 a 406 de los
	// 1015 clips del censo, un 10 % mas, por leer 1 GiB de mas.
	//
	// Los offsets de cluster que salen de aqui son los mismos —la geometria es del DISCO,
	// no del trozo— asi que se pueden mezclar sin tocar nada. Lo unico que NO es comparable
	// es 'entrada_en', que dice donde estaba la propia entrada dentro de SU fichero; se
	// deja como esta porque solo sirve para volver a mirarla a mano.
	if (!geom_from.empty() && geom_from != image &&
	    g_range_start == kRangeUnset && g_range_end == kRangeUnset) {
		try {
			FileRead gf(geom_from);
			logg(I, "barriendo tambien ", geom_from, " (", gf.length(), " bytes): ahi vive el "
			        "directorio raiz\n");
			vector<FsEntry> mas = scanExfatEntries(gf, geom, 0, 0);
			logg(I, "  ", mas.size(), " entradas mas\n");
			all.insert(all.end(), mas.begin(), mas.end());
		} catch (...) {
			logg(W, "no se pudo barrer ", geom_from, "; se sigue solo con ", image, "\n");
		}
	}

	// Una entrada puede aparecer dos veces: exFAT guarda una copia de seguridad de la FAT y
	// algunos formateadores dejan restos del directorio anterior. Se deduplica por
	// (nombre, primer cluster, tamano), que es lo que identifica a un fichero.
	sort(all.begin(), all.end(), [](const FsEntry& a, const FsEntry& b) {
		if (a.first_cluster != b.first_cluster) return a.first_cluster < b.first_cluster;
		if (a.name != b.name) return a.name < b.name;
		return a.bytes < b.bytes;
	});
	all.erase(unique(all.begin(), all.end(), [](const FsEntry& a, const FsEntry& b) {
		          return a.first_cluster == b.first_cluster && a.name == b.name &&
		                 a.bytes == b.bytes;
	          }),
	          all.end());

	int dirs = 0, files = 0, deleted = 0;
	for (size_t i = 0; i < all.size(); i++) {
		if (all[i].is_dir) dirs++; else files++;
		if (all[i].deleted) deleted++;
	}

	const string out_path = image + ".fsnames.csv";
	ofstream o(out_path.c_str(), ios::binary);
	if (!o) {
		logg(E, "no se pudo escribir ", out_path, "\n");
		return 1;
	}
	// Las fechas van DOS veces: en texto para que se pueda leer el CSV con los ojos, y en
	// segundos desde 1970 para que el que lo relea no tenga que volver a parsear una fecha.
	// Reparsear texto de fechas es una fuente de errores gratuita cuando el dato exacto ya
	// se tenia.
	o << "nombre,bytes,MB,primer_cluster,offset_disco,offset_imagen,creado,modificado,"
	     "borrado,contiguo,es_carpeta,entrada_en,creado_epoch,modificado_epoch,zona_horaria\n";
	for (size_t i = 0; i < all.size(); i++) {
		const FsEntry& e = all[i];
		// El censo habla de offsets de la IMAGEN y el sistema de ficheros de offsets del
		// DISCO. Restar el origen es lo unico que hace que se puedan comparar; sin esto los
		// dos numeros son correctos y no casan nunca.
		const off_t in_img = (e.disk_off < 0) ? -1 : e.disk_off - map_origin;
		o << csvQ(e.name) << "," << e.bytes << "," << (e.bytes / (1024 * 1024)) << ","
		  << e.first_cluster << "," << (long long)e.disk_off << "," << (long long)in_img << ","
		  << csvQ(isoTime(e.created)) << "," << csvQ(isoTime(e.modified)) << ","
		  << (e.deleted ? 1 : 0) << "," << (e.contiguous ? 1 : 0) << "," << (e.is_dir ? 1 : 0)
		  << "," << (long long)e.entry_at << "," << (long long)e.created << ","
		  << (long long)e.modified << "," << (e.tz_known ? 1 : 0) << "\n";
	}
	o.close();

	logg(I, "\n");
	logg(I, all.size(), " entradas de directorio recuperadas: ", files, " ficheros y ", dirs,
	     " carpetas (", deleted, " estaban borradas)\n");
	logg(I, "escrito ", out_path, "\n");
	if (!geom.ok)
		logg(W, "OJO: sin geometria, la columna del offset va vacia y estas entradas no se\n"
		        "     pueden emparejar con el censo todavia\n");
	return 0;
}

vector<FsEntry> readFsNames(const string& path) {
	vector<FsEntry> out;
	ifstream in(path.c_str(), ios::binary);
	if (!in) return out;
	string line;
	if (!getline(in, line)) return out;   // cabecera
	while (getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		// Los campos con comillas son el nombre y las dos fechas; el resto son numeros.
		vector<string> col;
		string cur;
		bool q = false;
		for (size_t i = 0; i < line.size(); i++) {
			const char c = line[i];
			if (q) {
				if (c == '"') {
					if (i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; i++; }
					else q = false;
				} else cur += c;
			} else if (c == '"') {
				q = true;
			} else if (c == ',') {
				col.push_back(cur); cur.clear();
			} else cur += c;
		}
		col.push_back(cur);
		if (col.size() < 15) continue;
		FsEntry e;
		e.name = col[0];
		try {
			e.bytes = (uint64_t)stoll(col[1]);
			e.first_cluster = (uint32_t)stoul(col[3]);
			e.disk_off = (off_t)stoll(col[4]);
		} catch (...) { continue; }
		e.deleted = col[8] == "1";
		e.contiguous = col[9] == "1";
		e.is_dir = col[10] == "1";
		try { e.entry_at = (off_t)stoll(col[11]); } catch (...) {}
		try { e.created = (int64_t)stoll(col[12]); } catch (...) {}
		try { e.modified = (int64_t)stoll(col[13]); } catch (...) {}
		e.tz_known = col[14] == "1";
		out.push_back(e);
	}
	return out;
}
