#ifndef PROFILE_H
#define PROFILE_H

#include <string>
#include <vector>

#include "common.h"

// Biblioteca de perfiles de camara y emparejador (v0.2, cierre de la Fase 2).
//
// El problema que resuelve: para reparar un fichero roto hace falta una REFERENCIA sana
// de la misma camara y el mismo modo de grabacion. Quien no tenga una esta atascado —
// es el requisito mas duro de toda la herramienta. Una biblioteca de perfiles lo quita:
// basta con que ALGUIEN haya aportado un perfil de esa camara.
//
// Un perfil es un MP4 corto y valido (ver mp4carve.cpp: no puede ser un JSON, porque el
// motor aprende de los BYTES del fichero sano) mas un `.profile.json` hermano con su
// ficha. El emparejador lee las fichas, saca la huella del fichero roto y puntua.

// Lo que se puede saber de un fichero, con indice o sin el.
struct MediaFingerprint {
	std::string container;    // "iso-bmff", "mpeg-ts", "sony-rsv", "" si no se reconoce
	std::string brand;        // major_brand del ftyp, si lo hay
	std::string vcodec;       // "hevc" / "h264" / ""
	std::string acodec;       // "mp4a" / "twos" / "aac" / ""
	int width = 0, height = 0;
	double fps = 0;
	int sample_rate = 0;
	off_t gop_bytes = 0;      // firma del MODO de grabacion (espaciado de balizas Sony)

	// Firma del MODO, version GENERAL: bytes por fotograma, contando marcadores de unidad
	// de acceso (AUD) en una ventana del fichero.
	//
	// Por que hace falta ademas de gop_bytes: gop_bytes solo existe para Sony (mide el
	// espaciado de las balizas rtmd). Esto vale para cualquier camara que escriba AUD y
	// resuelve un fallo real: un clip GoPro se reparo con una referencia de la MISMA
	// camara y el MISMO firmware pero de 1080p, cuando el roto era el proxy LRV de
	// 848x480 que la GoPro graba en paralelo a cada toma. El avcC copiado configuraba el
	// decodificador a 1920x1080 para datos de 480p -> pantalla gris. Medido: 93 KB/f la
	// referencia, 5,5 KB/f el proxy, 7,4 KB/f el roto. Marca y firmware no distinguian
	// nada; esto si.
	//
	// Lo decisivo: se mide en los DOS lados SIN moov. En un fichero sin indice no hay
	// resolucion, ni fps, ni codec declarado — pero bytes entre numero de AUD si.
	off_t bytes_per_frame = 0;

	std::string maker;        // firma de fabricante en la cabecera ("GoPro", "DJI"...)
	bool from_moov = false;   // true = leido del indice; false = inferido de los datos
	std::string how;          // como se obtuvo, para poder decirlo en el informe
};

// Bytes por fotograma medidos sobre los DATOS (0 si el flujo no lleva AUD, como pasa con
// los .MOV de Canon). Muestrea varias ventanas: el principio de un fichero suele ser
// indice o audio, no video.
off_t measureBytesPerFrame(const std::string& filename);

// Igual, pero sobre un RANGO de un fichero grande (un candidato dentro de una imagen de
// disco).
//
// NO SIRVE para distinguir un 'mdat' real de uno aparecido por azar — se probo y falla,
// porque un 'mdat' de azar vive DENTRO de otro video y por tanto tiene fotogramas
// alrededor. Se deja porque si vale para lo que dice: medir el modo de un trozo concreto
// de una imagen sin extraerlo antes.
off_t measureBytesPerFrameRange(const std::string& filename, off_t beg, off_t end);

// Firma de fabricante en los primeros KB ("GoPro", "DJI", "Canon"...). Vacio si no hay.
// A veces es la unica pista: un clip sin fecha ni modelo traia 'GPRO' y el firmware
// 'HD7.01.01.90.00', identicos a los de la camara correcta.
std::string sniffMaker(const std::string& filename);

// Ficha de un perfil de la biblioteca (leida de su .profile.json).
struct ProfileEntry {
	std::string json_path, media_path, name;
	MediaFingerprint fp;
	off_t bytes = 0;
	bool usable = false;      // el .MP4 hermano existe y se puede abrir
	std::string problem;
};

// Huella de un fichero cualquiera: intenta el moov y, si no hay, olfatea los datos.
MediaFingerprint probeFingerprint(const std::string& filename);
void printFingerprint(const MediaFingerprint& fp, const std::string& label);

// Carga todos los *.profile.json de un directorio (no recursivo).
std::vector<ProfileEntry> loadProfileLibrary(const std::string& dir);

// Puntua cada perfil contra la huella y devuelve el indice del mejor, o -1 si ninguno
// alcanza el minimo. Con `explain` imprime la tabla de puntuaciones.
int matchProfile(const std::vector<ProfileEntry>& lib, const MediaFingerprint& target,
                 bool explain, std::string* why = nullptr);

