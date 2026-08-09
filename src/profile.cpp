#include "profile.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "file.h"
#include "mp4.h"
#include "rsv.h"
#include "rsv_ts.h"
#include "track.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

using namespace std;
namespace fs = std::filesystem;

namespace {

// Lector JSON minimo, deliberadamente tonto: solo tiene que leer los ficheros que
// escribimos nosotros, que son planos y bien formados. No es un parser general y no
// pretende serlo — si algun dia los perfiles vienen de fuera, hay que cambiarlo por uno
// de verdad en vez de estirar este.
string jsonStr(const string& doc, const string& key, const string& def = "") {
	const string k = "\"" + key + "\"";
	size_t p = doc.find(k);
	if (p == string::npos) return def;
	p = doc.find(':', p + k.size());
	if (p == string::npos) return def;
	p = doc.find('"', p);
	if (p == string::npos) return def;
	string out;
	for (size_t i = p + 1; i < doc.size(); i++) {
		if (doc[i] == '\\' && i + 1 < doc.size()) { out += doc[i + 1]; i++; continue; }
		if (doc[i] == '"') break;
		out += doc[i];
	}
	return out;
}

double jsonNum(const string& doc, const string& key, double def = 0, size_t from = 0) {
	const string k = "\"" + key + "\"";
	size_t p = doc.find(k, from);
	if (p == string::npos) return def;
	p = doc.find(':', p + k.size());
	if (p == string::npos) return def;
	p++;
	while (p < doc.size() && (doc[p] == ' ' || doc[p] == '\t')) p++;
	size_t end = p;
	while (end < doc.size() && (isdigit((unsigned char)doc[end]) || doc[end] == '-' || doc[end] == '+' || doc[end] == '.' || doc[end] == 'e' || doc[end] == 'E')) end++;
	if (end == p) return def;
	try { return stod(doc.substr(p, end - p)); } catch (...) { return def; }
}

// El nombre del codec del contenedor -> familia comparable
string codecFamily(const string& name) {
	if (name == "hvc1" || name == "hev1" || name == "hevc") return "hevc";
	if (name == "avc1" || name == "avc3" || name == "h264") return "h264";
	return name;
}

bool isAudioCodec(const string& n) {
	return n == "mp4a" || n == "twos" || n == "sowt" || n == "lpcm" || n == "in24" ||
	       n == "in32" || n == "raw " || n == "ac-3" || n == "ec-3" || n == "alac" ||
	       n == "samr" || n == "aac";
}

}  // namespace

MediaFingerprint probeFingerprint(const string& filename) {
	MediaFingerprint fp;

	// --- 1. camino facil: el fichero conserva su indice ----------------------
	// Se acepta "unhealthy" a proposito: interesa sacar lo que haya, no repararlo.
	try {
		Mp4 m;
		g_mp4 = &m;
		mute();
		m.parseOk(filename, true);
		if (m.has_moov_) {
			fp.container = "iso-bmff";
			fp.brand = m.ftyp_;
			fp.from_moov = true;
			fp.how = "leido del moov";
			for (Track& t : m.tracks_) {
				const string& n = t.codec_.name_;
				AVCodecParameters* cp = t.codec_.av_codec_params_;
				if (t.handler_type_ == "vide" && fp.vcodec.empty()) {
					fp.vcodec = codecFamily(n);
					if (cp) { fp.width = cp->width; fp.height = cp->height; }
					int dur = t.constant_duration_ > 0 ? t.constant_duration_
					        : (!t.times_.empty() ? t.times_[0] : 0);
					if (dur > 0 && t.timescale_ > 0) fp.fps = (double)t.timescale_ / dur;
				} else if ((t.handler_type_ == "soun" || isAudioCodec(n)) && fp.acodec.empty()) {
					fp.acodec = n;
					if (cp && cp->sample_rate > 0) fp.sample_rate = cp->sample_rate;
					else if (t.timescale_ > 0) fp.sample_rate = t.timescale_;
				}
			}
		}
	} catch (...) {
		// sin moov o ilegible: se sigue por los datos
	}
	g_mp4 = nullptr;

	// --- 2. firma del MODO de grabacion --------------------------------------
	// Vale con y sin moov, y es EL discriminador cuando dos perfiles coinciden en codec
	// y resolucion pero se grabaron en modos distintos: fue la causa raiz del audio
	// destrozado (ver BITACORA §6).
	try { fp.gop_bytes = measureFileGopBytes(filename); } catch (...) { fp.gop_bytes = 0; }
	if (fp.gop_bytes > 0 && fp.container.empty()) {
		fp.container = "sony-rsv";
		fp.how = "balizas rtmd (sin moov)";
	}

	// --- 3. sin indice: olfatear los datos -----------------------------------
	if (!fp.from_moov) {
		// El 'ftyp' esta en el byte 0 y sobrevive aunque el moov se pierda. Su marca no
		// es gran cosa en general ('isom' lo usa medio mundo), pero algunas identifican
		// familia de camara directamente — 'XAVC' es Sony.
		try {
			FileRead f(filename);
			if (f.length() > 16) {
				f.seek(0);
				const uchar* h = f.getPtr(12);
				if (h && h[4] == 'f' && h[5] == 't' && h[6] == 'y' && h[7] == 'p') {
					fp.container = "iso-bmff";
					fp.brand.assign((const char*)h + 8, 4);
					fp.how = ss("ftyp '", fp.brand, "' (el moov se perdio)");
				}
			}
		} catch (...) {}

		// MPEG-TS?
		try {
			FileRead f(filename);
			size_t want = to_size_t(min<off_t>(f.length(), 4 * 1024 * 1024));
			if (want > 4096) {
				vector<uchar> head(want);
				f.seek(0);
				f.readChar((char*)head.data(), want);
				TsGrid grid = detectTsPacketSize(head.data(), head.size());
				if (grid.ok()) {
					fp.container = "mpeg-ts";
					fp.how = ss("reticula TS de ", grid.stride, " bytes");
				}
			}
		} catch (...) {}

		if (fp.vcodec.empty() || fp.width == 0) {
			RawVideoHint h;
			try { h = sniffRawVideoParams(filename); } catch (...) {}   // las otras sondas tambien tragan
			if (h.ok) {
				if (fp.vcodec.empty()) fp.vcodec = h.is_hevc ? "hevc" : "h264";
				if (h.width > 0) { fp.width = h.width; fp.height = h.height; }
				if (fp.container.empty()) fp.container = "iso-bmff";
				if (fp.how.empty() || !fp.from_moov)
					fp.how = ss("SPS encontrado en los datos (", h.sps_hits, " coincidencias)");
			}
		}
	}
	return fp;
}

