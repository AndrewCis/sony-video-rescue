# Diseño v0.3 — Rescate del **medio** dañado

> **Qué es esto.** El plan para la siguiente capa del proyecto: que la herramienta sepa
> leer un disco moribundo, no solo reparar los archivos que salen de él. Nació de un caso
> real el **2026-08-05** y todo lo que hay aquí está medido sobre ese caso, no imaginado.
>
> **Si retomas el proyecto desde cero**, lee antes `LEEME-PRIMERO.md` → `PROYECTO.md` →
> `BITACORA.md`. Este documento asume que ya conoces el motor.
>
> **Estado a 2026-08-16.** (La cabecera anterior decía 08-05 y ya no era cierta:
> contradecía a su propio cuerpo, donde B y D salen marcadas como hechas.)
>
> | Pieza | Qué es | Estado |
> |---|---|---|
> | **A** | Clonador (`clonar.ps1`) | ✅ hecha y verificada sobre un disco real |
> | **B** | Informe de daño | ✅ hecha, **como subproducto de la D** (`<imagen>.extract.csv`) |
> | **C** | Plan de recuperación por valor | ⬜ **abierta** → paso 12 de `PLAN-v0.4.md`. Ya tiene caso de regresión real y *offline* en `casos/rescate-2026-08/`: los 6.491,1 MB de zonas sin `+` se reproducen hasta el decimal |
> | **D** | Extractor con nombres (`-extract`) | ✅ hecha y verificada sobre el disco real (1015 clips, 538,4 GB entregados) |
> | **E** | Clonador en C++ | ⬜ **abierta** → paso 15. Necesita un medio real que se porte mal para probarse de verdad |

---

## 1. De dónde sale esto: el caso real

Juan conectó un disco de 4 TB que Windows no podía leer. Contenía varios cientos de GB de
vídeo de tres cámaras (Sony A6400, Nikon D5500, Canon). Lo que se encontró:

| | |
|---|---|
| Disco | `WDC WD40NPZZ-00PDPT0`, serial `WD-WX11D88EJ3UP`, 4 TB (7.814.037.168 sectores de 512 B) |
| Cómo lo veía Windows | "Partición protectora GPT" de 2048 GB + 1678 GB sin asignar |
| Estado real | GPT **intacta** pero ilegible de forma intermitente; 1318 errores de lectura no corregidos; 45 eventos de disco en 30 min |
| Zona dañada | Concentrada al **principio**: 3 sectores legibles de los primeros 1152 |
| Zona de datos | Sana: ~65 MB/s sin errores |
| Datos escritos | Hasta ~500-600 GB; de 600 GB en adelante, todo ceros |

**El diagnóstico que importa:** no era corrupción del sistema de archivos, era **falta de
fiabilidad de lectura**. Windows no montaba el disco porque las lecturas le fallaban al
enumerarlo, no porque la estructura estuviera rota.

### Resultado del rescate

| | |
|---|---|
| Clonado (1→600 GB) | **592,6 GB en 3,3 h**; 136 MB fallados, 6.400 MB saltados |
| Vídeos encontrados | 1015 en el censo, **1.010 reales** (5 eran `mdat` fantasma) · 538,4 GB |
| Perfectos | **993** |
| Sin índice (datos íntegros) | 11 |
| Con huecos internos | 6 |
| Ambas cosas | 5 |
| **Perdido de verdad** | **1,16 GB de 538 → 0,2 %** |
| Nombres originales | **perdidos** (la región del índice tenía 3 sectores vivos de 1152) |

> Cifras corregidas el 2026-08-16: 993/6 en vez de 992/7 (medida del daño dentro de las
> muestras, no en bruto), y 1.010 vídeos reales en vez de 1015 (cinco fantasmas). Ver §7.

---

## 2. El hallazgo: **recuperación guiada por contenido**

Es la idea central de este documento. Conviene ser **preciso** con lo que tiene de nuevo,
porque hay precedentes parciales y sobrevender esto no ayudaría a nadie:

