// verify.cpp — EL JUEZ: la verificacion por decodificacion, separada del resto.
//
// POR QUE VIVE APARTE (2026-08-27). Todo esto estaba dentro de 'profile.cpp', junto a los
// perfiles de camara y a la eleccion automatica de referencia. Funcionaba, pero ataba el
// juez al reparador: para preguntarle a un fichero "¿esto se ve de verdad?" habia que
// enlazar Mp4, Atom, Track, rsv y rsv_ts, o sea el motor entero.
//
// Y resulta que el juez es la pieza que mas falta FUERA. En todo el sector —comercial y
// libre— casi nadie decodifica el resultado para responder esa pregunta: los reparadores
// entregan una vista previa y que juzgue el ojo humano. El unico proyecto libre que hace
// este mismo recorrido renuncio a ffmpeg por licencia y declara por escrito, en su propio
// codigo, que no puede decodificar.
//
// Separarlo no cambia una linea de lo que hace. Cambia CON QUE se puede enlazar: este
// fichero depende solo de ffmpeg, 'common.h', 'file.h' y 'mp4meta.h'. Ni una caja del
// reparador. Por eso puede vivir en un binario propio.
//
//   "Freeze beats glitch, and honesty beats both."
//
// El tercero de esos tres es este fichero.

#include "verify.h"

#include "idioma.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "common.h"
#include "file.h"
#include "mp4meta.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

using namespace std;

bool isAudioCodec(const string& n) {
	return n == "mp4a" || n == "twos" || n == "sowt" || n == "lpcm" || n == "in24" ||
	       n == "in32" || n == "raw " || n == "ac-3" || n == "ec-3" || n == "alac" ||
	       n == "samr" || n == "aac";
}
namespace {

// Cuenta marcadores de unidad de acceso (AUD) en un bloque. Se aceptan los cuatro
// sabores vistos de verdad: AVCC (longitud delante) y Annex-B (start code), para H.264 y
// para HEVC. Un AUD marca el principio de un fotograma, asi que contarlos da fotogramas
// sin necesidad de entender el flujo ni de tener indice.
// La CARGA del AUD tiene forma obligatoria y es lo que separa un marcador de verdad de
// una coincidencia: son 3 bits de primary_pic_type, luego el bit de parada a 1 y ceros.
// O sea (tipo << 5) | 0x10, y por tanto los cinco bits bajos valen SIEMPRE 0x10.
inline bool audPayloadOk(uchar b) { return (b & 0x1F) == 0x10; }

size_t countAudMarkers(const uchar* p, size_t len) {
	size_t n = 0;
	for (size_t i = 0; i + 7 <= len; i++) {
		if (p[i] || p[i + 1] || p[i + 2]) continue;      // los tres primeros son cero
		const uchar a = p[i + 3], b = p[i + 4];
		// Sin validar la carga esto contaba basura como fotogramas, y no poco: medido
		// sobre C2490 (Sony HEVC), en una ventana de 4 MB salian 48 supuestos AUD de
		// H.264 Annex-B —CERO de ellos con carga valida— frente a los 14 HEVC reales.
		// Resultado: 66 KB por fotograma declarados contra 305 KB reales, y con eso la
		// autocomprobacion gritaba "solo se recuperaron 432 de ~1994" sobre una
		// reparacion PERFECTA. Un aviso que salta siempre se aprende a ignorar, y
		// entonces ya no avisa del caso de verdad.
		if (a == 0x02 && b == 0x09) { if (audPayloadOk(p[i + 5])) n++; }        // H.264 AVCC
		else if (a == 0x01 && b == 0x09) { if (audPayloadOk(p[i + 5])) n++; }   // H.264 Annex-B
		// En HEVC la cabecera de NAL son DOS bytes (0x46 0x01), asi que la carga va en +6
		else if (a == 0x03 && b == 0x46) { if (audPayloadOk(p[i + 6])) n++; }   // HEVC AVCC
		else if (a == 0x01 && b == 0x46) { if (audPayloadOk(p[i + 6])) n++; }   // HEVC Annex-B
	}
	return n;
}

}  // namespace

