#include "rsv_ts.h"

#include <algorithm>
#include <fstream>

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

}  // namespace

TsGrid detectTsPacketSize(const uchar* data, size_t len) {
	TsGrid best;
	double best_ratio = 0;
	int best_hits = 0;
	const size_t scan = min(len, to_size_t(2 * 1024 * 1024));
	const int strides[] = {188, 192, 204};

	for (int stride : strides) {
		for (int off : {0, 4}) {
			if (off >= stride) continue;
			int hits = 0, checked = 0;
			for (size_t p = to_size_t(off); p < scan && checked < 1000; p += stride, ++checked) {
				if (data[p] == 0x47) hits++;
			}
			if (checked < 20) continue;
			double ratio = (double)hits / checked;
			// preferimos mas aciertos absolutos con ratio alto; 192 solo si sync en +4
			if (ratio >= 0.95 && hits > best_hits) {
				best_hits = hits;
				best_ratio = ratio;
				best.stride = stride;
				best.sync_off = off;
			}
		}
	}
	(void)best_ratio;
	return best;
}

TsProgram parseTsProgram(const uchar* data, size_t len, const TsGrid& grid) {
	TsProgram prog;
	if (!grid.ok()) return prog;

	auto sectionStart = [&](const uchar* pkt, int& out_base) -> bool {
		bool pusi = (pkt[1] >> 6) & 1;   // payload_unit_start_indicator
		if (!pusi) return false;
		int po = payloadOffset(pkt);
		if (po < 0) return false;
		int ptr = pkt[po];               // pointer_field
		out_base = po + 1 + ptr;
		return out_base < grid.stride - 3;
	};

	// Pasada 1: PAT (PID 0) -> pmt_pid
	for (size_t p = to_size_t(grid.sync_off); p + grid.stride <= len && prog.pmt_pid < 0; p += grid.stride) {
		const uchar* pkt = data + p;
		if (pkt[0] != 0x47) continue;
		int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
		if (pid != 0) continue;
		int base;
		if (!sectionStart(pkt, base)) continue;
		const uchar* s = pkt + base;
		if (s + 8 > pkt + grid.stride) continue;
		if (s[0] != 0x00) continue;      // table_id PAT
		int section_len = ((s[1] & 0x0f) << 8) | s[2];
		int loop_end = min(3 + section_len - 4, grid.stride - base);
		for (int i = 8; i + 4 <= loop_end; i += 4) {
			int program = (s[i] << 8) | s[i + 1];
			int pmt = ((s[i + 2] & 0x1f) << 8) | s[i + 3];
			if (program != 0) { prog.pmt_pid = pmt; break; }
		}
	}
	if (prog.pmt_pid < 0) return prog;

	// Pasada 2: PMT -> streams
	for (size_t p = to_size_t(grid.sync_off); p + grid.stride <= len; p += grid.stride) {
		const uchar* pkt = data + p;
		if (pkt[0] != 0x47) continue;
		int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
		if (pid != prog.pmt_pid) continue;
		int base;
		if (!sectionStart(pkt, base)) continue;
		const uchar* s = pkt + base;
		if (s + 12 > pkt + grid.stride) continue;
		if (s[0] != 0x02) continue;      // table_id PMT
		int section_len = ((s[1] & 0x0f) << 8) | s[2];
		prog.pcr_pid = ((s[8] & 0x1f) << 8) | s[9];
		int prog_info_len = ((s[10] & 0x0f) << 8) | s[11];
		int i = 12 + prog_info_len;
		int loop_end = min(3 + section_len - 4, grid.stride - base);
		while (i + 5 <= loop_end) {
			int st = s[i];
			int epid = ((s[i + 1] & 0x1f) << 8) | s[i + 2];
			int es_info_len = ((s[i + 3] & 0x0f) << 8) | s[i + 4];
			TsStream ts;
			ts.pid = epid;
			ts.stream_type = st;
			classifyStreamType(st, ts.kind, ts.codec);
			prog.streams.push_back(ts);
			if (string(ts.kind) == "video" && prog.video_pid < 0) { prog.video_pid = epid; prog.video_type = st; }
			if (string(ts.kind) == "audio" && prog.audio_pid < 0) { prog.audio_pid = epid; prog.audio_type = st; }
			i += 5 + es_info_len;
		}
		break;  // primera PMT encontrada
	}
	return prog;
}

