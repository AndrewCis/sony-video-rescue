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
