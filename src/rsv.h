#pragma once

#include <string>
#include <vector>

#include "common.h"
#include "file.h"

bool isPointingAtRtmdHeader(FileRead& file);
bool isRtmdHeader(const uchar* buff);

struct RsvClipCandidate {
	off_t first_off = 0;
	off_t end_off = 0;  // end of the last rtmd packet (video/audio continue beyond)
	int64_t tc_start_sec = 0, tc_end_sec = 0;
	int packets = 0;
	int continuation_of = -1;
	off_t gop_bytes = 0;  // typical bytes per GOP (rtmd-block spacing), signature of the recording mode
};

// Measures the typical GOP byte size of a Sony file (median rtmd-block spacing) —
// used to match a clip to a reference recorded in the same mode. 0 if undetermined.
off_t measureFileGopBytes(const std::string& filename);

// Carving pass 1: scan a raw image/blob for Sony rtmd islands (no reference
// needed), group them into clip candidates by timecode continuity, print a
// census and write <image>.clipmap.json.
std::vector<RsvClipCandidate> rsvScanImage(const std::string& filename);

// Lo que se puede saber del video de un fichero cuyo INDICE se perdio: los conjuntos
// de parametros viven en el bitstream, no en el moov. Sin resolucion para H.264 (no hay
// parser de tamano para AVC; se reconoce el codec pero no el formato).
struct RawVideoHint {
	bool ok = false;
	bool is_hevc = false;
	int width = 0, height = 0;
	int sps_hits = 0;   // cuantas veces se confirmo: 1 sola coincidencia no se acepta
};
RawVideoHint sniffRawVideoParams(const std::string& filename, off_t max_scan_bytes = 64ll * 1024 * 1024);

// Adversarial self-test of the HEVC bit parsers (untrunc -selftest).
bool rsvSelfTest();