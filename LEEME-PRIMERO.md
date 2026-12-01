# 🎬 EMPIEZA AQUÍ — Rescate de video Sony (fork de untrunc)

> Este archivo es el punto de entrada del proyecto. Si retomas esto desde otra
> cuenta de Claude, otra máquina, u otra persona, **lee este documento completo
> primero.** Todo lo demás cuelga de aquí.

---

## Qué es este proyecto (en 30 segundos)

Una herramienta de **rescate forense de video** — Sony XAVC, MPEG-TS/AVCHD y
MP4/MOV genérico (iPhone, GoPro, DJI, Canon). Recupera video de archivos
parcialmente corruptos, sobrescritos, truncados, con índice destruido, y de
**imágenes de disco crudas** (rescata clips de una tarjeta/disco donde los videos
fueron borrados y parcialmente pisados). Es un fork de `untrunc` (C++); el trabajo
propio vive en **`src/rsv.cpp`** (Sony), `src/rsv_ts.cpp` (MPEG-TS),
`src/mp4carve.cpp` + `src/profile.cpp` (genérico y perfiles de cámara),
`src/extract.cpp` + `src/mp4meta.cpp` (extractor con nombres) y la GUI en `gui/`.

Filosofía: **freeze beats glitch, and honesty beats both** — mejor congelar un
frame que mostrar basura; mejor decir la verdad (informe honesto de daños, silencio
en vez de ruido) que fingir magia.

---

## Estado actual (2026-08-16)

- **Motor** (`git log` para la cifra exacta de commits): las tres familias completas.
  - **v0.1 Sony**: de punta a punta, auditado multi-agente, validado sobre un
    **pendrive real** (13 grabaciones / ~57 min de un exFAT de 28.9GB) y con audio
    verificado por oído. Auto-emparejamiento de referencia por modo (`-refs`) hecho.
  - **v0.2 completa**: MPEG-TS/AVCHD (`-ts-*`, audio AAC **y AC-3**), ISO-BMFF
    genérico con tolerancia (`-tolerant` / `-tolerant-deep`), carving genérico
    (`-mp4-scan` / `-mp4-carve`), y **perfiles de cámara** (`-profile-save/-index/
    -match/-repair` + `-fingerprint`): reparar sin tener referencia propia.
  - **v0.3b en curso**: rescate del MEDIO dañado. Clonador (`clonar.ps1`) y
    **extractor con nombres reales** (`-extract`) hechos y verificados sobre un disco
    real; faltan el plan por valor y el clonador en C++.
  - **v0.3c**: el programa **se comprueba a sí mismo**. Autoverificación tras cada
    reparación, `-verify` de la biblioteca, `-ref-auto`/`-repair-auto` para elegir la
    referencia sin ayuda, y firma de MODO (KB por fotograma) en la huella. Todo nace de
    fallos reales del rescate: ver BITACORA §3 trampas 57-69.
  - **v0.5 ✅** (2026-08-16, tarde): cinco capacidades que **no estaban en ningún plan** y
    que salieron de perseguir una cifra mal medida. El **segmentador H.264 arreglado**: el
    "14 de 14 ficheros sanos" que circulaba era una muestra sesgada —los catorce primeros por
    orden alfabético, o sea todos de la misma cámara— y sobre los **434** de verdad eran 189.
    Los fallos venían por familias, se arreglaron las cuatro, y hoy son **381 de 435**
    exactos muestra a muestra (392 dentro de dos muestras de miles). Reproducible:
    `sh barrido-nal.sh`. Además: **audio en `-avc-rebuild`** (sacado de los huecos que deja
    el recorrido; el PCM no se puede buscar, pero sí se puede saber dónde NO está el vídeo),
    la comprobación diciendo **en qué segundo** falla cada fotograma roto, y el informe de
    **los megabytes que el disco no pudo leer** — que convierte "hay artefactos" en "el
    megabyte 61 está a ceros, y es lo que habría que releer". Trampas 96-107, y casi todas
    son la misma familia: **datos falsos que se leen sin dar error**. Detalle en
    `PLAN-v0.5.md`.
  - **v0.4 bloque 2 ✅** (2026-08-16): el **segmentador H.264 sin AUD** (`-avc-walk`), que
    recorre los fotogramas sin necesitar marcadores. ⚠️ **Cuidado con la cifra que circulaba
    ("14 de 14"): era una muestra sesgada.** Sobre los **434** ficheros sanos de la biblioteca
    cuadraban 189; los catorce de antes eran los catorce primeros por orden alfabético, o sea
    todos de la misma cámara y la misma semana. Los fallos venían por familias, se arreglaron
    las cuatro el mismo día y el barrido completo da ahora **381 de 435** exactos (398 dentro
    de dos muestras de miles). Reproducible: `sh barrido-nal.sh`. Detalle en `PLAN-v0.4.md` y
    trampas 96-102 de la BITÁCORA; el **plan por valor** (`-recovery-plan`), que reproduce el caso real;
    `src/census.{h,cpp}`; y los diagnósticos `-check` / `-check-full`. Y **`-avc-rebuild`**,
    que lo conecta a la reparación: reconstruye un `.MOV` leyendo su índice del propio
    fichero. Medido sobre los tres clips que quedaron sin recuperar del rescate real —
    **c0876 pasa de 2,2 MB (0 %) a 1767 MB**, y los tres se verificaron decodificándolos
    ENTEROS, no por muestra.
  - **v0.4 bloque 1 ✅** (2026-08-16, commit `2043c08`): **once arreglos de corrección**
    salidos de dos revisiones multiagente adversariales, todos medidos. Cuatro mataban o
    falseaban una corrida entera, dos corrompían el fichero de salida, y tres los encontró
    la revisión — dos de ellos regresiones del mismo diff. El más caro: una fuga de
    descriptores que convertía "unos clips ilegibles" en **"a partir del clip N no se
    salva nada"** (medido: 507 ficheros, los 507 de 0 bytes). Trampas 74-77.
