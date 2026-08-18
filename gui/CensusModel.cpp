#include "CensusModel.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

#include <cmath>
#include <cstring>
#include <limits>

// LECTOR DE LOS TRES CENSOS.
//
// Lo unico que este fichero puede dar por cierto es que el JSON existe. Lo escribio una
// corrida sobre una imagen de un disco moribundo y puede estar cortado a la mitad (se acabo
// el sitio, se colgo la maquina, el antivirus se lo llevo), traer numeros absurdos, o venir
// de una version del motor MAS VIEJA que este codigo — que es exactamente el caso del censo
// real de casos/rescate-2026-08/, escrito antes de que existiera la regla de alineacion.
// Por eso aqui no se lanza nunca, no se rellena ningun hueco con un numero inventado, y
// todo lo que no se pudo leer vale 0 o vacio.

namespace {

// Tope de lectura del sidecar. Un censo se lee ENTERO en memoria y esto corre dentro de la
// ventana, asi que hay que poner un techo: un '.json' de 4 GB (basura, o un fichero que no
// es un censo) no puede tumbar la interfaz antes de que nadie pueda decir que pasa.
// 128 MB da de sobra: el censo mas gordo del repo son 275 KB y el del rescate real —1015
// clips— son 297 KB. Si algun dia hace falta mas, el arreglo no es subir el numero sino
// leer por trozos.
constexpr qint64 kMaxCensusBytes = 128LL * 1024 * 1024;

// Un sector son 512 bytes. Ver la nota larga de looksSuspicious() abajo.
constexpr qint64 kSectorBytes = 512;

// Rango donde un double representa enteros EXACTOS (2^53 ~ 9,007e15). Los offsets reales
// llegan a 6,4e11 (el disco de 643 GB del rescate), asi que caben de sobra; lo de fuera es
// basura y se trata como tal.
constexpr double kExactIntLimit = 9.0e15;

// LOS DOS "NO SE SABE" DE ESTE FICHERO.
//
// Hasta esta tanda, un entero que no cabia en 'int' se recortaba a INT_MAX (clampInt), o sea
// que la interfaz AFIRMABA una cifra que nadie midio. Medido con los binarios ya construidos
// de gui/build (2026-08-18 04:37, sin recompilar nada): test_censusmodel.exe pintaba la fila
// "[2147483647] off=0 end=0 ..." y daba por bueno "ok index enorme -> INT_MAX, sin
// desbordar", con el censo diciendo 99.999.999.999.999. El caro era 'continuation_of':
// recortado, status() escribia "continuacion del clip 2147483647", un parentesco inventado
// entre dos clips que nadie relaciono.
//
// El modulo hermano, nacido en el mismo commit 9e44b38, ya hacia lo contrario:
// CheckReport.cpp:101 readInt() devuelve -1 = "no se sabe" y quien pinta lo respeta
// (MainWindow.cpp:1035, 'if (r.expected >= 0)'). Aqui se copia ese contrato. Es la trampa 93
// de BITACORA.md otra vez: un dato que no se pudo leer no absuelve a nadie ni inventa nada.
//
// 'continuation_of' necesita un valor propio porque el -1 ya esta ocupado: significa "no es
// continuacion de ningun clip". El -2 es "venia un numero y no se pudo leer". Todo lo que hoy
// lee ese campo pregunta '>= 0' (solo status(), en este mismo fichero), asi que el -2 no
// puede colarse en ningun sitio como si fuera el numero de un clip.
constexpr int kIndexUnknown = -1;
constexpr int kContUnknown  = -2;

// --- acceso al JSON, siempre a la defensiva -----------------------------------------
//
// Todas las claves entran como 'const char*' y se convierten aqui a QString a proposito:
// QJsonObject::value() tiene varias sobrecargas (QString, QStringView, QLatin1StringView) y
// pasarle un literal crudo deja la eleccion a las reglas de conversion del compilador. Una
// sola conversion explicita en un sitio quita esa duda de todo el fichero.

QJsonValue jval(const QJsonObject& o, const char* key) {
	return o.value(QString::fromLatin1(key));
}

bool jhas(const QJsonObject& o, const char* key) {
	return o.contains(QString::fromLatin1(key));
}

// Numero, solo si de verdad hay un numero. Se acepta tambien la forma en texto ("123")
// porque un censo escrito a mano o por una herramienta de terceros la usa, pero NO se
// acepta lo que no se puede convertir: ahi devuelve false y el llamante pone su defecto.
bool jnum(const QJsonObject& o, const char* key, double* out) {
	const QJsonValue v = jval(o, key);
	double d = 0;
	if (v.isDouble()) {
		d = v.toDouble();
	} else if (v.isString()) {
		bool ok = false;
		d = v.toString().trimmed().toDouble(&ok);
		if (!ok) return false;
	} else {
		return false;
	}
	// Un 'inf' o un 'NaN' colado en el JSON convierte cualquier cuenta posterior en basura
	// silenciosa; mejor tratarlo como "no se pudo leer".
	if (!std::isfinite(d)) return false;
	*out = d;
	return true;
}

qint64 jint64(const QJsonObject& o, const char* key, qint64 def = 0) {
	double d = 0;
	if (!jnum(o, key, &d)) return def;
	// Fuera del rango exacto ya no se sabe QUE numero era. Devolver el defecto es la regla
	// de la casa (lo que no se pudo leer vale 0) y ademas evita el cast desbordado, que en
	// C++ es comportamiento indefinido: en la practica saca un numero cualquiera con pinta
	// de valido, que es justo lo que este programa no puede permitirse enseñar.
	if (d < -kExactIntLimit || d > kExactIntLimit) return def;
	return static_cast<qint64>(d);
}

// TRES desenlaces al leer un entero del censo, no dos: no venia, venia pero no se puede
// representar (fuera de 'int', o por debajo del minimo que tiene sentido para ese campo), o
// se leyo. El que faltaba era el de en medio: clampInt() lo convertia en INT_MAX, que es el
// unico de los tres que se lee como una medida de verdad.
enum class IntRead { Absent, Unreadable, Ok };

IntRead readIntField(const QJsonObject& o, const char* key, int lo, int* out) {
	double d = 0;
	if (!jnum(o, key, &d)) return IntRead::Absent;
	// Se compara en 'double' antes de cualquier cast: asi no hay conversion que pueda
	// desbordar (en C++ eso es comportamiento indefinido y saca un numero con pinta de
	// valido, justo lo que este programa no puede ensenar). INT_MAX cabe exacto en un
	// double, o sea que el limite de arriba se compara sin perder nada.
	if (d < static_cast<double>(lo)) return IntRead::Unreadable;
	if (d > static_cast<double>(std::numeric_limits<int>::max())) return IntRead::Unreadable;
	*out = static_cast<int>(d);
	return IntRead::Ok;
}

// El indice del clip. Un 'idx' ausente, negativo o que no cabe en 'int' no es "el clip 0":
// es un censo que no dice cual es. Antes lo eran los dos, y los dos estan medidos en
// test_censusmodel.exe: el -3 salia como 0 (haciendose pasar por la primera grabacion de la
// imagen) y el 99.999.999.999.999 como 2147483647.
int readIndex(const QJsonObject& o, const char* key) {
	int v = 0;
	return readIntField(o, key, 0, &v) == IntRead::Ok ? v : kIndexUnknown;
}

// 'continuation_of' distingue TRES cosas, por eso recortarlo no valia:
//   >= 0  el clip del que este es continuacion
//   -1    no es continuacion de ninguno. Es lo que escribe el motor, y tambien lo que vale
//         cuando el campo no viene: el censo generico de MP4 no lo trae y eso no es un
//         misterio, es que esa familia no encadena clips.
//   -2    venia un numero y no se pudo leer: no se sabe de que clip continua, ni si continua
int readContinuation(const QJsonObject& o) {
	int v = 0;
	switch (readIntField(o, "continuation_of", -1, &v)) {
	case IntRead::Ok:         return v;
	case IntRead::Absent:     return -1;
	case IntRead::Unreadable: break;
	}
	return kContUnknown;
}

QString jstr(const QJsonObject& o, const char* key) {
	const QJsonValue v = jval(o, key);
	return v.isString() ? v.toString() : QString();
}

// Booleano tolerante: 'true' de verdad, o un numero distinto de cero. El motor escribe
// siempre literales, pero un censo reescrito por otra herramienta puede traer 1/0 y no
// merece la pena perder el dato por eso. Cualquier otra cosa es false, nunca "quizas".
bool jbool(const QJsonObject& o, const char* key) {
	const QJsonValue v = jval(o, key);
	if (v.isBool()) return v.toBool();
	if (v.isDouble()) return v.toDouble() != 0.0;
	return false;
}

// --- quitar 'block_list' ANTES de parsear --------------------------------------------
//
// El censo de Sony mete un 'block_list' por clip con hasta 5000 bloques rtmd cada uno
// (src/rsv.cpp): flashE.img.clipmap.json son 275 KB de los que 3040 entradas —la inmensa
// mayoria del fichero— no se usan aqui para nada. La tabla necesita el RECUENTO, que ya
// viene en el campo "blocks"; el detalle, si algun dia hace falta, que se lea bajo demanda.
//
// Que no aparezcan en CensusRow no basta: si se pasa el JSON entero a QJsonDocument, esas
// miles de entradas se construyen igual como objetos en memoria y luego se tiran. Por eso
// se recortan del texto ANTES, en una sola pasada lineal, dejando "block_list": [].
//
// RED DE SEGURIDAD, y es la razon de que esto sea aceptable: si el recorte produce algo que
// no parsea, el llamante reintenta con el texto ORIGINAL. O sea, el peor caso de un fallo
// aqui es perder la optimizacion, nunca perder el censo.
qsizetype skipJsonString(const char* p, qsizetype i, qsizetype n) {
	// Entra con p[i] == '"'. Devuelve el indice SIGUIENTE a la comilla de cierre, o -1 si la
	// cadena se queda abierta (fichero cortado a la mitad: el caso normal aqui).
	i++;
	while (i < n) {
		const char c = p[i];
		if (c == '\\') { i += 2; continue; }   // \" y \\ no cierran nada
		if (c == '"') return i + 1;
		i++;
	}
	return -1;
}

QByteArray stripBlockLists(const QByteArray& raw, int* removed) {
	if (removed) *removed = 0;
	const char* p = raw.constData();
	const qsizetype n = raw.size();
	if (raw.indexOf("\"block_list\"") < 0) return raw;   // el caso normal: MP4 y TS no lo traen

	QByteArray out;
	out.reserve(n);
	int cut = 0;
	qsizetype i = 0;
	while (i < n) {
		// Copiar de golpe hasta la siguiente comilla. Byte a byte serian 22 millones de
		// llamadas en un censo grande, y de lo que hay entre comillas no hay nada que mirar.
		const void* hit = std::memchr(p + i, '"', static_cast<size_t>(n - i));
		if (!hit) { out.append(p + i, n - i); break; }
		const qsizetype q = static_cast<const char*>(hit) - p;
		if (q > i) out.append(p + i, q - i);
		i = q;
		const qsizetype j = skipJsonString(p, i, n);
		if (j < 0) return raw;   // cadena sin cerrar: no tocar nada, que lo diga el parser
		// Comparar el token COMPLETO con comillas incluidas; asi "block_list" dentro de una
		// frase ("note": "el block_list estaba vacio") no dispara nada.
		const bool is_key = (j - i == 12) && std::memcmp(p + i, "\"block_list\"", 12) == 0;
		out.append(p + i, j - i);
		i = j;
		if (!is_key) continue;

		qsizetype k = i;
		while (k < n && (p[k] == ' ' || p[k] == '\t' || p[k] == '\r' || p[k] == '\n')) k++;
		if (k >= n || p[k] != ':') continue;
		k++;
		while (k < n && (p[k] == ' ' || p[k] == '\t' || p[k] == '\r' || p[k] == '\n')) k++;
		// Si el valor no es un array (censo raro, o "block_list" usado como texto), se sigue
		// copiando tal cual: no se pierde nada, simplemente no se recorta.
		if (k >= n || p[k] != '[') continue;

		qsizetype m = k;
		int depth = 0;
		while (m < n) {
			const char d = p[m];
			if (d == '"') {
				const qsizetype e = skipJsonString(p, m, n);
				if (e < 0) return raw;
				m = e;
				continue;
			}
			if (d == '[' || d == '{') { depth++; m++; continue; }
			if (d == ']' || d == '}') { depth--; m++; if (depth == 0) break; continue; }
			m++;
		}
		if (depth != 0) return raw;   // array sin cerrar: fichero truncado, que lo diga el parser
		out.append(": []", 4);
		i = m;
		cut++;
	}
	if (removed) *removed = cut;
	return out;
}

// --- construccion de filas -------------------------------------------------------------

QString tcRange(const QString& a, const QString& b) {
	if (a.isEmpty() && b.isEmpty()) return QString();
	if (a.isEmpty()) return b;
	if (b.isEmpty()) return a;
	return a + QStringLiteral(" -> ") + b;
}

// 'bytes' declarado si lo hay y es util; si no, lo que abarca el clip. Un 0 declarado con
// un rango de 100 MB detras es una contradiccion del censo, no un dato: en ese caso vale
// mas el rango, que es comprobable contra la imagen.
qint64 rowBytes(const QJsonObject& o, qint64 off, qint64 end) {
	const qint64 declared = jint64(o, "bytes", 0);
	if (declared > 0) return declared;
	return end > off ? end - off : 0;
}

CensusRow rowFromSony(const QJsonObject& o) {
	CensusRow r;
	r.index = readIndex(o, "idx");
	r.off = jint64(o, "first_offset", 0);
	r.end = jint64(o, "end_offset", 0);
	if (r.off < 0) r.off = 0;
	if (r.end < 0) r.end = 0;
	r.bytes = rowBytes(o, r.off, r.end);
	r.timecode = tcRange(jstr(o, "tc_start"), jstr(o, "tc_end"));
	double secs = 0;
	if (jnum(o, "duration_sec_approx", &secs) && secs > 0) r.seconds = secs;
	r.blocks = jint64(o, "blocks", 0);   // 64 bits: ver la nota del campo
	r.continuation_of = readContinuation(o);
	// El censo de Sony no trae 'note'. Los huecos internos SI son un dato suyo y son la
	// unica mala noticia que sabe dar, asi que se redacta la frase a partir del numero
	// —no se inventa nada, se enseña lo que ya estaba— y el resto de clips queda con la
	// nota vacia, que es la verdad.
	//
	// Y si ese numero no se pudo leer, la nota lo dice con esas palabras. Recortado a INT_MAX
	// salia "2147483647 hueco(s) interno(s)", que es la peor de las tres respuestas posibles:
	// no es el numero, y encima suena a algo que alguien conto. La frase de "no se sabe" va
	// sin ':' ni ',' a proposito, porque status() corta la nota por el primero de esos signos
	// y un titular "huecos internos" afirmaria que los hay.
	int holes = 0;
	switch (readIntField(o, "internal_holes", 0, &holes)) {
	case IntRead::Ok:
		if (holes > 0) r.note = QString::number(holes) + QStringLiteral(" hueco(s) interno(s)");
		break;
	case IntRead::Unreadable:
		r.note = QStringLiteral("no se pudo leer el numero de huecos internos");
		break;
	case IntRead::Absent:
		break;   // el censo no lo dice: nota vacia, que es la verdad
	}
	return r;
}

CensusRow rowFromTs(const QJsonObject& o) {
	CensusRow r;
	r.index = readIndex(o, "idx");
	r.off = jint64(o, "first_offset", 0);
	r.end = jint64(o, "end_offset", 0);
	if (r.off < 0) r.off = 0;
	if (r.end < 0) r.end = 0;
	r.bytes = rowBytes(o, r.off, r.end);
	double secs = 0;
	if (jnum(o, "duration_sec_approx", &secs) && secs > 0) r.seconds = secs;
	// 'packets' se escribe desde un int64 sin acotar (src/rsv_ts.cpp), y una imagen grande
	// pasa de 2^31 paquetes de 188 bytes: son ~3,4e9 en el disco de 643 GB del rescate real.
	// Por eso el campo es qint64 y se guarda entero (CensusModel.h:32-37). La version que lo
	// recortaba a INT_MAX no desbordaba, pero ensenaba 2.147.483.647 como si alguien los
	// hubiera contado.
	r.blocks = jint64(o, "packets", 0);  // 64 bits: una imagen grande pasa de INT_MAX
	r.continuation_of = readContinuation(o);
	return r;
}

// La marca de SOSPECHOSO. La regla vive en src/mp4carve.cpp y aqui se repite por una razon
// concreta: el censo del rescate real (casos/rescate-2026-08/) se escribio ANTES de que esa
// regla existiera, asi que sus cinco fantasmas llevan la nota inocente "sin cabecera: solo
// datos, necesita referencia". Si la interfaz se fiara solo del texto, el caso que costo el
// rescate saldria pintado como normal.
//
// La regla: un fichero real empieza donde el sistema le dio sitio, o sea en un limite de
// cluster, asi que su primer byte cae en un multiplo de 512. Lo medido en el disco real:
// los cinco candidatos "sin cabecera" estaban en 12.069.836.450, 17.097.171.477,
// 521.199.996.385... ninguno alineado, y ninguno reparaba con ninguna referencia. Eran la
// palabra 'mdat' aparecida por azar dentro de otro video.
//
// Se aplica TAMBIEN a los candidatos con 'ftyp' (no solo a los enraizados en mdat), y ahi
// el argumento es mas fuerte, no mas debil: un 'ftyp' es el byte 0 del fichero. En este
// mismo censo eso marca un caso mas, el clip 888 —'ftyp' valido, marca 'qt  ' legible, y un
// offset que no es multiplo ni de 4—, que es literalmente el que destapo la trampa. Salen 6
// sospechosos, exactamente los que marcaria hoy el motor: si la GUI dijera 5 y el log del
// motor 6, el usuario tendria dos verdades y ninguna en la que confiar.
//
// Y SOLO PARA MP4: el censo de Sony enraiza los clips en un bloque rtmd, que no tiene nada
// que ver con la geometria del disco (el clip 2 de image1.bin empieza en 391.012.146, sin
// alinear, y es perfectamente real). Aplicar esto a las otras familias seria pintar de rojo
// material sano.
// TRES estados, no dos: "lo es", "no lo es" y "no se pudo juzgar". Mezclar los dos ultimos
// era un fallo real: un offset ILEGIBLE cae a 0 por la regla de la casa, y con
// 'off <= 0 -> false' eso se convertia en el veredicto "no es un fantasma" — que es
// justamente el juicio que este modulo existe para emitir, y el que costo las horas del
// rescate real. Un dato que no se pudo leer no absuelve a nadie.
bool looksSuspicious(qint64 off, bool off_legible, const QString& note) {
	if (note.startsWith(QLatin1String("SOSPECHOSO"))) return true;   // el censo ya lo dice
	// Sin offset legible no hay geometria que juzgar. Se marca como sospechoso a proposito:
	// ante la duda, que el usuario mire, en vez de dar por bueno lo que no se pudo leer.
	if (!off_legible || off < 0) return true;
	// El clip que empieza en el byte 0 de la imagen es legitimo y esta alineado.
	if (off == 0) return false;
	return (off % kSectorBytes) != 0;
}

CensusRow rowFromMp4(const QJsonObject& o) {
	CensusRow r;
	r.index = readIndex(o, "index");
	r.off = jint64(o, "off", 0);
	r.end = jint64(o, "end", 0);
	if (r.off < 0) r.off = 0;
	if (r.end < 0) r.end = 0;
	r.bytes = rowBytes(o, r.off, r.end);
	r.brand = jstr(o, "brand");
	r.has_moov = jbool(o, "has_moov");
	r.truncated = jbool(o, "truncated");
	r.note = jstr(o, "note");
	// Se pregunta si el offset se pudo leer DE VERDAD, no si vale 0: un 'off' ausente, con
	// texto o fuera del rango exacto de double cae a 0 igual que el clip legitimo que
	// empieza en el byte 0, y esos dos casos no se pueden juzgar igual.
	{
		double tmp = 0;
		// "Legible" no es "habia un numero": un 1e300 SI es un numero JSON valido y aun asi
		// no se sabe que offset era, porque fuera del rango exacto de double el valor ya no
		// se puede recuperar. Sin este segundo tramo, ese caso caia a 0 y volvia a salir
		// absuelto — que es el fallo que esto arregla.
		const bool off_legible = jnum(o, "off", &tmp)
		                         && tmp >= 0 && tmp <= static_cast<double>(kExactIntLimit);
		r.off_known = off_legible;
		r.suspicious = looksSuspicious(r.off, off_legible, r.note);
	}
	// 'continuation_of' no existe en el censo generico: se queda en -1, que es "no lo es".
	return r;
}

// La familia se deduce del CONTENIDO. Se mira el primer elemento que sea un objeto, no el
// elemento 0: un censo con basura al principio del array no debe dejar sin identificar a
// todos los clips buenos que vienen detras.
CensusFamily familyFromClips(const QJsonArray& arr) {
	for (qsizetype i = 0; i < arr.size(); i++) {
		const QJsonValue v = arr.at(i);
		if (!v.isObject()) continue;
		const QJsonObject o = v.toObject();
		if (jhas(o, "idx") || jhas(o, "tc_start") || jhas(o, "first_offset")) return CensusFamily::Sony;
		if (jhas(o, "index") || jhas(o, "off") || jhas(o, "brand")) return CensusFamily::Mp4;
		// Un objeto sin ninguna clave conocida no decide nada: se prueba con el siguiente en
		// vez de rendirse, que un elemento vacio al principio no puede tirar el censo entero.
	}
	return CensusFamily::Unknown;
}

}  // namespace

