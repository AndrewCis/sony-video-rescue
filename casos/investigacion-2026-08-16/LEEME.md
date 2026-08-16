# Investigación multiagente del 2026-08-16 — hallazgos MEDIDOS

> **Por qué está esto en el repo.** Son dos corridas multiagente (19 + 13 agentes,
> ~4,8 M de tokens, ~2 horas de reloj) que **midieron cosas sobre el código y sobre
> ficheros reales**, con referencia `fichero:línea` en casi todo. Vivían solo en el
> diario de sesión de Claude, fuera del repo — un directorio temporal que se limpia.
> Perderlas significaba volver a pagarlas.
>
> **Esto NO es documentación de diseño**, es material en bruto de investigación. Lo que
> se decidió hacer con ello está en `PLAN-v0.4.md`; lo que ya se arregló, en
> `BITACORA.md` §3. Aquí está el detalle que no cabe en ninguno de los dos.

| fichero | qué |
|---|---|
| `01-investigacion-19-agentes.md` | 5 piezas investigadas + 13 auditores/verificadores + síntesis |
| `02-revision-adversarial-13-agentes.md` | la revisión del bloque 1, con verificadores cuyo trabajo era refutar |

Los agentes 1-5 del primer fichero son las cinco piezas; del 6 en adelante son auditores.

---

## Advertencia de uso: esto se lee, no se obedece

Los informes traen `medido: true/false` por hallazgo. **Fíate solo de los `true`**, y
aun así compruébalos: en esta misma tanda el trabajo corrigió a los agentes tres veces.

Casos reales de esta corrida:
- Un informe declaró la **Pieza C bloqueada** por falta del mapa del clonado. Era falso:
  el mapa se había metido en el repo una hora antes.
- Un informe presentó como "decisión de producto para Juan" la ampliación de la etiqueta
  `cNNNN`. Al ir al código, el arreglo **no cambiaba ni un nombre existente**: no había
  nada que decidir. Se habían juntado dos cosas distintas.
- El hallazgo del guardián de globales (paso 8 del plan) **nunca se pudo reproducir**.
  Se aceptó por lectura de código y así está anotado.

---

## Lo que corrigió premisas mías (lo más valioso)

**1. La segmentación H.264 estaba mal planteada.** Yo decía que el camino clásico
"depende de los AUD". Falso: **ya recorre NALs con prefijo de longitud** (`nal.cpp:27-28`,
`avc1.cpp:42-113`). Lo que no sabe es **buscar** un comienzo de fotograma — solo
*confirmar* uno que le den, y esa confirmación es debilísima (`avc1` solo exige
`start[0]==0`). El que sí depende de los AUD es el camino **Sony** para H.264: tiene
partidor por longitud para HEVC (`findHevcAccessUnitOffsets`, `rsv.cpp:663-716`) y **no
tiene equivalente para H.264**, así que cae siempre en `findAudOffsets`.

**2. La GUI no está donde los documentos decían.** Ya tiene **cuatro** modos (no tres) y
ya invoca `-tolerant`, los tres `-*-scan`, los tres `-*-carve`, `-profile-save`,
`-profile-repair` y `-fingerprint`. Lo desfasado era `PROYECTO.md`. Lo que de verdad
falta es la cosecha de v0.3b/v0.3c. *(Corregido en los documentos el mismo día.)*

---

## Anatomía medida del Canon EOS 70D — la base del paso 9

Todo esto se midió sobre ficheros reales de la biblioteca de Juan. **Es lo que hay que
releer antes de tocar el segmentador**, para no volver a medirlo.

**Estructura de un `.MOV` sano** (`c0936`, 20.534.508 B):
```
ftyp(0, 24) + moov(24, 131.048) + mdat(131.072, 20.403.116)
```
El **`moov` va DELANTE**: perder la cabecera es perder los primeros 131 KB, no el final.
`avcC`: profile 100, level 51, `lengthSizeMinusOne=3` (prefijo de 4 bytes), SPS de 20 B,
PPS de 8 B, y **no se repiten dentro del `mdat`**.

**Cómo está entrelazado el `mdat`** (medido byte a byte):
```
[PCM 192.192 B][tmcd 120 B][8 ceros][30 fotogramas]  … y se repite
```
El último fotograma del bloque acaba **exactamente** donde empieza el siguiente chunk de
PCM (8226652 y 16274272, los del `stco`), sin relleno. Los 30 fotogramas son **30 IDR**:
el 70D en 1080p graba **ALL-I**. **Cero AUD** en todo el recorrido.

**Los dos tapones, independientes entre sí:**

1. **Al PCM no se le mira ni un byte.** `chunkStartLooksInvalid` devuelve `false` *sin
   leer nada* cuando `last_track_idx_ == -1` (`mp4.cpp:1675-1685`), así que el chunk de
   48048×4 se acepta a ciegas. Los números salen enteros de la referencia:
   `48048*4 + 30*4 = 192.312 B = 0,01038 %` — el porcentaje exacto donde muere.
   Y **ahí no hay audio**: el clip roto es vídeo puro, esos 192.312 B están *dentro* del
   primer fotograma, que mide 2.354.757 B.
2. **El segundo fotograma se rechaza por estadística.** Con la referencia correcta el
   primero sale exacto, pero el segundo mide **745.848 B** y el límite superior aprendido
   para muestras no-clave es **559.700**, así que `ss_stats_->wouldExceed` corta.
   El primero se salvó por ser keyframe (límite 2.399.093, lo pasó por un 1,8 %).
   ⚠️ **`hvc1` tiene válvula de escape (`g_allow_large_sample`, `hvc1.cpp:77`) y `avc1`
   no** — y esa válvula solo se enciende con marca `XAVC` (`mp4.cpp:174-177`).

