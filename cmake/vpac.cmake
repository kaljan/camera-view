# SPDX-License-Identifier: GPL-2.0-only
# The conversion with the hardware ISP, on the vision_apps library of TI

# Until the SDK has ti-vision-apps: its unpacked packages (ti-vision-apps,
# ti-vision-apps-dev and libti-rpmsg-char0), see fetch-deps.sh
list(APPEND CMAKE_FIND_ROOT_PATH "${CMAKE_SOURCE_DIR}/deps")

find_library(TIVISION_APPS tivision_apps REQUIRED)
find_path(PROCESSOR_SDK processor_sdk/tiovx/include/TI/tivx.h REQUIRED)
get_filename_component(TIVISION_APPS_DIR "${TIVISION_APPS}" DIRECTORY)
set(PROCESSOR_SDK "${PROCESSOR_SDK}/processor_sdk")

target_sources(camera-view PRIVATE
    src/vpac/isp.c
    src/vpac/mosaic.c
    src/vpac/vision.c
)
target_compile_definitions(camera-view PRIVATE WITH_VPAC)

# The headers of TI depend on the processor and on the version of its VPAC
set_source_files_properties(src/vpac/isp.c
    src/vpac/mosaic.c src/vpac/vision.c PROPERTIES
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
target_link_libraries(camera-view PRIVATE ${TIVISION_APPS})
target_link_options(camera-view PRIVATE "LINKER:-rpath-link,${TIVISION_APPS_DIR}")
