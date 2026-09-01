cmake_minimum_required(VERSION 3.16)
project(UntruncGui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

qt_add_executable(UntruncGui WIN32
    main.cpp
    MainWindow.h
    MainWindow.cpp
    PantallaEntrada.h
    PantallaEntrada.cpp
    TimelineWidget.h
    TimelineWidget.cpp
    mainwindow.ui
    resources.qrc
)

target_link_libraries(UntruncGui PRIVATE Qt6::Widgets)

# Banco de pruebas SIN PANTALLA. Comparte los mismos fuentes que la aplicacion —no una
# copia— y solo cambia el main(): asi lo que se mide es la interfaz de verdad y no una
# reimplementacion que puede divergir. Se ejecuta con '-platform offscreen'.
#
# Es lo que hace verificable esta parte del proyecto para quien no puede ver la ventana:
# el contrato interfaz->motor es el COMANDO GENERADO, y eso es texto comparable.
qt_add_executable(PreviewDump
    tests/preview_dump.cpp
    MainWindow.h
    MainWindow.cpp
    PantallaEntrada.h
    PantallaEntrada.cpp
    TimelineWidget.h
    TimelineWidget.cpp
    mainwindow.ui
    resources.qrc
)
target_link_libraries(PreviewDump PRIVATE Qt6::Widgets)

# Las tres piezas de logica pura de v0.4: leen lo que escribe el motor (el log de la
# autocomprobacion, los tres censos y el CSV del extractor) y lo convierten en datos.
# Son puras a proposito —ni un QWidget— para que se puedan probar sin pantalla y sin
# ventana: cada una trae su banco, que corre contra ficheros REALES del repo.
set(UNTRUNC_GUI_LOGICA
    CheckReport.h  CheckReport.cpp
    CensusModel.h  CensusModel.cpp
    ExtractPlan.h  ExtractPlan.cpp
    MapaModelo.h   MapaModelo.cpp
    Zoom.h         Zoom.cpp
    Marcas.h       Marcas.cpp
)
target_sources(UntruncGui PRIVATE ${UNTRUNC_GUI_LOGICA})
target_sources(PreviewDump PRIVATE ${UNTRUNC_GUI_LOGICA})

# La piel va APARTE del grupo de logica pura: usa QColor y QStyleHints, o sea Qt6::Gui, y
# los bancos de ese grupo enlazan solo contra Qt6::Core. Meterla ahi los rompe a los cuatro
# con un error de enlazado que no menciona los colores por ningun lado.
target_sources(UntruncGui PRIVATE Piel.h Piel.cpp Ajustes.h Ajustes.cpp)
target_sources(PreviewDump PRIVATE Piel.h Piel.cpp Ajustes.h Ajustes.cpp)

# El divisor. Es un QWidget, asi que va con Widgets y aparte del grupo de logica pura,
# igual que la piel. Su banco necesita QApplication pero no pantalla.
target_sources(UntruncGui PRIVATE PanelDividido.h PanelDividido.cpp VentanaMedio.h VentanaMedio.cpp)
target_sources(PreviewDump PRIVATE PanelDividido.h PanelDividido.cpp VentanaMedio.h VentanaMedio.cpp)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_divisor.cpp)
    qt_add_executable(test_divisor tests/test_divisor.cpp PanelDividido.h PanelDividido.cpp)
    target_link_libraries(test_divisor PRIVATE Qt6::Widgets)
endif()

