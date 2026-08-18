# PLAN v0.4 — De "no perder" a "ganar capacidad"

> Documento vivo. Ultima actualizacion: **2026-08-16**.
> Estado: **CERRADO** salvo el paso 15 (clonador en C++), que necesita hardware que falle.
> Lo que vino despues esta en **`PLAN-v0.5.md`**.
> **Bloque 1 ✅** (`d95bb3b`). **Bloque 2 ✅** — los cinco pasos, incluido el 10, que
> era el más arriesgado: `-avc-rebuild` lleva a c0876 de **0 % a 1767 MB**. **La GUI ✅**, con
> diez modos y un banco que la ejecuta sin pantalla. Queda el clonador en C++ (paso 15) y
> lo que solo puede cerrar Juan mirando.
>
> Este plan nace del rescate real de 2026-08-05/16 (1015 clips de un disco moribundo,
> 538.4 GB entregados) y de **dos revisiones multiagente con verificación adversarial**
> (19 + 13 agentes). No es una lista de deseos: cada paso sale de un fallo que se pisó
> con datos reales, y el orden es por daño evitado, no por comodidad.

---

## Cómo se ordenó (los tres criterios)

1. **Primero dejar de perder, después ganar.** Un arreglo de corrección protege TODO lo
   que ya funciona; una capacidad nueva solo añade. Con un disco que se muere, una
   corrida abortada cuesta horas irrepetibles.
2. **Preferir lo verificable HOY.** El disco dañado está desconectado a propósito
   (reporta `Predictive Failure`). Un paso que no se puede medir aquí se pospone,
   por muy atractivo que sea.
3. **Lo arriesgado, con red.** Lo que toca el camino de reparación va después de que el
   programa sepa comprobarse a sí mismo, no antes.

---

## Bloque 1 — Corrección ✅ COMPLETO (commit `d95bb3b`, 2026-08-16)

Ocho arreglos planificados + **tres que encontró la revisión adversarial**, dos de ellos
regresiones introducidas por este mismo diff. Todos **medidos**, ninguno razonado.

### Lo que mataba o falseaba una corrida entera

| # | Qué | Medida |
|---|---|---|
| 1 | `mp4meta` desbordaba con un `largesize` cercano a 2⁶⁴ (comprobación por SUMA) | `EXIT=-1073741819`, 0 líneas → `EXIT=0`, 16 líneas |
| 2 | `-ref-auto` moría con un fichero sin `moov` (`logg(ET)` → `exit(1)`, incatchable) | corrida abortada → candidato descartado y sigue |
| 3 | La autocomprobación se ejecutaba con `-dw`, y mentía en **las dos direcciones** | falsa alarma / aprobaba un trabajo del que no escribió un byte |
| 4 | La comprobación callaba que no pudo estimar cuántos fotogramas había | media comprobación silenciosa → lo dice en voz alta |
| 5 | Rutas con tilde/ñ (trampa 51 reintroducida, incluida la función que ESCRIBE) | `imagén.img` → "no se pudo leer el censo" → funciona |

**Sobre el 5**: además `libraryTag` leía cinco dígitos fijos cuando `idxTag` escribe
`c%04d` (cuatro **mínimo**), así que desde el clip 10000 `-verify` daba FALTA y la
reanudación re-extraía lo que ya estaba bien. Para 0..9999 no cambia ningún nombre.

### Lo que corrompía el fichero que te llevas

| # | Qué | Medida |
|---|---|---|
| 6 | El `stss` declaraba sincronismos falsos (el GOP dura más que un bloque rtmd) | c0844: **26 entradas, 13 falsas → 13 entradas, las 13 reales** |
| 7 | `countAudMarkers` contaba basura como AUD (no validaba la carga) | huella **66 KB/f → 292 KB/f** (real 305) |
| 8 | `GlobalStateGuard`: RAII sobre 12 globales (salvar tres a mano no bastaba) | *sin medir — ver honestidad abajo* |

### Lo que encontró la revisión adversarial (y era mío, de este diff)

| # | Qué | Medida |
|---|---|---|
| 9 | **Fuga de descriptores** en `mp4ExtractRange`, regresión del arreglo 5 | antes: 507 fallos, **0 ficheros con contenido** · ahora: 600 fallos, **10 con contenido** |
| 10 | `mdats.front()` sin comprobar vacío → `abort()`, que ningún `catch` ve | un sector de 512 B a ceros sobre la cabecera del `mdat` bastaba: `exit 3` → `EXIT=0` |
| 11 | Suelo del `stss`: si `keyframes_` queda vacío se poda la tabla entera | dejar de mentir en 13 sitios se convertía en mentir en 780 |

El 9 es el importante: los 10 ficheros perdidos estaban en zona **perfectamente
legible**. "Unos cuantos clips ilegibles" se convertía en "a partir del clip N no se
salva nada", justo en una pasada de 1015 clips sobre un disco que se muere.

