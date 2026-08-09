#ifndef MP4CARVE_H
#define MP4CARVE_H

#include <string>
#include <vector>

#include "common.h"

// v0.2 Fase 2: carving de MP4/MOV genericos dentro de una imagen de disco.
//
// El equivalente generico de rsvScanImage(): alli la baliza son las islas de rtmd de
// Sony, aqui es la cabecera 'ftyp' con la que arrancan practicamente todos los MP4 de
// camara y movil (iPhone, GoPro, DJI, Canon, Android). Desde cada baliza se recorre la
// cadena de boxes de nivel superior para medir hasta donde llega el fichero.
//
// LIMITACION honesta: solo encuentra ficheros cuyo 'ftyp' sobrevivio. Si la cabecera
// fue sobrescrita, el clip no aparece en el censo (para eso estan los caminos
// especificos: -rsv-scan para Sony y -ts-scan para MPEG-TS, que se apoyan en balizas
// repartidas por TODO el fichero, no solo al principio).
struct Mp4Candidate {
	off_t off = 0;            // posicion del 'ftyp' en la imagen
	off_t end = 0;            // fin estimado del fichero (primer byte que ya no le pertenece)
	std::string brand;        // major_brand del ftyp ("isom", "mp42", "qt  ", "MSNV"...)
	bool has_moov = false;    // hay indice: probablemente se abra tal cual
	bool has_mdat = false;
	off_t mdat_size = 0;
	bool truncated = false;   // un box declara mas bytes de los que quedan en la imagen
	bool open_ended = false;  // un box con size==0 ("hasta el final del fichero")
	// Donde empieza el box cuyo tamano NO se pudo validar (el que trunca o el size==0).
	// Todo lo anterior esta comprobado box a box; lo posterior es solo lo que ese box
	// RECLAMA. La distincion importa: un mdat con tamano obsoleto (su fichero fue
	// sobrescrito) reclamaba hasta el final de la imagen y el censo descartaba todas
	// las balizas posteriores — clips reales desaparecian en silencio (auditoria
	// 2026-08-08). La cobertura solo avanza sobre lo validado.
	off_t claim_from = -1;
	int boxes = 0;
	int resyncs = 0;          // veces que hubo que saltar a la siguiente baliza
	off_t gap_bytes = 0;      // bytes ilegibles saltados (cabeceras destruidas)
	bool rooted_at_mdat = false;  // el fichero perdio su cabecera: solo se encontro el mdat
	std::string note;
};

// Pasada 1: censo. Recorre la imagen, imprime lo encontrado y escribe
// <imagen>.mp4map.json. No necesita fichero de referencia.
std::vector<Mp4Candidate> mp4ScanImage(const std::string& filename);

// Copia [beg, end) de la imagen a out_path. Devuelve false si no pudo.
bool mp4ExtractRange(const std::string& image, off_t beg, off_t end, const std::string& out_path);

#endif // MP4CARVE_H
