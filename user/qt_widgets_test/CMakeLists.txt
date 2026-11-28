cmake_minimum_required(VERSION 3.16)
project(test_qt_widgets LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

add_library(qpillarix STATIC
    ../qpa_pillarix/qpillarixintegration.cpp
    ../qpa_pillarix/qpillarixintegration.h
    ../qpa_pillarix/pillarix_sys.h
)

target_compile_definitions(qpillarix PRIVATE QT_STATICPLUGIN)
target_include_directories(qpillarix PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../qpa_pillarix
    ${CMAKE_CURRENT_SOURCE_DIR}/../de
)
target_link_libraries(qpillarix PUBLIC
    Qt6::Core
    Qt6::CorePrivate
    Qt6::Gui
    Qt6::GuiPrivate
)

qt_add_executable(test_qt_widgets
    ../test_qt_widgets.cpp
)

target_link_libraries(test_qt_widgets PRIVATE
    qpillarix
    Qt6::Widgets
)
target_compile_options(test_qt_widgets PRIVATE -Os)
target_link_options(test_qt_widgets PRIVATE -static -pthread -Wl,--gc-sections -s)
