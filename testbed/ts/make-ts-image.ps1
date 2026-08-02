# make-ts-image.ps1 - imagen de disco sintetica con grabaciones MPEG-TS dentro,
# para probar -ts-scan / -ts-carve (paso 1.7).
param(
    [string]$TsDir = "C:\work\untrunc-master\testbed\ts",
    [string]$Out   = "C:\work\untrunc-master\testbed\ts\image-ts.bin"
)
$ErrorActionPreference = "Stop"

function Copy-Slice([IO.FileStream]$dst, [string]$src, [long]$from, [long]$len) {
    $fs = [IO.File]::OpenRead($src)
    $null = $fs.Seek($from, 'Begin')
    $buf = New-Object byte[] (8MB)
    $rem = $len
    while ($rem -gt 0) {
        $n = [int][Math]::Min(8MB, $rem)
        $got = $fs.Read($buf, 0, $n)
        if ($got -le 0) { break }
        $dst.Write($buf, 0, $got)
        $rem -= $got
    }
    $fs.Close()
}
function Write-Fill([IO.FileStream]$dst, [long]$len, [string]$kind) {
    if ($kind -eq "text") {
        $block = [Text.Encoding]::ASCII.GetBytes(("OTRO ARCHIVO DEL DISCO / DOCUMENTO 0123456789 " * 1500).Substring(0, 65536))
    } else {
        $block = New-Object byte[] (1MB)
    }
    $rem = $len
    while ($rem -gt 0) {
        $n = [int][Math]::Min($block.Length, $rem)
        $dst.Write($block, 0, $n)
        $rem -= $n
    }
}

$dst = [IO.File]::Open($Out, 'Create', 'Write')
$layout = @()
function Note($t) { $script:layout += ("0x{0:x} ({1} MB) {2}" -f $dst.Position, [math]::Round($dst.Position/1MB,1), $t) }

# grabacion A = C2490 partida en 2 fragmentos NO contiguos; grabacion B = C7418
Note "ceros";        Write-Fill $dst 6MB "zeros"
Note "A-frag1";      Copy-Slice $dst "$TsDir\C2490_clean.ts" 0 40MB
Note "texto";        Write-Fill $dst 5MB "text"
Note "B (C7418)";    Copy-Slice $dst "$TsDir\C7418_clean.ts" 0 60MB
Note "ceros";        Write-Fill $dst 4MB "zeros"
Note "A-frag2";      Copy-Slice $dst "$TsDir\C2490_clean.ts" 40MB 40MB
Note "texto";        Write-Fill $dst 3MB "text"
Note "FIN"

$dst.Close()
Write-Output ("Imagen TS: {0} ({1} MB)" -f $Out, [math]::Round((Get-Item $Out).Length/1MB,1))
$layout | ForEach-Object { Write-Output "  $_" }
Write-Output ""
Write-Output "Verdad conocida: 2 grabaciones (A = C2490 en 2 fragmentos, B = C7418 entera)."
