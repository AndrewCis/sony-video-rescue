// BANCO DE PRUEBAS DE CheckReport, SIN PANTALLA.
//
// Por que existe: la autocomprobacion del motor solo vive en el LOG, y el hilo comun de todo
// lo que salio mal en el rescate real fue que la informacion estaba delante y nadie la
// miraba. Si el lector del log se equivoca en silencio, la interfaz volvera a enseñar un
// clip recuperado al 6 % como si estuviera bien — o sea, el fallo original otra vez pero
// ahora con una tarjeta verde de por medio, que es peor.
//
// Que se comprueba aqui, y por que en este orden:
//   1. Los SIETE logs de verdad del arnes (testbed/logs/P*.log). Son la unica prueba que no
//      se puede acomodar a la implementacion: los escribio el motor, no yo. Y se pasan dos
//      veces: crudos y como los deja la interfaz (hora delante y linea recortada,
//      MainWindow::appendLog), porque ese es el texto que va a recibir de verdad.
//   2. Casos fabricados que el arnes NO tiene: ningun log real del repo trae un AVISO, asi
//      que las cuatro ramas de veredicto de printRepairCheck se ejercitan a mano, copiadas
//      de src/profile.cpp:782-830.
//   3. Basura: lineas cortadas a la mitad, cifras que no caben, log vacio, y dos trampas de
//      texto que estan en el motor de verdad ("autocomprobacion:" y el "  aviso:" en
//      minuscula de nalfind.cpp:534).
//
// Uso (el destino se llama 'test_checkreport', gui/CMakeLists.txt):
//     test_checkreport.exe                 (busca la raiz del repo hacia arriba; desde
//                                           gui\build la encuentra sola)
//     test_checkreport.exe C:\work\untrunc-master
// Devuelve 0 si todo cuadra y 1 si algo no. No necesita QApplication ni plugin de
// plataforma: aqui no hay ni un QWidget, solo QtCore.
//
// Medido antes de entregarlo: 301 comprobaciones, 0 fallos.

#include "../CheckReport.h"

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QVector>

#include <cstdio>
#include <initializer_list>

namespace {

int g_fallos = 0;

QTextStream& out() {
	static QTextStream s(stdout);
	return s;
}

const char* nivel(CheckReport::Level l) {
	switch (l) {
	case CheckReport::Good: return "Good";
	case CheckReport::Warn: return "Warn";
	case CheckReport::Bad:  return "Bad";
	}
	return "?";
}

void comprueba(bool cond, const QString& que) {
	if (cond) {
		out() << "    ok    " << que << "\n";
	} else {
		out() << "    FALLO " << que << "\n";
		++g_fallos;
	}
}

void igual(int obtenido, int esperado, const QString& que) {
	comprueba(obtenido == esperado,
	          QStringLiteral("%1: %2 (esperaba %3)").arg(que).arg(obtenido).arg(esperado));
}

void igualTxt(const QString& obtenido, const QString& esperado, const QString& que) {
	comprueba(obtenido == esperado,
	          QStringLiteral("%1: \"%2\" (esperaba \"%3\")").arg(que, obtenido, esperado));
}

void igualNivel(CheckReport::Level obtenido, CheckReport::Level esperado, const QString& que) {
	comprueba(obtenido == esperado,
	          QStringLiteral("%1: %2 (esperaba %3)").arg(que,
	              QString::fromLatin1(nivel(obtenido)), QString::fromLatin1(nivel(esperado))));
}

// Se imprime SIEMPRE lo que se encontro, falle o no. Un banco que solo dice "ok" obliga a
// creerselo; asi se puede leer el informe y ver si los numeros son los del log.
void dump(const CheckReport& r, const QString& etiqueta) {
	out() << "      [" << etiqueta << "] frames=" << r.frames
	      << " expected=" << r.expected
	      << " decoded=" << r.decoded << (r.decoded_capped ? "+" : "")
	      << " errores=" << r.errors
	      << " ok=" << (r.ok ? "si" : "no")
	      << " vacio=" << (r.isEmpty() ? "si" : "no")
	      << " nivel=" << nivel(r.level()) << "\n";
	if (!r.warning.isEmpty()) out() << "        aviso: " << r.warning << "\n";
	for (const QString& h : r.hints) out() << "        pista: " << h << "\n";
}

// Monta un log a partir de lineas sueltas. Cada una termina en '\n' como las del motor.
QString lineas(std::initializer_list<const char*> ls) {
	QString s;
	for (const char* l : ls) {
		s += QString::fromLatin1(l);
		s += QLatin1Char('\n');
	}
	return s;
}

// Reproduce lo que la interfaz le hace al log antes de guardarlo (MainWindow::appendLog):
// recorta cada linea y le pone la hora delante. Importa porque destruye el "empieza por
// 'Info: '" que uno daria por seguro leyendo el motor.
QString comoLaInterfaz(const QString& crudo) {
	QString s;
	const QStringList ls = crudo.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
	for (const QString& l : ls) {
		s += QStringLiteral("[10:11:12] ");
		s += l.trimmed();
		s += QLatin1Char('\n');
	}
	return s;
}

QString leeTodo(const QString& path) {
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) return QString();
	const QByteArray raw = f.readAll();
	f.close();
	return QString::fromLocal8Bit(raw);
}

