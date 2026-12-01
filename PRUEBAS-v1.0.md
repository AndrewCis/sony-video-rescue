# PRUEBAS PARA CERRAR v1.0 — lo que solo puede hacer Juan

> Creado el **2026-08-19**. Sale de las tres condiciones de 1.0 del `PLAN-v0.5.md` y del
> bloque C, que lleva semanas siendo el cuello de botella real del proyecto — no el código.

**Por qué existe.** El programa mide lo que puede medir: que las duraciones cuadren, que los
bytes correlacionen, que 381 de 435 ficheros salgan exactos muestra a muestra. Lo que NO puede
medir es si la voz cuadra con los labios, si la ventana tiene sentido para alguien que no la
escribió, y si un H.264 de verdad de una cámara Sony se repara. Eso son ojos y oídos, y en
este proyecto ese ha sido siempre el estándar de oro (BITÁCORA §6).

**Cómo usarlo.** Están en orden. La P0 es de hoy y cambia la prioridad de todo lo demás.
Cada prueba dice el material exacto, los pasos, **qué debería pasar** y **qué es señal de
alarma**. Al final hay una hoja para anotar. Si algo falla, anótalo tal cual salió — la
descripción cruda vale más que el diagnóstico.

---

## P0 — El disco `P:` ⚠️ **URGENTE, y ya no es una sospecha**

Esto estaba en el plan como "se avisó de palabra y nunca se registró". Hoy se registró, y los
números son peores de lo que decía el recuerdo.

**Lo medido el 2026-08-19 a las 04:39** (disco 3, `ST4000VN008-2DR166`, SATA, etiqueta
"Nu Archivos 4TB", 23.750 horas encendido ≈ 2,7 años):

| dato | valor | qué significa |
|---|---|---|
| Eventos "bloque defectuoso" en el registro de Windows | **18.435** | desde el 2026-07-20 **hasta hoy** |
| …de ellos, hoy 2026-08-19 | **25** | el último a la 01:00 de la madrugada |
| SMART attr **197** — sectores pendientes | **256** | sectores que **ahora mismo no se pueden leer** |
| SMART attr **198** — incorregibles sin conexión | **256** | los mismos, confirmados por el propio disco |
| SMART attr **5** — sectores realojados | **40** | ya sustituidos por reserva |
| SMART attr **187** — errores no corregibles | **65.535** (saturado, normalizado **1**) | el contador se desbordó |
| SMART attr **199** — errores CRC del cable | **0** | **no es el cable ni la controladora: es el medio** |
| Contador de fiabilidad de Windows | 552 errores de lectura, **512 sin corregir** | coincide con lo anterior |
| `HealthStatus` que enseña Windows | `Healthy` | **no significa nada**: solo mira la predicción del fabricante, y esa dice `False` |

Y tres `storahci` "restablecimiento de dispositivo" hoy mismo (02:36, 03:53, 04:25).

**Ahí viven los 280 GB del rescate** (475 ficheros en `P:\videos-rescatados`, incluida la
carpeta `para-reparar` con los pacientes que aún no se han recuperado).

> **Lo que dice esto en una frase:** un disco con 256 sectores pendientes y el contador de
> errores no corregibles saturado no es un disco con un mal día. Los 40 realojados son daño ya
> consumado; los 256 pendientes son datos que el disco todavía no ha podido leer y que perderá
> del todo en cuanto intente reescribirlos.

### La verificación de lectura, terminada ✅ — y acota el daño

Se leyeron **enteros** los 475 ficheros, byte a byte, sin escribir nada
(05:18 del 2026-08-19):

```
RESULTADO: 475 ficheros, 260.8 GB leidos, 0 ilegibles
```

Y el dato que de verdad acota el problema: durante esos 40 minutos de lectura continua,
**el registro de Windows no anotó ni un solo evento de disco**. Ni un bloque defectuoso, ni
un restablecimiento.

**Qué significa, con cuidado de no decir de más:**

- ✅ Los 256 sectores pendientes **no están debajo de los vídeos rescatados**. Están en otra
  parte de los 3,7 TB del disco — espacio libre, o alguna de las otras carpetas (`Games`,
  `SteamLibrary`, `Cursos y Programas`…).
- ✅ Lo rescatado está **íntegro y accesible hoy**. No hay pérdida silenciosa que lamentar.
- ⚠️ **Eso no absuelve al disco.** 40 sectores realojados, 256 pendientes y el contador 187
  saturado siguen siendo lo que son, y un disco que realoja sigue realojando. Que hoy el daño
  no toque los vídeos no dice nada de dónde caerá el siguiente.

