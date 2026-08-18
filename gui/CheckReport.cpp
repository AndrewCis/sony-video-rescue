#include "CheckReport.h"

#include <QRegularExpression>
#include <QStringList>

#include <limits>

// COMO SE LEE EL LOG, Y POR QUE ASI.
//
// Nada aqui se ancla al PRINCIPIO de la linea, y no es pereza: el prefijo "Info: " casi
// nunca esta al principio. Dos cosas se meten delante, las dos reales y medidas:
//
//  1. El progreso del motor se pinta con retorno de carro y SIN salto de linea, asi que la
//     linea fisica que llega es
//         "26.4%  \r58.6%  \rInfo: comprobacion: 912 fotogramas ..."
//     (testbed/logs/P0_control.log, linea 58 — los siete logs del arnes son asi).
//  2. La interfaz antepone la hora a cada linea antes de guardarla
//     (MainWindow::appendLog: "[hh:mm:ss] " + linea) y ademas etiqueta lo que viene por
//     stderr con "[stderr] ". O sea que el texto que se le pasa a esto NO es el que salio
//     del motor.
//
// Por eso se busca SIEMPRE por contenido ("comprobacion:", "AVISO:", "que probar:") y el
// prefijo de nivel solo se usa para desnudar la linea cuando hace falta. Si alguien
// "arregla" esto poniendo un '^' delante de los patrones, deja de encontrar el 100 % de los
// logs reales del repo.
//
// Todo es sensible a mayusculas, tambien a proposito: src/nalfind.cpp:534 imprime
//     "Warning:   aviso: la unidad mayor es N veces la mediana; ..."
// que es otro mensaje, de otro subsistema, con MINUSCULA y con la misma sangria de dos
// espacios que las pistas. Buscar "aviso:" sin distinguir mayusculas inventaria informes
// enteros a partir de el.
//
// La otra regla de fondo: NUNCA se inventa un numero. Un campo que no se pudo leer entero
// (linea cortada, cifra que no cabe en un int) se queda en -1, que es lo que la cabecera ya
// define como "no se sabe". Media cifra leida es peor que ninguna, porque parece un dato.

