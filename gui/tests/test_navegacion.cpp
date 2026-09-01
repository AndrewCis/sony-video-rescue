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
#include <QAction>
#include <QLabel>
#include <QMenuBar>
#include <QPushButton>
#include <QStackedWidget>
#include <cstdio>

#include "../MainWindow.h"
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

	std::printf("\n");
	if (fallos == 0) {
		std::printf("BANCO navegacion: TODO CUADRA (%d comprobaciones)\n", hechas);
		return 0;
	}
	std::printf("BANCO navegacion: %d FALLO(S) de %d comprobaciones\n", fallos, hechas);
	return 1;
}
