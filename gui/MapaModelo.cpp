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

// HEXADECIMAL TAMBIEN, QUE ES COMO LO ESCRIBE ddrescue.
//
// 'toLongLong' sin base no entiende "0x100000": devuelve ok=false y la linea entera se
// descarta. Con el mapa de este rescate no se noto nunca, porque el clonador de aqui lo
// escribe en decimal — pero un mapfile de ddrescue, que es el formato mas extendido que
// existe, habria salido con CERO tramos. Y un mapa vacio no se lee como "no lo pude
// entender": se lee como "aqui no hay ningun dano". Es el peor fallo que puede tener esta
// clase, porque el error se presenta como una buena noticia.
//
// El motor tiene exactamente el mismo agujero con su sscanf("%lld"), y se arregla igual.
qint64 numeroDeMapa(const QString &s, bool *ok) {
	if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
		return s.mid(2).toLongLong(ok, 16);
	return s.toLongLong(ok, 10);
}

}  // namespace

bool MapaModelo::leeMapa(const QString &ruta, qint64 origenPedido) {
	// LIMPIAR PRIMERO, y no despues de comprobar que se puede abrir.
	//
	// Al reves —que es como estaba— un mapa que no se puede leer deja EL ANTERIOR intacto,
	// y la ventana se reutiliza para varias imagenes. La secuencia: abrir el mapa de A,
	// cambiar la ruta a B (que no tiene mapa), abrir. Sale el aviso de que B no se pudo
	// leer y detras se queda el mapa de A, mientras la lupa ya lee bytes de B. Dano de un
	// medio y bytes de otro, sin un solo error.
	tramos_.clear();
	cubierto_.clear();
	clips_.clear();
	grano_ = 0;
	desde_ = 0;
	hasta_ = 0;
	bytes_malos_ = 0;
	origen_ = 0;
	conteo_.clear();

	QFile f(ruta);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;

	// EL ORIGEN: LOS OFFSETS DEL MAPA SON DEL DISCO, NO DE LA IMAGEN.
	//
	// El clonador escribe la imagen desde su byte 0 pero apunta en el mapa el offset que el
	// bloque tenia EN EL DISCO (clonar.ps1 escribe en '$pos - $inicio' y anota '$pos'). Con
	// un clon hecho desde el GB 1 —el del rescate real— eso son 1.073.741.824 bytes de
	// diferencia en todos y cada uno de los offsets.
	//
	// El motor ya lo sabia y lo corregia: 'readDamageMap' deduce el origen del offset mas
	// bajo y lo resta, y existe '-map-origin' para forzarlo. Esta clase no lo hacia, y era
	// el fallo mas caro de la ventana: la lupa leia 1 GB mas alla del sitio que estaba
	// senalando y devolvia bytes REALES y PLAUSIBLES del lugar equivocado; el plan
	// exportado afirmaba "los offsets son de la IMAGEN" sobre offsets de disco; y el mismo
	// sitio salia con un numero aqui y con otro en '-recovery-plan' y en el censo.
	//
	// Se lee todo primero para poder deducir el minimo, igual que hace el motor.
	struct Cruda { qint64 off, len; bool mala; };
	QVector<Cruda> crudas;
	qint64 minimo = -1;

	QTextStream in(&f);
	while (!in.atEnd()) {
		const QString linea = in.readLine().trimmed();
		if (linea.isEmpty() || linea.startsWith('#')) continue;
		const QStringList c = linea.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
		if (c.size() < 3) continue;
		bool ok1 = false, ok2 = false;
		const qint64 off = numeroDeMapa(c[0], &ok1);
		const qint64 len = numeroDeMapa(c[1], &ok2);
		if (!ok1 || !ok2 || len <= 0 || off < 0) continue;
		const QChar estado = c[2].at(0);
		if (minimo < 0 || off < minimo) minimo = off;
		// Todo lo que no sea '+' es ilegible, incluida la 'z' de "salio todo ceros".
		crudas.push_back({ off, len, estado != '+' });
	}
	f.close();
	// Un fichero que existe pero del que no sale NI UNA linea es un fracaso, no un mapa
	// limpio: devolver "true" con cero tramos pintaria el disco entero de verde sobre un
	// formato que no supimos leer.
	if (crudas.isEmpty()) return false;

	origen_ = (origenPedido >= 0) ? origenPedido : (minimo > 0 ? minimo : 0);

	bool primero = true;
	for (const Cruda &c : crudas) {
		const qint64 off = c.off - origen_;
		if (off < 0) continue;   // por delante del origen pedido: no es de esta imagen
		if (primero) { desde_ = off; hasta_ = off + c.len; primero = false; }
		else { desde_ = std::min(desde_, off); hasta_ = std::max(hasta_, off + c.len); }

		// EL GRANO ES EL MAS COMUN, no el mas fino.
		//
		// El mas fino es el minimo global, y con eso basta UNA entrada de cola corta —el
		// clonador escribe el ultimo bloque recortado— para que el grano se desplome a unos
		// cientos de bytes y el fondo del zoom desaparezca. Medido sobre el mapa real: hay
		// 153.322 tramos de 4 MB y 61.484 de 64 KB, o sea que el 71 % del disco se midio a
		// 4 MB y decir "el mapa mide en bloques de 64 KB" era falso para casi todo. Peor:
		// el coste de leer contaba bloques rotos dividiendo por 64 KB, o sea 64 veces mas
		// bloques de los que el clonador registro, e inflaba el tiempo por 64.
		conteo_[c.len]++;

		cubierto_.push_back({ off, off + c.len });
		if (c.mala) tramos_.push_back({ off, off + c.len });
	}

	qint64 masComun = 0, veces = 0;
	for (auto it = conteo_.constBegin(); it != conteo_.constEnd(); ++it) {
		if (it.value() > veces || (it.value() == veces && it.key() < masComun)) {
			veces = it.value();
			masComun = it.key();
		}
	}
	grano_ = masComun;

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
	// Y se DESCARTAN los anidados. Las busquedas usan lower_bound con el predicado
	// 't.end <= x', que exige que 'end' no decrezca; ordenar solo por 'beg' no lo garantiza,
	// y con un clip dentro de otro la secuencia deja de estar particionada y la busqueda se
	// salta el contenedor. Medido: clips {[0, 3 GB), [1000, 2000)} y consulta [5000, 6000)
	// daban 0 clips cuando la respuesta es 1. El censo real no tiene anidados, pero la clase
	// acepta cualquier vector y no puede fiarse de eso.
	QVector<TramoClip> limpio;
	for (const TramoClip &c : clips_) {
		if (!limpio.isEmpty() && c.end <= limpio.back().end) continue;   // dentro del anterior
		limpio.push_back(c);
	}
	clips_ = limpio;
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
		c.bytesRotos = malos;
		c.bytesSinMedir = c.span - cubre;
		// SIN MEDIR CON UN SOLO BYTE BASTA para no poder decir "esto esta bien". El umbral
		// del 50 % que habia dejaba pintar como SANA una celda con el 49 % sin medir — en el
		// nivel 0 del disco real, 3,6 GB de territorio del que nadie dijo nada, en verde. Es
		// el mismo argumento de la muesca aplicado al otro caso: la celda tiene que poder
		// decir "aqui falta informacion" sin pretender decir cuanta.
		c.sinDato = cubre < c.span;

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

int MapaModelo::clipsEnRotos(qint64 beg, qint64 end) const {
	if (clips_.isEmpty() || beg >= end) return 0;
	// Se recorren los tramos ROTOS que caen en la ventana y se cuentan los clips que tocan
	// alguno, sin repetir: un clip que cruza dos tramos rotos sigue siendo un clip.
	auto it = std::lower_bound(tramos_.begin(), tramos_.end(), beg,
	                           [](const TramoMalo &t, qint64 x) { return t.end <= x; });
	QVector<int> vistos;
	int n = 0;
	for (; it != tramos_.end() && it->beg < end; ++it) {
		const qint64 a = std::max(it->beg, beg), b = std::min(it->end, end);
		if (b <= a) continue;
		for (int k = 0; k < clips_.size(); k++) {
			if (clips_[k].beg >= b || clips_[k].end <= a) continue;
			if (!vistos.contains(k)) { vistos.push_back(k); n++; }
		}
	}
	return n;
}

qint64 MapaModelo::sinMedirEn(qint64 beg, qint64 end) const {
	if (beg >= end) return 0;
	const qint64 cubre = solapeTotal(cubierto_, beg, end);
	return (end - beg) - cubre;
}
