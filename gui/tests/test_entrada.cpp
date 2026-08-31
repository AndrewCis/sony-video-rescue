// Banco de la pantalla de entrada (gui/PantallaEntrada.{h,cpp}).
//
// Es la primera pantalla que ve alguien que abre el programa, y lo que se comprueba aqui es
// lo unico que un retrato NO puede decir: que cada puerta avise de la suya, que el enlace de
// escape funcione, y que lo que no hay no se enseñe.
//
// Corre sin pantalla: '-platform offscreen'.

#include <QApplication>
#include <QLabel>
#include <QPushButton>
#include <cstdio>

#include "../PantallaEntrada.h"
#include "../Piel.h"

static int fallos = 0;
// Cuantas comprobaciones se hicieron. Sin esta cifra, un banco que se sale a la mitad
// imprime el mismo "TODO CUADRA" que uno completo (trampa 131).
static int hechas = 0;

static void cierto(const char *que, bool ok) {
	hechas++;
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

int main(int argc, char **argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	QApplication app(argc, argv);
	aplicaPiel(app, Piel::Oscuro);

	std::printf("=== 1. cada puerta avisa de la suya ===\n");
	{
		// LAS TRES PUERTAS TIENEN QUE SER DISTINGUIBLES. Si dos emitieran el mismo valor,
		// la pantalla parecería funcionar —se pasa al paso 2— y abriria el dialogo
		// equivocado, que es de los fallos que no dan error y solo se ven usandolo.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		int vistas = 0;
		PantallaEntrada::Puerta ultima = PantallaEntrada::Puerta::Video;
		QObject::connect(&p, &PantallaEntrada::puertaElegida,
		                 [&](PantallaEntrada::Puerta c) { vistas++; ultima = c; });

		// Se pulsan por el TEXTO del boton, que es como llega un dedo: buscar por indice
		// probaria el orden en que se construyeron, no el que se ve.
		const struct { const char *texto; PantallaEntrada::Puerta espera; } casos[] = {
			{ "Elegir el vídeo",   PantallaEntrada::Puerta::Video },
			{ "Elegir la carpeta", PantallaEntrada::Puerta::Carpeta },
			{ "Elegir la imagen",  PantallaEntrada::Puerta::Imagen },
		};
		for (const auto &c : casos) {
			QPushButton *b = nullptr;
			for (QPushButton *x : p.findChildren<QPushButton *>())
				if (x->text() == QString::fromUtf8(c.texto)) b = x;
			if (!b) {
				hechas++; fallos++;
				std::printf("  FALLO: no encuentro el boton '%s'\n", c.texto);
				continue;
			}
			const int antes = vistas;
			b->click();
			app.processEvents();
			char q[96];
			std::snprintf(q, sizeof q, "'%s' avisa, y con su propia puerta", c.texto);
			cierto(q, vistas == antes + 1 && ultima == c.espera);
		}
		cierto("y son tres botones, ni uno mas", vistas == 3);
	}

	std::printf("\n=== 2. el escape al modo avanzado ===\n");
	{
		// Quien sabe lo que quiere tiene que poder saltarse la pantalla. Sin esta salida, el
		// paso 1 seria un peaje diario para el unico usuario que hay hoy.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		int avisos = 0;
		QObject::connect(&p, &PantallaEntrada::modoAvanzado, [&]() { avisos++; });

		QLabel *enlace = nullptr;
		for (QLabel *l : p.findChildren<QLabel *>())
			if (l->text().contains("Modo avanzado")) enlace = l;
		cierto("el enlace existe", enlace != nullptr);

		if (enlace) {
			// EL COLOR DEL ENLACE NO PUEDE SER EL ROJO. En este programa el rojo significa
			// DAÑO, en el mapa y en todas partes. Qt pinta los <a> con QPalette::Link —que
			// aqui es ese rojo— y el selector "QLabel a { color: ... }" NO lo arregla: Qt no
			// soporta descendientes sobre el HTML interno de un QLabel, asi que la regla se
			// acepta y no hace nada. Medido en el retrato antes de arreglarlo: 248,75,75.
			// Por eso el color va escrito en el propio HTML, y por eso se comprueba aqui.
			const PielTokens t = tokensActuales();
			cierto("y lleva el color escrito en el HTML, no el rojo de QPalette::Link",
			       enlace->text().contains(t.ink.name(), Qt::CaseInsensitive));
			cierto("que no es el rojo del daño",
			       !enlace->text().contains(t.rojo.name(), Qt::CaseInsensitive));

			emit enlace->linkActivated("#");
			app.processEvents();
			cierto("y al pulsarlo, avisa", avisos == 1);
		}
	}

	std::printf("\n=== 3. lo que no hay, no se enseña ===\n");
	{
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		QLabel *ultimo = nullptr;
		// Se busca por el que NO es ninguno de los otros: el de "lo ultimo" arranca vacio.
		for (QLabel *l : p.findChildren<QLabel *>())
			if (l->text().isEmpty()) ultimo = l;

		cierto("sin trabajo previo, la etiqueta esta escondida",
		       ultimo != nullptr && !ultimo->isVisible());

		p.ponUltimoTrabajo("c0887 · hace 3 días");
		app.processEvents();
		QLabel *conTexto = nullptr;
		for (QLabel *l : p.findChildren<QLabel *>())
			if (l->text().contains("c0887")) conTexto = l;
		cierto("y con trabajo previo, aparece y lo nombra", conTexto && conTexto->isVisible());

		// Volver a vaciarla tiene que esconderla otra vez: una etiqueta que se queda pegada
		// con el ultimo trabajo de otra sesion es peor que no tenerla.
		p.ponUltimoTrabajo(QString());
		app.processEvents();
		cierto("y al vaciarla, se esconde de nuevo", conTexto && !conTexto->isVisible());
	}

	std::printf("\n=== 4. el estado dice de que color va ===\n");
	{
		PantallaEntrada p;
		p.ponEstado("Listo", true);
		QLabel *e = nullptr;
		for (QLabel *l : p.findChildren<QLabel *>())
			if (l->text().contains("Listo")) e = l;
		cierto("el estado bueno se enseña", e != nullptr);

		const PielTokens t = tokensActuales();
		cierto("y NO usa el rojo del daño para decir que todo va bien",
		       e && !e->text().contains(t.rojo.name(), Qt::CaseInsensitive));

		p.ponEstado("El motor no responde", false);
		QLabel *malo = nullptr;
		for (QLabel *l : p.findChildren<QLabel *>())
			if (l->text().contains("no responde")) malo = l;
		cierto("y el estado malo SI lo usa",
		       malo && malo->text().contains(t.rojo.name(), Qt::CaseInsensitive));
	}

	std::printf("\n");
	if (fallos == 0) {
		std::printf("BANCO entrada: TODO CUADRA (%d comprobaciones)\n", hechas);
		return 0;
	}
	std::printf("BANCO entrada: %d FALLO(S) de %d comprobaciones\n", fallos, hechas);
	return 1;
}