namespace {

// Ramas exactas que emite src/profile.cpp (printRepairCheck), para no perder ninguna:
//
//   "comprobacion: " + [ "<N> fotogramas de ~<M> que habia; "          <- hay estimacion
//                      | "<N> fotogramas (no se pudo estimar cuantos habia); "  <- carving
//                      | ""                                            <- ni una cosa ni otra
//                      ] + "decodificados <D>[+ (muestra)], errores <E>"
//
// y detras UNA de estas dos:
//   "el resultado abre y decodifica limpio"                            <- tranquilo
//   "AVISO: <veredicto>" + "  que probar: ..."                         <- preocupante
//
// Los veredictos preocupantes son cuatro (profile.cpp:782-807) y uno de ellos cambia de
// texto segun haya fichero original o no ('-check' sobre un fichero suelto no tiene
// referencia de la que sospechar). Aqui da igual cual sea: el texto se copia tal cual a
// 'warning' y son los NUMEROS los que deciden el color. Asi, si manana el motor añade un
// quinto veredicto, esto lo enseña igual en vez de ignorarlo por no reconocerlo.

const QRegularExpression rxAnchor(QStringLiteral("\\bcomprobacion:"));
// El \b es lo que evita que "autocomprobacion:" cuele como si fuera un informe.

const QRegularExpression rxAviso(QStringLiteral("\\bAVISO:"));
const QRegularExpression rxHint(QStringLiteral("\\bque\\s+probar:"));

// "459 fotogramas de ~454 que habia". Se exige el "que habia" del final A PROPOSITO: es lo
// unico que demuestra que la cifra del denominador esta ENTERA. Si el log se corto en
// "de ~45" (siendo 454), sin esa exigencia nos quedariamos con 45 y pintariamos "459 de
// ~45", que es un dato falso con toda la pinta de ser verdadero.
const QRegularExpression rxFramesOf(
	QStringLiteral("(\\d+)\\s+fotogramas\\s+de\\s+~\\s*(\\d+)\\s+que\\s+habia"));

// La forma sin denominador (carving). La palabra "fotogramas" detras hace de testigo de que
// la cifra termino ahi.
const QRegularExpression rxFrames(QStringLiteral("(\\d+)\\s+fotogramas"));

// "decodificados 41," / "decodificados 60+ (muestra),". El segundo grupo es obligatorio y
// hace de testigo igual que arriba: o vino el '+' o vino un separador, pero algo vino
// DESPUES de la cifra. Una linea cortada en "decodificados 4" (siendo 41) no casa y se
// queda en -1.
const QRegularExpression rxDecoded(QStringLiteral("decodificados\\s+(\\d+)(\\+|[,;\\s])"));

// "errores 0" cierra la linea, asi que aqui NO hay testigo posible: si el log se corta
// dentro de esa cifra no hay forma de saberlo. Es el unico campo con ese agujero, y se
// asume porque el resto de la linea suele delatar el corte.
const QRegularExpression rxErrors(QStringLiteral("errores\\s+(\\d+)"));

// El ancla es la PARTE COMUN, no la frase entera: el motor dice "el resultado abre y
// decodifica limpio" cuando juzga una reparacion y "este fichero abre y decodifica limpio"
// cuando se le pide mirar un video suelto, porque llamar "resultado" a un fichero que nadie
// ha reparado hace creer que se esta juzgando un trabajo que no ocurrio. Atarse a la frase
// completa habria dejado la tarjeta en gris justo en el modo "¿este video esta bien?".
const QLatin1String kClean("abre y decodifica limpio");

// Cuantas lineas se miran detras de la cabecera del informe buscando su veredicto. En el
// motor son dos logg() seguidos, o sea que el veredicto es SIEMPRE la linea de al lado; el
// margen existe porque la interfaz mezcla stdout y stderr en el mismo cuadro
// (MainWindow::handleProcessOutput) y una linea de stderr se puede colar en medio. Sin tope
// un informe adoptaria el AVISO de otro fichero doscientas lineas mas abajo.
const int kVerdictLookahead = 4;

// Un entero del log solo se acepta si esta completo y CABE. Un tamaño absurdo dividido por
// un peso por fotograma absurdo da denominadores de doce cifras, y el campo es un int: si
// se recorta al maximo se esta afirmando un numero que nadie midio. -1 = no se sabe.
int readInt(const QString& s) {
	bool ok = false;
	const qlonglong v = s.toLongLong(&ok);
	if (!ok || v < 0 || v > static_cast<qlonglong>(std::numeric_limits<int>::max())) return -1;
	return static_cast<int>(v);
}

// Devuelve lo que hay detras del prefijo de nivel del motor, sin exigir que el prefijo este
// al principio (ver la nota de arriba sobre el progreso y la marca de hora). Se queda con el
// prefijo que aparezca ANTES, no con el ultimo, porque el texto del mensaje puede citar otra
// cosa. Si no hay prefijo devuelve la linea entera: mejor mirar de mas que perder la pista.
QString bodyAfterPrefix(const QString& line) {
	static const QLatin1String kPrefixes[] = {
		QLatin1String("Warning: "), QLatin1String("Info: "), QLatin1String("Error: ")
	};
	qsizetype best = -1;
	qsizetype best_len = 0;
	for (const QLatin1String& p : kPrefixes) {
		const qsizetype at = line.indexOf(p);
		if (at >= 0 && (best < 0 || at < best)) { best = at; best_len = p.size(); }
	}
	if (best < 0) return line;
	return line.mid(best + best_len);
}

// Saca las cifras de la linea de cabecera. Cada campo va por su cuenta: si falta uno (linea
// cortada, formato cambiado) los demas se leen igual, porque medio informe sigue siendo
// informacion util y callarlo entero no lo es.
void parseNumbers(const QString& body, CheckReport& r) {
	QRegularExpressionMatch m = rxFramesOf.match(body);
	if (m.hasMatch()) {
		r.frames = readInt(m.captured(1));
		r.expected = readInt(m.captured(2));
	} else {
		m = rxFrames.match(body);
		if (m.hasMatch()) r.frames = readInt(m.captured(1));
		// 'expected' se queda en -1 y ese -1 es un dato, no un hueco: en carving el motor
		// calla el denominador porque el fichero roto es un trozo de una imagen y su tamaño
		// no dice nada de ESTE clip. Rellenarlo por nuestra cuenta seria inventar.
	}

	m = rxDecoded.match(body);
	if (m.hasMatch()) {
		r.decoded = readInt(m.captured(1));
		// El '+' significa que la muestra se corto (el motor lo pone cuando decodifico 60 o
		// mas), no que sean 60 exactos. Sin cifra creible el '+' no dice nada por si solo.
		r.decoded_capped = (r.decoded >= 0 && m.captured(2) == QLatin1String("+"));
	}

	m = rxErrors.match(body);
	if (m.hasMatch()) r.errors = readInt(m.captured(1));
}

// Recoge las pistas que van detras de un AVISO. Devuelve el indice de la ultima linea
// consumida (o 'from' - 1 si no consumio ninguna).
qsizetype collectHints(const QStringList& lines, qsizetype from, CheckReport& r) {
	qsizetype last = from - 1;
	bool got_one = false;
	for (qsizetype j = from; j < lines.size(); ++j) {
		const QString& v = lines.at(j);
		// Cualquier marca de "esto ya es otro informe" corta en seco.
		if (rxAnchor.match(v).hasMatch()) break;
		if (rxAviso.match(v).hasMatch()) break;

		const QString body = bodyAfterPrefix(v);
		const QString desnuda = body.trimmed();
		if (desnuda.isEmpty()) break;   // linea en blanco = se acabo el bloque
		// Aqui SI se mira sin distinguir mayusculas, y solo aqui: nalfind.cpp:534 escribe
		// "  aviso: ..." sangrado exactamente igual que una pista. Sin este corte, esa linea
		// se colaria como consejo del motor sobre la reparacion, que es lo contrario de lo
		// que es.
		if (desnuda.startsWith(QLatin1String("aviso:"), Qt::CaseInsensitive)) break;

		const QRegularExpressionMatch h = rxHint.match(v);
		if (h.hasMatch()) {
			// Se guarda lo que va DESPUES de "que probar:", sin la etiqueta: quien lo pinte
			// pondra su propio titulo, y si dejaramos la etiqueta saldria repetida.
			const QString t = v.mid(h.capturedEnd()).trimmed();
			if (!t.isEmpty()) r.hints << t;
			got_one = true;
			last = j;
			continue;
		}

		// Continuacion sangrada de la pista anterior. Solo se acepta DESPUES de una pista de
		// verdad y solo con la sangria de dos espacios que usa el motor para decir "esto
		// pertenece al mensaje anterior". Aun asi es lo mas arriesgado de este fichero:
		// nalfind.cpp escribe lineas sangradas igual, por eso lo de arriba corta antes en
		// cuanto huele a otro mensaje.
		if (got_one && body.startsWith(QLatin1String("  "))) {
			const QString t = body.trimmed();
			if (!t.isEmpty()) r.hints << t;
			last = j;
			continue;
		}
		break;
	}
	return last;
}

}  // namespace

