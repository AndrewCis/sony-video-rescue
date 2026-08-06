# ¿El dano esta localizado al principio o repartido? SOLO LECTURA, 8 sectores en total.
$out = "C:\work\untrunc-master\diag-zonas.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number 2
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "disco equivocado, abortado"; $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }
$pd = Get-PhysicalDisk -DeviceNumber 2
W ("modelo   : " + $d.FriendlyName)
W ("sectores : logico " + $pd.LogicalSectorSize + " / fisico " + $pd.PhysicalSectorSize)
W ("tamano   : " + $d.Size + " bytes")
W ""

$fs = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$buf = New-Object byte[] 512

W "=== MUESTREO POR TODO EL DISCO ==="
W "  posicion            resultado"
foreach ($gb in @(0, 1, 10, 100, 500, 1000, 2000, 3500)) {
  $pos = [int64]$gb * 1GB
  if ($pos -ge $d.Size) { continue }
  $t0 = Get-Date
  try {
    $fs.Position = $pos
    $n = $fs.Read($buf,0,512)
    $ms = [int]((Get-Date) - $t0).TotalMilliseconds
    $cero = $true
    for ($k = 0; $k -lt 512; $k++) { if ($buf[$k] -ne 0) { $cero = $false; break } }
    if ($n -lt 512)     { W ("  {0,6} GB   lectura corta ({1} bytes, {2} ms)" -f $gb,$n,$ms) }
    elseif ($cero)      { W ("  {0,6} GB   TODO CEROS ({1} ms)" -f $gb,$ms) }
    else {
      $hex = (($buf[0..15] | ForEach-Object { $_.ToString('x2') }) -join ' ')
      W ("  {0,6} GB   CON DATOS ({1} ms)  {2}" -f $gb,$ms,$hex)
    }
  } catch {
    $ms = [int]((Get-Date) - $t0).TotalMilliseconds
    W ("  {0,6} GB   ERROR ({1} ms): {2}" -f $gb,$ms,(($_.Exception.Message -split "`r|`n")[0]))
  }
}
$fs.Close()
$log -join "`r`n" | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "guardado en $out" -ForegroundColor Green
