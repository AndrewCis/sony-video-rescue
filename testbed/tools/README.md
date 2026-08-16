# Herramientas forenses de diagnóstico

Scripts PowerShell que se usaron para diagnosticar la estructura interna de los
archivos/imágenes Sony a nivel de bytes. NO son parte del programa — son
instrumentos de análisis para entender un archivo antes de tocar el código. Todos
usan .NET vía `Add-Type` (no requieren dependencias externas).

Contexto de por qué existen: ver `../../BITACORA.md` §5-6 (test de medio real y la
saga del audio). Estos scripts fueron los que revelaron dónde vive el audio, en qué
endianness, y que el problema era el emparejamiento de referencia.

## Los scripts

- **`diag-moov.ps1`** `-File <mp4>` — parsea el `moov` (en la cola del archivo) y
  saca los offsets/tamaños reales de los chunks de la pista de AUDIO (stco/stsz); de las demás pistas solo lista handler y códec. La verdad
  absoluta de dónde puso la cámara el audio/video en un archivo sano.

- **`codec.ps1`** `-File <mp4>` — extrae el fourcc del códec real de cada pista desde
  el `stsd` (p.ej. hvc1 / twos / rtmd). Para confirmar codec y endianness declarados.

- **`diag-map.ps1`** `-VideoStart <off> -NextRtmd <off> [-Img <img>]` — mapea el
  contenido de un GOP en bloques de 128KB, clasificando cada uno (video / PCM /
  ceros). Revela el layout real: `[video][audio][padding]`.

> ## ⚠️ Aviso (2026-08-16): lo que estos dos scripts "revelaron" era un espejismo
>
> `chk-c2490-audio.ps1` y `diag-find-audio.ps1` se escribieron persiguiendo la idea de que
> C2490 "lee audible en little-endian". **Es falsa.** Ambos ficheros declaran codec `twos`
> en su `stsd` — PCM **big-endian** — y un PCM big-endian muy quedo leído al revés produce
> exactamente esa firma (|s|~135 en BE frente a |s|~15601 con ratio 0,45 en LE). Lo zanjó
> el oído de Juan: original y auto-reparado con `twos`, *"AMBOS SUENAN BIEN"*.
>
> La regla correcta: el ratio `|delta|/|amplitud|` **separa PCM de ruido, NO resuelve el
> endianness**. Para eso está el fourcc del `stsd`. Ver BITACORA trampa 81.
>
> Los scripts siguen reproduciendo la trampa sin anotarla: si los usas, léelos con este
> aviso delante.

- **`diag-find-audio.ps1`** `-Start <off> [-MB <n>] [-Img <img>]` — escanea una
  región amplia clasificando cada bloque de 16KB, **chequeando ambos endianness**
  (PCM_be vs PCM_le). Sirvió para confirmar que clip 3 no tiene audio. Su conclusión
  sobre el endianness **no vale** (ver el aviso de arriba).

- **`diag-interleave.ps1`** `-Start <off> [-Img <img>]` — localiza los bloques rtmd
  de un clip y mide el interleave (rtmd → video → audio → next rtmd).

- **`diag-audio.ps1`** `-VideoStart <off> -NextRtmd <off>` — localiza el fin real del
  video (último NAL start code) y caracteriza la cola (candidata a audio).

- **`chk-c2490-audio.ps1`** — (hardcodeado a C2490) lee el audio en sus offsets reales
  del moov y reporta amplitud/ratio en BE y LE. ⚠️ Su conclusión histórica —"C2490 lee
  audible en little-endian"— quedó **descartada**: el `stsd` dice `twos` (big-endian).
  Ver el aviso de arriba y BITACORA trampa 81.

## Firma estadística usada para clasificar audio

- **Ceros / padding**: >90% de muestras en 0.
- **PCM real**: ratio `mean|delta| / mean|amplitud|` **< ~0.9** (muestras
  correlacionadas). ⚠️ Este estadístico separa **PCM de ruido**, y nada más:
  **NO decide el endianness** (decía lo contrario hasta el 2026-08-16; ver el aviso
  del principio y BITACORA trampa 81). El endianness lo dice el fourcc del `stsd`
  (`twos` = big-endian, `sowt` = little-endian).
- **Video comprimido / ruido**: ratio **> ~1.3** (alta entropía, sin correlación).
- El motor usa este mismo estadístico en `audioLooksLikePcmS16be` (rsv.cpp) para
  silenciar chunks que no son audio real, pero con cortes propios: acepta como PCM
  todo ratio < **1.15**, y un |s| medio < **300** cuenta como silencio legítimo.

## Rutas de ejemplo (offsets del test flashE)

- Imagen del pendrive real: `../carving/flashE.img` (si sigue existiendo; 28.9GB).
- clip 0 (C7418 en la imagen) empieza en `0x588000` = 5799936.
- clip 3 empieza en `0x158610000` = 5777719296.
- (Los offsets de cada clip salen del censo: `untrunc -rsv-scan <img>`.)
