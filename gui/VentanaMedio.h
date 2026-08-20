#pragma once

#include <QMainWindow>
#include <QWidget>

#include "MapaModelo.h"

class PanelDividido;
class QLabel;
class QPlainTextEdit;

// v0.5 — LA VENTANA DEL MEDIO (pasos 2-3 de DISENO-APARIENCIA.md).
//
// El mapa del disco y el visor de bytes, separados por el divisor. Va en una VENTANA
// APARTE, no dentro de la principal, y eso no es pereza:
//
//   - La ventana principal es un formulario (modo, rutas, opciones, log). Esto es un
//     lienzo. Meterlo dentro cambiaria el diseno de la unica pantalla que ya funciona.
//   - La regla de esta interfaz desde v0.4 es que los cambios no muevan lo que ya esta
//     colocado, porque quien la programa no puede verla.
//   - Y el banco de comandos sigue saliendo identico: esta ventana no genera comandos.
//
// Se abre desde el menu Ver. Cuando la superficie este asentada se decidira si se integra
// en la principal o se queda como una segunda ventana — que para una herramienta forense,
// donde se mira el mapa mientras corre una reparacion, puede ser lo correcto.

// El mapa: una rejilla de celdas pintada a mano. Es un QWidget propio y no una tabla
// porque lo que hace falta es un lienzo con miles de cuadros, y una vista de modelo
// gastaria mas en gestionar celdas que en pintarlas.
class MapaWidget : public QWidget {
	Q_OBJECT

public:
	explicit MapaWidget(QWidget *parent = nullptr);

	void ponModelo(MapaModelo *m);
	// El tramo que se esta mirando. Con span 0 se mira todo lo que cubre el mapa.
	void ponVista(qint64 base, qint64 span);
	// Cuantas columnas. 0 = ajustar al ancho, que es el defecto del documento.
	void ponColumnas(int n);
	int columnas() const { return columnas_; }

	qint64 base() const { return base_; }
	qint64 span() const { return span_; }
	// Lo que abarca UNA celda con la rejilla actual. Es lo que se compara con el grano.
	qint64 porCelda() const;

signals:
	// Una celda pulsada, con su offset y su tamano.
	void celdaPulsada(qint64 off, qint64 span);

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	QSize minimumSizeHint() const override;

private:
	// La rejilla que cabe ahora mismo: columnas, filas y el lado de la celda.
	void geometria(int *cols, int *filas, int *lado) const;
	int celdaEn(const QPoint &p) const;

	MapaModelo *modelo_ = nullptr;
	qint64 base_ = 0;
	qint64 span_ = 0;
	int columnas_ = 0;     // 0 = ajustar
	int ladoPedido_ = 9;   // "medio" del documento
	QVector<CeldaMapa> celdas_;
};

class VentanaMedio : public QMainWindow {
	Q_OBJECT

public:
	explicit VentanaMedio(QWidget *parent = nullptr);

	// Carga el mapa del clonado de una imagen. Devuelve false si no se pudo leer.
	bool abre(const QString &rutaImagen);

private slots:
	void ponAtajo(int pct);
	void gira();
	void miraCelda(qint64 off, qint64 span);

private:
	void refrescaPie();

	MapaModelo modelo_;
	PanelDividido *divisor_ = nullptr;
	MapaWidget *mapa_ = nullptr;
	QPlainTextEdit *bytes_ = nullptr;
	QLabel *pie_ = nullptr;
	QString imagen_;
};
