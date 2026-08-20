#include "VentanaMedio.h"

#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolTip>
#include <QVBoxLayout>

#include "PanelDividido.h"
#include "Piel.h"

namespace {

QString tam(qint64 b) {
	if (b >= 1073741824LL) return QString::number(b / 1073741824.0, 'f', b >= 10737418240LL ? 0 : 1) + " GB";
	if (b >= 1048576) return QString::number(b / 1048576.0, 'f', b >= 10485760 ? 0 : 1) + " MB";
	if (b >= 1024) return QString::number(b / 1024.0, 'f', b >= 10240 ? 0 : 1) + " KB";
	return QString::number(b) + " B";
}

QString hx(qint64 n) {
	return QStringLiteral("0x") + QString::number(n, 16).rightJustified(10, '0');
}

}  // namespace

// --- el mapa --------------------------------------------------------------------------

MapaWidget::MapaWidget(QWidget *parent) : QWidget(parent) {
	setMouseTracking(true);
	setMinimumSize(120, 90);
}

void MapaWidget::ponModelo(MapaModelo *m) {
	modelo_ = m;
	if (m && span_ == 0) {
		base_ = m->desde();
		span_ = m->hasta() - m->desde();
	}
	update();
}

void MapaWidget::ponVista(qint64 base, qint64 span) {
	base_ = base;
	span_ = span;
	update();
}

void MapaWidget::ponColumnas(int n) {
	columnas_ = n < 0 ? 0 : n;
	update();
}

void MapaWidget::geometria(int *cols, int *filas, int *lado) const {
	const int paso = ladoPedido_ + 2;                 // celda + separacion
	const int anchoUtil = qMax(1, width() - 8);
	const int altoUtil = qMax(1, height() - 8);

	int c = columnas_;
	if (c <= 0) c = qMax(1, anchoUtil / paso);        // "ajustar al ancho"
	int f = qMax(1, altoUtil / paso);

	*cols = c;
	*filas = f;
	*lado = ladoPedido_;
}

qint64 MapaWidget::porCelda() const {
	int c = 0, f = 0, l = 0;
	geometria(&c, &f, &l);
	const qint64 n = (qint64)c * f;
	return n > 0 ? span_ / n : 0;
}

void MapaWidget::paintEvent(QPaintEvent *) {
	QPainter p(this);
	const PielTokens t = tokensActuales();
	p.fillRect(rect(), t.papel);
	if (!modelo_ || span_ <= 0) return;

	int cols = 0, filas = 0, lado = 0;
	geometria(&cols, &filas, &lado);
	const int n = cols * filas;
	celdas_ = modelo_->celdas(base_, span_, n);

	const int paso = lado + 2;
	p.setPen(Qt::NoPen);
	for (int i = 0; i < celdas_.size(); i++) {
		const CeldaMapa &c = celdas_[i];
		const int x = 4 + (i % cols) * paso;
		const int y = 4 + (i / cols) * paso;

		QColor fondo = t.sano;
		if (c.todoRoto) fondo = t.rojo;
		else if (c.conVideo) fondo = t.ink;
		if (c.sinDato) {
			// SIN MEDIR no es sano. Se pinta a medio camino entre el papel y el gris de
			// "leido", para que se lea como "aqui no hay dato" y no como "esto esta bien".
			fondo = QColor((t.papel.red() + t.sano.red()) / 2,
			               (t.papel.green() + t.sano.green()) / 2,
			               (t.papel.blue() + t.sano.blue()) / 2);
		}
		p.fillRect(x, y, lado, lado, fondo);

		// LA MUESCA: tamano FIJO, siempre la misma fraccion de la celda, nunca
		// proporcional al dano. Dice "aqui dentro hay algo roto" sin pretender decir
		// cuanto — para eso se entra.
		if (c.algoRoto) {
			const int m = qMax(3, lado * 2 / 5);
			p.fillRect(x + lado - m, y, m, m, t.rojo);
		}
	}
}

int MapaWidget::celdaEn(const QPoint &pt) const {
	int cols = 0, filas = 0, lado = 0;
	geometria(&cols, &filas, &lado);
	const int paso = lado + 2;
	const int cx = (pt.x() - 4) / paso;
	const int cy = (pt.y() - 4) / paso;
	if (cx < 0 || cy < 0 || cx >= cols || cy >= filas) return -1;
	const int i = cy * cols + cx;
	return (i >= 0 && i < celdas_.size()) ? i : -1;
}

void MapaWidget::mousePressEvent(QMouseEvent *e) {
	const int i = celdaEn(e->pos());
	if (i < 0) return;
	emit celdaPulsada(celdas_[i].off, celdas_[i].span);
}

void MapaWidget::mouseMoveEvent(QMouseEvent *e) {
	const int i = celdaEn(e->pos());
	if (i < 0) { QToolTip::hideText(); return; }
	const CeldaMapa &c = celdas_[i];
	QString que;
	if (c.sinDato) que = QStringLiteral("sin medir");
	else if (c.todoRoto) que = QStringLiteral("ILEGIBLE entero");
	else if (c.algoRoto) que = QStringLiteral("hay daño DENTRO — pulsa para entrar");
	else que = c.conVideo ? QStringLiteral("leído · hay vídeo") : QStringLiteral("leído");
	QToolTip::showText(e->globalPosition().toPoint(),
	                   hx(c.off) + "  ·  " + tam(c.span) + "  ·  " + que, this);
}

QSize MapaWidget::minimumSizeHint() const { return QSize(160, 100); }

// --- la ventana -----------------------------------------------------------------------

