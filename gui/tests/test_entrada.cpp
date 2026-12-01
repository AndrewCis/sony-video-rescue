// Banco de la pantalla de entrada (gui/PantallaEntrada.{h,cpp}).
//
// Es la primera pantalla que ve alguien que abre el programa, y lo que se comprueba aqui es
// lo unico que un retrato NO puede decir: que cada puerta lleve lo suyo dentro, que se abra
// pulsandola, que el boton haga lo que dice la opcion marcada, y que el enlace de escape
// funcione.
//
// LO QUE ESTE BANCO NO PUEDE DECIR, y esta escrito aqui para que no se olvide: si el numero
// de modo que emite la pantalla corresponde al modo que cree la ventana principal. Eso es un
// contrato entre dos ficheros y se comprueba en 'test_navegacion', que es el que enlaza los
// dos. Aqui solo se comprueba que el reparto es completo y coherente consigo mismo.
//
// Corre sin pantalla: '-platform offscreen'.

#include <QApplication>
#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSet>
#include <cstdio>

#include "../PantallaEntrada.h"
#include "../Piel.h"

static int fallos = 0;
// Cuantas comprobaciones se hicieron. Sin esta cifra, un banco que se sale a la mitad
// imprime el mismo "TODO CUADRA" que uno completo (trampa 131).
static int hechas = 0;

