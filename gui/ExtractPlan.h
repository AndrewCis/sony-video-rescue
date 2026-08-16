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

    bool ok() const { return error.isEmpty() && !rows.isEmpty(); }

	// Una frase para el boton de confirmar, con la cifra dentro: "Extraer 1015 videos (538 GB)".
	// Que el boton lleve el numero es deliberado — un "Aceptar" pelado no informa de nada.
	QString confirmLabel() const;
	// Resumen por veredicto, listo para pintar.
	QStringList summaryLines() const;
};

ExtractPlan readExtractPlan(const QString& csv_path);
