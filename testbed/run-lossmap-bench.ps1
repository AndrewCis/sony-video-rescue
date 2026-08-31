# Banco de 'lossmap' — el juez, que es la pieza que se va a publicar.
#
#   powershell -ExecutionPolicy Bypass -File testbed\run-lossmap-bench.ps1
#
# POR QUE EXISTE, y por que llega tarde. lossmap salio a binario propio sin banco, y era la
# unica pieza del proyecto sin uno — justo la que van a mirar desde fuera. Un juez sin quien
# lo juzgue es exactamente el fallo que este proyecto lleva nueve meses persiguiendo.
#
# Lo que se comprueba, y por que cada cosa:
#
#   1. LA AFIRMACION CENTRAL: que la muestra corta NO ve el dano de en medio y '--full' SI.
#      Es la razon de ser de la herramienta y esta medida sobre el mismo fichero: 42
#      fotogramas y 0 errores en muestra, 869 y 43 errores con --full. Si algun dia esas dos
#      cifras se parecen, o la herramienta dejo de mirar o dejo de tener sentido.
#   2. Que "limpio" sea ABSOLUTO (trampa 133). El veredicto decia "decodifica limpio" con 41
#      fotogramas rotos dentro porque se usaba un umbral del 10 % —que sirve para decidir si
#      GRITAR— para elegir una palabra que no admite grados.
#   3. Que un mapa ilegible NO se haga pasar por "sin dano" (trampas 125 y 134). Esta cayo
#      DOS veces: la segunda por la puerta nueva, el mismo dia que se arreglo la primera. Un
#      mapa que no se entiende y un disco sin danos se ven identicos desde fuera y significan
#      lo contrario.
#   4. Los codigos de salida SIN PIPE de por medio. Un pipe de PowerShell pisa $LASTEXITCODE
#      y el banco mediria el codigo del pipe, no el del programa.
#   5. Que el JSON sea JSON. Es el idioma con el que la herramienta entra al vecindario
#      (ffprobe, QCTools); si no parsea, no entra.
#   6. Que el dano se fecha en SEGUNDOS, y que los segundos caen donde el dano se inyecto.
#      El mapa de clonado se fabrica AQUI desde el JSON de referencia del paciente, o sea que
#      la respuesta se conoce de antemano y no se esta comparando el programa consigo mismo.
#   7. Que un mapa que describe OTRA parte del disco no se haga pasar por "sin dano". Es la
#      trampa 134 por TERCERA vez: aqui el mapa se lee bien, se entienden todas sus lineas, y
#      aun asi no habla de este fichero. Antes de arreglarlo salia SE VE LIMPIO con codigo 0.
#
# TARDA UNOS 3 MINUTOS, y conviene saber por que: '--full' decodifica los 513 MB del paciente
# entero, que es justo lo que se le pide. Se corre UNA sola vez y el resto va en muestra.

param([string]$Exe = '.\lossmap.exe')

$ErrorActionPreference = 'Stop'
$raiz = Split-Path -Parent $PSScriptRoot
Set-Location $raiz

$pac   = 'testbed\patients'
$sano  = "$pac\P0_control.MP4"
$roto  = "$pac\P2_zeros_20x.MP4"
$tmp   = 'testbed\lossmap-tmp'

$fallos = 0
$hechas = 0
function Mal ([string]$m) { $script:fallos++; $script:hechas++; Write-Host "  FALLO: $m" -ForegroundColor Red }
function Bien([string]$m) { $script:hechas++; Write-Host "  ok   : $m" }
function Cierto([string]$m, [bool]$ok) { if ($ok) { Bien $m } else { Mal $m } }

