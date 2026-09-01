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
#include <QMouseEvent>
#include <QPushButton>
#include <QImage>
#include <QPixmap>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QTextStream>
#include <cstdio>

#include "../MainWindow.h"
#include "../Piel.h"
#include <QDialog>
#include <QTimer>

#include "../VentanaMedio.h"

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
	// SIN BUFFER, para que un banco que se cuelga deje dicho DONDE se colgo. Con el buffer
	// de serie, printf a un fichero redirigido no vuelca hasta que el proceso termina — y si
	// no termina, el registro sale VACIO y no se sabe ni por que seccion iba. Costo una
	// ronda entera de diagnostico a ciegas.
	setvbuf(stdout, nullptr, _IONBF, 0);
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

		// LA JERARQUIA DE LOS BORDES NO PUEDE INVERTIRSE AL CAMBIAR DE PIEL.
		//
		// La caja destacada del paso 1 lleva un borde mas marcado que las otras dos. Con las
		// luminosidades escritas como numeros absolutos —0,42 la destacada, 0,26 el resto—
		// eso valia en oscuro y se DABA LA VUELTA en claro: sobre papel blanco, 0,26 es mas
		// oscuro que 0,42, asi que las cajas normales acababan gritando mas que la
		// destacada. Nadie lo ve mirando una sola piel; se ve poniendo los dos retratos uno
		// al lado del otro, o midiendo, que es lo que hace esto.
		//
		// "Mas fuerte" es una DIRECCION —alejarse del papel—, no un numero, y esa es la
		// afirmacion que se comprueba aqui: pase lo que pase con los valores, el borde de la
		// destacada tiene que quedar mas lejos del fondo que el de las normales.
		{
			const int papel = qGray(img.pixel(img.width() / 2, img.height() * 4 / 5));
			// Se buscan los dos primeros bordes verticales recorriendo una fila que cruza
			// las cajas: el de la primera (destacada) y el de la segunda.
			// Se busca el borde IZQUIERDO de cada caja arrancando en su propia zona. El
			// primer intento recorria la fila entera saltando 300 px y encontraba el borde
			// izquierdo Y EL DERECHO de la primera caja: dos medidas del mismo borde, que
			// naturalmente salian iguales y el aserto cantaba "invertida" siempre.
			// Se recogen TODOS los cambios de la fila y se toman el 1.º y el 3.º.
			//
			// Los bordes salen en pares —izquierdo y derecho de cada caja— asi que van
			// 34, 432 | 449, 847 | 864, 1262. Los dos intentos anteriores fallaron por no
			// tener eso en cuenta: uno saltaba 300 px y otro empezaba en un tercio del
			// ancho, y los dos acababan midiendo el borde IZQUIERDO Y EL DERECHO de la
			// misma caja. Dos medidas del mismo borde salen iguales, claro, y el aserto
			// cantaba "invertida" siempre — un falso positivo que parecia un fallo del
			// programa y era del banco.
			// UN BORDE ES UNA COLUMNA CONTINUA; una letra, no.
			//
			// Las dos versiones anteriores escaneaban UNA FILA y contaban cambios de color.
			// Frágil por los dos lados: la primera medía el borde izquierdo y el derecho de
			// la misma caja, y la segunda empezó a tropezar con el TEXTO en cuanto los
			// tamaños de fuente cambiaron y el layout se movió (241 sobre papel 252 no es un
			// borde: es una letra). Un banco que se rompe cada vez que se mueve un texto no
			// vigila nada, solo estorba.
			//
			// Lo que sí distingue un borde de cualquier otra cosa es que ocupa la columna
			// ENTERA de la caja. Se cuenta la racha vertical y se exige casi completa.
			const int yIni = 150, yFin = 300;
			const int minRacha = (yFin - yIni) * 9 / 10;
			QVector<int> todos;
			for (int x = 30; x < img.width() - 1; x++) {
				int racha = 0;
				for (int y = yIni; y < yFin; y++)
					if (std::abs(qGray(img.pixel(x, y)) - papel) > 6) racha++;
				if (racha < minRacha) continue;
				// Un borde de 1 px puede salir en dos columnas por el suavizado; se queda la
				// primera de cada grupo.
				if (todos.isEmpty() || x > todos.last() + 3) todos.push_back(x);
			}
			// Los bordes salen en pares —izquierdo y derecho de cada caja—, así que el de la
			// caja destacada es el 1.º y el de la siguiente, el 3.º.
			int bordes[2] = { -1, -1 };
			if (todos.size() >= 3) { bordes[0] = todos[0]; bordes[1] = todos[2]; }
			const int cuantos = (bordes[0] > 0 && bordes[1] > 0) ? 2 : 0;
			const int y = (yIni + yFin) / 2;
			if (cuantos == 2) {
				const int dDest = std::abs(qGray(img.pixel(bordes[0], y)) - papel);
				const int dNorm = std::abs(qGray(img.pixel(bordes[1], y)) - papel);
				if (dDest > dNorm) {
					std::printf("    ok: el borde de la caja destacada se marca mas (%d contra %d)\n",
					            dDest, dNorm);
				} else {
					std::printf("    FALLO: la jerarquia de bordes esta INVERTIDA en esta piel "
					            "(destacada %d, normal %d)\n", dDest, dNorm);
					fallos++;
				}
			} else {
				std::printf("    (no se encontraron los dos bordes; la pantalla habra cambiado)\n");
			}
		}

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

	// --- la ventana del medio ---------------------------------------------------------
	//
	// Se retrata con un mapa FABRICADO, no con el del rescate: aqui se sabe donde tiene que
	// haber rojo y donde muesca, asi que el retrato puede comprobarlo en vez de solo
	// guardarlo. Y no depende de un disco de 750 GB que puede no estar conectado.
	std::printf("\n=== la ventana del medio ===\n");
	{
		const qint64 MB = 1024 * 1024;
		const QString rutaImg = QDir::tempPath() + "/untrunc-shot.img";
		const QString rutaMapa = rutaImg + ".mapa.txt";
		{
			QFile f(rutaMapa);
			if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
				QTextStream o(&f);
				for (int k = 0; k < 400; k++) {
					// islas rotas enteras, una franja sin medir, y esquirlas sueltas de
					// 64 KB dentro de bloques por lo demas sanos: los tres casos que el
					// mapa tiene que saber distinguir de un vistazo.
					if (k >= 300 && k < 320) continue;                 // sin medir
					const bool roto = (k >= 40 && k < 55) || (k >= 210 && k < 218);
					o << (qint64)k * MB << " " << MB << " " << (roto ? "-" : "+") << "\n";
				}
				for (int k : { 90, 91, 140, 260, 261, 262 })
					o << (qint64)k * MB + 3 * 65536 << " " << 65536 << " -\n";
				f.close();
			}
		}

		for (const Caso &c : casos) {
			aplicaPiel(app, c.piel);
			VentanaMedio v;
			const bool ok = v.abre(rutaImg);
			v.resize(1000, 700);
			v.show();
			app.processEvents();
			if (!ok) { std::printf("  FALLO: no se pudo leer el mapa fabricado\n"); fallos++; }

			const QImage img = v.grab().toImage();
			const QString ruta = dir + "/medio-" + QString(c.nombre) + ".png";
			img.save(ruta);
			std::printf("  %-7s -> %s\n", c.nombre, ruta.toLocal8Bit().constData());

			// SE VE EL MAPA? Se cuentan los tonos distintos dentro del area del mapa. Un
			// mapa que no pinta —o que pinta todo del mismo color— da uno o dos; uno que
			// distingue sano / roto / video / sin medir da varios. Es tosco a proposito:
			// no juzga el diseno, caza el caso de "no se dibujo nada".
			QSet<QRgb> tonos;
			for (int y = 60; y < img.height() / 2 && y < img.height(); y += 2)
				for (int x = 10; x < img.width() - 10; x += 2)
					tonos.insert(img.pixel(x, y));
			if (tonos.size() < 3) {
				std::printf("    FALLO: el mapa no distingue estados (%d tonos)\n", tonos.size());
				fallos++;
			} else {
				std::printf("    ok: el mapa distingue estados (%d tonos)\n", tonos.size());
			}

			// EL ZOOM, ejercido por el camino de verdad. El banco de la ruta (test_zoom)
			// prueba la logica; esto prueba que la VENTANA la usa — que el clic llega, que
			// la miga crece y que se puede volver. Se manda un evento de raton de verdad
			// en vez de llamar a un metodo: llamar al metodo probaria el metodo, no el
			// camino que recorre un dedo.
			if (c.piel == Piel::Claro) {
				MapaWidget *mw = v.findChild<MapaWidget *>();
				auto migas = [&v]() { return v.findChildren<QPushButton *>().size(); };
				if (!mw) {
					std::printf("    FALLO: no se encontro el mapa dentro de la ventana\n");
					fallos++;
				} else {
					// UN SOLO CLIC, y no dos. Al segundo, el tramo ya cae por debajo del
					// grano del mapa y la ventana abre —correctamente— el dialogo que pide
					// permiso para leer el disco. Un modal en un banco sin nadie delante se
					// queda esperando para siempre: el retrato colgo la primera vez que se
					// intento.
					//
					// PERO ESA SOLUCION ATABA EL BANCO A UN GRANO CONCRETO. En cuanto el
					// grano paso a ser el bloque MAS COMUN (mas grueso que el mas fino), YA
					// EL PRIMER clic cruzaba el fondo del zoom y el retrato volvio a colgarse
					// exactamente igual. Esquivar el dialogo nunca fue el arreglo: era una
					// tregua que dependia de un numero que podia cambiar, y cambio.
					//
					// La respuesta buena no es esquivarlo ni abrir una puerta trasera en el
					// producto —eso se descarto en la trampa 122 y sigue descartado—, sino que
					// el banco haga lo que haria una persona: ver el dialogo y contestarlo. Y
					// asi el modal deja de ser un estorbo y pasa a ser una comprobacion:
					// **pulsar por debajo del grano PIDE permiso, y decir que no significa que
					// no pasa nada.**
					int dialogos = 0;
					QTimer reloj;
					reloj.setInterval(10);
					QObject::connect(&reloj, &QTimer::timeout, [&dialogos]() {
						QWidget *w = QApplication::activeModalWidget();
						if (QDialog *d = qobject_cast<QDialog *>(w)) { dialogos++; d->reject(); }
					});
					reloj.start();

					const int antes = migas();
					const QPointF p(30, 30);
					QMouseEvent down(QEvent::MouseButtonPress, p, v.mapToGlobal(p.toPoint()),
					                 Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
					QApplication::sendEvent(mw, &down);
					app.processEvents();
					reloj.stop();
					const int tras = migas();

					// Los dos regimenes son correctos, y cual toca depende del grano del mapa
					// fabricado. Lo que el banco exige es que la ventana haga UNO de los dos y
					// no se quede a medias: o baja de nivel, o pide permiso y respeta el no.
					if (dialogos > 0) {
						if (tras == antes) {
							std::printf("    ok: bajo el grano se PIDE permiso, y al decir que no,"
							            " no se baja (%d diálogo/s)\n", dialogos);
						} else {
							std::printf("    FALLO: se rechazo el permiso y aun asi bajo de nivel"
							            " (%d -> %d)\n", antes, tras);
							fallos++;
						}
					} else if (tras <= antes) {
						std::printf("    FALLO: pulsar el mapa ni baja de nivel ni pide permiso\n");
						fallos++;
					} else {
						std::printf("    ok: el zoom baja (%d -> %d botones en la ventana)\n",
						            antes, tras);
					}
					// Y la vuelta, que es la mitad de la funcion: un zoom del que no se
					// sale deja al usuario perdido dentro de cientos de GB. Solo tiene
					// sentido comprobarla si de verdad se bajo: si se pidio permiso y se
					// dijo que no, no hay a donde volver y exigir la vuelta seria exigir
					// que deshaga algo que no hizo.
					if (tras > antes) {
					QList<QPushButton *> bs = v.findChildren<QPushButton *>();
					bool volvio = false;
					for (QPushButton *b : bs) {
						if (!b->text().startsWith("TODO")) continue;
						b->click();
						// La miga se rehace con deleteLater(), que es lo correcto —borrar un
						// boton dentro de su propio slot es como se cuelga una ventana— pero
						// no borra hasta volver al bucle de eventos. Sin forzar los borrados
						// aplazados, findChildren sigue contando los que ya estan condenados
						// y el banco dice que no se volvio cuando si se volvio.
						app.processEvents();
						QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
						app.processEvents();
						volvio = v.findChildren<QPushButton *>().size() == antes;
						break;
					}
					if (volvio) std::printf("    ok: y de la miga se vuelve al nivel 0\n");
					else { std::printf("    FALLO: no se pudo volver al nivel 0\n"); fallos++; }
					}   // if (tras > antes)
				}
			}
		}
		QFile::remove(rutaMapa);
	}

	std::printf("\n");
	if (fallos == 0) { std::printf("RETRATO: TODO LLEGA\n"); return 0; }
	std::printf("RETRATO: %d FALLO(S)\n", fallos);
	return 1;
}