### Verificación

- **Arnés byte-idéntico en CUATRO corridas separadas**, aisladas a propósito para saber
  qué tanda movía qué: 01:53 (rutas), 02:07 (2,3,6), 02:19 (7,8), 03:18 (la revisión).
  Siempre `912/832/686/847/846/357/912`.
- Selftest OK · `check-censo.ps1` CORRECTO.
- `-verify` sobre el censo real de 1015 clips: **456 exactos, 0 truncados** (los 559 que
  faltan están en un disco desconectado, no perdidos).
- **`dist/` actualizado**: servía un binario de **hace 7 versiones**, sin `-ref-auto`,
  `-repair-auto`, `-verify` ni `-no-check` — la GUI no podía llamar a nada de v0.3b/c.

### ⚠️ Honestidad sobre lo que NO se comprobó

Copiado del informe de revisión, sin suavizar:

- **El arreglo 8 no se midió.** Se aceptó por lectura de código, y tampoco se consiguió
  reproducir el síntoma exacto que lo motivaba.
- El arreglo 3 **no se ejercitó en el camino MPEG-TS**.
- `libraryTag` no se probó con nombres límite (`c0`, `c99999`, sin dígitos).
- **El arnés solo ejercita Sony HEVC.** Todo lo que estos cambios tocan en el camino
  genérico, TS, `-extract`, `-verify` y perfiles sale byte-idéntico **sin estar probado**.
  "Byte-idéntico" no es "verificado": es "no rompí lo que el banco sí mira".

### ⚠️ Y lo que no se comprobó del bloque 2 *(se adelanta aquí a propósito: si vas a leer una sola sección de este documento, que sean las dos juntas)*

- ✅ **Ya está conectado a la reparación** (`-avc-rebuild`, paso 10): c0876 pasa de 0 % a
  1767 MB y 148 s de 4K, verificado decodificando el fichero **entero**. Lo que sigue
  abierto ahí es el **audio**: ese camino solo reconstruye vídeo.
- ⚠️ **El "14 de 14" era una muestra sesgada** — los catorce primeros por orden alfabético, o
  sea todos de la misma cámara. Sobre la biblioteca ENTERA (434 ficheros H.264 sanos) eran
  **189**. Los fallos venían por familias, se arreglaron las cuatro, y el barrido completo da
  ahora **374 de 434** exactos (**392 dentro de dos muestras**). Reproducible con
  `sh barrido-nal.sh`. Lo que queda abierto sigue siendo lo mismo de siempre: **cada
  reenganche es una oportunidad de caer en un comienzo falso.**
- ⚠️ **Sin `moov` no hay SPS, y sin SPS el recorrido no sabe trocear.** Es justo el caso en
  el que se repara. Por eso `-avc-rebuild` se lo pide ahora a la REFERENCIA — y por eso la
  referencia tiene que ser de la **misma cámara**, no solo del mismo formato. Con una cámara
  multi-slice y sin ese dato el resultado sale con cuatro veces los fotogramas **y abre
  igual**. El log lo dice en cada corrida (`cabecera de slice: si/NO`).
- **`lengthSizeMinusOne` se lee pero no se usa** para cambiar el recorrido del camino
  clásico: el cambio es inerte a propósito. Y no hay ningún fichero con prefijo distinto de
  4 con el que probarlo.
- **El arreglo del doble conteo del olfateador no se pudo demostrar.** Es correcto por
  construcción (los bytes de la costura ya no se examinan dos veces), pero sobre el material
  del banco la huella sale **idéntica** antes y después, así que no hay medida que lo
  respalde. Haría falta fabricar un fichero con un SPS plantado justo en la costura de los
  8 MB — está especificado en `casos/investigacion-2026-08-16/` y no está hecho.
- **`-check-full` sobre 4 GB tarda minutos** y no tiene tope; en una biblioteca entera eso
  no es usable tal cual.
- **c0937 y c0973 siguen sin diagnóstico.** Se sabe que pierden ~90 % del vídeo con un 2-3 %
  de bytes dañados, y se descartaron el desplazamiento y una etiqueta mentirosa. No se sabe
  por qué.

### ⚠️ Y lo que no se comprobó de la GUI

- **Cómo se VE.** El banco sin pantalla mide el contrato interfaz↔motor —el comando
  generado, que es texto comparable— y si cada control está visible y habilitado. No mide el
  aspecto, ni el tamaño de los controles, ni si el flujo tiene sentido. Eso sigue siendo del
  ojo de Juan, y los cinco modos nuevos **nadie los ha visto funcionar de punta a punta**.
