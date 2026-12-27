cmake_minimum_required(VERSION 3.24)
project(speed_lines_spike LANGUAGES CXX)

# Configure with -DCMAKE_PREFIX_PATH=<OpenUSD 26.11 install>.
find_package(OpenGL)
find_package(pxr CONFIG REQUIRED)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(../.. renderer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(speedlines speedlines.cpp)
target_link_libraries(speedlines PRIVATE ulr_core usd usdGeom usdRender usdSkel pxOsd hio)
set_target_properties(speedlines PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
