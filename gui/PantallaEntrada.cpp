#include "PantallaEntrada.h"

#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include "Piel.h"

namespace {

// Una puerta: icono, titulo, la frase que describe el PROBLEMA, y el boton.
//
// El icono se dibuja a mano en un QLabel con un pixmap y no se usa un emoji ni una fuente de
// iconos: un emoji se pinta con los colores del sistema y se ve distinto en cada maquina,
// que es justo lo que no puede pasar en una pantalla que se acaba de arreglar por un
// problema de color.
QWidget *hazPuerta(const QString &titulo, const QString &frase, const QString &boton,
                   bool destacada, const PielTokens &t, QPushButton **botonOut) {
	QFrame *caja = new QFrame();
	caja->setFrameShape(QFrame::NoFrame);
	caja->setAutoFillBackground(true);
	QPalette p = caja->palette();
	p.setColor(QPalette::Window, t.panel);
	caja->setPalette(p);
	caja->setStyleSheet(QString("QFrame { border: 1px solid %1; }")
	                        .arg(destacada ? t.ink.name() : t.tenue.darker(160).name()));

	QVBoxLayout *v = new QVBoxLayout(caja);
	v->setContentsMargins(24, 24, 24, 24);
	v->setSpacing(15);

	if (destacada) {
		QLabel *marca = new QLabel(QObject::tr("LO HABITUAL"), caja);
		marca->setStyleSheet(QString("QLabel { background: %1; color: %2; padding: 3px 9px; "
		                             "border: none; font-size: 10px; letter-spacing: 1px; }")
		                         .arg(t.ink.name(), t.papel.name()));
		marca->setAlignment(Qt::AlignCenter);
		QHBoxLayout *h = new QHBoxLayout();
		h->addWidget(marca);
		h->addStretch(1);
		v->addLayout(h);
	}

	QLabel *tit = new QLabel(titulo, caja);
	QFont ft = tit->font();
	ft.setPointSizeF(ft.pointSizeF() * 1.32);
	ft.setBold(true);
	tit->setFont(ft);
	tit->setStyleSheet("QLabel { border: none; }");
	tit->setWordWrap(true);
	v->addWidget(tit);

	QLabel *des = new QLabel(frase, caja);
	des->setWordWrap(true);
	des->setStyleSheet(QString("QLabel { color: %1; border: none; }").arg(t.tenue.name()));
	v->addWidget(des);

	// SIN estiramiento entre el texto y el boton. Empujarlo al fondo alineaba los tres
	// botones —que estaba bien— a costa de dejar 250 px de nada dentro de cada caja. Pegado
	// al texto, las tres cajas miden lo que mide su contenido y siguen alineadas, porque en
	// una fila horizontal Qt las iguala al mas alto.
	v->addSpacing(6);

	QPushButton *b = new QPushButton(boton, caja);
	b->setMinimumHeight(36);
	b->setCursor(Qt::PointingHandCursor);
	if (destacada) {
		b->setStyleSheet(QString("QPushButton { background: %1; color: %2; border: none; "
		                         "font-weight: bold; } QPushButton:hover { background: %3; }")
		                     .arg(t.ink.name(), t.papel.name(), t.tenue.lighter(140).name()));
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
	r->setStyleSheet(QString("QLabel { color: %1; font-size: 10px; letter-spacing: 1.2px; }")
	                     .arg(t.tenue.name()));
	v->addWidget(r);

	QLabel *l = new QLabel(lista, w);
	l->setStyleSheet(QString("QLabel { color: %1; }").arg(t.tenue.name()));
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
	QFont ft = titulo->font();
	ft.setPointSizeF(ft.pointSizeF() * 1.9);
	ft.setBold(true);
	titulo->setFont(ft);
	v->addWidget(titulo);

	QLabel *sub = new QLabel(
	    tr("Los tres caminos llevan al mismo motor. Cambia por dónde se entra."), this);
	sub->setStyleSheet(QString("QLabel { color: %1; }").arg(t.tenue.name()));
	v->addWidget(sub);
	v->addSpacing(22);

	// --- las tres puertas ---------------------------------------------------------------
	QHBoxLayout *fila = new QHBoxLayout();
	fila->setSpacing(16);

	QPushButton *bVideo = nullptr, *bCarpeta = nullptr, *bImagen = nullptr;
	fila->addWidget(hazPuerta(
	    tr("Un vídeo que no abre"),
	    tr("La grabación se cortó, la batería murió, el reproductor dice que el archivo "
	       "está dañado."),
	    tr("Elegir el vídeo"), true, t, &bVideo), 1);
	fila->addWidget(hazPuerta(
	    tr("Una tarjeta entera"),
	    tr("Varios clips de la misma cámara. Se reparan en tanda y comparten la referencia."),
	    tr("Elegir la carpeta"), false, t, &bCarpeta), 1);
	fila->addWidget(hazPuerta(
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
	v->addLayout(fila);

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
	// Y el sobrante AQUI, no entre las puertas y la banda: puesto en medio partia en dos lo
	// que se lee como un bloque.
	v->addStretch(1);

	// --- el pie -------------------------------------------------------------------------
	v->addSpacing(18);
	QHBoxLayout *pie = new QHBoxLayout();
	estado_ = new QLabel(this);
	estado_->setStyleSheet(QString("QLabel { color: %1; }").arg(t.tenue.name()));
	pie->addWidget(estado_);
	pie->addStretch(1);

	ultimo_ = new QLabel(this);
	ultimo_->setStyleSheet(QString("QLabel { color: %1; }").arg(t.tenue.name()));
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
