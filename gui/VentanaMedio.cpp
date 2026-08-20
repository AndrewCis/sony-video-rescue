#include "VentanaMedio.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QTextStream>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QFont>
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

// Volcado hexadecimal con su columna de texto. 12 bytes por linea porque es lo que cabe
// comodo en el panel sin obligar a ensancharlo.
QString volcado(const QByteArray &d, qint64 base) {
	QString s;
	for (int i = 0; i < d.size(); i += 12) {
		QString hexa, texto;
		for (int k = 0; k < 12; k++) {
			if (i + k >= d.size()) { hexa += "   "; continue; }
			const uchar c = (uchar)d[i + k];
			hexa += QString("%1 ").arg(c, 2, 16, QChar('0'));
			texto += (c >= 32 && c < 127) ? QChar(c) : QChar(0xB7);
		}
		s += hx(base + i) + "  " + hexa + " " + texto + "\n";
	}
	return s;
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
	hover_ = -1;
	update();
}

void MapaWidget::ponColumnas(int n) {
	columnas_ = n < 0 ? 0 : n;
	update();
}

void MapaWidget::ponLado(int px) {
	// Un lado por debajo de 4 px no se puede ni ver ni pulsar; por encima de 32 caben tan
	// pocas celdas que el mapa deja de ser un mapa.
	ladoPedido_ = px < 4 ? 4 : (px > 32 ? 32 : px);
	update();
}

void MapaWidget::ponMarcarVideo(bool si) { marcarVideo_ = si; update(); }

void MapaWidget::ponMarcas(const Marcas *ms) { marcas_ = ms; update(); }

