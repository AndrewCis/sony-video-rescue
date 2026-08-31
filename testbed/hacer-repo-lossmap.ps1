# Fabrica el repositorio PUBLICABLE de lossmap a partir de este.
#
#   powershell -ExecutionPolicy Bypass -File testbed\hacer-repo-lossmap.ps1 [-Destino C:\work\lossmap]
#
# POR QUE UN SCRIPT Y NO UNA COPIA A MANO. En cuanto haya dos copias del mismo codigo, una
# de las dos empieza a quedarse vieja, y la que se queda vieja es siempre la que no se usa a
# diario — o sea, la publicada. Generarlo desde aqui significa que el repo de fuera es un
# ARTEFACTO, como el binario: se rehace, no se edita.
#
# La consecuencia, y hay que respetarla: NO SE EDITA NADA EN EL REPO GENERADO. Lo que haya
# que cambiar se cambia aqui y se vuelve a generar. Si algun dia hace falta tocar algo que
# solo existe alli, es que ese algo tiene que empezar a existir aqui.
#
# LO QUE NO SE PUBLICA, y por que: el clonador, el reparador RSV/XAVC y el cruce del mapa de
# dano con el plan de relectura. Esos tres son el producto. Se publica el juez, que es el
# unico eslabon del recorrido que no tiene dueno en el mundo libre.

param(
    [string]$Destino = 'C:\work\lossmap',
    [switch]$Forzar
)

$ErrorActionPreference = 'Stop'
$raiz = Split-Path -Parent $PSScriptRoot
Set-Location $raiz

# LOS FUENTES, y esta lista es la misma que la del makefile a proposito. Si algun dia hay que
# anadir aqui un objeto del reparador, la separacion se rompio y hay que mirar por que en vez
# de alargar la lista.
$modulos = @('lossmap_main', 'verify', 'census', 'mp4meta', 'file', 'common', 'idioma')

Write-Host "=== 1. comprobar que la separacion sigue siendo real ==="
# Un fuente de lossmap que incluya una cabecera del reparador es la senal de que la
# separacion se rompio. Se comprueba ANTES de copiar nada: publicar un arbol que no compila
# solo es peor que no publicar.
$prohibidas = @('atom.h', 'codec.h', 'mp4.h', 'track.h', 'rsv.h', 'nalfind.h', 'mp4carve.h',
                'profile.h', 'plan.h', 'extract.h', 'fsnames.h', 'avcrebuild.h')
