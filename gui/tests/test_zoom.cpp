// Banco del zoom recursivo y del coste de leer (gui/Zoom.{h,cpp}).
//
// Las dos cosas que se vigilan aqui son las dos que hacen honesta a esta funcion:
//
//  1. QUE DE LA RUTA SE PUEDA VOLVER. Un zoom del que no se sale deja al usuario perdido
//     dentro de 599 GB. Y que no se pueda "bajar" a un sitio que no esta dentro: eso no
//     seria bajar, seria saltar, y entonces volver dejaria de significar nada.
//
//  2. QUE EL COSTE DISTINGA LAS DOS ZONAS. Es la razon de existir del aviso: los mismos
//     bytes cuestan milisegundos en una zona sana y minutos en una que ya fallo. Si el
//     coste saliera parecido en las dos, ensenarlo no serviria para decidir nada — y el
//     usuario aceptaria a ciegas justo cuando mas importa no hacerlo.
//
// No necesita pantalla.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <cstdio>

#include "../Zoom.h"

static int fallos = 0;

static void cierto(const char *que, bool ok) {
	if (ok) { std::printf("  ok   : %s\n", que); return; }
	fallos++;
	std::printf("  FALLO: %s\n", que);
}

static void igual(const char *que, qint64 got, qint64 esperado) {
	if (got == esperado) { std::printf("  ok   : %-50s %lld\n", que, (long long)got); return; }
	fallos++;
	std::printf("  FALLO: %-50s %lld, se esperaba %lld\n", que, (long long)got,
	            (long long)esperado);
}

