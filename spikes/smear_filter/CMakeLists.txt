cmake_minimum_required(VERSION 3.24)
project(smear_filter_spike LANGUAGES CXX)

# Configure with -DCMAKE_PREFIX_PATH=<OpenUSD 26.11 install>.
find_package(pxr CONFIG REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# A plugin folder to put on PXR_PLUGINPATH_NAME, laid out like the renderer's own.
set(SMEAR_PLUGIN_DIR "${CMAKE_BINARY_DIR}/plugin/usd")
add_library(smearFilter SHARED smearSceneIndexPlugin.cpp)
target_link_libraries(smearFilter PRIVATE hd hdsi)
target_compile_definitions(smearFilter PRIVATE MFB_PACKAGE_NAME=smearFilter MFB_ALT_PACKAGE_NAME=smearFilter)
get_filename_component(_pxr_root "${PXR_CMAKE_DIR}" ABSOLUTE)
set_target_properties(smearFilter PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${SMEAR_PLUGIN_DIR}"
    BUILD_RPATH "${_pxr_root}/lib")
set(PLUG_INFO_LIBRARY_PATH "../smearFilter${CMAKE_SHARED_LIBRARY_SUFFIX}")
configure_file(plugInfo.json.in "${SMEAR_PLUGIN_DIR}/smearFilter/resources/plugInfo.json" @ONLY)
file(WRITE "${SMEAR_PLUGIN_DIR}/plugInfo.json" "{ \"Includes\": [ \"*/resources/\" ] }\n")
