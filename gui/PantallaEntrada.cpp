#include "PantallaEntrada.h"

#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include "Piel.h"

namespace {

// LOS TRES ICONOS, DIBUJADOS A MANO.
//
// El boceto tenia uno por puerta y la primera version del codigo se quedo sin ninguno —
// el comentario decia que se dibujaban y no se dibujaba nada. Juan lo vio de inmediato:
// "no se ve como los ejemplos que me mostraste".
//
// No son emoji: un emoji lo pinta el sistema con sus propios colores y se ve distinto en
// cada maquina, que es justo lo que no puede pasar en una pantalla que se acaba de arreglar
// por un problema de color. Y no son SVG, para no arrastrar Qt6::Svg por tres dibujos de
// veinte lineas. Mismo trazo (1,4 px) y misma rejilla de 24 que el boceto, y toman el color
// del texto, asi que cambian solos con la piel.
enum class Icono { Video, Carpeta, Disco };

QPixmap dibujaIcono(Icono cual, int lado, const QColor &color) {
	// Al doble de pixeles: sin esto los trazos finos salen sucios en las pantallas a 150 % o
	// 200 %, que son las de los portatiles donde mas se va a usar esto.
	const qreal dpr = 2.0;
	QPixmap pm(int(lado * dpr), int(lado * dpr));
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);

	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.scale(lado / 24.0, lado / 24.0);
	QPen lapiz(color, 1.4);
	lapiz.setCapStyle(Qt::RoundCap);
	lapiz.setJoinStyle(Qt::RoundJoin);
	p.setPen(lapiz);
	p.setBrush(Qt::NoBrush);

	switch (cual) {
		case Icono::Video:
			// Pantalla con el triangulo de reproducir dentro.
			p.drawRoundedRect(QRectF(2, 4, 20, 16), 2, 2);
			{
				QPainterPath t;
				t.moveTo(10, 9); t.lineTo(15, 12); t.lineTo(10, 15); t.closeSubpath();
				p.drawPath(t);
			}
			break;

		case Icono::Carpeta: {
			QPainterPath c;
			c.moveTo(4, 20);
			c.lineTo(20, 20);
			c.cubicTo(21.1, 20, 22, 19.1, 22, 18);
			c.lineTo(22, 8);
			c.cubicTo(22, 6.9, 21.1, 6, 20, 6);
			c.lineTo(12.1, 6);
			c.cubicTo(11.4, 6, 10.8, 5.66, 10.41, 5.1);
			c.lineTo(9.6, 3.9);
			c.cubicTo(9.23, 3.34, 8.6, 3, 7.93, 3);
			c.lineTo(4, 3);
			c.cubicTo(2.9, 3, 2, 3.9, 2, 5);
			c.lineTo(2, 18);
			c.cubicTo(2, 19.1, 2.9, 20, 4, 20);
			p.drawPath(c);
			break;
		}

		case Icono::Disco:
			// Cilindro: la tapa, los dos costados y las dos lineas de dentro.
			p.drawEllipse(QRectF(3, 2, 18, 6));
			p.drawLine(QLineF(3, 5, 3, 19));
			p.drawLine(QLineF(21, 5, 21, 19));
			p.drawArc(QRectF(3, 16, 18, 6), 180 * 16, 180 * 16);
			p.drawArc(QRectF(3, 9, 18, 6), 180 * 16, 180 * 16);
			break;
	}
	return pm;
}

// La flecha hacia abajo de las tarjetas cerradas: "aqui hay mas".
QPixmap dibujaFlecha(int lado, const QColor &color) {
	const qreal dpr = 2.0;
	QPixmap pm(int(lado * dpr), int(lado * dpr));
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.scale(lado / 24.0, lado / 24.0);
	QPen lapiz(color, 2.2);
	lapiz.setCapStyle(Qt::RoundCap);
	lapiz.setJoinStyle(Qt::RoundJoin);
	p.setPen(lapiz);
	QPainterPath f;
	f.moveTo(6, 9); f.lineTo(12, 15); f.lineTo(18, 9);
	p.drawPath(f);
	return pm;
}

