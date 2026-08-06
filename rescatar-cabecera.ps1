# La tabla de particiones son ~17 KB (LBA 0..33) y SI se puede leer: lo conseguimos dos
# veces. El problema es que este disco, cuando falla, devuelve CEROS en vez de dar error,
# asi que un clonador normal da la lectura por buena y se queda con la nada.
#
# Aqui se insiste: se relee hasta obtener datos de verdad, y se parchea el resultado en
# la imagen del primer GB. SOLO LECTURA sobre el disco.
param(
  [int]$Disco = 2,
  [string]$Imagen = "E:\rescate\inicio.img",
  [int]$Intentos = 40,
  [int]$MB = 2
)
$out = "C:\work\untrunc-master\cabecera.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number $Disco
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "disco equivocado, abortado"; exit 1 }

$tam = $MB * 1MB
$mejor = $null; $mejorNoCero = 0
for ($i = 1; $i -le $Intentos; $i++) {
  $buf = New-Object byte[] $tam
  try {
    $fs = New-Object IO.FileStream("\\.\PhysicalDrive$Disco",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
    $fs.Position = 0
    $n = $fs.Read($buf,0,$tam)
    $fs.Close()
  } catch { W ("  intento {0}: error - {1}" -f $i, (($_.Exception.Message -split "`r|`n")[0])); Start-Sleep -Milliseconds 500; continue }

  $noCero = 0
  for ($k = 0; $k -lt 4096; $k++) { if ($buf[$k] -ne 0) { $noCero++ } }   # solo los primeros 4 KB
  $sig = ($buf[510] -eq 0x55 -and $buf[511] -eq 0xAA)
  $gpt = ([Text.Encoding]::ASCII.GetString($buf,512,8) -eq "EFI PART")
  W ("  intento {0,2}: {1} bytes, {2} no-cero en los primeros 4 KB, MBR={3}, GPT={4}" -f $i,$n,$noCero,$sig,$gpt)

  if ($noCero -gt $mejorNoCero) { $mejorNoCero = $noCero; $mejor = $buf }
  if ($sig -and $gpt) { W "  *** CABECERA COMPLETA OBTENIDA ***"; $mejor = $buf; break }
  Start-Sleep -Milliseconds 300
}

if (-not $mejor -or $mejorNoCero -eq 0) {
  W ""
  W "No se pudo leer la cabecera en $Intentos intentos."
  $log -join "`r`n" | Out-File $out -Encoding utf8
  exit 1
}

# parchear en la imagen
if (Test-Path $Imagen) {
  $img = New-Object IO.FileStream($Imagen,[IO.FileMode]::Open,[IO.FileAccess]::Write,[IO.FileShare]::Read)
  $img.Position = 0
  $img.Write($mejor,0,$tam)
  $img.Close()
  W ""
  W ("Cabecera escrita en $Imagen (primeros {0} MB)" -f $MB)
}
# y copia suelta por si acaso
[IO.File]::WriteAllBytes("E:\rescate\cabecera.bin", $mejor)
W "Copia suelta en E:\rescate\cabecera.bin"
$log -join "`r`n" | Out-File $out -Encoding utf8
