// v0.4 paso 10 — RECONSTRUIR UN .MOV/.MP4 H.264 A PARTIR DEL RECORRIDO DE NALS.
//
// El camino clasico repara preguntandole al codec "¿empieza aqui una muestra, y cuanto
// mide?", muestra a muestra, con estadisticas aprendidas de la REFERENCIA. Eso funciona
// mientras el fichero roto se parezca a la referencia, y se rompe de dos maneras medidas
// sobre los .MOV de Canon que quedaron sin recuperar:
//
//  1. El chunk de audio se coloca copiando la geometria de la referencia SIN LEER UN BYTE
//     del paciente, y se traga 192.312 bytes que estan DENTRO del primer fotograma.
//  2. El segundo fotograma se rechaza por superar un limite estadistico aprendido de otro
//     fichero (745.848 B contra 559.700), y la reparacion muere en el 0,1271 %.
//
// Aqui se le da la vuelta: el indice NO se adivina, se LEE del propio fichero recorriendo
// sus NALs por longitud (src/nalfind.cpp). La referencia solo aporta lo que el fichero roto
// perdio de verdad, y todo ello vive en el moov: la configuracion del codec, la escala de
// tiempo y —desde el barrido de la biblioteca entera— el SPS.
//
// EL SPS ES MAS IMPORTANTE DE LO QUE PARECE. Es lo unico que permite leer la cabecera de un
// slice, y sin eso no hay forma de saber si dos NALs de imagen seguidos son dos fotogramas
// o dos trozos del mismo. Sin SPS el recorrido cae en "1 NAL de imagen = 1 fotograma":
// exacto en una camara de un slice por imagen, y equivocado por CUATRO en una que use
// varios. Un fichero roto sin moov no puede decirlo de si mismo — o sea que justo el que
// hay que rescatar es el que no lo sabe. Por eso se le pide a la referencia, y por eso la
// referencia tiene que ser de la MISMA camara, no solo del mismo formato.
//
// POR QUE ES UN COMANDO APARTE Y NO EL CAMINO POR DEFECTO. Porque el recorrido NO acierta
// siempre: medido sobre la biblioteca entera, cuadra muestra a muestra en 374 de 434
// ficheros sanos (392 si se admite un margen de dos muestras sobre miles). Es mucho, y no es
// todo. Lo que falla es conocido y no se ha cerrado: cada reenganche sobre otra pista
// entrelazada es una oportunidad de caer en un comienzo falso, y desde ahi el recorrido
// sigue produciendo unidades de tamano creible que ya no cuadran — el error que no se ve.
//
// Asi que quien use esto lo pide a proposito y compara. Meterlo en el despacho automatico
// convertiria en comportamiento normal algo que acierta el 86 % de las veces, y este
// proyecto ya ha pagado una vez por eso.

#include <memory>
#include <string>
#include <vector>

#include "atom.h"
#include "common.h"
#include "file.h"
#include "mp4.h"
#include "nalfind.h"
#include "profile.h"
#include "track.h"

using namespace std;

