# SPDX-License-Identifier: MIT
#
# hdslave Zilla, a vintage-style vocoder effect for sp16plugins (SPEC 0.2).
#
#   Desktop:  cmake -S . -B build && cmake --build build
#   The unit: cmake -S . -B build-unit -DCMAKE_TOOLCHAIN_FILE=cmake/sp16plugins-unit.cmake && cmake --build build-unit
cmake_minimum_required(VERSION 3.16)
project(Syllable VERSION 0.4.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(cmake/sp16plugins.cmake)

# The file name is part of what a project may store (SPEC 1). Keep Syllable.clap.
sp16plugins_add_plugin(Syllable
  src/entry.cpp
  src/plugin_base.cpp
  src/canvas.cpp
  src/vocoder.cpp
  src/future.cpp
  src/robo.cpp
  src/vocalist.cpp
  src/vocoder_screen.cpp
  src/panel_art.cpp
  src/panel_play.cpp
  src/presets.cpp)
if(APPLE)
  set_target_properties(Syllable PROPERTIES MACOSX_BUNDLE_BUNDLE_NAME Zilla)
endif()

# The DSP must not contract multiplies into fused adds: that would move the last bit between builds and tools.
set_source_files_properties(src/vocoder.cpp src/future.cpp src/robo.cpp src/vocalist.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(Syllable PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(UNIX)
  add_executable(syllable-plugin-test tests/plugin_test.cpp)
  target_include_directories(syllable-plugin-test PRIVATE src "${CLAP_INCLUDE_DIR}" "${SP16PLUGINS_INCLUDE_DIR}")
  target_link_libraries(syllable-plugin-test PRIVATE ${CMAKE_DL_LIBS})
  target_compile_features(syllable-plugin-test PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(syllable-plugin-test PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  if(SP16PLUGINS_UNIT)
    target_compile_definitions(syllable-plugin-test PRIVATE SP16PLUGINS_UNIT=1)
  endif()
  add_dependencies(syllable-plugin-test Syllable)
  enable_testing()
  add_test(NAME plugin COMMAND syllable-plugin-test $<TARGET_FILE:Syllable> ${CMAKE_CURRENT_BINARY_DIR})

  # A tiny host for the QEMU instruction-count plugin (tools/ in the README); not part of ctest.
  add_executable(syllable-bench tests/bench.cpp)
  target_include_directories(syllable-bench PRIVATE "${CLAP_INCLUDE_DIR}")
  target_link_libraries(syllable-bench PRIVATE ${CMAKE_DL_LIBS})
  target_compile_features(syllable-bench PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(syllable-bench PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(syllable-bench PRIVATE -fno-ipa-icf)
  endif()
  # A fixed load address, so the QEMU plugin can find the marker symbols by their file addresses.
  if(UNIX AND NOT APPLE)
    target_link_options(syllable-bench PRIVATE -no-pie)
  endif()
endif()

# ctest can also run the conformance kit's checker on the plug-in when you tell CMake where it is:
#   cmake -S . -B build -DSP16PLUGINS_CHECK=/path/to/sp16plugins-check
set(SP16PLUGINS_CHECK "" CACHE FILEPATH "The conformance kit's sp16plugins-check, to run it with ctest")
if(SP16PLUGINS_CHECK)
  enable_testing()
  if(APPLE)
    set(_clap "$<TARGET_BUNDLE_DIR:Syllable>")
  else()
    set(_clap "$<TARGET_FILE:Syllable>")
  endif()
  add_test(NAME sp16plugins-check COMMAND ${SP16PLUGINS_CHECK} -j 3 ${_clap})
endif()