// El color NO sale de si hay AVISO o no. Sale de lo que dicen las cifras, y el AVISO solo
// hace de suelo (con una queja del motor delante, verde no puede ser). Razon: el AVISO es un
// si/no y aqui hacen falta tres cajones, y ademas hay informes con AVISO que son un rasguño
// (falta un 20 % del clip) y otros sin AVISO que estan cortados por la mitad porque el log
// se trunco. Que significa cada combinacion:
//
//  - 0 decodificados: da igual si abrio o no, de ahi no sale video. ROJO.
//  - 0 fotogramas declarados y nada decodificado: el resultado es un envase vacio. ROJO.
//    Si declara 0 pero SI decodifica, los dos numeros se contradicen: AMBAR, no rojo.
//  - errores >= la mitad de la muestra: este es el fichero GRIS que motivo todo esto (con la
//    referencia equivocada salieron 400 errores de 400 fotogramas). ROJO.
//    Por encima de una decima parte (el umbral que usa el propio motor para preocuparse):
//    se ve, pero con destrozos. AMBAR.
//  - menos de un cuarto de los fotogramas que habia: el caso real que empezo todo, un clip
//    recuperado al 6 % que paso desapercibido. Eso no es el clip, es un trozo. ROJO.
//    Entre un cuarto y tres cuartos: falta parte, pero lo que hay es un clip. AMBAR.
//    Tres cuartos es el mismo umbral que usa el motor (profile.cpp:800) a proposito: si
//    usaramos otro, la tarjeta se contradeciria con el AVISO impreso justo encima.
//  - sin denominador (expected < 0) NO se avisa de nada: en carving es lo normal, el motor
//    calla ese numero porque no lo sabe, y pintar ambar por eso seria gritar en cada clip.
//  - AVISO que las cifras no explican (o cifras ilegibles): AMBAR, nunca verde. El motor se
//    quejo; que la tarjeta no sepa de que no lo convierte en bueno.
//  - ni "limpio" ni AVISO: el log esta incompleto o el motor cambio la frase. AMBAR, porque
//    el verde hay que afirmarlo, no suponerlo — dar por bueno lo que no se pudo comprobar es
//    exactamente el fallo que esta clase existe para no repetir.
CheckReport::Level CheckReport::level() const {
	bool bad = false;
	bool warn = false;

	// Las cuentas van en 64 bits: 'frames' y 'expected' vienen de un log que puede traer
	// cifras enormes, y frames * 4 con un int grande se desborda y da negativo — o sea,
	// verde justo en el caso mas raro.
	if (decoded == 0) bad = true;
	if (frames == 0) {
		// Un envase que declara cero fotogramas no sirve... salvo que se esten decodificando
		// fotogramas de verdad, y esa pareja PUEDE salir: el conteo declarado lo lee
		// readMediaMeta y si esa lectura se cae el motor deja 0 sin que el fichero este vacio
		// (profile.cpp:761-765, el try/catch que no vuelve a intentarlo). Ahi lo honesto es
		// ambar: los dos numeros se contradicen y hace falta un ojo, no dar por muerto un
		// fichero que se ve.
		if (decoded > 0) warn = true;
		else bad = true;
	}

	if (decoded > 0 && errors > 0) {
		if (static_cast<qint64>(errors) * 2 >= decoded) bad = true;
		else if (static_cast<qint64>(errors) * 10 > decoded) warn = true;
	}

	if (frames > 0 && expected > 0) {
		const qint64 f = static_cast<qint64>(frames);
		const qint64 e = static_cast<qint64>(expected);
		if (f * 4 < e) bad = true;
		else if (f * 4 < e * 3) warn = true;
	}

	if (bad) return Bad;
	if (warn) return Warn;
	if (!warning.isEmpty()) return Warn;
	if (!ok) return Warn;

	// EL VERDE SE AFIRMA, NO SE SUPONE. Sin una sola cifra legible no hay nada detras de un
	// "esto salio bien", asi que lo honesto es ambar: el motor comprobo, pero lo que dijo
	// no llego entero.
	//
	// Sin esto se colaba una TARJETA VERDE VACIA, que es exactamente la mentira que este
	// modulo existe para impedir. Y no era teorico: MainWindow::handleProcessOutput parte
	// por '\n' el trozo que devuelve readAllStandardOutput(), asi que un limite de bloque
	// justo detras de "comprobacion:" deja el ancla con todo a -1, la linea de cifras
	// siguiente ya no es ancla y se ignora, y el "abre y decodifica limpio" de mas abajo
	// entra igual. Resultado medido: "  OK" con la linea de cifras VACIA y la ventana
	// diciendo "Completado y comprobado" — con los errores escritos en pantalla al lado.
	// En una pasada de 1015 clips ese corte ocurre.
	//
	// Lo destaparon dos revisores independientes, y ningun test lo cazaba: habia uno para
	// el ancla partida, pero SIN la linea de veredicto detras, que es lo que la ponia verde.
	if (frames < 0 && decoded < 0) return Warn;

	return Good;
}

