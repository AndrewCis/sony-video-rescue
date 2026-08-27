#include "rsv_ts.h"

#include <algorithm>
#include <fstream>

#include "mp4.h"
#include "profile.h"
#include "verify.h"
#include "atom.h"
#include "track.h"

using namespace std;

namespace {

// Clasificacion de stream_type de la PMT (ISO 13818-1 + registros ATSC/DVB/BD).
void classifyStreamType(int st, const char*& kind, const char*& codec) {
	switch (st) {
		case 0x01: case 0x02: kind = "video"; codec = "mpeg2"; break;
		case 0x1b:            kind = "video"; codec = "h264";  break;
		case 0x24: case 0x25: kind = "video"; codec = "hevc";  break;
		case 0x03: case 0x04: kind = "audio"; codec = "mp2";   break;
		case 0x0f:            kind = "audio"; codec = "aac";   break;
		case 0x11:            kind = "audio"; codec = "aac-latm"; break;
		case 0x80:            kind = "audio"; codec = "lpcm";  break;   // BD LPCM
		case 0x81: case 0x87: kind = "audio"; codec = "ac3/eac3"; break;
		case 0x06:            kind = "audio"; codec = "priv(ac3/lpcm?)"; break; // PES privado
		default:              kind = "data";  codec = "?";     break;
	}
}

// Devuelve el offset (dentro del paquete, tras el sync) donde empieza el payload,
// o -1 si el paquete no lleva payload. `pkt` apunta al byte de sync (0x47).
int payloadOffset(const uchar* pkt) {
	int afc = (pkt[3] >> 4) & 0x3;      // adaptation_field_control
	if (afc == 0 || afc == 2) return -1; // 0 = reservado, 2 = solo adaptacion (sin payload)
	int off = 4;
	if (afc == 3) {                      // adaptacion + payload: saltar el campo
		int af_len = pkt[4];
		off = 5 + af_len;
	}
	return off <= 187 ? off : -1;
}

// random_access_indicator del campo de adaptacion (pista barata de keyframe).
bool packetHasRandomAccess(const uchar* pkt) {
	int afc = (pkt[3] >> 4) & 0x3;
	if (afc != 2 && afc != 3) return false;
	int af_len = pkt[4];
	if (af_len < 1) return false;
	return (pkt[5] >> 6) & 1;
}

// Timestamp de 33 bits repartido en 5 bytes con bits de marca (ISO 13818-1).
int64_t readTimestamp(const uchar* p) {
	int64_t v = (int64_t)((p[0] >> 1) & 0x07) << 30;
	v |= (int64_t)p[1] << 22;
	v |= (int64_t)((p[2] >> 1) & 0x7F) << 15;
	v |= (int64_t)p[3] << 7;
	v |= (int64_t)((p[4] >> 1) & 0x7F);
	return v;
}

// Recorre los NAL Annex-B de una unidad de acceso: marca keyframe y captura los
// juegos de parametros in-band (ventaja de TS: viajan con el stream, no en un moov).
void scanAnnexB(const vector<uchar>& es, size_t from, bool is_hevc,
                bool& keyframe, vector<uchar>& vps, vector<uchar>& sps, vector<uchar>& pps) {
	if (es.size() <= from + 4) return;
	size_t i = from;
	while (i + 3 < es.size()) {
		// buscar start code 00 00 01
		if (!(es[i] == 0 && es[i + 1] == 0 && es[i + 2] == 1)) { i++; continue; }
		size_t nal_start = i + 3;
		if (nal_start >= es.size()) break;
		// fin del NAL = siguiente start code (o fin del buffer)
		size_t j = nal_start;
		while (j + 3 < es.size() && !(es[j] == 0 && es[j + 1] == 0 && es[j + 2] == 1)) j++;
		size_t nal_end = (j + 3 < es.size()) ? j : es.size();
		size_t nal_len = nal_end > nal_start ? nal_end - nal_start : 0;

		int type;
		if (is_hevc) {
			type = (es[nal_start] >> 1) & 0x3F;
			if (type >= 16 && type <= 23) keyframe = true;          // IRAP (BLA/IDR/CRA)
			if (type == 32 && vps.empty() && nal_len) vps.assign(es.begin() + nal_start, es.begin() + nal_end);
			if (type == 33 && sps.empty() && nal_len) sps.assign(es.begin() + nal_start, es.begin() + nal_end);
			if (type == 34 && pps.empty() && nal_len) pps.assign(es.begin() + nal_start, es.begin() + nal_end);
		} else {
			type = es[nal_start] & 0x1F;
			if (type == 5) keyframe = true;                          // IDR
			if (type == 7 && sps.empty() && nal_len) sps.assign(es.begin() + nal_start, es.begin() + nal_end);
			if (type == 8 && pps.empty() && nal_len) pps.assign(es.begin() + nal_start, es.begin() + nal_end);
		}
		i = nal_end;
	}
}

// Annex-B (start codes) -> NALs con prefijo de longitud de 4 bytes (formato HVCC/AVCC).
// Un track hvc1/avc1 exige este formato en el mdat: los start codes no valen.
void annexBToLengthPrefixed(const vector<uchar>& in, vector<uchar>& out) {
	out.clear();
	const size_t n = in.size();
	auto startCodeAt = [&](size_t p, int& sc_len) -> bool {
		if (p + 3 <= n && in[p] == 0 && in[p + 1] == 0 && in[p + 2] == 1) { sc_len = 3; return true; }
		if (p + 4 <= n && in[p] == 0 && in[p + 1] == 0 && in[p + 2] == 0 && in[p + 3] == 1) { sc_len = 4; return true; }
		return false;
	};

	size_t i = 0;
	int sc = 0;
	while (i < n && !startCodeAt(i, sc)) i++;    // ir al primer start code
	while (i < n) {
		size_t nal_start = i + to_size_t(sc);
		size_t j = nal_start;
		int sc2 = 0;
		while (j < n && !startCodeAt(j, sc2)) j++;
		size_t nal_end = j;
		// los trailing_zero_8bits / cabac_zero_words de relleno no forman parte del NAL
		while (nal_end > nal_start && in[nal_end - 1] == 0) nal_end--;
		size_t len = nal_end > nal_start ? nal_end - nal_start : 0;
		if (len > 0 && len <= 0xFFFFFFFFu) {
			out.push_back((uchar)(len >> 24));
			out.push_back((uchar)(len >> 16));
			out.push_back((uchar)(len >> 8));
			out.push_back((uchar)len);
			out.insert(out.end(), in.begin() + nal_start, in.begin() + nal_end);
		}
		if (j >= n) break;
		i = j;
		sc = sc2;
	}
}

}  // namespace

TsGrid detectTsPacketSize(const uchar* data, size_t len) {
	TsGrid best;
	if (!data || len < 1024) return best;
	// `sync_off` es el offset ABSOLUTO (en el buffer) del primer byte de sync; los
	// paquetes caen en sync_off + k*stride. Se prueban TODAS las fases dentro de los
	// primeros paquetes, no solo 0 y 4: un fragmento carveado puede empezar a mitad
	// de paquete, y una region danada al principio puede desplazar la primera fase
	// valida. Se puntua por la racha mas larga de syncs consecutivos (mas robusto
	// que un porcentaje sobre una ventana fija).
	const int strides[] = {188, 192, 204};
	int best_score = 0;
	const size_t scan_cap = min(len, to_size_t(4 * 1024 * 1024));

	for (int stride : strides) {
		size_t max_phase = min(to_size_t(stride) * 2, scan_cap > 1 ? scan_cap - 1 : 0);
		for (size_t start = 0; start < max_phase; ++start) {
			if (data[start] != 0x47) continue;
			int run = 0;
			for (size_t p = start; p < scan_cap && run < 2000; p += stride, ++run) {
				if (data[p] != 0x47) break;
			}
			if (run < 8) continue;                  // 8 paquetes seguidos = senal creible
			int score = run * 1000 - (int)start;    // racha manda; a igualdad, fase mas temprana
			if (score > best_score) {
				best_score = score;
				best.stride = stride;
				best.sync_off = (int)start;
			}
		}
		if (best_score >= 2000 * 1000 - 4096) break;  // racha maxima: no hace falta seguir
	}
	return best;
}

namespace {
// CRC-32/MPEG-2 (poly 0x04C11DB7, init 0xFFFFFFFF, sin xor final). Una seccion PSI
// es valida cuando el CRC calculado sobre sus 3+section_length bytes da 0.
uint32_t crc32Mpeg(const uchar* d, size_t n) {
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; i++) {
		crc ^= (uint32_t)d[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
	}
	return crc;
}
}  // namespace

