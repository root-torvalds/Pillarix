cmake_minimum_required(VERSION 3.16)
project(de_files LANGUAGES CXX)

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

qt_add_executable(de_files
    main.cpp
    px_fs.cpp
    px_fs.h
    dolphin_pane.cpp
    dolphin_pane.h
    dolphin_window.cpp
    dolphin_window.h
)

target_include_directories(de_files PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../qpa_pillarix
    ${CMAKE_CURRENT_SOURCE_DIR}/../de
)
target_link_libraries(de_files PRIVATE
    qpillarix
    Qt6::Widgets
)
target_compile_options(de_files PRIVATE -Os -Wall -Wextra)
option(PILLARIX_SHARED "Link dynamically against Qt6 .so and ld-musl" OFF)
if(PILLARIX_SHARED)
    target_link_options(de_files PRIVATE -pthread -Wl,--gc-sections -Wl,-rpath,/lib -Wl,--dynamic-linker,/lib/ld-musl-x86_64.so.1 -s)
else()
    target_link_options(de_files PRIVATE -static -pthread -Wl,--gc-sections -s)
endif()
