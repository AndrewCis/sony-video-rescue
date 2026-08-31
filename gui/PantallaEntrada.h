#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

// v0.6 — LA PANTALLA DE ENTRADA (paso 1 de §9 de DISENO-APARIENCIA.md).
//
// POR QUE EXISTE. Juan abrio la aplicacion y dijo: "se ve terrible, solo negro". Una mitad
// de eso era color mal cableado (trampa 145, ya arreglada). La otra mitad es esta: la
// primera pantalla enseñaba seis cajas, veinte controles, un desplegable de once modos y
// dos paneles de log vacios ocupando media pantalla. Correcto para quien la conoce,
// ilegible como primera impresion.
//
// LA IDEA, que salio de dibujar tres direcciones y quedarse con una mezcla: aqui solo se
// decide POR DONDE se entra, y las tres puertas se nombran por el PROBLEMA de quien llega,
// no por la tecnica que usa el programa. Los once modos siguen existiendo — viven detras,
// preseleccionados por la deteccion automatica que el motor ya sabe hacer.
//
// LO QUE ESTA CLASE NO HACE, y es deliberado: no elige modo, no toca ficheros, no sabe nada
// del motor. Solo dice que puerta se abrio. Quien decide que significa eso es MainWindow,
// que es quien ya tiene la logica — meterla aqui habria sido mover el problema de sitio.

class PantallaEntrada : public QWidget {
	Q_OBJECT

public:
	// Las tres puertas. El orden importa: la primera es la que resuelve el caso comun y va
	// marcada como tal.
	enum class Puerta { Video, Carpeta, Imagen };

	explicit PantallaEntrada(QWidget *parent = nullptr);

	// La linea del pie con lo ultimo que se hizo. Vacia = no se enseña nada, que es lo
	// correcto la primera vez que alguien abre el programa.
	void ponUltimoTrabajo(const QString &texto);

	// El estado del motor, para el pie: "Listo · motor v93 · FFmpeg 6.0".
	void ponEstado(const QString &texto, bool bien);

signals:
	void puertaElegida(PantallaEntrada::Puerta cual);
	// El enlace de "Modo avanzado": lleva directo a la pantalla densa de siempre, para
	// quien sabe lo que quiere y no necesita que le pregunten.
	void modoAvanzado();

protected:
	// Los colores se piden a la piel APLICADA en cada repintado, no se guardan al construir:
	// es la trampa 120, que ya costo una vez un panel claro dentro de una ventana oscura.
	void paintEvent(QPaintEvent *e) override;

private:
	QLabel *estado_ = nullptr;
	QLabel *ultimo_ = nullptr;
	QLabel *avanzado_ = nullptr;
};
