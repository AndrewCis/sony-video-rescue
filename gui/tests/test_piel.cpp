// Banco de las dos pieles (gui/Piel.{h,cpp}).
//
// POR QUE ESTO NECESITA BANCO. Una conversion de color mal hecha no da error: da colores.
// Colores plausibles, ademas — un rojo un poco mas apagado, un gris un poco mas claro— que
// nadie distingue a ojo de los correctos y que se quedan asi para siempre. Es la misma
// familia que las trampas 96 a 107 de la BITACORA: datos falsos que se leen sin dar error.
//
// Se comprueba contra valores CONOCIDOS de fuera del proyecto (los primarios de sRGB
// expresados en oklch, que estan tabulados en la especificacion de CSS Color 4), no contra
// lo que devuelve nuestra propia funcion. Un banco que compara la funcion consigo misma
// pasa siempre.
//
// No necesita pantalla: es aritmetica y QColor.

#include <QCoreApplication>
#include <cstdio>
#include <cmath>

#include "../Piel.h"

static int fallos = 0;

static void esperado(const char *que, QColor got, int r, int g, int b, int tol) {
	const int dr = std::abs(got.red() - r);
	const int dg = std::abs(got.green() - g);
	const int db = std::abs(got.blue() - b);
	if (dr <= tol && dg <= tol && db <= tol) {
		std::printf("  ok   : %-34s rgb(%3d,%3d,%3d)\n", que, got.red(), got.green(), got.blue());
		return;
	}
	fallos++;
	std::printf("  FALLO: %-34s rgb(%3d,%3d,%3d), se esperaba rgb(%d,%d,%d) +-%d\n",
	            que, got.red(), got.green(), got.blue(), r, g, b, tol);
}

