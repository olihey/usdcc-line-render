# The kernels of the full-frame styles as CUDA, for NVIDIA GPUs.
#
# NVRTC compiles them, not nvcc: only NVRTC has --device-as-default-execution-space, without which every function in the
# .metal files would need __device__. nvrtc_compile.py, which is usdcc-render's, loads the toolkit's NVRTC library.
#
# On where the toolkit and Python are found, and only on x64. Without it there is no CUDA backend, and the styles are made
# on the CPU. Sets USDCC_NPR_ENABLE_CUDA, and with it on:
#   usdcc_npr_cuda_compile(<source> <output>)
# compiles a CUDA source to PTX when it or a header that it includes changes.

set(_cuda_default OFF)
if(NOT APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    find_package(CUDAToolkit QUIET)
    find_package(Python3 COMPONENTS Interpreter QUIET)
endif()
if(CUDAToolkit_FOUND)
    if(WIN32)
        file(GLOB _nvrtc "${CUDAToolkit_BIN_DIR}/nvrtc64_*.dll" "${CUDAToolkit_BIN_DIR}/x64/nvrtc64_*.dll")
        list(FILTER _nvrtc EXCLUDE REGEX "\\.alt\\.dll$")
        list(SORT _nvrtc)
        if(_nvrtc)
            list(GET _nvrtc -1 _nvrtc)
        endif()
    else()
        find_library(_nvrtc nvrtc PATHS "${CUDAToolkit_LIBRARY_DIR}" NO_DEFAULT_PATH NO_CACHE)
    endif()
    if(_nvrtc)
        set(USDCC_NPR_NVRTC_LIBRARY "${_nvrtc}" CACHE FILEPATH "The NVRTC library that compiles the CUDA kernels")
    endif()
    if(USDCC_NPR_NVRTC_LIBRARY AND Python3_Interpreter_FOUND)
        set(_cuda_default ON)
    endif()
endif()
option(USDCC_NPR_ENABLE_CUDA "Build the full-frame styles for NVIDIA GPUs" ${_cuda_default})

if(NOT USDCC_NPR_ENABLE_CUDA)
    if(NOT APPLE)
        message(STATUS "usdcc-npr-render: no CUDA, so full-frame styles are made on the CPU")
    endif()
    return()
endif()
if(NOT CUDAToolkit_FOUND OR NOT USDCC_NPR_NVRTC_LIBRARY OR NOT Python3_Interpreter_FOUND)
    message(FATAL_ERROR "USDCC_NPR_ENABLE_CUDA needs Python 3 and the CUDA toolkit with NVRTC, on x64: set "
                        "CUDAToolkit_ROOT to the toolkit's folder")
endif()
message(STATUS "usdcc-npr-render: CUDA ${CUDAToolkit_VERSION}, NVRTC from ${USDCC_NPR_NVRTC_LIBRARY}")

# The one of usdcc Render's OptiX backend. PTX is for this GPU and all newer ones: the driver compiles it.
set(USDCC_NPR_CUDA_ARCH "compute_75" CACHE STRING "The oldest GPU architecture that the CUDA kernels run on")

function(usdcc_npr_cuda_compile source output)
    get_filename_component(_name "${output}" NAME)
    set(_depfile "${CMAKE_CURRENT_BINARY_DIR}/${_name}.d")
    # No multiplication and addition made one, which the CPU does not do either, and metalAsCpp.h has to know how they
    # round. Warning 20208 is for each 0.5h: a long double is a double there.
    add_custom_command(
        OUTPUT "${output}"
        COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/cmake/nvrtc_compile.py" "${USDCC_NPR_NVRTC_LIBRARY}"
                "${source}" "${output}" --depfile "${_depfile}" -std=c++17 "-arch=${USDCC_NPR_CUDA_ARCH}"
                --device-as-default-execution-space --fmad=false -diag-suppress=20208 "-I${PROJECT_SOURCE_DIR}/src"
        DEPENDS "${source}" "${PROJECT_SOURCE_DIR}/cmake/nvrtc_compile.py"
        DEPFILE "${_depfile}"
        COMMENT "Compiling ${_name} with NVRTC"
        VERBATIM)
endfunction()
