#pragma once

#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;

// v0.7 — LA PANTALLA DE ENTRADA (paso 1 de §9 de DISENO-APARIENCIA.md).
//
// POR QUE EXISTE. Juan abrio la aplicacion y dijo: "se ve terrible, solo negro". Una mitad
// de eso era color mal cableado (trampa 145, ya arreglada). La otra mitad es esta: la
// primera pantalla enseñaba seis cajas, veinte controles, un desplegable de once modos y
// dos paneles de log vacios ocupando media pantalla. Correcto para quien la conoce,
// ilegible como primera impresion.
//
// LA IDEA, que salio de dibujar tres direcciones y quedarse con una mezcla: aqui solo se
// decide POR DONDE se entra, y las tres puertas se nombran por el PROBLEMA de quien llega,
// no por la tecnica que usa el programa.
//
// LO QUE CAMBIA EN v0.7. La v0.6 mandaba SIEMPRE al modo que la deteccion automatica
// eligiera, asi que desde aqui solo se podia reparar: los otros diez modos exigian saltar
// al modo avanzado y buscarlos en un desplegable. Once modos escondidos detras de tres
// botones es una pantalla bonita que no sirve.
//
// Ahora cada puerta lleva DENTRO lo que se puede hacer con ese material, y la puerta
// abierta enseña su lista. Se eligio entre tres direcciones dibujadas (seis puertas /
// puertas + fila de acciones / opciones dentro de cada puerta) y esta es la que Juan
// eligio. La forma es parte de la decision y esta escrita en el .cpp, porque una version
// posterior ya la perdio una vez: las puertas CERRADAS son mas bajas y NO llevan boton.
//
// LO QUE ESTA CLASE SIGUE SIN HACER, y es deliberado: no toca ficheros y no sabe nada del
// motor. Dice que puerta se abrio y con que numero de modo — el mismo indice del
// desplegable de siempre, que es el contrato que ya existia. Quien decide que significa
// eso es MainWindow, que es quien ya tiene la logica.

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

	// --- para el banco, y para poder llegar a una puerta desde fuera --------------------
	//
	// Sin esto el banco solo puede comprobar el estado INICIAL, que es la trampa 131: se
	// dieron por buenas dos pantallas mirando como arrancaban y ninguna se probo nunca
	// despues de tocarla.
	void abrePuerta(Puerta cual);
	Puerta puertaAbierta() const { return abierta_; }
	void eligeOpcion(int i);
	int opcionElegida() const { return elegida_; }

	// Cuantas cosas ofrece una puerta, y que modo del motor es cada una. La cuenta que se
	// enseña en las tarjetas cerradas sale de aqui y no de un numero escrito a mano: en el
	// boceto ese numero se quedo desfasado dos veces seguidas.
	static int cuantasOpciones(Puerta cual);
	static int modoDeOpcion(Puerta cual, int i);

signals:
	// El modo es el indice del desplegable de MainWindow (MainWindow::Mode), que es el
	// contrato que ya existia entre esta ventana y el motor.
	void puertaElegida(PantallaEntrada::Puerta cual, int modo);
	// El enlace de "Modo avanzado": lleva directo a la pantalla densa de siempre, para
	// quien sabe lo que quiere y no necesita que le pregunten.
	void modoAvanzado();

protected:
	// Los colores se piden a la piel APLICADA en cada repintado, no se guardan al construir:
	// es la trampa 120, que ya costo una vez un panel claro dentro de una ventana oscura.
	void paintEvent(QPaintEvent *e) override;

	// Las tarjetas cerradas y las lineas de la lista se pulsan. Van por filtro y no por una
	// clase QObject nueva: son diez widgets tontos que solo tienen que avisar de un clic, y
	// una clase con moc para eso es mas maquinaria que problema.
	bool eventFilter(QObject *obj, QEvent *e) override;

private:
	void rehazFila();   // reconstruye las tres tarjetas con la piel y el estado de ahora

	QLabel *estado_ = nullptr;
	QLabel *ultimo_ = nullptr;
	QLabel *avanzado_ = nullptr;
	class QHBoxLayout *fila_ = nullptr;

	// ARRANCA CON LA PRIMERA ABIERTA. Era una pregunta abierta del boceto —donde la abierta
	// era la del disco, solo para enseñar que la abierta no tiene por que ser la primera— y
	// se decide asi: la tarjeta que lleva la marca "LO HABITUAL" tiene que ser la misma que
	// esta abierta. Marcada una y abierta otra, la pantalla se contradice sola.
	Puerta abierta_ = Puerta::Video;
	int elegida_ = 0;

	// widget pulsable -> que hace. Se vacia entero en cada 'rehazFila()'.
	QVector<QPair<QWidget *, int>> clicPuerta_;
	QVector<QPair<QWidget *, int>> clicOpcion_;
};
