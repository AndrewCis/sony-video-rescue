# Dos hipotesis para explicar por que por USB se lee la GPT y por SATA no:
#   (A) el puente USB presenta sectores logicos de 4096 -> la GPT esta escrita en LBAs de
#       4K, y por SATA (512) todo cae 8 veces mas lejos: la cabecera estaria en el byte
#       4096 y la firma 55AA del MBR en el byte 4094, no en el 510.
#   (B) el puente cifra/descifra al vuelo -> por SATA se lee texto cifrado (ruido).
# Se distinguen leyendo los primeros 8 KB de una sola vez. SOLO LECTURA.
$out = "C:\work\untrunc-master\diag-4k.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number 2
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "disco equivocado, abortado"; $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }
$fs = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)

$buf = New-Object byte[] 8192
$fs.Position = 0
$n = $fs.Read($buf,0,8192)
W ("leidos $n bytes desde el principio")
W ""
W "=== HIPOTESIS A: sectores logicos de 4096 ==="
W ("  firma en el byte 510  : {0:x2}{1:x2}   (55aa = MBR de 512 bytes)" -f $buf[510],$buf[511])
W ("  firma en el byte 4094 : {0:x2}{1:x2}   (55aa = MBR de 4096 bytes)" -f $buf[4094],$buf[4095])
W ("  texto en el byte 512  : '" + (([Text.Encoding]::ASCII.GetString($buf,512,8)) -replace '[^\x20-\x7e]','.') + "'")
W ("  texto en el byte 4096 : '" + (([Text.Encoding]::ASCII.GetString($buf,4096,8)) -replace '[^\x20-\x7e]','.') + "'   <- 'EFI PART' aqui confirma A")
W ""
W "=== contenido de los primeros 64 bytes ==="
W ("  " + (($buf[0..31]  | ForEach-Object { $_.ToString('x2') }) -join ' '))
W ("  " + (($buf[32..63] | ForEach-Object { $_.ToString('x2') }) -join ' '))
W ""
W "=== cuantos de los primeros 8 KB son cero ==="
$z = 0; for ($k=0; $k -lt $n; $k++) { if ($buf[$k] -eq 0) { $z++ } }
W ("  {0} de {1} bytes ({2}%)" -f $z,$n,[math]::Round(100*$z/$n,1))

W ""
W "=== HIPOTESIS B: entropia de 4 KB a 100 GB ==="
$b2 = New-Object byte[] 4096
try {
  $fs.Position = [int64]100 * 1GB
  [void]$fs.Read($b2,0,4096)
  $h = New-Object int[] 256
  foreach ($x in $b2) { $h[$x]++ }
  $ent = 0.0
  foreach ($c in $h) { if ($c -gt 0) { $p = $c / 4096; $ent -= $p * [Math]::Log($p,2) } }
  W ("  entropia: {0:N2} bits/byte de 8 maximos" -f $ent)
  W ("  (>7,9 = cifrado o comprimido | <6 = datos normales o sistema de archivos)")
  $distintos = ($h | Where-Object { $_ -gt 0 }).Count
  W ("  valores distintos presentes: {0} de 256" -f $distintos)
} catch { W ("  no se pudo leer: " + (($_.Exception.Message -split "`r|`n")[0])) }

$fs.Close()
$log -join "`r`n" | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "guardado en $out" -ForegroundColor Green
