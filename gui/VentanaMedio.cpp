#include "VentanaMedio.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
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

		// EL ORDEN IMPORTA, y estaba al reves: EL DANO CONFIRMADO GANA.
		//
		// Antes 'sinDato' se pintaba encima de todo, asi que una celda con el 45 % ILEGIBLE
		// medido y el 55 % sin medir salia entera como "sin medir", escondiendo informacion
		// dura detras de la falta de informacion. El dano medido es un hecho; que ademas
		// falte medir parte de la celda es otro hecho, y caben los dos.
		const QColor grisSinDato((t.papel.red() + t.sano.red()) / 2,
		                         (t.papel.green() + t.sano.green()) / 2,
		                         (t.papel.blue() + t.sano.blue()) / 2);
		QColor fondo = t.sano;
		if (c.todoRoto) fondo = t.rojo;
		else if (c.conVideo && marcarVideo_) fondo = t.ink;
		else if (c.sinDato && !c.algoRoto) fondo = grisSinDato;
		p.fillRect(x, y, lado, lado, fondo);

		// Y cuando falta medir en una celda que ADEMAS tiene dano confirmado, se dice con
		// una franja abajo en vez de tapar el dano. Dos hechos, dos senales.
		if (c.sinDato && (c.algoRoto || c.todoRoto)) {
			const int h = qMax(2, lado / 4);
			p.fillRect(x, y + lado - h, lado, h, grisSinDato);
		}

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
				const int n = marcas_->numeroDe(c.off, c.span);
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
	// EL TEXTO TIENE QUE DECIR LO MISMO QUE EL DIBUJO, y decia otra cosa: preguntando
	// primero por 'sinDato', una celda con dano CONFIRMADO dentro salia rotulada "sin
	// medir". Ahora el dano manda —igual que en el pintado— y lo de sin medir se anade,
	// porque son dos hechos y los dos importan: uno dice "aqui se perdio", el otro "y de
	// esta parte no se sabe nada".
	QString que;
	if (c.todoRoto) que = QObject::tr("ILEGIBLE entero");
	else if (c.algoRoto) que = QObject::tr("hay daño DENTRO — pulsa para entrar");
	else if (c.sinDato) que = QObject::tr("sin medir");
	else que = c.conVideo ? QObject::tr("leído · hay vídeo") : QObject::tr("leído");
	if (c.sinDato && (c.algoRoto || c.todoRoto))
		que += QObject::tr(" · y %1 sin medir").arg(tam(c.bytesSinMedir));
	QToolTip::showText(e->globalPosition().toPoint(),
	                   hx(c.off) + "  ·  " + tam(c.span) + "  ·  " + que, this);
	emit celdaMirada(c.off, c.span);
}