- **La detección automática de formato sigue sin observarse funcionando** (viene de antes).
- Tres hallazgos de la auditoría quedaron **medidos y anotados, no arreglados**: `clampInt`
  recorta a `INT_MAX` en vez de decir "no se sabe" —justo lo contrario de lo que hace su
  módulo hermano en el mismo commit—; un porcentaje de daño ilegible se pinta como 0 %, el
  valor más tranquilizador posible; y las filas "(sin espacio)" se cuentan como extraíbles
  aunque el motor ya haya dicho que no caben.
- **`readAllCensuses` no se usa desde la interfaz** todavía: los censos se leen uno a uno.

---

## Bloque 2 — Capacidad ✅ COMPLETO (verificable sin el disco dañado)

| paso | qué | estado |
|---|---|---|
| 9 | Segmentador H.264 sin AUD (módulo aislado + `-avc-walk`) | ✅ **374 de 434** sanos exactos (el "14 de 14" era muestra sesgada: eran 189) |
| 10 | Conectarlo a la reparación | ✅ **`-avc-rebuild`**: c0876 pasa de 0 % a 1767 MB, verificado decodificando entero |
| 11 | `src/census.{h,cpp}` | ✅ hecho (movimiento puro, `-verify` da los mismos 456) |
| 12 | `-recovery-plan` (pieza C) | ✅ **hecho y reproduce el caso real** |
| 13 | Limpieza de huella y emparejador | ✅ hecho (3 de 4; falta el colapso de `-dst`) |

De propina, dos comandos de diagnóstico que no estaban en el plan y que hicieron falta al
medir: **`-check`** y **`-check-full`**, que responden "¿este clip está bien?" sin repararlo.

### ⚠️ Corrección de 2026-08-16 (tarde): el "14 de 14" era una muestra sesgada

Todo lo que viene debajo de este recuadro se escribió sobre **catorce** ficheros sanos que
cuadraban muestra a muestra con su índice. Eran **los catorce primeros por orden
alfabético**, y como el nombre de estos ficheros empieza por la fecha de grabación, los
catorce eran de la misma cámara y de la misma semana. Al pasarlo por los **434** ficheros
H.264 sanos de la biblioteca, cuadraban **189**.

La medida no estaba mal calculada. Estaba bien calculada sobre una muestra que no medía lo
que decía medir. **Una muestra elegida por comodidad hereda el sesgo de la comodidad**, y el
orden alfabético aquí está correlacionado con todo — cámara, fecha, resolución, ajustes.

Lo que salvó el diagnóstico es que los 245 fallos **no eran ruido, eran estructura**:

| patrón | cuántos | qué pasaba |
|---|---|---|
| les falta exactamente **1** muestra de miles | 12 | borde final, esencialmente correctos |
| **0** de N (Sony 1080p) | ~70 | cámara de 4 slices por imagen |
| **1 o 2** de N (720p) | ~130 | alinea cada muestra a 8 bytes y rellena con ceros |
| parciales | 24 | reenganches |

Cuando los fallos se agrupan por cámara no hay que afinar nada: hay que ir a mirar qué hace
distinto esa cámara. Las causas están en las trampas **96 a 102** de la BITÁCORA, y hay un
hilo que las une: **datos falsos que se leen sin dar error**. Un camino de código apagado que
devuelve el resultado del otro; un SPS que se decodifica mal y no se queja; relleno que forma
un NAL perfectamente válido y que no existe. Ninguna de las cuatro cosas producía un fallo:
producían un resultado plausible y equivocado.

Después de arreglarlas, **las cuatro familias cuadran**:

| fichero | antes | ahora |
|---|---|---|
| Sony 1080p `c0623` | 0 de 1.560 | **1.560 de 1.560** ✅ |
| 720p `c0692` | 0 de 26.580 | **26.580 de 26.580** ✅ |
| 720p `c0765` | 1 de 414 | **414 de 414** ✅ |
| Canon 70D `c0967` | 11.519 de 11.520 | **11.520 de 11.520** ✅ |

Ese último es el que más enseña: llevaba todo el día en 11.519 de 11.520 y se estaba dando
por un borde inevitable. Era la misma causa raíz asomando pequeña. **Vale la pena perseguir
el uno de once mil.**

### El barrido completo, con el segmentador arreglado

**374 de 434 ficheros sanos cuadran muestra a muestra** (eran 189). El barrido es
reproducible: `sh barrido-nal.sh`.

De los 60 que aún no cuadran:

| | cuántos | |
|---|---|---|
| les falta 1 o 2 muestras **de miles** | 17 | prácticamente exactos |
| cuadran todas pero sobra/falta una unidad | 1 | |
| se pierden pronto (≤30 muestras) | 9 | el recorrido se desalinea en un reenganche |
| parciales | 33 | |

O sea **392 de 434 dentro de dos muestras**. Lo que queda es la limitación conocida desde el
principio y que sigue sin cerrarse: **cada reenganche es una oportunidad de caer en un
comienzo falso**, y desde ahí el recorrido sigue produciendo unidades de tamaño creíble que
ya no cuadran — el error que no se ve.