static void cierto(const char *que, bool ok) {
	hechas++;
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

// UN CLIC DE VERDAD, no una llamada a la funcion.
//
// La pantalla no reparte los clics con senales sino con un filtro de eventos, y el fallo que
// se busca aqui es justo el que una llamada directa NO puede ver: el clic cae encima de un
// QLabel de dentro y no llega nunca al QFrame de la tarjeta. Llamando a 'abrePuerta()' se
// probaria la funcion, que no es lo que falla.
static void suelta(QApplication &app, QWidget *w) {
	const QPointF pt(5, 5);
	QMouseEvent rel(QEvent::MouseButtonRelease, pt, pt, w->mapToGlobal(QPoint(5, 5)),
	                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(w, &rel);
	app.processEvents();
}

// EL COLOR QUE UN QLabel LLEVA ESCRITO EN SU HTML.
//
// Aqui hay varios colores que NO estan en la paleta ni en la hoja de estilo: van dentro
// del texto enriquecido, porque es el unico sitio donde Qt no los pisa. Para medirlos hay
// que sacarlos de ahi.
static QColor colorEscrito(const QString &html) {
	const int i = html.indexOf("color:");
	if (i < 0) return QColor();
	const int j = html.indexOf('#', i);
	if (j < 0) return QColor();
	return QColor(html.mid(j, 7));
}

// Cuanto se despega un color del papel. No es la formula de la WCAG: es la misma distancia
// de luminancia que usan los otros bancos de esta carpeta, para poder comparar cifras.
static int despegue(const QColor &a, const QColor &b) {
	return qAbs(a.lightness() - b.lightness());
}

static QPushButton *botonAbierto(const PantallaEntrada &p) {
	const QList<QPushButton *> bs = p.findChildren<QPushButton *>("botonPuerta");
	return bs.size() == 1 ? bs.first() : nullptr;
}

static QLabel *etiquetaConTexto(const PantallaEntrada &p, const QString &t) {
	for (QLabel *l : p.findChildren<QLabel *>())
		if (l->text() == t) return l;
	return nullptr;
}

int main(int argc, char **argv) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	QApplication app(argc, argv);
	aplicaPiel(app, Piel::Oscuro);

	std::printf("=== 1. solo la puerta abierta lleva boton ===\n");
	{
		// ESTO ES LA FORMA, y ya se perdio una vez. En el boceto que Juan eligio las dos
		// tarjetas cerradas son mas bajas y NO llevan boton: se ve de un vistazo cual esta
		// elegida. Una version posterior les dio boton a las tres y las igualo de altura, la
		// composicion se aplano, y su respuesta fue "me gustaba c antes".
		//
		// Un solo boton macizo en toda la pantalla no es decoracion: es lo que hace que ese
		// boton signifique algo.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		cierto("hay exactamente UN boton de puerta",
		       p.findChildren<QPushButton *>("botonPuerta").size() == 1);
		cierto("y dos tarjetas cerradas y una abierta",
		       p.findChildren<QFrame *>("tarjetaCerrada").size() == 2 &&
		           p.findChildren<QFrame *>("tarjetaAbierta").size() == 1);
		cierto("arranca abierta la del vídeo, que es la marcada 'LO HABITUAL'",
		       p.puertaAbierta() == PantallaEntrada::Puerta::Video &&
		           etiquetaConTexto(p, "LO HABITUAL") != nullptr);
		QPushButton *b = botonAbierto(p);
		cierto("y su boton pide lo que esa puerta necesita",
		       b && b->text() == QString::fromUtf8("Elegir el vídeo"));
	}

	std::printf("\n=== 2. la tarjeta cerrada se abre pulsandola ===\n");
	{
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		QFrame *cerrada = p.findChildren<QFrame *>("tarjetaCerrada").value(0);
		cierto("hay una tarjeta cerrada a la que apuntar", cerrada != nullptr);
		if (cerrada) {
			suelta(app, cerrada);
			cierto("pulsando el marco, se abre otra puerta",
			       p.puertaAbierta() != PantallaEntrada::Puerta::Video);
			cierto("y sigue habiendo un solo boton",
			       p.findChildren<QPushButton *>("botonPuerta").size() == 1);
		}

		// Y AHORA LO QUE DE VERDAD FALLA: el titulo.
		//
		// Nadie apunta al borde de una tarjeta; se apunta al texto. Y un clic encima de un
		// QLabel no llega al QFrame que hay debajo, asi que sin poner el filtro tambien en
		// los hijos la tarjeta se ve pulsable —cambia el cursor— y no hace nada. "He pulsado
		// y no pasa nada" es peor que no poder pulsar.
		PantallaEntrada q;
		q.resize(1180, 820);
		q.show();
		app.processEvents();
		QLabel *titulo = etiquetaConTexto(q, "Un disco que falla");
		cierto("el titulo de una cerrada existe como etiqueta", titulo != nullptr);
		if (titulo) {
			suelta(app, titulo);
			cierto("y pulsando el TITULO tambien se abre",
			       q.puertaAbierta() == PantallaEntrada::Puerta::Imagen);
			QPushButton *b = botonAbierto(q);
			cierto("con el boton de esa puerta, no el de la anterior",
			       b && b->text() == QString::fromUtf8("Elegir la imagen"));
		}
	}

	std::printf("\n=== 3. la cuenta que se enseña es la de verdad ===\n");
	{
		// En el boceto este numero se quedo desfasado DOS VECES: decia "3 cosas" y "2 cosas"
		// cuando eran cuatro y tres. Escrito a mano vuelve a pasar; sacado de la lista, no
		// puede. Esto comprueba que sale de la lista.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		const struct { PantallaEntrada::Puerta cual; const char *nombre; } cerradas[] = {
			{ PantallaEntrada::Puerta::Carpeta, "la tarjeta" },
			{ PantallaEntrada::Puerta::Imagen,  "el disco" },
		};
		for (const auto &c : cerradas) {
			const int n = PantallaEntrada::cuantasOpciones(c.cual);
			bool encontrada = false;
			for (QLabel *l : p.findChildren<QLabel *>("cuentaOpciones"))
				if (l->text().startsWith(QString::number(n) + " ")) encontrada = true;
			char q[128];
			std::snprintf(q, sizeof q, "%s dice sus %d, y ese numero sale de la lista",
			              c.nombre, n);
			cierto(q, encontrada);
		}
		// Y no puede quedar ninguna cuenta a cero o a uno por un descuido del reparto.
		cierto("ninguna puerta se queda sin nada que ofrecer",
		       PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Video) >= 2 &&
		           PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Carpeta) >= 2 &&
		           PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Imagen) >= 2);
	}

	std::printf("\n=== 4. el boton hace lo que dice la opcion marcada ===\n");
	{
		// EL FALLO QUE SE BUSCA: que la lista se pinte, se pueda marcar, y el boton siga
		// mandando siempre el primer modo. La pantalla se veria perfecta y las diez opciones
		// nuevas no servirian para nada — que es exactamente lo que hacia antes de esto.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		int avisos = 0, modoVisto = -1;
		PantallaEntrada::Puerta puertaVista = PantallaEntrada::Puerta::Carpeta;
		QObject::connect(&p, &PantallaEntrada::puertaElegida,
		                 [&](PantallaEntrada::Puerta c, int m) {
			                 avisos++; puertaVista = c; modoVisto = m;
		                 });

		cierto("arranca con una sola opcion marcada",
		       p.findChildren<QFrame *>("opcionElegida").size() == 1 &&
		           p.opcionElegida() == 0);

		botonAbierto(p)->click();
		app.processEvents();
		cierto("sin tocar nada, el boton manda la PRIMERA de la lista",
		       avisos == 1 && puertaVista == PantallaEntrada::Puerta::Video &&
		           modoVisto == PantallaEntrada::modoDeOpcion(
		                            PantallaEntrada::Puerta::Video, 0));

		// Se marca la tercera pulsando su TEXTO, que es por donde llega un dedo.
		QLabel *tercera = etiquetaConTexto(p, "Leerlo fotograma a fotograma");
		cierto("la tercera opcion del vídeo esta en pantalla", tercera != nullptr);
		if (tercera) {
			suelta(app, tercera);
			cierto("al pulsarla, queda marcada ella sola",
			       p.opcionElegida() == 2 &&
			           p.findChildren<QFrame *>("opcionElegida").size() == 1);
			botonAbierto(p)->click();
			app.processEvents();
			cierto("y ahora el boton manda SU modo, no el primero",
			       avisos == 2 &&
			           modoVisto == PantallaEntrada::modoDeOpcion(
			                            PantallaEntrada::Puerta::Video, 2) &&
			           modoVisto != PantallaEntrada::modoDeOpcion(
			                            PantallaEntrada::Puerta::Video, 0));
		}
	}

	std::printf("\n=== 5. cambiar de puerta reinicia la opcion ===\n");
	{
		// La del disco tiene cinco y la de la tarjeta tres. Arrastrando el numero de una a
		// otra, "la quinta" apunta fuera de una lista de tres: el boton mandaria un modo
		// cualquiera, o ninguno, sin que nada avise.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		p.abrePuerta(PantallaEntrada::Puerta::Imagen);
		const int ultima = PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Imagen) - 1;
		p.eligeOpcion(ultima);
		app.processEvents();
		cierto("en el disco se puede marcar la ultima de cinco", p.opcionElegida() == ultima);
		cierto("y esa puerta tiene mas opciones que la de la tarjeta",
		       ultima >= PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Carpeta));

		p.abrePuerta(PantallaEntrada::Puerta::Carpeta);
		app.processEvents();
		cierto("al cambiar a una puerta mas corta, la opcion vuelve a la primera",
		       p.opcionElegida() == 0);
		cierto("y el numero marcado cabe en la lista nueva",
		       p.opcionElegida() <
		           PantallaEntrada::cuantasOpciones(PantallaEntrada::Puerta::Carpeta));

		// Y pedir una que no existe no puede dejar la pantalla en un estado imposible.
		p.eligeOpcion(99);
		app.processEvents();
		cierto("pedir una opcion que no existe no mueve nada", p.opcionElegida() == 0);
	}

	std::printf("\n=== 6. el reparto cubre los once modos ===\n");
	{
		// POR QUE ESTA ES LA COMPROBACION QUE IMPORTA. La pantalla existia para esconder los
		// once modos, y escondiendolos DEMASIADO bien se perdian diez: solo se llegaba a
		// 'Reparar'. Si mañana alguien añade un modo al motor y no lo reparte, esto lo dice.
		QSet<int> vistos;
		int total = 0;
		const PantallaEntrada::Puerta puertas[3] = { PantallaEntrada::Puerta::Video,
		                                             PantallaEntrada::Puerta::Carpeta,
		                                             PantallaEntrada::Puerta::Imagen };
		bool enRango = true;
		for (PantallaEntrada::Puerta c : puertas) {
			for (int i = 0; i < PantallaEntrada::cuantasOpciones(c); ++i) {
				const int m = PantallaEntrada::modoDeOpcion(c, i);
				if (m < 0 || m > 10) enRango = false;
				vistos.insert(m);
				total++;
			}
		}
		cierto("ningun modo se sale del rango del motor (0..10)", enRango);
		cierto("los once modos del motor aparecen en alguna puerta", vistos.size() == 11);
		// 'Reparar' sale dos veces a proposito —un fichero o una carpeta— y ninguno mas
		// puede repetirse: dos entradas al mismo modo desde la misma puerta serian un
		// descuido, no una decision.
		cierto("y solo uno se repite, que es 'Reparar' con sus dos entradas",
		       total == vistos.size() + 1);
		cierto("una opcion que no existe devuelve -1, no un modo cualquiera",
		       PantallaEntrada::modoDeOpcion(PantallaEntrada::Puerta::Video, 99) == -1 &&
		           PantallaEntrada::modoDeOpcion(PantallaEntrada::Puerta::Video, -1) == -1);
	}

	std::printf("\n=== 7. el escape al modo avanzado ===\n");
	{
		// Quien sabe lo que quiere tiene que poder saltarse la pantalla. Sin esta salida, el
		// paso 1 seria un peaje diario para el unico usuario que hay hoy.
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		int avisos = 0;
		QObject::connect(&p, &PantallaEntrada::modoAvanzado, [&]() { avisos++; });

		QLabel *enlace = p.findChild<QLabel *>("enlaceAvanzado");
		cierto("el enlace existe", enlace != nullptr);

		if (enlace) {
			// EL COLOR DEL ENLACE NO PUEDE SER EL ROJO. En este programa el rojo significa
			// DAÑO, en el mapa y en todas partes. Qt pinta los <a> con QPalette::Link —que
			// aqui es ese rojo— y el selector "QLabel a { color: ... }" NO lo arregla: Qt no
			// soporta descendientes sobre el HTML interno de un QLabel, asi que la regla se
			// acepta y no hace nada. Medido en el retrato antes de arreglarlo: 248,75,75.
			// Por eso el color va escrito en el propio HTML, y por eso se comprueba aqui.
			const PielTokens t = tokensActuales();
			cierto("y lleva el color escrito en el HTML, no el rojo de QPalette::Link",
			       enlace->text().contains(t.ink.name(), Qt::CaseInsensitive));
			cierto("que no es el rojo del daño",
			       !enlace->text().contains(t.rojo.name(), Qt::CaseInsensitive));

			emit enlace->linkActivated("#");
			app.processEvents();
			cierto("y al pulsarlo, avisa", avisos == 1);
		}
	}

	std::printf("\n=== 8. lo que no hay, no se enseña ===\n");
	{
		PantallaEntrada p;
		p.resize(1180, 820);
		p.show();
		app.processEvents();

		// SE BUSCA POR NOMBRE, no por "la etiqueta que esta vacia". Los iconos tambien son
		// QLabel sin texto, y con la fila de puertas reconstruyendose son los ultimos de la
		// lista de hijos: la busqueda vieja acabaria mirando un icono y diciendo que todo
		// esta bien.
		QLabel *ultimo = p.findChild<QLabel *>("etiquetaUltimo");
		cierto("sin trabajo previo, la etiqueta esta escondida",
		       ultimo != nullptr && !ultimo->isVisible());

		p.ponUltimoTrabajo("c0887 · hace 3 días");
		app.processEvents();
		cierto("y con trabajo previo, aparece y lo nombra",
		       ultimo && ultimo->isVisible() && ultimo->text().contains("c0887"));

		// Volver a vaciarla tiene que esconderla otra vez: una etiqueta que se queda pegada
		// con el ultimo trabajo de otra sesion es peor que no tenerla.
		p.ponUltimoTrabajo(QString());
		app.processEvents();
		cierto("y al vaciarla, se esconde de nuevo", ultimo && !ultimo->isVisible());
	}

	std::printf("\n=== 9. el estado dice de que color va ===\n");
	{
		PantallaEntrada p;
		QLabel *e = p.findChild<QLabel *>("etiquetaEstado");
		cierto("la etiqueta de estado existe", e != nullptr);

		p.ponEstado("Listo", true);
		const PielTokens t = tokensActuales();
		cierto("el estado bueno se enseña", e && e->text().contains("Listo"));
		cierto("y NO usa el rojo del daño para decir que todo va bien",
		       e && !e->text().contains(t.rojo.name(), Qt::CaseInsensitive));

		p.ponEstado("El motor no responde", false);
		cierto("y el estado malo SI lo usa",
		       e && e->text().contains("no responde") &&
		           e->text().contains(t.rojo.name(), Qt::CaseInsensitive));
	}

	std::printf("\n=== 10. el punto del estado se VE, en las dos pieles ===\n");
	{
		// TRAMPA 119 OTRA VEZ, Y POR CUARTA VEZ EN ESTA PANTALLA: 'existe' no es 'se ve'.
		//
		// El punto de '● Listo' llevaba el token 'sano' —el gris de "leido bien" del mapa—
		// aclarado un 150 %. En la piel clara eso daba 255 sobre un papel de 252: el punto
		// estaba, el banco lo encontraba, y no se veia. Los retratos tampoco lo dijeron,
		// porque el offscreen sale sin fuentes y ahi no hay puntos que mirar.
		//
		// Se mide en las DOS pieles a proposito: un color que funciona en oscuro puede
		// desaparecer en claro, que es la trampa que ya costo la jerarquia de los bordes.
		const struct { Piel piel; const char *nombre; } pieles[] = {
			{ Piel::Oscuro, "oscura" }, { Piel::Claro, "clara" },
		};
		for (const auto &pl : pieles) {
			aplicaPiel(app, pl.piel);
			PantallaEntrada p;
			QLabel *e = p.findChild<QLabel *>("etiquetaEstado");
			const PielTokens t = tokensActuales();

			p.ponEstado("Listo", true);
			const QColor bueno = e ? colorEscrito(e->text()) : QColor();
			p.ponEstado("El motor no responde", false);
			const QColor malo = e ? colorEscrito(e->text()) : QColor();

			char q[160];
			std::snprintf(q, sizeof q, "en la piel %s el punto de 'todo bien' se despega del papel (%d)", pl.nombre, bueno.isValid() ? despegue(bueno, t.papel) : -1);
			cierto(q, bueno.isValid() && despegue(bueno, t.papel) >= 60);

			std::snprintf(q, sizeof q, "y en la %s el del aviso tambien (%d)", pl.nombre,
			              malo.isValid() ? despegue(malo, t.papel) : -1);
			cierto(q, malo.isValid() && despegue(malo, t.papel) >= 60);

			std::snprintf(q, sizeof q, "y en la %s los dos puntos son distintos entre si",
			              pl.nombre);
			cierto(q, bueno.isValid() && malo.isValid() && bueno != malo);
		}
		// Se deja como estaba para no arrastrar la piel a los bancos que vengan detras.
		aplicaPiel(app, Piel::Oscuro);
	}
	std::printf("\n");
	if (fallos == 0) {
		std::printf("BANCO entrada: TODO CUADRA (%d comprobaciones)\n", hechas);
		return 0;
	}
	std::printf("BANCO entrada: %d FALLO(S) de %d comprobaciones\n", fallos, hechas);
	return 1;
}
