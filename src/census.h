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
// 'lines_ok', si se pasa, recibe CUANTAS lineas se entendieron. Sirve para lo unico que
// el vector de vuelta no puede decir por si solo: un mapa VACIO y un mapa ILEGIBLE se ven
// igual desde fuera —cero tramos malos— y significan lo contrario. Uno dice "este disco
// esta sano"; el otro, "no supe leer esto". Es la trampa 125, que ya costo una vez.
// 'lines_ok': cuantas lineas se entendieron. Cero significa "no supe leer esto", que NO es
// lo mismo que "no habia danos" aunque el vector vuelva vacio en los dos casos (trampa 134).
// 'domain_end': hasta donde llega lo que el mapa DESCRIBE, contando tambien los tramos
// buenos, ya relativo al origen. Sirve para saber si un mapa habla del fichero que se le da.
std::vector<BadRange> readDamageMap(const std::string& path, off_t* origin_io,
                                    int* lines_ok = nullptr,
                                    off_t* domain_end = nullptr,
                                    off_t* domain_beg = nullptr);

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


// --- REGIONES A CERO: la huella que deja un disco que no se pudo leer ---------------
//
// Cuando el rescate se topa con un sector ilegible, escribe CEROS en su sitio y sigue. Eso
// deja una firma reconocible en el fichero recuperado: bloques enteros a cero, y ALINEADOS
// al tamano con el que se leyo el disco. Medido en un .MOV real del rescate: 1.048.576
// ceros exactos empezando en el offset 63.963.136, que es el megabyte 61 clavado.
//
// Por que merece la pena decirlo: convierte "hay artefactos por el final" en "el megabyte
// 61 no se pudo leer". Y ademas dice QUE releer si algun dia el disco vuelve a conectarse.
//
// OJO CON UNA COSA, y es la razon de que 'tail' exista: los ceros NO siempre son dano. Una
// camara sobredimensiona el 'mdat' mientras graba y lo que sobra se queda a cero, asi que
// una region de ceros AL FINAL es probablemente relleno legitimo. La que no tiene excusa es
// la que esta EN MEDIO, con datos buenos a los dos lados.
struct ZeroHole {
	off_t off = 0;
	off_t len = 0;
	bool tail = false;      // llega hasta el final del fichero (puede ser relleno, no dano)
};

struct ZeroScan {
	std::vector<ZeroHole> holes;
	off_t total = 0;        // bytes a cero contados (solo de los tramos que superan el minimo)
	off_t inside = 0;       // los que estan EN MEDIO, que son los que de verdad preocupan
	off_t file_len = 0;
	off_t align = 0;        // alineacion comun de los tramos (0 = no se aprecia ninguna)
};

// Recorre el fichero entero buscando tramos a cero de al menos 'min_run' bytes. Es una
// lectura secuencial: cuesta lo que cuesta leer el fichero.
ZeroScan scanZeroHoles(const std::string& path, off_t min_run = 64 * 1024);
void printZeroScan(const ZeroScan& z);
#endif // CENSUS_H
