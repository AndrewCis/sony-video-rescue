# Envoltorio: llama a clonar.ps1 y deja TODO (incluidos los errores) en un fichero de
# log, para poder lanzarlo elevado y leer el resultado desde fuera.
param(
  [int]$Disco, [string]$Destino, [int64]$DesdeGB = 0, [int64]$HastaGB = 0,
  [int]$Pasada = 1, [string]$ModeloEsperado = "", [string]$Log = "C:\work\untrunc-master\clonar.log"
)
Start-Transcript -Path $Log -Force | Out-Null
try {
  & "C:\work\untrunc-master\clonar.ps1" -Disco $Disco -Destino $Destino -DesdeGB $DesdeGB `
      -HastaGB $HastaGB -Pasada $Pasada -ModeloEsperado $ModeloEsperado
} catch {
  Write-Host ("EXCEPCION: " + $_.Exception.Message) -ForegroundColor Red
  Write-Host $_.ScriptStackTrace
}
Stop-Transcript | Out-Null
