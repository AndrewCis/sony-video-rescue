# Caso real de regresión — rescate del 2026-08-05

Los dos ficheros que resumen un rescate de verdad: un disco de 4 TB moribundo
(WDC WD40NPZZ, 1.318 errores de lectura sin corregir con solo 524 horas de uso) del que
se clonaron 592,6 GB y se censaron **1015 candidatos de vídeo**.

| fichero | qué es |
|---|---|
| `datos.img.mp4map.json` | el censo: 1015 clips con offset, tamaño, marca y veredicto estructural |
| `datos.img.mapa.txt` | el mapa del clonado: 214.806 tramos con su estado (`+` bien, `-` fallo, `?` pendiente, `z` salió a ceros) |

**La imagen de 599 GB NO está aquí ni hace falta.** El plan por valor y `-verify` leen solo
estos dos ficheros; la imagen no se abre. Vive en un disco externo (`<letra>:\rescate\`).

## Para qué sirve guardar esto

Un caso real vale más que mil sintéticos, y está demostrado: la **primera** corrida de
`-verify` contra la biblioteca real destapó un fallo que el banco sintético no podía
encontrar — los ficheros acompañantes (`.clipmap.json`, `.report.json`) llevan la misma
etiqueta `cNNNN` que el vídeo y lo tapaban en el índice (BITACORA §3 trampa 73).

## Resultados conocidos, para comprobar contra ellos

- censo: **1015** clips, imagen de 599,0 GB
- mapa: **214.806** líneas; 212.505 `+`, 336 `-`, 1.581 `?`, 384 `z`
- veredictos con la medida correcta (daño **dentro de las muestras**, no en bruto):
  **993 limpios, 6 con huecos, 5 dañados, 11 con estructura incompleta**
- de los 22 clips tocados por tramos ilegibles, **11 lo eran solo en relleno** del `mdat`
- plan por valor: de los 6.536 MB pendientes, solo **1.160 MB** caen dentro de vídeos, y
  se concentran en tres zonas
- 5 de los 16 "clips rotos" resultaron no ser ficheros: `mdat` aparecido por azar, sin
  alinear a sector (trampas 63-66)

## Uso

```
untrunc -verify -dst <dir_biblioteca> [-dst-more <d2>] casos/rescate-2026-08/datos.img
```
Se le pasa la ruta de la imagen aunque el fichero no exista: solo se usa para encontrar el
`.mp4map.json` de al lado.