⚠️ Los cinco clips `_huecos` de la carpeta **no cuentan**: son los pacientes dañados del
rescate real, les faltan bytes de verdad. El script los lista aparte a propósito.

---

### Paso 9 — Segmentador H.264 sin AUD *(histórico: escrito con la muestra de 14)*

Cierra **la limitación conocida más gorda del camino genérico** (trampa 59) y explica
**4 de los 16 clips no recuperados** del rescate real.

**Premisa corregida por la investigación** (yo la tenía mal): el camino clásico **ya
recorre NALs por longitud** (`nal.cpp:27-28`, `avc1.cpp:42-113`). Lo que no sabe hacer es
**buscar** el comienzo de un fotograma cuando no hay AUD que se lo marque.

Dos tapones medidos, los dos anteriores al segmentador:

1. **El chunk PCM se coloca sin leer un byte del paciente**: `chunkStartLooksInvalid`
   devuelve `false` cuando `last_track_idx_ == -1`, y se traga **192.312 bytes** que
   están dentro del primer fotograma.
2. **El segundo fotograma se rechaza por estadística**: 745.848 B superan el límite
   aprendido de 559.700, y `avc1` **no tiene la válvula `g_allow_large_sample`** que sí
   tiene `hvc1`.

Forma: **módulo aislado + comando de diagnóstico** primero. Se mide contra verdad
conocida (la biblioteca de `P:`) antes de tocar nada del camino de reparación.

**Resultado medido** (`src/nalfind.{h,cpp}` + `-avc-walk`), contrastando cada fichero contra
su propio índice — muestras **idénticas**, mismo offset y mismo tamaño, no parecidas:

| fichero sano | muestras | reenganches | resultado |
|---|---:|---:|---|
| c0936 (Canon 70D 1080p) | 76 | 2 | **76 de 76** ✅ |
| c0903 (1080p) | 408 | 13 | **408 de 408** ✅ |
| c0632 (1080p) | 426 | — | **426 de 426** ✅ |
| c0798 (4K) | 564 | — | **564 de 564** ✅ |
| c0883 (4K) | 598 | — | **598 de 598** ✅, y 20 de 20 keyframes como IDR |
| c0880 (4K) | 1518 | — | **1518 de 1518** ✅ |
| c0885 (4K) | 4087 | — | **4087 de 4087** ✅ |
| c0963 (1080p) | 6426 | **214** | 1890 de 6426 ❌ |
| c0996 (Canon 70D 1080p) | 5148 | **214** | 72 de 5148 ❌ |

### ✅ Cerrado: 14 de 14 tras predecir el reenganche *(sobre la muestra sesgada — ver el recuadro de arriba)*

La tabla de arriba es de **antes**. La verificación cruzada destapó que con muchos
reenganches el recorrido se desalineaba, y la causa se midió exacta:

```
el índice decía   off 12459080 size 374208
el recorrido dio  off 12455236 size 3844      <- 3.844 bytes antes, y de 3.844 bytes
```

Un solo reenganche cayó pronto, metió una "unidad" de 3.844 B donde la mediana son 133 KB,
y desde ahí **todo quedó corrido una posición**. El error que no se ve.

La salida no era afinar la búsqueda sino **no tener que buscar**: una cámara entrelaza sus
pistas con un ciclo regular, así que el hueco es casi siempre el mismo — medido, **212 de
214 reenganches saltaban exactamente 192.288 bytes**, y la aritmética cantaba el sitio bueno
(`12266792 + 192288 = 12459080`). Ahora se **predice y se comprueba**; solo si la predicción
no encadena se busca a ciegas. Lo que la hace segura es la comprobación, no cuántas veces se
haya visto el salto — por eso basta una observación, y exigir tres tenía un coste real: la
protección se activaba justo después del fallo que debía evitar.

**Resultado: 7 de 9 → 14 de 14.** `c0963` pasó de 1890 de 6426 a **6426 de 6426**.
*(El arreglo es real y sigue en pie; la cifra medía una muestra sesgada. La de verdad, sobre
los 434 sanos, era 189 — y hoy es 374.)*

---

⚠️ *(Histórico, antes de la predicción.)* **Siete de nueve, no nueve de nueve — y la
verificación cruzada es la que lo destapó.** Con dos ficheros parecía perfecto. La correlación es nítida: **acierta exactamente mientras no tenga
que reengancharse mucho** (2 y 13 reenganches → perfecto; 214 → se desalinea). Cada
reenganche es una oportunidad de caer en un comienzo falso, y a partir de ahí el recorrido
sigue produciendo unidades de tamaño creíble pero ya no cuadran con el índice. Ese es el
límite conocido, y la dirección para mejorarlo: aprender la periodicidad del entrelazado en
vez de buscar a ciegas cada vez.

