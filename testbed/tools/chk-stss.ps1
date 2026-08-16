# Comprueba que CADA entrada del 'stss' de un MP4 apunta de verdad a un fotograma clave.
#
# Por que hace falta: el 'stss' es la tabla de puntos de sincronismo, la que usa el
# reproductor cuando arrastras la barra. Si declara como sincronismo un fotograma que no lo
# es, buscar ahi decodifica basura — y el fichero se abre y parece bueno, asi que nadie se
# entera. Medido antes del arreglo sobre tres reparaciones reales: la MITAD de las entradas
# eran falsas (c0023: 28 de 58; c0024: 50 de 100; c0844: 13 de 26).
#
# No se fia de nada declarado: calcula el offset de cada muestra con stsc+stco+stsz y va a
# leer el tipo de NAL en los bytes.
#
# Uso:  .\chk-stss.ps1 <fichero.mp4>
param([Parameter(Mandatory)][string]$Path)
$ErrorActionPreference = "Stop"

$fs = [IO.File]::OpenRead($Path)
function RdBE([int]$n) { $b = New-Object byte[] $n; $null = $fs.Read($b,0,$n); $v=[int64]0; foreach($x in $b){$v=$v*256+$x}; return $v }

# --- recorrer cajas hasta encontrar las tablas de la pista de video ---
function Walk([int64]$start, [int64]$end, [string[]]$want, [hashtable]$out, [string]$handler) {
    $pos = $start
    while ($pos + 8 -le $end) {
        $fs.Position = $pos
        $size = RdBE 4
        $b = New-Object byte[] 4; $null = $fs.Read($b,0,4)
        $type = [Text.Encoding]::ASCII.GetString($b)
        $hdr = 8
        if ($size -eq 1) { $size = RdBE 8; $hdr = 16 }
        elseif ($size -eq 0) { $size = $end - $pos }
        if ($size -lt $hdr -or $pos + $size -gt $end) { break }
        $body = $pos + $hdr; $bodyEnd = $pos + $size

        if ($type -eq 'hdlr') { $fs.Position = $body + 8; $h = New-Object byte[] 4; $null=$fs.Read($h,0,4); $handler = [Text.Encoding]::ASCII.GetString($h) }
        if ($type -in @('moov','trak','mdia','minf','stbl')) { $handler = Walk $body $bodyEnd $want $out $handler }
        elseif ($want -contains $type -and $handler -eq 'vide') { $out[$type] = @($body, $bodyEnd) }
        $pos += $size
    }
    return $handler
}

$len = $fs.Length
$t = @{}
[void](Walk 0 $len @('stss','stsz','stsc','stco','co64') $t 'none')
foreach ($k in 'stss','stsz','stsc') { if (-not $t.ContainsKey($k)) { $fs.Close(); throw "no encontre '$k' en la pista de video" } }

function Ints([string]$box, [int]$width, [int]$skip) {
    $fs.Position = $t[$box][0] + $skip
    $n = RdBE 4
    $a = New-Object int64[] $n
    for ($i=0; $i -lt $n; $i++) { $a[$i] = RdBE $width }
    return $a
}
$stss = Ints 'stss' 4 4                       # ver/flags(4) + count
$fs.Position = $t['stsz'][0] + 4; $szConst = RdBE 4; $szCount = RdBE 4
$stsz = if ($szConst -ne 0) { ,$szConst * $szCount } else { $x=New-Object int64[] $szCount; for($i=0;$i -lt $szCount;$i++){$x[$i]=RdBE 4}; $x }
$fs.Position = $t['stsc'][0] + 4; $nsc = RdBE 4
$stsc = @(); for ($i=0;$i -lt $nsc;$i++) { $stsc += ,@((RdBE 4),(RdBE 4),(RdBE 4)) }
$co = if ($t.ContainsKey('co64')) { Ints 'co64' 8 4 } else { Ints 'stco' 4 4 }

# --- offset de cada muestra ---
$off = New-Object int64[] $szCount
$s = 0; $sc = 0
for ($c = 0; $c -lt $co.Count -and $s -lt $szCount; $c++) {
    while ($sc + 1 -lt $stsc.Count -and $stsc[$sc+1][0] -le ($c+1)) { $sc++ }
    $spc = $stsc[$sc][1]
    $p = $co[$c]
    for ($k = 0; $k -lt $spc -and $s -lt $szCount; $k++) { $off[$s] = $p; $p += $stsz[$s]; $s++ }
}

# --- leer el tipo de NAL del primer NAL de cada muestra del stss ---
$ok = 0; $mal = 0; $ejemplos = @()
foreach ($n in $stss) {
    $i = $n - 1                                # el stss es 1-based
    if ($i -lt 0 -or $i -ge $szCount) { $mal++; continue }
    # Hay que RECORRER los NAL de la muestra hasta el primero de imagen: una muestra Sony
    # empieza por un AUD (tipo 9) y detras suele llevar SEI (6) o conjuntos de parametros
    # (7, 8). Mirar solo el primer NAL diria 'tipo 9' en todas y no distingue nada.
    $p = $off[$i]; $fin = $off[$i] + $stsz[$i]; $tipo = -1
    while ($p + 5 -le $fin) {
        $fs.Position = $p
        $l = RdBE 4
        if ($l -lt 1 -or $p + 4 + $l -gt $fin) { break }
        $b = New-Object byte[] 1; $null = $fs.Read($b,0,1)
        $t2 = $b[0] -band 0x1F
        if ($t2 -ge 1 -and $t2 -le 5) { $tipo = $t2; break }   # NAL de imagen (VCL)
        $p += 4 + $l
    }
    if ($tipo -eq 5) { $ok++ }
    else { $mal++; if ($ejemplos.Count -lt 6) { $ejemplos += ("muestra {0} -> NAL de imagen tipo {1}" -f $n, $(if($tipo -lt 0){'(no encontrado)'}else{$tipo})) } }
}
$fs.Close()

Write-Host ("stss: {0} entradas" -f $stss.Count)
Write-Host ("  IDR de verdad : {0}" -f $ok) -ForegroundColor Green
if ($mal -gt 0) {
    Write-Host ("  FALSOS        : {0}" -f $mal) -ForegroundColor Red
    $ejemplos | ForEach-Object { Write-Host "    $_" -ForegroundColor Red }
    exit 1
}
Write-Host "TODOS los puntos de sincronismo son reales" -ForegroundColor Green
exit 0
