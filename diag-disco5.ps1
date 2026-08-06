# Diagnostico SOLO LECTURA del disco 5 (SABREMT SSHD 4 TB, GPT ilegible).
# No escribe ni un byte en el disco. Cada lectura va protegida, porque el disco ya
# reporto bloques defectuosos y un sector ilegible no debe tumbar el diagnostico entero.
#
# Uso (en una consola de ADMINISTRADOR):
#   powershell -ExecutionPolicy Bypass -File C:\work\untrunc-master\diag-disco5.ps1

$ErrorActionPreference = "Continue"
$out = "C:\work\untrunc-master\diag-disco5.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
         ).IsInRole([Security.Principal.WindowsBuiltinRole]::Administrator)
W ("administrador : " + $(if($admin){"SI"}else{"NO  <-- sin esto no se puede leer el disco"}))
if (-not $admin) { $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }

$size = 4000787030016
try {
  $fs = New-Object IO.FileStream("\\.\PhysicalDrive5",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
} catch { W ("NO SE PUDO ABRIR: " + $_.Exception.Message); $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1 }

$buf = New-Object byte[] 512
function Read512([int64]$pos){
  try { $fs.Position = $pos; $n = $fs.Read($buf,0,512); if($n -lt 512){ return $false }; return $true }
  catch { return $false }
}
function Ascii([int]$off,[int]$len){ [Text.Encoding]::ASCII.GetString($buf,$off,$len) }

# ---------- sector 0: MBR ----------
W ""
W "=== SECTOR 0 (MBR) ==="
if (Read512 0) {
  W ("  firma 55AA  : {0:x2}{1:x2}" -f $buf[510],$buf[511])
  W ("  tipo part.1 : 0x{0:x2}   (EE = MBR protector de un disco GPT)" -f $buf[450])
} else { W "  ILEGIBLE (bloque defectuoso en el sector 0)" }

# ---------- sector 1: GPT primaria ----------
W ""
W "=== SECTOR 1 (GPT PRIMARIA) ==="
$primOk = $false
if (Read512 512) {
  $sig = Ascii 0 8
  W ("  firma       : '" + $sig + "'")
  if ($sig -eq "EFI PART") {
    $primOk = $true
    W ("  esta cabecera en LBA : " + [BitConverter]::ToUInt64($buf,24))
    W ("  copia de respaldo en : " + [BitConverter]::ToUInt64($buf,32))
    W ("  tabla de particiones : LBA " + [BitConverter]::ToUInt64($buf,72) +
       "  (" + [BitConverter]::ToUInt32($buf,80) + " entradas de " + [BitConverter]::ToUInt32($buf,84) + " bytes)")
  } else {
    W ("  primeros 16 bytes: " + (($buf[0..15] | ForEach-Object { $_.ToString('x2') }) -join ' '))
  }
} else { W "  ILEGIBLE (bloque defectuoso) <-- explicaria por que el disco no monta" }

# ---------- ultimo sector: GPT de respaldo ----------
W ""
W "=== ULTIMO SECTOR (GPT DE RESPALDO) ==="
$bkOk = $false; $entLba = 0; $nEnt = 0; $entSz = 128
if (Read512 ($size - 512)) {
  $sig = Ascii 0 8
  W ("  firma       : '" + $sig + "'")
  if ($sig -eq "EFI PART") {
    $bkOk = $true
    $entLba = [BitConverter]::ToUInt64($buf,72)
    $nEnt   = [BitConverter]::ToUInt32($buf,80)
    $entSz  = [BitConverter]::ToUInt32($buf,84)
    W ("  tabla de particiones : LBA " + $entLba + "  (" + $nEnt + " entradas de " + $entSz + " bytes)")
    W "  *** LA COPIA DE RESPALDO ESTA VIVA ***"
  } else {
    W ("  primeros 16 bytes: " + (($buf[0..15] | ForEach-Object { $_.ToString('x2') }) -join ' '))
  }
} else { W "  ILEGIBLE (bloque defectuoso al final del disco)" }

# ---------- particiones que declara el respaldo ----------
if ($bkOk -and $entLba -gt 0) {
  W ""
  W "=== PARTICIONES SEGUN LA COPIA DE RESPALDO ==="
  $found = 0
  for ($i = 0; $i -lt [Math]::Min($nEnt,32); $i++) {
    $pos = $entLba * 512 + $i * $entSz
    if (-not (Read512 ([int64]$pos))) { continue }
    $empty = $true
    for ($k = 0; $k -lt 16; $k++) { if ($buf[$k] -ne 0) { $empty = $false; break } }
    if ($empty) { continue }
    $start = [BitConverter]::ToUInt64($buf,32)
    $end   = [BitConverter]::ToUInt64($buf,40)
    $name  = ([Text.Encoding]::Unicode.GetString($buf,56,72)).Trim([char]0)
    $gb    = [math]::Round((($end - $start + 1) * 512) / 1GB, 1)
    W ("  [{0}] '{1}'  LBA {2} .. {3}   {4} GB   (empieza en el byte {5})" -f $i,$name,$start,$end,$gb,($start*512))
    $found++
  }
  if ($found -eq 0) { W "  (ninguna entrada valida)" }
}

# ---------- buscar arranques NTFS en sitios habituales ----------
W ""
W "=== ARRANQUE NTFS EN OFFSETS HABITUALES ==="
foreach ($off in @(1048576, 16777216, 32256, 134217728, 1048576*2)) {
  if (Read512 ([int64]$off)) {
    $s = Ascii 3 8
    if ($s -like "NTFS*") { W ("  NTFS ENCONTRADO en el byte " + $off) }
    else { W ("  byte " + $off + " : '" + ($s -replace '[^\x20-\x7e]','.') + "'") }
  } else { W ("  byte " + $off + " : ilegible") }
}

$fs.Close()

# ---------- salud del disco ----------
W ""
W "=== SALUD ==="
try {
  Get-PhysicalDisk -DeviceNumber 5 | Get-StorageReliabilityCounter -ErrorAction Stop |
    Select-Object Temperature,ReadErrorsTotal,ReadErrorsUncorrected,WriteErrorsTotal,PowerOnHours |
    Format-List | Out-String | ForEach-Object { W $_ }
} catch { W ("  no disponible: " + $_.Exception.Message) }

$log -join "`r`n" | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "Resultado guardado en $out" -ForegroundColor Green
