// Banco de las tres piezas de logica de v0.4, contra DATOS REALES del repo.
//
// Se comprueban ejecutandolas, no leyendolas: compilar no es funcionar. Los ficheros de
// prueba son los mismos que produjo el motor en el rescate real, incluido el censo de 1015
// clips — el que trae los casos raros que costaron aquel dia.
//
//     test_piezas.exe            (no necesita pantalla: es QtCore puro)
//
// Devuelve 0 si todo cuadra, 1 si no, y dice exactamente que fallo.

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTextStream>

#include "../CensusModel.h"
#include "../CheckReport.h"
#include "../ExtractPlan.h"

static int fallos = 0;
static QTextStream& out() { static QTextStream s(stdout); return s; }

static void chk(bool cond, const QString& que) {
	out() << (cond ? "  ok   " : "  FALLA ") << que << "\n";
	if (!cond) fallos++;
}

// El repo se localiza desde el ejecutable, que vive en gui/build/.
static QString repo() { return QStringLiteral(REPO_DIR); }

static void probarCheckReport() {
	out() << "\n=== CheckReport ===\n";

	// Caso 1: una reparacion limpia, con denominador.
	const QString limpio =
		"Info: saving C:/out/x_fixed.mp4\n"
		"Info: comprobacion: 459 fotogramas de ~454 que habia; decodificados 60+ (muestra), errores 0\n"
		"Info: el resultado abre y decodifica limpio\n";
	auto r1 = parseCheckReports(limpio);
	chk(r1.size() == 1, "un log con una reparacion da UN informe");
	if (r1.size() == 1) {
		chk(r1[0].frames == 459, "lee los fotogramas (459)");
		chk(r1[0].expected == 454, "lee el denominador (454)");
		chk(r1[0].decoded == 60 && r1[0].decoded_capped, "lee '60+' como 60 con muestra cortada");
		chk(r1[0].errors == 0, "lee los errores (0)");
		chk(r1[0].ok, "lo marca como bueno");
		chk(r1[0].level() == CheckReport::Good, "nivel = Good");
	}

	// Caso 2: CARVING. Aqui NO hay denominador a proposito, y la trampa seria inventarselo.
	const QString carving =
		"Info: comprobacion: 1740 fotogramas (no se pudo estimar cuantos habia); decodificados 401+ (muestra), errores 0\n"
		"Info: el resultado abre y decodifica limpio\n"
		"Info: comprobacion: 912 fotogramas (no se pudo estimar cuantos habia); decodificados 60+ (muestra), errores 0\n"
		"Info: el resultado abre y decodifica limpio\n";
	auto r2 = parseCheckReports(carving);
	chk(r2.size() == 2, "dos salidas dan DOS informes");
	if (r2.size() == 2) {
		chk(r2[0].expected < 0, "sin denominador se queda en -1, no se lo inventa");
		chk(r2[0].frames == 1740 && r2[1].frames == 912, "cada informe con sus cifras");
	}

	// Caso 3: el AVISO con sus pistas detras.
	const QString malo =
		"Info: comprobacion: 111 fotogramas (no se pudo estimar cuantos habia); decodificados 60+ (muestra), errores 0\n"
		"Warning: AVISO: solo se recuperaron 111 de ~1865 fotogramas que habia\n"
		"Warning:   que probar: otra referencia, o '-rsv-carve' si el fichero perdio el indice\n";
	auto r3 = parseCheckReports(malo);
	chk(r3.size() == 1, "el caso con AVISO da un informe");
	if (r3.size() == 1) {
		chk(!r3[0].warning.isEmpty(), "recoge el texto del AVISO");
		chk(r3[0].level() != CheckReport::Good, "no lo marca como bueno");
		chk(!r3[0].hints.isEmpty(), "recoge la linea 'que probar'");
	}

	// Caso 4: el que mas importa para no callar — un log SIN comprobaciones.
	chk(parseCheckReports("Info: hola\nWarning: adios\n").isEmpty(), "un log sin comprobacion da lista vacia");
	chk(parseCheckReports("").isEmpty(), "un log vacio no revienta");

	// REGRESION: LA TARJETA VERDE VACIA.
	//
	// La destaparon dos revisores independientes y ningun banco la cazaba. Es alcanzable de
	// verdad: MainWindow parte por '\n' el trozo que devuelve readAllStandardOutput(), asi
	// que un limite de bloque justo detras de "comprobacion:" deja el ancla sin cifras, la
	// linea siguiente ya no es ancla y se ignora, y el veredicto de mas abajo entra igual.
	// Antes daba VERDE, con la linea de cifras vacia y la ventana diciendo "Completado y
	// comprobado" — con los errores escritos en pantalla justo al lado.
	{
		const QString partido =
			"Info: comprobacion: \n"
			"459 fotogramas de ~454 que habia; decodificados 60+ (muestra), errores 400\n"
			"Info: el resultado abre y decodifica limpio\n";
		auto r = parseCheckReports(partido);
		chk(r.size() == 1, "ancla partida: sale un informe");
		if (r.size() == 1)
			chk(r[0].level() != CheckReport::Good,
			    "ancla partida SIN cifras NO puede salir verde (tarjeta verde vacia)");
	}

	// Caso 5: basura. No debe lanzar ni inventar.
	const QString basura = "Info: comprobacion: \nInfo: comprobacion: abc fotogramas de ~\n"
	                       "Info: comprobacion: 99999999999999999999 fotogramas; errores -5\n";
	auto r5 = parseCheckReports(basura);
	chk(true, QString("con basura no revienta (devolvio %1)").arg(r5.size()));
}

