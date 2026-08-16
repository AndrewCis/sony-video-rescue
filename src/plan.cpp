#include "plan.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include "census.h"
#include "common.h"

using namespace std;

namespace {

string mb(off_t b) { return ss(b / (1024.0 * 1024), " MB"); }
string gb(off_t b) { return ss(b / (1024.0 * 1024 * 1024), " GB"); }

// Una zona: un tramo del disco que conviene releer de una pasada, con lo que hay detras.
struct Zone {
	off_t beg = 0, end = 0;      // offsets EN LA IMAGEN
	off_t bad_bytes = 0;         // bytes ilegibles dentro de la zona
	off_t value_bytes = 0;       // de esos, los que caen dentro de algun video
	vector<int> clips;           // indices del censo afectados
};

}  // namespace

int recoveryPlan(const string& image_path, const PlanOptions& o) {
	string census_path = o.census.empty() ? image_path + ".mp4map.json" : o.census;
	string map_path = o.damage_map.empty() ? image_path + ".mapa.txt" : o.damage_map;

	off_t image_bytes = 0;
	vector<CensusClip> clips = readCensus(census_path, &image_bytes);
	if (clips.empty()) {
		logg(E, "no se pudo leer el censo: ", census_path, "\n");
		logg(I, "generalo primero: untrunc -mp4-scan <imagen>\n");
		return 1;
	}

	off_t origin = o.map_origin;
	vector<BadRange> bad = readDamageMap(map_path, &origin);
	if (bad.empty()) {
		logg(E, "no se pudo leer el mapa del clonado, o no hay nada pendiente: ", map_path, "\n");
		logg(I, "sin mapa no hay plan que hacer: todo lo del censo ya se leyo bien\n");
		return 1;
	}

	off_t total_bad = 0;
	for (const BadRange& r : bad) total_bad += r.end - r.beg;

	logg(I, "\n=== plan de recuperacion por valor ===\n");
	logg(I, "  censo        : ", (int)clips.size(), " clips",
	     image_bytes ? ss(" · imagen de ", gb(image_bytes)) : string(""), "\n");
	logg(I, "  mapa         : ", (int)bad.size(), " tramo(s) ilegible(s) · ", mb(total_bad),
	     " pendientes\n");
	logg(I, "  origen       : ", origin, " (donde empieza la imagen en el disco)\n");

	// --- 1. cuanto de lo pendiente cae DENTRO de un video ---------------------------
	//
	// Es la pregunta que lo cambia todo: la mayoria de lo pendiente suele caer en espacio
	// libre o en relleno, y releer eso no devuelve un solo fotograma.
	off_t inside = 0;
	vector<pair<int, off_t>> per_clip;      // {indice, bytes malos dentro del clip}
	for (const CensusClip& c : clips) {
		off_t b = badBytesIn(bad, c.off, c.end);
		if (b <= 0) continue;
		inside += b;
		per_clip.push_back({c.index, b});
	}

	logg(I, "  dentro de video: ", mb(inside), " de ", mb(total_bad), " (",
	     total_bad ? (int)llround(100.0 * inside / total_bad) : 0, " %) en ",
	     (int)per_clip.size(), " clip(s)\n");
	if (inside == 0) {
		logg(I, "\nNada de lo pendiente cae dentro de un video: releer el disco no"
		        " devolveria ni un fotograma. No enciendas el disco.\n");
		return 0;
	}

	// --- 2. agrupar por ZONA, no por clip -------------------------------------------
	//
	// Por que no por clip: un clip con dano en dos sitios lejanos genera un comando que
	// abarca todo el hueco entre ellos (y puede ser un giga de nada), y dos clips que
	// comparten zona generan el mismo comando dos veces. Los dos defectos los tenia el
	// prioridad.ps1 original.
	vector<Zone> zones;
	for (const BadRange& r : bad) {
		if (!zones.empty() && r.beg - zones.back().end <= o.zone_gap) {
			zones.back().end = max(zones.back().end, r.end);
		} else {
			Zone z;
			z.beg = r.beg;
			z.end = r.end;
			zones.push_back(z);
		}
		zones.back().bad_bytes += r.end - r.beg;
	}

	// Cuanto video hay detras de cada zona.
	for (Zone& z : zones) {
		for (const CensusClip& c : clips) {
			if (c.end <= z.beg || c.off >= z.end) continue;
			off_t v = badBytesIn(bad, max(c.off, z.beg), min(c.end, z.end));
			if (v <= 0) continue;
			z.value_bytes += v;
			z.clips.push_back(c.index);
		}
	}

	vector<Zone*> ranked;
	for (Zone& z : zones) if (z.value_bytes > 0) ranked.push_back(&z);
	sort(ranked.begin(), ranked.end(),
	     [](const Zone* a, const Zone* b) { return a->value_bytes > b->value_bytes; });

	logg(I, "  zonas        : ", (int)zones.size(), " en total, ", (int)ranked.size(),
	     " con video detras\n");

	off_t cum = 0;
	int shown = 0;
	logg(I, "\n  #  |  zona en la imagen           | releer   | desbloquea | clips\n");
	logg(I, "-----+------------------------------+----------+------------+-------\n");
	for (const Zone* z : ranked) {
		if (shown >= o.top) break;
		cum += z->value_bytes;
		string clips_txt;
		for (size_t i = 0; i < z->clips.size() && i < 4; i++)
			clips_txt += (i ? "," : "") + ss("c", z->clips[i]);
		if (z->clips.size() > 4) clips_txt += ss(",+", (int)z->clips.size() - 4);
		logg(I, "  ", ++shown, (shown < 10 ? "  | " : " | "), z->beg, " .. ", z->end,
		     "  | ", mb(z->end - z->beg), " | ", mb(z->value_bytes), " | ", clips_txt, "\n");
	}
	if ((int)ranked.size() > shown)
		logg(I, "  (", (int)ranked.size() - shown, " zona(s) mas, ", mb(inside - cum),
		     " entre todas)\n");

	logg(I, "\n  las ", shown, " primeras zonas desbloquean ", mb(cum), " de ", mb(inside),
	     " (", inside ? (int)llround(100.0 * cum / inside) : 0, " % del valor)\n");

	// --- 3. la contrapartida barata, que el rescate real demostro -------------------
	//
	// Contradato medido: de los 68,9 MB recuperados en las pasadas 2 del rescate real,
	// 66,5 MB los saco una pasada de BARRIDO sobre lo pendiente disperso y solo 2,4 MB el
	// ataque dirigido a las tres zonas de mayor valor. La zona con mas valor teorico
	// estaba fisicamente muerta y no solto nada. Por eso el plan no puede ofrecer solo el
	// ataque dirigido: seria repetir el error con mejor presentacion.
	off_t scattered = inside - cum;
	logg(I, "\n  OJO con fiarte solo del orden: en el rescate real de 2026-08 el ataque\n"
	        "  dirigido a las tres zonas de mas valor saco 2,4 MB, y una pasada de barrido\n"
	        "  sobre lo pendiente disperso saco 66,5 MB. La zona con mas valor teorico\n"
	        "  estaba fisicamente muerta. Haz las dos cosas, y el barrido primero si el\n"
	        "  disco aguanta poco.\n");
	if (scattered > 0)
		logg(I, "  (repartido fuera de las ", shown, " primeras: ", mb(scattered), ")\n");

	if (!o.commands) return 0;

	// --- 4. comandos, en GB enteros del DISCO ---------------------------------------
	logg(I, "\n  comandos (offsets del DISCO, no de la imagen):\n");
	for (int i = 0; i < shown; i++) {
		const Zone* z = ranked[i];
		off_t d0 = (z->beg + origin) / (1024LL * 1024 * 1024);
		off_t d1 = (z->end + origin + (1024LL * 1024 * 1024) - 1) / (1024LL * 1024 * 1024);
		if (d1 <= d0) d1 = d0 + 1;
		logg(I, "    .\\clonar.ps1 -Pasada 2 -DesdeGB ", d0, " -HastaGB ", d1,
		     "    # ", mb(z->value_bytes), " de video\n");
	}
	logg(I, "\n    .\\clonar.ps1 -Pasada 2"
	        "                              # barrido de TODO lo pendiente\n");
	return 0;
}
