#pragma once

#include <QColor>
#include <QString>

// v0.5 — LAS DOS PIELES.
//
// Paso 1 de DISENO-APARIENCIA.md: el tema claro y el oscuro, con los tokens al valor
// exacto que fija ese documento. Es lo primero que se construye porque no toca ni una
// linea de logica — solo colores— y es lo que mas se nota.
//
// POR QUE LOS COLORES SE ESCRIBEN EN OKLCH Y NO EN HEX. El documento de diseno los fija
// en oklch, que es el espacio donde "subir la luminosidad sin cambiar el tono" significa
// literalmente sumar a un numero. Copiarlos a mano como #RRGGBB obligaria a convertir
// nueve colores a ojo, y a repetir esa conversion cada vez que se ajuste uno: exactamente
// la clase de trabajo manual que acaba con un token distinto del que dice la
// especificacion y sin que nadie lo note. Aqui entran tal cual y los convierte el
// programa, con su propio banco (gui/tests/test_piel.cpp).
//
// LAS TRES REGLAS DE LA ESPECIFICACION, que no son automaticas y estan aplicadas abajo:
//   1. El rojo NO se invierte, SUBE de luminosidad: 0.55 -> 0.66. Invertirlo lo apagaria
//      contra el negro.
//   2. El gris "leido" es fondo, nunca protagonista: 0.78 en claro, 0.36 en oscuro.
//   3. Las dos pieles tienen que aguantar en blanco y negro, porque los informes se
//      imprimen. El rojo se distingue del negro por saturacion, no solo por tono.

class QApplication;

// Un color de OKLCH a sRGB de 8 bits.
//
// 'L' es 0..1, 'C' el croma (0 = gris) y 'h' el tono en grados. Los canales que se salgan
// del gamut se recortan a [0,1] — que es lo que hace cualquier navegador, y aqui no hay
// ninguno cerca del borde.
QColor oklchToColor(double L, double C, double hDeg);

// Los nueve tokens de una piel. Mismos nombres que las variables CSS del documento para
// que se puedan comparar de un vistazo.
struct PielTokens {
	QColor papel;    // fondo de la ventana
	QColor panel;    // fondo de un panel dentro de la ventana
	QColor ink;      // texto y lineas
	QColor tenue;    // texto secundario
	QColor linea;    // bordes (= ink; se nombra aparte porque el diseno los distingue)
	QColor rojo;     // el unico acento: dano, avisos, lo que hay que mirar
	QColor sano;     // "leido bien" en el mapa. Fondo, nunca protagonista
	QColor invBg;    // fondo invertido, para lo seleccionado
	QColor invInk;   // texto sobre invBg
};

enum class Piel {
	Sistema = 0,   // seguir al sistema operativo
	Claro = 1,
	Oscuro = 2,
};

// Los tokens de una piel. 'Sistema' devuelve los de la que toque segun el sistema.
PielTokens tokensDe(Piel p);

// Que piel toca de verdad: resuelve 'Sistema' preguntando al sistema operativo. Si el
// sistema no lo dice (Qt devuelve 'Unknown'), se queda en claro — que es el defecto
// historico de esta ventana y no sorprende a nadie.
Piel pielEfectiva(Piel p);

// Aplica la piel a toda la aplicacion: paleta + hoja de estilo.
void aplicaPiel(QApplication &app, Piel p);

// Persistencia. Se guarda la eleccion TAL CUAL —incluido 'Sistema'—, no la resuelta: si
// alguien pide seguir al sistema, tiene que seguir siguiendolo cuando el sistema cambie.
Piel pielGuardada();
void guardaPiel(Piel p);

// Para el desplegable y para el banco.
QString nombreDePiel(Piel p);