$sucios = 0
foreach ($m in $modulos) {
    foreach ($ext in @('.cpp', '.h')) {
        $f = "src\$m$ext"
        if (-not (Test-Path $f)) { continue }
        foreach ($p in $prohibidas) {
            if (Select-String -Path $f -Pattern "#include\s+`"$([regex]::Escape($p))`"" -Quiet) {
                Write-Host "  ROTO: $f incluye $p, que es del reparador" -ForegroundColor Red
                $sucios++
            }
        }
    }
}
if ($sucios -gt 0) {
    Write-Host "`nNo se genera nada. Arregla la separacion primero." -ForegroundColor Red
    exit 1
}
Write-Host "  ok: ninguno de los $($modulos.Count) modulos toca el reparador"

Write-Host "`n=== 2. preparar $Destino ==="
if (Test-Path $Destino) {
    # Se borra solo lo que este script genera. Si el destino ya es un repo git con su
    # historia, esa historia NO se toca: es lo unico que vive alli y no aqui.
    if (-not $Forzar -and -not (Test-Path "$Destino\.git")) {
        Write-Host "  $Destino ya existe y no es un repo git." -ForegroundColor Yellow
        Write-Host "  Usa -Forzar si de verdad quieres sobreescribirlo." -ForegroundColor Yellow
        exit 1
    }
    foreach ($x in @('src', 'test', 'README.md', 'LICENSE', 'makefile', '.gitignore')) {
        Remove-Item -Recurse -Force "$Destino\$x" -ErrorAction SilentlyContinue
    }
}
New-Item -ItemType Directory -Force -Path "$Destino\src", "$Destino\test" | Out-Null

Write-Host "`n=== 3. copiar los fuentes ==="
$n = 0
foreach ($m in $modulos) {
    foreach ($ext in @('.cpp', '.h')) {
        $f = "src\$m$ext"
        if (Test-Path $f) { Copy-Item $f "$Destino\src\"; $n++ }
    }
}
Write-Host "  $n ficheros"

Write-Host "`n=== 4. README, licencia y banco ==="
Copy-Item 'LOSSMAP.md' "$Destino\README.md"
Copy-Item 'COPYING'    "$Destino\LICENSE"
# EL BANCO SE REESCRIBE LAS RUTAS AL COPIARSE. Aqui vive en 'testbed\'; alli, en 'test\'.
# Copiarlo tal cual dejaba un banco que no arranca — y un banco que no arranca en el repo
# publicado es peor que no incluirlo, porque quien lo pruebe concluye que la herramienta no
# funciona. Se hace aqui y no a mano en el destino, que es artefacto y no se edita.
$banco = Get-Content 'testbed\run-lossmap-bench.ps1' -Raw
$banco = $banco -replace [regex]::Escape("'testbed\patients'"),      "'test\patients'"
$banco = $banco -replace [regex]::Escape("'testbed\lossmap-tmp'"),   "'test\tmp'"
$banco = $banco -replace [regex]::Escape("corre testbed\make-patients.ps1"),
                                         "see the README: the patients are not in the repo"
Set-Content -Path "$Destino\test\run-bench.ps1" -Value $banco -Encoding UTF8
# El BOM otra vez: PowerShell 5.1 lee un .ps1 sin BOM como cp1252 y las rayas largas del
# banco le cierran cadenas a mitad. Trampa 137, y se pierde al reescribir el fichero.
$bytes = [Text.Encoding]::UTF8.GetPreamble() + [Text.Encoding]::UTF8.GetBytes($banco)
[IO.File]::WriteAllBytes("$Destino\test\run-bench.ps1", $bytes)

# EL AVISO DEL IDIOMA DE LOS COMENTARIOS, anadido al README generado y no al de aqui: es
# informacion que solo tiene sentido para quien llega de fuera.
#
# Los comentarios de este codigo estan en espanol y explican POR QUE, con medidas. Traducirlos
# a maquina los empobreceria y traducirlos a mano es un trabajo que hoy no se puede pagar. Lo
# honesto es decirlo en la puerta, no que alguien lo descubra al abrir el primer fichero.
$aviso = @'

---

## A note on the source

The comments in this code are in **Spanish**, and they are not decoration: they explain *why*
each decision was made, usually with the measurement that forced it. Translating them by
machine would flatten exactly what makes them worth reading, and translating them by hand is
work nobody is paying for yet.

If you want to contribute and that is a barrier, open an issue and say so — it is the kind of
thing worth fixing when someone actually needs it fixed, and not before.

The public interface — this README, the command-line help, and every message the tool prints —
is in English, and switches to Spanish with `--lang es` or `LOSSMAP_LANG=es`.
'@
Add-Content -Path "$Destino\README.md" -Value $aviso -Encoding UTF8

Write-Host "`n=== 5. makefile propio ==="
# Uno minimo y sin las ramas del motor: quien clone esto no tiene ffmpeg-6.0 en el arbol ni
# le interesan los objetivos de untrunc.
$mk = @'
# lossmap — does this video actually play, and what exactly was lost?
#
#   make            build against the system FFmpeg
#   make test       run the bench (Windows/PowerShell; needs the patients, see README)
#   make clean

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -D_FILE_OFFSET_BITS=64 -Wall
LDLIBS   ?= -lavformat -lavcodec -lavutil

# The object list is short ON PURPOSE and should stay short. None of these depend on a repair
# engine; that independence is what makes this tool publishable on its own. If a repair object
# ever has to be added here, the separation has broken — go find out why instead of making the
# list longer.
SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:.cpp=.o)

lossmap: $(OBJ)
	$(CXX) $^ $(LDLIBS) -o $@

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

test: lossmap
	powershell -ExecutionPolicy Bypass -File test/run-bench.ps1

clean:
	rm -f $(OBJ) lossmap lossmap.exe

.PHONY: test clean
'@
Set-Content -Path "$Destino\makefile" -Value $mk -Encoding UTF8

$ignore = @'
*.o
lossmap
lossmap.exe
test/patients/
'@
Set-Content -Path "$Destino\.gitignore" -Value $ignore -Encoding UTF8

Write-Host "`n=== 6. lo que se genero ==="
Get-ChildItem -Recurse $Destino -File |
    Where-Object { $_.FullName -notmatch '\\\.git\\' } |
    ForEach-Object { "  {0,8:N0} B  {1}" -f $_.Length, $_.FullName.Substring($Destino.Length + 1) }

$lineas = (Get-ChildItem "$Destino\src" -File | Get-Content | Measure-Object -Line).Lines
Write-Host "`n  $lineas lineas de codigo publicable"
Write-Host "`nLISTO. El repo NO se ha inicializado ni subido: eso lo hace una persona." -ForegroundColor Green
Write-Host "  cd $Destino"
Write-Host "  git init && git add -A && git commit -m 'lossmap: initial release'"