static void cierto(const char *que, bool ok) {
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

int main(int argc, char **argv) {
	QCoreApplication app(argc, argv);

	std::printf("=== 1. los primarios de sRGB, en oklch ===\n");
	// Valores de la especificacion de CSS Color 4. Si la matriz de Oklab o la curva de
	// gamma estuvieran mal, estos cinco fallan de golpe.
	esperado("negro    oklch(0 0 0)",              oklchToColor(0.0, 0.0, 0.0),        0,   0,   0, 1);
	esperado("blanco   oklch(1 0 0)",              oklchToColor(1.0, 0.0, 0.0),      255, 255, 255, 1);
	esperado("rojo     oklch(.6280 .2577 29.23)",  oklchToColor(0.6280, 0.2577, 29.23), 255,  0,  0, 2);
	esperado("verde    oklch(.8664 .2948 142.5)",  oklchToColor(0.8664, 0.2948, 142.5),   0, 255,  0, 2);
	esperado("azul     oklch(.4520 .3132 264.05)", oklchToColor(0.4520, 0.3132, 264.05),  0,   0, 255, 2);

	std::printf("\n=== 2. el tramo recto de la curva de gamma ===\n");
	// El papel oscuro (L=0.13) cae POR DEBAJO del codo de 0.0031308, o sea en el tramo
	// recto. Aplicarle el exponente lo dejaria mas oscuro de la cuenta — y es justo el
	// fondo de media aplicacion.
	const QColor papelOscuro = oklchToColor(0.13, 0.0, 0.0);
	cierto("el papel oscuro no se va a negro puro", papelOscuro.red() > 0);
	cierto("el papel oscuro sigue siendo oscuro (<20)", papelOscuro.red() < 20);
	cierto("el papel oscuro es gris neutro", papelOscuro.red() == papelOscuro.green() &&
	                                         papelOscuro.green() == papelOscuro.blue());

	std::printf("\n=== 3. las tres reglas de la especificacion ===\n");
	const PielTokens c = tokensDe(Piel::Claro);
	const PielTokens o = tokensDe(Piel::Oscuro);

	// REGLA 1: el rojo SUBE de luminosidad en oscuro, no se invierte. Si alguien lo
	// "invirtiera" como el resto de la paleta, quedaria mas oscuro, no mas claro.
	cierto("regla 1: el rojo oscuro es MAS claro que el rojo claro",
	       o.rojo.lightness() > c.rojo.lightness());
	cierto("regla 1: sigue siendo rojo (rojo domina)",
	       o.rojo.red() > o.rojo.green() + 40 && o.rojo.red() > o.rojo.blue() + 40);

	// REGLA 2: el gris "leido" es fondo. Nunca puede acercarse mas al texto que al fondo,
	// o deja de leerse como fondo.
	const int distFondoC = std::abs(c.sano.lightness() - c.papel.lightness());
	const int distTintaC = std::abs(c.sano.lightness() - c.ink.lightness());
	cierto("regla 2 (claro): 'leido' esta mas cerca del papel que de la tinta",
	       distFondoC < distTintaC);
	const int distFondoO = std::abs(o.sano.lightness() - o.papel.lightness());
	const int distTintaO = std::abs(o.sano.lightness() - o.ink.lightness());
	cierto("regla 2 (oscuro): 'leido' esta mas cerca del papel que de la tinta",
	       distFondoO < distTintaO);

	// REGLA 3: las dos pieles tienen que aguantar en blanco y negro, porque los informes
	// se imprimen. En gris, el rojo tiene que seguir distinguiendose del gris "sano" — si
	// los dos cayeran en la misma luminosidad, un mapa impreso seria ilegible.
	auto gris = [](QColor x) { return qGray(x.rgb()); };
	cierto("regla 3 (claro): en gris, el rojo se distingue de 'leido'",
	       std::abs(gris(c.rojo) - gris(c.sano)) > 25);
	cierto("regla 3 (oscuro): en gris, el rojo se distingue de 'leido'",
	       std::abs(gris(o.rojo) - gris(o.sano)) > 25);
	cierto("regla 3 (claro): en gris, el rojo se distingue de la tinta",
	       std::abs(gris(c.rojo) - gris(c.ink)) > 25);
	cierto("regla 3 (oscuro): en gris, el rojo se distingue de la tinta",
	       std::abs(gris(o.rojo) - gris(o.ink)) > 25);

	std::printf("\n=== 4. las dos pieles son de verdad opuestas ===\n");
	cierto("el papel claro es claro y el oscuro es oscuro",
	       c.papel.lightness() > 200 && o.papel.lightness() < 60);
	cierto("la tinta clara es oscura y la oscura es clara",
	       c.ink.lightness() < 60 && o.ink.lightness() > 200);
	cierto("lo invertido es el contrario del papel en las dos",
	       c.invBg == c.ink && o.invBg == o.ink &&
	       c.invInk == c.papel && o.invInk == o.papel);

	std::printf("\n=== 5. contraste legible (WCAG AA para texto normal: 4.5) ===\n");
	// El contraste se calcula sobre la luminancia RELATIVA, no sobre la luminosidad de
	// QColor: son cosas distintas y confundirlas da numeros que parecen bien y no lo estan.
	auto lumRel = [](QColor x) {
		auto canal = [](int v) {
			const double s = v / 255.0;
			return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
		};
		return 0.2126 * canal(x.red()) + 0.7152 * canal(x.green()) + 0.0722 * canal(x.blue());
	};
	auto contraste = [&](QColor a, QColor b) {
		const double la = lumRel(a), lb = lumRel(b);
		const double hi = la > lb ? la : lb, lo = la > lb ? lb : la;
		return (hi + 0.05) / (lo + 0.05);
	};
	const double cc = contraste(c.ink, c.papel), co = contraste(o.ink, o.papel);
	std::printf("  claro : tinta sobre papel = %.1f:1\n", cc);
	std::printf("  oscuro: tinta sobre papel = %.1f:1\n", co);
	cierto("claro: el texto principal pasa AA", cc >= 4.5);
	cierto("oscuro: el texto principal pasa AA", co >= 4.5);
	const double tc = contraste(c.tenue, c.papel), to = contraste(o.tenue, o.papel);
	std::printf("  claro : texto tenue sobre papel = %.1f:1\n", tc);
	std::printf("  oscuro: texto tenue sobre papel = %.1f:1\n", to);
	// El tenue es secundario, asi que se le pide el minimo de texto GRANDE (3.0), no el de
	// texto normal. Pedirle 4.5 seria pedirle que dejara de ser tenue.
	cierto("claro: el texto tenue pasa el minimo de texto grande", tc >= 3.0);
	cierto("oscuro: el texto tenue pasa el minimo de texto grande", to >= 3.0);

	std::printf("\n=== 6. la eleccion se guarda TAL CUAL ===\n");
	// 'Sistema' no se puede guardar ya resuelto: si alguien pide seguir al sistema, tiene
	// que seguir siguiendolo cuando el sistema cambie. Guardar 'Claro' porque hoy el
	// sistema esta en claro congela la eleccion sin decirlo.
	cierto("'Sistema' se resuelve a claro u oscuro, no a si mismo",
	       pielEfectiva(Piel::Sistema) == Piel::Claro || pielEfectiva(Piel::Sistema) == Piel::Oscuro);
	cierto("'Claro' se resuelve a si mismo", pielEfectiva(Piel::Claro) == Piel::Claro);
	cierto("'Oscuro' se resuelve a si mismo", pielEfectiva(Piel::Oscuro) == Piel::Oscuro);
	cierto("los tres tienen nombre", !nombreDePiel(Piel::Sistema).isEmpty() &&
	                                 !nombreDePiel(Piel::Claro).isEmpty() &&
	                                 !nombreDePiel(Piel::Oscuro).isEmpty());

	std::printf("\n");
	if (fallos == 0) { std::printf("BANCO piel: TODO CUADRA\n"); return 0; }
	std::printf("BANCO piel: %d FALLO(S)\n", fallos);
	return 1;
}
