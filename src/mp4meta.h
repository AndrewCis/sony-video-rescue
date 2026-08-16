#ifndef MP4META_H
#define MP4META_H

#include <string>
#include <utility>
#include <vector>

#include "common.h"

class FileRead;

// v0.3 Pieza D: lectura LIGERA de metadatos de un MP4/MOV que todavia vive dentro de
// una imagen de disco.
//
// Por que no reutilizar Mp4::parseOk(): ese camino abre el fichero con
// avformat_open_input() POR RUTA, asi que exige extraerlo antes. Para poner nombre a
// 1015 clips habria que extraer -> mirar -> renombrar, con un segundo paso sobre 538 GB.
// Aqui se lee SOLO el 'moov' directamente de la imagen (unos cientos de KB por clip),
// se decide el nombre, y se extrae ya al fichero definitivo. Una sola pasada.
//
// Es un recorrido de boxes a mano, sin libavformat: tiene que sobrevivir a ficheros
// rotos, y ahi un parser estricto aborta donde este solo devuelve lo que encontro.
struct MediaMeta {
	bool has_moov = false;
	std::string brand;          // major_brand del ftyp ("qt  ", "XAVC", "mp42", "crx "...)

	// Fecha de grabacion. OJO: casi todas las camaras escriben aqui su RELOJ LOCAL,
	// no UTC, aunque el estandar diga otra cosa. Por eso se formatea tal cual se leyo
	// (con gmtime, que no aplica el huso de esta maquina): el nombre acaba llevando la
	// hora que marcaba la camara, que es la que el dueno recuerda.
	std::string when;           // "AAAA-MM-DD_HH-MM-SS", vacio si no se pudo saber
	std::string when_src;       // de donde salio: "mvhd", "(c)day", "quicktime.creationdate"

	std::string make, model, software;
	int width = 0, height = 0;
	double fps = 0;
	double seconds = 0;
	std::string vcodec, acodec;  // fourcc del stsd ("hvc1", "avc1", "mp4a", "twos"...)
	int video_samples = 0;
	bool is_still = false;       // foto (p.ej. CR3 de Canon): pista de imagen con 1 muestra

	// Donde estan los DATOS DE VERDAD, en offsets relativos al principio del fichero.
	// Sale de cruzar stco/co64 (donde empieza cada trozo) con stsc/stsz (cuanto ocupa).
	//
	// Por que hace falta: un MP4 de camara no es solido. El 'mdat' se sobredimensiona
	// mientras se graba y el sobrante queda A CERO, y entre trozos hay huecos. Si se
	// mide el dano sobre el rango entero del fichero, esos ceros de relleno cuentan
	// como bytes ilegibles y un video perfectamente sano sale marcado como danado
	// (visto en un caso real: el 'moov' empezaba justo detras de 3 MB de ceros, y
	// esos 3 MB se estaban contando como agujero). Cruzando con esta lista solo cuenta
	// lo que alguna muestra reclama de verdad.
	std::vector<std::pair<off_t, off_t>> payload;   // ordenados y sin solapes
	off_t payload_bytes = 0;
	bool payload_known = false;   // false => no se pudieron leer las tablas; medir sobre todo el rango

	// Tabla de muestras de la pista de VIDEO, muestra a muestra. Solo se rellena si se
	// pide (readMediaMeta(..., true)); por defecto no, porque para poner nombre a 1015
	// clips no hace falta y una grabacion larga son decenas de miles de filas.
	//
	// Para que sirve: es la VERDAD CONOCIDA con la que se contrasta el segmentador de
	// NALs (v0.4 paso 9). Un segmentador que dice "aqui empieza un fotograma" solo vale
	// si sobre un fichero sano acierta los mismos offsets y los mismos tamanos que
	// declara su propio 'moov' — identicos, no parecidos.
	struct SampleRow {
		off_t off = 0;
		uint32_t size = 0;
	};
	std::vector<SampleRow> vsamples;
	std::vector<uint32_t> vkeyframes;   // indices 0-based de las muestras del 'stss'
	bool vsamples_known = false;

	// Prefijo de longitud de los NALs declarado en el 'avcC' (lengthSizeMinusOne + 1).
	// 0 = no se pudo leer. Casi siempre 4, pero el estandar permite 1, 2 y 4 y el
	// codigo clasico lo tenia FIJO a 4 sin leerlo nunca (avc-config.cpp salta ese byte).
	int nal_length_size = 0;

	// El PRIMER SPS del 'avcC', crudo y entero (empezando por su cabecera de NAL, 0x67).
	// Vacio si no se pudo leer. Se rellena solo con want_samples, como nal_length_size.
	//
	// Para que hace falta: sin SPS no se puede leer la cabecera de un slice, y sin leer
	// la cabecera de un slice no hay forma de saber si dos NALs de imagen seguidos son
	// DOS FOTOGRAMAS o DOS TROZOS DEL MISMO. El segmentador corria con la regla degradada
	// "1 NAL VCL = 1 fotograma", exacta en las camaras de un slice por imagen (Canon 70D)
	// y equivocada por CUATRO en las que usan varios: medido sobre un Sony 1080p real,
	// 6.240 unidades donde su propio indice declaraba 1.560.
	//
	// Sale del propio fichero a proposito. Con el SPS de OTRA camara la cabecera del
	// slice se lee mal, y eso corta peor que la regla degradada.
	std::vector<uchar> sps_nal;

	// Etiqueta corta de camara para el nombre: modelo real si se conoce, si no la marca
	// del ftyp traducida ("XAVC" -> "Sony").
	std::string cameraLabel() const;
	// Extension segun lo que ES: ".MOV", ".CR3", ".MP4"...
	std::string extension() const;
};

// Lee los metadatos del fichero que ocupa [beg, end) dentro de la imagen ya abierta.
// Nunca lanza: si no encuentra nada devuelve la ficha vacia.
//
// 'want_samples' pide ademas la tabla de muestras de video y el 'avcC' (ver MediaMeta).
// Va apagado por defecto a proposito: es lo que consume memoria en un carving grande.
MediaMeta readMediaMeta(FileRead& img, off_t beg, off_t end, bool want_samples = false);

#endif // MP4META_H
