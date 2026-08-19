#ifndef FSNAMES_H
#define FSNAMES_H

#include <cstdint>
#include <string>
#include <vector>

#include "common.h"

class FileRead;

// v0.5 — LOS NOMBRES ORIGINALES, QUE NO ESTAN EN EL VIDEO.
//
// De donde sale esto. Peticion de Juan: que los clips rescatados se llamen como se
// llamaban ("C0415.MP4") y conserven su fecha. Lo primero fue medir de donde podria salir
// ese nombre, y la respuesta es que del .MP4 no sale: ni Sony ni Canon guardan su propio
// nombre de fichero. En la cabecera hay marca, modelo y el software, y nada mas.
//
// El 'cNNNN' que llevan hoy los ficheros de la biblioteca es el INDICE DEL CENSO
// (extract.cpp, idxTag), no un nombre de camara. Que 'c0909' se parezca a un 'C0909.MP4'
// de Sony es coincidencia del formato, y es una coincidencia peligrosa: invita a creer que
// el numero significa algo que no significa. Generarlo a partir del indice habria dado un
// nombre perfectamente plausible y FALSO — la misma familia que las trampas 96 a 107.
//
// Pero el nombre si existe, en otro sitio: LAS ENTRADAS DE DIRECTORIO DEL SISTEMA DE
// FICHEROS. Cuando se borra o se formatea una tarjeta, las entradas siguen escritas en el
// disco; lo que se rompe es el arbol que las enlazaba. Cada entrada lleva nombre, fecha de
// creacion, primer cluster y tamano — y con el primer cluster se empareja con el censo POR
// OFFSET, que es exactamente el dato que hacia falta.
//
// Medido sobre el clon del rescate real: particion exFAT en el offset 210.763.776, boot
// sector valido, y del arbol enlazado solo sobreviven cuatro carpetas de sistema. Las
// entradas de los videos estan ahi sueltas. Por eso este modulo NO recorre el arbol: barre
// la imagen buscando conjuntos de entradas huerfanas.

// Un fichero tal y como lo describia el sistema de ficheros.
struct FsEntry {
	std::string name;             // "C0415.MP4"
	uint64_t bytes = 0;           // DataLength de la entrada
	uint64_t valid_bytes = 0;     // ValidDataLength (puede ser menor si se estaba grabando)
	uint32_t first_cluster = 0;
	off_t disk_off = -1;          // offset del primer cluster EN EL DISCO
	// Las fechas van como "hora de pared": lo que marcaba el reloj de la camara, sin
	// interpretar. Se guardan como segundos desde 1970 CONTADOS EN UTC, que es solo una
	// forma compacta de escribir esos componentes — no significa que la hora fuera UTC.
	int64_t created = 0;          // 0 si no se pudo leer
	int64_t modified = 0;
	// exFAT guarda ademas un desfase horario, pero con un bit que dice si vale. Cuando NO
	// vale —el caso de las tarjetas de camara— la marca es hora LOCAL de donde se grabo, y
	// hay que tratarla como tal al ponerla en un fichero. Confundir las dos cosas corre
	// todas las fechas las horas que tenga la zona: medido, 23:29 salia como 18:29.
	bool tz_known = false;
	bool deleted = false;         // la entrada estaba marcada como borrada (0x05 en vez de 0x85)
	bool contiguous = false;      // NoFatChain: los clusters van seguidos, sin consultar la FAT
	bool is_dir = false;
	off_t entry_at = 0;           // donde estaba la propia entrada, para poder volver a mirar
};

// La geometria de una particion exFAT. Sin esto un 'primer cluster' no se puede convertir
// en un offset, y el emparejamiento con el censo es justo eso.
struct ExfatGeom {
	bool ok = false;
	off_t part_at = 0;            // offset del boot sector EN LA IMAGEN
	uint32_t fat_off = 0, fat_len = 0;
	uint32_t heap_off = 0, cluster_count = 0, root_cluster = 0;
	uint32_t sector_size = 512;
	uint32_t cluster_sectors = 0;

	// Offset del cluster n dentro de la imagen. Devuelve -1 si n esta fuera del heap.
	off_t clusterOffset(uint64_t n) const;
	uint64_t clusterBytes() const { return (uint64_t)sector_size * cluster_sectors; }
};

// Busca el boot sector exFAT. La firma "EXFAT   " esta en el byte 3 de su sector, y hay una
// copia de seguridad 12 sectores mas adelante; con encontrar una basta. Se buscan solo
// posiciones alineadas a sector, que es donde puede estar: buscarla byte a byte encuentra
// ademas cualquier "EXFAT   " que aparezca dentro de un video por azar.
//
// NUNCA lanza: si no hay particion exFAT devuelve un ExfatGeom con ok=false.
ExfatGeom findExfatBoot(FileRead& f, off_t search_beg = 0, off_t search_end = 0);

// Barre [beg, end) buscando conjuntos de entradas de directorio SUELTOS, sin recorrer el
// arbol. Un conjunto son tres entradas seguidas de 32 bytes: 0x85 (fichero) + 0xC0 (flujo)
// + 0xC1 (nombre), y las que hagan falta para el resto del nombre.
//
// EL DISCRIMINADOR ES EL CHECKSUM, no el patron. Sobre 599 GB de video comprimido el patron
// 0x85/0xC0/0xC1 alineado a 32 sale por azar muchisimas veces; el checksum de 16 bits que
// exFAT guarda en la propia entrada deja pasar 1 de cada 65.536 de esos. Sin el, esta
// funcion devuelve basura con pinta de nombres.
std::vector<FsEntry> scanExfatEntries(FileRead& f, const ExfatGeom& geom,
                                      off_t beg = 0, off_t end = 0);

// El modo '-fs-names': busca la particion, barre las entradas, y escribe
// <imagen>.fsnames.csv. 'map_origin' es donde empieza la imagen dentro del disco, igual que
// en '-extract': los offsets del censo son de la IMAGEN y los del sistema de ficheros son
// del DISCO, y sin esa resta no se emparejan.
// 'geom_from' es de donde leer el boot sector cuando NO esta en la propia imagen: el
// clonador parte el disco en dos ficheros (el primer GiB aparte) y la particion arranca
// dentro del primero, asi que barrer el segundo sin esto deja todas las entradas SIN
// offset — encontradas y sin poder emparejar, que no sirve de nada.
int fsNamesReport(const std::string& image, off_t map_origin,
                  const std::string& geom_from = std::string());

// Lee el CSV que escribe fsNamesReport. Devuelve vacio si no se puede: NUNCA lanza.
std::vector<FsEntry> readFsNames(const std::string& path);

#endif  // FSNAMES_H
