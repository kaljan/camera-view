# SPDX-License-Identifier: GPL-2.0-only
#
# Tests of the modules that need no hardware, for the computer:
#   cmake -S tests -B build/tests && cmake --build build/tests
#   ctest --test-dir build/tests --output-on-failure

cmake_minimum_required(VERSION 3.21)
project(camera-view-tests LANGUAGES C)
enable_testing()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(SOURCES "${CMAKE_SOURCE_DIR}/../src")
set(LIBRAWCAM "${CMAKE_SOURCE_DIR}/../../librawcam" CACHE PATH
    "Sources of librawcam; only its header is used")

add_compile_options(-Wall -Wextra -g -O1 -fsanitize=address,undefined
    -fno-sanitize-recover=all)
add_link_options(-fsanitize=address,undefined)

# add_module_test(NAME modules...): test-NAME.c with these modules of src/
function(add_module_test name)
    list(TRANSFORM ARGN PREPEND "${SOURCES}/")
    add_executable(test-${name} test-${name}.c ${ARGN})
    target_include_directories(test-${name} PRIVATE "${SOURCES}"
        "${LIBRAWCAM}/include")
    target_link_libraries(test-${name} PRIVATE m)
    add_test(NAME ${name} COMMAND test-${name})
endfunction()

add_module_test(area area.c)
add_module_test(file file.c)
add_module_test(layout layout.c message.c)
add_module_test(options options.c message.c)