QString CensusRow::status() const {
	// El orden es por GRAVEDAD, y el primero no es un capricho: un candidato sin alinear
	// puede no ser un video, y eso manda sobre cualquier cosa amable que diga la nota (ver
	// looksSuspicious: los fantasmas del rescate real llevaban escrito "sin cabecera").
	if (suspicious) {
		// El motivo importa tanto como el veredicto. Decir "sin alinear" cuando el offset
		// no se pudo leer seria afirmar algo sobre una alineacion que nadie miro — la misma
		// clase de mentira comoda que este modulo existe para evitar, solo que a un nivel
		// mas abajo. Sospechoso si; sospechoso POR ESO, solo cuando se sabe.
		if (!off_known) return QStringLiteral("SOSPECHOSO: no se pudo leer su offset");
		return QStringLiteral("SOSPECHOSO: sin alinear");
	}
	if (truncated)  return QStringLiteral("cortado");
	if (!note.isEmpty()) {
		// Las notas del motor estan escritas como "titular: explicacion" o
		// "titular, detalle" ("completo: deberia abrirse tal cual", "cabecera danada,
		// resincronizado en el mdat"). El titular ya ES el estado, asi que se corta ahi en
		// vez de mantener aparte una segunda lista de frases que se desincronizaria con el
		// motor a la primera.
		qsizetype cut = -1;
		for (qsizetype i = 0; i < note.size(); i++) {
			const QChar ch = note.at(i);
			if (ch == QLatin1Char(':') || ch == QLatin1Char(',')) { cut = i; break; }
		}
		const QString head = (cut >= 0 ? note.left(cut) : note).trimmed();
		if (!head.isEmpty()) return head.left(60);
	}
	if (continuation_of >= 0)
		return QStringLiteral("continuacion del clip ") + QString::number(continuation_of);
	// El -2 es "venia un 'continuation_of' y no se pudo leer" (ver readContinuation). Dejarlo
	// caer hasta "sin incidencias" seria la respuesta tranquilizadora de siempre, y decir una
	// cifra era peor todavia: recortado a INT_MAX esta linea escribia "continuacion del clip
	// 2147483647", que es un parentesco inventado entre dos clips.
	if (continuation_of < -1)
		return QStringLiteral("continuacion de un clip que no se pudo leer");
	if (bytes <= 0) return QStringLiteral("vacio");
	// El indice no dice nada del video, por eso va el ultimo: "cortado" o "vacio" pesan mas.
	// Pero tampoco puede acabar en "sin incidencias", que afirmaria que de esta fila no hay
	// nada que decir cuando ni siquiera se sabe que clip es. Antes un 'idx' ilegible salia
	// como 0 o como 2147483647, o sea con numero de clip y todo.
	if (index < 0) return QStringLiteral("no se pudo leer su indice");
	// "sin incidencias" y no "completo": lo unico que se sabe es que el censo no encontro
	// nada malo, que no es lo mismo que prometer que el video se abre.
	return QStringLiteral("sin incidencias");
}