// UNA OPCION: lo que se puede hacer con el material de esa puerta.
//
// 'modo' es el indice del desplegable de MainWindow (MainWindow::Mode). No se incluye ese
// cabecero a proposito —esta clase no depende de la ventana principal— pero el numero es el
// mismo contrato de siempre, y el banco lo comprueba contra la lista real del desplegable,
// que es lo unico que impide que los dos se separen sin avisar.
struct Opcion {
	QString titulo;
	QString sub;
	int modo;
};

struct FichaPuerta {
	Icono icono;
	QString titulo;
	QString frase;
	QString boton;
	QVector<Opcion> opciones;
};

// EL REPARTO DE LOS ONCE MODOS.
//
// Estaban los once en un desplegable, ordenados por como se fueron escribiendo, y esta
// pantalla mandaba SIEMPRE al que la deteccion automatica eligiera: desde aqui solo se podia
// reparar. Once modos escondidos detras de tres botones es una pantalla bonita que no sirve.
//
// Aqui se reparten por LO QUE HACE FALTA TENER para usarlos, que es la pregunta que esta
// pantalla ya estaba haciendo. Los once salen y ninguno queda suelto; 'Reparar' aparece dos
// veces porque es el mismo modo con dos entradas —un fichero o una carpeta— y esa es justo
// la diferencia que la puerta ya ha resuelto.
FichaPuerta fichaDe(PantallaEntrada::Puerta cual) {
	switch (cual) {
		case PantallaEntrada::Puerta::Video:
			return {Icono::Video,
			        QObject::tr("Un vídeo que no abre"),
			        QObject::tr("La grabación se cortó, la batería murió, el reproductor dice "
			                    "que el archivo está dañado."),
			        QObject::tr("Elegir el vídeo"),
			        {{QObject::tr("Repararlo"),
			          QObject::tr("Con un clip sano de la misma cámara"), 0},
			         {QObject::tr("Buscar la mejor referencia"),
			          QObject::tr("Prueba varias y se queda con la que más recupera"), 6},
			         {QObject::tr("Leerlo fotograma a fotograma"),
			          QObject::tr("Cuando ni siquiera tiene índice"), 9},
			         {QObject::tr("¿Está bien?"),
			          QObject::tr("Sin tocarlo: dice en qué segundo falla"), 8}}};

		case PantallaEntrada::Puerta::Carpeta:
			return {Icono::Carpeta,
			        QObject::tr("Una tarjeta entera"),
			        QObject::tr("Varios clips de la misma cámara. Se reparan en tanda y "
			                    "comparten la referencia."),
			        QObject::tr("Elegir la carpeta"),
			        {{QObject::tr("Repararlos todos"),
			          QObject::tr("En tanda, con una sola referencia"), 0},
			         {QObject::tr("Comprobar que salió todo"),
			          QObject::tr("Decodifica los resultados uno a uno"), 5},
			         {QObject::tr("Aprender esta cámara"),
			          QObject::tr("Guarda un perfil desde un clip sano"), 3}}};

		case PantallaEntrada::Puerta::Imagen:
			return {Icono::Disco,
			        QObject::tr("Un disco que falla"),
			        QObject::tr("Se clona primero, se buscan los vídeos dentro, y se dice qué "
			                    "sectores costaron cuánto."),
			        QObject::tr("Elegir la imagen"),
			        {{QObject::tr("Sacar todos los vídeos"),
			          QObject::tr("Con su nombre y su fecha originales"), 4},
			         {QObject::tr("Ver qué hay dentro"),
			          QObject::tr("Sin escribir nada todavía"), 1},
			         {QObject::tr("Rescatar todo lo que haya"),
			          QObject::tr("Aunque no se sepa cómo se llamaba"), 2},
			         {QObject::tr("Qué merece releerse"),
			          QObject::tr("15 GB desbloquean 8 clips"), 7},
			         {QObject::tr("Solo los nombres y las fechas"),
			          QObject::tr("Sin tocar los vídeos"), 10}}};
	}
	return {};
}