off_t measureBytesPerFrameRange(const string& filename, off_t beg, off_t end) {
	const size_t WINDOW = 4 * 1024 * 1024;
	const size_t MIN_MARKERS = 12;
	if (end - beg < 1024 * 1024) return 0;
	FILE* f = my_open(filename.c_str(), "rb");
	if (!f) return 0;
	vector<uchar> buf(WINDOW);
	off_t result = 0;
	const double puntos[] = {0.25, 0.5, 0.75};
	for (double frac : puntos) {
		off_t start = beg + (off_t)((end - beg) * frac);
		if (end - start < 1024 * 1024) continue;
		if (fseeko(f, start, SEEK_SET) != 0) break;
		size_t cap = to_size_t(min<off_t>((off_t)WINDOW, end - start));
		size_t got = fread(buf.data(), 1, cap, f);
		if (got < 1024 * 1024) continue;
		size_t n = countAudMarkers(buf.data(), got);
		if (n >= MIN_MARKERS) { result = (off_t)(got / n); break; }
	}
	fclose(f);
	return result;
}

off_t measureBytesPerFrame(const string& filename) {
	// 4 MB por ventana, no 16: incluso el video mas pesado visto en el caso real (256 KB
	// por fotograma, 4K de reflex) deja 16 marcadores ahi. Con 16 MB, una eleccion
	// automatica de referencia sobre 120 candidatos tardaba 5 minutos leyendo 5,8 GB.
	const size_t WINDOW = 4 * 1024 * 1024;
	const size_t MIN_MARKERS = 12;   // menos que esto es ruido, no una medida

	// FILE* crudo y no FileRead, por lo mismo que readHeaderSignals: FileRead lee 15 MB
	// al construirse y otros 15 en cada posicionamiento, asi que una ventana de 4 MB
	// costaba 30. Aqui se lee exactamente lo que se pide.
	FILE* f = my_open(filename.c_str(), "rb");
	if (!f) return 0;
	off_t size = 0;
	if (fseeko(f, 0, SEEK_END) == 0) size = ftello(f);
	if (size < 256 * 1024) { fclose(f); return 0; }

	// Se muestrea a un cuarto, a la mitad y a tres cuartos, NUNCA solo al principio: ahi
	// suele haber ftyp+moov (Canon mete 256 KB de indice delante) o el primer trozo de
	// audio, y la cuenta saldria absurda.
	const double puntos[] = {0.25, 0.5, 0.75};
	vector<uchar> buf(WINDOW);
	off_t result = 0;
	for (double frac : puntos) {
		off_t start = (off_t)(size * frac);
		if (size - start < 1024 * 1024) continue;
		if (fseeko(f, start, SEEK_SET) != 0) break;
		size_t got = fread(buf.data(), 1, buf.size(), f);
		if (got < 1024 * 1024) continue;
		size_t n = countAudMarkers(buf.data(), got);
		if (n >= MIN_MARKERS) { result = (off_t)(got / n); break; }
	}
	fclose(f);
	return result;
}
// Decodificacion real. Comprobar un perfil mirando el moov NO basta: el perfil
// defectuoso de C2490 declaraba los 276 fotogramas correctos, con las duraciones
// correctas, y aun asi 11 de ellos no decodificaban ("Error splitting the input into NAL
// units"). Lo unico que lo detecta es decodificar de verdad.
int decodeCountFrames(const string& path, int* errors, int max_frames, double max_seconds,
                      vector<double>* err_secs) {
	if (errors) *errors = 0;
	const auto t0 = chrono::steady_clock::now();
	AVFormatContext* fmt = nullptr;
	if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return -1;
	if (avformat_find_stream_info(fmt, nullptr) < 0) { avformat_close_input(&fmt); return -1; }

	int vs = -1;
	for (unsigned i = 0; i < fmt->nb_streams; i++)
		if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) { vs = (int)i; break; }
	if (vs < 0) { avformat_close_input(&fmt); return -1; }

	const AVCodec* dec = avcodec_find_decoder(fmt->streams[vs]->codecpar->codec_id);
	AVCodecContext* ctx = dec ? avcodec_alloc_context3(dec) : nullptr;
	// Sin decirle la base de tiempos del flujo, 'best_effort_timestamp' sale SIEMPRE vacio y
	// los fotogramas rotos no saben decir en que segundo estan. Es un detalle de libav que no
	// da error: simplemente devuelve AV_NOPTS_VALUE y quien lo llame se cree que el fichero
	// no traia marcas de tiempo.
	if (ctx) ctx->pkt_timebase = fmt->streams[vs]->time_base;
	if (!ctx || avcodec_parameters_to_context(ctx, fmt->streams[vs]->codecpar) < 0 ||
	    avcodec_open2(ctx, dec, nullptr) < 0) {
		if (ctx) avcodec_free_context(&ctx);
		avformat_close_input(&fmt);
		return -1;
	}

	AVPacket* pkt = av_packet_alloc();
	AVFrame* frm = av_frame_alloc();
	int frames = 0, errs = 0;
	const double fps = av_q2d(fmt->streams[vs]->avg_frame_rate);
	const AVRational tb = fmt->streams[vs]->time_base;

	// Apunta EN QUE SEGUNDO cayo un fotograma roto. Tres intentos de mas preciso a mas
	// robusto, porque los dos primeros pueden venir vacios: a libav hay que declararle la
	// base de tiempos y aun asi no siempre rellena 'best_effort_timestamp'. El tercero
	// —contar fotogramas y dividir por los fps— no falla nunca.
	//
	// Va en una lambda porque hay TRES sitios que cuentan un error, y la primera version
	// solo apuntaba la posicion en dos de ellos. El resultado fue el peor posible para un
	// diagnostico: contaba "errores 5" y no decia ni uno solo donde, sin que nada fallara.
	auto note = [&](int64_t ts_a, int64_t ts_b) {
		if (!err_secs || err_secs->size() >= 32) return;
		const int64_t ts = (ts_a != AV_NOPTS_VALUE) ? ts_a : ts_b;
		if (ts != AV_NOPTS_VALUE) err_secs->push_back(ts * av_q2d(tb));
		else if (fps > 0) err_secs->push_back((double)frames / fps);
	};
	if (pkt && frm) {
		while (av_read_frame(fmt, pkt) >= 0) {
			if (pkt->stream_index == vs) {
				int ret = avcodec_send_packet(ctx, pkt);
				// EAGAIN NO ES UN ERROR DEL FICHERO. Significa que el decodificador tiene la
				// cola llena y hay que sacarle fotogramas antes de darle mas; contarlo como
				// error —y encima TIRAR el paquete, que es lo que hacia— seria inventar
				// fallos en ficheros sanos y perder fotogramas buenos. Es el uso correcto de
				// la API.
				//
				// HONESTIDAD SOBRE ESTO: se escribio sospechando que explicaba los "errores
				// 1-5" que salian en los clips reconstruidos, y NO era eso — las cifras
				// salieron identicas despues del cambio. Se deja porque es correcto, no
				// porque haya arreglado nada medible aqui.
				if (ret == AVERROR(EAGAIN)) {
					while (avcodec_receive_frame(ctx, frm) >= 0) {
						frames++;
						if (frm->decode_error_flags) { errs++; note(frm->best_effort_timestamp, frm->pts); }
						av_frame_unref(frm);
					}
					ret = avcodec_send_packet(ctx, pkt);
				}
				if (ret < 0) {
					errs++;
					// Un paquete que el decodificador ni siquiera acepta no llega a producir
					// fotograma, asi que aqui el sitio hay que sacarlo del PAQUETE. Sin esto
					// los errores mas graves —justo los que no dan imagen— eran los unicos
					// que se quedaban sin decir donde estaban.
					note(pkt->pts, AV_NOPTS_VALUE);
				}
				while (avcodec_receive_frame(ctx, frm) >= 0) {
					frames++;
					if (frm->decode_error_flags) {
						errs++;
						// DONDE falla, no solo cuantas veces. Un recuento sin sitio obliga a
						// mirarse el fichero entero para encontrar el fallo que te acaban de
						// describir por telefono; con el segundo se va directo. Se guardan
						// unos pocos: para saber en que tramo esta el destrozo sobran.
						note(frm->best_effort_timestamp, frm->pts);
					}
					av_frame_unref(frm);
				}
			}
			av_packet_unref(pkt);
			// Basta una MUESTRA: para saber si un fichero sale gris no hace falta
			// decodificar 4 GB. El corte por reloj es el importante — ver la cabecera.
			if (max_frames > 0 && frames >= max_frames) break;
			if (max_seconds > 0 &&
			    chrono::duration<double>(chrono::steady_clock::now() - t0).count() > max_seconds) break;
		}
		avcodec_send_packet(ctx, nullptr);
		while (avcodec_receive_frame(ctx, frm) >= 0) { frames++; av_frame_unref(frm); }
	}
	if (frm) av_frame_free(&frm);
	if (pkt) av_packet_free(&pkt);
	avcodec_free_context(&ctx);
	avformat_close_input(&fmt);
	if (errors) *errors = errs;
	return frames;
}