void MapaWidget::geometria(int *cols, int *filas, int *lado) const {
	const int paso = ladoPedido_ + 2;
	const int anchoUtil = qMax(1, width() - 8);
	const int altoUtil = qMax(1, height() - 8);
	int c = columnas_;
	if (c <= 0) c = qMax(1, anchoUtil / paso);
	*cols = c;
	*filas = qMax(1, altoUtil / paso);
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
	celdas_ = modelo_->celdas(base_, span_, cols * filas);

	const int paso = lado + 2;
	p.setPen(Qt::NoPen);
	for (int i = 0; i < celdas_.size(); i++) {
		const CeldaMapa &c = celdas_[i];
		const int x = 4 + (i % cols) * paso;
		const int y = 4 + (i / cols) * paso;

		QColor fondo = t.sano;
		if (c.todoRoto) fondo = t.rojo;
		else if (c.conVideo && marcarVideo_) fondo = t.ink;
		if (c.sinDato) {
			// SIN MEDIR no es sano. A medio camino del papel, para que se lea como "aqui
			// no hay dato" y no como "esto esta bien".
			fondo = QColor((t.papel.red() + t.sano.red()) / 2,
			               (t.papel.green() + t.sano.green()) / 2,
			               (t.papel.blue() + t.sano.blue()) / 2);
		}
		p.fillRect(x, y, lado, lado, fondo);

		// LA MUESCA: tamano FIJO. Dice "aqui dentro hay algo roto" sin pretender decir
		// cuanto — para eso se entra.
		if (c.algoRoto) {
			const int m = qMax(3, lado * 2 / 5);
			p.fillRect(x + lado - m, y, m, m, t.rojo);
		}
		// LA MARCA. Va DESPUES de la muesca y del fondo: es lo que el usuario puso a mano,
		// asi que tiene que ganar a todo lo demas. Se pinta el numero encima si cabe; si la
		// celda es diminuta, el marco solo — un numero de 3 px es un borron, no un dato.
		if (marcas_) {
			const int n = marcas_->numeroDe(c.off);
			if (n > 0) {
				p.setPen(QPen(t.rojo, 2));
				p.setBrush(Qt::NoBrush);
				p.drawRect(x - 1, y - 1, lado + 2, lado + 2);
				if (lado >= 9) {
					QFont fu = p.font();
					fu.setPixelSize(qMax(7, lado - 2));
					fu.setBold(true);
					p.setFont(fu);
					p.setPen(fondo == t.sano ? t.ink : t.papel);
					p.drawText(QRect(x, y, lado, lado), Qt::AlignCenter, QString::number(n));
				}
				p.setPen(Qt::NoPen);
			}
		}
		if (i == hover_) {
			p.setPen(QPen(t.rojo, 2));
			p.setBrush(Qt::NoBrush);
			p.drawRect(x - 1, y - 1, lado + 2, lado + 2);
			p.setPen(Qt::NoPen);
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
	if (i != hover_) { hover_ = i; update(); }
	if (i < 0) { QToolTip::hideText(); return; }
	const CeldaMapa &c = celdas_[i];
	QString que;
	if (c.sinDato) que = QObject::tr("sin medir");
	else if (c.todoRoto) que = QObject::tr("ILEGIBLE entero");
	else if (c.algoRoto) que = QObject::tr("hay daño DENTRO — pulsa para entrar");
	else que = c.conVideo ? QObject::tr("leído · hay vídeo") : QObject::tr("leído");
	QToolTip::showText(e->globalPosition().toPoint(),
	                   hx(c.off) + "  ·  " + tam(c.span) + "  ·  " + que, this);
	emit celdaMirada(c.off, c.span);
}

void MapaWidget::leaveEvent(QEvent *) {
	if (hover_ >= 0) { hover_ = -1; update(); }
}

QSize MapaWidget::minimumSizeHint() const { return QSize(160, 100); }

// --- la ventana -----------------------------------------------------------------------

VentanaMedio::VentanaMedio(QWidget *parent) : QMainWindow(parent) {
	setWindowTitle(tr("Mapa del medio"));

	QWidget *central = new QWidget(this);
	QVBoxLayout *v = new QVBoxLayout(central);
	v->setContentsMargins(8, 8, 8, 8);
	v->setSpacing(6);

	// LA MIGA DE PAN. Es la mitad de la funcion del zoom: un zoom del que no se sale deja
	// al usuario perdido dentro de 599 GB sin saber donde esta ni como volver.
	migaLayout_ = new QHBoxLayout();
	migaLayout_->setSpacing(4);
	QVBoxLayout *migaCaja = new QVBoxLayout();
	migaCaja->addLayout(migaLayout_);
	v->addLayout(migaCaja);

	QHBoxLayout *barra = new QHBoxLayout();
	barra->setSpacing(6);
	barra->addWidget(new QLabel(tr("Reparto:"), central));
	for (int pct : PanelDividido::atajos()) {
		QPushButton *b = new QPushButton(
		    pct == 0 ? tr("Solo bytes") : pct == 100 ? tr("Solo mapa") : QString::number(pct) + "%",
		    central);
		connect(b, &QPushButton::clicked, this, [this, pct]() { ponAtajo(pct); });
		barra->addWidget(b);
	}
	QPushButton *bGira = new QPushButton(tr("Girar el divisor"), central);
	connect(bGira, &QPushButton::clicked, this, &VentanaMedio::gira);
	barra->addWidget(bGira);
	barra->addSpacing(18);
	barra->addWidget(new QLabel(tr("Lupa:"), central));
	for (int x : { 1, 2, 3 }) {
		QPushButton *b = new QPushButton(QString("×%1").arg(x), central);
		b->setToolTip(x == 1 ? tr("la zona: qué hay aquí según el mapa")
		                     : x == 2 ? tr("la estructura: ftyp / mdat / moov")
		                              : tr("los bytes: el volcado hexadecimal"));
		connect(b, &QPushButton::clicked, this, [this, x]() { ponAumento(x); });
		barra->addWidget(b);
	}
	barra->addSpacing(18);
	QPushButton *bAp = new QPushButton(tr("Apariencia…"), central);
	connect(bAp, &QPushButton::clicked, this, &VentanaMedio::abreApariencia);
	barra->addWidget(bAp);
	barra->addStretch(1);
	v->addLayout(barra);

	// LA BARRA DEL PLAN. Las marcas no se tiran: se convierten en "que merece la pena
	// releer de este disco", que es lo que '-recovery-plan' ya calcula en consola. Este es
	// el unico punto de toda la interfaz nueva que se enchufa con motor que ya existe.
	QHBoxLayout *barraPlan = new QHBoxLayout();
	barraPlan->setSpacing(6);
	planLabel_ = new QLabel(central);
	planLabel_->setWordWrap(true);
	barraPlan->addWidget(planLabel_, 1);
	btnExporta_ = new QPushButton(tr("Exportar el plan…"), central);
	connect(btnExporta_, &QPushButton::clicked, this, &VentanaMedio::exportaPlan);
	barraPlan->addWidget(btnExporta_);
	btnLimpia_ = new QPushButton(tr("Quitar las marcas"), central);
	connect(btnLimpia_, &QPushButton::clicked, this, &VentanaMedio::limpiaMarcas);
	barraPlan->addWidget(btnLimpia_);
	v->addLayout(barraPlan);

	divisor_ = new PanelDividido(QStringLiteral("apariencia/medio"), central);
	mapa_ = new MapaWidget(divisor_);

	QWidget *derecha = new QWidget(divisor_);
	QVBoxLayout *dv = new QVBoxLayout(derecha);
	dv->setContentsMargins(0, 0, 0, 0);
	dv->setSpacing(4);
	tituloLupa_ = new QLabel(derecha);
	dv->addWidget(tituloLupa_);
	panel_ = new QPlainTextEdit(derecha);
	panel_->setReadOnly(true);
	panel_->setLineWrapMode(QPlainTextEdit::NoWrap);
	panel_->setPlainText(tr("Pasa por encima del mapa, o pulsa un cuadro para bajar un nivel."));
	dv->addWidget(panel_, 1);

	divisor_->ponPaneles(mapa_, derecha);
	divisor_->recupera();
	v->addWidget(divisor_, 1);

	pie_ = new QLabel(central);
	pie_->setWordWrap(true);
	v->addWidget(pie_);

	setCentralWidget(central);
	resize(1060, 720);

	mapa_->ponModelo(&modelo_);
	mapa_->ponMarcas(&marcas_);
	ajustes_ = AjustesApariencia::lee();
	aplicaAjustes();
	connect(mapa_, &MapaWidget::celdaPulsada, this, &VentanaMedio::pulsaCelda);
	connect(mapa_, &MapaWidget::celdaMirada, this, &VentanaMedio::miraCelda);
	connect(divisor_, &PanelDividido::disposicionCambio, this, [this]() {
		divisor_->guarda();
		refrescaPie();
	});
	refrescaMiga();
	refrescaPie();
	refrescaLupa();
}

bool VentanaMedio::abre(const QString &rutaImagen) {
	imagen_ = rutaImagen;
	const bool ok = modelo_.leeMapa(rutaImagen + ".mapa.txt");
	if (ok) {
		ruta_.arranca(modelo_.desde(), modelo_.hasta() - modelo_.desde());
		mapa_->ponVista(ruta_.actual().base, ruta_.actual().span);
		setWindowTitle(tr("Mapa del medio — %1").arg(QFileInfo(rutaImagen).fileName()));
	}
	refrescaMiga();
	refrescaPie();
	return ok;
}

void VentanaMedio::ponAtajo(int pct) { divisor_->ponReparto(pct); divisor_->guarda(); }
void VentanaMedio::gira() { divisor_->gira(); divisor_->guarda(); }

void VentanaMedio::ponAumento(int x) {
	aumento_ = x;
	refrescaLupa();
}

void VentanaMedio::vaA(int nivel) {
	ruta_.vuelveA(nivel);
	mapa_->ponVista(ruta_.actual().base, ruta_.actual().span);
	refrescaMiga();
	refrescaPie();
}

void VentanaMedio::pulsaCelda(qint64 off, qint64 span) {
	// CON CONTROL, la celda se MARCA en vez de bajar. Dos gestos distintos para dos
	// intenciones distintas: "meterme aqui" y "acuerdate de esto". Mezclarlos —marcar al
	// bajar— llenaria el mapa de numeros que nadie pidio.
	if (QApplication::keyboardModifiers() & Qt::ControlModifier) {
		marcas_.alterna(off, span);
		mapa_->update();
		refrescaPie();
		return;
	}
	// EL FONDO DEL ZOOM. Por debajo del grano con que se clono, el mapa no sabe mas y
	// seguir dividiendo daria cuadros creibles y vacios. Bajar de verdad obliga a LEER el
	// disco, y eso se pide.
	if (modelo_.bajoElGrano(span)) {
		if (!permiteLeer(off, span)) return;
		lupaOff_ = off;
		lupaSpan_ = span;
		aumento_ = 3;
		refrescaLupa();
		return;
	}
	if (!ruta_.baja(off, span)) return;
	mapa_->ponVista(off, span);
	lupaOff_ = off;
	lupaSpan_ = span;
	refrescaMiga();
	refrescaPie();
	refrescaLupa();
}

void VentanaMedio::miraCelda(qint64 off, qint64 span) {
	// Pasar por encima NUNCA lee del disco. Solo el aumento x1 —que sale del mapa, que ya
	// esta en memoria— se refresca solo; los otros dos esperan a que se pulse. Leer al
	// pasar el raton por un mapa de un disco moribundo seria justo lo contrario de pedir
	// permiso.
	lupaOff_ = off;
	lupaSpan_ = span;
	if (aumento_ == 1) refrescaLupa();
}

QByteArray VentanaMedio::lee(qint64 off, int cuanto) {
	QFile f(imagen_);
	if (!f.open(QIODevice::ReadOnly)) return QByteArray();
	if (!f.seek(off)) { f.close(); return QByteArray(); }
	const QByteArray d = f.read(cuanto);
	f.close();
	return d;
}

bool VentanaMedio::permiteLeer(qint64 off, qint64 span) {
	const CosteLectura c = calculaCoste(modelo_, off, span);
	if (sinPreguntarSanas_ && !c.zonaRota) return true;

	QDialog d(this);
	d.setWindowTitle(tr("Leer del disco"));
	QVBoxLayout *v = new QVBoxLayout(&d);

	QLabel *que = new QLabel(&d);
	que->setWordWrap(true);
	que->setText(c.zonaRota
	    ? tr("<b>Esta zona YA FALLÓ al clonar.</b><br><br>Releerla obliga al disco a "
	         "reintentar sobre los sectores que no pudo dar, y eso es lo que más lo "
	         "desgasta.")
	    : tr("El mapa no llega a este detalle. Se leería directamente de la imagen; "
	         "esta zona se clonó sin problemas."));
	v->addWidget(que);

	// LAS TRES CIFRAS, y no solo el tamano. Los mismos bytes cuestan milisegundos en una
	// zona sana y minutos en una rota: ensenar solo el tamano las haria parecer iguales, y
	// entonces el aviso no serviria para decidir nada.
	QLabel *cifras = new QLabel(&d);
	cifras->setTextFormat(Qt::RichText);
	cifras->setText(tr("<table cellpadding='3'>"
	                   "<tr><td>tamaño</td><td><b>%1</b></td></tr>"
	                   "<tr><td>tarda</td><td><b>%2</b></td></tr>"
	                   "<tr><td>el disco</td><td><b>%3</b></td></tr>"
	                   "<tr><td colspan='2'><small>%4</small></td></tr>"
	                   "</table>")
	                    .arg(tam(c.bytes), textoTiempo(c), textoRiesgo(c),
	                         tr("El tiempo es una estimación: cada bloque que el disco no "
	                            "puede dar cuesta unos segundos de reintentos.")));
	v->addWidget(cifras);

	QCheckBox *recordar = new QCheckBox(tr("No volver a preguntar en zonas sanas"), &d);
	recordar->setChecked(sinPreguntarSanas_);
	// La casilla vale SOLO para zonas sanas, y por eso se desactiva justo cuando se esta
	// mirando una rota: ahi marcarla no cambiaria nada y prometeria lo contrario.
	if (c.zonaRota) {
		recordar->setEnabled(false);
		recordar->setToolTip(tr("Las zonas que ya fallaron preguntan siempre."));
	}
	v->addWidget(recordar);

	QDialogButtonBox *bb = new QDialogButtonBox(&d);
	QPushButton *si = bb->addButton(tr("Leer"), QDialogButtonBox::AcceptRole);
	bb->addButton(tr("No"), QDialogButtonBox::RejectRole);
	// El boton por defecto es NO cuando la zona esta rota: pulsar Intro sin leer no puede
	// acabar forzando el disco.
	si->setDefault(!c.zonaRota);
	connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	v->addWidget(bb);

	if (d.exec() != QDialog::Accepted) return false;
	if (recordar->isEnabled() && recordar->isChecked()) sinPreguntarSanas_ = true;
	return true;
}

void VentanaMedio::refrescaLupa() {
	const QString titulo = aumento_ == 1 ? tr("Lupa ×1 · la zona")
	                     : aumento_ == 2 ? tr("Lupa ×2 · la estructura")
	                                     : tr("Lupa ×3 · los bytes");
	tituloLupa_->setText(titulo);

	if (lupaOff_ < 0 || modelo_.vacio()) {
		panel_->setPlainText(tr("Pasa por encima del mapa, o pulsa un cuadro para bajar un nivel."));
		return;
	}

	const qint64 malos = modelo_.malosEn(lupaOff_, lupaOff_ + lupaSpan_);
	QString s = hx(lupaOff_) + "  ·  " + tam(lupaSpan_) + "\n" + QString(58, '-') + "\n";

	// x1 SALE DEL MAPA, que ya esta en memoria: es gratis y por eso se refresca al pasar
	// el raton. Los otros dos leen del disco y esperan a que se pulse.
	if (aumento_ == 1) {
		if (malos <= 0) s += tr("Se leyó entero. Sin daño en este tramo.\n");
		else if (malos >= lupaSpan_) s += tr("ILEGIBLE ENTERO. El disco no pudo dar ni un byte de aquí.\n");
		else s += tr("%1 de %2 ilegibles (%3 %).\nHay daño DENTRO pero no entero: por eso el cuadro\n"
		             "lleva muesca en vez de pintarse rojo del todo.\n")
		              .arg(tam(malos), tam(lupaSpan_)).arg(malos * 100.0 / lupaSpan_, 0, 'f', 2);
		if (modelo_.bajoElGrano(lupaSpan_))
			s += tr("\nAQUÍ SE ACABA LO QUE EL MAPA SABE (midió en bloques de %1).\n"
			        "Para ver lo que hay dentro hay que leer el disco: pulsa el cuadro.\n")
			         .arg(tam(modelo_.grano()));
		panel_->setPlainText(s);
		return;
	}

	if (imagen_.isEmpty()) { panel_->setPlainText(s + tr("Sin imagen abierta.\n")); return; }

	const int cuanto = aumento_ == 2 ? 4096 : 288;
	const QByteArray d = lee(lupaOff_, cuanto);
	if (d.isEmpty()) {
		// Que no se pueda leer NO es un error de la herramienta: es un dato. Un tramo que
		// el disco no da es exactamente lo que el mapa decia.
		s += tr("No se pudo leer nada de aquí.\n"
		        "Eso concuerda con el mapa si esta zona estaba marcada como ilegible.\n");
		panel_->setPlainText(s);
		return;
	}

	if (aumento_ == 2) {
		// La estructura: se buscan las cajas de ISO-BMFF. Es lo que convierte "aqui hay
		// bytes" en "aqui empieza un video".
		static const char *cajas[] = { "ftyp", "moov", "mdat", "wide", "free", "mvhd", "trak" };
		QStringList vistas;
		for (const char *c : cajas) {
			const int at = d.indexOf(c);
			if (at >= 4) vistas << QString("%1 en %2").arg(c, hx(lupaOff_ + at - 4));
		}
		if (vistas.isEmpty()) {
			int ceros = 0;
			for (char c : d) if (c == 0) ceros++;
			s += (ceros * 4 > d.size() * 3)
			         ? tr("Casi todo ceros (%1 %). O es relleno, o es lo que el disco no pudo dar.\n")
			               .arg(ceros * 100.0 / d.size(), 0, 'f', 0)
			         : tr("Sin estructura reconocible. Bytes sueltos, no el principio de un vídeo.\n");
		} else {
			s += tr("Estructura encontrada:\n  ") + vistas.join("\n  ") + "\n";
		}
		panel_->setPlainText(s);
		return;
	}

	s += volcado(d, lupaOff_);
	panel_->setPlainText(s);
}


// --- las marcas y los ajustes ---------------------------------------------------------

void VentanaMedio::aplicaAjustes() {
	mapa_->ponColumnas(ajustes_.columnas);
	mapa_->ponLado(ajustes_.ladoCelda);
	mapa_->ponMarcarVideo(ajustes_.marcarVideo);
	marcas_.ponMaximo(ajustes_.maxMarcas);
	marcas_.ponDescartarLaVieja(ajustes_.descartarLaVieja);
	aumento_ = ajustes_.aumento;
	if (planLabel_) planLabel_->setVisible(ajustes_.mostrarPlan);
	if (btnExporta_) btnExporta_->setVisible(ajustes_.mostrarPlan);
	if (btnLimpia_) btnLimpia_->setVisible(ajustes_.mostrarPlan);
	refrescaPie();
	refrescaLupa();
}

void VentanaMedio::abreApariencia() {
	DialogoApariencia d(ajustes_, this);
	if (d.exec() != QDialog::Accepted) return;
	ajustes_ = d.ajustes();
	ajustes_.guarda();
	// La piel se aplica a TODA la aplicacion, no solo a esta ventana: si solo se tinera
	// esta, la principal se quedaria con la anterior y pareceria que el tema se aplico a
	// medias.
	if (qApp) aplicaPiel(*qApp, ajustes_.piel);
	for (QWidget *w : QApplication::topLevelWidgets()) {
		w->update();
		for (QWidget *h : w->findChildren<QWidget *>()) h->update();
	}
	aplicaAjustes();
}

void VentanaMedio::limpiaMarcas() {
	marcas_.limpia();
	mapa_->update();
	refrescaPie();
}

void VentanaMedio::exportaPlan() {
	if (modelo_.vacio()) return;
	const PlanRelectura p = marcas_.plan(modelo_);
	if (!p.hayAlgo()) {
		QMessageBox::information(this, tr("Nada que releer"),
		    tr("Ninguna de las marcas cae sobre una zona ilegible.\n\n"
		       "Una marca sobre una zona sana es un recordatorio, no trabajo pendiente: "
		       "meterla en el plan inflaría la cifra con sitios que ya se leyeron bien."));
		return;
	}
	const QString destino = QFileDialog::getSaveFileName(
	    this, tr("Guardar el plan de relectura"),
	    (imagen_.isEmpty() ? QString("plan") : imagen_) + ".plan.txt",
	    tr("Texto (*.txt);;Todos los archivos (*.*)"));
	if (destino.isEmpty()) return;
	QFile f(destino);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
		QMessageBox::warning(this, tr("No se pudo escribir"), destino);
		return;
	}
	QTextStream o(&f);
	o << marcas_.planComoTexto(modelo_, imagen_);
	f.close();
	QMessageBox::information(this, tr("Plan guardado"),
	    tr("%1\n\nLleva los offsets y los tamaños en crudo, que es lo que hace falta para "
	       "volver a leer esas zonas — no un resumen del que luego no se pueda hacer nada.")
	        .arg(destino));
}

void VentanaMedio::refrescaMiga() {
	for (QPushButton *b : migaBotones_) { migaLayout_->removeWidget(b); b->deleteLater(); }
	migaBotones_.clear();
	if (modelo_.vacio()) return;

	const QVector<PasoRuta> &pila = ruta_.pila();
	for (int i = 0; i < pila.size(); i++) {
		const QString txt = i == 0 ? tr("TODO · %1").arg(tam(pila[i].span))
		                           : tam(pila[i].span) + " · " + hx(pila[i].base);
		QPushButton *b = new QPushButton(txt, this);
		b->setCheckable(true);
		b->setChecked(i == pila.size() - 1);
		connect(b, &QPushButton::clicked, this, [this, i]() { vaA(i); });
		migaLayout_->addWidget(b);
		migaBotones_.push_back(b);
	}
	migaLayout_->addStretch(1);
}

void VentanaMedio::refrescaPie() {
	if (modelo_.vacio()) {
		pie_->setText(tr("Sin mapa de clonado cargado. Se lee de «<imagen>.mapa.txt», "
		                 "que es lo que deja el clonador."));
		return;
	}
	const qint64 porCelda = mapa_->porCelda();
	QString s = tr("%1 en total  ·  %2 ilegibles en %3 tramos  ·  el mapa mide en bloques de %4"
	               "  ·  ahora 1 cuadro = %5  ·  nivel %6  ·  reparto %7 %")
	                .arg(tam(modelo_.hasta() - modelo_.desde()), tam(modelo_.bytesMalos()))
	                .arg(modelo_.tramosMalos())
	                .arg(tam(modelo_.grano()), tam(porCelda))
	                .arg(ruta_.nivel())
	                .arg(divisor_->reparto());
	if (modelo_.bajoElGrano(porCelda))
		s += tr("  ·  ⚠ por debajo del grano: pulsar un cuadro pide leer el disco");
	pie_->setText(s);

	// El plan. Solo cuenta lo que cae sobre zona ILEGIBLE: una marca sobre zona sana es un
	// recordatorio, no trabajo pendiente, y meterla inflaria la cifra por la que alguien
	// decide si merece la pena volver a conectar un disco moribundo.
	if (planLabel_) {
		const PlanRelectura p = marcas_.plan(modelo_);
		if (marcas_.cuantas() == 0)
			planLabel_->setText(tr("Sin marcas. Ctrl+clic en un cuadro para fijar una."));
		else if (!p.hayAlgo())
			planLabel_->setText(tr("%1 marca(s), ninguna sobre zona ilegible: nada que releer.")
			                        .arg(marcas_.cuantas()));
		else
			planLabel_->setText(tr("<b>%1 por releer</b> en %2 zona(s) — desbloquean %3 clip(s).")
			                        .arg(tam(p.bytes)).arg(p.zonas).arg(p.clips));
	}
}
