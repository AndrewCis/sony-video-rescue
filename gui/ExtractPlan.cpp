#include "ExtractPlan.h"

#include <QFile>

#include <algorithm>
#include <cmath>

// POR QUE ESTO ES UN AUTOMATA Y NO UN split(',')
//
// El .extract.csv lo escribe csvQuote() en src/extract.cpp: entrecomilla los campos de texto
// y duplica las comillas que haya dentro. De ahi salen dos reglas que mandan sobre todo el
// fichero, y las dos se incumplen sin querer:
//
//  1. Partir por comas a secas NO vale. El nombre del fichero y la camara salen de los
//     metadatos del propio video ("Sony, ILCE-7M4"), asi que llevan comas dentro de las
//     comillas. Con un split(',') esa fila se desplaza y el veredicto se lee de OTRA columna:
//     el resultado no es un error visible, es un sospechoso contado como limpio. Justo la
//     clase de mentira que este lector existe para evitar.
//  2. "una linea = una fila" tampoco vale. csvQuote duplica las comillas pero NO escapa los
//     saltos de linea, y una cadena sacada de un moov machacado puede traer uno. Por eso se
//     trocea con un automata que sabe si esta dentro de comillas.
//
// Y una tercera, esta del contexto: el CSV lo puede haber dejado a medias una extraccion
// interrumpida (el disco de origen se desconecta), asi que la ULTIMA fila puede estar cortada
// por cualquier sitio, incluso dentro de un campo entrecomillado. Nada aqui puede lanzar ni
// quedarse dando vueltas por eso.

