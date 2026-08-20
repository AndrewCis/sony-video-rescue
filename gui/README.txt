UNTRUNC GUI - PASOS RAPIDOS

COMPILAR Y DESPLEGAR (lo hace todo un script):

    powershell -ExecutionPolicy Bypass -File gui\build.ps1 -Deploy

  Compila con CMake+Ninja y Qt 6.11 mingw_64 (todo en C:\Qt, sin abrir Qt Creator)
  y deja en dist\ el conjunto completo: UntruncGui.exe + untrunc.exe (el motor,
  enlazado estatico: no necesita DLLs propias) + las DLL de Qt via windeployqt.
  Qt Creator sigue sirviendo si lo prefieres: abre gui\CMakeLists.txt.

USAR:

  1. Abre dist\UntruncGui.exe.
  2. Elige el Modo (once; seis entraron en v0.4 y el ultimo en v0.5):
       - Reparar un video danado
       - Escanear imagen o disco (censo, sin referencia)
       - Rescatar imagen completa (todos los clips)
       - Crear un perfil de camara (desde un video sano)
       - Sacar los videos con su nombre y su fecha      -> -extract
       - Comprobar que salio todo                       -> -verify
       - Buscar la mejor referencia y reparar           -> -repair-auto
       - Plan: que merece la pena releer del disco      -> -recovery-plan
       - ¿Este video esta bien?                         -> -check / -check-full
       - Rescatar un video sin indice leyendo sus fotogramas -> -avc-rebuild
       - Recuperar los NOMBRES originales del disco          -> -fs-names

     LOS NOMBRES ORIGINALES (el modo 11, v0.5). Los nombres de fichero NO estan dentro del
     video: ni Sony ni Canon guardan como se llamaba el suyo. Estan en las entradas de
     directorio del sistema de ficheros, que siguen escritas en el disco aunque se haya
     borrado o formateado, y llevan ademas la FECHA de grabacion, el primer cluster y el
     tamano. Este modo las busca una a una y deja al lado de la imagen un CSV.

     Ojo con una confusion facil: el "c0909" que llevan hoy los ficheros de la biblioteca
     es el INDICE DEL CENSO, no un numero de camara. Que se parezca a un "C0909.MP4" de
     Sony es casualidad del formato. Por eso el programa NO fabrica nombres de camara a
     partir de ese numero: seria un nombre plausible y falso.

     Si el clon parte el disco en dos ficheros (el clonador deja el primer GiB aparte),
     hay que decirle donde esta el principio en el segundo campo: la particion exFAT
     arranca ahi dentro, y sin su boot sector las entradas salen SIN posicion — o sea
     encontradas y sin poder emparejar con ningun clip.

     Despues, en "Sacar los videos con su nombre y su fecha", la casilla "Ponerles el
     NOMBRE ORIGINAL de la camara" los usa. El CSV no hay que escribirlo a mano: si esta
     al lado de la imagen, el motor lo encuentra solo. Y a cada video se le pone su fecha
     de grabacion aunque no se marque esa casilla, para que la carpeta se ordene igual que
     se ordenaba en la camara.

     "Rescatar un video sin indice" es para los casos donde reparar normal no saca casi
     nada: en vez de adivinar donde empieza cada fotograma con las estadisticas de la
     referencia, los BUSCA dentro del propio archivo. Medido sobre un clip real, de
     2,2 MB a 1.767 MB. Solo recupera el VIDEO, no el audio.

     Aqui la referencia importa MAS de lo que parece, y por un motivo que no es obvio: de
     ella sale tambien el SPS, que es lo que permite saber si dos trozos de imagen seguidos
     son el mismo fotograma o dos distintos. Un fichero roto sin 'moov' no puede decirlo de
     si mismo. Con una camara que parte cada imagen en varios trozos y sin ese dato, el
     resultado sale con CUATRO veces los fotogramas que deberia — y abre y se ve. Por eso
     la referencia tiene que ser de la MISMA camara, no solo del mismo formato. El log lo
     dice en cada corrida: "cabecera de slice: si/NO" y de donde salio el SPS.

     Y desde 2026-08-16 tambien RECUPERA EL AUDIO, cuando lo hay. La idea: el PCM no se
     puede buscar (no tiene marcadores, cualquier byte vale como PCM), pero si se puede
     saber donde NO esta el video, y eso el recorrido lo mide byte a byte. Los huecos que
     salta SON la pista de audio. Medido en un .MOV real: huecos de 96.096 bytes, uno cada
     30 fotogramas, que son exactamente 0,50050 s de 48 kHz estereo — lo mismo que duran
     30 fotogramas a 59,94 fps.

     TRES COSAS QUE HAY QUE MIRAR EN EL LOG DEL AUDIO:

       - "N de M huecos reconstruidos". Si M es 0 o el mensaje dice que sale mudo, ese
         fichero no llevaba audio entrelazado y no hay nada que hacer.
       - "agujero(s) del medio se taparon". Cuando falta el audio de un bloque EN MEDIO, se
         rellena con el trozo mas flojo del propio clip para NO perder el sincronismo. Ahi
         oiras un momento de ambiente en vez del sonido original. Es a proposito: la
         alternativa es que todo lo que viene detras quede corrido.
       - "OJO, EL SONIDO IRA CORRIDO". Eso si es malo: no se pudo tapar y el audio se
         desplaza respecto a la imagen a partir de ese punto.

     Y una que el programa NO puede comprobar: si la voz cuadra con los labios. Eso se
     ESCUCHA. El programa mide que las duraciones cuadren y que los bytes correlacionen
     como PCM; que suene bien es tu oido, igual que en la saga del audio de julio.


