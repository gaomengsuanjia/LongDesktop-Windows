cmake_minimum_required(VERSION 3.25)

# Fix the SDK before project() so the VS generator selects it deterministically.
# Override with -DCMAKE_SYSTEM_VERSION=<version> if needed.
set(CMAKE_SYSTEM_VERSION "10.0.26100.0" CACHE STRING "Windows SDK version to target")

project(LongDesktop VERSION 0.1.12 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: the shipped exe must not require VC++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Minimum supported OS is Windows 10; newer APIs are resolved at runtime by
# capability probing, never by static imports.
add_compile_definitions(WINVER=0x0A00 _WIN32_WINNT=0x0A00 NOMINMAX UNICODE _UNICODE)
# Single source of truth for the version: CMake -> C++ string + .rc resource.
add_compile_definitions("LD_VERSION_STRING=\"${PROJECT_VERSION}\"")
if(MSVC)
  add_compile_options(/W4 /utf-8 /permissive-)
  enable_language(RC)
endif()

option(LD_BUILD_TESTS "Build the core unit tests" ON)
option(LD_BUILD_SPIKES "Build optional interactive diagnostic tools" OFF)

add_subdirectory(core)
add_subdirectory(shell)
add_subdirectory(hook)
add_subdirectory(ui)
add_subdirectory(app)

if(LD_BUILD_SPIKES)
  add_subdirectory(spikes)
endif()

enable_testing()
if(LD_BUILD_TESTS)
  add_test(NAME core_tests COMMAND ld_core_tests)
  add_test(NAME shortcut_workflow COMMAND ld_shortcut_tests)
endif()

message(STATUS "LongDesktop ${PROJECT_VERSION}")
message(STATUS "  SDK:        ${CMAKE_SYSTEM_VERSION}")
message(STATUS "  CRT:        ${CMAKE_MSVC_RUNTIME_LIBRARY}")
message(STATUS "  Tests:      ${LD_BUILD_TESTS}")
message(STATUS "  Spikes:     ${LD_BUILD_SPIKES}")
