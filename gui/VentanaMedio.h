#pragma once

#include <QMainWindow>
#include <QWidget>

#include "Ajustes.h"
#include "MapaModelo.h"
#include "Marcas.h"
#include "Zoom.h"

class PanelDividido;
class QHBoxLayout;
class QLabel;
class QResizeEvent;
class QPlainTextEdit;
class QPushButton;

// v0.5 — LA VENTANA DEL MEDIO (pasos 2-5 de DISENO-APARIENCIA.md).
//
// El mapa del disco, el zoom recursivo y la lupa, separados de los bytes por el divisor.
// Va en una VENTANA APARTE, no dentro de la principal, y eso no es pereza:
//
//   - La ventana principal es un formulario (modo, rutas, opciones, log). Esto es un
//     lienzo. Meterlo dentro cambiaria el diseno de la unica pantalla que ya funciona.
//   - La regla de esta interfaz desde v0.4 es que los cambios no muevan lo que ya esta
//     colocado, porque quien la programa no puede verla.
//   - Y el banco de comandos sigue saliendo identico: esta ventana no genera comandos.
//
// UNA DESVIACION CONSCIENTE DEL BOCETO: en la maqueta la lupa flotaba sobre el mapa,
// siguiendo al cursor. Aqui vive en el panel de la derecha. El motivo es el divisor: con
// el puesto ya HAY un panel al lado, y una lupa flotante encima taparia justo el mapa que
// se esta mirando para ensenar lo que el panel ya podria ensenar sin tapar nada. Los tres
// aumentos —zona, estructura, bytes— son los mismos.

class MapaWidget : public QWidget {
	Q_OBJECT

public:
	explicit MapaWidget(QWidget *parent = nullptr);

	void ponModelo(MapaModelo *m);
	void ponVista(qint64 base, qint64 span);
	void ponColumnas(int n);
	void ponLado(int px);
	void ponMarcarVideo(bool si);
	// Las marcas se PINTAN aqui pero no viven aqui: el mapa dibuja, la ventana decide.
	void ponMarcas(const Marcas *ms);
	int columnas() const { return columnas_; }

	qint64 base() const { return base_; }
	qint64 span() const { return span_; }
	qint64 porCelda() const;

signals:
	void celdaPulsada(qint64 off, qint64 span);
	// Al pasar por encima, para que la lupa siga al cursor sin tener que pulsar.
	void celdaMirada(qint64 off, qint64 span);
	// Cambio el tamano: cambia cuantos cuadros caben, y con ello lo que vale cada uno.
	void geometriaCambio();

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void leaveEvent(QEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	QSize minimumSizeHint() const override;

private:
	void geometria(int *cols, int *filas, int *lado) const;
	int celdaEn(const QPoint &p) const;

	MapaModelo *modelo_ = nullptr;
	qint64 base_ = 0;
	qint64 span_ = 0;
	int columnas_ = 0;
	int ladoPedido_ = 9;
	bool marcarVideo_ = true;
	const Marcas *marcas_ = nullptr;
	int hover_ = -1;
	QVector<CeldaMapa> celdas_;
};

class VentanaMedio : public QMainWindow {
	Q_OBJECT

public:
	explicit VentanaMedio(QWidget *parent = nullptr);

	bool abre(const QString &rutaImagen);

private slots:
	void ponAtajo(int pct);
	void gira();
	void pulsaCelda(qint64 off, qint64 span);
	void miraCelda(qint64 off, qint64 span);
	void ponAumento(int x);
	void abreApariencia();
	void exportaPlan();
	void limpiaMarcas();

private:
	void refrescaMiga();
	void refrescaPie();
	// EL PERMISO SE PIDE POR UN GESTO, NO EN UN REFRESCO.
	//
	// Esta funcion la llaman el constructor, abre(), aplicaAjustes() y el paso del raton.
	// Ninguno de esos es "quiero leer el disco". Con el permiso puesto aqui dentro sin
	// distinguir, ABRIR LA VENTANA disparaba el dialogo modal antes de que el usuario
	// tocara nada — y colgaba el banco del retrato, que fue como se vio.
	// Solo pasan 'true' pulsar un aumento y pulsar una celda: los dos gestos que SI piden
	// leer. Sin gesto, la lupa cuenta lo que ya sabe el mapa y no toca el disco.
	void refrescaLupa(bool porGesto = false);
	// Carga el censo de clips que deja '-mp4-carve' junto a la imagen, si esta.
	void cargaCenso(const QString &rutaImagen);
	void vaA(int nivel);
	// Lee de verdad de la imagen. Devuelve vacio si no se pudo. NUNCA lee sin haber
	// pasado antes por 'permiteLeer'.
	// 'seAbrio' distingue "no pude abrir la imagen" (fallo nuestro) de "el disco no dio
	// nada" (dato que confirma el mapa). Sin ese matiz los dos salian con el mismo texto.
	QByteArray lee(qint64 off, int cuanto, bool *seAbrio = nullptr);
	// Pregunta si se puede leer, con el coste delante. Devuelve false si dicen que no.
	bool permiteLeer(qint64 off, qint64 span);

	void aplicaAjustes();

	MapaModelo modelo_;
	Marcas marcas_;
	AjustesApariencia ajustes_;
	RutaZoom ruta_;
	PanelDividido *divisor_ = nullptr;
	MapaWidget *mapa_ = nullptr;
	QPlainTextEdit *panel_ = nullptr;
	QLabel *pie_ = nullptr;
	QLabel *planLabel_ = nullptr;
	QPushButton *btnExporta_ = nullptr;
	QPushButton *btnLimpia_ = nullptr;
	QLabel *tituloLupa_ = nullptr;
	// Para poder OBEDECER el ajuste "lupa disponible": sin guardar los botones no habia
	// forma de esconderlos y el ajuste se quedaba en adorno.
	QLabel *etiqLupa_ = nullptr;
	QVector<QPushButton *> botonesLupa_;
	QHBoxLayout *migaLayout_ = nullptr;
	QVector<QPushButton *> migaBotones_;
	QString imagen_;

	int aumento_ = 3;              // x1 zona · x2 estructura · x3 bytes
	qint64 lupaOff_ = -1;
	qint64 lupaSpan_ = 0;
	// "No volver a preguntar" vale SOLO para zonas sanas. Es deliberadamente estrecho:
	// bajar veinte veces por sitios sanos y que pregunte veinte veces es tortura; que deje
	// de avisar cuando vas a forzar el disco es otra cosa. La zona rota pregunta siempre.
	bool sinPreguntarSanas_ = false;
};
