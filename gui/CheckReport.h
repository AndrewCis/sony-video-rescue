#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// LA AUTOCOMPROBACION, SACADA DEL LOG.
//
// Desde v0.3c el motor se comprueba a si mismo despues de cada reparacion y lo dice en el
// log. El problema es que lo dice EN EL LOG, y el hilo comun de todo lo que salio mal en el
// rescate real fue justamente ese: la informacion estaba delante y nadie la miraba. Un clip
// se recupero al 6 % y el numero paso desapercibido; otro salio gris y hubo que abrirlo en
// VLC para enterarse.
//
// Esto convierte esas lineas en datos, para que la interfaz pueda enseñarlas como un
// resultado y no como texto que hay que leer.
//
// FORMATO EXACTO que emite el motor (src/profile.cpp, printRepairCheck):
//
//   Info: comprobacion: 459 fotogramas de ~454 que habia; decodificados 60+ (muestra), errores 0
//   Info: el resultado abre y decodifica limpio
//
//   Info: comprobacion: 111 fotogramas (no se pudo estimar cuantos habia); decodificados 60+ (muestra), errores 0
//   Warning: AVISO: solo se recuperaron 111 de ~1865 fotogramas que habia
//   Warning:   que probar: ... o '-rsv-carve' si el fichero perdio el indice
//
// Detalles que importan y que cuestan un rato descubrir:
//  - En CARVING no hay "de ~N que habia" a proposito: el fichero roto es un trozo de una
//    imagen y su tamano no dice nada de ese clip. El lector NO debe inventarse el
//    denominador; 'expected' se queda en -1 y quien pinte esto tiene que saber pintarlo.
//  - El "+" de "60+" significa que se corto la muestra, no que sean 60 exactos.
//  - Una reparacion puede producir VARIAS salidas (el carving escribe un fichero por clip),
//    asi que del log salen N informes, no uno.
//  - Los prefijos son "Info: " y "Warning: " (src/common.h).
struct CheckReport {
	int frames = -1;          // fotogramas que declara el resultado
	int expected = -1;        // los que habia; -1 = no se pudo estimar (o es carving)
	int decoded = -1;         // fotogramas decodificados en la muestra
	bool decoded_capped = false;   // salia con '+': la muestra se corto
	int errors = -1;
	bool ok = false;          // "abre y decodifica limpio"
	QString warning;          // el texto del AVISO, sin el prefijo
	QStringList hints;        // las lineas "que probar:"

	bool isEmpty() const { return frames < 0 && decoded < 0 && warning.isEmpty(); }
	// verde / ambar / rojo, para que quien pinte no tenga que decidir la regla
	enum Level { Good, Warn, Bad };
	Level level() const;
};

// Extrae TODOS los informes que haya en un log completo, en orden de aparicion.
// Nunca lanza. Un log sin comprobaciones devuelve una lista vacia — que es informacion:
// significa que el motor no informo, y eso hay que decirlo en vez de callar (si la frase de
// profile.cpp cambia, esto deja de encontrar nada y nadie se entera).
QVector<CheckReport> parseCheckReports(const QString& log);
