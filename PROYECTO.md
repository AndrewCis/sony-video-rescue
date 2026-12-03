# Proyecto de rescate de video Sony — Pipeline, Roadmap y Estado

> Documento vivo. Última actualización: 2026-08-20.
> Un repo: `C:\work\untrunc-master` (motor + GUI en `gui/` + docs). Remoto **público** desde 2026-11-30: github.com/AndrewCis/sony-video-rescue (historial original, privado, en `sony-video-rescue-archivo`; ver `LEEME-PRIMERO.md` §Git).
> Distribuible listo: `C:\work\untrunc-master\dist\` (UntruncGui.exe + untrunc.exe estático + Qt).
>
> **Para retomar el proyecto desde cero: empieza por `LEEME-PRIMERO.md`, luego este
> documento (el qué/por qué/roadmap) y `BITACORA.md` (el cómo/hallazgos/trampas).**
> El trabajo abierto HOY está en **`PLAN-v0.5.md`**. `PLAN-v0.4.md` queda cerrado salvo
> su paso 15 (clonador en C++), que necesita hardware que falle.

---

## 1. Qué es esto y por qué existe

Herramienta de **rescate forense de video** para material de cámara Sony (XAVC).
Nació de un caso real: videos borrados de una tarjeta/disco, "recuperados" por
software genérico como cáscaras de ceros, e imposibles de abrir. La conclusión
—esos archivos concretos eran irrecuperables (ceros físicos)— llevó al objetivo
mayor: **una herramienta útil para el mundo que rescate video de archivos
parcialmente corruptos, fragmentos e imágenes de disco crudas**, con una
filosofía que ningún producto comercial ofrece:

> **Freeze beats glitch, and honesty beats both.**
> (Mejor congelar que mostrar basura; mejor decir la verdad que fingir magia.)

Punto de partida técnico: un fork de **untrunc** que Juan ya había modificado
para reparar RSV de Sony. Ese fork solo sabía reparar archivos *truncados*
(cortados al final). Todo lo demás en este documento se construyó encima.

El código llega hasta aquí en **tres fases**, medidas sobre `src/rsv.cpp`:

1. **untrunc de anthwlock / método de Ben** — 464 líneas. Repara RSV truncados, pero su
   bucle hace `break` en cuanto una posición no empieza con cabecera rtmd: **la primera
   irregularidad termina el rescate**. Cero lógica de reenganche.
2. **Juan + ChatGPT** (mar–jul 2026) — **+929**. Añade el **reenganche**, que es lo que
   rompe ese techo. Evidencia: `C7573.RSV` (21,7 GB) reparado a **29 min 38 s / 42.645
   fotogramas** de 4K con 125 ms de desfase A/V en toda la media hora.
3. **Este proyecto** (jul–ago 2026) — **+1.744**. Tolerancia al contenido *dañado*: POC,
   validación por decodificador, freeze de la línea de tiempo, rescate de audio, carving.

La medición del 8 de agosto de 2026 contó unas 24.500 líneas en el repositorio.
Desde la medición anterior se habían incorporado el extractor, mp4meta y el clonador.
Detalle y fuentes en `BITACORA.md` §1.

**Diferenciadores frente a lo que existe:**
- untrunc clásico: solo truncamiento; corrupción a mitad de archivo lo rompe.
- Herramientas comerciales (Stellar, Repairit…): opacas, caras, sin decir qué se perdió.
- FFmpeg: decodifica tolerando errores, pero no reconstruye índices ni entiende la cámara.
- **Nadie** hace bien: fragmentos carveados + regiones sobrescritas + línea de
  tiempo preservada + informe honesto del daño. Ese es el hueco que llenamos.

### Créditos de desarrollo

**Juan Cisneros** dirige Sony Video Rescue y desarrolló las funciones principales
de rescate con **ChatGPT (OpenAI)**, incluido el reenganche de Sony RSV.
**Claude Code (Anthropic)** ayudó a desarrollar muchas funciones adicionales,
ejecutar las pruebas y documentar los resultados.

---

## 2. Dónde estamos (mapa de versiones)

| Versión | Alcance | Estado |
|---|---|---|
| **v0.1 — Sony XAVC** | Banco de pruebas, mapa de daño, rescate parcial, freeze+audio, informe JSON | ✅ **Completa y superada** |
| **v0.2 — ISO-BMFF genérico** | Paridad H.264, perfiles de cámara, multi-marca | ✅ ~95% (tolerancia genérica, huecos de línea de tiempo, validación por decodificador, carving genérico y perfiles de cámara — todo verificado en banco; queda validar H.264 con un XAVC S real) |
| **v0.3 — Entrada universal** | Archivo/fragmento/imagen por la misma tubería; MPEG-TS | ✅ ~90% (las tres entradas — fichero, rango, imagen — con las tres familias: Sony `-rsv-*`, MPEG-TS `-ts-*`, genérico `-mp4-*`) |
| **v0.3b — Rescate del MEDIO** | Clonar un disco moribundo y recuperar guiado por contenido | ⚠️ ~55% (clonador ✅ y **extractor con nombres `-extract` ✅**, los dos verificados sobre un disco real; el informe de daño sale como subproducto del extractor. Faltan el plan por valor y el clonador en C++ — ver `DISENO-v0.3-RESCATE-MEDIO.md`) |
| **v0.3c — El programa se comprueba solo** | Autoverificación tras reparar, `-verify`, elección automática de referencia, firma de MODO | ✅ **Completa** (cada pieza nace de un fallo real del rescate; arnés byte-idéntico + banco de censo propio) |
| **v0.4 — Endurecido y con vista** | Once arreglos de corrección; segmentador H.264 sin AUD y reconstrucción desde el recorrido; plan por valor; módulo de censo; la GUI con diez modos | ✅ ~95% (**bloques 1 y 2 completos**, GUI incluida. `-avc-rebuild` lleva a c0876 de **0 % a 1767 MB**. Falta el clonador en C++ y lo que solo cierra el ojo de Juan. Ver `PLAN-v0.4.md`) |
| **v0.5 — Lo que se leía sin dar error** | Segmentador H.264 de 189 a **381 de 435** ficheros sanos exactos; **audio** en `-avc-rebuild` sacado de los huecos del recorrido; la comprobación dice **en qué segundo** falla; informe de **los megabytes que el disco no pudo leer**; **los nombres y fechas ORIGINALES**, sacados de las entradas de directorio del propio disco (`-fs-names`); y **el mapa del medio** — la ventana que enseña el disco entero, deja bajar hasta los bytes y convierte las marcas en el plan de relectura | ✅ (siete capacidades sin plan previo, salidas de perseguir una cifra mal medida y de dos preguntas de Juan. Trampas 96-131. Ver `PLAN-v0.5.md` y `DISENO-APARIENCIA.md`) |
| **v1.0 — Para el mundo** | GUI, docs, GitHub, biblioteca de perfiles | ⚠️ ~60% (GUI ✅, docs ✅, GitHub ✅ público; falta la biblioteca comunitaria de perfiles —alojamiento y licencia—; la GUI ya expone todo) |

**Resumen honesto:** avanzamos en profundidad antes que en anchura, porque el
caso real (Sony) mandaba. La v0.1 quedó más profunda de lo prometido y funciona
de punta a punta. Publicar en GitHub ya está hecho (repo público desde 2026-11-30). El camino a
v1.0 pasa hoy por **un solo desafío grande** —el segmentador H.264 sin AUD, que
es lo que impide generalizar de verdad más allá de las balizas Sony (paso 9 de
`PLAN-v0.4.md`)— más un trámite de 10 minutos de Juan: validar H.264 con un clip
XAVC S real.

**Y una advertencia que conviene no maquillar:** el arnés solo ejercita Sony HEVC.
Cuando un cambio sale "byte-idéntico", eso significa *"no rompí lo que el banco
mira"*, **no** *"está verificado"*. Los caminos genérico, TS, `-extract`, `-verify`
y perfiles no tienen banco propio todavía.

---

## 3. Capacidades actuales (lo que antes NO podía)

El untrunc original hacía **una** cosa: reparar un RSV truncado con una
referencia. Todo lo siguiente es nuevo:

### Tipos de daño que ahora entiende
- ✅ RSV truncado (apagón) — lo que ya hacía
- ✅ MP4 **finalizado** dañado (no solo RSV)
- ✅ **Índice destruido** (átomo `moov` perdido) → recuperación 100%
- ✅ **Regiones sobrescritas en medio del archivo**: por ceros, por texto/
  documentos, o por **otro video encima** (el caso que motivó todo)
- ✅ Archivos fragmentados o mezclados con datos ajenos en un disco

### Inteligencia nueva
- **Timecode SMPTE del rtmd como oráculo**: los paquetes de metadatos Sony
  llevan HH:MM:SS:FF (bytes 13-17). Se usa para: expulsar pedazos de otros
  clips sobrescritos, medir huecos con precisión de frame, y agrupar fragmentos
  dispersos de una misma toma.
- **Validación a nivel de códec** (HEVC + H.264): estructura NAL, conteo de
  slices, y **POC (picture order count) por slice** — un slice ajeno que "parece
  válido" pero referencia el frame equivocado se detecta y se corta.
- **Patrones aprendidos de la referencia**: histogramas de slices y POC por
  posición del GOP se **siembran desde el archivo sano** antes de tocar el
  dañado → protección desde el primer GOP (sin punto ciego de arranque).
- **Decodificador en modo estricto** (`AV_EF_EXPLODE`): el daño de bitstream se
  reporta en vez de ocultarse con concealment.
- **Recorte preventivo**: al truncar un GOP se corta un frame extra hacia atrás
  (el sample "rozado" que contiene el inicio de la región decodifica basura
  válida-en-apariencia).

### Preservación y honestidad
- **Nunca desincroniza**: cada hueco de video se cubre congelando el último
  frame válido (vía stts por muestra); cada hueco de audio se rellena con
  silencio apuntado a un run de ceros del propio archivo. Duración y sync A/V
  exactas de punta a punta, siempre.
- **Audio anti-ruido**: chunks PCM cuyos bytes parecen datos comprimidos (video
  ajeno sonando como ruido a todo volumen) se reemplazan por silencio.
- **Informe JSON de daños** junto a cada salida: cada evento (tipo, GOP, offset
  físico, frames, rango de tiempo del clip en ms, si el audio sobrevivió).
- **Compactado**: el MP4 de salida contiene solo los bytes referenciados → su
  peso refleja lo que realmente sobrevivió.
- **Sin falsos positivos de éxito**: si no hay nada recuperable (cáscara de
  ceros), no escribe un MP4 vacío "negro" — solo el informe, con aviso claro.

---

## 4. Los cuatro modos

| Modo | Comando | Qué hace | Cuándo usarlo |
|---|---|---|---|
| **Reparar** | `untrunc -n -rsv-ben <ref.mp4> <dañado>` | Un archivo enfermo + un clip sano de la misma cámara → video reparado + informe | El paciente es *un archivo* (RSV o MP4) |
| **Escanear** | `untrunc -rsv-scan <imagen>` | Sin referencia: censa qué grabaciones Sony sobreviven en un blob/imagen cruda (cuántas, timecode, duración, cuáles son la misma toma). No modifica nada | "¿Queda algo de mis videos en este disco?" |
| **Carve** | `untrunc -n -rsv-carve <ref.mp4> <imagen>` | Censo + reconstruye cada grabación como su propio MP4, fusionando fragmentos dispersos (huecos congelados) y descartando lo ajeno | Rescatar todo lo rescatable de un disco revuelto |
| **Extraer** | `untrunc -extract -dst <dir> <imagen>` | Convierte el censo en una **biblioteca con nombres reales**: fecha de grabación, cámara, resolución y el daño medido en el propio nombre | Ya tienes el censo y quieres los archivos usables, no rangos de bytes |

### El modo Extraer (v0.3b, pieza D)

Lo que resuelve: el censo deja N rangos de bytes anónimos dentro de una imagen. Esto
los saca a ficheros que un humano puede usar.

```
untrunc -extract -dst P:\videos -dst-more C:\videos \
        -damage-map <imagen>.mapa.txt <imagen>