| herramienta | qué hace | qué le falta |
|---|---|---|
| `ddrescue` | `--domain-logfile` permite **restringir** el rescate a un conjunto de rangos | no calcula esos rangos: se los tienes que dar tú |
| `ddrutility` (`ddru_ntfsfindbad`) | **sí** relaciona sectores malos con los archivos afectados | lo hace **leyendo el MFT**: si el sistema de archivos murió, no sirve |
| recuperadores comerciales (R-Studio, DMDE…) | recuperan archivos concretos y priorizan | dependen igualmente de metadatos del sistema de archivos, o carvean sin cruzar con el mapa de daño |

**Lo que aporta esto:** deducir el mapa de archivos **del propio contenido carveado**, sin
sistema de archivos, y cruzarlo con el mapa del clonado para decidir por qué sectores vale
la pena pelear y en qué orden.

Es una franja estrecha, pero es exactamente la del caso real: el índice estaba muerto (3
sectores legibles de 1152), así que `ddru_ntfsfindbad` no habría podido ayudar. El censo
de vídeos sí, porque las balizas de los archivos están repartidas por todo el disco.

> ⚠️ **Premisa NUNCA verificada (anotado el 2026-08-16).** Este documento da NTFS por hecho
> aquí y en §2, y el argumento competitivo de §2 se apoya entero en ello. Nunca se confirmó:
> un disco externo de 4 TB usado con cámaras es muy probablemente **exFAT**, que **no tiene
> MFT** —guarda los nombres en entradas de directorio UTF-16 repartidas por el volumen—, así
> que el barrido de registros `FILE0` que salió a cero no prueba que el índice muriera:
> prueba que no era NTFS, o que no estaba donde se buscó. El sector que lo habría zanjado,
> el **2048**, no se leyó nunca. Ver BITACORA trampas 84 y 85.

> ⚠️ Antes de publicar esta afirmación en cualquier sitio, **verifícala**: el panorama de
> herramientas cambia y esta comparación se escribió de memoria, sin revisar el estado del
> arte a fondo.

`ddrescue` y sus equivalentes, en su uso normal, tratan **todos los sectores malos por
igual**, porque no saben qué archivos hay dentro. Nosotros sí lo sabemos, porque
**carveamos primero**.

En el caso real eso cambió el problema por completo:

```
6.536 MB de tramos no recuperados
  └─ 1.160 MB dentro de vídeos          <- lo único que importa
      └─ 801 MB en TRES sitios concretos <- el 69 % del valor
  └─ 5.376 MB en espacio que no pertenece a ningún archivo  <- irrelevante
```

Una pasada ciega sobre los 6.536 MB, al ritmo medido de ~2,5 s por bloque de 64 KB,
habría sido de **~87 horas**. Sabiendo dónde estaban los vídeos se reduce a tres comandos
dirigidos.

**Corolario de diseño:** el orden correcto de un rescate no es *clonar todo → carvear*,
sino **clonar lo fácil → carvear → volver a por lo difícil, ordenado por valor**.

---

## 3. Lo que ya existe y funciona

### `clonar.ps1` (+ `clonar-run.ps1`) — pieza A, **hecha y verificada**

Clonador tolerante a fallos para Windows, con la lógica de `ddrescue`:

- **No insiste ante un error**: marca, salta hacia delante, sigue. Lo difícil se deja para
  una segunda pasada. Si el disco muere a mitad, ya tienes salvado todo lo fácil.
- **Mapa persistente**: se puede parar con `Ctrl+C` y reanudar con el mismo comando.
- **Dos pasadas**: la 1 con bloques de 4 MB, la 2 con 64 KB solo sobre lo pendiente.
- **Detección de ceros** (`-ReintentosCeros`): ver trampa 3 más abajo.
- **Comprobación de espacio** antes de empezar, y verificación del modelo del disco
  (`-ModeloEsperado`) para no leer el disco equivocado.

Verificado: clon de un rango de 1 GB **byte a byte idéntico** (SHA1) a una extracción
independiente del mismo rango.

