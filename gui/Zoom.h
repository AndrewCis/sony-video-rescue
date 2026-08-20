#pragma once

#include <QString>
#include <QVector>

#include "MapaModelo.h"

// v0.5 — EL ZOOM RECURSIVO Y EL COSTE DE LEER (pasos 4-5 de DISENO-APARIENCIA.md).
//
// Logica pura, sin un solo QWidget, por el mismo motivo que MapaModelo: lo que decide aqui
// —hasta donde se puede bajar, y cuanto cuesta bajar un nivel mas— es justo lo que no se
// puede comprobar mirando una captura.

// --- la ruta -------------------------------------------------------------------------
//
// Bajar un nivel es quedarse con un tramo de lo que se estaba mirando. La ruta guarda esa
// pila para poder VOLVER, y esa vuelta es la mitad de la funcion: un zoom del que no se
// sale deja al usuario perdido dentro de 599 GB sin saber donde esta.

struct PasoRuta {
	qint64 base = 0;
	qint64 span = 0;
};

class RutaZoom {
public:
	// El nivel 0: todo lo que abarca el mapa.
	void arranca(qint64 base, qint64 span);
	// Bajar a un tramo. Se ignora si cae fuera de lo que se esta mirando — un salto a un
	// sitio que no esta dentro no es "bajar", es teletransportarse, y romperia la vuelta.
	bool baja(qint64 base, qint64 span);
	// Volver a un nivel concreto de la miga (0 = el de arriba del todo).
	void vuelveA(int nivel);
	void sube();   // un nivel

	int nivel() const { return (int)pila_.size() - 1; }
	bool enLaCima() const { return pila_.size() <= 1; }
	PasoRuta actual() const;
	const QVector<PasoRuta> &pila() const { return pila_; }

private:
	QVector<PasoRuta> pila_;
};

// --- el coste de leer ----------------------------------------------------------------
//
// LA DECISION QUE ENCIERRA ESTA ESTRUCTURA, y que es la razon de que exista: los mismos
// bytes NO cuestan lo mismo. Leer 16 KB de una zona que se clono bien son milisegundos;
// leer los mismos 16 KB de una zona que YA FALLO obliga al disco a reintentar sobre los
// sectores que no pudo dar, y eso es lo que mas lo desgasta.
//
// El numero que de verdad decide es el TIEMPO, no el tamano. Sale de una medida real: los
// eventos de bloque defectuoso del disco P: durante el rescate salian uno cada TRES
// SEGUNDOS, o sea que cada bloque que el disco no puede dar cuesta segundos de reintentos
// antes de rendirse. Un tamano en KB no dice nada de eso, y ensenar solo el tamano haria
// que las dos lecturas parecieran iguales.

struct CosteLectura {
	qint64 bytes = 0;        // cuanto se leeria
	qint64 bytesRotos = 0;   // cuantos de esos el mapa da por ilegibles
	int bloquesRotos = 0;    // en cuantos bloques del mapa, que es lo que cuesta tiempo
	int segundos = 0;        // estimacion; ver la nota de abajo
	bool zonaRota = false;   // hay algo roto ahi dentro
	qint64 sinMedir = 0;     // bytes de los que el mapa no dice nada
	bool estimado = true;    // SIEMPRE true: esto es una estimacion y se dice
};

// Cuanto costaria leer [off, off+span) segun lo que el mapa sepa de esa zona.
//
// La estimacion es deliberadamente TOSCA y se anuncia como tal. No se trata de acertar los
// segundos: se trata de que quien va a pulsar sepa si esta pidiendo algo instantaneo o algo
// que va a tener el disco reintentando varios minutos sobre su peor zona.
CosteLectura calculaCoste(const MapaModelo &m, qint64 off, qint64 span);

// El texto del tiempo, redondeado a algo que se pueda leer de un vistazo.
QString textoTiempo(const CosteLectura &c);
// "sin riesgo" / "lo fuerza".
QString textoRiesgo(const CosteLectura &c);
