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

## Cómo terminó de verdad la biblioteca (estado al 2026-08-16)

El censo tiene **1015 entradas, pero solo 1010 son vídeos**: cinco eran fantasmas. Ese es
el número que importa, y no estaba escrito en ningún sitio.

| | |
|---|---|
| **vídeos reales** | **1.010** (no 1015) |
| limpios | 993 |
| con huecos | 6 |
| **reparados** | **10** |
| no recuperable | 1 (c888) |
| fantasmas, apartados en `sospechosos/` | 5 |

Los dos rescates que más valen, ambos con la referencia **elegida sola** por
`-repair-auto` (vecino a distancia 1 en el censo):

| clip | antes | después | referencia |
|---|---|---|---|
| **c876** | 2,2 MB (0 %) | **1.472 MB — 83 %** | `c0875` |
| **c887** | 1,9 MB (0 %) | **1.728 MB — 68 %** | `c0886` |
| c877 | 128 MB (13 %) | 128 MB (13 %) | `c0879` — mismo techo, pero ahora lo halla solo |

Dos clips 4K pasaron de **nada** a 3,2 GB que decodifican limpio. Y la prueba en seco
encontró **mejores referencias que las elegidas a mano**: 3705 fotogramas frente a 323
(trampa 71).

**c888 no se recupera, y se sabe por qué**: su `ftyp` cae en un offset que no es múltiplo
ni de 4 — el fichero no empieza ahí (trampa 70). Probablemente *sí* hay una grabación real
en esa zona con su comienzo en otro sitio; perseguirla exige volver a carvear desde
`datos.img`.

⚠️ **Dónde están los ficheros hoy**: la biblioteca quedó repartida, y **559 vídeos
(284 GB) están en un disco desconectado** — el de 300 GB que Juan sustituyó por uno de
1 TB. No se perdieron, pero no están a mano. La imagen `datos.img` vive en el disco de
750 GB, que ahora monta como `H:` (antes `E:`).

## Uso

```
untrunc -verify -dst <dir_biblioteca> [-dst-more <d2>] casos/rescate-2026-08/datos.img
```
Se le pasa la ruta de la imagen aunque el fichero no exista: solo se usa para encontrar el
`.mp4map.json` de al lado.
