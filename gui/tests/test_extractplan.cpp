// BANCO DE PRUEBAS DE ExtractPlan — sin pantalla, sin motor, sin disco dañado.
//
// Por que existe: readExtractPlan() decide DOS cosas de las que depende que el usuario
// encuentre sus videos — cuantos hay y en que subcarpeta va cada uno— y las decide leyendo un
// fichero que puede llegar cortado, con basura o con numeros absurdos, porque lo escribe una
// herramienta que estaba leyendo un disco moribundo cuando se interrumpio.
//
// Nada de esto se puede comprobar mirando la ventana. Si se puede comprobar aqui:
//   - sobre los CSV REALES del repo (testbed/), que son la unica verdad conocida;
//   - sobre casos hostiles fabricados en un directorio temporal, incluido el que de verdad
//     pasa: la ultima fila cortada a la mitad.
//
// Lo que este banco NO comprueba, y hay que decirlo: que la ventana enseñe esto bien, y —sobre
// todo— que quien lo pinte avise de la TRAMPA 2 de ExtractPlan.h (el '-dry-run' que dice que
// no toca nada SI escribe el CSV). Eso es del integrador, no de este fichero.
//
// Uso:
//     TestExtractPlan.exe                 <- busca el repo hacia arriba desde el .exe y el cwd
//     TestExtractPlan.exe C:/work/untrunc-master   <- o se le dice la raiz a mano
// Devuelve 0 si todo cuadra y 1 si algo falla.
//
// Para el que integre (NO se toca CMakeLists.txt desde aqui, a proposito):
//     qt_add_executable(TestExtractPlan tests/test_extractplan.cpp ExtractPlan.h ExtractPlan.cpp)
//     target_link_libraries(TestExtractPlan PRIVATE Qt6::Core)

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include <cmath>

#include "../ExtractPlan.h"

namespace {

int g_checks = 0;
int g_fail = 0;

QTextStream& out() {
	static QTextStream s(stdout);
	return s;
}

// Una linea por comprobacion, con el valor encontrado SIEMPRE a la vista. Un banco que solo
// dice "ok" obliga a fiarse de el; este deja ver el dato aunque pase.
void say(bool good, const QString& what, const QString& got, const QString& want) {
	g_checks++;
	if (!good) g_fail++;
	out() << (good ? "  ok    " : "  FALLA ") << what;
	if (!got.isNull()) out() << "  = [" << got << "]";
	if (!good && !want.isNull()) out() << "   esperaba [" << want << "]";
	out() << "\n";
	out().flush();
}

void yes(bool cond, const QString& what) { say(cond, what, QString(), QString()); }

// Un porcentaje que NO se pudo leer ya no vale 0.0 ni 100.0: vale NaN, o sea "no se sabe"
// (arreglo A3b). Pintarlo como 0 % era elegir el valor mas tranquilizador posible para un dato
// que nadie pudo leer — trampa 93. Y NaN necesita comprobacion propia porque no es igual ni a
// si mismo, asi que el eqd() de siempre da falso con cualquier esperado.
void esNoSeSabe(double got, const QString& what) {
	say(std::isnan(got), what, QString::number(got), QStringLiteral("nan (no se sabe)"));
}

void eqs(const QString& got, const QString& want, const QString& what) {
	say(got == want, what, got, want);
}

void eqn(long long got, long long want, const QString& what) {
	say(got == want, what, QString::number(got), QString::number(want));
}

void eqd(double got, double want, const QString& what) {
	say(std::fabs(got - want) < 1e-6, what, QString::number(got, 'f', 4), QString::number(want, 'f', 4));
}

// Los saltos de linea dentro de un campo son legales (y se prueban abajo): al volcarlos hay
// que verlos, no dejar que partan el informe del banco en dos.
QString oneLine(const QString& s) {
	QString t = s;
	t.replace("\n", "\\n");
	t.replace("\r", "\\r");
	return t;
}

void dump(const QString& title, const ExtractPlan& p) {
	out() << "\n=== " << title << "\n";
	out() << "    error=[" << oneLine(p.error) << "]  ok=" << (p.ok() ? "si" : "no")
	      << "  filas=" << p.rows.size()
	      << "  limpio=" << p.clean << "  reparar=" << p.to_repair
	      << "  sospechoso=" << p.suspicious << "  incompleto=" << p.incomplete
	      << "  total_mb=" << QString::number(p.total_mb, 'f', 3) << "\n";
	out() << "    boton: [" << p.confirmLabel() << "]\n";
	const QStringList lines = p.summaryLines();
	for (const QString& l : lines) out() << "    resumen: [" << l << "]\n";
	for (const ExtractRow& r : p.rows) {
		out() << "    [" << r.index << "] " << r.bytes << " B  "
		      << QString::number(r.mb, 'f', 2) << " MB  fecha=[" << oneLine(r.date)
		      << "] cam=[" << oneLine(r.camera) << "] res=[" << r.resolution
		      << "] pct=" << QString::number(r.pct_unreadable, 'f', 2)
		      << " veredicto=[" << oneLine(r.verdict) << "] destino=[" << r.destSubdir()
		      << "] fichero=[" << oneLine(r.filename) << "]\n";
	}
	out().flush();
}

// La cabecera exacta que escribe src/extract.cpp. Si el motor cambia el orden de las columnas,
// este banco sigue valiendo (el lector busca por nombre) pero conviene actualizarla.
const char* const kHeader =
	"indice,offset,bytes,MB,fecha,origen_fecha,camara,resolucion,vcodec,acodec,segundos,"
	"muestras_video,marca_ftyp,MB_ilegible,pct_ilegible,MB_ilegible_bruto,MB_datos,veredicto,fichero\n";

// Se escribe con bytes explicitos (y '\n' explicitos) y no con cadenas crudas de C++ porque el
// caso importante —la fila cortada— depende de que el fichero acabe EXACTAMENTE donde se dice.
QString writeCsv(const QString& dir, const QString& name, const QByteArray& content) {
	const QString path = dir + "/" + name;
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly)) {
		out() << "  FALLA no se pudo crear el fichero de prueba " << path << "\n";
		g_fail++;
		g_checks++;
		return path;
	}
	f.write(content);
	f.close();
	return path;
}

