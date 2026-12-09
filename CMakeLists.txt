cmake_minimum_required(VERSION 3.20)
project(quickvm LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MsQuic comes from vcpkg (see vcpkg.json).
find_package(msquic CONFIG REQUIRED)

if(MSVC)
    add_compile_options(/W4 /permissive-)
    # Keep <windows.h> small and stop it defining min/max macros.
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

# ---- The main program --------------------------------------------------------
add_executable(quickvm
    src/main.cpp
    src/quic_common.cpp
    src/server.cpp
    src/client.cpp
)
target_include_directories(quickvm PRIVATE src)
target_link_libraries(quickvm PRIVATE msquic)