QString Census::familyName() const {
	switch (family) {
	case CensusFamily::Sony:   return QStringLiteral("Sony XAVC");
	case CensusFamily::MpegTs: return QStringLiteral("MPEG-TS/AVCHD");
	case CensusFamily::Mp4:    return QStringLiteral("MP4/MOV generico");
	case CensusFamily::Unknown: break;
	}
	return QStringLiteral("desconocida");
}

Census readCensus(const QString& json_path) {
	Census c;
	// El try/catch envuelve TODO a proposito. Aqui no se lanza por diseño, pero la reserva
	// de un buffer de decenas de MB si puede tirar bad_alloc, y una excepcion cruzando esta
	// funcion se llevaria por delante la ventana entera por culpa de un sidecar roto.
	try {
		if (json_path.trimmed().isEmpty()) {
			c.error = QStringLiteral("ruta de censo vacia");
			return c;
		}
		QFileInfo info(json_path);
		if (!info.exists() || !info.isFile()) {
			c.error = QStringLiteral("no existe el censo: ") + json_path;
			return c;
		}
		const qint64 sz = info.size();
		if (sz <= 0) {
			// Un sidecar de 0 bytes es el rastro tipico de una corrida que murio a mitad, y
			// hay que decirlo con esas palabras: no es "no hay censo", es "hay uno y esta
			// vacio", que se arregla volviendo a escanear.
			c.error = QStringLiteral("el censo esta vacio (0 bytes): ") + json_path;
			return c;
		}
		if (sz > kMaxCensusBytes) {
			c.error = QStringLiteral("censo demasiado grande (") + QString::number(sz / (1024 * 1024)) +
			          QStringLiteral(" MB): ") + json_path;
			return c;
		}
		QFile f(json_path);
		if (!f.open(QIODevice::ReadOnly)) {
			c.error = QStringLiteral("no se pudo abrir el censo: ") + f.errorString();
			return c;
		}
		const QByteArray raw = f.readAll();
		f.close();
		if (raw.isEmpty()) {
			c.error = QStringLiteral("no se pudo leer el censo: ") + json_path;
			return c;
		}

		int removed = 0;
		const QByteArray lean = stripBlockLists(raw, &removed);
		QJsonParseError perr{};
		QJsonDocument doc = QJsonDocument::fromJson(lean, &perr);
		if (perr.error != QJsonParseError::NoError && removed > 0) {
			// El recorte es una optimizacion, no un requisito: si por lo que sea dejo el
			// texto invalido, se vuelve al original y como mucho se paga la memoria.
			doc = QJsonDocument::fromJson(raw, &perr);
		}
		if (perr.error != QJsonParseError::NoError) {
			c.error = QStringLiteral("JSON invalido (byte ") + QString::number(perr.offset) +
			          QStringLiteral("): ") + perr.errorString();
			return c;
		}
		if (!doc.isObject()) {
			c.error = QStringLiteral("el censo no es un objeto JSON");
			return c;
		}

		const QJsonObject root = doc.object();
		c.image = jstr(root, "image");
		// Aqui hay una trampa del formato: el generico escribe "image_bytes" y los otros dos
		// "image_size". Se leen los dos y gana el que este.
		c.image_bytes = jhas(root, "image_bytes") ? jint64(root, "image_bytes", 0)
		                                          : jint64(root, "image_size", 0);
		if (c.image_bytes < 0) c.image_bytes = 0;

		QJsonArray arr;
		if (jval(root, "recordings").isArray()) {
			c.family = CensusFamily::MpegTs;
			arr = jval(root, "recordings").toArray();
		} else if (jval(root, "clips").isArray()) {
			arr = jval(root, "clips").toArray();
			c.family = familyFromClips(arr);
			// Un censo con 0 clips es un resultado legitimo (se escaneo y no habia nada), y
			// entonces no hay elemento del que deducir la familia: la dicen las cabeceras.
			if (c.family == CensusFamily::Unknown) {
				if (jhas(root, "rtmd_blocks")) c.family = CensusFamily::Sony;
				else if (jhas(root, "ftyp_hits") || jhas(root, "beacons")) c.family = CensusFamily::Mp4;
			}
		}
		if (c.family == CensusFamily::Unknown) {
			c.error = QStringLiteral("no se reconoce el esquema del censo (ni 'recordings' ni 'clips')");
			return c;
		}

		c.rows.reserve(arr.size());
		for (qsizetype i = 0; i < arr.size(); i++) {
			const QJsonValue v = arr.at(i);
			// Un elemento que no es objeto (null, numero, texto suelto) se salta en silencio:
			// es una fila perdida, no una razon para tirar las otras mil.
			if (!v.isObject()) continue;
			const QJsonObject o = v.toObject();
			switch (c.family) {
			case CensusFamily::Sony:   c.rows.append(rowFromSony(o)); break;
			case CensusFamily::MpegTs: c.rows.append(rowFromTs(o));   break;
			case CensusFamily::Mp4:    c.rows.append(rowFromMp4(o));  break;
			case CensusFamily::Unknown: break;
			}
		}
	} catch (...) {
		// Sin detalle porque no lo hay: lo unico honesto es decir que no se pudo y dejar el
		// censo vacio en vez de a medias, que enseñaria una parte como si fuera el todo.
		c.rows.clear();
		c.error = QStringLiteral("error inesperado leyendo el censo: ") + json_path;
	}
	return c;
}