// "Mas fuerte" NO es un numero: es una DIRECCION, alejarse del papel.
//
// La primera version puso las luminosidades del boceto tal cual —0,42 la destacada, 0,26 el
// resto— y SE INVERTIA EN CLARO: sobre papel blanco, 0,26 es mas oscuro que 0,42, asi que
// las tarjetas normales acababan con el borde mas marcado que la abierta. La jerarquia justo
// al reves, y solo visible poniendo los dos retratos uno al lado del otro.
QColor bordeFuerteDe(const PielTokens &t) {
	const bool oscura = t.papel.lightness() < t.ink.lightness();
	return oscura ? oklchToColor(0.42, 0.0, 0.0) : oklchToColor(0.58, 0.0, 0.0);
}
QColor bordeSuaveDe(const PielTokens &t) {
	const bool oscura = t.papel.lightness() < t.ink.lightness();
	return oscura ? oklchToColor(0.26, 0.0, 0.0) : oklchToColor(0.82, 0.0, 0.0);
}

// La cabecera de una tarjeta: icono, y la marca "LO HABITUAL" empujada al extremo derecho.
//
// Van EN LA MISMA FILA, como en el boceto. Puestos en filas distintas —que es como estaba—
// la tarjeta marcada arrancaba dos lineas mas abajo que las otras dos y los titulos dejaban
// de alinearse.
QLayout *hazCabecera(QWidget *padre, Icono icono, bool marcada, const PielTokens &t) {
	QHBoxLayout *arriba = new QHBoxLayout();
	QLabel *ico = new QLabel(padre);
	ico->setPixmap(dibujaIcono(icono, 32, t.ink));
	arriba->addWidget(ico);
	arriba->addStretch(1);
	if (marcada) {
		QLabel *marca = new QLabel(QObject::tr("LO HABITUAL"), padre);
		marca->setStyleSheet(QString("QLabel { background: %1; color: %2; padding: 3px 9px; "
		                             "font-size: 10px; letter-spacing: 1.2px; }")
		                         .arg(t.ink.name(), t.papel.name()));
		marca->setAlignment(Qt::AlignCenter);
		arriba->addWidget(marca, 0, Qt::AlignTop);
	}
	return arriba;
}

// EL TITULO Y LA FRASE VAN JUNTOS, separados 8 px, y ese grupo separado del icono por los 17
// del boceto. Sueltos los tres con el mismo hueco, el titulo flotaba a la misma distancia
// del icono que de su propia frase y la tarjeta perdia la estructura.
//
// Y LOS TAMAÑOS VAN EN PIXELES, no en multiplos de la fuente del sistema. Qt arranca en 9 pt
// —12 px a 96 ppp— asi que "x1,32" daba 16 px donde el boceto pedia 18, y lo mismo en cada
// texto de la pantalla: todo salia un 15 % mas pequeño, que es de las cosas que se notan
// enseguida y no se sabe nombrar.
QWidget *hazTexto(QWidget *padre, const QString &titulo, const QString &frase,
                  const PielTokens &t) {
	QWidget *texto = new QWidget(padre);
	QVBoxLayout *vt = new QVBoxLayout(texto);
	vt->setContentsMargins(0, 0, 0, 0);
	vt->setSpacing(8);

	QLabel *tit = new QLabel(titulo, texto);
	tit->setStyleSheet("QLabel { font-size: 18px; font-weight: 600; }");
	tit->setWordWrap(true);
	vt->addWidget(tit);

	QLabel *des = new QLabel(frase, texto);
	des->setWordWrap(true);
	des->setStyleSheet(QString("QLabel { color: %1; font-size: 13px; }").arg(t.tenue.name()));
	vt->addWidget(des);
	return texto;
}

