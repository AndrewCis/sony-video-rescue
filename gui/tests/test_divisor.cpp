// Banco del divisor (gui/PanelDividido.{h,cpp}).
//
// Lo que se comprueba es la afirmacion en la que se apoya todo el paso 2 de
// DISENO-APARIENCIA.md: que las cuatro disposiciones que se habian dibujado por separado
// son POSICIONES DE ESTE MISMO DIVISOR, y que se llega a las cuatro sin casos especiales.
//
// Y las trampas concretas de QSplitter, que no dan error ninguna:
//   - un reparto pedido ANTES de que el widget tenga tamano se ignora en silencio
//   - 'horizontal' en el nombre del divisor es Qt::Vertical en la orientacion, y
//     confundirlos deja el giro al reves sin quejarse
//   - arrastrar cambia el reparto y hay que enterarse, o se guarda el del ultimo boton
//
// Necesita QApplication (son widgets), pero no pantalla: corre con '-platform offscreen'.

#include <QApplication>
#include <QLabel>
#include <cstdio>

#include "../PanelDividido.h"

static int fallos = 0;
// Cuantas comprobaciones se hicieron de verdad. Un banco que solo dice "todo cuadra" no
// distingue "pase las 30" de "me sali en la 3".
static int hechas = 0;

static void cierto(const char *que, bool ok) {
	hechas++;
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

static void igual(const char *que, int got, int esperado) {
	hechas++;
	if (got == esperado) { std::printf("  ok   : %-50s %d\n", que, got); return; }
	fallos++;
	std::printf("  FALLO: %-50s %d, se esperaba %d\n", que, got, esperado);
}

// Cuanto se lleva de verdad el primer panel, en porcentaje del total.
static int repartoReal(QSplitter *s) {
	const QList<int> v = s->sizes();
	if (v.size() < 2) return -1;
	const int total = v[0] + v[1];
	if (total <= 0) return -1;
	return (v[0] * 100 + total / 2) / total;
}

int main(int argc, char **argv) {
	QApplication app(argc, argv);

	PanelDividido d;
	QLabel *mapa = new QLabel("mapa");
	QLabel *bytes = new QLabel("bytes");
	d.ponPaneles(mapa, bytes);
	d.resize(1000, 600);
	d.show();
	app.processEvents();

	std::printf("=== 1. el reparto se aplica de verdad ===\n");
	// La trampa: QSplitter reparte por sizeHint si no se le insiste, y el reparto pedido
	// se pierde sin dar error. Por eso se comprueba el tamano REAL de los paneles, no el
	// numero que guarda la clase.
	d.ponReparto(40);
	app.processEvents();
	igual("pedido 40, la clase dice", d.reparto(), 40);
	cierto("y los paneles miden de verdad ~40/60",
	       std::abs(repartoReal(&d) - 40) <= 2);

	d.ponReparto(75);
	app.processEvents();
	cierto("pedido 75, los paneles miden ~75/25",
	       std::abs(repartoReal(&d) - 75) <= 2);

	std::printf("\n=== 2. las cuatro disposiciones, con el mismo divisor ===\n");
	// Esta es la afirmacion del documento. Si alguna necesitara un caso especial, el
	// divisor no las estaria absorbiendo de verdad.
	d.ponHorizontal(true);
	d.ponReparto(40);
	app.processEvents();
	cierto("«Vinculado»  = horizontal + 40 %",
	       d.esHorizontal() && std::abs(repartoReal(&d) - 40) <= 2);

	d.ponHorizontal(false);
	d.ponReparto(20);
	app.processEvents();
	cierto("«Minimapa»   = vertical + 20 %",
	       !d.esHorizontal() && std::abs(repartoReal(&d) - 20) <= 2);

	d.ponReparto(100);
	app.processEvents();
	cierto("«Solo mapa»  = 100 %: los bytes quedan sin sitio",
	       d.sizes().value(1) <= 1);

	d.ponReparto(0);
	app.processEvents();
	cierto("«Solo bytes» = 0 %: el mapa queda sin sitio",
	       d.sizes().value(0) <= 1);

	std::printf("\n=== 3. girar no intercambia los paneles ===\n");
	// Si al girar se cambiaran de sitio, girar cambiaria ademas QUE hay a cada lado y el
	// usuario perderia la referencia. El mapa es siempre el primero.
	d.ponReparto(40);
	d.ponHorizontal(true);
	app.processEvents();
	cierto("en horizontal, el primero sigue siendo el mapa", d.widget(0) == mapa);
	d.gira();
	app.processEvents();
	cierto("tras girar, el primero SIGUE siendo el mapa", d.widget(0) == mapa);
	cierto("y ahora el divisor es vertical", !d.esHorizontal());
	cierto("el reparto se mantiene al girar", std::abs(repartoReal(&d) - 40) <= 2);

	std::printf("\n=== 4. 'horizontal' es Qt::Vertical, y no al reves ===\n");
	// El nombre describe la BARRA, no la direccion en que se apilan los paneles. Es la
	// confusion que deja el giro invertido sin dar ningun error.
	d.ponHorizontal(true);
	cierto("divisor horizontal -> los paneles se apilan (Qt::Vertical)",
	       d.orientation() == Qt::Vertical);
	d.ponHorizontal(false);
	cierto("divisor vertical -> los paneles van lado a lado (Qt::Horizontal)",
	       d.orientation() == Qt::Horizontal);

	std::printf("\n=== 5. los limites ===\n");
	d.ponReparto(-30);
	igual("un reparto negativo se recorta a 0", d.reparto(), 0);
	d.ponReparto(180);
	igual("un reparto de 180 se recorta a 100", d.reparto(), 100);

	std::printf("\n=== 6. los atajos son los del documento ===\n");
	{
		const QVector<int> a = PanelDividido::atajos();
		igual("son cinco", a.size(), 5);
		cierto("y son 0 / 25 / 40 / 60 / 100",
		       a == QVector<int>({ 0, 25, 40, 60, 100 }));
		cierto("incluyen los dos extremos, que son «solo mapa» y «solo bytes»",
		       a.contains(0) && a.contains(100));
	}

	std::printf("\n=== 7. arrastrar tambien cuenta ===\n");
	{
		// Si el reparto solo se actualizara al pulsar un atajo, lo que se guardaria seria
		// el del ultimo boton y no lo que el usuario dejo con el raton.
		int avisos = 0;
		PanelDividido d2;
		QObject::connect(&d2, &PanelDividido::disposicionCambio, [&avisos]() { avisos++; });
		d2.ponPaneles(new QLabel("a"), new QLabel("b"));
		d2.resize(1000, 600);
		d2.show();
		app.processEvents();
		d2.ponReparto(30);
		cierto("cambiar el reparto avisa", avisos > 0);
		const int antes = avisos;
		d2.gira();
		cierto("girar tambien avisa", avisos > antes);
	}

	std::printf("\n=== 8. sin clave no se guarda nada ===\n");
	{
		// Los bancos no pueden dejar rastro en los ajustes del usuario. Una clave vacia
		// tiene que ser inocua, no "guardar bajo una clave vacia".
		PanelDividido d3;
		d3.ponPaneles(new QLabel("a"), new QLabel("b"));
		d3.ponReparto(77);
		d3.guarda();        // no debe escribir
		PanelDividido d4;
		d4.ponPaneles(new QLabel("a"), new QLabel("b"));
		d4.recupera();      // no debe leer
		igual("una instancia nueva sigue en el reparto por defecto", d4.reparto(), 40);
	}

	std::printf("\n=== 9. EL ORDEN REAL DE LA VENTANA ===\n");
	{
		// ESTA SECCION EXISTE PORQUE EL BANCO NO CAZABA EL FALLO.
		//
		// Todo lo de arriba hace resize() + show() ANTES de pedir el reparto, y asi el
		// divisor siempre tenia geometria buena. La ventana de verdad hace lo contrario:
		// construye, recupera los ajustes y DESPUES muestra. Con ese orden, aplicaReparto
		// sacaba la escala de una geometria falsa de ~30 px, los minimos de los hijos se
		// comian la proporcion, y los cuatro repartos pedidos —20, 25, 40, 75— salian
		// TODOS a 51. Un banco que solo prueba el orden comodo da un aprobado que no vale.
		for (int pedido : { 20, 25, 40, 75 }) {
			PanelDividido d9;
			QLabel *m = new QLabel("mapa");
			m->setMinimumSize(120, 90);   // igual que el MapaWidget de verdad
			d9.ponPaneles(m, new QLabel("bytes"));
			d9.ponReparto(pedido);        // ANTES de resize y de show, como la ventana
			d9.resize(1000, 600);
			d9.show();
			app.processEvents();
			char q[96];
			std::snprintf(q, sizeof q, "pedido antes de mostrar: %d %%", pedido);
			igual(q, repartoReal(&d9), pedido);
		}
	}

	std::printf("\n");
	// CUANTAS COMPROBACIONES SE HICIERON, dicho en voz alta. Sin esa cifra, un banco que
	// se saltara media prueba por un 'return' temprano imprimiria el mismo "TODO CUADRA"
	// que uno completo, y desde fuera no habria forma de notarlo.
	if (fallos == 0) {
		std::printf("BANCO divisor: TODO CUADRA (%d comprobaciones)\n", hechas);
		return 0;
	}
	std::printf("BANCO divisor: %d FALLO(S) de %d comprobaciones\n", fallos, hechas);
	return 1;
}
