#!/bin/sh
# Barrido del segmentador de NALs contra la VERDAD CONOCIDA de cada fichero sano.
#
# Que mide: para cada video H.264 sano de la biblioteca, recorre sus fotogramas SIN mirar
# el indice y luego contrasta lo encontrado con el 'moov' del propio fichero, muestra a
# muestra, offset Y tamano. Es la unica forma honesta de saber si el recorrido vale: sobre
# un fichero roto no hay contra que comparar.
#
# Por que existe este fichero: la primera vez esto se corrio a mano sobre los 14 primeros
# por orden alfabetico y dieron 14 de 14. Los 14 primeros eran todos de la MISMA camara.
# Sobre los 434 de verdad la cifra era 189. Una muestra ordenada por nombre no es una
# muestra. Ahora se corre entero y se guarda el numero.
#
#   sh barrido-nal.sh [carpeta] [exe]

DIR="${1:-P:/videos-rescatados}"
EXE="${2:-./untrunc-60.exe}"

ok=0
total=0
fallos=""

for f in "$DIR"/*.MP4 "$DIR"/*.MOV "$DIR"/*.mp4 "$DIR"/*.mov; do
	[ -f "$f" ] || continue
	out=$("$EXE" -avc-walk "$f" 2>&1)

	# Solo H.264 con indice: en lo demas no hay nada que contrastar.
	echo "$out" | grep -q "moov: avc1" || continue
	line=$(echo "$out" | grep "contraste con el indice:" | head -1)
	[ -n "$line" ] || continue

	total=$((total + 1))
	if echo "$line" | grep -q "CUADRA"; then
		ok=$((ok + 1))
	else
		cifras=$(echo "$line" | sed 's/.*indice: //; s/ (offset.*//')
		fallos="$fallos$(basename "$f") :: $cifras
"
	fi
done

echo "H.264 sanos en $DIR ==> $ok de $total cuadran muestra a muestra"
if [ -n "$fallos" ]; then
	echo "los que no:"
	printf '%s' "$fallos"
fi
