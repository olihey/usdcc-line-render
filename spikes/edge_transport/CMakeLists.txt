cmake_minimum_required(VERSION 3.24)
project(edge_transport_spike LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Configure with -DCMAKE_PREFIX_PATH=<OpenUSD 26.11 install>.
find_package(pxr CONFIG REQUIRED)
message(STATUS "OpenUSD ${PXR_VERSION} found at ${pxr_DIR}")

add_executable(dump dump.cpp)
target_link_libraries(dump PRIVATE usd usdGeom usdImaging hd plug tf sdf)

# The usdImaging plugin, with its plugInfo.json beside it in <build>/plugin.
add_executable(handoff handoff.cpp)
target_link_libraries(handoff PRIVATE usd usdGeom usdImaging hd plug tf sdf vt gf)

add_library(lineImagingSpike SHARED lineAttributesAdapter.cpp lineSpikeDelegate.cpp)
target_link_libraries(lineImagingSpike PRIVATE usd usdGeom usdImaging hd tf sdf vt)
set_target_properties(lineImagingSpike PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugin"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugin")
set(SPIKE_PLUGIN_FILE
    "${CMAKE_SHARED_LIBRARY_PREFIX}lineImagingSpike${CMAKE_SHARED_LIBRARY_SUFFIX}")
configure_file(plugInfo.json.in "${CMAKE_BINARY_DIR}/plugin/plugInfo.json" @ONLY)
