# PLAN v0.5 — Cerrar lo que se sabe que falla

> Documento vivo. Última actualización: **2026-08-20**.
> Estado: **v0.5 ya trae cinco capacidades que no estaban en ningún plan** (ver abajo). Del
> trabajo pendiente están **cerrados A2, A3, A4 y B2**, y **A1 pasa de 374 a 381 sin perder ninguno**.
>
> Lo más gordo cerrado: **c0888, el clip más grande del rescate, no estaba roto — estaba dentro
> de un ZIP**. Recuperado entero, 6.412 fotogramas, cero errores (trampa 108).

**Por qué existe este documento.** `PLAN-v0.4.md` está cerrado salvo su paso 15, que no se
puede probar sin hardware que falle. Todo lo que se hizo el 2026-08-16 por la tarde salió de
otro sitio: de perseguir una cifra —"14 de 14 ficheros sanos"— que resultó estar mal medida.
Eso no cabe en v0.4 y no debería disolverse dentro de él.

---

## Lo que v0.5 YA trae (hecho, medido, sin plan previo)

| qué | medida |
|---|---|
| **El segmentador H.264, arreglado** | de **189 a 381** de 435 ficheros sanos exactos muestra a muestra (398 dentro de dos muestras) |
| **Audio en `-avc-rebuild`** | no existía; seis clips reales recuperados con sonido |
| **La comprobación dice DÓNDE falla** | "errores 1" → "1 fotograma roto en el segundo 14,014" |
| **Los megabytes que el disco no pudo leer** | "hay artefactos" → "el megabyte 61 no se pudo leer, y es lo que habría que releer" |
| **`-check` deja de llamar "el resultado" a un fichero suelto** | trampa 107 |

Trampas **96 a 107** de la BITÁCORA. El hilo que las une, y que conviene tener presente antes
de escribir una línea más: **casi todas eran datos falsos que se leían sin dar error.** Un
camino de código apagado que devuelve el resultado del otro; un SPS mal decodificado que no
se queja; relleno que forma un NAL perfectamente válido y que no existe; un banco que no
arranca y produce cero diferencias. Ninguno producía un fallo. Producían un resultado
plausible y equivocado, que es lo caro de encontrar.

---

## Cómo se ordena esto (los mismos tres criterios de v0.4)

1. **Primero dejar de perder, después ganar.** Un arreglo de corrección protege todo lo que
   ya funciona; una capacidad nueva solo añade.
2. **Preferir lo verificable HOY.** Lo que no se puede medir en esta máquina se pospone por
   muy atractivo que sea, y se dice que está pospuesto en vez de darlo por hecho.
3. **Lo arriesgado, con red.** Nada que toque el camino de reparación entra sin que el arnés
   y los cinco bancos salgan idénticos.

---

## Bloque A — Corrección: cerrar límites conocidos

### A1 — La deriva del reenganche ⚠️ **muy mejorado, no cerrado**

**381 de 435 ficheros sanos cuadran exactos** (eran 374 de 434; el fichero de más es
`escena-d.MOV`, recuperado hoy). **Seis ganados, ninguno perdido.**

Los seis tenían la misma firma —`30 de N`, o sea que perdían el hilo justo tras el primer
bloque de entrelazado— y la causa es estructural: **el primer reenganche nunca estuvo
protegido.** La predicción del salto (trampa 91) no puede cubrirlo porque `learned_gap` vale 0
hasta que se ha visto un salto, así que ahí la búsqueda a ciegas es el único guardia.

El arreglo NO fue subir la cadena, que fue lo primero que se probó y está medido: con cadena 4
en todas partes se ganan esos seis pero **se pierden cuatro**, y por el otro extremo —
`avcFindStart` descarta un candidato si se acaban los datos antes de completar la cadena, así
que un eslabón más es más frágil justo en la cola; tres de los cuatro perdían exactamente sus
3 últimas muestras.

