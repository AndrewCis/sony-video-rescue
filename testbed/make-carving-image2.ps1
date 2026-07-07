# make-carving-image2.ps1 - imagen de disco REALISTA: dos clips fragmentados en
# pedazos NO contiguos y ENTRELAZADOS, alineados a clusters de 32KB (estilo SD/exFAT),
# con huecos de ceros (no asignado/TRIM) y texto (otros archivos). Estresa el carving
# de fragmentos dispersos por continuidad de timecode.
param(
    [string]$ClipA = "C:\work\untrunc-master\testbed\original\C7418.MP4",
    [string]$ClipB = "C:\work\untrunc-master\testbed\original\C2490.MP4",
    [string]$Out   = "C:\work\untrunc-master\testbed\carving\image2-frag.bin"
)
$ErrorActionPreference = "Stop"
$CLUSTER = 32768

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
function Write-Fill([IO.FileStream]$dst, [long]$len, [string]$kind) {
    if ($kind -eq "text") {
        $block = [Text.Encoding]::ASCII.GetBytes(("OTRO ARCHIVO EN EL DISCO / DOCUMENTO CUALQUIERA 0123456789 " * 1200).Substring(0, 65536))
    } else {
        $block = New-Object byte[] (1MB)  # ceros
    }
    $remaining = $len
    while ($remaining -gt 0) {
        $n = [int][Math]::Min($block.Length, $remaining)
        $dst.Write($block, 0, $n)
        $remaining -= $n
    }
}

$DATA = 262144   # primer rtmd en los XAVC de esta camara
$dst = [IO.File]::Open($Out, 'Create', 'Write')
$layout = @()
function Note($tag) { $script:layout += ("0x{0:x} ({1} MB) {2}" -f $dst.Position, [math]::Round($dst.Position/1MB,1), $tag) }

# Clip A (C7418) cortado en 3 fragmentos de 60MB; Clip B (C2490) en 2 de 40MB.
# Entrelazados con huecos, todo alineado a 32KB.
Note "zeros";  Write-Fill $dst 8MB "zeros"
Note "A-frag1"; Copy-Slice $dst $ClipA ($DATA)            60MB
Note "text";   Write-Fill $dst 4MB "text"
Note "B-frag1"; Copy-Slice $dst $ClipB ($DATA)            40MB
Note "zeros";  Write-Fill $dst 12MB "zeros"
Note "A-frag2"; Copy-Slice $dst $ClipA ($DATA + 60MB)     60MB
Note "B-frag2"; Copy-Slice $dst $ClipB ($DATA + 40MB)     40MB
Note "text";   Write-Fill $dst 8MB "text"
Note "A-frag3"; Copy-Slice $dst $ClipA ($DATA + 120MB)    60MB
Note "zeros";  Write-Fill $dst 6MB "zeros"
Note "FIN"

$dst.Close()
Write-Output "Imagen fragmentada: $Out ($([math]::Round((Get-Item $Out).Length/1MB,1)) MB)"
Write-Output "Layout (A y B entrelazados, fragmentados):"
$layout | ForEach-Object { Write-Output "  $_" }
Write-Output ""
Write-Output "Verdad conocida: 2 grabaciones. A = 180MB de C7418 en 3 fragmentos; B = 80MB de C2490 en 2 fragmentos."
