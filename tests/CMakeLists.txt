# Each test renders through UsdImagingGL, as a host does, and needs no window.
add_executable(line_test line_test.cpp)
target_link_libraries(line_test PRIVATE usdImagingGL cameraUtil usdGeom usd hd)
set_target_properties(line_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(line_test hdUlr)
foreach(case cube geometry authored_edges occlusion near_plane picking nested_instances
        edits_while_rendering)
    foreach(method rounding clip)
        add_test(NAME ${case}.${method}
            COMMAND line_test ${case} "${CMAKE_CURRENT_SOURCE_DIR}/scenes" ${method})
        set_tests_properties(${case}.${method} PROPERTIES
            ENVIRONMENT "PXR_PLUGINPATH_NAME=${ULR_PLUGIN_DIR}" TIMEOUT 120)
    endforeach()
endforeach()

# Scenes that are hard to hide lines in, each compared with an exact answer.
add_executable(corpus_test corpus_test.cpp exact_lines.cpp)
target_link_libraries(corpus_test PRIVATE usdImagingGL usdGeom usd hd hio work)
set_target_properties(corpus_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(corpus_test hdUlr)
file(GLOB corpus_scenes CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/corpus/*.usda")
foreach(scene ${corpus_scenes})
    get_filename_component(name "${scene}" NAME_WE)
    foreach(method rounding clip)
        add_test(NAME corpus.${method}.${name} COMMAND corpus_test "${scene}" ${method}
            "${CMAKE_CURRENT_SOURCE_DIR}/corpus/known_failures.txt")
        set_tests_properties(corpus.${method}.${name} PROPERTIES
            ENVIRONMENT "PXR_PLUGINPATH_NAME=${ULR_PLUGIN_DIR}" TIMEOUT 120)
    endforeach()
    # From places nobody chose.
    foreach(method rounding clip)
        add_test(NAME sweep.${method}.${name} COMMAND corpus_test "${scene}" ${method} --sweep 40)
        set_tests_properties(sweep.${method}.${name} PROPERTIES
            ENVIRONMENT "PXR_PLUGINPATH_NAME=${ULR_PLUGIN_DIR}" TIMEOUT 120)
    endforeach()
endforeach()