Lo que sí funcionó es un **suelo de tamaño, simétrico al techo que ya existía**. El código
avisaba si una unidad era 20× la mediana y **nunca miraba hacia abajo**: el candidato falso
producía "fotogramas" de 260 B donde la mediana era 6.809 — 1/26. Con el suelo en mediana/8,
los seis cuadran y los cuatro siguen intactos.

Y un matiz que costó una iteración y vale para cualquier umbral de este tipo: **el suelo solo
puede aplicarse a NALs de imagen**. Los de prefijo (AUD, SPS, PPS, SEI) son legítimamente
diminutos —un AUD son 2 bytes— y muchas cámaras empiezan cada muestra con uno. Aplicárselo
rechaza el comienzo VERDADERO y deja el reenganche exactamente 6 bytes tarde, cada vez.

**Lo que queda (54 ficheros)** ya no es un fallo con nombre, es la cola larga:

| patrón | cuántos |
|---|---|
| parciales | 33 |
| les falta 1 o 2 muestras **de miles** | 17 |
| se pierden pronto (≤30) | 3 |
| cuadran todas pero descuadra el conteo | 1 |

Los 17 de "1 o 2 de miles" son prácticamente exactos: **398 de 435 dentro de dos muestras**.
Para 1.0 basta con la condición 1 de más abajo — o se cierran, **o se detectan y se avisan**.
Lo segundo es más barato y más honesto, y con el suelo puesto ya hay por dónde: una unidad
absurdamente pequeña es una señal que hoy se mide y no se reporta.

### A2 — El nombre de salida ✅ **CERRADO** (2026-08-19 y 20)

`mp4.cpp:2233-2237`: `-mp4-carve` con `-dst` a un fichero colapsa las salidas. Lo que se
arregló en v0.4 fue solo la ruta intermedia.

**No es un bug que se arregle y ya**: `getPathRepaired` lo usan los tres caminos y también
`-skip`, así que cambiar el nombre de salida **rompe la reanudación de trabajos a medias**.
Por eso esperaba una decisión de producto.

**La decisión de Juan (2026-08-19)**: que el software tenga **una opción** con dos formatos —
el descriptivo de siempre y *"el original, ejemplo `C0909.MP4`, y que el mismo archivo
mantenga la metadata de la fecha, o sea como eran originalmente"*.

Y al ir a implementarlo se descubrió que el enunciado **no se podía cumplir por donde
parecía**, y sí por otro sitio (trampa 114):

- El nombre original **no está dentro del vídeo**. Ni Sony ni Canon lo guardan.
- El `cNNNN` de hoy es el **índice del censo**, no un número de cámara. Fabricar un
  `C0996.MP4` a partir de él habría dado un nombre plausible y falso.
- **Pero sí está en el disco**, en las entradas de directorio del sistema de ficheros, que
  sobreviven al borrado aunque el árbol que las enlazaba se rompa.

**Lo hecho, y medido:**

| pieza | qué es | medida |
|---|---|---|
| `src/fsnames.{h,cpp}` | barre la imagen buscando conjuntos de entradas exFAT huérfanas | **599 GB: 4.443 candidatos por forma, 3.686 con el checksum bueno** (rechaza el 17 %) |
| `-fs-names <img>` | modo nuevo; escribe `<img>.fsnames.csv` con nombre, fecha, cluster y tamaño | **3.606 ficheros y 80 carpetas** recuperados del clon real |
| `-fs-geom <fichero>` | de dónde leer el boot sector cuando el clon parte el disco en dos | la partición está en el offset 210.763.776, dentro del primer GiB |
| `-names-original` | en `-extract`: el nombre de la cámara, con **respaldo** al descriptivo | **368 de los 1015 clips del censo recuperan su nombre** |
| fecha en el fichero | `stampDate()`, del sistema de ficheros o del `moov` | va por defecto; se apaga con `-no-dates` |
| GUI | modo 11 «Recuperar los NOMBRES originales del disco» + casilla en Sacar los vídeos | banco de 726 filas, **los diez modos viejos byte-idénticos** |
| banco propio | `make-fsnames-image.ps1` + `run-fsnames-bench.ps1` | imagen exFAT sintética de 1,4 MB, **12 comprobaciones** |

