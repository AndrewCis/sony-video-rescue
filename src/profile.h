#ifndef PROFILE_H
#define PROFILE_H

#include <string>
#include <vector>

#include "common.h"

// El juez —medir fotogramas, decodificar y dar veredicto— se mudo a verify.h el 2026-08-27,
// para que se pueda enlazar sin arrastrar el reparador. Se incluye aqui porque los perfiles
// de camara lo usan para medir; quien solo necesite juzgar un fichero incluya "verify.h" a
// secas y se ahorra todo esto.
#include "verify.h"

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

	// Firma del MODO, version GENERAL: bytes por fotograma, contando marcadores de unidad
	// de acceso (AUD) en una ventana del fichero.
	//
	// Por que hace falta ademas de gop_bytes: gop_bytes solo existe para Sony (mide el
	// espaciado de las balizas rtmd). Esto vale para cualquier camara que escriba AUD y
	// resuelve un fallo real: un clip GoPro se reparo con una referencia de la MISMA
	// camara y el MISMO firmware pero de 1080p, cuando el roto era el proxy LRV de
	// 848x480 que la GoPro graba en paralelo a cada toma. El avcC copiado configuraba el
	// decodificador a 1920x1080 para datos de 480p -> pantalla gris. Medido: 93 KB/f la
	// referencia, 5,5 KB/f el proxy, 7,4 KB/f el roto. Marca y firmware no distinguian
	// nada; esto si.
	//
	// Lo decisivo: se mide en los DOS lados SIN moov. En un fichero sin indice no hay
	// resolucion, ni fps, ni codec declarado — pero bytes entre numero de AUD si.
	off_t bytes_per_frame = 0;

	std::string maker;        // firma de fabricante en la cabecera ("GoPro", "DJI"...)
	bool from_moov = false;   // true = leido del indice; false = inferido de los datos
	std::string how;          // como se obtuvo, para poder decirlo en el informe
};

// Firma de fabricante en los primeros KB ("GoPro", "DJI", "Canon"...). Vacio si no hay.
// A veces es la unica pista: un clip sin fecha ni modelo traia 'GPRO' y el firmware
// 'HD7.01.01.90.00', identicos a los de la camara correcta.
std::string sniffMaker(const std::string& filename);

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

// --- Eleccion automatica de referencia (v0.3c) --------------------------------------
//
// El requisito mas duro de la herramienta es tener una referencia sana de la MISMA camara
// y el MISMO modo. En un rescate real la biblioteca recuperada ES el almacen de
// referencias, pero tiene mil ficheros y elegir a mano cuesta horas — se hizo, y aun asi
// se eligio mal una vez (el proxy de 480p contra un clip de 1080p).
//
// Embudo de tres pasos, del mas barato al mas caro:
//   1. 64 KB por candidato: marca del ftyp + firma de fabricante. Criba masiva.
//   2. peso por fotograma sobre los que sobreviven. Es el que separa modos.
//   3. se devuelve la lista ordenada; quien repare usa la primera y, si la
//      autoverificacion protesta, tiene la segunda ahi mismo.
struct RefCandidate {
	std::string path;
	double score = 0;
	std::string why;
};
std::vector<RefCandidate> rankReferences(const std::string& dir, const std::string& broken,
                                         int max_measure = 48);

#endif // PROFILE_H
