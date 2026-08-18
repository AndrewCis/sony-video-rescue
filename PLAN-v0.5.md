# PLAN v0.5 — Cerrar lo que se sabe que falla

> Documento vivo. Abierto el **2026-08-16**.
> Estado: **v0.5 ya trae cinco capacidades que no estaban en ningún plan** (ver abajo), y lo
> que queda es sobre todo *cerrar límites conocidos*, no inventar nada nuevo.

**Por qué existe este documento.** `PLAN-v0.4.md` está cerrado salvo su paso 15, que no se
puede probar sin hardware que falle. Todo lo que se hizo el 2026-08-16 por la tarde salió de
otro sitio: de perseguir una cifra —"14 de 14 ficheros sanos"— que resultó estar mal medida.
Eso no cabe en v0.4 y no debería disolverse dentro de él.

---

## Lo que v0.5 YA trae (hecho, medido, sin plan previo)

| qué | medida |
|---|---|
| **El segmentador H.264, arreglado** | de **189 a 374** de 434 ficheros sanos exactos muestra a muestra (392 dentro de dos muestras) |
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

### A1 — La deriva del reenganche ⬜ *(el grande)*

**Es LA limitación del segmentador y lleva abierta desde que existe.** 60 de 434 ficheros
sanos no cuadran exactos, y el reparto dice qué son:

| patrón | cuántos |
|---|---|
| les falta 1 o 2 muestras **de miles** | 17 |
| cuadran todas pero sobra o falta una unidad | 1 |
| se pierden pronto (≤30 muestras) | 9 |
| parciales | 33 |

Cada reenganche sobre otra pista entrelazada es una oportunidad de caer en un comienzo falso,
y desde ahí el recorrido sigue produciendo unidades de tamaño creíble que ya no cuadran. **Es
el error que no se ve**, y por eso `-avc-rebuild` sigue siendo un comando aparte y no el
camino por defecto.

Lo que ya se probó y funcionó: predecir el salto en vez de buscarlo (trampa 91), el tope
aprendido del propio fichero (90), la alineación aprendida (101). Lo que queda es el caso en
que la predicción falla y hay que buscar de verdad.

**Se puede medir hoy**: `sh barrido-nal.sh` da el número sobre los 434.

### A2 — `-mp4-carve` con `-dst` a un fichero colapsa las salidas ⬜

`mp4.cpp:2233-2237`. Lo que se arregló en v0.4 fue solo la ruta intermedia.

**No es un bug que se arregle y ya**: `getPathRepaired` lo usan los tres caminos y también
`-skip`, así que cambiar el nombre de salida **rompe la reanudación de trabajos a medias**.
Hay que decidir el formato de nombre antes de tocar nada, y eso es decisión de producto, no
de programación.

### A3 — Los tres hallazgos medidos y no arreglados ⬜

De la auditoría de v0.4, anotados con honestidad y nunca cerrados:

- `clampInt` recorta a `INT_MAX` en vez de decir "no se sabe" — **justo lo contrario de lo
  que hace su módulo hermano en el mismo commit**.
- Un porcentaje de daño ilegible se pinta como **0 %**, el valor más tranquilizador posible.
- Las filas "(sin espacio)" se cuentan como extraíbles **aunque el motor ya haya dicho que no
  caben**.

Los tres son la misma familia que la trampa 93: *un dato que no se pudo leer no absuelve a
nadie*. Son baratos y llevan demasiado tiempo anotados.

### A4 — `readAllCensuses` sigue sin usarse desde la interfaz ⬜

Los censos se leen uno a uno. Función escrita, probada y apagada — exactamente el patrón de
la trampa 97, que costó un día entero de encontrar.

---

## Bloque B — Capacidad

### B1 — Audio que hoy sale mudo y no tendría por qué ⬜

`rebuildAvcAudio` solo reconstruye PCM de 16 bits (`sowt` / `twos`). Con `mp4a` / AAC se
niega a propósito —un flujo comprimido no se puede cortar por un offset cualquiera y esperar
que suene, y entregar ruido es peor que entregar silencio— pero eso deja fuera a cualquier
cámara que grabe en AAC.

**Antes de escribir nada hay que medir cuántos ficheros reales caen ahí.** Puede que sean
cero, y entonces esto no se hace.

### B2 — c0888: el fantasma ⬜

2,5 GB, el clip más grande sin recuperar. El recorrido da **28 unidades para 2,34 GB**, o sea
85 MB por "fotograma": eso no existe, son bytes que valen como cabecera por azar. Es un
problema de **tallado**, no de reconstrucción — hay que encontrar dónde empieza de verdad
dentro de la imagen del disco. Ya estaba en la lista desde el rescate (trampa 70: `ftyp` en
offset no alineado).

### B3 — c0048 ⬜ *(probablemente perdido)*

3,7 MB con 25 % de daño y **ni un comienzo válido**. Se anota para no volver a intentarlo sin
un motivo nuevo.

---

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
- **Cómo se VE la interfaz sigue sin comprobarse.** El banco mide el contrato interfaz↔motor,
  que es texto comparable, no el diseño ni si el flujo tiene sentido.
- **La regla de los 8 MB del detector de regiones a cero es un umbral elegido**, no medido
  sobre una muestra grande: sale de que el relleno más grande visto en este proyecto fueron
  3 MB. Por debajo el informe dice que no puede distinguir —que es lo correcto— pero el
  umbral en sí merece más datos.

---

## Qué haría falta para llamarlo 1.0

No es una lista de funciones, son tres condiciones:

1. **Que el segmentador no falle en silencio.** Hoy acierta en 374 de 434 y, cuando falla,
   produce algo creíble. O se cierra A1, o se detecta y se avisa. Lo segundo vale.
2. **Que alguien que no sea Juan pueda usarlo.** La GUI está, pero nadie la ha visto funcionar
   de punta a punta y la detección automática nunca se ha observado.
3. **Que el material de prueba cubra lo que la herramienta dice cubrir.** Hoy el arnés es Sony
   HEVC y la biblioteca es H.264. Falta el XAVC S real (bloque C).
