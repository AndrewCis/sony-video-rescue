#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// EL PLAN DE UNA EXTRACCION, ANTES DE ESCRIBIR NADA.
//
// '-extract' es el modo que puede escribir CIENTOS DE GB en discos ajenos, asi que no debe
// lanzarse a ciegas desde un boton. Y no hace falta inventar el aviso: el propio motor lo
// calcula con '-extract -dry-run' —medido en 0,1 s sobre el banco— y deja un CSV al lado.
//
// Formato de <imagen>.extract.csv (src/extract.cpp), una fila por clip:
//   indice,offset,bytes,MB,fecha,origen_fecha,camara,resolucion,vcodec,acodec,segundos,
//   muestras_video,marca_ftyp,MB_ilegible,pct_ilegible,MB_ilegible_bruto,MB_datos,
//   veredicto,fichero
//
// Los campos de texto van entre comillas y pueden ir vacios ("").
//
// DOS TRAMPAS que hay que respetar aqui, las dos medidas:
//
//  1. Las lineas que el dry-run imprime por consola rotulan "-> para-reparar/" TAMBIEN para
//     los sospechosos, cuando su destino real es 'sospechosos/'. El CSV si dice la verdad
//     (columna 'veredicto'). Por eso esto lee el CSV y no la salida de consola.
//
//  2. "-dry-run" NO es "no toca nada": SI escribe ese CSV. Quien enseñe esto al usuario
//     tiene que decirlo, porque prometer que no se toca nada y dejar un fichero es la clase
//     de mentira pequena que hace que no te crean la grande.
struct ExtractRow {
	int index = 0;
	qint64 bytes = 0;
	double mb = 0;
	QString date;          // "AAAA-MM-DD_HH-MM-SS" o vacio
	QString camera;
	QString resolution;    // "3840x2160"
	QString verdict;       // "limpio" | "para reparar" | "sospechoso" | "estructura incompleta"...
	double pct_unreadable = 0;
	QString filename;      // el nombre que se va a escribir

	// Subcarpeta de destino REAL segun el veredicto (no lo que rotula la consola).
	QString destSubdir() const;
};

struct ExtractPlan {
	QVector<ExtractRow> rows;
	int clean = 0, to_repair = 0, suspicious = 0, incomplete = 0;
	double total_mb = 0;
	QString error;

	// Filas que se leyeron y NO se pudieron usar (cortadas, o sin veredicto). Se contaban y
	// se tiraban, asi que con 1014 filas descartadas y una buena el boton decia "Extraer 1
	// video (1.0 MB)" y no quedaba rastro de las otras: un plan PARCIAL presentado como el
	// plan. Un hueco medido y luego borrado es peor que no medirlo.
	int dropped = 0;

    bool ok() const { return error.isEmpty() && !rows.isEmpty(); }

	// Cuantos videos se van a ESCRIBIR de verdad: las filas totales menos las que el motor
	// ya marco como "(sin espacio)".
	//
	// Existe porque 'confirmLabel()' no basta para decidir. Esa frase se usa a la vez como
	// texto del dialogo y como ETIQUETA DEL BOTON DE ACEPTAR, asi que cuando no cabia ningun
	// video el boton decia "Nada que extraer: ningun video cabe en el destino" — y al pulsarlo
	// lanzaba la extraccion igual, porque la puerta seguia siendo ok(), que solo mira si hay
	// filas. Una etiqueta que afirma un no-op sobre la accion mas peligrosa de la herramienta.
	// La ventana necesita PREGUNTAR, no leer una cadena.
	int extractable() const;

	// Una frase para el boton de confirmar, con la cifra dentro: "Extraer 1015 videos (538 GB)".
	// Que el boton lleve el numero es deliberado — un "Aceptar" pelado no informa de nada.
	QString confirmLabel() const;
	// Resumen por veredicto, listo para pintar.
	QStringList summaryLines() const;
};

ExtractPlan readExtractPlan(const QString& csv_path);