// Una columna de la banda de compatibilidad: el rotulo pequeño y lo que cubre.
//
// Va abajo y discreta porque NO es una decision: es la respuesta a "¿servira para lo mio?",
// que es lo que se pregunta quien llega, y que antes solo estaba contestada en una linea de
// texto pequeño en la cabecera.
QWidget *hazColumna(const QString &rotulo, const QString &lista, const PielTokens &t) {
	QWidget *w = new QWidget();
	QVBoxLayout *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(5);

	QLabel *r = new QLabel(rotulo.toUpper(), w);
	r->setStyleSheet(QString("QLabel { color: %1; font-size: 11px; letter-spacing: 1.2px; }")
	                     .arg(t.tenue.name()));
	v->addWidget(r);

	QLabel *l = new QLabel(lista, w);
	l->setStyleSheet(QString("QLabel { color: %1; font-size: 13px; }").arg(t.tenue.name()));
	l->setWordWrap(true);
	v->addWidget(l);
	return w;
}

}  // namespace

int PantallaEntrada::cuantasOpciones(Puerta cual) { return fichaDe(cual).opciones.size(); }

int PantallaEntrada::modoDeOpcion(Puerta cual, int i) {
	const FichaPuerta f = fichaDe(cual);
	if (i < 0 || i >= f.opciones.size()) return -1;
	return f.opciones[i].modo;
}

