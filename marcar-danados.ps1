# Cruza el CENSO de videos con el MAPA del clonado para saber cuales estan realmente
# limpios y cuales pueden tener agujeros.
#
# El censo solo mira la ESTRUCTURA (cabecera, indice, datos presentes). Un video puede
# pasar esa prueba y aun asi contener zonas que el disco no pudo entregar. El mapa del
# clonado sabe exactamente que bloques fallaron o se saltaron, asi que cruzando los dos
# se sabe de verdad cual es cual.
$censo = "E:\rescate\datos.img.mp4map.json"
$mapa  = "E:\rescate\datos.img.mapa.txt"
$inicio = 1GB     # datos.img empieza en el byte 1 GB del disco
$out = "C:\work\untrunc-master\estado-videos.csv"

$j = Get-Content $censo -Raw | ConvertFrom-Json
$clips = $j.clips

# tramos no recuperados, en coordenadas de la IMAGEN
$malos = New-Object Collections.ArrayList
foreach ($l in Get-Content $mapa) {
  if ($l -match '^\s*(\d+)\s+(\d+)\s+([-?z])\s*$') {
    $ini = [int64]$Matches[1] - $inicio
    $tam = [int64]$Matches[2]
    [void]$malos.Add(@{ ini = $ini; fin = $ini + $tam; tipo = $Matches[3] })
  }
}
Write-Host ("tramos no recuperados en el mapa: {0}  ({1:N1} MB)" -f $malos.Count,
  ((($malos | ForEach-Object { $_.fin - $_.ini }) | Measure-Object -Sum).Sum / 1MB))

$res = @()
foreach ($c in $clips) {
  $ini = [int64]$c.off
  $fin = [int64]$c.off + [int64]$c.bytes
  $bytesMalos = 0L
  foreach ($m in $malos) {
    if ($m.ini -lt $fin -and $m.fin -gt $ini) {
      $bytesMalos += ([Math]::Min($fin,$m.fin) - [Math]::Max($ini,$m.ini))
    }
  }
  $estructura = if ($c.note -like "completo*") { "ok" } else { "rota" }
  $veredicto =
    if ($estructura -eq "rota" -and $bytesMalos -gt 0) { "DANADO" }
    elseif ($estructura -eq "rota")                    { "estructura incompleta" }
    elseif ($bytesMalos -gt 0)                         { "con huecos" }
    else                                               { "limpio" }
  $res += [pscustomobject]@{
    indice     = $c.index
    offset     = $c.off
    MB         = [math]::Round($c.bytes/1MB,1)
    marca      = $c.brand
    estructura = $estructura
    MB_ilegible= [math]::Round($bytesMalos/1MB,2)
    veredicto  = $veredicto
  }
}

$res | Export-Csv -Path $out -NoTypeInformation -Encoding UTF8
Write-Host ""
Write-Host "=== ESTADO REAL DE LOS 1015 VIDEOS ===" -ForegroundColor Cyan
$res | Group-Object veredicto | Sort-Object Count -Descending | ForEach-Object {
  "{0,6}  {1}" -f $_.Count, $_.Name
}
Write-Host ""
Write-Host "los que tienen huecos, por gravedad:"
$res | Where-Object { $_.MB_ilegible -gt 0 } | Sort-Object MB_ilegible -Descending |
  Select-Object -First 15 | ForEach-Object {
    "  clip {0,4}  {1,8:N1} MB  ilegibles {2,7:N2} MB  ({3:N2}%)  {4}" -f `
      $_.indice, $_.MB, $_.MB_ilegible, (100*$_.MB_ilegible/$_.MB), $_.veredicto
  }
Write-Host ""
Write-Host "detalle completo en $out"
