# Segunda pasada, SOLO LECTURA. La GPT primaria esta intacta, asi que su tabla de
# particiones deberia estar en LBA 2. Tambien se comprueba si el respaldo esta donde la
# cabecera dice (LBA 7805581311) en vez de al final fisico del disco.
$ErrorActionPreference = "Continue"
$out = "C:\work\untrunc-master\diag-disco5b.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$fs = New-Object IO.FileStream("\\.\PhysicalDrive5",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$buf = New-Object byte[] 512
function Rd([int64]$pos){
  try { $fs.Position = $pos; if($fs.Read($buf,0,512) -lt 512){ return "corto" }; return $null }
  catch { return $_.Exception.Message.Split([char]13)[0] }
}

# --- cabecera primaria: releerla para sacar los punteros ---
$e = Rd 512
$entLba = [BitConverter]::ToUInt64($buf,72)
$nEnt   = [BitConverter]::ToUInt32($buf,80)
$entSz  = [BitConverter]::ToUInt32($buf,84)
$altLba = [BitConverter]::ToUInt64($buf,32)
$firstU = [BitConverter]::ToUInt64($buf,40)
$lastU  = [BitConverter]::ToUInt64($buf,48)
W "=== CABECERA GPT PRIMARIA ==="
W ("  tabla en LBA {0}, {1} entradas de {2} bytes" -f $entLba,$nEnt,$entSz)
W ("  primer LBA usable {0}   ultimo LBA usable {1}" -f $firstU,$lastU)
W ("  respaldo declarado en LBA {0}  (byte {1})" -f $altLba,($altLba*512))
W ("  el disco DICE medir 7814037168 sectores -> diferencia de {0} sectores" -f (7814037168 - ($altLba+1)))

# --- tabla de particiones PRIMARIA ---
W ""
W "=== PARTICIONES (tabla primaria, LBA $entLba) ==="
$parts = @()
for ($i = 0; $i -lt [Math]::Min($nEnt,64); $i++) {
  $pos = [int64]$entLba * 512 + [int64]$i * $entSz
  $err = Rd $pos
  if ($err) { continue }
  $off = ($i * $entSz) % 512
  if ($entSz -le 128 -and $off -ne 0) {
    # varias entradas por sector: reposicionar la lectura al sector y usar el offset
    $err = Rd ([int64]($pos - $off)); if ($err) { continue }
  } else { $off = 0 }
  $empty = $true
  for ($k = 0; $k -lt 16; $k++) { if ($buf[$off+$k] -ne 0) { $empty = $false; break } }
  if ($empty) { continue }
  $start = [BitConverter]::ToUInt64($buf,$off+32)
  $end   = [BitConverter]::ToUInt64($buf,$off+40)
  $name  = ([Text.Encoding]::Unicode.GetString($buf,$off+56,72)).Trim([char]0)
  $guid  = (New-Object Guid (,$buf[($off)..($off+15)])).ToString()
  $gb    = [math]::Round((($end - $start + 1) * 512) / 1GB, 1)
  W ("  [{0}] '{1}'" -f $i,$name)
  W ("       LBA {0} .. {1}   {2} GB   empieza en el byte {3}" -f $start,$end,$gb,($start*512))
  W ("       tipo GUID {0}" -f $guid)
  $parts += [pscustomobject]@{ i=$i; start=$start; end=$end; name=$name }
}
if ($parts.Count -eq 0) { W "  (ninguna entrada valida encontrada)" }

# --- respaldo donde la cabecera dice ---
W ""
W "=== GPT DE RESPALDO EN LA POSICION QUE DECLARA LA CABECERA ==="
$err = Rd ([int64]$altLba * 512)
if ($err) { W ("  ilegible: " + $err) }
else { W ("  firma: '" + [Text.Encoding]::ASCII.GetString($buf,0,8) + "'") }

# --- arranque de cada particion ---
W ""
W "=== ARRANQUE DE CADA PARTICION ==="
foreach ($p in $parts) {
  $err = Rd ([int64]$p.start * 512)
  if ($err) { W ("  particion {0}: ilegible ({1})" -f $p.i,$err); continue }
  $oem = [Text.Encoding]::ASCII.GetString($buf,3,8)
  $sig = "{0:x2}{1:x2}" -f $buf[510],$buf[511]
  W ("  particion {0}: OEM '{1}'   firma {2}" -f $p.i,($oem -replace '[^\x20-\x7e]','.'),$sig)
  if ($oem -like "NTFS*") {
    $spc = $buf[13]; $tot = [BitConverter]::ToUInt64($buf,40)
    W ("     -> NTFS VALIDO. sectores del volumen: {0} ({1} GB)" -f $tot, [math]::Round($tot*512/1GB,1))
  }
}

$fs.Close()
$log -join "`r`n" | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "guardado en $out" -ForegroundColor Green