```powershell
# pasada 1
.\clonar.ps1 -Disco 2 -Destino E:\rescate\datos.img -DesdeGB 1 -HastaGB 600 -ModeloEsperado WD40NPZZ
# pasada 2, solo lo pendiente
.\clonar.ps1 -Disco 2 -Destino E:\rescate\datos.img -DesdeGB 1 -HastaGB 600 -Pasada 2 -ModeloEsperado WD40NPZZ
```

### Scripts de diagnóstico sueltos (en la raíz del repo)

`diag-disco5.ps1`, `diag-zonas.ps1`, `diag-velocidad.ps1`, `diag-frontera.ps1`,
`diag-4k.ps1`, `rescatar-cabecera.ps1`, `rescatar-cabecera2.ps1`, `marcar-danados.ps1`,
`prioridad.ps1`. Son de un solo uso pero documentan **cómo se diagnosticó**; conviene
consolidarlos en las piezas B y C en vez de dejarlos así.

---

## 4. Las piezas a construir

### Pieza D — **Extractor con nombres** — ✅ **HECHA** (2026-08-06, `src/extract.cpp` + `src/mp4meta.cpp`)

```
untrunc -extract -dst <dir> [-dst-more <d2,d3>] [-damage-map <mapa>] [-dry-run] <imagen>
```

Convierte una imagen carveada en una biblioteca usable. **Entrada:** la imagen + su
`<imagen>.mp4map.json` (censo) + opcionalmente `<imagen>.mapa.txt` (mapa del clonado).

**Qué hace, por cada clip del censo:**
1. Lee su `moov` **desde dentro de la imagen** (unos cientos de KB) — sin extraerlo antes,
   así los 538 GB se leen una sola vez. Recorrido de boxes a mano, sin libavformat, para
   que sobreviva a ficheros rotos (`mp4meta.cpp`).
2. Nombra `AAAA-MM-DD_HH-MM-SS[_cámara][_WxH]_cNNNN[_daño].EXT`. La etiqueta `cNNNN` es el
   índice del censo: el nombre siempre se puede cruzar con el informe.
   - **fecha**: `com.apple.quicktime.creationdate` / `©day` primero (llevan la hora local
     de la cámara), `mvhd` de respaldo. En el caso real: 959 del `mvhd`, 29 de QuickTime,
     27 sin fecha de 1015.
   - **cámara**: solo si se sabe de verdad (`make`/`model`, o `XAVC`→Sony, `crx `→Canon).
     Las marcas de contenedor (`mp42`, `isom`, `qt  `) no se ponen: no informan.
   - **extensión**: `qt  `→`.MOV`, `crx `→`.CR3`/`.CRM` (según si hay 1 muestra o muchas),
     resto `.MP4`.
3. Añade el daño **medido** cruzando el mapa del clonado con las tablas `stco`/`stsc`/`stsz`:
   `_huecos-3pct`, `_DANADO-32pct`, `_incompleto`. Ver §6 trampa 11: medirlo sobre el
   rango entero del fichero da falsos positivos masivos. Y §6 trampa 13: nada de corchetes
   ni `%` en el nombre.
4. Los estructuralmente rotos van a `para-reparar/` **del destino que tenga hueco** — no
   del primero: ver §6 trampa 14.
5. Emite `<imagen>.extract.csv` — que **es** el informe de la pieza B.

**Sobre el espacio.** El diseño original proponía extraer del final hacia atrás y **recortar
la imagen** para no necesitar 538 GB libres. No se implementó, y a propósito:

- La alternativa es **repartir entre varios discos** (`-dst-more`), que es reversible.
  Casi nadie tiene un disco libre del tamaño de la imagen, pero sumando dos o tres sí sale
  (en el caso real había 947 GB repartidos en cinco discos para 538 GB de vídeo).
- Recortar es irreversible, y un fallo se lleva por delante la única copia del disco muerto.
- Implementar una función destructiva que no se puede probar sin arriesgar datos reales es
  mal negocio.