QString buscaRaiz(int argc, char** argv) {
	QStringList cands;
	if (argc > 1) cands << QString::fromLocal8Bit(argv[1]);
	cands << QStringLiteral(".") << QStringLiteral("..") << QStringLiteral("../..")
	      << QStringLiteral("../../..") << QStringLiteral("../../../..")
	      << QStringLiteral("C:/work/untrunc-master");
	for (const QString& c : cands)
		if (QFile::exists(c + QStringLiteral("/testbed/logs/P0_control.log"))) return c;
	return QString();
}

CheckReport hecho(int frames, int expected, int decoded, int errors, bool ok) {
	CheckReport r;
	r.frames = frames;
	r.expected = expected;
	r.decoded = decoded;
	r.errors = errors;
	r.ok = ok;
	return r;
}

// --- 1. LOS LOGS DE VERDAD ----------------------------------------------------------
//
// Cifras copiadas del contenido de testbed/logs/*.log tal como esta hoy en el repo. Los
// siete son reparaciones Sony completas: el motor no pudo estimar cuantos fotogramas habia
// (por eso expected = -1 en todos) y las siete terminaron limpias.
struct CasoReal {
	const char* fichero;
	int frames;
	int decoded;
};

// OJO con 'decoded': NO es una constante del proyecto. La muestra de la autocomprobacion
// tiene TOPE DE RELOJ (4 s, ver profile.cpp), asi que cuantos fotogramas entran depende de
// lo cargada que este la maquina. Fijar aqui el valor de una corrida concreta hacia que el
// banco fallara en la siguiente sin que nada estuviera roto: paso de verdad — 41 -> 40,
// 39 -> 42, 37 -> 41, catorce "fallos" que no lo eran, justo despues de relanzar el arnes.
//
// Lo estable, y lo que este banco debe comprobar, es que se LEA el numero que trae el log,
// sea cual sea. Por eso ahora es un MINIMO: se exige haber leido algo, no un valor que
// decide el reloj. 'frames' si es estable: sale del fichero reparado, no de una muestra.
const CasoReal kReales[] = {
	{ "P0_control.log",      912, 1 },
	{ "P1_zeros_3x8MB.log",  832, 1 },
	{ "P2_zeros_20x.log",    686, 1 },
	{ "P3_foreign_4x4MB.log",847, 1 },
	{ "P4_text_6x1MB.log",   846, 1 },
	{ "P5_heavy_60x.log",    357, 1 },
	{ "P6_moov_gone.log",    912, 1 },
};

void revisaCasoReal(const CheckReport& r, const CasoReal& c, const QString& via) {
	const QString t = QStringLiteral("%1 (%2)").arg(QString::fromLatin1(c.fichero), via);
	igual(r.frames, c.frames, t + QStringLiteral(" frames"));
	// El motor NO imprime denominador en estos: hay que dejarlo en -1, no rellenarlo.
	igual(r.expected, -1, t + QStringLiteral(" expected"));
	// Minimo, no igualdad: el numero lo decide el tope de reloj de la muestra (ver la nota
	// de kReales). Lo que se comprueba es que se leyo una cifra de verdad.
	comprueba(r.decoded >= c.decoded,
	          t + QStringLiteral(" decoded >= %1 (leyo %2)").arg(c.decoded).arg(r.decoded));
	comprueba(!r.decoded_capped, t + QStringLiteral(" la muestra NO salio cortada (sin '+')"));
	igual(r.errors, 0, t + QStringLiteral(" errores"));
	comprueba(r.ok, t + QStringLiteral(" el motor dijo que abre y decodifica limpio"));
	comprueba(r.warning.isEmpty(), t + QStringLiteral(" sin aviso"));
	comprueba(r.hints.isEmpty(), t + QStringLiteral(" sin pistas"));
	comprueba(!r.isEmpty(), t + QStringLiteral(" el informe trae datos"));
	igualNivel(r.level(), CheckReport::Good, t + QStringLiteral(" nivel"));
}