VentanaMedio::VentanaMedio(QWidget *parent) : QMainWindow(parent) {
	setWindowTitle(tr("Mapa del medio"));

	QWidget *central = new QWidget(this);
	QVBoxLayout *v = new QVBoxLayout(central);
	v->setContentsMargins(8, 8, 8, 8);
	v->setSpacing(6);

	// La barra de atajos existe porque un divisor que nadie arrastra es una funcion que no
	// existe: con estos cinco botones se llega a las cuatro disposiciones sin tener que
	// descubrir que la barra del medio se puede coger.
	QHBoxLayout *barra = new QHBoxLayout();
	barra->setSpacing(6);
	barra->addWidget(new QLabel(tr("Reparto:"), central));
	for (int pct : PanelDividido::atajos()) {
		QPushButton *b = new QPushButton(
		    pct == 0 ? tr("Solo bytes") : pct == 100 ? tr("Solo mapa") : QString::number(pct) + "%",
		    central);
		b->setFlat(false);
		connect(b, &QPushButton::clicked, this, [this, pct]() { ponAtajo(pct); });
		barra->addWidget(b);
	}
	QPushButton *bGira = new QPushButton(tr("Girar el divisor"), central);
	connect(bGira, &QPushButton::clicked, this, &VentanaMedio::gira);
	barra->addWidget(bGira);
	barra->addStretch(1);
	v->addLayout(barra);

	divisor_ = new PanelDividido(QStringLiteral("apariencia/medio"), central);
	mapa_ = new MapaWidget(divisor_);
	bytes_ = new QPlainTextEdit(divisor_);
	bytes_->setReadOnly(true);
	bytes_->setLineWrapMode(QPlainTextEdit::NoWrap);
	bytes_->setPlainText(tr("Pulsa un cuadro del mapa."));
	divisor_->ponPaneles(mapa_, bytes_);
	divisor_->recupera();
	v->addWidget(divisor_, 1);

	pie_ = new QLabel(central);
	pie_->setWordWrap(true);
	v->addWidget(pie_);

	setCentralWidget(central);
	resize(1000, 700);

	mapa_->ponModelo(&modelo_);
	connect(mapa_, &MapaWidget::celdaPulsada, this, &VentanaMedio::miraCelda);
	connect(divisor_, &PanelDividido::disposicionCambio, this, [this]() {
		divisor_->guarda();
		refrescaPie();
	});
	refrescaPie();
}

bool VentanaMedio::abre(const QString &rutaImagen) {
	imagen_ = rutaImagen;
	const QString mapa = rutaImagen + ".mapa.txt";
	const bool ok = modelo_.leeMapa(mapa);
	if (ok) {
		mapa_->ponVista(modelo_.desde(), modelo_.hasta() - modelo_.desde());
		setWindowTitle(tr("Mapa del medio — %1").arg(QFileInfo(rutaImagen).fileName()));
	}
	refrescaPie();
	return ok;
}

void VentanaMedio::ponAtajo(int pct) {
	divisor_->ponReparto(pct);
	divisor_->guarda();
}

void VentanaMedio::gira() {
	divisor_->gira();
	divisor_->guarda();
}

void VentanaMedio::miraCelda(qint64 off, qint64 span) {
	// El fondo del zoom, dicho en vez de disimulado. Por debajo del grano con que se clono
	// el disco, seguir dividiendo daria cuadros creibles y vacios — y bajar de verdad
	// obliga a LEER, que en un medio que ya falla no es gratis. Aqui todavia no se lee:
	// se dice lo que costaria.
	if (modelo_.bajoElGrano(span)) {
		bytes_->setPlainText(
		    tr("%1 · %2\n\n"
		       "AQUÍ SE ACABA LO QUE EL MAPA SABE.\n\n"
		       "El clonado midió en bloques de %3, y este tramo es más pequeño que eso.\n"
		       "Para ver lo que hay dentro habría que LEER el disco, y eso se pide aparte\n"
		       "con el coste delante: en una zona que ya falló, releerla la fuerza.")
		        .arg(hx(off), tam(span), tam(modelo_.grano())));
		return;
	}

	const qint64 malos = modelo_.malosEn(off, off + span);
	QString s;
	s += hx(off) + "  ·  " + tam(span) + "\n";
	s += QString(60, '-') + "\n";
	if (malos <= 0) {
		s += tr("Se leyó entero. Sin daño en este tramo.\n");
	} else if (malos >= span) {
		s += tr("ILEGIBLE ENTERO. El disco no pudo dar ni un byte de aquí.\n");
	} else {
		s += tr("%1 de %2 ilegibles (%3 %).\n"
		        "Hay daño DENTRO pero no entero: por eso el cuadro lleva muesca en vez de\n"
		        "pintarse rojo del todo. Pulsa otra vez para bajar un nivel.\n")
		         .arg(tam(malos), tam(span))
		         .arg(malos * 100.0 / span, 0, 'f', 2);
		// Bajar un nivel: el tramo pulsado pasa a ser toda la vista.
		mapa_->ponVista(off, span);
	}
	bytes_->setPlainText(s);
	refrescaPie();
}

void VentanaMedio::refrescaPie() {
	if (modelo_.vacio()) {
		pie_->setText(tr("Sin mapa de clonado cargado. Se lee de «&lt;imagen&gt;.mapa.txt», "
		                 "que es lo que deja el clonador."));
		return;
	}
	const qint64 cubre = modelo_.hasta() - modelo_.desde();
	pie_->setText(tr("%1 en total  ·  %2 ilegibles en %3 tramos  ·  el mapa mide en bloques "
	                 "de %4  ·  ahora: 1 cuadro = %5  ·  reparto %6 % al mapa")
	                  .arg(tam(cubre), tam(modelo_.bytesMalos()))
	                  .arg(modelo_.tramosMalos())
	                  .arg(tam(modelo_.grano()), tam(mapa_->porCelda()))
	                  .arg(divisor_->reparto()));
}
