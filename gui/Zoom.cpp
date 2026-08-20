#include "Zoom.h"

#include <QObject>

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
	c.zonaRota = c.bytesRotos > 0;

	// Lo que cuesta tiempo no son los bytes rotos: son los BLOQUES que el disco tiene que
	// intentar y no puede. Se cuentan con el grano del mapa, que es la unidad en la que se
	// midio el dano — usar bytes daria numeros disparatados (64 KB rotos serian 128
	// sectores, o sea seis minutos, cuando el disco los reintenta como un bloque).
	const qint64 grano = m.grano() > 0 ? m.grano() : 65536;
	c.bloquesRotos = (int)((c.bytesRotos + grano - 1) / grano);

	const qint64 sanos = c.bytes - c.bytesRotos;
	const double segSanos = sanos / kBytesPorSegundo;
	c.segundos = (int)(segSanos + c.bloquesRotos * kSegundosPorBloqueRoto + 0.5);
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
