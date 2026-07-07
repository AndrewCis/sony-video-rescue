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
};

// Carving pass 1: scan a raw image/blob for Sony rtmd islands (no reference
// needed), group them into clip candidates by timecode continuity, print a
// census and write <image>.clipmap.json.
std::vector<RsvClipCandidate> rsvScanImage(const std::string& filename);

// Adversarial self-test of the HEVC bit parsers (untrunc -selftest).
bool rsvSelfTest();