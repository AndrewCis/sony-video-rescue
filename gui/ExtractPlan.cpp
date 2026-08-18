#include "ExtractPlan.h"

#include <QFile>

#include <algorithm>
#include <cmath>
#include <limits>   // quiet_NaN: el "no se pudo leer" de parsePct (ver ahi por que NaN)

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

// La columna 'fichero' puede no traer un fichero. Cuando NINGUN destino tenia hueco para un
// clip, el motor escribe csvQuote("(sin espacio)") en esa columna (src/extract.cpp:301-313),
// lo avisa por consola ("SIN ESPACIO en ningun destino"), lo cuenta en el resumen y termina
// con exit 1. O sea: el motor YA dijo que ese video no se va a escribir.
//
// Sin esta comprobacion esa fila entraba al plan como una mas y se contaba tres veces como
// extraible. MEDIDO en el banco (caso 'HOSTIL: cuatro veredictos', fila [5] = 6 MiB con
// fichero=[(sin espacio)] y veredicto 'limpio'): el boton decia "Extraer 6 videos (21 MB)" y
// el resumen "limpio: 2 videos (7.0 MB)  ->  carpeta principal", que ademas le promete una
// carpeta a un fichero que nadie va a escribir. En el caso real esos no son 6 MB de mas: es
// el boton que autoriza cientos de GB diciendo una cifra que no va a cumplir.
//
// Se compara NORMALIZADO por el mismo motivo que el veredicto (ver normVerdict): el rotulo es
// una cadena del motor, y si manana pierde los parentesis o sale en mayusculas, esto NO puede
// volver a contar como extraible un clip que no cabe. Los parentesis se quitan a proposito,
// asi que "(sin espacio)" y "SIN ESPACIO" se leen igual. Falso positivo no hay: los nombres
// que genera el motor llevan siempre "_cNNNN" y su extension (src/extract.cpp:70-79), asi que
// ninguno normaliza a "sin espacio".
bool isNoSpaceName(const QString& filename) {
	QString t = normVerdict(filename);
	t.remove(QChar(u'('));
	t.remove(QChar(u')'));
	return t.simplified() == QString("sin espacio");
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
//
// LA EXCEPCION A LA REGLA DE ARRIBA, y la razon de que esta funcion no se parezca a las tres
// anteriores: aqui "lo que no se pudo leer vale 0" es una MENTIRA. Un 0 en las otras columnas
// resta (un tamano de 0 no infla el boton); un 0 aqui SUMA tranquilidad: "0 % ilegible" se
// lee como "este clip esta entero", que es el valor mas reconfortante que existe en esta
// tabla. Y se alcanzaba por dos caminos:
//   - el campo con basura. MEDIDO en el banco (caso 'HOSTIL: numeros absurdos', fila con
//     "pctpct"): la comprobacion decia   ok  'pctpct' vale 0 = [0.0000];
//   - la columna 'pct_ilegible' ausente de la cabecera: columnOf devuelve -1, fieldAt devuelve
//     QString() y esto devolvia un 0 redondo. O sea, columna que falta = "0 % de dano".
// Es la trampa 93 (un dato que no se pudo leer no absuelve a nadie) en su version literal:
// aquel trio incluia ya "un porcentaje de dano ilegible pintado como 0 %".
//
// Por que NaN y no -1 ni 0: el sitio donde acaba esto (ExtractRow::pct_unreadable) es un
// double pelado, sin ningun "lo se / no lo se" al lado, y NaN es el unico valor de un double
// que no se puede confundir con una medida: toda comparacion contra el es falsa (no cuela por
// debajo de ningun umbral de "poco dano") y toda suma que lo toque sale NaN (no se promedia en
// silencio). Quien lo pinte tiene que preguntar std::isnan() y escribir "no se pudo leer", NO
// un numero. Si algun dia ExtractRow gana un 'bool pct_known', el "no lo se" se muda ahi y
// esto vuelve a devolver un double normal.
//
// LO QUE ESTO NO PUEDE ARREGLAR, y hay que decirlo: el mismo "0 % tranquilizador" nace tambien
// en el motor. pctText() devuelve "0pct" cuando no hay denominador (src/extract.cpp:35-36:
// 'if (total <= 0) return "0pct";'), o sea que un porcentaje que NO se pudo calcular llega al
// CSV como un cero. Aqui se lee como el 0 que es, y este lector no puede saber que no se midio.
//
// Se mira y se deja: HOY los dos casos se distinguen por el formato (el cero medido sale
// "0.0pct" porque p<1.0 usa "%.1fpct" (src/extract.cpp:38-40) y el no medido sale "0pct" a
// secas), pero eso es una coincidencia de dos printf en otro fichero, no un contrato, y atar
// esta lectura a ese detalle es la trampa 107 (un texto del motor y un lector de la interfaz
// unidos por una cadena literal). Ademas no se puede medir desde aqui: los 4 .extract.csv del
// repo traen 11 filas y las 11 dicen "0.0pct", asi que no hay ni un caso del otro. El arreglo
// de verdad es del motor, y es barato: que emita un "no se pudo medir" distinguible.
double parsePct(const QString& s) {
	// "no lo se", explicito y con nombre para que no haya que adivinar el 0.0/0 de un return.
	const double unknown = std::numeric_limits<double>::quiet_NaN();
	QString t = s.trimmed();
	if (t.endsWith(QString("pct"), Qt::CaseInsensitive)) t.chop(3);
	t.replace(QChar(u','), QChar(u'.'));   // por si algun dia sale con coma decimal
	bool ok = false;
	const double v = t.trimmed().toDouble(&ok);
	if (!ok || !std::isfinite(v) || v < 0) return unknown;
	// Un porcentaje por encima de 100 es basura leida como numero, no un dato. Antes se
	// recortaba a 100 para que la tabla no dijera "3814 % ilegible", y el recorte arreglaba lo
	// que se veia y no lo que se afirmaba: un "100 % ilegible" es una cifra concreta sobre un
	// clip cuyo dano NADIE midio (el numero que habia era basura). Ilegible es ilegible.
	if (v > 100.0) return unknown;
	return v;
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

// Cuantos clips del informe NO caben en ningun destino, y cuanto pesan.
//
// Se RECALCULA en cada sitio en vez de guardarse en ExtractPlan: la cuenta tiene que salir de
// las mismas filas que se van a pintar, y un contador guardado aparte se queda viejo en cuanto
// alguien filtre o reordene 'rows', que es exactamente la forma en que 'dropped' llego a
// mentir (se contaba en la lectura y se tiraba despues). Son unos miles de filas como mucho;
// recorrerlas otra vez no se nota, y que el numero del boton y el del resumen no puedan
// discrepar si se nota.
struct NoSpaceTally {
	int count = 0;
	double mb = 0.0;
};

NoSpaceTally tallyNoSpace(const QVector<ExtractRow>& rows) {
	NoSpaceTally t;
	for (const ExtractRow& r : rows) {
		if (!isNoSpaceName(r.filename)) continue;
		t.count++;
		t.mb += r.mb;
	}
	return t;
}

}  // namespace

// --- destino real --------------------------------------------------------------------

// LIMITE CONOCIDO Y SIN TAPAR, dicho aqui para que no se descubra pintando: esto contesta
// "que subcarpeta le tocaria por su veredicto", NO "donde va a acabar". Para una fila cuyo
// 'fichero' es "(sin espacio)" no va a acabar en ninguna parte (el motor ya se nego a
// escribirla) y aun asi aqui sale la subcarpeta de su veredicto ('limpio' -> raiz, que
// destText pinta como "carpeta principal"). Los totales y el resumen ya la descuentan, pero
// una tabla fila a fila que pinte esto sin mirar el nombre volveria a prometerle carpeta a un
// fichero que no se escribe. Arreglarlo de verdad pide un "no va a ninguna parte" que un
// QString vacio no puede decir (vacio ya significa "raiz"), o sea un campo en ExtractRow.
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
		// OJO: puede salir NaN, y eso NO es un fallo: es "el dano de este clip no se pudo leer"
		// (ver parsePct). No lo conviertas a 0 aqui ni al pintarlo.
		r.pct_unreadable = parsePct(fieldAt(rec, c_pct));
		// OJO: 'fichero' puede venir como "(sin espacio)". No es un nombre: es el motor diciendo
		// que ningun destino tenia hueco para ese clip. La fila se conserva (es un dato, y de los
		// importantes) y quien la pinte tiene que ensenarla, no filtrarla en silencio; pero NO
		// cuenta como extraible en ningun total (ver isNoSpaceName y los tres sitios que la
		// descuentan: el bucle de totales de aqui abajo, confirmLabel y summaryLines).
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
		// Los clips que no caben en ningun destino se quedan FUERA de las cuentas. Su fila sigue
		// en 'rows' (es un dato), pero sumarlos aqui era prometer bytes y ficheros que el motor
		// ya se nego a escribir: 'total_mb' es la cifra que va en el boton de confirmar y los
		// cuatro contadores son los que dicen cuantos videos de cada clase va a haber al acabar.
		// El aviso propio de estos clips lo da summaryLines(), que si los cuenta aparte.
		if (isNoSpaceName(r.filename)) continue;
		p.total_mb += r.mb;
		const QString v = normVerdict(r.verdict);
		// AVISO PARA QUIEN PINTE ESTO: los cuatro contadores NO tienen por que sumar
		// rows.size(). 'con huecos' —un clip reproducible pero con bytes ilegibles dentro— no
		// tiene contador propio en la cabecera, y meterlo en 'clean' seria llamar limpio a algo
		// que el motor no llama limpio. Y ahora hay un segundo motivo: las filas "(sin espacio)"
		// siguen en 'rows' pero no entran en ningun cajon, porque no se van a escribir. Asi que
		// rows.size() TAMPOCO sirve ya como "cuantos videos se extraen": esa cuenta la dan
		// confirmLabel() y summaryLines(), que descuentan lo que no cabe. Para el desglose
		// completo, summaryLines(), que si cuenta todos los veredictos que haya.
		if (v == "limpio") p.clean++;
		else if (v == "sospechoso") p.suspicious++;
		else if (v == "estructura incompleta") p.incomplete++;
		else if (v == "danado" || v == "para reparar") p.to_repair++;
	}
	return p;
}

