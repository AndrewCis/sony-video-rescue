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
