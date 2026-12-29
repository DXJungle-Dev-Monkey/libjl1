# libjl1 -- official standalone modem library for JungleLink JL1.
# One protocol. Any radio. Any platform.
# Open-source digital radio messaging by DX Jungle (https://dxjungle.nl).
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(libjl1 VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(JL1_BUILD_SHARED "Build shared library" ON)
option(JL1_BUILD_STATIC "Build static library" ON)
option(JL1_BUILD_EXAMPLES "Build example programs" ON)
option(JL1_BUILD_TESTS "Build tests" ON)

# WebAssembly preparation: with the Emscripten toolchain
# (emcmake cmake ..) the library builds as a static archive; examples
# and tests are skipped unless explicitly requested. Native builds are
# unaffected.
if(EMSCRIPTEN)
  set(JL1_BUILD_SHARED OFF)
  if(NOT DEFINED JL1_BUILD_EXAMPLES_SET)
    set(JL1_BUILD_EXAMPLES OFF)
  endif()
  if(NOT DEFINED JL1_BUILD_TESTS_SET)
    set(JL1_BUILD_TESTS OFF)
  endif()
  message(STATUS "libjl1: Emscripten/WASM build (static library)")
endif()

set(JL1_SOURCES
  src/jl1.c
  src/modem.c
  src/protocol.c
  src/crypto.c
)

if(MSVC)
  add_compile_options(/W4)
else()
  add_compile_options(-Wall -Wextra)
endif()

set(JL1_TARGETS "")
if(JL1_BUILD_STATIC)
  add_library(jl1_static STATIC ${JL1_SOURCES})
  set_target_properties(jl1_static PROPERTIES OUTPUT_NAME jl1)
  list(APPEND JL1_TARGETS jl1_static)
endif()
if(JL1_BUILD_SHARED)
  add_library(jl1_shared SHARED ${JL1_SOURCES})
  set_target_properties(jl1_shared PROPERTIES
    OUTPUT_NAME jl1
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
  list(APPEND JL1_TARGETS jl1_shared)
endif()
if(NOT JL1_TARGETS)
  message(FATAL_ERROR "Enable JL1_BUILD_STATIC and/or JL1_BUILD_SHARED")
endif()

foreach(target ${JL1_TARGETS})
  target_include_directories(${target} PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
  if(NOT MSVC)
    target_link_libraries(${target} PUBLIC m)
  endif()
  if(WIN32)
    target_link_libraries(${target} PUBLIC bcrypt)
  endif()
endforeach()

# Primary target for examples/tests: prefer static for self-contained
# example binaries.
if(TARGET jl1_static)
  set(JL1_PRIMARY jl1_static)
else()
  set(JL1_PRIMARY jl1_shared)
endif()
add_library(jl1 ALIAS ${JL1_PRIMARY})

if(JL1_BUILD_EXAMPLES)
  foreach(example jl1-encode jl1-decode jl1-monitor jl1-integration-example jl1-streaming-example)
    string(REPLACE "-" "_" source ${example})
    if(example STREQUAL "jl1-integration-example")
      set(source integration_example)
    endif()
    if(example STREQUAL "jl1-streaming-example")
      set(source streaming_example)
    endif()
    add_executable(${example} examples/${source}.c)
    target_link_libraries(${example} PRIVATE jl1)
  endforeach()
endif()

if(JL1_BUILD_TESTS)
  enable_testing()
  add_executable(test_libjl1 tests/test_libjl1.c)
  target_link_libraries(test_libjl1 PRIVATE jl1)
  add_test(NAME libjl1_unit COMMAND test_libjl1)

  add_executable(test_streaming tests/test_streaming.c)
  target_link_libraries(test_streaming PRIVATE jl1)
  add_test(NAME libjl1_streaming COMMAND test_streaming)

  add_executable(jl1-measure tests/measure.c)
  target_link_libraries(jl1-measure PRIVATE jl1)
endif()

include(GNUInstallDirs)
install(TARGETS ${JL1_TARGETS}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
if(JL1_BUILD_EXAMPLES)
  install(TARGETS jl1-encode jl1-decode jl1-monitor
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

configure_file(cmake/libjl1.pc.in
  ${CMAKE_CURRENT_BINARY_DIR}/libjl1.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libjl1.pc
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