// --- para pintar ---------------------------------------------------------------------

int ExtractPlan::extractable() const {
	if (!ok()) return 0;
	return rows.size() - tallyNoSpace(rows).count;
}

QString ExtractPlan::confirmLabel() const {
	// Si no hay plan, el boton no puede prometer nada. Devolver "Extraer 0 videos (0 MB)"
	// seria un boton que parece que hace algo.
	if (!ok()) return QString("No hay nada que extraer");
	// rows.size() NO es lo que se va a extraer: las filas "(sin espacio)" estan dentro porque son
	// un dato, pero el motor ya dijo que no caben. Contarlas aqui hacia que el boton prometiera
	// mas videos y mas megas de los que va a escribir, y este boton es LA autorizacion para
	// escribir cientos de GB, asi que su cifra tiene que ser la de verdad. 'total_mb' ya viene
	// descontado desde la lectura; el numero de videos se descuenta aqui.
	const int n = extractable();
	if (n <= 0) {
		// Todas las filas son "(sin espacio)": hay informe y hay videos, pero no cabe ninguno.
		// "Extraer 0 videos (0.0 MB)" seria otra vez un boton que parece que hace algo; y decir
		// solo "no hay nada que extraer" sonaria a que la imagen esta vacia, que es falso y manda
		// a buscar el problema donde no esta. El motivo va en el texto.
		return QString("Nada que extraer: ningun video cabe en el destino");
	}
	const QString word = n == 1 ? QString("video") : QString("videos");
	return "Extraer " + QString::number(n) + " " + word + " (" + humanSize(total_mb) + ")";
}

