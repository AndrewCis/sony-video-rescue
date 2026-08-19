// Banco de pruebas SIN PANTALLA de la interfaz.
//
// Por que existe: la GUI es una app de escritorio y quien la desarrolla desde aqui no
// puede verla ni manejarla. Pero si puede EJECUTARLA: Qt trae el plugin 'offscreen', que
// crea las ventanas de verdad sin pintarlas en ningun sitio. Con eso, lo que si se puede
// verificar de forma objetiva es lo que de verdad importa y lo que de verdad se rompe:
//
//     que cada combinacion de modo y opciones produzca EXACTAMENTE el comando correcto.
//
// Ese es el contrato entre la interfaz y el motor. Si la vista previa dice una cosa y se
// ejecuta otra, la interfaz miente — y ya paso: con 'Automatico' el censo pintaba
// '-mp4-scan' mientras arrancaba por '-rsv-scan'.
//
// Lo que este banco NO comprueba, y hay que decirlo: si se VE bien. El aspecto, el
// tamano de los controles y si el flujo tiene sentido siguen siendo del ojo de Juan.
//
// Uso:
//     PreviewDump.exe -platform offscreen > antes.txt
//     ... cambios ...
//     PreviewDump.exe -platform offscreen > despues.txt
//     fc antes.txt despues.txt        <- los modos que ya existian deben salir IDENTICOS

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextStream>

#include "../MainWindow.h"

namespace {

QTextStream& out() {
	static QTextStream s(stdout);
	return s;
}

// Los controles se buscan por objectName, o sea por la API publica de QObject: el banco no
// necesita tocar nada privado de MainWindow ni compilarse con ganchos especiales. Si alguien
// renombra un control, esto lo dice en voz alta en vez de fallar en silencio.
template <typename T>
T* need(MainWindow& w, const char* name) {
	T* p = w.findChild<T*>(QString::fromLatin1(name));
	if (!p) {
		out() << "FALTA EL CONTROL: " << name << "\n";
		out().flush();
		::exit(2);
	}
	return p;
}

QString oneLine(const QString& s) {
	QString t = s;
	t.replace('\n', ' ');
	t.replace('\r', ' ');
	while (t.contains("  ")) t.replace("  ", " ");
	return t.trimmed();
}

}  // namespace

int main(int argc, char** argv) {
	QApplication app(argc, argv);
	MainWindow w;

	auto* comboMode  = need<QComboBox>(w, "comboMode");
	auto* comboEng   = need<QComboBox>(w, "comboEngine");
	auto* comboRef   = need<QComboBox>(w, "comboRefSource");
	auto* editRef    = need<QLineEdit>(w, "editReferencePath");
	auto* editDam    = need<QLineEdit>(w, "editDamagedPath");
	auto* editOut    = need<QLineEdit>(w, "editOutputPath");
	auto* chkTol     = need<QCheckBox>(w, "checkTolerant");
	auto* chkDeep    = need<QCheckBox>(w, "checkTolerantDeep");
	auto* chkVerb    = need<QCheckBox>(w, "checkVerbose");
	auto* preview    = need<QPlainTextEdit>(w, "txtCommandPreview");

	// Rutas fijas y sin espacios, para que el volcado sea comparable entre corridas.
	editRef->setText("C:/ref.MP4");
	editDam->setText("C:/roto.MP4");
	editOut->setText("C:/salida");

	out() << "# volcado de comandos de la GUI (sin pantalla)\n";
	out() << "# modo | motor | ref | tol | deep | verb => comando\n";

	const int nModes = comboMode->count();
	const int nEng   = comboEng->count();
	const int nRef   = comboRef->count();

	for (int m = 0; m < nModes; m++) {
		comboMode->setCurrentIndex(m);
		for (int e = 0; e < nEng; e++) {
			comboEng->setCurrentIndex(e);
			for (int r = 0; r < nRef; r++) {
				comboRef->setCurrentIndex(r);
				for (int tol = 0; tol < 2; tol++) {
					chkTol->setChecked(tol != 0);
					for (int deep = 0; deep < 2; deep++) {
						chkDeep->setChecked(deep != 0);
						for (int v = 0; v < 2; v++) {
							chkVerb->setChecked(v != 0);
							out() << m << " | " << e << " | " << r << " | "
							      << tol << " | " << deep << " | " << v << " => "
							      << oneLine(preview->toPlainText()) << "\n";
						}
					}
				}
			}
		}
	}

	// --- segunda pasada: lo que la primera NO cubre -------------------------------------
	//
	// La rejilla de arriba mueve tolerancia/profundo/verboso, que son las casillas que ya
	// existian, y por eso su formato se mantiene: es lo que permite comparar contra la foto
	// tomada ANTES de tocar nada. Las casillas nuevas se ejercitan aparte, porque si no
	// estarian sin probar — un banco que no toca lo que acabas de anadir no prueba nada.
	out() << "\n# --- casillas nuevas ---\n";
	auto* chkDry  = need<QCheckBox>(w, "checkDryRun");
	auto* chkFull = need<QCheckBox>(w, "checkFullCheck");
	chkTol->setChecked(false);
	chkDeep->setChecked(false);
	chkVerb->setChecked(false);
	// La rejilla de arriba deja los combos en su ULTIMO valor, y eso falsea lo que venga
	// despues (el motor de Reparar salia deshabilitado porque el origen de referencia se
	// habia quedado en 'biblioteca'). Se vuelve al estado de partida a proposito.
	comboRef->setCurrentIndex(0);
	comboEng->setCurrentIndex(0);

	struct { int mode; QCheckBox* box; const char* nombre; } extras[] = {
		{ 4, chkDry,  "ensayo" },
		{ 8, chkFull, "completa" },
		// v0.5: la MISMA casilla, en '-extract', pide el nombre original de la camara. Se
		// ejercita aparte porque una casilla reutilizada tiene DOS contratos, y probar uno
		// no dice nada del otro: aqui es la diferencia entre escribir "C0415.MP4" o
		// "2021-02-23_..._c0903.MOV", o sea el nombre de cada fichero que se lleva el usuario.
		{ 4, chkFull, "nombre-original" },
	};
	for (const auto& e : extras) {
		comboMode->setCurrentIndex(e.mode);
		for (int on = 0; on < 2; on++) {
			e.box->setChecked(on != 0);
			out() << "modo " << e.mode << " " << e.nombre << "=" << on << " => "
			      << oneLine(preview->toPlainText()) << "\n";
		}
		e.box->setChecked(false);
	}

	// --- estado de los controles por modo -----------------------------------------------
	//
	// El comando generado no lo dice todo: la deuda 2 era un desplegable DESACTIVADO que
	// seguia mandando, y eso no se ve en el texto del comando. Asi que tambien se vuelca si
	// cada control esta visible y habilitado, que es la otra mitad del contrato.
	out() << "\n# --- controles por modo (visible/habilitado) ---\n";
	for (int m = 0; m < nModes; m++) {
		comboMode->setCurrentIndex(m);
		auto st = [](QWidget* x) {
			return QString(x->isVisibleTo(x->parentWidget()) ? "v" : "-") +
			       (x->isEnabled() ? "h" : "-");
		};
		out() << "modo " << m
		      << " | motor " << st(comboEng)
		      << " | ref " << st(editRef)
		      << " | salida " << st(editOut)
		      << " | tol " << st(chkTol)
		      << " | ensayo " << st(chkDry)
		      << " | completa " << st(chkFull)
		      << "\n";
	}

	out() << "# fin\n";
	out().flush();
	return 0;
}