Queda pendiente, con la secuencia **extraer → verificar → recortar** y un registro para
reanudar, para el caso en que de verdad no haya espacio en ningún sitio. Mientras tanto el
extractor dice cuánto falta y qué clips se quedaron fuera, y **se reanuda solo**: compara
por la etiqueta `cNNNN` y el tamaño, así que basta añadir un destino y relanzarlo.

---

### Pieza B — **Informe de daño** — ✅ **HECHA como subproducto de la D**

El `<imagen>.extract.csv` que emite `-extract` ya trae, por vídeo: índice, offset, bytes,
fecha y de dónde salió, cámara, resolución, códecs, MB ilegibles **dentro de las muestras**,
MB ilegibles en bruto, MB de datos reales, veredicto y nombre del fichero. Con `-dry-run`
se obtiene sin escribir un solo byte de vídeo — que es exactamente el "informe de daño"
que pedía esta pieza.

Un `-damage-report` suelto seguiría teniendo sentido como comando propio (más barato de
explicar), pero la información ya está. La descripción original se conserva abajo porque
la **tabla de veredictos** sigue siendo la especificación:

`untrunc -damage-report <imagen> <mapa>`

Cruza el censo con el mapa del clonado y emite, **por vídeo**, cuántos bytes no se
pudieron leer. Hoy esto lo hace `marcar-danados.ps1`.

**Por qué hace falta:** el censo solo comprueba la **estructura** (que estén el `ftyp`, el
`moov` y el `mdat`). Un vídeo puede pasar esa prueba y tener agujeros dentro. En el caso
real, **7 de los 999 "completos" tenían huecos** y se habrían dado por buenos.

**Veredictos:**

| estructura | bytes ilegibles | veredicto |
|---|---|---|
| ok | 0 | `limpio` |
| ok | >0 | `con huecos` |
| rota | 0 | `estructura incompleta` (datos íntegros → recuperación total) |
| rota | >0 | `DAÑADO` |

**Salida:** CSV + resumen por consola. ⚠️ Escribir el CSV en cultura invariante: con
decimales de coma, releerlo convierte `3.910,2` en `39102`.

---

### Pieza C — **Plan de recuperación por valor** *(la aportación; ver §2 para qué tiene exactamente de nuevo y qué no)*

`untrunc -recovery-plan <imagen> <mapa>`

Emite los rangos del disco que conviene releer, **ordenados por MB de vídeo que
desbloquean**, y descarta explícitamente los tramos rotos que no tocan ningún archivo.

**Salida esperada** (formato real del caso):

```
clip   video MB   rotos MB   comando
1014      3.910      461,4   -DesdeGB 570 -HastaGB 571
 480      6.511      204,0   -DesdeGB 250 -HastaGB 251
 937      4.071      136,0   -DesdeGB 421 -HastaGB 423
...
total dentro de vídeos: 1.160,1 MB (de 6.536 MB pendientes)
el resto, 5.375,9 MB, no pertenece a ningún vídeo: no vale la pena
```

**Regla de parada, aprendida en el caso real:** si al releer un rango la posición no
avanza, `fallados` sube y la velocidad de copia se queda en 0,0x MB/s durante varios
minutos, **esa zona está muerta** — hay que abandonarla, no insistir. En el caso real, 7
minutos de esa señal predijeron correctamente que 4,5 horas más no habrían recuperado
nada.

---

### Pieza E — **El clonador en C++** *(sin prisa)*

Portar `clonar.ps1` al motor (`src/imager.cpp`) para que sea multiplataforma y rápido. La
versión PowerShell hace el trabajo; esto es para cuando el resto esté hecho.

Si se hace, conservar **exactamente** estos comportamientos, que son los que hacen que
funcione: saltar al primer error, mapa reanudable, dos granularidades, y la detección de
ceros.

---

## 5. Formatos de datos

### Mapa del clonado — `<imagen>.mapa.txt`

Una línea por tramo, texto plano:

```
<offset_en_el_disco> <tamaño> <estado>
```