void printFingerprint(const MediaFingerprint& fp, const string& label) {
	// OJO: cada logg() antepone su propio "Info: ", asi que una linea hay que componerla
	// ENTERA antes de imprimirla. Encadenando varios logg salia
	// "video : hevcInfo:   3840x2160Info:   23.976 fps" — ilegible, y ademas rompia al
	// que intenta leerlo (la GUI parsea esta salida para decir que formato detecto).
	logg(I, label, ":\n");
	logg(I, "  contenedor : ", fp.container.empty() ? "(desconocido)" : fp.container,
		fp.brand.empty() ? "" : ss(" (ftyp '", fp.brand, "')"), "\n");

	string v = fp.vcodec.empty() ? "(desconocido)" : fp.vcodec;
	if (fp.width > 0) v += ss("  ", fp.width, "x", fp.height);
	if (fp.fps > 0) v += ss("  ", fp.fps, " fps");
	logg(I, "  video      : ", v, "\n");

	string a = fp.acodec.empty() ? "(desconocido)" : fp.acodec;
	if (fp.sample_rate > 0) a += ss("  ", fp.sample_rate, " Hz");
	logg(I, "  audio      : ", a, "\n");

	if (fp.gop_bytes > 0) logg(I, "  modo (GOP) : ~", fp.gop_bytes / 1024, " KB por bloque\n");
	logg(I, "  origen     : ", fp.how.empty() ? "(nada reconocible)" : fp.how, "\n");
}