// Censo de la biblioteca: valida cada perfil, imprime la tabla y escribe
// <dir>/library.json.
void indexProfileLibrary(const std::string& dir);

// Decodifica el video de un fichero y devuelve cuantos fotogramas salieron de verdad
// (-1 si no se pudo abrir), dejando en `errors` los fallos del decodificador. Contar
// muestras en el moov NO basta: un fichero puede declarar 276 y decodificar 265.
//
// `max_frames` > 0 corta por numero de fotogramas y `max_seconds` > 0 por reloj. El tope
// de RELOJ es el que de verdad manda: 400 fotogramas de 1080p son un segundo y de 4K HEVC
// son cincuenta, asi que un tope solo por fotogramas hace que la comprobacion cueste
// cincuenta veces mas en el material mas pesado — y en un carving de mil clips eso son
// catorce horas, o sea que alguien la desactiva. Ver BITACORA trampa 69.
// 'err_secs' (opcional) recoge EN QUE SEGUNDO falla cada fotograma roto, hasta 32. Un
// recuento sin sitio obliga a mirarse el fichero entero para dar con el fallo que te acaban
// de describir; con el segundo se va directo, y ademas se puede contrastar lo que se ve con
// lo que se mide.
int decodeCountFrames(const std::string& path, int* errors, int max_frames = 0,
                      double max_seconds = 0, std::vector<double>* err_secs = nullptr);

// --- Autoverificacion de una reparacion (v0.3c) ------------------------------------
//
// El hilo comun de todo lo que salio mal en el rescate real: la informacion estaba en el
// log y nadie la usaba. Un clip se recupero al 6 % y el numero pasó desapercibido; otro
// salio con el decodificador quejandose en cada fotograma y hubo que abrirlo en VLC para
// enterarse de que era una pantalla gris. Esto lo comprueba el programa.
struct RepairCheck {
	off_t expected_frames = 0;   // los que habia en el fichero roto (0 = no se pudo saber)
	int frames_declared = 0;     // los que el resultado dice tener
	int frames_decoded = 0;      // los que decodifican de verdad
	int decode_errors = 0;
	bool opened = false;
	// Si se decodifico el fichero ENTERO o solo la muestra corta. Se guarda porque el
	// informe lo estaba deduciendo del numero de fotogramas ("60 o mas => muestra"), y con
	// '-check-full' eso etiquetaba como MUESTRA una pasada completa de 4.447 fotogramas.
	// Decir "muestra" cuando se ha mirado todo invita a desconfiar de un dato que es firme,
	// que es el error simetrico del de la trampa 88 y de la misma familia.
	bool decoded_all = false;
	// En que segundo falla cada fotograma roto (hasta 32). Ver decodeCountFrames.
	std::vector<double> error_secs;
	std::string verdict;         // frase corta para el usuario
	bool worrying = false;       // true => hay que avisar en voz alta
};

// `damaged` sirve para estimar cuantos fotogramas HABIA (tamano / peso por fotograma);
// puede ir vacio si no se sabe.
//
// `full` decodifica el fichero ENTERO en vez de la muestra corta. La muestra basta para el
// fallo que motivo la autocomprobacion —un fichero que sale gris lo hace en TODOS los
// fotogramas— pero NO para un fichero con regiones dañadas EN MEDIO: ahi los primeros 60
// fotogramas salen limpios y el daño esta a la mitad. Medido sobre los clips '_huecos' del
// rescate real: cuatro de cinco daban "abre y decodifica limpio" con la muestra corta.
// Cuesta minutos en ficheros de varios GB, por eso no es el modo por defecto.
RepairCheck verifyRepairOutput(const std::string& out_path, const std::string& damaged,
                               bool full = false);
void printRepairCheck(const RepairCheck& c);

// --- Eleccion automatica de referencia (v0.3c) --------------------------------------
//
// El requisito mas duro de la herramienta es tener una referencia sana de la MISMA camara
// y el MISMO modo. En un rescate real la biblioteca recuperada ES el almacen de
// referencias, pero tiene mil ficheros y elegir a mano cuesta horas — se hizo, y aun asi
// se eligio mal una vez (el proxy de 480p contra un clip de 1080p).
//
// Embudo de tres pasos, del mas barato al mas caro:
//   1. 64 KB por candidato: marca del ftyp + firma de fabricante. Criba masiva.
//   2. peso por fotograma sobre los que sobreviven. Es el que separa modos.
//   3. se devuelve la lista ordenada; quien repare usa la primera y, si la
//      autoverificacion protesta, tiene la segunda ahi mismo.
struct RefCandidate {
	std::string path;
	double score = 0;
	std::string why;
};
std::vector<RefCandidate> rankReferences(const std::string& dir, const std::string& broken,
                                         int max_measure = 48);

#endif // PROFILE_H
