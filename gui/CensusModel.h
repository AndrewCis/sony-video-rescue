#pragma once

#include <QString>
#include <QVector>

// EL CENSO DE UNA IMAGEN, EN UNA SOLA TABLA.
//
// El motor escribe TRES censos con esquemas DISTINTOS, y hasta ahora la interfaz solo sabia
// pintar el de Sony; los otros dos se despachaban con una linea de log ("Censo mp4map:
// 8 grabacion(es)"), asi que quien escaneaba una imagen con material mixto veia el detalle
// de una familia y un numero de las otras dos.
//
//   Sony     <img>.clipmap.json   clips[].idx / first_offset / end_offset / blocks /
//                                 tc_start / tc_end / duration_sec_approx / continuation_of
//   MPEG-TS  <img>.tsmap.json     recordings[].idx / first_offset / end_offset / packets /
//                                 pts_start_90k / duration_sec_approx / continuation_of
//   MP4/MOV  <img>.mp4map.json    clips[].index / off / end / bytes / brand / has_moov /
//                                 truncated / rooted_at_mdat / gap_bytes / note
//
// Esto los normaliza a una fila comun. Lo que NO hace, a proposito: cargar 'block_list'.
// Un censo real trae miles de bloques por clip (el de flashE son 275 KB de JSON) y meterlos
// en la tabla se come la memoria y congela la ventana; si algun dia hace falta el detalle,
// que se lea bajo demanda.
struct CensusRow {
	int index = 0;
	qint64 off = 0;
	qint64 end = 0;
	qint64 bytes = 0;          // lo que declare el censo, o end-off si no lo dice
	QString brand;             // marca del ftyp (solo MP4); vacio en las otras familias
	QString timecode;          // "11:32:56:08 -> 11:33:13:07" (solo Sony); vacio si no hay
	double seconds = 0;        // duracion aproximada, 0 si no se sabe
	// Bloques rtmd (Sony) o paquetes (TS); 0 si no aplica. Va en 64 bits y no en 'int' por
	// una razon medida: una imagen de 643 GB son ~3,4e9 paquetes de 188 B, muy por encima de
	// INT_MAX, y el motor los escribe sin acotar (rsv_ts.cpp). Recortarlos a 2.147.483.647
	// seria AFIRMAR una cifra que nadie midio — justo lo contrario de lo que hace el modulo
	// hermano de esta misma tanda, que ante un numero que no cabe dice "no se sabe".
	qint64 blocks = 0;
	bool has_moov = false;     // solo MP4
	bool truncated = false;
	bool suspicious = false;   // 'rooted_at_mdat' sin alinear: candidato fantasma (trampa 70)
	// Si el offset se pudo leer DE VERDAD. Un 'off' ausente, con texto o fuera del rango
	// exacto de double cae a 0 igual que el clip legitimo que empieza en el byte 0, y esos
	// dos casos no se pueden juzgar igual: sin esto, "no se pudo leer" se convertia en el
	// veredicto "es un fichero de verdad". Tambien decide QUE se dice en status(): marcarlo
	// sospechoso es correcto, pero decir "sin alinear" seria afirmar algo sobre una
	// alineacion que nadie pudo mirar.
	bool off_known = true;
	int continuation_of = -1;  // -1 = no es continuacion de otro
	QString note;

	// Frase corta para la columna de estado. La regla vive aqui y no en el widget para que
	// sea la misma en la tabla, en el resumen y en cualquier otro sitio que la necesite.
	QString status() const;
};

enum class CensusFamily { Unknown, Sony, MpegTs, Mp4 };

struct Census {
	CensusFamily family = CensusFamily::Unknown;
	QString image;             // ruta declarada dentro del censo
	qint64 image_bytes = 0;
	QVector<CensusRow> rows;
	QString error;             // vacio si se leyo bien

	bool ok() const { return error.isEmpty() && family != CensusFamily::Unknown; }
	QString familyName() const;
};

// La familia se deduce del CONTENIDO, no de la extension: un fichero puede llamarse como
// sea, pero solo el censo de Sony tiene "clips[].idx" con timecode, solo el de TS tiene
// "recordings", y solo el generico tiene "clips[].index" con "brand".
Census readCensus(const QString& json_path);

// Atajo: dada la imagen, busca los tres sidecars que existan al lado.
QVector<Census> readAllCensuses(const QString& image_path);