**Qué nombres salen** (de los 368): 164 `MVI_NNNN` de Canon, 93 `CNNNN` de Sony, 52 `DSC_NNNN`
de Nikon, 22 `IMG_NNNN`, y unos cuantos con nombre puesto a mano — `escena-a.MOV`,
`escena-b.MOV`, `escena-c.MOV`.

**La regla de emparejamiento, y por qué cambió a mitad de camino.** Empezó exigiendo **offset
exacto Y tamaño exacto**, que parecía lo prudente. Al medirla sobre los 1015 clips salieron
368 por offset, de los cuales **362 cuadraban al byte**… y los **6 restantes eran exactamente
los pacientes rotos del rescate**, o sea los que más falta hacía nombrar.

La diferencia en esos 6 es de **1, 3 y 1,27 clusters**, y no hay nada entre medias: el censo
mide de baliza a baliza y redondea al cluster, mientras que el sistema de ficheros guarda el
tamaño **exacto**. Así que la regla es offset exacto y tamaño **dentro de 1 MiB**, con las dos
cifras en el informe. El umbral no está al borde de nada — la separación real es 0 o ≤ 3
clusters — y el banco lo vigila por los dos lados: un caso a un cluster que SÍ debe emparejar
y otro a 4 MB que NO.

**Y de ahí sale un dato que no teníamos: el tamaño VERDADERO de cada paciente.**

| clip | se llamaba | el disco decía | el censo tiene |
|---|---|---|---|
| c0844 | `C0608.MP4` | 96.480.872 | 96.468.992 |
| c0876 | `escena-a.MOV` | 1.852.986.407 | 1.853.248.551 |
| c0877 | `escena-c.MOV` | 1.062.105.193 | 1.062.367.337 |
| c0887 | `escena-d.MOV` | 2.671.716.907 | 2.672.503.339 |
| c0909 | `DSC_0030.MOV` | 217.063.632 | 217.325.776 |
| c0912 | `DSC_0019.MOV` | 128.217.414 | 127.884.389 |

**A2, CERRADO el 2026-08-20.** `-mp4-carve` con `-dst` a un fichero colapsaba las salidas
RECONSTRUIDAS —las extraídas ya salían bien como `carved_N.MP4`— porque `repair()` las nombra
con `getPathRepaired`, que devuelve la misma ruta siempre cuando `-dst` es un fichero.

NO se arregló cambiando el nombre de salida: `getPathRepaired` lo usan los tres caminos de
reparación **y también `-skip`**, así que tocarlo rompería la reanudación de trabajos a
medias, y en un rescate de 87 horas eso pesa más que este caso. Se arregló **diciéndolo**: el
carve comprueba al empezar si `-dst` apunta a un fichero habiendo más de un clip, y sale con
un error que explica qué se perdería y qué hacer. Medido sobre la imagen del banco: 8 clips,
«se perderían 7». Una pérdida silenciosa convertida en un error accionable.

### A3 — Los tres hallazgos medidos y no arreglados ✅ **HECHO** (commit `d8e0d1c`)

De la auditoría de v0.4, anotados con honestidad y nunca cerrados:

- `clampInt` recorta a `INT_MAX` en vez de decir "no se sabe" — **justo lo contrario de lo
  que hace su módulo hermano en el mismo commit**.
- Un porcentaje de daño ilegible se pinta como **0 %**, el valor más tranquilizador posible.
- Las filas "(sin espacio)" se cuentan como extraíbles **aunque el motor ya haya dicho que no
  caben**.

Los tres son la misma familia que la trampa 93: *un dato que no se pudo leer no absuelve a
nadie*. Son baratos y llevan demasiado tiempo anotados.

**Cerrados en la tanda multiagente del 2026-08-18**, con dos regresiones graves que cazó la
fase de auditoría y que están arregladas (trampas **109** y **110**):