```

- Lee el `moov` **desde dentro de la imagen** (unos cientos de KB por clip) para
  decidir el nombre antes de copiar nada: los datos se leen una sola vez.
- Nombra `AAAA-MM-DD_HH-MM-SS[_camara][_WxH]_cNNNN[_daño].EXT`. La etiqueta `cNNNN`
  es el índice del censo, así que el nombre siempre se puede cruzar con el informe.
- La fecha sale de `com.apple.quicktime.creationdate`/`©day` si existen (llevan la
  hora local de la cámara) y del `mvhd` como respaldo. **Comprobado en el caso real:**
  cuando las dos existen y no coinciden, la del `mvhd` es la fecha de *copia* y la de
  QuickTime la de *grabación* — por eso manda la cadena de texto.
- Solo pone la cámara si de verdad la sabe. `mp42`, `isom`, `qt  ` son marcas de
  contenedor, no de fabricante.
- Extensión según lo que es: `qt  `→`.MOV`, `crx `→`.CR3`/`.CRM`, resto `.MP4`.
- Con el mapa del clonado añade el daño **medido**: `_huecos-3pct`, `_DANADO-32pct`,
  `_incompleto`. Los estructuralmente rotos van a `para-reparar/` del destino que tenga
  hueco. Sin corchetes ni `%` a propósito: PowerShell trata `[ ]` en `-Path` como clases
  de caracteres y cmd.exe abre variables con `%` (BITACORA §3 trampa 47).
- Reparte entre varios discos (`-dst-more`) y se puede reanudar: lo ya extraído se
  salta solo, comparando por la etiqueta `cNNNN` y el tamaño.
- Emite `<imagen>.extract.csv` con todo lo anterior por clip (esto es, de hecho, el
  **informe de daño** de la pieza B).
- `-dry-run` enseña los nombres sin escribir un solo byte.

### Autoverificación: el programa se comprueba a sí mismo (v0.3c)

Nace de un patrón: **todo lo que salió mal en el rescate real tenía la información en el
log y nadie la usaba.** Un clip se recuperó al 6 % y el número pasó desapercibido una hora;
otro salió con el decodificador quejándose en cada fotograma y hizo falta abrirlo en VLC
para descubrir que era una pantalla gris.

Ahora, después de **cada** reparación (los tres caminos: Sony, MPEG-TS y genérico):

```
comprobacion: 459 fotogramas de ~454 que habia; decodificados 400+ (muestra), errores 0
el resultado abre y decodifica limpio
```

y cuando algo no cuadra, lo dice y propone qué hacer:

```
comprobacion: 111 fotogramas de ~1865 que habia; decodificados 111, errores 0
AVISO: solo se recuperaron 111 de ~1865 fotogramas que habia
  que probar: otra referencia (mira '-fingerprint' de las dos: el peso por fotograma debe
  parecerse), o '-rsv-carve' si el fichero perdio el indice