# Corre el exe SIN PIPE y devuelve la salida y el codigo. El pipe de PowerShell pisa
# $LASTEXITCODE con el del pipe, asi que medirlo asi es medir otra cosa.
function Correr([string[]]$argumentos) {
    $so = [IO.Path]::GetTempFileName()
    $se = [IO.Path]::GetTempFileName()
    # Sin argumentos hay que llamar SIN '-ArgumentList': Start-Process rechaza una lista
    # vacia por parametro nulo, y ese es justo el caso que se quiere medir (el codigo 3 de
    # "uso"). Pasarle un argumento cualquiera para esquivarlo mediria otra cosa.
    if ($argumentos.Count -eq 0) {
        $p = Start-Process -FilePath $Exe -NoNewWindow -Wait -PassThru `
                           -RedirectStandardOutput $so -RedirectStandardError $se
    } else {
        $p = Start-Process -FilePath $Exe -ArgumentList $argumentos -NoNewWindow -Wait -PassThru `
                           -RedirectStandardOutput $so -RedirectStandardError $se
    }
    $txt = (Get-Content $so -Raw -ErrorAction SilentlyContinue)
    Remove-Item $so, $se -ErrorAction SilentlyContinue
    return @{ salida = [string]$txt; codigo = $p.ExitCode }
}

if (-not (Test-Path $Exe))  { Write-Host "no encuentro $Exe — compila con: make lossmap" -ForegroundColor Red; exit 1 }
if (-not (Test-Path $sano)) { Write-Host "faltan los pacientes: corre testbed\make-patients.ps1" -ForegroundColor Red; exit 1 }
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

# --- 1. LA AFIRMACION CENTRAL -----------------------------------------------------------
Write-Host "`n=== 1. la muestra corta NO ve el dano de en medio, --full SI ==="
Write-Host "    (esto decodifica 513 MB enteros; tarda un par de minutos)"

$r_muestra = Correr @($roto, '--json')
$r_full    = Correr @($roto, '--full', '--json')

$j_muestra = $null; $j_full = $null
try { $j_muestra = $r_muestra.salida | ConvertFrom-Json } catch {}
try { $j_full    = $r_full.salida    | ConvertFrom-Json } catch {}

if ($null -eq $j_muestra -or $null -eq $j_full) {
    Mal "no se pudo parsear el JSON de los dos modos — el resto de la seccion no se puede medir"
} else {
    # EN PROPORCION, NO EN CIFRAS ABSOLUTAS. Este aserto pedia "--full > 800 fotogramas" y
    # salio rojo al correr el banco contra un binario enlazado con el ffmpeg DINAMICO del
    # sistema: 729 en vez de 869, porque otra version de ffmpeg tolera el dano de otra forma.
    # Un umbral absoluto ata el banco a una version de una dependencia, que es la misma clase
    # de error que atarlo a la velocidad de la maquina.
    Cierto "la muestra decodifica una PARTE de los declarados ($($j_muestra.frames_decoded) de $($j_muestra.frames_declared))" `
           ($j_muestra.frames_decoded -lt $j_muestra.frames_declared / 2)
    Cierto "--full decodifica la mayoria ($($j_full.frames_decoded) de $($j_full.frames_declared))" `
           ($j_full.frames_decoded -gt $j_full.frames_declared / 2)
    Cierto "y muchos mas que la muestra (x$([math]::Round($j_full.frames_decoded / [math]::Max(1,$j_muestra.frames_decoded),1)))" `
           ($j_full.frames_decoded -gt $j_muestra.frames_decoded * 3)
    # NO SE APUESTA CONTRA EL RELOJ.
    #
    # La muestra se corta a 60 fotogramas O 4 s de RELOJ, lo que llegue antes — y en esta
    # maquina manda el reloj (41-43 fotogramas segun la pasada). O sea que "la muestra no ve
    # el dano" NO es una propiedad de la herramienta: depende de lo rapida que sea la maquina.
    # En una mas rapida la muestra llegaria al primer fallo y el banco se pondria rojo sin que
    # nadie hubiera roto nada.
    #
    # Lo que SI es una propiedad, y es lo que de verdad se quiere afirmar: --full ve
    # estrictamente mas que la muestra. Eso se cumple a cualquier velocidad.
    Cierto "--full encuentra MAS dano que la muestra ($($j_full.decode_errors) contra $($j_muestra.decode_errors))" `
           ($j_full.decode_errors -gt $j_muestra.decode_errors)
    Cierto "--full SI encuentra dano ($($j_full.decode_errors) errores)" `
           ($j_full.decode_errors -gt 0)
    # Lo que de verdad importa: que el VEREDICTO cambie. Las cifras podrian moverse y seguir
    # diciendo lo mismo, y entonces la herramienta no habria servido de nada.
    Cierto "y el veredicto CAMBIA entre los dos modos" `
           ($j_muestra.verdict -ne $j_full.verdict)
    Cierto "--full se marca a si mismo como completo" ($j_full.decoded_whole_file -eq $true)
    Cierto "y la muestra se marca como incompleta"    ($j_muestra.decoded_whole_file -eq $false)
}

