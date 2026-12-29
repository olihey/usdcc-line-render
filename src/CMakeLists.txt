# The line pipeline: edges, visibility, rasterizing. No Hydra headers here.
add_library(ulr_core STATIC
    core/boxtree.cpp
    core/clearMap.cpp
    core/cutOut.cpp
    core/curve.cpp
    core/hand.cpp
    core/intersection.cpp
    core/lens.cpp
    core/mesh.cpp
    core/mirror.cpp
    core/motionLines.cpp
    core/outline.cpp
    core/overlap.cpp
    core/polygon.cpp
    core/paint.cpp
    core/pencil.cpp
    core/places.cpp
    core/ribbon.cpp
    core/scene.cpp
    core/smudge.cpp
    core/feather.cpp
    core/spray.cpp
    core/shadows.cpp
    core/shapes.cpp
    core/visibility.cpp
    core/volumePaint.cpp
    core/style.cpp
    core/subdivision.cpp
    core/surface.cpp
    core/toneMap.cpp
    core/stroke.cpp
    core/rasterizer.cpp
    core/round.cpp
    core/svg.cpp
    core/weight.cpp
    core/renderer.cpp
    core/wash.cpp
)
target_include_directories(ulr_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(ulr_core SYSTEM PUBLIC "${ULR_EMBREE_INCLUDE}")
target_link_libraries(ulr_core PUBLIC gf vt sdf tf work pxOsd "${ULR_EMBREE_LIBRARY}")
set_target_properties(ulr_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The Hydra render delegate, a USD plugin.
add_library(hdUlr SHARED
    hydra/rendererPlugin.cpp
    hydra/renderDelegate.cpp
    hydra/renderPass.cpp
    hydra/renderBuffer.cpp
    hydra/renderJob.cpp
    hydra/renderSettings.cpp
    hydra/renderProducts.cpp
    hydra/material.cpp
    hydra/mesh.cpp
    hydra/instancer.cpp
    hydra/implicitSurfaceSceneIndexPlugin.cpp
    hydra/lineStyle.cpp
    hydra/lineStyleAdapter.cpp
    hydra/lineStyleSceneIndexPlugin.cpp
    hydra/texture.cpp
)
target_link_libraries(hdUlr PRIVATE ulr_core ar hd hdsi hf hio js cameraUtil pxOsd plug usd usdImaging)
# Volumes, if this OpenUSD was built with OpenVDB.
if(TARGET hioOpenVDB)
    find_library(ULR_OPENVDB_LIBRARY NAMES openvdb HINTS "${ULR_PXR_ROOT}/lib" REQUIRED)
    message(STATUS "usdcc-line-render: OpenVDB from ${ULR_OPENVDB_LIBRARY}")
    # The target has the paths of the machine that built OpenUSD, which need not be this one.
    set_target_properties(hioOpenVDB PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${ULR_PXR_ROOT}/include"
        INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${ULR_PXR_ROOT}/include"
        INTERFACE_LINK_LIBRARIES "ar;gf;hio;tf;usd;${ULR_OPENVDB_LIBRARY}"
        INTERFACE_COMPILE_DEFINITIONS "$<$<PLATFORM_ID:Windows>:OPENVDB_DLL>"
    )
    target_sources(hdUlr PRIVATE hydra/vdb.cpp hydra/volume.cpp)
    target_link_libraries(hdUlr PRIVATE hioOpenVDB work)
    target_compile_definitions(hdUlr PRIVATE ULR_WITH_OPENVDB)
else()
    message(STATUS "usdcc-line-render: this OpenUSD has no OpenVDB, so volumes are not drawn")
endif()
# Installed in an OpenUSD install's plugin/usd, OpenUSD's libraries are in the install's lib. (On
# macOS usdcc's pack writes the relative path itself.)
set(_ulr_install_rpath "${ULR_PXR_ROOT}/lib")
if(UNIX AND NOT APPLE)
    set(_ulr_install_rpath "$ORIGIN/../../lib")
endif()
# A DLL is a runtime artifact on Windows; its import library is of no use beside the plugin. The
# generator expressions keep Visual Studio from adding a folder for each configuration.
set_target_properties(hdUlr PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "$<1:${ULR_PLUGIN_DIR}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${ULR_PLUGIN_DIR}>"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    INSTALL_RPATH "${_ulr_install_rpath}"
    BUILD_RPATH "${ULR_PXR_ROOT}/lib"
)
# USD's plugin registration (TF_REGISTRY_FUNCTION) needs the module name.
target_compile_definitions(hdUlr PRIVATE MFB_PACKAGE_NAME=hdUlr MFB_ALT_PACKAGE_NAME=hdUlr
    MFB_PACKAGE_MODULE=HdUlr)

# Relative to the plugin root, which is the resources folder's parent.
set(PLUG_INFO_LIBRARY_PATH "../hdUlr${CMAKE_SHARED_LIBRARY_SUFFIX}")
configure_file(hydra/plugInfo.json.in "${ULR_PLUGIN_DIR}/hdUlr/resources/plugInfo.json" @ONLY)
# How usdcc lays out the settings. It finds the file in a pack by this name.
configure_file(hydra/rendererHints.json "${ULR_PLUGIN_DIR}/hdUlr/resources/rendererHints.json" COPYONLY)
# USD reads <dir>/plugInfo.json for every folder on PXR_PLUGINPATH_NAME; this one only points
# at the plugin's own. It is not installed: an OpenUSD install's plugin/usd has its own.
file(WRITE "${ULR_PLUGIN_DIR}/plugInfo.json" "{ \"Includes\": [ \"*/resources/\" ] }\n")

install(TARGETS hdUlr LIBRARY DESTINATION plugin/usd RUNTIME DESTINATION plugin/usd)
install(FILES "${ULR_PLUGIN_DIR}/hdUlr/resources/plugInfo.json" hydra/rendererHints.json
        DESTINATION plugin/usd/hdUlr/resources)

# Smear frames for every renderer: a scene index filter in a USD plugin of its own. A machine that only renders
# surfaces can have it alone, so it does not link the delegate.
add_library(usdccSmear SHARED
    smear/figures.cpp
    smear/motionAdapter.cpp
    smear/smearSceneIndexPlugin.cpp
)
target_include_directories(usdccSmear PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(usdccSmear PRIVATE hd hdsi usd usdImaging work)
set_target_properties(usdccSmear PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "$<1:${ULR_PLUGIN_DIR}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${ULR_PLUGIN_DIR}>"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    INSTALL_RPATH "${_ulr_install_rpath}"
    BUILD_RPATH "${ULR_PXR_ROOT}/lib"
)
target_compile_definitions(usdccSmear PRIVATE MFB_PACKAGE_NAME=usdccSmear MFB_ALT_PACKAGE_NAME=usdccSmear
    MFB_PACKAGE_MODULE=UsdccSmear)
set(PLUG_INFO_LIBRARY_PATH "../usdccSmear${CMAKE_SHARED_LIBRARY_SUFFIX}")
configure_file(smear/plugInfo.json.in "${ULR_PLUGIN_DIR}/usdccSmear/resources/plugInfo.json" @ONLY)
install(TARGETS usdccSmear LIBRARY DESTINATION plugin/usd RUNTIME DESTINATION plugin/usd)
install(FILES "${ULR_PLUGIN_DIR}/usdccSmear/resources/plugInfo.json"
        DESTINATION plugin/usd/usdccSmear/resources)

# Schemas for what the delegate reads, so that a host can list it: a plugin of its own, without a library. The
# delegate works without it. tools/generate_schemas.py makes the first two files from the third.
set(_ulr_schemas "${PROJECT_SOURCE_DIR}/schemas")
foreach(file plugInfo.json generatedSchema.usda usdccLine/schema.usda)
    configure_file("${_ulr_schemas}/${file}" "${ULR_PLUGIN_DIR}/usdccLine/resources/${file}" COPYONLY)
endforeach()
install(FILES "${_ulr_schemas}/plugInfo.json" "${_ulr_schemas}/generatedSchema.usda"
        DESTINATION plugin/usd/usdccLine/resources)
install(FILES "${_ulr_schemas}/usdccLine/schema.usda" DESTINATION plugin/usd/usdccLine/resources/usdccLine)
# Line styles to reference in a stage.
install(DIRECTORY "${PROJECT_SOURCE_DIR}/styles" DESTINATION plugin/usd/hdUlr/resources)
# The Line Styles panel, a plugin of usdcc's and not of USD's. usdcc makes it the Python part of the pack.
install(DIRECTORY "${PROJECT_SOURCE_DIR}/usdcc/line_styles" DESTINATION plugin/usdcc
        PATTERN "__pycache__" EXCLUDE PATTERN ".DS_Store" EXCLUDE)
