# ¿Hasta que punto del disco se llego a escribir? Cada lectura ahorra horas de clonado,
# asi que estas 8 salen muy rentables. SOLO LECTURA.
$out = "C:\work\untrunc-master\diag-frontera.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number 2
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "disco equivocado, abortado"; $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }
$fs = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$buf = New-Object byte[] 65536   # 64 KB por muestra: mas fiable que un solo sector

W "  posicion     resultado"
foreach ($gb in @(500,600,700,750,800,850,900,950)) {
  try {
    $fs.Position = [int64]$gb * 1GB
    $n = $fs.Read($buf,0,65536)
    $noCero = 0
    for ($k = 0; $k -lt $n; $k++) { if ($buf[$k] -ne 0) { $noCero++ } }
    if ($noCero -eq 0) { W ("  {0,5} GB   vacio (todo ceros)" -f $gb) }
    else { W ("  {0,5} GB   CON DATOS ({1}% de bytes no nulos)" -f $gb, [math]::Round(100*$noCero/$n)) }
  } catch {
    W ("  {0,5} GB   error: {1}" -f $gb, (($_.Exception.Message -split "`r|`n")[0]))
  }
}
$fs.Close()
$log -join "`r`n" | Out-File $out -Encoding utf8
