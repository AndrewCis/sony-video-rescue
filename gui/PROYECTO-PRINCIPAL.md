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

## ⚠️ Deuda pendiente de esta carpeta (paso 14 del plan)

El motor ya sabe hacer cosas que **esta GUI todavía no expone**: `-extract` (censo →
biblioteca con nombres reales), `-verify` (comprobar la biblioteca por tamaño) y
`-repair-auto` (elegir la referencia sola y autocomprobarse). Hasta el 2026-08-16 ni
siquiera estaban en el binario que sirve `../dist/`, que llevaba **siete versiones de
retraso**. El binario ya se actualizó; falta la interfaz.

Además, del informe de auditoría: el modo Escanear con un motor "huérfano" de otro modo
censa una sola familia con el combo desactivado, y los censos TS/MP4 solo salen como
resumen en el log, sin visor propio como el que sí tiene el mapa Sony.

## Contenido de esta carpeta

- `MainWindow.cpp/.h` + `mainwindow.ui`: la ventana. **4 modos** (reparar / escanear /
  rescatar / perfil — ver `enum Mode` en `MainWindow.h`), log en vivo, panel "Mapa del
  daño". *(Decía 3; la investigación del 16-08 comprobó contra el código que son 4 desde
  hace tiempo y que la GUI ya invoca `-tolerant`, los tres `-*-scan`, los tres `-*-carve`,
  `-profile-save`, `-profile-repair` y `-fingerprint`.)*
- `TimelineWidget.cpp/.h`: pinta cada `report.json` como barra de línea de tiempo con
  colores (verde=recuperado, azul-gris=hueco congelado, naranja=video perdido,
  ámbar=GOP parcial) y tooltips.
- Build: ver `../PROYECTO.md §8` (Qt 6.11, headless con Ninja). OJO: cerrar la GUI
  antes de copiar el exe a `../dist/`.
- El distribuible final (GUI + untrunc.exe + Qt DLLs) se arma en `../dist/`.
