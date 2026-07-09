#pragma once

// MPEG-TS / AVCHD support (v0.2, "el regalo"). Ver DISENO-v0.2.md Fase 1.
// Camino PARALELO al de Sony rtmd (repairRsvBen): TS necesita demux real PES->ES,
// no encaja en el patron "chunk que apunta al archivo". Este archivo arranca por la
// deteccion de reticula y el parseo de PAT/PMT (Paso 1.1).

#include <string>
#include <vector>

#include "common.h"

// Reticula de paquetes TS: stride 188 (TS desnudo), 192 (M2TS con prefijo ATS de
// 4 bytes, sync en +4) o 204 (con FEC). sync_off = offset del byte 0x47 dentro del
// paquete (0 para 188/204, 4 para 192).
struct TsGrid {
	int stride = 0;
	int sync_off = 0;
	bool ok() const { return stride > 0; }
};

struct TsStream {
	int pid = -1;
	int stream_type = -1;
	const char* kind = "data";  // "video" / "audio" / "data"
	const char* codec = "?";
};

struct TsProgram {
	int pmt_pid = -1;
	int pcr_pid = -1;
	int video_pid = -1, video_type = -1;
	int audio_pid = -1, audio_type = -1;
	std::vector<TsStream> streams;
	bool ok() const { return video_pid >= 0; }
};

// Autodeteccion de la reticula por autocorrelacion del sync 0x47. Devuelve stride=0
// si el buffer no parece MPEG-TS.
TsGrid detectTsPacketSize(const uchar* data, size_t len);

// Parseo minimo de PAT (PID 0) -> PMT -> streams. Maneja el caso comun (PAT/PMT
// caben en un paquete). Requiere una reticula valida.
TsProgram parseTsProgram(const uchar* data, size_t len, const TsGrid& grid);

// 'untrunc -ts-probe <archivo.ts>' : imprime reticula + PAT/PMT (diagnostico).
void rsvTsProbe(const std::string& filename);