QVector<Census> readAllCensuses(const QString& image_path) {
	QVector<Census> out;
	QString base = image_path.trimmed();
	if (base.isEmpty()) return out;

	// El orden es el mismo de la cabecera (Sony, TS, MP4) para que la ventana no cambie de
	// sitio las tablas segun que sidecar aparezca primero.
	static const char* const kSuffixes[] = { ".clipmap.json", ".tsmap.json", ".mp4map.json" };

	// Comodidad y trampa a la vez: si lo que llega ya es el .json (porque el usuario lo
	// arrastro a la ventana), se le quita el sufijo para volver al nombre de la imagen. Sin
	// esto se buscaria "datos.img.mp4map.json.mp4map.json" y no se encontraria nada.
	for (const char* suffix : kSuffixes) {
		const QString s = QString::fromLatin1(suffix);
		if (base.endsWith(s, Qt::CaseInsensitive)) {
			base.chop(s.size());
			break;
		}
	}

	for (const char* suffix : kSuffixes) {
		const QString path = base + QString::fromLatin1(suffix);
		if (!QFileInfo::exists(path)) continue;
		// Si el sidecar EXISTE pero no se puede leer, se devuelve igual con el 'error'
		// puesto. Callarselo seria peor: el usuario veria "no hay censo de esta familia"
		// cuando lo que pasa es que el censo esta roto y hay que volver a escanear.
		out.append(readCensus(path));
	}
	return out;
}