APARIENCIA: CLARO Y OSCURO (v0.5, paso 1 de DISENO-APARIENCIA.md)

  Menu "Apariencia" en la barra: Seguir al sistema / Claro / Oscuro. Cambia en
  caliente y se recuerda entre sesiones. Va en un MENU y no en la ventana a
  proposito: es la unica forma de anadir un control sin mover el diseno, que es la
  regla de esta interfaz desde v0.4.

  Los nueve colores de cada piel estan en gui/Piel.cpp escritos EN OKLCH, tal como
  los fija el documento de diseno, y los convierte el programa. No hay ningun
  #RRGGBB copiado a mano: convertir nueve colores a ojo y repetirlo en cada ajuste
  es como se acaba con un token distinto del que dice la especificacion.

  DOS BANCOS, y los dos cazaron algo:

    gui\build\test_piel.exe
      Aritmetica y reglas. Comprueba la conversion oklch->sRGB contra los primarios
      tabulados en CSS Color 4 (rojo/verde/azul puros salen EXACTOS), el tramo recto
      de la curva de gamma —donde cae el fondo oscuro—, las tres reglas del diseno
      (el rojo sube en vez de invertirse, "leido" es fondo, las dos aguantan en gris)
      y el contraste WCAG. No necesita pantalla.

    gui\build\piel_shot.exe -platform offscreen <carpeta>
      RETRATA la ventana de verdad en las dos pieles y guarda dos PNG. Es lo que
      tapa el hueco que preview_dump siempre ha declarado: "lo que este banco NO
      mide es como se VE".

      Encontro un fallo el primer dia: con la piel oscura, los recuadros de las
      casillas SIN MARCAR eran invisibles —borde 050505 sobre papel 070707, dos
      niveles sobre 255— porque Fusion los dibuja OSCURECIENDO el fondo, y oscurecer
      un fondo casi negro no da contraste. Las casillas estaban ahi y respondian al
      raton. Ninguna medida global lo detecta: la ventana entera salia perfectamente
      oscura. Ahora el banco mira el indicador de cada casilla una por una.

      OJO con los PNG: en modo sin pantalla no hay fuentes del sistema, asi que el
      texto sale como cuadraditos. Es del renderizado, no de la piel — los colores,
      los bordes y la geometria si son reales.


