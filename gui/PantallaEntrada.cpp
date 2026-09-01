#include "PantallaEntrada.h"

#include <QFrame>
#include <QLabel>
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

// Una puerta: icono, titulo, la frase que describe el PROBLEMA, y el boton.
QWidget *hazPuerta(Icono icono, const QString &titulo, const QString &frase,
                   const QString &boton,
                   bool destacada, const PielTokens &t, QPushButton **botonOut) {
	QFrame *caja = new QFrame();
	caja->setFrameShape(QFrame::NoFrame);
	caja->setAutoFillBackground(true);
	QPalette p = caja->palette();
	p.setColor(QPalette::Window, t.panel);
	caja->setPalette(p);
	// LOS BORDES SON GRISES MEDIOS, no blanco — y SE INVIERTEN CON LA PIEL.
	//
	// Dos cosas aprendidas aqui, en este orden:
	//
	// 1. La primera version usaba 't.ink' (L=0,97) para marcar la caja destacada. Un marco
	//    blanco puro alrededor de una caja casi negra grita mas que lo que hay dentro: se
	//    lleva la mirada al borde en vez de al contenido.
	//
	// 2. Y poner las luminosidades del boceto tal cual —0,42 la destacada, 0,26 el resto—
	//    funcionaba en oscuro y SE INVERTIA EN CLARO. Sobre papel blanco, 0,26 es MAS
	//    oscuro que 0,42, asi que las cajas normales acababan con el borde mas marcado que
	//    la destacada: la jerarquia justo al reves, y solo visible poniendo los dos retratos
	//    uno al lado del otro.
	//
	// "Mas fuerte" no es un numero: es una DIRECCION, alejarse del papel. En la piel oscura
	// eso significa subir de luminosidad y en la clara, bajarla.
	const bool oscura = t.papel.lightness() < t.ink.lightness();
	const QColor bordeFuerte = oscura ? oklchToColor(0.42, 0.0, 0.0) : oklchToColor(0.58, 0.0, 0.0);
	const QColor bordeSuave  = oscura ? oklchToColor(0.26, 0.0, 0.0) : oklchToColor(0.82, 0.0, 0.0);
	caja->setStyleSheet(QString("QFrame { border: 1px solid %1; }")
	                        .arg((destacada ? bordeFuerte : bordeSuave).name()));

	QVBoxLayout *v = new QVBoxLayout(caja);
	v->setContentsMargins(26, 26, 26, 26);
	v->setSpacing(17);

	// EL ICONO Y LA ETIQUETA VAN EN LA MISMA FILA, como en el boceto: el icono a la
	// izquierda y "LO HABITUAL" empujada al extremo derecho. Puestos en filas distintas —que
	// es como estaba— la caja destacada arrancaba dos lineas mas abajo que las otras dos y
	// los titulos dejaban de alinearse.
	QHBoxLayout *arriba = new QHBoxLayout();
	QLabel *ico = new QLabel(caja);
	ico->setPixmap(dibujaIcono(icono, 32, t.ink));
	ico->setStyleSheet("QLabel { border: none; }");
	arriba->addWidget(ico);
	arriba->addStretch(1);

	if (destacada) {
		QLabel *marca = new QLabel(QObject::tr("LO HABITUAL"), caja);
		marca->setStyleSheet(QString("QLabel { background: %1; color: %2; padding: 3px 9px; "
		                             "border: none; font-size: 10px; letter-spacing: 1.2px; }")
		                         .arg(t.ink.name(), t.papel.name()));
		marca->setAlignment(Qt::AlignCenter);
		arriba->addWidget(marca, 0, Qt::AlignTop);
	}
	v->addLayout(arriba);

	// EL TITULO Y LA FRASE VAN JUNTOS, separados 8 px, y ese grupo separado del icono por
	// los 17 del boceto. Sueltos los tres con el mismo hueco, el titulo flotaba a la misma
	// distancia del icono que de su propia frase y la caja perdia la estructura.
	//
	// Y LOS TAMAÑOS VAN EN PIXELES, no en multiplos de la fuente del sistema. Qt arranca en
	// 9 pt —12 px a 96 ppp— asi que "x1,32" daba 16 px donde el boceto pedia 18, y lo mismo
	// en cada texto de la pantalla: todo salia un 15 % mas pequeño, que es de las cosas que
	// se notan enseguida y no se sabe nombrar.
	QWidget *texto = new QWidget(caja);
	texto->setStyleSheet("QWidget { border: none; }");
	QVBoxLayout *vt = new QVBoxLayout(texto);
	vt->setContentsMargins(0, 0, 0, 0);
	vt->setSpacing(8);

	QLabel *tit = new QLabel(titulo, texto);
	tit->setStyleSheet("QLabel { font-size: 18px; font-weight: 600; border: none; }");
	tit->setWordWrap(true);
	vt->addWidget(tit);

	QLabel *des = new QLabel(frase, texto);
	des->setWordWrap(true);
	des->setStyleSheet(QString("QLabel { color: %1; font-size: 13px; border: none; }")
	                       .arg(t.tenue.name()));
	vt->addWidget(des);
	v->addWidget(texto);

	// EL ESTIRAMIENTO VUELVE, ahora que no hace daño. Empuja el boton al fondo, que es lo
	// que hace el boceto y lo que mantiene los tres alineados aunque las frases ocupen
	// distinto numero de lineas.
	//
	// La primera vez hubo que quitarlo porque las cajas crecian sin limite y dejaba 250 px
	// de nada dentro de cada una. Ese era el problema de fondo —las cajas— y no este
	// estiramiento: con las cajas ajustadas a su contenido, aqui solo reparte los pocos
	// pixeles que sobran entre la mas alta y las otras dos.
	v->addStretch(1);

	QPushButton *b = new QPushButton(boton, caja);
	b->setMinimumHeight(38);
	b->setCursor(Qt::PointingHandCursor);
	// Los dos estilos del boceto: el de la puerta habitual es un bloque macizo, y los otros
	// dos llevan solo el marco. Sin decirlo a mano, Fusion los pinta a los tres iguales y la
	// jerarquia que la pantalla entera esta montando se pierde en el ultimo centimetro.
	if (destacada) {
		b->setStyleSheet(QString("QPushButton { background: %1; color: %2; border: none; "
		                         "font-weight: 600; font-size: 14px; padding: 11px; }"
		                         "QPushButton:hover { background: %3; }")
		                     .arg(t.ink.name(), t.papel.name(), t.tenue.lighter(150).name()));
	} else {
		b->setStyleSheet(QString("QPushButton { background: transparent; color: %1; "
		                         "border: 1px solid %2; font-size: 14px; padding: 11px; }"
		                         "QPushButton:hover { border-color: %1; }")
		                     .arg(t.ink.name(), bordeFuerte.name()));
	}
	v->addWidget(b);
	if (botonOut) *botonOut = b;
	return caja;
}

