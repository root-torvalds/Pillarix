cmake_minimum_required(VERSION 3.16)
project(px_shell LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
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
    ${CMAKE_CURRENT_SOURCE_DIR}/../proto
)
target_link_libraries(qpillarix PUBLIC
    Qt6::Core
    Qt6::CorePrivate
    Qt6::Gui
    Qt6::GuiPrivate
)

qt_add_executable(pillarix_shell
    main.cpp
    app_catalog.cpp
    app_catalog.h
    desktop_window.cpp
    desktop_window.h
    taskbar_window.cpp
    taskbar_window.h
    start_menu_window.cpp
    start_menu_window.h
    login_window.cpp
    login_window.h
    shell_theme.h
)

target_include_directories(pillarix_shell PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../proto
    ${CMAKE_CURRENT_SOURCE_DIR}/../qpa_pillarix
)
target_link_libraries(pillarix_shell PRIVATE
    qpillarix
    Qt6::Widgets
)
target_compile_options(pillarix_shell PRIVATE -Os -Wall -Wextra)

option(PILLARIX_SHARED "Link dynamically against Qt6 .so and ld-musl" OFF)
if(PILLARIX_SHARED)
    target_link_options(pillarix_shell PRIVATE -pthread -Wl,--gc-sections -Wl,-rpath,/lib -Wl,--dynamic-linker,/lib/ld-musl-x86_64.so.1 -s)
else()
    target_link_options(pillarix_shell PRIVATE -static -pthread -Wl,--gc-sections -s)
endif()