EL MAPA DEL MEDIO (v0.5, pasos 2-3 de DISENO-APARIENCIA.md)

  Menu "Ver -> Mapa del medio...". Pide arriba la imagen de disco y lee su
  "<imagen>.mapa.txt", que es lo que deja el clonador: el mapa NO sale del video,
  sale de lo que se MIDIO al clonar. Sin ese fichero no hay nada que dibujar.

  Va en VENTANA APARTE y no dentro de la principal, por tres motivos: la principal
  es un formulario y esto es un lienzo; la regla desde v0.4 es que los cambios no
  muevan lo que ya esta colocado; y asi el banco de comandos sigue saliendo
  identico, porque esta ventana no genera ningun comando.

  EL DIVISOR. Las cuatro disposiciones que se habian dibujado por separado no eran
  cuatro cosas: eran la misma pantalla con el divisor en otro sitio.

      horizontal + 40 %   = mapa arriba, bytes abajo
      vertical + 20 %     = bytes anchos, mapa en tira lateral
      0 %                 = solo bytes      100 % = solo mapa

  Un solo mecanismo cubre las cuatro, y de paso borra media pantalla de
  preferencias: no hay que preguntarle a nadie que disposicion quiere. Los cinco
  atajos de la barra estan porque un divisor que nadie arrastra es una funcion que
  no existe.

  LOS TRES ESTADOS QUE PINTA EL MAPA, y por que son tres y no dos:

    rojo entero   el tramo NO se pudo leer
    muesca        hay dano DENTRO pero no entero. La muesca es de TAMANO FIJO: dice
                  "aqui hay algo roto" sin pretender decir cuanto. Pintar la celda
                  roja exagera (un disco con dano disperso saldria rojo del todo) y
                  mezclarla proporcionalmente esconde el dano pequeno — y 1 MB roto
                  dentro de 18 GB puede llevarse un clip entero.
    mas claro     SIN MEDIR. El clonador no dijo nada de ese tramo, y eso NO es lo
                  mismo que "leido bien". Confundirlos es la trampa 93 otra vez.

  Y EL FONDO DEL ZOOM. El clonador midio con un grano —64 KB en el rescate real— y
  por debajo de eso el mapa no sabe mas. Al pulsar un tramo mas pequeno, en vez de
  dibujar cuadros creibles y vacios, el panel de la derecha lo dice: "aqui se acaba
  lo que el mapa sabe". Bajar de verdad obligaria a LEER el disco, y eso se pide
  aparte con el coste delante (§3.4 del documento) porque en un medio que ya falla
  releer una zona rota la fuerza.

  BANCOS:
    gui\build\test_mapamodelo.exe                 la logica del mapa, 32 comprobaciones
    gui\build\test_divisor.exe -platform offscreen las cuatro disposiciones
    gui\build\piel_shot.exe -platform offscreen <carpeta>   retrata tambien esta ventana


  EL ZOOM Y LA LUPA (v0.5, pasos 4-5 de DISENO-APARIENCIA.md)

  Pulsar un cuadro BAJA UN NIVEL: ese tramo pasa a ser todo el mapa. La MIGA DE PAN
  de arriba es el camino de vuelta, y esa vuelta es la mitad de la funcion — un zoom
  del que no se sale deja al usuario perdido dentro de cientos de GB sin saber donde
  esta. Cada paso de la miga lleva su tamano y su offset.

  Solo se puede bajar a un tramo que este DENTRO del que se mira. Bajar a otro sitio
  no seria bajar, seria saltar, y entonces "volver" dejaria de significar nada.

  LA LUPA, con tres aumentos, en el panel de la derecha:

    x1  la zona        que dice el mapa de ahi. SALE DE MEMORIA, asi que se refresca
                       al pasar el raton por encima: es gratis.
    x2  la estructura  busca ftyp / moov / mdat / wide / mvhd / trak en lo leido. Es
                       lo que convierte "aqui hay bytes" en "aqui empieza un video".
    x3  los bytes      el volcado hexadecimal con su columna de texto.

  Los x2 y x3 LEEN EL DISCO, asi que esperan a que se pulse. Pasar el raton por
  encima nunca lee: hacerlo en un mapa de un disco moribundo seria justo lo
  contrario de pedir permiso.

  EN EL BOCETO LA LUPA FLOTABA sobre el mapa siguiendo al cursor. Aqui vive en el
  panel de la derecha, y es una desviacion consciente: con el divisor puesto ya HAY
  un panel al lado, y una lupa flotante taparia justo el mapa que se esta mirando
  para ensenar lo que el panel puede ensenar sin tapar nada.

  LA PETICION DE LECTURA. Bajar por debajo del grano del mapa obliga a leer el
  disco, y eso NO se hace a espaldas de nadie: en un medio que ya falla, una lectura
  no solicitada puede estar forzando justo la zona mala porque alguien tenia
  curiosidad. Sale un dialogo con TRES cifras, no solo el tamano:

      zona sana:  15,7 KB · menos de 1 s · sin riesgo
      zona rota:  15,7 KB · hasta 3 min  · LO FUERZA

  Los mismos bytes, dos decisiones completamente distintas. El tiempo sale de una
  medida real: durante el rescate, los eventos de bloque defectuoso del disco P:
  salian uno cada TRES SEGUNDOS, o sea que cada bloque que el disco no puede dar
  cuesta segundos de reintentos antes de rendirse.

  Dos detalles del dialogo que no son adorno: en una zona rota el boton por defecto
  es NO (pulsar Intro sin leer no puede acabar forzando el disco), y la casilla de
  "no volver a preguntar" vale SOLO para zonas sanas y se desactiva cuando estas
  mirando una rota — marcarla ahi prometeria lo contrario de lo que hace.

  BANCOS:
    gui\build\test_zoom.exe    la ruta y el coste, 37 comprobaciones
    piel_shot                  ademas del retrato, PULSA el mapa de verdad y comprueba
                               que la miga crece y que se vuelve

  OJO al escribir bancos de esta ventana: bajar dos niveles seguidos acaba pidiendo
  permiso, y un dialogo modal en un banco sin nadie delante espera para siempre. El
  retrato se colgo asi la primera vez. El dialogo no es el fallo — es la funcion; lo
  que no puede hacer el banco es provocarlo.


  LAS MARCAS Y LA PANTALLA DE APARIENCIA (v0.5, pasos 7-8)

  CTRL+CLIC en un cuadro lo MARCA; sin Ctrl, baja un nivel. Dos gestos distintos
  para dos intenciones distintas —"acuerdate de esto" y "meterme aqui"— porque
  marcar al bajar llenaria el mapa de numeros que nadie pidio.

  Y lo que hace que esto valga la pena NO es comparar dos zonas: LAS MARCAS SON EL
  PLAN DE RELECTURA. La barra de abajo suma solo las que caen sobre zona ilegible y
  dice "15 GB por releer en 2 zonas, desbloquean 8 clips" — que es exactamente lo
  que '-recovery-plan' calcula en consola. Es el unico punto de toda la interfaz
  nueva que se enchufa con motor que ya existia.

  DOS FORMAS DE INFLAR ESA CIFRA, y las dos estan cerradas:
    - contar marcas sobre zonas SANAS. Una marca ahi es un recordatorio, no trabajo
      pendiente: meterla sumaria sitios que ya se leyeron bien.
    - sumar el TAMANO de la marca en vez de los bytes ilegibles. Un cuadro de 8 GB
      con 1 MB roto son 1 MB por releer, no 8 GB — y sobre un disco entero eso
      serian cientos de GB inventados.
  La cifra del plan es la que decide si merece la pena volver a conectar un disco
  moribundo. Si sale inflada, nadie lo intenta.

  "Exportar el plan..." lo guarda con los offsets y los tamanos EN CRUDO, que es lo
  que hace falta para volver a leer esas zonas — no un resumen bonito del que luego
  no se pueda hacer nada.

  LA PANTALLA DE APARIENCIA: menu Apariencia -> "Apariencia...", o el boton de la
  ventana del mapa. Todo lo que se puede ajustar, en un sitio:

      tema                      claro / oscuro / seguir al sistema
      columnas del mapa         ajustar al ancho, o 1/2/4/8/16/32
      tamano de celda           fino 6 px · medio 9 px · grueso 14 px
      marcar donde hay video    si / no
      lupa disponible           si / no
      aumento por defecto       x1 / x2 / x3
      marcas a la vez           1 / 2 / 3 / 6 / 12
      al llegar al maximo       descartar la mas vieja / no aceptar mas
      mostrar el plan           si / no

  LA REGLA QUE ORDENA ESA PANTALLA, y que hay que defender: APARIENCIA GOBIERNA
  COMO SE VE, NO QUE HACE. No entran el motor, la tolerancia, los destinos ni el
  formato de nombres —ese ultimo cambia lo que se escribe en disco, no como se
  pinta—. Una pantalla de ajustes sin frontera acaba siendo el cajon donde va todo
  lo que no se sabe donde poner.

  Sobre las COLUMNAS, que es lo que mas precision gana: sobre 599 GB en un panel de
  300 px, 1 columna son 18,2 GB por cuadro y 8 columnas son 2,3 GB. Ocho veces mas
  precision sin ocupar un pixel mas — en una tira estrecha el ancho sobra y el alto
  no.

  BANCO: gui\build\test_marcas.exe (39 comprobaciones)

  QUE MERECE LA PENA RELEER DEL DISCO ('-check-full' sobre el fichero DANADO):

     Al final del informe salen las REGIONES A CERO. Cuando el rescate no puede leer un
     sector escribe ceros y sigue, asi que el dano queda grabado en el fichero como bloques
     enteros a cero ALINEADOS al tamano con el que se leyo el disco. Eso convierte "hay
     artefactos por el final" en "el megabyte 61 no se pudo leer", y dice exactamente que
     habria que releer si el disco vuelve a conectarse.

     Medido en un clip real: un unico megabyte ilegible en medio se llevaba por delante
     medio segundo de sonido Y un fotograma, con casi un segundo de separacion entre los dos
     sintomas. Sin este informe parecian dos averias distintas.

     Lo que el informe NO hace es adivinar: un tramo de ceros PEQUENO al final puede ser
     relleno legitimo del 'mdat' (las camaras lo sobredimensionan mientras graban) o los
     ultimos bloques ilegibles, y por el tamano no se distingue. Ahi lo dice en vez de
     elegir. Uno grande al final si es dano: ninguna camara rellena 59 MB.

     Los tres primeros de los modos de imagen trabajan sobre una imagen YA ESCANEADA: necesitan
     el censo GENERICO (<imagen>.mp4map.json), que se hace una vez con el modo Escanear.
     Si falta, la GUI lo dice y te lleva a escanear, en vez de dejar que el motor falle
     con un mensaje que no ayuda. Ojo: el censo de la familia Sony (.clipmap.json) NO
     sirve para esto, aunque de la sensacion de que ya escaneaste.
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
  - En "Sacar los videos", la casilla de ENSAYO viene MARCADA de fabrica. Ese modo
    puede escribir cientos de GB en discos ajenos, y escribir 500 GB sin querer no se
    deshace. Ojo con una cosa: el ensayo no es "no toca nada" — si escribe el CSV con
    el plan al lado de la imagen.
  - En "¿Este video esta bien?", la comprobacion rapida mira una muestra del PRINCIPIO.
    Para un video con danos EN MEDIO eso dice "limpio" y se queda tan ancho: medido
    sobre cinco clips reales, cuatro pasaban la rapida y uno tenia 9.084 fotogramas
    rotos de 10.014. Marca "comprobar entero" cuando la respuesta importe.