```

Dos preguntas independientes: **¿salió todo?** (tamaño ÷ peso por fotograma del roto, frente
a lo que declara el resultado) y **¿se ve?** (se decodifica una muestra de 400 fotogramas).
Se apaga con `-no-check`.

### Elegir la referencia sin ayuda — `-ref-auto` / `-repair-auto`

El requisito más duro de la herramienta es tener una referencia sana de la misma cámara y
el mismo modo. En un rescate la biblioteca recuperada **es** el almacén de referencias,
pero tiene mil ficheros. Embudo de tres pasos, del más barato al más caro:

1. 64 KB por candidato → marca del `ftyp` + firma de fabricante + **vecindad en el disco**
   (la etiqueta `cNNNN` del nombre: los clips contiguos se grabaron seguidos). Criba masiva.
2. **peso por fotograma** sobre los supervivientes. Es el que separa modos, y es criba
   dura: más de 2,5× de diferencia se descarta. Aquí muere el caso del proxy de baja
   resolución.
3. **Si la huella no sabe decidir, se prueba.** Hay familias enteras donde se queda muda:
   los `.MOV` sin AUD no dan peso por fotograma y su marca (`qt  `) no distingue nada, así
   que todos los candidatos empatan. Devolver ese empate como si fuera una elección sería
   fingir. Se intenta la reparación **en seco** con cada candidato y se cuentan los
   fotogramas — la única prueba que no se puede falsear. Escala de cuatro en cuatro si
   ninguno saca nada, y si al final ninguno sirve **lo dice**.

Medido sobre los cuatro clips que quedaban del rescate: el paso 3 encontró referencias
mejores que las halladas a mano (3705 fotogramas frente a 323) y recuperó dos clips 4K que
estaban a cero.

```
untrunc -ref-auto    <dir_de_sanos> <roto>   # solo enseña la lista ordenada
untrunc -repair-auto <dir_de_sanos> <roto>   # repara con la primera y se autocomprueba
```

Medido sobre 559 vídeos reales: **2 segundos**, y elige las ocho referencias correctas
descartando las de la misma cámara y firmware pero otra resolución (el caso del gris).

### `-verify`: comprobar una biblioteca extraída

```
untrunc -verify -dst <dir> [-dst-more <d2,d3>] <imagen>
```

Compara **por tamaño** cada fichero con el censo. No por presencia: un fallo de escritura
deja el fichero a medias con su nombre correcto, y contar ficheros decía "1015 de 1015"
cuando eran 1012 buenos y 3 truncados.

Flags auxiliares: `-rsv-nofill` (desactiva la preservación de línea de tiempo,
para comparaciones A/B), `-vv` (log detallado), `-dst <dir>` (carpeta de salida),
`-carve-only <i,j,..>` (con `-rsv-carve`: reconstruir solo las grabaciones que
contienen esos índices del censo — recuperar clips específicos sin el maratón
completo), `-refs <f1,f2,..>` (con `-rsv-carve`: referencias extra; cada clip se
empareja con la referencia de su mismo modo de grabación por tamaño de GOP —
**clave para recuperar audio en tarjetas multi-modo**), `-selftest` (autotest
adversarial de los parsers de bits HEVC).

La GUI (`UntruncGui.exe`) envuelve los cuatro modos (reparar / escanear / rescatar
imagen / crear perfil) con selector de motor (automático/Sony/TS/genérico, con
detección de formato al elegir el fichero), reparación por biblioteca de perfiles,
tolerancia opcional, log en vivo, y el panel **"Mapa del daño"** que pinta cada
informe como barra de línea de tiempo con colores y tooltips.

---

## 5. Arquitectura / Pipeline

El corazón vive en **`src/rsv.cpp`** (~3.100 líneas); módulos propios además:
`rsv_ts.cpp` (MPEG-TS), `mp4carve.cpp` (carving genérico), `profile.cpp` (perfiles),
`mp4meta.cpp` + `extract.cpp` (extractor) — otras ~3.100 líneas — y la GUI en `gui/`.
El resto es el untrunc heredado (parser de átomos MP4, tracks, escritura).

### Tubería de una reparación (`repairRsvBen`)
```
1. Parse de la referencia sana  →  parámetros del códec (SPS/PPS/hvcC),
                                    timescale, ratios audio/video/rtmd,
                                    SIEMBRA de histogramas (slices+POC por pos)
