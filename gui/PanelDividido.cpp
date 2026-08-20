#include "PanelDividido.h"

#include <QSettings>
#include <QSplitterHandle>

PanelDividido::PanelDividido(const QString &clave, QWidget *parent)
    : QSplitter(Qt::Vertical, parent), clave_(clave) {
	// El agarre ancho no es estetica: un divisor que nadie arrastra es una funcion que no
	// existe. Cinco pixeles y el cursor de redimensionar son lo minimo para que se vea que
	// se puede coger.
	setHandleWidth(5);
	setChildrenCollapsible(true);
	setOpaqueResize(true);

	// Arrastrar tambien cambia el reparto, y hay que enterarse: si solo se actualizara al
	// pulsar los atajos, el reparto guardado seria el del ultimo boton y no el que el
	// usuario dejo con el raton.
	connect(this, &QSplitter::splitterMoved, this, [this](int, int) {
		const QList<int> s = sizes();
		if (s.size() < 2) return;
		const int total = s[0] + s[1];
		if (total <= 0) return;
		reparto_ = (s[0] * 100 + total / 2) / total;
		emit disposicionCambio();
	});
}

void PanelDividido::ponPaneles(QWidget *mapa, QWidget *bytes) {
	addWidget(mapa);
	addWidget(bytes);
	// Sin esto, los paneles se reparten por su sizeHint y el reparto pedido se ignora en
	// silencio la primera vez — que es el fallo tipico de QSplitter y parece que la
	// preferencia guardada no se aplico.
	setStretchFactor(0, 0);
	setStretchFactor(1, 0);
	aplicaReparto(reparto_);
}

int PanelDividido::reparto() const { return reparto_; }

void PanelDividido::ponReparto(int pct) {
	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	reparto_ = pct;
	aplicaReparto(pct);
	emit disposicionCambio();
}

void PanelDividido::aplicaReparto(int pct) {
	if (count() < 2) return;

	// LA ESCALA TIENE QUE SER GRANDE, Y AQUI ESTABA EL FALLO.
	//
	// La version anterior sacaba el total de 'sizes()'. Parecia razonable —es proporcional,
	// da igual la escala— y no lo es: antes de que el widget entre en un layout y se
	// muestre, su geometria es una falsa de ~30 px, asi que 'sizes()' suma ~25. Eso NO es
	// cero, o sea que las guardas de "todavia no hay geometria" no saltaban, y el reparto
	// se pedia en una escala de 25 px. Los minimos de los hijos (el mapa pide 120x90) se
	// comen esa proporcion entera y QSplitter acaba repartiendo mitad y mitad.
	//
	// Medido: pidiendo 20, 25, 40 o 75 en el orden REAL de la ventana, los cuatro salian
	// 51. Y encima 'reparto_' se quedaba con el numero pedido, asi que el pie decia
	// "reparto 25 %" sobre una pantalla partida por la mitad, y el siguiente guardado
	// perpetuaba el desajuste.
	//
	// Se usa una escala fija grande, muy por encima de cualquier minimo, y se marca que
	// hace falta reaplicarlo cuando el widget tenga tamano de verdad (showEvent).
	const int alto = (orientation() == Qt::Vertical) ? height() : width();
	const int total = alto >= 200 ? alto : 100000;
	if (alto < 200) pendiente_ = true;

	const int a = (int)((qint64)total * pct / 100);
	setSizes({ a, total - a });
}

void PanelDividido::showEvent(QShowEvent *e) {
	QSplitter::showEvent(e);
	// Ahora si hay geometria de verdad. Si el reparto se pidio antes —que es lo que hace
	// la ventana: construir, recuperar los ajustes y despues mostrar— se vuelve a aplicar
	// con la escala buena. Sin esto, la preferencia guardada se pierde en silencio en cada
	// apertura y la ventana sale siempre a mitad y mitad.
	if (pendiente_) {
		pendiente_ = false;
		aplicaReparto(reparto_);
	}
}

void PanelDividido::ponHorizontal(bool si) {
	// OJO: 'horizontal' aqui describe el DIVISOR (una barra horizontal), lo que significa
	// que los paneles se apilan en VERTICAL. Qt::Orientation nombra lo contrario, y
	// confundirlos deja el giro al reves sin que de ningun error.
	setOrientation(si ? Qt::Vertical : Qt::Horizontal);
	aplicaReparto(reparto_);
	emit disposicionCambio();
}

QVector<int> PanelDividido::atajos() {
	return { 0, 25, 40, 60, 100 };
}

void PanelDividido::guarda() const {
	if (clave_.isEmpty()) return;
	QSettings s;
	s.setValue(clave_ + "/reparto", reparto_);
	s.setValue(clave_ + "/horizontal", esHorizontal());
}

void PanelDividido::recupera() {
	if (clave_.isEmpty()) return;
	QSettings s;
	const int pct = s.value(clave_ + "/reparto", 40).toInt();
	const bool h = s.value(clave_ + "/horizontal", true).toBool();
	setOrientation(h ? Qt::Vertical : Qt::Horizontal);
	reparto_ = (pct < 0 || pct > 100) ? 40 : pct;
	aplicaReparto(reparto_);
}