# --- 2. "LIMPIO" ES ABSOLUTO (trampa 133) -----------------------------------------------
Write-Host "`n=== 2. 'limpio' no admite grados ==="
if ($null -ne $j_full) {
    # El veredicto de --full tiene 43 fotogramas rotos dentro. La palabra "limpio" no puede
    # aparecer ahi bajo ningun umbral: un umbral sirve para decidir si gritar, no para elegir
    # una palabra que significa "no hay ni uno".
    Cierto "con $($j_full.decode_errors) fotogramas rotos, el veredicto NO dice 'limpio'" `
           (-not ($j_full.verdict -match 'limpio|clean'))
    Cierto "y el veredicto nombra la cifra de rotos" `
           ($j_full.verdict -match [string]$j_full.decode_errors)
}
if ($null -ne $j_muestra) {
    # Se afirma la REGLA, no el resultado concreto de esta maquina: cero errores permite
    # decir 'limpio', y si la muestra llegara a ver daño (maquina rapida) la regla que aplica
    # es la contraria. Asi el aserto vale a cualquier velocidad.
    if ($j_muestra.decode_errors -eq 0) {
        Cierto "con 0 errores, el veredicto si puede decir 'limpio'" `
               ($j_muestra.verdict -match 'limpio|clean')
        Cierto "y 'clean' es true"  ($j_muestra.clean -eq $true)
    } else {
        Cierto "la muestra vio $($j_muestra.decode_errors) errores, y NO dice 'limpio'" `
               (-not ($j_muestra.verdict -match 'limpio|clean'))
        Cierto "y 'clean' es false" ($j_muestra.clean -eq $false)
    }
}
if ($null -ne $j_full) {
    Cierto "con danos, 'clean' es false" ($j_full.clean -eq $false)
}

# --- 3. UN MAPA ILEGIBLE NO ES UN DISCO SANO (trampas 125 y 134) ------------------------
Write-Host "`n=== 3. un mapa que no se entiende NO se hace pasar por 'sin dano' ==="
$basura = "$tmp\no-es-un-mapa.txt"
"esto no es un mapa`ny esta linea tampoco`n" | Out-File -Encoding ascii $basura
$r_basura = Correr @($sano, '--map', $basura, '--quiet')
# La afirmacion es doble y las dos mitades importan: que no diga que esta limpio, y que no
# salga con 0. Un codigo 0 en un script encadenado significa "sigue adelante".
Cierto "no dice que se ve limpio sobre un mapa ilegible" `
       (-not ($r_basura.salida -match 'LIMPIO|CLEAN'))
Cierto "y no sale con codigo 0 (salio $($r_basura.codigo))" ($r_basura.codigo -ne 0)

# --- 4. LOS CODIGOS DE SALIDA, SIN PIPE -------------------------------------------------
Write-Host "`n=== 4. los codigos de salida ==="
$c_sano = Correr @($sano, '--quiet')
Cierto "un fichero que se ve limpio sale 0 (salio $($c_sano.codigo))" ($c_sano.codigo -eq 0)
if ($null -ne $j_full) {
    Cierto "uno con danos sale 1 (salio $($r_full.codigo))" ($r_full.codigo -eq 1)
}
$c_no = Correr @("$pac\este-fichero-no-existe.MP4", '--quiet')
Cierto "uno que no se puede abrir sale 2 (salio $($c_no.codigo))" ($c_no.codigo -eq 2)
$c_uso = Correr @()
Cierto "sin argumentos sale 3, que es 'uso' y no 'todo bien' (salio $($c_uso.codigo))" `
       ($c_uso.codigo -eq 3)

# --- 5. EL JSON ES JSON -----------------------------------------------------------------
Write-Host "`n=== 5. el JSON parsea y trae lo que promete ==="
if ($null -eq $j_muestra) {
    Mal "el JSON no parsea — sin esto la herramienta no entra en ningun pipeline"
} else {
    Bien "el JSON parsea"
    # El contrato del JSON, campo por campo. Es lo que un pipeline de fuera va a parsear, así
    # que quitar uno sin darse cuenta rompe a alguien que no está en esta sala.
    foreach ($campo in @('file','opened','decoded_whole_file','duration_s','frames_declared',
                         'frames_decoded','decode_errors','verdict','clean','worrying',
                         'error_seconds','damage_map','unreadable_bytes','located_in_time',
                         'damage_misses_tracks','lost')) {
        Cierto "trae el campo '$campo'" ($null -ne $j_muestra.PSObject.Properties[$campo])
    }
}