- **GUI**: **once modos** — los cuatro originales, los seis de v0.4 (`-extract`, `-verify`,
  `-repair-auto`, `-recovery-plan`, `-check`/`-check-full`, `-avc-rebuild`) y el **modo 11 de
  v0.5, «Recuperar los NOMBRES originales del disco»** (`-fs-names`). En `gui/` (compilar y
  desplegar: `gui\build.ps1 -Deploy`).
  Trae además la autocomprobación sacada del log a la vista, el aviso con la cifra dentro
  antes de escribir cientos de GB, y los censos de las tres familias resumidos igual.
  **Y DOS bancos que la EJECUTAN sin pantalla**: `preview_dump` vuelca el comando de cada
  combinación y lo compara contra una foto guardada (**726 filas**), y `piel_shot`
  **retrata la ventana** en las dos pieles y comprueba que el tema llega a todos los
  widgets — que es justo lo que el primero declaraba no medir.
- **Apariencia y el mapa del medio** (v0.5, 2026-08-20): menú **Apariencia** con claro, oscuro y seguir al
  sistema; cambia en caliente y se recuerda. Los nueve colores de cada piel están escritos
  **en OKLCH** en `gui/Piel.cpp`, tal como los fija `DISENO-APARIENCIA.md`, y los convierte
  el programa: ni un `#RRGGBB` copiado a mano. Es el paso 1 de ese documento. El retrato
  cazó un fallo el primer día — en oscuro las casillas sin marcar eran invisibles (borde
  `050505` sobre papel `070707`) porque Fusion pinta ese borde oscureciendo el fondo.
  Y menú **Ver → Mapa del medio…**: el mapa del disco con sus tres estados (roto, muesca,
  sin medir), el **divisor** que absorbe cuatro disposiciones en un mecanismo, el **zoom
  recursivo** con su miga de vuelta, y la **lupa** de tres aumentos (la zona, la estructura,
  los bytes). Bajar por debajo del grano del mapa **pide permiso con el coste delante** — y
  el coste que se enseña es el TIEMPO, no los bytes: los mismos 15,7 KB son «menos de 1 s,
  sin riesgo» en una zona sana y «hasta 3 min, lo fuerza» en una que ya falló.
  **Ctrl+clic** fija una marca, y las marcas **son el plan de relectura**: la barra de abajo
  dice «15 GB por releer en 2 zonas, desbloquean 8 clips» — lo mismo que calcula
  `-recovery-plan`, y el único punto donde la interfaz nueva se enchufa con motor que ya
  existía. Y la **pantalla de Apariencia** reúne los nueve ajustes en un sitio.
  Trampas 119-123. Los ocho pasos de `DISENO-APARIENCIA.md` están hechos.
