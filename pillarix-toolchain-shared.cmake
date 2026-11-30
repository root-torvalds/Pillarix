set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(PILLARIX_MUSL_PREFIX "/opt/pillarix-musl" CACHE PATH "Path to x86_64-linux-musl toolchain")

set(CMAKE_C_COMPILER   "${PILLARIX_MUSL_PREFIX}/bin/x86_64-linux-musl-gcc")
set(CMAKE_CXX_COMPILER "${PILLARIX_MUSL_PREFIX}/bin/x86_64-linux-musl-g++")
set(CMAKE_AR           "${PILLARIX_MUSL_PREFIX}/bin/x86_64-linux-musl-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB       "${PILLARIX_MUSL_PREFIX}/bin/x86_64-linux-musl-ranlib" CACHE FILEPATH "")
set(CMAKE_STRIP        "${PILLARIX_MUSL_PREFIX}/bin/x86_64-linux-musl-strip" CACHE FILEPATH "")

set(CMAKE_FIND_ROOT_PATH "${PILLARIX_MUSL_PREFIX}/x86_64-linux-musl")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Динамическая сборка (.so) с PT_INTERP=/lib/ld-musl-x86_64.so.1 и RPATH=/lib
set(CMAKE_C_FLAGS_INIT   "-O2 -fPIC -pthread")
set(CMAKE_CXX_FLAGS_INIT "-O2 -fPIC -pthread")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-pthread -Wl,-rpath,/lib -Wl,--dynamic-linker,/lib/ld-musl-x86_64.so.1")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-pthread -Wl,-rpath,/lib")