// Busca un fichero del repo subiendo desde el cwd y desde el propio .exe (que vive en
// gui/build/...). Asi el banco corre igual desde la carpeta de compilacion o desde dist/.
QString findRepoFile(const QString& rel, const QString& hint) {
	QStringList roots;
	if (!hint.isEmpty()) roots << hint;
	roots << QDir::currentPath() << QCoreApplication::applicationDirPath();
	for (const QString& r0 : roots) {
		QDir d(r0);
		for (int up = 0; up < 8; up++) {
			const QString cand = d.absoluteFilePath(rel);
			if (QFile::exists(cand)) return cand;
			if (!d.cdUp()) break;
		}
	}
	return QString();
}

}  // namespace

int main(int argc, char** argv) {
	QCoreApplication app(argc, argv);
	const QString hint = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();

	out() << "# banco de ExtractPlan\n";

	QTemporaryDir tmp;
	if (!tmp.isValid()) {
		out() << "FALLA: no hay directorio temporal donde fabricar los casos hostiles\n";
		out().flush();
		return 1;
	}
	const QString dir = tmp.path();
	out() << "# casos hostiles en: " << dir << "\n";

	// ---------------------------------------------------------------------------------
	// 1. DATOS REALES DEL REPO.
	// ---------------------------------------------------------------------------------
	{
		const QString real = findRepoFile("testbed/generic/image/generic-card.img.extract.csv", hint);
		if (real.isEmpty()) {
			// Se cuenta como fallo y no como "saltado": un banco que se salta en silencio la
			// unica prueba con datos de verdad da luz verde sin haber verificado nada.
			yes(false, "encontrar testbed/generic/image/generic-card.img.extract.csv "
			           "(pasa la raiz del repo como argumento si corre desde otro sitio)");
		} else {
			const ExtractPlan p = readExtractPlan(real);
			dump("REAL: generic-card.img.extract.csv", p);
			yes(p.ok(), "el CSV real se lee");
			eqs(p.error, QString(), "sin error");
			eqn(p.rows.size(), 8, "filas");
			eqn(p.clean, 2, "limpios");
			eqn(p.suspicious, 5, "sospechosos");
			eqn(p.incomplete, 1, "estructura incompleta");
			eqn(p.to_repair, 0, "para reparar");

			// Los tamanos salen de 'bytes', no de la columna MB (que el motor trunca a entero).
			const double mb0 = 113671732.0 / 1048576.0;
			eqd(p.rows.at(0).mb, mb0, "MB de la fila 0 calculado desde bytes");
			eqn(p.rows.at(0).bytes, 113671732, "bytes de la fila 0");
			eqn(p.rows.at(0).index, 0, "indice de la fila 0");
			eqs(p.rows.at(0).resolution, "3840x2160", "resolucion de la fila 0");
			eqs(p.rows.at(0).verdict, "limpio", "veredicto de la fila 0");
			eqs(p.rows.at(0).filename, "sin-fecha_3840x2160_c0000.MP4", "fichero de la fila 0");

			// Los destinos REALES, que es lo que la consola dice mal.
			eqs(p.rows.at(0).destSubdir(), QString(), "limpio -> raiz del destino");
			eqs(p.rows.at(1).destSubdir(), "sospechosos", "sospechoso -> sospechosos/");
			eqs(p.rows.at(4).destSubdir(), "para-reparar", "estructura incompleta -> para-reparar/");
			eqs(p.rows.at(4).resolution, QString(), "0x0 se guarda vacio, no como resolucion");
			eqd(p.rows.at(1).pct_unreadable, 0.0, "pct de la fila 1");

			eqs(p.confirmLabel(), "Extraer 8 videos (460 MB)", "texto del boton");
			const QStringList s = p.summaryLines();
			eqn(s.size(), 3, "lineas del resumen");
			if (s.size() == 3) {
				eqs(s.at(0), "limpio: 2 videos (217 MB)  ->  carpeta principal", "resumen 1");
				eqs(s.at(1), "estructura incompleta: 1 video (108 MB)  ->  para-reparar/", "resumen 2");
				eqs(s.at(2), "sospechoso: 5 videos (134 MB)  ->  sospechosos/", "resumen 3");
			}
		}
	}
	{
		const QString real = findRepoFile("testbed/generic/hostiles/A-wrap-stsz4M.img.extract.csv", hint);
		if (real.isEmpty()) {
			yes(false, "encontrar testbed/generic/hostiles/A-wrap-stsz4M.img.extract.csv");
		} else {
			const ExtractPlan p = readExtractPlan(real);
			dump("REAL: A-wrap-stsz4M.img.extract.csv (una sola fila)", p);
			yes(p.ok(), "el CSV real de una fila se lee");
			eqn(p.rows.size(), 1, "filas");
			eqn(p.clean, 1, "limpios");
			eqs(p.rows.at(0).date, QString(), "fecha vacia se queda vacia");
			eqs(p.rows.at(0).camera, QString(), "camara vacia se queda vacia");
			eqs(p.confirmLabel(), "Extraer 1 video (2.0 MB)", "singular y unidad MB");
		}
	}

	// ---------------------------------------------------------------------------------
	// 2. LOS CUATRO VEREDICTOS, COMAS DENTRO DE COMILLAS, COMILLAS DOBLADAS Y CAMPOS VACIOS.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c(kHeader);
		c += "0,0,1048576,1,\"2026-08-01_10-00-00\",\"mvhd\",\"Sony, ILCE-7M4\",3840x2160,"
		     "\"hvc1\",\"mp4a\",10,300,\"XAVC\",0,\"0.0pct\",0,1,\"limpio\","
		     "\"2026-08-01_10-00-00_Sony, ILCE-7M4_3840x2160_c0000.MP4\"\n";
		c += "1,1048576,2097152,2,\"\",\"\",\"\",1920x1080,\"avc1\",\"\",5,150,\"isom\",1,"
		     "\"12.5pct\",1,2,\"con huecos\",\"sin-fecha_1920x1080_c0001_huecos-12.5pct.MP4\"\n";
		c += "2,3145728,3145728,3,\"2026-08-02_11-00-00\",\"mdat\",\"GoPro \"\"HERO\"\" 12\",0x0,"
		     "\"\",\"\",0,0,\"\",3,\"100pct\",3,0,\"DANADO\",\"2026-08-02_11-00-00_c0002_DANADO-100pct.MP4\"\n";
		c += "3,6291456,4194304,4,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"estructura incompleta\",\"sin-fecha_c0003_incompleto.MP4\"\n";
		c += "4,10485760,5242880,5,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"sospechoso\",\"sin-fecha_c0004_sospechoso.MP4\"\n";
		// La ultima es la que el motor escribe cuando NINGUN destino tenia hueco: el 'fichero'
		// no es un nombre sino "(sin espacio)". La fila es un dato, no se filtra.
		c += "5,15728640,6291456,6,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"(sin espacio)\"\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "cuatro-veredictos.csv", c));
		dump("HOSTIL: cuatro veredictos + comas y comillas dentro de campos", p);

		yes(p.ok(), "se lee");
		eqn(p.rows.size(), 6, "filas");
		// La fila [5] es "(sin espacio)": el motor ya dijo que ese video NO cabe en el destino.
		// Desde el arreglo A3c deja de contarse como extraible — antes inflaba el boton y los
		// totales prometiendo mas videos y mas megas de los que se iban a escribir, sobre LA
		// autorizacion para escribir cientos de GB. Por eso 'limpios' baja de 2 a 1.
		eqn(p.clean, 1, "limpios (la fila '(sin espacio)' ya no cuenta)");
		eqn(p.to_repair, 1, "para reparar (DANADO)");
		eqn(p.incomplete, 1, "estructura incompleta");
		eqn(p.suspicious, 1, "sospechosos");
		// LA trampa del formato: si esto falla, alguien partio por comas a secas.
		eqs(p.rows.at(0).camera, "Sony, ILCE-7M4", "coma DENTRO del campo entrecomillado");
		eqs(p.rows.at(0).filename, "2026-08-01_10-00-00_Sony, ILCE-7M4_3840x2160_c0000.MP4",
		    "coma dentro del nombre de fichero");
		eqs(p.rows.at(0).date, "2026-08-01_10-00-00", "fecha");
		eqs(p.rows.at(2).camera, "GoPro \"HERO\" 12", "comillas dobladas -> una comilla");
		eqs(p.rows.at(2).resolution, QString(), "0x0 -> vacio");
		eqs(p.rows.at(1).resolution, "1920x1080", "resolucion de verdad");
		eqd(p.rows.at(1).pct_unreadable, 12.5, "pct_ilegible '12.5pct'");
		eqd(p.rows.at(2).pct_unreadable, 100.0, "pct_ilegible '100pct'");
		eqs(p.rows.at(1).destSubdir(), QString(), "'con huecos' se queda en la raiz");
		eqs(p.rows.at(2).destSubdir(), "para-reparar", "DANADO -> para-reparar/");
		eqs(p.rows.at(3).destSubdir(), "para-reparar", "estructura incompleta -> para-reparar/");
		eqs(p.rows.at(4).destSubdir(), "sospechosos", "sospechoso -> sospechosos/ (NO para-reparar)");
		eqs(p.rows.at(5).filename, "(sin espacio)", "la fila sin espacio se conserva tal cual");
		// 21 MiB eran los seis; la fila "(sin espacio)" son 6 MiB que no se van a escribir.
		eqd(p.total_mb, 15.0, "total en MB, sin la fila que no cabe (1+2+3+4+5 MiB)");
		eqs(p.confirmLabel(), "Extraer 5 videos (15 MB)", "texto del boton, con la cifra REAL");

		const QStringList s = p.summaryLines();
		// Seis lineas, no cinco: se anade una de AVISO por la fila que no cabe. Ese aviso es
		// el punto del arreglo — el video no desaparece del informe, solo deja de contarse
		// como si se fuera a escribir.
		eqn(s.size(), 6, "una por veredicto + el aviso de lo que no cabe");
		if (s.size() == 6) {
			eqs(s.at(0), "limpio: 1 video (1.0 MB)  ->  carpeta principal", "resumen 1");
			eqs(s.at(1), "con huecos: 1 video (2.0 MB)  ->  carpeta principal", "resumen 2");
			eqs(s.at(2), "estructura incompleta: 1 video (4.0 MB)  ->  para-reparar/", "resumen 3");
			eqs(s.at(3), "DANADO: 1 video (3.0 MB)  ->  para-reparar/", "resumen 4");
			eqs(s.at(4), "sospechoso: 1 video (5.0 MB)  ->  sospechosos/", "resumen 5");
		}
		// El aviso que la cabecera no puede dar: los contadores no suman las filas porque
		// 'con huecos' no tiene contador propio, y ahora ademas la fila que no cabe queda
		// fuera de los cuatro.
		eqn(p.clean + p.to_repair + p.incomplete + p.suspicious, 4,
		    "los 4 contadores suman 4 de 6 filas ('con huecos' sin contador, '(sin espacio)' fuera)");
	}

	// ---------------------------------------------------------------------------------
	// 3. LA ULTIMA FILA CORTADA A LA MITAD. Asi acaba el CSV de una extraccion interrumpida.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c(kHeader);
		c += "0,0,1048576,1,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"sin-fecha_c0000.MP4\"\n";
		// Cortada DENTRO de un campo entrecomillado: las comillas se quedan abiertas y no hay
		// salto de linea final. Si el troceo no controla eso, aqui se cuelga o inventa una fila.
		c += "1,1048576,2097152,2,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,\"sospe";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "cortada-en-medio-de-campo.csv", c));
		dump("HOSTIL: ultima fila cortada dentro de un campo entrecomillado", p);
		yes(p.ok(), "las filas buenas siguen valiendo");
		eqn(p.rows.size(), 1, "la fila cortada se tira, no se rellena");
		eqn(p.clean, 1, "limpios");
		eqn(p.suspicious, 0, "el 'sospe' a medias NO se cuenta como sospechoso");
		eqs(p.confirmLabel(), "Extraer 1 video (1.0 MB)", "el boton solo promete lo que hay");
	}
	{
		QByteArray c(kHeader);
		c += "0,0,1048576,1,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"sin-fecha_c0000.MP4\"\n";
		// Cortada JUSTO despues del veredicto: la fila tiene 18 campos de 19 y no acaba en
		// salto de linea. Tambien se tira: sin nombre de fichero no es un plan, es medio plan.
		c += "1,1048576,2097152,2,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,\"sospechoso\"";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "cortada-tras-veredicto.csv", c));
		dump("HOSTIL: ultima fila cortada justo tras el veredicto", p);
		eqn(p.rows.size(), 1, "la fila incompleta se tira");
		eqn(p.suspicious, 0, "y no se cuenta");
	}
	{
		// Contraste necesario: un CSV COMPLETO al que un editor le quito el salto de linea
		// final NO puede perder su ultima fila.
		QByteArray c(kHeader);
		c += "0,0,1048576,1,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"sin-fecha_c0000.MP4\"";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "sin-salto-final.csv", c));
		dump("HOSTIL: fila completa pero sin salto de linea final", p);
		eqn(p.rows.size(), 1, "una fila completa sin '\\n' final SI cuenta");
		eqn(p.clean, 1, "limpios");
	}

	// ---------------------------------------------------------------------------------
	// 4. CABECERA QUE NO CUADRA CON LAS FILAS.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c(kHeader);
		c += "1,2,3\n";
		c += "4,5,6\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "cabecera-descuadrada.csv", c));
		dump("HOSTIL: cabecera de 19 columnas y filas de 3", p);
		yes(!p.ok(), "no se da por bueno");
		yes(!p.error.isEmpty(), "lo dice en 'error' en vez de callarse");
		eqn(p.rows.size(), 0, "ninguna fila inventada");
		eqs(p.confirmLabel(), "No hay nada que extraer", "el boton no promete nada");
		eqn(p.summaryLines().size(), 0, "resumen vacio");
	}
	{
		QByteArray c("indice,offset,bytes,MB,fecha\n");
		c += "0,0,1048576,1,\"\"\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "sin-columna-veredicto.csv", c));
		dump("HOSTIL: cabecera sin la columna 'veredicto'", p);
		yes(!p.ok(), "no se da por bueno");
		yes(p.error.contains("veredicto"), "el error dice que falta la columna");
	}

	// ---------------------------------------------------------------------------------
	// 5. FICHEROS QUE NO SON UN INFORME.
	// ---------------------------------------------------------------------------------
	{
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "solo-cabecera.csv", QByteArray(kHeader)));
		dump("HOSTIL: solo la cabecera, cero filas", p);
		yes(!p.ok(), "no se da por bueno");
		yes(!p.error.isEmpty(), "con error");
	}
	{
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "vacio.csv", QByteArray()));
		dump("HOSTIL: fichero de 0 bytes", p);
		yes(!p.ok(), "no se da por bueno");
		yes(!p.error.isEmpty(), "con error");
	}
	{
		const ExtractPlan p = readExtractPlan(dir + "/no-existe-esto.csv");
		dump("HOSTIL: ruta que no existe", p);
		yes(!p.ok(), "no se da por bueno");
		yes(p.error.contains("no existe"), "el error dice que no existe");
	}
	{
		const ExtractPlan p = readExtractPlan(QString());
		dump("HOSTIL: ruta vacia", p);
		yes(!p.ok(), "no se da por bueno");
		yes(!p.error.isEmpty(), "con error");
	}
	{
		const ExtractPlan p = readExtractPlan(dir);
		dump("HOSTIL: le pasan un directorio en vez de un fichero", p);
		yes(!p.ok(), "no se da por bueno");
		yes(!p.error.isEmpty(), "con error");
	}
	{
		// Basura binaria con bytes que NO son UTF-8 valido y con ceros en medio: es lo que sale
		// de un sector pisado. No puede lanzar ni colgarse.
		QByteArray junk;
		for (int i = 0; i < 4096; i++) junk.append((char)((i * 37 + 11) & 0xFF));
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "basura.bin", junk));
		dump("HOSTIL: 4 KB de basura binaria", p);
		yes(!p.ok(), "no se da por bueno");
		yes(!p.error.isEmpty(), "con error, y sin excepciones");
	}

	// ---------------------------------------------------------------------------------
	// 6. BOM DE EXCEL, CRLF, OTRO ORDEN DE COLUMNAS Y COLUMNAS QUE FALTAN.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c("\xEF\xBB\xBF" "veredicto,fichero,indice,bytes,pct_ilegible\r\n");
		c += "\"sospechoso\",\"x_c0009.MP4\",9,1048576,\"3.5pct\"\r\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "excel-bom-crlf.csv", c));
		dump("HOSTIL: BOM + CRLF + columnas en otro orden", p);
		yes(p.ok(), "se lee igual");
		eqn(p.rows.size(), 1, "filas");
		eqn(p.suspicious, 1, "sospechosos");
		eqn(p.rows.at(0).index, 9, "indice leido por NOMBRE de columna, no por posicion");
		eqn(p.rows.at(0).bytes, 1048576, "bytes");
		eqd(p.rows.at(0).pct_unreadable, 3.5, "pct");
		eqs(p.rows.at(0).destSubdir(), "sospechosos", "destino");
		eqs(p.rows.at(0).date, QString(), "las columnas que faltan quedan vacias, no a medias");
		eqs(p.confirmLabel(), "Extraer 1 video (1.0 MB)", "texto del boton");
	}

	// ---------------------------------------------------------------------------------
	// 7. NUMEROS ABSURDOS Y UN VEREDICTO DESCONOCIDO.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c(kHeader);
		// negativos por todas partes y un pct que no es un numero
		c += "-7,-1,-1048576,-1,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"pctpct\",0,0,"
		     "\"limpio\",\"raro_c0000.MP4\"\n";
		// texto donde van numeros, un entero que no cabe en 64 bits y un pct imposible
		c += "abc,x,99999999999999999999,y,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"999pct\",0,0,"
		     "\"marciano\",\"raro_c0001.MP4\"\n";
		// 1 PiB + 1 byte, con la columna MB igual de absurda: ningun clip pesa eso
		c += "2,0,1125899906842625,9999999999999,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"absurdo_c0002.MP4\"\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "numeros-absurdos.csv", c));
		dump("HOSTIL: numeros absurdos y veredicto desconocido", p);
		yes(p.ok(), "se lee");
		eqn(p.rows.size(), 3, "filas");
		eqn(p.rows.at(0).index, 0, "un indice negativo vale 0, no -7");
		eqn(p.rows.at(0).bytes, 0, "bytes negativos valen 0");
		eqd(p.rows.at(0).mb, 0.0, "MB negativos valen 0");
		esNoSeSabe(p.rows.at(0).pct_unreadable, "'pctpct' no se pudo leer: NaN, no 0");
		eqn(p.rows.at(1).index, 0, "'abc' como indice vale 0");
		eqn(p.rows.at(1).bytes, 0, "un entero que desborda vale 0");
		esNoSeSabe(p.rows.at(1).pct_unreadable, "'999pct' es imposible: NaN, no 100");
		eqn(p.rows.at(2).bytes, 0, "1 PiB + 1 no es un tamano de video: 0");
		eqd(p.rows.at(2).mb, 0.0, "y la columna MB, igual de absurda, tampoco cuela");
		eqd(p.total_mb, 0.0, "el total no se lo lleva un numero de basura");
		eqs(p.confirmLabel(), "Extraer 3 videos (0.0 MB)", "texto del boton");
		eqs(p.rows.at(1).destSubdir(), QString(),
		    "un veredicto desconocido no se manda a una carpeta inventada");
		eqn(p.clean, 2, "solo los 'limpio' cuentan como limpios");
		eqn(p.to_repair + p.incomplete + p.suspicious, 0, "'marciano' no se cuenta en ningun cajon");
		const QStringList s = p.summaryLines();
		eqn(s.size(), 2, "el veredicto desconocido tambien sale en el resumen");
		// Un veredicto DESCONOCIDO no puede prometer destino. Antes se pintaba "carpeta
		// principal", lo que convertia un "no lo se" en una promesa concreta de donde iba a
		// encontrar el usuario sus ficheros — y encima la apuesta equivocada: en
		// src/extract.cpp la raiz solo la reciben 'limpio' y 'con huecos', asi que cualquier
		// veredicto nuevo del motor vendra con needs_repair y acabara en otra carpeta.
		if (s.size() == 2)
			eqs(s.at(1), "marciano: 1 video (0.0 MB)  ->  destino sin determinar (veredicto que no conozco)",
			    "resumen 2: un veredicto desconocido no promete destino");
	}

	// ---------------------------------------------------------------------------------
	// 8. SALTO DE LINEA DENTRO DE UN CAMPO ENTRECOMILLADO.
	//    csvQuote() dobla las comillas pero NO escapa los saltos: un metadato sacado de un
	//    fichero roto puede traer uno, y entonces "una linea = una fila" es mentira.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c(kHeader);
		c += "0,0,1048576,1,\"\",\"\",\"Sony\nraro\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"con_salto_c0000.MP4\"\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "salto-dentro-de-campo.csv", c));
		dump("HOSTIL: salto de linea dentro de un campo", p);
		eqn(p.rows.size(), 1, "sigue siendo UNA fila");
		eqs(p.rows.at(0).camera, "Sony\nraro", "el salto se conserva como dato");
		eqs(p.rows.at(0).filename, "con_salto_c0000.MP4", "y las columnas de despues no se mueven");
	}

	// ---------------------------------------------------------------------------------
	// 9. LA UNIDAD DEL BOTON: MB para lo pequeno, GB para lo grande.
	// ---------------------------------------------------------------------------------
	{
		QByteArray c(kHeader);
		for (int i = 0; i < 3; i++) {
			// 200 GiB por clip
			c += QByteArray::number(i) + ",0,214748364800,204800,\"\",\"\",\"\",0x0,\"\",\"\",0,0,"
			     "\"\",0,\"0.0pct\",0,0,\"limpio\",\"grande.MP4\"\n";
		}
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "600gb.csv", c));
		dump("HOSTIL: 600 GB, la escala del caso real", p);
		eqd(p.total_mb, 614400.0, "total en MB");
		eqs(p.confirmLabel(), "Extraer 3 videos (600 GB)", "unidad GB, sin decimales");
	}
	{
		QByteArray c(kHeader);
		c += "0,0,1610612736,1536,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"\",0,\"0.0pct\",0,0,"
		     "\"limpio\",\"gigote.MP4\"\n";
		const ExtractPlan p = readExtractPlan(writeCsv(dir, "1-5gb.csv", c));
		dump("HOSTIL: 1,5 GB, el escalon donde el decimal si importa", p);
		eqs(p.confirmLabel(), "Extraer 1 video (1.5 GB)", "unidad GB con un decimal");
	}

	out() << "\n# " << g_checks << " comprobaciones, " << g_fail << " fallos\n";
	out() << (g_fail == 0 ? "# TODO CUADRA\n" : "# HAY FALLOS\n");
	out().flush();
	return g_fail == 0 ? 0 : 1;
}