TsProgram parseTsProgram(const uchar* data, size_t len, const TsGrid& grid) {
	TsProgram prog;
	if (!grid.ok()) return prog;

	// El payload util de un paquete son 188 bytes desde el sync (en M2TS/FEC el resto
	// son ATS/paridad: NO forman parte de la seccion). Devuelve el puntero al inicio
	// de la seccion y cuantos bytes de ella caben en este paquete.
	auto sectionStart = [&](const uchar* pkt, const uchar*& out_s, int& out_avail) -> bool {
		bool pusi = (pkt[1] >> 6) & 1;   // payload_unit_start_indicator
		if (!pusi) return false;
		if ((pkt[3] >> 6) & 0x3) return false;  // transport_scrambling_control != 0
		int po = payloadOffset(pkt);
		if (po < 0 || po >= 188) return false;
		int ptr = pkt[po];               // pointer_field
		int base = po + 1 + ptr;
		if (base < 0 || base + 8 > 188) return false;
		out_s = pkt + base;
		out_avail = 188 - base;
		return true;
	};

	// Una seccion PSI solo se acepta si esta COMPLETA en el paquete y su CRC-32 cuadra.
	// Asi una copia danada se descarta y se prueba la siguiente: el TS repite PAT/PMT
	// cada ~100 ms, asi que hay cientos de copias; quedarse con la primera tiraba por
	// la borda la mayor ventaja del formato.
	auto sectionOk = [&](const uchar* s, int avail, int table_id, int& out_section_len) -> bool {
		if (s[0] != table_id) return false;
		if (!(s[1] & 0x80)) return false;                 // section_syntax_indicator
		int section_len = ((s[1] & 0x0f) << 8) | s[2];
		if (section_len < 9 || 3 + section_len > avail) return false;  // no cabe: no la usamos
		if (!(s[5] & 0x01)) return false;                 // current_next_indicator
		if (crc32Mpeg(s, to_size_t(3 + section_len)) != 0) return false;
		out_section_len = section_len;
		return true;
	};

	int pat_candidates = 0, pmt_candidates = 0;

	// Pasada 1: PAT (PID 0) -> pmt_pid. Se prueban copias sucesivas hasta dar con una valida.
	for (size_t p = to_size_t(grid.sync_off); p + 188 <= len && prog.pmt_pid < 0; p += grid.stride) {
		const uchar* pkt = data + p;
		if (pkt[0] != 0x47) continue;
		int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
		if (pid != 0) continue;
		const uchar* s; int avail; int section_len;
		if (!sectionStart(pkt, s, avail)) continue;
		pat_candidates++;
		if (!sectionOk(s, avail, 0x00, section_len)) continue;
		int loop_end = 3 + section_len - 4;            // sin el CRC
		for (int i = 8; i + 4 <= loop_end; i += 4) {
			int program = (s[i] << 8) | s[i + 1];
			int pmt = ((s[i + 2] & 0x1f) << 8) | s[i + 3];
			if (program != 0 && pmt >= 0x10 && pmt <= 0x1ffe) { prog.pmt_pid = pmt; break; }
		}
	}
	if (prog.pmt_pid < 0) {
		if (pat_candidates) logg(V, "TS: ", pat_candidates, " candidatas a PAT, ninguna valida (CRC/limites)\n");
		return prog;
	}

	// Pasada 2: PMT -> streams. Solo se para cuando se obtiene un programa USABLE;
	// una copia danada (CRC malo, longitudes incoherentes) se descarta y se sigue.
	for (size_t p = to_size_t(grid.sync_off); p + 188 <= len && !prog.ok(); p += grid.stride) {
		const uchar* pkt = data + p;
		if (pkt[0] != 0x47) continue;
		int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
		if (pid != prog.pmt_pid) continue;
		const uchar* s; int avail; int section_len;
		if (!sectionStart(pkt, s, avail)) continue;
		pmt_candidates++;
		if (!sectionOk(s, avail, 0x02, section_len)) continue;

		int prog_info_len = ((s[10] & 0x0f) << 8) | s[11];
		int i = 12 + prog_info_len;
		int loop_end = 3 + section_len - 4;            // sin el CRC
		if (i > loop_end) continue;                    // longitudes incoherentes: otra copia

		// estado tentativo: solo se adopta si esta copia rinde un video PID
		TsProgram cand;
		cand.pmt_pid = prog.pmt_pid;
		cand.pcr_pid = ((s[8] & 0x1f) << 8) | s[9];
		while (i + 5 <= loop_end) {
			int st = s[i];
			int epid = ((s[i + 1] & 0x1f) << 8) | s[i + 2];
			int es_info_len = ((s[i + 3] & 0x0f) << 8) | s[i + 4];
			TsStream ts;
			ts.pid = epid;
			ts.stream_type = st;
			classifyStreamType(st, ts.kind, ts.codec);
			cand.streams.push_back(ts);
			if (string(ts.kind) == "video" && cand.video_pid < 0) { cand.video_pid = epid; cand.video_type = st; }
			if (string(ts.kind) == "audio" && cand.audio_pid < 0) { cand.audio_pid = epid; cand.audio_type = st; }
			i += 5 + es_info_len;
		}
		if (cand.ok()) prog = cand;
	}
	if (!prog.ok() && pmt_candidates)
		logg(V, "TS: ", pmt_candidates, " candidatas a PMT, ninguna con PID de video valido\n");
	return prog;
}