Dos fallos reales que salieron de esa verificación y que ya están arreglados:

1. **No había tope de tamaño de NAL.** Al entrar en un trozo de otra pista, el recorrido leía
   cuatro bytes cualesquiera como longitud y se tragaba 4,6 / 17,6 / **67,4 MB** de golpe. Un
   tope fijo no vale (4,6 MB es absurdo en 1080p y normal en 4K), así que se **aprende del
   propio fichero**: la mediana de las primeras unidades por 20, y se conserva entre ventanas.
2. **La búsqueda y el recorrido usaban criterios distintos**, así que la búsqueda proponía un
   comienzo que el recorrido rechazaba acto seguido — y como volvía a proponer el mismo, se
   rendía con "no se pudo avanzar". Ahora comparten el tope y la búsqueda arranca en el byte
   siguiente. Solo con esto, c0903 pasó de **30 de 408 a 408 de 408**.

Y sobre los `.MOV` que el motor recupera hoy al 0 %:

| clip | hoy | el segmentador recorre |
|---|---|---|
| c0876 | **0 %** | 4447 unidades · 149 keyframes · **1,7257 GB de 1,72597 GB** |
| c0877 | 13 % | 2549 unidades · 85 keyframes · 1012,88 MB de 1013,15 MB |
| c0887 | 68 % | 6242 unidades · 208 keyframes · 2,42 GB de 2,49 GB |

El reenganche por cadena acierta el sitio exacto: tras el corte en 8226652 encuentra
8418972 = 8226652 + 192192 + 120 + 8.

**Y salió gratis un segundo detector de fantasmas**, independiente de la alineación
(trampa 70): un fotograma pesa lo que pesa. Mediana ~406 KB en los rotos reales; **81,6 MB**
en c0888, el fantasma conocido. Ojo con el criterio — comparar el mayor con la mediana NO lo
ve (da razón 3, que parece sanísima) porque ahí *toda* la distribución es absurda; se mira la
escala absoluta.

⚠️ **Lo que esto NO significa:** que c0876 se recorra entero no quiere decir que salga un MP4
reproducible. Significa que los fotogramas están ahí y se sabe dónde. Convertirlo en fichero
es el paso 10.

> 📐 **Antes de escribir una línea, lee `casos/investigacion-2026-08-16/LEEME.md`.**
> Ahí está la anatomía del Canon EOS 70D ya medida byte a byte: el ciclo real del `mdat`
> (`[PCM 192.192][tmcd 120][8 ceros][30 fotogramas]`), que el 70D en 1080p graba **ALL-I**
> y no escribe **ni un AUD**, que el `moov` va **delante**, y —lo que decide el diseño— que
> **la cadena de 3 NALs da cero falsos positivos** y el reenganche a ciegas acierta el
> offset exacto. También que los rotos son **dos familias** (una sin AUD y otra Nikon con
> AUD) y que había **referencias sanas sin usar** (`c0878-c0886`), con el SPS de `c0883`
> idéntico byte a byte al del `mdat` de c0876.
>
> Y un bug latente que cae dentro de este paso: **`lengthSizeMinusOne` nunca se lee** —
> `AvcConfig::decode` hace `start += 4` y hoy acierta por casualidad estructural.

### Paso 10 — Conectar el segmentador a la reparación ✅

**`-avc-rebuild <ok.mp4> <roto>`** (`src/avcrebuild.cpp`). El índice ya no se adivina: se
**lee** del propio fichero recorriendo sus NALs. La referencia solo aporta lo que el roto
perdió de verdad —el `avcC` y la escala de tiempo—, que vivían en el `moov`.

| clip | camino clásico | `-avc-rebuild` | duración | decodificado ENTERO |
|---|---|---|---|---|
| **c0876** | **2,2 MB (0 %)** | 4447 muestras · **1767 MB** | 2min 28s | **4447/4447**, 1 error |
| c0877 | 128 MB (13 %) | 2549 muestras · **1012,88 MB** | 1min 25s | **2549/2549**, 1 error |
| c0887 | 1728 MB (68 %) | 6242 muestras · **2480,35 MB** | 3min 28s | 6233/6242, 2 errores |

c0876 es el que importa: pasa de **nada** a 148 segundos de 4K. Y no es "abre y ya": los
tres se decodificaron **enteros** con `-check-full`, no por muestra. Los 9 fotogramas que le
faltan a c0887 son su 3 % de daño real.

**Un fallo que casi se cuela, y de los que no se ven.** La primera versión decía "abre y
decodifica limpio" y anunciaba **19,953 s para 4447 fotogramas** — o sea 223 fps, siete
veces más rápido. La duración se había quedado la de la *referencia* (598 muestras) porque
ni se reiniciaba `duration_` ni se llamaba a `fixTimes()`. El fichero pasaba la
autocomprobación igual: **decodificar limpio no dice nada sobre la línea de tiempo.**

