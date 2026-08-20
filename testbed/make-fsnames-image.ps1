# Fabrica una imagen exFAT MINIMA con entradas de directorio conocidas, para poder probar
# '-fs-names' y '-names-original' sin depender de un clon de 599 GB.
#
# Por que sintetica y no un trozo del disco real: el disco real es irrepetible, pesa 599 GB
# y no se puede meter en el repositorio. Y sobre todo, aqui se sabe la RESPUESTA: cada
# entrada se escribe a proposito, incluida una con el checksum roto que NO debe aparecer.
# Un banco sobre datos reales dice "salieron 211"; este dice "salieron LOS QUE TENIAN QUE
# SALIR".
#
#   powershell -ExecutionPolicy Bypass -File testbed\make-fsnames-image.ps1
#
# Deja testbed\fsnames\mini.img y testbed\fsnames\esperado.txt

$ErrorActionPreference = 'Stop'
$raiz = Split-Path -Parent $PSScriptRoot
$dir  = Join-Path $raiz 'testbed\fsnames'
if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
$img = Join-Path $dir 'mini.img'
$esp = Join-Path $dir 'esperado.txt'

# --- geometria ---------------------------------------------------------------------
$PART_AT   = 1048576      # 1 MiB: la alineacion habitual de una particion
$SEC_SHIFT = 9            # 512 B por sector
$CLU_SHIFT = 3            # 8 sectores por cluster => 4 KiB
$SEC       = 1 -shl $SEC_SHIFT
$CLU_SECS  = 1 -shl $CLU_SHIFT
$CLU       = $SEC * $CLU_SECS
$FAT_OFF   = 128
$FAT_LEN   = 64
$HEAP_OFF  = 256
$CLU_COUNT = 64
$ROOT_CLU  = 2

$total = $PART_AT + ($HEAP_OFF + $CLU_COUNT * $CLU_SECS) * $SEC
$buf = New-Object byte[] $total

function PutU16([byte[]]$b, [int]$at, [int]$v) {
    $b[$at]   = [byte]($v -band 0xFF)
    $b[$at+1] = [byte](($v -shr 8) -band 0xFF)
}
function PutU32([byte[]]$b, [int]$at, [long]$v) {
    for ($i = 0; $i -lt 4; $i++) { $b[$at+$i] = [byte](($v -shr (8*$i)) -band 0xFF) }
}
function PutU64([byte[]]$b, [int]$at, [long]$v) {
    for ($i = 0; $i -lt 8; $i++) { $b[$at+$i] = [byte](($v -shr (8*$i)) -band 0xFF) }
}

# --- boot sector -------------------------------------------------------------------
$fsname = [System.Text.Encoding]::ASCII.GetBytes('EXFAT   ')
[Array]::Copy($fsname, 0, $buf, $PART_AT + 3, 8)
PutU64 $buf ($PART_AT + 0x40) ($PART_AT / $SEC)   # PartitionOffset, en sectores
PutU64 $buf ($PART_AT + 0x48) (($total - $PART_AT) / $SEC)
PutU32 $buf ($PART_AT + 0x50) $FAT_OFF
PutU32 $buf ($PART_AT + 0x54) $FAT_LEN
PutU32 $buf ($PART_AT + 0x58) $HEAP_OFF
PutU32 $buf ($PART_AT + 0x5C) $CLU_COUNT
PutU32 $buf ($PART_AT + 0x60) $ROOT_CLU
$buf[$PART_AT + 0x6C] = [byte]$SEC_SHIFT
$buf[$PART_AT + 0x6D] = [byte]$CLU_SHIFT
$buf[$PART_AT + 0x6E] = 1                          # NumberOfFats

function ClusterOffset([long]$n) { return $PART_AT + ($HEAP_OFF + ($n - 2) * $CLU_SECS) * $SEC }

# --- la marca de tiempo de exFAT (el formato de DOS) --------------------------------
function DosTime([int]$Y, [int]$M, [int]$D, [int]$h, [int]$mi, [int]$s) {
    return ([long]($Y - 1980) -shl 25) -bor ([long]$M -shl 21) -bor ([long]$D -shl 16) -bor
           ([long]$h -shl 11) -bor ([long]$mi -shl 5) -bor ([long]([math]::Floor($s / 2)))
}

