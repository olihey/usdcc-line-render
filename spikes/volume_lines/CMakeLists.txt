cmake_minimum_required(VERSION 3.24)
project(volume_lines_spike LANGUAGES CXX)

# Configure with -DCMAKE_PREFIX_PATH=<OpenUSD 26.11 install>. One that was built with OpenVDB can draw files, too.
find_package(OpenGL)
find_package(pxr CONFIG REQUIRED)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(../.. renderer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(volume_lines main.cpp plume.cpp lines.cpp)
target_link_libraries(volume_lines PRIVATE usdcc_npr_core hio work)
if(TARGET hioOpenVDB)
    target_sources(volume_lines PRIVATE ../../src/hydra/vdb.cpp)
    target_link_libraries(volume_lines PRIVATE hioOpenVDB)
    target_compile_definitions(volume_lines PRIVATE WITH_OPENVDB)
endif()
set_target_properties(volume_lines PROPERTIES BUILD_RPATH "${USDCC_NPR_PXR_ROOT}/lib")
