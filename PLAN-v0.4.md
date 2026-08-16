# PLAN v0.4 — De "no perder" a "ganar capacidad"

> Documento vivo. Última actualización: **2026-08-16**.
> Estado: **bloque 1 cerrado y verificado** (commit `d95bb3b`). Bloques 2 y 3 abiertos.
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

---

## Bloque 2 — Capacidad ⬜ ABIERTO (verificable sin el disco dañado)

### Paso 9 — Segmentador H.264 sin AUD *(el siguiente)*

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

### Paso 10 — Conectar el segmentador a la reparación

> ⚠️ **ES EL PASO MÁS ARRIESGADO DE TODO EL PLAN.** Toca el camino que produce el fichero
> que el usuario se lleva. Va después del 9 y solo con el arnés y la autocomprobación
> como red. Si el arnés se mueve un byte sin explicación, se revierte.

### Paso 11 — Extraer los lectores de censo/mapa a `src/census.{h,cpp}`

Hoy viven dentro de `extract.cpp`. Los necesitan el paso 12 y el clonador en C++
(paso 15). Refactor puro, sin cambio de comportamiento: el arnés debe salir idéntico.

### Paso 12 — Pieza C: `-recovery-plan` (plan por valor)

La idea que el rescate real demostró: **recuperación guiada por contenido** convirtió 87
horas de lectura ciega en tres comandos dirigidos. Falta el comando que lo decide solo.

Ahora **sí tiene caso de regresión real y offline**: `casos/rescate-2026-08/` (censo de
1015 clips + mapa de clonado de 214.806 líneas, 5 MB). Los **6.491,1 MB** de zonas sin
`+` se reproducen **hasta el decimal**.

### Paso 13 — Limpieza de huella y emparejador

La deuda "menor" de la auditoría 2026-08-08, ya localizada:
- casts sin acotar al leer fichas de perfil → dejan anchura **negativa**;
- `mute()` no silencia el `logg` del proyecto (silencia menos de lo que promete);
- el solape del sniffer cuenta dos veces un SPS en la costura (inofensivo hoy: se vota
  por mayoría);
- `-mp4-carve` con `-dst` apuntando a un fichero colapsa todas las salidas en una ruta.

---

## Bloque 3 — ⬜ ABIERTO (NO verificable en esta máquina/sesión)

### Paso 14 — Exponer v0.3b/v0.3c en la GUI
`-extract`, `-verify`, `-repair-auto` y el panel de daño del extractor. El motor ya está
desplegado en `dist/`; falta la interfaz. Requiere que Juan mire la ventana.

### Paso 15 — Clonador en C++ (pieza E)
Sustituir `clonar.ps1`. Requiere un medio real que se porte mal para probarse de verdad.

---

## Pendientes que dependen de Juan (no los puede cerrar Claude)

| Qué | Coste | Por qué |
|---|---|---|
| **Validar H.264 con un XAVC S real** | ~10 min | Toda la videoteca es HEVC. Cierra la paridad de v0.2. MENU→Formato→XAVC S |
| Verificar en VLC los 2 clips del Nivel A sintético | minutos | Su ojo/oído es el estándar de oro |
| Re-carvear c888 desde `H:\rescate\datos.img` | — | `ftyp` en offset no alineado: el fichero no empieza ahí (trampa 70) |
| Limpieza: `testbed/carving/flashE.img` (28.9 GB) + `flashE-out/` (~2.9 GB) | — | No están en git, solo ocupan |

---

## Estado del material del rescate (para no buscarlo a ciegas)

- **`H:`** ("Disco 750") — contiene `datos.img`, la clonación de 599 GB. Antes era `E:`.
- **`Z:` ya no existe**: Juan cambió el disco de 300 GB por uno nuevo de 1 TB. **Los 559
  vídeos rescatados (284 GB) están en ese disco desconectado**, no perdidos.
- **El WD40NPZZ dañado reporta `Predictive Failure` y debe quedarse apagado.** Solo se
  conecta si un paso lo exige y Juan lo autoriza; ninguno del bloque 2 lo necesita.
- `casos/rescate-2026-08/` (en git, 5 MB) es el material de regresión que reemplaza al
  disco para todo lo que no sea leer bytes nuevos.