void Mp4::repairAvcWalk(const string& filename, int chain) {
	logg(I, "reconstruccion por recorrido de NALs (H.264, sin necesitar marcadores AUD)\n");

	// La pista de video de la REFERENCIA tiene que ser H.264: de ella salen el 'avcC', la
	// escala de tiempo y la duracion por muestra. Con una referencia HEVC no hay nada que
	// aprovechar y el resultado seria un fichero que declara un codec que no es el suyo.
	const int vidx = getTrackIdx2("avc1");
	if (vidx < 0) {
		logg(E, "la referencia no tiene pista 'avc1' (H.264).\n");
		logg(I, "este camino es para H.264; para Sony XAVC/HEVC usa '-rsv-ben'\n");
		return;
	}

	// Lo que se le pide prestado a la referencia, y nada mas. Se captura ANTES de vaciar
	// las pistas, porque clear() se lleva por delante justo esto.
	Track& vt = tracks_[vidx];
	const int ref_timescale = vt.timescale_;
	int per_sample = vt.constant_duration_ > 0
	                 ? vt.constant_duration_
	                 : (!vt.times_.empty() ? vt.times_[0] : 0);
	if (per_sample <= 0) {
		// Sin duracion por muestra no se puede montar una linea de tiempo. 1/25 s es un
		// respaldo declarado, no un dato: se dice en voz alta para que nadie lo confunda
		// con algo medido.
		per_sample = ref_timescale > 0 ? ref_timescale / 25 : 1;
		logg(W, "la referencia no declara duracion por muestra; se asume ", per_sample,
		     " (", ref_timescale, " de escala). La duracion del resultado sera aproximada\n");
	}

	// El recorrido. Se hace con el MISMO codigo que '-avc-walk', y de hecho imprime lo
	// mismo: quien repara ve exactamente el diagnostico sobre el que se va a construir.
	// Se le pasa la referencia para que, si el roto no tiene 'moov' —que es lo normal aqui—,
	// pueda sacar de ella el SPS y leer las cabeceras de slice. Sin eso el recorrido no
	// distingue los trozos de una misma imagen, y una camara de varios slices por imagen
	// sale partida en cuatro sin que nada avise.
	AvcFileWalk walk;
	avcWalkReport(filename, -1, chain, &walk, filename_ok_);
	if (walk.units.empty()) {
		logg(E, "no se encontro ni una unidad de acceso: no hay nada que reconstruir\n");
		return;
	}

	// El paciente entero pasa a ser el 'mdat'. El -8 es el mismo truco del camino Sony:
	// finge que la cabecera del mdat esta en -8 para que el contenido empiece en 0, que es
	// donde estan los offsets que devuelve el recorrido.
	auto& file_read = openFile(filename);
	delete current_mdat_;
	current_mdat_ = new BufferedAtom(file_read);
	current_mdat_->name_ = "mdat";
	current_mdat_->start_ = -8;
	current_mdat_->file_end_ = file_read.length();

	// El 'duration_' de la pelicula se recalcula desde cero. Sin esto se queda el de la
	// REFERENCIA, y el resultado declara la duracion del fichero equivocado: medido, 4447
	// fotogramas anunciados como 19,953 s —los 598 de la referencia— o sea 223 fps. El
	// fichero abre, decodifica limpio y va siete veces mas rapido de lo que debe.
	duration_ = 0;
	for (uint i = 0; i < tracks_.size(); i++) tracks_[i].clear();

	Track& out = tracks_[vidx];
	out.timescale_ = ref_timescale;
	// La linea de tiempo se declara por muestra y no con 'constant_duration_' porque asi
	// queda abierta la puerta a congelar huecos mas adelante sin rehacer nada.
	out.constant_duration_ = -1;

	off_t bytes = 0;
	int keys = 0;
	for (const AvcUnit& u : walk.units) {
		out.num_samples_++;
		out.times_.push_back(per_sample);
		if (u.keyframe) {
			out.keyframes_.push_back((int)out.sizes_.size());
			keys++;
		}
		out.sizes_.push_back(u.size);

		Track::Chunk ch;
		ch.off_ = u.off;
		ch.size_ = u.size;
		ch.n_samples_ = 1;
		out.chunks_.push_back(ch);
		bytes += u.size;
	}

	// SUELO DEL 'stss', la trampa 76 otra vez: si 'keyframes_' queda vacio, track.cpp poda
	// la tabla entera y un MP4 sin 'stss' declara TODAS las muestras como punto de
	// sincronismo. Declarar uno dudoso esta acotado; declararlos todos, no.
	if (out.keyframes_.empty() && !out.sizes_.empty()) {
		out.keyframes_.push_back(0);
		logg(W, "ninguna unidad se reconocio como keyframe; se declara la primera para que "
		        "el 'stss' no se pode y el fichero no diga que TODAS lo son\n");
	}

	logg(I, "reconstruido: ", (int)out.sizes_.size(), " muestras, ", keys, " keyframes, ",
	     bytes / (1024.0 * 1024), " MB de video\n");
	if (walk.reengages)
		logg(I, "  ", walk.reengages, " reenganche(s), ", walk.skipped / (1024.0 * 1024),
		     " MB saltados (otras pistas entrelazadas o relleno)\n");
	logg(W, "el AUDIO no se reconstruye por este camino: solo se recupera la pista de video\n");

	// fixTimes() es quien convierte 'times_' en la tabla 'stts' y quien pone al dia la
	// duracion de la pista y de la pelicula. Sin llamarlo, las cabeceras siguen anunciando
	// lo que traia la referencia.
	for (auto& track : tracks_) track.fixTimes();

	const string fixed = getPathRepaired(filename_ok_, filename);
	saveVideo(fixed);
	if (g_check_result && !g_dont_write)
		printRepairCheck(verifyRepairOutput(fixed, filename));
}
