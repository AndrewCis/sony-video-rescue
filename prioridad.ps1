# SUPERADO por 'untrunc -recovery-plan <imagen>' (v0.4 paso 12, src/plan.cpp).
#
# Se queda como referencia historica: es el original del que salio la pieza C. El comando
# hace lo mismo y ademas corrige tres defectos que este tiene:
#   1. emite un rango POR CLIP, asi que un clip con dano en dos sitios lejanos genera un
#      comando que abarca todo el hueco entre ellos;
#   2. duplica comandos cuando dos clips comparten zona;
#   3. lleva el total pendiente HARDCODEADO en 6536 MB, un numero que se quedo viejo durante
#      el propio rescate (la medida real, reproducida por el comando, es 6491,1 MB).
# Ademas las rutas de aqui apuntan a 'E:', que ya no es la letra de ese disco (hoy 'H:').
#
# Lista de zonas a recuperar ORDENADAS POR VALOR: cuantos MB de video real desbloquea
# cada una. Con el disco a ~3 s por bloque fallido, recorrer los 6,5 GB en orden serian
# ~87 horas; yendo a lo que mas vale se recupera casi todo en una fraccion.
$j = Get-Content "E:\rescate\datos.img.mp4map.json" -Raw | ConvertFrom-Json
$inicio = 1GB

# tramos no recuperados, en coordenadas de la imagen
$malos = @()
foreach ($l in Get-Content "E:\rescate\datos.img.mapa.txt") {
  if ($l -match '^\s*(\d+)\s+(\d+)\s+([-?z])\s*$') {
    $ini = [int64]$Matches[1] - $inicio
    $malos += [pscustomobject]@{ ini = $ini; fin = $ini + [int64]$Matches[2] }
  }
}

$filas = @()
foreach ($c in $j.clips) {
  $ini = [int64]$c.off; $fin = $ini + [int64]$c.bytes
  $rotos = 0L; $zonaIni = [int64]::MaxValue; $zonaFin = 0L
  foreach ($m in $malos) {
    if ($m.ini -lt $fin -and $m.fin -gt $ini) {
      $rotos += ([Math]::Min($fin,$m.fin) - [Math]::Max($ini,$m.ini))
      if ($m.ini -lt $zonaIni) { $zonaIni = $m.ini }
      if ($m.fin -gt $zonaFin) { $zonaFin = $m.fin }
    }
  }
  if ($rotos -gt 0) {
    $filas += [pscustomobject]@{
      clip = $c.index; videoMB = [int]($c.bytes/1MB); rotosMB = [math]::Round($rotos/1MB,1)
      # rango a releer, en GB del DISCO (la imagen empieza en el byte 1 GB)
      desdeGB = [int][Math]::Floor(($zonaIni + $inicio)/1GB)
      hastaGB = [int][Math]::Ceiling(($zonaFin + $inicio)/1GB)
    }
  }
}

Write-Host "=== ZONAS A RECUPERAR, POR VALOR ===" -ForegroundColor Cyan
Write-Host ("{0,-6} {1,9} {2,9}  {3}" -f "clip","video MB","rotos MB","comando (rango del disco)")
foreach ($f in ($filas | Sort-Object rotosMB -Descending)) {
  Write-Host ("{0,-6} {1,9:N0} {2,9:N1}  -DesdeGB {3} -HastaGB {4}" -f $f.clip,$f.videoMB,$f.rotosMB,$f.desdeGB,$f.hastaGB)
}
$tot = ($filas | Measure-Object rotosMB -Sum).Sum
Write-Host ""
Write-Host ("total dentro de videos: {0:N1} MB   (de los 6.536 MB pendientes)" -f $tot)
Write-Host ("el resto, {0:N1} MB, esta en espacio que no pertenece a ningun video: no vale la pena" -f (6536 - $tot))
