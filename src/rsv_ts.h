#pragma once

// MPEG-TS / AVCHD support (v0.2, "el regalo"). Ver DISENO-v0.2.md Fase 1.
// Camino PARALELO al de Sony rtmd (repairRsvBen): TS necesita demux real PES->ES,
// no encaja en el patron "chunk que apunta al archivo". Este archivo arranca por la
// deteccion de reticula y el parseo de PAT/PMT (Paso 1.1).

#include <string>
#include <vector>

#include "common.h"
#include "rsv.h"   // RsvClipCandidate (compartido con el censo Sony)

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

// ---- Carving de imagenes con TS (paso 1.7) ----------------------------------
// El equivalente TS de rsvScanImage: en vez de islas de balizas rtmd, se buscan
// tramos donde la RETICULA de sync 0x47 se mantiene (la baliza del TS, mucho mas
// densa) y se agrupan en grabaciones por continuidad de PTS.

struct TsIsland {
	off_t start = 0, end = 0;
	int stride = 188, sync_off = 0;
	int64_t packets = 0;
	int video_pid = -1;
	int64_t pts_first = -1, pts_last = -1;   // @90 kHz
};

// Censa las islas TS de una imagen cruda y las agrupa en grabaciones. Escribe
// <imagen>.tsmap.json. Devuelve los candidatos (misma struct que el censo Sony para
// poder compartir el driver de carving).
std::vector<RsvClipCandidate> tsScanImage(const std::string& filename);

// ---- Demux PES -> ES (Pasos 1.2-1.3) ---------------------------------------
// En TS los bytes de un frame estan dispersos en decenas de payloads de ~184 B no
// contiguos, asi que hay que reensamblarlos en un stream elemental (ES) contiguo:
// el "mdat sintetico". Cada PES completo = una unidad de acceso (frame).

struct DemuxedSample {
	off_t off = 0;         // offset dentro del fichero ES
	uint size = 0;
	int64_t pts = -1;      // 33 bits @90kHz, -1 si el PES no lo traia
	int64_t dts = -1;      // = pts si el PES solo traia PTS
	bool keyframe = false; // IRAP (HEVC 16-23) / IDR (H.264 tipo 5)
	bool damaged = false;  // perdida de sync/continuidad dentro (o justo antes) de este PES
};

struct DemuxStats {
	int64_t packets_seen = 0;      // paquetes con sync valido
	int64_t packets_lost_sync = 0; // posiciones de la reticula sin 0x47
	int64_t video_packets = 0;
	int64_t cc_errors = 0;         // saltos del continuity_counter = perdida real
	int64_t pes_incomplete = 0;    // PES cuyo largo declarado no cuadro
	int64_t es_bytes = 0;
	int64_t resyncs = 0;           // re-enganches de reticula (fragmentacion)
	int64_t foreign_rejected = 0;  // PES de OTRA grabacion rechazados por PTS
};

struct DemuxedEs {
	std::string es_path;                 // fichero ES escrito (Annex-B)
	int stream_type = -1;
	bool is_hevc = false;
	std::vector<DemuxedSample> samples;
	std::vector<uchar> vps, sps, pps;    // parametros in-band (para el moov sintetico)
	DemuxStats stats;
	int keyframes() const {
		int n = 0;
		for (const auto& s : samples) if (s.keyframe) n++;
		return n;
	}
	int damagedSamples() const {
		int n = 0;
		for (const auto& s : samples) if (s.damaged) n++;
		return n;
	}
};

// ---- Audio (paso 1.5) -------------------------------------------------------
// En TS el audio suele ser AAC en ADTS. Un track mp4a exige AAC CRUDO (sin las
// cabeceras ADTS) + una entrada stsd con esds/AudioSpecificConfig, que hay que
// FABRICAR: la referencia Sony trae PCM 'twos', no sirve de plantilla.

struct AacInfo {
	bool ok = false;
	int obj_type = 0;      // AudioSpecificConfig audioObjectType (2 = AAC-LC)
	int sf_index = 0;      // indice de frecuencia de muestreo
	int sample_rate = 0;
	int channels = 0;
};

// Cabecera de un syncframe AC-3 (ATSC A/52). Lo minimo para partir el stream en frames
// y para fabricar el box 'dac3' del stsd.
struct Ac3Info {
	bool ok = false;
	int fscod = 0;         // 2 bits: 48k / 44.1k / 32k
	int frmsizecod = 0;    // 6 bits: indice en la tabla de tamanos de frame
	int bsid = 0;          // 5 bits
	int bsmod = 0;         // 3 bits
	int acmod = 0;         // 3 bits: configuracion de canales
	bool lfeon = false;
	int sample_rate = 0;
	int channels = 0;      // canales completos (sin contar el LFE)
};

struct DemuxedAudio {
	std::vector<DemuxedSample> samples;   // off dentro del MISMO fichero ES que el video
	AacInfo aac;
	Ac3Info ac3;
	bool is_ac3 = false;
	int64_t first_pts = -1;
	int64_t bytes = 0;
	int64_t adts_frames = 0;
	int64_t damaged_frames = 0;
};

// Demuxea el PID de audio (AAC o AC-3) y ANEXA los frames crudos al fichero ES ya
// escrito por demuxTsVideo (un MP4 tiene un solo mdat: ambas pistas apuntan al mismo
// fichero). AAC: se quitan las cabeceras ADTS (mp4a lleva AAC crudo). AC-3: los
// syncframes van ENTEROS (la entrada 'ac-3' espera el frame completo con su sync).
bool demuxTsAudioAac(const std::string& filename, const std::string& es_path,
                     off_t append_at, DemuxedAudio& out,
                     off_t range_start = 0, off_t range_end = -1);

// Construye el contenido completo de un atomo 'stsd' con una entrada mp4a+esds.
std::vector<uchar> buildMp4aStsd(const AacInfo& a);

// Idem con una entrada 'ac-3' + su box 'dac3' (ETSI TS 102 366 Annex F).
std::vector<uchar> buildAc3Stsd(const Ac3Info& a);

// Demuxea el PID de video a un fichero ES contiguo + indice de muestras.
// range_end < 0 = hasta el fin del fichero. Devuelve false si no es TS o no hay video.
//
// length_prefixed: si es true, cada NAL se escribe con prefijo de longitud de 4 bytes
// (formato HVCC/AVCC) en vez de start codes Annex-B. Es lo que exige el mdat de un
// track hvc1/avc1; el modo Annex-B (false) se conserva porque es el verificable byte
// a byte contra ffmpeg.
bool demuxTsVideo(const std::string& filename, const std::string& es_path,
                  DemuxedEs& out, off_t range_start = 0, off_t range_end = -1,
                  bool length_prefixed = false);

// 'untrunc -ts-demux <archivo.ts> [-dst <dir>]' : demuxea y reporta (diagnostico).
void rsvTsDemux(const std::string& filename);
