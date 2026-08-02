#ifndef PROFILE_H
#define PROFILE_H

#include <string>
#include <vector>

#include "common.h"

// Biblioteca de perfiles de camara y emparejador (v0.2, cierre de la Fase 2).
//
// El problema que resuelve: para reparar un fichero roto hace falta una REFERENCIA sana
// de la misma camara y el mismo modo de grabacion. Quien no tenga una esta atascado —
// es el requisito mas duro de toda la herramienta. Una biblioteca de perfiles lo quita:
// basta con que ALGUIEN haya aportado un perfil de esa camara.
//
// Un perfil es un MP4 corto y valido (ver mp4carve.cpp: no puede ser un JSON, porque el
// motor aprende de los BYTES del fichero sano) mas un `.profile.json` hermano con su
// ficha. El emparejador lee las fichas, saca la huella del fichero roto y puntua.

// Lo que se puede saber de un fichero, con indice o sin el.
struct MediaFingerprint {
	std::string container;    // "iso-bmff", "mpeg-ts", "sony-rsv", "" si no se reconoce
	std::string brand;        // major_brand del ftyp, si lo hay
	std::string vcodec;       // "hevc" / "h264" / ""
	std::string acodec;       // "mp4a" / "twos" / "aac" / ""
	int width = 0, height = 0;
	double fps = 0;
	int sample_rate = 0;
	off_t gop_bytes = 0;      // firma del MODO de grabacion (espaciado de balizas Sony)
	bool from_moov = false;   // true = leido del indice; false = inferido de los datos
	std::string how;          // como se obtuvo, para poder decirlo en el informe
};

// Ficha de un perfil de la biblioteca (leida de su .profile.json).
struct ProfileEntry {
	std::string json_path, media_path, name;
	MediaFingerprint fp;
	off_t bytes = 0;
	bool usable = false;      // el .MP4 hermano existe y se puede abrir
	std::string problem;
};

// Huella de un fichero cualquiera: intenta el moov y, si no hay, olfatea los datos.
MediaFingerprint probeFingerprint(const std::string& filename);
void printFingerprint(const MediaFingerprint& fp, const std::string& label);

// Carga todos los *.profile.json de un directorio (no recursivo).
std::vector<ProfileEntry> loadProfileLibrary(const std::string& dir);

// Puntua cada perfil contra la huella y devuelve el indice del mejor, o -1 si ninguno
// alcanza el minimo. Con `explain` imprime la tabla de puntuaciones.
int matchProfile(const std::vector<ProfileEntry>& lib, const MediaFingerprint& target,
                 bool explain, std::string* why = nullptr);

// Censo de la biblioteca: valida cada perfil, imprime la tabla y escribe
// <dir>/library.json.
void indexProfileLibrary(const std::string& dir);

// Decodifica el video de un fichero y devuelve cuantos fotogramas salieron de verdad
// (-1 si no se pudo abrir), dejando en `errors` los fallos del decodificador. Contar
// muestras en el moov NO basta: un fichero puede declarar 276 y decodificar 265.
int decodeCountFrames(const std::string& path, int* errors);

#endif // PROFILE_H
