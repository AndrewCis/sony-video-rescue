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
)
target_sources(UntruncGui PRIVATE ${UNTRUNC_GUI_LOGICA})
target_sources(PreviewDump PRIVATE ${UNTRUNC_GUI_LOGICA})

# El banco de las tres piezas juntas, contra datos REALES del repo. Necesita saber donde
# esta el repo para encontrarlos, y se lo decimos en tiempo de compilacion en vez de
# buscarlo a tientas desde el directorio de trabajo.
qt_add_executable(test_piezas tests/test_piezas.cpp ${UNTRUNC_GUI_LOGICA})
target_link_libraries(test_piezas PRIVATE Qt6::Core)
target_compile_definitions(test_piezas PRIVATE REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")

# Cada banco se anade solo si su fichero existe: asi el arbol sigue compilando aunque
# falte uno, en vez de romper la configuracion entera de CMake por un fichero ausente.
foreach(t checkreport censusmodel extractplan)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${t}.cpp)
        qt_add_executable(test_${t} tests/test_${t}.cpp ${UNTRUNC_GUI_LOGICA})
        target_link_libraries(test_${t} PRIVATE Qt6::Core)
    else()
        message(STATUS "sin banco para ${t}: falta tests/test_${t}.cpp")
    endif()
endforeach()