void pruebasReales(int argc, char** argv) {
	out() << "\n-- 1. logs REALES del arnes (testbed/logs) --\n";
	const QString raiz = buscaRaiz(argc, argv);
	if (raiz.isEmpty()) {
		// Esto cuenta como fallo a proposito: un banco que dice "todo bien" sin haber leido
		// un solo dato real esta mintiendo igual que la interfaz que queremos evitar.
		comprueba(false, QStringLiteral("no encuentro testbed/logs/P0_control.log; "
		                                "pasa la raiz del repo como argumento"));
		return;
	}
	out() << "    raiz: " << raiz << "\n";

	QString todos;
	for (const CasoReal& c : kReales) {
		const QString log = leeTodo(raiz + QStringLiteral("/testbed/logs/")
		                            + QString::fromLatin1(c.fichero));
		comprueba(!log.isEmpty(), QStringLiteral("se leyo %1").arg(QString::fromLatin1(c.fichero)));
		if (log.isEmpty()) continue;
		todos += log;
		todos += QLatin1Char('\n');

		const QVector<CheckReport> rs = parseCheckReports(log);
		igual(int(rs.size()), 1,
		      QStringLiteral("%1 informes").arg(QString::fromLatin1(c.fichero)));
		if (rs.size() != 1) continue;
		dump(rs.at(0), QString::fromLatin1(c.fichero));
		revisaCasoReal(rs.at(0), c, QStringLiteral("crudo"));

		// Y ahora por el camino que usa la interfaz de verdad.
		const QVector<CheckReport> rg = parseCheckReports(comoLaInterfaz(log));
		igual(int(rg.size()), 1,
		      QStringLiteral("%1 informes tras pasar por la interfaz").arg(QString::fromLatin1(c.fichero)));
		if (rg.size() == 1) revisaCasoReal(rg.at(0), c, QStringLiteral("interfaz"));
	}

	// Los siete pegados: una sola corrida larga tiene que dar siete tarjetas, en orden.
	const QVector<CheckReport> juntos = parseCheckReports(todos);
	igual(int(juntos.size()), 7, QStringLiteral("informes con los siete logs pegados"));
	if (juntos.size() == 7) {
		bool orden = true;
		for (int i = 0; i < 7; ++i)
			if (juntos.at(i).frames != kReales[i].frames) orden = false;
		comprueba(orden, QStringLiteral("salen en orden de aparicion"));
	}

	// Logs reales SIN autocomprobacion: lista vacia, y eso es la respuesta correcta.
	for (const char* f : { "PB_modoB_trunc.log", "smoke-P0.log" }) {
		const QString log = leeTodo(raiz + QStringLiteral("/testbed/logs/") + QString::fromLatin1(f));
		comprueba(!log.isEmpty(), QStringLiteral("se leyo %1").arg(QString::fromLatin1(f)));
		if (log.isEmpty()) continue;
		igual(int(parseCheckReports(log).size()), 0,
		      QStringLiteral("%1 no tiene comprobaciones").arg(QString::fromLatin1(f)));
	}
}

// --- 2. UNA REPARACION LIMPIA -------------------------------------------------------
void pruebaLimpia() {
	out() << "\n-- 2. una reparacion limpia (el ejemplo de la cabecera) --\n";
	const QString log = lineas({
		"Info: saving C:/salida/C7418.MP4_fixed-rsvBen.MP4",
		"Info: comprobacion: 459 fotogramas de ~454 que habia; decodificados 60+ (muestra), errores 0",
		"Info: el resultado abre y decodifica limpio"
	});
	const QVector<CheckReport> rs = parseCheckReports(log);
	igual(int(rs.size()), 1, QStringLiteral("informes"));
	if (rs.size() != 1) return;
	const CheckReport& r = rs.at(0);
	dump(r, QStringLiteral("limpia"));
	igual(r.frames, 459, QStringLiteral("frames"));
	igual(r.expected, 454, QStringLiteral("expected"));
	igual(r.decoded, 60, QStringLiteral("decoded"));
	comprueba(r.decoded_capped, QStringLiteral("el '+' dice que la muestra se corto"));
	igual(r.errors, 0, QStringLiteral("errores"));
	comprueba(r.ok, QStringLiteral("ok"));
	comprueba(r.warning.isEmpty(), QStringLiteral("sin aviso"));
	igualNivel(r.level(), CheckReport::Good, QStringLiteral("nivel"));
}

// --- 2b. '-check-full': LA PASADA COMPLETA NO ES UNA MUESTRA -------------------------
//
// El motor anunciaba "decodificados 4447+ (muestra)" tras leerse el fichero ENTERO, porque
// la etiqueta se deducia de "60 fotogramas o mas". Ahora dice "(el fichero ENTERO)", y esto
// fija las dos cosas que el lector tiene que sacar de esa linea: la cifra, y que NO viene
// recortada. Marcarla como muestra hacia desconfiar de la comprobacion mas cara que hay.
void pruebaCompleta() {
	out() << "\n-- 2b. '-check-full': la pasada entera no lleva '(muestra)' --\n";
	const QString log = lineas({
		"Info: saving C:/salida/rescatado.MOV",
		"Info: comprobacion: 4447 fotogramas (no se pudo estimar cuantos habia); "
		"decodificados 4447 (el fichero ENTERO), errores 1",
		"Info: el resultado abre y decodifica limpio"
	});
	const QVector<CheckReport> rs = parseCheckReports(log);
	igual(int(rs.size()), 1, QStringLiteral("informes"));
	if (rs.size() != 1) return;
	const CheckReport& r = rs.at(0);
	dump(r, QStringLiteral("completa"));
	igual(r.frames, 4447, QStringLiteral("frames"));
	igual(r.decoded, 4447, QStringLiteral("decoded"));
	comprueba(!r.decoded_capped, QStringLiteral("sin '+': la pasada NO se corto"));
	igual(r.errors, 1, QStringLiteral("errores"));
	comprueba(r.ok, QStringLiteral("ok"));
}