- un botón cuya etiqueta decía *"Nada que extraer"* y que **extraía igual** — la ventana ahora
  PREGUNTA (`ExtractPlan::extractable()`) en vez de leer una cadena;
- los dos bancos que fijaban el contrato viejo quedaban en rojo **y uno dejaba de ejecutar
  cuatro comprobaciones en silencio** por una guarda `if (s.size() == 5)` que ya no casaba.

Verificado: los cinco bancos de la GUI en verde y 661 filas de comandos idénticas.

### A4 — `readAllCensuses` sin usar desde la interfaz ✅ **HECHO** (commit `d8e0d1c`)

Los censos se leen uno a uno. Función escrita, probada y apagada — exactamente el patrón de
la trampa 97, que costó un día entero de encontrar.

---

## Bloque B — Capacidad

### B1 — Audio AAC ⬜ *(la puerta se abrió, pero no es lo que parecía)*

**Medido sobre los 469 ficheros reales de la biblioteca**, que era la condición que este mismo
plan le ponía ("puede que sean cero, y entonces esto no se hace"):

| códec de audio | ficheros | qué familia |
|---|---|---|
| `sowt` (PCM 16 LE) | 169 | Canon `.MOV` 1080p |
| **`mp4a` (AAC)** | **150** | Canon 720p60, iPhone 8, GoPro |
| `twos` (PCM 16 BE) | 97 | Sony XAVC 1080p |
| sin pista de audio | 53 | 37 sin `soun`, 16 son los rotos sin `moov` |

Así que **"B1 no se hace" queda descartado con números**: son 150 de 469, un tercio, y tres
marcas que la herramienta dice cubrir. Los 150 son todos H.264, o sea que caen dentro del
alcance de `-avc-rebuild` por códec de vídeo.

**Pero la medida trajo dos matices que cambian la prioridad, y los dos van en contra de hacerlo
ya:**

1. **B1 no es quitar la guarda, es escribir un método nuevo.** En PCM el límite del audio dentro
   del hueco se pudo localizar por correlación (trampa 104: el escalón cae exactamente en
   96.096). En AAC esa prueba **no existe**, y la moda de huecos asume muestras de tamaño
   constante, cosa que el AAC no cumple. Además los kbps implicados en los huecos medidos van de
   75 a 305 — 305 kbps se sale de lo que pesa un AAC estéreo, así que ahí dentro hay algo más.
2. **Hoy no desbloquea nada del backlog.** El camino clásico YA conserva el AAC (medido:
   `c0816_huecos-12pct.MOV_fixed-s1.MOV` sale con `mp4a` 44100 Hz), y de los 11 pacientes reales
   solo 1 es familia AAC — `c0048`, que este plan da por probablemente perdido por otra razón.

**Conclusión honesta: B1 es un seguro para el próximo rescate, no una necesidad de este.**
Priorizarlo frente a A1 es decisión de Juan.

### B2 — c0888 ✅ **CERRADO, y no era lo que decía el enunciado**

No era un fantasma ni un vídeo roto: **estaba dentro de una entrada ZIP**. Cabecera local
`PK\x03\x04` en el offset 425.358.262.272 de la imagen, alineada a 64 KiB, deflate, nombre
`escena-d.MOV`. Los "5 bytes de basura cada 16 KB" que reventaban el recorrido son cabeceras de
bloque *stored* de deflate.

**Recuperado entero: 2.671.716.907 bytes, 6.412 fotogramas de 6.412, CERO errores**, 3 min 33 s
de 4K. No hubo que reparar nada — hubo que desempaquetar. Está en
`P:\videos-rescatados\sin-fecha_3840x2160_c0888_escena-d.MOV`.

Deja además una corrección a la **trampa 70** y una trampa nueva (la **108**): la inferencia "no
es una copia" venía de comparar ventanas **offset contra offset**, que es ciego por construcción
a un flujo que se va corriendo. Sí era una copia de c0887, byte a byte durante 1,8 GB.