2. Auto-detección               →  tamaño de paquete rtmd, frames por GOP
3. Walk GOP por GOP:            (opcionalmente confinado a un rango [start,end))
     a. contar paquetes rtmd + leer su timecode
     b. validar continuidad de timecode → expulsar bloques ajenos,
        medir/congelar huecos de GOPs destruidos
     c. localizar frames (AUD + parser de access units)
     d. análisis estructural por sample (NAL, slices, POC, colas de basura)
     e. validación por decodificador (libavcodec estricto)
     f. truncar en el primer sample sospechoso (−1 preventivo)
     g. emitir video válido; congelar lo perdido (stts); coser audio o silencio
4. Compactar mdat               →  excluir todo byte no referenciado
5. Escribir MP4 + informe JSON  (o solo informe si no hay nada)
```

### Tubería de carving (`rsvScanImage` + driver `-rsv-carve`)
```
1. Escaneo de la imagen         →  islas de paquetes rtmd → bloques → clips
                                    (agrupados por continuidad de timecode)
2. Detección de continuaciones  →  clips que son fragmentos de una misma toma
3. Por cada cadena de clips:    →  repairRsvBen confinado al rango de la cadena
                                    (el walker rechaza intrusos y congela huecos)
4. Salidas                      →  <imagen>_fixed-rsvBen_clipN.MP4 + report.json
                                    + <imagen>.clipmap.json (censo)
