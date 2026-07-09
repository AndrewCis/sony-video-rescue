# La GUI (interfaz gráfica Qt)

Esta subcarpeta `gui/` es **la interfaz gráfica** del proyecto. Envuelve el motor
`untrunc.exe` (el código C++ que está en `../src/`).

**Todo el contexto del proyecto está en la raíz del repo** (un nivel arriba):

```
../LEEME-PRIMERO.md    ← EMPIEZA AQUÍ
../PROYECTO.md         ← visión, roadmap, arquitectura, build de la GUI (§8)
../BITACORA.md         ← hallazgos, decisiones, trampas técnicas
../DISENO-v0.2.md      ← plan del salto multi-marca
```

## Contenido de esta carpeta

- `MainWindow.cpp/.h` + `mainwindow.ui`: la ventana. 3 modos (reparar / escanear /
  carve), log en vivo, panel "Mapa del daño".
- `TimelineWidget.cpp/.h`: pinta cada `report.json` como barra de línea de tiempo con
  colores (verde=recuperado, azul-gris=hueco congelado, naranja=video perdido,
  ámbar=GOP parcial) y tooltips.
- Build: ver `../PROYECTO.md §8` (Qt 6.11, headless con Ninja). OJO: cerrar la GUI
  antes de copiar el exe a `../dist/`.
- El distribuible final (GUI + untrunc.exe + Qt DLLs) se arma en `../dist/`.
