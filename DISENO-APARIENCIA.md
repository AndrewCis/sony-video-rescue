# DISEÑO — Apariencia: disposiciones, lupa y piel

> Escrito el **2026-08-20**. Nace de ocho propuestas visuales que Juan revisó una por una
> (canvas publicados abajo). Es una **especificación de producto**, no código: nada de esto
> existe todavía en la GUI salvo lo que se indica en §7 — donde ya hay **tres piezas
> construidas** (la piel, el divisor y el mapa con sus tres estados).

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
| [Vistas y Lupa](https://claude.ai/code/artifact/4a5e9c68-03c4-4d40-9240-eb1d15fae1ac) | 5 Preferencias · **6 Un divisor** · **7 La lupa** ⭐ · **8 Lupas fijadas** · **9 Zoom recursivo** ⭐ |

Los artboards **funcionan de verdad**: se puede pulsar el tema, mover el divisor, cambiar el
aumento de la lupa, fijar marcas y bajar niveles en el zoom. No son capturas.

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

### 3.4 · La celda parcialmente dañada — **resuelta: muesca + zoom recursivo**

Este era el punto delicado del apartado. Si una celda son 18 GB y solo 1 MB está roto, ¿de
qué color se pinta? Las tres respuestas posibles y lo que cuesta cada una:

| opción | qué hace | el problema |
|---|---|---|
| **Todo o nada** | roja si tiene un solo byte malo | **exagera brutalmente**: un disco con daño disperso sale rojo entero y el mapa deja de decir nada |
| **Proporcional** | mezcla de color según el % dañado | **esconde el daño pequeño**: 1 MB de 18 GB es un rosa invisible, y ese 1 MB puede llevarse un clip entero |
| **Marcada** | gris de fondo + una muesca roja de **tamaño fijo** en la esquina | dos lenguajes visuales en la misma celda |

Se eligió **la marcada**, y Juan añadió lo que la completa: **la celda con muesca se pulsa y
baja un nivel**. Y ahí la pregunta cambia de naturaleza — la celda ya no tiene que resolver
la ambigüedad, solo tiene que **señalarla**:

> La muesca invita, el zoom responde. La muesca dice «aquí dentro hay algo roto» sin
> pretender decir cuánto; para saber cuánto, se entra.

Eso es lo que la hace honesta en los dos extremos, y es la línea del proyecto —
*freeze beats glitch, and honesty beats both*. La muesca es **de tamaño fijo a propósito**:
si creciera con el porcentaje volvería a ser la opción proporcional con otro nombre.

**Y el zoom es recursivo**: cada nivel reparte lo que estabas mirando entre las mismas
celdas, así que baja muy deprisa. Con 80 celdas por pantalla y los 599 GB del clon real:

| nivel | 1 cuadro son | fuente del dato |
|---|---|---|
| 0 | **8,0 GB** | el mapa del clonado |
| 1 | **100 MB** | el mapa del clonado |
| 2 | **1,26 MB** | el mapa del clonado |
| 3 | **15,7 KB** | ⚠️ **por debajo del grano del mapa** |
| 4 | 196 B | hay que leer la imagen |

**Cuatro saltos y estás en el byte.** Y la miga de pan del recorrido es también el camino de
vuelta: `DISCO 599 GB › 8,0 GB › 100 MB › 1,26 MB`, cada tramo con su offset.

#### El límite, que es la parte importante

**El mapa del clonado se midió en bloques de 64 KB** (`clonar.ps1` escribe entradas de
4 MB y 64 KB; ver `readDamageMap`). Por debajo de eso **el mapa no sabe más**, y seguir
dividiendo produciría cuadrados perfectamente creíbles y **vacíos de información**.

Eso es exactamente la familia de fallo que este proyecto lleva 118 trampas persiguiendo:
*datos falsos que se leen sin dar error*. Así que el zoom tiene un fondo declarado y el
programa lo dice en vez de disimularlo:

- **Niveles 0-2** — sale del mapa del clonado. Gratis: ya está en memoria.
- **Nivel 3 en adelante** — el mapa no alcanza. Hay que **leer la imagen de verdad**, y eso
  cuesta E/S. En un disco moribundo, leer tiene precio.
- **Cuando ni eso** — se dice. No se dibuja una rejilla que no significa nada.

En la maqueta (idea 9) el aviso de pie **se pone rojo** al llegar a ese fondo. Es el mismo
criterio que el informe de regiones a cero: cuando no se puede distinguir, se dice.

#### La lectura se pide, con el coste delante — **decidido**

Bajar del nivel 3 obliga a leer el disco, y **eso no se hace a espaldas de nadie**: en un
medio que ya falla, una lectura no solicitada puede estar forzando justo la zona mala solo
porque alguien tenía curiosidad. Así que se pide.

**Y el dato que de verdad decide no son los bytes: es el TIEMPO.** Esto salió de medir el
disco `P:` durante el rescate: sus eventos de bloque defectuoso salían **uno cada tres
segundos**, o sea que cada sector que el disco no puede dar cuesta segundos de reintentos
antes de rendirse. Un tamaño en KB no dice nada de eso.

Por eso la petición enseña **tres cosas, no una**, y cambia según dónde apuntes:

| | zona que se clonó bien | zona que **ya falló** |
|---|---|---|
| tamaño | 15,7 KB | 15,7 KB |
| **tarda** | menos de 1 s | **hasta 3 min** |
| **el disco** | sin riesgo | **lo fuerza** |
| texto | «El mapa no llega a este detalle» | «**Esta zona YA FALLÓ al clonar.** Releerla obliga al disco a reintentar sobre los sectores que no pudo dar, y eso es lo que más lo desgasta» |

**La misma cantidad de bytes, dos decisiones completamente distintas.** Enseñar solo el
tamaño las haría parecer iguales.

Y una casilla: **«no volver a preguntar en zonas sanas»**. Es deliberadamente estrecha —
no es «no preguntar nunca». Bajar veinte veces por sitios sanos y que pregunte veinte veces
es tortura; que deje de avisar cuando vas a forzar el disco es otra cosa. **La zona rota
pregunta siempre.**

#### Lo que queda por decidir de esto

1. **Cuántas celdas por nivel.** 80 da cuatro saltos; 320 (40×8) daría tres, pero cada celda
   más pequeña es más difícil de acertar con el ratón.
2. **Si el zoom y la lupa comparten gesto.** Son intenciones distintas —«echar un ojo» vs
   «meterme aquí»— así que probablemente no: la lupa en clic simple, el zoom en la muesca o
   en doble clic.
3. **Si lo ya leído se recuerda** entre sesiones, para no volver a cobrar la misma lectura.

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
7. **La celda ambigua se resuelve con muesca de tamaño fijo + zoom recursivo** (§3.4): la
   muesca señala, el zoom responde. Y el zoom **tiene fondo declarado** — por debajo del
   grano del mapa (64 KB) el programa lo dice en vez de dibujar cuadrados vacíos.

8. **La lectura por debajo del grano se PIDE, con el coste delante** (§3.4), y el coste que
   se enseña incluye **el tiempo y el desgaste**, no solo los bytes: los mismos 15,7 KB son
   «menos de 1 s, sin riesgo» en una zona sana y «hasta 3 min, lo fuerza» en una que ya
   falló. La casilla de no volver a preguntar vale **solo para las zonas sanas**.

### Sin decidir

1. **Cuántas celdas por nivel** — 80 da cuatro saltos hasta el byte; 320 daría tres, con
   celdas más difíciles de acertar.
2. **Cómo se señala el divisor la primera vez** para que se descubra.
3. Si el zoom y la lupa comparten gesto (probablemente no: son intenciones distintas).
4. Si lo ya leído se recuerda entre sesiones, para no cobrar dos veces la misma lectura.
5. Si «seguir al sistema» entra en la primera versión del tema o se deja para después.
6. Si las marcas fijadas sobreviven al cerrar el programa, o son de la sesión.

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
| 1 | ✅ **HECHO** (2026-08-20) — Las dos pieles + el conmutador de tema | Es tokens y CSS. No toca lógica y ya está especificado al valor exacto |
| 2 | ✅ **HECHO** (2026-08-20) — El divisor (§3.2) | Absorbe cuatro disposiciones de golpe. Es la mejor relación esfuerzo/resultado |
| 3 | ✅ **HECHO** (2026-08-20) — El mapa con columnas ajustables + la muesca (§3.3, §3.4) | La rejilla ajustable, los tres estados, la muesca, y las columnas y el tamaño de celda desde Apariencia. Necesita el divisor puesto para saber qué sitio tiene. La muesca entra aquí: es una esquina de color, no una función aparte |
| 4 | ✅ **HECHO** (2026-08-20) — El zoom recursivo con su fondo declarado (§3.4) | Es lo que hace útil a la muesca. Y el fondo —«aquí se acaba lo que el mapa sabe»— entra con él, no después: sin el aviso, el zoom miente |
| 5 | ✅ **HECHO** (2026-08-20) — La lupa ×3 (§3.5) | La favorita, y la que más se nota. Va después porque necesita el mapa asentado |
| 6 | ✅ **HECHO** (2026-08-20) — Los aumentos ×1 y ×2 | Necesitan leer el `moov` desde la imagen — eso ya existe (`mp4meta.h`) |
| 7 | ✅ **HECHO** (2026-08-20) — Marcas fijadas (§3.6) | Solo vale la pena con el plan de relectura enganchado de verdad |
| 8 | ✅ **HECHO** (2026-08-20) — La pantalla de Apariencia | Se escribe al final, cuando ya se sabe qué hay que configurar |

---

## 7. Qué existe ya y qué habría que construir

### Lo construido, 2026-08-20 — **el paso 1: las dos pieles** ✅

`gui/Piel.{h,cpp}`, menú **Apariencia** en la barra (Seguir al sistema / Claro / Oscuro),
cambio en caliente y recordado entre sesiones. Los nueve colores de cada piel **están
escritos en OKLCH tal como los fija este documento** y los convierte el programa: no hay ni
un `#RRGGBB` copiado a mano, porque convertir nueve colores a ojo y repetirlo en cada
ajuste es exactamente como se acaba con un token distinto del que dice la especificación.

**Dos bancos, y los dos encontraron algo:**

- **`test_piel`** — la conversión oklch→sRGB contra los primarios tabulados en CSS Color 4
  (rojo, verde y azul puros salen **exactos**), el tramo recto de la curva de gamma —donde
  cae justo el fondo oscuro—, las tres reglas de §3.1 y el contraste WCAG (19,2:1 en claro,
  18,5:1 en oscuro).
- **`piel_shot`** — **retrata la ventana de verdad** en las dos pieles, sin pantalla. Tapa
  el hueco que el banco de comandos siempre ha declarado: *«lo que este banco NO mide es
  cómo se ve»*.

**El fallo que cazó el retrato el primer día**, y que ninguna medida global habría visto:
con la piel oscura, los recuadros de las casillas **sin marcar** eran invisibles — borde
`050505` sobre papel `070707`, **dos niveles sobre 255**. Fusion dibuja ese borde
*oscureciendo* el fondo, y oscurecer un fondo casi negro no produce contraste. Las casillas
estaban ahí y respondían al ratón. La ventana entera salía perfectamente oscura y la
medida de luminosidad media daba 17 de 255, o sea correcta.

Arreglado diciendo el marco a mano en la hoja de estilo, y **el banco ahora mira el
indicador de cada casilla una por una** en vez de fiarse del promedio. Es la lección de
siempre con otra cara: *una medida global no ve un fallo local*.

### Lo que sí existe en el motor y alimentaría el resto de estas pantallas

| lo que hace falta | ya existe | dónde |
|---|---|---|
| El mapa de qué se leyó y qué no | ✅ el mapa del clonado | `census.cpp`, `readDamageMap` |
| Dónde hay vídeo dentro de la imagen | ✅ el censo | `mp4carve.cpp`, `<imagen>.mp4map.json` |
| Los nombres para pintar en el mapa | ✅ v0.5 | `fsnames.cpp`, `<imagen>.fsnames.csv` |
| El plan de relectura de las marcas | ✅ | `plan.cpp`, `-recovery-plan` |
| Los bytes de un offset concreto | ✅ lectura por rango | `FileRead::getPtrAt` |
| La estructura en `×2` (ftyp/mdat/moov) | ✅ | `mp4meta.cpp`, `readMediaMeta` |
| Las dos pieles y su conmutador | ✅ v0.5 | `gui/Piel.{h,cpp}`, menú Apariencia |
| El divisor y el mapa con sus tres estados | ✅ v0.5 | `gui/PanelDividido.{h,cpp}`, `gui/MapaModelo.{h,cpp}`, menú Ver |
| El zoom recursivo, la miga y la petición de lectura | ✅ v0.5 | `gui/Zoom.{h,cpp}`, `gui/VentanaMedio.{h,cpp}` |
| La lupa de tres aumentos | ✅ v0.5 | `gui/VentanaMedio.cpp`, panel derecho |
| Las marcas y el plan de relectura | ✅ v0.5 | `gui/Marcas.{h,cpp}` — se enchufa con `-recovery-plan` |
| La pantalla de Apariencia | ✅ v0.5 | `gui/Ajustes.{h,cpp}` |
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

---

## 8. La auditoría que siguió a los ocho pasos (2026-08-20)

Los ocho pasos quedaron construidos y con banco propio. Después se pasó **una auditoría
adversarial de cuatro agentes**, cada uno con una lente distinta —corrección, honestidad de
lo que la pantalla afirma, robustez, y *«¿los bancos prueban algo?»*— sobre las seis piezas
nuevas. **Salieron trece fallos, y dos auditores llegaron por su cuenta a los mismos.**

Están todos arreglados y contados uno a uno en las **trampas 125-131** de `BITACORA.md`.
Aquí queda solo lo que cambia lo que este documento decía:

### Lo que la auditoría obligó a cambiar de criterio

- **El grano del mapa es el bloque MÁS COMÚN, no el más fino.** §3.4 daba por hecho que el
  fondo del zoom es «la resolución más fina que midió el clonador». Es frágil: el más fino
  es un mínimo global, y basta **una** entrada de cola corta —el clonador escribe el último
  bloque recortado— para hundirlo. Sobre el clon real hay 153.322 tramos de 4 MB y 61.484
  de 64 KB: decir «mide en bloques de 64 KB» era falso para el 71 % del disco.

- **«Sin medir» ya no tapa el daño confirmado.** §3.3 describe tres estados; en la práctica
  hay un cuarto —*medido y roto* **y además** *parte sin medir*— y son **dos hechos que
  caben los dos**. Ahora el daño gana el fondo y lo sin medir se dice con una franja abajo.

- **Sin mapa cargado no es lo mismo que un hueco dentro del mapa.** Contar lo sin medir como
  riesgo hacía que, sin mapa, *toda* lectura saliera como «lo fuerza». Un aviso que suena
  siempre deja de leerse, y entonces tampoco se lee el día que avisa de verdad.

- **El permiso se pone donde se LEE, no donde se navega.** §3.5 lo ponía en un solo sitio
  —bajar por debajo del grano— y la lupa ×2/×3 llegaba al disco por otro camino sin
  preguntar nada.

### Lo que la auditoría enseñó sobre los bancos

Dos de los trece fallos vivían **debajo de un banco en verde**, y esa es la parte que más
vale la pena recordar:

- `test_divisor` tenía ocho secciones en verde mientras **la preferencia guardada no se
  aplicaba nunca**, porque el banco hacía `resize()` + `show()` *antes* de pedir el reparto
  y la ventana real hace justo lo contrario. **Un banco que no imita cómo se usa la cosa
  está probando otra cosa.** Ahora la sección 9 reproduce el orden de la ventana.

- Cambiar el criterio del grano **obligó a cambiar dos bancos**, y eso merece decirse en voz
  alta: un banco en verde no demuestra que la decisión sea buena, solo que el código hace lo
  que el banco esperaba. Los dos se apoyan ahora en `m.grano()` y no en una constante a
  mano, y hay una sección nueva con el caso que motivó el cambio.

- Y `test_divisor` cierra ahora diciendo **cuántas comprobaciones hizo** («TODO CUADRA (25
  comprobaciones)»): sin esa cifra, un banco que se saltara media prueba imprimiría lo mismo
  que uno completo.

### El fallo que no era de esta pantalla

Persiguiendo uno de los hallazgos apareció el más grave de todos, y no era del mapa sino del
**parser del mapa de clonado, en el motor y en la GUI a la vez**: un mapfile en hexadecimal
—el formato de **ddrescue**, la herramienta de clonado más extendida que existe— se leía
como **cero tramos ilegibles**, o sea como *un disco entero sin un byte dañado*. El error se
disfrazaba de buena noticia. Arreglado en los dos sitios, con la trampa añadida de que el
arreglo obvio (`%lli`) leía `00000016` como 14 por tomarlo por octal.

---

## 9. La pantalla de entrada (acordado 2026-08-31)

Juan abrió la aplicación y dijo: *«se ve terrible, solo negro»*. Tenía razón por dos motivos
distintos, y conviene no confundirlos porque se arreglan en sitios distintos:

**El color estaba mal cableado** — trampa 145, ya arreglado. `QPalette::Base` y la hoja de
estilo ponían los campos al mismo negro que el fondo de la ventana, mientras el token `panel`
que este documento especifica desde el primer día se usaba solo en botones. Medido: los
campos han pasado de 7 a 19 sobre 255, y ahora hay tres superficies con jerarquía —
fondo 7 · campos 19 · botones 26.

**Y la pantalla enseña demasiado a la vez**, que es lo que el color no puede arreglar: seis
cajas, veinte controles, un desplegable de once modos y dos paneles de log vacíos ocupando
media pantalla. Es una consola de trabajo densa — correcta para quien la conoce, ilegible
como primera impresión.

### Lo acordado: dos pasos

Se dibujaron tres direcciones y Juan eligió una mezcla de las tres.

**Paso 1 · ¿Qué tienes delante?** Tres puertas nombradas por el **problema de quien llega**,
no por la técnica: *un vídeo que no abre* · *una tarjeta entera* · *un disco que falla*. Los
once modos viven detrás. Abajo, una banda discreta de compatibilidad (Sony · cámara ·
vigilancia · disco) que contesta *«¿servirá para lo mío?»* sin ser una decisión.

**Paso 2 · Revisa antes de empezar.** Aquí va la consola, y al ponerla **detrás** de la
elección cambia de trabajo: ya no pide tres datos vacíos, sino que enseña lo que va a hacer
con lo que detectó y deja cambiar cualquier cosa. Una pantalla que pregunta y una que propone
se leen distinto aunque tengan los mismos controles.

Dos cosas salen de ahí y no existen hoy:

- **La ficha del archivo.** El motor ya detecta formato, códec, resolución y fps, y esa
  detección **no se le enseña a nadie**. Puesta de primera, contesta *«¿reconoció bien lo
  mío?»* antes de que nadie pulse nada.
- **La columna «qué va a pasar».** Los tres pasos, el sitio que hace falta, el tiempo, y que
  el original no se toca. Es el lema del proyecto puesto en pantalla: la verdad por delante,
  no después.

Los ajustes finos van **desplegados** en el paso 2, no plegados: es *la* pantalla de ajustar,
y esconderlos ahí sería esconderlos en el único sitio donde se buscan.

### Sin decidir

- **La tercera pantalla**: qué se ve mientras corre y al terminar — log, barra, mapa del daño,
  veredicto. Es la mitad del programa y hay varias formas de plantearla.
- El *«lo último: c0887»* del pie del paso 1: útil para quien vuelve al mismo trabajo, pero
  nadie lo pidió. **Sigue abierto** — ver «Sin decidir» más abajo.

### Lo que el paso 1 no hacía, y ahora sí (2026-09-01)

El paso 1 quedó construido y **no llevaba a ninguna parte más que a reparar**. Las tres
puertas decían qué se pedía —un fichero, una carpeta, una imagen— y el modo lo ponía siempre
la detección automática. Los otros diez modos del motor seguían solo en el desplegable del
modo avanzado: la pantalla que existe para no enseñar el desplegable obligaba a ir al
desplegable. Está contado en la trampa 157.

Se dibujaron tres direcciones para meter más opciones sin volver a la consola:

- **A · Seis puertas.** Mezclaba dos preguntas distintas — *¿qué tienes?* y *¿qué quieres
  hacer?* — en seis tarjetas iguales, y eso las hace parecer alternativas del mismo tipo.
- **B · Puertas + fila de acciones.** Separaba bien las dos preguntas, pero dejaba lo
  secundario en una banda fácil de pasar por alto.
- **C · Las opciones viven dentro de cada puerta.** ✅ **Elegida.**

**La forma de C es parte de la decisión, y una versión posterior ya la perdió una vez.** Las
dos tarjetas **cerradas son más bajas y NO llevan botón**: son secundarias y se ve. Al
hacerlas clicables se igualaron las tres alturas y se le dio botón a cada una — la composición
se aplanó y las tres pasaron a pesar lo mismo. Juan: *«me gustaba c antes»*. Queda escrito en
el código y en el banco, porque es lo que se pierde primero cuando alguien «mejora» la
pantalla.

**El reparto de los once modos**, por *qué hace falta tener* para usarlos:

| Puerta | Opciones | Modos del motor |
|---|---|---|
| Un vídeo que no abre | 4 | Reparar · Buscar la mejor referencia · Leer fotograma a fotograma · ¿Está bien? |
| Una tarjeta entera | 3 | Repararlos todos · Comprobar que salió todo · Aprender esta cámara |
| Un disco que falla | 5 | Sacar los vídeos con su nombre · Ver qué hay dentro · Rescatar todo · Qué merece releerse · Solo nombres y fechas |

Los once salen y ninguno queda suelto. `Reparar` aparece dos veces porque es el mismo modo con
dos entradas —un fichero o una carpeta—, que es justo la diferencia que la puerta ya resolvió.

Tres reglas que sostienen esto y no son obvias:

- **La primera de cada lista va marcada.** Es lo que hace el botón si nadie toca nada, así la
  puerta sigue funcionando de un clic para quien no quiera leer.
- **La cuenta de las cerradas sale de la lista**, no de un número escrito a mano. En el boceto
  ese número se quedó desfasado dos veces seguidas.
- **La puerta abierta es la marcada «LO HABITUAL».** Estaba sin decidir; se decide así porque
  marcar una y abrir otra es una pantalla que se contradice sola.

**El número de modo es el contrato entre dos ficheros que no se incluyen entre sí.**
`PantallaEntrada` no sabe nada del motor: emite el índice del desplegable de `MainWindow`. Esa
independencia tiene un precio — reordenar el desplegable no rompe la compilación ni ningún
otro banco, y manda a la gente al modo equivocado. `test_navegacion` ata los dos por el
**texto** del desplegable, y exige además que la propia tabla del banco cubra todas las
opciones que la pantalla enseña.

### Sin decidir (queda del paso 1)

- **El mapa del daño** ya existe como ventana aparte. Entrar también desde la puerta del disco
  sería una segunda puerta a lo mismo: bien si ayuda, mal si confunde. Hoy **no** está en la
  lista.
- El *«lo último: c0887»* del pie: útil para quien vuelve al mismo trabajo, pero nadie lo pidió.

### Paso 3 · Mientras corre, y al terminar (acordado 2026-08-31)

**3a · Mientras corre.** Hoy hay una barra de porcentaje y un log crudo. Un 62 % suelto no
dice si el trabajo duro ya pasó; las **fases** sí — referencia leída, reenganchando, comprobar
el resultado. Y las cuatro cifras que se enseñan arriba (muestras reconstruidas, reenganches
tras daño, megabytes que el disco no pudo dar, escritos de cuántos) **ya existen en el motor
desde el primer día** y hoy solo salen al final, enterradas en el log.

**3b · Al terminar.** La pantalla que justifica el programa.

El veredicto no dice «listo» ni «error»: dice lo que pasó. *«Se ve, y se pierden 3,1
segundos»*. Nada de verde-todo-bien sobre un vídeo con 41 fotogramas perdidos — el sector
entrega una vista previa y que juzgue el ojo del cliente, y **un ojo no cuenta 41 fotogramas
rotos de 729**.

Debajo, **la línea de tiempo con la pérdida marcada**. Es lo único que el barrido de 216
herramientas comerciales y libres no encontró en nadie: cruzar los sectores que el disco no
pudo dar con el índice del vídeo y decir la pérdida en **segundos de reproducción**, no en
offsets de byte. Al lado, la misma información como lista: la línea se ve de un vistazo, la
lista se pega en un correo, y hacen falta las dos.

Y una decisión que conviene defender: **la acción principal cambia según el resultado**. Si
el material vino de un disco moribundo, lo útil no es «abrir la carpeta» sino volver a por
lo que falta mientras el disco aguante — con el coste dicho por delante, igual que en el mapa
del medio.

### Sin dibujar todavía

- **El caso «no se pudo»**, cuando el vídeo no sale. Es el más difícil de escribir bien,
  porque es donde más tienta suavizar.
- **Una tanda de 20 clips.** 3b enseña uno; una carpeta entera necesita su propia forma.
- El «lo último: c0887» del pie del paso 1, que nadie pidió.