// --- Autoverificacion de una reparacion --------------------------------------------
//
// Dos preguntas, y las dos las puede contestar el programa solo:
//
//  1. "¿Salio todo?"  Se estima cuantos fotogramas HABIA en el fichero roto (tamano
//     entre peso por fotograma) y se compara con los que declara el resultado. En el
//     rescate real un clip Sony salio con 111 fotogramas de 1770 y el numero paso
//     desapercibido durante una hora; esta comprobacion lo habria gritado.
//
//  2. "¿Se ve?"  Se decodifica una MUESTRA del resultado. Un fichero puede abrir, tener
//     el numero correcto de fotogramas y ser una pantalla gris de punta a punta — paso
//     con un clip GoPro reparado con la referencia de otra resolucion, y lo descubrio el
//     usuario en VLC, no el programa. El decodificador ya lo estaba diciendo.
RepairCheck verifyRepairOutput(const string& out_path, const string& damaged, bool full) {
	RepairCheck c;

	// 1. cuantos fotogramas habia
	if (!damaged.empty()) {
		off_t bpf = measureBytesPerFrame(damaged);
		if (bpf > 0) {
			try {
				FileRead d(damaged);
				c.expected_frames = d.length() / bpf;
			} catch (...) {}
		}
	}

	// 2. cuantos declara el resultado (lectura ligera del moov, sin libavformat)
	try {
		FileRead o(out_path);
		MediaMeta m = readMediaMeta(o, 0, o.length());
		c.frames_declared = m.video_samples;
		c.duration_s = m.seconds;
	} catch (...) {}

	// 3. cuantos decodifican de verdad. Muestra corta y con tope de reloj: el fallo que
	// esto caza —un fichero que abre y se ve gris— sale en TODOS los fotogramas, no en el
	// numero 300. Con la referencia equivocada fueron 400 errores de 400.
	mute();
	int errs = 0;
	// Con 'full' no hay tope: se decodifica el fichero entero. Es lo unico que ve el dano
	// que esta EN MEDIO — la muestra corta se lo salta por construccion.
	int dec = full ? decodeCountFrames(out_path, &errs, 0, 0, &c.error_secs)
	               : decodeCountFrames(out_path, &errs, 60, 4.0, &c.error_secs);
	unmute();
	c.opened = dec >= 0;
	c.frames_decoded = dec > 0 ? dec : 0;
	c.decode_errors = errs;
	c.decoded_all = full;

	// "el resultado" solo es cierto DESPUES de reparar. Cuando esto corre sobre un fichero
	// suelto ('-check ese-video.mov') no hay ningun resultado: hay un fichero que alguien
	// quiere mirar, y llamarlo "resultado" le hace creer que esta juzgando una reparacion
	// que nunca ocurrio. Es el mismo criterio que ya se aplicaba mas abajo al quitar el
	// "sospecha de referencia equivocada" cuando no hay referencia de la que sospechar.
	const string sujeto = damaged.empty() ? tr("this file", "este fichero")
	                                      : tr("the result", "el resultado");

	// veredicto
	if (!c.opened) {
		c.verdict = sujeto + tr(" CANNOT be opened", " NO se puede abrir");
		c.worrying = true;
	} else if (c.frames_decoded == 0) {
		c.verdict = tr("opens but does not decode a single frame",
		               "abre pero no decodifica ni un fotograma");
		c.worrying = true;
	} else if (c.decode_errors > c.frames_decoded / 10) {
		// El "sospecha de referencia equivocada" solo tiene sentido DESPUES de reparar.
		// Cuando esto corre sobre un fichero suelto ('-check') no hay ninguna referencia de
		// la que sospechar, y ese texto mandaba a buscar una causa que no existe. Lo que
		// dice el dato ahi es otra cosa: cuantos fotogramas del fichero estan rotos.
		if (damaged.empty())
			c.verdict = ss(tr("decodes with errors: ", "decodifica con errores: "), c.decode_errors,
				tr(" broken frames out of ", " fotogramas rotos de "), c.frames_decoded,
				tr(" read", " leidos"));
		else
			c.verdict = ss(tr("decodes with errors (", "decodifica con errores ("), c.decode_errors,
				tr(" of ", " en "), c.frames_decoded,
				tr(" frames): the reference file looks wrong",
				   " fotogramas): sospecha de referencia equivocada"));
		c.worrying = true;
	} else if (c.expected_frames > 0 && c.frames_declared > 0 &&
	           c.frames_declared < c.expected_frames * 3 / 4) {
		c.verdict = ss(tr("only ", "solo se recuperaron "), c.frames_declared,
			tr(" frames were recovered out of ~", " de ~"), c.expected_frames,
			tr(" that were there", " fotogramas que habia"));
		c.worrying = true;
	} else if (c.decode_errors > 0) {
		// "LIMPIO" ES UNA AFIRMACION ABSOLUTA, y se estaba diciendo con errores dentro.
		//
		// El umbral de arriba —mas del 10 % de fotogramas rotos— nacio para un caso concreto:
		// reparar con la referencia equivocada rompe TODOS los fotogramas, no unos cuantos.
		// Para decidir si hay que GRITAR, ese 10 % vale. El fallo fue usar el mismo umbral
		// para elegir la palabra "limpio": con 41 fotogramas rotos de 729 el veredicto salia
		//
		//     "decode_errors": 41,  "verdict": "abre y decodifica limpio",  "worrying": false
		//
		// que es justo la clase de mentira tranquilizadora que este programa existe para no
		// producir. Se cazo al sacar el juez a su propio binario: en el JSON las dos cifras
		// quedan una encima de otra y la contradiccion salta; dentro del texto de siempre
		// llevaba meses sin verse.
		//
		// Ahora son DOS preguntas distintas y se contestan por separado:
		//   ¿es limpio?    -> cero errores, sin margen.
		//   ¿es alarmante? -> el 10 % sigue mandando, y solo eso enciende 'worrying'.
		c.verdict = ss(sujeto, tr(" decodes, but with ", " decodifica, pero con "), c.decode_errors,
			tr(" broken frame(s) out of ", " fotograma(s) roto(s) de "), c.frames_decoded,
			tr(" read", " leidos"));
		c.worrying = false;
	} else {
		c.verdict = sujeto + tr(" opens and decodes clean", " abre y decodifica limpio");
	}
	return c;
}