bool demuxTsVideo(const string& filename, const string& es_path, DemuxedEs& out,
                  off_t range_start, off_t range_end, bool length_prefixed) {
	ifstream f(filename, ios::binary);
	if (!f) { logg(E, "no se pudo abrir ", filename, "\n"); return false; }
	f.seekg(0, ios::end);
	off_t fsize = (off_t)f.tellg();
	if (range_end < 0 || range_end > fsize) range_end = fsize;
	if (range_start < 0) range_start = 0;

	// Reticula y PIDs desde la cabecera del rango
	f.seekg(range_start, ios::beg);
	size_t head = to_size_t(min<off_t>(range_end - range_start, 8 * 1024 * 1024));
	vector<uchar> hb(head);
	f.read((char*)hb.data(), head);
	head = (size_t)f.gcount();

	TsGrid grid = detectTsPacketSize(hb.data(), head);
	if (!grid.ok()) { logg(W, "no parece MPEG-TS\n"); return false; }
	TsProgram prog = parseTsProgram(hb.data(), head, grid);
	if (!prog.ok()) { logg(W, "no se encontro PID de video (PAT/PMT)\n"); return false; }

	out.es_path = es_path;
	out.stream_type = prog.video_type;
	out.is_hevc = (prog.video_type == 0x24 || prog.video_type == 0x25);
	out.samples.clear();
	out.stats = DemuxStats();

	ofstream es(es_path, ios::binary | ios::trunc);
	if (!es) { logg(E, "no se pudo crear el ES ", es_path, "\n"); return false; }

	// Primera posicion de la reticula. OJO: detectTsPacketSize corrio sobre un buffer
	// que empieza en range_start, asi que grid.sync_off es RELATIVO a range_start (no
	// un offset absoluto del fichero). Confundirlo rompe cualquier carving con
	// range_start != 0 (todo el barrido queda desalineado y no se ve ni un sync).
	off_t pos0 = range_start + (off_t)grid.sync_off;

	// Topes duros: la entrada puede estar danada o ser hostil. Un PES sin PUSI de
	// cierre haria crecer `pes` sin limite (imagenes de disco de decenas de GB), y un
	// PUSI en cada paquete inflaria `samples`. Ambos casos se cortan y se contabilizan.
	const size_t kMaxPesBytes = 64u * 1024 * 1024;   // un frame 4K intra rara vez pasa de ~20 MB
	const size_t kMaxSamples  = 8u * 1000 * 1000;    // ~92 h a 24 fps

	vector<uchar> pes;              // payload ES del PES en curso
	int64_t cur_pts = -1, cur_dts = -1;
	bool cur_ra = false;
	off_t es_off = 0;
	int last_cc = -1;
	int hdr_pending = 0;            // bytes de cabecera PES que faltan por consumir
	bool es_write_failed = false;
	bool caps_hit = false;
	// Marcado de dano: cualquier perdida de sync o salto de continuidad contamina el
	// PES en curso Y el siguiente (los bytes perdidos pueden cruzar la frontera).
	bool cur_damaged = false;
	bool carry_damage = false;

	vector<uchar> conv;             // buffer de conversion a prefijo de longitud
	auto flushPes = [&]() {
		if (pes.empty()) return;
		if (out.samples.size() >= kMaxSamples) { pes.clear(); caps_hit = true; return; }
		DemuxedSample s;
		s.pts = cur_pts;
		s.dts = (cur_dts >= 0) ? cur_dts : cur_pts;
		s.keyframe = cur_ra;
		s.damaged = cur_damaged;
		// el escaneo de keyframe/parametros SIEMPRE se hace sobre el Annex-B original
		scanAnnexB(pes, 0, out.is_hevc, s.keyframe, out.vps, out.sps, out.pps);

		const vector<uchar>* wr = &pes;
		if (length_prefixed) { annexBToLengthPrefixed(pes, conv); wr = &conv; }

		s.off = es_off;
		s.size = (uint)min(wr->size(), to_size_t(0xFFFFFFFFu));  // sin truncacion silenciosa
		if (!wr->empty()) {
			es.write((const char*)wr->data(), wr->size());
			if (!es) es_write_failed = true;         // disco lleno / error de E/S
			es_off += (off_t)wr->size();
			out.stats.es_bytes += (int64_t)wr->size();
			out.samples.push_back(s);
		}
		pes.clear();
	};

	// Anexa payload al PES en curso respetando el tope.
	auto appendPes = [&](const uchar* p, int n) {
		if (n <= 0) return;
		if (pes.size() + to_size_t(n) > kMaxPesBytes) {
			if (!caps_hit) {
				logg(W, "TS: PES sin cierre supero ", kMaxPesBytes / (1024 * 1024),
					" MB (entrada danada?); se descarta y se resincroniza\n");
				caps_hit = true;
			}
			pes.clear();
			out.stats.pes_incomplete++;
			return;
		}
		pes.insert(pes.end(), p, p + n);
	};

	// Resync + rechazo de intrusos (paso 1.7): al carvear una imagen, la grabacion
	// puede estar FRAGMENTADA (hueco de relleno en medio, y el siguiente fragmento con
	// otra fase de reticula) y ademas puede haber OTRA grabacion intercalada con los
	// mismos PIDs. Sin re-enganche solo se recupera el primer fragmento; sin rechazo,
	// los frames del intruso se cuelan como si fueran de esta grabacion.
	int stride = grid.stride;
	int lost_run = 0;
	int64_t last_good_pts = -1;      // ultimo PTS aceptado (oraculo de pertenencia)
	bool just_relocked = false;
	const int kResyncAfter = 8;      // paquetes seguidos sin sync -> re-enganchar
	const double kMaxFwdJumpSec = 5.0;

	size_t CHUNK = to_size_t(64 * 1024 * 1024 / stride) * stride;
	vector<uchar> buf(CHUNK);
	for (off_t base = pos0; base < range_end; ) {
		f.seekg(base, ios::beg);
		size_t want = to_size_t(min<off_t>((off_t)CHUNK, range_end - base));
		f.read((char*)buf.data(), want);
		size_t got = (size_t)f.gcount();
		if (got < to_size_t(stride)) break;

		bool need_relock = false;
		size_t o = 0;
		for (; o + to_size_t(stride) <= got; o += to_size_t(stride)) {
			const uchar* pkt = buf.data() + o;
			if (pkt[0] != 0x47) {
				out.stats.packets_lost_sync++;
				cur_damaged = carry_damage = true;   // bytes perdidos: contamina este PES y el siguiente
				if (++lost_run >= kResyncAfter) { need_relock = true; break; }
				continue;
			}
			lost_run = 0;
			out.stats.packets_seen++;

			int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
			if (pid != prog.video_pid) continue;
			out.stats.video_packets++;

			if ((pkt[3] >> 6) & 0x3) { cur_damaged = carry_damage = true; continue; }  // scrambled
			if (pkt[1] & 0x80) {                                        // transport_error_indicator
				out.stats.cc_errors++;
				cur_damaged = carry_damage = true;
				continue;
			}

			int po = payloadOffset(pkt);
			int cc = pkt[3] & 0x0F;
			bool duplicate = false;
			if (po >= 0) {  // el cc solo avanza en paquetes con payload
				if (last_cc >= 0) {
					if (cc == last_cc) duplicate = true;               // repeticion LEGAL (ISO 13818-1)
					else if (cc != ((last_cc + 1) & 0x0F)) {
						out.stats.cc_errors++;
						cur_damaged = carry_damage = true;             // se perdieron paquetes de video
					}
				}
				last_cc = cc;
			}
			if (po < 0) continue;
			if (duplicate) continue;             // no reinyectar: duplicaria bytes en el ES

			bool pusi = (pkt[1] >> 6) & 1;
			const uchar* pay = pkt + po;
			int pay_len = min(stride - po, 188 - po);  // el paquete util son 188 B desde el sync
			if (pay_len <= 0) continue;

			// Tras un re-enganche hay que comprobar que lo que sigue PERTENECE a esta
			// grabacion: en una imagen puede haber OTRA intercalada con los mismos PIDs,
			// y su PTS no continua el nuestro (retrocede o salta lejos). Es el
			// equivalente TS del rechazo por timecode del camino Sony. Mientras no
			// encaje se sigue caminando la reticula (barato); NO se re-engancha otra vez
			// desde el mismo sitio, que era un bucle infinito.
			if (just_relocked && last_good_pts >= 0) {
				if (!pusi) continue;                     // esperamos el inicio de un PES
				int64_t cand = -1;
				if (pay_len >= 14 && pay[0] == 0 && pay[1] == 0 && pay[2] == 1
				    && (pay[6] & 0xC0) == 0x80 && ((pay[7] >> 6) & 0x3) >= 2
				    && (pay[9] & 0xF0) >= 0x20)
					cand = readTimestamp(pay + 9);
				if (cand < 0) continue;                  // sin PTS no se puede juzgar
				double gap = (double)(cand - last_good_pts) / 90000.0;
				if (gap < -0.5 || gap > kMaxFwdJumpSec) {
					out.stats.foreign_rejected++;
					continue;                            // de otra grabacion: saltar
				}
				just_relocked = false;                   // encaja: la grabacion continua aqui
			}

			if (pusi) {
				flushPes();
				if (es_write_failed) break;
				cur_pts = cur_dts = -1;
				cur_ra = packetHasRandomAccess(pkt);
				cur_damaged = carry_damage;   // el PES nuevo hereda el dano pendiente
				carry_damage = false;
				hdr_pending = 0;
				// cabecera PES: 00 00 01 <stream_id> <len16> <flags1> <flags2> <hdrlen>
				bool hdr_ok = pay_len >= 9 && pay[0] == 0 && pay[1] == 0 && pay[2] == 1
					&& (pay[3] & 0xF0) == 0xE0        // stream_id de video (0xE0-0xEF)
					&& (pay[6] & 0xC0) == 0x80;       // marca '10' de la cabecera opcional
				if (hdr_ok) {
					int flags = pay[7];
					int hdr_len = pay[8];
					int ts_flags = (flags >> 6) & 0x3;
					// bits de marca de PTS/DTS: '0010'/'0011' en PTS y '0001' en DTS
					if (ts_flags == 2 && pay_len >= 14 && (pay[9] & 0xF0) == 0x20) {
						cur_pts = readTimestamp(pay + 9);
					} else if (ts_flags == 3 && pay_len >= 19 && (pay[9] & 0xF0) == 0x30
					           && (pay[14] & 0xF0) == 0x10) {
						cur_pts = readTimestamp(pay + 9);
						cur_dts = readTimestamp(pay + 14);
					}
					if (cur_pts >= 0) last_good_pts = cur_pts;
					int es_start = 9 + hdr_len;
					if (es_start <= pay_len) {
						appendPes(pay + es_start, pay_len - es_start);
					} else {
						// la cabecera opcional se prolonga al siguiente paquete: hay que
						// consumir el resto ahi en vez de meterlo en el ES como si fuera video
						hdr_pending = es_start - pay_len;
						out.stats.pes_incomplete++;
					}
				} else {
					// PUSI sin cabecera PES valida: dano. No inyectamos basura al ES.
					out.stats.pes_incomplete++;
					cur_damaged = true;
				}
			} else {
				if (hdr_pending > 0) {                 // resto de una cabecera partida
					int skip = min(hdr_pending, pay_len);
					hdr_pending -= skip;
					appendPes(pay + skip, pay_len - skip);
				} else if (!pes.empty() || !out.samples.empty()) {
					appendPes(pay, pay_len);
				}
			}
		}
		if (es_write_failed) break;

		if (need_relock) {
			// Buscar la proxima reticula valida a partir de donde se perdio el sync.
			// La fase puede ser distinta (el fragmento siguiente empieza en otro sitio).
			flushPes();
			pes.clear();
			last_cc = -1;
			hdr_pending = 0;
			cur_damaged = carry_damage = true;

			off_t from = base + (off_t)o;
			bool relocked = false;
			const size_t WIN = 8 * 1024 * 1024;
			vector<uchar> win(WIN);
			while (from < range_end && !relocked) {
				f.seekg(from, ios::beg);
				size_t wn = to_size_t(min<off_t>((off_t)WIN, range_end - from));
				f.read((char*)win.data(), wn);
				wn = (size_t)f.gcount();
				if (wn < 4096) break;
				TsGrid g2 = detectTsPacketSize(win.data(), wn);
				if (g2.ok()) {
					base = from + (off_t)g2.sync_off;
					if (g2.stride != stride) {
						stride = g2.stride;
						CHUNK = to_size_t(64 * 1024 * 1024 / stride) * stride;
						buf.assign(CHUNK, 0);
					}
					lost_run = 0;
					just_relocked = true;
					out.stats.resyncs++;
					relocked = true;
					break;
				}
				from += (off_t)(wn > 4096 ? wn - 4096 : wn);   // solape por si la isla cruza
			}
			if (!relocked) break;      // no hay mas TS en el rango
			continue;
		}
		base += (off_t)got;
	}
	flushPes();
	es.flush();
	if (!es) es_write_failed = true;
	es.close();

	if (es_write_failed) {
		logg(E, "fallo al escribir el ES (disco lleno?): ", es_path, "\n");
		return false;
	}
	if (caps_hit) logg(W, "TS: se alcanzaron topes de seguridad (entrada danada); ver estadisticas\n");
	return !out.samples.empty();
}

