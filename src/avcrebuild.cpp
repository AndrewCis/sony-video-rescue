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
// siempre: medido sobre la biblioteca entera, cuadra muestra a muestra en 381 de 435
// ficheros sanos (398 si se admite un margen de dos muestras sobre miles). Es mucho, y no es
// todo. Lo que falla es conocido y no se ha cerrado: cada reenganche sobre otra pista
// entrelazada es una oportunidad de caer en un comienzo falso, y desde ahi el recorrido
// sigue produciendo unidades de tamano creible que ya no cuadran — el error que no se ve.
//
// Asi que quien use esto lo pide a proposito y compara. Meterlo en el despacho automatico
// convertiria en comportamiento normal algo que acierta el 88 % de las veces, y este
// proyecto ya ha pagado una vez por eso.

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "atom.h"
#include "common.h"
#include "file.h"
#include "mp4.h"
#include "nalfind.h"
#include "profile.h"
#include "verify.h"
#include "track.h"

using namespace std;

namespace {

// ¿Estos bytes son PCM de verdad, o es la cola del video comprimido?
//
// Es la misma prueba que se gano a pulso en el camino Sony (BITACORA §6) y por la misma
// razon: el discriminador NO es la amplitud sino el RATIO |delta|/|amplitud|. El PCM de
// 48 kHz esta fuertemente correlacionado muestra a muestra, asi que su ratio se queda muy
// por debajo de 1 (medido en un .MOV real de Canon: 0,14); los bytes de video comprimido o
// una frontera video/audio dan ~1,3-1,7. El umbral por amplitud que se probo primero
// dejaba pasar ruido de |s|~2794 haciendolo pasar por "audio bajito".
//
// 'big_endian' importa: 'twos' es s16be y 'sowt' es s16le. Leer uno como el otro convierte
// audio perfectamente valido en algo que no correlaciona, asi que se lee como diga el codec
// de la referencia, no como nos parezca.
bool looksLikePcm16(const uchar* data, size_t len, bool big_endian, double* amp_out = nullptr) {
	if (!data || len < 4096) return true;          // muy poco para juzgar: no se condena
	const size_t n = min(len, (size_t)262144);
	int64_t sum_abs = 0, sum_delta = 0;
	size_t count = 0;
	int prev = 0;
	bool first = true;
	for (size_t i = 0; i + 1 < n; i += 2) {
		const int s = big_endian ? (short)((data[i] << 8) | data[i + 1])
		                         : (short)((data[i + 1] << 8) | data[i]);
		sum_abs += s < 0 ? -s : s;
		if (!first) { const int d = s - prev; sum_delta += d < 0 ? -d : d; }
		prev = s;
		first = false;
		count++;
	}
	if (count < 128) return true;
	const double mean_abs = (double)sum_abs / count;
	if (amp_out) *amp_out = mean_abs;
	// El silencio (o casi) es legitimo y no correlaciona de forma medible: no se descarta.
	if (mean_abs < 300.0) return true;
	const double mean_delta = (double)sum_delta / (double)(count - 1);
	return mean_delta < 1.15 * mean_abs;
}

}  // namespace

