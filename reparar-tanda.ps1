# Repara los clips sin indice de un rescate, eligiendo referencia por VECINDAD:
# los ficheros contiguos en el disco son casi siempre de la misma camara y el mismo
# modo, y esa es la mejor pista cuando el fichero roto no conserva ni el codec.
#
# Uso:  .\reparar-tanda.ps1            (todos)
#       .\reparar-tanda.ps1 -Solo 23,24
param([int[]]$Solo, [string]$Exe = "C:\work\untrunc-master\untrunc-60.exe")

$B = "P:\videos-rescatados\para-reparar"
$O = "P:\videos-rescatados\reparados"
New-Item -ItemType Directory -Force -Path $O | Out-Null

function Ruta($tag) {
  # Solo medios: los .json de diagnostico que dejan '-rsv-scan' y los informes tambien
  # casan con el patron, y colarlos como segundo argumento rompe la invocacion.
  (Get-ChildItem "Z:\videos-rescatados","P:\videos-rescatados" -File |
    Where-Object { $_.Name -like "*_c$tag.*" -and $_.Extension -in '.MP4','.MOV' } |
    Select-Object -First 1).FullName
}

# roto -> referencia elegida, y por que camino. 'ben' = Sony XAVC (rsv-ben),
# 'sm'  = sin cabecera, hay que buscar el mdat a ciegas.
$plan = @(
  # Sony: van por CARVING, no por rsv-ben. Perdieron el indice, asi que son un blob con
  # una grabacion dentro, no un fichero con la estructura tocada. Medido en c23:
  # rsv-ben 111 fotogramas de 1770, carving 1740.
  @{ i=23;   f='sin-fecha_Sony_c0023_incompleto.MP4';   ref='0022'; modo='carve'; por='Sony vecino, mismo modo' }
  @{ i=24;   f='sin-fecha_Sony_c0024_incompleto.MP4';   ref='0025'; modo='carve'; por='Sony vecino, mismo modo' }
  @{ i=844;  f='sin-fecha_Sony_c0844_DANADO-2pct.MP4';  ref='0845'; modo='carve'; por='Sony vecino, mismo modo' }
  # GoPro: identificada por la firma 'GPRO' + firmware HD7.01.01.90.00 en la cabecera,
  # que coincide EXACTAMENTE con los 20 clips 'mp41' sanos de la biblioteca.
  @{ i=48;   f='sin-fecha_c0048_DANADO-25pct.MP4';      ref='0114'; modo='sm';    por='GoPro, mismo firmware' }
  @{ i=909;  f='sin-fecha_c0909_incompleto.MOV';        ref='0908'; modo='';      por='.MOV 1080p vecino, mismo dia' }
  @{ i=912;  f='sin-fecha_c0912_DANADO-48pct.MOV';      ref='0911'; modo='';      por='.MOV 1080p vecino, mismo dia' }
  # c1013: probado con Canon c1011 (0 fotogramas) y con c1012 (838). Manda la medida.
  @{ i=1013; f='sin-fecha_c1013_incompleto.MOV';        ref='1012'; modo='';      por='medido mejor que la ref Canon' }
  @{ i=58;   f='sin-fecha_c0058_incompleto.MP4';        ref='0967'; modo='sm';    por='unica ref con paquetes; el fragmento solo tiene AUDIO' }
  @{ i=877;  f='sin-fecha_c0877_incompleto.MOV';        ref='0878'; modo='';      por='racimo 4K vecino' }
  @{ i=876;  f='sin-fecha_c0876_incompleto.MOV';        ref='0878'; modo='';      por='racimo 4K vecino' }
  @{ i=968;  f='sin-fecha_c0968_incompleto.MP4';        ref='0967'; modo='sm';    por='racimo Canon EOS 70D vecino' }
  @{ i=969;  f='sin-fecha_c0969_incompleto.MP4';        ref='0967'; modo='sm';    por='racimo Canon EOS 70D vecino' }
  @{ i=970;  f='sin-fecha_c0970_incompleto.MP4';        ref='0967'; modo='sm';    por='racimo Canon EOS 70D vecino' }
  @{ i=887;  f='sin-fecha_c0887_DANADO-3pct.MOV';       ref='0884'; modo='';      por='racimo 4K vecino' }
  @{ i=888;  f='sin-fecha_c0888_incompleto.MOV';        ref='0884'; modo='';      por='racimo 4K vecino' }
  @{ i=51;   f='sin-fecha_c0051_DANADO-2pct.MP4';       ref='0967'; modo='sm';    por='sin pista: la ref que funciono con los otros sin cabecera' }
)

foreach ($p in $plan) {
  if ($Solo -and $p.i -notin $Solo) { continue }
  $src = Join-Path $B $p.f
  if (-not (Test-Path -LiteralPath $src)) { "c$($p.i): NO ESTA $($p.f)"; continue }
  $ref = Ruta $p.ref
  $mb  = [math]::Round((Get-Item -LiteralPath $src).Length/1MB)
  Write-Host ("=== c{0}  {1} MB   ref c{2}  ({3}) ===" -f $p.i, $mb, $p.ref, $p.por) -ForegroundColor Cyan
  $t = Get-Date
  $a = @('-n')
  if ($p.modo -eq 'ben')   { $a += '-rsv-ben' }
  if ($p.modo -eq 'carve') { $a += '-rsv-carve' }
  if ($p.modo -eq 'sm')    { $a += '-sm' }
  $a += @('-dst', $O)
  $out = & $Exe @a $ref $src 2>&1
  $pk  = ($out | Select-String -Pattern 'Found \d+ packets').Line -replace 'Info: ',''
  $fr  = ($out | Select-String -Pattern 'Video frames:').Line -replace 'Info: ',''
  $er  = ($out | Select-String -Pattern 'premature end').Line
  $seg = ((Get-Date) - $t).TotalSeconds
  if ($fr) { Write-Host "    $fr" }
  if ($pk) { Write-Host "    $pk" }
  if ($er) { Write-Host "    $er" -ForegroundColor Yellow }
  Write-Host ("    {0:N0} s" -f $seg)
}
