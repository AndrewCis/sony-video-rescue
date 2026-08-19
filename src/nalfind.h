#ifndef NALFIND_H
#define NALFIND_H

#include <string>
#include <vector>

#include "common.h"

class SpsInfo;

// v0.4 paso 9 — SEGMENTADOR H.264 SIN MARCADORES AUD.
//
// Por que existe, con la premisa ya corregida (la mia estaba mal):
//
// El camino clasico de untrunc NO depende de los AUD y ya sabe recorrer NALs con
// prefijo de longitud: NalInfo::parseNal lee los 4 bytes y getSizeAvc1 encadena hasta
// que SliceInfo dice que empezo otra imagen. Lo que NO sabe hacer es BUSCAR el comienzo
// de un fotograma: solo sabe CONFIRMAR uno que ya le den, y esa confirmacion es
// debilisima (avc1 solo exige que el primer byte sea 0).
//
// El que si depende de los AUD es el camino Sony: para HEVC tiene findHevcAccessUnit-
// Offsets, que recorre por longitud, pero para H.264 no tiene equivalente y cae siempre
// en findAudOffsets, que busca literalmente el patron de 5 bytes. Y hay camaras enteras
// que no escriben AUD — medido: un Canon EOS 70D no escribe NI UNO, ni en los ficheros
// sanos ni en los rotos. Los sanos abren solo porque conservan su indice.
//
// Este modulo aporta las dos piezas que faltaban, y NADA MAS: recorrer y buscar. No
// repara, no escribe y no toca el estado global. Nace aislado a proposito para poder
// medirlo contra verdad conocida antes de dejarlo cerca del camino que produce el
// fichero que se lleva el usuario.
//
// La medida que sostiene el diseno (barrido byte a byte dentro de video comprimido,
// ventana de 258.948 B donde el unico comienzo verdadero es el fotograma siguiente):
//
//     cadena de 1 NAL  -> 3 falsos positivos en los primeros 6,7 KB
//     cadena de 2 NALs -> CERO
//     cadena de 3 NALs -> CERO
//
// Es la trampa 37 de la BITACORA por fin cuantificada: un solo NAL "bien formado" no
// prueba nada, porque dentro de video comprimido hay bytes que valen como cabecera por
// puro azar. Lo que no ocurre por azar es que la longitud del primero caiga EXACTAMENTE
// donde empieza otro que tambien vale, tres veces seguidas.

struct AvcUnit {
	off_t off = 0;          // offset absoluto donde empieza la unidad de acceso
	uint32_t size = 0;      // bytes de la unidad entera (todos sus NALs)
	bool keyframe = false;  // contiene un slice IDR
	int nals = 0;
};

struct AvcWalk {
	std::vector<AvcUnit> units;
	off_t consumed = 0;        // bytes recorridos sin un solo fallo desde el inicio
	std::string stop;          // por que paro: "fin", "cabecera invalida", "longitud fuera de rango"...
	int length_size = 4;
	bool used_sps = false;     // false => se degrado a "1 NAL VCL = 1 unidad de acceso"
	int bad_at_nal = -1;       // indice del NAL que rompio el recorrido, -1 si acabo limpio
	off_t padding = 0;         // relleno de alineacion saltado ENTRE NALs (no cuenta como dato)
};

