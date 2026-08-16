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