// --- 2c. UN FICHERO SUELTO NO ES "EL RESULTADO" ------------------------------------
//
// Con '-check' sobre un video cualquiera el motor dice "este fichero ...", no "el resultado
// ...", porque no hay ninguna reparacion que juzgar. El ancla del lector es la parte comun
// ("abre y decodifica limpio"); si se atara a la frase entera, el modo "¿este video esta
// bien?" de la interfaz se quedaria sin tarjeta verde por un cambio de dos palabras.
void pruebaFicheroSuelto() {
	out() << "\n-- 2c. '-check' de un video suelto: 'este fichero', no 'el resultado' --\n";
	const QString log = lineas({
		"Info: comprobacion: 987 fotogramas (no se pudo estimar cuantos habia); "
		"decodificados 987 (el fichero ENTERO), errores 0",
		"Info: este fichero abre y decodifica limpio"
	});
	const QVector<CheckReport> rs = parseCheckReports(log);
	igual(int(rs.size()), 1, QStringLiteral("informes"));
	if (rs.size() != 1) return;
	const CheckReport& r = rs.at(0);
	dump(r, QStringLiteral("suelto"));
	comprueba(r.ok, QStringLiteral("lo da por bueno igual que con 'el resultado'"));
	comprueba(r.warning.isEmpty(), QStringLiteral("sin aviso"));
	igualNivel(r.level(), CheckReport::Good, QStringLiteral("nivel"));
}

// --- 3. CARVING: VARIAS SALIDAS Y NINGUN DENOMINADOR --------------------------------
void pruebaCarving() {
	out() << "\n-- 3. carving: varios informes seguidos, sin 'de ~N que habia' --\n";
	const QString log = lineas({
		"Info: censo: 3 grabacion(es)",
		"Info: saving C:/salida/clip_1.MP4",
		"Info: comprobacion: 111 fotogramas (no se pudo estimar cuantos habia); decodificados 60+ (muestra), errores 0",
		"Info: el resultado abre y decodifica limpio",
		"Info: saving C:/salida/clip_2.MP4",
		"Info: comprobacion: 240 fotogramas (no se pudo estimar cuantos habia); decodificados 60+ (muestra), errores 0",
		"Info: el resultado abre y decodifica limpio",
		"Info: saving C:/salida/clip_3.MP4",
		"Info: comprobacion: 12 fotogramas (no se pudo estimar cuantos habia); decodificados 12, errores 0",
		"Info: el resultado abre y decodifica limpio",
		"Info: listo"
	});
	const QVector<CheckReport> rs = parseCheckReports(log);
	igual(int(rs.size()), 3, QStringLiteral("informes"));
	if (rs.size() != 3) return;
	const int esperados[3] = { 111, 240, 12 };
	for (int i = 0; i < 3; ++i) {
		dump(rs.at(i), QStringLiteral("carving %1").arg(i + 1));
		igual(rs.at(i).frames, esperados[i], QStringLiteral("frames del clip %1").arg(i + 1));
		// Lo importante de este caso: NADIE se inventa el denominador.
		igual(rs.at(i).expected, -1, QStringLiteral("expected del clip %1").arg(i + 1));
		comprueba(rs.at(i).ok, QStringLiteral("ok del clip %1").arg(i + 1));
		igualNivel(rs.at(i).level(), CheckReport::Good, QStringLiteral("nivel del clip %1").arg(i + 1));
	}
	comprueba(rs.at(0).decoded_capped && rs.at(1).decoded_capped && !rs.at(2).decoded_capped,
	          QStringLiteral("el '+' solo en los dos que llegaron a 60"));
}

// --- 4. EL AVISO Y SUS PISTAS -------------------------------------------------------
void pruebaAviso() {
	out() << "\n-- 4. el AVISO con las lineas 'que probar:' detras --\n";
	const QString log = lineas({
		"Info: comprobacion: 111 fotogramas de ~1865 que habia; decodificados 60+ (muestra), errores 0",
		"Warning: AVISO: solo se recuperaron 111 de ~1865 fotogramas que habia",
		"Warning:   que probar: otra referencia (mira '-fingerprint' de las dos: el peso por fotograma debe parecerse), o '-rsv-carve' si el fichero perdio el indice"
	});
	const QVector<CheckReport> rs = parseCheckReports(log);
	igual(int(rs.size()), 1, QStringLiteral("informes"));
	if (rs.size() != 1) return;
	const CheckReport& r = rs.at(0);
	dump(r, QStringLiteral("aviso"));
	igual(r.frames, 111, QStringLiteral("frames"));
	igual(r.expected, 1865, QStringLiteral("expected"));
	comprueba(!r.ok, QStringLiteral("no es un resultado limpio"));
	igualTxt(r.warning, QStringLiteral("solo se recuperaron 111 de ~1865 fotogramas que habia"),
	         QStringLiteral("el aviso va sin el prefijo"));
	igual(int(r.hints.size()), 1, QStringLiteral("pistas"));
	if (r.hints.size() == 1)
		comprueba(r.hints.at(0).startsWith(QStringLiteral("otra referencia")),
		          QStringLiteral("la pista viene sin la etiqueta 'que probar:'"));
	// 111 de 1865 es el 6 %: el caso real que motivo toda la autocomprobacion. Rojo.
	igualNivel(r.level(), CheckReport::Bad, QStringLiteral("nivel"));

	// El ejemplo LITERAL de la cabecera mezcla la linea de carving (sin denominador) con un
	// aviso que si lo lleva. El motor no puede emitir esa pareja (profile.cpp:800 exige
	// expected_frames > 0 para ese veredicto, y entonces la primera linea ya lo imprime),
	// pero conviene fijar que se hace con ella: 'expected' NO se saca del texto del aviso.
	// Se respeta la cabecera al pie de la letra — el denominador solo sale de donde el motor
	// lo declara — y el nivel baja a ambar porque sin denominador no se sabe cuanto falta.
	const QVector<CheckReport> raro = parseCheckReports(lineas({
		"Info: comprobacion: 111 fotogramas (no se pudo estimar cuantos habia); decodificados 60+ (muestra), errores 0",
		"Warning: AVISO: solo se recuperaron 111 de ~1865 fotogramas que habia",
		"Warning:   que probar: ... o '-rsv-carve' si el fichero perdio el indice"
	}));
	igual(int(raro.size()), 1, QStringLiteral("informes (ejemplo literal de la cabecera)"));
	if (raro.size() == 1) {
		dump(raro.at(0), QStringLiteral("cabecera literal"));
		igual(raro.at(0).expected, -1, QStringLiteral("expected NO se copia del texto del aviso"));
		igual(raro.at(0).frames, 111, QStringLiteral("frames"));
		igualNivel(raro.at(0).level(), CheckReport::Warn, QStringLiteral("nivel"));
	}
}