QStringList ExtractPlan::summaryLines() const {
	QStringList out;
	if (rows.isEmpty()) return out;

	QVector<Bucket> b;
	for (const ExtractRow& r : rows) {
		// Fuera de los cubos por veredicto, por la misma razon que fuera de los totales: cada
		// linea de esas termina en "-> carpeta principal" o "-> para-reparar/", o sea en una
		// promesa de donde va a encontrar el usuario ese fichero. Para un clip que no cabe en
		// ningun destino no hay carpeta que prometer. Van a su propia linea, mas abajo.
		if (isNoSpaceName(r.filename)) continue;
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

	// Los que no caben, dichos en voz alta y con la accion que los arregla. El motor ya lo avisa
	// por consola y ademas devuelve exit 1, pero esto se decide ANTES de lanzarlo: si aqui no se
	// dice, el usuario acepta un plan del que faltan clips y solo se entera al final, cuando ya
	// se han escrito los demas. Es el mismo patron que 'dropped' (un hueco se cuenta y se dice,
	// no se disuelve), y va con su peso porque "no caben 3" y "no caben 300 GB" no se deciden
	// igual: lo segundo puede significar que hace falta otro disco entero.
	const NoSpaceTally ns = tallyNoSpace(rows);
	if (ns.count > 0) {
		// La frase final es la MISMA que ya imprime el motor al acabar ("anade un destino y
		// relanza", src/extract.cpp:376) a proposito: si la consola y la ventana llaman de dos
		// maneras distintas a la misma accion, el usuario no sabe si son un problema o dos.
		const QString what = QString::number(ns.count) +
		                     (ns.count == 1 ? QString(" video (") : QString(" videos (")) +
		                     humanSize(ns.mb) + ")";
		out.append("AVISO: " + what +
		           (ns.count == 1
		                ? QString(" no cabe en ningun destino y este plan NO lo escribe")
		                : QString(" no caben en ningun destino y este plan NO los escribe")) +
		           ": anade un destino y relanza");
	}

	// Y lo que NO se pudo leer, dicho en voz alta. Cierra el resumen, detras incluso de los que
	// no caben, porque es el peor de los dos huecos: de un clip "(sin espacio)" se sabe cual es
	// y cuanto pesa, y de una fila ilegible no se sabe nada: ni si eran 3 clips o 300 GB. Quien
	// esta a punto de escribir cientos de GB tiene que saber que este plan no los cubre todos.
	// Callarlo convertiria un plan parcial en "el plan".
	if (dropped > 0) {
		out.append("AVISO: " + QString::number(dropped) +
		           (dropped == 1 ? " fila del informe no se pudo leer"
		                         : " filas del informe no se pudieron leer") +
		           " (cortadas o sin veredicto): este plan NO las incluye");
	}
	return out;
}