namespace {

// Tope de lectura. No es paranoia de manual: la ruta que le llega a esto la elige el usuario
// en un dialogo de fichero, y en un rescate hay ficheros de cientos de GB con nombres
// parecidos al lado. Leer entero lo que sea que le den congelaria la ventana.
const qint64 kMaxCsvBytes = 64LL * 1024 * 1024;

// Ningun clip de video pesa esto. Un numero mayor no es un tamano, es basura del disco
// moribundo leida como si fuera un digito; vale mas 0 (regla: lo que no se pudo leer vale 0)
// que un total de 900.000 GB en el boton de confirmar.
const qint64 kAbsurdBytes = 1LL << 50;   // 1 PiB
// El mismo tope, en MB, para la columna 'MB' (que se usa solo si no hay bytes que valgan).
const double kAbsurdMb = (double)kAbsurdBytes / (1024.0 * 1024.0);

// Troceo de UN registro empezando en *pos. Deja *pos detras del salto de linea y dice en
// *terminated si el registro acabo en salto de linea de verdad o si se acabo el fichero a
// media fila; el que lo llama necesita distinguirlo para tirar la fila cortada.
QStringList csvRecord(const QString& text, qsizetype* pos, bool* terminated) {
	QStringList out;
	QString field;
	bool in_quotes = false;
	const qsizetype n = text.size();
	qsizetype i = *pos;
	*terminated = false;
	while (i < n) {
		const char16_t c = text.at(i).unicode();
		if (in_quotes) {
			if (c == u'"') {
				// Dos comillas seguidas dentro de un campo entrecomillado son UNA comilla
				// literal: asi las escribe csvQuote(). Si esto se tratara como fin de campo,
				// cualquier nombre con comillas descuadraria la fila entera.
				if (i + 1 < n && text.at(i + 1).unicode() == u'"') { field += QChar(u'"'); i += 2; }
				else { in_quotes = false; i++; }
			} else {
				// Aqui entra tambien '\n': un salto dentro de comillas es DATO, no fin de fila.
				field += QChar(c);
				i++;
			}
			continue;
		}
		if (c == u'"')  { in_quotes = true; i++; continue; }
		if (c == u',')  { out.append(field); field.clear(); i++; continue; }
		if (c == u'\n') { i++; *terminated = true; break; }
		if (c == u'\r') {
			// CRLF: el '\r' no es dato. Un '\r' suelto tambien cierra el registro — no cuesta
			// nada y evita que un fichero con finales de linea a la vieja usanza se lea entero
			// como una sola fila gigante.
			i++;
			if (i < n && text.at(i).unicode() == u'\n') i++;
			*terminated = true;
			break;
		}
		field += QChar(c);
		i++;
	}
	// Si el fichero se acaba con las comillas abiertas, el campo se queda con lo que hubiera y
	// el bucle termina igual: por eso no hace falta ningun caso especial para el truncado.
	out.append(field);
	*pos = i;
	return out;
}

// El veredicto se compara normalizado porque viene de una cadena que el motor puede tocar:
// hoy escribe "DANADO" en mayusculas y "estructura incompleta" en minusculas, y si manana
// alguien pone la eñe o un guion, esto NO puede empezar a mandar rotos a la carpeta de sanos
// en silencio. Fallar hacia "no lo conozco" es aceptable; fallar hacia "es limpio", no.
QString normVerdict(const QString& raw) {
	QString t = raw.simplified().toLower();
	t.replace(QChar(0x00F1), QChar(u'n'));   // 'n con virgulilla' -> n:  danado == dañado
	t.replace(QChar(u'_'), QChar(u' '));
	t.replace(QChar(u'-'), QChar(u' '));     // "para-reparar" == "para reparar"
	return t.simplified();
}

// Orden en que se pinta el resumen. Fijo a proposito: si dependiera del orden de aparicion,
// el mismo disco daria un resumen distinto segun que clip cayera primero, y dos corridas que
// no se pueden comparar no sirven para decidir nada.
int verdictRank(const QString& norm) {
	if (norm == "limpio") return 0;
	if (norm == "con huecos") return 1;
	if (norm == "estructura incompleta") return 2;
	if (norm == "danado" || norm == "para reparar") return 3;
	if (norm == "sospechoso") return 4;
	return 5;   // lo que no conozcamos, al final y sin tocarlo
}

QString fieldAt(const QStringList& rec, int col) {
	if (col < 0 || col >= rec.size()) return QString();
	return rec.at(col);
}

// Las tres conversiones comparten la misma regla, que es la regla del proyecto: un dato que
// no se pudo leer vale 0. Nunca el ultimo valor bueno, nunca un valor por defecto "razonable".
int toIntSafe(const QString& s) {
	bool ok = false;
	const int v = s.trimmed().toInt(&ok);
	if (!ok || v < 0) return 0;
	return v;
}

qint64 toBytesSafe(const QString& s) {
	bool ok = false;
	const qint64 v = s.trimmed().toLongLong(&ok);
	if (!ok || v < 0 || v > kAbsurdBytes) return 0;
	return v;
}

double toMbSafe(const QString& s) {
	bool ok = false;
	const double v = s.trimmed().toDouble(&ok);
	// toDouble usa la coma decimal NUNCA y el punto siempre (locale C), que es justo como lo
	// escribe el motor — ver el comentario de src/extract.cpp sobre "3,910.2" leido como 39102.
	if (!ok || !std::isfinite(v) || v < 0) return 0.0;
	return v;
}

// 'pct_ilegible' no es un numero: es texto tipo "12.5pct". El sufijo no es un capricho, el
// mismo texto va al NOMBRE del fichero y '%' no se puede usar ahi (cmd.exe lo expande).
double parsePct(const QString& s) {
	QString t = s.trimmed();
	if (t.endsWith(QString("pct"), Qt::CaseInsensitive)) t.chop(3);
	t.replace(QChar(u','), QChar(u'.'));   // por si algun dia sale con coma decimal
	bool ok = false;
	const double v = t.trimmed().toDouble(&ok);
	if (!ok || !std::isfinite(v) || v < 0) return 0.0;
	// Un porcentaje por encima de 100 es basura leida como numero, no un dato: se recorta en
	// vez de pintarse, porque "3814 % ilegible" en la tabla no informa de nada.
	return v > 100.0 ? 100.0 : v;
}

// La columna se busca POR NOMBRE, no por posicion. Si el motor añade una columna en medio
// —y ya paso: 'MB_ilegible_bruto' y 'MB_datos' son posteriores al primer informe— un lector
// por posicion sigue leyendo, pero lee otra cosa. Este deja de encontrar la columna y lo dice.
int columnOf(const QStringList& header, const char* lower_name) {
	const QString want = QString::fromLatin1(lower_name);
	for (int i = 0; i < header.size(); i++)
		if (header.at(i).trimmed().toLower() == want) return i;
	return -1;
}

QString elide(const QString& s, int max_chars) {
	if (s.size() <= max_chars) return s;
	return s.left(max_chars - 3) + "...";
}

// MB o GB segun el tamano. Una biblioteca de rescate va de los 2 MB de un fragmento a los
// 538 GB del caso real, asi que una sola unidad siempre miente por un lado: "551.000 MB" no
// se lee y "0.002 GB" tampoco.
QString humanSize(double mb) {
	if (!std::isfinite(mb) || mb < 0) mb = 0.0;
	// El corte es 1023.5 y no 1024 para que el redondeo no llegue a escribir "1024 MB", que
	// es un numero que cualquiera que lo lea tiene que volver a convertir mentalmente.
	if (mb >= 1023.5) {
		const double gb = mb / 1024.0;
		return QString::number(gb, 'f', gb >= 10.0 ? 0 : 1) + " GB";
	}
	return QString::number(mb, 'f', mb >= 10.0 ? 0 : 1) + " MB";
}

// Escrito con un 'if' y no con un '?:' entre dos concatenaciones: si algun dia se compila con
// QT_USE_QSTRINGBUILDER, los dos brazos de ese ternario tienen tipos distintos y no compila.
// OJO: 'subdir' vacio significa DOS cosas distintas y no se pueden pintar igual —
//   - un veredicto conocido que va a la raiz del destino ('limpio', 'con huecos');
//   - un veredicto que NO conocemos, donde destSubdir() devuelve vacio porque no sabe.
// Pintar el segundo como "carpeta principal" convertia un "no lo se" en una promesa
// concreta de donde va a encontrar el usuario sus ficheros — y encima la apuesta
// equivocada: en src/extract.cpp la raiz solo la reciben 'limpio' y 'con huecos', y
// cualquier veredicto nuevo del motor vendra con needs_repair y acabara en otra carpeta.
QString destText(const QString& subdir, bool dest_conocido) {
	if (!dest_conocido) return QString("destino sin determinar (veredicto que no conozco)");
	if (subdir.isEmpty()) return QString("carpeta principal");
	return subdir + "/";
}

// Un cubo del resumen: un veredicto, cuantos y cuanto pesan.
struct Bucket {
	QString key;      // veredicto normalizado
	QString label;    // el texto tal cual lo escribio el motor
	QString dest;     // subcarpeta real
	int rank = 5;
	int count = 0;
	double mb = 0.0;
	bool mixed = false;   // cubo de arrastre: varios veredictos distintos, sin destino comun
};

}  // namespace