void printRepairCheck(const RepairCheck& c) {
	// La linea se compone entera: cada logg antepone su "Info: " (misma trampa que
	// printFingerprint).
	string s = "comprobacion: ";
	if (c.expected_frames > 0) s += ss(c.frames_declared, " fotogramas de ~", c.expected_frames, " que habia; ");
	// Se DICE que no se pudo estimar, en vez de callar la mitad de la comprobacion. Pasa
	// de verdad: si el flujo no lleva suficientes marcadores de fotograma en la ventana
	// muestreada no hay con que comparar, y una comprobacion a medias que no se anuncia
	// se lee como una comprobacion completa.
	else if (c.frames_declared > 0) s += ss(c.frames_declared, " fotogramas (no se pudo estimar cuantos habia); ");
	// "(muestra)" solo si de verdad fue una muestra. Se deducia de "60 o mas fotogramas",
	// asi que '-check-full' anunciaba como MUESTRA una pasada completa: "decodificados
	// 4447+ (muestra)" sobre un fichero de 4.447 fotogramas leidos enteros. Etiquetar de
	// provisional un dato firme es el error simetrico de la trampa 88, y hace desconfiar
	// justo de la comprobacion que costo minutos.
	s += ss("decodificados ", c.frames_decoded,
		(c.decoded_all ? " (el fichero ENTERO)" : (c.frames_decoded >= 60 ? "+ (muestra)" : "")),
		", errores ", c.decode_errors);
	logg(I, s, "\n");
	// Y DONDE, no solo cuantos. Con "errores 5" a secas hay que mirarse el fichero entero
	// para encontrarlos; con el segundo se va directo, y ademas se puede contrastar lo que
	// alguien VE con lo que el programa MIDE — que es justo lo que hacia falta cuando el
	// decodificador decia "limpio" y el ojo veia artefactos.
	if (!c.error_secs.empty()) {
		string w = "  fotogramas rotos en el segundo ";
		const size_t n = min(c.error_secs.size(), (size_t)8);
		for (size_t i = 0; i < n; i++) w += ss(i ? ", " : "", c.error_secs[i]);
		if (c.error_secs.size() > n) w += ss(" y ", (int)(c.error_secs.size() - n), " mas");
		logg(I, w, "\n");
	}
	if (c.worrying) {
		logg(W, "AVISO: ", c.verdict, "\n");
		logg(W, "  que probar: otra referencia (mira '-fingerprint' de las dos: el peso por "
		        "fotograma debe parecerse), o '-rsv-carve' si el fichero perdio el indice\n");
	} else {
		logg(I, c.verdict, "\n");
	}
}
// --- EL CRUCE: de bytes ilegibles a SEGUNDOS ------------------------------------------

