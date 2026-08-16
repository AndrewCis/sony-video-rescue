#ifndef PLAN_H
#define PLAN_H

#include <string>

// v0.4 paso 12 — PLAN DE RECUPERACION POR VALOR (pieza C de DISENO-v0.3 §4).
//
// La aportacion conceptual del proyecto, y hasta ahora vivia en un .ps1.
//
// El problema real: tras clonar un disco moribundo quedan miles de tramos que no se
// pudieron leer, repartidos por todo el medio. Releerlos todos son horas sobre un disco
// que se muere y que cada arranque puede ser el ultimo. Pero **no todos valen lo mismo**:
// la mayoria caen en espacio libre, en relleno o en zonas sin nada. Solo unos pocos caen
// dentro de un video, y de esos, unos pocos desbloquean muchisimo mas que el resto.
//
// En el rescate real esto convirtio 87 horas de lectura ciega en tres comandos dirigidos:
// de 6.536 MB pendientes, solo 1.160 MB caian dentro de videos y se concentraban en tres
// sitios.
//
// Lo que NO promete: no decide por ti si vale la pena encender el disco. Ordena, cuenta y
// dice cuanto video hay detras de cada zona; la decision sigue siendo del dueno.

struct PlanOptions {
	std::string census;        // <imagen>.mp4map.json (por defecto, al lado de la imagen)
	std::string damage_map;    // <imagen>.mapa.txt
	off_t map_origin = -1;     // donde empieza la imagen en el disco; -1 = deducir del mapa
	int top = 12;              // cuantas zonas listar
	off_t zone_gap = 64LL * 1024 * 1024;  // huecos menores que esto se funden en una zona
	bool commands = true;      // emitir los comandos de relectura
};

// Devuelve 0 si pudo hacer el plan.
int recoveryPlan(const std::string& image_path, const PlanOptions& o);

#endif // PLAN_H