void rsvTsDemux(const string& filename) {
	string es_path = g_dst_path.size()
		? (g_dst_path + "/" + filename.substr(filename.find_last_of("/\\") + 1) + ".es")
		: (filename + ".es");
	DemuxedEs d;
	logg(I, "TS demux: ", filename, " -> ", es_path, "\n");
	if (!demuxTsVideo(filename, es_path, d)) { logg(E, "demux fallido\n"); return; }

	logg(I, "  codec: ", (d.is_hevc ? "HEVC" : "H.264"), " (stream_type ", hexIf(d.stream_type), ")\n");
	logg(I, "  paquetes TS: ", d.stats.packets_seen, " (video: ", d.stats.video_packets,
		", sin sync: ", d.stats.packets_lost_sync, ", saltos de continuidad: ", d.stats.cc_errors, ")\n");
	logg(I, "  muestras (frames): ", d.samples.size(), ", keyframes: ", d.keyframes(), "\n");
	logg(I, "  ES escrito: ", d.stats.es_bytes, " bytes\n");
	logg(I, "  parametros in-band: VPS ", d.vps.size(), " B, SPS ", d.sps.size(), " B, PPS ", d.pps.size(), " B\n");
	if (!d.samples.empty()) {
		auto& a = d.samples.front();
		auto& z = d.samples.back();
		logg(I, "  primer PTS: ", a.pts, " (dts ", a.dts, "), ultimo PTS: ", z.pts, "\n");
		if (a.pts >= 0 && z.pts > a.pts)
			logg(I, "  duracion aprox: ", (double)(z.pts - a.pts) / 90000.0, " s (PTS @90kHz)\n");
		logg(I, "  PES incompletos/anomalos: ", d.stats.pes_incomplete, "\n");
	}
}

// ---- Paso 1.5: audio AAC ----------------------------------------------------

namespace {
const int kAacRates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
                           16000, 12000, 11025, 8000, 7350, 0, 0, 0};

// Lee una cabecera ADTS (7 o 9 bytes). Devuelve la longitud TOTAL del frame (con
// cabecera) o 0 si no hay syncword valido.
int parseAdts(const uchar* p, size_t avail, AacInfo& info, int& hdr_len) {
	if (avail < 7) return 0;
	if (p[0] != 0xFF || (p[1] & 0xF0) != 0xF0) return 0;
	int protection_absent = p[1] & 1;
	hdr_len = protection_absent ? 7 : 9;
	int prof = (p[2] >> 6) & 3;
	int sfi = (p[2] >> 2) & 0xF;
	int ch = ((p[2] & 1) << 2) | ((p[3] >> 6) & 3);
	int flen = ((p[3] & 3) << 11) | (p[4] << 3) | ((p[5] >> 5) & 7);
	if (flen < hdr_len || kAacRates[sfi] == 0 || ch < 1 || ch > 8) return 0;
	if (!info.ok) {
		info.obj_type = prof + 1;          // ADTS profile = objectType - 1
		info.sf_index = sfi;
		info.sample_rate = kAacRates[sfi];
		info.channels = ch;
		info.ok = true;
	}
	return flen;
}

// AC-3 (ATSC A/52). syncinfo: syncword 0x0B77, crc1(16), fscod(2), frmsizecod(6);
// bsi: bsid(5), bsmod(3), acmod(3), [bits dependientes de acmod], lfeon(1).
// El tamano del frame sale de la tabla frmsizecod x fscod, en PALABRAS de 16 bits.
const int kAc3Rates[4] = { 48000, 44100, 32000, 0 };
const int kAc3Channels[8] = { 2, 1, 2, 3, 3, 4, 4, 5 };   // por acmod, sin el LFE
// palabras por syncframe a 48 kHz, indexado por frmsizecod>>1 (A/52 tabla 5.18)
const int kAc3Words48[19] = { 64, 80, 96, 112, 128, 160, 192, 224, 256,
                              320, 384, 448, 512, 640, 768, 896, 1024, 1152, 1280 };

int parseAc3(const uchar* p, size_t avail, Ac3Info& info) {
	if (avail < 8) return 0;
	if (p[0] != 0x0B || p[1] != 0x77) return 0;
	int fscod = (p[4] >> 6) & 3;
	int frmsizecod = p[4] & 0x3F;
	if (fscod == 3 || (frmsizecod >> 1) >= 19) return 0;
	int words = kAc3Words48[frmsizecod >> 1];
	// 44.1 kHz: la tabla real anade una palabra a los codigos impares; 32 kHz: x1.5
	if (fscod == 1) words = words * 48000 / 44100 + (frmsizecod & 1);
	else if (fscod == 2) words = words * 3 / 2;
	int bsid = (p[5] >> 3) & 0x1F;
	if (bsid > 8) return 0;                          // >8 es E-AC-3 u otra cosa
	int bsmod = p[5] & 7;
	int acmod = (p[6] >> 5) & 7;
	// lfeon esta tras campos que dependen de acmod (cmixlev/surmixlev/dsurmod, 2 bits
	// cada uno): se salta a nivel de bits sobre el byte 6
	int bitpos = 3;                                   // ya consumidos los 3 de acmod
	if ((acmod & 1) && acmod != 1) bitpos += 2;       // cmixlev (hay centro)
	if (acmod & 4) bitpos += 2;                       // surmixlev (hay surround)
	if (acmod == 2) bitpos += 2;                      // dsurmod (solo estereo)
	int bit_abs = 8 * 6 + bitpos;                     // p[6] empieza en el bit absoluto 48
	bool lfeon = (p[bit_abs >> 3] >> (7 - (bit_abs & 7))) & 1;
	if (!info.ok) {
		info.fscod = fscod;
		info.frmsizecod = frmsizecod;
		info.bsid = bsid;
		info.bsmod = bsmod;
		info.acmod = acmod;
		info.lfeon = lfeon;
		info.sample_rate = kAc3Rates[fscod];
		info.channels = kAc3Channels[acmod];
		info.ok = true;
	}
	return words * 2;                                 // bytes
}

void put32(vector<uchar>& v, uint32_t x) {
	v.push_back((uchar)(x >> 24)); v.push_back((uchar)(x >> 16));
	v.push_back((uchar)(x >> 8));  v.push_back((uchar)x);
}
void put16(vector<uchar>& v, uint16_t x) {
	v.push_back((uchar)(x >> 8)); v.push_back((uchar)x);
}
}  // namespace

vector<uchar> buildMp4aStsd(const AacInfo& a) {
	// AudioSpecificConfig: 5 bits objectType | 4 bits freqIndex | 4 bits channels | 3 bits ceros
	uint16_t asc = (uint16_t)(((a.obj_type & 0x1F) << 11) | ((a.sf_index & 0xF) << 7) |
	                          ((a.channels & 0xF) << 3));

	vector<uchar> esds_body;
	put32(esds_body, 0);                                  // version + flags
	// ES_Descriptor
	esds_body.push_back(0x03); esds_body.push_back(25);   // tag, len
	put16(esds_body, 0);                                  // ES_ID
	esds_body.push_back(0x00);                            // flags (sin dependencias/URL)
	//   DecoderConfigDescriptor
	esds_body.push_back(0x04); esds_body.push_back(17);
	esds_body.push_back(0x40);                            // objectTypeIndication: Audio ISO/IEC 14496-3
	esds_body.push_back(0x15);                            // streamType=5 (audio) <<2 | upStream=0 | reserved=1
	esds_body.push_back(0); esds_body.push_back(0); esds_body.push_back(0);  // bufferSizeDB
	put32(esds_body, 0);                                  // maxBitrate (desconocido)
	put32(esds_body, 0);                                  // avgBitrate (desconocido)
	//     DecoderSpecificInfo
	esds_body.push_back(0x05); esds_body.push_back(2);
	put16(esds_body, asc);
	//   SLConfigDescriptor
	esds_body.push_back(0x06); esds_body.push_back(1); esds_body.push_back(0x02);

	vector<uchar> esds;
	put32(esds, (uint32_t)(8 + esds_body.size()));
	esds.push_back('e'); esds.push_back('s'); esds.push_back('d'); esds.push_back('s');
	esds.insert(esds.end(), esds_body.begin(), esds_body.end());

	vector<uchar> entry;
	put32(entry, (uint32_t)(36 + esds.size()));           // tamano de la entrada
	entry.push_back('m'); entry.push_back('p'); entry.push_back('4'); entry.push_back('a');
	for (int i = 0; i < 6; i++) entry.push_back(0);       // reserved
	put16(entry, 1);                                      // data_reference_index
	put16(entry, 0); put16(entry, 0); put32(entry, 0);    // version, revision, vendor
	put16(entry, (uint16_t)a.channels);
	put16(entry, 16);                                     // sample size (bits)
	put16(entry, 0);                                      // compression_id
	put16(entry, 0);                                      // packet_size
	put32(entry, (uint32_t)(a.sample_rate << 16));        // samplerate 16.16
	entry.insert(entry.end(), esds.begin(), esds.end());

	vector<uchar> stsd;
	put32(stsd, 0);                                       // version + flags
	put32(stsd, 1);                                       // entry_count
	stsd.insert(stsd.end(), entry.begin(), entry.end());
	return stsd;
}

