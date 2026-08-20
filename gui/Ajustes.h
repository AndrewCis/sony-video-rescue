#pragma once

#include <QDialog>

#include "Piel.h"

class QComboBox;
class QCheckBox;
class QLabel;

// v0.5 — LA PANTALLA DE APARIENCIA (paso 8 de DISENO-APARIENCIA.md).
//
// Todas las opciones en un solo sitio, que es lo que pidio Juan. La regla que lo ordena
// esta en §5 del documento: **Apariencia gobierna COMO SE VE, no QUE HACE**. Aqui no
// entran el motor, la tolerancia a dano, los destinos de salida ni el formato de nombres
// —ese ultimo cambia lo que se escribe en disco, no como se pinta— y esa frontera hay que
// defenderla, porque una pantalla de ajustes sin frontera se convierte en el cajon donde
// va a parar todo lo que no se sabe donde poner.
//
// Se escribe al final, cuando ya se sabe que hay que configurar: escribirla primero habria
// significado inventarse los ajustes antes de tener las funciones.

// Todo lo que se puede ajustar. Una estructura y no un puñado de getters sueltos: asi
// leerlos, escribirlos y pasarlos a quien pinta es una sola cosa que no se puede
// desincronizar.
struct AjustesApariencia {
	Piel piel = Piel::Sistema;

	// --- el mapa (§3.3) ---
	// 0 = ajustar al ancho. El resto son columnas fijas.
	int columnas = 0;
	// El lado de la celda en pixeles: 6 fino, 9 medio, 14 grueso.
	int ladoCelda = 9;
	// Pintar tambien donde hay video, no solo el dano.
	bool marcarVideo = true;

	// --- la lupa (§3.5) ---
	bool lupaDisponible = true;
	int aumento = 3;               // 1 zona · 2 estructura · 3 bytes

	// --- las marcas (§3.6) ---
	int maxMarcas = 3;
	bool descartarLaVieja = true;
	bool mostrarPlan = true;

	static AjustesApariencia lee();
	void guarda() const;
};

// El dialogo. Devuelve QDialog::Accepted si se aceptaron los cambios; los ajustes ya
// guardados quedan en 'ajustes()'.
class DialogoApariencia : public QDialog {
	Q_OBJECT

public:
	explicit DialogoApariencia(const AjustesApariencia &a, QWidget *parent = nullptr);
	AjustesApariencia ajustes() const;

private:
	QComboBox *piel_ = nullptr;
	QComboBox *columnas_ = nullptr;
	QComboBox *lado_ = nullptr;
	QCheckBox *video_ = nullptr;
	QCheckBox *lupa_ = nullptr;
	QComboBox *aumento_ = nullptr;
	QComboBox *maxMarcas_ = nullptr;
	QComboBox *alLlenarse_ = nullptr;
	QCheckBox *plan_ = nullptr;
};