**Por qué es un comando aparte y no el camino por defecto:** el recorrido **no acierta
siempre**. Sobre los 434 ficheros sanos de la biblioteca cuadraba en 189, y aunque el
arreglo de las trampas 96-98 se llevó por delante una familia entera, queda otra (720p) que
todavía no cuadra. Meterlo en
el despacho automático convertiría un acierto sin demostrar en el comportamiento normal.

⚠️ **Solo vídeo.** Este camino no reconstruye el audio, y lo dice al terminar. Para estos
tres da igual —la familia A no tiene pista de audio— pero no es una propiedad del camino.

*(Lo que sigue es el estado anterior, conservado por el análisis:)*

### Paso 10 — el tapón 2, que se quitó antes

**Hecho: el tapón 2.** `avc1` no tenía la válvula de escape que `hvc1` sí tiene
(`g_allow_large_sample`), así que con la referencia correcta el primer fotograma salía
entero —2.354.757 bytes, exacto— y el **segundo se rechazaba**: mide 745.848 B y el límite
aprendido para muestras no-clave es 559.700. La reparación moría en el 0,1271 % con **un
solo paquete**. El primero se había salvado por ser keyframe, y lo pasó por un 1,8 %.

La bandera solo se enciende con marca `XAVC`, así que el cambio es **inerte** para todo lo
demás hasta que alguien decida que ese fichero admite muestras grandes. Y conviene recordar
qué es ese límite: una estadística aprendida de **otro** fichero, no una ley del formato —
cuando la escena cambia de complejidad, corta material bueno.

**Falta lo gordo**, y es lo que de verdad recupera los `.MOV`: un camino que construya el
índice **desde el recorrido** en vez de pedirle al camino clásico que adivine dónde empieza
cada muestra. La forma correcta, por disciplina del proyecto, es **opt-in primero**: un
comando propio que produzca el fichero a partir de `avcWalk`, medido contra c0876 (donde el
recorrido ya saca 1,7257 GB de 1,72597 GB), y solo después plantearse tocar el despacho
automático. El tapón 1 —el PCM colocado sin mirar un byte del paciente, que se traga 192.312
bytes dentro del primer fotograma— vive en ese mismo camino y se resuelve solo si el índice
no sale de la referencia.

> ⚠️ **ES EL PASO MÁS ARRIESGADO DE TODO EL PLAN.** Toca el camino que produce el fichero
> que el usuario se lleva. Va después del 9 y solo con el arnés y la autocomprobación
> como red. Si el arnés se mueve un byte sin explicación, se revierte.

### Paso 11 — Extraer los lectores de censo/mapa a `src/census.{h,cpp}`

Hoy viven dentro de `extract.cpp`. Los necesitan el paso 12 y el clonador en C++
(paso 15). Refactor puro, sin cambio de comportamiento: el arnés debe salir idéntico.

### Paso 12 — Pieza C: `-recovery-plan` (plan por valor) ✅

La idea que el rescate real demostró: **recuperación guiada por contenido** convirtió 87
horas de lectura ciega en tres comandos dirigidos. Ya no vive en un `.ps1`.

**Reproduce el caso real** (`casos/rescate-2026-08/`, sin necesitar el disco):

```
censo          : 1015 clips · imagen de 599 GB
mapa           : 43 tramos ilegibles · 6491.06 MB pendientes   <- documentado: 6.491,1
dentro de video: 1157.39 MB de 6491.06 (18 %) en 22 clips
zonas          : 32 en total, 23 con video detras
las 12 primeras desbloquean 1136.14 MB de 1157.39 (98 % del valor)
```

Corrige los tres defectos del `prioridad.ps1` original: agrupa por **zona** y no por clip
(un clip con daño en dos sitios lejanos generaba un comando que abarcaba todo el hueco), no
duplica comandos cuando dos clips comparten zona, y no lleva ningún total escrito a mano.

**Y lleva dentro el contradato que lo desmiente en parte**, porque callarlo sería vender
humo: ordena como zona nº 1 la de `c1014` (459 MB) — que es exactamente la que en el rescate
real estaba **físicamente muerta y no soltó nada**, mientras una pasada de barrido sobre lo
disperso sacaba 66,5 MB frente a los 2,4 MB del ataque dirigido. Así que el comando imprime
las dos cosas: el orden por valor **y** el aviso de hacer también el barrido, primero si el
disco aguanta poco.

### Paso 13 — Limpieza de huella y emparejador ✅ (3 de 4)

La deuda "menor" de la auditoría 2026-08-08, re-verificada contra el código el 16-08 — y
**dos de las cuatro estaban mal calibradas como "menores"**:

- **casts sin acotar** al leer fichas de perfil → medido con una ficha hostil,
  `width: 1e30` da `-2147483648`, y **un `width` negativo se salta la criba dura de
  resolución** de `matchProfile`: justo la que evita el caso de la pantalla gris
  (trampa 62). No es cosmético.
- **`mute()` no silencia el `logg` del proyecto** — la macro solo mira `g_log_mode`, nunca
  `g_muted`; y `probeFingerprint` no llama a `unmute()`, así que libav se queda mudo para
  el resto del proceso.
- **el solape del sniffer NO es inofensivo**: cuenta dos veces un SPS en la costura y eso
  **derrota el umbral `best >= 2`**, que existe precisamente para exigir más de una
  coincidencia. *(La nota anterior decía "inofensivo: se vota por mayoría" — era falso.)*
- ⬜ **`-mp4-carve` con `-dst` a un fichero** sigue colapsando las salidas **reparadas**
  (`mp4.cpp:2233-2237`); lo que se arregló fue solo la ruta intermedia. **Este queda
  abierto**: `getPathRepaired` lo usan los tres caminos y también `-skip`, así que cambiar
  el nombre de salida rompe la reanudación de trabajos a medias. Necesita decidir el formato
  de nombre antes de tocarlo, y eso es decisión de producto.

Los tres primeros ✅, con caso de regresión permanente para el de los casts en
`testbed/generic/fichas-hostiles/` (antes: `-2147483648x-2147483648`; ahora: `0x0`).

Lista completa de bugs latentes, con `fichero:línea` y qué se midió y qué no, en
`casos/investigacion-2026-08-16/LEEME.md`.

---

## Bloque 3 — ⬜ ABIERTO (NO verificable en esta máquina/sesión)

### Paso 14 — Exponer v0.3b/v0.3c en la GUI ✅

**Hecho.** Nueve modos en vez de cuatro, las dos deudas de la auditoría cerradas, y la
autocomprobación sacada del log a la vista. Lo que lo hizo verificable sin poder mirar la
ventana: Qt trae el plugin `offscreen`, así que la GUI se puede **ejecutar** sin pantalla —
`gui/tests/preview_dump.cpp` crea la ventana de verdad y vuelca el comando de cada
combinación. **256 combinaciones, 16 cambiadas, y las 16 son el fallo que había que
arreglar.** Más tres piezas de lógica pura con sus bancos (370 comprobaciones).

Lo que sigue sin comprobar es **cómo se ve**: el banco mide el contrato interfaz↔motor,
que es texto comparable, no el diseño.

*(Descripción original del paso, conservada por el análisis que trae:)*

⚠️ **Corrección de premisa:** la GUI **no** está "en los tres modos originales" como
decían los documentos. Tiene **cuatro** modos y ya invoca `-tolerant`, los tres
`-*-scan`, los tres `-*-carve`, `-profile-save`, `-profile-repair` y `-fingerprint`.

Lo que de verdad falta —ninguno aparece en `buildArguments()`— es `-extract`
(+`-dst-more`/`-reserve`/`-damage-map`/`-dry-run`), `-verify`, `-ref-auto`,
`-repair-auto`, `-no-check`, `-carve-only`, `-refs`, `-profile-index`, `-profile-match`,
`-profile-quick`, `-ts-probe` y `-ts-demux`. El motor ya está desplegado en `dist/`.

Hay un **diseño completo con evidencia** (rail de tareas, visor de censo por familia,
banner de autoverificación, diálogo de confirmación construido con el propio
`-extract -dry-run` — medido en 0,1 s) en `casos/investigacion-2026-08-16/`, agente 1.
Requiere que Juan mire la ventana: se puede compilar aquí, no manejar.

### Paso 15 — Clonador en C++ (pieza E)
Sustituir `clonar.ps1`. Requiere un medio real que se porte mal para probarse de verdad.

---

## Pendientes que dependen de Juan (no los puede cerrar Claude)

| Qué | Coste | Por qué |
|---|---|---|
| **Validar H.264 con un XAVC S real** | ~10 min | Toda la videoteca es HEVC. Cierra la paridad de v0.2. MENU→Formato→XAVC S |
| Verificar en VLC los 2 clips del Nivel A sintético | minutos | Su ojo/oído es el estándar de oro |
| **Comprobar la detección automática de la GUI** | minutos | Nunca se ha observado funcionando. Caso concreto: elegir `C7418.MP4` como dañado → debe aparecer *"Detectando el formato…"* → luego *"Detectado: Sony XAVC · hevc 3840x2160 23.976 fps · modo ~12460 KB por bloque"* → la casilla de tolerancia se apaga sola → el comando pasa a `-rsv-ben` en vez de `-s -tolerant` |
| Verificar en VLC `PRUEBA-clip7.mp4` (el que validó el extractor) | minutos | Está verificado **por decodificador**, no por su ojo/oído, y el ciclo del proyecto exige lo segundo |
| Re-carvear c888 desde `H:\rescate\datos.img` | — | `ftyp` en offset no alineado: el fichero no empieza ahí (trampa 70) |
| Limpieza: `testbed/carving/flashE.img` (28.9 GB) + `flashE-out/` (~2.9 GB) | — | No están en git, solo ocupan |
| **Mirar el disco `P:`** | — | El IronWolf de 4 TB donde viven hoy los vídeos rescatados reportó **bloques defectuosos cinco veces la misma tarde** durante el rescate. Podría ser la fuente de alimentación o la controladora USB. Se avisó de palabra y nunca se registró |

