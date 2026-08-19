#ifndef EXTRACT_H
#define EXTRACT_H

#include <set>
#include <string>
#include <vector>

#include "common.h"

// v0.3 Pieza D: convertir una imagen carveada en una biblioteca usable.
//
// El censo (-mp4-scan) dice DONDE esta cada grabacion dentro de la imagen, pero deja
// 1015 rangos de bytes anonimos. Esto los saca a ficheros con nombre real —fecha de
// grabacion, camara, resolucion— y con el dano MEDIDO en el nombre, cruzando el censo
// con el mapa del clonado.
//
// Dos cosas que no son obvias y estan resueltas aqui:
//  - Se lee el 'moov' DESDE la imagen para decidir el nombre antes de copiar nada, asi
//    que 538 GB se leen una sola vez (ver mp4meta.h).
//  - El destino puede repartirse entre varios discos: casi nadie tiene un disco libre
//    del tamano de la imagen, pero sumando dos o tres si sale.

struct ExtractOpts {
	std::vector<std::string> dests;      // destinos en orden; se pasa al siguiente al llenarse
	off_t reserve_bytes = 10LL << 30;    // nunca dejar un disco por debajo de esto
	std::string damage_map;              // vacio => <imagen>.mapa.txt si existe
	off_t map_origin = -1;               // -1 => el menor offset del mapa
	std::set<int> only;                  // vacio => todos los clips del censo
	bool dry_run = false;                // enseñar los nombres sin escribir nada

	// --- v0.5: los nombres de verdad ---------------------------------------------
	//
	// 'fs_map' es el CSV que escribe '-fs-names': los nombres y las fechas que el SISTEMA
	// DE FICHEROS tenia apuntados, recuperados de sus entradas de directorio. Sin el, lo
	// unico que se puede poner en un nombre es lo que diga el 'moov' mas el indice del
	// censo — y el indice del censo NO es el numero de la camara (ver fsnames.h).
	std::string fs_map;

	// Como se llama cada fichero:
	//   false (por defecto) -> "2021-02-23_09-39-32_1920x1080_c0903.MOV", el descriptivo de
	//                          siempre: dice lo que hay dentro sin abrirlo.
	//   true                -> "C0415.MP4", el nombre ORIGINAL de la camara.
	//
	// El modo original NO inventa: cuando un clip no tiene entrada en el sistema de ficheros
	// cae al descriptivo. Generar un "C0996.MP4" a partir del indice del censo daria un
	// nombre plausible y falso, que es la familia de fallo mas cara de este proyecto.
	bool naming_original = false;

	// Poner en el fichero de salida la fecha de GRABACION (la del sistema de ficheros si la
	// hay, si no la del 'moov'). Por defecto si: es lo que hace que la carpeta se ordene por
	// fecha igual que se ordenaba en la camara.
	bool stamp_dates = true;
};

// Devuelve 0 si termino, 1 si se quedo sin espacio antes de acabar.
int extractLibrary(const std::string& image, const ExtractOpts& opts);

// Comprueba una biblioteca ya extraida contra el censo, POR TAMANO.
//
// Por que por tamano y no por presencia: un fallo de escritura deja el fichero a medias,
// con su nombre correcto y su etiqueta 'cNNNN' correcta. Contando ficheros salian
// "1015 de 1015" cuando eran 1012 buenos, uno a un tercio y dos de 0 bytes. La unica
// comprobacion que no miente es comparar cada tamano con el que dice el censo.
//
// Devuelve 0 si todo cuadra, 1 si falta o esta truncado algo.
int verifyLibrary(const std::string& image, const std::vector<std::string>& dirs);

#endif // EXTRACT_H
