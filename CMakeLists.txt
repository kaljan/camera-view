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

# Until the SDK has ti-vision-apps: its unpacked packages (ti-vision-apps,
# ti-vision-apps-dev and libti-rpmsg-char0), see fetch-deps.sh
list(APPEND CMAKE_FIND_ROOT_PATH "${CMAKE_SOURCE_DIR}/deps")

find_library(TIVISION_APPS tivision_apps REQUIRED)
find_path(PROCESSOR_SDK processor_sdk/tiovx/include/TI/tivx.h REQUIRED)
get_filename_component(TIVISION_APPS_DIR "${TIVISION_APPS}" DIRECTORY)
set(PROCESSOR_SDK "${PROCESSOR_SDK}/processor_sdk")

# The language standard comes from project.toml, through CMakePresets.json
add_executable(camera-view
    src/main.c
    src/board.c
    src/camera.c
    src/convert.c
    src/display.c
    src/exposure.c
    src/focus.c
    src/font.c
    src/frame.c
    src/isp.c
    src/live.c
    src/media.c
    src/mosaic.c
    src/options.c
    src/panel.c
    src/processing.c
    src/sensor.c
    src/statistics.c
    src/vhs.c
    src/vision.c
)
target_compile_options(camera-view PRIVATE -Wall -Wextra)
set_source_files_properties(src/main.c PROPERTIES
    COMPILE_DEFINITIONS "VERSION=\"${PROJECT_VERSION}\""
)

# The headers of TI depend on the processor and on the version of its VPAC
set_source_files_properties(src/isp.c src/mosaic.c src/vision.c PROPERTIES
    COMPILE_DEFINITIONS "SOC_J722S;VPAC3L"
)
target_include_directories(camera-view SYSTEM PRIVATE
    ${PROCESSOR_SDK}/app_utils
    ${PROCESSOR_SDK}/vision_apps
    ${PROCESSOR_SDK}/imaging
    ${PROCESSOR_SDK}/imaging/algos/ae/include
    ${PROCESSOR_SDK}/imaging/algos/awb/include
    ${PROCESSOR_SDK}/imaging/algos/dcc/include
    ${PROCESSOR_SDK}/imaging/itt_server_remote/include
    ${PROCESSOR_SDK}/imaging/kernels/include
    ${PROCESSOR_SDK}/imaging/sensor_drv/include
    ${PROCESSOR_SDK}/imaging/ti_2a_wrapper/include
    ${PROCESSOR_SDK}/tiovx/include
    ${PROCESSOR_SDK}/tiovx/kernels/include
    ${PROCESSOR_SDK}/tiovx/utils/include
    ${PROCESSOR_SDK}/video_io/kernels/include
)
target_link_libraries(camera-view PRIVATE PkgConfig::DRM ${TIVISION_APPS}
    Threads::Threads m)
target_link_options(camera-view PRIVATE "LINKER:-rpath-link,${TIVISION_APPS_DIR}")

# These run for every pixel: optimize them in the debug build too
set_source_files_properties(src/convert.c PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(src/vhs.c PROPERTIES COMPILE_OPTIONS "-O3")

# For the package
include(GNUInstallDirs)
install(TARGETS camera-view)