# El checksum del conjunto, calculado sobre los bytes tal y como quedan ESCRITOS. Ojo: se
# calcula SIEMPRE con los bytes de tipo "en uso" (0x85/0xC0/0xC1) y despues, si la entrada
# va marcada como borrada, se apaga el bit 7 — que es exactamente lo que hace exFAT y por
# lo que un lector ingenuo no encuentra ni un fichero borrado.
function SetChecksum([byte[]]$e) {
    $chk = 0
    for ($i = 0; $i -lt $e.Length; $i++) {
        if ($i -eq 2 -or $i -eq 3) { continue }
        $bit = if ($chk -band 1) { 0x8000 } else { 0 }
        $chk = ($bit + ($chk -shr 1) + $e[$i]) -band 0xFFFF
    }
    return $chk
}

$esperados = @()

# Escribe un conjunto de entradas (fichero + flujo + nombre) en $at.
function PutEntrySet([byte[]]$b, [int]$at, [string]$name, [long]$firstCl, [long]$bytes,
                     [bool]$deleted, [bool]$isDir, [long]$tCreate, [long]$tModify,
                     [bool]$breakChecksum) {
    $nameLen = $name.Length
    $nameEntries = [math]::Ceiling($nameLen / 15.0)
    if ($nameEntries -lt 1) { $nameEntries = 1 }
    $secCount = 1 + $nameEntries          # el de flujo mas los del nombre
    $size = ($secCount + 1) * 32
    $e = New-Object byte[] $size

    $e[0] = 0x85
    $e[1] = [byte]$secCount
    PutU16 $e 4 $(if ($isDir) { 0x10 } else { 0x20 })
    PutU32 $e 8  $tCreate
    PutU32 $e 12 $tModify
    PutU32 $e 16 $tModify
    # sin desfase horario declarado: la hora se toma tal cual, que es lo unico honesto

    $e[32] = 0xC0
    $e[33] = 0x02                          # NoFatChain: clusters seguidos
    $e[35] = [byte]$nameLen
    PutU64 $e (32 + 8) $bytes              # ValidDataLength
    PutU32 $e (32 + 20) $firstCl
    PutU64 $e (32 + 24) $bytes             # DataLength

    for ($k = 0; $k -lt $nameEntries; $k++) {
        $off = (2 + $k) * 32
        $e[$off] = 0xC1
        for ($c = 0; $c -lt 15; $c++) {
            $idx = $k * 15 + $c
            if ($idx -ge $nameLen) { break }
            PutU16 $e ($off + 2 + $c * 2) ([int][char]$name[$idx])
        }
    }

    $chk = SetChecksum $e
    if ($breakChecksum) { $chk = ($chk -bxor 0x5A5A) -band 0xFFFF }
    PutU16 $e 2 $chk

    if ($deleted) {
        # Asi borra exFAT: apaga el bit 7 del tipo de CADA entrada y no recalcula nada.
        for ($k = 0; $k -le $secCount; $k++) { $e[$k * 32] = [byte]($e[$k * 32] -band 0x7F) }
    }
    [Array]::Copy($e, 0, $b, $at, $size)
    return $size
}

# --- el directorio raiz ------------------------------------------------------------
$at = ClusterOffset $ROOT_CLU
$t1 = DosTime 2022 3 30 23 29 22
$t2 = DosTime 2022 4 1 23 30 24

# Los tamanos son pequenos a proposito: tienen que CABER dentro de la imagen para que el
# censo sintetico de mas abajo declare clips reales y el emparejamiento por offset+tamano
# se pueda comprobar de verdad.
$BYTES_1 = 40960
$BYTES_2 = 20480
$BYTES_3 = 8192

# 1) un fichero normal
$n = PutEntrySet $buf $at 'C0017.MP4' 10 $BYTES_1 $false $false $t1 $t2 $false
$esperados += "C0017.MP4|$BYTES_1|10|$(ClusterOffset 10)|no-borrado"
$at += $n

