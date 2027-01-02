cmake_minimum_required(VERSION 3.24)
project(painted_fur_spike LANGUAGES CXX)

# Configure with -DCMAKE_PREFIX_PATH=<OpenUSD 26.11 install>.
find_package(OpenGL)
find_package(pxr CONFIG REQUIRED)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(../.. renderer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# The animal is that of the spike with fur as lines.
add_executable(painted_fur painted_fur.cpp ../fur/groom.cpp)
target_include_directories(painted_fur PRIVATE ../fur)
target_link_libraries(painted_fur PRIVATE usdcc_npr_core usd usdGeom usdShade hio)
set_target_properties(painted_fur PROPERTIES BUILD_RPATH "${USDCC_NPR_PXR_ROOT}/lib")