# --- 6. EL DANO, FECHADO EN SEGUNDOS ----------------------------------------------------
Write-Host "`n=== 6. los bytes ilegibles salen en SEGUNDOS de reproduccion ==="
# EL MAPA SE FABRICA AQUI, desde el JSON de referencia del paciente. Asi la respuesta se
# conoce de antemano: las regiones que el generador inyecto son exactamente las que un
# clonador habria marcado ilegibles. Sin esto se estaria comparando el programa consigo mismo.
$ref = Get-Content "$pac\P2_zeros_20x.json" -Raw | ConvertFrom-Json
$tam = (Get-Item $roto).Length
$mapa = "$tmp\P2.mapa.txt"
$lineas = New-Object System.Collections.Generic.List[string]
$cursor = 0L
foreach ($reg in ($ref.regions | Sort-Object off)) {
    if ($reg.off -gt $cursor) { $lineas.Add("$cursor $($reg.off - $cursor) +") }
    $lineas.Add("$($reg.off) $($reg.len) -")
    $cursor = [int64]$reg.off + [int64]$reg.len
}
if ($cursor -lt $tam) { $lineas.Add("$cursor $($tam - $cursor) +") }
Set-Content -Encoding ascii -Path $mapa -Value $lineas

$r_mapa = Correr @($roto, '--map', $mapa, '--json')
$j_mapa = $null
try { $j_mapa = $r_mapa.salida | ConvertFrom-Json } catch {}