// Recorre NALs por longitud desde data[0], que se ASUME comienzo de NAL, y agrupa en
// unidades de acceso.
//
// 'sps' puede ser nullptr: entonces se degrada a "1 NAL VCL = 1 unidad", que es
// exactamente lo que miden las dos familias de .MOV que quedaron sin recuperar. La
// degradacion esta desde el principio y no como parche posterior, porque con un SPS de
// OTRA camara SliceInfo puede partir de mas o de menos, y eso es peor que no partir.
//
// 'max_units' = 0 significa sin tope.
//
// TOPE AUTO-CALIBRADO DE TAMANO. Lo destapo la verificacion cruzada contra ocho ficheros
// SANOS de la biblioteca real: cuadraba en cinco y en tres no, y el fallo era siempre el
// mismo — el recorrido iba bien decenas o centenares de muestras, entraba en un trozo de
// OTRA pista entrelazada (audio, timecode), leia cuatro bytes cualesquiera como longitud y
// se tragaba de golpe 4,6 MB / 17,6 MB / 67,4 MB. A partir de ahi todo lo demas se
// desalinea.
//
// Un tope FIJO no sirve: 4,6 MB es absurdo en 1080p (mediana medida 129 KB) y perfectamente
// normal en 4K (mediana 406 KB). Asi que el tope se aprende del propio fichero: tras las
// primeras unidades se toma su mediana y se rechaza cualquier NAL que la supere por mas de
// 'size_ratio' veces. Dentro de una misma grabacion los fotogramas se parecen entre si —esa
// es toda la idea—, y 20x es deliberadamente generoso: un keyframe rara vez pasa de 5x un
// fotograma normal.
//
// Rechazar no es rendirse: el recorrido para ahi y el llamante se reengancha con
// avcFindStart, que es justo lo que hay que hacer al toparse con otra pista.
// 'size_ratio' = 0 apaga el tope.
//
// 'learned_io' permite CONSERVAR el tope entre llamadas, que es lo que hace falta cuando se
// recorre un fichero grande por ventanas: si cada ventana volviera a aprender de cero, sus
// primeras unidades quedarian sin proteger — y una ventana que arranca justo encima de otra
// pista no llega a aprender nada. Entra 0 = "todavia no se sabe"; sale con el tope aprendido.
// 'aligned_io' conserva, igual que el tope, algo que solo se puede APRENDER del fichero: que
// esta camara empieza cada muestra en una frontera de 8 bytes y rellena el hueco con ceros.
// Importa saberlo porque el relleno mas el prefijo siguiente pueden formar un NAL que parece
// valido y no existe (medido: en el offset 517127 de un 720p real salia un 'SPS' de 295
// bytes). Mientras no se sepa que el fichero alinea no se puede descartar ese NAL, porque en
// una camara que NO alinea seria autentico. En cuanto se sabe, la frontera manda.
// Entra false = "todavia no consta"; sale true si se vio relleno de alineacion.
AvcWalk avcWalk(const uchar* data, size_t len, off_t base,
                const SpsInfo* sps, int length_size = 4, size_t max_units = 0,
                int size_ratio = 20, uint32_t* learned_io = nullptr,
                bool* aligned_io = nullptr, uint32_t* min_io = nullptr);

// Busca hacia delante el proximo comienzo plausible de unidad de acceso, exigiendo una
// cadena de 'chain' NALs encadenados por longitud. Devuelve el offset ABSOLUTO, o -1.
//
// Para que sirve: reengancharse despues de una region ilegible o despues de un trozo de
// otra pista (audio PCM, timecode) sin tener ni indice ni marcadores. Medido: tras el
// corte de un recorrido en un Canon real, exigiendo cadena de 3 aparece UN SOLO
// candidato en 192.320 bytes de PCM+timecode+relleno, y es el sitio exacto.
//
// 'max_nal' (0 = sin tope) aplica el MISMO criterio de tamano que el recorrido. Sin el, la
// busqueda y el recorrido discrepan: la busqueda acepta un comienzo que el recorrido va a
// rechazar acto seguido, y el resultado es peor que no reengancharse — un comienzo falso
// consume el sitio del bueno. Medido: en un .MOV sano la cadena de 3 aceptaba un comienzo
// 30 KB antes del real, y ahi se paraba todo.
//
// 'aligned' = ya consta que este fichero empieza cada muestra en frontera de 8 bytes (lo
// aprende el recorrido, ver avcWalk). Cuando consta hace dos cosas: descarta de entrada los
// candidatos que no caen en frontera —ocho veces menos sitios que mirar—, y salta el relleno
// ANTES de leer en vez de despues de fallar. Lo segundo es lo que importa: sin ello, el byte
// de relleno mas el prefijo siguiente forman a veces un NAL que se lee perfectamente y no
// existe, la cadena lo sigue, se rompe dos NALs mas alla y el comienzo BUENO queda
// descartado. Medido en un 720p real: costaba exactamente una muestra de 414, y desde ahi
// todo lo demas quedaba corrido.
//
// 'min_nal' (0 = sin suelo) es el SIMETRICO de 'max_nal', y faltaba. El techo protege de
// tragarse medio fichero como si fuera un fotograma; el suelo protege del error contrario y
// mas dificil de ver: aceptar un comienzo falso que produce "fotogramas" ridiculos. Medido en
// un .MOV real: en el PRIMER reenganche —el unico que la prediccion del salto no puede cubrir,
// porque todavia no hay salto aprendido— la busqueda cayo dentro del PCM casi en silencio,
// donde tres NALs falsos de 260 B encadenaban perfectamente. La mediana de lo ya recorrido era
// 6.809 B. El recorrido siguio, metio tres unidades fantasma y dejo TODO corrido tres
// posiciones: 30 muestras correctas de 1.926, con un recorrido de aspecto sanisimo.
off_t avcFindStart(const uchar* data, size_t len, off_t base,
                   int length_size = 4, int chain = 3, uint32_t max_nal = 0,
                   bool aligned = false, uint32_t min_nal = 0);

