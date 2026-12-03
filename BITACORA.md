# Bitácora del proyecto — hallazgos, decisiones y trampas técnicas

> Este documento es la **memoria transferible** del proyecto: todo el contexto,
> los hallazgos, las decisiones y las trampas técnicas que se aprendieron por las
> malas. Si retomas el proyecto desde cero (otra cuenta, otra persona, otro
> Claude), **lee esto junto con PROYECTO.md**. Aquí está el "por qué" detrás de
> cada línea de código no obvia.
>
> Última actualización: **2026-08-16**. Repo: `AndrewCis/sony-video-rescue` (privado),
> **78 commits**. Version: **v0.5** (ver `PLAN-v0.5.md`; `PLAN-v0.4.md` queda cerrado salvo
> su paso 15, que necesita hardware que falle).
>
> **v0.5** trae cinco cosas que no estaban en ningun plan, y todas salieron de perseguir una
> cifra mal medida: el **segmentador H.264 arreglado** (de 189 a **381 de 435** ficheros
> sanos exactos muestra a muestra; el "14 de 14" que se daba antes era una muestra sesgada),
> **audio en `-avc-rebuild`** sacado de los huecos del recorrido, la comprobacion diciendo
> **en que segundo** falla, y el informe de **los megabytes que el disco no pudo leer**.
> Trampas 96-107, y casi todas son la misma familia: **datos falsos que se leen sin dar
> error**.
>
> Antes, **v0.4**: `-recovery-plan`, `-check`/`-check-full`, y los DIEZ modos de la interfaz
> con un banco que la EJECUTA sin pantalla. Y el
> **bloque 1**: once arreglos de corrección salidos de dos revisiones multiagente
> adversariales, todos medidos (commit `2043c08`);
> trampas 74-95 (las 78-87 son deuda de documentación saldada auditando el
> transcripto completo del proyecto contra el repo — lecciones ya vividas que nunca se
> habían escrito). Antes: **v0.3c**, el programa se comprueba a sí mismo (autoverificación,
> `-verify`, `-ref-auto` / `-repair-auto`); **v0.3b**, rescate del medio (clonador +
> extractor `-extract`, verificados sobre un disco real de 1015 clips); **v0.2 Fase 2**,
> tolerancia genérica (`-tolerant` / `-tolerant-deep`), carving de MP4 genéricos
> (`-mp4-scan` / `-mp4-carve`), perfiles de cámara (`-profile-save` / `-profile-repair`),
> MPEG-TS completo con audio AAC y **AC-3**, auto-emparejamiento de referencia (`-refs`),
> GUI con los cuatro modos, y audio verificado por oído sobre datos reales.
>
> **Qué sigue y en qué orden: `PLAN-v0.5.md`.**
>
> **Para compilar: `.\build.ps1`** (no `make` a secas — ver trampas 27 y 28).
> **Para la regresión: `testbed\run-harness.ps1 -Exe ...\untrunc-60.exe`** (el `-Exe` es
> obligatorio, ver trampa 29). Números de referencia que deben salir siempre:
> 912 / 832 / 686 / 847 / 846 / 357 / 912 frames.

---

## 1. Origen del proyecto

El usuario (Juan) tenía videos Sony borrados de un disco/tarjeta. Los "recuperó"
con software genérico (GetDataBack Pro) pero los archivos salieron como **cáscaras
de puros ceros** (100% `0x00`, verificado con escaneo byte a byte de 79 archivos).
Diagnóstico: los datos ya estaban en ceros al momento de recuperar — TRIM de SSD /
formateo con erase / o tarjeta counterfeit. **Esos archivos concretos eran
irrecuperables** (ceros físicos, no degradación).

### El medio: por qué esos ceros no se pueden leer, y dónde sí queda margen

Juan aclaró después cuál era el medio: no era la tarjeta SD, era un **SSD del que se
desconectó sin expulsar**. Eso no cierra el diagnóstico de arriba —siguen en pie el TRIM, el
formateo con erase y la tarjeta counterfeit, y ninguna se comprobó—, pero sí explica el
mecanismo, y **es lo que define el ALCANCE de esta herramienta**.

**Quien devuelve los ceros no es el NAND, es el controlador.** El TRIM borra la entrada de
la FTL (Flash Translation Layer); desde ahí el controlador ve "esto está sin mapear" y
**fabrica los ceros al vuelo, sin siquiera leer las celdas**. Tiene nombre en la
especificación: **RZAT / DZAT** ("Read Zero After TRIM"). No existe ningún comando SATA/NVMe
que salte la FTL, así que ningún software ve detrás del controlador. Y ese TRIM lo puede
emitir Windows solo, al reparar en silencio un sistema de ficheros que quedó dañado por la
desconexión.

La única vía teórica es el **chip-off forense**, y tiene tres muros: (1) la *garbage
collection* borra físicamente los bloques inválidos en segundos u horas — ahí el dato
desaparece de verdad; (2) el *scrambling* pseudoaleatorio previo a la escritura, con
algoritmo propietario por controlador; (3) muchos SSD son *self-encrypting* aunque el
usuario nunca haya puesto contraseña.

**La asimetría que decide si vale la pena intentarlo.** Las tarjetas SD **no tienen TRIM**
—ni en la cámara ni en un lector USB— y el formateo de la cámara es rápido: borra el índice,
no los datos. Ahí el contenido sobrevive hasta que se graba encima, que es exactamente el
caso que ataca esta herramienta. En un SSD con TRIM no hay nada que atacar. Por eso el
alcance es: **HDD, tarjetas SD y sobrescrituras parciales — no ceros por TRIM**. El pendrive
de §5 es la contrapartida: sin TRIM de por medio, tras un borrado y una sobrescritura
parcial reales sobrevivieron 13 grabaciones.

**Regla operativa, para la próxima:** si un SSD pierde datos importantes, **apágalo de
inmediato**. No lo dejes conectado, no dejes que Windows lo repare, haz la imagen antes de
cualquier escritura. En HDD y en SD hay mucho más margen.

**Evidencia del patrón en este caso**: sobrevivió C7418 —el primer clip de la secuencia— y
todos los XML de 2 KB; el resto quedó en ceros. Esa es la firma de **una copia que nunca
terminó de escribirse**, no la de un borrado.

(No confundir con la trampa 1 de DISENO-v0.3: allí un HDD moribundo devuelve ceros en vez de
dar error cuando la lectura falla. Aquí no hay lectura fallida — el controlador contesta
ceros correctamente, porque es lo único que le queda.)

De ahí nació el objetivo real: una **herramienta de rescate de video** que trabaje
con la información que *sí* sobrevive — archivos parcialmente sobrescritos,
fragmentos, imágenes de disco crudas.

### Las tres fases del código, medidas

El punto de partida no era untrunc a secas. `src/rsv.cpp` llega hasta aquí en tres
tramos, y conviene tenerlos separados para no atribuir mal el trabajo:

| fase | `rsv.cpp` | qué aportó |
|---|---:|---|
| **untrunc de anthwlock** (método de Ben) | 464 líneas | `isRtmdHeader`, `isPointingAtRtmdHeader`, `Mp4::repairRsvBen`. Repara RSV **truncados al final**. |
| **Juan + ChatGPT** (mar–jul 2026) | +929 | **El reenganche (resync).** Es lo que rompió el techo de vídeo recuperable del untrunc original. Verificado, ver abajo. |
| **este proyecto** (jul–ago 2026) | +1.744 | Tolerancia a daño interno, POC, validación por decodificador, freeze de línea de tiempo, carving, rescate de audio. |

Fuentes de los números: `464` = `gh api repos/anthwlock/untrunc/contents/src/rsv.cpp?ref=master`;
`1.393` = `git show <primer-commit>:src/rsv.cpp | wc -l`; `3.137` = estado actual.

