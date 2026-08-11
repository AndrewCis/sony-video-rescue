# make-mp4-image.ps1 - construye una imagen de disco sintetica con MP4 genericos dentro
#
# Simula lo que queda en una tarjeta despues de borrar y volver a grabar: los ficheros
# empiezan en limites de cluster, con relleno entre ellos, y alguno con la cabecera
# 'moov' destruida. Sirve para probar '-mp4-scan' y '-mp4-carve'.
#
# Salida: image\generic-card.img  +  image\truth.json (la verdad conocida)

param(
    [string]$Dir     = "C:\work\untrunc-master\testbed\generic",
    [int]   $Cluster = 32768,
    [int]   $FillMB  = 3
)

$ErrorActionPreference = "Stop"

$imgDir = Join-Path $Dir "image"
if (-not (Test-Path $imgDir)) { New-Item -ItemType Directory -Path $imgDir | Out-Null }
$imgPath = Join-Path $imgDir "generic-card.img"

# Clips a meter: el sano entero, el del agujero, y una copia del sano con el moov
# machacado (el caso "el indice se perdio pero los datos estan").
$refPath  = Join-Path $Dir "G_ref.MP4"
$holePath = Join-Path $Dir "GP2_zeros.MP4"
foreach ($p in @($refPath, $holePath)) {
    if (-not (Test-Path $p)) { throw "falta $p (corre antes make-generic-patients.ps1)" }
}

# Localiza el box 'moov' de un MP4 y devuelve @(offset, size)
function Find-Moov([string]$path) {
    $fs = [IO.File]::OpenRead($path)
    try {
        $hdr = New-Object byte[] 16
        $pos = [int64]0
        while ($pos -lt $fs.Length - 8) {
            $fs.Position = $pos
            [void]$fs.Read($hdr, 0, 16)
            $size = [int64]$hdr[0] * 16777216 + [int64]$hdr[1] * 65536 + [int64]$hdr[2] * 256 + [int64]$hdr[3]
            $type = [Text.Encoding]::ASCII.GetString($hdr, 4, 4)
            if ($size -eq 1) { $size = 0; for ($k = 8; $k -lt 16; $k++) { $size = $size * 256 + $hdr[$k] } }
            if ($size -lt 8) { break }
            if ($type -eq "moov") { return @($pos, $size) }
            $pos += $size
        }
    } finally { $fs.Close() }
    return @(-1, 0)
}

function Zero-Range([string]$path, [int64]$off, [int64]$len) {
    $fs = [IO.File]::Open($path, 'Open', 'ReadWrite')
    try {
        $fs.Position = $off
        $n = [Math]::Min($len, $fs.Length - $off)
        $block = New-Object byte[] ([int][Math]::Min($n, 1MB))
        $left = $n
        while ($left -gt 0) {
            $chunk = [int][Math]::Min($left, $block.Length)
            $fs.Write($block, 0, $chunk)
            $left -= $chunk
        }
    } finally { $fs.Close() }
}

$m = Find-Moov $refPath
if ($m[0] -lt 0) { throw "no encontre el box moov en $refPath" }
Write-Host ("moov de {0} en offset {1}, tamano {2} bytes" -f (Split-Path $refPath -Leaf), $m[0], $m[1])

# Caso A: el indice se pierde pero la cabecera 'ftyp' sobrevive (se pone a ceros EXACTAMENTE
# el moov, ni un byte mas: el 'mdat' que viene detras queda intacto).
$noMoovPath = Join-Path $imgDir "_tmp_nomoov.MP4"
Copy-Item $refPath $noMoovPath -Force
Zero-Range $noMoovPath $m[0] $m[1]

# Caso B: el primer cluster se reutilizo y se llevo ftyp + moov por delante. Solo queda
# el 'mdat': es el caso en el que un carver que solo busque 'ftyp' no encuentra NADA.
$noHeadPath = Join-Path $imgDir "_tmp_nohead.MP4"
Copy-Item $refPath $noHeadPath -Force
Zero-Range $noHeadPath 0 ($m[0] + $m[1])

$clips = @(
    @{ name = "G_ref";        path = $refPath },
    @{ name = "GP2_zeros";    path = $holePath },
    @{ name = "G_ref_nomoov"; path = $noMoovPath },
    @{ name = "G_ref_nohead"; path = $noHeadPath }
)

$rnd  = New-Object Random 20260802
$fill = New-Object byte[] ($FillMB * 1MB)

$out = [IO.File]::Open($imgPath, 'Create', 'Write')
$truth = @()
try {
    # relleno inicial
    $rnd.NextBytes($fill); $out.Write($fill, 0, $fill.Length)

    foreach ($c in $clips) {
        # alinear a cluster
        $pad = ($Cluster - ($out.Position % $Cluster)) % $Cluster
        if ($pad -gt 0) { $out.Write((New-Object byte[] $pad), 0, $pad) }
        $start = $out.Position

        $in = [IO.File]::OpenRead($c.path)
        try { $in.CopyTo($out, 1MB) } finally { $in.Close() }

        $truth += [pscustomobject]@{ name = $c.name; off = $start; bytes = ($out.Position - $start); phantom = $false }
        Write-Host ("  {0,-14} off={1,-12} {2,8:N1} MB" -f $c.name, $start, (($out.Position - $start) / 1MB))

        # relleno entre clips (datos ajenos: fotos, otros ficheros...)
        $rnd.NextBytes($fill)

        # FANTASMA: dentro del relleno se planta la palabra 'mdat' con un campo de tamano
        # plausible, en un offset que NO esta alineado a sector. Es lo que pasa de verdad:
        # 'mdat' son cuatro letras ASCII y salen por azar dentro de los datos de cualquier
        # fichero. En el rescate real, 5 de los 16 "videos rotos" eran justo esto y
        # costaron horas de reparaciones imposibles. El censo debe marcarlos SOSPECHOSOS.
        $ph = 1000003                      # primo: no cae en multiplo de 512
        if ($fill.Length -gt $ph + 16) {
            $sz = 8 * 1MB
            $fill[$ph]   = [byte](($sz -shr 24) -band 0xFF)
            $fill[$ph+1] = [byte](($sz -shr 16) -band 0xFF)
            $fill[$ph+2] = [byte](($sz -shr 8)  -band 0xFF)
            $fill[$ph+3] = [byte]($sz -band 0xFF)
            $fill[$ph+4] = 0x6d; $fill[$ph+5] = 0x64; $fill[$ph+6] = 0x61; $fill[$ph+7] = 0x74
            $truth += [pscustomobject]@{ name = ("fantasma_" + $c.name); off = ($out.Position + $ph); bytes = 0; phantom = $true }
            Write-Host ("  {0,-14} off={1,-12} (mdat por azar, sin alinear)" -f "FANTASMA", ($out.Position + $ph))
        }
        $out.Write($fill, 0, $fill.Length)
    }
} finally { $out.Close() }

Remove-Item $noMoovPath, $noHeadPath -Force

$truthPath = Join-Path $imgDir "truth.json"
$truth | ConvertTo-Json | Out-File -FilePath $truthPath -Encoding utf8

$sz = (Get-Item $imgPath).Length
Write-Host ""
Write-Host ("imagen: {0}  ({1:N1} MB)" -f $imgPath, ($sz / 1MB)) -ForegroundColor Green
Write-Host ("verdad: {0}" -f $truthPath)