| estado | significado |
|---|---|
| `+` | copiado correctamente |
| `-` | ilegible (la lectura dio error) |
| `?` | saltado sin intentar (zona mala; se revisa en la pasada 2) |
| `z` | leído pero **todo ceros** tras reintentar: puede ser vacío real o fallo disfrazado |

⚠️ Los offsets son del **disco**, no de la imagen. Si la imagen empieza en el byte N,
`offset_imagen = offset_mapa − N`.

⚠️ Los tramos de la pasada 1 miden 4 MB y los de la 2, 64 KB. Al consultar el mapa hay que
buscar **el tramo que CONTIENE la posición**, no el que empieza exactamente en ella (ver
trampa 5).

### Censo de vídeos — `<imagen>.mp4map.json`

Lo emite `-mp4-scan` (ya existe). Por clip: `index`, `off`, `end`, `bytes`, `brand`,
`has_moov`, `has_mdat`, `truncated`, `resyncs`, `gap_bytes`, `rooted_at_mdat`, `note`.

---

## 6. Trampas aprendidas *(las de verdad, todas costaron tiempo)*

**1. Windows devuelve CEROS en vez de dar error.** Cuando el controlador no puede leer un
sector, a veces devuelve ceros y la lectura parece haber funcionado. Así se perdió el
primer GB entero del caso real: 191 MB de ceros donde había tabla de particiones e índice,
y el clonador lo dio por copiado. **Toda lectura que salga todo a cero hay que
reintentarla y marcarla.** Es la trampa más peligrosa porque no hace ruido.

**2. Leer en bloques pequeños salva lo que los grandes pierden.** Pedir 2 MB de golpe falla
si hay **un solo** sector malo dentro. Sector a sector se salvan los vecinos sanos. En el
caso real, la cabecera falló 40 veces seguidas leyendo 2 MB, y sector a sector se
recuperaron 3 sectores. Poco, pero la técnica es correcta.

**3. Saltar vence a insistir.** Con un disco que tarda 2-5 segundos en rendirse por bloque,
esperar a 3 fallos consecutivos antes de saltar son 9 minutos tirados por cada bache.
Saltar al **primer** fallo y volver en la segunda pasada es estrictamente mejor.

**4. `[Math]::Min` en PowerShell elige la sobrecarga de 32 bits** si el primer argumento lo
es, y entonces un rango de 600 GB (644.245.094.400) no le entra. Se manifiesta **solo con
rangos mayores de 2 GB**, así que las pruebas pequeñas pasan por debajo del radar. Todo a
`[int64]` explícito.

**5. El mapa se consulta por posición, no por clave.** La pasada 1 anota tramos de 4 MB y la
2 pregunta cada 64 KB: buscar la clave exacta solo reconoce el primer trozo de cada bloque
y **relee los otros 63**. Síntoma delator: la pasada 2 avanza linealmente y muestra
`0 MB fallados` — si de verdad fuera a las zonas rotas, casi todo lo que tocara fallaría.

**6. `Measure-Object -Property` no funciona sobre tablas hash** (no exponen las claves como
propiedades). Hay que sumar a mano.

**7. La política de ejecución de scripts** bloquea los `.ps1` aunque seas administrador.
`Set-ExecutionPolicy -Scope Process Bypass -Force` afecta solo a esa ventana.

**8. `Start-Process -Verb RunAs` y `-RedirectStandardOutput` son incompatibles** (conjuntos
de parámetros distintos). Para leer la salida de un proceso elevado: un envoltorio con
`Start-Transcript`.

**9. No se pueden pasar bytes nulos como patrón a `grep`** (el argumento se corta en el
primer cero). Para buscar texto UTF-16 en un binario: `strings -e l`.

**10. El propósito manda sobre la completitud.** El disco se degradaba mientras
trabajábamos: la misma zona pasó de 100 MB/s sin errores a 4 MB/s con fallos en 20
minutos, y la cabecera de legible a 40 fallos seguidos. Con un medio así, **cada minuto
gastado en algo de bajo valor es material perdido en otro sitio**.

