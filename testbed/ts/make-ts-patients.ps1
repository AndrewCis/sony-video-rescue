# make-ts-patients.ps1 - banco de pruebas MPEG-TS (Paso 1.0 del roadmap v0.2).
# Remuxea clips Sony sanos a .TS de 188 bytes (video HEVC copy + audio AAC) y crea
# pacientes danados (ceros, video ajeno, truncado). Ground truth = frames por ffprobe.
# Requiere ffmpeg/ffprobe (se usa el de msys64).
param(
    [string]$Ffmpeg  = "C:\msys64\mingw64\bin\ffmpeg.exe",
    [string]$Ffprobe = "C:\msys64\mingw64\bin\ffprobe.exe",
    [string]$OrigDir = "C:\work\untrunc-master\testbed\original",
    [string]$OutDir  = "C:\work\untrunc-master\testbed\ts"
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function Remux($src, $dst) {
    & $Ffmpeg -y -v error -i $src -map 0:v:0 -map 0:a:0 -c:v copy -c:a aac -b:a 256k -f mpegts $dst 2>&1 | Out-Host
    $frames = & $Ffprobe -v error -select_streams v:0 -count_packets -show_entries stream=nb_read_packets -of csv=p=0 $dst 2>$null
    $mb = [math]::Round((Get-Item $dst).Length/1MB,1)
    Write-Output ("  {0}: {1} MB, {2} frames video" -f (Split-Path $dst -Leaf), $mb, $frames)
}
function OverwriteZeros($file, $atFrac, $len) {
    $fs = [IO.File]::Open($file, 'Open', 'ReadWrite')
    $at = [long]($fs.Length * $atFrac); $at = $at - ($at % 188)  # alinear a paquete
    $null = $fs.Seek($at, 'Begin'); $z = New-Object byte[] (1MB); $rem = $len
    while ($rem -gt 0) { $n = [int][Math]::Min(1MB, $rem); $fs.Write($z, 0, $n); $rem -= $n }
    $fs.Close(); Write-Output ("  danado {0}: {1} MB de ceros en offset {2}" -f (Split-Path $file -Leaf), [math]::Round($len/1MB,1), $at)
}

Write-Output "=== clips sanos -> .TS 188 (video HEVC + audio AAC) ==="
Remux "$OrigDir\C2490.MP4" "$OutDir\C2490_clean.ts"
Remux "$OrigDir\C7418.MP4" "$OutDir\C7418_clean.ts"

Write-Output "=== pacientes danados (desde C2490_clean.ts) ==="
Copy-Item "$OutDir\C2490_clean.ts" "$OutDir\TP1_zeros.ts" -Force
OverwriteZeros "$OutDir\TP1_zeros.ts" 0.45 4MB

Copy-Item "$OutDir\C2490_clean.ts" "$OutDir\TP2_trunc.ts" -Force
$f = [IO.File]::Open("$OutDir\TP2_trunc.ts", 'Open', 'ReadWrite'); $cut = [long]($f.Length * 0.6); $cut = $cut - ($cut % 188); $f.SetLength($cut); $f.Close()
Write-Output ("  danado TP2_trunc.ts: truncado al 60%")

# TP3: la PRIMERA copia de la PMT queda inservible (program_info_length -> 0xFFF).
# El TS repite la PMT cada ~100 ms, asi que un demuxer correcto debe seguir buscando
# copias posteriores y recuperar el 100% del video (hallazgo #1 de la auditoria).
Copy-Item "$OutDir\C2490_clean.ts" "$OutDir\TP3_pmt_rota.ts" -Force
$f = [IO.File]::Open("$OutDir\TP3_pmt_rota.ts", 'Open', 'ReadWrite')
$buf = New-Object byte[] 188; $hit = $false
for ($p = 0; $p -lt 500 -and -not $hit; $p++) {
    $null = $f.Seek($p * 188, 'Begin'); $null = $f.Read($buf, 0, 188)
    $tpid = (($buf[1] -band 0x1f) -shl 8) -bor $buf[2]
    $pusi = ($buf[1] -shr 6) -band 1
    if ($buf[0] -eq 0x47 -and $tpid -eq 0x1000 -and $pusi -eq 1) {
        # payload en +4 (sin campo de adaptacion) + pointer_field(1) + 10 -> program_info_length
        $null = $f.Seek($p * 188 + 4 + 1 + 10, 'Begin')
        $f.WriteByte(0x0F); $f.WriteByte(0xFF)
        Write-Output ("  danado TP3_pmt_rota.ts: primera PMT rota en el paquete $p")
        $hit = $true
    }
}
$f.Close()
if (-not $hit) { Write-Output "  (no se encontro la PMT para romperla)" }

# TP_ac3: mismo video HEVC pero con audio AC-3 (stream_type 0x81; el PES viaja en
# private_stream_1 = 0xBD, que fue justo el bug del primer intento de muxarlo).
& $Ffmpeg -y -v error -i "$OrigDir\C2490.MP4" -t 18 -c:v copy -c:a ac3 -b:a 192k -f mpegts "$OutDir\TP_ac3.ts"
Write-Output "  TP_ac3.ts: HEVC + AC-3 192k (prueba del muxado AC-3)"

Write-Output "`nBanco TS listo en $OutDir"
Get-ChildItem $OutDir -Filter *.ts | Select-Object Name, @{n='MB';e={[math]::Round($_.Length/1MB,1)}} | Format-Table -AutoSize | Out-String