# 2) uno BORRADO: el caso que de verdad importa, porque los videos que se buscan
#    estan borrados. Si el checksum se comprueba sin restaurar el bit, este desaparece.
$n = PutEntrySet $buf $at 'C0021.MP4' 20 $BYTES_2 $true $false $t1 $t2 $false
$esperados += "C0021.MP4|$BYTES_2|20|$(ClusterOffset 20)|borrado"
$at += $n

# 3) nombre de mas de 15 caracteres: obliga a encadenar dos entradas de nombre
$n = PutEntrySet $buf $at 'un video muy largo.MOV' 30 $BYTES_3 $false $false $t1 $t2 $false
$esperados += "un video muy largo.MOV|$BYTES_3|30|$(ClusterOffset 30)|no-borrado"
$at += $n

# 4) una carpeta, que NO debe emparejarse con ningun clip
$n = PutEntrySet $buf $at 'DCIM' 40 0 $false $true $t1 $t2 $false
$esperados += "DCIM|0|40|$(ClusterOffset 40)|carpeta"
$at += $n

# 5) el negativo: forma correcta, checksum ROTO. NO puede aparecer.
$n = PutEntrySet $buf $at 'FANTASMA.MP4' 50 999 $false $false $t1 $t2 $true
$at += $n

# 6) UN PACIENTE: el disco dice 36.864 bytes y el censo va a declarar 40.960 en ese mismo
#    sitio. Es el caso real de los seis clips rotos del rescate — el censo mide de baliza a
#    baliza y redondea al cluster, el sistema de ficheros guarda el tamano exacto. Exigir
#    tamano identico dejaba fuera justo a los que mas falta hacia nombrar.
$n = PutEntrySet $buf $at 'PACIENTE.MOV' 45 36864 $false $false $t1 $t2 $false
$esperados += "PACIENTE.MOV|36864|45|$(ClusterOffset 45)|no-borrado"
$at += $n

# 7) EL OTRO NEGATIVO, el que vigila que la tolerancia no se pase de generosa: aqui el
#    disco dice 4 MB y el censo declarara 8 KB en la misma posicion. Eso ya no es "el censo
#    redondeo", son dos ficheros distintos apuntando al mismo cluster (pasa, con restos de
#    directorios viejos). NO puede emparejarse.
$n = PutEntrySet $buf $at 'NO-ES-EL-MISMO.MOV' 48 4000000 $false $false $t1 $t2 $false
$esperados += "NO-ES-EL-MISMO.MOV|4000000|48|$(ClusterOffset 48)|no-borrado"
$at += $n

# --- ruido: bytes que imitan la forma pero no son entradas -------------------------
# Se rellena un cluster con 0x85/0xC0/0xC1 cada 32 bytes y basura detras. Es el caso que
# mata a un detector que solo mire el patron.
$ruido = ClusterOffset 60
for ($i = 0; $i -lt $CLU; $i += 32) {
    $buf[$ruido + $i] = @(0x85, 0xC0, 0xC1)[(($i / 32) % 3)]
    for ($j = 1; $j -lt 32; $j++) { $buf[$ruido + $i + $j] = [byte](($i + $j * 7) % 256) }
}

[System.IO.File]::WriteAllBytes($img, $buf)
$esperados | Out-File -FilePath $esp -Encoding utf8