vector<uchar> buildAc3Stsd(const Ac3Info& a) {
	// AC3SpecificBox 'dac3' (ETSI TS 102 366 Annex F): 3 bytes de bits empaquetados —
	// fscod(2) bsid(5) bsmod(3) acmod(3) lfeon(1) bit_rate_code(5) reserved(5).
	// bit_rate_code = frmsizecod >> 1 (el bit bajo del frmsizecod solo distingue los
	// tamanos a 44.1 kHz, no la tasa nominal).
	const int brc = (a.frmsizecod >> 1) & 0x1F;
	uint32_t bits = 0;
	bits |= (uint32_t)(a.fscod & 0x3) << 22;
	bits |= (uint32_t)(a.bsid & 0x1F) << 17;
	bits |= (uint32_t)(a.bsmod & 0x7) << 14;
	bits |= (uint32_t)(a.acmod & 0x7) << 11;
	bits |= (uint32_t)(a.lfeon ? 1 : 0) << 10;
	bits |= (uint32_t)brc << 5;

	vector<uchar> dac3;
	put32(dac3, 8 + 3);
	dac3.push_back('d'); dac3.push_back('a'); dac3.push_back('c'); dac3.push_back('3');
	dac3.push_back((uchar)(bits >> 16));
	dac3.push_back((uchar)(bits >> 8));
	dac3.push_back((uchar)bits);

	// AudioSampleEntry 'ac-3'. channelcount va con el LFE incluido; segun la espec el
	// lector debe fiarse del dac3 de todos modos, pero VLC/ffprobe muestran este campo.
	const int ch = a.channels + (a.lfeon ? 1 : 0);
	vector<uchar> entry;
	put32(entry, (uint32_t)(36 + dac3.size()));
	entry.push_back('a'); entry.push_back('c'); entry.push_back('-'); entry.push_back('3');
	for (int i = 0; i < 6; i++) entry.push_back(0);       // reserved
	put16(entry, 1);                                      // data_reference_index
	put16(entry, 0); put16(entry, 0); put32(entry, 0);    // version, revision, vendor
	put16(entry, (uint16_t)ch);
	put16(entry, 16);                                     // sample size (bits)
	put16(entry, 0);                                      // compression_id
	put16(entry, 0);                                      // packet_size
	put32(entry, (uint32_t)(a.sample_rate << 16));        // samplerate 16.16
	entry.insert(entry.end(), dac3.begin(), dac3.end());

	vector<uchar> stsd;
	put32(stsd, 0);                                       // version + flags
	put32(stsd, 1);                                       // entry_count
	stsd.insert(stsd.end(), entry.begin(), entry.end());
	return stsd;
}

bool demuxTsAudioAac(const string& filename, const string& es_path, off_t append_at,
                     DemuxedAudio& out, off_t range_start, off_t range_end) {
	ifstream f(filename, ios::binary);
	if (!f) return false;
	f.seekg(0, ios::end);
	off_t fsize = (off_t)f.tellg();
	if (range_end < 0 || range_end > fsize) range_end = fsize;
	if (range_start < 0) range_start = 0;

	f.seekg(range_start, ios::beg);
	size_t head = to_size_t(min<off_t>(range_end - range_start, 8 * 1024 * 1024));
	vector<uchar> hb(head);
	f.read((char*)hb.data(), head);
	head = (size_t)f.gcount();
	TsGrid grid = detectTsPacketSize(hb.data(), head);
	if (!grid.ok()) return false;
	TsProgram prog = parseTsProgram(hb.data(), head, grid);
	if (prog.audio_pid < 0) { logg(W, "el TS no declara PID de audio\n"); return false; }
	out.is_ac3 = (prog.audio_type == 0x81);
	if (prog.audio_type != 0x0f && prog.audio_type != 0x11 && !out.is_ac3) {
		logg(W, "audio del TS con stream_type ", hexIf(prog.audio_type),
			" (ni AAC ni AC-3): el MP4 saldra sin audio\n");
		return false;
	}

	// abrir el ES en modo lectura/escritura y posicionarse al final del video
	fstream es(es_path, ios::binary | ios::in | ios::out);
	if (!es) { logg(E, "no se pudo reabrir el ES para anexar audio\n"); return false; }
	es.seekp(append_at, ios::beg);

	off_t es_off = append_at;
	vector<uchar> pes;
	int64_t cur_pts = -1;
	int last_cc = -1;
	bool cur_damaged = false, carry_damage = false;
	const size_t kMaxPes = 8u * 1024 * 1024;

	// Parte el ES acumulado en frames y los anexa. AAC: se quita la cabecera ADTS (mp4a
	// lleva AAC crudo). AC-3: el syncframe va ENTERO — la entrada 'ac-3' del stsd espera
	// el frame completo, sync incluido; quitarle algo lo rompe.
	auto flushAdts = [&]() {
		size_t i = 0;
		while (i + 8 <= pes.size()) {
			int hdr = 0;
			int flen = out.is_ac3
				? parseAc3(pes.data() + i, pes.size() - i, out.ac3)
				: parseAdts(pes.data() + i, pes.size() - i, out.aac, hdr);
			if (!flen) { i++; continue; }                      // resincronizar al proximo syncword
			if (i + to_size_t(flen) > pes.size()) break;       // frame incompleto: espera mas payload
			size_t raw = to_size_t(flen - hdr);
			if (raw > 0) {
				DemuxedSample s;
				s.off = es_off;
				s.size = (uint)raw;
				s.pts = cur_pts;
				s.dts = cur_pts;
				s.damaged = cur_damaged;
				es.write((const char*)pes.data() + i + hdr, raw);
				es_off += (off_t)raw;
				out.bytes += (int64_t)raw;
				out.samples.push_back(s);
				out.adts_frames++;
				if (cur_damaged) out.damaged_frames++;
				if (out.first_pts < 0 && cur_pts >= 0) out.first_pts = cur_pts;
			}
			i += to_size_t(flen);
		}
		if (i > 0) pes.erase(pes.begin(), pes.begin() + i);
		if (pes.size() > kMaxPes) pes.clear();                 // tope de seguridad
	};

	// Mismo re-enganche y rechazo de intrusos que el video (paso 1.7): sin esto, en una
	// grabacion fragmentada el audio se corta al final del primer fragmento mientras el
	// video sigue — quedaria un MP4 que se queda mudo a mitad.
	int stride = grid.stride;
	int lost_run = 0;
	int64_t last_good_pts = -1;
	bool just_relocked = false;
	const int kResyncAfter = 8;
	const double kMaxFwdJumpSec = 5.0;

	size_t CHUNK = to_size_t(32 * 1024 * 1024 / stride) * stride;
	vector<uchar> buf(CHUNK);
	off_t pos0 = range_start + (off_t)grid.sync_off;   // sync_off es relativo a range_start

	for (off_t base = pos0; base < range_end; ) {
		f.seekg(base, ios::beg);
		size_t want = to_size_t(min<off_t>((off_t)CHUNK, range_end - base));
		f.read((char*)buf.data(), want);
		size_t got = (size_t)f.gcount();
		if (got < to_size_t(stride)) break;

		bool need_relock = false;
		size_t o = 0;
		for (; o + to_size_t(stride) <= got; o += to_size_t(stride)) {
			const uchar* pkt = buf.data() + o;
			if (pkt[0] != 0x47) {
				cur_damaged = carry_damage = true;
				if (++lost_run >= kResyncAfter) { need_relock = true; break; }
				continue;
			}
			lost_run = 0;
			int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
			if (pid != prog.audio_pid) continue;
			if ((pkt[3] >> 6) & 0x3) { cur_damaged = carry_damage = true; continue; }
			if (pkt[1] & 0x80) { cur_damaged = carry_damage = true; continue; }

			int po = payloadOffset(pkt);
			int cc = pkt[3] & 0x0F;
			bool dup = false;
			if (po >= 0) {
				if (last_cc >= 0) {
					if (cc == last_cc) dup = true;
					else if (cc != ((last_cc + 1) & 0x0F)) cur_damaged = carry_damage = true;
				}
				last_cc = cc;
			}
			if (po < 0 || dup) continue;

			bool pusi = (pkt[1] >> 6) & 1;
			const uchar* pay = pkt + po;
			int pay_len = min(stride - po, 188 - po);
			if (pay_len <= 0) continue;

			// tras re-enganchar: saltar hasta un PES cuyo PTS continue esta grabacion
			if (just_relocked && last_good_pts >= 0) {
				if (!pusi) continue;
				int64_t cand = -1;
				if (pay_len >= 14 && pay[0] == 0 && pay[1] == 0 && pay[2] == 1
				    && (pay[6] & 0xC0) == 0x80 && ((pay[7] >> 6) & 0x3) >= 2
				    && (pay[9] & 0xF0) >= 0x20)
					cand = readTimestamp(pay + 9);
				if (cand < 0) continue;
				double gap = (double)(cand - last_good_pts) / 90000.0;
				if (gap < -0.5 || gap > kMaxFwdJumpSec) continue;   // de otra grabacion
				just_relocked = false;
			}

			if (pusi) {
				flushAdts();
				pes.clear();                                  // restos incompletos: se descartan
				cur_damaged = carry_damage;
				carry_damage = false;
				cur_pts = -1;
				// stream_id: el audio MPEG/AAC va en 0xC0-0xDF, pero el AC-3 viaja en
				// private_stream_1 (0xBD) — sin aceptarlo, TODOS los PES de AC-3 se
				// rechazaban aqui y el demux devolvia "sin audio" con el stream sano.
				if (pay_len >= 9 && pay[0] == 0 && pay[1] == 0 && pay[2] == 1
				    && ((pay[3] & 0xE0) == 0xC0 || pay[3] == 0xBD)
				    && (pay[6] & 0xC0) == 0x80) {
					int hdr_len = pay[8];
					int ts_flags = (pay[7] >> 6) & 0x3;
					if (ts_flags >= 2 && pay_len >= 14 && (pay[9] & 0xF0) >= 0x20)
						cur_pts = readTimestamp(pay + 9);
					if (cur_pts >= 0) last_good_pts = cur_pts;
					int es_start = 9 + hdr_len;
					if (es_start <= pay_len) pes.insert(pes.end(), pay + es_start, pay + pay_len);
				}
			} else if (!pes.empty() || !out.samples.empty()) {
				pes.insert(pes.end(), pay, pay + pay_len);
			}
		}

		if (need_relock) {
			flushAdts();
			pes.clear();
			last_cc = -1;
			cur_damaged = carry_damage = true;

			off_t from = base + (off_t)o;
			bool relocked = false;
			const size_t WIN = 8 * 1024 * 1024;
			vector<uchar> win(WIN);
			while (from < range_end && !relocked) {
				f.seekg(from, ios::beg);
				size_t wn = to_size_t(min<off_t>((off_t)WIN, range_end - from));
				f.read((char*)win.data(), wn);
				wn = (size_t)f.gcount();
				if (wn < 4096) break;
				TsGrid g2 = detectTsPacketSize(win.data(), wn);
				if (g2.ok()) {
					base = from + (off_t)g2.sync_off;
					if (g2.stride != stride) {
						stride = g2.stride;
						CHUNK = to_size_t(32 * 1024 * 1024 / stride) * stride;
						buf.assign(CHUNK, 0);
					}
					lost_run = 0;
					just_relocked = true;
					relocked = true;
					break;
				}
				from += (off_t)(wn > 4096 ? wn - 4096 : wn);
			}
			if (!relocked) break;
			continue;
		}
		base += (off_t)got;
	}
	flushAdts();
	es.flush();
	bool ok = es.good();
	es.close();
	return ok && !out.samples.empty() && (out.is_ac3 ? out.ac3.ok : out.aac.ok);
}