vector<ProfileEntry> loadProfileLibrary(const string& dir) {
	vector<ProfileEntry> out;
	error_code ec;
	if (!fs::is_directory(fs::u8path(dir), ec)) {
		logg(W, "no es un directorio: ", dir, "\n");
		return out;
	}
	for (const auto& de : fs::directory_iterator(fs::u8path(dir), ec)) {
		if (ec) break;
		if (!de.is_regular_file()) continue;
		const string p = de.path().u8string();
		// sufijo sin distinguir mayusculas: en Windows "Perfil.PROFILE.JSON" es el
		// mismo fichero y antes quedaba invisible
		if (p.size() < 13) continue;
		string suffix = p.substr(p.size() - 13);
		for (auto& ch : suffix) ch = (char)tolower((unsigned char)ch);
		if (suffix != ".profile.json") continue;

		ProfileEntry e;
		e.json_path = p;
		e.name = de.path().filename().u8string();
		e.name = e.name.substr(0, e.name.size() - 13);

		// readWholeFile va por my_open (UTF-16 en Windows): con ifstream, una ruta con
		// tildes o enie fallaba el open y el diagnostico mentia ("ficha vacia" con la
		// ficha perfecta). Ahora ademas se distingue "no se pudo leer" de "vacia".
		string doc;
		if (!readWholeFile(p, doc)) { e.problem = "no se pudo leer la ficha"; out.push_back(e); continue; }
		if (doc.empty()) { e.problem = "ficha vacia"; out.push_back(e); continue; }

		e.fp.brand = jsonStr(doc, "ftyp");
		e.fp.container = "iso-bmff";
		e.fp.from_moov = true;
		e.bytes = (off_t)jsonNum(doc, "profile_bytes");
		e.fp.gop_bytes = (off_t)jsonNum(doc, "gop_bytes");

		// las pistas se listan una por linea; se recorre el array a mano
		size_t pos = doc.find("\"tracks\"");
		while (pos != string::npos) {
			pos = doc.find('{', pos);
			if (pos == string::npos) break;
			size_t end = doc.find('}', pos);
			if (end == string::npos) break;
			const string tr = doc.substr(pos, end - pos + 1);
			const string codec = jsonStr(tr, "codec");
			const string handler = jsonStr(tr, "handler");
			if (handler == "vide" && e.fp.vcodec.empty()) {
				e.fp.vcodec = codecFamily(codec);
				e.fp.width = (int)jsonNum(tr, "width");
				e.fp.height = (int)jsonNum(tr, "height");
				e.fp.fps = jsonNum(tr, "fps");
				if (e.fp.fps <= 0) {   // fichas antiguas sin el campo
					double ts = jsonNum(tr, "timescale"), cd = jsonNum(tr, "constant_duration");
					if (ts > 0 && cd > 0) e.fp.fps = ts / cd;
				}
			} else if ((handler == "soun" || isAudioCodec(codec)) && e.fp.acodec.empty()) {
				e.fp.acodec = codec;
				e.fp.sample_rate = (int)jsonNum(tr, "sample_rate");
			}
			pos = end + 1;
			if (doc.find('{', pos) == string::npos || doc.find(']', pos) < doc.find('{', pos)) break;
		}

		// el .MP4 hermano es el perfil de verdad; sin el la ficha no sirve de nada
		const string base = p.substr(0, p.size() - 5);   // quita ".json"
		for (const char* ext : {".MP4", ".mp4", ".MOV", ".mov"}) {
			const string cand = base + ext;
			if (FileRead::alreadyExists(cand)) { e.media_path = cand; break; }
		}
		if (e.media_path.empty()) e.problem = "falta el .MP4 hermano";
		else {
			e.usable = true;
			if (e.fp.gop_bytes <= 0) {
				// fichas antiguas sin el campo: se mide sobre la marcha
				try { e.fp.gop_bytes = measureFileGopBytes(e.media_path); } catch (...) {}
			}
		}
		e.fp.how = "ficha del perfil";
		out.push_back(e);
	}
	sort(out.begin(), out.end(),
	     [](const ProfileEntry& a, const ProfileEntry& b) { return a.name < b.name; });
	return out;
}