// --- 5. LOS CUATRO VEREDICTOS DEL MOTOR ---------------------------------------------
//
// Copiados de src/profile.cpp:782-807. Ninguno aparece en los logs del arnes (las siete
// reparaciones salieron limpias), asi que si no se prueban aqui no se prueban en ningun
// sitio. El cuarto tiene DOS textos: con fichero original y sin el ('-check' sobre un
// fichero suelto no tiene ninguna referencia de la que sospechar).
void pruebaVeredictos() {
	out() << "\n-- 5. las cuatro ramas de veredicto de printRepairCheck --\n";
	const char* kPista =
		"Warning:   que probar: otra referencia (mira '-fingerprint' de las dos: el peso por fotograma debe parecerse), o '-rsv-carve' si el fichero perdio el indice";
	const QString log = lineas({
		// 1) no abre. Medido de verdad: GP3_trunc con G_ref.
		"Info: comprobacion: 0 fotogramas de ~260 que habia; decodificados 0, errores 0",
		"Warning: AVISO: el resultado NO se puede abrir",
		kPista,
		// 2) abre y no decodifica nada
		"Info: comprobacion: 500 fotogramas de ~505 que habia; decodificados 0, errores 0",
		"Warning: AVISO: abre pero no decodifica ni un fotograma",
		kPista,
		// 3a) decodifica con errores, CON fichero original (el fichero gris)
		"Info: comprobacion: 259 fotogramas de ~260 que habia; decodificados 55, errores 55",
		"Warning: AVISO: decodifica con errores (55 en 55 fotogramas): sospecha de referencia equivocada",
		kPista,
		// 3b) el mismo veredicto SIN fichero original ('-check')
		"Info: comprobacion: 30 fotogramas (no se pudo estimar cuantos habia); decodificados 30, errores 4",
		"Warning: AVISO: decodifica con errores: 4 fotogramas rotos de 30 leidos",
		kPista,
		// 4) salio menos de lo que habia
		"Info: comprobacion: 432 fotogramas de ~1994 que habia; decodificados 60+ (muestra), errores 0",
		"Warning: AVISO: solo se recuperaron 432 de ~1994 fotogramas que habia",
		kPista,
		// 5) el bueno
		"Info: comprobacion: 259 fotogramas de ~260 que habia; decodificados 55, errores 0",
		"Info: el resultado abre y decodifica limpio"
	});
	const QVector<CheckReport> rs = parseCheckReports(log);
	igual(int(rs.size()), 6, QStringLiteral("informes"));
	if (rs.size() != 6) return;
	for (int i = 0; i < 6; ++i) dump(rs.at(i), QStringLiteral("veredicto %1").arg(i + 1));

	const CheckReport::Level esperados[6] = {
		CheckReport::Bad,   // 0 fotogramas y 0 decodificados
		CheckReport::Bad,   // no decodifica ni uno
		CheckReport::Bad,   // 55 errores de 55: el fichero gris
		CheckReport::Warn,  // 4 de 30: se ve, con destrozos
		CheckReport::Bad,   // 432 de 1994 es menos de un cuarto
		CheckReport::Good
	};
	for (int i = 0; i < 6; ++i)
		igualNivel(rs.at(i).level(), esperados[i], QStringLiteral("nivel del informe %1").arg(i + 1));

	for (int i = 0; i < 5; ++i) {
		comprueba(!rs.at(i).warning.isEmpty(), QStringLiteral("el informe %1 trae aviso").arg(i + 1));
		igual(int(rs.at(i).hints.size()), 1, QStringLiteral("pistas del informe %1").arg(i + 1));
		comprueba(!rs.at(i).ok, QStringLiteral("el informe %1 no es limpio").arg(i + 1));
	}
	igualTxt(rs.at(0).warning, QStringLiteral("el resultado NO se puede abrir"),
	         QStringLiteral("texto del veredicto 1"));
	igualTxt(rs.at(3).warning, QStringLiteral("decodifica con errores: 4 fotogramas rotos de 30 leidos"),
	         QStringLiteral("texto del veredicto sin fichero original"));
	comprueba(rs.at(5).ok && rs.at(5).warning.isEmpty(), QStringLiteral("el ultimo es el limpio"));
}

