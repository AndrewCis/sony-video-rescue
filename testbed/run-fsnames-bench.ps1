# Banco de '-fs-names' y '-names-original'. Fabrica la imagen, la analiza y COMPARA contra
# la respuesta conocida. Sale 0 si todo cuadra, 1 si no.
#
#   powershell -ExecutionPolicy Bypass -File testbed\run-fsnames-bench.ps1 [-Exe .\untrunc-60.exe]
#
# Lo que comprueba, y por que cada cosa:
#   1. Que encuentre las 4 entradas buenas y SOLO esas. Hay una quinta con la forma correcta
#      y el checksum roto, y un cluster entero de ruido con el patron 0x85/0xC0/0xC1: si el
#      detector se fia del patron en vez del checksum, aparecen.
#   2. Que la BORRADA salga. Es el caso que importa —los videos que se buscan estan
#      borrados— y el que se pierde entero si el checksum se comprueba sin restaurar el bit.
#   3. Que el nombre original se use donde lo hay Y que NO se invente donde no lo hay. El
#      clip 2 del censo no tiene entrada: tiene que salir con el nombre descriptivo.
#   4. Que la fecha del fichero sea la HORA A LA QUE SE GRABO, no corrida por la zona
#      horaria. Se grabo a las 23:29:22; llego a salir 18:29:22.

param([string]$Exe = '.\untrunc-60.exe')

$ErrorActionPreference = 'Stop'
$raiz = Split-Path -Parent $PSScriptRoot
Set-Location $raiz
$dir  = 'testbed\fsnames'
$img  = "$dir\mini.img"
$out  = "$dir\salida"
$fallos = 0
function Mal([string]$m) { $script:fallos++; Write-Host "  FALLO: $m" }
function Bien([string]$m) { Write-Host "  ok   : $m" }

Write-Host "=== 0. fabricar la imagen ==="
& powershell -NoProfile -ExecutionPolicy Bypass -File testbed\make-fsnames-image.ps1 | Out-Null
if (-not (Test-Path $img)) { Write-Host "no se pudo fabricar $img"; exit 1 }

Write-Host "=== 1. recuperar las entradas ==="
& $Exe -n -fs-names $img | Out-Null
$csv = Import-Csv "$img.fsnames.csv"
if ($csv.Count -ne 6) { Mal "salieron $($csv.Count) entradas, se esperaban 6 (¿el checksum no filtra?)" }
else { Bien "6 entradas, ni una de mas (la del checksum roto y el ruido quedaron fuera)" }

$esperado = @(
    @{ n='C0017.MP4';              b=40960;   cl=10; del='0'; dir='0' },
    @{ n='C0021.MP4';              b=20480;   cl=20; del='1'; dir='0' },
    @{ n='un video muy largo.MOV'; b=8192;    cl=30; del='0'; dir='0' },
    @{ n='DCIM';                   b=0;       cl=40; del='0'; dir='1' },
    @{ n='PACIENTE.MOV';           b=36864;   cl=45; del='0'; dir='0' },
    @{ n='NO-ES-EL-MISMO.MOV';     b=4000000; cl=48; del='0'; dir='0' }
)
foreach ($e in $esperado) {
    $f = $csv | Where-Object { $_.nombre -eq $e.n }
    if (-not $f)                          { Mal "no salio '$($e.n)'" ; continue }
    if ([long]$f.bytes -ne $e.b)          { Mal "'$($e.n)': bytes $($f.bytes), se esperaba $($e.b)" }
    if ([int]$f.primer_cluster -ne $e.cl) { Mal "'$($e.n)': cluster $($f.primer_cluster), se esperaba $($e.cl)" }
    if ($f.borrado -ne $e.del)            { Mal "'$($e.n)': borrado=$($f.borrado), se esperaba $($e.del)" }
    if ($f.es_carpeta -ne $e.dir)         { Mal "'$($e.n)': es_carpeta=$($f.es_carpeta), se esperaba $($e.dir)" }
}
if ($csv | Where-Object { $_.nombre -like 'FANTASMA*' }) { Mal "salio la entrada con el checksum ROTO" }
else { Bien "la entrada con el checksum roto no aparece" }
$borradas = @($csv | Where-Object { $_.borrado -eq '1' })
if ($borradas.Count -ne 1) { Mal "se esperaba 1 entrada borrada, salieron $($borradas.Count)" }
else { Bien "la entrada BORRADA se recupero (el bit de uso se restaura antes del checksum)" }
if ($csv[0].creado -notmatch '23-29-22') { Mal "la fecha leida no es 23:29:22: '$($csv[0].creado)'" }
else { Bien "la fecha se lee tal cual la escribio la camara" }

Write-Host "=== 2. usarlas al extraer ==="
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Path $out | Out-Null
& $Exe -n -names-original -dst $out -extract $img | Out-Null
$hay = Get-ChildItem -Path $out -Recurse -File