// LA FILA DE LAS TRES PUERTAS. Se reconstruye entera cada vez que cambia algo —la piel, la
// puerta abierta, la opcion elegida— en vez de ir tocando widgets sueltos.
//
// Reconstruir suena a exceso y es justo lo contrario: la version anterior guardaba los
// colores al construir, y al cambiar de piel en caliente quedaba media pantalla con la piel
// vieja. Juan lo vio en una captura y lo dijo en dos palabras: "roto el modo claro". Aqui no
// hay nada que refrescar porque no hay nada guardado.
void PantallaEntrada::rehazFila() {
	const PielTokens t = tokensActuales();
	const QColor bordeFuerte = bordeFuerteDe(t);
	const QColor bordeSuave = bordeSuaveDe(t);

	clicPuerta_.clear();
	clicOpcion_.clear();
	while (QLayoutItem *it = fila_->takeAt(0)) {
		if (QWidget *w = it->widget()) {
			// SE SACA DEL ARBOL AHORA Y SE DESTRUYE DESPUES.
			//
			// Con solo 'deleteLater()' el widget sigue VIVO, VISIBLE y colgando del padre
			// hasta que el bucle de eventos llegue a la destruccion diferida — que no ocurre
			// en un 'processEvents()' normal. Mientras tanto la tarjeta vieja se queda
			// pintada encima de la nueva en su ultima posicion, y cualquiera que cuente hijos
			// cuenta de mas: dos y hasta tres botones donde la forma dice que hay uno.
			//
			// 'setParent(nullptr)' lo saca del arbol en el acto; 'deleteLater()' sigue
			// haciendo falta porque esto se llama DESDE el filtro de eventos de uno de estos
			// widgets, y borrarlo ahi a secas es destruir el suelo que se esta pisando.
			w->hide();
			w->setParent(nullptr);
			w->deleteLater();
		}
		delete it;
	}

	const Puerta puertas[3] = {Puerta::Video, Puerta::Carpeta, Puerta::Imagen};
	for (int i = 0; i < 3; ++i) {
		const Puerta cual = puertas[i];
		const FichaPuerta f = fichaDe(cual);
		const bool abierta = (cual == abierta_);

		QFrame *caja = new QFrame();
		caja->setFrameShape(QFrame::NoFrame);
		caja->setObjectName(abierta ? "tarjetaAbierta" : "tarjetaCerrada");
		// EL BORDE Y EL FONDO VAN JUNTOS EN LA HOJA DE ESTILO, y el selector lleva el nombre
		// del objeto. Repartidos entre la paleta y la hoja —que es como estaba— se pisan sin
		// avisar (trampa 145); y con el selector a secas 'QFrame { ... }' la regla caeria
		// tambien sobre las lineas de la lista, que son QFrame, y cada una saldria con su
		// propio marco.
		caja->setStyleSheet(QString("QFrame#%1 { border: 1px solid %2; background: %3; }")
		                        .arg(caja->objectName(),
		                             (abierta ? bordeFuerte : bordeSuave).name(),
		                             t.panel.name()));

		QVBoxLayout *v = new QVBoxLayout(caja);
		v->setContentsMargins(26, 26, 26, 26);
		v->setSpacing(17);
		v->addLayout(hazCabecera(caja, f.icono, cual == Puerta::Video, t));
		v->addWidget(hazTexto(caja, f.titulo, f.frase, t));

		if (!abierta) {
			// LA TARJETA CERRADA ES MAS BAJA Y NO LLEVA BOTON. Esto es lo que hace que la
			// pantalla se lea de un vistazo, y una version del boceto ya lo perdio una vez:
			// igualando las tres alturas y dandole boton a cada una, la composicion se aplana
			// y las tres pesan lo mismo. Juan lo dijo asi: "me gustaba c antes".
			//
			// La cuenta sale de la lista, no de un numero escrito a mano. En el boceto ese
			// numero se quedo desfasado dos veces: decia 3 y 2 cuando eran 4 y 3.
			QHBoxLayout *pie = new QHBoxLayout();
			pie->setSpacing(8);
			QLabel *fle = new QLabel(caja);
			fle->setPixmap(dibujaFlecha(13, t.tenue));
			pie->addWidget(fle);
			// SIN '%n'. Qt solo resuelve el plural si hay un traductor cargado, y aqui no lo
			// hay: la etiqueta salia literalmente '4 cosa(s) que puedo hacer'. El singular no
			// se da hoy —la lista mas corta tiene tres— pero se escribe igual, porque el dia
			// que una puerta tenga una sola opcion nadie va a acordarse de volver aqui.
			const int cuantas = f.opciones.size();
			QLabel *cuenta = new QLabel(
			    cuantas == 1 ? tr("1 cosa que puedo hacer")
			                 : tr("%1 cosas que puedo hacer").arg(cuantas), caja);
			cuenta->setObjectName("cuentaOpciones");
			cuenta->setStyleSheet(
			    QString("QLabel { color: %1; font-size: 12.5px; }").arg(t.tenue.name()));
			pie->addWidget(cuenta);
			pie->addStretch(1);
			v->addLayout(pie);

			caja->setCursor(Qt::PointingHandCursor);
			caja->installEventFilter(this);
			clicPuerta_.append({caja, i});
			// Y LAS ETIQUETAS DE DENTRO TAMBIEN. El clic no llega al QFrame si cae encima de
			// un QLabel, y "he pulsado la tarjeta y no pasa nada" es peor que no poder
			// pulsarla. Se caza pulsando el titulo, que es justo donde apunta cualquiera.
			const QList<QWidget *> hijos = caja->findChildren<QWidget *>();
			for (QWidget *w : hijos) {
				w->installEventFilter(this);
				clicPuerta_.append({w, i});
			}
			fila_->addWidget(caja, 1, Qt::AlignTop);
			continue;
		}

		// --- la abierta: la raya, la lista y el boton -------------------------------------
		QFrame *raya = new QFrame(caja);
		raya->setObjectName("rayaTarjeta");
		raya->setFixedHeight(1);
		raya->setStyleSheet(QString("QFrame#rayaTarjeta { background: %1; border: none; }")
		                        .arg(bordeSuave.name()));
		v->addWidget(raya);

		QVBoxLayout *lista = new QVBoxLayout();
		lista->setSpacing(3);
		for (int k = 0; k < f.opciones.size(); ++k) {
			const bool marcada = (k == elegida_);
			QFrame *linea = new QFrame(caja);
			linea->setObjectName(marcada ? "opcionElegida" : "opcion");
			// LA ELEGIDA LLEVA LA BARRA DE 2 PX Y EL FONDO DEL PAPEL; las otras llevan la
			// misma barra en TRANSPARENTE, no ninguna barra. Quitandosela, el texto de las no
			// elegidas se corre 2 px a la izquierda y toda la lista da un salto con cada clic.
			linea->setStyleSheet(
			    marcada ? QString("QFrame#opcionElegida { background: %1; border: none; "
			                      "border-left: 2px solid %2; }")
			                  .arg(t.papel.name(), t.ink.name())
			            : QString("QFrame#opcion { background: transparent; border: none; "
			                      "border-left: 2px solid transparent; }"));
			QVBoxLayout *vl = new QVBoxLayout(linea);
			vl->setContentsMargins(10, 11, 12, 11);
			vl->setSpacing(2);

			QLabel *lt = new QLabel(f.opciones[k].titulo, linea);
			lt->setStyleSheet(QString("QLabel { font-size: 13.5px; %1 }")
			                      .arg(marcada ? "font-weight: 600;" : ""));
			lt->setWordWrap(true);
			vl->addWidget(lt);

			QLabel *ls = new QLabel(f.opciones[k].sub, linea);
			ls->setStyleSheet(
			    QString("QLabel { color: %1; font-size: 12px; }").arg(t.tenue.name()));
			ls->setWordWrap(true);
			vl->addWidget(ls);

			linea->setCursor(Qt::PointingHandCursor);
			linea->installEventFilter(this);
			clicOpcion_.append({linea, k});
			const QList<QWidget *> hijos = linea->findChildren<QWidget *>();
			for (QWidget *w : hijos) {
				w->installEventFilter(this);
				clicOpcion_.append({w, k});
			}
			lista->addWidget(linea);
		}
		v->addLayout(lista);

		QPushButton *b = new QPushButton(f.boton, caja);
		b->setObjectName("botonPuerta");
		b->setMinimumHeight(38);
		b->setCursor(Qt::PointingHandCursor);
		// EL UNICO BOTON MACIZO DE LA PANTALLA. Que las cerradas no tengan ninguno es lo que
		// hace que este signifique algo: sin decirlo a mano, Fusion los pintaria a todos
		// iguales y la jerarquia que la pantalla entera esta montando se pierde en el ultimo
		// centimetro.
		b->setStyleSheet(QString("QPushButton { background: %1; color: %2; border: none; "
		                         "font-weight: 600; font-size: 14px; padding: 11px; }"
		                         "QPushButton:hover { background: %3; }")
		                     .arg(t.ink.name(), t.papel.name(), t.tenue.lighter(150).name()));
		const int modo = f.opciones.value(elegida_, Opcion{QString(), QString(), 0}).modo;
		connect(b, &QPushButton::clicked, this,
		        [this, cual, modo]() { emit puertaElegida(cual, modo); });
		v->addWidget(b);

		fila_->addWidget(caja, 1, Qt::AlignTop);
	}
}

