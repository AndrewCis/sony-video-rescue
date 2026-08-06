# clonar.ps1 - clonado tolerante a fallos de un disco moribundo, para Windows.
#
# Implementa la idea central de ddrescue, que es lo que separa "recuperar casi todo" de
# "no terminar nunca": ante un error NO se insiste. Se marca la zona, se SALTA hacia
# delante, y se sigue copiando lo que se lee bien. Solo al final, en una segunda pasada,
# se vuelve a por lo difícil. Si el disco muere a mitad, ya tienes salvado todo lo fácil;
# al revés te quedas sin nada.
#
# Guarda un MAPA de lo copiado, así que se puede parar (Ctrl+C) y reanudar cuando quieras
# sin repetir trabajo.
#
# Uso:
#   .\clonar.ps1 -Disco 2 -Destino D:\rescate\disco.img -HastaGB 600
#   .\clonar.ps1 -Disco 2 -Destino D:\rescate\disco.img -HastaGB 600 -Pasada 2
#
#   -Pasada 1 (por defecto): rápida, salta todo lo que falle
#   -Pasada 2              : reintenta solo lo pendiente, en bloques pequeños
#
# Requiere consola de ADMINISTRADOR. Sobre el disco de origen SOLO LEE.

param(
  [Parameter(Mandatory=$true)][int]$Disco,
  [Parameter(Mandatory=$true)][string]$Destino,
  [int64]$DesdeGB = 0,
  [int64]$HastaGB = 0,          # 0 = hasta el final del disco
  [int]$Pasada = 1,
  [string]$ModeloEsperado = "", # seguridad: aborta si el disco no coincide
  [int]$BloqueMB = 4,
  # Cuantos fallos SEGUIDOS antes de saltarse la zona. Con un disco que tarda minutos en
  # rendirse por bloque, esperar a 3 fallos son 9 minutos tirados: mejor saltar al primero
  # y recuperar despues, en la 2a pasada, lo que se pueda de esa zona.
  [int]$SaltarTrasErrores = 1,
  # ESTE DISCO MIENTE: cuando no puede leer, el controlador SATA devuelve CEROS en vez de
  # dar error, y una lectura fallida parece buena. Asi se perdio el primer GB entero (191
  # MB de ceros donde habia tabla de particiones e indice). Con esto, un bloque que salga
  # todo a cero se reintenta; si sigue en cero se marca como dudoso ('z') para poder
  # volver luego, en vez de darlo por copiado.
  [int]$ReintentosCeros = 2
)

$ErrorActionPreference = "Stop"
$mapaPath = $Destino + ".mapa.txt"

# ---------------------------------------------------------------- comprobaciones
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
        ).IsInRole([Security.Principal.WindowsBuiltinRole]::Administrator)) {
  Write-Host "Hace falta una consola de ADMINISTRADOR." -ForegroundColor Red; exit 1
}
$d = Get-Disk -Number $Disco
Write-Host ("origen  : disco $Disco - " + $d.FriendlyName + "  (" + [math]::Round($d.Size/1GB,1) + " GB)")
if ($ModeloEsperado -and $d.FriendlyName -notlike "*$ModeloEsperado*") {
  Write-Host "El disco NO coincide con '$ModeloEsperado'. Abortado por seguridad." -ForegroundColor Red; exit 1
}
$dirDest = Split-Path $Destino -Parent
if (-not (Test-Path $dirDest)) { New-Item -ItemType Directory -Path $dirDest -Force | Out-Null }

# El clon es un fichero normal: NO borra nada de lo que haya en el destino. Pero tiene
# que caber, y conviene decirlo ANTES de empezar en vez de fallar a mitad de camino.
$letra = (Split-Path $Destino -Qualifier).TrimEnd(':')
$vol = Get-Volume -DriveLetter $letra -ErrorAction SilentlyContinue
if ($vol) {
  $libre = $vol.SizeRemaining
  $yaHay = if (Test-Path $Destino) { (Get-Item $Destino).Length } else { 0 }
  $necesita = ($(if ($HastaGB -gt 0) { [Math]::Min($HastaGB * 1GB, (Get-Disk -Number $Disco).Size) } else { (Get-Disk -Number $Disco).Size }) - $DesdeGB * 1GB) - $yaHay
  Write-Host ("espacio : {0:N1} GB libres en {1}:  |  hacen falta {2:N1} GB" -f ($libre/1GB), $letra, ($necesita/1GB))
  if ($necesita -gt $libre - 2GB) {
    $cabe = [math]::Floor(($libre - 2GB) / 1GB)
    Write-Host ""
    Write-Host "NO CABE. En ${letra}: solo entran unos $cabe GB (dejando 2 GB de margen)." -ForegroundColor Red
    Write-Host ("Prueba con:  -DesdeGB $DesdeGB -HastaGB {0}" -f ($DesdeGB + $cabe)) -ForegroundColor Yellow
    Write-Host "y el resto en otro disco, o libera espacio. No hace falta borrar nada para empezar." -ForegroundColor Yellow
    exit 1
  }
}