$n1 = $hay | Where-Object { $_.Name -like 'C0017*' }
$n2 = $hay | Where-Object { $_.Name -like 'C0021*' }
$n3 = $hay | Where-Object { $_.Name -like 'sin-fecha_c0002*' }
if (-not $n1) { Mal "el clip 0 no salio con su nombre original (C0017...)" } else { Bien "clip 0 -> $($n1.Name)" }
if (-not $n2) { Mal "el clip 1 (BORRADO en el disco) no salio con su nombre original" } else { Bien "clip 1 -> $($n2.Name)" }
# El mas importante de los tres: el que NO tiene entrada no puede inventarse un nombre.
if (-not $n3) {
    Mal "el clip 2 no tiene entrada en el sistema de ficheros y NO salio con el nombre descriptivo"
    Write-Host "         (lo que hay: $(($hay | ForEach-Object { $_.Name }) -join ', '))"
} else { Bien "clip 2 sin entrada -> nombre descriptivo, no se invento uno de camara" }

# El PACIENTE: el disco decia 36.864 y el censo declara 40.960 en el mismo sitio. Es el mismo
# fichero al que le falta un trozo, y tiene que llevarse su nombre. Exigir tamano identico
# dejaba fuera precisamente a los seis clips rotos del rescate real.
$n4 = $hay | Where-Object { $_.Name -like 'PACIENTE*' }
if (-not $n4) { Mal "el clip 3 (paciente, tamano off por un cluster) no salio con su nombre" }
else { Bien "clip 3 con el tamano algo distinto -> $($n4.Name)" }

# Y el limite por el otro lado: 4 MB contra 8 KB en el mismo cluster NO son el mismo fichero.
$n5 = $hay | Where-Object { $_.Name -like 'NO-ES-EL-MISMO*' }
if ($n5) { Mal "el clip 4 se emparejo con una entrada de 4 MB siendo de 8 KB: la tolerancia se paso" }
else { Bien "clip 4 con el tamano MUY distinto -> no se emparejo, como debe ser" }

Write-Host "=== 3. la fecha en el fichero ==="
foreach ($f in @($n1, $n2)) {
    if (-not $f) { continue }
    $t = $f.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss')
    if ($t -ne '2022-03-30 23:29:22') {
        Mal "'$($f.Name)' quedo con fecha '$t', se esperaba '2022-03-30 23:29:22' (¿zona horaria?)"
    } else { Bien "'$($f.Name)' -> $t" }
}
if ($n3 -and $n3.LastWriteTime.Year -lt 2024) {
    Mal "el clip sin entrada recibio una fecha antigua y no deberia tener ninguna"
}

Write-Host "=== 4. el clon partido en dos ==="
# El clonador deja el primer GiB aparte, y la particion exFAT arranca DENTRO de ese trozo.
# Barrer solo el fichero grande pierde las entradas que viven en el pequeno — y esas son las
# de los ficheros mas antiguos. Medido sobre el clon real: 38 nombres, un 10 % mas de
# cobertura, ninguno repetido.
$imgA = "$dir\parte-a.img"
$imgB = "$dir\parte-b.img"
if (-not (Test-Path $imgA) -or -not (Test-Path $imgB)) {
    Mal "no se fabricaron las dos partes del clon"
} else {
    # Solo la parte B: no tiene boot sector, asi que ni siquiera deberia encontrar geometria.
    & $Exe -n -fs-names $imgB | Out-Null
    $soloB = @()
    if (Test-Path "$imgB.fsnames.csv") { $soloB = @(Import-Csv "$imgB.fsnames.csv") }
    $nB = $soloB.Count
    # Con la geometria de A, y barriendo tambien A.
    & $Exe -n -fs-geom $imgA -fs-names $imgB | Out-Null
    $conA = @(Import-Csv "$imgB.fsnames.csv")
    Write-Host "         solo la parte B: $nB entradas · con -fs-geom parte-a: $($conA.Count)"

    if ($conA.Count -le $nB) {
        Mal "barrer tambien el fichero de la geometria no aporto ninguna entrada"
    } else {
        Bien "barrer tambien el fichero de la geometria aporta entradas ($nB -> $($conA.Count))"
    }
    # Las de la parte A tienen que estar...
    if ($conA | Where-Object { $_.nombre -eq 'C0017.MP4' }) {
        Bien "sale 'C0017.MP4', que vive en la parte A"
    } else { Mal "falta 'C0017.MP4', que vive en la parte A" }
    # ...y la exclusiva de B tambien: mezclar no puede perder las que ya habia.
    if ($conA | Where-Object { $_.nombre -eq 'SOLO-EN-B.MP4' }) {
        Bien "y sigue saliendo 'SOLO-EN-B.MP4', la exclusiva de la parte B"
    } else { Mal "se perdio 'SOLO-EN-B.MP4' al mezclar las dos partes" }
    # Y los offsets tienen que seguir siendo del DISCO, no del trozo: la geometria es del
    # disco entero, asi que un cluster vale lo mismo se lea desde donde se lea.
    $c17 = $conA | Where-Object { $_.nombre -eq 'C0017.MP4' }
    if ($c17 -and [long]$c17.primer_cluster -eq 10) {
        Bien "los clusters siguen siendo los del disco, no los del trozo"
    } else { Mal "el cluster de C0017.MP4 salio mal al barrer dos ficheros" }
}

Write-Host ""
if ($fallos -eq 0) { Write-Host "BANCO fs-names: TODO EN VERDE"; exit 0 }
Write-Host "BANCO fs-names: $fallos FALLO(S)"
exit 1