bool PantallaEntrada::eventFilter(QObject *obj, QEvent *e) {
	// Se atiende al SOLTAR y no al pulsar: es lo que hace cualquier boton del sistema, y deja
	// arrepentirse sacando el raton de la tarjeta antes de levantar el dedo.
	if (e->type() == QEvent::MouseButtonRelease) {
		QMouseEvent *m = static_cast<QMouseEvent *>(e);
		if (m->button() == Qt::LeftButton) {
			// Las opciones primero: estan DENTRO de la tarjeta abierta, y si algun dia la
			// tarjeta abierta se hace pulsable, mirar antes por puerta se comeria el clic.
			for (const auto &par : clicOpcion_)
				if (par.first == obj) { eligeOpcion(par.second); return true; }
			for (const auto &par : clicPuerta_)
				if (par.first == obj) { abrePuerta(static_cast<Puerta>(par.second)); return true; }
		}
	}
	return QWidget::eventFilter(obj, e);
}

void PantallaEntrada::abrePuerta(Puerta cual) {
	if (cual == abierta_) return;
	abierta_ = cual;
	// La opcion vuelve a la primera: es la que resuelve el caso comun de esa puerta y es la
	// que hace el boton si nadie toca nada. Arrastrar el numero de la puerta anterior daria
	// "la quinta" de una lista que puede tener tres.
	elegida_ = 0;
	rehazFila();
}