# El banco de las tres piezas juntas, contra datos REALES del repo. Necesita saber donde
# esta el repo para encontrarlos, y se lo decimos en tiempo de compilacion en vez de
# buscarlo a tientas desde el directorio de trabajo.
qt_add_executable(test_piezas tests/test_piezas.cpp ${UNTRUNC_GUI_LOGICA})
target_link_libraries(test_piezas PRIVATE Qt6::Core)
target_compile_definitions(test_piezas PRIVATE REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")

# El banco de la piel necesita Qt6::Widgets (QColor, QStyleHints y QApplication), no solo
# Core. Va
# aparte del bucle de abajo por eso mismo: meterlo alli lo enlazaria contra Core y
# fallaria el enlazado con un error que no dice nada de colores.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_piel.cpp)
    qt_add_executable(test_piel tests/test_piel.cpp Piel.h Piel.cpp)
    # Widgets y no Gui: Piel.cpp incluye QApplication para poder instalar la paleta. El
    # banco NO la instancia —le basta QCoreApplication— asi que sigue corriendo sin
    # pantalla; lo que hace falta es que ENLACE.
    target_link_libraries(test_piel PRIVATE Qt6::Widgets)
endif()


# El retrato de la ventana en las dos pieles. Comparte los mismos fuentes que la
# aplicacion (no una copia) por el mismo motivo que PreviewDump: lo que se mira tiene que
# ser la ventana de verdad. Corre con '-platform offscreen'.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/piel_shot.cpp)
    qt_add_executable(piel_shot
        tests/piel_shot.cpp
        MainWindow.h MainWindow.cpp
        PantallaEntrada.h PantallaEntrada.cpp
        TimelineWidget.h TimelineWidget.cpp
        Piel.h Piel.cpp
        PanelDividido.h PanelDividido.cpp
        VentanaMedio.h VentanaMedio.cpp
        MapaModelo.h MapaModelo.cpp
        Marcas.h Marcas.cpp
        Ajustes.h Ajustes.cpp
        mainwindow.ui
        resources.qrc
        ${UNTRUNC_GUI_LOGICA}
    )
    target_link_libraries(piel_shot PRIVATE Qt6::Widgets)
endif()
# Cada banco se anade solo si su fichero existe: asi el arbol sigue compilando aunque
# falte uno, en vez de romper la configuracion entera de CMake por un fichero ausente.
foreach(t checkreport censusmodel extractplan mapamodelo zoom marcas)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${t}.cpp)
        qt_add_executable(test_${t} tests/test_${t}.cpp ${UNTRUNC_GUI_LOGICA})
        target_link_libraries(test_${t} PRIVATE Qt6::Core)
    else()
        message(STATUS "sin banco para ${t}: falta tests/test_${t}.cpp")
    endif()
endforeach()

# Banco de la pantalla de entrada. Necesita Widgets (es un QWidget) pero NO el motor ni la
# ventana principal: la pantalla no sabe nada de ninguno de los dos, y esa independencia es
# lo que permite probarla suelta.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_entrada.cpp)
    qt_add_executable(test_entrada
        tests/test_entrada.cpp
        PantallaEntrada.h PantallaEntrada.cpp
        Piel.h Piel.cpp
    )
    target_link_libraries(test_entrada PRIVATE Qt6::Widgets)
endif()

# Banco de la navegacion entre pantallas. Necesita la ventana ENTERA —es lo unico que puede
# comprobar que se vuelve de una pantalla a otra— asi que comparte los mismos fuentes que la
# aplicacion, igual que PreviewDump y el retrato.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_navegacion.cpp)
    qt_add_executable(test_navegacion
        tests/test_navegacion.cpp
        MainWindow.h MainWindow.cpp
        PantallaEntrada.h PantallaEntrada.cpp
        TimelineWidget.h TimelineWidget.cpp
        Piel.h Piel.cpp
        PanelDividido.h PanelDividido.cpp
        VentanaMedio.h VentanaMedio.cpp
        MapaModelo.h MapaModelo.cpp
        Marcas.h Marcas.cpp
        Ajustes.h Ajustes.cpp
        mainwindow.ui
        resources.qrc
        ${UNTRUNC_GUI_LOGICA}
    )
    target_link_libraries(test_navegacion PRIVATE Qt6::Widgets)
endif()

# Retrato de la CONSOLA (la segunda pantalla). El retrato normal solo fotografia la primera,
# asi que nada miraba nunca como se ve la de trabajo — ni si el boton de volver se distingue.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/shot_consola.cpp)
    qt_add_executable(shot_consola
        tests/shot_consola.cpp
        MainWindow.h MainWindow.cpp
        PantallaEntrada.h PantallaEntrada.cpp
        TimelineWidget.h TimelineWidget.cpp
        Piel.h Piel.cpp
        PanelDividido.h PanelDividido.cpp
        VentanaMedio.h VentanaMedio.cpp
        MapaModelo.h MapaModelo.cpp
        Marcas.h Marcas.cpp
        Ajustes.h Ajustes.cpp
        mainwindow.ui
        resources.qrc
        ${UNTRUNC_GUI_LOGICA}
    )
    target_link_libraries(shot_consola PRIVATE Qt6::Widgets)
endif()
