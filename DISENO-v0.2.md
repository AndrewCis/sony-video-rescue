> Documento generado por un workflow multi-agente (5 investigadores + 3 disenadores + sintesis, 2026-07-07).
> Es un PLAN DE DISENO; abajo el detalle. Progreso de implementacion:
>
> ⚠️ **Los numeros de linea `rsv.cpp:NNN` de las secciones de DISENO son del estado de
> 2026-07-08** (~2.300 lineas; hoy el fichero pasa de 3.100 y las funciones se movieron).
> Valen como mapa conceptual, no como referencia exacta: busca la funcion por nombre.
> Igual: la Fase 3 planeaba `saveCameraProfile`/`-rsv-learn` con perfiles JSON — la
> implementacion real (2026-08-02) descarto el JSON tras medir y el perfil es un MP4
> corto (`-profile-save`); y `src/rsv_nav.h`/`FormatNavigator` nunca se creo porque
> medir demostro que el camino clasico ya servia para el MP4 generico.
>
> **PROGRESO v0.2 (2026-07-08):** arrancó MPEG-TS (Fase 1) por ser el de mejor retorno
> (no requiere la Fase 0 de abstraccion — es un driver paralelo). HECHO:
> - **Paso 1.0** (banco de pruebas): `testbed/ts/make-ts-patients.ps1` remuxea clips
>   Sony a `.TS` 188 (video HEVC copy + audio AAC) y crea pacientes danados. Usa el
>   ffmpeg 8.1 de `C:\msys64\mingw64\bin` (build completo, CON encoders aac/ac3).
> - **Paso 1.1** (deteccion + PAT/PMT): `src/rsv_ts.cpp`/`.h` con `detectTsPacketSize()`
>   (autocorrelacion de sync 0x47, strides 188/192/204) y `parseTsProgram()` (PAT->PMT
>   -> PIDs de video/audio + stream_type). Flag `-ts-probe <file>`. Verificado: detecta
>   reticula 188, video PID 0x100 (HEVC, type 0x24), audio PID 0x101 (AAC, type 0x0f);
>   rechaza MP4s. Modulo AISLADO (no toca repairRsvBen) → suite de regresion byte-identica.
> - **Pasos 1.2-1.3** (demux PES->ES + indice): `demuxTsVideo()` reensambla los PES del
>   PID de video en un ES Annex-B contiguo (el "mdat sintetico") con indice de muestras
>   `{off,size,pts,dts,keyframe}`, capturando VPS/SPS/PPS **in-band** (ventaja de TS: no
>   hace falta un moov de referencia para los parametros). Helpers: `readTimestamp()`
>   (33 bits con bits de marca), `scanAnnexB()` (keyframe por IRAP/IDR + param sets),
>   `packetHasRandomAccess()`, seguimiento de `continuity_counter`. Flag `-ts-demux`.
>   **VERIFICACION FUERTE**: sobre C2490_clean.ts el ES resultante es **byte-identico al
>   de ffmpeg** (mismo SHA1 19f36491...), 432/432 frames, 18/18 keyframes. Sobre
>   C7418_clean.ts: 912 frames / 38 keyframes (= el original). Sobre danados: TP1_zeros
>   detecta 22.311 paquetes sin sync + 1 salto de continuidad y recupera 415/432 frames;
>   TP2_trunc (60%) da 259 frames proporcionales, sin errores espurios.
>
> - **Endurecimiento del modulo TS** (auditoria adversarial multi-agente, 38 agentes:
>   34 hallazgos brutos -> 15 confirmados, 19 refutados). Los 15 arreglados:
>   - **PAT/PMT con reintento + CRC-32** (el hallazgo grave): antes se usaba SOLO la
>     primera copia de la PMT y se hacia `break` incondicional, asi que un unico byte
>     danado en esa copia abortaba TODA la recuperacion — tirando por la borda la mayor
>     ventaja del TS, que repite las tablas cada ~100 ms. Ahora se descarta cualquier
>     seccion con CRC malo o longitudes incoherentes y se sigue buscando copias.
>     **Contrafactual verificado**: con el paciente TP3 (primera PMT rota) el codigo
>     anterior devuelve "no se encontro PID de video" y 0 frames; el corregido recupera
>     **432/432**.
>   - **Topes de memoria**: `pes` (64 MB) y `samples` (8 M) tenian crecimiento ilimitado
>     con entrada danada/hostil (un PID de video sin PUSI de cierre en una imagen de
>     decenas de GB agotaba la RAM); tambien se elimino la truncacion silenciosa a 32
>     bits del tamano de muestra.
>   - **Duplicados legales**: los paquetes repetidos con el mismo `continuity_counter`
>     (permitidos por ISO 13818-1) se contaban como error Y se reinyectaban, duplicando
>     bytes en el ES. Ahora se saltan.
>   - **Deteccion de reticula**: antes exigia 95% de sync en una ventana fija y solo
>     probaba las fases 0 y 4; ahora puntua por racha de syncs consecutivos y prueba
>     todas las fases (necesario para fragmentos carveados que empiezan a mitad de
>     paquete).
>   - **Cabecera PES**: validacion de `stream_id`, marca '10' y bits de marca de
>     PTS/DTS; manejo de la cabecera que se prolonga al siguiente paquete (antes su
>     stuffing acababa dentro del ES como si fuera video); paquetes scrambled y con
>     `transport_error_indicator` se descartan.
>   - **Aritmetica y E/S**: `pos0` mezclaba offset relativo y absoluto (rompia
>     `range_start != 0`, critico para el carving) y podia producir una resta negativa
>     convertida a `size_t`; los fallos de escritura del ES (disco lleno) se ignoraban.
>   - **Re-verificado tras los arreglos**: el ES sigue siendo **byte-identico al de
>     ffmpeg** (mismo SHA1), 432/432 frames; TP1_zeros 415, TP2_trunc 259, TP3 432;
>     `-selftest` OK; suite Sony byte-identica.
>
> - **Paso 1.4 HECHO — primer MP4 reproducible desde un TS** (`Mp4::repairTs`, flag
>   `-ts-repair <ok.mp4> <file.ts>`). Reusa toda la maquinaria de escritura: se demuxea
>   con `length_prefixed=true` (NALs con prefijo de 4 bytes, formato HVCC — el Annex-B
>   NO vale como mdat de hvc1), se monta el ES como `current_mdat_` (mismo patron que
>   el RSV) y se rellenan `sizes_/times_/keyframes_/chunks_/forced_comp_offs_` con el
>   indice del demuxer. La referencia solo aporta la PLANTILLA (stsd/hvcC, timescale);
>   los TIEMPOS salen del TS: stts = deltas de DTS reescalados 90 kHz -> timescale de
>   la referencia (acumulativo, sin deriva) y ctts = PTS-DTS. `constant_duration_ = -1`
>   obligatorio (trampa 1 de BITACORA).
>   **VERIFICADO**: MP4 de 432 muestras / 18 keyframes / 18.018 s, HEVC 3840x2160
>   @23.976; decodifica sin un solo error; y **los 432 frames decodifican identicos
>   pixel a pixel** al TS de origen (framemd5 sobre los ES crudos — comparar
>   contenedor contra contenedor NO es valido: el propio remux de ffmpeg tambien
>   "difiere", control hecho). Sobre danados: TP3 (PMT rota) 432 frames y decodifica
>   limpio; TP2 (truncado) 259 frames limpio; TP1 (4 MB en ceros) produce MP4 y
>   **conserva la duracion completa** (18.018 s con 415 frames: el frame anterior al
>   hueco se alarga solo, la filosofia de freeze emerge de usar los DTS reales) pero
>   deja errores de referencia alrededor del dano -> es justo lo que toca resolver en
>   el Paso 1.6.
>   LIMITACIONES conocidas: solo VIDEO (el audio es el paso 1.5); deja un `.es.tmp`
>   junto a la salida (es el mdat que lee `saveVideo`; no se puede borrar mientras el
>   `FileRead` siga abierto).
>
> - **Paso 1.6 HECHO — tolerancia a danos con la misma honestidad que el camino Sony.**
>   El demuxer marca `DemuxedSample.damaged` cuando hay perdida de sync, salto de
>   `continuity_counter`, `transport_error_indicator`, paquete scrambled o cabecera PES
>   anomala; el dano contamina el PES en curso **y el siguiente** (los bytes perdidos
>   pueden cruzar la frontera). `repairTs` descarta desde la muestra danada **hasta el
>   siguiente IRAP sano** (las intermedias lo referencian y decodificarian basura) y
>   calcula los tiempos SOBRE LAS MUESTRAS CONSERVADAS: el hueco se convierte solo en
>   duracion extra de la muestra previa = **freeze**, sin rellenar nada. `-rsv-nofill`
>   desactiva el descarte para comparaciones A/B.
>   **VERIFICADO**: TP1 (4 MB en ceros) pasa de *errores de referencia* ("Could not
>   find ref with POC", "First slice in a frame missing") a **decodificar LIMPIO**:
>   2 muestras danadas -> 7 descartadas, 1.001 s congelados, y la duracion se mantiene
>   en 18.018 s (= la del original intacto). Los 4 pacientes TS decodifican limpio y
>   los archivos sanos no pierden ni una muestra (cero falsos positivos).
>
> - **Paso 1.5 HECHO — audio AAC muxado desde el TS.** El MP4 ya no sale mudo.
>   `demuxTsAudioAac()` extrae el PID de audio, parte el ES en frames ADTS, **quita las
>   cabeceras ADTS** (un track mp4a exige AAC crudo) y anexa los frames al MISMO
>   fichero ES que el video (un MP4 tiene un solo mdat: ambas pistas apuntan a el).
>   Como la referencia Sony trae PCM `twos` y NO sirve de plantilla, se **fabrica** la
>   entrada stsd completa: `buildMp4aStsd()` construye mp4a + esds con el
>   AudioSpecificConfig (objectType/freqIndex/channels) derivado de la cabecera ADTS.
>   Duraciones: 1024 muestras por frame AAC, reescaladas si la escala de la referencia
>   difiere del sample rate.
>   **VERIFICADO**: 846 frames, 48 kHz, estereo; **el audio decodificado es
>   byte-identico al del TS de origen** (mismo SHA1 sobre el PCM crudo); video+audio
>   decodifican limpio en los 4 pacientes; el desfase A/V inicial se mide y se informa.
>   **TRAMPA (costo un bug real)**: el ES crece al anexar el audio, asi que el demux de
>   audio debe correr ANTES de montar el `mdat` — `FileRead::length()` cachea el tamano
>   al abrir, y montarlo primero dejaba el audio FUERA del mdat (la pista existia pero
>   decodificaba 0 bytes).
>   PENDIENTE del audio: solo AAC (stream_type 0x0f/0x11); AC-3 y LPCM de BD (comunes
>   en AVCHD real) se detectan y se informan, pero aun no se muxan — necesitan sus
>   propias cajas `dac3`/`lpcm`.
>
> - **Paso 1.7 HECHO — carving de imagenes con TS. FASE 1 COMPLETA.**
>   `tsScanImage()` (flag `-ts-scan`) censa las islas donde la reticula 0x47 se
>   mantiene (la baliza del TS, mas densa que el rtmd de Sony), lee PAT/PMT y el rango
>   de PTS de cada isla, y las agrupa en grabaciones. `-ts-carve <ok.mp4> <imagen>`
>   reconstruye cada grabacion (comparte el driver de cadenas con el carving Sony y
>   acepta `-carve-only`). Escribe `<imagen>.tsmap.json`.
>   Piezas nuevas en el demuxer, ambas necesarias para que el carving sirva de algo:
>   **(a) RE-ENGANCHE**: tras perder el sync se re-detecta la reticula mas adelante
>   (la fase del siguiente fragmento es distinta); sin esto una grabacion fragmentada
>   solo rendia su PRIMER fragmento. **(b) RECHAZO DE INTRUSOS POR PTS**: tras
>   re-enganchar se salta hasta un PES cuyo PTS continue esta grabacion — en una imagen
>   hay otras grabaciones intercaladas CON LOS MISMOS PIDs, y sin esto sus frames se
>   colaban. Es el equivalente TS del rechazo por timecode del camino Sony.
>   **VERIFICADO** con `testbed/ts/make-ts-image.ps1` (imagen de 158 MB: grabacion A en
>   2 fragmentos NO contiguos + grabacion B intercalada + relleno): el censo identifica
>   exactamente 2 grabaciones (A con 2 fragmentos, B con 1) y el carve produce A =
>   13.05 s video / 12.35 s audio (sus dos fragmentos cosidos) y B = 5.0 s / 4.9 s,
>   ambas decodificando limpio en video Y audio.
>   **TRAMPAS que costaron bugs reales**: (1) `grid.sync_off` es RELATIVO al buffer de
>   deteccion, que empieza en `range_start` — tratarlo como absoluto desalineaba todo
>   el barrido y rompia cualquier carving con `range_start != 0`; (2) disparar un
>   re-enganche al rechazar un intruso reinicia la busqueda en el MISMO sitio = bucle
>   infinito (se cuelga); lo correcto es seguir caminando la reticula saltando
>   paquetes, que ademas es mas barato; (3) el rango de carving debe ser la EXTENSION
>   PROPIA de la grabacion (sus islas), no "hasta que empiece la siguiente": estirarlo
>   hace que una absorba fragmentos de otra.
>
> **FASE 1 (MPEG-TS) COMPLETA.**
>
> ---
>
> **FASE 2 — ISO-BMFF GENERICO: primer incremento hecho (2026-08).**
> **MEDIR ANTES DE CONSTRUIR cambio el plan.** El diseno asumia que habia que escribir
> un `GenericNalNavigator` desde cero. Se midio primero, con un banco generico nuevo
> (`testbed/make-generic-patients.ps1`: los clips remuxeados a MP4 "de camara
> cualquiera" — HEVC + AAC, sin rtmd ni PCM, la estructura de un iPhone/GoPro/Canon/
> DJI) y el resultado fue:
> - **el camino CLASICO de untrunc ya reconstruye bien el MP4 generico**: GP1 (moov
>   destruido) recupera el **100%** (432 frames + audio); GP3 (truncado) da los 259
>   frames proporcionales. Lo que se habia medido antes como "camino clasico debil"
>   era especifico de los ficheros SONY (su PCM `twos` + interleave rtmd lo confunden:
>   ahi daba 72 frames de 912).
> - **el hueco real es el dano A MITAD de fichero**: GP2 (4 MB de ceros) se quedaba en
>   216/432 frames. Con la opcion ya existente `-s` sube a 417/432, **pero** la salida
>   arrastra frames de basura alrededor del agujero (`PPS changed between slices`,
>   `Could not find ref with POC`) y la duracion encoge (17.39 s de 18.02 s).
>
> Es decir: no habia que reescribir el walker, sino **llevarle las capas de tolerancia**
> que ya tenia el camino Sony. Eso es `Mp4::applyVideoTolerance()` (flag `-tolerant`,
> apagado por defecto): valida cada muestra reconstruida con `analyzeHevcSample` /
> `analyzeAvcSample` + POC, descarta desde la danada hasta el siguiente keyframe sano,
> reconstruye `sizes_/times_/keyframes_/chunks_` conservando la duracion total
> (freeze), filtra el `ctts` en paralelo para no romper el orden de los B-frames, y
> emite un `.report.json`.
> **VERIFICADO** en GP2: sin la pasada, 417 frames **con errores de decodificacion**;
> con `-s -tolerant`, 408 frames que **decodifican LIMPIO**, duracion **17.392 s
> identica** a la de antes de la pasada (linea de tiempo intacta, audio alineado en
> 17.408 s). En GP1 y GP3 (sin dano interno) no marca **ninguna** muestra: cero falsos
> positivos. Suite Sony byte-identica (`-tolerant` no altera el camino por defecto).
>
> **TRAMPAS que costaron bugs reales (BITACORA 23-25):** (1) el camino clasico deja
> `times_` VACIO — es `fixTimes()` quien lo puebla desde la referencia, asi que la
> pasada debe correr DESPUES de `fixTimes()` (antes, el respaldo asumia 25 fps y la
> duracion salia mal); (2) durante la reparacion los offsets de chunk son RELATIVOS al
> contenido del mdat, no absolutos como en el camino Sony (donde coinciden porque el
> mdat se monta con `contentStart()==0`); (3) hay que preservar `already_excluded_` al
> reconstruir los chunks o, con `-s`, los offsets del fichero final apuntan a bytes
> equivocados (`Invalid NAL unit size`).
> **Matiz importante de (2) y (3)**, que costo un bug en el incremento 2: durante la
> reparacion `off_` ya es la posicion en la FUENTE (por eso `getFragment(off_, size)`
> lee bien), y `already_excluded_` NO se suma — se RESTA al final, en
> `saveChunkOffsets` (`c.off_ -= c.already_excluded_`, `track.cpp:882`), para pasar a
> las coordenadas del mdat de salida. Sumarlo al calcular la cobertura conto el salto
> dos veces: 8.325.096 bytes de hueco en vez de los 4.162.548 reales.
>
> **INCREMENTO 2 — huecos de la linea de tiempo + validacion por decodificador.**
> Se midio primero, otra vez, y el diagnostico cambio el diseno: el audio generico NO
> quedaba con ruido (decodifica sin un solo error) sino con un **hueco**. Cuentas de
> GP2 frente al original: video 432 -> 408 frames (-0.626 s), audio 846 -> 816
> (-0.640 s). O sea que las dos pistas pierden **casi lo mismo** y el desfase por
> agujero es de solo ~14 ms; el problema de verdad es que el tiempo destruido
> **desaparece del clip** y ese error se ACUMULA agujero a agujero, cada pista con su
> propio ritmo. Rellenar solo el audio habria sido tratar el sintoma.
>
> Lo correcto es `Mp4::restoreTimelineHoles()`: detecta las zonas del mdat que
> **ninguna pista** reclamo (cobertura de bytes), estima su duracion con el **ritmo
> local de consumo del fichero** (bytes por tick medidos justo antes del hueco, con el
> entrelazado dentro) y congela **esa misma cantidad en todas las pistas**. La clave
> del diseno: que la estimacion sea aproximada NO rompe el sync, porque el error es
> comun a todas las pistas; solo mueve la duracion total.
> **VERIFICADO** en GP2: hueco de 4.162.548 bytes -> 0.674 s estimados; la duracion
> pasa de 17.39 s (3.5% corta) a **18.07 s** frente a los 18.018 s del original — un
> 0.27% de error — y el salto cae en **t=8.95 s en las DOS pistas** (video y audio),
> que es la garantia de sincronia. GP1 y GP3 no detectan ningun hueco: cero falsos
> positivos. Limitacion honesta: una pista **PCM** no se congela (una muestra dura
> 1/48000 s, estirarla daria un chasquido de continua en vez de silencio); queda
> anotada en el `.report.json` y avisada por consola.
>
> Y `-tolerant-deep`: las comprobaciones estructurales (cabeceras, POC, cola) dejan
> pasar una muestra con la carga util rota pero las cabeceras intactas. Ahora se
> **decodifica de verdad**, GOP a GOP, con `AV_EF_EXPLODE`. Decodificar un 4K de una
> hora entero es caro, asi que por defecto solo se validan los GOPs que TOCAN el dano
> (los que contienen una muestra sospechosa, los que cruzan un hueco, y el vecino
> inmediato de ambos); `-tolerant-deep` los valida todos.
> **VERIFICADO**: en GP2 la via acotada valida 3 GOPs y rechaza 1; con `-tolerant-deep`
> valida 17 y rechaza **el mismo**, con salida identica. En GP1 (18 GOPs) y GP3 (11)
> rechaza **0**: cero falsos positivos tambien decodificando todo. Coste: ~55 s para
> 18 s de HEVC 4K en modo profundo, frente a segundos en el acotado.
>
> **INCREMENTO 3 — carving de MP4 genericos en imagenes de disco** (`-mp4-scan`,
> `-mp4-carve`, modulo nuevo `src/mp4carve.cpp`). El equivalente generico de
> `-rsv-scan`/`-rsv-carve`: encuentra ficheros MP4/MOV sueltos dentro de una imagen
> cruda (tarjeta formateada, disco con ficheros borrados) sin necesitar tabla de
> ficheros.
>
> Dos decisiones vinieron de medir, no de la teoria:
> 1. **No basta con buscar `ftyp`.** La averia mas comun es que el primer cluster se
>    reutilice y se lleve la cabecera por delante; entonces lo unico que queda es el
>    `mdat`. Se buscan las tres balizas (`ftyp`, `mdat`, `moov`) y un candidato puede
>    arrancar tambien en un `mdat` huerfano.
> 2. **Hay que barrer byte a byte, no cada 512.** El `ftyp` si cae en el limite del
>    cluster, pero el `mdat` esta DENTRO del fichero (en el banco, offset 3.159.184) y
>    con paso de sector no aparece nunca — el primer intento encontro 0 balizas `mdat`.
>    El coste se controla con un discriminador de un byte (el tipo empieza en +4, asi
>    que solo las posiciones con 'f' o 'm' se comparan enteras): **2.0 s para 470 MB**.
>
> Cuando la cadena de boxes se rompe (moov machacado) el recorrido **resincroniza en la
> siguiente baliza** en vez de rendirse, igual que los caminos Sony y TS. Con una regla
> estructural imprescindible: **una vez consumido el `mdat` solo puede seguir un `moov`
> final**; sin ella un candidato se tragaba al fichero de al lado (219 MB en vez de 108).
>
> **VERIFICADO** sobre `testbed/generic/make-mp4-image.ps1` (imagen de 448 MB con cuatro
> clips alineados a cluster de 32 KB y relleno aleatorio entre ellos):
>
> | clip | dano | censo | resultado tras `-mp4-carve -s -tolerant` |
> |---|---|---|---|
> | 0 | ninguno | completo | 432 video / 846 audio, **limpio** |
> | 1 | 4 MB de ceros a mitad | completo | 408 / 815, **limpio** (hueco de 0.674 s restaurado) |
> | 2 | moov a ceros | `resync=1`, 13.436 B ilegibles (= el moov exacto) | 432 / 846, **limpio** |
> | 3 | ftyp + moov perdidos | arranca en el `mdat` huerfano | 432 / 846, **limpio** |
>
> Los cuatro offsets del censo coinciden con la verdad conocida (`image/truth.json`).
>
> **Politica al extraer:** un clip con `moov` intacto se deja tal cual por defecto —
> reconstruirlo con la referencia solo podria empeorarlo (perderia sus metadatos). Pero
> **"tiene moov" NO significa "esta sano"**: el clip 1 tenia el indice perfecto y salia
> con 407 frames y errores de AAC. Por eso con `-tolerant` — que es el usuario pidiendo
> explicitamente las capas de tolerancia — se pasan TODOS los clips por la
> reconstruccion, y sin el se avisa por consola de que el fichero se deja **sin
> verificar**.
>
> **LIMITACION honesta:** el censo solo ve ficheros cuyo `ftyp` o `mdat` sobrevivio, y
> asume que cada clip es contiguo en el disco. Un MP4 fragmentado en varios extents no
> se reensambla (para Sony y MPEG-TS si se hace, porque sus balizas estan repartidas por
> TODO el fichero: ver `-rsv-carve` y `-ts-carve`).
>
> **INCREMENTO 4 — perfiles de camara** (`-profile-save`). Cierra la Fase 2, y el
> resultado contradice el plan original: **un perfil no puede ser un JSON de parametros.**
>
> La razon es estructural y se ve leyendo el codigo: `parseHealthy()` abre la referencia
> con `avformat_open_input()` **por ruta**, y `genDynPatterns()` aprende los patrones de
> los **bytes reales** del fichero sano (muestrea ~100 transiciones de chunk con
> `getFragment`). Un fichero de parametros no puede alimentar ese aprendizaje. Un perfil
> tiene que ser **un MP4 corto y valido de la misma camara y el mismo modo**.
>
> La buena noticia: eso **no necesita ningun codigo de carga nuevo**. Un perfil se pasa
> como referencia igual que cualquier fichero sano — `untrunc <perfil> <roto>` — y todo
> el motor funciona sin cambios.
>
> **Cuanto tiene que pesar un perfil? Medido**, reparando el mismo GP2 con perfiles de
> distinto tamano sacados de la misma referencia de 108 MB (HEVC 4K ~48 Mbps, 18 s):
>
> | perfil | duracion | resultado |
> |---|---|---|
> | 12 MB | ~1.8 s | 391 frames + aviso de DTS no monotono |
> | 24 MB | ~3.6 s | 391 frames, igual |
> | **48 MB** | **~8 s** | **408 frames LIMPIO = identico a la referencia completa** |
> | 108 MB | 18 s | 408 frames LIMPIO (referencia) |
>
> Es decir: **un perfil util pesa MB, no KB.** Quien monte la biblioteca comunitaria debe
> contar con alojar unos segundos de video real por camara y modo — con las
> implicaciones practicas y de licencia que eso tiene — y no un fichero de texto. Esto
> hay que decidirlo antes de construir la biblioteca, no despues.
>
> `-profile-save <ok.mp4> [MB]` encadena lo que ya existia: recorta con `-fsh`, repara
> el recorte **contra el propio fichero sano** (asi las tablas quedan consistentes con
> los datos que quedan) y renombra el resultado a `<nombre>.profile.MP4`, con un
> `<nombre>.profile.json` al lado: ftyp, y por pista codec/handler/timescale/
> duracion constante/muestras/resolucion/sample rate/bitrate. Ese JSON es lo que un
> **emparejador** necesita para elegir el perfil correcto ante un fichero roto sin abrir
> todos los perfiles. Por defecto toma la mitad del fichero (minimo 48 MB), que es donde
> convergio la medida.
> **VERIFICADO**: el perfil de 54 MB generado por el comando repara GP2 con el resultado
> **exacto** de la referencia completa (9 sospechosas -> 9 descartadas, 0.375375 s
> congelados, 408 frames limpios).
>
> **Bug de fondo que destapo:** `~Mp4` no liberaba `current_file_`. Ademas de la fuga, el
> `FILE*` quedaba abierto y en Windows eso impide borrar o renombrar el fichero despues
> — `-profile-save` no podia borrar su recorte intermedio. Arreglado destruyendo primero
> `root_atom_` (los `BufferedAtom` leen a traves de `current_file_`) y despues el fichero.
>
> **INCREMENTO 5 — biblioteca de perfiles y emparejador** (`src/profile.cpp`:
> `-fingerprint`, `-profile-index`, `-profile-match`, `-profile-repair`). Quita el
> requisito mas duro de toda la herramienta: **ya no hace falta tener una referencia
> sana propia**, basta con que alguien haya aportado un perfil de esa camara.
>
> **1. Huella (`-fingerprint`).** Lo que se puede saber de un fichero, con indice o sin
> el. Con moov: contenedor, marca del ftyp, codec, resolucion, fps, audio, frecuencia.
> Sin moov, por orden: el `ftyp` (que sobrevive porque esta en el byte 0 — y su marca a
> veces identifica la familia: `XAVC` es Sony), la reticula MPEG-TS, las balizas rtmd
> (que dan el MODO de grabacion), y los conjuntos de parametros del bitstream.
>
> **HALLAZGO ESTRUCTURAL que limita esto** (medido, no supuesto): en un MP4 `hvc1` los
> conjuntos de parametros viven **SOLO en el `hvcC` del moov**. Se comprobo sobre GP1:
> **cero** start codes en los datos. Es decir, un MP4 `hvc1` sin moov **no se puede
> identificar por su video** — no es un fallo del olfateador, es que la informacion ya
> no esta en el fichero. Sony y MPEG-TS si se identifican sin moov porque sus balizas
> estan repartidas por TODO el fichero. Cuando no hay ninguna senal el emparejador **lo
> dice y se niega a elegir** en vez de inventarse una respuesta (salvo que la biblioteca
> tenga un unico perfil, y aun asi avisa de que no esta comprobado).
>
> Primer intento del olfateador: buscar el byte `0x67` (SPS de H.264) en los datos. En
> 108 MB de HEVC dio **2976 "coincidencias"** y declaro el fichero H.264. Arreglado
> exigiendo que el NAL venga DELIMITADO como en un stream real: start code Annex-B, o
> prefijo de longitud de 4 bytes **encadenado** (donde acaba este NAL empieza otro con
> longitud plausible).
>
> **2. Emparejador.** Codec y resolucion son cribas duras; fps, audio y marca afinan; y
> el desempate que de verdad importa es el **modo de grabacion** (`gop_bytes`), porque
> dos perfiles de la misma camara coinciden en todo lo demas y usar el modo equivocado
> es lo que destrozaba el audio (BITACORA §6). Cada puntuacion se **explica**, para que
> la eleccion se pueda discutir en vez de tragarsela.
> **VERIFICADO** con una biblioteca de 3 perfiles (dos Sony del mismo modelo que solo se
> distinguen por el modo, y uno generico):
>
> | fichero roto | como se identifica | elegido | por que |
> |---|---|---|---|
> | GP2 (generico, con moov) | moov | Generico-HEVC-AAC (93 pts) | los Sony bajan a 80 por `audio!=` |
> | P6 (Sony modo A, SIN moov) | ftyp `XAVC` + balizas | SonyXAVC-modoA (45) | modo x1.00 vs x1.86 del otro |
> | PB (Sony modo B, SIN moov) | ftyp `XAVC` + balizas | SonyXAVC-modoB (45) | modo x1.002 vs x1.87 del otro |
>
> **3. `-profile-repair` no solo elige el perfil: elige el CAMINO.** Reparar un XAVC por
> la via clasica da un resultado pobre, y un MPEG-TS no se repara como un MP4. La huella
> ya dice cual es, asi que despacha sola. Resultados de punta a punta, **sin que el
> usuario indique referencia alguna**: GP2 -> identico a la referencia completa; P6 ->
> **912 frames y 38.038 s**, el mismo numero del harness con la referencia de 512 MB;
> PB -> 276 frames y 12.012 s en video y audio, la verdad medida.
>
> **4. Los perfiles se VERIFICAN al crearse.** Es lo mas importante del incremento.
> Un perfil puede salir defectuoso sin que se note: uno de C2490 al 41% declaraba los
> 276 fotogramas correctos con las duraciones correctas y aun asi solo **265
> decodificaban**. Por eso `-profile-save` ahora, tras crear el perfil, trunca el propio
> original y lo repara DOS veces — con el original y con el perfil — y compara.
> Dos cosas que costaron un intento cada una:
> - el banco debe ejercitar datos que el perfil **no contiene**, o la prueba es circular
>   (con un banco del 25%, dentro del propio perfil, el perfil defectuoso aprobaba);
> - hay que **decodificar**, no mirar el moov: la geometria salia perfecta y el fallo
>   estaba en el bitstream.
>
> El veredicto es **graduado**, no un aprobado/suspenso: las duraciones son criba dura
> (si no cuadran, el fichero saldria desincronizado y no se debe usar), pero el
> rendimiento se informa en porcentaje — un perfil que recupera el 96% de lo que daria
> la referencia completa **no es defectuoso** para quien no tiene ninguna referencia; lo
> que no se puede es callarselo. Medido: los perfiles genericos reproducen el resultado
> **exacto**; los de Sony se quedan en ~96% (el camino Sony se apoya mas en la estructura
> aprendida de la referencia). Con `-profile-quick` se salta la comprobacion.
>
> **5. Bug de raiz arreglado por el camino:** cuando la deteccion de GOP no puede contar
> el primer bloque rtmd (le pasa a C2490), caia a un **12 fijo** siendo el GOP real 24 —
> y el chunk de audio salia a la mitad (96096 en vez de 192192 bytes). El fichero
> original lo sobrevivia porque conserva su propia tabla de chunks, pero un PERFIL
> generado asi **congelaba la geometria equivocada** y desincronizaba el audio a la mitad
> (6.005 s donde el original da 12.012 s). Ahora el respaldo sale del espaciado de
> keyframes de la referencia sana, que **es** la estructura de GOP: da 24, correcto.
> Suite Sony byte-identica tras el cambio.
>
> PENDIENTE: publicar una biblioteca real (implica alojar decenas de MB de video por
> camara y modo, con sus implicaciones practicas y de licencia) y exponer todo esto en la
> GUI. ⚠️ **Corregido el 2026-08-16 contra el codigo**: la GUI NO ofrece "solo los tres
> modos originales" — tiene CUATRO y ya invoca `-tolerant`, los tres `-*-scan`, los tres
> `-*-carve`, `-profile-save`, `-profile-repair` y `-fingerprint`. Lo que falta es la
> cosecha de v0.3b/v0.3c (`-extract`, `-verify`, `-ref-auto`/`-repair-auto`…). Ver
> `PLAN-v0.4.md` paso 14 y `casos/investigacion-2026-08-16/`.
>
> **HALLAZGO para el Paso 1.4 (sintesis de moov):** el patron de `repairRsvBen` se
> reutiliza casi tal cual — basta montar `current_mdat_` como `BufferedAtom` sobre el
> **fichero ES** (igual que hoy se monta sobre el RSV: `start_ = -8`, `file_end_ =
> length()`) y llenar `track.sizes_/times_/keyframes_/chunks_` con las muestras del
> indice del demuxer, apuntando a offsets del ES. PERO ojo: **el ES Annex-B (start codes
> 00 00 01) NO sirve como mdat de un track `hvc1`**, que exige NALs con prefijo de
> longitud (formato HVCC). Solucion: el demuxer necesita un segundo modo de escritura
> que convierta cada NAL a prefijo de 4 bytes al vuelo (`-ts-demux` mantiene el modo
> Annex-B crudo, que es el verificable contra ffmpeg byte a byte; el camino de
> reparacion usa el modo HVCC). Es la conversion inversa del bsf `hevc_mp4toannexb`.

# Diseño v0.2 — Generalización multi-marca y perfiles de cámara

> Documento de diseño para retomar el proyecto de rescate de video (fork de untrunc) más allá de Sony XAVC.
> Base de código: todo el trabajo propio vive en `src/rsv.cpp` (~2.300 líneas). Contexto en `PROYECTO.md` (qué/por qué) y `BITACORA.md` (cómo/trampas).
> Filosofía que NO se negocia: **freeze beats glitch, and honesty beats both.**

---

## 1. Objetivo y por qué

### 1.1 Qué queremos

Hoy el motor rescata **solo** video Sony XAVC (HEVC/H.264 en ISO-BMFF con pista de metadatos `rtmd`). La navegación del archivo dañado depende íntegramente de las **balizas rtmd de Sony**: paquetes con patrón fijo `00 1c 01 00 .. f0 01 00 10` cada ~19456 bytes, cuyo timecode SMPTE (bytes 13-17) es el **oráculo** que permite:

1. Expulsar bloques de otros clips sobrescritos encima.
2. Medir/congelar huecos con precisión de frame.
3. Agrupar fragmentos dispersos de una misma toma.

**Ninguna otra cámara tiene rtmd.** Canon, GoPro, DJI, iPhone y el broadcast MPEG-TS navegan de otra manera. El objetivo de v0.2 es **generalizar la capa de NAVEGACIÓN** para que el motor lea también esas familias, **sin perder ni una sola de las capas de tolerancia** que son el verdadero valor del proyecto (validación por códec, POC por slice, decoder estricto, freeze, sync A/V, informe honesto).

### 1.2 Por qué importa

- El caso real que originó todo (Sony) ya está resuelto de punta a punta (v0.1 completa, verificada sobre un pendrive exFAT real de 28.9 GB — `BITACORA.md §5`).
- El salto a "una herramienta útil para el mundo" (v1.0) pasa por **un solo desafío técnico grande**: navegar sin las balizas Sony. Todo lo demás son trámites (validar H.264, publicar en GitHub).
- La buena noticia, confirmada por la investigación: **la mayor parte del motor es agnóstica de rtmd**. Los parsers NAL, POC, decoder estricto, freeze, compactado y el escritor MP4 operan sobre buffers Annex-B / muestras de video, no sobre rtmd. Solo hay que enchufarles una nueva "cabeza" de navegación por delante.

### 1.3 Principio rector del diseño

> **No reescribir el núcleo. Extraer la cabeza de navegación, dejar intactas las capas de tolerancia, y validar cada paso contra la suite de regresión byte-idéntica (7 pacientes P0-P6 + `untrunc -selftest`, ~10.700 entradas).**

La suite de regresión ES el contrato. Si un refactor la rompe, el refactor está mal.

---

## 2. El desafío central: navegación sin balizas Sony

### 2.1 Qué hace hoy la navegación Sony (y dónde vive)

En `repairRsvBen()` (`rsv.cpp:806`), el bucle `while (pos < data_end)` hace por GOP:

| Fase | Qué hace | Atadura a rtmd | Líneas aprox. |
|---|---|---|---|
| a | Contar paquetes rtmd + leer timecode (`tcAbsFromBytes`, `rsv.cpp:1320`) | **Total** | 1313-1334 |
| b | Validar continuidad de timecode → expulsar ajenos / medir huecos | **Total** | 1369-1449 |
| c | Hallar siguiente rtmd → derivar `video_start` / `audio_boundary` | **Total** | 1451-1533 |
| d | Localizar frames (`findHevcAccessUnitOffsets`/`findAudOffsets`) | Parcial | 1537-1570 |
| e | Análisis estructural por sample (`analyzeHevcSample`/`analyzeAvcSample`, POC) | **Ninguna** | 1580-1659 |
| f | Decoder estricto (`validateHevcGopWithDecoder`, `AV_EF_EXPLODE`) | **Ninguna** | 1710-1737 |
| g | Emitir tracks + freeze (`freezeVideoGap`) + audio + histogramas | **Ninguna** | 1772-1893 |

**Fases a-d = 100% Sony-rtmd. Fases e-g = agnósticas y SON el valor del proyecto.** El corte del diseño va exactamente en esa juntura.

### 2.2 Con qué se reemplaza el oráculo, por familia

El "oráculo" es un contrato abstracto: *dado un punto del archivo, devolver un índice de frame absoluto* para (1) expulsar intrusos, (2) medir huecos, (3) agrupar fragmentos. Cada familia lo cumple con distinta fuente y fiabilidad:

| Familia | Baliza de sync | Oráculo de orden/tiempo | Fiabilidad vs rtmd |
|---|---|---|---|
| **Sony XAVC** (actual) | rtmd cada ~19456 B | Timecode SMPTE por-frame | Referencia (100%) |
| **MPEG-TS / AVCHD** | Byte `0x47` cada 188/192/204 B (densísimo, auto-sincronizante) | PTS/DTS 33b@90kHz + PCR 42b@27MHz + `continuity_counter` 4b/PID | **Igual o mejor** (más denso) |
| **ISO-BMFF genérico** (iPhone, Canon MP4, GoPro, DJI, Android) | Ninguna baliza in-band | Cadena de prefijos de longitud AVCC/HVCC (fino) + IDR/IRAP (grueso) + POC por slice + decoder | **Degradada** (documentar) |
| **GoPro** (sub-caso) | FourCC `DEVC` de GPMF (~1/s, tamaño variable) | `TSMP` monotónico + `GPSU` (UTC GPS, opcional) | Ancla gruesa, 1 s |

**Conclusión clave del análisis:** hay **dos regímenes de navegación**, no cinco:

1. **Régimen con retícula/baliza densa** (Sony rtmd, MPEG-TS `0x47`): resync barato, oráculo fuerte. MPEG-TS es "el regalo" — su baliza es más densa que la de Sony.
2. **Régimen sin baliza (codec-driven)** (todo ISO-BMFF genérico): la navegación la lleva el propio bitstream (cadena de prefijos de longitud + keyframes IDR/IRAP), y el oráculo cae a POC + SPS/PPS-id + decoder estricto. Es **más débil**: no distingue de forma fiable *otro clip del mismo códec/params pegado encima*. **Esto es una regresión real frente a Sony y hay que declararla como "confianza degradada" en el informe JSON, no ocultarla.**

### 2.3 La fragilidad nueva que hay que resolver: resync de la cadena length-prefix

En Sony/TS, una región dañada se supera reencontrando la baliza (`findRtmdNearFileOffset`, `rsv.cpp:623`; en TS, buscar ≥5 syncs `0x47` consecutivos). En ISO-BMFF genérico **no hay baliza**: un solo prefijo de longitud u32 corrupto desincroniza **toda** la cadena aguas abajo (a diferencia de los start-codes Annex-B, que son re-escaneables). Hay que construir una pieza nueva —**resync por "próximo NAL/IRAP creíble"**— que hoy solo existe para rtmd. Es el mayor riesgo técnico del régimen codec-driven.

---

## 3. Arquitectura propuesta

### 3.1 La abstracción `FormatNavigator`

Se extrae la cabeza de navegación (fases a-d) a una interfaz. El núcleo (fases e-g) se vuelve un **driver** que consume un `GopView` por iteración sin saber de dónde vino (rtmd, retícula `0x47`, o cadena length-prefix).

**Nuevo fichero `src/rsv_nav.h`:**

```cpp
static constexpr int64_t kNoOracle = -1;

struct OracleReading { bool available; int64_t frame_index; bool plausible; };

struct GopView {                     // lo que el navegador entrega por GOP
  off_t gop_start, video_start;      // = gop_start / video_start (fin del rtmd) de hoy
  off_t video_boundary;              // cota dura de bytes de video (= audio_boundary hoy)
  int   expected_frames;             // = expected_frames_this_gop
  std::vector<off_t> frame_offsets;  // locateFrames() ya resuelto
  std::vector<uint>  frame_sizes;
  off_t audio_start; int audio_size_per_track; bool audio_present;
  int64_t beacon_frame_index; bool beacon_plausible;  // oráculo del inicio del GOP
  bool  is_tail;                     // sin next-unit confirmado (= !has_next_rtmd)
};

struct NavProbeInput { Mp4* ref_index; FileRead* file;
                       off_t range_start, range_end;
                       bool is_hevc; int video_samples_per_beacon; /*ratios ref*/ };
struct GopCommit { off_t video_end; int frames_emitted; };

class FormatNavigator {
 public:
  virtual ~FormatNavigator() = default;
  virtual const char* name() const = 0;
  virtual bool probe(const NavProbeInput&) = 0;   // detecta retícula/PID/nalLen; false = no es mi familia
  virtual bool nextGop(GopView& out) = 0;         // avanza y delimita un GOP (incluye locateFrames + beacon)
  virtual void commitGop(const GopCommit&) = 0;   // el núcleo dice hasta dónde emitió (post-recorte) → fija resume
  virtual off_t resync(off_t from) = 0;           // relock tras daño; -1 = fin
  virtual bool  hasTimecodeOracle() const = 0;
  virtual OracleReading beaconAt(off_t pos) const = 0;  // para agrupar fragmentos en carving
};
```

**Gemelo para el carving** (lado `rsvScanImage`, `rsv.cpp:2086`):

```cpp
struct ScanIsland { off_t start, end; int64_t tc_first, tc_last; };
class ImageScanner {
 public:
  virtual bool detectFamily(FileRead&) = 0;
  virtual std::vector<ScanIsland> scanIslands(FileRead&) = 0;
  virtual int64_t oracleFrame(const uchar*) = 0;
};
```

### 3.2 Implementaciones

- **`SonyRtmdNavigator`** — envuelve el código actual **moviéndolo verbatim** (no reescribiendo): `detectRtmdPacketSize` (`rsv.cpp:729`), `countConsecutiveRtmdPackets` (`582`), `findNextRtmdInMemory` (`594`), `findRtmdNearFileOffset` (`623`), `isRtmdHeader` (`779`), y el lambda/función `tcAbsFromBytes` (`1320`). El camino Sony queda **byte-idéntico**. `hasTimecodeOracle() = true`.
- **`GenericNalNavigator`** — length-prefix walk (lee `nalLengthSize` del `avcC`/`hvcC`; fallback probando N=4/2/1) + fronteras de GOP por IDR/IRAP (reusa `guessHevcKeyframe`/`guessAvcKeyframe`, `rsv.cpp:32/46`) + resync por próximo NAL creíble. `hasTimecodeOracle() = false` → el núcleo cae a POC+decoder.
- **`MpegTsNavigator`** — ver §5.1 (módulo propio, camino paralelo).

### 3.3 El driver (núcleo tras la extracción)

`repairRsvBen` pierde ~600 líneas (las fases a-d migran al navegador Sony) y se vuelve:

```cpp
while (nav->nextGop(g)) {
    // ... fases e-g sobre g: validación estructural + POC + decoder estricto +
    //     freeze + audio/silencio + histogramas + informe ...
    nav->commitGop({video_end, frames_added});
}
```

Las ramas que hoy bifurcan con `if (tc_valid ...)` pasan a gatearse por `nav->hasTimecodeOracle()`. Cuando es `false`, el gap/expulsión cae al régimen degradado (POC + SPS-id + decoder).

### 3.4 Capas de tolerancia que se PRESERVAN sin tocar

Estas funciones son puras respecto a la navegación (operan sobre buffers Annex-B / muestras). Se reusan **tal cual** desde el driver, para todas las familias:

| Capa | Función(es) | Ubicación |
|---|---|---|
| Parser NAL / slices / POC HEVC | `analyzeHevcSample`, `hevcSlicePocLsb` | `rsv.cpp:277, 240` |
| Parser NAL / slices H.264 | `analyzeAvcSample` | `rsv.cpp:331` |
| Params SPS/PPS/hvcC | `parseH265SpsMini`, `parseH265PpsMini`, `parseHvccParams` | `rsv.cpp:136, 198, 211` |
| BitReader acotado (hardening auditoría) | `struct BitReader` | `rsv.cpp:88` |
| Detección de keyframe | `guessHevcKeyframe`, `guessAvcKeyframe`, `KeyframeGuess` | `rsv.cpp:32, 46` |
| Decoder estricto + RAII | `createHevcValidationContext`, `validateHevcGopWithDecoder`, `AvValidationGuard` (`AV_EF_EXPLODE`) | `rsv.cpp:434, 487, 886, 446` |
| Localización de access units | `findHevcAccessUnitOffsets`, `findAudOffsets` | `rsv.cpp:650, 705` |
| Histogramas sembrados / consenso | `dominantHistogramValue`, `ref_gop_comp_offs` | `rsv.cpp:383, 877` |
| Preservación de línea de tiempo | `freezeVideoGap` (con `constant_duration_ = -1` al primer freeze) | `rsv.cpp:1179` |
| Audio anti-ruido PCM | `audioLooksLikePcmS16be` (ratio \|delta\|/\|amplitud\|) | `rsv.cpp:456` |
| Saneo de offsets | `sanitizeFrameOffsets` | `rsv.cpp:756` |
| Compactado del mdat de salida | `sequences_to_exclude_` / `already_excluded_` | `rsv.cpp:1961` |
| Escritor MP4 + informe JSON | heredado de untrunc (`BufferedAtom`, `save`) | `atom.cpp`, `mp4.cpp` |

### 3.5 Los detalles frágiles de `BITACORA §3` y dónde quedan tras el corte

El corte a-d/e-g preserva por construcción cada trampa aprendida:

- `constant_duration_ = -1` en el primer freeze → queda en el núcleo (`freezeVideoGap`).
- Timecode SMPTE como frames mod-fps (no lineal) → queda dentro de `SonyRtmdNavigator` (`tcAbsFromBytes`).
- POC con signo (`log2_max_poc_lsb=16`, 0xFFFE = −2) → queda en el núcleo (validación POC).
- EMA bytes/frame medido bloque-a-bloque → queda dentro del navegador Sony.
- Recorte −1 preventivo del frame "rozado" → queda en el núcleo.
- El audio de cola (`assume_audio_tail`, tomar audio tras `video_end` en vez de `file_size − chunk`, fix de `BITACORA §3.6`) → se resuelve con `commitGop({video_end})`: el núcleo recorta frames, informa el `video_end` real y el navegador refina `audio_start`. Hoy inline, mañana un método, **mismo resultado**.

### 3.6 Dispatch

`repairRsvBen` (o un despachador nuevo) construye el navegador probando **en orden**: Sony → TS → genérico. El primero cuyo `probe()` devuelve `true` gana. `probe` de Sony = `detectRtmdPacketSize` encuentra retícula + hay track `rtmd`, **idéntico a la autodetección actual** → todos los archivos Sony toman exactamente el mismo camino que hoy. TS se sniff-ea por extensión `.ts/.m2ts/.mts` o retícula `0x47` a offset 0/+4.

---

## 4. Perfiles de cámara

### 4.1 Qué problema resuelve

Hoy el aprendizaje de la referencia sana es **en memoria** (bloque en `repairRsvBen` que puebla SPS/PPS, timescale, ratios, siembra de histogramas). Dos carencias:

1. No se puede reparar sin tener la referencia a mano cada vez.
2. En tarjetas multi-modo, forzar una sola referencia rompe el audio (la "saga del audio", `BITACORA §6`): un clip de modo B con referencia de modo A coloca mal el audio.

El **perfil de cámara persistible (JSON)** es el espejo serializable de ese estado aprendido, + una biblioteca indexada + un emparejador que asigna a cada clip el perfil de su mismo modo de grabación. **Es el fix de raíz de la saga del audio.**

### 4.2 Formato JSON (secciones)

1. **meta**: `profile_format_version`, `id` (= `make_model` + `mode_slug`, p.ej. `sony_fx3__xavc_hs_modeB`), `engine_version`, `source_reference{filename, sha1, bytes}`.
2. **camera**: `make`, `model` (de `udta/©mak/©mod` si existe), `mode_label`.
3. **container**: `kind` (enum `isobmff|mpegts|mxf`), `major_brand` (`qt  `/`mp42`/null-TS), `mdat_at_end`, `largesize_mdat`, `ts_packet_size` (188/192/204|null).
4. **navigator**: `{type: sony_rtmd|ts_grid|generic_nal|gpmf}` + un sub-objeto según type:
   - `sony_rtmd{beacon_pattern_hex, packet_size_bytes=19456, timecode_offset=13, tc_fps_nominal}`
   - `ts_grid{packet_size, sync_offset, video_pid, audio_pid, pmt_pid}`
   - `generic_nal{nal_length_size, uses_aud}`
   - `gpmf{fourcc:"DEVC", oracle_field:"TSMP"}`

   Hoy solo se rellena `sony_rtmd`; los demás son **placeholders reservados** que cada navegador nuevo irá poblando. Un `navigator.type` desconocido debe cargar sin romper la ruta Sony (valores de enum **aditivos**).
5. **video**: `codec_fourcc` (hvc1/hev1/avc1/dvh1), `is_hevc`, `timescale`, `fps`, `width/height/bit_depth/chroma` (de `parseH265SpsMini`), `nal_length_size`, `gop{ frames_per_gop, gop_bytes_median` (**discriminador primario de modo**)`, gop_bytes_p10, gop_bytes_p90` (banda VBR)`, bytes_per_frame_ema, open_gop, comp_offsets_pattern[]` (=`ref_gop_comp_offs`)`}`, `codec_config{ avcc_hvcc_extradata_b64` (blob hvcC/avcC completo = VPS/SPS/PPS out-of-band, **imprescindible para hvc1 sin moov**)`, sps_pps_signature` (crc32)`, h265_mini{log2_max_poc_lsb, ...}}`, `learned_patterns{ slice_hist_by_pos[256], poc_by_pos[256]` (RLE / solo no-default para no inflar el JSON)`}`.
6. **audio**: `present`, `codec_fourcc` (twos/sowt/ipcm/in24/mp4a/ac-3), `family` (enum `pcm|aac|ac3`), `endianness` (**derivado del fourcc — NO asumir twos**), `sample_rate`, `channels`, `ratios{ audio_samples_per_video_sample, audio_samples_per_chunk }`, `interleave{ layout(per_gop_before_next_beacon | ts_pid_demux | chunk_by_stsc), chunk_bytes, silence_strategy(zeros_run | aac_silence_frame) }`.

### 4.3 Biblioteca y emparejador

- **Biblioteca**: carpeta `profiles/` junto al exe (o `%LOCALAPPDATA%`) con un `index.json` que lista solo el **fingerprint barato** de cada perfil (container.kind, codec, resolución, bit_depth, fps, `gop_bytes_median`±banda, audio, `sps_pps_signature`) para emparejar sin abrir cada `.json` entero.
- **Emparejador** (`matchProfile()`): se apoya en `measureFileGopBytes()` (`rsv.cpp:2318`) / `RsvClipCandidate.gop_bytes` (`rsv.h:18`, ya documentado como "signature of the recording mode"). Aplica filtros **duros** (container==, codec==, resolución==, audio family==) y luego elige el perfil cuyo `gop_bytes_median` esté más cerca dentro de `[p10,p90]`, desempate por fps + `sps_pps_signature`; devuelve confianza. Esto reproduce el fix ya implementado del flag `-refs` (`BITACORA §7`) pero persistente y sin tener la referencia a mano.

### 4.4 Por qué no rompe Sony

`learnCameraProfile()` es un **corte-y-pega** del bloque de referencia actual; `repairRsvBen` conserva la ruta "aprender de la referencia en memoria" como fallback. La biblioteca es **opt-in** (sin `-rsv-profile`/`-rsv-profiles`, todo funciona como hoy). Gate de regresión: P0-P6 byte-idénticos + selftest tras el refactor. Para hvc1, el `hvcC` embebido en el perfil sustituye a la referencia sana (params out-of-band), pero el match hace **hard-gate en codec+resolución+bit_depth** para no alimentar nunca un hvcC ajeno.

---

## 5. Roadmap de implementación por formato (ordenado por facilidad/valor)

Orden: **MPEG-TS primero** (más fácil de carvear, baliza más densa, "el regalo"), luego **ISO-BMFF genérico** (cierra la paridad H.264 de v0.2), luego perfiles formalizados, y las familias exóticas al final.

### Fase 0 — Extracción de la abstracción (esfuerzo L, riesgo controlado)

Prerrequisito de todo. Cada paso compila y pasa la suite byte-idéntica **antes** de tocar lógica.

1. **Paso 0.1** — Añadir `src/rsv_nav.h` con `GopView`, `OracleReading`, `NavProbeInput`, `GopCommit`, `FormatNavigator` abstracto e `ImageScanner`. Nadie los usa aún. *Verificar: build limpio, P0-P6 + selftest byte-idénticos.*
2. **Paso 0.2** — Crear `SonyRtmdNavigator` moviendo **verbatim** las fases a-d a sus métodos (mismos nombres/orden de las ~15 locales interdependientes: `tc_last_pos`, `tc_bytes_per_frame`, `next_rtmd`, `audio_boundary`, `rejected_in_buffer`…). `repairRsvBen` → driver `while(nav->nextGop(g)){...}`. **No cambiar ninguna lógica.** *Verificar: P0-P6 byte-idénticos + audio C2490 "suena bien" + selftest.*
3. **Paso 0.3** — Limpiar acoplamiento: el driver solo habla vía `nav->hasTimecodeOracle()`. Eliminar del núcleo referencias directas a `isRtmdHeader`/`rtmd_packet_size`. *Verificar: `-rsv-nofill` y `-carve-only` idénticos; suite completa.*
4. **Paso 0.4** — Extraer `SonyImageScanner` desde `rsvScanImage`. El driver `-rsv-carve` construye el scanner por familia. *Verificar: censo del banco fragmentado (image2-frag) idéntico; clipmap.json igual.*

### Fase 1 — MPEG-TS / AVCHD (.TS/.MTS/.M2TS) — esfuerzo L, "el regalo"

**Decisión arquitectónica:** TS **no** reusa el patrón "chunk que apunta al archivo" (los bytes de un frame están dispersos en decenas de payloads de ~184 B no contiguos). Exige un **demux real** PES→ES contiguo. Por eso la forma correcta **no** es forzar TS dentro de la interfaz `FormatNavigator` de entrada, sino un **driver paralelo `Mp4::repairTs`** hermano de `repairRsvBen`, que comparte las **funciones hoja puras** (analyze*, parsers, decoder, escritor). El seam limpio es la **salida** del demux, no la entrada del walker.

**Nuevo módulo `src/rsv_ts.cpp` + `src/rsv_ts.h`:**

```cpp
struct TsGrid { int stride; int sync_off; };
TsGrid detectTsPacketSize(const uchar* data, size_t len);   // análogo a detectRtmdPacketSize
struct TsProgram { int pmt_pid; int video_pid, video_stream_type;
                   int audio_pid, audio_stream_type; };
struct DemuxedSample { off_t off; uint size; int64_t pts, dts; bool keyframe; };
struct DemuxedEs { std::string temp_path; std::vector<DemuxedSample> samples;
                   int codec; std::vector<uchar> sps, pps, vps; };
class MpegTsNavigator {
  bool open(const std::string& file, off_t range_start, off_t range_end);
  bool demux(DemuxedEs& video, DemuxedEs& audio);  // retícula 0x47 + resync por ≥5 sync
};
void Mp4::repairTs(const std::string& file, off_t range_start=0,
                   off_t range_end=-1, const std::string& out_tag="");
std::vector<RsvClipCandidate> tsScanImage(const std::string& file);  // carving, misma struct
```

Pasos incrementales:

1. **Paso 1.0 — Testbed sintético** (`testbed/ts/make-ts-patients.ps1`): remux de C2490/C7418 a `.TS` 188 (`ffmpeg -c copy -f mpegts`, usa muxer + bsf `hevc_mp4toannexb`, **sin encoder** — el FFmpeg local no tiene encoders) y a `.M2TS` 192 (`-mpegts_m2ts_mode 1` o un mini-prepender de ATS). Pacientes dañados: ceros, región pisada con TS ajeno, truncado. Ground truth = frame count por ffprobe. *Verificar: abren en VLC, ffprobe reporta el conteo esperado.*
2. **Paso 1.1 — `detectTsPacketSize()`** + flag debug `-ts-probe`: autocorrelación de `0x47` sobre los primeros ~2 MB, para cada stride {188,192,204} y offset {0,+4}, gana el de más aciertos consecutivos. *Verificar: 188@0 para .TS, 192@+4 para .M2TS.*
3. **Paso 1.2 — PAT/PMT + inferencia de PIDs por firma** (fallback si PSI pisado: PID cuyos PES arrancan con NAL Annex-B = video; PID con `0x0B77` AC-3 / `0xFFF` ADTS / cabecera BD-LPCM = audio; PIDs casi-fijos AVCHD video 0x1011/audio 0x1100/PMT 0x0100 como último recurso). *Verificar contra ffprobe; probar un paciente con PSI pisado.*
4. **Paso 1.3 — Demux del PID de video → ES Annex-B a archivo temporal** (un "mdat sintético" en scratch) + índice `{off,size,pts,dts,keyframe}`. `keyframe` = `random_access_indicator` o primer IRAP/IDR (reusa `guessHevcKeyframe`/`guessAvcKeyframe`). El oráculo pasa de `tcAbsFromBytes(rtmd)` a **PTS** (33b@90kHz); PCR y el ATS de M2TS son oráculos secundarios; `continuity_counter` (contado **solo** en paquetes con payload) es micro-oráculo. *Verificar: conteo de frames coincide con `ffmpeg -c copy -bsf:v hevc_mp4toannexb out.h265`.*
5. **Paso 1.4 — Driver `repairTs` sobre TS SANO**: sintetizar moov desde cero (stts desde deltas de PTS reordenados a orden de presentación por B-frames; ctts desde PTS−DTS; stsz desde sizes; stss desde keyframes; stsd desde el hvcC/avcC construido con los SPS/PPS/VPS **in-band** — ventaja de TS). Timescale de video = 90000 para no reescalar. Correr analyze*/decoder por sample. *Verificar: MP4 reproduce en VLC, frame count y duración == original.*
6. **Paso 1.5 — Demux de audio por PID** (AC-3/AAC copiados trama a trama; LPCM BD **big-endian** reusa el path s16be actual). **El PID localiza el audio → elimina la "saga del audio" de Sony** (ya no se adivina `next_rtmd − chunk`). Multiplex A/V por PTS. *Verificar: audio suena y sincronizado (prueba de oídos, como C2490).*
7. **Paso 1.6 — Tolerancia a daños con oráculos TS**: `continuity_counter` + salto/retroceso de PTS/PCR + `discontinuity_indicator` → expulsar intrusos, medir huecos, disparar `freezeVideoGap` + silencio; resync por ≥5 sync `0x47`; emitir `damage_events` JSON y compactar mdat. Variante de `audioLooksLikePcmS16be` por **sync de frame** (0x0B77 / 0xFFF) para AC-3/AAC + silencio por trama de códec. *Verificar contra los pacientes dañados del Paso 1.0.*
8. **Paso 1.7 — Carving** (`tsScanImage` + ruta TS en `-rsv-carve`): islas = tramos de retícula `0x47` válida + PIDs coherentes; agrupar/ordenar clips por PTS/PCR; carve confinado por rango reusando `repairTs` y el agrupador de cadenas de `main.cpp`. *Verificar contra imagen sintética de 2+ clips TS.*

**Riesgo TS específico:** la síntesis de moov desde cero es lo más nuevo (Sony/Canon parten de una referencia cuyo moov sirve de plantilla; TS no tiene). Mitigación del primer cut: aceptar una referencia MP4 de la misma cámara para tomar prestado el esqueleto stsd/hvcC (consistente con la CLI actual `-rsv-ben <ref> <dañado>`); en un segundo paso, construir stsd sin referencia desde los params in-band.

### Fase 2 — ISO-BMFF genérico (cierra la paridad H.264 de v0.2) — esfuerzo M-L

Implementar `GenericNalNavigator` (encaja en `FormatNavigator`, camino no-paralelo):

1. **Length-prefix walk**: en pos `p` leer L (N bytes BE, N = `nalLengthSize` del avcC/hvcC; fallback probando 4/2/1 y quedándose con la cadena consistente), validar (0<L<cap; `forbidden_zero_bit=0`; nal_type en rango), avanzar `p += N+L`. **Ventaja sobre Sony**: el `stsz` sale exacto de la suma de (N+L), no estimado.
2. **Agrupación en AU**: reusar `findHevcAccessUnitOffsets` / lógica `isInNewFrame` (nuevo AU cuando un NAL VCL trae `first_slice_segment_in_pic_flag` / `first_mb_in_slice==0`, o AUD si existe, o VPS/SPS/PPS tras VCL). **OJO**: iPhone/QuickTime no insertan AUD → degradar la rama "preferir AUD" a plan B (length-prefix + first_slice flag). No asumir `frames_per_gop` fijo (long-GOP / all-intra).
3. **Fronteras de GOP por keyframe** IDR (H264 tipo 5) / IRAP (HEVC 16-23), GOP de longitud **variable**. GOP abierto → recovery-point SEI.
4. **Resync (pieza nueva)**: prefijo implausible → escanear adelante el próximo header de NAL creíble (VCL + fzb=0 + SPS/PPS-id que casa con la referencia) o el próximo IRAP, y re-anclar.
5. **`hasTimecodeOracle() = false`** → el núcleo cae a POC + SPS-id + decoder. **Documentar la confianza degradada en el JSON.**
6. **Frontera de audio** = "donde la cadena de NAL de video deja de parsear" hasta que vuelve a parsear; validar tamaño con ratios de la referencia; confirmar con syncword si es ADTS/AC-3; AAC crudo/PCM se apoyan solo en ratio + `audioLooksLikePcmS16be`.
7. **Parser de contenedor**: soportar `largesize`/mdat 64-bit y el átomo `wide` (iPhone); arrastrar `colr/mdcv/clli/dvcC` al moov de salida (HDR/HLG/Dolby Vision). Respetar `ctts`/`elst` (B-frames iPhone reordenan).

*Verificar con el clip XAVC S H.264 real que Juan debe grabar (MENU→Formato→XAVC S) — cierra el punto pendiente de v0.2. Audio PCM reusa el path actual.*

### Fase 3 — Perfiles de cámara formalizados — esfuerzo L

1. `struct CameraProfile` en rsv.h/rsv.cpp = los locales actuales del bloque de referencia. *Verificar: compila.*
2. Extraer el parseo-de-referencia a `learnCameraProfile(Mp4&) -> CameraProfile`; `repairRsvBen` consume `profile.campos`. *Verificar: P0-P6 byte-idénticos + selftest (gate de regresión).*
3. `saveCameraProfile` (JSON a mano, base64 extradata, RLE histogramas) + flag `-rsv-learn <ref> <out.json>`. *Verificar: perfil de C7418/C2490 calza con los logs (rtmd=19456, gop_bytes ~12.7M vs ~6-7M, twos, log2_max_poc_lsb=16).*
4. `loadCameraProfile` + `-rsv-profile <json>` (reparar sin referencia). *Verificar round-trip: reparar con JSON == reparar con referencia, byte-idéntico.*
5. `ClipFingerprint` + `matchProfile()` cableando `measureFileGopBytes()`/`gop_bytes`. `-rsv-profiles <dir>` / multi-`-ref`. *Verificar sobre flashE: clip3(modo B)→C2490, clip0(modo A)→C7418, audio correcto (fix de `BITACORA §6`).*
6. `index.json` + `ProfileLibrary::load`; documentar en README_RSV_PATCH.md; dejar sub-bloques navigator ts_grid/generic_nal/gpmf como reservados.

### Fase 4 — Familias exóticas (post-v0.2, esfuerzo variable)

- **GoPro** (M): dentro de `GenericNalNavigator`, añadir escáner GPMF (FourCC `DEVC`) como oráculo grueso (TSMP monotónico + GPSU UTC), validando la buena-formación del KLV anidado (alineación 32-bit + FourCCs DVID/STRM/TSMP) para evitar falsos positivos. Audio AAC. Tratar `.LRV` como MP4 proxy y `.THM` como JPEG (FFD8..FFD9) con el carver existente.
- **Audio AAC comprimido genérico** (M): ruta compartida Canon/GoPro/iPhone — validación por decodificación libav + silencio = frame AAC silencioso sintetizado (no run de ceros). Codepath nuevo, no cubierto por la abstracción de navegación sola.
- **Canon XF-AVC MXF** (XL, cine): parser MXF/KLV completo, ajeno al motor ISO-BMFF. Baja prioridad (nicho cine).
- **Canon CRM / crx** (M-L, raw): contenedor ISO-BMFF reusable, pero códec propietario sin decoder libav → validación solo estructural por cabeceras piramidales FF01/02/03.

---

## 6. Riesgos y decisiones abiertas

### 6.1 Riesgos técnicos

| # | Riesgo | Mitigación |
|---|---|---|
| R1 | **Extracción Sony no byte-idéntica** (el bucle tiene ~15 locales interdependientes; cortar mal desincroniza la salida) | Mover código **verbatim** manteniendo nombres/orden; gate P0-P6 + selftest byte-idénticos **antes** de tocar lógica |
| R2 | **Fuga de detalles Sony al núcleo** (audio de cola 1850-1858; rechazo de rtmd in-buffer 1474-1506 dependen de estado local al bucle) | `commitGop(video_end)` explícito + test de audio con C2490; modelar bien commitGop/resync |
| R3 | **Localización de frames divergente** (heurística HEVC "preferir AUD vs parser vs expected" afinada para Sony con GOP fijo) | `locateFrames` **por-navegador**; el genérico usa length-prefix + IDR/IRAP, GOP variable, NO prefiere AUD |
| R4 | **Pérdida del oráculo en genérico** (POC+SPS-id+decoder NO distinguen fiable otro clip del mismo códec/params pegado encima) | **Regresión real**: documentarla como "confianza degradada" en el JSON, no ocultarla. POC wrap y GOP largo lo empeoran |
| R5 | **Fragilidad de la cadena length-prefix** (un u32 corrupto desincroniza todo aguas abajo; los start-codes se re-escanean, los prefijos no) | Resync nuevo "próximo NAL/IRAP creíble"; pieza que hoy solo existe para rtmd |
| R6 | **Audio no-PCM** (TS AC-3/AAC, Canon/GoPro/iPhone AAC): `audioLooksLikePcmS16be` no aplica a bitstream comprimido | Variante por sync de frame (0x0B77/0xFFF) + silencio = frame codificado. Codepath nuevo |
| R7 | **hvc1 params out-of-band**: si el perfil omite/desajusta el hvcC, el video no decodifica | Embeber `avcc_hvcc_extradata_b64` SIEMPRE + hard-gate del match en codec+resolución+bit_depth |
| R8 | **`gop_bytes` como clave de modo es VBR-dependiente**: modos de bitrate solapado se vuelven ambiguos | Banda [p10,p90] + desempate fps/resolución/audio + `sps_pps_signature`; confianza mínima; override con `-ref` explícito |
| R9 | **Síntesis de moov desde cero (TS)**: construir stts/ctts/stsz/stss/stsd válidos sin plantilla | Primer cut apoyado en referencia MP4; timescale=90000; POC ayuda a detectar reordenamientos rotos |
| R10 | **Sobre-diseñar la interfaz sin corpus real** (no hay muestras Canon/GoPro/iPhone en el banco; ni H.264 XAVC S validado) | Congelar la interfaz solo tras el primer navegador nuevo (TS); no añadir métodos especulativos |

### 6.2 Decisiones abiertas

1. **¿`FormatNavigator` para TS, o driver paralelo?** — **Decidido: driver paralelo `repairTs`.** TS necesita demux real (ES contiguo en temp), no encaja en el patrón "chunk que apunta al archivo". La abstracción `FormatNavigator` es para las familias ISO-BMFF (Sony + genérico). Reconsiderar solo si aparece una tercera familia con demux.
2. **¿Doble escritura a disco en TS?** — el mdat sintético temporal duplica los bytes de video de una imagen grande. Aceptable en primer cut (scratch). Optimización posterior: scatter-gather de payloads TS o streaming.
3. **¿Cuándo formalizar el perfil?** — el sub-bloque `navigator` deja placeholders reservados desde ya, pero solo se pueblan cuando cada navegador exista. No inventar campos que ningún código escribe.
4. **Corpus de prueba multi-marca** — bloqueante para cerrar Canon/GoPro/iPhone. Necesita muestras reales (R5/R6 HEVC IPB con LPCM y H.264 IPB con AAC; iPhone hvc1; GoPro con y sin GPS). Sin ellas no se puede validar de verdad.
5. **Prueba de oídos pendiente (Sony)** — el fix de emparejamiento por modo (`-refs`) está implementado pero falta que Juan confirme por el oído un clip modo B con audio real (clip 1 o 2 del censo flashE, referencia C2490). Arrastra a v0.2 como validación previa.

### 6.3 Honestidad sobre el esfuerzo

- **Fase 0 (extracción + abstracción): L.** Mecánica pero delicada; el valor es el gate de regresión.
- **Fase 1 (MPEG-TS): L.** Autocontenida, baliza densa, testbed generable por remux `-c copy`. **El mejor retorno por esfuerzo** — empezar aquí.
- **Fase 2 (genérico H.264): M-L.** Cierra v0.2; el resync length-prefix es la parte nueva y frágil.
- **Fase 3 (perfiles): L.** Refactor + serialización; arrastra ~260 líneas de estado sutil (gate byte-idéntico obligatorio).
- **Todo junto (los 3 navegadores + rutas de audio nuevas + parser PES): XL.** No prometer un "un solo Canon" ni cerrar familias sin corpus.

---

## 7. Tabla resumen de formatos investigados

| Formato / Familia | Contenedor | Códecs video | Baliza de navegación | Oráculo (sustituto del SMPTE rtmd) | Reuso del motor | Piezas nuevas | Factibilidad |
|---|---|---|---|---|---|---|---|
| **Sony XAVC** (actual) | ISO-BMFF | HEVC/H.264 | rtmd cada ~19456 B | Timecode SMPTE por-frame | — (es el motor) | — | ✅ Hecho |
| **MPEG-TS / AVCHD** (.TS/.MTS/.M2TS) | MPEG-TS (188/192/204) | H.264/HEVC | Byte `0x47` (densísimo, auto-sync) | PTS/DTS@90kHz + PCR@27MHz + continuity_counter | Todas las capas hoja + escritor | `detectTsPacketSize`, demux PES por PID, PAT/PMT, síntesis de moov, audio AC-3/AAC/LPCM-BD | **Alta** (el regalo) |
| **ISO-BMFF genérico** (iPhone, Canon MP4, DJI, Android) | ISO-BMFF | H.264/HEVC (AVCC/HVCC) | Ninguna in-band | Cadena length-prefix + IDR/IRAP + POC + decoder (**degradado**) | Todas las capas hoja + parser átomos | length-prefix walk, resync por NAL creíble, largesize/`wide`, audio AAC | **Media** (cierra v0.2) |
| **GoPro HERO** | ISO-BMFF | H.264/HEVC | FourCC `DEVC` GPMF (~1/s, variable) | TSMP monotónico + GPSU (UTC, opcional) | Genérico + capas hoja | Escáner GPMF, audio AAC, `.LRV`/`.THM` | **Media** |
| **Canon MOV/MP4** (R5/R6, familia 1) | ISO-BMFF | H.264/HEVC | Ninguna (CTMD no es escaneable) | POC + EMA bytes/frame + firmas SPS/PPS | Genérico + capas hoja | Audio AAC/LPCM sowt/in24; uuid Canon | **Media** |
| **Apple iPhone .MOV** | ISO-BMFF/QTFF (`qt  `) | HEVC (hvc1) / H.264 | Ninguna; NO inserta AUD | length-prefix + IRAP + POC (degradado) | Genérico + capas hoja | largesize/`wide`, HDR/HLG/DV (colr/dvcC), audio AAC silencio sintético | **Media** |
| **Canon CRM / crx** (familia 3) | ISO-BMFF | raw crx (propietario) | Cabeceras piramidales FF01/02/03 (débil) | Baliza débil de frame, sin timecode legible | Estructura de carving; parser átomos | Manejo crx; **sin decoder libav** (validación solo estructural) | **Baja** |
| **Canon XF-AVC** (familia 2, cine) | MXF (KLV) | H.264 (XF-AVC) | Keys SMPTE `06 0e 2b 34` (auto-sync fuerte) | Timecode SMPTE en system items | Solo capas hoja de códec | **Parser MXF/KLV completo** (motor ajeno al ISO-BMFF) | **Baja** (nicho, XL) |

**Lectura de la tabla:** el orden de ataque es MPEG-TS → ISO-BMFF genérico (con GoPro/Canon-MP4/iPhone como perfiles del mismo navegador) → CRM/MXF solo si hay demanda. Todo lo de columna "Reuso del motor" confirma la tesis central: **el valor del proyecto (tolerancia, honestidad, freeze) se preserva entero; solo se cambia la cabeza de navegación.**