string comoTiempo(double s) {
	if (s < 0) s = 0;
	const int total = (int)s;
	const int h = total / 3600, m = (total % 3600) / 60, seg = total % 60;
	const int ms = (int)((s - total) * 1000 + 0.5);
	char buf[40];
	if (h > 0) snprintf(buf, sizeof buf, "%d:%02d:%02d.%03d", h, m, seg, ms);
	else       snprintf(buf, sizeof buf, "%d:%02d.%03d", m, seg, ms);
	return string(buf);
}

vector<TramoPerdido> cruzaConTiempo(const string& path,
                                    const vector<pair<off_t, off_t>>& ilegibles,
                                    bool* hubo_posiciones_out) {
	vector<TramoPerdido> out;
	// Se pone en false al entrar: los tres 'return out' tempranos de abajo lo dejan asi solos,
	// que es justo lo que quieren decir.
	if (hubo_posiciones_out) *hubo_posiciones_out = false;
	if (ilegibles.empty()) return out;

	mute();
	AVFormatContext* fmt = nullptr;
	if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) { unmute(); return out; }
	if (avformat_find_stream_info(fmt, nullptr) < 0) {
		avformat_close_input(&fmt); unmute(); return out;
	}

	// Se preparan los tramos ordenados, para poder cortar el recorrido en cuanto se pasa
	// del ultimo: en un fichero de 4 GB con el dano al principio, seguir demuxando hasta el
	// final es tiempo tirado.
	vector<pair<off_t, off_t>> zonas = ilegibles;
	sort(zonas.begin(), zonas.end());
	const off_t ultimo_fin = zonas.back().second;

	vector<TramoPerdido> acum(zonas.size());
	vector<bool> tocado(zonas.size(), false);
	for (size_t i = 0; i < zonas.size(); i++) {
		acum[i].beg = zonas[i].first;
		acum[i].end = zonas[i].second;
	}

	AVPacket* pkt = av_packet_alloc();
	bool hubo_posiciones = false;
	while (pkt && av_read_frame(fmt, pkt) >= 0) {
		const off_t pos = (off_t)pkt->pos;
		const int len = pkt->size;
		if (pos >= 0) hubo_posiciones = true;
		if (pos < 0 || len <= 0) { av_packet_unref(pkt); continue; }
		if (pos > ultimo_fin) { av_packet_unref(pkt); break; }   // ya se paso de todo

		const AVStream* st = fmt->streams[pkt->stream_index];
		const bool es_video = st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;

		// El tiempo del paquete. 'pts' puede faltar en un fichero roto; entonces vale 'dts',
		// y si tampoco esta, el paquete no puede fechar nada y se descarta en vez de
		// colocarlo en el segundo 0, que seria mentir con precision.
		int64_t marca = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
		if (marca == AV_NOPTS_VALUE) { av_packet_unref(pkt); continue; }
		const double t0 = marca * av_q2d(st->time_base);
		const double t1 = t0 + (pkt->duration > 0 ? pkt->duration * av_q2d(st->time_base) : 0);

		// Se solapa este paquete con alguna zona ilegible?
		for (size_t i = 0; i < zonas.size(); i++) {
			if (pos + len <= zonas[i].first || pos >= zonas[i].second) continue;
			if (!tocado[i]) {
				tocado[i] = true;
				acum[i].t_ini = t0;
				acum[i].t_fin = t1;
				acum[i].es_video = es_video;
			} else {
				acum[i].t_ini = min(acum[i].t_ini, t0);
				acum[i].t_fin = max(acum[i].t_fin, t1);
				// Un tramo que toca video Y audio se reporta como video: es lo que se ve, y
				// es la pista por la que preguntara quien lea esto.
				acum[i].es_video = acum[i].es_video || es_video;
			}
			acum[i].paquetes++;
		}
		av_packet_unref(pkt);
	}
	if (pkt) av_packet_free(&pkt);
	avformat_close_input(&fmt);
	unmute();

	// SIN POSICIONES DE BYTE NO SE INVENTA NADA. Algunos contenedores no las dan, y ahi la
	// respuesta honesta es "no puedo situarlo en el tiempo", no una interpolacion lineal
	// que saldria plausible y equivocada.
	if (hubo_posiciones_out) *hubo_posiciones_out = hubo_posiciones;
	if (!hubo_posiciones) return out;

	for (size_t i = 0; i < zonas.size(); i++)
		if (tocado[i]) out.push_back(acum[i]);
	return out;
}
