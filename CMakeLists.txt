cmake_minimum_required(VERSION 3.24)

project(usdcc_line_render VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(MSVC)
    # Sources are UTF-8. windows.h's min and max would replace std's.
    add_compile_options(/utf-8 /bigobj /permissive- /Zc:__cplusplus)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
endif()

# Linux shares every library's symbols among a process's libraries unless they are hidden, and
# another plugin's of the same name would stand in for ours. Windows exports nothing unasked.
if(UNIX AND NOT APPLE)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
    # OpenUSD's headers include <ext/hash_set>, which warns without what OpenUSD's own build defines.
    add_compile_definitions(_GLIBCXX_PERMIT_BACKWARD_HASH)
endif()

# The OpenUSD install to build against: the folder that holds pxrConfig.cmake.
if(DEFINED ENV{HOME})
    set(_ulr_home "$ENV{HOME}")
else()
    file(TO_CMAKE_PATH "$ENV{USERPROFILE}" _ulr_home)
endif()
set(ULR_PXR_ROOT "${_ulr_home}/deps/usd-26.11" CACHE PATH "OpenUSD install to build against")
file(TO_CMAKE_PATH "${ULR_PXR_ROOT}" ULR_PXR_ROOT)
# USD's own dependencies (oneTBB, Embree, MaterialX, ...) are installed beside it.
list(PREPEND CMAKE_PREFIX_PATH "${ULR_PXR_ROOT}")
# OpenUSD's imaging targets (garch, used by the UsdImagingGL test) link OpenGL::GL.
find_package(OpenGL)
find_package(pxr CONFIG REQUIRED PATHS "${ULR_PXR_ROOT}" NO_DEFAULT_PATH)
if(PXR_VERSION LESS 2611)
    message(FATAL_ERROR "usdcc-line-render needs OpenUSD 26.11 or later, found ${PXR_VERSION}")
endif()
message(STATUS "usdcc-line-render: OpenUSD ${PXR_VERSION} from ${ULR_PXR_ROOT}")

find_path(ULR_EMBREE_INCLUDE embree4/rtcore.h HINTS "${ULR_PXR_ROOT}/include" REQUIRED)
find_library(ULR_EMBREE_LIBRARY embree4 HINTS "${ULR_PXR_ROOT}/lib" REQUIRED)
message(STATUS "usdcc-line-render: Embree from ${ULR_EMBREE_LIBRARY}")

include(CTest)

# Plugins are laid out as USD expects, in the build tree and in the install tree alike:
#   <plugin dir>/hdUlr.dylib
#   <plugin dir>/hdUlr/resources/plugInfo.json
# so PXR_PLUGINPATH_NAME=<plugin dir> finds the delegate without installing.
set(ULR_PLUGIN_DIR "${CMAKE_BINARY_DIR}/plugin/usd")

add_subdirectory(src)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
