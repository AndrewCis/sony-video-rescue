// lossmap — ¿este vídeo se ve, y qué se perdió exactamente?
//
// El juez, en un binario propio. No repara nada: mira un fichero y responde dos preguntas
// que el resto del sector responde mal o no responde:
//
//   1. ¿SE VE?  No "¿abre?" — se ve. Se decodifica de verdad y se cuentan los fotogramas
//      que fallan y en qué segundo. Casi todo el mercado entrega una vista previa para que
//      juzgue el ojo humano; un ojo humano no cuenta 9.084 fotogramas rotos de 10.014.
//
//   2. ¿QUÉ SE PERDIÓ, EN SEGUNDOS?  Si se le pasa el mapa del clonador —los sectores que
//      el disco no pudo dar— cruza esos bytes con el índice del vídeo y responde en el
//      idioma de quien va a montar el material: "se congela 1,4 s en el minuto 3:12",
//      no "faltan 830 KB en el offset 110854144".
//
// POR QUÉ EXISTE SEPARADO. Nació dentro de una herramienta de rescate de 600 GB de disco
// moribundo, y ahí sigue. Vive aparte porque es la pieza que más falta fuera: el eslabón
// que nadie más tiene. Y porque para juzgar un fichero no hace falta cargar con un motor
// de reparación entero — este binario enlaza ffmpeg y cuatro módulos, ni una caja del
// reparador.
//
//   "Freeze beats glitch, and honesty beats both."
//
// De las tres, esta herramienta es la tercera. No arregla ni disimula: dice la verdad y la
// sitúa en el tiempo.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "census.h"
#include "common.h"
#include "file.h"
#include "idioma.h"
#include "mp4meta.h"
#include "verify.h"

using namespace std;