El repositorio pasó de unas 19.500 líneas el 2 de agosto de 2026 a unas 24.500 el 8
de agosto de 2026, tras sumar el extractor, mp4meta y el clonador de v0.3b.
Los créditos de desarrollo están en [PROYECTO.md](PROYECTO.md#créditos-de-desarrollo).

### Por qué el untrunc original se quedaba corto (verificado en el código)

No era un límite de tamaño ni de duración. El bucle principal del `rsv.cpp` original
abandona en cuanto una posición no empieza con una cabecera rtmd:

```cpp
if (rtmd_count == 0) {
    logg(V, "no rtmd packets found at ", pos, ", ending\n");
    break;              // se acabó el rescate
}
```

Siete `break` y **cero** lógica de reenganche (`grep -ci resync` sobre el fichero
original = 0). Es decir: **la primera irregularidad de la cadena rtmd termina la
recuperación**, y se conserva solo lo procesado hasta ahí. Por eso el efecto parece un
límite de duración: cuanto más larga es la grabación, más probable es tropezar pronto
con algo. Un clip de 38 s puede salir entero; uno de media hora casi seguro que no.

Lo que lo arregla ya estaba en el **primer commit** de este repo, o sea en la fase de
Juan con ChatGPT: `findRtmdNearFileOffset()` más un barrido de reenganche que se va
ensanchando cuando el siguiente GOP no aparece donde se esperaba, y un contador
`resyncs` en las estadísticas (11 menciones a `resync` en la base; 12 hoy).

**Evidencia del resultado** (`C7573.RSV`, grabación real de Juan, reparada el
2026-03-25 con su build de esa fase):

| | |
|---|---|
| RSV de entrada | 21.696 MB (21,7 GB) |
| MP4 reparado | 1.778,65 s = **29 min 38 s**, **42.645 fotogramas** HEVC 4K |
| sincronía | audio 1.778,78 s vs vídeo 1.778,65 s → **125 ms en media hora** (0,007 %) |

Comprobar de nuevo: `ffprobe -v error -show_entries stream=nb_frames,duration <fixed.MP4>`.

**Filosofía que guía todo** (definida con el feedback de Juan a lo largo del
proyecto): *freeze beats glitch, and honesty beats both* — mejor congelar un frame
que mostrar basura; mejor decir la verdad (informe honesto, silencio en vez de
ruido, nada de MP4 vacíos) que fingir magia.

**Cámara/formato**: Sony XAVC. Video HEVC (hvc1), audio PCM (twos = s16be), pista
de metadatos rtmd. Toda la videoteca de Juan es HEVC (XAVC HS). El rtmd es la clave:
paquetes de metadatos con un patrón fijo (`00 1c 01 00 .. f0 01 00 10`) cada ~19456
bytes, que sirven de faro para navegar el archivo.

---

## 2. Cronología (los primeros 19 commits, agrupados por tema; el resto está en git log y en los registros de DISENO-*)

**Base y tolerancia a sobrescritura** (fases 2/3a/3b):
- `97182f0` estado inicial (rsv.cpp con el modo RSV heredado + primeras mejoras)
- `c23f0b9` informe JSON de daños
- `2916ae5` paridad H.264 (análisis estructural + validación por decodificador)
- `dd37938` anti-glitch: decoder estricto, IRAP a mitad de GOP, audio anti-ruido, fix del audio de cola
- `c95b895` validación POC (picture order count) contra slices foráneos
- `0c0d65c` sembrar histogramas de patrón desde la referencia
- `ccb3027` POC por-slice + recorte preventivo del frame "rozado"

**Carving (imágenes de disco)**:
- `ec6cde7` pasada 1: `-rsv-scan` censa islas rtmd
- `fb2767a` pasada 2: `-rsv-carve` reconstruye cada clip
- `7d0ca5f` fusión de cadenas de continuación (clip partido → un MP4)
- `ebc7610` compactar el mdat de salida (solo bytes referenciados)

**Robustez y entrega**:
- `418ec82` documentar los modos (README_RSV_PATCH.md)
- `9654ebc` enlace estático (`-static`)
- `8353b17` no escribir MP4 vacío cuando no se recupera nada
- `b3b62f9` documento maestro PROYECTO.md
- `ae5b09a` hardening de la auditoría (bit reader acotado, etc.)
- `cfed11e` banco de imagen fragmentada
- `da236d3` umbral de continuación 2s + selector `-carve-only`
- `2cc9c6a` audio anti-ruido por ratio de correlación

---

## 3. Hallazgos técnicos y TRAMPAS (lo que se aprendió por las malas)

Estas son las cosas no obvias. Si tocas el código, ten esto presente:

1. **`constant_duration_` y el freeze**: `Track::fixTimes()` y `saveSampleTimes()`
   IGNORAN `times_` (duraciones por muestra) si `constant_duration_ != -1`. Por eso
   `freezeVideoGap()` debe resetear `constant_duration_ = -1` en el primer freeze, o
   la extensión de duración no tiene efecto y el A/V se desincroniza.

2. **El timecode rtmd NO es un contador lineal**: es SMPTE — byte 13=HH, 14=MM,
   15=SS, u16be@16 = frames MOD fps. El primer intento (leerlo como u16 lineal)
   rompió todo en el wrap 23→0. Hay que convertirlo a frame absoluto con
   `HH*3600+MM*60+SS)*fps + frames`. fps nominal = round(timescale/duration).

3. **POC con signo**: esta Sony usa `log2_max_poc_lsb=16`, y las "leading pictures"
   llevan POC **negativos** (0xFFFE = −2). El chequeo de rango debe centrar con
   signo, o trunca TODOS los GOPs sanos.

4. **Histogramas posicionales a tamaño fijo (256)**: el fallback `frames_per_gop=12`
   dejaba sin vigilar las posiciones 12-23 del GOP. Se dimensionan a 256 fijo.

5. **Oráculo bytes/frame (EMA)**: debe medirse **inicio-de-bloque a inicio-de-bloque**
   (span = un GOP entero), NO entre paquetes adyacentes (que difieren en 1 frame).
   El bug original inflaba el estimador 24× y rechazaba bloques reales.

6. **El audio "assumed tail" del último GOP** apuntaba a `file_size − chunk_size`,
   que en un MP4 finalizado es el **moov + XML**, no audio → ráfaga de ruido al final
   de TODA reparación desde siempre. Ahora se toma tras el último frame de video.

7. **Recorte preventivo del frame "rozado"**: al truncar un GOP sospechoso se corta
   **un frame extra hacia atrás**, porque la región de daño suele empezar a mitad del
   payload del sample ANTERIOR al primer detectablemente-malo, y ese sample decodifica
   basura "válida" (CABAC) que ningún chequeo de headers ve.

8. **Enlace estático obligatorio** (`-static` en el makefile): el runtime MinGW de
   msys64 (con que se compila untrunc) CHOCA con el de Qt (mingw1310) cuando ambos
   ejecutables conviven en la misma carpeta (`dist/`). El estático elimina la
   dependencia de DLLs.

9. **Compactación del mdat y offsets**: `already_excluded_` de cada chunk se calcula
   con búsqueda binaria sobre los prefijos de bytes excluidos; `sequences_to_exclude_`
   DEBE quedar ordenado y sin solapes; el `assert(end-start==new_length)` del writer
   (atom.cpp) valida la contabilidad. `write()` de BufferedAtom maneja bien una
   exclusión en offset 0 (escribe 0 bytes y salta).

10. **Los parsers de bits heredados NO chequean límites**: `readBits`/`readGolomb`
    (common.cpp) dereferencian y avanzan sin verificar el fin del buffer. Por eso los
    parsers HEVC nuevos usan `struct BitReader` (en rsv.cpp) que sí acota. Ver §4.

### Trampas específicas de MPEG-TS (`rsv_ts.cpp`, v0.2)

11. **Nunca te quedes con la PRIMERA copia de PAT/PMT.** El TS repite las tablas cada
    ~100 ms (cientos o miles de copias). Aceptar la primera y hacer `break` significa
    que un solo byte dañado ahí aborta toda la recuperación de un archivo por lo demás
    intacto — justo lo contrario de la redundancia que hace fuerte al formato. Regla:
    validar **CRC-32/MPEG-2** (poly 0x04C11DB7, init 0xFFFF FFFF, sin xor final; la
    sección es válida si el CRC sobre sus `3+section_length` bytes da 0) y seguir
    buscando hasta obtener un programa **usable**.

12. **El payload útil son 188 bytes desde el sync, no `stride`.** En M2TS (192) y FEC
    (204) los bytes extra son ATS/paridad y NO forman parte de la sección/payload.
    Acotar a `stride` lee basura ajena.

13. **Un `continuity_counter` repetido es LEGAL** (ISO 13818-1 permite duplicar un
    paquete). Contarlo como error infla las estadísticas de daño, y —peor— reinyectar
    su payload **duplica bytes en el ES** y corrompe el frame. Duplicado = saltar.

14. **`sync_off` es la fase ABSOLUTA del primer sync**, no un offset dentro del
    paquete. Un fragmento carveado puede empezar a mitad de paquete, así que la
    detección debe probar todas las fases (puntuando por racha de syncs consecutivos,
    no por un porcentaje sobre una ventana fija).

15. **La cabecera PES puede no caber en un paquete.** Si `9 + PES_header_data_length >
    payload`, el resto de la cabecera va en el siguiente paquete: hay que consumirlo,
    no meterlo en el ES (si no, el stuffing acaba dentro del video).

16. **El ES Annex-B NO sirve como mdat de un track `hvc1`/`avc1`**, que exige NALs con
    prefijo de longitud (HVCC/AVCC). Para la síntesis de moov (Paso 1.4) hace falta un
    modo de escritura que convierta al vuelo — es la inversa del bsf
    `hevc_mp4toannexb`. Se deja el modo Annex-B crudo para poder seguir verificando
    byte a byte contra ffmpeg.

17. **`FileRead::length()` cachea el tamaño al abrir.** Si el fichero crece después
    (p.ej. al anexar el audio al ES), el `mdat` montado sobre él se queda con el
    tamaño viejo y los datos nuevos quedan FUERA del archivo escrito — la pista
    existe pero decodifica 0 bytes. Regla: terminar de escribir el ES **antes** de
    `openFile()`/montar el `BufferedAtom`.

18. **Comparar `framemd5` entre contenedores distintos NO es válido.** MP4 vs TS da
    hashes totalmente distintos aunque el vídeo sea el mismo (distinta
    inicialización del decodificador, frames de borde). Se comprueba con un control:
    el propio remux de ffmpeg también "difiere". Lo válido es comparar sobre los
    **ES crudos** (o el PCM crudo, para audio).

19. **Un track `mp4a` exige AAC crudo, sin cabeceras ADTS**, y una entrada `stsd` con
    `esds`/AudioSpecificConfig. Cuando la referencia trae otro códec (Sony da PCM
    `twos`), hay que fabricar el `stsd` entero — `stsd` se guarda como bytes crudos
    (es DUAL_STATE, sus hijos no se parsean), así que basta reemplazar `content_`.
    Al hacerlo hay que resetear también `constant_size_` (PCM lo usa, AAC no puede)
    y `constant_duration_`.

20. **`grid.sync_off` es RELATIVO al buffer de detección**, que empieza en
    `range_start` — no es un offset absoluto del fichero. Tratarlo como absoluto
    desalinea todo el barrido y rompe cualquier carving con `range_start != 0` (no se
    ve ni un sync). Lo correcto: `pos0 = range_start + grid.sync_off`.

21. **No dispares un re-enganche al rechazar un intruso**: reinicia la búsqueda de
    retícula en el MISMO sitio, la vuelve a encontrar y entra en bucle infinito (el
    programa se cuelga). Lo correcto es seguir caminando la retícula saltando
    paquetes hasta que aparezca un PES cuyo PTS continúe la grabación — y además es
    mucho más barato que re-detectar.

22. **El rango de carving debe ser la extensión PROPIA de la grabación** (la unión de
    sus islas), no "hasta que empiece la siguiente". En una imagen las grabaciones se
    intercalan; estirar el rango hace que una absorba fragmentos de otra. Lo que caiga
    dentro y no sea suyo lo rechaza el demuxer por continuidad de PTS/timecode.

### Trampas del camino clásico (ISO-BMFF genérico, v0.2 Fase 2)

23. **El camino clásico deja `times_` VACÍO** — es `fixTimes()` quien lo puebla con
    las duraciones de la referencia (`orig_times_`, privado). Cualquier pasada que
    necesite la duración por muestra debe correr **después** de `fixTimes()`, y volver
    a llamarlo si modifica `times_` (para recalcular `duration_`). Un respaldo del
    tipo `timescale/25` da 960 donde lo real es 1001 y la duración sale mal.

24. **Durante la reparación los offsets de chunk son RELATIVOS al contenido del
    mdat**, no absolutos: `saveVideo()` les suma después la base de salida. En el
    camino Sony coinciden con los absolutos solo porque allí el mdat se monta con
    `start_ = -8` (⇒ `contentStart() == 0`). Para leer los bytes de una muestra:
    `current_mdat_->getFragment(chunk.off_, size)`, sin restar `contentStart()`.

25. **Al reconstruir chunks hay que preservar `already_excluded_`.** Con `-s` el
    camino clásico excluye secuencias del mdat y `applyExcludedToOffs()` remapea los
    offsets con ese valor; si se pierde, el fichero final apunta a bytes equivocados
    y el decodificador lanza `Invalid NAL unit size`.

26. **`already_excluded_` se RESTA al final, no se suma.** Matiz de la 24/25 que costó
    un bug: durante la reparación `chunk.off_` **ya es** la posición en la fuente (por
    eso `getFragment(off_, size)` lee bien). La conversión a coordenadas del mdat de
    salida ocurre una sola vez, en `applyExcludedToOffs()`: `c.off_ -= c.already_excluded_`
    (`track.cpp:882`). Al calcular la cobertura de bytes yo sumaba `already_excluded_`
    "para volver a la fuente" y el salto se contaba **dos veces**: 8.325.096 bytes de
    hueco donde solo había 4.162.548. Señal de alarma útil: el número medido era
    exactamente el doble del `skipped=` que imprime `chkOffset`.

27. **El objetivo del makefile es `untrunc-60`, SIN `.exe`.** El makefile elige la
    versión de FFmpeg con `$(firstword $(MAKECMDGOALS))`; `make untrunc-60.exe` no casa
    con ninguna rama, deja `FF_VER=shared` y responde **"Nothing to be done"** sin
    compilar. El `.exe` viejo sigue en su sitio, así que las pruebas posteriores miden
    el binario anterior y parecen decir que el código nuevo "no hace nada". Pasó justo
    eso: dos "compilaciones" seguidas que nunca ocurrieron. Usar `build.ps1`.

28. **gcc de mingw resuelve el temporal con la API de Windows.** Lanzado desde un shell
    POSIX, `TMP`/`TEMP` llegan como rutas tipo `/tmp`, Windows no las entiende y cae a
    `C:\WINDOWS`, que no es escribible: *"Cannot create temporary file in C:\WINDOWS\:
    Permission denied"*. También tumba el `./configure` de FFmpeg con *"C compiler test
    failed"*, lo que despista mucho porque parece un problema de FFmpeg y no del
    temporal. `build.ps1` fija `TMP`/`TEMP` a una ruta Windows real. Además crea el
    marcador `ffmpeg-6.0/config.asm` (no existe porque se configuró con
    `--disable-x86asm`, pero el makefile lo pide como prerequisito de orden y sin él
    relanza el `configure` entero).

29. **El harness usa `untrunc.exe` por defecto, que es el build `shared` y está viejo.**
    `run-harness.ps1` trae `-Exe C:\work\untrunc-master\untrunc.exe` como valor por
    defecto; correrlo sin argumentos NO prueba el código recién compilado. Siempre:
    `run-harness.ps1 -Exe C:\work\untrunc-master\untrunc-60.exe`. (Pista para detectarlo:
    el binario viejo recupera MÁS frames — 837/755/877/866/446 — porque es de antes de
    las capas de tolerancia, que descartan a propósito lo que decodifica a basura.)

30. **Un GOP sin keyframe de arranque no se puede validar con el decodificador.** Si la
    lista de GOPs empieza en una muestra que no es keyframe (porque el primer keyframe
    no está en el índice 0), decodificarlo suelto falla siempre: eso es un falso
    positivo, no daño. Hay que saltárselo explícitamente.

31. **Las cabeceras de box NO están alineadas a sector.** Al buscar ficheros dentro de
    una imagen es tentador barrer cada 512 bytes (los ficheros empiezan en un cluster).
    Funciona para el `ftyp`, que está en el byte 0 del fichero — y **falla del todo**
    para el `mdat`, que está a mitad de camino (en el banco, offset 3.159.184, no
    alineado). El primer intento encontró 0 balizas `mdat` por esto. Solución: barrer
    byte a byte con un discriminador de un byte (el tipo de box empieza en +4, así que
    solo las posiciones cuyo byte +4 sea `'f'` o `'m'` se comparan enteras) — 2 s para
    470 MB.

32. **Al resincronizar un carver, una regla estructural evita que un clip se trague al
    siguiente.** Puentear la cabecera destruida saltando a la siguiente baliza es
    correcto, pero sin límite el recorrido salta al `mdat` del fichero de al lado y
    produce un candidato de 219 MB donde había dos de 108. La regla que lo corta:
    **una vez consumido el `mdat`, lo único que puede seguir legítimamente es un `moov`
    final**.

33. **Estado estatico + varios ficheros en el mismo proceso = informes contaminados.**
    Las estadísticas de las pasadas de tolerancia viven en un estado de fichero
    (`g_tol_stats`). `-mp4-carve` repara varios clips en una sola ejecución, así que el
    segundo heredaba las cifras del primero: los informes de los clips 2 y 3 declaraban
    un agujero de 4.162.548 bytes que no tenían, y la validación por decodificador
    miraba GOPs junto a huecos fantasma. Hay que llamar a `resetToleranceStats()` al
    empezar cada reparación. Se detectó comparando el JSON con lo que decía la consola
    ("ninguna muestra sospechosa") — **las dos salidas no coincidían**.

34. **Un perfil de cámara NO puede ser un fichero de parámetros.** `parseHealthy()` abre
    la referencia con `avformat_open_input()` **por ruta**, y `genDynPatterns()` aprende
    los patrones de los **bytes reales** del fichero sano (~100 transiciones de chunk vía
    `getFragment`). Sin datos no hay aprendizaje. Un perfil es un **MP4 corto y válido**
    — y entonces no hace falta ningún código de carga nuevo: se pasa como referencia.
    Medido en el banco (HEVC 4K ~48 Mbps): 12 MB y 24 MB → 391 frames con aviso de DTS
    no monótono; **48 MB → 408 limpios, idéntico a la referencia de 108 MB**. Un perfil
    útil pesa MB, no KB.

35. **`~Mp4` no liberaba `current_file_`.** Además de la fuga, el `FILE*` seguía abierto
    y en Windows eso **impide borrar o renombrar el fichero** después. Lo destapó
    `-profile-save`, que no lograba borrar su recorte intermedio de 54 MB. Al arreglarlo,
    el orden importa: primero `delete root_atom_` (los `BufferedAtom` leen a través de
    `current_file_`) y después el fichero.

36. **En un MP4 `hvc1` los conjuntos de parámetros están SOLO en el moov.** El `hvcC`
    del stsd los guarda, y el bitstream del mdat no los repite (a diferencia de `hev1`,
    `avc3`, MPEG-TS o Annex-B). Comprobado sobre GP1: **cero** start codes en los datos.
    Consecuencia para el emparejador: un MP4 `hvc1` sin moov **no se puede identificar
    por su vídeo** — la información ya no está en el fichero. Sony y MPEG-TS sí, porque
    sus balizas están repartidas por todo el fichero. Cuando no hay ninguna señal hay que
    **decirlo y no elegir**, en vez de inventarse una respuesta.

37. **Buscar una cabecera de NAL "a pelo" es puro ruido.** Primer intento del olfateador:
    contar bytes `0x67` (SPS de H.264). En 108 MB de HEVC dio **2976 "coincidencias"** y
    declaró el fichero H.264. Un byte, o dos, aparecen por azar cada pocos KB. Hay que
    exigir que el NAL venga **delimitado** como en un stream real: start code Annex-B, o
    prefijo de longitud de 4 bytes **encadenado** (donde acaba ese NAL debe empezar otro
    con una longitud también plausible).

38. **El respaldo del tamaño de GOP era un 12 fijo, y eso envenena los perfiles.** Cuando
    `countConsecutiveRtmdPackets` no puede contar el primer bloque (le pasa a C2490), el
    código caía a `frames_per_gop = 12` siendo el GOP real 24, y el chunk de audio salía
    a la mitad (96096 en vez de 192192 bytes). El fichero original lo sobrevive porque
    conserva su propia tabla de chunks — pero un **perfil** generado con ese valor congela
    la geometría equivocada y desincroniza el audio a la mitad (6.005 s donde el original
    da 12.012 s) en todo lo que se repare con él. Respaldo correcto: el **espaciado de
    keyframes de la referencia sana**, que *es* la estructura de GOP.

39. **Verificar un perfil mirando el moov no sirve; hay que decodificar.** El perfil malo
    de C2490 declaraba los 276 fotogramas correctos, con las duraciones correctas, y aun
    así **265 decodificaban**. Y el banco de prueba debe ejercitar datos que el perfil
    **no contiene**: con un banco del 25% del original —dentro de los 53 MB del propio
    perfil— la prueba es circular y el perfil defectuoso aprueba con nota.

40. **"Tiene moov" no significa "está sano".** Al hacer carving es tentador dejar
    intactos los clips cuyo índice sobrevivió. Medido: un clip con el `moov` perfecto y
    4 MB de ceros en los datos salía con 407 frames y errores de AAC. Si el usuario pidió
    `-tolerant`, hay que pasar **todos** los clips por la reconstrucción; y si no, decir
    explícitamente que el fichero se deja **sin verificar**.

### Trampas del rescate del medio (`extract.cpp`, `mp4meta.cpp`, v0.3b)

41. **Los ceros de relleno no son daño.** Un MP4 de cámara no es sólido: el `mdat` se
    sobredimensiona mientras se graba y el sobrante queda a cero, y entre trozos hay
    huecos. Si el daño se mide sobre el rango entero del fichero, esos ceros cuentan
    como bytes ilegibles. **Medido en el caso real:** el clonador marcó como sospechosos
    3 MB de ceros justo antes del `moov` del clip 2 y el vídeo salía "con huecos"
    estando perfecto — de los 11 primeros clips, **8 eran falsos positivos**. La medida
    correcta es cruzar los tramos ilegibles con lo que reclaman las tablas
    `stco`/`co64` + `stsc` + `stsz`: solo cuenta lo que alguna muestra usa de verdad.
    Prueba de que no se pasa de listo en la otra dirección: los 12 clips que el análisis
    anterior marcaba como dañados **siguen marcados**, con las mismas cifras; solo el
    1001 (0,09 MB, todo en relleno) pasó a limpio.

42. **La fecha del `mvhd` puede ser la de la COPIA, no la de la grabación.** Comprobado
    con tres clips que traían las dos: `quicktime.creationdate` decía 2022-02-18/19 y el
    `mvhd` decía 2022-03-09 12:04–12:05 para los tres — firma inconfundible de un volcado
    por lotes. Por eso manda la cadena de texto (`com.apple.quicktime.creationdate`,
    `©day`) y el `mvhd` es solo el respaldo. Prueba de que las fechas resultantes son de
    grabación: el día más cargado (131 clips) las reparte por todo el día, máximo 3 en el
    mismo minuto; un volcado daría cientos en el mismo minuto.

43. **El tiempo del `mvhd` se formatea con `gmtime`, nunca con la hora local.** El campo
    cuenta segundos desde 1904-01-01 y el estándar dice UTC, pero **casi todas las
    cámaras escriben ahí su reloj local**. Aplicar el huso de la máquina que hace el
    rescate desplazaría la hora de forma arbitraria; formateando en UTC sale exactamente
    lo que escribió la cámara, que es la hora que el dueño recuerda.

44. **La marca del `ftyp` no es la marca de la cámara.** `mp42`, `isom`, `mp41`, `qt  `
    son marcas de CONTENEDOR y las usa medio mundo. Meterlas en el nombre daba 737 de
    1015 ficheros llamados `..._mp42_...` sin haber informado de nada. Solo se pone
    cámara cuando hay `make`/`model` de verdad, o cuando la marca sí identifica familia
    (`XAVC`→Sony, `crx `→Canon).

45. **En `ilst` el tipo del box es un NÚMERO, no texto.** Apple/GoPro/DJI guardan los
    metadatos en `moov/meta`: el box `keys` lista los nombres largos
    (`com.apple.quicktime.creationdate`) y cada item de `ilst` se identifica por su
    POSICIÓN (1, 2, 3...) en esa lista. Un recorrido de boxes que exija que el tipo sea
    imprimible —lo razonable en cualquier otro sitio— corta en el primer item y no
    encuentra nada.

46. **`meta` es FullBox en ISO-BMFF y box normal en QuickTime.** En el primero hay 4
    bytes de version+flags antes de los hijos; en el segundo no. Se distingue mirando si
    el primer hijo empieza en el byte 0 o en el 4 del contenido.

47. **Nunca pongas `[` ni `]` en un nombre de fichero que vayas a manejar con PowerShell.**
    En `-Path` los corchetes son **clases de caracteres**, así que
    `Remove-Item "...[incompleto].MP4"` no borra nada **y no da error**: dice que hizo el
    trabajo. Pisado de verdad al intentar limpiar tres extracciones a medias; se creyó
    borrado y el disco seguía lleno. Vale `-LiteralPath`, pero la lección real es que el
    sufijo de daño no debe llevar caracteres que alguna herramienta interprete: se pasó
    de `_[huecos 3%]` a `_huecos-3pct` (fuera corchetes y fuera `%`, que en cmd.exe abre
    una variable).

48. **Una excepción al reparto de destinos es un agujero en el reparto de destinos.** Los
    clips estructuralmente rotos iban a `para-reparar/` del PRIMER destino sin pasar por
    la comprobación de espacio. Con 17 GB de rotos y 297 libres parecía inocuo, y en el
    caso real **se comió los 10 GB de reserva y falló al escribir tres ficheros**, dejando
    dos de 0 bytes y uno a un tercio. Si una ruta del código elige destino, TODAS tienen
    que hacerlo.

49. **Un fallo de escritura deja el fichero a medias, no lo deshace.** `mp4ExtractRange`
    abre, escribe hasta que falla y devuelve `false`, pero el fichero parcial se queda en
    disco — con la etiqueta `cNNNN` correcta, así que un recuento por nombre lo da por
    bueno. **La verificación tiene que ser por TAMAÑO contra el censo**, no por presencia:
    fue lo que destapó que "1015 ficheros" eran en realidad 1012 buenos y 3 truncados.

### Trampas de la segunda auditoría multi-agente (2026-08-08)

50. **Un tamaño de box es una RECLAMACIÓN, no un hecho.** En una imagen de disco, un
    `mdat` con tamaño obsoleto (su fichero fue sobrescrito), o con `size==0` ("hasta el
    final"), reclamaba hasta el final de la imagen; el censo tomaba esa reclamación como
    cobertura y **descartaba todas las balizas posteriores** — clips reales desaparecían
    en silencio, y la extracción arrastraba decenas de GB ajenos. La cobertura solo debe
    avanzar sobre bytes **validados box a box**; lo reclamado se acota con el clip
    vecino (`claim_from` en `mp4carve.cpp`).

51. **En Windows, `ifstream`/`ofstream` de MinGW abren con el fopen ESTRECHO (ANSI).**
    Una ruta con tildes o eñe falla el open en silencio, y el diagnóstico miente ("ficha
    vacia" con la ficha perfecta; biblioteca entera inutilizable). Todo el resto del
    proyecto ya usaba `my_open` (UTF-16 + `_wfopen`); los ficheros de texto van ahora
    por `readWholeFile`/`writeWholeFile` (common.cpp). Regla: **nunca** abrir por ruta
    con streams estrechos en este código.

52. **`~Mp4` tampoco cerraba `context_`** (el AVFormatContext de `avformat_open_input`
    en parseHealthy): fuga + un handle abierto sobre la REFERENCIA en cada Mp4 efímero
    (probeFingerprint, banco de -profile-save). Cerrado en el destructor. Y el intento
    de liberar también `current_mdat_` fue un **doble free** real: `saveVideo` lo ADOPTA
    en el árbol con `root_atom_->replace()` — está documentado en el propio destructor.

53. **La cobertura de bytes se mide por CHUNK, no por muestra.** Una pista PCM de media
    hora son ~86 millones de muestras: el vector de cobertura de `restoreTimelineHoles`
    moría por memoria antes de medir nada. Las muestras de un chunk son contiguas por
    construcción — un tramo por chunk da la misma cobertura con ~4 órdenes menos.

54. **`exit(0)` dentro de una función llamada en bucle mata el bucle.** Con `-skip`,
    `Mp4::repair()` sale del proceso si su salida ya existe; dentro del bucle de
    `-mp4-carve` eso dejaba los clips restantes sin reconstruir, en silencio. La
    comprobación se hace ahora en el driver, que salta SOLO ese clip.

55. **Una detección asíncrona debe recordar PARA QUÉ se lanzó.** En la GUI, cambiar el
    fichero mientras `-fingerprint` corría estampaba el fichero nuevo con la huella del
    viejo — y de forma pegajosa (nunca se re-detectaba, porque `detectedFor_ == path`
    cortocircuitaba). El resultado se asocia a `detectPath_` (lo que se lanzó), no a lo
    que haya en el campo al llegar la señal; si difieren, se relanza.

56. **El PES de AC-3 viaja en `private_stream_1` (0xBD), no en 0xC0-0xDF.** La puerta
    de stream_id del demuxer de audio solo aceptaba audio MPEG: todos los PES de AC-3
    se rechazaban y el demux decía "sin audio" con el stream sano. (Del mismo trabajo:
    AC-3 va ENTERO al mdat — 1536 muestras/frame, entrada `ac-3`+`dac3` — a diferencia
    del ADTS, al que se le quita la cabecera.)

### Trampas al reparar clips sin índice (2026-08-10, de los 16 rotos del rescate real)

57. **Un fichero que perdió el `moov` es un BLOB, no un fichero: va por `-rsv-carve`, no
    por `-rsv-ben`.** Parece un detalle de invocación y es la diferencia entre rescatar
    casi todo y no rescatar casi nada. Medido sobre el mismo clip Sony de 193 MB:
    `-rsv-ben` → **111** fotogramas de 1770; `-rsv-carve` → **1740**. `repairRsvBen`
    espera una estructura que se pueda seguir; el carving busca las balizas rtmd y
    reconstruye desde ellas, que es justo lo que queda cuando el índice murió.

58. **Cuando el GOP real dura más que un bloque `rtmd`, el recorrido lo parte en dos y la
    mitad impar se tiraba entera.** El motor deriva `frames_per_gop` de
    `first_rtmd_count * video_samples_per_rtmd` (30 × 1 = 30) mientras la referencia dice
    por espaciado de keyframes que el GOP son 60 — **y lo imprime dos líneas antes**. Los
    bloques impares arrancan a mitad de GOP y ahí saltaban DOS controles, ambos legítimos
    en su sitio:
    - el POC aprendido POR POSICIÓN (`POC 16 != expected 0`). Solo tiene sentido exigirlo
      donde de verdad empieza un keyframe.
    - la validación por decodificador (`decoder output count 28 < input 30`, con
      **`corrupt=0`**). Un bloque que empieza a mitad de GOP referencia imágenes del
      bloque anterior, así que validado EN AISLAMIENTO el decodificador no puede sacar sus
      primeros fotogramas; en el fichero final sí estarán, porque delante va el bloque
      anterior. **El pesimismo era del método de validación, no del dato** — y el
      `corrupt=0` lo decía.
    Arreglado con `poc_chunk_ratio` + `gop_starts_at_keyframe`: con ratio 1 (todo lo
    anterior) no cambia nada. Verificado con el arnés **byte-idéntico**
    (912/832/686/847/846/357/912). Sobre los tres clips Sony reales: 13,5 → 187,5 MB,
    18,5 → 312,3 MB, y el tercero pasó de 37 fotogramas congelados a **0**.

59. **No todas las cámaras escriben AUD, y el buscador de fotogramas depende de ellos.**
    Los clips Canon EOS 70D sin cabecera no dan un solo fotograma con NINGUNA referencia.
    Comprobado sobre los bytes: en 8 MB de uno de ellos hay **0 AUD** (ni `00 00 00 02 09`
    ni Annex-B `00 00 00 01 09`), 0,3 % de ceros y los 256 valores de byte presentes — es
    vídeo comprimido, pero sin marcadores de unidad de acceso. Para esa familia habría que
    segmentar recorriendo NALs por longitud en vez de buscar AUD. **Es la limitación
    conocida más gorda del camino genérico**, y explica 4 de los 16 clips no recuperados.

60. **La cadena de firmware identifica la cámara cuando no hay metadatos.** Un clip sin
    fecha ni modelo traía `GPRO` y `HD7.01.01.90.00` en los primeros 48 bytes; los 20
    clips `mp41` sanos de la biblioteca traían **exactamente el mismo** firmware. Con esa
    referencia pasó de 0 paquetes a 1655. Leer los primeros 256 bytes de cada fichero y
    buscar firmas de fabricante es barato y a veces es la única pista que queda.

61. **Comprobar el resultado de un arnés por el fichero resumen es un error si el arnés
    sigue corriendo.** `summary.md` se escribe AL FINAL; leerlo a mitad devuelve el de la
    corrida anterior, con los mismos números de siempre — o sea, exactamente el resultado
    que uno espera ver. Se dio por bueno un arnés que no había terminado. La comprobación
    honesta mira la **fecha del fichero** y, si hace falta, los `*.report.json` de cada
    paciente, que sí son de la corrida en curso.

62. **La marca de la cámara NO basta para elegir referencia: hace falta la firma del MODO.**
    Lo cazó Juan por el ojo — un clip reparado salía **todo gris**. La cámara estaba bien
    identificada (GoPro, firmware `HD7.01.01.90.00` idéntico) pero la referencia era de
    1080p y el clip roto era el **proxy LRV de 848×480** que la GoPro graba en paralelo a
    cada toma. Mismo fabricante, mismo firmware, misma hora de grabación, resolución
    distinta: el `avcC` copiado de la referencia configuraba el decodificador a 1920×1080
    para datos de 480p → `top block unavailable for requested intra mode` y pantalla gris.
    Con la referencia de 480p: **cero errores de decodificación**.

    El discriminador es **KB por fotograma**, y es barato, agnóstico del códec y —esto es
    lo importante— **medible en los DOS lados sin necesidad de `moov`**: bytes del fichero
    dividido por número de AUD. Medido:

    | | KB/fotograma |
    |---|---|
    | GoPro 1920×1080 | 93 |
    | el clip roto | **7,4** |
    | GoPro 848×480 (proxy) | **5,5** |

    Es exactamente lo que `gop_bytes` hace para Sony (espaciado de balizas rtmd),
    generalizado. Debe entrar en `probeFingerprint()` y en el emparejador: habría elegido
    la referencia correcta sola. Ojo, además, con que **cualquier biblioteca de GoPro o DJI
    contiene las dos versiones de cada toma** — con la misma marca, el mismo firmware y la
    misma hora. Sin firma de modo, el emparejador se equivoca la mitad de las veces.

    Contraprueba hecha sobre los otros seis clips reparados: su KB/fotograma coincide con
    el de su referencia en todos. El fallo era solo de ese.

63. **`mdat` son cuatro letras ASCII y aparecen por azar. La geometría del disco las
    delata.** Cinco de los dieciséis "vídeos rotos" del rescate no eran ficheros: eran la
    palabra `mdat` salida por casualidad dentro de los datos de otra grabación, con un
    campo de tamaño que resultó plausible. Fallaban los cinco **exactamente igual** (el
    recorrido consume ~192 KB como PCM y se para) y ninguna referencia los arreglaba,
    porque no había nada que arreglar. Se perdieron horas antes de verlo.

    El discriminador no está en el formato, está en el **disco**: un sector son 512 bytes.

    | | offset en la imagen | alineado a |
    |---|---|---|
    | c967, c971 (reales) | 516.887.674.880 / 532.276.576.256 | 64 KB |
    | c876, c877 (reales) | 407.310.434.304 / 409.163.792.384 | 64 KB / 1 MB |
    | **los 5 fantasmas** | 12.069.836.450, 521.199.996.385… | **ni a 512** |

    Un `ftyp` no necesita esta comprobación (trae la suya y ES el comienzo del fichero);
    un candidato arrancado en `mdat` sí. **Se MARCA, no se descarta**: la regla no es
    universal — un fichero suelto que hubiera perdido también el `ftyp` tendría su `mdat`
    en un offset cualquiera y sería legítimo. Tirarlo sería destruir evidencia por una
    heurística; marcarlo basta para que nadie pierda el tiempo. `-extract` los aparta en
    `sospechosos/` en vez de `para-reparar/`.

64. **Cuidado con el razonamiento circular al validar un carving.** Se estuvo a punto de
    dar por bueno un candidato porque "el `mdat` declara exactamente el tamaño del
    fichero". No prueba nada: el extractor **usó ese tamaño declarado** para decidir dónde
    cortar. La coincidencia era inevitable. Una comprobación solo vale si su resultado
    podía haber salido distinto.

65. **Un candidato del que se duda no puede decidir por los demás.** Al marcar los
    sospechosos en vez de descartarlos, seguían avanzando `covered_until` — así que un
    `mdat` plantado por azar que reclamaba 8 MB **hacía desaparecer del censo el clip real
    siguiente**. Lo cazó el banco sintético a los cinco minutos de escribir la regla.
    Marcar en vez de descartar solo es más seguro si además el marcado no tapa nada.

66. **La alineación a sector NO distingue un fantasma de un fichero descabezado, y el
    banco lo demostró.** Un fichero real que pierde `ftyp` Y `moov` deja su `mdat` en
    `comienzo_de_cluster + tamaño_del_índice`, que casi nunca es múltiplo de 512. Se probó
    una segunda señal —"¿hay marcadores de fotograma ahí dentro?"— y **no funciona**: un
    `mdat` aparecido por azar vive DENTRO de otro vídeo, así que a su alrededor siempre hay
    fotogramas. La conclusión honesta: la señal avisa, no sentencia. Lo que sí sale de
    dudas en segundos es intentar la reparación — un fantasma da **cero** paquetes de vídeo
    con cualquier referencia. El banco lo deja escrito como LÍMITE, no como fallo.

### La tanda de autoverificación (v0.3c, 2026-08-10)

67. **`FileRead` lee 15 MB al construirse, y otros 15 en cada posicionamiento**
    (`file.cpp:58`). Usarlo para leer la cabecera de 559 candidatos son **8,4 GB** en vez
    de 35 MB. La elección automática de referencia tardaba **307 segundos**; con un `FILE*`
    crudo que lee exactamente lo que se pide, **2 segundos**. Mismo resultado. Antes de
    optimizar por corazonadas conviene mirar qué lee de verdad la capa de abajo: se
    perdieron tres intentos afinando el número de candidatos y el tamaño de ventana, que
    no eran el problema.

68. **Un umbral de parada fijo no dispara cuando el dato viene degradado.** La búsqueda de
    referencia paraba "con 5 candidatos de 55 puntos o más"; en el caso real los buenos
    sacaban 47, porque el fichero roto estaba dañado y su peso por fotograma salía
    inflado. No paraba nunca. Umbral **relativo al mejor visto** (85 %), no absoluto.

69. **Decodificar para comprobar no exige decodificarlo todo.** Una muestra de 400
    fotogramas distingue "sale gris" de "sale bien" en dos segundos; el fichero entero son
    minutos que nadie espera, así que la comprobación acabaría desactivada — y una
    comprobación desactivada no comprueba nada.

70. **La alineación se aplica AL `ftyp` con más razón que al `mdat`, no con menos.** Se
    razonó al revés: "el `ftyp` ya trae su propia validación y además es el comienzo del
    fichero, así que no hace falta". Es justo al contrario — **porque** es el byte 0 de un
    fichero, tiene que caer donde el sistema de archivos da sitio, o sea en un límite de
    clúster. Lo destapó el clip c888 del rescate: `ftyp` perfecto, marca legible, y un
    offset que no era múltiplo ni de 4. No reparaba con ninguna referencia, y la razón es
    que el fichero no empezaba ahí.

    Dato que lo confirma: sus 48 primeros bytes son **idénticos** a los del clip anterior
    (misma cámara, `mdat` de tamaño prealojado fijo), pero de doce ventanas comparadas a lo
    largo de los dos ficheros, **once difieren**.

    ⚠️ **CORREGIDO el 2026-08-18 — ver trampa 108.** La regla de alineación sobrevive intacta
    y sale reforzada, pero la frase que seguía aquí ("No es una copia: es una cabecera que
    aparece donde no empieza nada") era **falsa, y por el método de medida**. Las doce ventanas
    se compararon **offset contra offset**, y ese test es ciego por construcción a un flujo que
    se va corriendo: c888 gana 5 bytes cada 16.393 porque está dentro de una entrada ZIP, así
    que a partir del byte 16.398 todas las ventanas difieren aunque los datos sean idénticos.
    Comparando **con reenganche**, c888 y c887 son el mismo flujo byte a byte durante
    1.811.415.040 bytes. **Sí era una copia**, y sí empezaba algo en ese offset: una entrada de
    ZIP. El clip estaba entero y se recuperó completo (6.412 fotogramas, cero errores).

71. **Cuando la huella no distingue, hay que PROBAR — y decirlo cuando no sirve.** Con los
    `.MOV` sin AUD no hay peso por fotograma, y si además la marca es genérica (`qt  `,
    que escriben Canon, Apple y cualquier editor) los candidatos empatan todos. Devolver
    ese empate ordenado es fingir una decisión. La prueba que no se puede falsear es
    intentar la reparación en seco y contar fotogramas: separó 3705 de 1 sin ambigüedad, y
    encontró referencias mejores que las elegidas a mano (3705 frente a 323). Dos detalles
    que importan: **escalar** si la primera tanda no saca nada (para un clip la buena era
    la primera, para otro no aparecía hasta la sexta) y **admitir la derrota en voz alta**
    cuando ninguna sirve, en vez de reparar con la menos mala.

72. **No copies el ejecutable a `%TEMP%` para congelarlo.** Un `.exe` de 100 MB recién
    creado ahí es carne de antivirus: desapareció entre que un script lo usó con éxito y
    que arrancó el arnés, y los siete pacientes salieron con `exit: 1` y **0 segundos**.
    El arnés hizo bien su trabajo — lo roto era el montaje. Va en `.harness-bin/`.

73. **Los ficheros ACOMPAÑANTES llevan la misma etiqueta que el vídeo y tapan al vídeo.**
    Junto a cada clip quedan `.clipmap.json` (de `-rsv-scan`), `.report.json` (de la
    reparación) y demás, todos con el mismo nombre más un sufijo — y por tanto con la misma
    etiqueta `cNNNN`. El índice de `-verify` y el de reanudación de `-extract` los cogían
    como si fueran el vídeo: un `.json` de 0 bytes tapaba a su MP4 de 192 MB y la
    comprobación lo declaraba **TRUNCADO**.

    Lo destapó la **primera corrida sobre la biblioteca real**. Con el banco sintético no
    podía salir, porque ahí no hay acompañantes. Es el argumento a favor de guardar un caso
    real como material de regresión: `casos/rescate-2026-08/` son 5 MB (censo + mapa del
    clonado) que valen por mil ficheros inventados.

    Arreglo doble: filtrar extensiones de acompañante, y ante dos ficheros con la misma
    etiqueta quedarse con **el mayor** — el pequeño siempre es un acompañante o un resto a
    medias, nunca el vídeo bueno.

### El bloque de correcciones v0.4 (2026-08-16)

> **Dónde está la lista completa.** Este bloque son **once arreglos**, todos medidos: el
> detalle de los once, con sus cifras de antes/después, está en el mensaje del commit
> `2043c08` y resumido en **`PLAN-v0.4.md`**. Aquí abajo van solo las **lecciones** que
> valen para el futuro (trampas 74-77). Cuando estas trampas dicen "el arreglo N de este
> bloque", se refieren a esa numeración del 1 al 11.
>
> Dos anotaciones de honestidad sobre el propio registro:
> - **El mensaje del commit se salta el número 4.** El arreglo existe y está en el código
>   (`profile.cpp`, `printRepairCheck`): la comprobación ahora **dice** "no se pudo
>   estimar cuántos había" en vez de imprimir media comprobación que se lee como
>   completa. Se perdió al redactar, no al programar. Detectado al auditar los documentos
>   contra el código el mismo día.
> - **Lo que NO se comprobó** está listado en `PLAN-v0.4.md`. Lo importante: el arreglo 8
>   (guardián de globales) se aceptó por lectura, sin medir; y **el arnés solo ejercita
>   Sony HEVC**, así que los caminos genérico, TS, `-extract`, `-verify` y perfiles salen
>   byte-idénticos **sin estar probados**.

74. **Cambiar un stream RAII por un `FILE*` crudo es cambiar "se cierra solo" por "se
    cierra si te acuerdas en TODOS los caminos".** Al pasar `mp4ExtractRange` de `ofstream`
    a `my_open` (para arreglar las rutas con tilde) los dos `catch` quedaron saliendo sin
    `fclose`. Cada clip ilegible fugaba un descriptor. Medido de punta a punta con una
    imagen y un bloqueo de rango de Windows: a los ~507 descriptores el `my_open` empieza a
    devolver `NULL` y **el rescate deja de escribir NADA — ni siquiera los clips que están
    en zona perfectamente legible.** Es decir, "unos cuantos clips no se pudieron leer" se
    convierte en "a partir del clip N no se salva nada", justo en una pasada de 1015 clips
    sobre un disco que se muere.

    | | antes | después |
    |---|---|---|
    | fallos reportados | 507 (y se paraba) | 600 |
    | ficheros con contenido | **0** | **10** |

    Arreglo: guardia RAII declarado **antes** del buffer de 16 MB (así cubre también un
    `bad_alloc` de la reserva) que además **borra el fichero a medias**: si no, queda un
    resto de 0 bytes con la etiqueta `cNNNN` correcta tapando al vídeo (trampas 49 y 73).

75. **`abort()` no es una excepción, así que ningún `catch` lo salva.** `parseTracksOk`
    hacía `mdats.front()` sin comprobar el vector vacío, y quien decide ese contenido es el
    FICHERO. Basta un sector de 512 bytes a ceros encima de la cabecera del `mdat` —la
    avería típica de un disco moribundo— para dejarlo vacío **con el `moov` intacto**:
    medido sobre una copia de un fichero real de la biblioteca, `exit 3`. Un solo fichero
    así entre los candidatos de `-ref-auto` mataba la corrida entera, que es exactamente el
    agujero que se cerró el mismo día por otro lado. Con un `throw`, los dos `catch` que ya
    existían descartan el candidato y siguen.

    Matiz que acota la población expuesta: los Sony XAVC llevan el `mdat` DELANTE, así que
    el sector a ceros les rompe el recorrido antes de llegar al `moov` y degradan limpio.
    Hace falta un fichero **moov-first con un separador en medio** — y eso son 4 de los 6
    primeros `.MP4` de la biblioteca real, más todo lo que repara el propio programa.

76. **Dejar de mentir en 13 sitios puede convertirse en mentir en 780.** Si `keyframes_`
    queda vacío, `Track::saveKeyframes` PODA el `stss` entero, y un MP4 sin esa tabla
    declara **todas** las muestras como punto de sincronismo. La regla nueva de keyframe
    (arreglo 6 de este bloque: el `stss` dejó de declarar sincronismos falsos) abre esa
    puerta en un caso estrecho —que sobreviva
    prácticamente un único bloque de vídeo que además arranque a mitad de GOP; medido: con
    3 bloques contiguos ocurre, con 7 ya salen 2 keyframes honestos—. Suelo: si no se
    confirmó ninguno pero sí salieron muestras, se declara la primera y se dice por
    consola. Declarar UN sincronismo dudoso está acotado; declararlos todos, no.

77. **No recompiles mientras corre el arnés.** Tarda ~12 minutos y llama al ejecutable una
    vez por paciente, así que entre paciente y paciente el `.exe` NO está bloqueado: un
    `build.ps1` cuela, se enlaza, y a partir de ahí los pacientes que quedan corren con
    otro binario. El informe sale entero y con buena pinta, y mezcla dos versiones. La
    costumbre correcta: **copiar el `.exe` a otro sitio y pasarle esa copia al arnés**.

### Deuda de documentación saldada (auditoría del historial, 2026-08-16)

> Estas diez no salieron de código nuevo: son lecciones **ya vividas** —algunas hace más de
> un mes— que nunca se escribieron. Salieron de auditar el transcripto completo del proyecto
> contra el repo, con un verificador adversarial por hallazgo cuyo trabajo era refutarlo.
> Cuando una cifra del chat no aparecía en ningún fichero, se quitó en vez de adornarla.

78. **`Select-Object -First 1` mata la compilación a mitad y deja el binario viejo pasando
    por nuevo.** Al canalizar la salida del build hacia `Select-Object -First 1`, PowerShell
    cierra la tubería aguas arriba y aborta el `make` en marcha. El resultado es el fallo más
    peligroso de este proyecto: el `.exe` anterior sigue en su sitio y todo lo que midas
    después mide el binario obsoleto. Se pisó de verdad, y además explicó otro binario
    caducado de la misma sesión que se había quedado sin causa. Es la misma familia que las
    trampas 27, 28, 29 y 77 —"compilé y no compilé"— pero por un mecanismo distinto, y
    `build.ps1` no te cubre: la tubería la pones tú al llamarlo. Si solo quieres la primera
    línea, guarda la salida entera y córtala después
    (`$out = .\build.ps1; $out | Select-Object -First 1`).

79. **El doble de pérdida con la mitad de bytes destruidos: la unidad de pérdida es el GOP,
    no el byte.** Es la medición del baseline que fijó las prioridades del roadmap. P1 (3
    regiones de 8 MB = 5,2 % de bytes dañados) toca **5 GOPs** y recupera 837 de 912 frames
    (91,8 %); P2 (20 regiones finas = 2,6 %, la MITAD de daño) toca **17 GOPs** y recupera 755
    (82,8 %). La columna que lo explica —"GOPs tocados"— sí existe, en
    `testbed/results/summary-baseline-nofill.md` y en `summary.md`, pero la lectura no estaba
    escrita en ninguna parte, y la tabla de PROYECTO.md §8 pone las dos filas juntas sin ella
    (con el binario de hoy: P1 832 y P2 686, o sea la brecha se abre más, porque las capas de
    tolerancia descartan a propósito lo que decodifica a basura — trampa 29). De ahí la regla
    de pronóstico que se usó todo el proyecto: **pocas regiones grandes sobrescritas = mejor
    caso; corrupción fina esparcida = peor caso**, porque mata muchos GOPs con muy pocos
    bytes. Sirve para decirle a alguien qué esperar antes de reparar nada.

80. **El POC por-slice salió limpio pero no atrapó nada nuevo: el glitch lo mató el recorte
    preventivo.** En `ccb3027` entraron dos capas a la vez y la cronología las dejó en una
    sola línea, así que la eficacia quedó repartida a medias entre las dos. Medido por
    separado: la validación POC por-slice **no produjo ni una captura nueva** sobre el banco
    Sony —los headers ajenos ya caían en las capas anteriores—, porque lo que quedaba era daño
    DENTRO del payload, invisible para cualquier chequeo de cabeceras (trampa 7). Lo que
    eliminó el artefacto fue el recorte preventivo de un frame extra hacia atrás; Juan lo
    verificó: *"ya no encontré glitch en ningún segundo"*. Su efecto en la suite: P0/P6
    912/912 intactos, y P5 con 18 frames rozados convertidos en freeze (357 reales + 507
    congelados). Importa porque DISENO-v0.2 conserva "POC por slice" como pieza del camino
    genérico: consérvala si quieres, pero sabiendo que en el único banco donde se midió nunca
    enseñó una captura.

81. **El ratio de correlación NO decide el endianness; el `stsd` y el oído sí.** Buscando el
    audio de C2490, sus chunks medidos en los offsets reales del `moov` daban leídos
    big-endian |s|~135 (parecía casi-silencio) y leídos little-endian |s|~15601 con ratio 0,45
    (parecía audio audible). La primera conclusión fue "C2490 tiene audio audible, pero es
    little-endian; esto reencuadra todo". Se cayó al extraer el `stsd`: **ambos ficheros
    declaran codec `twos`**, o sea PCM big-endian, y un PCM big-endian muy quedo leído al
    revés produce exactamente esa firma. El desenlace lo confirmó: Juan escuchó el original y
    el auto-reparado con `twos` y dijo *"AMBOS SUENAN BIEN"*. Dos lecciones: el estadístico de
    amplitud/ratio separa PCM de ruido (§6) pero **no resuelve el endianness** —para eso está
    el fourcc—, y hay preguntas que no cierra ningún byte más, las cierra el oído de Juan.

82. **Medir con el patrón de acceso equivocado te equivoca el orden de magnitud y te hace
    tirar el plan bueno.** La primera medición de velocidad del disco moribundo se hizo con
    lecturas sueltas de 1 MB forzando un salto antes de cada una —el peor caso posible—:
    **0,1 MB/s** en los primeros 32 MB y **3,7 MB/s** a partir de 100 GB. Con esa cifra,
    clonar los 4 TB salía a 12 días y los ~600 GB útiles a 45 horas, y sobre eso se construyó
    todo el plan: partir en trozos, procesar y borrar por tandas, disco de destino grande. Al
    escribir el clonador y medir con bloques de 4 MB secuenciales salieron **98,94 MB/s**
    —sospechoso de caché— y luego **100,29 MB/s** en una zona virgen nunca leída: no era
    caché, el disco leía a velocidad normal. **27 veces más rápido.** Las 45 horas fueron
    menos de dos; la corrida real acabó en 3,3 h para 592,6 GB. Un banco cuyo patrón de acceso
    no es el de la carga real no mide de menos: **miente de orden de magnitud**. La misma
    física da la regla operativa que tampoco estaba escrita: **no lances dos lecturas a la vez
    sobre el mismo disco** — el cabezal salta entre dos zonas, las lecturas dejan de ser
    secuenciales y la velocidad se desploma para las dos.

83. **`Status: OK` no es SMART.** `Get-Disk` y `wmic` devolvieron `Status: OK` durante todo el
    rescate mientras el disco se caía: ese campo es genérico de Windows. El dato real solo lo
    dio `Get-PhysicalDisk`: `HealthStatus: Warning` / `OperationalStatus: Predictive Failure`
    — y **apareció durante el propio rescate**, porque el 4 de agosto ese mismo disco daba
    `Online / Healthy`. Peor: al empeorar dejó de entregar los contadores detallados de
    fiabilidad, así que la única evidencia numérica que queda es el diagnóstico del principio
    (`ReadErrorsTotal` 1318, `ReadErrorsUncorrected` 1318, `PowerOnHours` 524). Tres reglas:
    no leas "OK" como salud; captura los contadores en el primer minuto y **cópialos a un
    documento**, porque el fichero donde quedaron (`diag-disco5.txt`) está excluido de git y
    ya no se pueden volver a pedir; y da por hecho que un medio puede degradarse de estado
    mientras trabajas sobre él. (Detalle de entorno: `wmic` ya no existe en Windows 11.)

84. **Un resultado negativo solo refuta la hipótesis que probaste.** Buscando los nombres de
    fichero se barrieron registros `FILE0` (MFT de NTFS) en los primeros 25 GB de `datos.img`,
    no salió ninguno y se concluyó "de nombres tenemos cero". Juan insistió y forzó la
    corrección: un disco externo de 4 TB usado con cámaras es muy probablemente **exFAT**, y
    exFAT **no tiene MFT** — guarda los nombres en entradas de directorio en UTF-16 repartidas
    por el volumen, así que buscar `FILE0` no encuentra nada aunque los nombres estén
    intactos. El tipo de sistema de archivos nunca llegó a confirmarse: el sector que lo dice,
    el 2048, no se leyó nunca (trampa 85). Antes hubo otro error de la misma forma, también
    corregido: se dio el índice por muerto porque el primer GB era ilegible, cuando NTFS no
    pone el MFT al principio del volumen sino unos 3 GB adentro — o sea dentro de `datos.img`,
    que ya estaba rescatado. En un rescate, **fija primero qué sistema de archivos es y
    después decide dónde vive el índice**.

85. **`rescatar-cabecera2.ps1` se detiene en el sector 2047, justo antes del único que
    importaba.** El script sigue en el repo con `[int]$Sectores = 2048` y el bucle
    `for ($s = 0; $s -lt $Sectores; $s++)`, o sea LBA 0..2047, y su propio comentario afirma
    que cubre "la GPT entera y el inicio de la particion". El sector 2048 es donde empieza la
    partición y donde vive el registro de arranque del volumen — el que identifica si el
    sistema de archivos es NTFS o exFAT, que es exactamente la pregunta que quedó abierta
    (trampa 84). El coste: una pasada entera de lecturas sector a sector sobre un disco que se
    moría, para recuperar 3 sectores (1,5 KB) de los primeros 1152, sin llegar nunca al sector
    que habría cambiado la estrategia. Si escribes un lector de rango, escribe **por qué** ese
    rango y comprueba que el dato que buscas cae dentro.

86. **Entropía 7,96 no es cifrado: es vídeo comprimido.** Sobre una ventana de 1 GB leída a
    100 GB de offset, los tres censos (Sony, MP4, TS) dieron cero y la entropía salió 7,96
    bits/byte con los 256 valores presentes. Primera conclusión: "datos cifrados". Falsa:
    H.264/HEVC da exactamente **7,9-8,0 bits/byte**, y en medio de un fichero grande no hay
    ninguna cabecera —`ftyp` y `moov` viven en los extremos—, así que una ventana dentro de un
    vídeo de 21 GB da justo ese perfil. Segunda conclusión, también falsa: "no es Sony XAVC,
    porque un GB dentro de un XAVC tendría ~55.000 balizas rtmd y salieron cero"; el censo
    posterior encontró **174 clips de marca XAVC** — la ventana simplemente cayó dentro del
    fichero de otra cámara. Y la aritmética que evita tomar ruido por hallazgo: en 1 GB una
    secuencia concreta de 3 bytes aparece **~64 veces por azar** (salieron 74 "JPEG") y una de
    4 bytes como `ftyp` **~0,25 veces** (salió 1). **Un muestreo de una ventana no caracteriza
    una biblioteca de 600 GB**, y una zona no se da por muerta con un solo sondeo.

87. **Dónde NO están los nombres, y cómo se distingue un índice real del ruido.** El rescate
    agotó cuatro sitios; queda escrito para no repetir la búsqueda: (1) el índice en el disco
    — muerto, 3 sectores legibles de 1152; (2) registros MFT dentro de los 592 GB ya clonados
    — 0; (3) nombres UTF-16 de exFAT dentro de la imagen (`strings -e l`) — 0 en lo escaneado;
    (4) dentro de los propios vídeos — se probó la hipótesis de que muchas cámaras escriben el
    nombre original del clip dentro del archivo, y sobre un clip real **no había ninguno**; sí
    la fecha exacta (`com.apple.quicktime.creationdate`, junto a un `creation_time` distinto).
    Eso es lo que cerró el frente y lo que justifica que `-extract` nombre por la fecha
    interna. El discriminador que evitó el falso positivo: aparecieron **95 coincidencias de
    "FILE" en 25 GB** cuando por azar saldrían ~6 — por encima del ruido (trampa 86) y aun así
    irrelevantes, porque **un índice real son miles de registros SEGUIDOS, no 95 sueltos**.
    Ojo: `analizar-inicio.ps1` conservaba la regla contraria (`if ($n -gt 0)` → "el indice
    SOBREVIVIO"); con 95 habría cantado un hallazgo que no existe. **Corregido el mismo
    día**: ahora exige miles de registros y, por debajo, dice explícitamente que no es un
    índice y por qué. Lo mismo con `prioridad.ps1`, que queda marcado como superado por
    `-recovery-plan`.

    Y un detalle del repo que cuesta un rato descubrir: los `.ps1` de aquí son **ASCII puro
    a propósito**. PowerShell los lee como ANSI, así que meter un guion largo UTF-8 en un
    comentario rompe el análisis del fichero **entero**, con un error que además señala a
    otra línea ("falta la cadena en el terminador"). Se pisó al escribir esta misma
    corrección.

### El bloque de capacidad v0.4 (2026-08-16)

90. **Dos ficheros no son una verificación: la prueba cruzada bajó el segmentador de
    "7 de 9".** El recorrido de NALs cuadraba muestra a muestra con el índice en
    los dos ficheros con los que se construyó (76 de 76 y 598 de 598), y con eso parecía
    cerrado. Al pasarlo por **ocho** ficheros sanos de la biblioteca real falló en tres, y el
    fallo era siempre el mismo y grave: al entrar en un trozo de otra pista entrelazada leía
    cuatro bytes cualesquiera como longitud de NAL y se tragaba **4,6 / 17,6 / 67,4 MB** de
    golpe. Un tope fijo no sirve —4,6 MB es absurdo en 1080p y normal en 4K—, así que hay que
    **aprenderlo del propio fichero**: la mediana de las primeras unidades por 20.

    El segundo fallo lo destapó el primero al quitarse de en medio: **la búsqueda de comienzo
    y el recorrido usaban criterios distintos**, así que la búsqueda proponía un sitio que el
    recorrido rechazaba, volvía a proponer el mismo y se rendía. Compartir el tope y arrancar
    la búsqueda en el byte siguiente llevó un fichero de **30 de 408 a 408 de 408**.

    Lo que queda es un límite medido y honesto: **acierta mientras no tenga que reengancharse
    mucho**. Con 2 y 13 reenganches, exacto; con 214, se desalinea. Cada reenganche es una
    oportunidad de caer en un comienzo falso, y desde ahí sigue produciendo unidades de
    tamaño creíble que ya no cuadran — el peor tipo de error, el que no se ve.

91. **Cuando el dato es periódico, PREDECIR y comprobar bate a buscar.** El límite anterior
    se cerró sin tocar la búsqueda. Una cámara entrelaza sus pistas con un ciclo regular, así
    que el hueco entre bloques de vídeo es casi siempre el mismo: medido, **212 de 214
    reenganches saltaban exactamente 192.288 bytes**, y la aritmética cantaba el sitio bueno
    (`12266792 + 192288 = 12459080`, exacto). Buscar a ciegas acepta el **primer** sitio que
    encadena, y dentro de datos de audio eso puede ocurrir antes del bueno: un solo
    reenganche cayó 3.844 bytes pronto, metió una "unidad" de 3.844 B donde la mediana son
    133 KB, y a partir de ahí todo quedó corrido una posición — 72 muestras correctas de
    5148. Ahora se predice el sitio y **se comprueba igual que cualquier candidato**; si no
    encadena, se busca como antes. **7 de 9 → 14 de 14** *(⚠️ sobre la muestra sesgada de la
    que habla la trampa 96; el arreglo es real, la cifra no medía lo que decía)*.

    Y el detalle que costó una iteración: **basta UNA observación para empezar a predecir.**
    Lo que hace segura la predicción es la comprobación, no el número de veces que se haya
    visto el salto. Exigir tres confirmaciones tenía un coste real — el fichero que fallaba
    se desalineaba en el tercer reenganche, o sea justo antes de que la protección se
    activara. La prudencia mal puesta llegaba tarde.

92. **La tarjeta verde vacía: afirmar que algo salió bien sin una sola cifra detrás.** El
    lector de la autocomprobación devolvía "todo bien" para un informe con TODOS los campos
    a -1, porque ninguna regla se disparaba y bastaba con encontrar la frase "abre y
    decodifica limpio". Es exactamente la mentira que ese módulo existía para impedir, por la
    puerta de atrás. Y era alcanzable: Qt parte por `\n` el trozo que devuelve
    `readAllStandardOutput()`, así que un límite de bloque justo detrás de `comprobacion:`
    deja el ancla sin cifras, la línea siguiente ya no es ancla y el veredicto de más abajo
    entra igual. Medido: "OK" con la línea de cifras **vacía** y la ventana diciendo
    "Completado y comprobado" — con los errores escritos en pantalla al lado. En una pasada
    de 1015 clips ese corte ocurre. **El verde se afirma, no se supone.**

93. **Un dato que no se pudo leer NO absuelve a nadie.** Tres casos de la misma familia, los
    tres en código recién escrito y los tres destapados por revisores con lentes distintas:
    un `off` ilegible caía a 0 igual que el clip legítimo que empieza en el byte 0, y la
    regla "off ≤ 0 → no sospechoso" convertía *"no se pudo leer"* en el veredicto *"es un
    fichero de verdad"*; un porcentaje de daño ilegible se pintaba como **0 %**, el valor más
    tranquilizador posible; y un veredicto desconocido se pintaba como "carpeta principal",
    convirtiendo un "no lo sé" en una promesa concreta de dónde estarán los ficheros — y
    encima la apuesta equivocada.

    Dos matices que cuestan: **"legible" no es "había un número"** (un `1e300` es JSON válido
    y aun así no se sabe qué offset era), y **acertar el veredicto no basta si el motivo es
    inventado** — marcar la fila sospechosa era correcto, pero la etiqueta decía "sin
    alinear", que afirma algo sobre una alineación que nadie pudo mirar.

94. **"Decodifica limpio" no dice NADA sobre la línea de tiempo.** Al reconstruir un `.MOV`
    leyendo su índice del propio fichero, la primera versión salió con las 4447 muestras
    correctas, el vídeo íntegro, cero errores de decodificación y la autocomprobación
    diciendo *"el resultado abre y decodifica limpio"*. Y anunciaba **19,953 s para 4447
    fotogramas**: 223 fps, siete veces más rápido de lo que debe. La duración se había
    quedado la de la **referencia** (598 muestras) porque ni se reiniciaba `duration_` ni se
    llamaba a `fixTimes()`, que es quien convierte `times_` en el `stts` y pone al día las
    cabeceras.

    Lo que lo hace peligroso es que **todas las comprobaciones automáticas lo aprobaban**: el
    decodificador solo mira si los bytes de cada muestra son vídeo válido, y lo eran. La
    aritmética fue lo único que lo cazó — 4447 × 1001/30000 = 148,38 s, no 19,95. Cuando se
    reconstruye un contenedor hay que comprobar **las dos cosas por separado**: que los
    fotogramas estén, y que el tiempo cuadre. Un fichero puede tener todos los fotogramas
    del mundo y ser inservible porque va acelerado.

95. **Un `.ps1` de PowerShell puede destruir un fichero fuente sin decir nada.** Empalmando
    `nalfind.cpp` con un script que leía, transformaba y reescribía el fichero, el sandbox
    abortó a mitad por una cadena que le pareció una ruta protegida — y el fichero quedó en
    **2 líneas**. La siguiente ejecución leyó esas 2 líneas como si fueran el original y
    escribió encima. Se recuperó con `git checkout` porque estaba commiteado veinte minutos
    antes; sin eso se habrían perdido 646 líneas. **Para reestructurar código, ediciones
    normales, no scripts que reescriben el fichero entero** — y si hay que hacerlo, commitear
    justo antes.

96. **Una muestra ordenada por nombre no es una muestra: "14 de 14" era 189 de 434.** El
    segmentador se dio por cerrado con catorce ficheros sanos que cuadraban muestra a muestra
    con su propio índice. Los catorce eran **los catorce primeros por orden alfabético**, y el
    orden alfabético de esta biblioteca empieza por las fechas de 2021-02, que son todas de la
    misma cámara. Sobre los **434** ficheros H.264 sanos de verdad, cuadraban **189**. La
    medida anterior no estaba mal calculada: estaba bien calculada sobre una muestra que no
    medía lo que decía medir.

    Y el reparto de los 245 fallos no era ruido, era **estructura**: familias enteras fallando
    igual. Doce ficheros a los que les faltaba exactamente **una** muestra de miles, ~70 Sony
    1080p a **cero**, ~130 de 720p a **uno o dos**. Cuando los fallos se agrupan por cámara no
    hay que afinar nada: hay que ir a mirar qué hace distinto esa cámara. Los tres diagnósticos
    salieron en veinte minutos y son las trampas 97 y 98.

    La regla no es sobre vídeo: **una muestra elegida por comodidad hereda el sesgo de la
    comodidad.** Los catorce primeros por nombre están correlacionados con todo —cámara, fecha,
    resolución, ajustes— precisamente porque el nombre lleva la fecha dentro.

    Con las cuatro familias arregladas (trampas 97 a 102) el barrido completo daba entonces **374 de 434** (y **381 de 435** tras la trampa 112)
    exactos, y 392 dentro de dos muestras de miles. Lo que queda es la limitación que ya
    estaba: cada reenganche es una oportunidad de caer en un comienzo falso. Y hay un hilo que
    une todo lo que se arregló ese día: **datos falsos que se leen sin dar error.** Un camino
    de código apagado devuelve el resultado del otro; un SPS mal decodificado no se queja; el
    relleno forma un NAL perfectamente válido que no existe. Ninguno producía un fallo:
    producían un resultado plausible y equivocado, que es lo caro de encontrar.

97. **El separador de imágenes estaba escrito, probado y APAGADO — y el campo bueno decía
    `//unused`.** El recorrido tenía un camino entero para preguntar a la cabecera del slice si
    dos NALs de imagen son la misma foto o dos distintas. No se ejecutó nunca: el `SpsInfo` que
    lo habilita se declaraba vacío y nadie lo rellenaba (`SpsInfo sps;`, con un comentario
    admitiendo "de momento no se siembra"). Así que siempre corría la regla degradada, **1 NAL
    de imagen = 1 fotograma**, que es *exacta* en las cámaras de un slice por imagen y parte por
    **cuatro** en las que usan varios: 6.240 unidades donde el índice declaraba 1.560.

    Nadie lo notó porque los ficheros de prueba eran todos de un slice. **Un camino de código
    apagado no da error: da el resultado del otro camino.**

    Encenderlo destapó tres cosas más, en cadena:

    - **`SpsInfo::decode` no lee los perfiles High.** Salta de `sps_id` a
      `log2_max_frame_num_minus4` sin el bloque de croma, profundidad y listas de escalado que
      esos perfiles meten en medio, así que todo lo posterior queda desplazado — y con ello el
      ancho en bits con el que se lee `frame_num`. Las dos cámaras de esta biblioteca graban en
      High. Se escribió un lector aparte **solo para el segmentador**: el compartido lo usa el
      camino clásico de reparación, que ya está medido, y tocarlo habría puesto en juego lo que
      funciona para arreglar lo que no.
    - **El campo que decide se llama `first_mb` y estaba marcado `//unused`.** Vale 0 solo en el
      primer trozo de cada imagen. Comparar `frame_num` en su lugar es catastrófico en un flujo
      todo-IDR como el del Canon 70D, donde `frame_num` vale 0 en TODOS los fotogramas: el
      recorrido pasó de 11.520 unidades a **291**, cosiendo cuarenta fotogramas en uno. Y
      `first_mb` tiene una propiedad que lo hace seguro de encender: en una cámara de un slice
      por imagen vale 0 siempre, o sea que corta en cada NAL, que es *exactamente* la regla
      degradada. **No puede empeorar a quien ya salía bien.**
    - **El primer slice de la unidad no se registraba.** Solo se guardaba el slice anterior
      cuando ya se había visto uno, así que si la unidad empezaba por un marcador AUD —y
      entonces el corte lo dispara el AUD— el primer slice entraba sin pasar por la comparación
      y el **segundo** se comparaba contra un `SliceInfo` en blanco, que dice "no es IDR" frente
      al IDR de verdad, o sea "otra imagen", o sea un corte de más. Partía cada foto en
      `[slice 1] + [slices 2,3,4]`: **3.120 unidades para 1.560 muestras.** Exactamente el
      doble, y siempre el doble — una cifra que es múltiplo limpio del valor correcto casi nunca
      es azar, es una regla aplicándose una vez de más.

    Con las tres, el Sony 1080p pasa de **0 de 1.560 a 1.560 de 1.560**, y el Canon se queda
    donde estaba.

98. **Tolerar relleno sin exigir cadena Y alineación es un colador que empeora las cosas.** Una
    familia de 720p empieza cada muestra en múltiplo de 8 y rellena el hueco con ceros (hasta 7
    bytes). Sin tolerarlo, el recorrido se rompe en CADA muestra y —peor— la cadena de
    validación no puede encadenar nunca, porque dos NALs seguidos no llegan a ser contiguos: 1
    muestra reconocida de 414.

    La primera versión aceptaba el relleno si detrás había **un** NAL válido. Resultado: el Sony
    que ya cuadraba perfecto bajó de **1.560 de 1.560 a 30**. Donde de verdad se acaba un bloque
    de vídeo hay ceros y después audio entrelazado, y dentro del audio siempre hay algún byte
    que vale como cabecera por puro azar — el recorrido se colaba dentro en vez de parar y
    reengancharse, que es lo correcto. **Una tolerancia nueva no solo arregla su caso: relaja
    todos los demás.**

    Lo cierran dos condiciones juntas, y ninguna sobra: detrás del relleno tiene que arrancar
    una **cadena** de 3 NALs (la medida de siempre: 1 NAL da falsos positivos, 2 o 3 dan cero),
    y el relleno tiene que dejar el cursor en una **frontera de alineación**. Lo segundo no es
    una heurística sino la descripción literal de lo que hace la cámara, y es lo que separa un
    relleno real de haberse metido en audio, donde el sitio en que los bytes vuelven a validar
    no cae en múltiplo de nada.

    Y un detalle que costó dos iteraciones: la tolerancia estaba condicionada a "solo si hay una
    unidad abierta", que parecía prudente y era justo lo contrario. El recorrido va por ventanas
    y **cada ventana arranca exactamente donde se rompió la anterior**, o sea encima del
    relleno, o sea con la unidad cerrada. Con esa condición el relleno de la primera muestra no
    se saltaba jamás. Quien protege es la cadena y la alineación, no el estado.

99. **El arnés medía por defecto un binario de hacía cinco meses.** `run-harness.ps1` traía
    `-Exe untrunc.exe` de la raíz; `build.ps1` genera `untrunc-60.exe` y `-Deploy` copia a
    `dist\`. O sea que `untrunc.exe` era un resto de marzo que ya nadie regenera, y el arnés lo
    corría tan contento. Se destapó por el camino bueno: salieron cifras **distintas** a la
    línea base (912/837/755/877/866/446/912 en vez de 912/832/686/847/846/357/912) en un cambio
    que no toca ese código. **Una diferencia inexplicable es un dato, no ruido** — perseguirla
    llevó al binario equivocado en cinco minutos. Misma familia que las trampas 27, 28, 77 y 78.

100. **Un banco que no llega a arrancar produce CERO diferencias, o sea que parece que pasó.**
     Los cinco ejecutables de la GUI mueren al arrancar si Qt no está en el `PATH`, con código
     `-1073741515` (`0xC0000135`, falta una DLL) y **sin escribir una línea**. La comparación
     que decide si la interfaz sigue generando los mismos comandos es un `fc` contra un fichero
     de referencia: comparar 661 filas contra un fichero **vacío** con `Compare-Object` no da
     "todo distinto", da un error de parámetro nulo que en un script con `-ErrorAction
     Continue` se traga la salida y sigue. Ausencia de diferencias no es igualdad.

     El arreglo no es acordarse del `PATH`: es que la comprobación **cuente las filas**. Un
     banco tiene que afirmar cuánto midió, no solo que no encontró nada. Es la trampa 92 otra
     vez —la tarjeta verde vacía— pero en las herramientas de desarrollo en vez de en el
     producto, que es donde más fácil se cuela porque nadie audita sus propios bancos.

101. **El relleno más el prefijo siguiente forman a veces un NAL que se lee PERFECTAMENTE y no
     existe.** Con la tolerancia al relleno puesta, la familia de 720p seguía en 1 muestra de
     414. El motivo: en el offset 517127 el byte de relleno y el prefijo de longitud de la
     muestra siguiente componían un NAL válido —tipo SPS, 295 bytes, todo plausible— que no
     está en el fichero. Como se leía **sin fallar**, nunca se disparaba el salto de relleno;
     la cadena seguía el falso, se rompía dos NALs más allá, y el comienzo BUENO quedaba
     descartado. El resultado no era un error visible sino una muestra entera perdida y todo
     lo posterior corrido una posición.

     La regla que lo cierra: **cuando consta que el fichero alinea, la frontera manda sobre lo
     que parezca leerse en medio.** O sea saltar el relleno ANTES de leer, no después de
     fallar. Y "consta" hay que aprenderlo del propio fichero, igual que el tope de tamaño y
     el salto del reenganche — en una cámara que NO alinea ese mismo NAL sería auténtico, así
     que no se puede descartar por defecto. Hubo que enseñárselo a los tres sitios que miran
     bytes (el recorrido, el validador de cadena y la búsqueda de reenganche): con dos de tres
     el fichero pasó de 1 a 150 de 414, y **con los tres, a 414 de 414**.

     De propina, la búsqueda mira ocho veces menos sitios cuando sabe que hay alineación.

102. **"Fin de flujo" con 77 bytes de cuerpo: un tipo de NAL que no puede tener cuerpo.** Los
     tipos 10 y 11 (fin de secuencia y fin de flujo) tienen RBSP **vacío** por norma: el NAL
     entero es su byte de cabecera. El lector aceptaba cualquier longitud, así que el relleno
     de una cámara producía un "NAL de tipo 11 de 77 bytes" que se tragaba dentro de la
     muestra anterior — 345.640 bytes donde el índice declaraba 345.559, exactamente 81 de
     más.

     Y el daño de verdad no era ese byte de más: como el NAL falso **se leía sin fallar**, el
     fichero no llegaba nunca a enterarse de que alineaba (trampa 101), así que la protección
     no se activaba. Un fichero de 26.580 muestras se quedaba en **0**. Con la comprobación
     puesta: **26.580 de 26.580**.

     Y una sorpresa que confirma que la causa era esa: el Canon 70D, que llevaba todo el día
     clavado en **11.519 de 11.520** —una sola muestra descuadrada de once mil, que parecía un
     borde inevitable— pasó a **11.520 de 11.520** con este mismo arreglo. Un residuo que se
     da por "ruido de borde" muchas veces es la misma causa raíz asomando pequeña en otro
     sitio. **Vale la pena perseguir el uno de once mil.**

103. **El audio no se busca: se deduce de dónde NO está el vídeo.** `-avc-rebuild` recuperaba
     el vídeo y dejaba el clip mudo, y parecía que faltaba escribir un buscador de audio. No
     existe tal cosa: el PCM **no tiene marcadores ni cabeceras**, y cualquier secuencia de
     bytes es PCM sintácticamente válido. No hay absolutamente nada que reconocer.

     Lo que sí se puede saber es dónde no está el vídeo, y eso el recorrido ya lo estaba
     midiendo byte a byte sin que nadie se diera cuenta de que era un dato: **los
     "reenganches" que solo se contaban SON la pista de audio.** La aritmética lo cerró de
     forma redonda — los huecos de un `.MOV` real miden **96.096 bytes clavados**, uno cada 30
     fotogramas; 96.096 / 4 son 24.024 muestras de 48 kHz estéreo = **0,50050 s**; y 30
     fotogramas a 59,94 fps duran **0,50050 s**. Dos caminos independientes al mismo número.

     Tres iteraciones, y las tres las cazó la comprobación propia, no una prueba externa:

     - **Dimensionar por fotogramas cuando la cámara escribe bloques de tamaño FIJO.** Si el
       fichero empieza a mitad de bloque —29 fotogramas en vez de 30— el cálculo recortaba
       3.200 bytes de audio que sí estaban. Se arregla midiendo la **moda** de los huecos y
       contrastándola contra la geometría; coincidieron exactamente.
     - **Confundir "falta al final" con "falta en medio".** La duración total dice lo mismo en
       los dos casos y son cosas opuestas: al final el sonido acaba antes y ya está; en medio
       **todo lo que viene detrás se adelanta medio segundo y no vuelve a cuadrar**. Yo mismo
       leí mal unos offsets y di por buena la versión inofensiva; había huecos 14 MB más allá.
     - **Rellenar el agujero con el tamaño del hueco.** Un hueco sale pequeño justamente donde
       la región está destruida, que es donde MÁS audio falta: uno de 14.790 B cubría 19
       fotogramas y necesitaba 60.876 B. El relleno se dimensiona por **fotogramas**.

     Y para tapar hace falta apuntar a bytes que ya sean silencio — no se pueden inventar. Si
     no hay ceros en el fichero (medido: este clip no tenía ni una región de 4 KB), se usa el
     bloque de audio **más flojo del propio clip**: amplitud media 12 sobre 32.768, inaudible.
     No es silencio y el programa lo dice; pero medio segundo de ambiente repetido es
     infinitamente mejor que perder el sincronismo del resto.

104. **Un hueco puede llevar dentro DOS pistas, y la guarda que protege también ciega.** La
     primera versión exigía que el hueco midiera lo mismo que el audio y, si no, se declaraba
     muda. Eso protegía de tragarse una región destruida (68 MB de una tacada en un clip roto)
     pero dejaba fuera a toda la familia Sony, cuyos huecos miden **126.816 B** para 96.096 de
     audio: los 30.720 de sobra son la pista de metadatos `rtmd` de la cámara.

     Dónde estaba el audio dentro del hueco no se supuso, **se midió**: recorriendo el hueco en
     ventanas de 8 KB, los primeros 96 KB dan correlación 0,35-0,74 (PCM) y a partir de ahí
     salta a 1,5-1,8 (no lo es). El escalón cae exactamente en 96.096. Así que la regla pasa a
     ser "coge del hueco lo que le toca al audio por geometría, el resto es de otro", y el
     tope sigue protegiendo igual. Sony pasó de mudo a **99 de 101 bloques**.

     El caso simétrico también quedó cubierto y es el que demuestra que la guarda sigue viva:
     `c0876` tiene UN hueco de 256 KB para 3.705 fotogramas, que necesitarían 23,7 MB. Sale
     mudo, y el mensaje dice por qué. **Ese clip no tiene audio; no es que no sepamos
     encontrarlo.**

105. **El disco deja firma: los bloques que no pudo leer son ceros ALINEADOS.** Juan escuchó
     los clips reconstruidos y reportó dos cosas —medio segundo de silencio y artefactos "casi
     al final"— que ninguna comprobación automática veía. Perseguirlas llevó a una firma que
     estaba en los ficheros desde el rescate y que nadie miraba: cuando el rescate se topa con
     un sector ilegible escribe ceros y sigue, así que el daño queda registrado como **bloques
     enteros a cero y alineados al tamaño con el que se leyó el disco**.

     Medido en `c1013`: 1.048.576 ceros exactos empezando en el offset 63.963.136, que es el
     megabyte 61 clavado. Ese único megabyte se traga el bloque de audio del segundo 13,51 —el
     silencio que Juan oyó— y ~27 fotogramas, que es el fotograma roto medido en el 14,014.
     **Las dos cosas que reportó son el mismo megabyte que el disco no pudo leer.**

     Lo que lo convierte en diagnóstico y no en anécdota es la ALINEACIÓN: que todos los
     tramos empiecen en múltiplo de 1 MB no es casualidad, es el tamaño de bloque de la
     lectura. Sin ese detalle, unos ceros son solo unos ceros.

     Y de paso queda dicho **qué releer** si el disco vuelve a conectarse, que hasta ahora era
     una pregunta sin respuesta por fichero.

106. **"Al final" no significa "relleno": la primera versión llamó relleno a 59 MB.** La regla
     inicial era cómoda — un tramo de ceros que llega al final del fichero es el `mdat`
     sobredimensionado de la cámara, no daño — y sobre un clip cuyo propio nombre declara
     `DANADO-48pct` anunció *"58,96 MB (48,34 %) ... probablemente relleno de la cámara"*.
     Ninguna cámara rellena 59 MB. El porcentaje coincidía con la etiqueta hasta la décima y
     aun así el mensaje decía lo contrario.

     El relleno legítimo es pequeño (lo más grande medido en este proyecto fueron 3 MB), así
     que por encima de 8 MB o del 10 % del fichero lo que hay es disco ilegible. Por debajo
     **no se puede distinguir por el tamaño**, y ahí el mensaje dice justamente eso en vez de
     elegir la explicación agradable: *"cabe en las dos explicaciones y por el tamaño no se
     decide"*. Es la trampa 93 otra vez —un dato que no se pudo determinar no absuelve a
     nadie— pero estrenada en código nuevo el mismo día que se escribió.

107. **Llamar "el resultado" a un fichero que nadie ha reparado.** `-check` sirve para dos
     cosas distintas —juzgar una reparación recién hecha y mirar un vídeo cualquiera— y decía
     lo mismo en los dos casos: *"el resultado NO se puede abrir"*. Sobre un clip que el
     usuario solo quería inspeccionar, eso le hace creer que está viendo el veredicto de un
     trabajo que no ha ocurrido. Ahora dice *"este fichero"* cuando no hay referencia, que es
     exactamente el mismo criterio que ya se aplicaba para no sugerir "referencia equivocada"
     cuando no hay ninguna referencia de la que sospechar.

     Y el detalle que lo hacía arriesgado: la interfaz reconocía la tarjeta verde comparando
     con la frase ENTERA (`"el resultado abre y decodifica limpio"`). Cambiar dos palabras
     habría dejado sin verde justo al modo "¿este vídeo está bien?" — un texto del motor y un
     lector de la interfaz atados por una cadena literal. El ancla pasa a ser la parte común
     ("abre y decodifica limpio") y hay un caso de banco que lo fija.

108. **El clip más grande del rescate no estaba roto: estaba dentro de un ZIP.** `c0888`, 2,5 GB,
     dado por perdido nueve días. El censo, el tallador, el detector de fantasmas y dos sesiones
     de trabajo lo leyeron como "vídeo roto" porque el recorrido daba **28 unidades para 2,34 GB**
     — 85 MB por "fotograma", que no existe.

     Lo que había de verdad: una **cabecera local de ZIP** (`PK\x03\x04`) en el offset
     425.358.262.272 de la imagen, alineada a 64 KiB, método 8 (deflate), con el nombre
     `escena-d.MOV` dentro. El `ftyp` que vio el censo cae **78 bytes** después: 30 de cabecera
     local + 11 del nombre + 32 de campo extra + 5 de la primera cabecera de bloque deflate. De
     ahí sale, sin margen, el "offset ni múltiplo de 4" de la trampa 70 — 78 mod 4 = 2.

     Y los "5 bytes de basura cada 16 KB" que reventaban el recorrido son **cabeceras de bloque
     *stored* de deflate**: `00 nn 40 ~nn BF`, o sea BTYPE=00 + LEN + NLEN complementado. LEN
     predice el siguiente marcador LEN+5 bytes más allá, y acertó en los seis comprobados.

     Inflando el flujo salen **2.671.716.907 bytes sin un solo corte**: `ftyp` + `wide` + `mdat`
     + **`moov` de 49.218 bytes**. Verificado decodificándolo entero: **6.412 fotogramas de
     6.412, cero errores**, 3 min 33 s de 4K. No había que repararlo — había que desempaquetarlo.
     Y el tallado estaba cortado 49.218 bytes ANTES de su `moov`, que es justo lo que le faltaba.

     **La corrección que le debo a la trampa 70, y es la lección de verdad.** Aquella entrada
     acierta en la regla (el fichero no empieza en ese `ftyp`) y se equivoca en la inferencia:
     dice *"de doce ventanas comparadas, once difieren → no es una copia"*. Esa comparación se
     hizo **offset contra offset**, y ese test es **ciego por construcción a un flujo que se va
     corriendo**: aquí c0888 gana 5 bytes cada 16.393, así que a partir del byte 16.398 TODAS las
     ventanas difieren aunque los datos sean idénticos. Comparando **con reenganche**, c0888 y
     c0887 son el mismo flujo byte a byte durante 1.811.415.040 bytes. Sí era una copia.

     No fue un fallo de razonamiento sino **de método de medida**, y costó el clip más grande del
     rescate. Es de la misma familia que la 105 (unos ceros son solo unos ceros hasta que miras
     su alineación) y la 97 (un camino apagado devuelve el resultado del otro): **la medida
     equivocada no da error, da un número que parece una conclusión.**

     Barato y pendiente: que el censo mire 1 KB hacia atrás buscando `PK\x03\x04` antes de
     aceptar un candidato enraizado en `ftyp`. Hoy el marcado de sospechosos solo aplica a los
     enraizados en `mdat` (`gui/CensusModel.h:40`), y por eso este se coló limpio. En este censo
     el barrido da **1 de 1015**: no urge por volumen, urge porque cuando pasa se pierde un clip
     entero y encima parece daño de vídeo.

109. **La auditoría cazó una regresión grave introducida MIENTRAS se arreglaban bugs de
     honestidad.** Una tanda multiagente arregló los tres hallazgos que llevaban desde v0.4
     anotados sin cerrar (un dato ilegible debe decir "no se sabe", no elegir el valor más
     tranquilizador). El arreglo era correcto en el fondo y traía dentro esto:

     `confirmLabel()` pasó a devolver **"Nada que extraer: ningún vídeo cabe en el destino"**, y
     esa misma cadena se usaba a la vez como texto del diálogo **y como etiqueta del botón de
     ACEPTAR** — que al pulsarlo **lanzaba la extracción igual**, porque la puerta seguía siendo
     `ok()`, que solo mira si hay filas. Una etiqueta que **afirma un no-op sobre la acción más
     peligrosa de la herramienta** (escribir cientos de GB en discos ajenos), introducida
     precisamente al arreglar mentiras del programa.

     Lo que lo hizo visible: **tres auditores con lentes distintas** —corrección, honestidad,
     acoplamiento— en vez de tres revisores iguales. La lente de honestidad buscaba exactamente
     ese pecado. Tres revisores idénticos encuentran tres veces lo mismo.

     El arreglo del arreglo no es cambiar la frase: es que **la ventana pueda PREGUNTAR en vez
     de leer una cadena**. `ExtractPlan::extractable()` dice cuántos vídeos se van a escribir de
     verdad, y si son cero se informa y se sale, **sin puerta que empujar**. Un estado que existe
     solo como texto no es un estado.

110. **Un banco que comprueba MENOS y no lo dice.** La misma tanda cambió tres contratos y no
     tocó ni una línea de los dos bancos que los fijan. Eso deja 7 aserciones en rojo, que se ve.
     Lo que no se ve: `test_extractplan.cpp` tenía un `if (s.size() == 5)` y el resumen pasó a 6
     líneas, así que **cuatro comprobaciones dejaron de ejecutarse en silencio** — ni fallaban ni
     se contaban como saltadas.

     Es la trampa 100 otra vez (un banco que no arranca produce cero diferencias) pero por
     dentro: no hace falta que el banco muera para que deje de comprobar, basta con que una
     guarda de tamaño deje de casar. **Un banco tiene que afirmar cuánto midió, no solo que no
     encontró nada.**

     Y de paso, el arreglo de esos bancos deja escrito un detalle que muerde: `NaN` no es igual
     ni a sí mismo, así que el `eqd()` de toda la vida (`fabs(got-want) < 1e-6`) da **falso
     contra cualquier valor esperado**. Comprobar "esto vale no-se-sabe" necesita su propia
     función; con la de igualdad, un banco que dice "no cuadra" en realidad está diciendo "no sé
     comparar esto".

111. **Un censo que dice "sospechoso" y no dice de qué, y un `-range` que solo obedecía la
     mitad del programa.** Dos arreglos que salen del mismo caso, el de c0888 (trampa 108).

     **El primero**: el censo marcaba aquel candidato como *"SOSPECHOSO: 'ftyp' sin alinear a
     sector"*. Era verdad y no servía para nada — quien lo lee no sabe si es un fantasma, un
     fichero que perdió su cabecera, o qué. Ahora mira 1 KB hacia atrás buscando una cabecera
     local de ZIP y, si la encuentra, dice el nombre de la entrada y **qué hacer**: *"DENTRO DE
     UN ZIP: entrada 'escena-d.MOV (deflate)'. NO se repara, se DESEMPAQUETA"*. Verificado sobre
     la imagen real: acierta el nombre y el método.

     Lo que evita que sea un colador: la cabecera tiene que **explicar** al candidato — se exige
     que el candidato caiga después de donde empiezan los datos de la entrada. Sin eso, cuatro
     bytes `PK\x03\x04` por azar marcarían medio censo.

     **El segundo**: `-range` existía desde siempre y solo lo consumía el camino de reparación
     (`mp4.cpp:1274`). `-mp4-scan` lo ignoraba, así que sobre una imagen de 643 GB no había
     forma de mirar solo la zona que interesa — `-recovery-plan` te decía exactamente qué tramo
     merece la pena y el censo se leía el disco entero igual. Con un disco moribundo eso no es
     una molestia, son horas irrepetibles. Medido después del arreglo: la zona de c0888 en la
     imagen real, **1 segundo**.

     **Y el bug que introduje al arreglarlo, que es la parte que hay que recordar.** El corte
     del bucle seguía mirando `file_size` en vez del final del rango. Eso no da un resultado
     equivocado: da un **bucle infinito**. Cuando el tramo que queda es menor que el solape de
     32 bytes, `to_read - OVERLAP` sale cero y `pos` deja de avanzar. Y solo ocurre **si el
     rango acaba antes del fichero**, o sea exactamente en el caso que el cambio venía a
     permitir: la imagen entera seguía funcionando y la funcionalidad nueva colgaba siempre.

     La lección: **al acotar un recorrido hay que mover TODAS sus condiciones de parada, no la
     principal.** Aquí eran tres —la del `while`, la del tamaño a leer y la de salida
     anticipada— y mover dos de tres no deja el programa a medias, lo deja colgado.

112. **El techo miraba hacia arriba y nadie miraba hacia abajo.** El segmentador rechazaba un
     NAL que superara 20× la mediana del fichero (trampa 90) y no tenía el filtro simétrico: un
     comienzo falso que produce "fotogramas" **ridículamente pequeños** pasaba sin más. Medido
     en un `.MOV` real: la búsqueda cayó dentro del PCM casi en silencio, donde tres NALs falsos
     de 260 B encadenan perfectamente; la mediana de lo ya recorrido era 6.809 B, o sea **1/26**.
     El recorrido siguió, metió tres unidades fantasma y dejó todo corrido tres posiciones —
     **30 muestras correctas de 1.926**, con un recorrido de aspecto sanísimo.

     Seis ficheros fallaban así y los seis con la misma firma, `30 de N`: pierden el hilo justo
     tras el primer bloque de entrelazado. **Y no es casualidad que sea el primero**: la
     predicción del salto (trampa 91) no puede cubrirlo, porque `learned_gap` vale 0 hasta que
     se ha visto un salto. El primer reenganche de cada fichero está estructuralmente
     desprotegido, y ahí la búsqueda a ciegas es el único guardia.

     **Lo primero que se probó y por qué NO vale.** Subir la cadena de 3 a 4 arregla los seis —
     medido, `-avc-chain 4` los cuadra— pero el barrido completo destapa el precio: **+6 y −4**.
     Los cuatro perdidos caen por el otro extremo: `avcFindStart` descarta un candidato si se
     acaban los datos antes de completar la cadena, así que un eslabón más es más frágil
     justo en la COLA, y tres de los cuatro perdían exactamente sus 3 últimas muestras. Un
     cambio con firma de mejora (+2 neto) que en realidad rompe lo que ya funcionaba: **el neto
     esconde el reparto, y el reparto es el dato.**

     El arreglo bueno es el suelo: mediana/8, simétrico al techo. **381 de 435, seis ganados y
     ninguno perdido.**

     Y el matiz que costó una iteración, que vale para cualquier umbral de este tipo: **el suelo
     solo puede aplicarse a NALs de imagen.** Los de prefijo (AUD, SPS, PPS, SEI) son
     legítimamente diminutos —un AUD son 2 bytes— y muchas cámaras empiezan cada muestra con
     uno. Aplicárselo rechaza el comienzo VERDADERO y deja el reenganche exactamente **6 bytes
     tarde** (los 4 del prefijo de longitud más los 2 del AUD), en cada muestra y para siempre.
     Los seis ficheros pasaron de `30 de 1926` a `1862 de 1926` y ahí se quedaron clavados
     hasta que se vio que el error era siempre el mismo número. **Un error constante no es
     ruido: es una regla que se está aplicando donde no toca.**

113. **`dist\` volvió a servir un binario viejo, y esta vez el viejo era el peligroso.** Tercera
     vez (trampas 27-28 y la nota del LEEME). El día 18 se arregló a las 17:36 el botón que decía
     *"Nada que extraer"* y extraía igual (trampa 109); `dist\UntruncGui.exe` seguía siendo el de
     las **04:37**. Se descubrió el 19 preparando las pruebas de aceptación — o sea que **el
     ejecutable que iba a probar Juan todavía llevaba dentro el fallo más peligroso de la GUI**,
     y el banco lo daba por arreglado porque el banco compila desde fuentes.

     Lo que lo hace traicionero: `gui\build.ps1 -Deploy` dijo `ninja: no work to do` —correcto,
     los fuentes no habían cambiado desde la última compilación— y aun así `dist\` estaba
     atrasado, porque lo que faltaba no era compilar sino **copiar**. Un "no hay nada que hacer"
     del sistema de compilación no dice nada sobre lo desplegado.

     **La comprobación que sí vale**, y que ahora está en `PRUEBAS-v1.0.md`: buscar la cadena del
     arreglo DENTRO del binario desplegado (`grep -c "No cabe" dist/UntruncGui.exe`) y comparar el
     md5 del motor con el recién compilado. Las fechas mienten; los bytes no.

114. **El nombre original del fichero NO está dentro del vídeo. Está en el sistema de ficheros.**
     Petición de Juan: que los clips rescatados se llamen como se llamaban (`C0415.MP4`) y
     conserven su fecha. Antes de prometer nada se midió de dónde podría salir ese nombre, y del
     `.MP4` no sale: ni Sony ni Canon guardan su propio nombre de fichero. En la cabecera hay
     marca, modelo (`Canon EOS`) y `©too`, y nada más.

     **Y el `cNNNN` que llevan hoy los ficheros de la biblioteca es el ÍNDICE DEL CENSO**
     (`extract.cpp`, `idxTag`), no un número de cámara. Que `c0909` se parezca a un `C0909.MP4`
     de Sony es coincidencia del formato, y es una coincidencia peligrosa: invita a creer que el
     número significa algo que no significa.

     Pero el nombre sí existe, en otro sitio: **las entradas de directorio del sistema de
     ficheros**. Medido sobre el clon del rescate real (`H:\rescate\inicio.img`): partición exFAT
     en el offset **210.763.776**, boot sector válido (512 B por sector, clusters de 256 KiB,
     raíz en el cluster 11). Del árbol enlazado desde la raíz solo sobreviven cuatro carpetas de
     sistema —lo normal después de un borrado— pero las entradas siguen escritas **huérfanas**, y
     cada una lleva nombre, fecha de creación, primer cluster y tamaño.

     **La medida que lo cierra**: barrido del primer GiB → 214 candidatos con la forma correcta,
     **214 con el checksum bueno**, 211 tras deduplicar (188 ficheros, 23 carpetas, 10 borradas).
     Cruzados con el censo por offset: **38 clips emparejados, y en los 38 cuadra también el
     tamaño exacto**. El clip 0 del censo es `C0017.MP4`; el 1 es `C0021.MP4`.

     **La conclusión de método**, que vale para el resto del proyecto: cuando un dato no está
     donde se busca, la pregunta no es "¿cómo lo genero?" sino "¿dónde estaba escrito?". Generar
     `C0996.MP4` a partir del índice del censo habría dado un nombre perfectamente plausible y
     **falso** — la misma familia que las trampas 96 a 107. Un fichero `nombres-utf16.txt` del 6
     de agosto ya tenía la prueba delante (`C0415.MP4`, `C0414.MP4`, `DSC_0039.MOV`) y nadie la
     leyó así.

     **Y el detalle sin el cual todo esto no funciona con ficheros borrados:** al borrar, exFAT
     apaga el bit 7 del byte de tipo de cada entrada (`0x85`→`0x05`, `0xC0`→`0x40`, `0xC1`→`0x41`)
     y **no recalcula el checksum**. O sea que el checksum guardado sigue siendo el de los bytes
     originales. Comprobarlo tal cual rechaza TODAS las entradas borradas — que son justamente
     las que interesan. Hay que volver a encender ese bit antes de sumar (`fsnames.cpp`,
     `setChecksum(..., restore)`).

115. **Un disco puede tener el SMART hecho un desastre y los datos intactos, y las dos cosas hay
     que decirlas.** El disco `P:` (Seagate ST4000VN008, 23.750 h) llevaba desde el 2026-07-20
     tirando eventos de bloque defectuoso —**18.435** hasta el 2026-08-19, 25 ese mismo día— y el
     SMART lo confirma: **40 sectores realojados**, **256 pendientes**, **256 incorregibles**, el
     contador 187 saturado a 65.535 con el normalizado en **1**. El CRC del cable en 0, o sea que
     no es el cable ni la controladora: es el medio. Windows lo llamaba `Healthy`, porque
     `HealthStatus` solo mira la predicción del fabricante — que decía `False`.

     Y sin embargo: leídos **enteros los 475 ficheros del rescate, 260,8 GB, cero ilegibles**, y
     durante los 40 minutos de lectura continua **el registro no anotó ni un evento**. Los 256
     sectores pendientes no están debajo de los vídeos.

     Las dos conclusiones tentadoras son las dos falsas. "El disco está bien" lo desmienten los
     256 pendientes; "los datos están perdidos" lo desmienten los 260,8 GB leídos. Lo que se
     puede afirmar es más pequeño y más útil: **el daño existe, está en otra parte del disco, y
     hoy lo rescatado se lee entero.** Un disco que realoja sigue realojando, así que sacarlo de
     ahí sigue siendo lo correcto — pero con calma, no con prisa.

     **Lo que NO hay que hacer** con un disco así: `chkdsk /r`. Fuerza reescrituras sobre los
     sectores inestables y puede convertir un fichero con un hueco en un fichero perdido. Primero
     copiar; diagnosticar después.

116. **Tres trampas de herramienta que costaron tres corridas en vacío**, anotadas porque
     cualquier script forense futuro se va a topar con ellas:

     - **`-dst` detrás de los ficheros posicionales hace que el programa imprima el uso entero y
       no diga por qué.** `untrunc -n -avc-rebuild <ok> <roto> -dst <dir>` no falla: escupe las 60
       líneas de ayuda y sale con 0. Siete clips regenerados dieron siete veces lo mismo antes de
       que se viera que el problema era el ORDEN, y volvió a pasar con `-fs-names`. Lo correcto es
       `-n -dst <dir> -avc-rebuild <ok> <roto>`. **Un mensaje de error de una línea habría
       ahorrado las dos corridas**, y la GUI no lo sufre porque el orden lo pone ella.
     - **Las rutas de MSYS no valen para el `.exe`.** `/p/videos-rescatados/…` no existe para un
       binario nativo de Windows; hay que darle `P:/videos-rescatados/…`. Bash convierte algunas
       rutas automáticamente y otras no, y las que no fallan igual que arriba: con el uso.
     - **En PowerShell 5.1, `0xFFFFFFF7` es un Int32, o sea −9.** Un `while ($cl -lt 0xFFFFFFF7)`
       —la condición de fin de cadena de la FAT— **nunca se cumple** y el bucle no se ejecuta ni
       una vez. No da error: devuelve cero resultados, indistinguible de "no hay nada". Y su
       hermana: **`Stream.Read` puede devolver menos bytes de los pedidos sin ser fin de
       fichero**; leer un cluster de 256 KB en una sola llamada devolvía `$null` y el recorrido
       moría en el primer directorio. Las dos son la familia de siempre: **no fallan, mienten con
       un cero.**

117. **La regla prudente dejaba fuera justo los seis clips que importaban.** El emparejamiento
     entre el sistema de ficheros y el censo empezó exigiendo **offset exacto Y tamaño exacto**,
     que es lo que parece riguroso. Medido sobre los 1015 clips del rescate real: **368
     emparejan por offset, 362 cuadran al byte**… y los **6 que sobraban eran exactamente los
     pacientes rotos**, los únicos del rescate que siguen sin recuperar.

     Y no era ruido: las diferencias son **1 cluster, 1 cluster, 3 clusters, 1 cluster, 1,27 y
     0,05**, sin nada entre medias. La causa es estructural y obvia una vez vista: **el censo
     mide de baliza a baliza y redondea al cluster; el sistema de ficheros guarda el tamaño
     exacto.** Los dos números son correctos y miden cosas distintas.

     Lo que deja: la regla pasa a offset exacto + tamaño dentro de 1 MiB, con las dos cifras en
     el informe. Y **un dato nuevo que no teníamos: cuánto medía DE VERDAD cada paciente.**

     La lección general, que es la que vale: **un filtro que se calibra "por lo seguro" hay que
     medirlo contra los casos que se quieren atrapar, no solo contra los que se quieren
     rechazar.** Aquí el filtro tenía 0 falsos positivos y perdía el 100 % de lo interesante.

118. **c0888 nunca fue un vídeo, y `escena-d.MOV` no era c0888 sino c0887.** El sistema de
     ficheros lo tenía escrito desde el principio, en dos entradas contiguas:

     | offset en la imagen | nombre en el disco | tamaño | fecha |
     |---|---|---|---|
     | 422.685.704.192 (**c0887**) | `escena-d.MOV` | 2.671.716.907 | 2021-02-23 20:55 |
     | 425.358.262.272 (**c0888**) | `escena-d.MOV.zip` | 2.672.515.993 | 2021-09-13 15:05 |

     O sea que el clip 888 era el **ZIP**, hecho siete meses después como copia de seguridad, y
     el vídeo de verdad es el 887 — el que el censo marcaba `DANADO-3pct`.

     Esto cierra el hilo suelto de la trampa 108: el inflado y c0887 coincidían hasta el byte
     1.811.415.040 y ahí se separaban porque **son la misma grabación** y a partir de ese punto
     el original está dañado, mientras la copia comprimida está íntegra. Y el fichero que salió
     del ZIP mide **2.671.716.907 bytes, exactamente lo que el directorio dice que medía
     `escena-d.MOV`** — confirmación por un camino independiente, porque ese número no se
     dedujo del vídeo: estaba apuntado.

     Consecuencias: **c0887 está recuperado entero** y su paciente sobra; de **c0888 no hay
     nada más que sacar**; y el fichero rescatado está **mal nombrado**
     (`sin-fecha_3840x2160_c0888_escena-d.MOV` debería decir c0887, con fecha 2021-02-23 20:55).

     Y una reflexión que vale para el resto del proyecto: **tres días de análisis de bytes para
     concluir algo que el disco tenía escrito en texto plano a 3 GB de distancia.** No fue
     trabajo perdido —así se recuperó el vídeo— pero la pregunta "¿dónde estaba esto apuntado?"
     merece hacerse ANTES que "¿cómo lo deduzco?".

119. **La ventana salía perfectamente oscura y tenía controles invisibles dentro.** Al
     construir las dos pieles (v0.5, paso 1 de `DISENO-APARIENCIA.md`), la medida global
     decía que todo estaba bien: luminosidad media **17 de 255** en la piel oscura, **241**
     en la clara, 224 de diferencia. Todo verde.

     Y sin embargo, con la piel oscura **los recuadros de las casillas SIN MARCAR eran
     invisibles**. Medido píxel a píxel: borde `050505` sobre papel `070707`. **Dos niveles
     sobre 255.** Las casillas estaban ahí, ocupaban su sitio y respondían al ratón; no
     había forma humana de verlas.

     La causa no está en la paleta, y por eso costó: **Fusion dibuja el borde del indicador
     OSCURECIENDO el fondo** (`Base.darker(...)`). En la piel clara eso da `c6c6c6` sobre
     `fcfcfc`, que se ve; en la oscura, oscurecer un fondo que ya es casi negro no produce
     nada. Se probaron dos arreglos equivocados antes del bueno —forzar el estilo Fusion (el
     modo sin pantalla ya lo usaba, así que no cambió nada) y completar los cinco roles de
     relieve de la paleta (Light/Midlight/Mid/Dark/Shadow, que sí faltaban pero no gobiernan
     ese borde)— hasta que se miraron los píxeles en vez de razonar sobre la API. El arreglo
     bueno es decir el marco a mano en la hoja de estilo.

     **La lección, que es más grande que este fallo: una medida global no ve un fallo
     local.** «La ventana está oscura» era cierto y no servía de nada. Es la misma familia
     que la trampa 88 —la muestra corta que no ve el daño de en medio— y que la 96 —los
     catorce ficheros de la misma cámara que parecían una muestra.

     Lo que lo convirtió en algo detectable fue **retratar la ventana** (`gui/tests/
     piel_shot.cpp`): el primer banco de este proyecto que mira cómo se VE en vez de qué
     comando genera, que era el hueco que `preview_dump` llevaba declarando desde v0.4. Y
     ahora ese retrato **mira el indicador de cada casilla una por una**, no el promedio.

     Un apunte de método que vale para el resto: los nueve colores de cada piel se escriben
     **en OKLCH** y los convierte el programa (`oklchToColor`, con su banco contra los
     primarios tabulados de CSS Color 4 — rojo, verde y azul puros salen exactos). Copiar
     nueve `#RRGGBB` convertidos a ojo, y volver a hacerlo en cada ajuste, es como se acaba
     con un token distinto del que dice la especificación sin que nadie lo note.

120. **Un widget se pintaba con la piel GUARDADA, no con la puesta.** Al construir el mapa
     del medio (paso 2-3 de `DISENO-APARIENCIA.md`), su `paintEvent` pedía los colores con
     `tokensDe(pielGuardada())`. Parece lo mismo que preguntar por la piel actual y no lo es:
     `pielGuardada()` lee los **ajustes del usuario**, no lo que se aplicó.

     Los dos valores se separan en dos momentos: justo después de cambiar de piel y antes de
     guardar, y en **cualquier banco** que aplique una piel sin tocar los ajustes. El
     resultado, cazado por el retrato: **el mapa salía claro dentro de una ventana oscura**,
     sin dar ningún error. En la aplicación real coincidirían casi siempre, que es lo que lo
     habría dejado ahí durante meses.

     Arreglado con `tokensActuales()`, que devuelve los de la última piel **aplicada**. Y la
     regla que queda: **un widget que se pinta a mano nunca consulta la preferencia — mira lo
     que está puesto.** El resto de la ventana no tenía el problema porque hereda de la
     paleta de Qt, que sí es la aplicada.

121. **Las cuatro disposiciones que habíamos dibujado eran una sola.** Al maquetar cómo
     conviven el mapa del disco y el visor de bytes salieron cuatro pantallas —conmutador,
     vinculado, lente, minimapa— y la discusión iba sobre cuál elegir. Juan separó lo que
     estaba mezclado: unas son **disposiciones** (se eligen una vez, según la tarea) y la
     lente es una **herramienta** (se usa todo el rato). Y de ahí salió lo demás.

     Puestas una al lado de otra bajo esa luz, las tres disposiciones **eran la misma
     pantalla con el divisor en otro sitio**:

     | disposición | = |
     |---|---|
     | «Vinculado» | horizontal, 40 % al mapa |
     | «Minimapa» | vertical, 20 % al mapa |
     | «Solo mapa» / «Solo bytes» | 100 % / 0 % |
     | «Conmutador» | el atajo que salta entre 0 y 100 |

     Un mecanismo cubre las cuatro. Y **borra media pantalla de preferencias**: ya no hay que
     preguntarle a nadie qué disposición quiere. Está probado en `test_divisor`, que llega a
     las cuatro sin ningún caso especial — que es lo que convierte la afirmación en un hecho.

     La lección de método: **cuando aparecen N opciones que hay que "elegir", conviene mirar
     si no son N posiciones de una sola cosa.** Elegir entre cuatro pantallas es un problema
     de producto; mover un divisor no es un problema.

     Dos trampas de `QSplitter` que salieron por el camino y no dan error ninguna: un reparto
     pedido **antes de que el widget tenga tamaño** se ignora en silencio (Qt reparte por
     `sizeHint` y la preferencia guardada parece no aplicarse), y **«divisor horizontal» es
     `Qt::Vertical`** — el nombre describe la barra, no la dirección en que se apilan los
     paneles, así que confundirlos deja el giro al revés sin quejarse.

122. **Un diálogo modal colgó el banco que probaba la función que abre ese diálogo.** El
     retrato (`piel_shot`) empezó a pulsar el mapa de verdad para comprobar que el zoom baja.
     Con dos clics seguidos, el segundo tramo ya cae por debajo del grano del mapa y la
     ventana hace **exactamente lo que debe**: abrir el diálogo que pide permiso para leer el
     disco. En un banco sin nadie delante, `exec()` espera para siempre — 420 segundos de
     tiempo de espera y a matar el proceso.

     Lo que no hay que hacer con esto es quitar el modal, ni añadirle un modo de prueba que
     lo desactive: **el diálogo no es el fallo, es la función**, y una API que trae una
     puerta trasera "para los bancos" acaba con esa puerta abierta en producción. El arreglo
     es que el banco no lo provoque: un solo clic, que es lo que hace falta para comprobar
     que la miga crece.

     Y la de al lado, más pequeña y más traicionera: la miga se rehace con `deleteLater()`
     —que es lo correcto, borrar un botón dentro de su propio slot es como se cuelga una
     ventana— pero eso **no borra hasta volver al bucle de eventos**. `findChildren` seguía
     contando botones ya condenados, así que el banco decía «no se pudo volver al nivel 0»
     cuando sí se volvía. Hace falta `sendPostedEvents(nullptr, QEvent::DeferredDelete)`.

     Las dos son de la misma familia y merecen quedarse escritas: **un banco que ejerce la
     interfaz de verdad hereda los tiempos de la interfaz de verdad.** Es más valioso que uno
     que llama a métodos —prueba el camino que recorre un dedo, no el que recorre el
     programador— pero hay que escribirlo sabiendo que hay modales y borrados aplazados.

123. **Un plan que exagera es peor que no tener plan.** Las marcas del mapa producen la
     cifra de «cuánto hay que releer de este disco», y esa cifra es la que decide si merece
     la pena volver a conectar un medio moribundo. Si sale inflada, nadie lo intenta — y se
     pierde material que se podía haber recuperado.

     Hay **dos formas de inflarla**, las dos naturales al escribir el código y las dos
     cerradas en `Marcas::plan`:

     - **Contar las marcas que caen sobre zona SANA.** Una marca ahí es un recordatorio, no
       trabajo pendiente. Sumarla mete en «lo que falta por releer» sitios que ya se leyeron
       bien.
     - **Sumar el TAMAÑO de la marca en vez de los bytes ilegibles.** Un cuadro de 8 GB con
       1 MB roto son **1 MB** por releer, no 8 GB. Sobre un disco entero esa confusión son
       cientos de gigabytes inventados, y convierte un plan de una tarde en uno imposible.

     Las dos son la misma familia que la trampa 89 —*un porcentaje de bytes dañados no
     predice cuánto vídeo se pierde*— y la regla que dejan es más general: **cuando una
     cifra sirve para decidir si hacer algo, errar por exceso NO es la opción prudente.**
     Aquí, pasarse hace que se abandone un rescate que era viable.

124. **El barrido de nombres empezaba en el sitio equivocado, y en un caso no empezaba.**
     `scanExfatEntries` usaba el offset de la partición (`part_at`) para dos cosas: alinear
     el barrido a 32 bytes **y decidir dónde empieza**. Lo segundo está mal, y de dos formas:

     - **Cuando el fichero barrido no contiene la partición** —el caso normal de `-fs-geom`,
       donde la geometría sale de otro trozo del clon— `part_at` puede caer más allá del
       final del fichero. Entonces `beg > end` y **no se barre nada**. Sin error, sin aviso:
       cero entradas, indistinguible de «aquí no había ninguna».
     - **Y cuando sí cabe, se salta todo lo anterior.** En el clon real del rescate, los
       primeros **210 MB** del fichero grande.

     La alineación correcta es a **32 absolutos**, que es equivalente y no depende de nada:
     `part_at` está alineado a sector (512 B) y los clusters también, así que todo múltiplo
     de 32 dentro de la partición lo sigue siendo contado desde el principio del fichero.

     **Lo que lo destapó fue añadir el caso que faltaba al banco**, no leer el código. Se
     estaba arreglando otra cosa —que el fichero de la geometría también se barra, porque
     ahí vive el directorio raíz y aporta 38 nombres— y para probarlo hizo falta fabricar un
     clon **partido en dos**, como los que hace el clonador de verdad. La entrada exclusiva
     del segundo trozo desaparecía. El banco anterior no podía verlo: usaba una sola imagen
     que contenía su propia partición, o sea el único caso en que el fallo no se manifiesta.

     ⚠️ **Consecuencia pendiente:** el barrido del 2026-08-19 sobre `datos.img` dio 3.686
     entradas **saltándose sus primeros 210 MB**. Puede haber más. Hay que repetirlo cuando
     el disco `H:` vuelva a estar conectado — se desconectó a mitad de la tanda siguiente.

125. **Un mapa de clonado en hexadecimal se leía como «este disco no tiene ningún daño».**
     El clonador de este proyecto (`clonar.ps1`) escribe los offsets en decimal, así que el
     formato hexadecimal —`0x00100000`, que es como lo escribe **ddrescue**, la herramienta
     de clonado más extendida que hay— no se probó nunca. Y no se leía: `sscanf("%lld")` en
     el motor y `toLongLong()` sin base en la GUI se paran en la `x`, la línea se descarta
     entera, y de un mapfile perfectamente válido salen **cero tramos ilegibles**.

     Lo grave no es que falle: es **cómo** falla. Un mapa vacío no se presenta como «no supe
     leer esto». Se presenta como **un disco entero en verde, sin un byte dañado** — el error
     se disfraza de buena noticia, que es la peor forma posible de equivocarse en una
     herramienta forense. Ahora, además, un fichero del que no sale ni una línea válida
     devuelve `false` en vez de un mapa limpio.

     **Y el arreglo obvio era otra trampa.** Lo evidente era cambiar `%lld` por `%lli`, que
     acepta las dos bases. Medido antes de darlo por bueno:

     | texto | `%lld` | `%lli` |
     |---|---|---|
     | `0x00100000` | no lee nada | 1048576 ✅ |
     | `00000016` | 16 | **14** ❌ (lo toma por octal) |

     Un mapa con los offsets alineados a ancho fijo —una forma normalísima de volcarlos— se
     habría leído con números **equivocados, plausibles y sin un solo aviso**: peor que el
     problema que se venía a arreglar. Así que se parte a mano en los dos sitios: hexadecimal
     solo si lo pide con `0x`, decimal en todo lo demás, octal nunca.

     La lección de método, que es la que vale: **el arreglo de un fallo silencioso merece la
     misma sonda que el fallo.** Comprobarlo costó un `sscanf` de diez líneas.

126. **Un banco que solo probaba el orden cómodo daba un aprobado que no valía.** El divisor
     tenía ocho secciones en verde y aun así **la preferencia guardada no se aplicaba nunca**:
     abrir el mapa salía siempre a mitad y mitad, dijera lo que dijera el ajuste.

     La razón es que `test_divisor` hacía `resize()` + `show()` **antes** de pedir el reparto.
     La ventana real hace lo contrario —construye, recupera los ajustes y **después** muestra—
     y en ese orden el widget tiene una geometría falsa de ~30 px. No es cero, así que la
     guarda de «todavía no hay geometría» no saltaba; el reparto se pedía sobre una escala de
     25 px, los mínimos de los hijos (el mapa pide 120×90) se comían la proporción entera, y
     QSplitter acababa repartiendo por la mitad. Medido: pidiendo 20, 25, 40 o 75, **los
     cuatro salían 51**.

     Con un agravante: `reparto_` se quedaba con el número pedido, así que **el pie imprimía
     «reparto 25 %» sobre una pantalla partida por la mitad**, y el siguiente guardado
     perpetuaba el desajuste. Dos partes de la misma ventana afirmando cosas distintas.

     Arreglado con una escala fija grande y un `showEvent` que lo reaplica cuando el widget ya
     mide de verdad. Y **la sección 9 del banco reproduce ahora el orden de la ventana**, que
     es lo que faltaba: un banco que no imita cómo se usa la cosa está probando otra cosa.

127. **Un diálogo que reescribe todos los campos revertía un ajuste que el usuario no tocó.**
     La ventana del mapa cachea sus ajustes una sola vez, al construirse. La piel tiene **dos
     dueños** —el menú de la ventana principal y la pantalla de Apariencia— y `DialogoApariencia`
     hacía un *leer-modificar-escribir* sobre esa foto vieja. Secuencia medida: arrancar en
     «Seguir al sistema», poner **Oscuro** desde el menú, abrir Apariencia, cambiar solo
     «Mostrar el plan» y aceptar → **el tema volvía a claro**, en pantalla y en disco, con el
     menú todavía marcando «Oscuro».

     La regla que queda: **un diálogo que escribe todos los campos tiene que releer los que no
     son suyos en exclusiva**, no fiarse de la copia con la que lo abrieron.

     Y de la misma revisión salió un pariente cercano: `enRango` valida **rangos** y los
     desplegables ofrecen **conjuntos**. Un `ladoCelda` de 10 es válido (4..32) pero no está en
     {6, 9, 14}: `findData` devolvía −1, el combo quedaba **en blanco sin ningún aviso**, y al
     aceptar `currentData()` daba **0**. Tres ajustes buenos convertidos en cero por pulsar OK
     sin tocar nada — y el peor era `maxMarcas = 0`, porque `ponMaximo(0)` recorta a 1 y
     **borra las marcas ya puestas**. Aceptar destruía trabajo; cancelar no. Ahora el valor que
     hay se añade como opción propia: se ve, y no desaparece por la puerta de atrás.

128. **«Sin medir» tapaba el daño confirmado, y el texto decía lo contrario que el dibujo.**
     En el mapa, `sinDato` se pintaba **encima de todo**: una celda con el 45 % medido como
     ILEGIBLE y el 55 % sin medir salía entera como «sin medir», escondiendo información dura
     detrás de la falta de información. El tooltip preguntaba en el mismo orden, así que
     rotulaba «sin medir» una celda con daño dentro.

     Son **dos hechos distintos y caben los dos**: uno dice «aquí se perdió», el otro «y de
     esta parte no se sabe nada». Ahora el daño gana el fondo y lo sin medir se dice con una
     franja abajo; el tooltip los nombra a los dos.

     El mismo error tenía la lupa, con otra cara: `malos <= 0` imprimía **«Se leyó entero. Sin
     daño en este tramo.»** sobre territorio que el mapa **no cubre**. Cero bytes malos sobre
     algo que nadie midió no es «sano», es «no se sabe» — y decir lo primero es justo la clase
     de tranquilidad falsa que hace que nadie vuelva a mirar ahí.

     Y el reverso, que también hubo que corregir: **no haber mapa no es lo mismo que haber un
     hueco en el mapa.** Contar «sin medir» como riesgo hacía que, sin mapa cargado, *toda*
     lectura saliera como «lo fuerza» — y **un aviso que suena siempre deja de leerse**, con lo
     que el día que avise de verdad sobre una zona que ya falló, tampoco lo va a leer nadie.

129. **La lectura del disco tenía una puerta de atrás al permiso.** El documento dice que
     ninguna lectura ocurre sin pedirla, y el permiso estaba puesto en **un solo sitio**: al
     bajar por debajo del grano. Pero cambiar la lupa a ×2 o ×3 con la barra también lee, y ese
     camino no preguntaba nada. Sobre un disco moribundo no es un detalle: cada reintento sobre
     sectores que ya fallaron es exactamente lo que más lo desgasta.

     Regla: **el permiso se pone donde se lee, no donde se navega.** Si hay dos caminos hasta
     la lectura, hay que cubrir los dos.

     De paso, `lee()` daba **el mismo texto a dos fracasos opuestos**: que no se pueda abrir la
     imagen es un fallo *nuestro* (ruta mala, unidad desconectada); que el disco no dé un byte
     de un tramo marcado ilegible es un **dato que confirma el mapa**. Igualarlos hacía que un
     error de configuración se leyera como una confirmación del daño.

     Y en la misma tanda: un ajuste llamado «Lupa disponible» que se guardaba, se pintaba y
     **no hacía nada** — la lupa seguía ahí con la casilla desmarcada. Un ajuste que no se
     obedece es peor que no ofrecerlo, porque el usuario cree haber apagado algo que sigue
     leyendo del disco.

130. **El grano del mapa respondía a dos preguntas y solo servía para una.** Se definía como el
     bloque **más fino**, que es un mínimo global: basta **una** entrada de cola corta —el
     clonador escribe el último bloque recortado a lo que quede— para hundir el grano de todo el
     disco. Sobre el clon real hay 153.322 tramos de 4 MB y 61.484 de 64 KB: decir «el mapa mide
     en bloques de 64 KB» era falso para el **71 %** del disco, y el aviso de coste contaba 64
     veces más bloques de los que el clonador registró.

     Ahora es el **más común**, que es la unidad que el clonador realmente usó. Los dos peligros
     son reales y opuestos —inflar el coste hace abandonar rescates viables (trampa 123),
     desinflarlo hace aceptar esperas que no acaban—, así que se elige la estimación central y
     no un extremo.

     Y hubo que **cambiar dos bancos** que codificaban el criterio viejo, cosa que merece decirse
     en voz alta: un banco en verde no demuestra que la decisión sea buena, solo que el código
     hace lo que el banco esperaba. Los dos se apoyan ahora en `m.grano()` en vez de en una
     constante escrita a mano, y hay una sección nueva —**6b**— con el caso que motivó el
     cambio: una cola de 512 bytes al final de un mapa medido en megas no puede hundir el grano.

131. **Un banco que no dice cuántas comprobaciones hizo no se distingue de uno que se saltó la
     mitad.** «TODO CUADRA» sale igual si pasaron treinta comprobaciones que si un `return`
     temprano dejó veintisiete sin ejecutar. `test_divisor` cierra ahora con **«TODO CUADRA (25
     comprobaciones)»**, y el número lo cuentan los propios `cierto`/`igual`, no la mano.

132. **El permiso puesto donde se lee, pero ejecutado sin que nadie lo pidiera.** Al cerrar la
     trampa 129 —«el permiso va donde se lee, no donde se navega»— el diálogo se metió dentro
     de `refrescaLupa()`, que es donde estaba la lectura. Correcto de intención y mal de sitio:
     a esa función la llaman **el constructor, `abre()`, `aplicaAjustes()` y el paso del ratón**.
     Ninguno de esos es «quiero leer el disco». El resultado: **abrir la ventana del mapa sacaba
     el diálogo modal antes de que el usuario tocara nada.**

     Se vio porque **colgó el retrato**, que es la versión barata de lo que le habría pasado a
     Juan. La regla completa, que necesitaba las dos mitades: **el permiso se pide donde se lee
     Y en respuesta a un gesto.** Ahora solo pasan «por gesto» pulsar un aumento y pulsar una
     celda; sin gesto la lupa cuenta lo que ya sabe el mapa y ofrece el botón.

     **Y el banco se arregló por el lado correcto, que es lo que más vale de esta entrada.** La
     trampa 122 había resuelto lo mismo dando *un solo clic*, porque el segundo cruzaba el fondo
     del zoom. Esa tregua **dependía de un número que podía cambiar, y cambió**: con el grano
     pasado a «el más común» (trampa 130), ya el primer clic lo cruzaba. Esquivar nunca fue el
     arreglo. Ahora el banco hace lo que haría una persona —ve el diálogo y lo contesta— y el
     modal deja de ser un estorbo para convertirse en una comprobación: *pulsar por debajo del
     grano pide permiso, y decir que no significa que no pasa nada*. Sigue sin haber ninguna
     puerta trasera en el producto, que era la línea que la trampa 122 no quiso cruzar.

     De regalo, el diagnóstico costó una ronda a ciegas porque **el registro salió vacío**:
     `printf` a un fichero redirigido no vuelca hasta que el proceso termina, y el proceso no
     terminaba. `setvbuf(stdout, nullptr, _IONBF, 0)` al empezar. **Un banco que se cuelga tiene
     que dejar dicho por dónde iba.**

133. **«Decodifica limpio» con 41 fotogramas rotos dentro.** El veredicto de la
     autocomprobación tenía un umbral —más del 10 % de fotogramas rotos— que nació para un
     caso muy concreto: reparar con la referencia equivocada rompe **todos** los fotogramas,
     no unos cuantos. Para decidir si hay que gritar, ese 10 % está bien. El fallo fue usar
     el mismo umbral para elegir la palabra **«limpio»**, que es una afirmación absoluta:

     ```
     "decode_errors": 41,
     "verdict": "este fichero abre y decodifica limpio",
     "worrying": false
     ```

     41 no es más que 729/10, así que caía en el `else` y daba el visto bueno. **Llevaba
     meses ahí.** No se vio antes porque dentro del texto de siempre las dos cifras están
     separadas por una línea; en el JSON quedan una encima de otra y la contradicción salta
     a la cara. Ese fue el primer regalo de sacar el juez a su propio binario: **el mismo
     dato, en otro formato, delató una mentira que el formato viejo escondía.**

     Ahora son dos preguntas distintas y se contestan por separado: *¿es limpio?* → cero
     errores, sin margen; *¿es alarmante?* → el 10 % sigue mandando, y solo eso enciende
     `worrying`.

134. **La trampa 125 volvió por la puerta nueva, el mismo día.** Recién arreglado que un
     mapa de clonado ilegible no se lea como «este disco no tiene daño», el binario nuevo lo
     reintrodujo entero: pasarle `--map makefile` —un fichero que no es un mapa— imprimía
     **SE VE LIMPIO** y salía con código 0.

     La causa es la misma de siempre y merece quedar escrita como regla general: **cero
     resultados y cero comprensión se ven idénticos desde fuera.** `readDamageMap` devuelve
     un vector vacío tanto para un disco sano como para un fichero que no supo leer, y el
     vector no puede distinguirlos porque en los dos casos está vacío. Ahora la función
     cuenta cuántas líneas entendió, y cero líneas entendidas bloquea el veredicto «limpio»:
     no se sabe si había daño ahí, y no saberlo no es una buena noticia.

     La lección de método: **arreglar una trampa en los sitios donde la encontraste no la
     cierra.** Vuelve en el siguiente código que haga la misma pregunta. Lo que la cierra es
     que la función de abajo pueda decir «no entendí nada», en vez de que cada uno de sus
     tres llamadores tenga que adivinarlo.

135. **`common.cpp` no era común.** Al sacar el juez a un binario propio, el enlazador pidió
     `Atom::writeInt64` y `Codec::twos_is_sowt` para un programa que no repara nada. Dentro
     de `common.cpp` vivían `HasHeaderAtom` y `GlobalStateGuard`, que conocen el reparador —
     así que enlazar «lo común» arrastraba el motor entero.

     Movidos a `common_repair.cpp`. La regla que queda: **si un fichero se llama «común»,
     que lo sea.** Y el corolario útil: intentar enlazar un subconjunto del programa es la
     forma más barata de descubrir qué depende de qué de verdad, porque el enlazador no
     acepta explicaciones.

136. **Recompilar no es opcional entre medir y volver a medir.** Tres veces seguidas en esta
     tanda se probó un arreglo contra un binario viejo y pareció que no había funcionado
     —una de ellas llevó a mirar el código correcto buscando un fallo que ya estaba
     arreglado—. Y ninguna dio error: `make` con `-j8` filtrado por `grep error:` no imprime
     nada cuando **no hay nada que hacer**, que es exactamente lo mismo que imprime cuando
     compila bien.

     Es la trampa 113 (el `dist/` viejo) en versión pequeña y de la misma familia: *un
     silencio que significa dos cosas opuestas*. La forma de no caer es la de siempre —
     comprobar el artefacto, no el proceso: contar las líneas de compilación, o mirar la
     hora del binario, antes de creerse una medida.

137. **Una raya larga en un comentario rompió el parser de PowerShell, y el error señalaba
     otra línea.** El banco nuevo de `lossmap` no arrancaba: *«Falta el paréntesis de cierre»*
     en la línea 68, *«falta la llave»* en la 62, y ocho errores más repartidos por todo el
     fichero. Ninguno estaba donde decía.

     La causa es una cadena de tres eslabones y ninguno da un aviso:

     1. El fichero se escribió en **UTF-8 sin BOM**.
     2. PowerShell 5.1 lee un `.ps1` sin BOM como **cp1252**, no como UTF-8.
     3. La raya larga `—` es `E2 80 94` en UTF-8, y en cp1252 su tercer byte, `0x94`,
        **es la comilla tipográfica de cierre `”`**.

     O sea que cada `—` dentro de una cadena metía una comilla que cerraba la cadena a
     mitad, el parser seguía leyendo código como texto y texto como código, y los errores
     salían a docenas de líneas de distancia del carácter culpable.

     Lo que lo hizo confuso es que **los bancos que ya existían tienen acentos y funcionan**:
     `run-fsnames-bench.ps1` usa `·` (`C2 B7`), y en cp1252 eso da `Â·` — feo en pantalla,
     inofensivo para el parser. La diferencia no era «tener caracteres raros»: era *cuál*.

     Arreglado poniendo el BOM. Y la regla que queda, que vale para todo `.ps1` de este
     repositorio: **un script de PowerShell con cualquier carácter fuera de ASCII lleva BOM
     UTF-8**, o se escribe en ASCII puro. No es cosmética: es la diferencia entre que el
     fichero se lea o no.

     El apunte de método, que es lo que se repite: cuando un parser da **muchos errores en
     sitios que no tienen nada en común**, el problema casi nunca está en ninguno de esos
     sitios — está en la codificación, en un delimitador sin cerrar mucho más arriba, o en
     cómo se está leyendo el fichero. Buscar en la línea que señala el error es perder el
     rato.

138. **El banco del juez fue el primero en necesitar juez, y de los cuatro fallos que tenía,
     dos no podían fallar.** `lossmap` salió a binario propio sin banco —la única pieza del
     proyecto sin uno, justo la que va a mirar gente de fuera— y al escribirlo salieron 36
     comprobaciones en verde. Una auditoría con cuatro lentes encontró esto:

     - **El único aserto que miraba el valor de un tiempo estaba muerto.** El filtro decía
       `$_.PSObject.Properties['from_s']` sobre un campo que `lossmap` **nunca emite**: los
       tramos salen con `start`/`end`. En PowerShell `$null -and X` es `False`, así que
       `Where-Object` no seleccionaba nada, el contador valía 0 **siempre**, y el aserto no
       podía fallar bajo ninguna circunstancia. El auditor lo probó falseando los veinte
       tramos al segundo 9.000 de un vídeo de 38 s: seguía verde.
     - **El oráculo se fabricaba, se imprimía, y no se comparaba.** La sección sumaba los
       bytes dañados desde el JSON de referencia del paciente —la respuesta conocida de
       antemano, que era la razón de ser declarada de toda la sección—, imprimía
       `"12693504 de 12693504"` (que **se lee** como una igualdad comprobada) y luego asertaba
       `-gt 0`. Reproducido: con 1 de las 20 regiones se pierde el 93 % del daño, el banco
       imprimiría `"897024 de 12693504"` con las dos cifras contradiciéndose a la vista, y
       seguiría en verde.
     - **La regla de la trampa 133 no se aplicaba a la corrida con mapa**, que es justo por
       donde la palabra «limpio» podía volver.
     - **Y el banco apostaba contra el reloj.** La muestra corta se detiene a 60 fotogramas
       **o 4 s de reloj**, lo que llegue antes — y en esta máquina manda el reloj. O sea que
       *«la muestra no ve el daño»* no era una propiedad de la herramienta sino de la
       velocidad del ordenador: en una máquina más rápida el banco se habría puesto rojo sin
       que nadie rompiera nada. Se cambió por lo que sí es una propiedad: **`--full` ve
       estrictamente más que la muestra**, que se cumple a cualquier velocidad.

     La lección, que ya estaba escrita y hubo que volver a aprender: **fabricar el oráculo y
     no usarlo es peor que no fabricarlo**, porque da la apariencia de rigor sin el rigor.

139. **La trampa 134 por TERCERA vez, y esta vez el mapa se leía perfectamente.** Las dos
     primeras fueron un mapa en hexadecimal que no se parseaba (125) y un fichero que no era
     un mapa (134). Esta es más fina: el mapa se lee bien, **se entienden todas sus líneas**,
     y aun así no dice nada de este fichero porque describe otra parte del disco.

     Con un `--at` mal puesto —o con el mapa de otra imagen— el bucle que recorta los tramos
     al rango del vídeo los descartaba **todos en silencio**, `bytes_ilegibles` se quedaba en
     0, y el veredicto salía **SE VE LIMPIO con código 0**. Medido antes de arreglarlo, con un
     mapa que describía el disco a partir del byte 5.000.000.000.

     El arreglo obliga al mapa a **hablar de este fichero**: `readDamageMap` devuelve ahora el
     dominio que describe —principio y final— y se exige que se solape con el vídeo. El
     dominio se mide sobre **todas** las líneas, también las buenas, porque un mapa cuyo daño
     cae todo antes del vídeo es legítimo y tiene que seguir valiendo: lo que interesa es lo
     que el clonador **miró**, no lo que encontró roto.

     Y el primer intento no funcionó, por un error que merece quedar escrito: se comparó solo
     contra el **final** del dominio. Con `--map-origin 0` el mapa describía de 5,0 a 5,0025
     GB y el fichero estaba en 0..537 MB, así que `at >= dominio` era falso y no saltaba nada.
     **Un dominio son dos números.**

140. **«Se ve con daños» también es una afirmación, y no se puede hacer desde la ignorancia.**
     Al cerrar la trampa 139, el veredicto pasó de decir *SE VE LIMPIO* a decir *SE VE CON
     DAÑOS* sobre un fichero del que no se sabe nada. Suena prudente y es **igual de falso**:
     nadie ha medido ese fichero.

     Había dos estados donde hacen falta tres. Ahora el tercero se llama **NO SE PUEDE
     AFIRMAR**, y cubre los tres casos en que la ignorancia es el resultado: mapa ilegible,
     mapa que no cubre el fichero, y bytes rotos que no se pueden fechar. El código de salida
     sigue siendo 1 —quien encadena scripts debe tratarlo como «no des esto por bueno»— pero
     el texto ya no inventa un daño que nadie vio.

     De la misma revisión salieron dos cosas más del mismo aire: `cruzaConTiempo` devolvía un
     vector vacío para **dos situaciones opuestas** —«el contenedor no da posiciones» y «las
     da, y ningún tramo roto toca las pistas»—, y la segunda se reportaba como la primera
     aunque es información buena, no una renuncia; y el JSON no exportaba `clean`, el único
     campo que coincide con el código de salida, así que quien lo parseaba tenía que deducir
     el juicio global interpretando una frase en prosa.

141. **El tiempo no crece con el offset, y exigirlo fue un error de quien escribió el banco.**
     Al endurecer la comprobación de los segundos se añadió que los tiempos siguieran el orden
     de los offsets. Salió roja: 2 de 20 tramos «fuera de orden».

     No era un fallo del producto. Con **B-frames**, el orden de *presentación* no es el de
     *almacenamiento*, así que un tramo situado más adelante en el fichero puede empezar
     antes. Medidos los dos casos: retrocesos de **0,66 s y 0,75 s**, ambos dentro de un GOP y
     ambos sobre tramos anchos que tocan varios paquetes.

     El aserto se cambió por lo que sí se puede exigir: que no haya desorden **grande**. Un
     retroceso de más de un par de segundos ya no lo explica el reordenamiento y delataría un
     `time_base` mal aplicado o una traducción que mezcla pistas. La forma general del error:
     **antes de llamar fallo a un desorden, comprobar si el formato permite ese desorden.**

142. **Un umbral atado a la versión de una dependencia falla en la máquina de otro.** El banco
     de `lossmap` afirmaba que `--full` decodifica *más de 800 fotogramas*, y era cierto: 869,
     medidos. La primera vez que ese mismo banco corrió contra el binario del repositorio
     publicable —enlazado con el FFmpeg **dinámico** del sistema en vez del estático del
     árbol— salió rojo: **729 de los mismos 912 declarados**, sobre el mismo fichero.

     Otra versión de FFmpeg tolera el daño de otra forma y llega hasta otro sitio. Las dos
     cifras son correctas; el umbral no lo era.

     Es exactamente el mismo error que el del reloj (trampa 138) con otra cara: **atar una
     afirmación a algo del entorno en vez de a una propiedad del programa.** Allí era la
     velocidad de la máquina, aquí la versión de una biblioteca. Ahora se afirma la relación
     —`--full` ve estrictamente más que la muestra, y decodifica la mayoría de los
     declarados—, que se cumple con cualquier FFmpeg.

     Lo que lo destapó merece anotarse: **generar el artefacto y probarlo fuera**. El banco
     llevaba dos pasadas en verde en su casa. Un entorno distinto lo rompió a la primera.

143. **La separación era aparente, no real, y el compilador no se quejaba.** Al montar el
     repositorio publicable había que copiar solo los módulos que `lossmap` necesita. El
     primer intento falló al comprobar las cabeceras: `common.cpp` incluía `atom.h` y
     `codec.h`, que son del reparador.

     Sobraban desde el refactor de la trampa 135 —lo que los usaba se fue a
     `common_repair.cpp`— pero nadie los quitó, y **nada avisa de un `#include` que ya no hace
     falta**. El enlace funcionaba, el binario pesaba lo que debía, y el makefile presumía en
     un comentario de que la lista de objetos era corta. La separación estaba escrita en la
     documentación y rota en el código.

     Al quitarlos apareció la dependencia de verdad: `FileRead`, que vive en `file.h`.
     `atom.h` la traía de rebote, o sea que además de sobrar, ocultaba una dependencia real.

     El script generador **comprueba esto antes de copiar nada**: si un fuente de `lossmap`
     incluye una cabecera del reparador, no genera y dice cuál. Una comprobación que solo
     existe en un comentario no es una comprobación.

144. **El repositorio publicable es un ARTEFACTO, no una copia.** Se genera con
     `testbed\hacer-repo-lossmap.ps1`, y esa decisión merece quedar escrita porque la
     alternativa —copiar los ficheros una vez y mantener las dos a mano— es lo que se hace por
     defecto y falla siempre igual: **de dos copias del mismo código, la que se queda vieja es
     la que no se usa a diario, o sea la publicada.**

     Consecuencia que hay que respetar: no se edita nada en el repo generado. Lo que haya que
     cambiar se cambia en el original y se vuelve a generar.

     Dos cosas que el generador tiene que hacer y no son obvias:
     - **Reescribir las rutas del banco.** Aquí vive en `testbed\`, allí en `test\`. Copiarlo
       tal cual deja un banco que no arranca — y un banco que no arranca en el repo publicado
       es peor que no incluirlo, porque quien lo pruebe concluye que la herramienta no sirve.
     - **Volver a poner el BOM** al reescribir el fichero, o vuelve la trampa 137 entera.

     Y un efecto secundario que resuelve un problema viejo: enlazado contra el FFmpeg del
     sistema, el binario pesa **705 KB** en vez de los 85 MB del estático. Para una
     herramienta que solo juzga un fichero, esa era una primera impresión cara.

145. **«Se ve terrible, solo negro» — y el color bueno llevaba nueve meses en el fichero.**
     Juan abrió la ventana y dijo eso, sin mirar el código. Tenía razón, y la causa eran dos
     líneas puestas en el mismo valor por descuido:

     - `QPalette::Base` —el fondo de campos, listas y áreas de texto— estaba a `t.papel`, **el
       mismo valor que `QPalette::Window`**, el fondo de la ventana. Sin diferencia entre un
       campo donde se escribe y el hueco que lo rodea no queda más límite que un borde de un
       píxel, que en la piel oscura casi no se ve.
     - Y la hoja de estilo hacía lo mismo por su cuenta: `QLineEdit, QComboBox, ... {
       background: papel; }`, con una regla suelta más abajo que rescataba **solo** las áreas
       de texto a `panel`. Dos controles del mismo tipo con superficies distintas y ninguna
       razón de diseño detrás.

     Lo llamativo: **el color bueno ya existía**. `t.panel` (L=0.185 contra 0.13) está en
     `Piel.cpp` desde el primer día, especificado en `DISENO-APARIENCIA.md`, y solo se usaba
     en botones y tooltips. El sistema de color estaba bien pensado y mal cableado. No hizo
     falta inventar ni un color.

     Medido antes y después, en la piel oscura:

     | superficie | antes | ahora |
     |---|---|---|
     | fondo de ventana | 7 | 7 |
     | campo de una línea | **7** | 19 |
     | desplegable | **7** | 19 |
     | área de log | 19 | 19 |
     | botón | 26 | 26 |

     **Y el primer arreglo no bastó, que es la parte que enseña algo.** Cambiar la paleta era
     correcto y no se notó: la hoja de estilo la pisa. Una `QPalette` y un `setStyleSheet`
     compiten por lo mismo y **gana la hoja siempre**, en silencio. Si se estiliza un control
     por hoja, la paleta deja de ser la fuente de verdad para ese control y hay que arreglar
     los dos sitios o ninguno.

     Cómo se vio que faltaba: **midiendo el PNG del retrato píxel a píxel** en vez de mirarlo.
     A ojo, entre el primer arreglo y el segundo no hay casi diferencia; en los números, los
     campos pasan de 7 a 19 y ese es todo el asunto. Es la trampa 119 otra vez —las casillas
     invisibles— y se caza igual: una medida global no ve un fallo local, y el ojo tampoco
     ve doce niveles sobre 255 hasta que están al lado.

     Queda dicho lo que esto NO arregla: la pantalla sigue enseñando seis cajas y veinte
     controles a la vez, que es un problema de diseño y no de color. Para eso está el flujo
     de dos pasos acordado con Juan (paso 1: tres puertas; paso 2: revisar antes de empezar).
88. **La muestra corta de la autocomprobación NO ve el daño que está EN MEDIO, y dice
    "limpio".** La comprobación decodifica 60 fotogramas con tope de 4 s, y eso está bien
    para el fallo que la motivó —un fichero que sale gris lo hace en TODOS los fotogramas—
    pero es ciega por construcción para un fichero con regiones dañadas a la mitad. Medido
    sobre los cinco clips `_huecos` del rescate real: **cuatro de los cinco daban "el
    resultado abre y decodifica limpio"**, y al decodificarlos enteros uno tenía 77
    fotogramas rotos de 618 y otro **9.084 de 10.014**. La muestra corta sigue siendo la
    correcta por defecto (la larga cuesta minutos en ficheros de GB y una comprobación cara
    acaba desactivada, trampa 69), pero hacía falta poder pedir la completa: es `-check-full`.
    Y de paso: el veredicto decía *"sospecha de referencia equivocada"* incluso cuando no
    había ninguna referencia —al comprobar un fichero suelto— y mandaba a buscar una causa
    inexistente.

89. **Un porcentaje de bytes dañados NO predice cuánto vídeo se pierde, ni de lejos.** Los
    clips `_huecos-Npct` llevan en el nombre el porcentaje de bytes ilegibles, y ese número
    es honesto: medido por densidad de ceros sale 3,0 % / 4,6 % / 12,7 % frente a etiquetas
    de 2 / 3 / 12 %. Pero lo que se pierde al decodificar no se parece:

    | clip | etiqueta | fotogramas buenos | ¿cuadra? |
    |---|---|---|---|
    | c0577 | 3 % | 18.253 de 18.732 (97,4 %) | sí |
    | c0816 (iPhone 8) | 12 % | 541 de 618 (87,5 %) | sí |
    | c1014 (Canon 70D) | 12 % | 12.851 de 14.615 (88 %) | sí |
    | c0937 (Canon 70D) | **3 %** | **1.266 de 11.550 (11 %)** | **NO** |
    | c0973 (Canon 70D) | **2 %** | **930 de 10.014 (9 %)** | **NO** |

    O sea que dos clips con la MISMA etiqueta del 3 % pierden el 2,6 % y el 89 % del vídeo
    respectivamente. **Tres de los cinco se comportan exactamente como dice su etiqueta**,
    así que no es un sesgo general de la medida ni la dispersión de la trampa 79: a c0973 y
    c0937 les pasa **otra cosa**, todavía sin diagnosticar. Lo confirma un segundo método
    independiente: el recorrido de NALs cuadra con el índice en 540 de 618 muestras en el
    iPhone —que coincide con los 541 que decodifican— y solo en 30 de 10.014 en c0973. Y se
    descartó la explicación fácil: los ficheros miden **exactamente** los bytes que declara
    el censo, así que no hay desplazamiento, y la densidad de ceros medida (3,0 / 4,6 /
    12,7 %) coincide con las etiquetas, así que las etiquetas no mienten. La lección para el
    producto: **el nombre del fichero no puede ser el único diagnóstico**, y por eso ahora
    hay un `-check-full` que lo mide de verdad en vez de deducirlo.

---

## 4. Auditoría multi-agente y hardening (2026-07-06)

Se corrió una **auditoría adversarial con múltiples agentes** sobre rsv.cpp (6
revisores en dimensiones distintas + verificación adversarial de cada hallazgo).
17 hallazgos brutos → 14 tras deduplicar → **11 confirmados**, 3 refutados (falsos
positivos correctamente filtrados). **Ninguno en el happy path** — todos se
disparan con entradas malformadas (por eso nunca se vieron en pruebas normales).

4 causas raíz, todas arregladas en `ae5b09a`:
1. **7 hallazgos = parsers de bits HEVC sin límites** → `struct BitReader`
   (bounds-checked) reemplaza readBits/readGolomb en parseH265SpsMini/PpsMini/
   hevcSlicePocLsb. Mata los 7 (OOB heap read con hvcC/SPS/PPS truncado o slices
   ajenos cortos).
2. Tamaño del último frame sin acotar al buffer de 128MB → `size_boundary =
   min(audio_boundary, video_start + to_read)`.
3. Fuga de `hevc_validation_ctx/frame` de libavcodec si `readChar` lanza excepción
   a mitad del walk → `struct AvValidationGuard` RAII.
4. `freezeVideoGap` acumulaba en `int` (overflow con huecos de millones de frames) →
   int64 + clamp INT_MAX; y `fps` dividía por 0 si `stts[0]` tenía delta 0 → guarda.

**Verificación**: `untrunc -selftest` martillea los 3 parsers reales con ~10.700
entradas truncadas/aleatorias (longitud 0..80) → 0 crashes, todas terminan. Suite
de 7 pacientes byte-idéntica. El selftest quedó como test de regresión permanente.

---

### Regla de trabajo: los agentes en paralelo rinden PENSANDO, no editando

Cuando Juan preguntó si varios agentes acelerarían el desarrollo, el límite quedó claro: **el
cuello de botella de este proyecto no es paralelizable.** Casi todo el código propio vive en
un solo fichero (`rsv.cpp`), la compilación produce un solo binario y es serial, y la
verificación final es el ojo y el oído de Juan, que no se paraleliza. Varios agentes editando
el mismo fichero dan conflictos de merge, no velocidad. Y hay un solo árbol de compilación:
dos agentes compilando a la vez corrompen el arnés (trampa 77).

Donde sí rinden es en el trabajo de PENSAR con ficheros **disjuntos**: investigación por
formato (un agente por marca), auditoría adversarial del código (revisores con lentes
distintas más un escéptico independiente que intente **refutar** cada hallazgo antes de
reportarlo) y paneles de diseño. La evidencia es del propio proyecto: la auditoría de este §4
dio 11 hallazgos confirmados y 3 refutados; `DISENO-v0.2.md` salió de 5 investigadores + 3
diseñadores + síntesis; y las dos corridas de agosto (19 + 13 agentes) encontraron un crash
que mataba el proceso y una fuga de descriptores, las dos en código escrito el día anterior.
En cambio el arreglo de `-refs` se hizo en serie, con arnés de regresión, y así debía ser.

**Y el corolario que cuesta más recordar:** un informe de agente es una **afirmación**, no una
prueba. En la tanda de agosto el trabajo corrigió a los agentes tres veces — dieron por
bloqueada una pieza que no lo estaba, presentaron como decisión de producto algo que no
cambiaba ni un nombre, y el único hallazgo que no se pudo reproducir se aceptó por lectura y
quedó anotado como tal. Verifica tú lo que vayas a usar.

---

## 5. Test de medio real — el pendrive de Juan (2026-07-07)

Juan preparó un pendrive REAL (E: "Flash multi", 28.9GB exFAT): formateó → copió
clips Sony → los borró → copió videos nuevos encima (sobrescritura parcial real, NO
solo borrado — importante por el TRIM).

**Antes de imaginar 28,9 GB, se midieron 2 GB.** Sobre el volumen crudo se leyeron los
primeros 2 GB y se miraron dos cosas: **89,1 % de bytes no-cero** (o sea, el medio NO fue
borrado a ceros, al contrario que los originales de Juan) y **6.600 firmas rtmd de Sony**.
Solo con ese doble sí se decidió imaginar el volumen entero, que tardó **317 s**. El criterio
es reutilizable y responde a la pregunta que abre todo rescate: si la sonda sale en ceros, no
hay nada que clonar y te ahorras la imagen completa; si además aparecen firmas del formato que
buscas, la imagen vale la pena. Es la contrapartida barata del caso de origen (79 cáscaras
100 % `0x00`), donde la imagen completa no habría aportado nada.

Se hizo entonces la **imagen cruda** del volumen
(`\\.\E:`, solo lectura, sin admin issue) → `testbed/carving/flashE.img` (28.9GB).

**Censo (`-rsv-scan`)**: 13 grabaciones supervivientes, ~21GB / ~57 min de video.
El pipeline de escaneo VALIDADO sobre sistema de archivos exFAT real. Detectó hasta
huecos internos (sobrescritura parcial) en algunos clips.

**HALLAZGO del test real** (que los sintéticos escondían): la heurística de
continuación usaba ≤600s de gap de timecode, y sobre datos reales fusionaba
grabaciones SEPARADAS (clips 10,11 vs clip4, gaps de 49s/32s = tomas distintas, no
fragmentos). Fix `da236d3`: umbral a 2s (una continuación real = fragmento de una
toma partida, resume en el frame casi exacto siguiente). También se añadió
`-carve-only <i,j>` para recuperar clips específicos sin el maratón completo.

**Carve de validación** (clips 0 y 3): clip 0 = C7418 intacto (912 frames/38s,
idéntico al prístino); clip 3 = grabación real de 6min12s cosida de **373 regiones
no contiguas** (fragmentación exFAT real), sync exacta. Juan verificó el video en
VLC: bien.

---

## 6. La saga del audio (2026-07-07/08) — ✅ RESUELTO Y VERIFICADO POR OÍDO

Juan reportó: clip 3 video bien pero **audio destrozado**. Investigación profunda
(scripts en `testbed/tools/`):

- El audio se coloca en `next_rtmd − tamaño_chunk_referencia` (aritmética relativa
  al siguiente bloque rtmd). Es raw PCM sin marcadores, no se auto-localiza.
- **C7418 (nuestra referencia de TODO el proyecto) es casi-silenciosa** (|s|~1). Por
  eso el audio nunca se probó de verdad — verificábamos video, no audio. El defecto
  estuvo latente desde el día uno.
- Clip 3 es de OTRO modo de grabación (GOP ~7.4MB vs ~12.7MB de C7418) y además
  **genuinamente no tiene audio** (ceros reales z100% donde iría). El walker leía
  `next_rtmd−192KB` que caía sobre la cola del video comprimido → ruido.
- Fix `2cc9c6a`: la heurística anti-ruido (`audioLooksLikePcmS16be`) ahora usa el
  **RATIO |delta|/|amplitud|** como discriminador (PCM real correlacionado <1;
  ruido/video >1.3), no la amplitud (el umbral viejo de 12000 dejaba pasar ruido de
  |s|~2794). Resultado: clip 3 → silencio limpio en vez de ruido. Video intacto.

**TEST PIVOTAL**: se reparó C2490 con **C2490 como su propia referencia**. Juan
escuchó el original y el reparado: **"AMBOS SUENAN BIEN"**.

**CONCLUSIÓN CLAVE** → el motor YA recupera audio correctamente **cuando la
referencia coincide con el modo del clip**. El audio destrozado de clip 3 fue por
usar C7418 (modo distinto) como referencia + clip 3 sin audio propio. **No es un bug
del walker — es un problema de emparejamiento de referencia.**

**Modos detectados en la tarjeta**: modo A (C7418, GOP ~12.68MB, alta tasa,
casi-silencioso) y modo B (C2490/clip3, GOP ~6-7.4MB, baja tasa). Todos declaran
codec `twos` (s16be) oficialmente.

**Bug menor — RESUELTO el 2026-08-02 (trampa 38)**: al reparar C2490, `frames_per_gop` se detectaba como 12 en vez
de 24 real (pero los ratios compensaron y el audio sonó bien — no crítico).

**CIERRE DEFINITIVO (2026-07-08)**: se implementó el auto-emparejamiento (`-refs`, ver
§7) y se carveó **clip 1 del pendrive real** (una grabación borrada de verdad).
Juan verificó por el oído: **"funciona el audio perfecto"**. Matiz importante que esto
reveló: clip 1 resultó ser **modo A** y el emparejador le asignó **C7418** (que es
silencioso) — y aun así el audio salió perfecto. Confirma que **la referencia solo
aporta la GEOMETRÍA del audio** (tamaño y posición del chunk, codec, endianness), NO
su contenido. El "modo" es la estructura del GOP/interleave, no si hay sonido: una
toma modo A puede tener audio fuerte (clip 1) aunque C7418 (también modo A) sea muda.
**Frente del audio: cerrado de punta a punta, verificado sobre datos reales.**

---

## 7. Decisiones pendientes y próximos pasos

**Auto-emparejamiento de referencia — ✅ IMPLEMENTADO** (flag `-refs`):
`-rsv-carve` acepta varias referencias (`-refs a,b,c` además de la posicional), mide
el tamaño de GOP de cada una (`measureFileGopBytes`, mediana del espaciado entre
bloques rtmd = firma del modo), y asigna a cada clip la referencia de GOP más
cercano. La firma del modo (`gop_bytes`) se calcula por clip en el censo
(`RsvClipCandidate.gop_bytes`). Backward-compatible: con una sola referencia se
comporta igual que antes. Verificado: C7418=~12460KB, C2490=~6681KB; clip 3
(~7131KB) elige C2490 correctamente.

**Prueba de oídos de Juan — ✅ HECHA (2026-07-08)**: se carveó clip 1 del pendrive
real (`-carve-only 1 -refs C2490.MP4`); el emparejador le asignó C7418 (modo A) y Juan
confirmó **"funciona el audio perfecto"**. Frente del audio cerrado (ver §6 cierre).
Nota: solo sobrevivieron ~66s de los ~8.4min de timecode de esa grabación (el resto lo
pisaron los videos nuevos = los 2 huecos internos eran grandes) — es lo que físicamente
quedó, correcto.

**Otros frentes del roadmap** — ⚠️ **la lista viva y ordenada está en `PLAN-v0.5.md`**;
esto es solo el estado resumido (ver también PROYECTO.md §9):
- ⬜ **Paso 9: segmentador H.264 sin AUD** — lo siguiente. Cierra la limitación más gorda
  del camino genérico (trampa 59) y explica 4 de los 16 clips no recuperados del rescate
  real. Verificable sin el disco dañado.
- ⬜ Validar H.264 con un clip XAVC S real (toda la videoteca de Juan es HEVC; falta
  que grabe uno en MENU→Formato→XAVC S). *10 min de Juan.*
- ✅ Publicar en GitHub — hecho (repo privado AndrewCis/sony-video-rescue).
- ✅ Salto multi-marca — hecho en v0.2: MPEG-TS con `-ts-*` y genérico con la
  tolerancia sobre el camino clásico (no hizo falta una segunda estrategia de
  navegación: medir antes de construir demostró que el camino clásico ya servía).
- ✅ v0.4 bloque 1 — once arreglos de corrección, todos medidos (commit `2043c08`).
- ⬜ Verificaciones VLC pendientes de Juan: los 2 clips del Nivel A sintético
  (`testbed/carving/image2-frag.bin_..._clip0/1.MP4`).
- ⬜ Re-carvear c888 desde `H:\rescate\datos.img` (su `ftyp` cae en offset no alineado:
  el fichero no empieza ahí — trampa 70).

**Limpieza pendiente**: `testbed/carving/flashE.img` (28.9GB) y `testbed/carving/
flashE-out/` (~2.9GB) y `testbed/audio-test/` ocupan disco; borrar cuando ya no se
necesiten (NO están en git — el .gitignore excluye testbed/carving y testbed/original).

**Dónde está el material del rescate real** (2026-08-16, para no buscarlo a ciegas):
- **`H:`** ("Disco 750") tiene `datos.img`, la clonación de 599 GB. Antes montaba como `E:`.
- **`Z:` ya no existe**: Juan cambió el disco de 300 GB por uno nuevo de 1 TB. **Los 559
  vídeos rescatados (284 GB) están en ese disco desconectado** — no se perdieron.
- **El WD40NPZZ dañado reporta `Predictive Failure`: se queda apagado.** Solo se conecta
  si un paso lo exige Y Juan lo autoriza; ningún paso del bloque 2 lo necesita.
- `casos/rescate-2026-08/` (en git, 5 MB) es el material de regresión que sustituye al
  disco para todo lo que no sea leer bytes nuevos.

---

## 8. Datos de referencia rápidos

- **Archivos sanos de prueba** (NO en git por tamaño, en `testbed/original/`):
  - `C7418.MP4` (512MB) — modo A, casi-silencioso, s16be. La referencia histórica.
  - `C2490.MP4` (134MB) — modo B, audio AUDIBLE, s16be. Clave para probar audio.
  - Están también en las carpetas OneDrive de Juan (ver §Rutas).
- **rtmd**: patrón `00 1c 01 00 [4 var] f0 01 00 10`, cada ~19456 bytes. Timecode en
  bytes 13-17 del paquete.
- **Rutas OneDrive de Juan** (fuentes originales):
  - C7418/C2490 y otros: `<carpeta de originales>\
    Fotos y videos sony\...`
  - C2490 original: `...\2026-07-02\PRIVATE\M4ROOT\CLIP\C2490.MP4`
- **Distribuible**: `dist/` = UntruncGui.exe + untrunc.exe (estático) + DLLs de Qt.
  Acceso directo en el escritorio de Juan: "Untrunc Rescate NUEVO".
- **GUI**: en la subcarpeta `gui/` de este repo. Compila headless con Qt
  6.11 (ver PROYECTO.md §build). OJO: cerrar la GUI antes de copiar el exe a dist.

146. **El paso 1 se añadió DELANTE, sin reescribir la consola.** La pantalla densa de siempre
     son 1.538 líneas de lógica probada, con un banco de 726 filas comprobando el contrato
     con el motor. Llegar al diseño acordado reescribiéndola habría sido tirar lo que
     funciona; en vez de eso entra tal cual como **segunda página de un `QStackedWidget`** y
     el paso 1 es código nuevo y aislado.

     El detalle que hay que saber para no romperlo: `setCentralWidget` **destruye** el central
     anterior, así que hay que sacarlo con `takeCentralWidget()` antes de meterlo en la pila.
     Sin eso, la consola entera se va con él y la aplicación arranca con una página vacía.

     Y una frontera que se respetó a propósito: **la puerta elegida NO elige el modo**. Eso lo
     sigue haciendo la detección automática en cuanto hay fichero. Confundir las dos cosas
     habría devuelto los once modos a la primera pantalla por la puerta de atrás, que es
     justo lo que el diseño venía a quitar.

147. **Un enlace pintado del color del daño, y la hoja de estilo que no lo arreglaba.** El
     «Modo avanzado» del pie salía **rojo**: 248,75,75, medido en el retrato. Qt pinta los
     `<a>` del texto enriquecido con `QPalette::Link`, y en esta paleta Link es el rojo — que
     en todo este programa significa **daño**, en el mapa, en las muescas y en los avisos. Un
     enlace de navegación con el color del daño es exactamente la incoherencia que un sistema
     de color existe para evitar.

     Lo que enseña es el intento fallido: `QLabel a { color: ... }` **no hace nada**. Qt no
     soporta selectores de descendiente sobre el HTML interno de un `QLabel`, así que la regla
     se acepta sin una queja y el enlace sigue rojo. El color hay que escribirlo en el propio
     `<a style="color:...">`.

     Es la misma familia que la trampa 145 —una hoja de estilo y una paleta compitiendo, y
     ganando la que no se esperaba— y se cazó igual: **midiendo el píxel**, no mirándolo.

148. **Tres vueltas al mismo hueco, y ninguna era la buena hasta la tercera.** Las tres
     puertas del paso 1 pasaron por tres repartos de alto antes de quedarse quietas:

     - **Estiramiento suelto** → tres cajas de 600 px con el texto arriba, el botón abajo y
       medio metro de nada en medio. Peor que la pantalla densa que venían a sustituir.
     - **Techo fijo de 320 px** → el problema al revés: el vacío se mudó debajo de la banda,
       cuatro dedos de socavón en una ventana grande.
     - **Reparto proporcional 3:1** → mejor, pero seguían quedando 250 px muertos *dentro* de
       cada caja, porque un `addStretch` interno empujaba el botón al fondo.

     Lo que funcionó fue quitar ese estiramiento interno: **las cajas miden lo que mide su
     contenido**, y siguen alineadas porque en una fila horizontal Qt las iguala a la más
     alta. El sobrante se va al final, donde no parte nada en dos.

     La forma general, que ya se pagó otras veces en este proyecto: **un hueco que molesta no
     se arregla moviéndolo de sitio.** Hay que preguntarse qué debería determinar ese tamaño
     — aquí, el contenido — en vez de repartir píxeles a ojo.

149. **El banco de la pantalla nueva encontró su primer fallo en la primera pasada.** La
     etiqueta de «lo último» arrancaba **visible con texto vacío**: el constructor nunca la
     escondía, solo lo hacía `ponUltimoTrabajo()` cuando se le pasaba algo. El layout le
     reservaba sitio, y quedaba un hueco que nadie entiende justo la primera vez que alguien
     abre el programa — que es exactamente cuando no hay nada que enseñar ahí.

     No se ve en un retrato, porque un hueco vacío en una pantalla oscura no se distingue de
     un margen. Se ve preguntándole al widget si está visible, y por eso ese banco existe.

150. **«No se ve como los ejemplos que me mostraste» — porque faltaban los iconos.** Juan
     abrió el paso 1 recién construido y lo dijo en una frase. Tenía razón, y la diferencia
     más gorda era la más tonta: **el boceto tenía tres iconos y el código no tenía ninguno**.

     Lo humillante es que el comentario del propio fichero decía *«el icono se dibuja a mano
     en un QLabel con un pixmap…»* y explicaba muy bien por qué no se usaban emoji. Ese
     comentario describía una intención que nunca llegó a código, y como el resto de la
     pantalla estaba montado, nada avisaba: compilaba, el banco pasaba, el retrato salía
     limpio. Solo faltaba lo que se ve.

     La regla que queda: **un comentario que describe lo que el código hace es documentación;
     uno que describe lo que uno pensaba hacer es una mentira esperando a que alguien la
     lea.** Si se explica una decisión de dibujo, tiene que haber dibujo.

     Y comparar boceto contra implementación a ojo no bastaba. Lo que lo dejó claro fue
     contar: `grep -c "<svg"` en el boceto daba **3**, y en el código, **0**.

151. **Una jerarquía de color escrita en números absolutos se invierte al cambiar de piel.**
     La caja destacada del paso 1 lleva un borde más marcado que las otras dos. Se copiaron
     del boceto las luminosidades tal cual —L=0,42 la destacada, L=0,26 el resto— y en la
     piel oscura quedaba perfecto.

     En la clara quedaba **al revés**: sobre papel blanco, 0,26 es más oscuro que 0,42, así
     que las cajas normales gritaban más que la destacada. La jerarquía invertida, y solo
     visible poniendo los dos retratos uno al lado del otro.

     **«Más fuerte» no es un número: es una dirección — alejarse del papel.** En la piel
     oscura eso significa subir de luminosidad; en la clara, bajarla. Medido después de
     arreglarlo, como distancia al fondo: claro 130 contra 56, oscuro 70 contra 29.

     Ahora lo vigila el retrato, que es el único banco capaz de verlo. Y de paso, ese aserto
     nuevo dio **dos falsos positivos seguidos** antes de funcionar: buscando los bordes en
     una fila, las dos primeras versiones acababan midiendo el borde izquierdo *y el derecho
     de la misma caja*. Dos medidas del mismo borde salen iguales, claro, y el banco cantaba
     «invertida» siempre — un fallo que parecía del programa y era del que lo medía. Los
     bordes salen en pares: hay que tomar el primero y el **tercero**.

152. **Una puerta de ida sin puerta de vuelta.** El paso 1 se construyó con su salida hacia la
     consola y `vuelveAEntrada()` quedó escrita **sin llamarla desde ningún sitio**: una
     función muerta que se suponía que era la única forma de regresar. Se entraba al modo
     avanzado y ya no se salía. Juan lo dijo usándolo: *«no hay forma obvia de acceder al modo
     fácil desde el modo avanzado»*.

     Lo que enseña no es el olvido, sino **por qué ninguno de los diez bancos podía cazarlo**:
     todos comprueban que las cosas PASAN. Que se pueda pulsar, que emita, que cambie el
     estado. Aquí el fallo era que algo **no pasaba nunca**, y una ausencia no aparece leyendo
     asertos verdes — hay que ir a buscarla.

     El banco nuevo (`test_navegacion`) es el primero que afirma un CAMINO COMPLETO en vez de
     un paso suelto: entra, vuelve, y lo repite tres veces. Esa última parte tampoco es
     adorno: un camino que solo funciona la primera vez es peor que uno que no funciona,
     porque se aprende y luego falla.

     Y la salida se puso en dos sitios —un botón a la vista y una entrada de menú con atajo—
     porque **una sola forma de volver es una forma de perderse**: quien no ve el botón lo
     busca en el menú, y viceversa.

153. **«isVisible()» no es «se ve», y esta fue la tercera vez.** Se añadió el botón de volver
     (trampa 152), el banco confirmó que existía y estaba visible, se dio por arreglado — y
     **Juan repitió la misma queja, palabra por palabra**. Esa repetición es el dato: cuando
     alguien vuelve a decir lo mismo después de un arreglo, el arreglo no era el arreglo.

     Medido al retratar la consola por primera vez: **contraste 115** en la piel oscura y 137
     en la clara, sobre un fondo donde el texto normal de esa ventana ronda **230**. La mitad.
     Un `QPushButton` plano, en gris tenue y sin borde, en una pantalla donde todo lo demás
     son cajas con marco y botones con relieve — no se leía como algo pulsable, aunque lo
     fuera. Con marco y color de texto principal: 226 y 231.

     Lo que hay detrás y merece quedar como regla: **la consola nunca se había fotografiado**.
     `piel_shot` retrata la primera pantalla, y durante todo el rediseño nadie miró la
     segunda. Un banco que mira una pantalla de dos no cubre la mitad de la aplicación, y esa
     mitad es donde se trabaja.

     Ahora hay `shot_consola`, que no pregunta si el botón está: **mide el píxel** y falla por
     debajo de 120 de contraste. Es la misma medicina de la trampa 119 (las casillas
     invisibles) y de la 147 (el enlace del color del daño), aplicada al tercer sitio donde
     el mismo error volvió a caber.

154. **Una captura de pantalla del usuario valió más que tres rondas de medir.** Tres veces
     seguidas Juan dijo que la pantalla no se parecía al boceto; tres veces ajusté a ciegas y
     tres veces seguía sin parecerse. El motivo es concreto y hay que tenerlo presente: el
     retrato corre **sin fuentes instaladas** —sale texto de reemplazo— y con una ventana más
     alta que la real. No podía juzgar tipografía, ajuste de línea ni reparto vertical.

     Su captura enseñó el fallo en cinco segundos: **todo el contenido en el tercio superior
     y 350 px de nada debajo**. Y era culpa de un arreglo mío. Dos rondas antes había quitado
     el crecimiento de las cajas porque en el retrato veía vacío dentro de cada una — leí mal
     la evidencia: ese vacío venía del estiramiento INTERNO, no del externo, y el boceto
     lleva **los dos** (`flex-grow: 1` en la fila y otro dentro de cada caja). Restaurado, el
     contenido llega al 94 % del alto en vez del 45 %.

     La regla: **cuando el usuario repite la misma queja después de un arreglo, deja de
     ajustar y consigue su evidencia.** Pedirle una captura antes habría ahorrado tres
     rondas; se la pedí a la cuarta.

155. **Se salía por «Modo avanzado» y se volvía por «Volver al inicio».** Dos nombres para la
     misma puerta. Juan dijo *«no veo el botón para salir al modo fácil»* **con el botón
     delante, bien visible y con contraste 226** — porque buscaba la palabra que le habían
     dado al entrar, y esa palabra no estaba en ningún sitio de la pantalla.

     Es el tercer intento sobre el mismo problema, y cada uno atacó una capa distinta: primero
     faltaba el botón (152), luego no se veía (153), y al final no se **llamaba** como lo que
     hacía. **Un control se busca por su nombre antes que por su sitio o su contraste**, y si
     la ida se llama X, la vuelta se llama X.

     El banco lo comprueba ahora explícitamente —que el texto del botón contenga la misma
     palabra que la ida— y el botón lleva `objectName` para que renombrarlo no vuelva a
     romper tres asertos que en realidad no dependen del texto.

156. **El modo claro estaba roto, y solo si cambiabas de tema con la ventana abierta.** Juan
     mandó una captura: los tres iconos casi blancos sobre blanco, los botones secundarios
     ilegibles, «Modo avanzado» invisible. La pantalla de entrada llevaba **dos horas de
     retratos en verde** en las dos pieles.

     Y las dos cosas eran ciertas a la vez, porque los retratos construían la ventana con la
     piel **ya puesta**. El fallo solo aparece **cambiando de piel en caliente**: los colores
     de esa pantalla no salen de la paleta, son hojas de estilo con valores literales y un
     pixmap dibujado a mano, todo fijado **en el constructor**. Al cambiar de tema el fondo sí
     cambiaba —ese lo pinta `paintEvent` pidiendo la piel actual, que fue el arreglo de la
     trampa 120— y todo lo demás se quedaba con los colores viejos.

     Un `update()` no arregla esto: no hay nada que recalcular, los colores ya están escritos
     en las hojas de estilo. Se **reconstruye la pantalla entera**, y eso es deliberado:
     repasar widget por widget deja el mismo fallo esperando en el primer widget que alguien
     añada mañana. La pantalla se crea en milisegundos; olvidarse de uno cuesta otra ronda.

     Lo que enseña sobre los bancos: **un banco que solo prueba estados iniciales no ve las
     transiciones**. Los dos retratos cubrían «abrir en oscuro» y «abrir en claro», y el hueco
     entre ellos era todo lo interesante. Ahora `shot_consola` cambia de piel a mitad y mide
     el icono: contraste 241 sobre papel 252, donde antes desaparecía.

157. **Once modos escondidos detrás de tres botones.** La pantalla de entrada se construyó
     para que la primera impresión no fuera *«seis cajas y veinte controles»*, y lo consiguió:
     tres puertas, una banda de compatibilidad, un botón por puerta. Lo que nadie miró es que
     **las tres puertas hacían lo mismo**. Elegías el material, se abría el diálogo de
     fichero, y el modo lo ponía siempre la detección automática — que solo sabe **reparar**.

     Los otros diez modos del motor seguían existiendo, y la única forma de llegar a ellos era
     saltar al modo avanzado y buscarlos en un desplegable de once líneas. O sea: la pantalla
     que existía para no enseñar el desplegable te obligaba a ir al desplegable.

     **Ningún banco podía cazarlo, y la razón merece quedar escrita.** El banco comprobaba
     *«cada puerta avisa de la suya»* — que las tres emitieran valores distintos. Era cierto y
     era inútil: las tres emitían un valor distinto y las tres acababan en el mismo sitio. Un
     aserto puede ser verdadero, pasar siempre, y no estar midiendo nada que importe. Lo que
     faltaba era una afirmación sobre **cobertura**: que los once modos del motor sean
     alcanzables desde la pantalla. Ahora está, y es la comprobación que sobrevivirá a los
     rediseños que vengan.

     La cura fue de diseño, no de código: cada puerta lleva **dentro** lo que se puede hacer
     con ese material (4 · 3 · 5, con `Reparar` en dos puertas porque es el mismo modo con dos
     entradas), la puerta abierta enseña su lista, y la primera de cada lista va marcada — así
     la puerta sigue funcionando de un clic para quien no quiera leer nada.

158. **`deleteLater()` no saca el widget del árbol, y eso se ve.** La fila de puertas se
     reconstruye entera cada vez que cambia algo — la piel, la puerta abierta, la opción
     marcada — porque guardar colores en el constructor fue lo que rompió el modo claro
     (trampa 156). Las tarjetas viejas se tiraban con `deleteLater()`, que es lo correcto
     cuando la reconstrucción se dispara **desde el filtro de eventos de una de esas mismas
     tarjetas**: borrarla ahí a secas es destruir el suelo que se está pisando.

     Pero `deleteLater()` solo programa la destrucción. Hasta que ocurra —y **no ocurre en un
     `processEvents()` normal**; `QEvent::DeferredDelete` se procesa al salir del bucle de
     eventos— el widget sigue **vivo, visible y colgando del padre**: pintado en su última
     posición encima de la fila nueva, y contado por cualquiera que recorra los hijos. Tres
     juegos de tarjetas podían coexistir: el del constructor, el de abrir puerta y el de
     elegir opción.

     Lo cazó el banco de navegación contando botones tras un cambio de piel: la forma dice que
     hay **uno** y había más. La cura es separar las dos cosas que `deleteLater()` mezcla:
     `hide()` + `setParent(nullptr)` lo sacan del árbol **ahora**, y `deleteLater()` sigue
     encargándose de liberarlo cuando sea seguro.

     Lo mismo pasaba un nivel más arriba con la pantalla entera: `QStackedWidget::removeWidget`
     la saca de la **pila** pero la deja colgando de la ventana, así que
     `findChild<PantallaEntrada*>()` devolvía la **vieja** — es la primera de la lista de
     hijos. Y ahí el banco se estaba engañando solo: comprobaba que la pantalla nueva
     conservaba la puerta abierta, leyendo la vieja, que trivialmente la tenía. Dos asertos en
     verde que nunca habían mirado el objeto del que hablaban. Ahora el banco exige primero
     que **haya una sola** pantalla de entrada y que el puntero sea **distinto** del de antes.

159. **El punto de «● Listo» era invisible en el modo claro: 255 contra un papel de 252.**
     Llevaba el token `sano` —el gris de *«leído bien»* del mapa del daño— aclarado un 150 %.
     Dos errores encima del mismo color: `sano` está especificado en `DISENO-APARIENCIA.md`
     como **fondo, nunca protagonista**, y aclararlo lo empujaba justo al blanco del papel.

     **Ningún banco podía verlo, y ese es el hallazgo.** El retrato *offscreen* de Qt sale
     **sin fuentes** —todo el texto son cuadraditos— así que sirve para juzgar la estructura y
     no sirve para nada que dependa de pintar un glifo. El punto es un carácter. Apareció al
     sacar el retrato con la plataforma real, que hasta ahora no se hacía porque abre ventanas.

     La cura no fue buscar un verde mejor: **en esta paleta el rojo es el único acento**, así
     que «bien» no tiene color propio — lo dice la palabra, no el punto, y el punto solo tiene
     que verse. Ahora usa `tenue`, el gris del texto secundario: se despega del papel 127 en la
     piel oscura y 147 en la clara, contra los 3 de antes.

     Y el banco que faltaba mide **las dos pieles**, no una. Comprobado que puede fallar:
     devolviendo el color viejo, la piel oscura seguía en verde (84) y solo caía la clara (3)
     — que es exactamente la forma del fallo. Es la cuarta vez en esta pantalla que
     `isVisible()` no es «se ve» (trampas 119, 147, 153), y la primera en que la prueba es una
     **medida** en las dos pieles en vez de una presencia.