bool demuxTsVideo(const string& filename, const string& es_path, DemuxedEs& out,
                  off_t range_start, off_t range_end) {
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

	// Primera posicion de la reticula dentro del rango
	off_t pos0 = grid.sync_off;
	if (pos0 < range_start) {
		off_t k = (range_start - grid.sync_off + grid.stride - 1) / grid.stride;
		pos0 = grid.sync_off + k * grid.stride;
	}

	vector<uchar> pes;              // payload ES del PES en curso
	int64_t cur_pts = -1, cur_dts = -1;
	bool cur_ra = false;
	off_t es_off = 0;
	int last_cc = -1;

	auto flushPes = [&]() {
		if (pes.empty()) return;
		DemuxedSample s;
		s.off = es_off;
		s.size = (uint)pes.size();
		s.pts = cur_pts;
		s.dts = (cur_dts >= 0) ? cur_dts : cur_pts;
		s.keyframe = cur_ra;
		scanAnnexB(pes, 0, out.is_hevc, s.keyframe, out.vps, out.sps, out.pps);
		es.write((const char*)pes.data(), pes.size());
		es_off += (off_t)pes.size();
		out.stats.es_bytes += (int64_t)pes.size();
		out.samples.push_back(s);
		pes.clear();
	};

	const size_t CHUNK = to_size_t(64 * 1024 * 1024 / grid.stride) * grid.stride;
	vector<uchar> buf(CHUNK);
	for (off_t base = pos0; base < range_end; ) {
		f.seekg(base, ios::beg);
		size_t want = to_size_t(min<off_t>((off_t)CHUNK, range_end - base));
		f.read((char*)buf.data(), want);
		size_t got = (size_t)f.gcount();
		if (got < to_size_t(grid.stride)) break;

		for (size_t o = 0; o + to_size_t(grid.stride) <= got; o += to_size_t(grid.stride)) {
			const uchar* pkt = buf.data() + o;
			if (pkt[0] != 0x47) { out.stats.packets_lost_sync++; continue; }
			out.stats.packets_seen++;

			int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
			if (pid != prog.video_pid) continue;
			out.stats.video_packets++;

			int po = payloadOffset(pkt);
			int cc = pkt[3] & 0x0F;
			if (po >= 0) {  // el cc solo avanza en paquetes con payload
				if (last_cc >= 0 && cc != ((last_cc + 1) & 0x0F)) out.stats.cc_errors++;
				last_cc = cc;
			}
			if (po < 0) continue;

			bool pusi = (pkt[1] >> 6) & 1;
			const uchar* pay = pkt + po;
			int pay_len = grid.stride - grid.sync_off - po;
			// en 192/204 el paquete util sigue siendo de 188 bytes desde el sync
			pay_len = min(pay_len, 188 - po);
			if (pay_len <= 0) continue;

			if (pusi) {
				flushPes();
				cur_pts = cur_dts = -1;
				cur_ra = packetHasRandomAccess(pkt);
				// cabecera PES: 00 00 01 <stream_id> <len16> <flags1> <flags2> <hdrlen>
				if (pay_len >= 9 && pay[0] == 0 && pay[1] == 0 && pay[2] == 1) {
					int flags = pay[7];
					int hdr_len = pay[8];
					int ts_flags = (flags >> 6) & 0x3;
					if (ts_flags == 2 && pay_len >= 14) {
						cur_pts = readTimestamp(pay + 9);
					} else if (ts_flags == 3 && pay_len >= 19) {
						cur_pts = readTimestamp(pay + 9);
						cur_dts = readTimestamp(pay + 14);
					}
					int es_start = 9 + hdr_len;
					if (es_start < pay_len) pes.insert(pes.end(), pay + es_start, pay + pay_len);
					else out.stats.pes_incomplete++;
				} else {
					// PUSI sin cabecera PES valida: payload crudo (o dano)
					out.stats.pes_incomplete++;
					pes.insert(pes.end(), pay, pay + pay_len);
				}
			} else {
				if (!pes.empty() || !out.samples.empty()) pes.insert(pes.end(), pay, pay + pay_len);
			}
		}
		base += (off_t)got;
	}
	flushPes();
	es.close();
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