if ($null -eq $j_mapa) {
    Mal "no se pudo parsear el JSON con mapa"
} else {
    Cierto "reconoce que hay mapa" ($j_mapa.damage_map -eq $true)

    # LA CIFRA SE COMPARA, NO SE IMPRIME.
    #
    # Esto decia '-gt 0' mientras el mensaje mostraba "12693504 de 12693504", que se LEE como
    # una igualdad comprobada y no lo era. Un auditor lo reprodujo: con 1 de las 20 regiones
    # en el mapa se pierde el 93 % del dano, el banco imprimiria "897024 de 12693504" con las
    # dos cifras contradiciendose a la vista, y seguiria en verde. Fabricar el oraculo y luego
    # no usarlo es peor que no fabricarlo: da la apariencia de rigor sin el rigor.
    $esperados = ($ref.regions | Measure-Object -Property len -Sum).Sum
    Cierto "los bytes ilegibles cuadran EXACTO ($($j_mapa.unreadable_bytes) de $esperados)" `
           ($j_mapa.unreadable_bytes -eq $esperados)
    Cierto "y los sabe fechar en el tiempo" ($j_mapa.located_in_time -eq $true)
    Cierto "produce tramos de perdida ($($j_mapa.lost.Count))" ($j_mapa.lost.Count -gt 0)

    if ($j_mapa.lost.Count -gt 0) {
        # EL CAMPO SE LLAMA 'start', NO 'from_s', y esa letra costo la comprobacion entera.
        #
        # El filtro decia '$_.PSObject.Properties["from_s"] -and (...)' sobre un campo que
        # lossmap NUNCA emite. En PowerShell '$null -and X' es False, asi que Where-Object no
        # seleccionaba nada, $fuera valia 0 SIEMPRE y el aserto no podia fallar bajo ninguna
        # circunstancia — y era el UNICO de las 36 comprobaciones que miraba el valor de un
        # tiempo. Un auditor lo probo falseando los 20 tramos al segundo 9000: seguia verde.
        #
        # La duracion se saca del propio fichero en vez de escribirla a mano: un 38.1 fijo
        # era inofensivo mientras el aserto estaba muerto y pasa a ser carga util en cuanto
        # revive.
        $dur = [double]$j_mapa.duration_s
        $fuera = @($j_mapa.lost | Where-Object { $_.start -lt 0 -or $_.end -gt ($dur + 1.0) }).Count
        Cierto "ninguno cae fuera del video ($fuera de $($j_mapa.lost.Count), duracion $([math]::Round($dur,2)) s)" `
               ($fuera -eq 0)

        # Y QUE LOS TIEMPOS SIGAN A LOS OFFSETS. Sin esto, fechar TODO en el segundo 0 pasaria
        # el filtro de arriba (0 no es menor que 0 ni mayor que la duracion). El mapa se
        # fabrico desde offsets conocidos y crecientes, asi que los tiempos tienen que crecer
        # con ellos: es la unica forma de cazar un time_base equivocado o una traduccion
        # constante, que son los fallos plausibles de verdad aqui.
        # EL TIEMPO NO ES MONOTONO CON EL OFFSET, Y EXIGIRLO ERA UN ERROR MIO.
        #
        # La primera version de este aserto pedia orden estricto y salio roja con 2 de 20
        # tramos "fuera de orden". No era un fallo del producto: con B-frames el orden de
        # PRESENTACION no es el de ALMACENAMIENTO, asi que un tramo en un offset mayor puede
        # empezar antes. Medido en los dos casos: retrocesos de 0,66 s y 0,75 s, los dos
        # dentro de un GOP, y los dos sobre tramos anchos que tocan varios paquetes.
        #
        # Lo que si se puede exigir es que no haya desorden GRANDE: un retroceso de mas de un
        # par de segundos ya no lo explica el reordenamiento, y es lo que delataria un
        # time_base mal aplicado o una traduccion que mezcla pistas.
        $orden = @($j_mapa.lost | Sort-Object offset)
        $retroceso = 0.0
        for ($i = 1; $i -lt $orden.Count; $i++) {
            $d = $orden[$i-1].start - $orden[$i].start
            if ($d -gt $retroceso) { $retroceso = $d }
        }
        Cierto ("los segundos siguen a los offsets, salvo el reordenamiento de B-frames " +
                "(retroceso maximo $([math]::Round($retroceso,2)) s)") `
               ($retroceso -lt 2.0)
        Cierto "y no salen todos fechados en el mismo instante" `
               (($orden[-1].start - $orden[0].start) -gt 1.0)
    }

    # Sin mapa NO puede haber tramos fechados: seria inventarse la localizacion del dano.
    if ($null -ne $j_muestra) {
        Cierto "sin mapa no se inventa ningun tramo perdido" ($j_muestra.lost.Count -eq 0)
        Cierto "y dice que no hay mapa"                      ($j_muestra.damage_map -eq $false)
    }

    # LA REGLA DE 'LIMPIO' TAMBIEN SOBRE LA CORRIDA CON MAPA (trampa 133 por la puerta del
    # mapa). La seccion 2 solo miraba las corridas sin mapa, asi que la palabra podia volver
    # por aqui: 'verdict' lo escribe el juez, que por diseño no ve el mapa, y se volcaba tal
    # cual aunque el mapa aportara perdida.
    Cierto "con perdida en el mapa, el veredicto NO dice 'limpio' a secas" `
           (-not ($j_mapa.verdict -match '^[^;]*limpio[^;]*$'))
    Cierto "y 'clean' es false cuando el mapa aporta perdida" ($j_mapa.clean -eq $false)
}

# --- 7. UN MAPA QUE NO HABLA DE ESTE FICHERO --------------------------------------------
Write-Host "`n=== 7. un mapa que describe otra parte del disco ==="
# La trampa 134 por TERCERA vez. Aqui el mapa se lee perfectamente —todas sus lineas se
# entienden— pero describe otro trozo del disco. Antes de arreglarlo, lossmap descartaba
# todos los tramos en silencio y decia SE VE LIMPIO con codigo 0.
$otro = "$tmp\otro-trozo-del-disco.txt"
Set-Content -Encoding ascii -Path $otro -Value @(
    "5000000000 1000000 +",
    "5001000000  500000 -",
    "5001500000 1000000 +")