namespace {

void uso() {
	fprintf(stderr, "%s", tr(
	    "lossmap — does this video actually play, and what exactly was lost?\n"
	    "\n"
	    "  lossmap <video> [options]\n"
	    "\n"
	    "  --full              Decode the WHOLE file instead of a short sample.\n"
	    "                      Slower, and the only way to see damage in the MIDDLE:\n"
	    "                      a short sample skips it by construction.\n"
	    "  --map <file>        Cloner rescue map (ddrescue format, decimal or hex).\n"
	    "                      With it, loss is reported in SECONDS of playback.\n"
	    "  --map-origin <n>    Where the image starts on the disk. Default: deduced\n"
	    "                      from the map's lowest offset.\n"
	    "  --at <n>            Offset of this video INSIDE the image, if carved from one.\n"
	    "  --json              JSON output instead of text.\n"
	    "  --quiet             Verdict only.\n"
	    "  --lang <en|es>      Language of the output. Default: English.\n"
	    "                      Also read from LOSSMAP_LANG, if set.\n"
	    "\n"
	    "Exit codes:  0 = plays clean · 1 = damage found, or the answer could not be\n"
	    "             established · 2 = could not open · 3 = usage error\n"
	    "\n"
	    "Examples:\n"
	    "  lossmap clip.mp4 --full\n"
	    "  lossmap clip.mp4 --full --map disk.map --at 4294967296 --json\n",

	    "lossmap — ¿este video se ve, y que se perdio exactamente?\n"
	    "\n"
	    "  lossmap <video> [opciones]\n"
	    "\n"
	    "  --full              decodifica el fichero ENTERO, no una muestra.\n"
	    "                      Mas lento y es lo UNICO que ve el dano que esta en medio:\n"
	    "                      la muestra corta se lo salta por construccion.\n"
	    "  --map <fichero>     mapa del clonador (formato ddrescue, decimal o hexadecimal).\n"
	    "                      Con el, la perdida se reporta en SEGUNDOS de reproduccion.\n"
	    "  --map-origin <n>    donde empieza la imagen en el disco. Por defecto se deduce\n"
	    "                      del offset mas bajo del mapa.\n"
	    "  --at <n>            offset del video DENTRO de la imagen, si se extrajo de una.\n"
	    "  --json              salida JSON en vez de texto.\n"
	    "  --quiet             solo el veredicto.\n"
	    "  --lang <en|es>      idioma de la salida. Por defecto, ingles.\n"
	    "                      Tambien se lee de LOSSMAP_LANG, si esta puesta.\n"
	    "\n"
	    "Codigos de salida:  0 = se ve limpio · 1 = hay danos, o no se pudo establecer la\n"
	    "                    respuesta · 2 = no se pudo abrir · 3 = error de uso\n"
	    "\n"
	    "Ejemplos:\n"
	    "  lossmap clip.mp4 --full\n"
	    "  lossmap clip.mp4 --full --map disco.mapa.txt --at 4294967296 --json\n"));
}

string escapaJson(const string& s) {
	string o;
	for (char c : s) {
		switch (c) {
			case '"':  o += "\\\""; break;
			case '\\': o += "\\\\"; break;
			case '\n': o += "\\n";  break;
			case '\r': o += "\\r";  break;
			case '\t': o += "\\t";  break;
			default:
				// Los de control se escapan; lo demas (UTF-8 incluido) pasa tal cual.
				if ((unsigned char)c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
				else o += c;
		}
	}
	return o;
}

}  // namespace

int main(int argc, char** argv) {
	string video, mapa;
	off_t map_origin = -1, at = 0;
	bool full = false, json = false, quiet = false;

	// EL IDIOMA SE RESUELVE ANTES QUE NADA, y en este orden: por defecto inglés, luego la
	// variable de entorno, luego la opción. De menos específico a más — quien escribe
	// '--lang es' en una orden concreta está diciendo algo más preciso que quien puso la
	// variable una vez en su perfil, y tiene que ganar.
	//
	// Se hace en dos pasadas sobre los argumentos porque si no, el idioma del mensaje de
	// error de un argumento anterior dependería de dónde cayó '--lang' en la línea. Y NO se
	// mira la configuración regional del sistema: el valor por defecto es el inglés porque
	// es donde va esta herramienta, y autodetectar lo convertiría en "depende de la máquina",
	// que es lo contrario de un valor por defecto.
	ponIdiomaDeEntorno("LOSSMAP_LANG");
	for (int i = 1; i + 1 < argc; i++) {
		if (string(argv[i]) != "--lang") continue;
		Idioma pedido;
		if (!idiomaDeTexto(argv[i + 1], &pedido)) {
			// Un idioma que no se reconoce NO se ignora en silencio: quien lo pidió va a leer
			// la salida entera creyendo que es la que pidió.
			fprintf(stderr, "lossmap: no language called '%s' (try: en, es)\n", argv[i + 1]);
			return 3;
		}
		ponIdioma(pedido);
	}

	for (int i = 1; i < argc; i++) {
		const string a = argv[i];
		auto siguiente = [&](const char* que) -> string {
			if (i + 1 >= argc) {
				fprintf(stderr, tr("lossmap: '%s' needs a value after it\n",
				                   "lossmap: a '%s' le falta su valor\n"), que);
				exit(3);
			}
			return string(argv[++i]);
		};
		if (a == "--full") full = true;
		else if (a == "--json") json = true;
		else if (a == "--quiet") quiet = true;
		else if (a == "--map") mapa = siguiente("--map");
		else if (a == "--map-origin") map_origin = (off_t)atoll(siguiente("--map-origin").c_str());
		else if (a == "--at") at = (off_t)atoll(siguiente("--at").c_str());
		// Ya se resolvio en la pasada de arriba; aqui solo hay que consumir su valor para que
		// no se tome por el nombre del fichero.
		else if (a == "--lang") siguiente("--lang");
		else if (a == "-h" || a == "--help") { uso(); return 0; }
		else if (!a.empty() && a[0] == '-') {
			// Una opcion desconocida NO se ignora en silencio: quien escribio '--fulll' cree
			// que decodifico el fichero entero y leera un veredicto de la muestra corta.
			fprintf(stderr, tr("lossmap: I do not know the option '%s'\n\n",
			                   "lossmap: no conozco la opcion '%s'\n\n"), a.c_str());
			uso();
			return 3;
		}
		else if (video.empty()) video = a;
		else {
			fprintf(stderr, tr("lossmap: one file at a time ('%s' is extra)\n",
			                   "lossmap: solo se juzga un fichero por vez ('%s' sobra)\n"), a.c_str());
			return 3;
		}
	}

	if (video.empty()) { uso(); return 3; }

	// --- 1. ¿se ve? ---------------------------------------------------------------------
	const RepairCheck c = verifyRepairOutput(video, string(), full);

	// --- 2. ¿que se perdio, y en que segundo? -------------------------------------------
	vector<TramoPerdido> perdidos;
	off_t bytes_ilegibles = 0;
	bool hubo_mapa = false;
	bool mapa_ilegible = false;
	bool sin_posiciones = false;
	// El mapa se entiende, pero describe otro trozo del disco: no dice nada de este fichero.
	bool mapa_no_aplica = false;
	// El mapa se aplica y hay tramos rotos dentro, pero ninguno toca datos de video. Eso NO
	// es "no lo puedo fechar": es un hecho util, y merece decirse distinto.
	bool dano_fuera_de_pistas = false;

	if (!mapa.empty()) {
		off_t origen = map_origin;
		int lineas_ok = 0;
		off_t dom_fin = 0, dom_ini = 0;
		const vector<BadRange> malos = readDamageMap(mapa, &origen, &lineas_ok, &dom_fin, &dom_ini);
		// CERO LINEAS ENTENDIDAS NO ES UN MAPA LIMPIO. Es la trampa 125 otra vez, entrando
		// por la puerta nueva: un fichero que no es un mapa devuelve cero tramos malos, y
		// cero tramos malos se lee como "este disco no tiene ni un byte dañado". Medido aquí
		// mismo antes de arreglarlo: '--map makefile' imprimia SE VE LIMPIO tan tranquilo.
		//
		// La diferencia entre "no hay daño" y "no supe leer esto" no la puede dar el vector
		// de vuelta, porque en los dos casos viene vacio. Por eso readDamageMap cuenta ahora
		// las lineas que entendio.
		if (lineas_ok == 0) {
			mapa_ilegible = true;
		} else {
			hubo_mapa = true;
			// Los offsets del mapa son de la IMAGEN; los del fichero empiezan en 'at'.
			off_t len = 0;
			try { FileRead f(video); len = f.length(); } catch (...) {}

			// UN MAPA QUE NO HABLA DE ESTE FICHERO TAMPOCO ES UN MAPA LIMPIO.
			//
			// Es la trampa 134 por TERCERA vez, y por una puerta nueva. Aqui el mapa se lee
			// perfectamente y se entienden todas sus lineas: lo que pasa es que describe otro
			// trozo del disco. Con un '--at' mal puesto, o con el mapa de otra imagen, el
			// bucle de abajo descarta todos los tramos en silencio, 'bytes_ilegibles' se
			// queda en 0 y el veredicto salia SE VE LIMPIO.
			//
			// Se compara contra el DOMINIO del mapa —lo que el clonador miro— y no contra sus
			// tramos malos: un mapa cuyo dano cae todo antes del video es legitimo y tiene que
			// seguir valiendo. Lo que no vale es que el fichero entero quede fuera de lo que
			// el mapa llego a describir.
			// Se pide que [at, at+len) y [dom_ini, dom_fin) se toquen. Un fichero entero fuera
			// de lo que el mapa describe no es "sin dano": es "nadie miro aqui".
			if (dom_fin > dom_ini && len > 0 && (at >= dom_fin || at + len <= dom_ini)) {
				mapa_no_aplica = true;
			} else {
				vector<pair<off_t, off_t>> zonas;
				for (const BadRange& b : malos) {
					const off_t x0 = b.beg - at, x1 = b.end - at;
					if (x1 <= 0 || (len > 0 && x0 >= len)) continue;   // fuera de este video
					const off_t a0 = x0 < 0 ? 0 : x0;
					const off_t a1 = (len > 0 && x1 > len) ? len : x1;
					if (a1 > a0) { zonas.push_back({a0, a1}); bytes_ilegibles += a1 - a0; }
				}
				if (!zonas.empty()) {
					// 'hubo_posiciones' separa dos cosas que antes se decian igual: que el
					// contenedor no de posiciones de byte, y que las de, pero ningun tramo
					// roto toque datos de video. La primera es "no puedo fecharlo"; la
					// segunda es "el dano cae fuera de las pistas", que es informacion buena.
					bool con_pos = false;
					perdidos = cruzaConTiempo(video, zonas, &con_pos);
					if (perdidos.empty()) {
						if (con_pos) dano_fuera_de_pistas = true;
						else         sin_posiciones = true;
					}
				}
			}
		}
	}

	// --- 3. el informe -------------------------------------------------------------------
	// Un mapa que no se pudo entender IMPIDE decir "limpio": no se sabe si habia dano ahi.
	// Callarselo y dar el visto bueno seria el fallo de la trampa 125 con otra cara.
	// Y un mapa que no habla de este fichero tampoco: no se sabe nada de el.
	const bool limpio = c.opened && c.decode_errors == 0 && perdidos.empty() &&
	                    !sin_posiciones && !mapa_ilegible && !mapa_no_aplica;

	// LO QUE EL MAPA APORTA, DICHO EN EL VEREDICTO.
	//
	// 'c.verdict' lo escribe el juez, que por diseño NO ve el mapa: solo sabe si el fichero
	// decodifica. Volcarlo tal cual dejaba veredictos que decian "abre y decodifica limpio"
	// mientras el mapa aportaba perdida, o mientras el mapa era ilegible. La palabra limpio
	// no admite grados —trampa 133— y aqui volvia por la puerta del mapa.
	string veredicto = c.verdict;
	if (mapa_ilegible)
		veredicto += tr("; and the damage map COULD NOT BE UNDERSTOOD, so what was there is unknown",
		                "; y el mapa de daño NO SE PUDO ENTENDER, asi que no se sabe que habia ahi");
	else if (mapa_no_aplica)
		veredicto += tr("; and the damage map DOES NOT COVER this file, so it says nothing about it",
		                "; y el mapa de daño NO CUBRE este fichero, asi que no dice nada de el");
	else if (sin_posiciones)
		veredicto += tr("; there are unreadable bytes inside but the container gives no positions to date them",
		                "; hay bytes ilegibles dentro pero el contenedor no da posiciones para fecharlos");
	else if (dano_fuera_de_pistas)
		veredicto += tr("; there are unreadable bytes inside, but none touch track data",
		                "; hay bytes ilegibles dentro, pero ninguno toca datos de las pistas");
	else if (!perdidos.empty())
		veredicto += tr("; and the map shows loss in ", "; y el mapa señala pérdida en ")
		            + to_string(perdidos.size()) + tr(" range(s)", " tramo(s)");

	if (json) {
		printf("{\n");
		printf("  \"file\": \"%s\",\n", escapaJson(video).c_str());
		printf("  \"opened\": %s,\n", c.opened ? "true" : "false");
		printf("  \"decoded_whole_file\": %s,\n", c.decoded_all ? "true" : "false");
		// La duración del vídeo, para que "se pierde en el segundo 34" se pueda leer sin ir a
		// buscar a otro sitio si eso es el final o la mitad.
		printf("  \"duration_s\": %.3f,\n", c.duration_s);
		printf("  \"frames_declared\": %d,\n", c.frames_declared);
		printf("  \"frames_decoded\": %d,\n", c.frames_decoded);
		printf("  \"decode_errors\": %d,\n", c.decode_errors);
		printf("  \"verdict\": \"%s\",\n", escapaJson(veredicto).c_str());
		// 'clean' es el UNICO campo que coincide con el codigo de salida, y no estaba: quien
		// leia el JSON tenia que deducir el juicio global interpretando la frase de 'verdict'.
		printf("  \"clean\": %s,\n", limpio ? "true" : "false");
		printf("  \"worrying\": %s,\n", c.worrying ? "true" : "false");

		printf("  \"error_seconds\": [");
		for (size_t i = 0; i < c.error_secs.size(); i++)
			printf("%s%.3f", i ? ", " : "", c.error_secs[i]);
		printf("],\n");

		printf("  \"damage_map\": %s,\n",
		       mapa_ilegible  ? "\"unreadable\"" :
		       mapa_no_aplica ? "\"does_not_cover_this_file\"" :
		       hubo_mapa      ? "true" : "false");
		printf("  \"unreadable_bytes\": %lld,\n", (long long)bytes_ilegibles);
		printf("  \"located_in_time\": %s,\n", sin_posiciones ? "false" : "true");
		// Aparte, porque NO es una renuncia sino un hecho: el daño existe, está medido, y lo
		// que se sabe de él es que no toca las pistas. Meterlo en 'located_in_time' lo hacía
		// pasar por "no pude fecharlo".
		printf("  \"damage_misses_tracks\": %s,\n", dano_fuera_de_pistas ? "true" : "false");
		printf("  \"lost\": [\n");
		for (size_t i = 0; i < perdidos.size(); i++) {
			const TramoPerdido& p = perdidos[i];
			printf("    {\"offset\": %lld, \"bytes\": %lld, \"start\": %.3f, \"end\": %.3f, "
			       "\"start_tc\": \"%s\", \"packets\": %d, \"stream\": \"%s\"}%s\n",
			       (long long)p.beg, (long long)(p.end - p.beg), p.t_ini, p.t_fin,
			       comoTiempo(p.t_ini).c_str(), p.paquetes, p.es_video ? "video" : "audio",
			       i + 1 < perdidos.size() ? "," : "");
		}
		printf("  ]\n}\n");
	} else {
		if (!quiet) {
			printf("%s\n", video.c_str());
			if (!c.opened) {
				printf("%s", tr("  COULD NOT OPEN. That is a read failure, not a finding about the video.\n",
				                "  NO SE PUDO ABRIR. Eso es un fallo de lectura, no un dato sobre el video.\n"));
			} else {
				printf(tr("  frames  : %d declared · %d decoded · %d with errors\n",
				          "  fotogramas : %d declarados · %d decodificados · %d con error\n"),
				       c.frames_declared, c.frames_decoded, c.decode_errors);
				printf(tr("  scope   : %s\n", "  alcance    : %s\n"), c.decoded_all
				    ? tr("the WHOLE file", "el fichero ENTERO")
				    : tr("a SAMPLE of the opening — damage in the middle is NOT seen (use --full)",
				         "una MUESTRA del principio — el dano que este en medio NO se ve (usa --full)"));
			}
			if (mapa_ilegible)
				printf("%s", tr("  map     : the map file could not be understood\n",
				                "  mapa       : no se pudo entender el fichero de mapa\n"));
			else if (mapa_no_aplica)
				printf("%s", tr("  map     : DOES NOT COVER this file — it describes another part of the disk\n",
				                "  mapa       : NO CUBRE este fichero — describe otra parte del disco\n"));
			else if (hubo_mapa)
				printf(tr("  bad     : %lld bytes the drive could not return\n",
				          "  ilegible   : %lld bytes que el disco no pudo dar\n"),
				       (long long)bytes_ilegibles);

			if (mapa_no_aplica)
				printf("%s", tr(
				    "  WARNING: the map was read fine, but what it describes does not include\n"
				    "           this file. Check '--at' and '--map-origin'. No damage showing\n"
				    "           here does NOT mean there is none: it means nobody looked.\n",
				    "  AVISO: el mapa se leyo bien, pero lo que describe no incluye este\n"
				    "         fichero. Revisa '--at' y '--map-origin'. Que no aparezca daño\n"
				    "         aqui NO significa que no lo haya: significa que nadie miro.\n"));

			if (sin_posiciones)
				printf("%s", tr(
				    "  WARNING: there are unreadable areas inside this video, but the file gives\n"
				    "           no byte positions, so they cannot be placed in time.\n"
				    "           It is not that there is no loss: it is that it cannot be dated.\n",
				    "  AVISO: hay zonas ilegibles dentro de este video pero el fichero no da\n"
				    "         posiciones de byte, asi que no se pueden situar en el tiempo.\n"
				    "         No es que no haya perdida: es que no se puede fechar.\n"));

			if (dano_fuera_de_pistas)
				printf(tr(
				    "  NOTE: there are %lld unreadable bytes inside this file, but none of them\n"
				    "        fall on track data. Playback should not notice.\n",
				    "  NOTA: hay %lld bytes ilegibles dentro de este fichero, pero ninguno cae\n"
				    "        sobre datos de las pistas. La reproduccion no deberia notarlo.\n"),
				       (long long)bytes_ilegibles);

			if (!perdidos.empty()) {
				printf("%s", tr("\n  LOST HERE:\n", "\n  SE PIERDE AQUI:\n"));
				for (const TramoPerdido& p : perdidos)
					printf("    %-11s .. %-11s  %8lld B  %s\n",
					       comoTiempo(p.t_ini).c_str(), comoTiempo(p.t_fin).c_str(),
					       (long long)(p.end - p.beg), p.es_video ? "video" : "audio");
			}
			printf("\n");
		}
		// TRES ESTADOS, NO DOS. "SE VE CON DAÑOS" es una AFIRMACION, y no se puede hacer
		// cuando lo que pasa es que no se sabe: un mapa ilegible, un mapa que no cubre este
		// fichero, o bytes rotos que no se pueden fechar dejan el veredicto en el aire. Con
		// dos estados, la ignorancia se reportaba como daño confirmado — que suena prudente
		// y es igual de falso que reportarla como "limpio". Lo honesto es decir que no se
		// puede afirmar, y por que.
		const bool no_se_sabe = c.opened && c.decode_errors == 0 && perdidos.empty() &&
		                        (mapa_ilegible || mapa_no_aplica || sin_posiciones);
		printf("%s\n", !c.opened  ? tr("COULD NOT OPEN",   "NO SE PUDO ABRIR")
		             : limpio     ? tr("PLAYS CLEAN",      "SE VE LIMPIO")
		             : no_se_sabe ? tr("CANNOT SAY",       "NO SE PUEDE AFIRMAR")
		                          : tr("PLAYS WITH DAMAGE", "SE VE CON DAÑOS"));
	}

	if (!c.opened) return 2;
	return limpio ? 0 : 1;
}