// ---- Paso 1.4: sintesis del MP4 a partir del TS -----------------------------
// Reusa toda la maquinaria de escritura de untrunc: se monta el ES demuxeado como
// mdat y se rellenan las tablas de la pista de video con el indice del demuxer. La
// referencia aporta la plantilla (stsd/hvcC, timescale); los TIEMPOS salen del TS.
void Mp4::repairTs(const string& filename, off_t range_start, off_t range_end, const string& out_tag) {
	logg(I, "using MPEG-TS recovery mode\n");

	int video_track_idx = getTrackIdx2("hvc1");
	bool ref_is_hevc = true;
	if (video_track_idx < 0) { video_track_idx = getTrackIdx2("hev1"); }
	if (video_track_idx < 0) { video_track_idx = getTrackIdx2("avc1"); ref_is_hevc = false; }
	if (video_track_idx < 0) { logg(ET, "la referencia no tiene pista de video (hvc1/hev1/avc1)\n"); return; }

	Track& vt0 = tracks_[video_track_idx];
	const int ref_timescale = vt0.timescale_ > 0 ? vt0.timescale_ : 90000;
	int ref_const_dur = vt0.constant_duration_ > 0 ? vt0.constant_duration_
	                  : (!vt0.times_.empty() && vt0.times_[0] > 0 ? vt0.times_[0] : ref_timescale / 25);
	logg(I, "referencia: pista de video ", video_track_idx, " (", vt0.codec_.name_,
		"), timescale ", ref_timescale, ", duracion por muestra ", ref_const_dur, "\n");

	// 1) Demux a un ES con NALs de longitud prefijada (formato mdat de hvc1/avc1)
	auto out_name = getPathRepaired(filename_ok_, filename);
	if (!out_tag.empty()) {
		auto dot = out_name.find_last_of('.');
		if (dot == string::npos) out_name += out_tag; else out_name.insert(dot, out_tag);
	}
	const string es_path = out_name + ".es.tmp";

	DemuxedEs d;
	if (!demuxTsVideo(filename, es_path, d, range_start, range_end, /*length_prefixed=*/true)) {
		logg(ET, "no se pudo demuxear el TS\n");
		return;
	}
	if (d.is_hevc != ref_is_hevc)
		logg(W, "el codec del TS (", (d.is_hevc ? "HEVC" : "H.264"), ") no coincide con el de la referencia (",
			(ref_is_hevc ? "HEVC" : "H.264"), "): la salida puede no decodificar\n");
	logg(I, "TS demuxeado: ", d.samples.size(), " muestras, ", d.keyframes(), " keyframes, ",
		d.stats.es_bytes, " bytes de ES\n");

	// 2) Tolerancia a danos (paso 1.6): una muestra tocada por perdida de sync o de
	//    continuidad esta incompleta, y las que la siguen la referencian, asi que
	//    decodificarian basura. Se descartan desde el dano hasta el siguiente IRAP
	//    sano — mismo criterio que el camino Sony. El hueco NO se rellena: la muestra
	//    previa alarga su duracion (freeze), que es lo que sale solo al calcular los
	//    tiempos con los DTS reales de las muestras conservadas.
	const size_t n = d.samples.size();
	vector<bool> keep(n, true);
	size_t dropped = 0;
	if (!g_rsv_no_fill) {
		bool dropping = false;
		for (size_t i = 0; i < n; i++) {
			const auto& s = d.samples[i];
			if (dropping && s.keyframe && !s.damaged) dropping = false;  // IRAP sano: reengancha
			if (s.damaged) dropping = true;
			if (dropping || s.damaged) { keep[i] = false; dropped++; }
		}
	}
	if (dropped)
		logg(W, "TS: ", d.damagedSamples(), " muestra(s) danada(s) -> se descartan ", dropped,
			" hasta el siguiente keyframe sano; la linea de tiempo se conserva (freeze)\n");

	vector<size_t> idx;              // indices conservados, en orden
	idx.reserve(n - dropped);
	for (size_t i = 0; i < n; i++) if (keep[i] && d.samples[i].size) idx.push_back(i);
	if (idx.empty()) { logg(ET, "no queda ninguna muestra de video utilizable\n"); return; }

	// 3) Tiempos: DTS/PTS del TS (90 kHz) -> escala de la referencia, calculados SOBRE
	//    LAS MUESTRAS CONSERVADAS (asi el hueco se convierte en duracion extra de la
	//    muestra previa). Acumulativo y redondeado sobre el total para no derivar.
	const size_t m = idx.size();
	vector<int> durations(m, ref_const_dur);
	vector<int> comp_offs(m, 0);
	bool have_dts = d.samples[idx[0]].dts >= 0;
	int64_t frozen_ticks = 0;
	int64_t wild_jumps = 0;
	if (have_dts) {
		const int64_t dts0 = d.samples[idx[0]].dts;
		vector<int64_t> t_ref(m);
		for (size_t k = 0; k < m; k++) {
			const auto& s = d.samples[idx[k]];
			int64_t dts = s.dts >= 0 ? s.dts : (dts0 + (int64_t)k * 3750);
			int64_t rel = dts - dts0;
			if (rel < -(1LL << 32)) rel += (1LL << 33);   // timestamps de 33 bits: wrap
			t_ref[k] = (int64_t)((double)rel * ref_timescale / 90000.0 + 0.5);
		}
		const int64_t kMaxDur = (int64_t)ref_timescale * 60;   // 60 s: mas que eso es corrupcion
		for (size_t k = 0; k + 1 < m; k++) {
			int64_t dur = t_ref[k + 1] - t_ref[k];
			if (dur <= 0 || dur > kMaxDur) { wild_jumps++; dur = ref_const_dur; }
			if (dur > ref_const_dur) frozen_ticks += dur - ref_const_dur;
			durations[k] = (int)dur;
		}
		durations[m - 1] = ref_const_dur;
		for (size_t k = 0; k < m; k++) {
			const auto& s = d.samples[idx[k]];
			if (s.pts >= 0 && s.dts >= 0 && s.pts >= s.dts)
				comp_offs[k] = (int)((double)(s.pts - s.dts) * ref_timescale / 90000.0 + 0.5);
		}
	} else {
		logg(W, "el TS no trae DTS/PTS utilizables: se usa la duracion constante de la referencia\n");
	}
	if (wild_jumps)
		logg(W, "TS: ", wild_jumps, " discontinuidad(es) de DTS absurdas normalizadas a la duracion nominal\n");
	if (frozen_ticks > 0)
		logg(I, "TS: ", (double)frozen_ticks / ref_timescale, " s congelados para conservar la linea de tiempo\n");

	// 3) Audio: se demuxea ANTES de montar el mdat, porque el ES crece al anexarlo y
	//    el mdat debe abarcar el fichero COMPLETO (video + audio). Un MP4 tiene un solo
	//    mdat: ambas pistas apuntan a este mismo fichero.
	int audio_track_idx = -1;
	for (uint i = 0; i < tracks_.size(); i++)
		if (tracks_[i].handler_type_ == "soun") { audio_track_idx = (int)i; break; }

	DemuxedAudio da;
	bool have_audio = false;
	if (audio_track_idx >= 0)
		have_audio = demuxTsAudioAac(filename, es_path, d.stats.es_bytes, da, range_start, range_end);
	if (audio_track_idx >= 0 && !have_audio)
		logg(W, "no se pudo extraer audio del TS: el MP4 saldra sin audio\n");

	// 4) Limpiar las pistas de la referencia y montar el ES (ya completo) como mdat
	duration_ = 0;
	for (uint i = 0; i < tracks_.size(); i++) tracks_[i].clear();

	auto& es_read = openFile(es_path);
	delete current_mdat_;
	current_mdat_ = new BufferedAtom(es_read);
	current_mdat_->name_ = "mdat";
	current_mdat_->start_ = -8;          // el contenido del mdat empieza en 0 del ES
	current_mdat_->file_end_ = es_read.length();
	broken_is_64_ = es_read.length() > (1LL << 32);

	// 4) Rellenar la pista de video con el indice del demuxer
	Track& vt = tracks_[video_track_idx];
	vt.constant_duration_ = -1;          // usamos duraciones por muestra (ver BITACORA 1)
	for (size_t k = 0; k < m; k++) {
		const auto& s = d.samples[idx[k]];
		vt.num_samples_++;
		vt.times_.push_back(durations[k]);
		vt.forced_comp_offs_.push_back(comp_offs[k]);
		if (s.keyframe) vt.keyframes_.push_back((int)vt.sizes_.size());
		vt.sizes_.push_back((int)s.size);

		Track::Chunk c;
		c.off_ = s.off;
		c.size_ = s.size;
		c.n_samples_ = 1;
		vt.chunks_.push_back(c);
		pkt_idx_++;
	}

	logg(I, "MP4 sintetizado: ", vt.num_samples_, " muestras de video, ", vt.keyframes_.size(),
		" keyframes", (dropped ? ss(" (", dropped, " descartadas por dano)") : string("")), "\n");

	// 6) Rellenar la pista de audio. La entrada stsd 'mp4a' se FABRICA: la referencia
	//    Sony trae PCM 'twos' y no sirve de plantilla para AAC.
	if (have_audio) {
		Track& at = tracks_[audio_track_idx];
		Atom* stsd = at.trak_ ? at.trak_->atomByName("stsd") : nullptr;
		if (!stsd) {
			logg(W, "no se encontro el stsd de la pista de audio: se omite el audio\n");
		} else {
			// AAC: 1024 muestras por frame, entrada mp4a+esds.
			// AC-3: 1536 muestras por syncframe, entrada 'ac-3'+dac3, frames enteros.
			const int samples_per_frame = da.is_ac3 ? 1536 : 1024;
			const int src_rate = da.is_ac3 ? da.ac3.sample_rate : da.aac.sample_rate;
			stsd->content_ = da.is_ac3 ? buildAc3Stsd(da.ac3) : buildMp4aStsd(da.aac);
			at.codec_.name_ = da.is_ac3 ? "ac-3" : "mp4a";
			at.constant_size_ = 0;            // frames de tamano variable (PCM no)
			at.constant_duration_ = -1;
			at.pkt_sz_gcd_ = 1;

			const int at_ts = at.timescale_ > 0 ? at.timescale_ : src_rate;
			const int frame_dur = (int)((int64_t)samples_per_frame * at_ts / max(1, src_rate));
			if (at_ts != src_rate)
				logg(W, "la escala de tiempo del audio de la referencia (", at_ts,
					") no coincide con la del TS (", src_rate, "): se reescala\n");

			for (const auto& s : da.samples) {
				if (!s.size) continue;
				at.num_samples_++;
				at.times_.push_back(frame_dur);
				at.sizes_.push_back((int)s.size);
				Track::Chunk c;
				c.off_ = s.off;
				c.size_ = s.size;
				c.n_samples_ = 1;
				at.chunks_.push_back(c);
				pkt_idx_++;
			}

			logg(I, "audio ", (da.is_ac3 ? "AC-3" : "AAC"), ": ", at.num_samples_, " frames, ",
				src_rate, " Hz, ", (da.is_ac3 ? da.ac3.channels : da.aac.channels), " canal(es), ",
				da.bytes, " bytes",
				(da.damaged_frames ? ss(" (", da.damaged_frames, " tocados por dano)") : string("")), "\n");
			if (da.first_pts >= 0 && have_dts) {
				double skew = (double)(da.first_pts - d.samples[idx[0]].dts) / 90000.0;
				if (skew > 0.05 || skew < -0.05)
					logg(W, "desfase A/V inicial de ", skew, " s (no compensado todavia)\n");
			}
		}
	}

	for (auto& track : tracks_) track.fixTimes();
	saveVideo(out_name);
	// El programa se comprueba a si mismo. El fichero roto solo vale como referencia de
	// "cuantos habia" si se demuxeo entero; en carving es un trozo de una imagen.
	if (g_check_result && !g_dont_write) {
		const bool whole_file = (range_start == 0 && range_end <= 0);
		printRepairCheck(verifyRepairOutput(out_name, whole_file ? filename : string()));
	}

	// El ES temporal ya cumplio (saveVideo lo leyo entero para escribir el mdat de la
	// salida). Para poder borrarlo en Windows basta con cerrar el FileRead que lo tiene
	// abierto. current_mdat_ NO se toca: saveVideo lo ADOPTO en el arbol
	// (root_atom_->replace), asi que lo destruira ~Mp4 con root_atom_ — liberarlo aqui
	// fue un doble free real (access violation al salir). Su referencia interna al
	// FileRead queda colgando, pero nadie vuelve a leer a traves de ella: es el mismo
	// patron que openFile() aplica desde siempre al reemplazar el fichero actual.
	delete current_file_;
	current_file_ = nullptr;
	if (remove(es_path.c_str()) != 0)
		logg(W, "no se pudo borrar el ES temporal ", es_path, " (borralo a mano)\n");
}