**El hilo suelto, CERRADO el 2026-08-19 por el sistema de ficheros.** Quedaba sin explicar que
el inflado y c0887 coincidieran hasta el byte 1.811.415.040 y ahí se separaran. La respuesta
estaba escrita en el disco todo este tiempo, en las entradas de directorio:

| offset en la imagen | lo que dice el sistema de ficheros | tamaño | fecha |
|---|---|---|---|
| 422.685.704.192 (= **c0887**) | **`escena-d.MOV`** | 2.671.716.907 | 2021-02-23 20:55 |
| 425.358.262.272 (= **c0888**) | **`escena-d.MOV.zip`** | 2.672.515.993 | 2021-09-13 15:05 |

O sea, y esto reordena tres conclusiones anteriores:

1. **`escena-d.MOV` es c0887, no c0888.** El vídeo de verdad es el clip 887 — el que el censo
   marcaba `DANADO-3pct`.
2. **c0888 nunca fue un vídeo: es el ZIP**, hecho siete meses después (septiembre 2021) como
   copia de seguridad del de febrero.
3. **El fichero recuperado del ZIP mide 2.671.716.907 bytes, que es EXACTAMENTE lo que el
   sistema de ficheros dice que medía `escena-d.MOV`.** Confirmación por un camino
   independiente: no se infirió del vídeo, estaba apuntado en el directorio.

Por qué coincidían hasta 1,8 GB y luego no: **son la misma grabación**, y a partir de ahí
c0887 está dañado —era su 3 %— mientras que la copia comprimida está íntegra.

**Consecuencias prácticas:**

- **c0887 está recuperado entero**, y ya no hace falta repararlo. Su versión buena es la que
  salió del ZIP.
- **De c0888 no hay nada más que sacar**: era el envoltorio, no el contenido.
- ⚠️ **El fichero rescatado está mal nombrado**:
  `P:\videos-rescatados\sin-fecha_3840x2160_c0888_escena-d.MOV` debería decir **c0887**, y su
  fecha de grabación es **2021-02-23 20:55:02**. Pendiente de renombrar (decisión de Juan: es
  su biblioteca).
- Y el paciente `para-reparar\sin-fecha_c0887_DANADO-3pct.MOV` queda **superseded**, igual que
  el de c0888.

Y un arreglo barato pendiente: que el censo mire 1 KB hacia atrás buscando `PK\x03\x04` antes de
aceptar un candidato enraizado en `ftyp`. Hoy el marcado de sospechosos solo aplica a los
enraizados en `mdat` (`gui/CensusModel.h:40`), y por eso este se coló limpio. En este censo es
**1 de 1015**: no urge por volumen, urge porque cuando pasa se pierde un clip entero y encima
parece daño de vídeo.

### B3 — c0048 ⬜ *(probablemente perdido)*

3,7 MB con 25 % de daño y **ni un comienzo válido**. Se anota para no volver a intentarlo sin un
motivo nuevo.



## Bloque E — La interfaz del mapa del medio ✅ **CERRADO** (2026-08-20)

No estaba en el plan de v0.5: salió de una conversación sobre diseño y creció hasta ser el
bloque más grande de la versión. Está especificado en `DISENO-APARIENCIA.md` —**escrito
antes de construir nada**, que fue una petición explícita de Juan— y construido en ocho
pasos, todos con banco propio.

| pieza | fichero | banco |
|---|---|---|
| Las dos pieles en OKLCH + el conmutador | `gui/Piel.{h,cpp}` | `test_piel` + `piel_shot` (retrata la ventana) |
| El divisor que absorbe cuatro disposiciones | `gui/PanelDividido.{h,cpp}` | `test_divisor` (25 comprobaciones) |
| El mapa del disco con muesca y tres estados | `gui/MapaModelo.{h,cpp}` | `test_mapamodelo` |
| El zoom recursivo con su fondo declarado y el coste a la vista | `gui/Zoom.{h,cpp}` | `test_zoom` |
| Las marcas fijadas = el plan de relectura | `gui/Marcas.{h,cpp}` | `test_marcas` |
| La pantalla de Apariencia | `gui/Ajustes.{h,cpp}` | — |
| La ventana que los junta | `gui/VentanaMedio.{h,cpp}` | `piel_shot` |