$inicio = $DesdeGB * 1GB
$fin    = if ($HastaGB -gt 0) { [Math]::Min($HastaGB * 1GB, $d.Size) } else { $d.Size }
$total  = $fin - $inicio
Write-Host ("rango   : {0:N1} GB .. {1:N1} GB  ({2:N1} GB a copiar)" -f ($inicio/1GB),($fin/1GB),($total/1GB))
Write-Host ("destino : $Destino")
Write-Host ("mapa    : $mapaPath")

# ---------------------------------------------------------------- mapa
# Formato: una linea por tramo -> "offset  tamano  estado"
#   +  copiado correctamente        -  ilegible (fallo)        ?  sin intentar (saltado)
$mapa = @{}   # offset -> @{ size; estado }
if (Test-Path $mapaPath) {
  foreach ($l in Get-Content $mapaPath) {
    if ($l -match '^\s*(\d+)\s+(\d+)\s+([-+?z])\s*$') {
      $mapa[[int64]$Matches[1]] = @{ size = [int64]$Matches[2]; estado = $Matches[3] }
    }
  }
  # OJO: Measure-Object -Property no sirve sobre tablas hash (no expone 'size' como
  # propiedad). Se suma a mano.
  $yaOk = 0L
  foreach ($v in $mapa.Values) { if ($v.estado -eq '+') { $yaOk += $v.size } }
  Write-Host ("mapa previo: {0} tramos, {1:N1} GB ya copiados" -f $mapa.Count, ($yaOk/1GB))
  $pendPrev = 0L
  foreach ($v in $mapa.Values) { if ($v.estado -ne '+' -and $v.estado -ne 'z') { $pendPrev += $v.size } }
  Write-Host ("             quedan {0:N1} MB por intentar" -f ($pendPrev/1MB))
}
# El mapa se consulta por POSICION, no por clave exacta: la pasada 1 anota tramos de 4 MB
# y la pasada 2 pregunta cada 64 KB, asi que buscar la clave exacta solo reconoceria el
# primer trozo de cada bloque y releeria los otros 63. Con esto se pregunta "¿que tramo
# CONTIENE esta posicion?" y, si ya esta bueno, se salta hasta su final de un tirón.
$rangos = @()
function ReconstruirRangos {
  $script:rangos = @($mapa.Keys | Sort-Object | ForEach-Object {
    [pscustomobject]@{ ini = $_; fin = $_ + $mapa[$_].size; est = $mapa[$_].estado }
  })
}
function RangoEn([int64]$p) {
  $lo = 0; $hi = $script:rangos.Count - 1
  while ($lo -le $hi) {
    $mid = [int](($lo + $hi) / 2)
    if ($p -lt $script:rangos[$mid].ini) { $hi = $mid - 1 }
    elseif ($p -ge $script:rangos[$mid].fin) { $lo = $mid + 1 }
    else { return $script:rangos[$mid] }
  }
  return $null
}

function GuardarMapa {
  $sb = New-Object Text.StringBuilder
  foreach ($k in ($mapa.Keys | Sort-Object)) {
    [void]$sb.AppendLine(("{0} {1} {2}" -f $k, $mapa[$k].size, $mapa[$k].estado))
  }
  [IO.File]::WriteAllText($mapaPath, $sb.ToString())
}