- **Los nombres originales** (v0.5, 2026-08-19): `src/fsnames.{h,cpp}` recupera de las
  **entradas de directorio del sistema de ficheros** el nombre y la fecha con que se grabó
  cada clip. No están dentro del vídeo —ninguna cámara guarda su propio nombre de fichero— y
  el `cNNNN` de la biblioteca es el índice del censo, no un número de cámara. Se emparejan
  con el censo por **offset exacto y tamaño exacto**. Medido: 38 clips emparejados con solo
  el primer GiB barrido, el clip 0 es `C0017.MP4`. Modos: `-fs-names`, `-fs-geom`, y en
  `-extract` las opciones `-names-original` y `-no-dates`. Trampa 114.
- **Distribuible**: `dist/` (UntruncGui.exe + untrunc.exe + Qt DLLs). ⚠️ **No se
  actualiza solo**: llegó a servir un binario de siete versiones atrás sin que nadie lo
  notara, y el 2026-08-19 volvió a pasar — con el botón peligroso dentro (trampa 113). Cada
  tanda que toque el motor termina copiando el `.exe` a `dist/`, **y comprobándolo por md5 o
  buscando dentro del binario la cadena que se acaba de añadir**: las fechas mienten.

---

## Los tres documentos (léelos en este orden)

1. **`LEEME-PRIMERO.md`** (este) — orientación y cómo continuar.
2. **`PROYECTO.md`** — el QUÉ y el POR QUÉ: visión, roadmap por versiones,
   capacidades, los cuatro modos, arquitectura, backlog, build. El mapa del proyecto.
3. **`BITACORA.md`** — el CÓMO y la HISTORIA: cronología de commits, todos los
   hallazgos, las decisiones, y las **trampas técnicas** que se aprendieron por las
   malas (léelas antes de tocar código). Este documento reemplaza la "memoria" que
   antes vivía fuera del repo.
4. **`PLAN-v0.5.md`** — el AHORA: qué está cerrado, qué sigue y **en qué orden**, con
   los criterios de por qué ese orden. Si vas a ponerte a trabajar, este es el que dice
   por dónde empezar. Incluye una sección de **lo que NO se comprobó**; léela antes de
   fiarte de un "✅". (`PLAN-v0.4.md` queda como histórico: está cerrado salvo su paso 15,
   que necesita hardware que falle.)

Y dos carpetas de material real, que valen más que cualquier banco inventado:
`casos/rescate-2026-08/` (el censo y el mapa de un rescate de verdad, 5 MB) y
**`casos/investigacion-2026-08-16/`** (dos corridas multiagente, ~4,8 M de tokens de
mediciones con `fichero:línea`: la anatomía del Canon que sustenta el paso 9, el diseño
de la GUI, y una lista de bugs latentes todavía sin arreglar).