### La auditoría de después, que es la parte que importa

Con los ocho pasos construidos y en verde se pasó una **auditoría adversarial de cuatro
agentes**, cada uno con una lente distinta: corrección, honestidad de lo que la pantalla
afirma, robustez, y *«¿los bancos prueban algo?»*. **Salieron trece fallos**, y dos auditores
llegaron por su cuenta a los mismos. Todos arreglados; trampas **125-131** de la BITÁCORA.

Lo que conviene retener, porque no es sobre este código sino sobre el método:

- **Dos de los trece vivían debajo de un banco en verde.** El peor: `test_divisor` tenía ocho
  secciones pasando mientras la preferencia guardada **no se aplicaba nunca**, porque el banco
  hacía `resize()` + `show()` antes de pedir el reparto y la ventana real hace lo contrario.
- **El más grave no era de esta pantalla.** Persiguiendo un hallazgo apareció que un mapa de
  clonado en hexadecimal —el formato de **ddrescue**— se leía como **cero tramos ilegibles**,
  o sea *un disco entero sin un byte dañado*, en el motor y en la GUI a la vez.
- **Y el arreglo obvio de ese fallo era otra trampa**: `%lli` lee `00000016` como 14, por
  octal. Se midió antes de darlo por bueno, y por eso no entró.

### Lo que sigue sin comprobarse de este bloque

Que **funcione en manos de alguien**. Los bancos miden piezas y el retrato mide una ventana;
nadie ha abierto todavía el mapa del medio sobre el clon real y ha navegado hasta los bytes.
Eso es el bloque C, y solo lo puede cerrar Juan.

---
## Bloque F — La pantalla de entrada ✅ **CERRADA la parte funcional** (2026-09-01)

Juan abrió la aplicación y dijo *«se ve terrible, solo negro»*. Eran **dos** cosas distintas:
color mal cableado (trampa 145) y una primera pantalla que enseñaba seis cajas, veinte
controles, un desplegable de once modos y dos paneles de log vacíos. Se construyó un paso 1
delante de la consola de siempre **sin reescribir una línea de ella**: la consola entra tal
cual como segunda página de un `QStackedWidget`.

| Qué | Estado | Verificado |
|---|---|---|
| Paso 1 · tres puertas por el problema, no por la técnica | ✅ | retratos en las dos pieles |
| Ida **y vuelta** entre entrada y consola | ✅ | `test_navegacion`, tres ciclos completos |
| Modo claro al cambiar de piel **en caliente** | ✅ | trampa 156; la pantalla se reconstruye entera |
| **Las opciones dentro de cada puerta: los once modos alcanzables** | ✅ | `test_entrada` (44) + `test_navegacion` (23) |
| Paso 2 · «Revisa antes de empezar» | ⬜ | dibujado y aprobado, **sin construir** |
| Paso 3a/3b · mientras corre y al terminar | ⬜ | dibujados, **sin construir** |

**Lo que cerró de verdad la última tanda**, dicho sin adornos: hasta el 2026-09-01 la pantalla
de entrada **solo sabía reparar**. Las tres puertas elegían qué fichero se pedía y el modo lo
ponía siempre la detección automática; los otros diez modos del motor seguían llegando solo
por el desplegable del modo avanzado. La pantalla que existe para no enseñar el desplegable
obligaba a ir al desplegable, y **ningún banco podía cazarlo** porque todos comprobaban que
las tres puertas emitían valores distintos — cierto e inútil. Ver trampa 157.

Bancos de la GUI: **once, todos en verde**. Los dos de esta pantalla suman 67 comprobaciones.

## Bloque C — Solo puede cerrarlos Juan

