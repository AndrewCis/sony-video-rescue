# Segunda estrategia para la cabecera: SECTOR A SECTOR.
#
# El intento anterior pedia 2 MB de una vez y un solo sector malo hacia fallar la lectura
# entera (40 intentos, 40 errores CRC). Pero lo que necesitamos son 34 sectores: el MBR
# protector (LBA 0), la cabecera GPT (LBA 1) y la tabla de particiones (LBA 2..33).
# Leyendolos de uno en uno, los sectores sanos se salvan aunque sus vecinos esten rotos.
#
# SOLO LECTURA sobre el disco.
param(
  [int]$Disco = 2,
  [int]$Sectores = 2048,        # 1 MB: cubre la GPT entera y el inicio de la particion
  [int]$IntentosPorSector = 6
)
$out = "C:\work\untrunc-master\cabecera2.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number $Disco
if ($d.FriendlyName -notlike "*WD40NPZZ*") { W "disco equivocado, abortado"; exit 1 }

$res = New-Object byte[] ($Sectores * 512)
$buf = New-Object byte[] 512
$ok = 0; $malos = 0; $ceros = 0
$malaLista = New-Object Collections.ArrayList

for ($s = 0; $s -lt $Sectores; $s++) {
  $logrado = $false
  for ($i = 0; $i -lt $IntentosPorSector; $i++) {
    try {
      # se abre y cierra por sector: tras un error CRC el manejador puede quedar tocado
      $fs = New-Object IO.FileStream("\\.\PhysicalDrive$Disco",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
      $fs.Position = [int64]$s * 512
      $n = $fs.Read($buf,0,512)
      $fs.Close()
      if ($n -eq 512) {
        $vacio = $true
        for ($k = 0; $k -lt 512; $k++) { if ($buf[$k] -ne 0) { $vacio = $false; break } }
        if (-not $vacio) { [Array]::Copy($buf,0,$res,$s*512,512); $logrado = $true; break }
        # todo ceros: reintentar por si es un fallo disfrazado
        if ($i -eq $IntentosPorSector - 1) { $ceros++ }
      }
    } catch { if ($fs) { try { $fs.Close() } catch {} } }
  }
  if ($logrado) { $ok++ } elseif ($ceros -eq 0 -or $true) { }
  if (-not $logrado) { $malos++; if ($malaLista.Count -lt 40) { [void]$malaLista.Add($s) } }
  if ($s % 128 -eq 127) { W ("  sectores 0..{0}: {1} con datos, {2} sin exito" -f $s,$ok,$malos) }
}

W ""
W ("=== RESULTADO: {0} sectores con datos, {1} sin exito (de {2}) ===" -f $ok,$malos,$Sectores)
if ($malaLista.Count) { W ("  primeros sectores sin exito: " + ($malaLista -join ", ")) }

W ""
W "=== LO IMPORTANTE ==="
W ("  LBA 0  firma MBR : {0:x2}{1:x2}   tipo 0x{2:x2}" -f $res[510],$res[511],$res[450])
$sig = [Text.Encoding]::ASCII.GetString($res,512,8)
W ("  LBA 1  firma GPT : '" + ($sig -replace '[^\x20-\x7e]','.') + "'")
if ($sig -eq "EFI PART") {
  W "  *** CABECERA GPT RECUPERADA ***"
  $entLba = [BitConverter]::ToUInt64($res,512+72)
  $nEnt   = [BitConverter]::ToUInt32($res,512+80)
  $entSz  = [BitConverter]::ToUInt32($res,512+84)
  W ("  tabla en LBA {0}, {1} entradas de {2} bytes" -f $entLba,$nEnt,$entSz)
  W ""
  W "  === PARTICIONES ==="
  for ($k = 0; $k -lt [Math]::Min($nEnt,16); $k++) {
    $o = [int]($entLba * 512 + $k * $entSz)
    if ($o + 128 -gt $res.Length) { break }
    $vacia = $true
    for ($j = 0; $j -lt 16; $j++) { if ($res[$o+$j] -ne 0) { $vacia = $false; break } }
    if ($vacia) { continue }
    $start = [BitConverter]::ToUInt64($res,$o+32)
    $end   = [BitConverter]::ToUInt64($res,$o+40)
    $name  = ([Text.Encoding]::Unicode.GetString($res,$o+56,72)).Trim([char]0)
    W ("    '{0}'  LBA {1}..{2}  {3:N1} GB  empieza en el byte {4}" -f $name,$start,$end,((($end-$start+1)*512)/1GB),($start*512))
  }
}

[IO.File]::WriteAllBytes("E:\rescate\cabecera.bin", $res)
W ""
W "guardado en E:\rescate\cabecera.bin"
$log -join "`r`n" | Out-File $out -Encoding utf8
