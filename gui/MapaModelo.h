#pragma once

#include <QMap>
#include <QString>
#include <QVector>

#include <cstdint>

// v0.5 — EL MODELO DEL MAPA DEL MEDIO.
//
// Paso 2-3 de DISENO-APARIENCIA.md. Convierte lo que midio el clonador —un fichero de
// texto con "<offset> <tamano> <estado>" por linea— en la rejilla de celdas que se pinta.
//
// ES LOGICA PURA A PROPOSITO: ni un QWidget. Asi se puede probar sin pantalla y sin
// ventana, igual que CheckReport, CensusModel y ExtractPlan. Lo que decide esta clase —de
// que color va cada cuadro y cuando lleva muesca— es justo lo que no se puede comprobar
// mirando una captura.
//
// LAS TRES DECISIONES QUE VIVEN AQUI, y por que no son obvias:
//
//  1. LA MUESCA. Una celda con dano DENTRO pero no entera no se pinta roja (exageraria: un
//     disco con dano disperso saldria rojo del todo y el mapa dejaria de decir nada) ni se
//     mezcla proporcionalmente (esconderia 1 MB roto dentro de 18 GB en un rosa invisible,
//     y ese 1 MB puede llevarse un clip entero). Lleva una MUESCA de tamano fijo: dice
//     "aqui dentro hay algo roto" sin pretender decir cuanto. Para saber cuanto, se entra.
//
//  2. EL FONDO DEL ZOOM. El clonador midio con un grano —en el rescate real, bloques de
//     64 KB— y por debajo de eso el mapa NO SABE MAS. Seguir dividiendo produciria cuadros
//     perfectamente creibles y vacios de informacion, que es la familia de fallo que este
//     proyecto lleva 119 trampas persiguiendo. 'bajoElGrano()' lo dice, y quien pinta tiene
//     que avisar en vez de dibujar.
//
//  3. LO QUE EL MAPA NO CUBRE NO ES "SANO". Un tramo del que el clonador no dijo nada no
//     esta leido: esta sin medir. Se marca 'sinDato' y se pinta distinto de "leido bien" —
//     confundirlos es la trampa 93 otra vez: un dato que no se pudo leer no absuelve a
//     nadie.

// Un tramo ilegible del medio, tal y como lo apunto el clonador.
struct TramoMalo {
	qint64 beg = 0;
	qint64 end = 0;
};

// Un clip del censo: donde empieza y donde acaba un video dentro de la imagen.
struct TramoClip {
	qint64 beg = 0;
	qint64 end = 0;
};

// Una celda de la rejilla.
struct CeldaMapa {
	qint64 off = 0;        // donde empieza, en la imagen
	qint64 span = 0;       // cuanto abarca
	bool todoRoto = false; // el tramo ENTERO es ilegible
	bool algoRoto = false; // hay dano dentro, pero no entero -> MUESCA
	bool conVideo = false; // dentro cae el principio de un clip, o parte de uno
	bool sinDato = false;  // el mapa no dice nada de este tramo: NO es lo mismo que sano
	qint64 bytesRotos = 0; // cuantos bytes de la celda son ilegibles, para no recalcularlos
	qint64 bytesSinMedir = 0; // y cuantos no los midio nadie
};

class MapaModelo {
public:
	// Lee el '<imagen>.mapa.txt' que escribe el clonador. Formato por linea:
	//   "<offset> <tamano> <estado>", con '+' leido bien, '-' fallo, '?' pendiente,
	//   'z' salio todo ceros.
	//
	// TODO LO QUE NO SEA '+' CUENTA COMO ILEGIBLE, incluida la 'z'. Esa es la leccion cara
	// del rescate: un disco moribundo devuelve ceros en vez de un error, asi que un tramo
	// que "se leyo bien" y salio vacio no se distingue de uno perdido. Paso de verdad — el
	// primer GB clonado salio a ceros y parecia correcto.
	//
	// Devuelve false si no se pudo leer. NUNCA lanza.
	// 'origenPedido' < 0 = deducirlo del offset mas bajo, igual que hace readDamageMap en el
	// motor. Los offsets del mapa son DEL DISCO y la imagen empieza en otro sitio.
	bool leeMapa(const QString &ruta, qint64 origenPedido = -1);

	// El origen que se aplico: cuanto se resto a cada offset del mapa.
	qint64 origen() const { return origen_; }

	// Los clips del censo, para poder pintar donde hay video. Opcional: sin ellos el mapa
	// sigue diciendo que se leyo y que no.
	void ponClips(const QVector<TramoClip> &clips);

	// El bloque mas fino que midio el clonador. Es el fondo del zoom.
	qint64 grano() const { return grano_; }

	// Lo que abarca el mapa: del primer offset al ultimo. Es el tamano util de la imagen
	// para pintar, y sale del propio mapa en vez de pedirlo aparte.
	qint64 desde() const { return desde_; }
	qint64 hasta() const { return hasta_; }

	bool vacio() const { return tramos_.isEmpty() && desde_ == 0 && hasta_ == 0; }

	// Una celda de este tamano ya no puede decir nada nuevo: el mapa no llega a ese
	// detalle. Quien pinta tiene que avisar, no seguir dividiendo.
	bool bajoElGrano(qint64 spanCelda) const { return grano_ > 0 && spanCelda < grano_; }

	// La rejilla de 'n' celdas que reparte [base, base+span).
	QVector<CeldaMapa> celdas(qint64 base, qint64 span, int n) const;

	// Cuantos clips del censo tocan [beg, end). Es lo que convierte "15 GB por releer" en
	// "15 GB que desbloquean 8 clips", que es la cifra por la que alguien decide si merece
	// la pena volver a conectar un disco moribundo.
	int clipsEn(qint64 beg, qint64 end) const;

	// Cuantos clips tocan un tramo ROTO dentro de [beg, end). Es lo que hay que contar en el
	// plan de relectura: un clip que solapa la marca pero no toca ni un byte ilegible NO se
	// desbloquea releyendo. Medido sobre el caso real: una celda de nivel 0 con 4,3 MB rotos
	// solapaba 1 clip y ninguno tenia un solo byte roto dentro — el pie decia "desbloquean 1
	// clip" cuando releer eso no devuelve un fotograma. Es lo que ya hace plan.cpp.
	int clipsEnRotos(qint64 beg, qint64 end) const;

	// Bytes ilegibles dentro de [beg, end). Busqueda binaria sobre los tramos ordenados.
	qint64 malosEn(qint64 beg, qint64 end) const;

	// Bytes de [beg, end) que NADIE midio. No es lo mismo que sanos: es territorio
	// desconocido, y autorizar una lectura ahi con la etiqueta de "sin riesgo" es prometer
	// algo que el mapa no respalda.
	qint64 sinMedirEn(qint64 beg, qint64 end) const;

	// Cuantos tramos ilegibles se leyeron, y cuantos bytes suman. Para el pie del mapa.
	int tramosMalos() const { return (int)tramos_.size(); }
	qint64 bytesMalos() const { return bytes_malos_; }

private:
	QVector<TramoMalo> tramos_;   // ordenados y con los contiguos fundidos
	QVector<TramoClip> clips_;    // ordenados por comienzo
	qint64 grano_ = 0;
	qint64 origen_ = 0;
	QMap<qint64, int> conteo_;   // tamano de bloque -> cuantas veces, para el grano mas comun
	qint64 desde_ = 0;
	qint64 hasta_ = 0;
	qint64 bytes_malos_ = 0;
	// Los tramos que el mapa SI cubre, para poder distinguir "leido bien" de "sin medir".
	QVector<TramoMalo> cubierto_;
};
