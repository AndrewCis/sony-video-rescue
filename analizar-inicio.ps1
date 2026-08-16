# Analiza inicio.img (el primer GB rescatado) para saber si podemos recuperar los
# archivos CON SUS NOMBRES. Trabaja sobre el fichero: no toca el disco enfermo.
$img = "E:\rescate\inicio.img"
$out = "C:\work\untrunc-master\analisis-inicio.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$fs = [IO.File]::OpenRead($img)
$b = New-Object byte[] 512
function Rd([int64]$p){ $fs.Position = $p; return ($fs.Read($b,0,512) -eq 512) }

W "=== MBR (sector 0) ==="
[void](Rd 0)
W ("  firma {0:x2}{1:x2}   tipo part.1 0x{2:x2}" -f $b[510],$b[511],$b[450])

W ""
W "=== GPT (sector 1) ==="
[void](Rd 512)
$sig = [Text.Encoding]::ASCII.GetString($b,0,8)
W ("  firma '" + $sig + "'")
$partes = @()
if ($sig -eq "EFI PART") {
  $entLba = [BitConverter]::ToUInt64($b,72)
  $nEnt   = [BitConverter]::ToUInt32($b,80)
  $entSz  = [BitConverter]::ToUInt32($b,84)
  W ("  tabla en LBA $entLba, $nEnt entradas de $entSz bytes")
  W ""
  W "=== PARTICIONES ==="
  for ($s = 0; $s -lt 4; $s++) {
    if (-not (Rd ([int64]$entLba * 512 + $s * 512))) { continue }
    $sec = $b.Clone()
    for ($k = 0; $k -lt 4; $k++) {
      $o = $k * 128
      $vacia = $true
      for ($j = 0; $j -lt 16; $j++) { if ($sec[$o+$j] -ne 0) { $vacia = $false; break } }
      if ($vacia) { continue }
      $start = [BitConverter]::ToUInt64($sec,$o+32)
      $end   = [BitConverter]::ToUInt64($sec,$o+40)
      $name  = ([Text.Encoding]::Unicode.GetString($sec,$o+56,72)).Trim([char]0)
      $gb    = [math]::Round((($end-$start+1)*512)/1GB,1)
      W ("  '{0}'   LBA {1}..{2}   {3} GB   byte inicial {4}" -f $name,$start,$end,$gb,($start*512))
      $partes += $start
    }
  }
}

W ""
W "=== ARRANQUE NTFS DE CADA PARTICION ==="
foreach ($p in $partes) {
  $off = [int64]$p * 512
  if ($off -ge $fs.Length) { W ("  particion en el byte $off : fuera de este trozo de 1 GB"); continue }
  [void](Rd $off)
  $oem = ([Text.Encoding]::ASCII.GetString($b,3,8)) -replace '[^\x20-\x7e]','.'
  W ("  byte {0}: OEM '{1}'  firma {2:x2}{3:x2}" -f $off,$oem,$b[510],$b[511])
  if ($oem -like "NTFS*") {
    $bps = [BitConverter]::ToUInt16($b,11)
    $spc = $b[13]
    $tot = [BitConverter]::ToUInt64($b,40)
    $mft = [BitConverter]::ToUInt64($b,48)
    W ("     *** NTFS VALIDO ***")
    W ("     bytes/sector {0}, sectores/cluster {1}, volumen {2:N0} sectores ({3:N1} GB)" -f $bps,$spc,$tot,($tot*$bps/1GB))
    W ("     MFT en el cluster {0}  ->  byte {1:N0} del volumen" -f $mft,($mft*$spc*$bps))
    W ("     o sea el byte {0:N0} del disco" -f ($off + $mft*$spc*$bps))
  }
}
$fs.Close()

W ""
W "=== REGISTROS DE ARCHIVO (MFT) PRESENTES EN ESTE GB ==="
$bytes = [IO.File]::ReadAllBytes($img)
$n = 0; $conNombre = 0
for ($i = 0; $i -lt $bytes.Length - 4; $i++) {
  if ($bytes[$i] -eq 0x46 -and $bytes[$i+1] -eq 0x49 -and $bytes[$i+2] -eq 0x4C -and $bytes[$i+3] -eq 0x45) { $n++ }
}
W ("  registros 'FILE' encontrados: {0}" -f $n)
# OJO con este umbral: 'FILE' son CUATRO bytes, y en 1 GB una secuencia de 4 bytes concreta
# aparece ~0,25 veces por puro azar... pero en 25 GB salieron 95, muy por encima del ruido, y
# aun asi eran IRRELEVANTES. Un indice real son miles de registros SEGUIDOS, no coincidencias
# sueltas repartidas. Con la regla vieja ('$n -gt 0' -> "SOBREVIVIO") esas 95 habrian cantado
# un hallazgo que no existe y mandado a buscar nombres donde no los hay. Ver BITACORA
# trampas 86 y 87.
if ($n -ge 1000) {
  W "  -> hay MUCHOS registros: puede que el indice sobreviva. Comprueba que esten SEGUIDOS antes de fiarte"
} elseif ($n -gt 0) {
  W ("  -> {0} coincidencias sueltas: NO es un indice. En 1 GB, 4 bytes concretos salen ~0,25 veces por azar," -f $n)
  W "     y un indice real son miles de registros contiguos. No busques nombres por aqui"
} else {
  W "  -> no hay registros de archivo en este GB (el indice esta mas adentro, o el volumen no es NTFS:"
  W "     exFAT no tiene MFT y guarda los nombres en entradas de directorio UTF-16 - trampa 84)"
}

$log -join "`r`n" | Out-File $out -Encoding utf8
