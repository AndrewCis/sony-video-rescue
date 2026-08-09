UNTRUNC GUI - PASOS RAPIDOS

COMPILAR Y DESPLEGAR (lo hace todo un script):

    powershell -ExecutionPolicy Bypass -File gui\build.ps1 -Deploy

  Compila con CMake+Ninja y Qt 6.11 mingw_64 (todo en C:\Qt, sin abrir Qt Creator)
  y deja en dist\ el conjunto completo: UntruncGui.exe + untrunc.exe (el motor,
  enlazado estatico: no necesita DLLs propias) + las DLL de Qt via windeployqt.
  Qt Creator sigue sirviendo si lo prefieres: abre gui\CMakeLists.txt.

USAR:

  1. Abre dist\UntruncGui.exe.
  2. Elige el Modo:
       - Reparar un video danado
       - Escanear imagen o disco (censo, sin referencia)
       - Rescatar imagen completa (todos los clips)
       - Crear un perfil de camara (desde un video sano)
  3. En "Reparar": elige de donde sale la referencia — un clip sano de la misma
     camara, o una carpeta con perfiles (la biblioteca elige sola y explica por que).
  4. Elige el video danado (.mp4, .mov, .rsv, .ts, .m2ts...). Al elegirlo, la GUI
     detecta el formato sola y lo muestra ("Detectado: Sony XAVC · hevc 3840x2160...").
     En "Motor de reparacion" puedes corregirla si hace falta.
  5. Carpeta de salida y pulsa el boton grande (su nombre cambia segun el modo).

NOTAS:

  - La casilla "Tolerancia a dano interno" solo aplica al camino MP4/MOV generico;
    en Sony y MPEG-TS se apaga sola (esos caminos traen sus propias capas).
  - La interfaz busca untrunc.exe EN SU MISMA CARPETA. gui\build.ps1 -Deploy ya lo
    deja bien colocado; si mueves la GUI, mueve el motor con ella.
  - El "Mapa del dano" pinta el report.json de cada reparacion; el log resume la
    tolerancia (muestras descartadas, huecos restaurados, GOPs validados).
