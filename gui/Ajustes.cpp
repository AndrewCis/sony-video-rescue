#include "Ajustes.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QSettings>
#include <QVBoxLayout>

namespace {

// Un valor guardado que no cuadra con lo que se espera NO se acepta: se cae al defecto.
// Un ajuste corrupto —de una version anterior, de un fichero editado a mano— no puede
// dejar la ventana con 0 columnas o una celda de 0 pixeles, que serian una pantalla en
// blanco sin ningun error.
int enRango(int v, int min, int max, int porDefecto) {
	return (v < min || v > max) ? porDefecto : v;
}

}  // namespace

AjustesApariencia AjustesApariencia::lee() {
	AjustesApariencia a;
	QSettings s;
	a.piel = pielGuardada();
	a.columnas = enRango(s.value("apariencia/columnas", 0).toInt(), 0, 64, 0);
	a.ladoCelda = enRango(s.value("apariencia/ladoCelda", 9).toInt(), 4, 32, 9);
	a.marcarVideo = s.value("apariencia/marcarVideo", true).toBool();
	a.lupaDisponible = s.value("apariencia/lupaDisponible", true).toBool();
	a.aumento = enRango(s.value("apariencia/aumento", 3).toInt(), 1, 3, 3);
	a.maxMarcas = enRango(s.value("apariencia/maxMarcas", 3).toInt(), 1, 12, 3);
	a.descartarLaVieja = s.value("apariencia/descartarLaVieja", true).toBool();
	a.mostrarPlan = s.value("apariencia/mostrarPlan", true).toBool();
	return a;
}

void AjustesApariencia::guarda() const {
	guardaPiel(piel);
	QSettings s;
	s.setValue("apariencia/columnas", columnas);
	s.setValue("apariencia/ladoCelda", ladoCelda);
	s.setValue("apariencia/marcarVideo", marcarVideo);
	s.setValue("apariencia/lupaDisponible", lupaDisponible);
	s.setValue("apariencia/aumento", aumento);
	s.setValue("apariencia/maxMarcas", maxMarcas);
	s.setValue("apariencia/descartarLaVieja", descartarLaVieja);
	s.setValue("apariencia/mostrarPlan", mostrarPlan);
}

DialogoApariencia::DialogoApariencia(const AjustesApariencia &a, QWidget *parent)
    : QDialog(parent) {
	setWindowTitle(tr("Apariencia"));
	QVBoxLayout *v = new QVBoxLayout(this);

	QLabel *cabecera = new QLabel(
	    tr("Cómo se VE la herramienta. Lo que hace —el motor, la tolerancia, los destinos, "
	       "el formato de los nombres— no se ajusta aquí: eso cambia lo que se escribe en "
	       "disco, no cómo se pinta."),
	    this);
	cabecera->setWordWrap(true);
	v->addWidget(cabecera);

	QFormLayout *f = new QFormLayout();
	f->setLabelAlignment(Qt::AlignRight);

	piel_ = new QComboBox(this);
	piel_->addItem(nombreDePiel(Piel::Sistema), (int)Piel::Sistema);
	piel_->addItem(nombreDePiel(Piel::Claro), (int)Piel::Claro);
	piel_->addItem(nombreDePiel(Piel::Oscuro), (int)Piel::Oscuro);
	piel_->setCurrentIndex(piel_->findData((int)a.piel));
	f->addRow(tr("Tema"), piel_);

	columnas_ = new QComboBox(this);
	columnas_->addItem(tr("Ajustar al ancho"), 0);
	for (int n : { 1, 2, 4, 8, 16, 32 })
		columnas_->addItem(tr("%1 columna(s)").arg(n), n);
	columnas_->setCurrentIndex(columnas_->findData(a.columnas));
	// La explicacion va en el tooltip porque el numero solo no dice nada: la ganancia real
	// de subir columnas es de PRECISION, y esta medida.
	columnas_->setToolTip(tr("Sobre 599 GB en un panel de 300 px: 1 columna son 18,2 GB por "
	                         "cuadro; 8 columnas son 2,3 GB. Ocho veces más precisión sin "
	                         "ocupar un píxel más."));
	f->addRow(tr("Columnas del mapa"), columnas_);

	lado_ = new QComboBox(this);
	lado_->addItem(tr("Fino (6 px)"), 6);
	lado_->addItem(tr("Medio (9 px)"), 9);
	lado_->addItem(tr("Grueso (14 px)"), 14);
	lado_->setCurrentIndex(lado_->findData(a.ladoCelda));
	f->addRow(tr("Tamaño de celda"), lado_);

	video_ = new QCheckBox(tr("Marcar también dónde hay vídeo"), this);
	video_->setChecked(a.marcarVideo);
	f->addRow(QString(), video_);

	lupa_ = new QCheckBox(tr("Lupa disponible"), this);
	lupa_->setChecked(a.lupaDisponible);
	f->addRow(QString(), lupa_);

	aumento_ = new QComboBox(this);
	aumento_->addItem(tr("×1 · la zona"), 1);
	aumento_->addItem(tr("×2 · la estructura"), 2);
	aumento_->addItem(tr("×3 · los bytes"), 3);
	aumento_->setCurrentIndex(aumento_->findData(a.aumento));
	f->addRow(tr("Aumento por defecto"), aumento_);

	maxMarcas_ = new QComboBox(this);
	for (int n : { 1, 2, 3, 6, 12 }) maxMarcas_->addItem(QString::number(n), n);
	maxMarcas_->setCurrentIndex(maxMarcas_->findData(a.maxMarcas));
	maxMarcas_->setToolTip(tr("Con doce marcas puestas el mapa se llena de números y deja "
	                          "de distinguirse nada."));
	f->addRow(tr("Marcas a la vez"), maxMarcas_);

	alLlenarse_ = new QComboBox(this);
	alLlenarse_->addItem(tr("Descartar la más vieja"), true);
	alLlenarse_->addItem(tr("No aceptar más"), false);
	alLlenarse_->setCurrentIndex(alLlenarse_->findData(a.descartarLaVieja));
	alLlenarse_->setToolTip(tr("Quien va barriendo el disco quiere las últimas; quien está "
	                           "comparando dos zonas concretas no quiere que se le caiga una."));
	f->addRow(tr("Al llegar al máximo"), alLlenarse_);

	plan_ = new QCheckBox(tr("Mostrar el plan de relectura"), this);
	plan_->setChecked(a.mostrarPlan);
	f->addRow(QString(), plan_);

	v->addLayout(f);

	QDialogButtonBox *bb = new QDialogButtonBox(
	    QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	v->addWidget(bb);
}

AjustesApariencia DialogoApariencia::ajustes() const {
	AjustesApariencia a;
	a.piel = (Piel)piel_->currentData().toInt();
	a.columnas = columnas_->currentData().toInt();
	a.ladoCelda = lado_->currentData().toInt();
	a.marcarVideo = video_->isChecked();
	a.lupaDisponible = lupa_->isChecked();
	a.aumento = aumento_->currentData().toInt();
	a.maxMarcas = maxMarcas_->currentData().toInt();
	a.descartarLaVieja = alLlenarse_->currentData().toBool();
	a.mostrarPlan = plan_->isChecked();
	return a;
}