| qué | coste | por qué |
|---|---|---|
| **Validar H.264 con un XAVC S real** | ~10 min | Toda la videoteca de prueba es HEVC. Cierra la paridad de formatos abierta desde v0.2. MENU→Formato→XAVC S |
| **Ver la detección automática de la GUI funcionando** | minutos | **Nunca se ha observado.** Elegir `C7418.MP4` como dañado debe dar "Detectando el formato…" → "Detectado: Sony XAVC · hevc 3840x2160 23.976 fps" → la tolerancia se apaga sola → el comando pasa a `-rsv-ben` |
| **Firmar con el oído los seis clips con audio** | minutos | El programa mide que las duraciones cuadren y que los bytes correlacionen como PCM. Que la voz cuadre con los labios **se escucha**, y en este proyecto ese ha sido siempre el estándar de oro (BITÁCORA §6) |
| **Mirar el disco `P:`** | — | Reportó **bloques defectuosos cinco veces la misma tarde** durante el rescate, y ahí viven hoy los 538 GB recuperados. Podría ser la fuente o la controladora USB. Se avisó de palabra y nunca se registró. **Esto no es una función: es un riesgo de perder lo ya rescatado** |
| Limpieza: `testbed/carving/flashE.img` (28,9 GB) + `flashE-out/` (~2,9 GB) | — | No están en git, solo ocupan |

---

## Bloque D — Bloqueado por hardware

### Paso 15 de v0.4 — Clonador en C++ ⬜

Sustituir `clonar.ps1`. **Requiere un medio real que se porte mal** para probarse de verdad, y
fingirlo no vale: lo que hay que comprobar es cómo reacciona a un disco que responde tarde,
devuelve basura o se desconecta a media lectura. Sigue esperando.

---

## Lo que NO está comprobado en v0.5 *(si vas a leer una sola sección, que sea esta)*

- **El arnés solo ejercita Sony HEVC.** Todo lo que v0.5 toca en H.264 sale byte-idéntico en
  el arnés **sin estar probado por él**. "Byte-idéntico" no es "verificado": es "no rompí lo
  que el banco sí mira". Lo que de verdad cubre H.264 es `barrido-nal.sh` sobre los 434.
- **El sincronismo fino del audio no lo ha verificado nadie.** Duraciones y correlación PCM,
  sí. Que suene bien, no.
- **Cómo se VE la interfaz ya se comprueba a medias** *(corregido 2026-08-20)*. Este punto
  decía que no se comprobaba en absoluto y dejó de ser cierto: `gui/tests/piel_shot.cpp`
  **retrata la ventana de verdad** en las dos pieles, sin pantalla, y el primer día cazó un
  fallo que ninguna medida global habría visto (casillas invisibles en la piel oscura, borde
  `050505` sobre papel `070707`). Lo que **sigue** sin comprobarse es el **flujo**: si la
  secuencia de pantallas tiene sentido para alguien que abre esto por primera vez. Un retrato
  dice cómo se ve una ventana; no dice si el camino entero se entiende. Eso es el bloque C.
- **La regla de los 8 MB del detector de regiones a cero es un umbral elegido**, no medido
  sobre una muestra grande: sale de que el relleno más grande visto en este proyecto fueron
  3 MB. Por debajo el informe dice que no puede distinguir —que es lo correcto— pero el
  umbral en sí merece más datos.

---

## Qué haría falta para llamarlo 1.0

No es una lista de funciones, son tres condiciones:

1. **Que el segmentador no falle en silencio.** Hoy acierta en 381 de 435 y, cuando falla,
   produce algo creíble. O se cierra A1, o se detecta y se avisa. Lo segundo vale.
2. **Que alguien que no sea Juan pueda usarlo.** La GUI está, pero nadie la ha visto funcionar
   de punta a punta y la detección automática nunca se ha observado.
3. **Que el material de prueba cubra lo que la herramienta dice cubrir.** Hoy el arnés es Sony
   HEVC y la biblioteca es H.264. Falta el XAVC S real (bloque C).
