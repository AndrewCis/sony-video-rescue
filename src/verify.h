#pragma once

// EL JUEZ — verificar un video DECODIFICANDOLO, y decir dónde falla.
//
// Lo que separa este fichero del resto del programa es a quién le pregunta. El reparador
// sabe qué escribió; esto sabe qué se VE, que no es lo mismo y en el rescate real no lo fue:
// un clip salió con el número correcto de fotogramas y era una pantalla gris de punta a
// punta, y lo descubrió el usuario en VLC, no el programa. El decodificador ya lo estaba
// diciendo y nadie le preguntaba.
//
// De ahí las dos reglas que gobiernan todo lo de abajo:
//
//   1. ABRIR NO ES VERSE. "El fichero abre" y "el fichero decodifica limpio" son dos
//      afirmaciones distintas y aquí se dicen por separado, siempre.
//   2. UNA MUESTRA NO ES UN VEREDICTO. La muestra corta basta para el fallo que motivó
//      esto —una pantalla gris lo es en TODOS los fotogramas— y es CIEGA por construcción
//      al daño que está en medio. Medido sobre los clips '_huecos' del rescate: cuatro de
//      cinco daban "abre y decodifica limpio" con la muestra, y uno tenía 9.084 fotogramas
//      rotos de 10.014. Por eso 'decoded_all' se guarda y se imprime: quien lea el informe
//      tiene que saber si se miró todo o solo el principio.
//
// Depende de ffmpeg, 'common.h', 'file.h' y 'mp4meta.h'. De NADA del reparador: ni Mp4, ni
// Atom, ni Track, ni rsv. Esa independencia es deliberada — es lo que permite que el juez
// viva en un binario propio y se pueda publicar suelto.

#include <string>
#include <vector>

#include "common.h"

// --- medir cuántos fotogramas HAY, sin índice y sin decodificar ----------------------
//
// Contando marcadores de unidad de acceso (AUD): uno por fotograma. Sirve para estimar
// cuántos fotogramas traía un fichero roto cuyo índice no se puede leer — que es
// precisamente el caso en el que hace falta.
bool isAudioCodec(const std::string& n);
off_t measureBytesPerFrame(const std::string& filename);
off_t measureBytesPerFrameRange(const std::string& filename, off_t beg, off_t end);

// Decodifica y cuenta. Devuelve los fotogramas decodificados, o -1 si no se pudo abrir —
// que es un fracaso NUESTRO y no un dato sobre el fichero, y por eso se distingue del 0.
//
// 'max_frames' y 'max_seconds' a 0 = sin tope, o sea el fichero entero.
// 'err_secs' recoge en qué segundo cae cada fotograma roto (hasta 32). Sin eso el informe
// solo puede decir "hay 77 errores", que no le sirve a nadie para ir a mirar.
int decodeCountFrames(const std::string& path, int* errors, int max_frames = 0,
                      double max_seconds = 0, std::vector<double>* err_secs = nullptr);

// El veredicto sobre un fichero.
struct RepairCheck {
	off_t expected_frames = 0;   // los que había en el fichero roto (0 = no se pudo saber)
	int frames_declared = 0;     // los que el resultado dice tener
	int frames_decoded = 0;      // los que decodifican de verdad
	int decode_errors = 0;
	bool opened = false;
	// Si se decodificó el fichero ENTERO o solo la muestra corta. Se guarda porque el
	// informe lo estaba deduciendo del número de fotogramas ("60 o más => muestra"), y con
	// '-check-full' eso etiquetaba como MUESTRA una pasada completa de 4.447 fotogramas.
	// Decir "muestra" cuando se ha mirado todo invita a desconfiar de un dato que es firme,
	// que es el error simétrico de la trampa 88 y de la misma familia.
	bool decoded_all = false;
	// En qué segundo falla cada fotograma roto (hasta 32). Ver decodeCountFrames.
	std::vector<double> error_secs;
	std::string verdict;         // frase corta para el usuario
	bool worrying = false;       // true => hay que avisar en voz alta
	// Duracion declarada por el contenedor, en segundos. 0 = no la dice.
	// Un informe de dano sin la duracion obliga a quien lo lee a ir a buscarla a otro sitio
	// para saber si "se pierde en el segundo 34" es el final del video o la mitad.
	double duration_s = 0.0;
};

// `damaged` sirve para estimar cuántos fotogramas HABÍA (tamaño / peso por fotograma);
// puede ir vacío si no se sabe.
//
// `full` decodifica el fichero ENTERO en vez de la muestra corta. Cuesta minutos en
// ficheros de varios GB, por eso no es el modo por defecto — pero es el único que ve el
// daño que está en medio. Ver la regla 2 de arriba.
RepairCheck verifyRepairOutput(const std::string& out_path, const std::string& damaged,
                               bool full = false);
void printRepairCheck(const RepairCheck& c);

// --- EL CRUCE: de bytes ilegibles a SEGUNDOS de video --------------------------------
//
// Esta es la pieza que no tiene nadie más, y la razón por la que este fichero se separó.
//
// El mapa del clonador habla en offsets de disco: «de 0x1A40000 a 0x1B00000 no se pudo
// leer». El informe de daño del programa ya lo traduce a offsets del fichero. Pero un
// offset no le dice nada a quien tiene que decidir si ese vídeo sirve — y a un editor,
// «faltan 830 KB en el byte 110.854.144» y «se congela un segundo y medio en el minuto
// 3:12» son la misma verdad dicha de dos maneras, y solo una de ellas es accionable.
//
// Se hace DEMUXANDO, no decodificando: cada paquete trae su posición de byte (`pkt->pos`)
// y su marca de tiempo, así que basta recorrerlos y quedarse con los que caen dentro de
// un tramo ilegible. Es exacto —no interpola— y cuesta una fracción de decodificar.
//
// Lo que NO hace, y hay que decirlo: si el fichero no trae posiciones de byte en sus
// paquetes (algunos contenedores no las dan), devuelve vacío en vez de estimar. Un tiempo
// inventado sobre un vídeo roto es exactamente el tipo de dato plausible y falso que este
// programa existe para no producir.

struct TramoPerdido {
	off_t beg = 0, end = 0;       // en el fichero
	double t_ini = 0, t_fin = 0;  // en segundos de reproducción
	int paquetes = 0;             // cuántos paquetes de vídeo caen dentro
	bool es_video = true;         // false => el tramo cae en audio u otra pista
};

// 'ilegibles' llega en offsets DEL FICHERO (ya restado el origen de la imagen).
// Devuelve un tramo por cada zona ilegible que toca datos de verdad, con sus segundos.
//
// VACIO SIGNIFICA DOS COSAS DISTINTAS, y por eso hay un tercer parametro. Puede ser que el
// contenedor no de posiciones de byte —"no puedo fecharlo"— o que si las de y ningun tramo
// roto toque datos de video —"el dano cae fuera de las pistas"—, que es informacion buena y
// no una renuncia. Colapsarlas en un vector vacio hacia que la segunda se reportara como la
// primera. 'hubo_posiciones', si se pide, distingue las dos.
std::vector<TramoPerdido> cruzaConTiempo(const std::string& path,
                                         const std::vector<std::pair<off_t, off_t>>& ilegibles,
                                         bool* hubo_posiciones = nullptr);

// Formatea segundos como "3:12.480" — que es como se lee un timecode, no como un double.
std::string comoTiempo(double s);
