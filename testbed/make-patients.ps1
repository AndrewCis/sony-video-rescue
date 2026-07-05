# make-patients.ps1 - genera pacientes sinteticos corruptos desde un MP4 sano
# Uso: .\make-patients.ps1 [-Source <ruta>] [-OutDir <ruta>]
# Todos los danos son reproducibles (semillas fijas) y quedan documentados en JSON.

param(
    [string]$Source = "C:\work\untrunc-master\testbed\original\C7418.MP4",
    [string]$OutDir = "C:\work\untrunc-master\testbed\patients"
)

$ErrorActionPreference = "Stop"

# Zona de datos del mdat de C7418 (validada por escaneo: rtmd desde 262144, datos hasta ~486604800)
$DATA_START = 262144
$DATA_END   = 486604800
$MOOV_START = 537133056
$ALIGN      = 4096

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;

public static class RtmdMap {
    public static List<long> ListOffsets(string path) {
        const int BLOCK = 1 << 20;
        var offs = new List<long>();
        using (var fs = File.OpenRead(path)) {
            long len = fs.Length;
            byte[] buf = new byte[BLOCK + 16];
            int carry = 0;
            long pos = 0;
            while (pos < len) {
                int toRead = (int)Math.Min(BLOCK, len - pos);
                int read = fs.Read(buf, carry, toRead);
                if (read <= 0) break;
                int avail = carry + read;
                long baseOff = pos - carry;
                for (int i = 0; i + 12 <= avail; i++) {
                    if (buf[i] == 0x00 && buf[i+1] == 0x1c && buf[i+2] == 0x01 && buf[i+3] == 0x00 &&
                        buf[i+8] == 0xf0 && buf[i+9] == 0x01 && buf[i+10] == 0x00 && buf[i+11] == 0x10) {
                        offs.Add(baseOff + i);
                    }
                }
                carry = Math.Min(15, avail);
                Array.Copy(buf, avail - carry, buf, 0, carry);
                pos += read;
            }
        }
        return offs;
    }
}
'@

function New-Regions {
    param([int]$Seed, [int]$Count, [long]$MinSize, [long]$MaxSize)
    $rng = New-Object System.Random($Seed)
    $regions = @()
    $tries = 0
    while ($regions.Count -lt $Count -and $tries -lt 10000) {
        $tries++
        $size = [long]($MinSize + $rng.NextDouble() * ($MaxSize - $MinSize))
        $size = [long]([math]::Floor($size / $ALIGN) * $ALIGN)
        if ($size -lt $ALIGN) { $size = $ALIGN }
        $maxOff = $DATA_END - $size
        $off = [long]($DATA_START + $rng.NextDouble() * ($maxOff - $DATA_START))
        $off = [long]([math]::Floor($off / $ALIGN) * $ALIGN)
        $overlap = $false
        foreach ($r in $regions) {
            if ($off -lt ($r.off + $r.len + $ALIGN) -and ($off + $size + $ALIGN) -gt $r.off) { $overlap = $true; break }
        }
        if (-not $overlap) {
            $regions += [pscustomobject]@{ off = $off; len = $size; fill = "" }
        }
    }
    return ,($regions | Sort-Object off)
}

