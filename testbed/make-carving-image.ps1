# make-carving-image.ps1 - construye una imagen de disco sintetica con fragmentos
# de dos clips Sony distintos + rellenos, para probar el modo -rsv-scan.
param(
    [string]$ClipA = "C:\work\untrunc-master\testbed\original\C7418.MP4",
    [string]$ClipB = "C:\work\untrunc-master\testbed\original\C2490.MP4",
    [string]$Out   = "C:\work\untrunc-master\testbed\carving\image1.bin"
)
$ErrorActionPreference = "Stop"

function Copy-Slice([IO.FileStream]$dst, [string]$src, [long]$from, [long]$len) {
    $fs = [IO.File]::OpenRead($src)
    $null = $fs.Seek($from, 'Begin')
    $buf = New-Object byte[] (8MB)
    $remaining = $len
    while ($remaining -gt 0) {
        $n = [int][Math]::Min(8MB, $remaining)
        $got = $fs.Read($buf, 0, $n)
        if ($got -le 0) { break }
        $dst.Write($buf, 0, $got)
        $remaining -= $got
    }
    $fs.Close()
}
function Write-Zeros([IO.FileStream]$dst, [long]$len) {
    $buf = New-Object byte[] (8MB)
    $remaining = $len
    while ($remaining -gt 0) {
        $n = [int][Math]::Min(8MB, $remaining)
        $dst.Write($buf, 0, $n)
        $remaining -= $n
    }
}
function Write-Text([IO.FileStream]$dst, [long]$len) {
    $block = [Text.Encoding]::ASCII.GetBytes(("RELLENO DE OTRO ARCHIVO CUALQUIERA EN EL DISCO 0123456789 " * 1200).Substring(0, 65536))
    $remaining = $len
    while ($remaining -gt 0) {
        $n = [int][Math]::Min($block.Length, $remaining)
        $dst.Write($block, 0, $n)
        $remaining -= $n
    }
}

$dst = [IO.File]::Open($Out, 'Create', 'Write')
$layout = @()

$layout += "0x{0:x} texto 32MB" -f $dst.Position;            Write-Text  $dst 32MB
$layout += "0x{0:x} ClipA parte1 (262144..200MB)" -f $dst.Position; Copy-Slice $dst $ClipA 262144 (200MB - 262144)
$layout += "0x{0:x} ceros 40MB" -f $dst.Position;            Write-Zeros $dst 40MB
$layout += "0x{0:x} ClipB (262144..80MB)" -f $dst.Position;  Copy-Slice $dst $ClipB 262144 (80MB - 262144)
$layout += "0x{0:x} texto 16MB" -f $dst.Position;            Write-Text  $dst 16MB
$layout += "0x{0:x} ClipA parte2 (300MB..400MB)" -f $dst.Position; Copy-Slice $dst $ClipA 300MB 100MB
$layout += "0x{0:x} ceros 8MB" -f $dst.Position;             Write-Zeros $dst 8MB
$layout += "0x{0:x} FIN" -f $dst.Position

$dst.Close()
Write-Output "Imagen construida: $Out"
$layout | ForEach-Object { Write-Output "  $_" }
Get-Item $Out | Select-Object Name, Length