static void probarCensusModel() {
	out() << "\n=== CensusModel ===\n";

	struct { const char* ruta; CensusFamily fam; int filas; } casos[] = {
		{ "/testbed/carving/image1.bin.clipmap.json", CensusFamily::Sony, -1 },
		{ "/testbed/ts/image-ts.bin.tsmap.json", CensusFamily::MpegTs, -1 },
		{ "/testbed/generic/hostiles/A-wrap-stsz4M.img.mp4map.json", CensusFamily::Mp4, 1 },
	};
	for (const auto& c : casos) {
		const QString p = repo() + c.ruta;
		if (!QFile::exists(p)) { out() << "  (falta " << c.ruta << ", se salta)\n"; continue; }
		const Census cs = readCensus(p);
		chk(cs.ok(), QString("%1: se lee").arg(c.ruta));
		chk(cs.family == c.fam, QString("%1: familia correcta (%2)").arg(c.ruta, cs.familyName()));
		chk(!cs.rows.isEmpty(), QString("%1: trae filas (%2)").arg(c.ruta).arg(cs.rows.size()));
		if (c.filas > 0) chk(cs.rows.size() == c.filas, QString("%1: %2 filas").arg(c.ruta).arg(c.filas));
	}

	// LA PRUEBA DE FUEGO: el censo real de 1015 clips, con sus casos raros.
	const QString real = repo() + "/casos/rescate-2026-08/datos.img.mp4map.json";
	if (QFile::exists(real)) {
		QElapsedTimer t; t.start();
		const Census cs = readCensus(real);
		const qint64 ms = t.elapsed();
		chk(cs.ok(), "censo REAL: se lee");
		chk(cs.rows.size() == 1015, QString("censo REAL: 1015 filas (salieron %1)").arg(cs.rows.size()));
		chk(ms < 5000, QString("censo REAL: tarda menos de 5 s (tardo %1 ms)").arg(ms));
		int sosp = 0, sin_moov = 0;
		for (const CensusRow& r : cs.rows) { if (r.suspicious) sosp++; if (!r.has_moov) sin_moov++; }
		out() << "  (censo real: " << sosp << " sospechosos, " << sin_moov << " sin indice)\n";
		chk(sosp > 0, "censo REAL: encuentra sospechosos (los mdat fantasma)");
	} else {
		out() << "  (falta el censo real, se salta la prueba de fuego)\n";
	}

	// REGRESION: UN OFFSET ILEGIBLE NO ABSUELVE A NADIE.
	//
	// Un 'off' ausente, con texto o fuera del rango exacto de double caia a 0 igual que el
	// clip legitimo que empieza en el byte 0 de la imagen, y la regla 'off <= 0 -> no es
	// sospechoso' convertia "no se pudo leer" en el veredicto "esto es un fichero de
	// verdad" — que es justo el juicio que este modulo existe para emitir.
	{
		const QString j = QDir::tempPath() + "/untrunc_test_censo.json";
		QFile f(j);
		if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
			f.write("{\"image\":\"x.img\",\"image_bytes\":100,\"clips\":[\n"
			        " {\"index\":0,\"off\":0,\"end\":512,\"bytes\":512,\"brand\":\"mp42\",\"has_moov\":true},\n"
			        " {\"index\":1,\"off\":1e300,\"end\":2048,\"bytes\":512,\"brand\":\"mp42\",\"has_moov\":true},\n"
			        " {\"index\":2,\"off\":\"basura\",\"end\":4096,\"bytes\":512,\"brand\":\"mp42\",\"has_moov\":true},\n"
			        " {\"index\":3,\"end\":8192,\"bytes\":512,\"brand\":\"mp42\",\"has_moov\":true}\n"
			        "]}\n");
			f.close();
			const Census c = readCensus(j);
			chk(c.ok() && c.rows.size() == 4, "censo con offsets ilegibles: se lee entero");
			if (c.rows.size() == 4) {
				chk(!c.rows[0].suspicious, "off 0 legitimo (byte 0 de la imagen): NO sospechoso");
				chk(c.rows[1].suspicious, "off fuera de rango (1e300): sospechoso, no absuelto");
				chk(c.rows[2].suspicious, "off que es texto: sospechoso, no absuelto");
				chk(c.rows[3].suspicious, "off ausente: sospechoso, no absuelto");
			}
		}
		QFile::remove(j);
	}

	// Hostiles: nada de esto puede lanzar ni colgar.
	chk(!readCensus(repo() + "/no-existe.json").ok(), "un fichero que no existe da error, no lanza");
	chk(!readCensus("").ok(), "una ruta vacia da error");
}

