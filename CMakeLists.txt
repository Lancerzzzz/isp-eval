cmake_minimum_required(VERSION 3.16)
project(isp_eval VERSION 0.1.0 LANGUAGES C)

#
# isp-eval - lightweight file-based ISP A/B evaluation suite
#
# Top-level build file (owned by W1). Streams W2-W10 must NOT edit this file:
# create your own directory's CMakeLists.txt from the list below and it will
# be picked up automatically.
#

include(CTest)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# MinGW runtime is linked statically so test/report binaries have no extra
# DLL runtime dependency.
if(MINGW)
    add_link_options(-static)
endif()

# W1-owned helper available to every subdirectory.
function(isp_eval_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Frozen stream directory layout. Only directories that already contain a
# CMakeLists.txt are added, so unfinished streams do not break the build.
set(ISP_EVAL_SUBDIRS
    src/core
    src/io
    src/3dnr
    src/hdrwdr
    src/alsc
    src/ccm
    src/demosaic
    src/report
    src/cli
    tools/synth
    tests/contract
    tests/cli
    tests/io
    tests/3dnr
    tests/hdrwdr
    tests/alsc
    tests/ccm
    tests/demosaic
    tests/report
    tests/synth
    tests/qa
)

foreach(sub IN LISTS ISP_EVAL_SUBDIRS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${sub}/CMakeLists.txt")
        if(NOT BUILD_TESTING AND sub MATCHES "^tests/")
            continue()
        endif()
        add_subdirectory("${sub}")
    endif()
endforeach()
