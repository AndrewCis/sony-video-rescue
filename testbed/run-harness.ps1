# run-harness.ps1 - corre untrunc -rsv-ben sobre cada paciente y mide recuperacion
# Salida: results\summary.csv + summary.md, logs individuales en logs\

# OJO CON -Exe. Apuntaba a untrunc.exe de la raiz, que es un binario VIEJO que ya nadie
# regenera: build.ps1 deja untrunc-60.exe, y -Deploy copia a dist\. O sea que por defecto
# el arnes medía un motor de hace meses y sus cifras parecían las de ahora. Misma familia
# que las trampas 27, 28, 77 y 78 de la BITACORA: medir el binario equivocado.
# Se nota porque salen numeros DISTINTOS sin haber tocado ese camino:
#   con el viejo   912 / 837 / 755 / 877 / 866 / 446 / 912
#   con el de ahora 912 / 832 / 686 / 847 / 846 / 357 / 912  <- la linea base documentada
param(
    [string]$Exe       = "C:\work\untrunc-master\untrunc-60.exe",
    [string]$Reference = "C:\work\untrunc-master\testbed\original\C7418.MP4",
    [string]$Patients  = "C:\work\untrunc-master\testbed\patients",
    [string]$Results   = "C:\work\untrunc-master\testbed\results",
    [string]$Logs      = "C:\work\untrunc-master\testbed\logs"
)

$ErrorActionPreference = "Continue"

function Get-LogNumber {
    param([string]$Content, [string]$Pattern)
    $m = [regex]::Match($Content, $Pattern)
    if ($m.Success) { return [long]$m.Groups[1].Value }
    return -1
}

# Mapa de GOPs del original
$gopMap = Get-Content (Join-Path $Patients "gop-map.json") -Raw | ConvertFrom-Json
$gops = @($gopMap.gops)

$rows = @()
$patientFiles = Get-ChildItem $Patients -Filter "P*.MP4" | Sort-Object Name

foreach ($p in $patientFiles) {
    $name = [IO.Path]::GetFileNameWithoutExtension($p.Name)
    Write-Output ("=== {0} ===" -f $name)

    # verdad conocida: cuantos GOPs toco el dano
    $metaPath = Join-Path $Patients "$name.json"
    $meta = Get-Content $metaPath -Raw | ConvertFrom-Json
    $regions = @($meta.regions)
    $gopsHit = 0
    foreach ($g in $gops) {
        foreach ($r in $regions) {
            $rEnd = [long]$r.off + [long]$r.len
            if ([long]$r.off -lt [long]$g.end -and $rEnd -gt [long]$g.start) { $gopsHit++; break }
        }
    }

    $resDir = Join-Path $Results $name
    New-Item -ItemType Directory -Force -Path $resDir | Out-Null
    Get-ChildItem $resDir -Filter *.MP4 -ErrorAction SilentlyContinue | Remove-Item -Force
    $logPath = Join-Path $Logs "$name.log"

    $sw = [Diagnostics.Stopwatch]::StartNew()
    cmd /c "`"$Exe`" -n -rsv-ben -dst `"$resDir`" `"$Reference`" `"$($p.FullName)`" > `"$logPath`" 2>&1"
    $exit = $LASTEXITCODE
    $sw.Stop()

    $log = ""
    if (Test-Path $logPath) { $log = Get-Content $logPath -Raw }

    $outFile = Get-ChildItem $resDir -Filter *.MP4 -ErrorAction SilentlyContinue | Select-Object -First 1
    $outSize = 0
    if ($null -ne $outFile) { $outSize = $outFile.Length }

    $row = [pscustomobject]@{
        paciente        = $name
        dano_pct        = $meta.damaged_pct_of_data
        regiones        = $regions.Count
        gops_tocados    = $gopsHit
        gops_limpios    = ($gops.Count - $gopsHit)
        exit            = $exit
        seg             = [math]::Round($sw.Elapsed.TotalSeconds, 1)
        gops_proc       = Get-LogNumber $log "GOPs processed: (\d+)"
        frames_video    = Get-LogNumber $log "Video frames: (\d+)"
        chunks_audio    = Get-LogNumber $log "Audio chunks: (\d+)"
        rtmd            = Get-LogNumber $log "RTMD packets: (\d+)"
        sospechosos     = Get-LogNumber $log "Suspicious GOPs: (\d+)"
        resyncs         = Get-LogNumber $log "RSV resyncs: (\d+)"
        drop_decoder    = Get-LogNumber $log "GOPs dropped by decoder validation: (\d+)"
        truncados       = Get-LogNumber $log "GOPs truncated for stability: (\d+)"
        dur_video_ms    = Get-LogNumber $log "Duration of hvc1: [^\(]*\((\d+) ms\)"
        dur_audio_ms    = Get-LogNumber $log "Duration of twos: [^\(]*\((\d+) ms\)"
        frames_frozen   = Get-LogNumber $log "Frames frozen to preserve timeline: (\d+)"
        audio_rescatado = Get-LogNumber $log "GOPs with video lost but audio kept: (\d+)"
        fantasmas       = Get-LogNumber $log "Foreign rtmd blocks rejected by timecode: (\d+)"
        gap_frames      = Get-LogNumber $log "Timecode gaps detected: \d+ \((\d+) frames\)"
        silencio_gaps   = Get-LogNumber $log "Silent audio chunks inserted for gaps: (\d+)"
        out_mb          = [math]::Round($outSize / 1MB, 1)
    }
    $rows += $row
    $row | Format-List | Out-String | Write-Output
}

# CSV
$csvPath = Join-Path $Results "summary.csv"
$rows | Export-Csv -Path $csvPath -NoTypeInformation -Encoding UTF8

# Markdown
$mdPath = Join-Path $Results "summary.md"
$md = @()
$md += "# Resultados del banco de pruebas - $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
$md += ""
$md += "Original: 38 GOPs / ~912 frames esperados / duracion referencia = fila P0_control"
$md += ""
$md += "| paciente | dano% | GOPs tocados | frames video | frames frozen | gap frames | fantasmas | audio chunks | dur video (ms) | dur audio (ms) | seg |"
$md += "|---|---|---|---|---|---|---|---|---|---|---|"
foreach ($r in $rows) {
    $md += "| $($r.paciente) | $($r.dano_pct) | $($r.gops_tocados) | $($r.frames_video) | $($r.frames_frozen) | $($r.gap_frames) | $($r.fantasmas) | $($r.chunks_audio) | $($r.dur_video_ms) | $($r.dur_audio_ms) | $($r.seg) |"
}
$md -join "`n" | Out-File -FilePath $mdPath -Encoding utf8

Write-Output "HARNESS COMPLETO"
Write-Output "CSV: $csvPath"
Write-Output "MD:  $mdPath"