También: `README_RSV_PATCH.md` (referencia técnica de los modos),
`testbed/tools/README.md` (herramientas forenses de diagnóstico a nivel de bytes),
`DISENO-v0.2.md` (plan de diseño para el salto multi-marca: MPEG-TS, Canon, GoPro,
iPhone — la arquitectura `FormatNavigator` y el roadmap de implementación) y
**`DISENO-v0.3-RESCATE-MEDIO.md`** (la siguiente capa: leer el **medio** dañado, no solo
reparar los archivos. Nace de un rescate real de 2026-08-05 — 1015 vídeos de un disco
moribundo — y trae una idea nueva: **recuperación guiada por contenido**, que en ese caso
convirtió 87 horas de lectura ciega en tres comandos dirigidos. Ya funcionan el clonador
(`clonar.ps1`) y el **extractor con nombres** (`-extract`, que de paso emite el informe de
daño); quedan el plan por valor y el clonador en C++).

Y **`DISENO-APARIENCIA.md`** (2026-08-20): a dónde va la INTERFAZ. Sale de ocho maquetas que
Juan revisó una a una, y de una decisión suya que ordena todo lo demás — **las disposiciones
se eligen una vez, las herramientas se usan todo el rato, y no pueden depender unas de
otras**. Fija la dirección visual («Sector»), las dos pieles con sus tokens exactos, el
divisor que absorbe cuatro disposiciones en un solo mecanismo, la lupa de tres aumentos, y
el mapa con columnas ajustables — con los números de cuánta precisión gana cada forma.
⚠️ **De eso ya está construido el paso 1 — las dos pieles, con sus dos bancos**. El resto
no: los datos existen todos en el motor, falta la
superficie que los dibuje, y es el trozo de GUI más grande que se ha planteado el proyecto.
No bloquea la 1.0 y no debería adelantarla.

---

## Cómo compilar (Windows, ya está todo instalado en esta máquina)

**Motor** (produce `untrunc-60.exe`, estático):
```powershell
.\build.ps1
```
No uses `make` a mano: el objetivo es `untrunc-60` SIN `.exe` y gcc de mingw resuelve
el temporal con la API de Windows — dos trampas que hacen pasar por "compilado" un
binario viejo (BITACORA trampas 27-28). El script las evita.

**GUI** (Qt 6.11):
```powershell
gui\build.ps1 -Deploy    # compila y deja todo montado en dist\
```

**Verificar que no rompiste nada**:
```
untrunc-60.exe -selftest                       # autotest de los parsers (0 crashes)
testbed\run-harness.ps1 -Exe <ruta a untrunc-60.exe>   # 7 pacientes, debe salir igual
testbed\generic\check-censo.ps1                # censo contra la verdad conocida (fantasmas)
testbed\run-fsnames-bench.ps1                  # nombres del sistema de ficheros (v0.5)
```
El de `fsnames` tarda segundos y **se fabrica su propia imagen exFAT**, con la respuesta
conocida de antemano: cuatro entradas buenas, una con el checksum roto y un cluster entero
de ruido con el mismo patrón. Comprueba las cuatro cosas que pueden salir mal —que aparezca
basura, que se pierda la entrada BORRADA, que se invente un nombre donde no lo hay, y que la
fecha salga corrida por la zona horaria— y las cuatro han fallado alguna vez.
⚠️ **Copia el .exe a `.harness-bin\` antes de lanzar el arnés y pásale esa copia.** Dos
razones, las dos pisadas de verdad el mismo día:
- El arnés tarda ~12 min y llama al ejecutable una vez por paciente, así que entre
  pacientes el `.exe` NO está bloqueado: si recompilas, el enlazado cuela y el informe
  mezcla dos binarios sin avisar.
- **No lo copies a `%TEMP%`**: un `.exe` de 100 MB recién creado ahí se lo puede llevar el
  antivirus a mitad de corrida. Pasó — los siete pacientes salieron con `exit: 1` y 0
  segundos. El arnés hizo bien su trabajo; el montaje era el roto.

---

## Cómo usar la herramienta

```
# Sony XAVC / RSV
untrunc -n -rsv-ben   <ref.mp4> <archivo_dañado>   # reparar un archivo
untrunc    -rsv-scan  <imagen>                      # censar grabaciones en un disco/imagen
untrunc -n -rsv-carve <ref.mp4> <imagen>            # reconstruir cada grabación de la imagen
untrunc -n -rsv-carve -refs a.mp4,b.mp4 <ref> <img> # varias referencias: una por modo de grabación
untrunc -n -rsv-carve -carve-only 2,3 <ref> <img>   # solo esas grabaciones del censo