// --- destino real --------------------------------------------------------------------

QString ExtractRow::destSubdir() const {
	const QString v = normVerdict(verdict);
	// TRAMPA 1, la razon de que esto lea el CSV y no la consola: el dry-run rotula
	// "-> para-reparar/" TAMBIEN para los sospechosos (src/extract.cpp, la linea del logg),
	// pero el destino que construye unas lineas mas arriba es 'sospechosos/'. Quien copie el
	// rotulo de la consola manda al usuario a buscar sus ficheros a una carpeta donde no estan.
	if (v == "sospechoso" || v == "sospechosos") return "sospechosos";
	// Los dos veredictos con needs_repair=true que NO son sospechosos.
	if (v == "danado" || v == "estructura incompleta" || v == "para reparar" || v == "incompleto")
		return "para-reparar";
	// 'limpio' y 'con huecos' se quedan en la raiz del destino: el motor no les pone subcarpeta
	// porque son reproducibles tal cual.
	//
	// Un veredicto que no conozcamos cae aqui tambien, y es deliberado: inventarle una
	// subcarpeta ("revisar/", "otros/") seria prometer una carpeta que el motor no va a crear.
	// Vacio significa "no se de ninguna subcarpeta", que es la verdad.
	return QString();
}

// --- lectura -------------------------------------------------------------------------

