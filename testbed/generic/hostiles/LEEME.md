# Ficheros HOSTILES — casos que deben NO tumbar el programa

Estos tres se versionan a proposito, en contra de la norma del banco generico ("fuera los
medios, dentro los scripts"). La razon: son la evidencia exacta de un fallo que MATABA el
proceso, y un generador que se desincronice del caso que reproduce no sirve de nada.

Los tres ficheros son IDENTICOS salvo en dos campos, y esa es toda la gracia:

| fichero | largesize del box | stsz | resultado esperado |
|---|---|---|---|
| `A-wrap-stsz4M.img` | **2^64-16** (la suma da la vuelta) | 4.000.000 | mismo informe que B y C |
| `B-wrap-stsz3.img` | 2^64-16 | 3 | mismo informe |
| `C-honesto-stsz4M.img` | 60 (honesto) | 4.000.000 | mismo informe |

`-mp4-scan` acepta los tres igual ("completo: deberia abrirse tal cual"), asi que nada los
filtra antes: el unico que puede pararlo es el recorrido de boxes.

## El fallo que reproducen

`forEachChild` en `src/mp4meta.cpp` comprobaba `off + size > len`. Con un largesize cercano
a 2^64 esa **suma da la vuelta**, la comprobacion pasa, y `b.len` sale enorme: el siguiente
que lea el box se sale del buffer. Medido:

```
A  ->  EXIT=-1073741819 (violacion de acceso), CERO lineas de salida
B  ->  EXIT=0, 16 lineas
C  ->  EXIT=0, 16 lineas
```

Y lo hacia en `-dry-run`, el modo que presume de no tocar nada. En el flujo insignia
—una pasada de horas sobre 1015 clips de un disco moribundo— un solo clip con el `moov`
pisado tumbaba la extraccion de los otros 1014.

Arreglo: comprobar con **resta**, `size > len - off`, como ya estaba escrito en
`mp4carve.cpp`. Trampa 75 de BITACORA.

## Uso

```
untrunc -extract -dst <tmp> -dry-run testbed/generic/hostiles/A-wrap-stsz4M.img
```
Los tres deben salir con EXIT=0 y el mismo numero de lineas. Si A difiere de B y C, la
regresion volvio.