### La copia, hecha ✅

`P:\videos-rescatados` → `C:\videos-rescatados`, terminada a las **06:05:13** del 2026-08-19:

```
Archivos:  475   Copiado: 475   ERROR: 0
Bytes:     260.758 g            Tiempo: 0:36:53
```

Verificado aparte, sin fiarse del informe de robocopy: **475 ficheros en los dos lados,
279.986.893.017 bytes exactos en los dos, y los 475 cuadran uno a uno**. Y otra vez, durante
los 37 minutos de lectura continua, **cero eventos de disco**.

Con esto son **dos lecturas completas** de los 260 GB sin un solo error. Los sectores malos
del disco están en otra parte.

**Lo que queda por hacer con `P:`:**

1. **Lo que NO hay que hacer:** `chkdsk /r` sobre `P:`. Fuerza reescrituras en los sectores
   inestables y en un disco así puede convertir "un fichero con un hueco" en "un fichero
   perdido".
2. Decidir qué hacer con el disco. Con 40 sectores realojados, 256 pendientes y 23.750 horas
   encima, no es un disco donde dejar lo único que queda de algo. Como segunda copia sirve.
3. Si algún día empieza a dar errores **sobre los vídeos** (y no solo en el registro), ahí
   entra el clonador `clonar.ps1`, que para eso está.

---

## P1 — La GUI de punta a punta (~25 min)

Esta es la **condición 2 de 1.0**: "que alguien que no sea Juan pueda usarlo". La GUI existe,
tiene diez modos, tiene un banco que compara el comando que genera contra una foto guardada —
pero **nadie la ha visto funcionar entera**, y lo que el banco no mide es cómo se ve.

