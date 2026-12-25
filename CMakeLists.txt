# SPDX-License-Identifier: MIT
#
# hdslave Zilla, a vintage-style vocoder effect for sp16plugins (SPEC 0.2).
#
#   Desktop:  cmake -S . -B build && cmake --build build
#   The unit: cmake -S . -B build-unit -DCMAKE_TOOLCHAIN_FILE=cmake/sp16plugins-unit.cmake && cmake --build build-unit
#   Its ZIP:  cmake --build build-unit --target sp16-zip
cmake_minimum_required(VERSION 3.16)
project(Zilla VERSION 0.4.6 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(cmake/sp16plugins.cmake)

# The file name is part of what a project may store (SPEC 1.5): keep it in every release. 0.4.6 took the public name; the
# file was Syllable.clap before. The plug-in's id did not change.
sp16plugins_add_plugin(Zilla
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
  src/art.cpp
  src/presets.cpp)

# The rendered artwork goes in as one block of data.
set(_art "${CMAKE_CURRENT_SOURCE_DIR}/art/panel.bin")
set_source_files_properties(src/art.cpp PROPERTIES OBJECT_DEPENDS "${_art}" COMPILE_DEFINITIONS "ZILLA_ART=\"${_art}\"")

if(SP16PLUGINS_UNIT)
  # Leave the full symbol table out of the release: clap_entry is in the dynamic one.
  target_link_options(Zilla PRIVATE "LINKER:--strip-all")
  # The release ZIP (SPEC 2.5), named after the file and this project's version. The guide refers to voicing.md.
  set(_docs "${CMAKE_CURRENT_BINARY_DIR}/Zilla-docs")
  add_custom_target(sp16-zip
    COMMAND "${CMAKE_COMMAND}" -E remove_directory "${_docs}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/release-docs" "${_docs}"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/docs/voicing.md" "${_docs}"
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/package.sh" "$<TARGET_FILE:Zilla>" "${_docs}"
            "${CMAKE_CURRENT_BINARY_DIR}/Zilla-${PROJECT_VERSION}-SP-16.zip"
    VERBATIM)
  add_dependencies(sp16-zip Zilla)
endif()

# The DSP must not contract multiplies into fused adds: that would move the last bit between builds and tools.
set_source_files_properties(src/vocoder.cpp src/future.cpp src/robo.cpp src/vocalist.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(Zilla PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(UNIX)
  add_executable(zilla-plugin-test tests/plugin_test.cpp)
  target_include_directories(zilla-plugin-test PRIVATE src "${CLAP_INCLUDE_DIR}" "${SP16PLUGINS_INCLUDE_DIR}")
  find_package(Threads REQUIRED)
  target_link_libraries(zilla-plugin-test PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
  target_compile_features(zilla-plugin-test PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(zilla-plugin-test PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  target_compile_definitions(zilla-plugin-test PRIVATE ZILLA_VERSION="${PROJECT_VERSION}")
  if(SP16PLUGINS_UNIT)
    target_compile_definitions(zilla-plugin-test PRIVATE SP16PLUGINS_UNIT=1)
  endif()
  add_dependencies(zilla-plugin-test Zilla)
  enable_testing()
  add_test(NAME plugin COMMAND zilla-plugin-test $<TARGET_FILE:Zilla> ${CMAKE_CURRENT_BINARY_DIR})

  # A tiny host for the QEMU instruction-count plugin (tools/ in the README); not part of ctest.
  add_executable(zilla-bench tests/bench.cpp)
  target_include_directories(zilla-bench PRIVATE "${CLAP_INCLUDE_DIR}")
  target_link_libraries(zilla-bench PRIVATE ${CMAKE_DL_LIBS})
  target_compile_features(zilla-bench PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(zilla-bench PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(zilla-bench PRIVATE -fno-ipa-icf)
  endif()
  # A fixed load address, so the QEMU plugin can find the marker symbols by their file addresses.
  if(UNIX AND NOT APPLE)
    target_link_options(zilla-bench PRIVATE -no-pie)
  endif()
endif()

# ctest can also run the conformance kit's checker on the plug-in when you tell CMake where it is:
#   cmake -S . -B build -DSP16PLUGINS_CHECK=/path/to/sp16plugins-check
set(SP16PLUGINS_CHECK "" CACHE FILEPATH "The conformance kit's sp16plugins-check, to run it with ctest")
if(SP16PLUGINS_CHECK)
  enable_testing()
  if(APPLE)
    set(_clap "$<TARGET_BUNDLE_DIR:Zilla>")
  else()
    set(_clap "$<TARGET_FILE:Zilla>")
  endif()
  add_test(NAME sp16plugins-check COMMAND ${SP16PLUGINS_CHECK} -j 3 ${_clap})
endif()
