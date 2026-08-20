#include "MapaModelo.h"

#include <QFile>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>

namespace {

// Funde los tramos que se tocan o se solapan. Sin esto, un mapa de 4,8 MB de lineas deja
// decenas de miles de tramos consecutivos y cada consulta los recorre uno a uno.
void ordenaYFunde(QVector<TramoMalo> &v) {
	std::sort(v.begin(), v.end(), [](const TramoMalo &a, const TramoMalo &b) {
		return a.beg < b.beg;
	});
	QVector<TramoMalo> out;
	for (const TramoMalo &t : v) {
		if (!out.isEmpty() && t.beg <= out.back().end) {
			if (t.end > out.back().end) out.back().end = t.end;
		} else {
			out.push_back(t);
		}
	}
	v = out;
}

// Bytes de [beg,end) que caen dentro de los tramos de 'v', que llega ordenado y fundido.
qint64 solapeTotal(const QVector<TramoMalo> &v, qint64 beg, qint64 end) {
	if (beg >= end || v.isEmpty()) return 0;
	// Primer tramo que puede tocar: el primero cuyo final supere 'beg'.
	auto it = std::lower_bound(v.begin(), v.end(), beg,
	                           [](const TramoMalo &t, qint64 x) { return t.end <= x; });
	qint64 suma = 0;
	for (; it != v.end() && it->beg < end; ++it) {
		const qint64 a = std::max(it->beg, beg);
		const qint64 b = std::min(it->end, end);
		if (b > a) suma += b - a;
	}
	return suma;
}

}  // namespace

bool MapaModelo::leeMapa(const QString &ruta) {
	QFile f(ruta);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;

	tramos_.clear();
	cubierto_.clear();
	grano_ = 0;
	desde_ = 0;
	hasta_ = 0;
	bytes_malos_ = 0;

	bool primero = true;
	QTextStream in(&f);
	while (!in.atEnd()) {
		const QString linea = in.readLine().trimmed();
		if (linea.isEmpty() || linea.startsWith('#')) continue;
		const QStringList c = linea.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
		if (c.size() < 3) continue;
		bool ok1 = false, ok2 = false;
		const qint64 off = c[0].toLongLong(&ok1);
		const qint64 len = c[1].toLongLong(&ok2);
		if (!ok1 || !ok2 || len <= 0 || off < 0) continue;
		const QChar estado = c[2].at(0);

		if (primero) { desde_ = off; hasta_ = off + len; primero = false; }
		else { desde_ = std::min(desde_, off); hasta_ = std::max(hasta_, off + len); }

		// El grano es el bloque MAS FINO que se midio, no el mas comun: es hasta donde
		// llega la resolucion del mapa en su mejor caso, y por debajo de eso no hay nada
		// mas que contar.
		if (grano_ == 0 || len < grano_) grano_ = len;

		cubierto_.push_back({ off, off + len });
		// Todo lo que no sea '+' es ilegible, incluida la 'z' de "salio todo ceros".
		if (estado != '+') tramos_.push_back({ off, off + len });
	}
	f.close();

	ordenaYFunde(tramos_);
	ordenaYFunde(cubierto_);
	for (const TramoMalo &t : tramos_) bytes_malos_ += t.end - t.beg;
	return true;
}

void MapaModelo::ponClips(const QVector<TramoClip> &clips) {
	clips_ = clips;
	std::sort(clips_.begin(), clips_.end(), [](const TramoClip &a, const TramoClip &b) {
		return a.beg < b.beg;
	});
}

qint64 MapaModelo::malosEn(qint64 beg, qint64 end) const {
	return solapeTotal(tramos_, beg, end);
}

QVector<CeldaMapa> MapaModelo::celdas(qint64 base, qint64 span, int n) const {
	QVector<CeldaMapa> out;
	if (n <= 0 || span <= 0) return out;
	out.reserve(n);

	// El reparto se hace con el BORDE de cada celda calculado desde el total, no sumando
	// un ancho fijo. Con un ancho fijo redondeado, n celdas no suman 'span' y la ultima
	// queda corrida — sobre 599 GB y 80 celdas, el error se acumula en gigabytes.
	for (int i = 0; i < n; i++) {
		CeldaMapa c;
		c.off = base + (qint64)((double)span * i / n);
		const qint64 fin = base + (qint64)((double)span * (i + 1) / n);
		c.span = fin - c.off;
		if (c.span <= 0) c.span = 1;

		const qint64 malos = malosEn(c.off, c.off + c.span);
		c.todoRoto = malos >= c.span;
		c.algoRoto = malos > 0 && !c.todoRoto;

		// Sin medir NO es sano. Se comprueba contra lo que el mapa cubre de verdad, no
		// contra el rango total: entre el primer y el ultimo offset puede haber huecos de
		// los que nadie dijo nada.
		const qint64 cubre = solapeTotal(cubierto_, c.off, c.off + c.span);
		c.sinDato = cubre * 2 < c.span;   // menos de la mitad medida

		if (!clips_.isEmpty()) {
			auto it = std::lower_bound(clips_.begin(), clips_.end(), c.off,
			                           [](const TramoClip &t, qint64 x) { return t.end <= x; });
			c.conVideo = (it != clips_.end() && it->beg < c.off + c.span);
		}
		out.push_back(c);
	}
	return out;
}

int MapaModelo::clipsEn(qint64 beg, qint64 end) const {
	if (clips_.isEmpty() || beg >= end) return 0;
	// Se cuenta el clip que SOLAPA, no el que empieza dentro: un video de 2 GB que arranca
	// antes de la zona rota y la cruza tambien se pierde por ella, y no contarlo dejaria el
	// plan diciendo "0 clips" justo en el caso mas caro.
	auto it = std::lower_bound(clips_.begin(), clips_.end(), beg,
	                           [](const TramoClip &t, qint64 x) { return t.end <= x; });
	int n = 0;
	for (; it != clips_.end() && it->beg < end; ++it) n++;
	return n;
}
