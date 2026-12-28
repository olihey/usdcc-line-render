# What a test needs to find OpenUSD's libraries and the plugin that was just built.
function(ulr_test_env test)
    set_tests_properties(${test} PROPERTIES
        ENVIRONMENT "PXR_PLUGINPATH_NAME=${ULR_PLUGIN_DIR}" TIMEOUT 300)
    if(WIN32)
        # DLLs are found through PATH: usd_*.dll in lib, its dependencies in bin.
        set_tests_properties(${test} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${ULR_PXR_ROOT}/bin;PATH=path_list_prepend:${ULR_PXR_ROOT}/lib")
    endif()
endfunction()

# Each test renders through UsdImagingGL, as a host does, and needs no window.
add_executable(line_test line_test.cpp)
target_link_libraries(line_test PRIVATE usdImagingGL cameraUtil usdGeom usd hd)
set_target_properties(line_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(line_test hdUlr)
foreach(case cube geometry authored_edges occlusion near_plane instances picking
        nested_instances edits_while_rendering turning playing focusing)
    foreach(method rounding clip)
        add_test(NAME ${case}.${method}
            COMMAND line_test ${case} "${CMAKE_CURRENT_SOURCE_DIR}/scenes" ${method})
        ulr_test_env(${case}.${method})
        set_tests_properties(${case}.${method} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
endforeach()

# Styles, from the settings and from a stage, and what they look like.
add_executable(style_test style_test.cpp)
target_link_libraries(style_test PRIVATE usdImagingGL cameraUtil usdGeom usdRender usd hd)
set_target_properties(style_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(style_test hdUlr)
target_compile_definitions(style_test PRIVATE ULR_STYLES_DIR="${PROJECT_SOURCE_DIR}/styles")
foreach(case defaults types hidden dashes opacity widths prims inheritance edits instances nested
        values stage_settings stage_geometry hand pencil sticks spray under bleed paint watercolor swap)
    foreach(method rounding clip)
        add_test(NAME style.${case}.${method} COMMAND style_test ${case} ${method})
        ulr_test_env(style.${case}.${method})
    endforeach()
endforeach()

# The same without the schemas, as in a host that does not have them: this folder is the delegate's alone.
foreach(case prims inheritance edits instances values stage_settings stage_geometry)
    add_test(NAME style.schemaless.${case} COMMAND style_test ${case} rounding)
    ulr_test_env(style.schemaless.${case})
    set_tests_properties(style.schemaless.${case} PROPERTIES
        ENVIRONMENT "PXR_PLUGINPATH_NAME=${ULR_PLUGIN_DIR}/hdUlr/resources")
endforeach()

# The schemas: what they say, and that they change no picture.
add_executable(schema_test schema_test.cpp)
target_link_libraries(schema_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usdRender usd hd)
set_target_properties(schema_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(schema_test hdUlr)
target_compile_definitions(schema_test PRIVATE ULR_SCHEMAS_DIR="${PROJECT_SOURCE_DIR}/schemas")
foreach(case generated names defaults)
    add_test(NAME schema.${case} COMMAND schema_test ${case})
    ulr_test_env(schema.${case})
endforeach()
foreach(case unset types frames)
    foreach(method rounding clip)
        add_test(NAME schema.${case}.${method} COMMAND schema_test ${case} ${method})
        ulr_test_env(schema.${case}.${method})
    endforeach()
endforeach()

# Faces and points as real files have them.
add_executable(mesh_test mesh_test.cpp)
target_link_libraries(mesh_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usd hd)
set_target_properties(mesh_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(mesh_test hdUlr)
foreach(case polygons welding)
    add_test(NAME mesh.${case} COMMAND mesh_test ${case})
    ulr_test_env(mesh.${case})
endforeach()
foreach(method rounding clip)
    add_test(NAME mesh.picture.${method} COMMAND mesh_test picture ${method})
    ulr_test_env(mesh.picture.${method})
endforeach()

# Meshes that a skeleton or blend shapes pose.
add_executable(skin_test skin_test.cpp)
target_link_libraries(skin_test PRIVATE usdImagingGL cameraUtil usdGeom usdSkel usd hd)
set_target_properties(skin_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(skin_test hdUlr)
target_compile_definitions(skin_test PRIVATE ULR_STYLES_DIR="${PROJECT_SOURCE_DIR}/styles")
foreach(case skeleton blend_shapes smooth instances edits)
    foreach(method rounding clip)
        add_test(NAME skin.${case}.${method} COMMAND skin_test ${case} ${method})
        ulr_test_env(skin.${case}.${method})
    endforeach()
endforeach()

# What moves: lines behind it, and its outline again where it was.
add_executable(motion_test motion_test.cpp)
target_link_libraries(motion_test PRIVATE usdImagingGL cameraUtil usdGeom usdRender usdSkel usd hd)
set_target_properties(motion_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(motion_test hdUlr)
foreach(case lines curved stage multiples skeleton)
    foreach(method rounding clip)
        add_test(NAME motion.${case}.${method} COMMAND motion_test ${case} ${method})
        ulr_test_env(motion.${case}.${method})
    endforeach()
endforeach()
add_test(NAME motion.svg COMMAND motion_test svg rounding "${CMAKE_CURRENT_BINARY_DIR}/motion_svg")
ulr_test_env(motion.svg)

# Curved surfaces, by themselves and in pictures.
add_executable(curve_test curve_test.cpp)
target_link_libraries(curve_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usd hd)
set_target_properties(curve_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(curve_test hdUlr)
foreach(case error edges adaptive)
    add_test(NAME curves.${case} COMMAND curve_test ${case})
    ulr_test_env(curves.${case})
endforeach()
foreach(case shapes zoom subdivision reshape shallow meeting folds)
    foreach(method rounding clip)
        add_test(NAME curves.${case}.${method} COMMAND curve_test ${case} ${method})
        ulr_test_env(curves.${case}.${method})
    endforeach()
endforeach()

# Lines where surfaces run through each other, by themselves and in pictures.
add_executable(intersection_test intersection_test.cpp)
target_link_libraries(intersection_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usd hd)
set_target_properties(intersection_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(intersection_test hdUlr)
foreach(case any exact touching reuse rays)
    add_test(NAME intersections.${case} COMMAND intersection_test ${case})
    ulr_test_env(intersections.${case})
endforeach()
foreach(case picture edges styles instances)
    foreach(method rounding clip)
        add_test(NAME intersections.${case}.${method} COMMAND intersection_test ${case} ${method})
        ulr_test_env(intersections.${case}.${method})
    endforeach()
endforeach()

# Joining edges into strokes and cutting those into dashes, without Hydra.
add_executable(stroke_test stroke_test.cpp)
target_link_libraries(stroke_test PRIVATE ulr_core)
set_target_properties(stroke_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME strokes COMMAND stroke_test)
ulr_test_env(strokes)

# Lines drawn by hand, without Hydra.
add_executable(hand_test hand_test.cpp)
target_link_libraries(hand_test PRIVATE ulr_core)
set_target_properties(hand_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME hand COMMAND hand_test)
ulr_test_env(hand)

# Widths that follow the distance and the shape, by themselves and in pictures.
add_executable(weight_test weight_test.cpp)
target_link_libraries(weight_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usd hd)
set_target_properties(weight_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(weight_test hdUlr)
foreach(case radius widths)
    add_test(NAME weight.${case} COMMAND weight_test ${case})
    ulr_test_env(weight.${case})
endforeach()
foreach(method rounding clip)
    add_test(NAME weight.picture.${method} COMMAND weight_test picture ${method})
    ulr_test_env(weight.picture.${method})
endforeach()

# Depth of field, by itself and in pictures.
add_executable(lens_test lens_test.cpp)
target_link_libraries(lens_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usdRender usd hd)
set_target_properties(lens_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(lens_test hdUlr)
foreach(case points lines paper stage parallel)
    add_test(NAME lens.${case} COMMAND lens_test ${case})
    ulr_test_env(lens.${case})
endforeach()
foreach(case picture covered unlined)
    foreach(method rounding clip)
        add_test(NAME lens.${case}.${method} COMMAND lens_test ${case} ${method})
        ulr_test_env(lens.${case}.${method})
    endforeach()
endforeach()

# Lines in flat mirrors, by themselves and in pictures.
add_executable(mirror_test mirror_test.cpp)
target_link_libraries(mirror_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usdShade usd hd)
set_target_properties(mirror_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(mirror_test hdUlr)
foreach(case planes many limits materials)
    add_test(NAME mirrors.${case} COMMAND mirror_test ${case})
    ulr_test_env(mirrors.${case})
endforeach()
foreach(case copy covered fine picture styles parts shapes)
    foreach(method rounding clip)
        add_test(NAME mirrors.${case}.${method} COMMAND mirror_test ${case} ${method})
        ulr_test_env(mirrors.${case}.${method})
    endforeach()
endforeach()

# Lines behind clear surfaces, by themselves and in pictures.
add_executable(through_test through_test.cpp)
target_link_libraries(through_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usdShade usd hd)
set_target_properties(through_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(through_test hdUlr)
foreach(case table materials)
    add_test(NAME through.${case} COMMAND through_test ${case})
    ulr_test_env(through.${case})
endforeach()
foreach(case pane levels seams solid ball bindings mirror picture styles)
    foreach(method rounding clip)
        add_test(NAME through.${case}.${method} COMMAND through_test ${case} ${method})
        ulr_test_env(through.${case}.${method})
    endforeach()
endforeach()

# The pencil and its paper, without Hydra.
add_executable(pencil_test pencil_test.cpp)
target_link_libraries(pencil_test PRIVATE ulr_core)
set_target_properties(pencil_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME pencil COMMAND pencil_test)
ulr_test_env(pencil)

# Paint, the kinds of paper and the sheet under a picture, without Hydra.
add_executable(paint_test paint_test.cpp)
target_link_libraries(paint_test PRIVATE ulr_core)
set_target_properties(paint_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME paint COMMAND paint_test)
ulr_test_env(paint)

# Sticks of pigment, what rubs them, spray, lines under lines and ink that bleeds, without Hydra.
add_executable(media_test media_test.cpp)
target_link_libraries(media_test PRIVATE ulr_core)
set_target_properties(media_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
foreach(case pastel smudge crayon airbrush under bleed pieces)
    add_test(NAME media.${case} COMMAND media_test ${case})
    ulr_test_env(media.${case})
endforeach()

# Watercolor: the pigments, the water that carries them, and washes under a picture, without Hydra.
add_executable(wash_test wash_test.cpp)
target_link_libraries(wash_test PRIVATE ulr_core)
set_target_properties(wash_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME wash COMMAND wash_test)
ulr_test_env(wash)

# Curves in place of straight pieces.
add_executable(smooth_test smooth_test.cpp)
target_link_libraries(smooth_test PRIVATE ulr_core)
set_target_properties(smooth_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME smooth COMMAND smooth_test)
ulr_test_env(smooth)

# Lines that stand for curves become curves: rims against circles, and corners that have to stay.
add_executable(round_test round_test.cpp)
target_link_libraries(round_test PRIVATE ulr_core)
set_target_properties(round_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_test(NAME round COMMAND round_test)
ulr_test_env(round)

# SVG files: how strokes are written, whether a file shows what the picture does, and how a host gets one.
add_executable(svg_test svg_test.cpp)
target_link_libraries(svg_test PRIVATE ulr_core usdImagingGL cameraUtil usdGeom usdRender usd hd)
set_target_properties(svg_test PROPERTIES BUILD_RPATH "${ULR_PXR_ROOT}/lib")
add_dependencies(svg_test hdUlr)
foreach(case writer shared round repeat products command)
    add_test(NAME svg.${case} COMMAND svg_test ${case} "${CMAKE_CURRENT_BINARY_DIR}/svg_${case}")
    ulr_test_env(svg.${case})
endforeach()
foreach(scene scenes/cube scenes/bricks scenes/styles corpus/lego_wall corpus/cad_bracket)
    get_filename_component(name ${scene} NAME)
    add_test(NAME svg.picture.${name} COMMAND svg_test picture "${CMAKE_CURRENT_BINARY_DIR}/svg_${name}"
        "${CMAKE_CURRENT_SOURCE_DIR}/${scene}.usda")
    ulr_test_env(svg.picture.${name})
endforeach()

target_compile_definitions(svg_test PRIVATE ULR_STYLES_DIR="${PROJECT_SOURCE_DIR}/styles")
add_test(NAME svg.ink COMMAND svg_test ink "${CMAKE_CURRENT_BINARY_DIR}/svg_ink"
    "${CMAKE_CURRENT_SOURCE_DIR}/scenes/ink.usda")
ulr_test_env(svg.ink)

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
        ulr_test_env(corpus.${method}.${name})
    endforeach()
    # From places nobody chose.
    foreach(method rounding clip)
        add_test(NAME sweep.${method}.${name} COMMAND corpus_test "${scene}" ${method} --sweep 40)
        ulr_test_env(sweep.${method}.${name})
    endforeach()
endforeach()