# ---------------------------------------------------------------- ficheros
$src = New-Object IO.FileStream("\\.\PhysicalDrive$Disco",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$dst = New-Object IO.FileStream($Destino,[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::Write,[IO.FileShare]::Read)
if ($dst.Length -lt $total) { $dst.SetLength($total) }   # reserva el tamano final

ReconstruirRangos   # indice ordenado para poder saltar los tramos ya resueltos
$bloque = $BloqueMB * 1MB
if ($Pasada -ge 2) { $bloque = 64 * 1024 }               # 2a pasada: grano fino
$buf = New-Object byte[] $bloque

$copiado = 0L; $fallado = 0L; $saltado = 0L
$errSeguidos = 0
$t0 = Get-Date
$ultimoAviso = $t0
$pos = $inicio

Write-Host ""
Write-Host ("=== PASADA $Pasada (bloques de {0} KB) ===" -f ($bloque/1KB)) -ForegroundColor Cyan
Write-Host "Ctrl+C para parar; se reanuda con el mismo comando." -ForegroundColor DarkGray

try {
  while ($pos -lt $fin) {
    # OJO: [Math]::Min elige la sobrecarga de 32 bits si el primer argumento lo es,
    # y entonces un rango de 600 GB (644.245.094.400) no le entra. Todo a int64.
    $n = [int][Math]::Min([int64]$bloque, [int64]($fin - $pos))

    # ¿ya resuelto en una pasada anterior? Se salta hasta el FINAL del tramo, no un bloque:
    # asi un tramo bueno de 4 MB cuesta una sola comprobacion en vez de 64.
    $r = RangoEn $pos
    if ($r -and $r.est -eq '+') { $pos = $r.fin; continue }
    if ($r -and $r.est -eq 'z' -and $Pasada -eq 1) { $pos = $r.fin; continue }
    if ($Pasada -eq 1 -and $r -and $r.est -eq '-') { $pos = $r.fin; continue }

    $bien = $false
    $todoCeros = $false
    for ($intento = 0; $intento -le $ReintentosCeros; $intento++) {
      try {
        $src.Position = $pos
        $leido = $src.Read($buf, 0, $n)
        if ($leido -eq $n) { $bien = $true } else { $bien = $false }
      } catch { $bien = $false }
      if (-not $bien) { break }
      # ¿la "lectura buena" es en realidad un fallo disfrazado de ceros?
      $todoCeros = $true
      for ($k = 0; $k -lt $n; $k += 512) { if ($buf[$k] -ne 0) { $todoCeros = $false; break } }
      if ($todoCeros) {
        for ($k = 0; $k -lt $n; $k++) { if ($buf[$k] -ne 0) { $todoCeros = $false; break } }
      }
      if (-not $todoCeros) { break }
      Start-Sleep -Milliseconds 100
    }

    if ($bien) {
      $dst.Position = $pos - $inicio
      $dst.Write($buf, 0, $n)
      # 'z' = leido pero todo ceros tras reintentar: puede ser espacio vacio de verdad, o
      # una lectura fallida disfrazada. Se guarda igual, pero marcado para poder revisarlo.
      $mapa[$pos] = @{ size = $n; estado = $(if ($todoCeros) { 'z' } else { '+' }) }
      $copiado += $n
      $errSeguidos = 0
      $pos += $n
    } else {
      $mapa[$pos] = @{ size = $n; estado = '-' }
      $fallado += $n
      $errSeguidos++
      $pos += $n
      # LA CLAVE: si la zona esta claramente mala, saltarla entera y volver luego.
      # Insistir aqui es lo que hace que un clonado no termine nunca.
      if ($Pasada -eq 1 -and $errSeguidos -ge $SaltarTrasErrores) {
        $salto = [Math]::Min([int64]64MB * [int64]$errSeguidos, [int64]($fin - $pos))
        if ($salto -gt 0) {
          $p2 = $pos
          while ($p2 -lt $pos + $salto) {
            $m = [int][Math]::Min([int64]$bloque, [int64]($fin - $p2))
            if ($m -le 0) { break }
            if (-not $mapa[$p2]) { $mapa[$p2] = @{ size = $m; estado = '?' } }
            $p2 += $m
          }
          $saltado += $salto
          $pos += $salto
          Write-Host ("  zona mala: se saltan {0:N0} MB desde {1:N1} GB (se reintentara en la pasada 2)" -f ($salto/1MB),(($pos-$salto)/1GB)) -ForegroundColor Yellow
        }
      }
    }

    # progreso y guardado del mapa cada 10 s
    if (((Get-Date) - $ultimoAviso).TotalSeconds -ge 10) {
      $s = ((Get-Date) - $t0).TotalSeconds
      $vel = if ($s -gt 0) { ($copiado/1MB)/$s } else { 0 }
      $restante = $fin - $pos
      $eta = if ($vel -gt 0.01) { ($restante/1MB)/$vel/3600 } else { 0 }
      Write-Host ("  {0:N1} GB / {1:N1} GB   {2:N2} MB/s   fallados {3:N0} MB   saltados {4:N0} MB   quedan ~{5:N1} h" -f `
        (($pos-$inicio)/1GB), ($total/1GB), $vel, ($fallado/1MB), ($saltado/1MB), $eta)
      GuardarMapa
      $ultimoAviso = Get-Date
    }
  }
} finally {
  GuardarMapa
  $dst.Flush(); $dst.Close(); $src.Close()
  $s = ((Get-Date) - $t0).TotalSeconds
  Write-Host ""
  Write-Host ("=== FIN DE LA PASADA $Pasada ===") -ForegroundColor Green
  Write-Host ("  copiado : {0:N1} GB" -f ($copiado/1GB))
  Write-Host ("  fallado : {0:N1} MB" -f ($fallado/1MB))
  Write-Host ("  saltado : {0:N1} MB  (pendiente para la pasada 2)" -f ($saltado/1MB))
  Write-Host ("  tiempo  : {0:N1} h" -f ($s/3600))
  $pend = 0L
  # los 'z' (todo ceros) no cuentan como pendientes: se copiaron, solo estan marcados
  foreach ($v in $mapa.Values) { if ($v.estado -ne '+' -and $v.estado -ne 'z') { $pend += $v.size } }
  $ceros = 0L
  foreach ($v in $mapa.Values) { if ($v.estado -eq 'z') { $ceros += $v.size } }
  if ($ceros -gt 0) { Write-Host ("  en cero  : {0:N1} GB  (vacio real, o lecturas fallidas disfrazadas)" -f ($ceros/1GB)) -ForegroundColor DarkGray }
  if ($pend -gt 0) {
    Write-Host ""
    Write-Host ("Quedan {0:N1} MB sin recuperar. Segunda pasada:" -f ($pend/1MB)) -ForegroundColor Yellow
    Write-Host ("  .\clonar.ps1 -Disco $Disco -Destino `"$Destino`" -DesdeGB $DesdeGB -HastaGB $HastaGB -Pasada 2") -ForegroundColor Yellow
  }
}
