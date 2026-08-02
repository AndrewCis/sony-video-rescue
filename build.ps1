# Compilacion de untrunc en Windows (msys2 + mingw64).
#
# Dos trampas que cuestan tiempo si se invoca make "a mano":
#
#  1. El objetivo es 'untrunc-60', SIN extension. El makefile elige la version de
#     FFmpeg con $(firstword $(MAKECMDGOALS)); 'make untrunc-60.exe' no casa con
#     ninguna rama, deja FF_VER=shared y responde "Nothing to be done" sin compilar
#     nada (el .exe viejo sigue ahi y las pruebas mienten).
#
#  2. gcc de mingw es un binario NATIVO: resuelve el directorio temporal con la API
#     de Windows leyendo TMP/TEMP. Si se lanza desde un shell POSIX esas variables
#     llegan como '/tmp' -> Windows no las entiende y cae a C:\WINDOWS, que no es
#     escribible: "Cannot create temporary file in C:\WINDOWS\: Permission denied".
#     Tambien tumba el ./configure de FFmpeg ("C compiler test failed"), lo que
#     despista mucho porque parece un problema de FFmpeg y no del temporal.
#
# Uso:   .\build.ps1            (incremental)
#        .\build.ps1 -Clean     (borra los objetos de esta version y recompila)

param([switch]$Clean, [int]$Jobs = 8)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

$tmp = Join-Path $env:LOCALAPPDATA "Temp\untrunc-build"
if (-not (Test-Path $tmp)) { New-Item -ItemType Directory -Path $tmp | Out-Null }
$env:TMP  = $tmp
$env:TEMP = $tmp
$env:PATH = "C:\msys64\mingw64\bin;C:\msys64\usr\bin;$env:PATH"

Set-Location $root

# FFmpeg 6.0 ya viene compilado en el arbol (libavcodec.a). config.asm no existe
# porque se configuro con --disable-x86asm, pero el makefile lo pide como
# prerequisito de orden: sin este marcador make relanza el ./configure entero.
$marker = Join-Path $root "ffmpeg-6.0\config.asm"
if ((Test-Path (Join-Path $root "ffmpeg-6.0\libavcodec\libavcodec.a")) -and -not (Test-Path $marker)) {
    New-Item -ItemType File -Path $marker | Out-Null
}

if ($Clean) { Remove-Item -Recurse -Force (Join-Path $root ".build_6.0") -ErrorAction SilentlyContinue }

$make = "C:\msys64\usr\bin\make.exe"
if (-not (Test-Path $make)) { throw "no encuentro make en $make (instala msys2)" }

& $make untrunc-60 "-j$Jobs"
if ($LASTEXITCODE -ne 0) { throw "la compilacion fallo (codigo $LASTEXITCODE)" }

$exe = Join-Path $root "untrunc-60.exe"
Write-Host ""
Write-Host "OK -> $exe" -ForegroundColor Green
Get-Item $exe | ForEach-Object { "   {0:N0} bytes   {1}" -f $_.Length, $_.LastWriteTime }