// Una columna de la banda de compatibilidad: el rotulo pequeño y lo que cubre.
//
// Va abajo y discreta porque NO es una decision: es la respuesta a "¿servira para lo mio?",
// que es lo que se pregunta quien llega, y que hoy solo esta contestada en una linea de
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

PantallaEntrada::PantallaEntrada(QWidget *parent) : QWidget(parent) {
	const PielTokens t = tokensActuales();

	QVBoxLayout *v = new QVBoxLayout(this);
	v->setContentsMargins(34, 30, 34, 16);
	v->setSpacing(0);

	QLabel *titulo = new QLabel(tr("¿Qué tienes delante?"), this);
	titulo->setStyleSheet("QLabel { font-size: 24px; font-weight: 600; }");
	v->addWidget(titulo);
	v->addSpacing(6);

	QLabel *sub = new QLabel(
	    tr("Los tres caminos llevan al mismo motor. Cambia por dónde se entra."), this);
	sub->setStyleSheet(QString("QLabel { color: %1; font-size: 14px; }").arg(t.tenue.name()));
	v->addWidget(sub);
	v->addSpacing(22);

	// --- las tres puertas ---------------------------------------------------------------
	QHBoxLayout *fila = new QHBoxLayout();
	fila->setSpacing(16);

	QPushButton *bVideo = nullptr, *bCarpeta = nullptr, *bImagen = nullptr;
	fila->addWidget(hazPuerta(
	    Icono::Video,
	    tr("Un vídeo que no abre"),
	    tr("La grabación se cortó, la batería murió, el reproductor dice que el archivo "
	       "está dañado."),
	    tr("Elegir el vídeo"), true, t, &bVideo), 1);
	fila->addWidget(hazPuerta(
	    Icono::Carpeta,
	    tr("Una tarjeta entera"),
	    tr("Varios clips de la misma cámara. Se reparan en tanda y comparten la referencia."),
	    tr("Elegir la carpeta"), false, t, &bCarpeta), 1);
	fila->addWidget(hazPuerta(
	    Icono::Disco,
	    tr("Un disco que falla"),
	    tr("Se clona primero, se buscan los vídeos dentro, y se dice qué sectores costaron "
	       "cuánto."),
	    tr("Elegir la imagen"), false, t, &bImagen), 1);
	// LAS PUERTAS CRECEN EN PROPORCION, ni sueltas ni con un techo fijo.
	//
	// Sueltas se comian todo el alto y quedaban tres cajas de 600 px con el texto arriba, el
	// boton abajo y medio metro de nada en medio. Con un techo fijo de 320 px pasaba lo
	// contrario: en una ventana grande sobraban cuatro dedos de vacio debajo de la banda.
	// Repartiendo 3 a 1 con el sobrante del final, las puertas ocupan lo que tienen que
	// ocupar en cualquier tamaño de ventana y siempre queda aire, nunca un socavon.
	// LAS PUERTAS CRECEN, como en el boceto — que lleva flex-grow:1 en la fila.
	//
	// Se les habia quitado el crecimiento porque en el retrato se veian 250 px de vacio
	// dentro de cada caja. Eso fue leer mal la evidencia: el retrato usa una ventana mas
	// alta que la real, y el vacio de dentro venia del estiramiento INTERNO, no del externo.
	// Quitando el de fuera, en la pantalla de Juan el contenido se apelotonaba arriba y
	// quedaban 350 px de nada debajo de la banda. Se vio en su captura, no en el retrato.
	v->addLayout(fila, 1);

	connect(bVideo,   &QPushButton::clicked, this, [this]() { emit puertaElegida(Puerta::Video); });
	connect(bCarpeta, &QPushButton::clicked, this, [this]() { emit puertaElegida(Puerta::Carpeta); });
	connect(bImagen,  &QPushButton::clicked, this, [this]() { emit puertaElegida(Puerta::Imagen); });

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
	estado_->setStyleSheet(QString("QLabel { color: %1; font-size: 12px; }").arg(t.tenue.name()));
	pie->addWidget(estado_);
	pie->addStretch(1);

	ultimo_ = new QLabel(this);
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
	estado_->setText(QString("<span style='color:%1'>&#9679;</span>&nbsp; %2")
	                     .arg(bien ? t.sano.lighter(150).name() : t.rojo.name(), texto));
}

void PantallaEntrada::paintEvent(QPaintEvent *) {
	// LA PIEL APLICADA, no la guardada (trampa 120). Preguntar por 'pielGuardada()' aqui
	// daria el ajuste del usuario y no lo que esta puesto, y los dos valores se separan
	// justo despues de cambiar de tema y en cualquier banco.
	QPainter p(this);
	p.fillRect(rect(), tokensActuales().papel);
}