ExtractPlan readExtractPlan(const QString& csv_path) {
	ExtractPlan p;

	if (csv_path.trimmed().isEmpty()) {
		p.error = "no se dijo que informe leer";
		return p;
	}
	QFile f(csv_path);
	if (!f.exists()) {
		// El caso normal, y no es un fallo del usuario: el CSV solo existe si ya se corrio
		// '-extract -dry-run' sobre esa imagen. Se dice con la ruta, para que se vea DONDE se
		// buscaba.
		p.error = "no existe el informe de la extraccion: " + csv_path;
		return p;
	}
	if (!f.open(QIODevice::ReadOnly)) {
		p.error = "no se pudo abrir el informe: " + csv_path;
		return p;
	}
	const qint64 size = f.size();
	if (size > kMaxCsvBytes) {
		f.close();
		p.error = "el fichero es demasiado grande para ser un informe (" +
		          QString::number(size / (1024 * 1024)) + " MB): " + csv_path;
		return p;
	}
	const QByteArray raw = f.readAll();
	f.close();
	if (raw.isEmpty()) {
		p.error = "el informe esta vacio: " + csv_path;
		return p;
	}

	// fromUtf8 y no fromLocal8Bit: el motor escribe UTF-8. Si algun nombre trae bytes que no
	// son UTF-8 valido (los hay, salen de metadatos de un fichero roto), Qt los sustituye por
	// el caracter de reemplazo y sigue; ni lanza ni corta el fichero por ahi.
	QString text = QString::fromUtf8(raw);
	// Si alguien abrio el CSV con Excel y lo guardo, vuelve con marca de orden de bytes (U+FEFF)
	// pegada al principio. Sin quitarla, la primera columna deja de llamarse "indice" y pasa a
	// llamarse "<invisible>indice", que no casa con nada: el sintoma seria un "esto no parece un
	// .extract.csv" sobre un fichero perfectamente correcto.
	if (!text.isEmpty() && text.at(0).unicode() == 0xFEFF) text.remove(0, 1);

	qsizetype pos = 0;
	bool terminated = false;
	const QStringList header = csvRecord(text, &pos, &terminated);

	const int c_index   = columnOf(header, "indice");
	const int c_bytes   = columnOf(header, "bytes");
	const int c_mb      = columnOf(header, "mb");
	const int c_date    = columnOf(header, "fecha");
	const int c_camera  = columnOf(header, "camara");
	const int c_res     = columnOf(header, "resolucion");
	const int c_pct     = columnOf(header, "pct_ilegible");
	const int c_verdict = columnOf(header, "veredicto");
	const int c_file    = columnOf(header, "fichero");

	if (c_verdict < 0) {
		// Sin veredicto no hay plan: es la columna de la que salen las cuentas Y el destino de
		// cada fichero. Adivinarla por posicion seria repartir cientos de GB a ciegas.
		p.error = "esto no parece un .extract.csv: la cabecera no trae la columna 'veredicto' ("
		          + csv_path + ")";
		return p;
	}

	int dropped = 0;
	while (pos < text.size()) {
		bool row_terminated = false;
		const QStringList rec = csvRecord(text, &pos, &row_terminated);

		// Linea en blanco (el fichero acaba en '\n', o hay una separacion): no es una fila.
		if (rec.size() == 1 && rec.first().trimmed().isEmpty()) continue;

		// Dos motivos para tirar una fila, los dos reales:
		//  - No llega a la columna del veredicto: la cabecera y las filas no cuadran, o la fila
		//    se corto antes. Rellenar lo que falta seria inventar.
		//  - Es la ultima, no acabo en salto de linea y ademas tiene menos campos que la
		//    cabecera: asi acaba el CSV de una extraccion que se interrumpio a mitad de fila.
		//    (La condicion lleva las dos partes a proposito: un CSV completo al que un editor
		//    le quito el salto final tiene todos sus campos y NO se pierde.)
		const bool cut_tail = !row_terminated && rec.size() < header.size();
		if (cut_tail || c_verdict >= rec.size() || fieldAt(rec, c_verdict).trimmed().isEmpty()) {
			dropped++;
			continue;
		}

		ExtractRow r;
		r.verdict = fieldAt(rec, c_verdict).trimmed();
		r.index   = toIntSafe(fieldAt(rec, c_index));
		r.bytes   = toBytesSafe(fieldAt(rec, c_bytes));
		// El MB del CSV es entero (el motor divide con enteros), asi que cada clip pierde hasta
		// 1 MB al escribirse. Sumados los 1015 del caso real eso son ~500 MB de diferencia en
		// la cifra del boton. 'bytes' es EL MISMO dato sin ese redondeo, asi que se prefiere; la
		// columna MB solo se usa si no hay bytes que valgan.
		r.mb      = r.bytes > 0 ? (double)r.bytes / (1024.0 * 1024.0) : toMbSafe(fieldAt(rec, c_mb));
		// La columna MB es el ultimo recurso y puede venir tan absurda como los bytes. Sin este
		// tope, UNA fila con basura en esa columna se lleva por delante la cifra del boton, que
		// es justo el numero por el que el usuario decide si sigue.
		if (r.mb > kAbsurdMb) r.mb = 0.0;
		r.date    = fieldAt(rec, c_date).trimmed();
		r.camera  = fieldAt(rec, c_camera).trimmed();
		r.resolution = fieldAt(rec, c_res).trimmed();
		// "0x0" es como el motor escribe "no lo se" (m.width y m.height a cero). Pintado en una
		// tabla se lee como una resolucion de verdad, asi que se guarda vacio, que es lo que es.
		if (r.resolution == "0x0") r.resolution.clear();
		r.pct_unreadable = parsePct(fieldAt(rec, c_pct));
		// OJO: 'fichero' puede venir como "(sin espacio)". No es un nombre: es el motor diciendo
		// que ningun destino tenia hueco para ese clip. La fila se conserva —es un dato, y de los
		// importantes— y quien la pinte tiene que enseñarla, no filtrarla en silencio.
		r.filename = fieldAt(rec, c_file).trimmed();

		p.rows.append(r);
	}

	// El hueco se CONSERVA, no solo se usa cuando no queda nada. Antes se contaba aqui y se
	// tiraba salvo que no sobreviviera ninguna fila, asi que con 1014 descartadas y una
	// buena el boton decia "Extraer 1 video (1.0 MB)" y no quedaba rastro de las otras: un
	// plan PARCIAL presentado como el plan, sobre la operacion que escribe cientos de GB.
	p.dropped = dropped;

	if (p.rows.isEmpty()) {
		if (dropped > 0)
			p.error = "el informe no trae ninguna fila completa (" + QString::number(dropped) +
			          " cortadas o sin veredicto): " + csv_path;
		else
			p.error = "el informe no trae ninguna fila: " + csv_path;
		return p;
	}

	for (const ExtractRow& r : p.rows) {
		p.total_mb += r.mb;
		const QString v = normVerdict(r.verdict);
		// AVISO PARA QUIEN PINTE ESTO: los cuatro contadores NO tienen por que sumar
		// rows.size(). 'con huecos' —un clip reproducible pero con bytes ilegibles dentro— no
		// tiene contador propio en la cabecera, y meterlo en 'clean' seria llamar limpio a algo
		// que el motor no llama limpio. Para el total, usa rows.size(); para el desglose
		// completo, summaryLines(), que si cuenta todos los veredictos que haya.
		if (v == "limpio") p.clean++;
		else if (v == "sospechoso") p.suspicious++;
		else if (v == "estructura incompleta") p.incomplete++;
		else if (v == "danado" || v == "para reparar") p.to_repair++;
	}
	return p;
}

