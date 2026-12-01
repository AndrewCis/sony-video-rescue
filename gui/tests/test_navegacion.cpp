// Banco de la NAVEGACION entre las pantallas de la ventana principal.
//
// POR QUE EXISTE. Se construyo el paso 1 con su puerta de ida y se dejo 'vuelveAEntrada()'
// escrita SIN LLAMARLA desde ningun sitio: una funcion muerta que se suponia que era la
// unica forma de regresar. Se entraba a la consola y ya no se salia. Juan lo dijo usandolo:
// "no hay forma obvia de acceder al modo facil desde el modo avanzado".
//
// Ninguno de los diez bancos que ya habia podia cazarlo, y la razon merece quedar escrita:
// TODOS comprueban que las cosas PASAN. Este comprueba que se puede VOLVER, que es una
// afirmacion sobre algo que no ocurria nunca — y ese hueco no se ve leyendo asertos verdes.
//
// Corre sin pantalla: '-platform offscreen'.

#include <QApplication>
#include <QComboBox>
#include <QAction>
#include <QLabel>
#include <QMenuBar>
#include <QPushButton>
#include <QStackedWidget>
#include <cstdio>

#include "../MainWindow.h"
#include "../PantallaEntrada.h"
#include "../Piel.h"

static int fallos = 0;
static int hechas = 0;