> ⚠️ **Antes de empezar**, comprobado hoy y ya arreglado: `dist\` servía una GUI de las 04:37
> del día 18 y el arreglo del botón que mentía (trampa 109) es de las 17:36. O sea, **el
> ejecutable que ibas a probar todavía tenía el botón peligroso**. Ya está redesplegado
> (`gui\build.ps1 -Deploy`) y verificado: la cadena del arreglo está dentro del binario y el
> motor de `dist\` es idéntico al recién compilado. Es la tercera vez que `dist\` se queda
> atrás; anotado.

**Abre:** `C:\work\untrunc-master\dist\UntruncGui.exe`

### Recorrido 1 — "¿Este vídeo está bien?" sobre uno SANO (2 min)

- **Modo:** `¿Este vídeo está bien?`
- **Vídeo:** `C:\work\untrunc-master\testbed\original\C7418.MP4`
- Pulsa **Comprobar**.

**Debería:** decir que **abre y decodifica limpio**, sin hablar de "el resultado" (es un
fichero suelto, nadie lo ha reparado — eso fue la trampa 107).

**Alarma:** que diga "el resultado", que dé un porcentaje de daño donde debería decir que no
se sabe, o que tarde muchísimo (son 537 MB, unos segundos).

### Recorrido 2 — El mismo modo sobre uno DAÑADO, con la casilla lenta (4 min)

- **Modo:** `¿Este vídeo está bien?`
- **Vídeo:** `C:\work\untrunc-master\testbed\patients\P1_zeros_3x8MB.MP4`
- Marca **"Comprobar el vídeo ENTERO (lento, pero ve el daño de en medio)"**
- Pulsa **Comprobar**.

**Debería:** decir **en qué segundo** falla cada fotograma roto (no solo "errores: 3"), y al
final listar las **REGIONES A CERO** — este paciente tiene tres agujeros de 8 MB puestos a
propósito, así que deberían salir los tres con su posición.

**Alarma:** que diga "errores 3" a secas; que llame "relleno" a un agujero de 8 MB; que los
megabytes que reporta no cuadren con el nombre del fichero.

### Recorrido 3 — Reparar de verdad (5 min)

- **Modo:** `Reparar un vídeo dañado`
- **Motor:** déjalo en `Automático (detectar el formato)` ← esto también es la prueba P2
- **Vídeo dañado:** `C:\work\untrunc-master\testbed\patients\P6_moov_gone.MP4`
- **Referencia:** `C:\work\untrunc-master\testbed\original\C7418.MP4`
- **Salida:** una carpeta vacía tuya
- Pulsa **Reparar**.

**Debería:** salir un `.MP4` que abre y se ve, y al final del log la **autocomprobación** del
propio programa diciendo cuántos fotogramas decodificó.

**Alarma:** que el log diga que salió bien y el fichero no abra. Ese es exactamente el fallo
que este proyecto persigue desde el principio.

### Recorrido 4 — Escanear una imagen y rescatarla entera (8 min)

- **Modo:** `Escanear imagen o disco (censo, sin referencia)`
- **Imagen:** `C:\work\untrunc-master\testbed\carving\image1.bin` (498 MB, tiene 2 clips)
- Pulsa **Escanear imagen**. Debería aparecer el censo con **2 clips**.
- Ahora cambia a **Modo:** `Rescatar imagen completa (todos los clips)`, misma imagen,
  referencia `C7418.MP4`, y una carpeta de salida tuya.
- **Antes de pulsar**, marca **"Solo enseñar el plan, sin escribir los vídeos (ensayo)"**.

**Debería:** el ensayo enseña qué escribiría y **no escribe nada**. Y cuando quites el ensayo
y le des de verdad, debe salir **el aviso con la cifra dentro** antes de escribir.

**Alarma (esto es lo importante de este recorrido):** que el aviso diga "nada que extraer" y
el botón extraiga igual. Eso pasó y se arregló ayer; esta es la comprobación de que el
arreglo llegó al ejecutable que tienes delante.

### Recorrido 5 — Rescatar un vídeo sin índice, con audio (6 min)

- **Modo:** `Rescatar un vídeo sin índice leyendo sus fotogramas`
- **Vídeo:** `P:\videos-rescatados\para-reparar\sin-fecha_c0909_incompleto.MOV`
  *(si ya copiaste `P:` a otro sitio por la P0, usa la copia)*
- **Referencia:** un clip sano de la MISMA cámara — cualquiera de
  `P:\videos-rescatados\2021-02-23_09-*_1920x1080_*.MOV`
- Pulsa **Rescatar leyendo los fotogramas**.

**En el log hay que mirar tres cosas concretas** (están explicadas en `gui\README.txt`):

- `N de M huecos reconstruidos` — si M es 0, ese fichero no llevaba audio entrelazado.
- `agujero(s) del medio se taparon` — ahí oirás ambiente en vez del sonido original,
  **a propósito**, para no perder el sincronismo.
- `OJO, EL SONIDO IRA CORRIDO` — eso sí es malo.

**Y lo que hay que mirar de la referencia:** el log dice `cabecera de slice: sí/NO` y de dónde
salió el SPS. Si dice **NO**, el resultado puede salir con cuatro veces los fotogramas que
debería **y aun así abrir y verse**. Es el fallo más traicionero de todo el modo.

---

## P2 — Ver la detección automática funcionando (~5 min)

**Nunca se ha observado.** Está escrita, tiene banco, y nadie la ha visto.

- **Modo:** `Reparar un vídeo dañado`
- **Motor:** `Automático (detectar el formato)`
- **Vídeo dañado:** `C:\work\untrunc-master\testbed\original\C7418.MP4`

**Debería, sin tocar nada más:**

1. Aparece **"Detectando el formato…"**
2. Cambia a algo como **"Detectado: Sony XAVC · hevc 3840x2160 …"**
3. La casilla de tolerancia **se apaga sola** (no aplica a Sony)
4. El comando de abajo pasa a incluir **`-rsv-ben`**

**Alarma:** que se quede en "Detectando el formato…" para siempre; que detecte y el comando no
cambie; que la tolerancia siga encendida.

Prueba también con uno genérico —
`C:\work\untrunc-master\testbed\generic\GP1_moov_gone.MP4` — y con un `.MOV` de Canon de
`P:\videos-rescatados\`. Son tres familias distintas y el punto es que **acierte las tres**.

---

## P3 — Firmar los seis clips con el oído (~15 min)

El programa mide que las duraciones cuadren y que los bytes correlacionen como PCM. **Que la
voz cuadre con los labios se escucha.**

Los clips están en el scratchpad de la sesión:

```
C:\Users\usuario\AppData\Local\Temp\claude\G--Claude\d57489ac-2479-461b-b99f-ce7f7a80463c\scratchpad\
```

| clip | tamaño | qué escuchar |
|---|---|---|
| `Sony_c0023_AUDIO.MP4` | 202 MB | ¿suena entero? ¿se corre el sonido en algún punto? |
| `Sony_c0024_AUDIO.MP4` | 331 MB | ídem |
| `Sony_c0844_AUDIO.MP4` | 96 MB | ya lo escuchaste: reportaste artefactos cerca del final |
| `c0876_AUDIO.MOV` | 1,85 GB | el más largo — el que más margen tiene de irse de sincronismo |
| `c0912_AUDIO.MOV` | 128 MB | ya lo escuchaste: silencio de ~½ s en el segundo 13 |
| `c1013_AUDIO.MOV` | 87 MB | ídem |
| `c0909_CON_AUDIO.MOV` | 218 MB | el que tenía dos huecos rechazados en medio |

**Lo que ya sabemos de tu escucha anterior, y por qué NO es un fallo:**

- El **silencio de medio segundo en el segundo 13** es un agujero del medio tapado con el trozo
  más flojo del propio clip. Es deliberado: la alternativa es que todo lo que viene detrás
  quede corrido.
- Los **artefactos fuertes cerca del final** no son del audio: son el megabyte que el disco no
  pudo leer, y se llevó por delante medio segundo de sonido **y** un fotograma con casi un
  segundo de separación entre los dos síntomas. Sin el informe de regiones a cero parecían dos
  averías distintas.

**Lo que hay que decidir escuchando:** si **la voz sigue cuadrando con los labios después** de
cada uno de esos puntos. Si sí, el modo está firmado. Si se va corriendo, hay un fallo real de
sincronismo y hay que medirlo.

> ⚠️ Estos siete ficheros se generaron el 2026-08-17 entre las 13:43 y las 13:46, y el commit
> del audio (`601187d`) es de las 13:56 — **son de una versión intermedia, anterior al ajuste
> del tamaño de los rellenos**. Antes de que los firmes conviene regenerarlos con el binario de
> hoy, para que no estés firmando algo que ya no existe.

---

## P4 — Validar H.264 con un XAVC S real (~10 min + grabar)

**Condición 3 de 1.0.** Toda la videoteca de prueba del arnés es **HEVC**; la biblioteca de
435 ficheros es H.264 de Canon/iPhone/GoPro. Lo que falta es el cruce: **H.264 de una cámara
Sony por el camino Sony**, que es la paridad de formatos abierta desde v0.2.

**Cómo grabarlo** (Sony, menú de la cámara):

1. `MENÚ → Ajustes de grabación → Formato de archivo → **XAVC S HD**` o `XAVC S 4K`
   *(ojo: **XAVC HS** y **XAVC S-I** son HEVC. El que hace falta es **XAVC S** a secas — ese
   es H.264.)*
2. Graba **dos clips de ~30 s** de la misma escena y con el mismo ajuste: uno será el paciente
   y otro la referencia.
3. Pásalos al PC.

**Qué hacer con ellos:**

```bash
cd /c/work/untrunc-master && ./dist/untrunc.exe -check-full <clip1.MP4>
```

Debe decir que abre y decodifica limpio. Luego, en la GUI, `Reparar un vídeo dañado` con motor
`Automático`, y comprobar que **detecta Sony XAVC + h264** (no hevc).

**El punto de la prueba** no es que se repare —está sano—, es que **el camino Sony reconozca un
H.264**. Si quieres el ciclo completo, con uno de los dos se puede fabricar un paciente:

```bash
cd /c/work/untrunc-master && ./dist/untrunc.exe -sh <clip1.MP4>
```

**Alarma:** que el detector diga "MP4/MOV genérico" en vez de Sony; que el reparador pida un
dato que solo existe en HEVC; que salga un vídeo con el cuádruple de fotogramas (ese es el
síntoma de que no leyó la cabecera de slice).

---

## P5 — La prueba en frío (~20 min, y es la que de verdad cierra la condición 2)

Las P1–P4 las haces tú, que escribiste el proyecto. **Eso no prueba que otro pueda usarlo.**

Dale a alguien —quien sea, que no haya visto esto— el `dist\`, el `LEEME-PRIMERO.md`, y un
vídeo dañado. Sin explicarle nada. Siéntate al lado **sin ayudar** y anota:

- ¿Cuánto tarda en abrir el programa correcto?
- ¿Elige bien el modo a la primera?
- ¿Entiende la diferencia entre "vídeo dañado" y "referencia"? *(esta es la que más apuesto
  que falla)*
- ¿Sabe qué hacer cuando el log dice `cabecera de slice: NO`?
- ¿En qué momento te pregunta algo?

**Cada pregunta que te haga es un fallo de la interfaz, no suyo.** Anótalas todas. Esa lista es
literalmente el trabajo que queda para la 1.0.

---

## P6 — Los nombres originales ✅ **construido, falta que lo pruebes**

Ya no es una decisión pendiente: Juan la tomó el 2026-08-19 —dos formatos elegibles desde el
programa, y que el fichero conserve su fecha— y está hecho. Lo que queda es probarlo.

**Lo que hay que saber antes de probarlo**, porque cambia lo que se espera: el nombre original
**no está dentro del vídeo**. Ni Sony ni Canon guardan cómo se llamaba su propio fichero. Y el
`c0909` de la biblioteca de hoy es el **índice del censo**, no un número de cámara — que se
parezca a un `C0909.MP4` es casualidad del formato.

Donde sí está es en las **entradas de directorio del disco**, que sobreviven al borrado.

### P6.1 — Recuperar los nombres (~1 h de lectura de disco)

- **Modo:** `Recuperar los NOMBRES originales del disco`
- **Imagen:** `H:\rescate\datos.img`
- **Dónde está el principio del disco:** `H:\rescate\inicio.img`
  *(el clonador parte el primer GiB aparte, y la partición exFAT arranca ahí dentro; sin esto
  las entradas se encuentran pero salen sin posición y no sirven para nada)*

**Debería:** decir en qué offset encontró la partición exFAT, ir dando el porcentaje, y
terminar con algo como *"N entradas de directorio recuperadas: X ficheros y Y carpetas"* y el
CSV escrito al lado de la imagen.

**Ya medido sobre el primer GiB:** 214 candidatos con la forma correcta, **los 214 con el
checksum bueno**, 211 tras deduplicar. Cero falsos positivos.

**Alarma:** que diga que no encuentra partición exFAT (entonces falta el `inicio.img`); que
recupere miles de nombres con pinta de basura (el checksum estaría mal calculado).

### P6.2 — Usarlos (~5 min, en ensayo)

- **Modo:** `Sacar los vídeos con su nombre y su fecha`
- **Imagen:** la misma
- Marca **«Ponerles el NOMBRE ORIGINAL de la cámara»**
- Marca también **«Solo enseñar el plan, sin escribir los vídeos (ensayo)»**

**Debería:** el CSV del ensayo enseña `C0017.MP4` donde antes ponía
`2022-04-01_23-31-42_1920x1080_c0000.MP4`, y el resumen dice cuántos salieron con nombre
original y cuántos cayeron al descriptivo.

**Ya medido con solo el primer GiB escaneado: 38 clips emparejados, y en los 38 cuadra el
offset exacto Y el tamaño exacto.** El clip 0 del censo es `C0017.MP4`; el 1 es `C0021.MP4`.

**Lo importante de mirar aquí:** los que **no** tienen entrada tienen que salir con el nombre
descriptivo de siempre, no con un `C0996.MP4` inventado. Si ves un nombre de cámara en un clip
que no debería tenerlo, eso es un fallo grave y hay que pararlo.

### P6.3 — La fecha

Extrae unos pocos de verdad (`-carve-only`, o quita el ensayo con una imagen pequeña) y mira
la carpeta en el explorador **ordenada por fecha de modificación**: tiene que quedar en el
mismo orden en que se grabó, no todo con la fecha de hoy.

Se apaga con `-no-dates` si alguna vez estorba.

---

## Hoja de resultados

| # | prueba | quién | hecho | resultado |
|---|---|---|---|---|
| P0 | Disco `P:` — verificación de lectura | Claude | ✅ | 475 ficheros, 260,8 GB, **0 ilegibles** |
| P0 | Disco `P:` — copia a `C:` | Claude | ✅ | 475/475, bytes idénticos, **0 errores** |
| P1.1 | GUI: comprobar un vídeo sano | Juan | ☐ | |
| P1.2 | GUI: comprobar uno dañado, entero | Juan | ☐ | |
| P1.3 | GUI: reparar de verdad | Juan | ☐ | |
| P1.4 | GUI: escanear + rescatar imagen | Juan | ☐ | |
| P1.5 | GUI: rescatar sin índice, con audio | Juan | ☐ | |
| P2 | Detección automática (3 familias) | Juan | ☐ | |
| P3 | Los siete clips por el oído | Juan | ☐ | |
| P4 | XAVC S real (H.264 por el camino Sony) | Juan | ☐ | |
| P5 | Prueba en frío con otra persona | Juan | ☐ | |
| P6.1 | Recuperar los nombres del disco | Juan | ☐ | |
| P6.2 | Usarlos en «Sacar los vídeos» (ensayo) | Juan | ☐ | |
| P6.3 | La fecha en los ficheros | Juan | ☐ | |

**Cuando estas doce filas estén llenas, las tres condiciones de 1.0 están cerradas** salvo la
cola larga de A1 (los 54 ficheros), que el propio plan resuelve avisando en vez de arreglando.
