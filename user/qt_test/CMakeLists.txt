cmake_minimum_required(VERSION 3.16)
project(test_qt_core LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core)

qt_add_executable(test_qt_core
    ../test_qt_core.cpp
)

target_link_libraries(test_qt_core PRIVATE Qt6::Core)
target_link_options(test_qt_core PRIVATE -static -pthread -Wl,--gc-sections -s)