# --- censo sintetico ---------------------------------------------------------------
#
# Tres clips: los DOS PRIMEROS caen exactamente donde el sistema de ficheros dice que
# empiezan 'C0017.MP4' y 'C0021.MP4', y con su tamano exacto. El TERCERO no le corresponde
# a ninguna entrada, y es la parte importante del banco: tiene que salir con el nombre
# descriptivo de siempre, NO con un nombre de camara inventado.
$censo = @"
{
  "image": "$($img -replace '\\','/')",
  "image_bytes": $total,
  "ftyp_hits": 0,
  "beacons": 3,
  "clips": [
    {"index": 0, "off": $(ClusterOffset 10), "end": $((ClusterOffset 10) + $BYTES_1), "bytes": $BYTES_1, "brand": "qt  ", "has_moov": false, "has_mdat": true, "mdat_bytes": $BYTES_1, "truncated": false, "boxes": 1, "resyncs": 0, "gap_bytes": 0, "rooted_at_mdat": false, "note": ""},
    {"index": 1, "off": $(ClusterOffset 20), "end": $((ClusterOffset 20) + $BYTES_2), "bytes": $BYTES_2, "brand": "qt  ", "has_moov": false, "has_mdat": true, "mdat_bytes": $BYTES_2, "truncated": false, "boxes": 1, "resyncs": 0, "gap_bytes": 0, "rooted_at_mdat": false, "note": ""},
    {"index": 2, "off": $(ClusterOffset 55), "end": $((ClusterOffset 55) + 4096), "bytes": 4096, "brand": "qt  ", "has_moov": false, "has_mdat": true, "mdat_bytes": 4096, "truncated": false, "boxes": 1, "resyncs": 0, "gap_bytes": 0, "rooted_at_mdat": false, "note": ""},
    {"index": 3, "off": $(ClusterOffset 45), "end": $((ClusterOffset 45) + 40960), "bytes": 40960, "brand": "qt  ", "has_moov": false, "has_mdat": true, "mdat_bytes": 40960, "truncated": false, "boxes": 1, "resyncs": 0, "gap_bytes": 0, "rooted_at_mdat": false, "note": ""},
    {"index": 4, "off": $(ClusterOffset 48), "end": $((ClusterOffset 48) + 8192), "bytes": 8192, "brand": "qt  ", "has_moov": false, "has_mdat": true, "mdat_bytes": 8192, "truncated": false, "boxes": 1, "resyncs": 0, "gap_bytes": 0, "rooted_at_mdat": false, "note": ""}
  ]
}
"@
$censo | Out-File -FilePath "$img.mp4map.json" -Encoding utf8 -NoNewline

"escrito $img ($total bytes)"
"escrito $esp ($($esperados.Count) entradas que TIENEN que salir; ademas hay 1 con el "  +
"checksum roto y un cluster de ruido que NO deben salir)"
"escrito $img.mp4map.json (5 clips: 2 emparejan al byte, 1 por proximidad, 2 NO)"

# --- el clon PARTIDO EN DOS ---------------------------------------------------------
#
# El clonador de verdad deja el primer GiB en un fichero y el resto en otro, y la particion
# exFAT arranca DENTRO del primero. Eso significa que el trozo pequeno no es solo "donde
# esta el boot sector": tambien lleva el directorio raiz, o sea entradas que se pierden si
# solo se barre el fichero grande. Medido sobre el clon real del rescate: 38 nombres, un
# 10 % mas de cobertura, ninguno repetido.
#
# Aqui se reproduce esa forma en pequeno: 'parte-a.img' lleva el boot sector y el directorio
# con TODAS las entradas de arriba, y 'parte-b.img' lleva solo una entrada mas, en un sitio
# que el primero no cubre. Barriendo solo la parte B falta esa entrada; con '-fs-geom
# parte-a.img' tienen que salir las de las dos.
$CORTE = ClusterOffset 52          # donde se parte, alineado a cluster
$imgA = Join-Path $dir 'parte-a.img'
$imgB = Join-Path $dir 'parte-b.img'

$bufA = New-Object byte[] $CORTE
[Array]::Copy($buf, 0, $bufA, 0, $CORTE)
[System.IO.File]::WriteAllBytes($imgA, $bufA)

$bufB = New-Object byte[] ($total - $CORTE)
[Array]::Copy($buf, $CORTE, $bufB, 0, $total - $CORTE)
# Una entrada EXCLUSIVA de la parte B, en un cluster de la zona alta. Su conjunto se escribe
# en el cluster 56, que cae dentro de B.
$atB = (ClusterOffset 56) - $CORTE
$n = PutEntrySet $bufB $atB 'SOLO-EN-B.MP4' 58 4096 $false $false $t1 $t2 $false
[System.IO.File]::WriteAllBytes($imgB, $bufB)

"escrito $imgA ($CORTE bytes: boot sector + directorio raiz)"
"escrito $imgB ($($total - $CORTE) bytes: lleva SOLO-EN-B.MP4, que no esta en la parte A)"
