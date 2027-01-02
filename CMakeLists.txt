# SPDX-License-Identifier: GPL-2.0-only

cmake_minimum_required(VERSION 3.21)

# The version is only in project.toml
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS project.toml)
file(STRINGS project.toml VERSION_LINE REGEX "^version = ")
if(NOT VERSION_LINE MATCHES "^version = \"([0-9]+\\.[0-9]+\\.[0-9]+)\"$")
    message(FATAL_ERROR "No version in project.toml")
endif()
project(camera-view VERSION "${CMAKE_MATCH_1}" LANGUAGES C)

find_package(PkgConfig REQUIRED)
pkg_check_modules(DRM REQUIRED IMPORTED_TARGET libdrm)
find_package(Threads REQUIRED)

# The language standard comes from project.toml, through CMakePresets.json
add_executable(camera-view
    src/main.c
    src/area.c
    src/board.c
    src/buffer.c
    src/camera.c
    src/converter.c
    src/display.c
    src/exposure.c
    src/file.c
    src/focus.c
    src/font.c
    src/frame.c
    src/layout.c
    src/live.c
    src/media.c
    src/message.c
    src/options.c
    src/panel.c
    src/processing.c
    src/sensor.c
    src/session.c
    src/statistics.c
    src/timing.c
    src/vhs.c
    src/cpu/convert.c
    src/cpu/cpu.c
    src/cpu/mosaic.c
)
target_compile_options(camera-view PRIVATE -Wall -Wextra)
target_include_directories(camera-view PRIVATE src)
target_link_libraries(camera-view PRIVATE PkgConfig::DRM Threads::Threads m)
set_source_files_properties(src/main.c PROPERTIES
    COMPILE_DEFINITIONS "VERSION=\"${PROJECT_VERSION}\""
)

# These run for every pixel: optimize them in the debug build too
set_source_files_properties(src/cpu/convert.c PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(src/vhs.c PROPERTIES COMPILE_OPTIONS "-O3")

# Nothing else needs the library of TI
option(VPAC "Conversion with the hardware ISP of the AM67A" ON)
if(VPAC)
    include(cmake/vpac.cmake)
endif()

# For the package
include(GNUInstallDirs)
install(TARGETS camera-view)
