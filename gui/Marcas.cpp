#include "Marcas.h"

#include <QObject>

namespace {

QString tam(qint64 b) {
	if (b >= 1073741824LL) return QString::number(b / 1073741824.0, 'f', b >= 10737418240LL ? 0 : 1) + " GB";
	if (b >= 1048576) return QString::number(b / 1048576.0, 'f', b >= 10485760 ? 0 : 1) + " MB";
	if (b >= 1024) return QString::number(b / 1024.0, 'f', b >= 10240 ? 0 : 1) + " KB";
	return QString::number(b) + " B";
}

}  // namespace

void Marcas::ponMaximo(int n) {
	// Por encima de 12 el mapa se llena de numeros y deja de distinguirse nada: era el
	// riesgo anotado en el documento y aqui se pone el tope.
	if (n < 1) n = 1;
	if (n > 12) n = 12;
	maximo_ = n;
	// Bajar el maximo tiene que recortar lo que ya hay, o queda una lista mas larga que su
	// propio limite y la siguiente marca se comporta de forma imprevisible.
	while ((int)lista_.size() > maximo_) lista_.removeFirst();
	renumera();
}

bool Marcas::alterna(qint64 off, qint64 span) {
	for (int i = 0; i < lista_.size(); i++) {
		// La marca se identifica por OFFSET Y TAMANO, no solo por el offset.
		//
		// El primer cuadro de cualquier nivel del zoom empieza EXACTAMENTE donde empezaba
		// el cuadro en el que entraste, asi que solo con el offset son "la misma marca".
		// Medido: marcar la celda 0 del nivel 0 (191 MB), bajar por ella, y Ctrl+clic en la
		// celda 0 del nivel nuevo (62 KB) BORRABA la marca de 191 MB en vez de anadir una;
		// y el numero de esa marca se pintaba sobre un cuadro que no era su zona.
		if (lista_[i].off == off && lista_[i].span == span) {
			lista_.removeAt(i); renumera(); return false;
		}
	}
	if (llena()) {
		if (!descartar_) return false;
		lista_.removeFirst();
	}
	Marca m;
	m.off = off;
	m.span = span;
	lista_.push_back(m);
	renumera();
	return true;
}

void Marcas::quita(qint64 off) {
	for (int i = 0; i < lista_.size(); i++) {
		if (lista_[i].off == off) { lista_.removeAt(i); renumera(); return; }
	}
}

void Marcas::limpia() { lista_.clear(); }

bool Marcas::contiene(qint64 off) const {
	for (const Marca &m : lista_) if (m.off == off) return true;
	return false;
}

int Marcas::numeroDe(qint64 off, qint64 span) const {
	for (const Marca &m : lista_)
		if (m.off == off && (span <= 0 || m.span == span)) return m.numero;
	return 0;
}

void Marcas::renumera() {
	for (int i = 0; i < lista_.size(); i++) lista_[i].numero = i + 1;
}

PlanRelectura Marcas::plan(const MapaModelo &m) const {
	PlanRelectura p;

	// LAS MARCAS SOLAPADAS SE FUNDEN ANTES DE SUMAR.
	//
	// Es la tercera forma de inflar el plan, y se llega a ella sola: marcar un cuadro de
	// 8 GB en el nivel 0, entrar, y marcar dentro el subcuadro roto. Sin fundir salen "2
	// zonas" y los mismos bytes contados DOS VECES — "16 GB por releer" donde hay 8. La
	// trampa 123 cerro las otras dos y dejo escrita la regla: cuando una cifra sirve para
	// decidir SI HACER algo, errar por exceso no es prudente, hace que se abandone un
	// rescate viable.
	QVector<Marca> orden = lista_;
	std::sort(orden.begin(), orden.end(), [](const Marca &a, const Marca &b) {
		return a.off < b.off;
	});
	QVector<Marca> fundidas;
	for (const Marca &x : orden) {
		if (!fundidas.isEmpty() && x.off <= fundidas.back().off + fundidas.back().span) {
			const qint64 fin = std::max(fundidas.back().off + fundidas.back().span,
			                            x.off + x.span);
			fundidas.back().span = fin - fundidas.back().off;
		} else {
			fundidas.push_back(x);
		}
	}

	for (const Marca &x : fundidas) {
		const qint64 malos = m.malosEn(x.off, x.off + x.span);
		// Solo cuentan las marcas que caen sobre algo ROTO. Una marca sobre una zona sana
		// es un recordatorio, no trabajo pendiente — meterla en el plan inflaria la cifra
		// de "lo que hay que releer" con sitios que ya se leyeron bien.
		if (malos <= 0) continue;
		p.zonas++;
		// Se suman los bytes ILEGIBLES, no el tamano de la marca. Un cuadro de 8 GB con
		// 1 MB roto son 1 MB por releer, no 8 GB: decir 8 GB convertiria el plan en una
		// cifra alarmante y falsa.
		p.bytes += malos;
		// Y los clips se cuentan sobre LOS TRAMOS ROTOS, no sobre toda la marca. Contar
		// sobre la marca entera es el mismo error de arriba con otra cara: una marca de
		// 8 GB con 1 MB roto diria "1 MB por releer — desbloquean 40 clips", presentando
		// como bloqueados 39 clips que estan intactos.
		p.clips += m.clipsEnRotos(x.off, x.off + x.span);
	}
	return p;
}

QString Marcas::planComoTexto(const MapaModelo &m, const QString &imagen) const {
	const PlanRelectura p = plan(m);
	QString s;
	s += QObject::tr("# Plan de relectura\n");
	if (!imagen.isEmpty()) s += QObject::tr("# imagen: %1\n").arg(imagen);
	s += QObject::tr("# %1 zona(s), %2 por releer, %3 clip(s) dentro\n")
	         .arg(p.zonas).arg(tam(p.bytes)).arg(p.clips);
	s += QObject::tr("#\n# offset  tamaño  ilegibles   (los offsets son de la IMAGEN)\n");
	for (const Marca &x : lista_) {
		const qint64 malos = m.malosEn(x.off, x.off + x.span);
		if (malos <= 0) continue;
		s += QString("%1 %2 %3\n").arg(x.off).arg(x.span).arg(malos);
	}
	if (!p.hayAlgo())
		s += QObject::tr("# (ninguna marca cae sobre una zona ilegible: no hay nada que releer)\n");
	return s;
}
