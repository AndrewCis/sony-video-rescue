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
