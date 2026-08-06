# Lectura minima del disco 2 (WD40NPZZ 4 TB, ahora por SATA). SOLO LECTURA.
# El disco tiene sectores defectuosos reales, asi que se hacen los MENOS accesos posibles
# y cada uno va protegido. Se verifica el modelo antes de leer, para no tocar otro disco.
$ErrorActionPreference = "Continue"
$out = "C:\work\untrunc-master\diag-sata.txt"
$log = New-Object Collections.ArrayList
function W($t){ [void]$log.Add($t); Write-Host $t }

$d = Get-Disk -Number 2
W ("disco 2 : " + $d.FriendlyName + "   " + $d.Size + " bytes")
if ($d.FriendlyName -notlike "*WD40NPZZ*") {
  W "  NO es el disco esperado -- abortado por seguridad"
  $log -join "`r`n" | Out-File $out -Encoding utf8; exit 1
}

$fs = New-Object IO.FileStream("\\.\PhysicalDrive2",[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
$buf = New-Object byte[] 512
function Rd([int64]$pos){
  try { $fs.Position = $pos; if($fs.Read($buf,0,512) -lt 512){ return "lectura corta" }; return $null }
  catch { return ($_.Exception.Message -split "`r|`n")[0] }
}
function Hex($n){ (($buf[0..($n-1)] | ForEach-Object { $_.ToString('x2') }) -join ' ') }

W ""
W "=== SECTOR 0 (MBR) ==="
$e = Rd 0
if ($e) { W ("  ILEGIBLE: $e") } else {
  W ("  firma 55AA : {0:x2}{1:x2}    tipo part.1 : 0x{2:x2}" -f $buf[510],$buf[511],$buf[450])
  W ("  primeros 32 bytes: " + (Hex 32))
}

W ""
W "=== SECTOR 1 (GPT PRIMARIA) ==="
$e = Rd 512
if ($e) { W ("  ILEGIBLE: $e") } else {
  $sig = [Text.Encoding]::ASCII.GetString($buf,0,8)
  W ("  firma : '" + $sig + "'")
  if ($sig -eq "EFI PART") {
    $entLba = [BitConverter]::ToUInt64($buf,72)
    W ("  respaldo declarado en LBA : " + [BitConverter]::ToUInt64($buf,32))
    W ("  ultimo LBA usable         : " + [BitConverter]::ToUInt64($buf,48))
    W ("  tabla de particiones      : LBA " + $entLba + "  (" +
        [BitConverter]::ToUInt32($buf,80) + " x " + [BitConverter]::ToUInt32($buf,84) + " bytes)")
    W ("  el disco mide             : 7814037168 sectores (ultimo LBA 7814037167)")

    # ---- tabla de particiones: 4 entradas por sector, basta con 2 sectores ----
    W ""
    W "=== PARTICIONES (tabla primaria) ==="
    $any = $false
    for ($s = 0; $s -lt 2; $s++) {
      $e2 = Rd ([int64]$entLba * 512 + $s * 512)
      if ($e2) { W ("  sector $s de la tabla ILEGIBLE: $e2"); continue }
      $sector = $buf.Clone()
      for ($k = 0; $k -lt 4; $k++) {
        $o = $k * 128
        $vacia = $true
        for ($j = 0; $j -lt 16; $j++) { if ($sector[$o+$j] -ne 0) { $vacia = $false; break } }
        if ($vacia) { continue }
        $any = $true
        $start = [BitConverter]::ToUInt64($sector,$o+32)
        $end   = [BitConverter]::ToUInt64($sector,$o+40)
        $name  = ([Text.Encoding]::Unicode.GetString($sector,$o+56,72)).Trim([char]0)
        $guid  = (New-Object Guid (,$sector[$o..($o+15)])).ToString()
        $gb    = [math]::Round((($end - $start + 1) * 512) / 1GB, 1)
        W ("  '{0}'   LBA {1}..{2}   {3} GB   byte inicial {4}" -f $name,$start,$end,$gb,($start*512))
        W ("     GUID de tipo: {0}" -f $guid)
        # arranque de esa particion
        $e3 = Rd ([int64]$start * 512)
        if ($e3) { W ("     arranque ILEGIBLE: $e3") }
        else {
          $oem = ([Text.Encoding]::ASCII.GetString($buf,3,8)) -replace '[^\x20-\x7e]','.'
          W ("     arranque: OEM '{0}'  firma {1:x2}{2:x2}" -f $oem,$buf[510],$buf[511])
          if ($oem -like "NTFS*") { W ("     *** NTFS VALIDO, {0} sectores ***" -f [BitConverter]::ToUInt64($buf,40)) }
        }
        $e2 = Rd ([int64]$entLba * 512 + $s * 512)   # recuperar el sector de la tabla
        if ($e2) { break }
        $sector = $buf.Clone()
      }
    }
    if (-not $any) { W "  (ninguna entrada valida)" }
  } else {
    W ("  primeros 32 bytes: " + (Hex 32))
    W "  -> si esto es ruido, los datos podrian estar CIFRADOS por la carcasa original"
  }
}

$fs.Close()
$log -join "`r`n" | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "guardado en $out" -ForegroundColor Green
