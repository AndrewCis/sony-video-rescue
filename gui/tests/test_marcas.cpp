// Banco de las marcas fijadas y del plan de relectura (gui/Marcas.{h,cpp}).
//
// Lo que se vigila aqui es lo que hace que esta funcion valga la pena, que NO es comparar
// dos zonas: es que las marcas SON el plan de relectura. Y un plan que exagera es peor que
// no tener plan — la cifra de "cuanto hay que releer" es la que decide si merece la pena
// volver a conectar un disco moribundo, y si sale inflada nadie lo intentara.
//
// Las dos formas de inflarla, las dos vigiladas abajo:
//   - contar marcas que caen sobre zonas SANAS (son recordatorios, no trabajo pendiente)
//   - sumar el TAMANO de la marca en vez de los bytes ilegibles (un cuadro de 8 GB con
//     1 MB roto son 1 MB por releer, no 8 GB)
//
// No necesita pantalla.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <cstdio>

#include "../Marcas.h"

static int fallos = 0;

static void cierto(const char *que, bool ok) {
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

static void igual(const char *que, qint64 got, qint64 esperado) {
	if (got == esperado) { std::printf("  ok   : %-52s %lld\n", que, (long long)got); return; }
	fallos++;
	std::printf("  FALLO: %-52s %lld, se esperaba %lld\n", que, (long long)got,
	            (long long)esperado);
}

int main(int argc, char **argv) {
	QCoreApplication app(argc, argv);
	const qint64 MB = 1024 * 1024;

	// Un mapa con dos zonas rotas y el resto sano, y dos clips: uno dentro de una zona
	// rota y otro en zona limpia.
	const QString ruta = QDir::tempPath() + "/untrunc-test-marcas.txt";
	{
		QFile f(ruta);
		if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return 1;
		QTextStream o(&f);
		for (int i = 0; i < 100; i++) {
			const bool roto = (i >= 20 && i < 25) || (i >= 60 && i < 62);
			o << (qint64)i * MB << " " << MB << " " << (roto ? "-" : "+") << "\n";
		}
		f.close();
	}
	MapaModelo m;
	cierto("se lee el mapa", m.leeMapa(ruta));
	{
		QVector<TramoClip> clips;
		clips.push_back({ 18 * MB, 24 * MB });   // cruza la primera zona rota
		clips.push_back({ 61 * MB, 63 * MB });   // arranca dentro de la segunda
		clips.push_back({ 80 * MB, 85 * MB });   // en zona limpia
		m.ponClips(clips);
	}

	std::printf("\n=== 1. poner y quitar ===\n");
	{
		Marcas x;
		cierto("poner una devuelve true", x.alterna(10 * MB, MB));
		igual("hay una", x.cuantas(), 1);
		igual("y es la numero 1", x.numeroDe(10 * MB), 1);
		// El offset identifica la marca: pulsar dos veces el mismo cuadro la quita, no
		// pone dos numeros encima del otro.
		cierto("volver a pulsar el MISMO sitio la quita", !x.alterna(10 * MB, MB));
		igual("no queda ninguna", x.cuantas(), 0);
		igual("y ya no tiene numero", x.numeroDe(10 * MB), 0);
	}

	std::printf("\n=== 2. los numeros son posiciones, no identificadores ===\n");
	{
		Marcas x;
		x.ponMaximo(6);
		x.alterna(10 * MB, MB);
		x.alterna(30 * MB, MB);
		x.alterna(50 * MB, MB);
		igual("la tercera es la 3", x.numeroDe(50 * MB), 3);
		x.quita(30 * MB);
		// Nadie se refiere a "la marca 4" cuando solo hay tres: los numeros dicen
		// "primera, segunda, tercera" y por eso se renumeran.
		igual("al quitar la 2, la que era 3 pasa a ser 2", x.numeroDe(50 * MB), 2);
		igual("y la primera sigue siendo la 1", x.numeroDe(10 * MB), 1);
		igual("quedan dos", x.cuantas(), 2);
	}

	std::printf("\n=== 3. el maximo, y las dos formas de trabajar ===\n");
	{
		Marcas x;
		x.ponMaximo(3);
		x.ponDescartarLaVieja(true);
		x.alterna(10 * MB, MB);
		x.alterna(20 * MB, MB);
		x.alterna(30 * MB, MB);
		cierto("con tres esta llena", x.llena());
		x.alterna(40 * MB, MB);
		igual("la cuarta no la hace crecer", x.cuantas(), 3);
		cierto("y la que se cayo es la MAS VIEJA", !x.contiene(10 * MB));
		cierto("la nueva esta", x.contiene(40 * MB));

		Marcas y;
		y.ponMaximo(2);
		y.ponDescartarLaVieja(false);
		y.alterna(10 * MB, MB);
		y.alterna(20 * MB, MB);
		cierto("con 'no aceptar mas', la tercera se rechaza", !y.alterna(30 * MB, MB));
		igual("y siguen siendo dos", y.cuantas(), 2);
		cierto("sin tirar ninguna de las que habia",
		       y.contiene(10 * MB) && y.contiene(20 * MB));
	}

	std::printf("\n=== 4. bajar el maximo recorta lo que ya hay ===\n");
	{
		// Si no recortara, quedaria una lista mas larga que su propio limite y la
		// siguiente marca se comportaria de forma imprevisible.
		Marcas x;
		x.ponMaximo(6);
		for (int i = 1; i <= 6; i++) x.alterna(i * 10 * MB, MB);
		igual("seis puestas", x.cuantas(), 6);
		x.ponMaximo(2);
		igual("al bajar el maximo a 2 quedan 2", x.cuantas(), 2);
		cierto("y son las mas NUEVAS", x.contiene(50 * MB) && x.contiene(60 * MB));
		igual("renumeradas desde 1", x.numeroDe(50 * MB), 1);
	}

	std::printf("\n=== 5. el plan NO cuenta las marcas sobre zona sana ===\n");
	{
		Marcas x;
		x.ponMaximo(6);
		x.alterna(80 * MB, MB);   // sana
		x.alterna(90 * MB, MB);   // sana
		PlanRelectura p = x.plan(m);
		igual("dos marcas en zona sana: cero zonas por releer", p.zonas, 0);
		igual("y cero bytes", p.bytes, 0);
		cierto("el plan dice que no hay nada", !p.hayAlgo());

		x.alterna(21 * MB, MB);   // dentro de la primera zona rota
		p = x.plan(m);
		igual("al anadir una rota, una zona", p.zonas, 1);
		igual("y sus bytes", p.bytes, MB);
		cierto("ahora si hay plan", p.hayAlgo());
	}

	std::printf("\n=== 6. el plan suma los BYTES ILEGIBLES, no el tamano de la marca ===\n");
	{
		// Este es el punto que evita que el plan mienta. Una marca de 8 MB que solo tiene
		// 1 MB roto son 1 MB por releer. Decir 8 MB convertiria el plan en una cifra
		// alarmante y falsa — y sobre un disco entero, en cientos de GB inventados.
		Marcas x;
		x.alterna(18 * MB, 8 * MB);   // abarca 18..26; roto solo 20..25 = 5 MB
		const PlanRelectura p = x.plan(m);
		igual("la marca abarca 8 MB", x.lista().first().span, 8 * MB);
		igual("pero por releer hay 5 MB", p.bytes, 5 * MB);
		cierto("que es MENOS que el tamano de la marca", p.bytes < x.lista().first().span);
	}

	std::printf("\n=== 7. los clips que desbloquea ===\n");
	{
		Marcas x;
		x.ponMaximo(6);
		x.alterna(20 * MB, 5 * MB);   // la primera zona rota entera
		const PlanRelectura p = x.plan(m);
		igual("una zona", p.zonas, 1);
		// El clip 18..24 EMPIEZA antes de la zona rota y la cruza: tambien se pierde por
		// ella. No contarlo dejaria el plan diciendo "0 clips" en el caso mas caro.
		cierto("cuenta el clip que la CRUZA aunque empiece antes", p.clips >= 1);
	}

	std::printf("\n=== 8. el plan en texto lleva lo que hace falta para releer ===\n");
	{
		Marcas x;
		x.alterna(20 * MB, 5 * MB);
		const QString t = x.planComoTexto(m, "D:/rescate/datos.img");
		cierto("nombra la imagen", t.contains("datos.img"));
		// Sin offsets y tamanos el plan seria un resumen bonito del que no se puede hacer
		// nada: lo que hace falta para volver a leer una zona es DONDE y CUANTO.
		cierto("lleva el offset en crudo", t.contains(QString::number(20 * MB)));
		cierto("lleva el tamano", t.contains(QString::number(5 * MB)));

		Marcas y;
		y.alterna(80 * MB, MB);   // solo zona sana
		const QString t2 = y.planComoTexto(m, QString());
		cierto("sin nada que releer, lo dice en vez de dejarlo vacio",
		       t2.contains("ninguna marca"));
	}

	std::printf("\n=== 9. lo que no revienta ===\n");
	{
		Marcas x;
		x.ponMaximo(0);
		cierto("un maximo de 0 se recorta a 1", x.maximo() >= 1);
		x.ponMaximo(500);
		cierto("un maximo absurdo se recorta a 12", x.maximo() <= 12);
		x.limpia();
		igual("limpiar deja cero", x.cuantas(), 0);
		const PlanRelectura p = x.plan(m);
		igual("el plan de una lista vacia es cero", p.zonas, 0);
		MapaModelo vacio;
		const PlanRelectura p2 = x.plan(vacio);
		igual("y con un mapa vacio tambien", p2.zonas, 0);
	}

	QFile::remove(ruta);
	std::printf("\n");
	if (fallos == 0) { std::printf("BANCO marcas: TODO CUADRA\n"); return 0; }
	std::printf("BANCO marcas: %d FALLO(S)\n", fallos);
	return 1;
}
