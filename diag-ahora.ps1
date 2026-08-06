# Una sola lectura de 8 KB del principio, para ver si el disco sigue entregando la GPT
# o si ha empeorado. SOLO LECTURA, un unico acceso.
$out = "C:\work\untrunc-master\diag-ahora.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number 2
W ("disco : " + $d.FriendlyName + "   estado: " + $d.OperationalStatus + " / " + $d.HealthStatus)
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "  disco equivocado, abortado"; $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }

$fs = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$buf = New-Object byte[] 8192
$t0 = Get-Date
try {
  $fs.Position = 0
  $n = $fs.Read($buf,0,8192)
  $ms = [int]((Get-Date)-$t0).TotalMilliseconds
  W ("lectura de 8 KB: $n bytes en $ms ms")
  W ("  firma MBR en 510 : {0:x2}{1:x2}" -f $buf[510],$buf[511])
  W ("  texto en 512     : '" + (([Text.Encoding]::ASCII.GetString($buf,512,8)) -replace '[^\x20-\x7e]','.') + "'")
  $z = 0; for($k=0;$k -lt $n;$k++){ if($buf[$k] -eq 0){$z++} }
  W ("  ceros: {0} de {1} ({2}%)" -f $z,$n,[math]::Round(100*$z/$n,1))
} catch {
  $ms = [int]((Get-Date)-$t0).TotalMilliseconds
  W ("FALLO tras $ms ms : " + (($_.Exception.Message -split "`r|`n")[0]))
}
$fs.Close()

W ""
W "=== errores registrados en la ultima media hora ==="
$ev = Get-WinEvent -FilterHashtable @{LogName='System'; StartTime=(Get-Date).AddMinutes(-30)} -ErrorAction SilentlyContinue |
      Where-Object { $_.Message -match 'Harddisk2|DR2' }
W ("  " + ($(if($ev){$ev.Count}else{0})) + " eventos")
if ($ev) { $ev | Select-Object -First 3 | ForEach-Object { W ("  " + $_.TimeCreated + "  id " + $_.Id + "  " + ($_.Message -split "`r|`n")[0]) } }

$log -join "`r`n" | Out-File $out -Encoding utf8