// Puntuacion. La idea: el codec y la resolucion son CRIBAS (si no casan, el perfil es
// inservible y da igual lo demas); el modo de grabacion y el audio son AFINADO, que es
// lo que decide entre dos perfiles de la misma camara. Se puntua sobre 100 y se explica
// cada componente, para que el usuario pueda discutir la eleccion en vez de tragarsela.
int matchProfile(const vector<ProfileEntry>& lib, const MediaFingerprint& target,
                 bool explain, string* why) {
	// Cuantas senales utiles se sacaron del fichero roto. Si son CERO no hay nada que
	// puntuar: elegir "el que mas puntos saque" seria inventarse una respuesta. Pasa de
	// verdad, y por una razon estructural: en un MP4 'hvc1' los conjuntos de parametros
	// viven SOLO en el hvcC del moov, asi que un fichero sin moov no se puede identificar
	// por su video (se comprobo: cero start codes en los datos). Sony y MPEG-TS si se
	// identifican sin moov, porque sus balizas estan repartidas por todo el fichero.
	int signals = 0;
	if (!target.vcodec.empty()) signals++;
	if (target.width > 0) signals++;
	if (!target.acodec.empty()) signals++;
	if (target.gop_bytes > 0) signals++;
	// una marca de ftyp DISTINTIVA cuenta como senal; 'isom'/'mp42' los usa medio mundo
	// y no distinguen nada
	if (!target.brand.empty() && target.brand != "isom" && target.brand != "mp42" &&
	    target.brand != "iso2" && target.brand != "avc1") signals++;
	if (signals == 0) {
		int only = -1, usable = 0;
		for (size_t i = 0; i < lib.size(); i++) if (lib[i].usable) { only = (int)i; usable++; }
		logg(W, "no se pudo identificar el fichero: sin moov y sin parametros en los datos\n");
		if (usable == 1) {
			logg(W, "la biblioteca solo tiene un perfil ('", lib[only].name,
				"'); se usa ese, pero NO esta comprobado que corresponda\n");
			if (why) *why = ss(lib[only].name, " (unico perfil disponible; sin verificar)");
			return only;
		}
		logg(I, "con ", usable, " perfiles no hay forma de elegir. Lo que ayudaria: reparar "
			"primero con '-mp4-carve' o indicar la referencia a mano\n");
		if (why) *why = "fichero no identificable";
		return -1;
	}

	struct Scored { int idx; double score; string detail; };
	vector<Scored> scored;

	for (size_t i = 0; i < lib.size(); i++) {
		const ProfileEntry& e = lib[i];
		if (!e.usable) continue;
		double score = 0;
		string det;

		// codec: criba dura
		if (!target.vcodec.empty() && !e.fp.vcodec.empty()) {
			if (target.vcodec != e.fp.vcodec) { det = "codec distinto"; scored.push_back({(int)i, -1, det}); continue; }
			score += 40; det += "codec+40 ";
		} else {
			score += 10; det += "codec? +10 ";   // desconocido: no premia, pero no mata
		}

		// resolucion: criba dura cuando se conoce en ambos lados
		if (target.width > 0 && e.fp.width > 0) {
			if (target.width == e.fp.width && target.height == e.fp.height) { score += 25; det += "res+25 "; }
			else { det = "resolucion distinta"; scored.push_back({(int)i, -1, det}); continue; }
		}

		// fps
		if (target.fps > 0 && e.fp.fps > 0) {
			double r = target.fps / e.fp.fps;
			if (r > 0.98 && r < 1.02) { score += 10; det += "fps+10 "; }
			else det += "fps~ ";
		}

		// audio
		if (!target.acodec.empty() && !e.fp.acodec.empty()) {
			if (target.acodec == e.fp.acodec) {
				score += 10; det += "audio+10 ";
				// la frecuencia solo suma si el codec ya casa: 48 kHz coincide en casi
				// todo, y premiarla con codecs distintos solo mete ruido
				if (target.sample_rate > 0 && target.sample_rate == e.fp.sample_rate) { score += 5; det += "sr+5 "; }
			} else det += "audio!= ";
		}

		// marca del ftyp: floja en general, decisiva cuando es propietaria ('XAVC')
		if (!target.brand.empty() && !e.fp.brand.empty() && target.brand == e.fp.brand) {
			bool distinctive = target.brand != "isom" && target.brand != "mp42" &&
			                   target.brand != "iso2" && target.brand != "avc1";
			score += distinctive ? 15 : 3;
			det += distinctive ? ss("marca '", target.brand, "'+15 ") : "marca+3 ";
		}

		// MODO de grabacion: el desempate que importa de verdad entre perfiles de la
		// misma camara (ver BITACORA §6: una referencia de otro modo destroza el audio)
		if (target.gop_bytes > 0 && e.fp.gop_bytes > 0) {
			double r = (double)target.gop_bytes / (double)e.fp.gop_bytes;
			if (r < 1) r = 1 / r;
			if (r < 1.15)      { score += 20; det += ss("modo+20 (x", r, ") "); }
			else if (r < 1.5)  { score += 8;  det += ss("modo+8 (x", r, ") "); }
			else               { det += ss("modo lejano (x", r, ") "); }
		}
		scored.push_back({(int)i, score, det});
	}

	sort(scored.begin(), scored.end(),
	     [](const Scored& a, const Scored& b) { return a.score > b.score; });

	if (explain) {
		logg(I, "candidatos (", scored.size(), "):\n");
		for (const auto& s : scored) {
			if (s.score < 0) logg(I, "  [descartado] ", lib[s.idx].name, ": ", s.detail, "\n");
			else logg(I, "  ", (int)s.score, " pts  ", lib[s.idx].name, "   ", s.detail, "\n");
		}
	}
	if (scored.empty() || scored[0].score < 30) {
		if (why) *why = "ningun perfil compatible";
		return -1;
	}
	if (why) *why = ss(lib[scored[0].idx].name, " (", (int)scored[0].score, " pts: ", scored[0].detail, ")");
	// un empate cerrado merece decirse: la eleccion no es obvia
	if (scored.size() > 1 && scored[1].score >= 0 && scored[0].score - scored[1].score < 10)
		logg(W, "empate cerrado con '", lib[scored[1].idx].name, "' (",
			(int)scored[1].score, " pts): si el resultado no convence, prueba con ese\n");
	return scored[0].idx;
}