// --- para pintar ---------------------------------------------------------------------

QString ExtractPlan::confirmLabel() const {
	// Si no hay plan, el boton no puede prometer nada. Devolver "Extraer 0 videos (0 MB)"
	// seria un boton que parece que hace algo.
	if (!ok()) return QString("No hay nada que extraer");
	const QString word = rows.size() == 1 ? QString("video") : QString("videos");
	return "Extraer " + QString::number(rows.size()) + " " + word + " (" + humanSize(total_mb) + ")";
}

QStringList ExtractPlan::summaryLines() const {
	QStringList out;
	if (rows.isEmpty()) return out;

	QVector<Bucket> b;
	for (const ExtractRow& r : rows) {
		const QString k = normVerdict(r.verdict);
		int at = -1;
		for (int i = 0; i < b.size(); i++) {
			if (b.at(i).key == k) { at = i; break; }
		}
		if (at < 0) {
			// Tope de cubos distintos. Un CSV sano tiene cinco; si aparecen decenas es que el
			// fichero trae basura en esa columna, y sin tope la busqueda de arriba se vuelve
			// cuadratica y el resumen, ilegible.
			if (b.size() >= 32) {
				at = -1;
				for (int i = 0; i < b.size(); i++) {
					if (b.at(i).mixed) { at = i; break; }
				}
				if (at < 0) {
					Bucket nb;
					nb.label = "otros veredictos";
					nb.rank = 9;
					nb.mixed = true;
					b.append(nb);
					at = b.size() - 1;
				}
			} else {
				Bucket nb;
				nb.key = k;
				nb.label = r.verdict.trimmed().isEmpty() ? QString("(sin veredicto)")
				                                         : elide(r.verdict.trimmed(), 40);
				nb.dest = r.destSubdir();
				nb.rank = verdictRank(k);
				b.append(nb);
				at = b.size() - 1;
			}
		}
		b[at].count++;
		b[at].mb += r.mb;
	}

	// stable_sort y no sort: entre veredictos del mismo rango manda el orden de aparicion, que
	// es estable para un mismo fichero.
	std::stable_sort(b.begin(), b.end(),
	                 [](const Bucket& x, const Bucket& y) { return x.rank < y.rank; });

	for (const Bucket& k : b) {
		QString line = k.label + ": " + QString::number(k.count) + " " +
		               (k.count == 1 ? QString("video") : QString("videos")) +
		               " (" + humanSize(k.mb) + ")";
		// El destino va en la misma linea a proposito: es la informacion que la consola da mal
		// (ver destSubdir()) y la que decide donde va a buscar el usuario sus ficheros.
		if (!k.mixed) {
			line += "  ->  ";
			// Un veredicto que no esta en verdictRank() es uno que no conocemos, y para ese
			// no se puede prometer destino: destSubdir() devuelve vacio porque NO SABE, no
			// porque vaya a la raiz.
			line += destText(k.dest, verdictRank(k.key) < 5);
		}
		// Se concatena en vez de usar QString::arg(): el veredicto sale de un fichero que puede
		// traer cualquier cosa, y un "%1" dentro del texto haria que arg() sustituyera donde no
		// debe.
		out.append(line);
	}

	// Y lo que NO se pudo leer, dicho en voz alta. Es la unica linea del resumen que no
	// habla de lo que hay sino de lo que falta, y por eso va la ultima y sin adornos: quien
	// esta a punto de escribir cientos de GB tiene que saber que este plan no los cubre
	// todos. Callarlo convertiria un plan parcial en "el plan".
	if (dropped > 0) {
		out.append("AVISO: " + QString::number(dropped) +
		           (dropped == 1 ? " fila del informe no se pudo leer"
		                         : " filas del informe no se pudieron leer") +
		           " (cortadas o sin veredicto): este plan NO las incluye");
	}
	return out;
}
