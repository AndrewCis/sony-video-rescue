# 🎬 EMPIEZA AQUÍ — Rescate de video Sony (fork de untrunc)

> Este archivo es el punto de entrada del proyecto. Si retomas esto desde otra
> cuenta de Claude, otra máquina, u otra persona, **lee este documento completo
> primero.** Todo lo demás cuelga de aquí.

---

## Qué es este proyecto (en 30 segundos)

Una herramienta de **rescate forense de video Sony XAVC**. Recupera video de
archivos parcialmente corruptos, sobrescritos, truncados, con índice destruido, y
de **imágenes de disco crudas** (rescata clips de una tarjeta/disco donde los
videos fueron borrados y parcialmente pisados). Es un fork de `untrunc` (C++),
todo el trabajo propio está en **`src/rsv.cpp`**.

Filosofía: **freeze beats glitch, and honesty beats both** — mejor congelar un
frame que mostrar basura; mejor decir la verdad (informe honesto de daños, silencio
en vez de ruido) que fingir magia.

---

## Estado actual (2026-07-07)

- **Motor**: 19 commits, funciona de punta a punta para Sony HEVC. Auditado
  (auditoría multi-agente) y endurecido. Validado sobre un **pendrive real** (rescató
  un censo de 13 grabaciones / ~57 min de un exFAT de 28.9GB).
- **GUI**: en la subcarpeta `gui/` de este mismo repo, con "Mapa del daño" visual.
- **Distribuible**: `dist/` (UntruncGui.exe + untrunc.exe + Qt DLLs).
- **En qué estábamos justo antes de esta pausa**: recuperación de **audio**. Se
  diagnosticó a fondo (ver BITACORA.md §6) y la conclusión es que el motor YA
  recupera audio bien cuando la referencia coincide con el modo del clip. El
  siguiente paso concreto es **auto-emparejamiento de referencia por modo**.

---

## Los tres documentos (léelos en este orden)

1. **`LEEME-PRIMERO.md`** (este) — orientación y cómo continuar.
2. **`PROYECTO.md`** — el QUÉ y el POR QUÉ: visión, roadmap por versiones,
   capacidades, los 3 modos, arquitectura, backlog, build. El mapa del proyecto.
3. **`BITACORA.md`** — el CÓMO y la HISTORIA: cronología de commits, todos los
   hallazgos, las decisiones, y las **trampas técnicas** que se aprendieron por las
   malas (léelas antes de tocar código). Este documento reemplaza la "memoria" que
   antes vivía fuera del repo.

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

---

## Cómo compilar (Windows, ya está todo instalado en esta máquina)

**Motor** (produce `untrunc-60.exe`, estático):
```bash
MSYSTEM=MINGW64 bash -lc "cd /c/work/untrunc-master && make untrunc-60 -j8"
```
Necesita el árbol FFmpeg 6.0 en `ffmpeg-6.0/` (el makefile lo baja/configura, solo
decoders). Toolchain en `C:\msys64` (g++ y make, no están en PATH — por eso el
`MSYSTEM=MINGW64 bash -lc`).

**GUI** (Qt 6.11): ver PROYECTO.md §8. Cerrar la GUI antes de copiar el exe a `dist/`.

**Verificar que no rompiste nada**:
```
untrunc-60.exe -selftest                       # autotest de los parsers (0 crashes)
testbed\run-harness.ps1 -Exe <ruta a untrunc-60.exe>   # 7 pacientes, debe salir igual
```

---

## Cómo usar la herramienta

```
untrunc -n -rsv-ben   <ref.mp4> <archivo_dañado>   # reparar un archivo
untrunc    -rsv-scan  <imagen>                      # censar grabaciones en un disco/imagen
untrunc -n -rsv-carve <ref.mp4> <imagen>            # reconstruir cada grabación de la imagen
untrunc -n -rsv-carve -carve-only 2,3 <ref> <img>   # solo esas grabaciones del censo

untrunc    -mp4-scan <imagen>                       # censar MP4/MOV de cualquier cámara
untrunc -extract -dst <dir> [-dst-more <d2,d3>] <imagen>
      # convierte el censo en una biblioteca con nombres reales (fecha, cámara,
      # resolución) y el daño medido en el nombre. '-dry-run' enseña los nombres
      # sin escribir nada. Emite <imagen>.extract.csv con el informe por vídeo.
```
`ref.mp4` = un clip SANO de la misma cámara y **mismo modo de grabación** (esto
último importa para el audio — ver BITACORA.md §6).

---

## Instrucción para un Claude que retome esto

1. Lee este archivo, luego `PROYECTO.md`, luego `BITACORA.md`. Con eso tienes TODO
   el contexto (no hay memoria externa que te falte).
2. El siguiente trabajo concreto es el **auto-emparejamiento de referencia por modo**
   (PROYECTO.md §9 paso 1, diagnóstico en BITACORA.md §6-7).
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

Un solo repo: `C:\work\untrunc-master` (motor + `gui/` + docs). Publicado como repo
**privado** en GitHub: `https://github.com/AndrewCis/sony-video-rescue` (respaldo y
continuidad desde cualquier máquina; `git clone` trae todo). El proyecto es GPL por
herencia de untrunc; se dejó privado a propósito por contener datos personales — para
abrirlo al mundo habría que sanitizar nombre/correo/rutas primero.
