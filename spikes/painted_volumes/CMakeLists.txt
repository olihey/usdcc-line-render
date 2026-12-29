cmake_minimum_required(VERSION 3.24)
project(painted_volumes_spike LANGUAGES CXX)

# Configure with -DCMAKE_PREFIX_PATH=<OpenUSD 26.11 install>, one that was built with OpenVDB.
find_package(OpenGL)
find_package(pxr CONFIG REQUIRED)
if(NOT TARGET hioOpenVDB)
    message(FATAL_ERROR "This OpenUSD has no hioOpenVDB: it was built without --openvdb")
endif()
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(../.. renderer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_library(ways STATIC ways.cpp grid.cpp tone.cpp shapes.cpp)
target_link_libraries(ways PUBLIC usdcc_npr_core hio hioOpenVDB work)
# A still, and a short sequence of smoke that moves.
foreach(program paint sequence)
    add_executable(${program} ${program}.cpp)
    target_link_libraries(${program} PRIVATE ways)
    set_target_properties(${program} PROPERTIES BUILD_RPATH "${USDCC_NPR_PXR_ROOT}/lib")
endforeach()