// lengthSizeMinusOne + 1 leido de un 'avcC'. 0 si no se pudo. El camino clasico lo tiene
// FIJO a 4 y nunca lee ese byte (avc-config.cpp salta de la version al numero de SPS),
// asi que hoy acierta por casualidad estructural, no por leerlo.
int avcLengthSizeFromConfig(const uchar* avcc, size_t len);

// Lo que el recorrido de un fichero entero encontro. Se devuelve para que la REPARACION
// pueda construir el indice con EXACTAMENTE lo mismo que enseña el diagnostico: si fueran
// dos recorridos distintos, lo que mide '-avc-walk' dejaria de decir nada util sobre lo que
// hace la reparacion en cuanto uno de los dos cambiara.
// Un trozo del fichero que el recorrido SALTO. Casi siempre es la otra pista entrelazada,
// o sea EL AUDIO — y por eso esto no es un residuo del diagnostico sino un dato:
//
// El audio PCM no se puede buscar. No tiene cabeceras ni marcadores; cualquier secuencia de
// bytes es PCM valido, asi que no hay nada que reconocer. La unica forma de encontrarlo es
// saber donde NO esta el video, y eso es exactamente lo que el recorrido acaba de medir
// byte a byte. Medido en un .MOV real: 94 huecos de ~95.400 bytes, uno cada 30 fotogramas
// — y 96.000 bytes son medio segundo de 48 kHz estereo de 16 bits.
struct AvcGap {
	off_t off = 0;
	off_t size = 0;
	int after_units = 0;   // cuantas unidades de video se llevaban recorridas al llegar aqui
};

struct AvcFileWalk {
	std::vector<AvcUnit> units;
	std::vector<AvcGap> gaps;  // lo que se salto, para que la reparacion pueda ir a por el audio
	off_t start = 0;          // por donde se empezo de verdad
	int reengages = 0;
	off_t skipped = 0;        // bytes saltados (otras pistas entrelazadas, relleno)
	std::string stop;
	int length_size = 4;
};

// DIAGNOSTICO ('-avc-walk'). Recorre un fichero entero y, cuando tiene 'moov', contrasta
// lo que encuentra contra la tabla de muestras del propio fichero.
//
// Ese contraste es el punto: un segmentador solo vale si sobre un fichero SANO devuelve
// los mismos offsets y los mismos tamanos que declara su indice — identicos, no
// parecidos. Mientras no exista esa prueba, "parece que funciona" no significa nada.
//
// start_at < 0 = decidir solo (primera muestra del indice si lo hay; si no, buscar).
// Devuelve 0 si el recorrido cuadra con la verdad conocida (o si no habia con que
// comparar y el recorrido acabo limpio), 1 si no.
//
// 'out' (opcional) recibe lo encontrado, para que la reparacion pueda construir el indice
// con el mismo recorrido que el diagnostico acaba de enseñar por pantalla.
//
// 'ref_path' (opcional) es un fichero SANO DE LA MISMA CAMARA del que sacar el SPS cuando
// el roto no tiene 'moov' — que es justo el caso en el que se repara. Sin SPS no se puede
// leer la cabecera de un slice, y sin eso el recorrido cae en la regla degradada "1 NAL de
// imagen = 1 fotograma": exacta en las camaras de un slice por imagen, equivocada por
// cuatro en las que usan varios. O sea que precisamente el fichero que hay que rescatar es
// el que no puede decir como trocea sus imagenes.
//
// Prestarselo a la referencia es legitimo aqui y no en general: el contrato de esta
// herramienta ya es "dame un clip sano de la misma camara". Con uno de OTRA camara la
// cabecera del slice se lee mal y el corte sale peor que degradado, asi que solo se usa si
// el propio fichero no trae el suyo, y se dice en voz alta de donde salio.
int avcWalkReport(const std::string& path, off_t start_at, int chain,
                  AvcFileWalk* out = nullptr, const std::string& ref_path = "");

#endif // NALFIND_H
