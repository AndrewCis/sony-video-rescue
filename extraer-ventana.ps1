# Extrae una ventana pequena del disco 2 a un fichero, para probar los censos sin tener
# que clonar 4 TB. SOLO LECTURA sobre el disco. Tolera bloques ilegibles: los rellena de
# ceros y sigue, como haria ddrescue, en vez de abortar.
param(
  [int64]$InicioGB = 100,
  [int64]$TamanoMB = 1024,
  [string]$Destino = "G:\rescate-prueba\ventana.bin"
)

$dir = Split-Path $Destino -Parent
if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }

$d = Get-Disk -Number 2
if ($d.FriendlyName -notlike "*WD40NPZZ*") { Write-Host "disco equivocado, abortado" -ForegroundColor Red; exit 1 }

$fs  = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$out = [IO.File]::Create($Destino)
$chunk = 1MB
$buf   = New-Object byte[] $chunk
$cero  = New-Object byte[] $chunk

$ok = 0; $malos = 0
$t0 = Get-Date
for ($i = 0; $i -lt $TamanoMB; $i++) {
  try {
    $fs.Position = $InicioGB * 1GB + [int64]$i * $chunk
    $n = $fs.Read($buf,0,$chunk)
    if ($n -eq $chunk) { $out.Write($buf,0,$chunk); $ok++ }
    else { $out.Write($cero,0,$chunk); $malos++ }
  } catch {
    $out.Write($cero,0,$chunk); $malos++
  }
  if ($i % 64 -eq 63) {
    $s = ((Get-Date)-$t0).TotalSeconds
    Write-Host ("  {0}/{1} MB   {2:N1} MB/s   {3} bloques ilegibles" -f ($i+1),$TamanoMB,(($ok)/$s),$malos)
  }
}
$out.Close(); $fs.Close()
$s = ((Get-Date)-$t0).TotalSeconds
Write-Host ""
Write-Host ("LISTO: {0} MB buenos, {1} rellenos de ceros, en {2:N0} s -> {3}" -f $ok,$malos,$s,$Destino) -ForegroundColor Green
