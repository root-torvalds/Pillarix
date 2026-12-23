cmake_minimum_required(VERSION 3.16)
project(px_compositor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

add_library(qpillarix_fb STATIC
    ../qpa_pillarix_fb/qpillarixfb.cpp
    ../qpa_pillarix_fb/qpillarixfb.h
    ../qpa_pillarix/pillarix_sys.h
)

target_compile_definitions(qpillarix_fb PRIVATE QT_STATICPLUGIN)
target_include_directories(qpillarix_fb PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../qpa_pillarix_fb
    ${CMAKE_CURRENT_SOURCE_DIR}/../qpa_pillarix
    ${CMAKE_CURRENT_SOURCE_DIR}/../proto
)
target_link_libraries(qpillarix_fb PUBLIC
    Qt6::Core
    Qt6::CorePrivate
    Qt6::Gui
    Qt6::GuiPrivate
)

qt_add_executable(px_compositor
    main.cpp
    compositor_server.cpp
    compositor_server.h
    compositor_view.cpp
    compositor_view.h
    theme.h
)

target_include_directories(px_compositor PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../proto
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)
target_link_libraries(px_compositor PRIVATE
    qpillarix_fb
    Qt6::Widgets
)
target_compile_options(px_compositor PRIVATE -Os -Wall -Wextra)

option(PILLARIX_SHARED "Link dynamically against Qt6 .so and ld-musl" OFF)
if(PILLARIX_SHARED)
    target_link_options(px_compositor PRIVATE -pthread -Wl,--gc-sections -Wl,-rpath,/lib -Wl,--dynamic-linker,/lib/ld-musl-x86_64.so.1 -s)
else()
    target_link_options(px_compositor PRIVATE -static -pthread -Wl,--gc-sections -s)
endif()