QVector<CheckReport> parseCheckReports(const QString& log) {
	QVector<CheckReport> out;
	if (log.isEmpty()) return out;

	// Se parte SOLO por '\n'. El '\r' NO separa lineas aqui: el motor lo usa para repintar el
	// progreso, asi que aparece en medio de la linea buena y partir por el trocearia el
	// informe. Como todo se busca por contenido, ese ruido delante da igual.
	const QStringList lines = log.split(QLatin1Char('\n'));

	for (qsizetype i = 0; i < lines.size(); ++i) {
		const QString& line = lines.at(i);

		const QRegularExpressionMatch anchor = rxAnchor.match(line);
		if (anchor.hasMatch()) {
			// UN informe por cada "comprobacion:" que aparezca, aunque no se pueda leer nada
			// de el. Por eso la cabecera trae isEmpty(): un informe vacio significa "el motor
			// comprobo algo y el log llego roto", que es informacion; descartarlo en silencio
			// seria justo el pecado que este fichero viene a corregir.
			CheckReport r;
			parseNumbers(line.mid(anchor.capturedEnd()), r);

			qsizetype consumed = i;
			for (qsizetype j = i + 1; j < lines.size() && (j - i) <= kVerdictLookahead; ++j) {
				const QString& v = lines.at(j);
				if (rxAnchor.match(v).hasMatch()) break;   // ya empieza el informe siguiente

				const QRegularExpressionMatch a = rxAviso.match(v);
				if (a.hasMatch()) {
					r.warning = v.mid(a.capturedEnd()).trimmed();
					consumed = collectHints(lines, j + 1, r);
					if (consumed < j) consumed = j;
					break;
				}
				if (v.contains(kClean)) {
					r.ok = true;
					consumed = j;
					break;
				}
			}

			out.push_back(r);
			i = consumed;   // no volver a mirar lo que ya es de este informe
			continue;
		}

		// AVISO suelto, sin cabecera delante. Pasa cuando el cuadro de log se vacio a medias o
		// cuando el arranque se perdio, y entonces lo unico que queda del rescate es
		// precisamente la queja. Se emite como informe sin cifras (todo a -1) en vez de
		// tirarlo: perder un aviso es mucho peor que perder una felicitacion.
		//
		// Lo simetrico NO se hace: un "abre y decodifica limpio" huerfano no crea informe. Una
		// tarjeta verde sin un solo numero detras es una mentira tranquilizadora, y ese es el
		// error caro; una tarjeta ambar de mas solo hace mirar.
		const QRegularExpressionMatch a = rxAviso.match(line);
		if (a.hasMatch()) {
			CheckReport r;
			r.warning = line.mid(a.capturedEnd()).trimmed();
			qsizetype consumed = collectHints(lines, i + 1, r);
			if (consumed < i) consumed = i;
			out.push_back(r);
			i = consumed;
		}
	}

	return out;
}
