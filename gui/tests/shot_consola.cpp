// Retrata la CONSOLA —la segunda pantalla— y mide si su botón de salida SE VE.
//
// POR QUE EXISTE. El retrato normal (piel_shot) solo fotografía la primera pantalla, así que
// nada miraba nunca cómo se ve la de trabajo. Y ahí estaba el fallo: se añadió un botón
// "Volver al inicio", el banco de navegación confirmó que existía y que estaba visible, y
// Juan repitió la misma queja — «no hay forma obvia de acceder al modo fácil desde el modo
// avanzado».
//
// Tenía razón, y medirlo lo explicó: contraste 115 sobre un fondo donde el texto normal de
// la ventana ronda 230. La mitad. Un QPushButton plano, en gris tenue, sin borde, en una
// pantalla donde todo lo demás son cajas con marco y botones con relieve.
//
// 'isVisible()' NO es 'se ve', y esta es la tercera vez que el proyecto lo paga (trampa 119,
// las casillas invisibles; trampa 147, el enlace del color del daño). Por eso este banco no
// pregunta si el botón está: mide el píxel.

#include <QApplication>
#include <QImage>
#include <QPushButton>
#include <QStackedWidget>
#include <QPixmap>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../MainWindow.h"
#include "../Piel.h"

static int fallos = 0;

int main(int argc, char **argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	QApplication app(argc, argv);

	for (Piel p : { Piel::Oscuro, Piel::Claro }) {
		aplicaPiel(app, p);
		MainWindow w;
		w.resize(1180, 860);
		w.show();
		app.processEvents();

		// A la CONSOLA, que es la pantalla que nadie fotografiaba.
		QStackedWidget *pilas = w.findChild<QStackedWidget *>();
		if (pilas) pilas->setCurrentIndex(1);
		app.processEvents();

		const char *n = (p == Piel::Oscuro) ? "consola-oscuro.png" : "consola-claro.png";
		const QImage img = w.grab().toImage();
		img.save(QString("C:/work/untrunc-master/gui/") + n);

		QPushButton *b = nullptr;
		for (QPushButton *x : w.findChildren<QPushButton *>())
			if (x->objectName() == "botonModoFacil") b = x;
		if (!b) {
			std::printf("%s: NO HAY BOTON DE VOLVER\n", n);
			fallos++;
			continue;
		}

		// El contraste de verdad: el píxel más alejado del fondo dentro del botón. El umbral
		// de 120 deja fuera el gris tenue que había y admite cualquier tratamiento que se lea
		// como un control.
		const QPoint tl = b->mapTo(&w, QPoint(0, 0));
		const int fondo = qGray(img.pixel(w.width() / 2, tl.y() + b->height() / 2));
		int contraste = 0;
		for (int x = tl.x(); x < tl.x() + b->width() && x < img.width(); x++)
			for (int y = tl.y(); y < tl.y() + b->height() && y < img.height(); y++)
				contraste = std::max(contraste, std::abs(qGray(img.pixel(x, y)) - fondo));

		std::printf("%s: boton %dx%d en (%d,%d) · contraste %d\n",
		            n, b->width(), b->height(), tl.x(), tl.y(), contraste);
		if (contraste < 120) {
			std::printf("   FALLO: se distingue demasiado poco del fondo para encontrarlo\n");
			fallos++;
		} else {
			std::printf("   ok: se distingue del fondo\n");
		}
	}

	// --- EL CAMBIO DE PIEL EN CALIENTE -------------------------------------------------
	//
	// Los dos retratos de arriba construyen la ventana con la piel YA PUESTA, y así todo sale
	// bien. El fallo que Juan mandó en una captura —«roto el modo claro»— solo aparece
	// CAMBIANDO de tema con la ventana abierta: los colores de la pantalla de entrada se
	// fijan en su constructor y un repintado no los toca. Iconos casi blancos sobre blanco,
	// botones ilegibles, el enlace del pie invisible.
	//
	// Ningún banco lo veía porque ninguno cambiaba de piel A MITAD. Este sí.
	{
		std::printf("\n=== cambio de piel con la ventana abierta ===\n");
		aplicaPiel(app, Piel::Oscuro);
		MainWindow w;
		w.resize(1180, 860);
		w.show();
		app.processEvents();

		w.cambiaPielPublica(Piel::Claro);
		app.processEvents();

		const QImage img = w.grab().toImage();
		img.save("C:/work/untrunc-master/gui/entrada-tras-cambiar.png");

		// El icono de la primera puerta: sobre papel claro tiene que ser OSCURO. Si la
		// pantalla no se rehizo, sigue dibujado en tinta clara y desaparece.
		const int papel = qGray(img.pixel(w.width() / 2, 500));
		int masOscuro = 255;
		for (int x = 60; x < 100; x++)
			for (int y = 180; y < 215; y++)
				masOscuro = std::min(masOscuro, qGray(img.pixel(x, y)));
		const int contraste = std::abs(papel - masOscuro);
		std::printf("  icono tras cambiar de piel: contraste %d sobre papel %d\n",
		            contraste, papel);
		if (contraste < 100) {
			std::printf("   FALLO: el icono no se rehizo con la piel nueva\n");
			fallos++;
		} else {
			std::printf("   ok: el icono se rehizo con la piel nueva\n");
		}
	}

	if (fallos == 0) { std::printf("\nRETRATO consola: TODO LLEGA\n"); return 0; }
	std::printf("\nRETRATO consola: %d FALLO(S)\n", fallos);
	return 1;
}
