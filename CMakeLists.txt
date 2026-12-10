cmake_minimum_required(VERSION 3.20)
project(quickvm LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(QUICKVM_BUILD_TESTS "Build the unit tests (needs doctest)" ON)

# MsQuic comes from vcpkg (see vcpkg.json).
find_package(msquic CONFIG REQUIRED)

if(MSVC)
    add_compile_options(/W4 /permissive-)
    # Keep <windows.h> small and stop it defining min/max macros.
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

# ---- Platform-neutral logic (no MsQuic, no OS input APIs) -----------------------
# Shared by the program and the unit tests.
add_library(quickvm_core STATIC
    src/protocol.cpp
    src/session.cpp
    src/controller.cpp
    src/sha256.cpp
    src/input/keymap.cpp
)
target_include_directories(quickvm_core PUBLIC src)

# ---- The main program --------------------------------------------------------
add_executable(quickvm
    src/main.cpp
    src/app.cpp
    src/quic_common.cpp
    src/server.cpp
    src/client.cpp
    src/bench/bench.cpp
)
target_link_libraries(quickvm PRIVATE quickvm_core msquic)

if(WIN32)
    # Input injection with SendInput.
    target_sources(quickvm PRIVATE src/input/inject_win.cpp)
    target_link_libraries(quickvm PRIVATE user32)
elseif(APPLE)
    # Input capture with a CGEventTap.
    target_sources(quickvm PRIVATE src/input/capture_mac.cpp)
    target_link_libraries(quickvm PRIVATE "-framework ApplicationServices" "-framework CoreFoundation")
endif()

# ---- Unit tests ----------------------------------------------------------------
if(QUICKVM_BUILD_TESTS)
    find_package(doctest CONFIG REQUIRED)
    enable_testing()
    add_executable(quickvm_tests tests/test_main.cpp)
    target_link_libraries(quickvm_tests PRIVATE quickvm_core doctest::doctest)
    add_test(NAME unit COMMAND quickvm_tests)
endif()