static void probarExtractPlan() {
	out() << "\n=== ExtractPlan ===\n";

	const QString real = repo() + "/testbed/generic/hostiles/A-wrap-stsz4M.img.extract.csv";
	if (QFile::exists(real)) {
		const ExtractPlan p = readExtractPlan(real);
		chk(p.ok(), "CSV real: se lee");
		chk(!p.confirmLabel().isEmpty(), "CSV real: la etiqueta del boton lleva algo");
		out() << "  (boton: \"" << p.confirmLabel() << "\")\n";
		for (const QString& s : p.summaryLines()) out() << "  resumen: " << s << "\n";
	}

	// Fabricado: los cuatro veredictos, comas dentro de comillas, campos vacios, y una
	// ultima fila cortada — que es como acaba el CSV de una extraccion interrumpida.
	const QString cab = "indice,offset,bytes,MB,fecha,origen_fecha,camara,resolucion,vcodec,"
	                    "acodec,segundos,muestras_video,marca_ftyp,MB_ilegible,pct_ilegible,"
	                    "MB_ilegible_bruto,MB_datos,veredicto,fichero\n";
	QString csv = cab;
	csv += "0,0,1048576,1,\"2021-01-01_10-00-00\",\"mvhd\",\"Sony\",1920x1080,\"avc1\",\"mp4a\",10,300,\"XAVC\",0,\"0.0pct\",0,1,\"limpio\",\"a.MP4\"\n";
	csv += "1,10,2097152,2,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"qt  \",1,\"50.0pct\",1,2,\"sospechoso\",\"b, con coma.MP4\"\n";
	csv += "2,20,3145728,3,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"mp42\",0,\"0.0pct\",0,3,\"estructura incompleta\",\"c.MP4\"\n";
	csv += "3,30,4194304,4,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"mp42\",0,\"2.0pct\",0,4,\"con huecos\",\"d.MP4\"\n";
	csv += "4,40,5242880,5,\"\",\"\",\"\",0x0,\"\",\"\",0,0,\"mp42\",0,\"0.0";   // cortada

	const QString tmp = QDir::tempPath() + "/untrunc_test_plan.csv";
	{ QFile f(tmp); if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write(csv.toUtf8()); }
	const ExtractPlan p = readExtractPlan(tmp);
	chk(p.ok(), "CSV fabricado: se lee pese a la fila cortada");
	chk(p.rows.size() >= 4, QString("CSV fabricado: al menos las 4 filas completas (%1)").arg(p.rows.size()));
	if (p.rows.size() >= 2) {
		chk(p.rows[1].filename.contains(','), "respeta una coma DENTRO de comillas");
		chk(p.rows[1].destSubdir() == "sospechosos",
		    QString("el sospechoso va a 'sospechosos/', no a 'para-reparar/' (fue a '%1')").arg(p.rows[1].destSubdir()));
	}
	chk(p.suspicious >= 1, "cuenta el sospechoso");
	QFile::remove(tmp);

	// Hostiles.
	chk(!readExtractPlan(repo() + "/no-existe.csv").ok(), "un CSV que no existe da error, no lanza");
	{
		const QString vacio = QDir::tempPath() + "/untrunc_test_vacio.csv";
		{ QFile f(vacio); f.open(QIODevice::WriteOnly); }
		chk(!readExtractPlan(vacio).ok(), "un CSV vacio da error");
		QFile::remove(vacio);
	}
	{
		const QString solo = QDir::tempPath() + "/untrunc_test_solo.csv";
		{ QFile f(solo); if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write(cab.toUtf8()); }
		chk(!readExtractPlan(solo).ok(), "un CSV con solo la cabecera da error (no hay plan)");
		QFile::remove(solo);
	}
}

int main(int argc, char** argv) {
	QCoreApplication app(argc, argv);
	out() << "banco de las tres piezas de la GUI, contra datos reales de " << repo() << "\n";
	probarCheckReport();
	probarCensusModel();
	probarExtractPlan();
	out() << "\n" << (fallos == 0 ? "TODO CUADRA" : QString("%1 COMPROBACION(ES) FALLARON").arg(fallos)) << "\n";
	out().flush();
	return fallos == 0 ? 0 : 1;
}