// --- 6. UN LOG SIN NINGUNA COMPROBACION ---------------------------------------------
void pruebaSinComprobaciones() {
	out() << "\n-- 6. log sin comprobaciones: lista vacia (que es informacion) --\n";
	const QString log = lineas({
		"Info: reading C:/entrada/roto.MP4",
		"Info: Found 763 packets",
		"Warning: sin tabla de muestras: no se pudo comprobar contra la verdad del fichero",
		"Info: saving C:/salida/roto_fixed.MP4"
	});
	igual(int(parseCheckReports(log).size()), 0, QStringLiteral("informes"));

	// La trampa de la palabra: "autocomprobacion:" contiene "comprobacion:" y NO es un
	// informe. El \b del patron es lo unico que lo separa.
	igual(int(parseCheckReports(lineas({
		"Info: sin autocomprobacion: no hay fichero que comprobar"
	})).size()), 0, QStringLiteral("'autocomprobacion:' no cuenta como informe"));

	// La otra trampa, esta del motor de verdad: nalfind.cpp:534 escribe un "aviso:" en
	// minuscula, sangrado igual que las pistas. No es este AVISO.
	igual(int(parseCheckReports(lineas({
		"Warning:   aviso: la unidad mayor es 24 veces la mediana; revisa si ahi hay datos de otra pista"
	})).size()), 0, QStringLiteral("el 'aviso:' de nalfind no crea informe"));
}

// --- 7. BASURA ----------------------------------------------------------------------
void pruebaBasura() {
	out() << "\n-- 7. basura: cortes, cifras imposibles y vacio --\n";
	igual(int(parseCheckReports(QString()).size()), 0, QStringLiteral("log vacio"));
	igual(int(parseCheckReports(QStringLiteral("\n\n\n\n")).size()), 0, QStringLiteral("solo saltos de linea"));
	igual(int(parseCheckReports(QStringLiteral("26.4%  \r58.6%  \r")).size()), 0,
	      QStringLiteral("solo progreso"));

	// Linea cortada a la mitad (la interfaz lee a trozos: readAllStandardOutput puede partir
	// una linea por donde le toque). Lo que se leyo vale; lo que no, se queda en -1.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 459 fotogramas de ~454 que habia; decodifi"
		}));
		igual(int(rs.size()), 1, QStringLiteral("una linea cortada sigue siendo un informe"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("cortada"));
			igual(rs.at(0).frames, 459, QStringLiteral("frames"));
			igual(rs.at(0).expected, 454, QStringLiteral("expected"));
			igual(rs.at(0).decoded, -1, QStringLiteral("decoded desconocido"));
			igual(rs.at(0).errors, -1, QStringLiteral("errores desconocidos"));
			// Sin veredicto no se puede afirmar que este bien: ambar, no verde.
			igualNivel(rs.at(0).level(), CheckReport::Warn, QStringLiteral("nivel"));
		}
	}

	// Cortada DENTRO del denominador: 454 llego como "45". Coger ese 45 seria inventarse un
	// dato con toda la pinta de ser bueno, asi que se descarta entero.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 459 fotogramas de ~45"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("denominador cortado"));
			igual(rs.at(0).frames, 459, QStringLiteral("frames si se leyeron"));
			igual(rs.at(0).expected, -1, QStringLiteral("el denominador a medias se tira"));
		}
	}

	// Lo mismo con los decodificados: "decodificados 4" pudo ser 41, 42 o 4.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 20 fotogramas (no se pudo estimar cuantos habia); decodificados 4"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("decodificados cortados"));
			igual(rs.at(0).decoded, -1, QStringLiteral("decoded a medias se tira"));
			comprueba(!rs.at(0).decoded_capped, QStringLiteral("sin cifra no hay '+'"));
		}
	}

	// Cifras absurdas: el denominador sale de dividir un tamaño por un peso por fotograma, y
	// con un fichero moribundo las dos cosas pueden ser cualquier cosa. Nada de recortar al
	// maximo del int: eso seria afirmar un numero que nadie midio.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 99999999999999999999 fotogramas de ~123456789012 que habia; decodificados 4294967296, errores 8"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("cifras imposibles"));
			igual(rs.at(0).frames, -1, QStringLiteral("frames que no caben"));
			igual(rs.at(0).expected, -1, QStringLiteral("expected que no cabe"));
			igual(rs.at(0).decoded, -1, QStringLiteral("decoded que no cabe"));
			igual(rs.at(0).errors, 8, QStringLiteral("errores si caben"));
			igualNivel(rs.at(0).level(), CheckReport::Warn, QStringLiteral("nivel"));
		}
	}

	// Informe partido justo detras de "comprobacion:": no se pudo leer NADA, pero hubo
	// comprobacion. Se emite vacio a proposito, para que la interfaz pueda decir "el motor
	// comprobo y el log llego roto" en vez de callarse.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({ "Info: comprobacion: " }));
		igual(int(rs.size()), 1, QStringLiteral("informe ilegible pero presente"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("ilegible"));
			comprueba(rs.at(0).isEmpty(), QStringLiteral("isEmpty() lo dice"));
			igualNivel(rs.at(0).level(), CheckReport::Warn, QStringLiteral("nivel"));
		}
	}
}