int main(int argc, char **argv) {
	QCoreApplication app(argc, argv);
	const qint64 MB = 1024 * 1024;
	const qint64 KB64 = 65536;

	std::printf("=== 1. la ruta baja ===\n");
	{
		RutaZoom r;
		r.arranca(0, 1000);
		igual("arranca en el nivel 0", r.nivel(), 0);
		cierto("y esta en la cima", r.enLaCima());
		cierto("baja a un tramo de dentro", r.baja(200, 300));
		igual("ahora es el nivel 1", r.nivel(), 1);
		cierto("y el tramo actual es el pedido",
		       r.actual().base == 200 && r.actual().span == 300);
		cierto("baja otra vez", r.baja(250, 50));
		igual("nivel 2", r.nivel(), 2);
	}

	std::printf("\n=== 2. no se puede 'bajar' fuera ===\n");
	{
		// Bajar es quedarse con un TROZO de lo que se mira. Aceptar un tramo de fuera
		// convertiria la ruta en un historial de saltos y la vuelta dejaria de tener
		// sentido: subir un nivel te llevaria a un sitio que nunca contuvo al actual.
		RutaZoom r;
		r.arranca(1000, 1000);
		cierto("un tramo que empieza antes: NO", !r.baja(500, 100));
		cierto("un tramo que acaba despues: NO", !r.baja(1900, 500));
		cierto("un tramo entero de fuera: NO", !r.baja(5000, 10));
		cierto("span cero o negativo: NO", !r.baja(1200, 0));
		igual("y sigue en el nivel 0", r.nivel(), 0);
		cierto("uno de dentro SI", r.baja(1200, 300));
	}

	std::printf("\n=== 3. bajar al mismo tramo no es bajar ===\n");
	{
		// Sin esta guarda, pulsar la unica celda de un nivel que solo tiene una celda
		// apila niveles identicos hasta el infinito, y la miga se llena de pasos iguales.
		RutaZoom r;
		r.arranca(0, 500);
		cierto("bajar al tramo IDENTICO se rechaza", !r.baja(0, 500));
		igual("sigue en el nivel 0", r.nivel(), 0);
	}

	std::printf("\n=== 4. de la ruta SE VUELVE ===\n");
	{
		RutaZoom r;
		r.arranca(0, 10000);
		r.baja(1000, 4000);
		r.baja(2000, 1000);
		r.baja(2100, 200);
		igual("cuatro niveles", r.nivel(), 3);

		r.sube();
		igual("subir uno deja el nivel 2", r.nivel(), 2);
		cierto("y en el tramo que era", r.actual().base == 2000 && r.actual().span == 1000);

		r.vuelveA(0);
		igual("volver al 0", r.nivel(), 0);
		cierto("devuelve al tramo entero", r.actual().base == 0 && r.actual().span == 10000);
		cierto("y esta en la cima", r.enLaCima());

		// Nunca se puede quedar sin suelo: subir desde arriba no vacia la ruta.
		r.sube();
		r.sube();
		igual("subir desde la cima no rompe nada", r.nivel(), 0);
		cierto("la ruta sigue teniendo un paso", !r.pila().isEmpty());
		r.vuelveA(-5);
		igual("volver a un nivel absurdo se recorta", r.nivel(), 0);
	}

	std::printf("\n=== 5. el coste: los MISMOS bytes, dos precios ===\n");
	{
		// Un mapa con una mitad limpia y una zona rota, para poder pedir el MISMO tamano
		// en las dos y comparar.
		const QString ruta = QDir::tempPath() + "/untrunc-test-zoom.txt";
		QFile f(ruta);
		if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
			std::printf("no se pudo escribir el mapa de prueba\n");
			return 1;
		}
		QTextStream o(&f);
		for (int i = 0; i < 200; i++) {
			// El grano fino donde hay problemas, igual que hace el clonador de verdad.
			if (i >= 100 && i < 110) {
				for (int k = 0; k < 16; k++)
					o << (qint64)i * MB + k * KB64 << " " << KB64 << " -\n";
			} else {
				o << (qint64)i * MB << " " << MB << " +\n";
			}
		}
		f.close();

		MapaModelo m;
		cierto("se lee el mapa", m.leeMapa(ruta));

		// SE LEE EL GRANO DEL MAPA en vez de dar por hecho que son 64 KB. La constante fija
		// hacia que este banco probara un escenario que el modelo ya no produce: cuando el
		// grano paso a ser el bloque MAS COMUN (1 MB en este mapa), cuatro lecturas de 64 KB
		// dejaron de ser cuatro bloques y pasaron a ser uno, y el banco fallo por una razon
		// que no tenia nada que ver con lo que queria comprobar.
		const qint64 G = m.grano();
		igual("el banco usa el grano de verdad del mapa", G, MB);

		const CosteLectura sano = calculaCoste(m, 10 * MB, G);
		const CosteLectura roto = calculaCoste(m, 105 * MB, G);

		std::printf("  zona sana: %lld bytes, %d s (%s, %s)\n",
		            (long long)sano.bytes, sano.segundos,
		            textoTiempo(sano).toLocal8Bit().constData(),
		            textoRiesgo(sano).toLocal8Bit().constData());
		std::printf("  zona rota: %lld bytes, %d s (%s, %s)\n",
		            (long long)roto.bytes, roto.segundos,
		            textoTiempo(roto).toLocal8Bit().constData(),
		            textoRiesgo(roto).toLocal8Bit().constData());

		igual("los dos leen exactamente los mismos bytes", sano.bytes, roto.bytes);
		cierto("la zona sana no esta marcada como rota", !sano.zonaRota);
		cierto("la zona rota SI", roto.zonaRota);
		cierto("la sana tarda menos de un segundo", sano.segundos <= 1);
		// El punto entero del aviso. Si los dos numeros salieran parecidos, ensenarlos no
		// serviria para decidir nada.
		cierto("la rota tarda MUCHO mas: al menos 3 s por bloque roto",
		       roto.segundos >= 3);
		// EN PROPORCION, no en segundos absolutos: la diferencia depende del grano del
		// mapa, y una resta fija ("al menos 3 s mas") ataba el banco a un grano concreto.
		// Lo que importa no es cuantos segundos, es que un numero sea VARIAS VECES el otro:
		// si salieran parecidos, ensenar los dos no serviria para decidir nada.
		cierto("y la diferencia es grande, no cosmetica: al menos el triple",
		       roto.segundos >= sano.segundos * 3);
		cierto("el riesgo se dice distinto", textoRiesgo(sano) != textoRiesgo(roto));

		std::printf("\n=== 6. el tiempo cuenta BLOQUES, no bytes ===\n");
		// Contar por sector daria numeros disparatados: 64 KB rotos son 128 sectores, o sea
		// mas de seis minutos, cuando el disco los reintenta como un bloque. El coste tiene
		// que crecer con los BLOQUES del mapa.
		const CosteLectura unBloque = calculaCoste(m, 105 * MB, G);
		const CosteLectura cuatro = calculaCoste(m, 105 * MB, 4 * G);
		igual("un bloque roto", unBloque.bloquesRotos, 1);
		igual("cuatro bloques rotos", cuatro.bloquesRotos, 4);
		cierto("el tiempo crece con los bloques, no de golpe",
		       cuatro.segundos > unBloque.segundos && cuatro.segundos <= unBloque.segundos * 5);

		std::printf("\n=== 7. una zona media: parte rota, parte sana ===\n");
		{
			// 2 MB a caballo del borde: 1 MB sano y 1 MB roto. Tiene que salir 'zonaRota'
			// aunque la mayoria este bien — el aviso es sobre el riesgo, no sobre la
			// proporcion.
			const CosteLectura mixto = calculaCoste(m, 99 * MB, 2 * MB);
			cierto("una zona a medias cuenta como ROTA", mixto.zonaRota);
			cierto("y solo cuenta como rotos los bytes que lo son",
			       mixto.bytesRotos > 0 && mixto.bytesRotos < mixto.bytes);
		}

		std::printf("\n=== 8. lo que no revienta ===\n");
		{
			const CosteLectura cero = calculaCoste(m, 0, 0);
			igual("span cero da coste cero", cero.bytes, 0);
			cierto("y no marca riesgo", !cero.zonaRota);
			MapaModelo vacio;
			const CosteLectura sinMapa = calculaCoste(vacio, 0, 1024);
			igual("sin mapa, los bytes siguen contando", sinMapa.bytes, 1024);
			cierto("y no se inventa dano", !sinMapa.zonaRota);
			cierto("el coste SIEMPRE se anuncia como estimacion", cero.estimado && sinMapa.estimado);
		}

		QFile::remove(ruta);
	}

	std::printf("\n");
	if (fallos == 0) { std::printf("BANCO zoom: TODO CUADRA\n"); return 0; }
	std::printf("BANCO zoom: %d FALLO(S)\n", fallos);
	return 1;
}
