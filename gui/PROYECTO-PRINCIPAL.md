# La GUI (interfaz gráfica Qt)

Esta subcarpeta `gui/` es **la interfaz gráfica** del proyecto. Envuelve el motor
`untrunc.exe` (el código C++ que está en `../src/`).

**Todo el contexto del proyecto está en la raíz del repo** (un nivel arriba):

```
../LEEME-PRIMERO.md    ← EMPIEZA AQUÍ
../PROYECTO.md         ← visión, roadmap, arquitectura, build de la GUI (§8)
../BITACORA.md         ← hallazgos, decisiones, trampas técnicas
../PLAN-v0.5.md        ← qué está cerrado y qué sigue, en orden (v0.4 = histórico)
../DISENO-v0.2.md      ← plan del salto multi-marca
```

## Deuda de esta carpeta — **saldada la parte grande (2026-09-01)**

Lo que decía aquí hasta hoy: *«el motor ya sabe hacer cosas que esta GUI todavía no expone:
`-extract`, `-verify` y `-repair-auto`»*. **Ya no es cierto, y llevaba tiempo sin serlo.**
Comprobado contra el código, no de memoria: `MainWindow.cpp` emite hoy `-extract` (854),
`-fs-names` (875), `-verify` (879), `-repair-auto` (886), `-recovery-plan` (892),
`-check`/`-check-full` (899) y `-avc-rebuild` (903), además de los `-*-carve`, `-profile-save`
y el camino de reparación. Son **once modos**, no cuatro.

Y hasta el 2026-09-01 había una segunda deuda encima, que es la que se acaba de cerrar: esos
once modos **solo se alcanzaban por el desplegable del modo avanzado**. La pantalla de entrada
mandaba siempre al modo que eligiera la detección automática, que solo sabe reparar. Ahora
cada puerta lleva dentro lo que se puede hacer con ese material — ver `../DISENO-APARIENCIA.md`
§9 y la trampa 157 de `../BITACORA.md`.

**Lo que sigue pendiente**, del informe de auditoría: el modo Escanear con un motor «huérfano»
de otro modo censa una sola familia con el combo desactivado, y los censos TS/MP4 solo salen
como resumen en el log, sin visor propio como el que sí tiene el mapa Sony.

## Contenido de esta carpeta

- `PantallaEntrada.cpp/.h`: **el paso 1**, la primera pantalla. Tres puertas nombradas por el
  problema de quien llega, y dentro de cada una lo que se puede hacer con ese material (4 · 3
  · 5). Emite `(puerta, modo)`, donde `modo` es el índice del desplegable de `MainWindow`: no
  incluye `MainWindow.h` a propósito, y ese contrato lo vigila `tests/test_navegacion.cpp`.
- `MainWindow.cpp/.h` + `mainwindow.ui`: la ventana. **11 modos** (ver `enum Mode` en
  `MainWindow.h`), log en vivo, panel «Mapa del daño». La consola de siempre vive como
  segunda página de un `QStackedWidget`, con ida y vuelta desde la entrada.
- `Piel.cpp/.h`: las dos pieles en OKLCH, con su banco y sus retratos.
- `TimelineWidget.cpp/.h`: pinta cada `report.json` como barra de línea de tiempo con
  colores (verde=recuperado, azul-gris=hueco congelado, naranja=video perdido,
  ámbar=GOP parcial) y tooltips.
- `tests/`: once bancos. Los tres de esta pantalla son `test_entrada` (44 comprobaciones),
  `test_navegacion` (23) y los retratos de `piel_shot` / `shot_consola`.
- Build: ver `../PROYECTO.md §8` (Qt 6.11, headless con Ninja). OJO: cerrar la GUI
  antes de copiar el exe a `../dist/`.
- El distribuible final (GUI + untrunc.exe + Qt DLLs) se arma en `../dist/`.
