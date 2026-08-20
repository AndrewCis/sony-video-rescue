#pragma once

#include <QSplitter>

class QShowEvent;

// v0.5 — EL DIVISOR (paso 2 de DISENO-APARIENCIA.md).
//
// La idea que lo justifica, y que salio de mirar las cuatro maquetas juntas: las cuatro
// disposiciones que se habian dibujado NO eran cuatro cosas distintas. Eran la misma
// pantalla con el divisor en otro sitio:
//
//   reparto 40 %, horizontal  -> "Vinculado": mapa arriba, bytes abajo
//   reparto ~20 %, vertical   -> "Minimapa" : bytes anchos, mapa en tira lateral
//   reparto 0 %               -> solo bytes
//   reparto 100 %             -> solo mapa
//   girar entre 0 y 100       -> el conmutador de pestanas
//
// Asi que un solo mecanismo cubre las cuatro, y de paso borra media pantalla de
// preferencias: no hay que preguntarle a nadie que disposicion quiere.
//
// QSplitter ya sabe arrastrar. Lo que anade esta clase es lo que faltaba para que eso sea
// una DISPOSICION y no un detalle de la ventana: reparto en porcentaje (los pixeles no
// sobreviven a redimensionar la ventana), giro, colapso a los extremos, y que se recuerde.
//
// EL RIESGO, dicho donde se ve: un divisor que nadie arrastra es una funcion que no
// existe. Por eso el agarre se pinta ancho y marcado en vez de la linea fina de serie —
// y por eso hay atajos, para que se pueda llegar a las cuatro posiciones sin descubrir
// que se arrastra.

class PanelDividido : public QSplitter {
	Q_OBJECT

public:
	// 'clave' es donde se guarda el estado. Vacia = no se recuerda (util en los bancos).
	explicit PanelDividido(const QString &clave = QString(), QWidget *parent = nullptr);

	// El primer panel es SIEMPRE el mapa y el segundo los bytes, en las dos orientaciones.
	// Al girar no se intercambian: si lo hicieran, girar cambiaria ademas QUE hay a cada
	// lado y el usuario perderia el sitio.
	void ponPaneles(QWidget *mapa, QWidget *bytes);

	// Que porcentaje del espacio se lleva el MAPA. 0 = solo bytes, 100 = solo mapa.
	int reparto() const;
	void ponReparto(int pct);

	// Horizontal = el mapa ARRIBA (los paneles se apilan). Vertical = el mapa al lado.
	// Ojo con el nombre: describe el DIVISOR, no la direccion en que se apilan los
	// paneles, que es justo al reves de lo que Qt llama 'orientation'.
	bool esHorizontal() const { return orientation() == Qt::Vertical; }
	void ponHorizontal(bool si);
	void gira() { ponHorizontal(!esHorizontal()); }

	// Los atajos de §3.2: 0 / 25 / 40 / 60 / 100.
	static QVector<int> atajos();

	// Guarda y recupera reparto y orientacion. Sin clave, no hacen nada.
	void guarda() const;
	void recupera();

signals:
	// Se emite al cambiar el reparto o la orientacion, ya sea a mano o arrastrando.
	void disposicionCambio();

protected:
	void showEvent(QShowEvent *e) override;

private:
	void aplicaReparto(int pct);

	QString clave_;
	int reparto_ = 40;
	// El reparto se pidio sin geometria y hay que rehacerlo al mostrar.
	bool pendiente_ = false;
};