// ---- Paso 1.7: carving de imagenes con TS -----------------------------------

vector<RsvClipCandidate> tsScanImage(const string& filename) {
	vector<RsvClipCandidate> result;
	ifstream f(filename, ios::binary);
	if (!f) { logg(E, "no se pudo abrir ", filename, "\n"); return result; }
	f.seekg(0, ios::end);
	const off_t fsize = (off_t)f.tellg();
	logg(I, "escaneando ", filename, " (", fsize, " bytes) en busca de islas MPEG-TS\n");

	// 1) Localizar tramos donde la reticula de sync se mantiene. Se lee por bloques
	//    solapados para no perder una isla que cruce la frontera del bloque.
	const size_t CHUNK = 64 * 1024 * 1024;
	const size_t OVERLAP = 256 * 1024;
	vector<uchar> buf(CHUNK + OVERLAP);
	vector<TsIsland> islands;
	const int kMinRun = 50;                 // 50 paquetes seguidos = isla creible

	off_t pos = 0;
	while (pos < fsize) {
		f.seekg(pos, ios::beg);
		size_t want = to_size_t(min<off_t>((off_t)(CHUNK + OVERLAP), fsize - pos));
		f.read((char*)buf.data(), want);
		size_t got = (size_t)f.gcount();
		if (got < 1024) break;

		size_t i = 0;
		while (i + 188 <= got) {
			if (buf[i] != 0x47) { i++; continue; }
			// probar los strides conocidos y quedarse con la racha mas larga
			int best_stride = 0; int64_t best_run = 0;
			for (int stride : {188, 192, 204}) {
				int64_t run = 0;
				for (size_t p = i; p + 1 <= got && buf[p] == 0x47; p += to_size_t(stride)) {
					run++;
					if (p + to_size_t(stride) > got) break;
				}
				if (run > best_run) { best_run = run; best_stride = stride; }
			}
			if (best_run < kMinRun) { i++; continue; }

			TsIsland isl;
			isl.stride = best_stride;
			isl.sync_off = 0;
			isl.start = pos + (off_t)i;
			isl.packets = best_run;
			isl.end = isl.start + best_run * best_stride;
			// fusionar con la isla previa si son contiguas (frontera de bloque)
			if (!islands.empty() && isl.start <= islands.back().end + best_stride
			    && islands.back().stride == best_stride) {
				islands.back().end = max(islands.back().end, isl.end);
				islands.back().packets += isl.packets;
			} else if (islands.size() < 100000) {
				islands.push_back(isl);
			}
			i += to_size_t(best_run * best_stride);
		}
		if (pos + (off_t)got >= fsize) break;
		pos += (off_t)(got > OVERLAP ? got - OVERLAP : got);
		outProgress(pos, fsize);
	}

	logg(I, "islas con reticula TS: ", islands.size(), "\n");
	if (islands.empty()) return result;

	// 2) Para cada isla: PAT/PMT + rango de PTS del video (el oraculo del TS, el
	//    equivalente al timecode SMPTE del rtmd de Sony).
	for (auto& isl : islands) {
		off_t len = isl.end - isl.start;
		if (len < 188 * kMinRun) continue;
		size_t head = to_size_t(min<off_t>(len, 8 * 1024 * 1024));
		vector<uchar> hb(head);
		f.seekg(isl.start, ios::beg);
		f.read((char*)hb.data(), head);
		head = (size_t)f.gcount();

		TsGrid g = detectTsPacketSize(hb.data(), head);
		if (!g.ok()) continue;
		isl.stride = g.stride;
		TsProgram prog = parseTsProgram(hb.data(), head, g);
		if (!prog.ok()) continue;
		isl.video_pid = prog.video_pid;

		// primer y ultimo PTS del PID de video dentro de la isla
		auto scanPts = [&](const uchar* b, size_t n, bool want_last) -> int64_t {
			int64_t found = -1;
			for (size_t p = to_size_t(g.sync_off); p + 188 <= n; p += to_size_t(g.stride)) {
				const uchar* pkt = b + p;
				if (pkt[0] != 0x47) continue;
				int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
				if (pid != prog.video_pid) continue;
				if (!((pkt[1] >> 6) & 1)) continue;         // solo PUSI trae cabecera PES
				int po = payloadOffset(pkt);
				if (po < 0 || po + 14 > 188) continue;
				const uchar* pay = pkt + po;
				if (!(pay[0] == 0 && pay[1] == 0 && pay[2] == 1)) continue;
				if (((pay[7] >> 6) & 0x3) < 2) continue;
				found = readTimestamp(pay + 9);
				if (!want_last) return found;
			}
			return found;
		};
		isl.pts_first = scanPts(hb.data(), head, false);

		size_t tail = to_size_t(min<off_t>(len, 8 * 1024 * 1024));
		vector<uchar> tb(tail);
		off_t tail_start = isl.end - (off_t)tail;
		// alinear el inicio de la cola a la reticula de la isla
		tail_start -= (tail_start - isl.start) % isl.stride;
		f.seekg(tail_start, ios::beg);
		f.read((char*)tb.data(), tail);
		tail = (size_t)f.gcount();
		isl.pts_last = scanPts(tb.data(), tail, true);
		logg(V, "  isla ", hexIf(isl.start), "..", hexIf(isl.end), " stride ", isl.stride,
			" video_pid ", hexIf(isl.video_pid), " pts ", isl.pts_first, "..", isl.pts_last, "\n");
	}

	// 3) Agrupar islas en grabaciones por continuidad de PTS (mismo criterio que el
	//    censo Sony con el timecode: si el PTS retoma casi donde acabo, es la misma).
	struct Rec { size_t first_isl; off_t start, end; int64_t pts0, pts1; int64_t packets; int cont_of; int fragments; };
	vector<Rec> recs;
	for (size_t k = 0; k < islands.size(); ++k) {
		const auto& isl = islands[k];
		if (isl.video_pid < 0) continue;
		// La isla se pega a la grabacion cuyo PTS final quede MAS CERCA del PTS
		// inicial de la isla (no simplemente a la ultima abierta): en una imagen las
		// grabaciones se intercalan, y en TS el PTS reinicia cerca de 0 en cada una,
		// asi que dos grabaciones distintas pueden parecer contiguas por casualidad.
		bool joined = false;
		if (isl.pts_first >= 0) {
			int best = -1;
			double best_gap = 0;
			for (size_t r = 0; r < recs.size(); ++r) {
				if (recs[r].pts1 < 0) continue;
				double gap_s = (double)(isl.pts_first - recs[r].pts1) / 90000.0;
				if (gap_s < -1.0 || gap_s > 1.0) continue;      // ventana estrecha
				if (best < 0 || fabs(gap_s) < fabs(best_gap)) { best = (int)r; best_gap = gap_s; }
			}
			if (best >= 0) {
				auto& r = recs[best];
				r.end = max(r.end, isl.end);
				if (isl.pts_last >= 0) r.pts1 = isl.pts_last;
				r.packets += isl.packets;
				r.fragments++;
				joined = true;
			}
		}
		if (!joined) {
			Rec r;
			r.first_isl = k; r.start = isl.start; r.end = isl.end;
			r.pts0 = isl.pts_first; r.pts1 = isl.pts_last;
			r.packets = isl.packets; r.cont_of = -1; r.fragments = 1;
			recs.push_back(r);
		}
	}
	// continuaciones: una grabacion cuyo PTS retoma poco despues de otra anterior
	for (size_t c = 0; c < recs.size(); ++c)
		for (size_t e = 0; e < c; ++e) {
			if (recs[c].pts0 < 0 || recs[e].pts1 < 0) continue;
			double gap_s = (double)(recs[c].pts0 - recs[e].pts1) / 90000.0;
			if (gap_s >= 0 && gap_s <= 2.0) recs[c].cont_of = (int)e;
		}

	auto ptsStr = [](int64_t pts) {
		if (pts < 0) return string("?");
		int64_t s = pts / 90000;
		return ss(s / 3600, ":", (s / 60) % 60, ":", s % 60);
	};

	logg(I, "grabaciones TS candidatas: ", recs.size(), "\n");
	for (size_t c = 0; c < recs.size(); ++c) {
		auto& r = recs[c];
		double dur = (r.pts1 > r.pts0 && r.pts0 >= 0) ? (double)(r.pts1 - r.pts0) / 90000.0 : 0;
		logg(I, "  grabacion ", c, ": offset ", hexIf(r.start), " .. ", hexIf(r.end),
			" (", (r.end - r.start) / (1024 * 1024), " MB), ", r.packets, " paquetes, ",
			r.fragments, " fragmento(s), pts ", ptsStr(r.pts0), " .. ", ptsStr(r.pts1), " (~", dur, " s)",
			(r.cont_of >= 0 ? ss("  [posible continuacion de ", r.cont_of, "]") : string("")), "\n");

		RsvClipCandidate cand;
		cand.first_off = r.start;
		cand.end_off = r.end;
		cand.tc_start_sec = r.pts0 >= 0 ? r.pts0 / 90000 : 0;
		cand.tc_end_sec = r.pts1 >= 0 ? r.pts1 / 90000 : 0;
		cand.packets = (int)min<int64_t>(r.packets, 0x7FFFFFFF);
		cand.continuation_of = r.cont_of;
		result.push_back(cand);
	}

	// 4) Mapa JSON
	string json_path = filename + ".tsmap.json";
	ofstream rep(json_path, ios::binary);
	if (rep) {
		rep << "{\n  \"image\": \"";
		for (char ch : filename) { if (ch == '\\' || ch == '"') rep << '\\'; rep << ch; }
		rep << "\",\n  \"image_size\": " << fsize << ",\n";
		rep << "  \"ts_islands\": " << islands.size() << ",\n  \"recordings\": [";
		for (size_t c = 0; c < recs.size(); ++c) {
			auto& r = recs[c];
			rep << (c ? "," : "") << "\n    { \"idx\": " << c
				<< ", \"first_offset\": " << r.start << ", \"end_offset\": " << r.end
				<< ", \"packets\": " << r.packets
				<< ", \"pts_start_90k\": " << r.pts0 << ", \"pts_end_90k\": " << r.pts1
				<< ", \"duration_sec_approx\": "
				<< ((r.pts1 > r.pts0 && r.pts0 >= 0) ? (double)(r.pts1 - r.pts0) / 90000.0 : 0)
				<< ", \"continuation_of\": " << r.cont_of << " }";
		}
		rep << "\n  ]\n}\n";
		logg(I, "mapa TS escrito: ", json_path, "\n");
	}
	return result;
}

