# ¿A que velocidad lee de forma SECUENCIAL? Es el numero que decide si clonarlo es
# viable o no. Las lecturas sueltas y salteadas de antes son el peor caso posible.
# SOLO LECTURA. Lee 32 MB seguidos en dos zonas.
$out = "C:\work\untrunc-master\diag-velocidad.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number 2
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "disco equivocado, abortado"; $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }
$fs = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)

$chunk = 1MB
$buf = New-Object byte[] $chunk
foreach ($gb in @(0, 100)) {
  W ""
  W ("=== 32 MB seguidos desde los $gb GB ===")
  $ok = 0; $err = 0; $t0 = Get-Date
  for ($i = 0; $i -lt 32; $i++) {
    try {
      $fs.Position = [int64]$gb * 1GB + [int64]$i * $chunk
      $n = $fs.Read($buf,0,$chunk)
      if ($n -eq $chunk) { $ok++ } else { $err++ }
    } catch { $err++ }
  }
  $s = ((Get-Date) - $t0).TotalSeconds
  $mb = $ok
  W ("  {0} MB leidos, {1} bloques fallidos, en {2:N1} s" -f $mb,$err,$s)
  if ($s -gt 0 -and $mb -gt 0) {
    $vel = $mb / $s
    W ("  velocidad: {0:N1} MB/s" -f $vel)
    $horas = (4000787030016 / 1MB) / $vel / 3600
    W ("  a ese ritmo, clonar los 4 TB tardaria {0:N1} horas ({1:N1} dias)" -f $horas, ($horas/24))
  }
}
$fs.Close()
$log -join "`r`n" | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "guardado en $out" -ForegroundColor Green