**11. Los ceros de relleno no son daño** *(descubierta al construir la pieza D)*. Un MP4 de
cámara no es sólido: el `mdat` se sobredimensiona mientras se graba y el sobrante queda a
cero. El clonador marca esos bloques como sospechosos —con razón, porque un disco moribundo
también devuelve ceros en vez de un error— y si el daño se mide sobre el rango entero del
fichero, **un vídeo perfecto sale marcado como dañado**. Medido: de los 11 primeros clips,
8 eran falsos positivos; en el clip 2 eran 3 MB de ceros pegados justo delante del `moov`.
La medida correcta cruza los tramos ilegibles con lo que reclaman las tablas
`stco`/`co64` + `stsc` + `stsz` — solo cuenta lo que alguna muestra usa de verdad.
Contraprueba obligatoria: los 12 clips que el análisis anterior daba por dañados **siguen
marcados**, con las mismas cifras.

**12. La fecha del `mvhd` puede ser la de la copia.** Ver BITACORA §3 trampas 42-46 para las
cinco trampas de metadatos (fecha de copia vs de grabación, `gmtime` vs hora local, marca de
contenedor vs de cámara, tipos numéricos en `ilst`, `meta` FullBox vs box normal).

**13. Nada de `[` `]` ni `%` en los nombres que generes.** PowerShell trata los corchetes en
`-Path` como clases de caracteres, así que `Remove-Item "...[incompleto].MP4"` **no borra
nada y no da error**. Se pisó de verdad limpiando tres extracciones a medias: se creyó
hecho y el disco seguía lleno. El sufijo de daño pasó de `_[huecos 3%]` a `_huecos-3pct`.

**14. Una excepción al reparto de destinos es un agujero en el reparto de destinos.** Los
clips rotos iban a `para-reparar/` del primer destino **sin comprobar espacio**. Con 17 GB
de rotos y 297 libres parecía inocuo; en la corrida real se comió los 10 GB de reserva y
falló al escribir tres ficheros. Si una ruta del código elige destino, todas deben hacerlo.

**15. Verifica por TAMAÑO, no por presencia.** Un fallo de escritura deja el fichero a
medias, con su nombre correcto y su etiqueta correcta. Contar ficheros daba 1015 de 1015;
comparar cada tamaño contra el censo destapó que eran 1012 buenos, uno a un tercio y dos de
0 bytes. **La comprobación de una extracción es la suma de bytes por clip, siempre.**

---

## 6-bis. Qué de todo esto es GENERAL y qué es de este caso

Importa saberlo antes de construir: un documento de diseño sin sus límites engaña.

### General — vale para cualquier medio dañado

- **La recuperación guiada por contenido** (§2). No depende del formato ni del medio: si
  sabes qué archivos hay y dónde, puedes pelear solo por los sectores que están dentro de
  ellos y en orden de valor. Es la aportación y es universal.
- **El algoritmo del clonador**: saltar al primer error en vez de insistir, mapa
  reanudable, dos granularidades, extraer→verificar→recortar.
- **Las diez trampas** (§6). La de los ceros silenciosos, la de leer en bloques pequeños,
  la regla de parada de una zona muerta, el recorte progresivo para no necesitar el doble
  de espacio. Ninguna es de este disco en particular.

### Específico — no asumas que se repite

- **El censo solo encuentra VÍDEO.** Hoy "guiada por contenido" quiere decir "guiada por
  vídeo", porque `-mp4-scan` busca balizas de MP4/MOV, Sony y MPEG-TS. Quien traiga fotos,
  RAW, documentos o archivos comprimidos **no tiene censo que cruzar**, y las piezas B y C
  se quedan sin entrada. Para generalizarlo haría falta un censo con firmas de más tipos
  (JPEG, CR3/ARW, ZIP, PDF...) o apoyarse en un carver existente. **Es la mayor limitación
  del diseño.**
- **Asume que el sistema de archivos se perdió.** Es el caso menos común: normalmente
  sobrevive y basta con copiar los archivos por su nombre. Todo este flujo es el plan B.
  Un rescate bien hecho **siempre debe intentar antes montar la imagen**.