void PantallaEntrada::eligeOpcion(int i) {
	if (i < 0 || i >= cuantasOpciones(abierta_) || i == elegida_) return;
	elegida_ = i;
	rehazFila();
}

PantallaEntrada::PantallaEntrada(QWidget *parent) : QWidget(parent) {
	const PielTokens t = tokensActuales();

	QVBoxLayout *v = new QVBoxLayout(this);
	v->setContentsMargins(34, 30, 34, 16);
	v->setSpacing(0);

	QLabel *titulo = new QLabel(tr("¿Qué tienes delante?"), this);
	titulo->setStyleSheet("QLabel { font-size: 24px; font-weight: 600; }");
	v->addWidget(titulo);
	v->addSpacing(6);

	// EL SUBTITULO CAMBIA CON LA PANTALLA. Decia "Los tres caminos llevan al mismo motor",
	// que describia una pantalla donde las tres puertas hacian lo mismo. Ahora cada una lleva
	// lo suyo dentro, y el subtitulo tiene que decir que hay algo que mirar.
	QLabel *sub = new QLabel(
	    tr("Elige qué tienes y te enseño qué se puede hacer con eso."), this);
	sub->setStyleSheet(QString("QLabel { color: %1; font-size: 14px; }").arg(t.tenue.name()));
	v->addWidget(sub);
	v->addSpacing(22);

	// --- las tres puertas ---------------------------------------------------------------
	//
	// LAS TARJETAS SE ALINEAN ARRIBA Y EL SOBRANTE QUEDA DEBAJO, que es lo que hace el boceto
	// con 'align-items: flex-start' sobre una fila que crece. Estirandolas para llenar el
	// alto, las dos cerradas se hinchan hasta la altura de la abierta y se pierde justo lo
	// que la forma acaba de ganar.
	fila_ = new QHBoxLayout();
	fila_->setSpacing(16);
	rehazFila();
	v->addLayout(fila_, 1);

	// --- la banda de compatibilidad -----------------------------------------------------
	v->addSpacing(26);
	QFrame *raya = new QFrame(this);
	raya->setFrameShape(QFrame::HLine);
	raya->setStyleSheet(QString("QFrame { color: %1; }").arg(t.tenue.darker(160).name()));
	v->addWidget(raya);
	v->addSpacing(16);

	QHBoxLayout *banda = new QHBoxLayout();
	banda->setSpacing(20);
	banda->addWidget(hazColumna(tr("Sony"),       tr("XAVC · XAVC S · RSV cortado"), t), 1);
	banda->addWidget(hazColumna(tr("Cámara"),     tr("iPhone · GoPro · DJI · Canon · MP4"), t), 1);
	banda->addWidget(hazColumna(tr("Vigilancia"), tr("MPEG-TS · AVCHD"), t), 1);
	banda->addWidget(hazColumna(tr("Disco"),      tr("Imagen cruda · tarjeta · exFAT"), t), 1);
	v->addLayout(banda);

	// --- el pie -------------------------------------------------------------------------
	v->addSpacing(18);
	QHBoxLayout *pie = new QHBoxLayout();
	estado_ = new QLabel(this);
	estado_->setObjectName("etiquetaEstado");
	estado_->setStyleSheet(QString("QLabel { color: %1; font-size: 12px; }").arg(t.tenue.name()));
	pie->addWidget(estado_);
	pie->addStretch(1);

	ultimo_ = new QLabel(this);
	ultimo_->setObjectName("etiquetaUltimo");
	ultimo_->setStyleSheet(QString("QLabel { color: %1; font-size: 12px; }").arg(t.tenue.name()));
	pie->addWidget(ultimo_);
	pie->addSpacing(20);

	// EL COLOR DEL ENLACE VA EN EL HTML, no en la hoja de estilo.
	//
	// Qt pinta los <a> del texto enriquecido con QPalette::Link, y aqui Link es el ROJO —
	// que en todo este programa significa DAÑO. Un enlace de navegacion pintado del color
	// del daño es justo la incoherencia que el sistema de color existe para evitar.
	//
	// Y el selector "QLabel a { color: ... }" NO lo arregla: Qt no soporta selectores de
	// descendiente sobre el HTML interno de un QLabel, asi que la regla se acepta sin
	// quejarse y no hace nada. Medido en el retrato: 248,75,75 donde tenia que salir gris
	// claro. Es la misma familia que la trampa 145 — una hoja de estilo y una paleta
	// compitiendo, y ganando la que no se esperaba.
	avanzado_ = new QLabel(QString("<a href=\"#\" style=\"color:%1; text-decoration:none\">%2</a>")
	                           .arg(t.ink.name(), tr("Modo avanzado")), this);
	avanzado_->setObjectName("enlaceAvanzado");
	avanzado_->setTextInteractionFlags(Qt::TextBrowserInteraction);
	connect(avanzado_, &QLabel::linkActivated, this, [this](const QString &) {
		emit modoAvanzado();
	});
	pie->addWidget(avanzado_);
	v->addLayout(pie);

	ponEstado(tr("Listo"), true);
	// Y la etiqueta de "lo ultimo" arranca ESCONDIDA, no solo vacia. Sin esta llamada el
	// QLabel existe visible con texto vacio y el layout le reserva sitio: un hueco que nadie
	// entiende la primera vez que se abre el programa, que es justo cuando no hay nada que
	// enseñar ahi. Lo cazo el banco a la primera.
	ponUltimoTrabajo(QString());
}