$r_otro = Correr @($sano, '--map', $otro, '--map-origin', '0', '--json')
$j_otro = $null
try { $j_otro = $r_otro.salida | ConvertFrom-Json } catch {}
if ($null -eq $j_otro) {
    Mal "no se pudo parsear el JSON del mapa que no cubre"
} else {
    Cierto "se dice que el mapa NO cubre este fichero" `
           ($j_otro.damage_map -eq 'does_not_cover_this_file')
    Cierto "y NO se declara limpio" ($j_otro.clean -eq $false)
    Cierto "y no sale con codigo 0 (salio $($r_otro.codigo))" ($r_otro.codigo -ne 0)
    # Y no puede decir "con danos" tampoco: no se sabe si los hay. Afirmar dano donde solo
    # hay ignorancia suena prudente y es igual de falso que afirmar que esta limpio.
    # Los patrones cubren LOS DOS IDIOMAS. El banco corre en el idioma por defecto (ingles),
    # pero quien tenga LOSSMAP_LANG=es en su perfil lanzaria este mismo banco contra otra
    # salida y mediria otra cosa sin enterarse: un banco no puede depender del entorno de
    # quien lo corre.
    $r_texto = Correr @($sano, '--map', $otro, '--map-origin', '0', '--quiet')
    Cierto "el veredicto dice que NO SE PUEDE AFIRMAR, no que haya danos" `
           ($r_texto.salida -match 'CANNOT SAY|NO SE PUEDE AFIRMAR')
}

# --- 8. EL IDIOMA -----------------------------------------------------------------------
Write-Host "`n=== 8. el idioma se configura, y por defecto es ingles ==="
# Por defecto ingles porque es donde va esta herramienta. Y NO se autodetecta la
# configuracion regional: eso convertiria el valor por defecto en "depende de la maquina".
$l_def = Correr @($sano, '--quiet')
Cierto "sin decir nada, la salida es en INGLES" ($l_def.salida -match 'PLAYS CLEAN')

$l_es = Correr @($sano, '--quiet', '--lang', 'es')
Cierto "con --lang es, en espanol" ($l_es.salida -match 'SE VE LIMPIO')

# La variable de entorno, que es la forma comoda para quien la usa todos los dias.
$viejo = $env:LOSSMAP_LANG
$env:LOSSMAP_LANG = 'es'
$l_env = Correr @($sano, '--quiet')
Cierto "LOSSMAP_LANG=es tambien vale" ($l_env.salida -match 'SE VE LIMPIO')

# Y LA PRECEDENCIA: la opcion gana a la variable. Quien escribe '--lang' en una orden
# concreta esta diciendo algo mas preciso que quien puso la variable una vez en su perfil.
$l_gana = Correr @($sano, '--quiet', '--lang', 'en')
Cierto "y --lang GANA a la variable de entorno" ($l_gana.salida -match 'PLAYS CLEAN')
if ($null -eq $viejo) { Remove-Item env:LOSSMAP_LANG -ErrorAction SilentlyContinue }
else { $env:LOSSMAP_LANG = $viejo }

# Las formas en que la gente escribe esto de verdad, no solo el codigo de dos letras.
foreach ($forma in @('es_EC.UTF-8', 'Spanish', 'ES')) {
    $r = Correr @($sano, '--quiet', '--lang', $forma)
    Cierto "'$forma' se entiende como espanol" ($r.salida -match 'SE VE LIMPIO')
}

# Un idioma que no existe NO se ignora en silencio: quien lo pidio leeria la salida entera
# creyendo que es la que pidio.
$l_mal = Correr @($sano, '--quiet', '--lang', 'klingon')
Cierto "un idioma inventado da error de uso (salio $($l_mal.codigo))" ($l_mal.codigo -eq 3)

# --- resumen ----------------------------------------------------------------------------
Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
Write-Host ""
if ($fallos -eq 0) {
    Write-Host "BANCO lossmap: TODO CUADRA ($hechas comprobaciones)" -ForegroundColor Green
    exit 0
}
Write-Host "BANCO lossmap: $fallos FALLO(S) de $hechas comprobaciones" -ForegroundColor Red
exit 1