function Write-Patient {
    param([string]$Name, [array]$Regions)
    $dest = Join-Path $OutDir "$Name.MP4"
    Write-Host ("[{0}] copiando base..." -f $Name)
    Copy-Item -LiteralPath $Source -Destination $dest -Force

    if ($Regions.Count -gt 0) {
        $fsDest = [IO.File]::Open($dest, 'Open', 'ReadWrite')
        $fsSrc  = [IO.File]::OpenRead($Source)
        $textBlock = [Text.Encoding]::ASCII.GetBytes(("ESTE BLOQUE FUE SOBRESCRITO POR OTRO ARCHIVO DE TEXTO LOREM IPSUM DOLOR SIT AMET 0123456789 " * 720).Substring(0, 65536))
        foreach ($r in $Regions) {
            $remaining = [long]$r.len
            $writePos = [long]$r.off
            $null = $fsDest.Seek($writePos, 'Begin')
            switch ($r.fill) {
                "zeros" {
                    $chunk = New-Object byte[] (1MB)
                    while ($remaining -gt 0) {
                        $n = [int][math]::Min(1MB, $remaining)
                        $fsDest.Write($chunk, 0, $n)
                        $remaining -= $n
                    }
                }
                "foreign" {
                    # bytes de video HEVC reales tomados de otra zona del mismo archivo (simula otro clip encima)
                    $srcOff = $r.off + 137MB
                    if ($srcOff + $r.len -ge $DATA_END) { $srcOff = $r.off - 137MB }
                    if ($srcOff -lt $DATA_START) { $srcOff = $DATA_START + 5MB }
                    $null = $fsSrc.Seek($srcOff, 'Begin')
                    $chunk = New-Object byte[] (1MB)
                    while ($remaining -gt 0) {
                        $n = [int][math]::Min(1MB, $remaining)
                        $got = $fsSrc.Read($chunk, 0, $n)
                        if ($got -le 0) { break }
                        $fsDest.Write($chunk, 0, $got)
                        $remaining -= $got
                    }
                }
                "text" {
                    while ($remaining -gt 0) {
                        $n = [int][math]::Min($textBlock.Length, $remaining)
                        $fsDest.Write($textBlock, 0, $n)
                        $remaining -= $n
                    }
                }
            }
        }
        $fsDest.Close(); $fsSrc.Close()
    }

    $damaged = [long]0
    foreach ($r in $Regions) { $damaged += $r.len }
    $meta = [pscustomobject]@{
        name = $Name
        source = (Split-Path $Source -Leaf)
        source_size = (Get-Item -LiteralPath $Source).Length
        damaged_bytes = $damaged
        damaged_pct_of_data = [math]::Round(100.0 * $damaged / ($DATA_END - $DATA_START), 3)
        regions = $Regions
    }
    $meta | ConvertTo-Json -Depth 5 | Out-File -FilePath (Join-Path $OutDir "$Name.json") -Encoding utf8
    Write-Host ("[{0}] listo: {1} regiones, {2:N0} bytes danados ({3}% de la zona de datos)" -f $Name, $Regions.Count, $damaged, $meta.damaged_pct_of_data)
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# --- Mapa de GOPs del original (bloques rtmd) ---
$gopMapPath = Join-Path $OutDir "gop-map.json"
if (-not (Test-Path $gopMapPath)) {
    Write-Host "Generando mapa de GOPs del original (escaneo rtmd)..."
    $offs = [RtmdMap]::ListOffsets($Source)
    $blocks = @()
    $blockStart = $null
    $prev = $null
    foreach ($o in $offs) {
        if ($null -eq $blockStart) { $blockStart = $o }
        elseif (($o - $prev) -ne 19456) { $blocks += $blockStart; $blockStart = $o }
        $prev = $o
    }
    if ($null -ne $blockStart) { $blocks += $blockStart }
    $gops = @()
    for ($i = 0; $i -lt $blocks.Count; $i++) {
        $end = if ($i + 1 -lt $blocks.Count) { $blocks[$i + 1] } else { $DATA_END }
        $gops += [pscustomobject]@{ idx = $i; start = $blocks[$i]; end = $end }
    }
    [pscustomobject]@{ rtmd_total = $offs.Count; gop_count = $gops.Count; gops = $gops } |
        ConvertTo-Json -Depth 5 | Out-File -FilePath $gopMapPath -Encoding utf8
    Write-Host ("Mapa: {0} paquetes rtmd agrupados en {1} GOPs" -f $offs.Count, $gops.Count)
}

# --- Pacientes ---

# P0: control sin dano (el walker debe recuperar el maximo posible)
Write-Patient -Name "P0_control" -Regions @()

# P1: 3 regiones grandes de ceros (8 MB c/u) - dano concentrado
$r = New-Regions -Seed 101 -Count 3 -MinSize 8MB -MaxSize 8MB
foreach ($x in $r) { $x.fill = "zeros" }
Write-Patient -Name "P1_zeros_3x8MB" -Regions $r

# P2: 20 regiones dispersas de ceros (256KB - 1MB) - dano fino
$r = New-Regions -Seed 102 -Count 20 -MinSize 256KB -MaxSize 1MB
foreach ($x in $r) { $x.fill = "zeros" }
Write-Patient -Name "P2_zeros_20x" -Regions $r

# P3: 4 regiones de 4MB con video HEVC ajeno - el caso "otro archivo encima"
$r = New-Regions -Seed 103 -Count 4 -MinSize 4MB -MaxSize 4MB
foreach ($x in $r) { $x.fill = "foreign" }
Write-Patient -Name "P3_foreign_4x4MB" -Regions $r

# P4: 6 regiones de 1MB con texto ASCII - el caso "documento encima"
$r = New-Regions -Seed 104 -Count 6 -MinSize 1MB -MaxSize 1MB
foreach ($x in $r) { $x.fill = "text" }
Write-Patient -Name "P4_text_6x1MB" -Regions $r

# P5: dano pesado, 60 regiones mixtas (512KB - 2MB)
$r = New-Regions -Seed 105 -Count 60 -MinSize 512KB -MaxSize 2MB
$i = 0
foreach ($x in $r) { if ($i % 2 -eq 0) { $x.fill = "zeros" } else { $x.fill = "foreign" }; $i++ }
Write-Patient -Name "P5_heavy_60x" -Regions $r

# P6: moov destruido (indice perdido) - datos intactos, solo muere el final del archivo
$srcLen = (Get-Item -LiteralPath $Source).Length
$r = @([pscustomobject]@{ off = [long]$MOOV_START; len = [long]($srcLen - $MOOV_START); fill = "zeros" })
Write-Patient -Name "P6_moov_gone" -Regions $r

Write-Host "`nTodos los pacientes generados en $OutDir"
Get-ChildItem $OutDir -Filter *.MP4 | Select-Object Name, Length | Format-Table -AutoSize