// --- 8. RUIDO ALREDEDOR -------------------------------------------------------------
void pruebaRuido() {
	out() << "\n-- 8. otros mensajes en medio, progreso y hora de la interfaz --\n";

	// El progreso se pinta con '\r' y sin salto de linea, asi que "Info:" acaba en mitad de
	// la linea. Esto es EXACTAMENTE la linea 58 de testbed/logs/P0_control.log.
	{
		QString log;
		log += QStringLiteral("[10:11:12] 26.4%  \r58.6%  \rInfo: comprobacion: 912 fotogramas (no se pudo estimar cuantos habia); decodificados 41, errores 0\n");
		log += QStringLiteral("[10:11:12] Info: el resultado abre y decodifica limpio\n");
		const QVector<CheckReport> rs = parseCheckReports(log);
		igual(int(rs.size()), 1, QStringLiteral("informes con progreso y hora delante"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("con ruido delante"));
			igual(rs.at(0).frames, 912, QStringLiteral("frames"));
			igual(rs.at(0).decoded, 41, QStringLiteral("decoded"));
			comprueba(rs.at(0).ok, QStringLiteral("ok"));
		}
	}

	// Una linea de stderr colandose entre la cabecera y el veredicto: la interfaz mezcla los
	// dos canales en el mismo cuadro, asi que pasa.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 300 fotogramas de ~305 que habia; decodificados 60+ (muestra), errores 0",
			"[stderr] [h264 @ 000001] out of range intra chroma pred mode",
			"Info: el resultado abre y decodifica limpio"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("stderr en medio"));
			comprueba(rs.at(0).ok, QStringLiteral("el veredicto se encuentra igual"));
			igualNivel(rs.at(0).level(), CheckReport::Good, QStringLiteral("nivel"));
		}
	}

	// Un veredicto MUY lejos no se adopta: si se admitiera cualquier distancia, un informe se
	// quedaria con el veredicto de otro fichero. Preferimos un informe sin veredicto (ambar)
	// a uno con el veredicto equivocado (verde mentiroso).
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 300 fotogramas de ~305 que habia; decodificados 60+ (muestra), errores 0",
			"Info: relleno 1", "Info: relleno 2", "Info: relleno 3", "Info: relleno 4",
			"Info: relleno 5",
			"Info: el resultado abre y decodifica limpio"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("veredicto lejano"));
			comprueba(!rs.at(0).ok, QStringLiteral("un veredicto a seis lineas no se adopta"));
			igualNivel(rs.at(0).level(), CheckReport::Warn, QStringLiteral("nivel"));
		}
	}

	// Dos informes pegados sin veredicto el primero: el segundo NO le presta el suyo.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 100 fotogramas de ~1000 que habia; decodificados 60+ (muestra), errores 0",
			"Info: comprobacion: 990 fotogramas de ~1000 que habia; decodificados 60+ (muestra), errores 0",
			"Info: el resultado abre y decodifica limpio"
		}));
		igual(int(rs.size()), 2, QStringLiteral("informes"));
		if (rs.size() == 2) {
			dump(rs.at(0), QStringLiteral("sin veredicto"));
			dump(rs.at(1), QStringLiteral("con veredicto"));
			comprueba(!rs.at(0).ok, QStringLiteral("el primero se queda sin veredicto"));
			comprueba(rs.at(1).ok, QStringLiteral("el segundo si lo tiene"));
			igualNivel(rs.at(0).level(), CheckReport::Bad, QStringLiteral("nivel del primero (100 de 1000)"));
			igualNivel(rs.at(1).level(), CheckReport::Good, QStringLiteral("nivel del segundo"));
		}
	}

	// AVISO huerfano: el cuadro de log se vacio y lo unico que queda es la queja. Perder un
	// aviso es peor que perder una felicitacion, asi que este SI genera informe.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Warning: AVISO: el resultado NO se puede abrir",
			"Warning:   que probar: otra referencia, o '-rsv-carve' si el fichero perdio el indice"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes de un AVISO suelto"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("aviso huerfano"));
			igual(rs.at(0).frames, -1, QStringLiteral("sin cifras"));
			comprueba(!rs.at(0).warning.isEmpty(), QStringLiteral("el aviso se conserva"));
			igual(int(rs.at(0).hints.size()), 1, QStringLiteral("pistas"));
			comprueba(!rs.at(0).isEmpty(), QStringLiteral("no esta vacio: trae el aviso"));
		}
	}

	// Y lo simetrico NO pasa: un "limpio" suelto no crea una tarjeta verde de la nada.
	igual(int(parseCheckReports(lineas({
		"Info: el resultado abre y decodifica limpio"
	})).size()), 0, QStringLiteral("un 'limpio' huerfano no crea informe"));
}