# MPEG-TS / AVCHD (.ts, .m2ts, .mts) — audio AAC y AC-3
untrunc -n -ts-repair <ref.mp4> <file.ts>           # TS -> MP4 reproducible
untrunc    -ts-scan   <imagen>                      # censar grabaciones TS en una imagen
untrunc -n -ts-carve  <ref.mp4> <imagen>            # reconstruir cada grabación TS

# MP4/MOV genérico (iPhone, GoPro, DJI, Canon)
untrunc -n -s -tolerant <ref.mp4> <dañado>          # reparar con tolerancia a daño interno
untrunc    -mp4-scan  <imagen>                      # censar MP4/MOV de cualquier cámara
untrunc -n -s -tolerant -mp4-carve <ref> <imagen>   # extraer y reconstruir cada MP4

# Perfiles de cámara (reparar SIN tener referencia propia)
untrunc -n -profile-save <sano.mp4> [MB]            # crear un perfil (se verifica solo)
untrunc    -profile-index <dir>                     # censo de la biblioteca
untrunc -n -profile-repair <dir> <dañado>           # elegir perfil Y camino automáticamente
untrunc    -fingerprint <fichero>                   # qué se puede saber de un fichero (sin moov incluso)

# Extractor (censo -> biblioteca con nombres reales)
untrunc -extract -dst <dir> [-dst-more <d2,d3>] <imagen>
      # nombres con fecha/cámara/resolución y el daño medido; '-dry-run' solo enseña.
      # OJO: consume el censo de -mp4-scan (<imagen>.mp4map.json), no el .clipmap.json.
untrunc -verify  -dst <dir> [-dst-more <d2,d3>] <imagen>
      # ¿está todo? Compara POR TAMAÑO contra el censo, no por presencia.

# Qué merece la pena releer de un disco moribundo, y en qué orden (v0.4, pieza C)
untrunc -recovery-plan [-damage-map <mapa>] <imagen>
      # cruza el censo con el mapa del clonado y ordena las zonas por cuánto VÍDEO
      # desbloquean, no por bytes pendientes. En el rescate real: de 6.491 MB pendientes,
      # solo 1.157 caían dentro de un vídeo. Imprime también los comandos de relectura.

# Elegir la referencia sin ayuda (v0.3c)
untrunc -ref-auto    <dir_de_sanos> <dañado>        # lista ordenada de referencias
untrunc -repair-auto <dir_de_sanos> <dañado>        # repara con la mejor y se autocomprueba

# Reconstruir un H.264 sin índice ni marcadores AUD (v0.4, paso 10)
untrunc -n -avc-rebuild <sano_misma_camara.MOV> <roto.MOV>
      # Lee el índice DEL PROPIO fichero recorriendo sus NALs, en vez de adivinarlo con las
      # estadísticas de la referencia. Para los .MOV donde el camino clásico se atraganta en
      # el 0,01 %. Medido: c0876 pasa de 2,2 MB (0 %) a 1767 MB y 148 s de 4K.
      # OJO: solo VÍDEO — este camino no reconstruye el audio, y lo dice al terminar.

# Diagnóstico (v0.4) — miden, no tocan nada
untrunc -check      <fichero>                       # ¿este clip está bien? (muestra corta)
untrunc -check-full <fichero>                       # el fichero ENTERO: ve el daño de en medio
untrunc -avc-walk   <fichero>                       # recorre NALs de H.264 SIN necesitar AUD y
      # contrasta contra el índice del propio fichero. Con '-avc-at <offset>' arranca donde
      # le digas y con '-avc-chain <n>' cambia cuántos NALs deben encadenar para aceptar un
      # comienzo (3 por defecto: cero falsos positivos medidos).