void MapaWidget::resizeEvent(QResizeEvent *e) {
	QWidget::resizeEvent(e);
	// EL PIE MIENTE SI NADIE LO REFRESCA. Dice cuanto vale CADA CUADRO, y eso depende de
	// cuantos caben, o sea del tamano del panel. Al arrastrar el divisor o estirar la
	// ventana el numero de cuadros cambia y el pie se quedaba con la cifra vieja: "2,3 GB
	// por cuadro" sobre un mapa que ya iba a 18,2. Una escala equivocada es peor que no
	// poner escala.
	emit geometriaCambio();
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
	etiqLupa_ = new QLabel(tr("Lupa:"), central);
	barra->addWidget(etiqLupa_);
	for (int x : { 1, 2, 3 }) {
		QPushButton *b = new QPushButton(QString("×%1").arg(x), central);
		botonesLupa_.push_back(b);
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
	connect(mapa_, &MapaWidget::geometriaCambio, this, &VentanaMedio::refrescaPie);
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
	// LAS MARCAS SON DE UNA IMAGEN, NO DE LA VENTANA. Abrir otra y quedarse con las de la
	// anterior deja numeros apuntando a offsets de otro disco, y el plan de relectura —que
	// es lo que de verdad se manda a releer— saldria con zonas que aqui no existen.
	marcas_.limpia();
	lupaOff_ = -1;
	lupaSpan_ = 0;
	const bool ok = modelo_.leeMapa(rutaImagen + ".mapa.txt");
	// El censo de clips, si esta al lado. Sin esto el plan decia SIEMPRE "desbloquean 0
	// clips" —no porque no hubiera ninguno, sino porque nadie se lo habia contado—, y un 0
	// que en realidad significa "no lo se" es peor que no poner la cifra.
	if (ok) cargaCenso(rutaImagen);
	if (ok) {
		ruta_.arranca(modelo_.desde(), modelo_.hasta() - modelo_.desde());
		mapa_->ponVista(ruta_.actual().base, ruta_.actual().span);
		setWindowTitle(tr("Mapa del medio — %1").arg(QFileInfo(rutaImagen).fileName()));
	}
	refrescaMiga();
	refrescaPie();
	refrescaLupa();
	return ok;
}

void VentanaMedio::cargaCenso(const QString &rutaImagen) {
	// El censo que deja '-mp4-carve': un clip por linea con su offset y su tamano. Es el
	// unico sitio de toda la interfaz nueva donde el mapa deja de ser "bytes rotos" y pasa
	// a ser "estos VIDEOS", que es la cifra por la que se decide si merece la pena releer.
	QFile f(rutaImagen + ".mp4map.json");
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
	const QByteArray raw = f.readAll();
	f.close();

	QJsonParseError err{};
	const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
	if (err.error != QJsonParseError::NoError) return;

	QVector<TramoClip> clips;
	const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value("clips").toArray();
	for (const QJsonValue &v : arr) {
		const QJsonObject o = v.toObject();
		const qint64 off = (qint64)o.value("off").toDouble(o.value("offset").toDouble(-1));
		const qint64 span = (qint64)o.value("span").toDouble(o.value("size").toDouble(-1));
		// Un clip sin sitio o sin tamano no es un clip: meterlo inflaria la cuenta de
		// "clips que desbloquea" con entradas que no se pueden ni localizar.
		if (off < 0 || span <= 0) continue;
		TramoClip c;
		c.beg = off;
		c.end = off + span;
		clips.push_back(c);
	}
	modelo_.ponClips(clips);
}

void VentanaMedio::ponAtajo(int pct) { divisor_->ponReparto(pct); divisor_->guarda(); }
void VentanaMedio::gira() { divisor_->gira(); divisor_->guarda(); }

void VentanaMedio::ponAumento(int x) {
	aumento_ = x;
	// POR GESTO: pulsar x2 o x3 ES pedir que se lea, asi que aqui si puede salir el
	// dialogo de permiso. Un refresco cualquiera no.
	refrescaLupa(true);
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
		refrescaLupa(true);   // el permiso ya se pidio justo arriba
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

QByteArray VentanaMedio::lee(qint64 off, int cuanto, bool *seAbrio) {
	if (seAbrio) *seAbrio = false;
	QFile f(imagen_);
	if (!f.open(QIODevice::ReadOnly)) return QByteArray();
	if (seAbrio) *seAbrio = true;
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

void VentanaMedio::refrescaLupa(bool porGesto) {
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
	const qint64 sinMedir = modelo_.sinMedirEn(lupaOff_, lupaOff_ + lupaSpan_);

	if (aumento_ == 1) {
		// "SE LEYO ENTERO" ES UNA AFIRMACION, y no se puede hacer sobre territorio que el
		// mapa no cubre. Cero bytes malos sobre un tramo del que no se midio nada no es
		// "sano": es "no se sabe", y decir lo primero es justo la clase de tranquilidad
		// falsa que hace que nadie vuelva a mirar ahi.
		if (sinMedir >= lupaSpan_)
			s += tr("SIN MEDIR. El mapa de clonado no cubre este tramo:\n"
			        "no se sabe si se leyó bien o si no se intentó siquiera.\n");
		else if (malos <= 0 && sinMedir > 0)
			s += tr("Sin daño en lo que se midió, pero %1 de %2 quedaron SIN MEDIR.\n"
			        "No es lo mismo que estar sano.\n").arg(tam(sinMedir), tam(lupaSpan_));
		else if (malos <= 0) s += tr("Se leyó entero. Sin daño en este tramo.\n");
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

	// ESTA ERA LA PUERTA DE ATRAS AL PERMISO.
	//
	// El documento dice que ninguna lectura del disco ocurre sin pedirla, y el permiso
	// estaba puesto en un solo sitio: al bajar por debajo del grano. Pero cambiar el
	// aumento a x2 o x3 con la barra —o pasar el raton estando ya en x3— tambien lee, y
	// ese camino no preguntaba nada. Sobre un disco moribundo eso no es un detalle: cada
	// reintento sobre sectores que ya fallaron es exactamente lo que mas lo desgasta.
	const int cuanto = aumento_ == 2 ? 4096 : 288;

	// SIN GESTO NO SE LEE, NI SIQUIERA PARA PREGUNTAR.
	//
	// Poner el permiso aqui dentro sin distinguir quien llama fue un arreglo a medias, y se
	// vio en cuanto se corrio el retrato: 'refrescaLupa' la llaman tambien el constructor,
	// abre() y aplicaAjustes(), asi que ABRIR LA VENTANA sacaba el dialogo modal antes de
	// que el usuario tocara nada. Colgo el banco, que es la version barata de lo que le
	// habria pasado a Juan.
	//
	// Un dialogo que aparece solo no es pedir permiso: es un obstaculo. Sin gesto, la lupa
	// dice lo que sabe y ofrece el boton.
	if (!porGesto) {
		s += tr("Pulsa ×%1 para leer estos bytes del disco.\n"
		        "Nada se lee sin que lo pidas.\n").arg(aumento_);
		panel_->setPlainText(s);
		return;
	}
	if (!permiteLeer(lupaOff_, cuanto)) {
		s += tr("No se leyó: hace falta permiso para tocar el disco.\n"
		        "Vuelve a pulsar ×%1 si quieres leerlo.\n").arg(aumento_);
		panel_->setPlainText(s);
		return;
	}

	bool seAbrio = false;
	const QByteArray d = lee(lupaOff_, cuanto, &seAbrio);
	if (d.isEmpty()) {
		// DOS FRACASOS DISTINTOS QUE DECIAN LO MISMO. Que el fichero no se pueda abrir es un
		// fallo de la herramienta (ruta mala, permisos, unidad desconectada); que el disco no
		// de un byte de un tramo marcado ilegible es un DATO que confirma el mapa. Darlos
		// por iguales hacia que un error de configuracion se leyera como una confirmacion
		// del dano — el peor sitio para confundirse en toda esta pantalla.
		s += seAbrio
		    ? tr("No se pudo leer nada de aquí.\n"
		         "Eso concuerda con el mapa si esta zona estaba marcada como ilegible.\n")
		    : tr("NO SE PUDO ABRIR LA IMAGEN.\n"
		         "Esto NO dice nada sobre el daño: es la herramienta, no el disco.\n"
		         "Comprueba la ruta y que la unidad siga conectada:\n  %1\n").arg(imagen_);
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

	// SI EL DISCO DIO MENOS DE LO PEDIDO, SE DICE. El volcado rellena la ultima linea con
	// huecos, y sin este aviso 288 bytes pedidos de los que llegaron 40 se leian como si
	// el resto fueran ceros de verdad — inventando dato donde solo hubo un final de fichero.
	if (d.size() < cuanto)
		s += tr("(el disco solo dio %1 de los %2 bytes pedidos)\n").arg(d.size()).arg(cuanto);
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

	// 'lupaDisponible' se guardaba, se pintaba en la pantalla de Apariencia... y no hacia
	// nada: la lupa seguia ahi con la casilla desmarcada. Un ajuste que no se obedece es
	// peor que no ofrecerlo, porque el usuario cree haber apagado algo que sigue leyendo
	// del disco. Apagada, la lupa se queda en x1 —que sale del mapa y no toca el disco— y
	// sus botones desaparecen.
	if (etiqLupa_) etiqLupa_->setVisible(ajustes_.lupaDisponible);
	for (QPushButton *b : botonesLupa_) if (b) b->setVisible(ajustes_.lupaDisponible);
	aumento_ = ajustes_.lupaDisponible ? ajustes_.aumento : 1;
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