void PantallaEntrada::ponUltimoTrabajo(const QString &texto) {
	// Vacio = no se enseña la etiqueta. La primera vez que alguien abre el programa no hay
	// "ultimo trabajo", y un hueco con la palabra "ninguno" es peor que no poner nada.
	ultimo_->setText(texto.isEmpty() ? QString() : tr("Lo último: %1").arg(texto));
	ultimo_->setVisible(!texto.isEmpty());
}

void PantallaEntrada::ponEstado(const QString &texto, bool bien) {
	const PielTokens t = tokensActuales();
	// El punto de color va en el propio texto para no montar un widget solo para siete
	// pixeles. El caracter es el punto medio, que existe en cualquier fuente.
	//
	// Y EL PUNTO DE "TODO BIEN" NO ES VERDE: ES EL GRIS DEL TEXTO SECUNDARIO.
	//
	// Llevaba 'sano' —el gris de "leido bien" del mapa— aclarado un 150 %, y el propio
	// documento de diseno dice de ese token que es FONDO, NUNCA PROTAGONISTA. Sobre papel
	// blanco quedaba en 255 contra 252: invisible. No lo vio ningun banco porque el retrato
	// offscreen sale sin fuentes y ahi no hay nada que mirar; se vio en el retrato con las
	// fuentes de verdad.
	//
	// En esta paleta el rojo es el UNICO acento, asi que "bien" no tiene color propio: lo
	// dice la palabra, no el punto. El punto solo tiene que VERSE, en las dos pieles.
	estado_->setText(QString("<span style='color:%1'>&#9679;</span>&nbsp; %2")
	                     .arg(bien ? t.tenue.name() : t.rojo.name(), texto));
}

void PantallaEntrada::paintEvent(QPaintEvent *) {
	// LA PIEL APLICADA, no la guardada (trampa 120). Preguntar por 'pielGuardada()' aqui
	// daria el ajuste del usuario y no lo que esta puesto, y los dos valores se separan
	// justo despues de cambiar de tema y en cualquier banco.
	QPainter p(this);
	p.fillRect(rect(), tokensActuales().papel);
}
