# DISEÑO — Apariencia: disposiciones, lupa y piel

> Escrito el **2026-08-20**. Nace de ocho propuestas visuales que Juan revisó una por una
> (canvas publicados abajo). Es una **especificación de producto**, no código: nada de esto
> existe todavía en la GUI salvo lo que se indica en §7.

---

## 1. De dónde sale esto

Se dibujaron cuatro direcciones visuales para el lanzamiento y Juan eligió **la dirección
«Sector»**: brutalismo del dato, Space Mono, papel/tinta y un solo rojo señal. Y pidió
mezclarle **el mapa del medio** de la dirección «Vestigio».

De ahí salieron cuatro maquetas de cómo pueden convivir el mapa y los bytes, y después
otras cuatro sobre cómo se elige entre ellas. **La decisión de arquitectura la tomó Juan**,
y es la que ordena todo este documento:

> No hay UNA pantalla buena. Hay **disposiciones** —que se eligen una vez, según lo que
> estés haciendo— y **herramientas** —que se usan todo el rato, en cualquier disposición.

Antes de eso estaban mezcladas: la lupa se había dibujado como si fuera una vista más
(propuesta 3), cuando es una herramienta que debería funcionar encima de todas.

**Los canvas de referencia:**

| ronda | qué contiene |
|---|---|
| [Identidad del Rescate](https://claude.ai/code/artifact/b115ec19-cea4-4d33-aa40-70c2bf44c2e6) | las cuatro direcciones visuales (A Vestigio · B Ámbar · **C Sector** ✅ · D Revelar) |
| [Sector · Mapa y Bytes](https://claude.ai/code/artifact/a54ae63e-2d9b-48ae-b8f1-1d744a686a58) | 1 Conmutador · **2 Vinculado** · **3 Lente** · **4 Minimapa** · las dos pieles |
| [Vistas y Lupa](https://claude.ai/code/artifact/4a5e9c68-03c4-4d40-9240-eb1d15fae1ac) | 5 Preferencias · **6 Un divisor** · **7 La lupa** ⭐ · **8 Lupas fijadas** |

Lo que Juan retuvo: **6, 7 y 8**, con la 7 como favorita, y todo gobernado desde una
pantalla de **Apariencia**.

---

## 2. Los tres planos

Todo lo que sigue cae en uno de estos tres, y no conviene mezclarlos otra vez:

| plano | qué es | cuándo se toca | dónde vive |
|---|---|---|---|
| **PIEL** | claro / oscuro, y nada más | una vez, o al cambiar la luz de la sala | Apariencia |
| **DISPOSICIÓN** | cómo se reparten el mapa y los bytes en pantalla | al cambiar de tarea | Apariencia + el propio divisor |
| **HERRAMIENTA** | la lupa y sus marcas | continuamente, mientras se trabaja | encima de cualquier disposición |

**La regla que se deriva:** ninguna herramienta puede depender de una disposición concreta.
Si la lupa solo funciona en una de ellas, deja de ser herramienta y vuelve a ser una vista.

---

## 3. La pantalla de Apariencia

Todas las opciones, en un solo sitio. **Esta lista es la especificación**: lo que no esté
aquí, no se configura.

### 3.1 · Piel

| ajuste | valores | por defecto |
|---|---|---|
| Tema | `claro` · `oscuro` · `seguir al sistema` | seguir al sistema |

Los tokens exactos de las dos pieles están fijados en el artboard «Las dos pieles». Dos
reglas que no son automáticas y hay que respetar al implementar:

- **El rojo no se invierte, sube de luminosidad**: `oklch(0.55 0.22 25)` en claro →
  `oklch(0.66 0.21 25)` en oscuro. Invertirlo sin más lo apaga contra el negro.
- **El gris «leído» es fondo, nunca protagonista**: `0.78` en claro, `0.36` en oscuro.

Y una tercera que vale para todo el proyecto: **las dos pieles tienen que aguantar en
blanco y negro**. El rojo se distingue del negro por saturación, no solo por tono. Importa
porque los informes se imprimen.

### 3.2 · Disposición

| ajuste | valores | por defecto |
|---|---|---|
| Reparto | mapa `0 %` … `100 %` (continuo, arrastrando el divisor) | 40 % mapa |
| Orientación del divisor | `horizontal` (mapa arriba) · `vertical` (mapa a un lado) | horizontal |
| Lado del mapa en vertical | `izquierda` · `derecha` | derecha |
| Atajos de reparto | `0` · `25` · `40` · `60` · `100` | — |

**Esto es la propuesta 6, y absorbe a las propuestas 1, 2 y 4.** No son cuatro
disposiciones distintas que mantener: son cuatro posiciones del mismo divisor.

- Reparto 40 % horizontal = la propuesta **2** (Vinculado)
- Reparto ~20 % vertical = la propuesta **4** (Minimapa)
- Reparto 0 % = solo bytes · Reparto 100 % = solo mapa
- El conmutador de la propuesta **1** es el atajo que salta entre 0 % y 100 %

**El riesgo, dicho claro:** un divisor que nadie arrastra es una función que no existe. La
primera vez que se abre tiene que haber una señal —una animación breve, o el agarre
marcado— o la mitad de esto se pierde. Anotado como requisito, no como adorno.

### 3.3 · El mapa del medio

Aquí entra lo que Juan pidió después, y es lo que más precisión gana:

| ajuste | valores | por defecto |
|---|---|---|
| Forma en vertical | `1 columna` · `2` · `4` · `8` · `ajustar al ancho` | ajustar al ancho |
| Forma en horizontal | `1 fila` · `2` · `4` · `ajustar al alto` | ajustar al alto |
| Tamaño de celda | `fino` 6 px · `medio` 9 px · `grueso` 14 px | medio |
| Qué se pinta | `daño` · `daño + dónde hay vídeo` · `daño + vídeo + nombres` | daño + vídeo |

**Por qué las columnas múltiples importan, con números.** La tira vertical de la propuesta 4
era **una sola columna**, y eso limita la resolución al alto disponible. Sobre el disco real
del rescate (599 GB) y un panel de 300 px:

| forma | celdas | cada celda son |
|---|---|---|
| 1 columna | 33 | **18,2 GB** |
| 2 columnas | 66 | 9,1 GB |
| 4 columnas | 132 | 4,5 GB |
| 8 columnas | 264 | **2,3 GB** |
| mapa horizontal 40 × 2 | 80 | 7,5 GB |

O sea que **pasar de 1 a 8 columnas multiplica por ocho la precisión sin ocupar un píxel
más**. Y en una tira estrecha las columnas extra caben: el ancho sobra, el alto no.

**El «ajustar» por defecto** calcula cuántas columnas (o filas) caben con el tamaño de celda
elegido y usa todas — que es literalmente lo que Juan pidió: llenar los espacios vacíos.

### 3.4 · La celda parcialmente dañada — **la decisión que falta**

Este es el punto delicado de todo el apartado, y **no está decidido**.

Si una celda son 18 GB y solo 1 MB está roto, ¿de qué color se pinta? Las tres respuestas
posibles y lo que cuesta cada una:

| opción | qué hace | el problema |
|---|---|---|
| **Todo o nada** | roja si tiene un solo byte malo | **exagera brutalmente**: un disco con daño disperso sale rojo entero y el mapa deja de decir nada |
| **Proporcional** | mezcla de color según el % dañado | **esconde el daño pequeño**: 1 MB de 18 GB es un rosa invisible, y ese 1 MB puede llevarse un clip entero |
| **Marcada** | gris de fondo + una muesca roja de tamaño fijo en la esquina | dos lenguajes visuales en la misma celda, más difícil de leer de un vistazo |

**Recomendación: la marcada.** Es la única que no miente en ninguno de los dos extremos, y
encaja con la línea del proyecto — *freeze beats glitch, and honesty beats both*. Una celda
tiene que poder decir «aquí hay daño» **y** «pero es poco» sin que una cosa tape a la otra.

Es exactamente la familia de las trampas 89 y 93 de la BITÁCORA: **un porcentaje de bytes
dañados no predice cuánto vídeo se pierde**, y un dato que no se pudo leer no absuelve a
nadie. Pintar 18 GB de rojo por 1 MB roto es el mismo error con otra cara.

### 3.5 · La lupa

| ajuste | valores | por defecto |
|---|---|---|
| Disponible | sí · no | sí |
| Cómo aparece | `al pasar por encima` · `solo al pulsar` · `con la tecla L` | al pulsar |
| Aumento | `×1` zona · `×2` estructura · `×3` bytes | ×3 |
| Lado preferido | `sigue al cursor` · `fija a un borde` | sigue al cursor |
| Marcas simultáneas | `0` (desactivadas) · `2` · `3` · `6` | 3 |

**Los tres aumentos son los tres niveles de la propuesta 3, sin salir del mapa.** Eso es lo
que la convirtió de vista en herramienta:

- `×1` — **la zona**: «1 clip · 1.767 MB · escena-a.MOV»
- `×2` — **la estructura**: `ftyp` / `mdat 1.852.986.407 B` / `moov presente`
- `×3` — **los bytes**: el volcado hexadecimal con el offset real

**El riesgo:** la lupa tapa lo que hay debajo. Si se pega al cursor y estorba, se acaba
apagando. Por eso lleva interruptor y por eso el defecto es «al pulsar» y no «al pasar».

### 3.6 · Marcas fijadas

| ajuste | valores | por defecto |
|---|---|---|
| Máximo de marcas | `2` · `3` · `6` | 3 |
| Al llegar al máximo | `descartar la más vieja` · `avisar` | descartar la más vieja |
| Mostrar el plan de relectura | sí · no | sí |

**Lo que hace que esto valga la pena no es comparar: es que las marcas SON el plan.** Cada
marca sobre una zona ilegible se suma y produce *«15 GB por releer en 2 zonas, desbloquean
8 clips»* — que es exactamente lo que `-recovery-plan` ya calcula hoy en consola
(`src/plan.cpp`). **El dibujo y el comando serían la misma cosa**, y ese es el único punto de
todo este documento donde la interfaz se conecta con motor que ya existe.

**El riesgo:** con doce marcas puestas no se distingue nada. De ahí el máximo configurable.

---

## 4. Lo que se decidió, y lo que no

### Decidido

1. La dirección visual es **Sector** (Space Mono, papel/tinta, un rojo).
2. **Dos pieles**, claro y oscuro, con los tokens ya fijados.
3. Las disposiciones **no se enumeran, se derivan de un divisor** (propuesta 6). Esto mata
   la mitad de la pantalla de preferencias que se había dibujado en la propuesta 5.
4. La **lupa es una herramienta**, no una vista, y funciona sobre cualquier disposición.
5. La tira del mapa admite **varias columnas o filas**, no una sola.
6. Todo se gobierna desde **una** pantalla de Apariencia.

### Sin decidir

1. **Cómo se pinta una celda parcialmente dañada** (§3.4). Es la más importante de las tres.
2. **Cómo se señala el divisor la primera vez** para que se descubra.
3. Si «seguir al sistema» entra en la primera versión del tema o se deja para después.
4. Si las marcas fijadas sobreviven al cerrar el programa, o son de la sesión.

---

## 5. Lo que NO cabe en Apariencia

Dicho para que no se cuele después: Apariencia gobierna **cómo se ve**, no **qué hace**. No
entran aquí la elección del motor, la tolerancia a daño, los destinos de salida, ni el
formato de nombres (`-names-original`) — ese último es de la pantalla de extracción, porque
cambia lo que se escribe en disco, no cómo se pinta.

Y **las cifras del proyecto** —381 de 435, las 118 trampas— **tampoco van en la aplicación**.
Son argumento de venta: van en la landing, el README y la página de descarga. Dentro del
programa, ese mismo bloque de cifras enseña el trabajo del usuario (clips, MB ilegibles,
nombres recuperados), que es lo único que le concierne.

---

## 6. Orden sugerido de construcción

Por coste creciente y por cuánto desbloquea cada pieza:

| # | pieza | por qué en este orden |
|---|---|---|
| 1 | Las dos pieles + el conmutador de tema | Es tokens y CSS. No toca lógica y ya está especificado al valor exacto |
| 2 | El divisor (§3.2) | Absorbe cuatro disposiciones de golpe. Es la mejor relación esfuerzo/resultado |
| 3 | El mapa con columnas ajustables (§3.3) | Necesita el divisor puesto para saber qué sitio tiene |
| 4 | **La decisión de la celda parcial (§3.4)** | Bloquea al 3 en cuanto haya datos reales dentro |
| 5 | La lupa ×3 (§3.5) | La favorita, y la que más se nota. Va después porque necesita el mapa asentado |
| 6 | Los aumentos ×1 y ×2 | Necesitan leer el `moov` desde la imagen — eso ya existe (`mp4meta.h`) |
| 7 | Marcas fijadas (§3.6) | Solo vale la pena con el plan de relectura enganchado de verdad |
| 8 | La pantalla de Apariencia | Se escribe al final, cuando ya se sabe qué hay que configurar |

---

## 7. Qué existe ya y qué habría que construir

**Nada de este documento está implementado en la GUI.** Lo que sí existe en el motor y
alimentaría estas pantallas:

| lo que hace falta | ya existe | dónde |
|---|---|---|
| El mapa de qué se leyó y qué no | ✅ el mapa del clonado | `census.cpp`, `readDamageMap` |
| Dónde hay vídeo dentro de la imagen | ✅ el censo | `mp4carve.cpp`, `<imagen>.mp4map.json` |
| Los nombres para pintar en el mapa | ✅ v0.5 | `fsnames.cpp`, `<imagen>.fsnames.csv` |
| El plan de relectura de las marcas | ✅ | `plan.cpp`, `-recovery-plan` |
| Los bytes de un offset concreto | ✅ lectura por rango | `FileRead::getPtrAt` |
| La estructura en `×2` (ftyp/mdat/moov) | ✅ | `mp4meta.cpp`, `readMediaMeta` |
| **El lienzo con zoom, el divisor y la lupa** | ❌ | **todo por construir, en `gui/`** |

O sea: **los datos están todos**. Lo que falta es la superficie que los dibuje.

---

## 8. Un aviso honesto sobre el alcance

Este documento describe una interfaz que hoy no existe y que es, con diferencia, **el trozo
de GUI más grande que se ha planteado el proyecto**. Ponerlo entero delante de la versión
1.0 la retrasaría mucho.

La lectura razonable: **§6 pasos 1 y 2 son baratos y se notan**; del 3 en adelante ya es una
versión posterior. Y las tres condiciones de 1.0 del `PLAN-v0.5.md` siguen siendo las mismas
y ninguna depende de esto.

Dicho de otro modo: esto es el plan de a dónde va la interfaz, no una lista de tareas
pendientes para mañana.