void indexProfileLibrary(const string& dir) {
	auto lib = loadProfileLibrary(dir);
	if (lib.empty()) {
		logg(W, "no hay perfiles en ", dir, " (se buscan ficheros *.profile.json)\n");
		logg(I, "crea uno con: untrunc -profile-save <fichero_sano.mp4>\n");
		return;
	}
	logg(I, "biblioteca de perfiles en ", dir, ": ", lib.size(), " ficha(s)\n");
	for (const auto& e : lib) {
		if (!e.usable) { logg(W, "  [X] ", e.name, ": ", e.problem, "\n"); continue; }
		// la linea se compone ENTERA: cada logg antepone su "Info: " (misma trampa que
		// printFingerprint — la fila salia troceada con "Info:" en medio)
		string row = ss("  [", e.fp.vcodec, "] ", e.name, "  ", e.fp.width, "x", e.fp.height);
		if (e.fp.fps > 0) row += ss(" @", e.fp.fps, "fps");
		row += ss("  audio ", e.fp.acodec.empty() ? "?" : e.fp.acodec);
		if (e.fp.gop_bytes > 0) row += ss("  modo ~", e.fp.gop_bytes / 1024, "KB");
		row += ss("  (", e.bytes >> 20, " MB)");
		logg(I, row, "\n");
	}

	const string out_path = dir + "/library.json";
	ostringstream out;   // se compone en memoria y se escribe por my_open (rutas con tildes)
	out << "{\n  \"kind\": \"untrunc profile library\",\n  \"profiles\": [\n";
	bool first = true;
	for (const auto& e : lib) {
		if (!e.usable) continue;
		if (!first) out << ",\n";
		first = false;
		out << "    {\"name\": \"" << jsonEscape(e.name) << "\", \"vcodec\": \"" << jsonEscapeBytes(e.fp.vcodec)
		    << "\", \"width\": " << e.fp.width << ", \"height\": " << e.fp.height
		    << ", \"fps\": " << e.fp.fps << ", \"acodec\": \"" << jsonEscapeBytes(e.fp.acodec)
		    << "\", \"sample_rate\": " << e.fp.sample_rate
		    << ", \"gop_bytes\": " << e.fp.gop_bytes
		    << ", \"bytes\": " << e.bytes << "}";
	}
	out << "\n  ]\n}\n";
	if (!writeWholeFile(out_path, out.str())) { logg(W, "no se pudo escribir ", out_path, "\n"); return; }
	logg(I, "indice: ", out_path, "\n");
}

// Decodificacion real. Comprobar un perfil mirando el moov NO basta: el perfil
// defectuoso de C2490 declaraba los 276 fotogramas correctos, con las duraciones
// correctas, y aun asi 11 de ellos no decodificaban ("Error splitting the input into NAL
// units"). Lo unico que lo detecta es decodificar de verdad.
int decodeCountFrames(const string& path, int* errors) {
	if (errors) *errors = 0;
	AVFormatContext* fmt = nullptr;
	if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return -1;
	if (avformat_find_stream_info(fmt, nullptr) < 0) { avformat_close_input(&fmt); return -1; }

	int vs = -1;
	for (unsigned i = 0; i < fmt->nb_streams; i++)
		if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) { vs = (int)i; break; }
	if (vs < 0) { avformat_close_input(&fmt); return -1; }

	const AVCodec* dec = avcodec_find_decoder(fmt->streams[vs]->codecpar->codec_id);
	AVCodecContext* ctx = dec ? avcodec_alloc_context3(dec) : nullptr;
	if (!ctx || avcodec_parameters_to_context(ctx, fmt->streams[vs]->codecpar) < 0 ||
	    avcodec_open2(ctx, dec, nullptr) < 0) {
		if (ctx) avcodec_free_context(&ctx);
		avformat_close_input(&fmt);
		return -1;
	}

	AVPacket* pkt = av_packet_alloc();
	AVFrame* frm = av_frame_alloc();
	int frames = 0, errs = 0;
	if (pkt && frm) {
		while (av_read_frame(fmt, pkt) >= 0) {
			if (pkt->stream_index == vs) {
				if (avcodec_send_packet(ctx, pkt) < 0) errs++;
				while (avcodec_receive_frame(ctx, frm) >= 0) {
					frames++;
					if (frm->decode_error_flags) errs++;
					av_frame_unref(frm);
				}
			}
			av_packet_unref(pkt);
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