void rsvTsProbe(const string& filename) {
	ifstream f(filename, ios::binary);
	if (!f) { logg(E, "no se pudo abrir ", filename, "\n"); return; }
	f.seekg(0, ios::end);
	int64_t fsize = f.tellg();
	f.seekg(0, ios::beg);
	size_t to_read = to_size_t(min<int64_t>(fsize, 8 * 1024 * 1024));
	vector<uchar> buf(to_read);
	f.read((char*)buf.data(), to_read);
	to_read = (size_t)f.gcount();

	logg(I, "TS probe: ", filename, " (", fsize, " bytes)\n");
	TsGrid grid = detectTsPacketSize(buf.data(), to_read);
	if (!grid.ok()) {
		logg(W, "  no parece MPEG-TS (no se detecto reticula de sync 0x47)\n");
		return;
	}
	logg(I, "  reticula: ", grid.stride, " bytes/paquete, sync en +", grid.sync_off,
		(grid.stride == 192 ? " (M2TS)" : grid.stride == 204 ? " (con FEC)" : " (TS)"), "\n");

	TsProgram prog = parseTsProgram(buf.data(), to_read, grid);
	if (prog.pmt_pid < 0) { logg(W, "  no se encontro PAT/PMT en los primeros ", to_read, " bytes\n"); return; }
	logg(I, "  PMT PID: ", hexIf(prog.pmt_pid), ", PCR PID: ", hexIf(prog.pcr_pid), "\n");
	logg(I, "  streams (", prog.streams.size(), "):\n");
	for (auto& s : prog.streams)
		logg(I, "    PID ", hexIf(s.pid), "  stream_type ", hexIf(s.stream_type), "  ", s.kind, " (", s.codec, ")\n");
	logg(I, "  -> video PID ", hexIf(prog.video_pid), " (type ", hexIf(prog.video_type), "), audio PID ",
		hexIf(prog.audio_pid), " (type ", hexIf(prog.audio_type), ")\n");
}
