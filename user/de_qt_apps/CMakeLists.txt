cmake_minimum_required(VERSION 3.16)
project(de_qt_apps LANGUAGES CXX)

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

qt_add_executable(de_qt_apps
    ../de_qt_apps.cpp
)

target_link_libraries(de_qt_apps PRIVATE
    qpillarix
    Qt6::Widgets
)
target_compile_options(de_qt_apps PRIVATE -Os)
option(PILLARIX_SHARED "Link dynamically against Qt6 .so and ld-musl" OFF)
if(PILLARIX_SHARED)
    target_link_options(de_qt_apps PRIVATE -pthread -Wl,--gc-sections -Wl,-rpath,/lib -Wl,--dynamic-linker,/lib/ld-musl-x86_64.so.1 -s)
else()
    target_link_options(de_qt_apps PRIVATE -static -pthread -Wl,--gc-sections -s)
endif()