// EL AUDIO. Va aparte de la reconstruccion del video porque la idea es distinta:
//
// El video se puede RECORRER — cada NAL dice cuanto mide, asi que el fichero se cuenta a si
// mismo. El PCM no. No tiene cabeceras, no tiene marcadores, y cualquier secuencia de bytes
// es PCM sintacticamente valido: no hay absolutamente nada que reconocer. Buscarlo es
// imposible por construccion.
//
// Lo que si se puede es saber donde NO esta el video. Y eso el recorrido acaba de medirlo
// byte a byte: cada reenganche es un trozo que el video no reclama. Medido en un .MOV real,
// los huecos salen de 96.096 bytes CLAVADOS, uno cada 30 fotogramas — y 96.096 bytes son
// 24.024 muestras de 48 kHz estereo de 16 bits, o sea 0,50050 s, que es exactamente lo que
// duran 30 fotogramas a 59,94 fps. El hueco no se parece al audio: ES el audio.
void Mp4::rebuildAvcAudio(FileRead& file_read, const AvcFileWalk& walk, int aidx,
                          int sample_size, int rate, const string& codec,
                          int per_sample, int video_timescale) {
	if (aidx < 0) {
		logg(W, "la referencia no tiene pista de audio: el resultado sale mudo\n");
		return;
	}
	if (sample_size <= 0 || rate <= 0 || per_sample <= 0 || video_timescale <= 0) {
		logg(W, "la referencia no declara la geometria del audio (tamano de muestra ",
		     sample_size, ", frecuencia ", rate, "): el resultado sale mudo\n");
		return;
	}
	if (walk.gaps.empty()) {
		logg(W, "el fichero no tiene ni un hueco entre bloques de video: no hay audio "
		        "entrelazado que recuperar y el resultado sale mudo\n");
		return;
	}

	// s16be ('twos') o s16le ('sowt'). Cualquier otra cosa —AAC, por ejemplo— NO se toca:
	// un flujo comprimido no se puede cortar por un offset cualquiera y esperar que suene,
	// y entregar ruido es peor que entregar silencio.
	const bool is_be = (codec == "twos");
	const bool is_le = (codec == "sowt");
	if (!is_be && !is_le) {
		logg(W, "el audio de la referencia es '", codec, "', que no es PCM de 16 bits: por "
		        "este camino solo se reconstruye 'sowt'/'twos'. El resultado sale mudo\n");
		return;
	}

	Track& at = tracks_[aidx];
	at.timescale_ = rate;
	at.constant_duration_ = 1;      // en PCM, una muestra = un tic de la escala
	at.constant_size_ = sample_size;

	const double secs_per_frame = (double)per_sample / (double)video_timescale;

	// CUANTO AUDIO LE TOCA A CADA HUECO. La primera version lo deducia de los fotogramas que
	// habia antes del hueco, y era peor que medirlo: la camara escribe bloques de audio de
	// TAMANO FIJO, asi que cuando el fichero empieza a mitad de bloque —29 fotogramas en vez
	// de 30— el calculo recortaba 3.200 bytes de audio que SI estaban ahi.
	//
	// Asi que se mide: la moda de los tamanos de hueco ES el bloque de audio de esta camara.
	// Medido en un .MOV real, 94 huecos y 92 de ellos de 96.096 bytes clavados.
	off_t modal = 0;
	{
		vector<off_t> sizes;
		sizes.reserve(walk.gaps.size());
		for (const AvcGap& g : walk.gaps) sizes.push_back(g.size);
		sort(sizes.begin(), sizes.end());
		size_t best = 0, i = 0;
		while (i < sizes.size()) {
			size_t j = i;
			while (j < sizes.size() && sizes[j] == sizes[i]) j++;
			if (j - i > best) { best = j - i; modal = sizes[i]; }
			i = j;
		}
	}

	// Y la moda se CONTRASTA contra la geometria antes de fiarse de ella. Si los huecos de
	// este fichero no miden lo que mide medio segundo de audio, es que no son audio — seran
	// timecode, relleno o una region destruida — y entonces no hay moda que valga.
	int frames_modal = 0;
	{
		vector<int> deltas;
		int prev = 0;
		for (const AvcGap& g : walk.gaps) {
			const int d = g.after_units - prev;
			prev = g.after_units;
			if (d > 0) deltas.push_back(d);
		}
		if (!deltas.empty()) {
			sort(deltas.begin(), deltas.end());
			frames_modal = deltas[deltas.size() / 2];      // mediana, robusta a la cola rota
		}
	}
	const off_t geom = frames_modal > 0
	    ? (off_t)(frames_modal * secs_per_frame * rate + 0.5) * sample_size : 0;
	if (modal <= 0 || geom <= 0 || modal < (off_t)(0.9 * (double)geom)) {
		logg(W, "los huecos de este fichero miden ", (double)modal, " B, y a ", frames_modal,
		     " fotogramas le tocan ", (double)geom, " B de audio. No caben, asi que esos "
		     "huecos no son la pista de audio: el resultado sale mudo\n");
		return;
	}

	// Cuando el hueco es MAS GRANDE que el audio que le toca, dentro hay otra cosa ademas
	// del sonido, y solo se coge la parte que es audio. En un Sony los huecos salen de
	// 126.816 B para 96.096 B de audio: los 30.720 de sobra son la pista de metadatos
	// 'rtmd' de la camara.
	//
	// Que el audio va DELANTE no es una suposicion, esta medido. Recorriendo el hueco en
	// ventanas de 8 KB y mirando la correlacion, los primeros 96 KB dan 0,35-0,74 (PCM) y a
	// partir de ahi salta a 1,5-1,8 (no es PCM). El escalon cae exactamente en 96.096.
	const off_t block = min(modal, geom);
	if (modal > geom) {
		logg(I, "  los huecos traen ", (double)modal, " B pero al audio le tocan ",
		     (double)geom, " B: los otros ", (double)(modal - geom),
		     " B son de otra pista (metadatos de la camara) y se dejan fuera\n");
	}
	logg(V, "  bloque de audio: ", (double)block, " B (huecos de ", (double)modal,
	     " B, geometria ", (double)geom, " B para ", frames_modal, " fotogramas)\n");

	vector<uchar> buf;
	off_t total = 0;
	int used = 0, rejected = 0, clipped = 0, filled = 0;
	int prev_units = 0;
	// Huecos saltados que tienen audio bueno DETRAS: esos son los que descolocan. Los que se
	// saltan al final no, porque detras no queda nada que descolocar.
	int holes_inside = 0;

	// PASADA 1 — decidir cual de los huecos es audio, sin construir nada todavia. Hacen falta
	// dos pasadas porque al llegar a un hueco malo aun no se sabe lo unico que importa de el:
	// si detras queda audio bueno. Un hueco malo AL FINAL no hace dano —el sonido acaba antes
	// y ya— pero uno EN MEDIO adelanta medio segundo todo lo que viene detras, y eso ya no se
	// recupera escuchando.
	struct Slot { off_t off; off_t take; bool ok; double amp; int frames; };
	vector<Slot> slots;
	slots.reserve(walk.gaps.size());

	for (const AvcGap& g : walk.gaps) {
		const int frames = max(0, g.after_units - prev_units);
		prev_units = g.after_units;
		if (frames <= 0) {
			logg(V, "  hueco en ", g.off, " de ", (int)g.size,
			     " B: no hay fotogramas nuevos desde el anterior, se ignora\n");
			continue;
		}

		// Se coge el hueco ENTERO mientras no pase del bloque medido. El tope es lo que
		// impide que una region destruida —medido: 68 MB de una tacada en un clip roto— se
		// cuele entera haciendose pasar por sonido.
		off_t take = min<off_t>(g.size, block);
		take -= take % sample_size;                 // nunca media muestra
		if (take <= 0) continue;
		if (g.size > block) clipped++;

		// Y aqui se mira de verdad. Un hueco puede ser audio, pero tambien puede ser una
		// region ilegible o la cola de otra cosa; declararlo audio sin abrirlo seria
		// exactamente el error que este proyecto lleva toda la vida persiguiendo.
		bool ok = true;
		double amp = 1e9;
		try {
			const size_t look = (size_t)min<off_t>(take, 65536);
			buf.resize(look);
			file_read.seek(g.off);
			file_read.readChar((char*)buf.data(), look);
			ok = looksLikePcm16(buf.data(), look, is_be, &amp);
			if (!ok)
				logg(V, "  hueco en ", g.off, " de ", (int)g.size, " B (tocaban ", (int)take,
				     " para ", frames, " fotogramas): NO parece PCM, descartado\n");
		} catch (...) { ok = false; }

		Slot s;
		s.off = g.off;
		s.take = take;
		s.ok = ok;
		s.amp = amp;
		s.frames = frames;
		slots.push_back(s);
	}

	int last_ok = -1;
	for (size_t i = 0; i < slots.size(); i++) if (slots[i].ok) last_ok = (int)i;
	for (int i = 0; i < last_ok; i++) if (!slots[i].ok) holes_inside++;
	for (size_t i = 0; i < slots.size(); i++) if (!slots[i].ok) rejected++;

	// UN DONANTE DE SILENCIO, y solo si hace falta taparle un agujero al medio. La pista de
	// audio se compone de trozos del propio fichero: no se pueden inventar bytes, asi que
	// para meter silencio hay que APUNTAR a bytes que ya sean silencio. Un fichero roto casi
	// siempre tiene ceros de sobra (relleno del mdat, regiones perdidas), y ahi estan.
	//
	// Sin esto la unica alternativa era dejar el agujero, y dejarlo significa que todo el
	// audio posterior se adelanta y no vuelve a cuadrar. Medio segundo de silencio en su
	// sitio es infinitamente mejor que una pelicula entera desincronizada.
	off_t sil_off = -1, sil_len = 0;
	if (holes_inside > 0) {
		const size_t MIN_SIL = 4096;
		vector<uchar> blk(1u << 20);
		off_t pos = 0, run_start = -1, run_len = 0;
		const off_t flen = file_read.length();
		try {
			while (pos < flen && sil_len < min<off_t>(modal, 65536)) {
				const size_t want = (size_t)min<off_t>((off_t)blk.size(), flen - pos);
				file_read.seek(pos);
				file_read.readChar((char*)blk.data(), want);
				for (size_t k = 0; k < want; k++) {
					if (blk[k] == 0) {
						if (run_start < 0) { run_start = pos + (off_t)k; run_len = 0; }
						run_len++;
						if (run_len >= (off_t)MIN_SIL && run_len > sil_len) {
							sil_off = run_start;
							sil_len = run_len - (run_len % sample_size);
						}
					} else {
						run_start = -1;
						run_len = 0;
					}
				}
				pos += (off_t)want;
			}
		} catch (...) {}
		if (sil_off >= 0) {
			logg(V, "  donante de silencio: ", sil_len, " B de ceros en ", sil_off, "\n");
		} else {
			// No hay ceros: se usa el bloque de audio MAS SILENCIOSO que se haya encontrado.
			// No es silencio y hay que decirlo — es medio segundo de ambiente repetido — pero
			// la alternativa es dejar el agujero, y dejarlo desincroniza TODO lo que viene
			// detras. Entre repetir medio segundo de sala y que la voz no cuadre con los
			// labios durante el resto del clip, no hay duda.
			double best_amp = 1e18;
			for (const Slot& s : slots) {
				if (s.ok && s.amp < best_amp) { best_amp = s.amp; sil_off = s.off; sil_len = s.take; }
			}
			if (sil_off >= 0)
				logg(W, "  no hay ninguna region de ceros para el silencio, asi que los "
				        "agujeros se tapan con el bloque de audio MAS FLOJO del propio clip "
				        "(amplitud media ", best_amp, "). No es silencio: es ambiente "
				        "repetido, y se hace para no perder el sincronismo\n");
		}
	}

	// PASADA 2 — construir la pista.
	for (size_t i = 0; i < slots.size(); i++) {
		const Slot& s = slots[i];
		if (s.ok) {
			Track::Chunk ch;
			ch.off_ = s.off;
			ch.size_ = (int)s.take;
			ch.n_samples_ = (int)(s.take / sample_size);
			at.chunks_.push_back(ch);
			at.num_samples_ += ch.n_samples_;
			total += s.take;
			used++;
			continue;
		}
		// Un hueco malo POR DETRAS del ultimo bueno no se tapa: ahi no queda nada que
		// descolocar, y anadir silencio solo alargaria el fichero con nada.
		if ((int)i >= last_ok || sil_off < 0 || sil_len <= 0) continue;

		// El relleno se dimensiona por FOTOGRAMAS, no por lo que midiera el hueco. Es la
		// diferencia entre tapar el agujero y tapar la mitad: un hueco sale pequeno
		// justamente cuando la region esta destruida, y ahi es donde MAS audio falta. Medido:
		// un hueco de 14.790 B que cubria 19 fotogramas necesitaba 60.876 B de relleno.
		off_t left = (off_t)(s.frames * secs_per_frame * rate + 0.5) * sample_size;
		while (left > 0) {
			const off_t piece = min(left, sil_len);
			Track::Chunk ch;
			ch.off_ = sil_off;
			ch.size_ = (int)piece;
			ch.n_samples_ = (int)(piece / sample_size);
			if (ch.n_samples_ <= 0) break;
			at.chunks_.push_back(ch);
			at.num_samples_ += ch.n_samples_;
			left -= piece;
		}
		filled++;
	}

	if (!used) {
		logg(W, "ningun hueco parecia audio PCM (", rejected, " descartados): sale mudo\n");
		return;
	}

	logg(I, "audio: ", used, " de ", (int)walk.gaps.size(), " huecos reconstruidos, ",
	     total / (1024.0 * 1024), " MB (", codec, " ", rate, " Hz, ", sample_size,
	     " B por muestra)\n");
	if (rejected)
		logg(W, "  ", rejected, " hueco(s) NO parecian PCM y se dejaron fuera: ahi habra "
		        "silencio, que es preferible a ruido\n");
	if (clipped)
		logg(V, "  ", clipped, " hueco(s) traian mas bytes de los que le tocan al audio "
		        "(timecode o relleno); se recorto por la geometria\n");

	// LA COMPROBACION QUE IMPORTA, y no es "¿suena?" sino "¿va sincronizado?". Un audio que
	// empieza bien y se va desplazando es peor que no tener audio, porque no se nota hasta el
	// minuto tres y para entonces ya te has creido el fichero.
	//
	// Y hay que distinguir DOS cosas que la duracion total confunde:
	//
	//   - Si lo que falta esta al FINAL, el sonido acaba antes y ya esta. No se descoloca
	//     nada. Es lo normal en un fichero truncado: la cola es justo lo que se perdio.
	//   - Si falta un bloque EN MEDIO, todo lo que viene detras se adelanta ese medio segundo
	//     y ya no vuelve a cuadrar. Eso si hay que decirlo en voz alta.
	//
	// La duracion total sale igual en los dos casos, asi que mirar solo la duracion diria lo
	// mismo de un fichero bueno y de uno inservible.
	const double audio_secs = (double)at.num_samples_ / rate;
	const double video_secs = (double)tracks_[getTrackIdx2("avc1")].num_samples_ * secs_per_frame;
	logg(I, "  audio ", audio_secs, " s frente a video ", video_secs, " s\n");

	if (holes_inside && filled >= holes_inside) {
		logg(I, "  ", filled, " agujero(s) del medio se taparon para no perder el "
		        "sincronismo: ahi habra un momento de ambiente en vez del sonido original, "
		        "pero lo que viene detras sigue cuadrando con la imagen\n");
	} else if (holes_inside) {
		logg(W, "  OJO, EL SONIDO IRA CORRIDO: faltan ", holes_inside - filled, " bloque(s) de "
		        "audio EN MEDIO del fichero y no se pudieron tapar. Todo lo que viene detras "
		        "de cada uno se adelanta y ya no vuelve a cuadrar con la imagen. No es un "
		        "trozo mudo: es un desfase que se acumula\n");
	} else if (video_secs - audio_secs > 0.25) {
		logg(I, "  al audio le faltan los ", video_secs - audio_secs, " s del FINAL (la cola "
		        "del fichero, que es justo lo que se perdio). El resto va en su sitio: no "
		        "hay desfase acumulado\n");
	}
	logg(I, "  el sincronismo fino (si la voz cuadra con los labios) hay que ESCUCHARLO: "
	        "esto mide que las duraciones cuadren, no que suene bien\n");
}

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

	// La pista de AUDIO de la referencia, si la hay. De ella salen tres numeros y ninguno
	// mas: cuantos bytes ocupa una muestra de audio, a que frecuencia va, y si es
	// little-endian o big-endian. NO se le copia contenido — eso ya se aprendio por las
	// malas en el camino Sony (BITACORA §6): una referencia MUDA sirve igual de bien,
	// porque lo que aporta es la GEOMETRIA, no el sonido.
	int aidx = -1;
	for (uint i = 0; i < tracks_.size(); i++) {
		if (tracks_[i].handler_type_ == "soun") { aidx = (int)i; break; }
	}
	int audio_sample_size = 0, audio_rate = 0;
	string audio_codec;
	if (aidx >= 0) {
		audio_sample_size = tracks_[aidx].constant_size_;
		audio_rate = tracks_[aidx].timescale_;   // en una pista de audio, la escala ES la frecuencia
		audio_codec = tracks_[aidx].codec_.name_;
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

	rebuildAvcAudio(file_read, walk, aidx, audio_sample_size, audio_rate, audio_codec,
	                per_sample, ref_timescale);

	// fixTimes() es quien convierte 'times_' en la tabla 'stts' y quien pone al dia la
	// duracion de la pista y de la pelicula. Sin llamarlo, las cabeceras siguen anunciando
	// lo que traia la referencia.
	for (auto& track : tracks_) track.fixTimes();

	const string fixed = getPathRepaired(filename_ok_, filename);
	saveVideo(fixed);
	if (g_check_result && !g_dont_write)
		printRepairCheck(verifyRepairOutput(fixed, filename));
}
