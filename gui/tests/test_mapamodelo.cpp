// Banco de MapaModelo: el que decide de que color va cada cuadro del mapa del medio.
//
// POR QUE NECESITA BANCO, y por que este banco fabrica su propio mapa en vez de leer el
// del rescate real: aqui se sabe la RESPUESTA. Cada tramo se escribe a proposito —uno
// entero roto, uno con una esquirla dentro, uno del que nadie dijo nada— y se comprueba
// que el modelo dice exactamente lo que tiene que decir. Un banco sobre el mapa real diria
// "salieron 61 MB ilegibles"; este dice "salio LO QUE TENIA QUE SALIR".
//
// Lo que se vigila es la familia de fallo de siempre: que el mapa pinte algo creible y
// falso. Un cuadro rojo entero por 1 MB roto de 18 GB, una esquirla que desaparece, o un
// tramo SIN MEDIR pintado como si estuviera sano — que es la trampa 93 otra vez.
//
// No necesita pantalla.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <cstdio>

#include "../MapaModelo.h"

static int fallos = 0;

static void cierto(const char *que, bool ok) {
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

static void igual(const char *que, qint64 got, qint64 esperado) {
	if (got == esperado) {
		std::printf("  ok   : %-52s %lld\n", que, (long long)got);
		return;
	}
	fallos++;
	std::printf("  FALLO: %-52s %lld, se esperaba %lld\n", que, (long long)got,
	            (long long)esperado);
}

int main(int argc, char **argv) {
	QCoreApplication app(argc, argv);

	// --- un mapa de clonado fabricado ------------------------------------------------
	//
	// 100 bloques de 1 MB. El grano fino (64 KB) aparece solo en una zona, igual que en el
	// clon real: el clonador baja de resolucion donde encuentra problemas.
	const qint64 MB = 1024 * 1024;
	const qint64 KB64 = 65536;
	const QString ruta = QDir::tempPath() + "/untrunc-test-mapa.txt";
	{
		QFile f(ruta);
		if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
			std::printf("no se pudo escribir %s\n", ruta.toLocal8Bit().constData());
			return 1;
		}
		QTextStream o(&f);
		for (int i = 0; i < 100; i++) {
			// bloques 20..24 -> ilegibles del todo (5 MB seguidos)
			// bloque 60      -> salio a ceros ('z'), que TAMBIEN cuenta como ilegible
			// bloques 70..79 -> no se escriben: el mapa no dice nada de ellos
			if (i >= 70 && i < 80) continue;
			const char *estado = (i >= 20 && i <= 24) ? "-" : (i == 60 ? "z" : "+");
			o << (qint64)i * MB << " " << MB << " " << estado << "\n";
		}
		// Y dentro del bloque 40, UNA ESQUIRLA de 64 KB rota. Es el caso que motiva la
		// muesca: 64 KB perdidos dentro de 1 MB sano.
		o << (qint64)40 * MB + 3 * KB64 << " " << KB64 << " -\n";
		f.close();
	}

	MapaModelo m;
	std::printf("=== 1. leer el mapa ===\n");
	cierto("se lee", m.leeMapa(ruta));
	igual("primer offset", m.desde(), 0);
	igual("ultimo offset", m.hasta(), 100 * MB);
	// El grano es el bloque MAS FINO, no el mas comun: es hasta donde llega la resolucion.
	igual("el grano es el bloque mas fino (64 KB)", m.grano(), KB64);
	// 5 MB seguidos + 1 MB de ceros + la esquirla de 64 KB
	igual("bytes ilegibles", m.bytesMalos(), 5 * MB + MB + KB64);

	std::printf("\n=== 2. la 'z' cuenta como ilegible ===\n");
	// Un disco moribundo devuelve CEROS en vez de un error. Contar la 'z' como leida es
	// exactamente el fallo que costo el primer GB del rescate real.
	igual("el bloque 60, que salio a ceros, cuenta como malo", m.malosEn(60 * MB, 61 * MB), MB);

	std::printf("\n=== 3. la muesca: dano DENTRO pero no entero ===\n");
	{
		// 100 celdas de 1 MB: cada bloque es una celda.
		const QVector<CeldaMapa> c = m.celdas(0, 100 * MB, 100);
		igual("salen 100 celdas", c.size(), 100);
		cierto("el bloque 22 (todo roto) va ROJO ENTERO",
		       c[22].todoRoto && !c[22].algoRoto);
		cierto("el bloque 40 (una esquirla de 64 KB) lleva MUESCA, no rojo entero",
		       c[40].algoRoto && !c[40].todoRoto);
		cierto("el bloque 41 (limpio) no lleva ni rojo ni muesca",
		       !c[41].todoRoto && !c[41].algoRoto);
		cierto("el bloque 60 (ceros) va rojo entero", c[60].todoRoto);
	}

	std::printf("\n=== 4. la muesca SOBREVIVE al alejarse ===\n");
	{
		// Este es el punto entero de la muesca. Con 10 celdas, cada una son 10 MB y la
		// esquirla de 64 KB es 1/160 de su celda. Si el modelo pintara proporcionalmente,
		// eso seria invisible; si pintara todo-o-nada, esa celda saldria roja entera y
		// mentiria por el otro lado. Tiene que llevar muesca.
		const QVector<CeldaMapa> c = m.celdas(0, 100 * MB, 10);
		igual("salen 10 celdas", c.size(), 10);
		cierto("la celda 4 (que contiene la esquirla) lleva muesca",
		       c[4].algoRoto && !c[4].todoRoto);
		cierto("la celda 2 (que contiene los 5 MB rotos de 10) lleva muesca tambien",
		       c[2].algoRoto && !c[2].todoRoto);
		cierto("la celda 0 (limpia entera) no lleva nada",
		       !c[0].algoRoto && !c[0].todoRoto);
	}

	std::printf("\n=== 5. SIN MEDIR no es lo mismo que SANO ===\n");
	{
		const QVector<CeldaMapa> c = m.celdas(0, 100 * MB, 100);
		cierto("los bloques 70..79, de los que el mapa no dice nada, salen 'sinDato'",
		       c[70].sinDato && c[75].sinDato && c[79].sinDato);
		cierto("y NO salen marcados como rotos",
		       !c[70].todoRoto && !c[70].algoRoto);
		cierto("un bloque medido y limpio NO sale 'sinDato'", !c[41].sinDato);
		cierto("un bloque medido y roto NO sale 'sinDato'", !c[22].sinDato);
	}

	std::printf("\n=== 6. el fondo del zoom ===\n");
	cierto("una celda de 1 MB esta por ENCIMA del grano", !m.bajoElGrano(MB));
	cierto("una celda de 64 KB esta justo EN el grano", !m.bajoElGrano(KB64));
	cierto("una celda de 16 KB esta POR DEBAJO: el mapa ya no sabe mas",
	       m.bajoElGrano(KB64 / 4));

	std::printf("\n=== 7. el reparto no pierde bytes ===\n");
	{
		// Con un ancho fijo redondeado, n celdas no suman el total y la ultima queda
		// corrida. Sobre 599 GB y 80 celdas ese error se acumula en gigabytes.
		const QVector<CeldaMapa> c = m.celdas(0, 100 * MB, 7);   // 7 no divide a 100
		qint64 suma = 0;
		for (const CeldaMapa &x : c) suma += x.span;
		igual("7 celdas suman el total exacto", suma, 100 * MB);
		cierto("la primera empieza donde se pidio", c.first().off == 0);
		cierto("la ultima acaba donde se pidio",
		       c.last().off + c.last().span == 100 * MB);
	}

	std::printf("\n=== 8. donde hay video ===\n");
	{
		QVector<TramoClip> clips;
		clips.push_back({ 10 * MB, 15 * MB });
		clips.push_back({ 90 * MB, 95 * MB });
		m.ponClips(clips);
		const QVector<CeldaMapa> c = m.celdas(0, 100 * MB, 100);
		cierto("el bloque 12 tiene video", c[12].conVideo);
		cierto("el bloque 50 no tiene video", !c[50].conVideo);
		cierto("el bloque 94 tiene video", c[94].conVideo);
		cierto("el bloque 96 no tiene video", !c[96].conVideo);
	}

	std::printf("\n=== 9. lo que no revienta ===\n");
	{
		MapaModelo vacio;
		cierto("un mapa que no existe devuelve false", !vacio.leeMapa("/no/existe/nada.txt"));
		cierto("y queda vacio", vacio.vacio());
		cierto("pedirle celdas no revienta", vacio.celdas(0, 1000, 10).size() == 10);
		cierto("cero celdas devuelve vacio", m.celdas(0, 100 * MB, 0).isEmpty());
		cierto("span cero devuelve vacio", m.celdas(0, 0, 10).isEmpty());
	}

	QFile::remove(ruta);
	std::printf("\n");
	if (fallos == 0) { std::printf("BANCO mapa: TODO CUADRA\n"); return 0; }
	std::printf("BANCO mapa: %d FALLO(S)\n", fallos);
	return 1;
}
