// Retrata la ventana en las dos pieles, SIN PANTALLA, y guarda dos PNG.
//
// POR QUE EXISTE. El banco de comandos (preview_dump.cpp) mide el contrato interfaz->motor,
// que es texto comparable — y desde que existe, la advertencia que lo acompana ha sido
// siempre la misma: "lo que ese banco NO mide es como se VE". Este programa tapa ese hueco
// para lo unico que se puede comprobar sin ojos: que la piel LLEGA a todos los widgets.
//
// No juzga si es bonito. Comprueba que al pedir la piel oscura la ventana sale oscura de
// verdad —fondo, campos, log, la barra de menu— y no a medias, que es el fallo tipico:
// la paleta se aplica, un widget que se pinta a mano se queda con los colores viejos, y
// nadie lo ve hasta que abre la ventana.
//
//   gui\build\piel_shot.exe -platform offscreen <carpeta de salida>
//
// Escribe piel-claro.png y piel-oscuro.png, e imprime el color medio de cada una para
// que la diferencia se pueda comprobar sin abrir los ficheros.

#include <QApplication>
#include <QCheckBox>
#include <QImage>
#include <QPixmap>
#include <QDir>
#include <cstdio>

#include "../MainWindow.h"
#include "../Piel.h"

// Media de luminosidad de la imagen. Es un numero tosco a proposito: no dice si la ventana
// esta bien, dice si esta CLARA u OSCURA — que es exactamente lo que hay que comprobar.
static double lumMedia(const QImage &img) {
	double suma = 0.0;
	int n = 0;
	for (int y = 0; y < img.height(); y += 3) {
		for (int x = 0; x < img.width(); x += 3) {
			suma += qGray(img.pixel(x, y));
			n++;
		}
	}
	return n ? suma / n : 0.0;
}

int main(int argc, char **argv) {
	QApplication app(argc, argv);
	QApplication::setApplicationName("Untrunc GUI");
	QApplication::setOrganizationName("OpenAI Prototype");

	const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QDir::currentPath();
	QDir().mkpath(dir);

	struct Caso { Piel piel; const char *nombre; };
	const Caso casos[] = { { Piel::Claro, "claro" }, { Piel::Oscuro, "oscuro" } };

	double lum[2] = { 0.0, 0.0 };
	int i = 0, fallos = 0;
	for (const Caso &c : casos) {
		// La ventana se construye DESPUES de aplicar la piel, igual que en main.cpp. Si se
		// reutilizara la misma ventana entre pieles, este banco no probaria el camino que
		// de verdad recorre el programa al arrancar.
		aplicaPiel(app, c.piel);
		MainWindow w;
		w.resize(1180, 860);
		w.show();
		app.processEvents();

		const QPixmap pm = w.grab();
		const QImage img = pm.toImage();
		const QString ruta = dir + "/piel-" + c.nombre + ".png";
		if (!img.save(ruta)) {
			std::printf("  FALLO: no se pudo escribir %s\n", ruta.toLocal8Bit().constData());
			fallos++;
			continue;
		}
		lum[i] = lumMedia(img);
		std::printf("  %-7s -> %s  (%dx%d, luminosidad media %.0f de 255)\n",
		            c.nombre, ruta.toLocal8Bit().constData(), img.width(), img.height(), lum[i]);

		// SE VEN LAS CASILLAS SIN MARCAR?
		//
		// Esta comprobacion existe por un fallo real de este mismo dia. Fusion dibuja el
		// borde del indicador OSCURECIENDO el fondo; con la piel oscura eso daba un borde
		// 050505 sobre un papel 070707 — dos niveles sobre 255. Las casillas estaban ahi y
		// respondian al raton, pero eran invisibles, y ninguna medida global lo detecta:
		// la ventana entera seguia saliendo perfectamente oscura.
		//
		// Se mira el indicador de CADA casilla sin marcar y se exige que dentro de su
		// cuadro haya de verdad dos tonos distintos (borde y relleno). Es lo unico que
		// distingue "hay un recuadro" de "no hay nada".
		int mudas = 0, miradas = 0;
		for (QCheckBox *cb : w.findChildren<QCheckBox *>()) {
			if (!cb->isVisible() || cb->isChecked()) continue;
			const QPoint tl = cb->mapTo(&w, QPoint(0, 0));
			int mn = 255, mx = 0;
			for (int y = tl.y() + 2; y < tl.y() + cb->height() - 2 && y < img.height(); y++) {
				for (int x = tl.x(); x < tl.x() + 18 && x < img.width(); x++) {
					const int g = qGray(img.pixel(x, y));
					if (g < mn) mn = g;
					if (g > mx) mx = g;
				}
			}
			miradas++;
			if (mx - mn < 60) {
				std::printf("    FALLO: la casilla '%s' no se ve (contraste %d)\n",
				            cb->objectName().toLocal8Bit().constData(), mx - mn);
				mudas++;
			}
		}
		if (miradas == 0) {
			std::printf("    (sin casillas sin marcar visibles que comprobar)\n");
		} else if (mudas == 0) {
			std::printf("    ok: las %d casillas sin marcar se ven\n", miradas);
		} else {
			fallos += mudas;
		}
		i++;
	}

	std::printf("\n");
	// Los dos umbrales son holgados a proposito. No se trata de fijar un tono exacto —eso
	// cambiaria con cualquier ajuste de diseno— sino de cazar el caso en que la piel NO
	// llega: si la oscura sale clara, o las dos salen iguales, algo se quedo sin tenir.
	if (lum[0] < 140.0) {
		std::printf("  FALLO: la piel clara no sale clara (%.0f)\n", lum[0]);
		fallos++;
	} else {
		std::printf("  ok   : la piel clara sale clara (%.0f)\n", lum[0]);
	}
	if (lum[1] > 110.0) {
		std::printf("  FALLO: la piel oscura no sale oscura (%.0f) — algo se quedo sin tenir\n", lum[1]);
		fallos++;
	} else {
		std::printf("  ok   : la piel oscura sale oscura (%.0f)\n", lum[1]);
	}
	if (lum[0] - lum[1] < 60.0) {
		std::printf("  FALLO: las dos pieles se parecen demasiado (%.0f de diferencia)\n",
		            lum[0] - lum[1]);
		fallos++;
	} else {
		std::printf("  ok   : se distinguen de sobra (%.0f de diferencia)\n", lum[0] - lum[1]);
	}

	std::printf("\n");
	if (fallos == 0) { std::printf("RETRATO piel: LAS DOS LLEGAN\n"); return 0; }
	std::printf("RETRATO piel: %d FALLO(S)\n", fallos);
	return 1;
}
