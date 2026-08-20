#pragma once

#include <QString>
#include <QVector>

#include "MapaModelo.h"

// v0.5 — LAS MARCAS FIJADAS (paso 7 de DISENO-APARIENCIA.md).
//
// Fijar hasta N sitios del mapa para poder compararlos sin ir y volver. Pero lo que de
// verdad justifica esta funcion no es comparar:
//
//   LAS MARCAS SON EL PLAN DE RELECTURA.
//
// Cada marca puesta sobre una zona ilegible se suma y produce "15 GB por releer en 2 zonas,
// que desbloquean 8 clips" — que es exactamente lo que '-recovery-plan' ya calcula hoy en
// consola (src/plan.cpp). El dibujo y el comando son la misma cosa, y este es el unico
// punto de toda la interfaz nueva donde se enchufa con motor que ya existe.
//
// Logica pura, sin QWidget: lo que decide aqui —cuando una marca sustituye a otra, y que
// suma el plan— es justo lo que no se puede comprobar mirando una captura.

struct Marca {
	qint64 off = 0;
	qint64 span = 0;
	// El numero que se pinta en el cuadro. Es la POSICION en la lista, o sea que al quitar
	// una las de detras se renumeran. Es lo correcto: los numeros son "primera, segunda,
	// tercera", no identificadores — nadie se refiere a "la marca 4" cuando solo hay tres.
	int numero = 0;
};

// El resumen que sale del conjunto de marcas. Es el plan de relectura, dibujado.
struct PlanRelectura {
	int zonas = 0;         // cuantas marcas caen sobre algo ilegible
	qint64 bytes = 0;      // cuanto habria que releer en total
	int clips = 0;         // cuantos videos hay dentro de esas zonas
	bool hayAlgo() const { return zonas > 0; }
};

class Marcas {
public:
	// El maximo. Por debajo de 1 no tiene sentido; por encima de 12 el mapa se llena de
	// numeros y deja de distinguirse nada, que era el riesgo anotado en el documento.
	void ponMaximo(int n);
	int maximo() const { return maximo_; }

	// Que hacer al llegar al maximo: descartar la mas vieja (por defecto) o no aceptar
	// mas. Se separa porque son dos formas de trabajar distintas — quien va barriendo el
	// disco quiere las tres ultimas, y quien esta comparando dos zonas concretas no quiere
	// que se le caiga una sin avisar.
	void ponDescartarLaVieja(bool si) { descartar_ = si; }
	bool descartaLaVieja() const { return descartar_; }

	// Pone si no esta, quita si esta. Devuelve true si al terminar hay marca ahi.
	//
	// El offset identifica la marca: dos marcas en el mismo sitio son la misma. Sin esa
	// regla, pulsar dos veces el mismo cuadro pone dos numeros encima del otro.
	bool alterna(qint64 off, qint64 span);

	void quita(qint64 off);
	void limpia();

	bool contiene(qint64 off) const;
	// 0 si no hay marca ahi. Los numeros empiezan en 1: el 0 es "ninguna", y usarlo como
	// indice valido seria pedir un fallo de los que no dan error.
	// Con 'span' se distingue la marca de un nivel de la del siguiente: el primer cuadro de
	// cada nivel comparte offset con el cuadro por el que se bajo.
	int numeroDe(qint64 off, qint64 span = 0) const;

	int cuantas() const { return (int)lista_.size(); }
	bool llena() const { return (int)lista_.size() >= maximo_; }
	const QVector<Marca> &lista() const { return lista_; }

	// Lo que habria que releer, contando solo las marcas que caen sobre algo ilegible.
	PlanRelectura plan(const MapaModelo &m) const;

	// El plan en texto, para guardarlo o pegarlo en un correo. Sale con los offsets y los
	// tamanos, que es lo que hace falta para volver a leer esas zonas — no un resumen
	// bonito del que luego no se puede hacer nada.
	QString planComoTexto(const MapaModelo &m, const QString &imagen) const;

private:
	void renumera();

	QVector<Marca> lista_;
	int maximo_ = 3;
	bool descartar_ = true;
};