// --- 9. LAS PISTAS ------------------------------------------------------------------
void pruebaPistas() {
	out() << "\n-- 9. donde empiezan y donde acaban las pistas --\n";

	// Varias lineas: la sangrada de detras se toma como continuacion del mismo consejo.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 100 fotogramas de ~1000 que habia; decodificados 60+ (muestra), errores 0",
			"Warning: AVISO: solo se recuperaron 100 de ~1000 fotogramas que habia",
			"Warning:   que probar: otra referencia",
			"Warning:   y tambien '-rsv-carve' si el fichero perdio el indice",
			"Info: saving C:/salida/otro.MP4"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("dos pistas"));
			igual(int(rs.at(0).hints.size()), 2, QStringLiteral("pistas"));
			if (rs.at(0).hints.size() == 2) {
				igualTxt(rs.at(0).hints.at(0), QStringLiteral("otra referencia"),
				         QStringLiteral("primera pista"));
				igualTxt(rs.at(0).hints.at(1),
				         QStringLiteral("y tambien '-rsv-carve' si el fichero perdio el indice"),
				         QStringLiteral("segunda pista"));
			}
		}
	}

	// Una linea normal detras corta el bloque: no se traga el resto del log.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 100 fotogramas de ~1000 que habia; decodificados 60+ (muestra), errores 0",
			"Warning: AVISO: solo se recuperaron 100 de ~1000 fotogramas que habia",
			"Warning:   que probar: otra referencia",
			"Info: saving C:/salida/otro.MP4",
			"Warning:   esto ya no es una pista"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) igual(int(rs.at(0).hints.size()), 1, QStringLiteral("pistas"));
	}

	// Y el "  aviso:" de nalfind detras de una pista tampoco se cuela como consejo.
	{
		const QVector<CheckReport> rs = parseCheckReports(lineas({
			"Info: comprobacion: 100 fotogramas de ~1000 que habia; decodificados 60+ (muestra), errores 0",
			"Warning: AVISO: solo se recuperaron 100 de ~1000 fotogramas que habia",
			"Warning:   que probar: otra referencia",
			"Warning:   aviso: la unidad mayor es 24 veces la mediana; revisa si ahi hay datos de otra pista"
		}));
		igual(int(rs.size()), 1, QStringLiteral("informes"));
		if (rs.size() == 1) {
			dump(rs.at(0), QStringLiteral("pista + aviso ajeno"));
			igual(int(rs.at(0).hints.size()), 1, QStringLiteral("pistas"));
		}
	}
}

// --- 10. LOS UMBRALES DEL COLOR -----------------------------------------------------
//
// level() se prueba aparte y con structs a mano: asi se ve el umbral exacto sin tener que
// fabricar un log para cada raya. La regla la explica CheckReport.cpp.
void pruebaNiveles() {
	out() << "\n-- 10. de que datos sale cada color --\n";
	struct Caso {
		CheckReport r;
		CheckReport::Level esperado;
		const char* que;
	};
	CheckReport conAviso = hecho(1000, 1000, 60, 0, true);
	conAviso.warning = QStringLiteral("algo que las cifras no explican");

	const Caso casos[] = {
		{ hecho(800, 1000, 60, 0, true),  CheckReport::Good, "80 % recuperado: verde" },
		{ hecho(750, 1000, 60, 0, true),  CheckReport::Good, "tres cuartos justos: verde (el umbral del motor)" },
		{ hecho(700, 1000, 60, 0, true),  CheckReport::Warn, "70 %: ambar" },
		{ hecho(250, 1000, 60, 0, true),  CheckReport::Warn, "un cuarto justo: ambar" },
		{ hecho(200, 1000, 60, 0, true),  CheckReport::Bad,  "20 %: rojo" },
		{ hecho(111, 1865, 60, 0, true),  CheckReport::Bad,  "el caso real del 6 %: rojo" },
		{ hecho(1000, 1000, 60, 6, true), CheckReport::Good, "6 errores de 60: el motor no se queja" },
		{ hecho(1000, 1000, 60, 7, true), CheckReport::Warn, "7 errores de 60: se ve con destrozos" },
		{ hecho(1000, 1000, 60, 30, true),CheckReport::Bad,  "la mitad de la muestra rota: el fichero gris" },
		{ hecho(1000, 1000, 0, 0, true),  CheckReport::Bad,  "no decodifica ni uno" },
		{ hecho(0, 1000, 0, 0, true),     CheckReport::Bad,  "cero fotogramas y cero decodificados" },
		{ hecho(0, 1000, 60, 0, true),    CheckReport::Warn, "declara 0 pero decodifica 60: dato contradictorio" },
		{ hecho(500, -1, 60, 0, true),    CheckReport::Good, "carving sin denominador: verde, no ambar" },
		{ hecho(500, -1, 60, 0, false),   CheckReport::Warn, "sin veredicto no se afirma verde" },
		{ hecho(-1, -1, -1, -1, false),   CheckReport::Warn, "informe vacio" },
		{ conAviso,                       CheckReport::Warn, "aviso que las cifras no explican" },
	};
	for (const Caso& c : casos)
		igualNivel(c.r.level(), c.esperado, QString::fromLatin1(c.que));

	comprueba(hecho(-1, -1, -1, -1, false).isEmpty(), QStringLiteral("isEmpty() con todo a -1"));
	comprueba(!hecho(912, -1, 41, 0, true).isEmpty(), QStringLiteral("isEmpty() con datos"));
}

}  // namespace

int main(int argc, char** argv) {
	out() << "=== banco de pruebas de CheckReport ===\n";
	pruebasReales(argc, argv);
	pruebaLimpia();
	pruebaCompleta();
	pruebaFicheroSuelto();
	pruebaCarving();
	pruebaAviso();
	pruebaVeredictos();
	pruebaSinComprobaciones();
	pruebaBasura();
	pruebaRuido();
	pruebaPistas();
	pruebaNiveles();

	out() << "\n";
	if (g_fallos == 0) out() << "TODO CUADRA\n";
	else out() << g_fallos << " comprobacion(es) FALLIDAS\n";
	out().flush();
	return g_fallos == 0 ? 0 : 1;
}