- **El clonador es solo Windows** (PowerShell + `\\.\PhysicalDriveN`). En Linux o macOS,
  `ddrescue` ya hace ese trabajo y mejor; ahí las piezas útiles son la B, la C y la D.
- **El patrón de daño fue el de ESTE disco**: concentrado al principio, con la zona de
  datos sana. Otro disco puede tener el daño repartido, o justo al revés. Lo que se
  generaliza es **medir dónde está el daño antes de decidir la estrategia** (§ diag-zonas),
  no el resultado que dio aquí.
- **Los números de §7 son para validar, no una expectativa.** Que aquí saliera un 0,2 % de
  pérdida no dice nada sobre el próximo disco.

### Consecuencia práctica

Si el objetivo es que esto sirva "a cualquiera", el trabajo que más amplía el alcance
**no** es ninguna de las piezas A-E: es **ampliar el censo a más tipos de archivo**. Con
eso, B, C y D funcionan igual para las fotos de alguien que para los vídeos de Juan.

---

## 7. Datos de referencia para validar

Si alguien reconstruye estas piezas, estos son los números del caso real contra los que
comprobar que el resultado tiene sentido:

| magnitud | valor |
|---|---|
| Imagen clonada | 643.171.352.576 bytes (599 GB), desde el byte 1 GB del disco |
| Tramos en el mapa | 214.806 |
| Copiado bueno | 596,3 GB |
| Pendiente final | 6.467,1 MB |
| Recuperado en las pasadas 2 | 68,9 MB — **66,5 MB la pasada "equivocada" y solo 2,4 MB la dirigida** (ver abajo) |
| Clips en el censo | 1015 · 538,4 GB · el mayor de 8,8 GB |
| Reparto por marca | `mp42` 432, `qt  ` 285, `XAVC` 174, `isom` 78, `crx ` 21, `mp41` 20 |
| Veredictos | **limpio 993 · estructura incompleta 11 · con huecos 6 · DAÑADO 5** |
| MB rotos dentro de vídeos | 1.160,1 de 6.536 |
| Vídeos REALES | **1.010** — 5 del censo eran `mdat` fantasma (trampas 63-66) |

> **Veredictos corregidos el 2026-08-16.** Esta tabla decía *992 limpios / 7 con huecos*, y
> §1 lo mismo. Tras corregir la medida de daño —contar solo lo que reclaman `stco`/`co64` +
> `stsc` + `stsz`, trampa 41 de la bitácora— el clip 1001 (0,09 MB) pasó a limpio: todos sus
> bytes ilegibles caían en **relleno** del `mdat`. Importa porque esta es la tabla "datos de
> referencia para validar": quien reconstruya las piezas B/D con el código correcto y la
> comparara contra el número viejo concluiría que le falla.

> **Y un contradato medido contra la regla central de este diseño.** De los 68,9 MB
> recuperados en las pasadas 2, **66,5 MB los sacó la pasada "equivocada"** —la que por el
> bug del mapa (trampa 5) releía los 592 GB buenos y de paso tocaba tramos pendientes
> repartidos— y solo **2,4 MB** la pasada dirigida a las tres zonas de mayor valor. La zona
> con más valor teórico (clip 1014, 461 MB) estaba **físicamente muerta** y no soltó nada,
> mientras los tramos sueltos por zona sana sí rindieron. La **pieza C** (`-recovery-plan`)
> ordena por valor: debe contemplar una **pasada barata de barrido sobre lo pendiente
> disperso** antes o en paralelo al ataque dirigido, no solo el ataque dirigido.

Un clip de muestra verificado de punta a punta: **índice 7**, marca `XAVC`, offset
2.425.880.576, 588 MB → H.264 1920×1080 a 59,94 fps + PCM 48 kHz + pista `rtmd`, 94,1 s,
grabado el 2022-03-30 22:06:38, **decodifica sin un solo error**.

---

## 8. Orden sugerido

