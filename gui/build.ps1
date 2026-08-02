# Compilacion de la interfaz Qt (UntruncGui).
#
# Requisitos, todos dentro de C:\Qt (no hace falta nada mas):
#   - Qt 6.11 mingw_64
#   - Tools\mingw1310_64  (OJO: NO es el mismo compilador con el que se compila el motor,
#     que usa msys64. Por eso el motor se enlaza con '-static': si ambos runtimes
#     conviven sueltos en la misma carpeta, chocan. Ver BITACORA trampa 8.)
#   - Tools\Ninja y Tools\CMake_64
#
# Uso:   .\build.ps1              (compila)
#        .\build.ps1 -Deploy      (ademas copia a ..\dist\ junto al motor)
#        .\build.ps1 -Clean       (borra la carpeta build y reconfigura)
#
# OJO al desplegar: si la GUI esta abierta, el .exe queda bloqueado y la copia falla.
# El script la cierra antes.

param([switch]$Deploy, [switch]$Clean)

$ErrorActionPreference = "Stop"
$gui  = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $gui

$qt = "C:\Qt\6.11.0\mingw_64"
if (-not (Test-Path $qt)) { throw "no encuentro Qt en $qt" }
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\Tools\Ninja;C:\Qt\Tools\CMake_64\bin;$env:PATH"

$build = Join-Path $gui "build"
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }

if (-not (Test-Path (Join-Path $build "build.ninja"))) {
    & cmake -G Ninja -S $gui -B $build -DCMAKE_PREFIX_PATH="$($qt -replace '\\','/')" -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { throw "cmake configure fallo" }
}

& cmake --build $build
if ($LASTEXITCODE -ne 0) { throw "la compilacion fallo" }

$exe = Join-Path $build "UntruncGui.exe"
Write-Host ""
Write-Host "OK -> $exe" -ForegroundColor Green

if ($Deploy) {
    $dist = Join-Path $root "dist"
    if (-not (Test-Path $dist)) { New-Item -ItemType Directory $dist | Out-Null }
    Get-Process UntruncGui -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 300

    Copy-Item $exe (Join-Path $dist "UntruncGui.exe") -Force
    # El motor va como 'untrunc.exe': es el nombre que la GUI busca a su lado.
    $engine = Join-Path $root "untrunc-60.exe"
    if (Test-Path $engine) { Copy-Item $engine (Join-Path $dist "untrunc.exe") -Force }
    else { Write-Host "aviso: no hay untrunc-60.exe; compila el motor con ..\build.ps1" -ForegroundColor Yellow }

    # Las DLL de Qt ya estan en dist desde el primer despliegue; solo hacen falta otra vez
    # si se actualiza Qt.
    if (-not (Test-Path (Join-Path $dist "Qt6Widgets.dll"))) {
        & "$qt\bin\windeployqt.exe" (Join-Path $dist "UntruncGui.exe")
    }
    Write-Host "desplegado en $dist" -ForegroundColor Green
}