## Los clips "con huecos": diagnosticados, y NO hay que repararlos a ciegas

Lo destapó la auditoría del historial: cuando Juan preguntó *"y el resto de vídeos, los 7
con huecos y los 5 dañados, podemos hacerlos reproducibles?"* se dijo que sí y se describió
la pasada de tolerancia — y luego nunca se hizo. Al ir a hacerla (2026-08-16) el diagnóstico
cambió el plan, así que queda escrito antes de tocar los ficheros.

**1. La pasada de tolerancia los DESTROZA, no los arregla.** Medido sobre `c0816`:

```
el fichero tal cual      618 muestras declaradas · 541 decodifican · 77 rotas
tras '-repair-auto'       59 fotogramas · 78,28 % de bytes sin casar
```

La razón es estructural y valía la pena entenderla: **estos clips conservan su `moov`**. El
camino de reparación reconstruye el índice desde cero recorriendo el `mdat`, o sea que tira
la información que ya tenemos. Para un fichero sin índice eso es lo único que se puede hacer;
para uno que sí lo tiene, es destruir la mitad buena.

**2. Cuatro de los cinco pasaban la autocomprobación** con un "abre y decodifica limpio",
porque la muestra son 60 fotogramas y el daño está en medio. De ahí `-check-full` (trampa 88).

**3. Y el porcentaje del nombre no predice lo que se pierde** (trampa 89):

| clip | etiqueta | fotogramas buenos | ¿cuadra? |
|---|---|---|---|
| c0577 | 3 % | 18.253 de 18.732 (97,4 %) | sí |
| c0816 (iPhone 8) | 12 % | 541 de 618 (87,5 %) | sí |
| c1014 (Canon 70D) | 12 % | 12.851 de 14.615 (88 %) | sí |
| c0937 (Canon 70D) | **3 %** | **1.266 de 11.550 (11 %)** | **NO** |
| c0973 (Canon 70D) | **2 %** | **930 de 10.014 (9 %)** | **NO** |

Dos clips con la **misma etiqueta del 3 %** pierden el 2,6 % y el 89 % del vídeo. Las
etiquetas son honestas —la densidad de ceros medida da 3,0 / 4,6 / 12,7 %— y los ficheros
miden exactamente los bytes que declara el censo, así que no hay desplazamiento. **Tres de
cinco cuadran**, luego a c0973 y c0937 les pasa otra cosa, todavía sin diagnosticar. Un
segundo método independiente dice lo mismo: el recorrido de NALs cuadra con el índice en 540
de 618 muestras del iPhone (coincide con los 541 que decodifican) y solo en 30 de 10.014 en
c0973.

**Para Juan, en concreto: tres de tus cinco clips "con huecos" están mucho mejor de lo que
parecía** —97 %, 88 % y 87 % del vídeo intacto— y no hay que tocarlos. Los otros dos (c0937 y
c0973) necesitan diagnóstico, no una pasada de reparación.

### Lo que hay que construir para estos (⬜ abierto)

Un camino **"conservar el índice y congelar lo dañado"**: en vez de reconstruir, leer el
`moov` que ya está bien, marcar las muestras que caen en zonas ilegibles, descartarlas y
congelar la línea de tiempo. Las piezas ya existen — `mp4meta` devuelve la tabla de muestras
del propio fichero (paso 9) y el motor sabe congelar (v0.1) —; falta unirlas. Es hermano del
paso 10 y comparte su riesgo: toca el camino que produce el fichero que se lleva el usuario.

---

## Estado del material del rescate (para no buscarlo a ciegas)

- **`H:`** ("Disco 750") — contiene `datos.img`, la clonación de 599 GB. Antes era `E:`.
- **`Z:` ya no existe**: Juan cambió el disco de 300 GB por uno nuevo de 1 TB. **Los 559
  vídeos rescatados (284 GB) están en ese disco desconectado**, no perdidos.
- **El WD40NPZZ dañado reporta `Predictive Failure` y debe quedarse apagado.** Solo se
  conecta si un paso lo exige y Juan lo autoriza; ninguno del bloque 2 lo necesita.
- `casos/rescate-2026-08/` (en git, 5 MB) es el material de regresión que reemplaza al
  disco para todo lo que no sea leer bytes nuevos.
