#include "Piel.h"

#include <QApplication>
#include <QGuiApplication>
#include <QPalette>
#include <QSettings>
#include <QStyleHints>

#include <cmath>

namespace {

// De sRGB lineal a sRGB con gamma. La curva tiene DOS tramos y el de abajo es recto: por
// debajo de 0.0031308 la formula con exponente daria valores mas oscuros de la cuenta, y
// justo ahi caen los fondos oscuros de esta piel (papel oscuro = 0.0022 en lineal). O sea
// que saltarse el tramo recto se notaria precisamente donde mas importa.
double gammaSrgb(double c) {
	if (c <= 0.0) return 0.0;
	if (c >= 1.0) return 1.0;
	return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

int a255(double c) {
	const double v = gammaSrgb(c) * 255.0 + 0.5;
	if (v <= 0.0) return 0;
	if (v >= 255.0) return 255;
	return (int)v;
}

}  // namespace

QColor oklchToColor(double L, double C, double hDeg) {
	const double h = hDeg * M_PI / 180.0;
	const double a = C * std::cos(h);
	const double b = C * std::sin(h);

	// Oklab -> LMS (con la raiz cubica deshecha)
	const double l_ = L + 0.3963377774 * a + 0.2158037573 * b;
	const double m_ = L - 0.1055613458 * a - 0.0638541728 * b;
	const double s_ = L - 0.0894841775 * a - 1.2914855480 * b;
	const double l = l_ * l_ * l_;
	const double m = m_ * m_ * m_;
	const double s = s_ * s_ * s_;

	// LMS -> sRGB lineal
	const double r = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
	const double g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
	const double bl = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;

	return QColor(a255(r), a255(g), a255(bl));
}

PielTokens tokensDe(Piel p) {
	PielTokens t;
	if (pielEfectiva(p) == Piel::Oscuro) {
		t.papel  = oklchToColor(0.13,  0.0,  0.0);
		t.panel  = oklchToColor(0.185, 0.0,  0.0);
		t.ink    = oklchToColor(0.97,  0.0,  0.0);
		t.tenue  = oklchToColor(0.62,  0.0,  0.0);
		t.linea  = t.ink;
		// REGLA 1: el rojo SUBE de luminosidad (0.55 -> 0.66) en vez de invertirse.
		t.rojo   = oklchToColor(0.66,  0.21, 25.0);
		// REGLA 2: "leido" es gris MEDIO en oscuro. Fondo, no protagonista.
		t.sano   = oklchToColor(0.36,  0.0,  0.0);
		t.invBg  = t.ink;
		t.invInk = t.papel;
	} else {
		t.papel  = oklchToColor(0.99,  0.0,  0.0);
		t.panel  = oklchToColor(0.96,  0.0,  0.0);
		t.ink    = oklchToColor(0.15,  0.0,  0.0);
		t.tenue  = oklchToColor(0.52,  0.0,  0.0);
		t.linea  = t.ink;
		t.rojo   = oklchToColor(0.55,  0.22, 25.0);
		t.sano   = oklchToColor(0.78,  0.0,  0.0);
		t.invBg  = t.ink;
		t.invInk = t.papel;
	}
	return t;
}

Piel pielEfectiva(Piel p) {
	if (p != Piel::Sistema) return p;
	// Qt 6.5+ sabe el esquema del sistema. Cuando no lo sabe devuelve 'Unknown', y ahi se
	// elige claro a proposito: es lo que esta ventana ha hecho siempre, asi que quien
	// actualice no se encuentra la aplicacion cambiada de color sin haber tocado nada.
	if (QGuiApplication::styleHints() &&
	    QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark)
		return Piel::Oscuro;
	return Piel::Claro;
}

// La ultima piel aplicada de verdad. No es lo mismo que la guardada (ver Piel.h).
static Piel g_piel_puesta = Piel::Sistema;

PielTokens tokensActuales() { return tokensDe(g_piel_puesta); }

void aplicaPiel(QApplication &app, Piel p) {
	g_piel_puesta = p;
	const PielTokens t = tokensDe(p);
	const bool oscuro = pielEfectiva(p) == Piel::Oscuro;

	// FUSION, Y SIEMPRE — no solo en oscuro.
	//
	// El estilo nativo de Windows dibuja algunos controles con el tema del SISTEMA y no
	// mira la paleta de la aplicacion. El sintoma exacto, cazado por el retrato de
	// gui/tests/piel_shot.cpp: con la piel oscura puesta, los recuadros de los QCheckBox
	// SIN MARCAR desaparecian — seguian dibujandose en blanco sobre blanco del tema
	// nativo, o sea invisibles sobre el fondo negro. Las casillas estaban ahi y no habia
	// forma de verlas.
	//
	// Fusion respeta la paleta en todos los controles. Y se pone en las DOS pieles a
	// proposito: si solo se pusiera en oscuro, cambiar de tema cambiaria ademas la FORMA de
	// los controles, y eso parece un fallo aunque no lo sea.
	app.setStyle(QStringLiteral("Fusion"));

	QPalette pal;
	pal.setColor(QPalette::Window, t.papel);
	pal.setColor(QPalette::WindowText, t.ink);
	// 'Base' ES OTRA SUPERFICIE QUE 'Window', y ponerlas al mismo valor fue lo que hizo que
	// la ventana entera se viera como una sola masa negra.
	//
	// Base es el fondo de los campos de texto, las listas y las areas de log; Window es el
	// de la ventana y las cajas. Con los dos en 'papel' no queda NINGUN limite visible entre
	// un campo donde se escribe y el hueco que lo rodea: solo un borde de un pixel, que en
	// oscuro casi no se ve. Juan lo dijo mirandolo, sin abrir el codigo: "se ve terrible,
	// solo negro".
	//
	// Y lo llamativo es que la paleta YA tenia el valor bueno: 't.panel' (L=0.185 contra
	// 0.13) existe desde el primer dia y solo se usaba en botones y tooltips. El sistema de
	// color estaba bien pensado y mal cableado; no hizo falta inventar ningun color.
	pal.setColor(QPalette::Base, t.panel);
	// Y entonces AlternateBase tiene que separarse de Base, o las filas alternas de una
	// lista dejan de alternar. Vuelve al fondo de la ventana, que es el contraste natural.
	pal.setColor(QPalette::AlternateBase, t.papel);
	pal.setColor(QPalette::Text, t.ink);
	pal.setColor(QPalette::PlaceholderText, t.tenue);
	pal.setColor(QPalette::Button, t.panel);
	pal.setColor(QPalette::ButtonText, t.ink);
	pal.setColor(QPalette::ToolTipBase, t.panel);
	pal.setColor(QPalette::ToolTipText, t.ink);
	pal.setColor(QPalette::Highlight, t.invBg);
	pal.setColor(QPalette::HighlightedText, t.invInk);
	pal.setColor(QPalette::Link, t.rojo);
	pal.setColor(QPalette::BrightText, t.rojo);

	// LOS CINCO ROLES DE RELIEVE, que es facil dejarse y no perdona.
	//
	// Light/Midlight/Mid/Dark/Shadow no pintan texto ni fondos: pintan BORDES. Fusion los
	// usa para el marco de los indicadores de QCheckBox y QRadioButton, para los surcos de
	// las barras y para los relieves. Si no se ponen, Qt los deriva de 'Button' — y con un
	// boton casi negro salen casi negros, o sea invisibles sobre fondo negro.
	//
	// El sintoma exacto, cazado por el retrato de gui/tests/piel_shot.cpp: con la piel
	// oscura, los recuadros de las casillas SIN MARCAR desaparecian. Las casillas seguian
	// ahi y respondian al raton; simplemente no habia forma de verlas. Una paleta a medias
	// no da error: deja que Qt invente el resto.
	//
	// En oscuro el relieve tiene que ir hacia ARRIBA (mas claro que el fondo) y en claro
	// hacia abajo, que es al reves de lo que sugiere el nombre de cada rol.
	if (oscuro) {
		pal.setColor(QPalette::Light,    oklchToColor(0.52, 0.0, 0.0));
		pal.setColor(QPalette::Midlight, oklchToColor(0.44, 0.0, 0.0));
		pal.setColor(QPalette::Mid,      oklchToColor(0.62, 0.0, 0.0));
		pal.setColor(QPalette::Dark,     oklchToColor(0.72, 0.0, 0.0));
		pal.setColor(QPalette::Shadow,   oklchToColor(0.30, 0.0, 0.0));
	} else {
		pal.setColor(QPalette::Light,    oklchToColor(1.00, 0.0, 0.0));
		pal.setColor(QPalette::Midlight, oklchToColor(0.92, 0.0, 0.0));
		pal.setColor(QPalette::Mid,      oklchToColor(0.62, 0.0, 0.0));
		pal.setColor(QPalette::Dark,     oklchToColor(0.45, 0.0, 0.0));
		pal.setColor(QPalette::Shadow,   oklchToColor(0.25, 0.0, 0.0));
	}
	// Lo deshabilitado NO puede quedarse con el color de lo habilitado: la deuda 2 de esta
	// ventana fue justo eso —un control apagado que seguia leyendose como activo— y sin
	// tocar el grupo Disabled la paleta lo repite.
	pal.setColor(QPalette::Disabled, QPalette::WindowText, t.tenue);
	pal.setColor(QPalette::Disabled, QPalette::Text, t.tenue);
	pal.setColor(QPalette::Disabled, QPalette::ButtonText, t.tenue);
	app.setPalette(pal);

	// La hoja de estilo es DELIBERADAMENTE corta. Solo lo que la paleta no alcanza:
	// bordes de los campos y del panel de log. Rehacer aqui todos los controles daria una
	// ventana que no se parece a ninguna otra del sistema y que se rompe en cada version
	// de Qt.
	const QString ink = t.ink.name();
	const QString papel = t.papel.name();
	const QString panel = t.panel.name();
	const QString tenue = t.tenue.name();
	app.setStyleSheet(QString(
		// TODO LO QUE SE ESCRIBE O SE ELIGE COMPARTE SUPERFICIE, y esa superficie NO es la
		// de la ventana. Esta regla decia '%1' —papel, el fondo de la ventana— y era la
		// segunda mitad del problema del "todo negro": aunque la paleta ya diera 'panel'
		// para Base, esta hoja lo pisaba y devolvia los campos al fondo.
		//
		// Solo las areas de texto se salvaban, por una regla suelta mas abajo que ahora
		// sobra. Medido antes de tocar nada: un QLineEdit daba 7,7,7 y el area de log
		// 19,19,19 — dos controles del mismo tipo con superficies distintas, sin ninguna
		// razon de diseno detras.
		"QLineEdit, QPlainTextEdit, QTextEdit, QComboBox, QAbstractSpinBox {"
		"  background: %5; color: %2; border: 1px solid %3; padding: 2px 4px; }"
		"QLineEdit:disabled, QComboBox:disabled { color: %4; border-color: %4; }"
		"QGroupBox { border: 1px solid %3; margin-top: 8px; }"
		"QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 3px; }"

		// EL MARCO DE LAS CASILLAS, dicho a mano y no dejado a Fusion.
		//
		// Fusion dibuja el borde del indicador OSCURECIENDO el fondo, y oscurecer un fondo
		// que ya es casi negro no produce contraste: medido pixel a pixel, en la piel
		// oscura el borde salia 050505 sobre un papel 070707. Dos niveles de diferencia
		// sobre 255 — las casillas sin marcar estaban ahi, respondian al raton, y no habia
		// forma humana de verlas. Ningun rol de la paleta lo arregla porque el color no
		// sale de la paleta: sale de una operacion sobre ella.
		//
		// El estado marcado se pinta como un BLOQUE MACIZO en vez del palomito nativo. Es
		// deliberado: al estilizar el indicador se pierde el dibujo del sistema de todas
		// formas, y un bloque solido encaja con la direccion visual elegida —donde lo
		// seleccionado es siempre un rectangulo invertido— y se lee igual de bien en las
		// dos pieles y en blanco y negro.
		"QCheckBox::indicator, QRadioButton::indicator {"
		"  width: 13px; height: 13px; border: 2px solid %2; background: %1; }"
		"QRadioButton::indicator { border-radius: 8px; }"
		"QCheckBox::indicator:checked, QRadioButton::indicator:checked { background: %2; }"
		"QCheckBox::indicator:disabled, QRadioButton::indicator:disabled {"
		"  border-color: %4; background: %1; }"
		"QCheckBox::indicator:checked:disabled { background: %4; }")
		.arg(papel, ink, oscuro ? t.tenue.name() : t.ink.name(), tenue, panel));
}

Piel pielGuardada() {
	QSettings s;
	const int v = s.value("apariencia/piel", (int)Piel::Sistema).toInt();
	if (v == (int)Piel::Claro) return Piel::Claro;
	if (v == (int)Piel::Oscuro) return Piel::Oscuro;
	return Piel::Sistema;
}

void guardaPiel(Piel p) {
	QSettings s;
	s.setValue("apariencia/piel", (int)p);
}

QString nombreDePiel(Piel p) {
	switch (p) {
		case Piel::Claro:  return QStringLiteral("Claro");
		case Piel::Oscuro: return QStringLiteral("Oscuro");
		default:           return QStringLiteral("Seguir al sistema");
	}
}