PARA QUIEN TOQUE ESTE CODIGO:

  Hay un banco de pruebas que corre SIN PANTALLA (gui\tests\preview_dump.cpp, objetivo
  PreviewDump). Compila los MISMOS fuentes que la aplicacion y solo cambia el main();
  con "-platform offscreen" crea las ventanas de verdad sin pintarlas, y vuelca el
  comando que genera CADA combinacion de modo y opciones, mas si cada control esta
  visible y habilitado.

      $env:PATH = "C:\Qt\6.11.0\mingw_64\bin;C:\Qt\Tools\mingw1310_64\bin;$env:PATH"
      & "C:\Qt\Tools\CMake_64\bin\cmake.exe" --build gui\build
      gui\build\PreviewDump.exe -platform offscreen > despues.txt
      fc gui\tests\comandos-esperados.txt despues.txt

  LA LINEA DEL PATH NO SOBRA. Sin ella los cinco ejecutables mueren al arrancar sin decir
  una palabra, con codigo -1073741515 (0xC0000135, "falta una DLL"): buscan las Qt6*.dll y
  no estan. Y lo que hace perder el rato es que un banco que no llega a arrancar produce
  una salida VACIA, o sea cero diferencias, o sea que parece que paso. Compara siempre el
  numero de filas: son 726 (eran 661 antes del modo 11 y de la casilla del nombre original).

  Es lo que hace verificable esta parte del proyecto: el contrato entre la interfaz y
  el motor es el COMANDO GENERADO, y eso es texto que se compara. Lo que NO comprueba
  es como se VE — eso sigue necesitando ojos.

  Y hay otros cuatro bancos, de la logica que lee lo que el motor escribe:

      gui\build\test_checkreport.exe     el log de la autocomprobacion
      gui\build\test_censusmodel.exe     los tres censos
      gui\build\test_extractplan.exe     el CSV del extractor
      gui\build\test_piezas.exe          los tres juntos, contra datos reales

  OJO, DOS TRAMPAS QUE DAN FALLOS QUE NO EXISTEN:

  1. RECOMPILA ANTES DE CREERTE UN FALLO. Un banco sin recompilar mide el binario
     anterior. Paso dos veces el mismo dia, y las dos el "fallo" desaparecio al
     construir. Es la misma familia que las trampas 27, 28, 77 y 78 de la BITACORA.
  2. NO CORRAS test_checkreport MIENTRAS CORRE EL ARNES DEL MOTOR. Lee los logs reales
     de testbed\logs\, que son justo los que el arnes REESCRIBE mientras trabaja: salen
     informes a medias y cifras que no cuadran, y no hay nada roto. Espera a que termine.
