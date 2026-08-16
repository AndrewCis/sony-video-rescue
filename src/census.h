#ifndef CENSUS_H
#define CENSUS_H

#include <string>
#include <vector>

#include "common.h"

// v0.4 paso 11 — LECTORES DEL CENSO Y DEL MAPA DEL CLONADO.
//
// Vivian dentro del namespace anonimo de extract.cpp, o sea invisibles fuera de ese .cpp.
// Los necesitan al menos tres sitios: el extractor con nombres ('-extract'), el plan de
// recuperacion por valor ('-recovery-plan', paso 12) y el clonador en C++ (paso 15).
// Copiarlos habria sido peor que moverlos: son el punto donde se decide QUE bytes de un
// disco moribundo estan sanos, y dos copias divergen.
//
// Este modulo es un MOVIMIENTO, no un rediseno: mismo comportamiento, mismas cifras.

// --- censo de video (<imagen>.mp4map.json, lo escribe mp4ScanImage) -----------------
//
// Un clip por linea, asi que no hace falta un parser de JSON de verdad: basta con buscar
// cada clave. Se lee el censo YA HECHO en vez de re-escanear porque escanear 599 GB son
// horas y el censo no cambia.
struct CensusClip {
	int index = 0;
	off_t off = 0, end = 0, bytes = 0;
	std::string brand, note;
	bool has_moov = false, truncated = false, rooted_at_mdat = false;
	off_t gap_bytes = 0;
};

// 'image_bytes' recibe el tamano de la imagen si el censo lo declara. Puede ser nullptr.
// Devuelve vacio si el fichero no se pudo leer: NUNCA lanza.
std::vector<CensusClip> readCensus(const std::string& path, off_t* image_bytes);

// --- mapa del clonado (<imagen>.mapa.txt, lo escribe clonar.ps1) --------------------
//
// Formato: "<offset_en_el_disco> <tamano> <estado>", con '+' leido bien, '-' fallo,
// '?' pendiente, 'z' salio todo ceros (sospechoso).
//
// Todo lo que no sea '+' cuenta como ILEGIBLE. El 'z' tambien, y esa es la leccion cara:
// un disco moribundo devuelve ceros en vez de un error, asi que un tramo que "se leyo
// bien" y salio vacio no se distingue de uno perdido — nos paso, el primer GB clonado
// salio a ceros y parecia correcto.
struct BadRange {
	off_t beg, end;
};

// Los offsets del mapa son del DISCO; los del censo, de la IMAGEN. 'origin_io' es la
// diferencia: si entra >= 0 se respeta, y si entra < 0 se deduce del offset mas bajo del
// mapa y se devuelve por ahi. Los tramos salen ordenados y con los contiguos FUNDIDOS.
std::vector<BadRange> readDamageMap(const std::string& path, off_t* origin_io);

// Bytes ilegibles dentro de [beg, end). Busqueda binaria sobre los tramos ya ordenados.
off_t badBytesIn(const std::vector<BadRange>& bad, off_t beg, off_t end);

// --- utilidades compartidas --------------------------------------------------------

// Parte un texto en lineas SIN usar streams (trampa 51). Aguanta \n y \r\n, y devuelve
// tambien la ultima linea aunque no acabe en salto: un mapa de clonado interrumpido a
// mitad de escritura termina asi, y perder esa linea seria perder el ultimo tramo.
std::vector<std::string> splitLines(const std::string& s);

// Lectores de campos sobre una linea de JSON de una sola linea.
bool jsonNum(const std::string& line, const std::string& key, long long* out);
bool jsonStr(const std::string& line, const std::string& key, std::string* out);
bool jsonBool(const std::string& line, const std::string& key);

#endif // CENSUS_H
