#pragma once

#include <string>

#include "common.h"
#include "file.h"

bool isPointingAtRtmdHeader(FileRead& file);
bool isRtmdHeader(const uchar* buff);

// Carving pass 1: scan a raw image/blob for Sony rtmd islands (no reference
// needed), group them into clip candidates by timecode continuity, print a
// census and write <image>.clipmap.json.
void rsvScanImage(const std::string& filename);