```
`ref.mp4` = un clip SANO de la misma cámara y **mismo modo de grabación** (esto
último importa para el audio — ver BITACORA.md §6). Si no tienes ninguno, usa
`-repair-auto` apuntando a tu biblioteca recuperada, o la biblioteca de perfiles
(`-profile-repair`).

**Desde v0.3c toda reparación se autocomprueba** y lo dice en una línea: cuántos
fotogramas había y cuántos salieron, más una muestra decodificada para cazar el caso peor —
un fichero que abre y se ve **gris** (referencia de la misma cámara pero otra resolución).
Se apaga con `-no-check`.

---

## Instrucción para un Claude que retome esto

1. Lee este archivo, luego `PROYECTO.md`, luego `BITACORA.md`. Con eso tienes TODO
   el contexto (no hay memoria externa que te falte).
2. **El trabajo abierto está en `PLAN-v0.5.md`, no lo deduzcas.** Lo siguiente es el
   **bloque A: cerrar límites conocidos** — y de ese bloque, **A1, la deriva del
   reenganche**, que es LA limitación del segmentador (60 de 434 ficheros sanos no cuadran
   exactos, y cuando falla produce algo creíble: el error que no se ve). Es medible hoy con
   `sh barrido-nal.sh`. Después vienen A2 (el colapso de `-dst`, que necesita una decisión
   de producto antes de tocar código) y A3/A4, que son baratos y llevan demasiado tiempo
   anotados. Todo v0.1 a v0.4 y las cinco capacidades de v0.5 YA están hechos — **no los
   rehagas**; `PLAN-v0.4.md` queda como histórico.
3. Antes de tocar `src/rsv.cpp`, lee las **trampas técnicas** en BITACORA.md §3 —
   son bugs no obvios que ya se pisaron una vez.
4. Ciclo de trabajo del proyecto (respétalo): implementar → compilar → correr el
   arnés (`testbed/run-harness.ps1`, debe salir byte-idéntico salvo lo que cambiaste)
   → **que el usuario (Juan) verifique en VLC** (su ojo/oído es el estándar de oro;
   Claude no puede ver píxeles ni oír aquí) → commit honesto.
5. Los archivos de prueba (`testbed/original/C7418.MP4`, `C2490.MP4`) NO están en git
   por tamaño; están en las carpetas OneDrive de Juan (rutas en BITACORA.md §8).

---

## Git

Un solo repo: `C:\work\untrunc-master` (motor + `gui/` + docs). **Público** en GitHub desde el
2026-11-30: `https://github.com/AndrewCis/sony-video-rescue` (`git clone` trae todo). Es GPL por
herencia de untrunc; el README de la raíz es la cara en inglés del proyecto.

Antes de abrirlo se **reescribió el historial** para quitar datos personales: el correo del autor
pasó a la dirección noreply de GitHub, `extraer.log` (la lista de clips de un rescate real) salió de
todos los commits, y se cambiaron una ruta personal, cuatro nombres de clip (hoy `escena-a` a
`escena-d`) y el usuario de Windows en las rutas (hoy `Users\usuario`). Por eso **cambiaron todos
los hashes**; los que citan estos documentos ya son los nuevos. El historial original sigue,
privado, en `AndrewCis/sony-video-rescue-archivo` y en la carpeta `C:\work\untrunc-master-archivo`.

⚠️ **Al ser público, en los commits nuevos no entran** correos, rutas con el nombre del usuario,
ni nombres o listados de clips de nadie. Los logs de un rescate concreto se quedan fuera de git
(`.gitignore` ya excluye `extraer.log`, `diag-*.txt`, `censo-datos.log`…).