**El encadenado de NALs es un discriminador fuerte, cuantificado.** Barriendo byte a byte
dentro de vídeo comprimido (ventana de 258.948 B):

| cadena | falsos positivos |
|---|---|
| 1 NAL | 3 en los primeros 6,7 KB |
| 2 NALs | **cero** |
| 3 NALs | **cero** |

Es la trampa 37 de la BITACORA, por fin con números. Y **el reenganche a ciegas acierta
el sitio exacto**: tras el corte en 8226652, exigiendo cadena de 3 aparece **un solo
candidato** en 192.320 B de PCM+tmcd+relleno — el 8418972, que es exactamente
`8226652 + 192192 + 120 + 8`.

**Los rotos que quedan son DOS familias, no una:**

| familia | marca | AUD | KB/fotograma | clips |
|---|---|---|---|---|
| **A** | `qt  ` + `wide` | **no** | ~417 | c0876, c0877, c0887, c0888 |
| **B** | `qt  niko` (Nikon) | **sí** | 40-70 | c0909, c1013, c0912 |

La B rompe justo al terminar el bloque de 30 fotogramas, en un run de ceros. Y **c0888
rompe a la 4ª NAL con una longitud de 1.270.673.949**, lo que encaja con la trampa 70
(su `ftyp` está donde no empieza ningún fichero): el encadenado **sirve además como
detector de fantasmas**.

**Y había referencias sanas para la familia A que nadie usaba:** los 11 `.MOV` de `P:`
con caja `wide` (c0878-c0886), índices de censo pegados a los rotos. El SPS de `c0883`
es **idéntico byte a byte** al que hay en el `mdat` de c0876.

> **Conclusión que acota el trabajo:** el camino clásico **no está roto** para esta
> familia. Un paciente truncado de 60 MB hecho de `c0883` se repara perfecto (150
> fotogramas en 0,2 s, 0,66 % sin casar). Se rompe cuando **falta el `moov`** y las
> estadísticas vienen de otra escena.

---

## Bugs latentes encontrados de paso (no arreglados)

Ninguno de estos entró en el bloque 1. Están aquí para que no se pierdan.

- **`lengthSizeMinusOne` NUNCA se lee.** `AvcConfig::decode` hace `start += 4` y salta al
  número de SPS (`avc-config.cpp:42-63`). Hoy acierta **por casualidad estructural** (en
  el Canon el campo vale 3), no por leerlo. → paso 9 del plan.
- **Casts sin acotar en las fichas de perfil** — y la consecuencia es peor que "menor":
  medido con una ficha hostil, `width: 1e30` → `-2147483648`, y **un `width` negativo se
  salta la criba dura de resolución** de `matchProfile`, que es justo la que evita el caso
  de la pantalla gris (trampa 62). → paso 13.
- **`mute()` no silencia el `logg` del proyecto**: la macro solo mira `g_log_mode`, nunca
  `g_muted`. Además `probeFingerprint` no llama a `unmute()`, así que libav se queda mudo
  para el resto del proceso. → paso 13.
- **El solape del sniffer NO es inofensivo**: cuenta dos veces cualquier SPS en la costura,
  y eso **derrota el umbral `best >= 2`**, que existe precisamente para exigir más de una
  coincidencia. → paso 13.
- **`-mp4-carve` con `-dst` a un fichero sigue colapsando las salidas reparadas**
  (`mp4.cpp:2233-2237`); solo se tapó la ruta intermedia. `-rsv-carve` y `-ts-carve` se
  salvan solo porque insertan `_clipN` después.
- **`-carve-only` NO lo respeta `-mp4-carve`** (su bucle recorre todo sin filtro), pero sí
  `-rsv-carve`, `-ts-carve` y `-extract`. Importa si la GUI ofrece "rescatar solo estos".
- **Los dos `remove()` multi-GB del banco de `profile-save`** siguen ignorando el
  resultado (~26 GB posibles sin aviso), y si `mp4ExtractRange` falla se queda el `probe`
  a medias sin borrar (trampa 49).
- **Código muerto**: `measureBytesPerFrameRange()` está declarada, implementada y
  documentada — y no la llama nadie.
- **`rejected_unaligned` se incrementa ANTES del filtro de descarte**, así que el aviso
  "N candidatos marcados SOSPECHOSOS" puede salir inflado. *(No reproducido: en el banco
  actual los 5 sospechosos sí llegan al censo.)*
- **El campo `note` del censo se escribe sin escapar**, mientras el resto del mismo JSON
  pasa por `jsonEscape`.

---

## Bancos de prueba que los agentes dejaron especificados

Reproducibles sin el disco dañado, y **no construidos todavía** salvo el primero:

1. **Rutas con tilde** — ✅ construido y usado en el bloque 1 (arreglo 5).
2. **Fichas de perfil hostiles** — ⬜ `width: 1e30`, `height: -1e30`, `sample_rate: 1e20`.
   Criterio: ningún número negativo en la tabla ni en `library.json`. Ojo: el hermano
   tiene que llamarse `<base>.profile.MP4`, no `<base>.MP4`.
3. **Sonda de `-dst` sin escritura** — ⬜ `-skip -n -dst <dir>\salida.mp4 <ref> <roto>`
   demuestra el colapso de rutas **sin escribir un byte**.
4. **SPS plantado en la costura de los 8 MB** — ⬜ prueba negativa del sniffer.
