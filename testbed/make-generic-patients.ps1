# make-generic-patients.ps1 - banco de pruebas ISO-BMFF GENERICO (v0.2 Fase 2).
# Remuxea los clips Sony a MP4 "de camara cualquiera": HEVC + AAC, SIN pista rtmd y
# sin PCM, que es la estructura de un iPhone / GoPro / Canon / DJI. Sobre esa base
# crea pacientes danados, para probar el walker generico (sin balizas).
param(
    [string]$Ffmpeg  = "C:\msys64\mingw64\bin\ffmpeg.exe",
    [string]$Ffprobe = "C:\msys64\mingw64\bin\ffprobe.exe",
    [string]$OrigDir = "C:\work\untrunc-master\testbed\original",
    [string]$OutDir  = "C:\work\untrunc-master\testbed\generic"
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function MakeGeneric($src, $dst) {
    & $Ffmpeg -y -v error -i $src -map 0:v:0 -map 0:a:0 -c:v copy -c:a aac -b:a 256k `
              -movflags +faststart $dst 2>&1 | Out-Host
    $fr = & $Ffprobe -v error -select_streams v:0 -count_packets -show_entries stream=nb_read_packets -of csv=p=0 $dst 2>$null
    Write-Output ("  {0}: {1} MB, {2} frames" -f (Split-Path $dst -Leaf), [math]::Round((Get-Item $dst).Length/1MB,1), $fr)
}

Write-Output "=== base generica (HEVC + AAC, sin rtmd) ==="
MakeGeneric "$OrigDir\C2490.MP4" "$OutDir\G_ref.MP4"
MakeGeneric "$OrigDir\C2490.MP4" "$OutDir\G_base.MP4"

Write-Output "=== pacientes danados ==="

# GP1: moov destruido (indice perdido, datos intactos). Con +faststart el moov va al
# principio del fichero.
Copy-Item "$OutDir\G_base.MP4" "$OutDir\GP1_moov_gone.MP4" -Force
$f = [IO.File]::Open("$OutDir\GP1_moov_gone.MP4", 'Open', 'ReadWrite')
$buf = New-Object byte[] 4096
$null = $f.Read($buf, 0, 4096)
$moovOff = -1
for ($i = 4; $i -lt 4088; $i++) {
    if ($buf[$i] -eq 0x6D -and $buf[$i+1] -eq 0x6F -and $buf[$i+2] -eq 0x6F -and $buf[$i+3] -eq 0x76) { $moovOff = $i - 4; break }
}
if ($moovOff -ge 0) {
    $size = ([long]$buf[$moovOff] -shl 24) -bor ([long]$buf[$moovOff+1] -shl 16) -bor ([long]$buf[$moovOff+2] -shl 8) -bor $buf[$moovOff+3]
    $null = $f.Seek($moovOff, 'Begin')
    $z = New-Object byte[] ([int][Math]::Min($size, 8MB))
    $f.Write($z, 0, $z.Length)
    Write-Output ("  GP1_moov_gone.MP4: moov de {0} bytes en offset {1} puesto a ceros" -f $size, $moovOff)
} else { Write-Output "  (no se encontro el moov)" }
$f.Close()

# GP2: 4 MB de ceros a mitad de los datos
Copy-Item "$OutDir\G_base.MP4" "$OutDir\GP2_zeros.MP4" -Force
$f = [IO.File]::Open("$OutDir\GP2_zeros.MP4", 'Open', 'ReadWrite')
$at = [long]($f.Length * 0.5); $at = $at - ($at % 4096)
$null = $f.Seek($at, 'Begin')
$z = New-Object byte[] (1MB)
for ($k = 0; $k -lt 4; $k++) { $f.Write($z, 0, $z.Length) }
$f.Close()
Write-Output ("  GP2_zeros.MP4: 4 MB de ceros en offset {0}" -f $at)

# GP3: truncado al 60%
Copy-Item "$OutDir\G_base.MP4" "$OutDir\GP3_trunc.MP4" -Force
$f = [IO.File]::Open("$OutDir\GP3_trunc.MP4", 'Open', 'ReadWrite')
$f.SetLength([long]($f.Length * 0.6))
$f.Close()
Write-Output "  GP3_trunc.MP4: truncado al 60%"

Write-Output "`nBanco generico listo en $OutDir"
Get-ChildItem $OutDir -Filter *.MP4 | Select-Object Name, @{n='MB';e={[math]::Round($_.Length/1MB,1)}} | Format-Table -AutoSize | Out-String