static void cierto(const char *que, bool ok) {
	hechas++;
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

// Busca una accion del menu por su texto, en cualquier menu de la barra.
static QAction *accionPorTexto(QMenuBar *barra, const QString &texto) {
	for (QAction *m : barra->actions())
		if (m->menu())
			for (QAction *a : m->menu()->actions())
				if (a->text().contains(texto, Qt::CaseInsensitive)) return a;
	return nullptr;
}

int main(int argc, char **argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	QApplication app(argc, argv);
	aplicaPiel(app, Piel::Oscuro);

	MainWindow w;
	w.resize(1180, 860);
	w.show();
	app.processEvents();

	QStackedWidget *pilas = w.findChild<QStackedWidget *>();

	std::printf("=== 1. la ventana abre en la pantalla de entrada ===\n");
	cierto("hay una pila de pantallas", pilas != nullptr);
	if (!pilas) {
		std::printf("\nBANCO navegacion: %d FALLO(S) de %d comprobaciones\n", fallos, hechas);
		return 1;
	}
	cierto("con dos pantallas: la entrada y la consola", pilas->count() == 2);
	cierto("y se abre en la PRIMERA, no en la consola", pilas->currentIndex() == 0);

	std::printf("\n=== 2. se puede entrar al modo avanzado ===\n");
	{
		// El enlace del pie salta directo a la consola sin preguntar por donde se entra.
		QLabel *enlace = nullptr;
		for (QLabel *l : w.findChildren<QLabel *>())
			if (l->text().contains("Modo avanzado")) enlace = l;
		cierto("el enlace de modo avanzado existe", enlace != nullptr);
		if (enlace) {
			emit enlace->linkActivated("#");
			app.processEvents();
			cierto("y lleva a la consola", pilas->currentIndex() == 1);
		}
	}

	std::printf("\n=== 3. Y SE PUEDE VOLVER ===\n");
	{
		// ESTE es el fallo que motivo el banco. Antes de arreglarlo, la respuesta a las tres
		// comprobaciones de abajo era: no hay boton, no hay menu, y no se vuelve nunca.
		QPushButton *atras = nullptr;
		for (QPushButton *b : w.findChildren<QPushButton *>())
			if (b->objectName() == "botonModoFacil") atras = b;
		cierto("hay un boton de salida, y a la vista", atras != nullptr && atras->isVisible());

		// Y SE LLAMA COMO LA IDA. Se salia por "Modo avanzado" y se volvia por "Volver al
		// inicio": dos nombres para la misma puerta, y Juan no la encontraba con el boton
		// delante y bien visible. Un control se busca por su NOMBRE antes que por su sitio.
		cierto("y se llama como la ida, no con otra palabra",
		       atras != nullptr && atras->text().contains("fácil", Qt::CaseInsensitive));

		if (atras) {
			atras->click();
			app.processEvents();
			cierto("y al pulsarlo se vuelve a la entrada", pilas->currentIndex() == 0);
		}

		// La misma salida en el menu: quien no ve el boton la busca ahi, y una sola forma de
		// volver es una forma de perderse.
		QAction *aInicio = accionPorTexto(w.menuBar(), "Modo fácil");
		cierto("y tambien esta en el menu", aInicio != nullptr);
		if (aInicio) {
			cierto("con un atajo de teclado", !aInicio->shortcut().isEmpty());
			pilas->setCurrentIndex(1);
			app.processEvents();
			aInicio->trigger();
			app.processEvents();
			cierto("que tambien devuelve a la entrada", pilas->currentIndex() == 0);
		}
	}

	std::printf("\n=== 4. ida y vuelta, varias veces ===\n");
	{
		// Un camino que solo funciona la primera vez es peor que uno que no funciona: se
		// aprende y luego falla.
		bool siempre = true;
		QLabel *enlace = nullptr;
		for (QLabel *l : w.findChildren<QLabel *>())
			if (l->text().contains("Modo avanzado")) enlace = l;
		QPushButton *atras = nullptr;
		for (QPushButton *b : w.findChildren<QPushButton *>())
			if (b->objectName() == "botonModoFacil") atras = b;

		if (enlace && atras) {
			for (int i = 0; i < 3; i++) {
				emit enlace->linkActivated("#");
				app.processEvents();
				if (pilas->currentIndex() != 1) siempre = false;
				atras->click();
				app.processEvents();
				if (pilas->currentIndex() != 0) siempre = false;
			}
		} else {
			siempre = false;
		}
		cierto("tres idas y vueltas seguidas acaban en la entrada", siempre);
	}

	std::printf("\n=== 5. el modo que manda la pantalla es el que la ventana entiende ===\n");
	{
		// EL CONTRATO QUE NADIE VIGILABA. La pantalla de entrada manda un NUMERO, y ese
		// numero es el indice del desplegable de esta ventana. Los dos ficheros no se
		// incluyen entre si a proposito —la pantalla no tiene por que saber nada del motor—
		// y esa independencia tiene un precio: reordenar el desplegable no rompe la
		// compilacion, no rompe ningun otro banco, y manda a la gente al modo equivocado.
		//
		// Aqui se atan los dos por el TEXTO, que es lo unico que no se puede reordenar sin
		// darse cuenta. Si mañana alguien mueve una linea del desplegable, esto lo dice.
		//
		// LO QUE ESTE BANCO NO PUEDE HACER, y conviene que este escrito: llamar a
		// 'eligePuerta()' de verdad. Abre un dialogo de fichero modal y el banco se quedaria
		// colgado para siempre sin que nadie sepa por que. Se comprueba la tabla, que es la
		// parte que se pudre sola; el paso por el dialogo se prueba a mano.
		MainWindow w;
		w.resize(1180, 820);
		w.show();
		app.processEvents();

		QComboBox *modos = w.findChild<QComboBox *>("comboMode");
		cierto("el desplegable de modos existe y se llama como siempre", modos != nullptr);

		if (modos) {
			// Once. Si mañana entra un modo doce y nadie lo reparte por las puertas, se
			// queda escondido igual que estaban estos diez — y esta linea es lo unico que
			// lo dice.
			cierto("el motor sigue teniendo once modos", modos->count() == 11);

			const struct {
				PantallaEntrada::Puerta puerta;
				int opcion;
				const char *trozo;   // un trozo del texto real del desplegable
			} tabla[] = {
				{ PantallaEntrada::Puerta::Video,   0, "Reparar un vídeo dañado" },
				{ PantallaEntrada::Puerta::Video,   1, "mejor referencia" },
				{ PantallaEntrada::Puerta::Video,   2, "sin índice" },
				{ PantallaEntrada::Puerta::Video,   3, "¿Este vídeo está bien?" },
				{ PantallaEntrada::Puerta::Carpeta, 0, "Reparar un vídeo dañado" },
				{ PantallaEntrada::Puerta::Carpeta, 1, "salió todo" },
				{ PantallaEntrada::Puerta::Carpeta, 2, "perfil de cámara" },
				{ PantallaEntrada::Puerta::Imagen,  0, "con su nombre y su fecha" },
				{ PantallaEntrada::Puerta::Imagen,  1, "Escanear imagen" },
				{ PantallaEntrada::Puerta::Imagen,  2, "imagen completa" },
				{ PantallaEntrada::Puerta::Imagen,  3, "releer del disco" },
				{ PantallaEntrada::Puerta::Imagen,  4, "NOMBRES originales" },
			};

			int malas = 0;
			for (const auto &f : tabla) {
				const int m = PantallaEntrada::modoDeOpcion(f.puerta, f.opcion);
				if (m < 0 || m >= modos->count() ||
				    !modos->itemText(m).contains(QString::fromUtf8(f.trozo))) {
					malas++;
					std::printf("         (opcion %d de la puerta %d -> modo %d = \"%s\", "
					            "esperaba algo con \"%s\")\n",
					            f.opcion, int(f.puerta), m,
					            m >= 0 && m < modos->count()
					                ? modos->itemText(m).toUtf8().constData()
					                : "(fuera de rango)",
					            f.trozo);
				}
			}
			cierto("las doce entradas de las puertas caen en el modo que prometen", malas == 0);

			// Y la tabla del banco tiene que cubrir TODAS las opciones que la pantalla
			// enseña. Sin esto se podria añadir una opcion nueva, no ponerla aqui, y el
			// banco seguiria en verde sin haberla mirado nunca.
			const int enPantalla =
			    PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Video) +
			    PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Carpeta) +
			    PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Imagen);
			cierto("y no hay ninguna opcion en pantalla que este banco no mire",
			       enPantalla == int(sizeof(tabla) / sizeof(tabla[0])));
		}
	}

	std::printf("\n=== 6. cambiar de piel no borra lo que se estaba eligiendo ===\n");
	{
		// La pantalla de entrada se RECONSTRUYE ENTERA al cambiar de piel — es lo correcto
		// para el color, y era gratis mientras la pantalla no recordara nada. Ahora recuerda
		// dos cosas: que puerta esta abierta y que opcion esta marcada.
		//
		// Sin conservarlas, alguien abre la puerta del disco, baja hasta la quinta opcion,
		// le da al tema claro para ver mejor, y vuelve a empezar sin que nada se lo diga.
		MainWindow w;
		w.resize(1180, 820);
		w.show();
		app.processEvents();

		PantallaEntrada *e = w.findChild<PantallaEntrada *>();
		cierto("la pantalla de entrada esta ahi", e != nullptr);
		if (e) {
			e->abrePuerta(PantallaEntrada::Puerta::Imagen);
			e->eligeOpcion(3);
			app.processEvents();
			cierto("se puede dejar el disco abierto por su cuarta opcion",
			       e->puertaAbierta() == PantallaEntrada::Puerta::Imagen &&
			           e->opcionElegida() == 3);

			// Se cambia de piel por donde lo hace el usuario: la accion del menu.
			QAction *claro = nullptr;
			for (QAction *a : w.findChildren<QAction *>())
				if (a->text().contains("Claro")) claro = a;
			cierto("hay una accion de menu para el tema claro", claro != nullptr);
			if (claro) {
				claro->trigger();
				app.processEvents();

				// OJO: la pantalla vieja se destruye, asi que hay que volver a pedirla. Usar
				// el puntero de antes seria leer memoria liberada — y en un banco eso a veces
				// "funciona" y da un verde falso.
				// Y ANTES DE MIRAR SU ESTADO, QUE SEA LA NUEVA.
				//
				// 'removeWidget' la saca de la pila pero la dejaba colgando de la ventana, y
				// 'findChild' devuelve el PRIMER hijo que encaja: la vieja. Como la vieja tiene
				// exactamente el estado que se esta comprobando, las dos lineas de abajo pasaban
				// en verde sin haber mirado nunca la pantalla nueva. Esta es la que lo impide.
				cierto("la pantalla vieja ya no cuelga de la ventana",
				       w.findChildren<PantallaEntrada *>().size() == 1);

				PantallaEntrada *nueva = w.findChild<PantallaEntrada *>();
				cierto("despues de cambiar de piel sigue habiendo pantalla de entrada",
				       nueva != nullptr && nueva != e);
				cierto("y conserva la puerta abierta y la opcion marcada",
				       nueva && nueva->puertaAbierta() == PantallaEntrada::Puerta::Imagen &&
				           nueva->opcionElegida() == 3);
				cierto("y sigue teniendo un solo boton, como la forma manda",
				       nueva && nueva->findChildren<QPushButton *>("botonPuerta").size() == 1);
			}
		}
	}

	std::printf("\n");
	if (fallos == 0) {
		std::printf("BANCO navegacion: TODO CUADRA (%d comprobaciones)\n", hechas);
		return 0;
	}
	std::printf("BANCO navegacion: %d FALLO(S) de %d comprobaciones\n", fallos, hechas);
	return 1;
}