```

### Piezas clave y lecciones aprendidas (para no repetir errores)
- `constant_duration_` debe resetearse a −1 al primer freeze, o `fixTimes()`
  ignora las duraciones por muestra.
- El campo u16 del rtmd NO es un contador lineal: es **frames módulo fps** del
  timecode (rompe en el wrap 23→0). Convertir a frame absoluto con HH:MM:SS.
- POC con `log2_max_poc_lsb=16` usa valores **negativos** en leading pictures
  (0xFFFE = −2) → el chequeo de rango debe centrar con signo.
- El EMA bytes/frame se mide **bloque-inicio a bloque-inicio**, no entre
  paquetes adyacentes (esos difieren en 1 frame, no en un GOP).
- El audio "assumed tail" del último GOP apuntaba a `file_size - chunk`, que en
  un MP4 finalizado es el moov+XML → ráfaga de ruido al final de TODA
  reparación. Ahora se toma tras el último frame de video.
- untrunc se linkea **`-static`**: su runtime MinGW (msys64) chocaba con el de
  Qt (mingw1310) al convivir en la misma carpeta.

---

## 6. Roadmap detallado

### ✅ v0.1 — Sony XAVC (COMPLETA)
- [x] Banco de pruebas sintético (7 pacientes desde C7418 + arnés de medición)
- [x] Mapa/informe de daño (JSON por reparación)
- [x] Rescate parcial de GOPs (truncado en el primer sample malo)
- [x] Preservación de línea de tiempo (freeze vía stts)
- [x] Rescate de audio PCM + silencio sintético
- [x] Validación por timecode rtmd (anti-fantasmas, medición de huecos)
- [x] Validación POC (por AU y por slice) + siembra desde la referencia
- [x] Anti-glitch: decoder estricto, IRAP a mitad de GOP, recorte preventivo
- [x] Audio anti-ruido (heurística de verosimilitud PCM)
- [x] Carving: scan de islas + carve por clip + fusión de continuaciones
- [x] Compactado del mdat de salida
- [x] GUI con mapa de daño visual
- [x] Verificado visualmente por el usuario (5 rondas VLC, cero glitches)
- [x] **Auditoría adversarial multi-agente + hardening** (2026-07-06): 6 revisores
  paralelos + verificación → 11 bugs confirmados en 4 causas raíz (todos en
  caminos de entrada malformada, ninguno en el happy path). Arreglados: lector de
  bits `BitReader` con control de límites para los parsers HEVC (mata 7 hallazgos
  de lectura fuera de rango), tamaño de frame acotado al buffer de 128MB, guard
  RAII para libavcodec en excepciones, int64+guarda-div0 en freeze/fps. Autotest
  `untrunc -selftest` (~10.700 entradas adversariales, cero crashes) + suite de
  regresión byte-idéntica.

### ⚠️ v0.2 — ISO-BMFF genérico (SIGUIENTE GRAN BLOQUE)

> **Diseño detallado en `DISENO-v0.2.md`** (generado por workflow multi-agente): la
> abstracción `FormatNavigator`, los dos regímenes de navegación (baliza-densa vs
> codec-driven), el roadmap por formato empezando por MPEG-TS ("el regalo"), perfiles
> de cámara, y los riesgos. Es el plan de implementación de todo lo de abajo.

- [~] **H.264 en paridad**: código escrito, sin regresiones — **falta validar
  con un clip XAVC S real** (Juan debe grabar: MENU → Formato de archivo →
  XAVC S; los "XAVC HS" son HEVC). ~80%.
- [x] **Multi-marca (Canon/DJI/GoPro/iPhone)** — resuelto midiendo antes de construir:
  el camino **clásico** de untrunc ya reconstruye bien un MP4 genérico (moov perdido →
  100%); lo que faltaba no era un navegador nuevo sino **llevarle las capas de
  tolerancia** del camino Sony. Hoy `-tolerant` valida cada muestra (estructural + POC),
  descarta hasta el siguiente keyframe sano y congela para conservar la línea de tiempo.
- [x] **Huecos de la línea de tiempo** (`restoreTimelineHoles`): el tiempo destruido ya
  no desaparece del clip — se mide por cobertura de bytes, se estima con el ritmo local
  y se congela **la misma cantidad en todas las pistas**, que es lo que conserva el sync.
- [x] **Validación por decodificador** (`-tolerant-deep`): decodifica GOP a GOP con
  `AV_EF_EXPLODE`; por defecto solo los GOPs que tocan el daño, con `-tolerant-deep` todos.
- [x] **Carving genérico** (`-mp4-scan` / `-mp4-carve`): encuentra MP4/MOV dentro de una
  imagen cruda por balizas `ftyp`/`mdat`/`moov`, incluso sin cabecera.
- [x] **Perfiles de cámara** (`-profile-save`): un perfil **no puede ser un JSON de
  parámetros** — `parseHealthy()` abre la referencia por ruta con libavformat y
  `genDynPatterns()` aprende de sus **bytes reales**. Un perfil es un **MP4 corto y
  válido** de la misma cámara y modo, que se pasa como referencia sin código nuevo.
  Medido: 12 y 24 MB degradan el resultado (391 frames); **48 MB reproduce exactamente**
  el de la referencia completa (408 limpios). O sea: un perfil pesa MB, no KB — dato
  clave para diseñar la biblioteca comunitaria. Cada perfil se **verifica al crearse**
  (se repara un recorte del original con el perfil y con la referencia, y se comparan
  los fotogramas **decodificados**); el veredicto es graduado y honesto.
- [x] **Biblioteca de perfiles y emparejador** (`-fingerprint`, `-profile-index`,
  `-profile-match`, `-profile-repair`): quita el requisito más duro de la herramienta —
  ya no hace falta tener una referencia sana propia. El emparejador saca la huella del
  fichero roto (funciona **sin moov**: ftyp, balizas rtmd, retícula TS, parámetros del
  bitstream), puntúa cada perfil **explicando cada punto**, y `-profile-repair` elige
  además el **camino** correcto (Sony / MPEG-TS / genérico). Verificado: P6 sin moov →
  912 frames, el mismo número que con la referencia de 512 MB.
- [ ] Corpus de prueba multi-marca con clips REALES (hoy el banco genérico se fabrica
  remuxeando los clips Sony: `testbed/make-generic-patients.ps1`). Falta material de
  Canon/DJI/GoPro/iPhone de verdad.

### ⚠️ v0.3 — Entrada universal (PARCIAL, nos adelantamos)
- [x] Archivo corrupto, RSV, MP4 finalizado o imagen de disco cruda por la
  misma tubería (lado Sony).
- [x] Fusión de fragmentos dispersos de una misma toma.
- [x] **Validado sobre medio REAL** (2026-07-07): imagen cruda de un pendrive exFAT
  de 28.9GB (formateado→clips Sony→borrados→pisados con videos nuevos). Censo:
  13 grabaciones supervivientes, ~21GB/~57min. Carve de clip real de 6min cosido
  de 373 regiones no contiguas (fragmentación exFAT real), sync exacta. Ver
  BITACORA.md §5.
- [x] **Auto-emparejamiento de referencia por modo** (el fix del audio): `-rsv-carve`
  acepta `-refs a,b,c` y asigna a cada clip la referencia de su mismo modo de grabación
  (por tamaño de GOP). Verificado por oído por Juan. Ver BITACORA.md §6-7.
- [x] **MPEG-TS / AVCHD** (.MTS/.M2TS) — "el regalo": `-ts-probe`, `-ts-demux`,
  `-ts-repair`, `-ts-scan`, `-ts-carve`. Rejilla 188/192/204 con puntuación por
  longitud de racha, PAT/PMT con CRC-32 validado y reintento entre copias, PES→ES con
  resync, rechazo de clips ajenos por PTS, y síntesis de moov con `ctts` desde PTS−DTS.
- [x] Que la tubería universal sirva a las otras marcas: `-mp4-scan` / `-mp4-carve`
  cierran el hueco para MP4/MOV genéricos (iPhone, GoPro, DJI, Canon, Android).

### ⚠️ v1.0 — Para el mundo
- [x] GUI (con mapa de daño — más completa de lo prometido).
- [x] Documentación técnica (README_RSV_PATCH.md + este documento).
- [x] **Publicar en GitHub**: repo **público** `AndrewCis/sony-video-rescue` desde el
  2026-11-30, un solo repositorio con motor + GUI (`gui/`) + banco de pruebas +
  documentación, con licencia **GPL** heredada de untrunc. El historial se limpió de datos
  personales antes de abrirlo (ver `LEEME-PRIMERO.md` §Git).
- [ ] **Exponer lo nuevo en la GUI** — ⚠️ **esta entrada estaba mal y la investigación del
  16-08 lo comprobó contra el código**: la GUI ya tiene **cuatro** modos y ya invoca
  `-tolerant`, `-tolerant-deep`, los tres `-*-scan`, los tres `-*-carve`, `-profile-save`,
  `-profile-repair` y `-fingerprint`. Lo que de verdad **falta** es la cosecha de
  v0.3b/v0.3c: `-extract` (+`-dst-more`/`-reserve`/`-damage-map`/`-dry-run`), `-verify`,
  `-ref-auto`, `-repair-auto`, `-no-check`, `-carve-only`, `-refs`, `-profile-index`,
  `-profile-match`, `-profile-quick`, `-ts-probe` y `-ts-demux` — ninguno aparece en
  `buildArguments()`. Diseño completo con evidencia en
  `casos/investigacion-2026-08-16/` (agente 1). → paso 14 de `PLAN-v0.4.md`.
- [ ] **Biblioteca comunitaria de perfiles de cámara**: el motor ya está (`-profile-save`
  + `-profile-index` + `-profile-match` + `-profile-repair`, verificados). Falta la parte
  no técnica: **alojar** decenas de MB de vídeo real por cámara y modo, y decidir bajo qué
  licencia se aportan. Los números medidos que acotan la decisión (y que faltaban aquí):
  - **Tamaño**: un perfil útil pesa **~60-120 MB** (genérico de 108 MB → 63 MB; Sony C2490
    de 128 MB → 59-64 MB; Sony C7418 de 512 MB → 118 MB). Y es por cámara **Y modo de
    grabación**, no por cámara: con 5-20 modos útiles salen **0,5-2 GB por modelo**.
  - **Dónde NO cabe**: GitHub corta en **100 MB por fichero** y los perfiles caen justo en
    ese borde. GitHub Releases (2 GB por fichero, gratis) sirve; Git LFS es de pago pasando
    1 GB.
  - **Licencia**: la GPL heredada cubre el **código**, no el material. Un perfil aportado
    necesita algo tipo **CC0** y material neutro (una pared, una carta de ajuste) con los
    metadatos limpiados — no metraje personal de nadie.
  - **Lo que evita trabajo inútil**: si la descarga es **manual**, no hace falta ni una
    línea de código nueva — `-profile-repair` ya funciona sobre una carpeta y un perfil se
    pasa como referencia (trampa 34). untrunc hoy no tiene NADA de red, y añadirla es
    superficie de ataque nueva. La descarga automática es una decisión aparte, no un
    requisito.
  - **Falta una convención de nombres legible** ("Sony A7S III — XAVC S-I 4K 25p"): el
    emparejador va por firmas técnicas, pero quien navega la biblioteca necesita el nombre.
    Hoy `profile.cpp` toma el nombre del fichero menos 13 caracteres.
- [ ] Documentación para público general (guía de usuario, no solo técnica).

---

## 7. Backlog de ideas aprobadas (más allá de v1.0)

Ideas que discutimos y queremos hacer, para tener presentes:

- **La interfaz visual del medio** (2026-08-20) — el mapa del disco y el visor de bytes
  conviviendo en una sola superficie, con una **lupa** de tres aumentos que va de «aquí
  empieza *escena-a.MOV*» al volcado hexadecimal sin cambiar de pantalla, y marcas
  fijadas que **son** el plan de relectura que `-recovery-plan` ya calcula. Especificado
  entero en **`DISENO-APARIENCIA.md`**: dirección visual elegida, las dos pieles al valor
  exacto, el divisor que absorbe cuatro disposiciones en un mecanismo, y los números de
  cuánta precisión gana el mapa según su forma (de 18,2 GB por celda a 2,3 GB sin ocupar
  un píxel más). Los datos ya existen todos en el motor; falta la superficie que los
  dibuje. **Es el trozo de GUI más grande que se ha planteado el proyecto y no debería
  adelantar a la 1.0.**

- **Frames negros reales** (v0.1 fase 4, descartada a propósito): el freeze
  resultó mejor y más compatible. Solo si algún día se quiere el efecto
  "pantalla negra" en vez de congelado — requiere recompilar FFmpeg con
  encoder, o NALs grises artesanales (difícil con HEVC 10-bit 4:2:2).
- **Detección de discontinuidad por timecode en clips desordenados**: cuando la
  herramienta de recuperación reensambló clusters fuera de orden. Defensa
  parcial ya existe (resync); la completa usaría timecodes rtmd para detectar
  saltos hacia atrás.
- **Compactar bytes foráneos en cadenas fusionadas** — hecho en v0.1, pero
  revisar el caso de cadenas muy fragmentadas.
- **Reporte de pérdidas como rangos de tiempo humanos** en la GUI ("perdiste
  00:03:12–00:03:14") — el dato ya está en el JSON, falta mostrarlo como texto
  además de la barra.
- **Modo lote**: procesar una carpeta entera de archivos dañados de una vez.
- **Estimación de "salud" antes de reparar**: una pasada rápida que diga "este
  archivo tiene ~15% de daño, esperá recuperar ~85%" antes de correr todo.
- **Escaneo directo de medio físico** (`\\.\PhysicalDrive`): apuntar el scan a
  un disco/SD conectado sin hacer imagen primero (solo lectura, sin riesgo).
- **Auto-emparejamiento de referencia por modo** (ver §6 v0.3): el fix de raíz para
  recuperar audio de tarjetas con clips de varios modos de grabación.
- **Recuperación de audio multi-layout** (más profundo): si algún modo guarda el
  audio fuera del interleave por-GOP, localizarlo por firma en vez de por offset fijo.

---

## 8. Referencia técnica

### Build del motor (Windows / MSYS2)
```bash
MSYSTEM=MINGW64 bash -lc "cd /c/work/untrunc-master && make untrunc-60 -j8"
# produce untrunc-60.exe (estático)
```
Requiere el árbol de FFmpeg 6.0 en `ffmpeg-6.0/` (el makefile lo descarga y
configura — solo decoders, sin encoders). Toolchain: `C:\msys64\mingw64\bin\g++`
+ `C:\msys64\usr\bin\make` (no están en PATH).

### Build de la GUI (Qt 6.11 headless) — está en la subcarpeta `gui/`
```powershell
cmake -S C:\work\untrunc-master\gui -B C:\work\untrunc-master\gui\build-cli -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\6.11.0\mingw_64 `
  -DCMAKE_C_COMPILER=C:/Qt/Tools/mingw1310_64/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=C:/Qt/Tools/mingw1310_64/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=C:/Qt/Tools/Ninja/ninja.exe
cmake --build C:\work\untrunc-master\gui\build-cli
# OJO: cerrar la GUI antes de copiar el exe a dist (queda bloqueado)
```