1. ~~**D (extractor)**~~ — ✅ **hecha el 2026-08-06**. `-extract`, con lectura de metadatos
   desde la imagen, nombres por fecha real, daño medido contra las tablas de muestras y
   reparto entre varios discos. Arnés de regresión byte-idéntico (912/832/686/847/846/357/912).
2. ~~**B (informe de daño)**~~ — ✅ **sale como subproducto de D** (`<imagen>.extract.csv`,
   obtenible con `-dry-run` sin escribir vídeo). `marcar-danados.ps1` queda obsoleto: además
   contaba el relleno como daño (trampa 11).
3. **A (consolidar el clonador)** — ya funciona; falta documentarlo en el README. Las
   trampas ya están en `BITACORA.md` §3.
4. **C (plan por valor)** — la aportación; merece estar en el motor. Lo que tiene de nuevo
   está acotado con honestidad en §2: no es "nadie lo hace", es "nadie lo hace **sin
   sistema de archivos**". Nota: ahora que D mide el daño **dentro de las muestras**, el
   plan por valor debe ordenar por eso y no por bytes ilegibles en bruto — releer relleno
   no desbloquea un solo fotograma.
5. **E (C++)** — cuando el resto esté hecho.
6. **El recorte progresivo de la imagen** dentro de D, si alguna vez hace falta de verdad
   (ver Pieza D: se descartó a favor del reparto entre discos, que es reversible).

---

## 9. v0.3c — lo que el rescate real enseñó, ya dentro del programa (2026-08-10)

Un patrón lo explica todo: **cada cosa que salió mal tenía la información en el log y nadie
la usaba.** El GOP lo decía. El `corrupt=0` lo decía. Los errores del decodificador lo
decían. El usuario tuvo que abrir VLC y decir "sale gris". Por eso esta tanda no añade
capacidades de rescate: añade que el programa **se comprueba a sí mismo**.

| lo que fallo en el rescate | lo que ahora hace el programa |
|---|---|
| un clip salio al 6 % y el numero paso desapercibido una hora | tras cada reparacion compara **fotogramas que habia** (tamaño ÷ peso por fotograma) con los que salieron, y avisa |
| un clip abrio y era una pantalla gris | decodifica una **muestra de 400 fotogramas** y canta los errores |
| elegir la referencia a mano entre 1015 videos, y aun asi mal | `-ref-auto` / `-repair-auto`: criba por fabricante y **peso por fotograma**. 2 s sobre 559 videos |
| 3 de 1015 ficheros truncados contados como buenos | `-verify`: compara **por tamaño** contra el censo, no por presencia |
| 5 "videos rotos" que no eran ficheros | el censo los marca SOSPECHOSOS y `-extract` los aparta en `sospechosos/` |

**La firma que faltaba.** `gop_bytes` (espaciado de balizas rtmd) solo existe para Sony.
Su equivalente general es **KB por fotograma** = bytes ÷ marcadores de unidad de acceso, y
tiene la propiedad que lo hace valioso: **se mide en los dos lados sin `moov`**. En un
fichero sin índice no hay resolución, ni fps, ni códec declarado — pero esto sí. Es lo que
separa la versión buena de una toma de su proxy de baja resolución, que van juntos en
cualquier biblioteca de GoPro o DJI, con la misma marca, el mismo firmware y la misma hora.

**Lo que este bloque NO resuelve, y hay que decirlo:** la segmentación de fotogramas sin
AUD (los `.MOV` de Canon). Es un buscador nuevo, no un ajuste. Sigue siendo el hueco más
grande del camino genérico, y ahora al menos el programa lo detecta y lo dice en vez de
devolver un fichero vacío en silencio.

**Y una decisión de alcance que hay que tomar conscientemente:** esto convierte el
proyecto de "reparador de archivos de vídeo" en "herramienta de rescate de medios". Es un
crecimiento coherente —un reparador que no sabe leer el medio dañado tiene un hueco justo
ahí— pero amplía el alcance. Si se prefiere mantenerlo estrecho, las piezas A-C pueden
vivir como herramientas auxiliares en `tools/` en vez de dentro del motor.
