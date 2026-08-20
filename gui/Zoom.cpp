#include "Zoom.h"

#include <QObject>

#include <cmath>

namespace {

// Lo que da un disco sano leyendo seguido. No hace falta afinarlo: en las zonas sanas el
// tiempo sale por debajo del segundo con cualquier cifra razonable, y lo que decide en las
// rotas son los reintentos, no la velocidad.
const double kBytesPorSegundo = 120.0 * 1024 * 1024;

// Lo que cuesta un bloque que el disco NO puede dar. Sale de una medida real: durante el
// rescate, los eventos de bloque defectuoso del disco P: salian uno cada TRES SEGUNDOS.
// Ese es el reintento del disco antes de rendirse, y es lo que convierte "leer 16 KB" en
// "tener el disco tres minutos peleando".
const int kSegundosPorBloqueRoto = 3;

}  // namespace

// --- la ruta -------------------------------------------------------------------------

void RutaZoom::arranca(qint64 base, qint64 span) {
	pila_.clear();
	if (span > 0) pila_.push_back({ base, span });
}

bool RutaZoom::baja(qint64 base, qint64 span) {
	if (pila_.isEmpty() || span <= 0) return false;
	const PasoRuta &a = pila_.back();
	// Bajar es quedarse con un trozo de lo que se esta mirando. Un tramo que se sale no es
	// bajar: es saltar a otro sitio, y entonces "volver" dejaria de significar nada.
	if (base < a.base || base + span > a.base + a.span) return false;
	// Bajar al mismo tramo no es bajar. Sin esta guarda, pulsar la unica celda de un nivel
	// de una sola celda apila niveles identicos hasta el infinito.
	if (base == a.base && span == a.span) return false;
	pila_.push_back({ base, span });
	return true;
}

void RutaZoom::vuelveA(int nivel) {
	if (nivel < 0) nivel = 0;
	while ((int)pila_.size() - 1 > nivel && pila_.size() > 1) pila_.pop_back();
}

void RutaZoom::sube() {
	if (pila_.size() > 1) pila_.pop_back();
}

PasoRuta RutaZoom::actual() const {
	return pila_.isEmpty() ? PasoRuta{} : pila_.back();
}

// --- el coste ------------------------------------------------------------------------

CosteLectura calculaCoste(const MapaModelo &m, qint64 off, qint64 span) {
	CosteLectura c;
	if (span <= 0) return c;
	c.bytes = span;
	c.bytesRotos = m.malosEn(off, off + span);
	c.sinMedir = m.sinMedirEn(off, off + span);
	// SIN MEDIR TAMBIEN ES RIESGO. Un tramo del que el mapa no dice nada no es una zona
	// sana: es territorio desconocido, y puede ser justo el que el clonador no llego a
	// intentar. Contarlo como sano hacia que el dialogo dijera "esta zona se clono sin
	// problemas", "sin riesgo", con el boton Leer por defecto y la casilla de no volver a
	// preguntar habilitada — autorizando a forzar lo desconocido con etiqueta de seguro.
	//
	// Pero NO HABER MAPA es otra cosa distinta, y meterlas en el mismo saco convertia el
	// aviso en ruido: sin mapa cargado, TODA lectura salia como "lo fuerza", y un aviso que
	// suena siempre deja de leerse — con lo que el dia que avise de verdad sobre una zona
	// que ya fallo, tampoco lo va a leer nadie. Sin mapa no se puede afirmar que haya dano
	// ni que no lo haya: se sigue pidiendo permiso, pero sin inventarse un dano que nadie
	// midio. Con mapa y un hueco dentro, eso si es riesgo y se dice.
	c.zonaRota = !m.vacio() && (c.bytesRotos > 0 || c.sinMedir > 0);

	// Lo que cuesta tiempo no son los bytes rotos: son los BLOQUES que el disco tiene que
	// intentar y no puede. Se cuentan con el grano del mapa, que es la unidad en la que se
	// midio el dano — usar bytes daria numeros disparatados (64 KB rotos serian 128
	// sectores, o sea seis minutos, cuando el disco los reintenta como un bloque).
	const qint64 grano = m.grano() > 0 ? m.grano() : 65536;
	const qint64 bloques = (c.bytesRotos + grano - 1) / grano;
	c.bloquesRotos = bloques > 2147483647LL ? 2147483647 : (int)bloques;

	const qint64 sanos = c.bytes - c.bytesRotos;
	const double segSanos = sanos / kBytesPorSegundo;
	// EN DOBLE, Y REDONDEANDO HACIA ARRIBA.
	//
	// En int desborda: con un grano pequeno —y el grano sale de la linea mas corta del
	// fichero— los bloques rotos llegan a mil millones, y 'bloques * 3' en int da un numero
	// NEGATIVO. Medido: 643 GB rotos con grano 512 daban -526.385.151 segundos, y
	// textoTiempo lo traducia a "menos de 1 s" para una lectura de 119 anos. El peor
	// resultado posible de un aviso de coste: tranquilizador y al reves.
	//
	// Y se redondea hacia ARRIBA, como promete el comentario de textoTiempo: prometer menos
	// de lo que puede tardar es peor que pasarse.
	const double total = segSanos + (double)c.bloquesRotos * kSegundosPorBloqueRoto;
	c.segundos = (total >= 2147483647.0) ? 2147483647 : (int)std::ceil(total);
	c.estimado = true;
	return c;
}

QString textoTiempo(const CosteLectura &c) {
	// Se redondea hacia ARRIBA y se dice "hasta". Prometer menos de lo que puede tardar es
	// peor que pasarse: quien acepta esperando un segundo y se queda tres minutos con el
	// disco peleando no vuelve a fiarse del aviso.
	if (c.segundos <= 1) return QObject::tr("menos de 1 s");
	if (c.segundos < 60) return QObject::tr("hasta %1 s").arg(c.segundos);
	const int min = (c.segundos + 59) / 60;
	return QObject::tr("hasta %1 min").arg(min);
}

QString textoRiesgo(const CosteLectura &c) {
	return c.zonaRota ? QObject::tr("lo fuerza") : QObject::tr("sin riesgo");
}