### Distribuible
`C:\work\untrunc-master\dist\` = UntruncGui.exe + untrunc.exe (estático) + DLLs
de Qt (vía windeployqt). Acceso directo en escritorio: "Untrunc Rescate NUEVO".

⚠️ **`dist/` no se actualiza solo, y nadie avisa cuando se queda atrás.** El
2026-08-16 se descubrió que servía un binario de **hace siete versiones**: sin
`-ref-auto`, `-repair-auto`, `-verify` ni `-no-check`. O sea que todo v0.3b y
v0.3c estaba construido, verificado y commiteado… y la GUI no podía llamarlo.
**Regla: cada tanda que toque el motor termina copiando el `.exe` a `dist/`**, y
se comprueba con `dist\untrunc.exe -V` + un `-h` que liste los comandos nuevos.

### Banco de pruebas (`testbed/`)
- `make-patients.ps1` — 7 pacientes dañados desde C7418 + mapa de GOPs.
- `run-harness.ps1` — corre la reparación sobre todos y emite tabla comparativa.
- `make-carving-image.ps1` — imagen de disco sintética (fragmentos de 2 clips +
  relleno) para probar scan/carve.
- `make-carving-image2.ps1` — imagen sintética FRAGMENTADA + entrelazada (clusters
  32KB, estilo exFAT) para probar el carving realista.
- `tools/` — scripts forenses de diagnóstico (análisis de interleave, endianness de
  audio, parser de moov, etc.). Ver `tools/README.md`.

### Archivos de referencia reales
- `testbed/original/C7418.MP4` — clip sano Sony (hvc1 + twos PCM + rtmd @19456).
  Modo A (GOP ~12.68MB, alta tasa). **Audio casi-silencioso** (por eso el audio no
  se probó de verdad hasta el test con C2490).
- `testbed/original/C2490.MP4` — otro clip sano. Modo B (GOP ~6.3MB, baja tasa).
  **Audio AUDIBLE** — la referencia clave para probar recuperación de audio.
- (NO están en git por tamaño; el .gitignore excluye `testbed/original` y
  `testbed/carving`. Copias en las carpetas OneDrive de Juan — ver BITACORA.md §8.)

### Resultados actuales del banco (última corrida)
| Paciente | Daño | **GOPs tocados** | Frames reales | Congelados | Sync | Peso |
|---|---|---|---|---|---|---|
| P0 control | 0% | 0 | 912 | 0 | exacta | 463.8 MB |
| P1 ceros 3×8MB | 5.2% | **5** | 832 | 80 | exacta | 425 MB |
| P2 ceros disperso | 2.6% | **17** | 686 | 227 | ±41ms | 356.6 MB |
| P3 video ajeno | 3.5% | 4 | 847 | 65 | exacta | 433.7 MB |
| P4 texto | 1.3% | 5 | 846 | 66 | exacta | 432.3 MB |
| P5 pesado | 15.8% | 30 | 357 | 507 | exacta | 193.5 MB |
| P6 moov destruido | 0.09% | 0 | 912 | 0 | exacta | 463.8 MB |

> **Léela por la columna del medio.** P2 tiene **la mitad** de bytes dañados que P1 y pierde
> **el doble** de vídeo, porque lo que importa es cuántos GOPs tocas, no cuántos bytes: **la
> unidad de pérdida es el GOP** (bitácora, trampa 79). De ahí la regla de pronóstico que se
> usó todo el proyecto: pocas regiones grandes sobrescritas = mejor caso; corrupción fina
> esparcida = peor caso. Sirve para decirle a alguien qué esperar **antes** de reparar nada.
> (La columna sale de `testbed/results/summary.md`, que la calcula el propio arnés.)

---

## 9. Próximos pasos recomendados (orden sugerido)

> **El plan detallado, con los criterios de orden y las medidas de cada paso, está en
> `PLAN-v0.5.md`.** Aquí queda solo el resumen y lo que ya se cerró.

**Hecho y cerrado** (no lo rehagas):
1. ✅ **Auto-emparejamiento de referencia por modo** (`-refs`). Verificado: clip 3
   (GOP ~7.1MB) elige C2490 (~6.7MB) sobre C7418 (~12.5MB). **Prueba de oídos de Juan
   ✅ hecha** (2026-07-08, clip 1 del pendrive: *"funciona el audio perfecto"*).
2. ✅ **Publicar en GitHub** — repo público `AndrewCis/sony-video-rescue` (2026-11-30).
3. ✅ **Salto multi-marca** — v0.2 entero: MPEG-TS (`-ts-*`, AAC y AC-3), genérico
   (`-tolerant`, `-mp4-scan/-carve`) y perfiles de cámara (`-profile-repair`).
4. ✅ **v0.4 bloque 1** — once arreglos de corrección, todos medidos (commit `2043c08`).

**Abierto, por orden:**
5. **Paso 9 — segmentador H.264 sin AUD** *(el siguiente)*. Cierra la limitación más
   gorda del camino genérico y explica 4 de los 16 clips no recuperados del rescate real.
   Verificable hoy, sin el disco dañado.
6. **Paso 10 — conectarlo a la reparación.** ⚠️ El paso más arriesgado del plan: toca el
   camino que produce el fichero que el usuario se lleva.
7. **Pasos 11-13** — `src/census.{h,cpp}`, `-recovery-plan` (pieza C) y la limpieza de
   huella/emparejador.
8. **Pasos 14-15** — GUI y clonador en C++ (pieza E). No verificables sin Juan / sin un
   medio real que se porte mal.
9. **Validar H.264** con un XAVC S real — *10 min de Juan*, cierra la paridad de v0.2.

### Deuda de la auditoría 2026-08-08 (estado a 2026-08-16)

La segunda auditoría multi-agente (14 agentes: 9 confirmados y arreglados — trampas
50-56 de BITACORA — y 24 sin verificar, de los que se arreglaron los 7 baratos):

- ✅ **profile-save / flags globales compartidos** — cerrado en v0.4 con
  `GlobalStateGuard` (RAII sobre 12 globales; salvar tres a mano no bastaba, porque
  `parseOk` enciende otras cinco según la marca y `Codec::twos_is_sowt` es un static de
  clase). ⚠️ **Aceptado por lectura de código, NO medido**: no se consiguió reproducir el
  síntoma exacto que lo motivaba. Sigue siendo el arreglo más débil del bloque.
- ⬜ **GUI**: el modo Escanear con un motor "huérfano" de otro modo censa una sola
  familia con el combo desactivado; los censos TS/MP4 solo salen como resumen en el log
  (sin visor propio como el mapa Sony). → paso 14.
- ⬜ **Temporales**: los `remove()` de ficheros multi-GB ignoran el resultado (puede
  quedar basura grande sin aviso).
- ⬜ **Menores** → paso 13: casts sin acotar al leer fichas de perfil (dejan anchura
  **negativa**); `mute()` del fingerprint silencia menos de lo que pretende; el solape
  del sniffer puede contar dos veces un SPS en la costura (inofensivo: se vota por
  mayoría); `-mp4-carve` con `-dst` apuntando a un fichero (no carpeta) colapsa las
  salidas en una sola ruta.

### Verificaciones VLC pendientes de Juan
- Los 2 clips del Nivel A sintético: `testbed/carving/image2-frag.bin_..._clip0/1.MP4`.
- (Ya verificados OK: pacientes P0-P6, clips reales flashE 0 y 3, C2490 audio.)

### Limpieza de disco pendiente (NO en git, ocupan espacio)
- `testbed/carving/flashE.img` (28.9GB), `testbed/carving/flashE-out/` (~2.9GB),
  `testbed/audio-test/`. Borrar cuando ya no se necesiten.
