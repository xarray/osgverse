# CUDA / MUSA compiler compatibility checks and flags.
# Included from the top-level CMakeLists.txt after FIND_PACKAGE(CUDA/MUSA).

IF(CUDA_FOUND)
    # Check CUDA / Compiler compatibility
    SET(CUDA_CHECKVER0 0)
    SET(CUDA_CHECKVER1 0)
    SET(CUDA_GPU_FEATURE_CODE 75)
    IF(MSVC)
        # https://quasar.ugent.be/files/doc/cuda-msvc-compatibility.html
        IF(CUDA_VERSION VERSION_GREATER_EQUAL 12.8)
            MATH(EXPR CUDA_CHECKVER0 "${MSVC_VERSION} - 1930")  # >= VS2019
            IF(NOT VERSE_SUPPORT_CPP17)
                SET(CUDA_CHECKVER0 -1)
            ENDIF()
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 12.4)
            MATH(EXPR CUDA_CHECKVER1 "1950 - ${MSVC_VERSION}")  # < VS2026
            MATH(EXPR CUDA_CHECKVER0 "${MSVC_VERSION} - 1910")  # >= VS2017
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 12.0)
            MATH(EXPR CUDA_CHECKVER1 "1940 - ${MSVC_VERSION}")  # < VS2022
            MATH(EXPR CUDA_CHECKVER0 "${MSVC_VERSION} - 1910")  # >= VS2017
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 11.6)
            MATH(EXPR CUDA_CHECKVER1 "1940 - ${MSVC_VERSION}")  # < VS2022
            MATH(EXPR CUDA_CHECKVER0 "${MSVC_VERSION} - 1800")  # >= VS2013
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 10.1)
            MATH(EXPR CUDA_CHECKVER1 "1919 - ${MSVC_VERSION}")  # < VS2017
        ELSE()
            MATH(EXPR CUDA_CHECKVER1 "1919 - ${MSVC_VERSION}")  # < VS2017
        ENDIF()
    ELSEIF(CMAKE_COMPILER_IS_GNUCC)
        SET(CUDA_CHECKVER0 -1)
        IF(CUDA_VERSION VERSION_GREATER_EQUAL 13.0)
            IF(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER 15)
                SET(CUDA_CHECKVER0 1)
            ENDIF()
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 12.8)
            IF(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER 14 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 15)
                SET(CUDA_CHECKVER0 1)
            ENDIF()
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 12.4)
            IF(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER 13 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 14)
                SET(CUDA_CHECKVER0 1)
            ENDIF()
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 12.0)
            IF(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER 12 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
                SET(CUDA_CHECKVER0 1)
            ENDIF()
        ELSEIF(CUDA_VERSION VERSION_GREATER_EQUAL 11.4)
            IF(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER 11 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 12)
                SET(CUDA_CHECKVER0 1)
            ENDIF()
        ENDIF()
    ENDIF()

    IF(CUDA_CHECKVER0 LESS 0 OR CUDA_CHECKVER1 LESS 0)
        MESSAGE("[osgVerse] NVIDIA CUDA found: ${CUDA_VERSION}, But incompatible with current compiler.")
        SET(CUDA_FOUND FALSE)
    ELSE()
        CHECK_CUDA_FEATURE_CODE()
        SET(VERSE_NVCC_FLAGS "-gencode arch=compute_${CUDA_GPU_FEATURE_CODE},code=sm_${CUDA_GPU_FEATURE_CODE}"
            CACHE STRING "NVCC Flags. See https://docs.nvidia.com/cuda/cuda-compiler-driver-nvcc/index.html#gpu-architecture-arch" FORCE)

        # Version ranges are not enough: CUDA front-ends can still crash with a
        # nominally supported MSVC toolset (e.g. cudafe++ ACCESS_VIOLATION).
        # Compile a trivial kernel now so configuration fails early and clearly
        # instead of leaving an unusable CUDA target for the build step.
        IF(MSVC AND VERSE_BUILD_WITH_CUDA AND VERSE_CUDA_SMOKE_TEST)
            SET(_cuda_smoke_dir "${CMAKE_BINARY_DIR}/CMakeFiles/verse_cuda_smoke")
            FILE(MAKE_DIRECTORY "${_cuda_smoke_dir}")
            FILE(WRITE "${_cuda_smoke_dir}/smoke.cu"
                 "__global__ void verseCudaSmokeKernel() {}\n")
            SET(_cuda_smoke_cmd "${CUDA_NVCC_EXECUTABLE}"
                "-std=c++17"
                "-gencode" "arch=compute_${CUDA_GPU_FEATURE_CODE},code=sm_${CUDA_GPU_FEATURE_CODE}"
                "-ccbin" "${CMAKE_CXX_COMPILER}"
                "-c" "${_cuda_smoke_dir}/smoke.cu"
                "-o" "${_cuda_smoke_dir}/smoke.obj")
            IF(MSVC_VERSION GREATER_EQUAL 1925 AND CUDA_VERSION VERSION_GREATER_EQUAL 12.9)
                LIST(APPEND _cuda_smoke_cmd "-Xcompiler" "/Zc:preprocessor")
            ENDIF()
            EXECUTE_PROCESS(COMMAND ${_cuda_smoke_cmd}
                RESULT_VARIABLE _cuda_smoke_result
                OUTPUT_VARIABLE _cuda_smoke_out
                ERROR_VARIABLE _cuda_smoke_err
                TIMEOUT 90)
            FILE(REMOVE "${_cuda_smoke_dir}/smoke.cu" "${_cuda_smoke_dir}/smoke.obj")
            IF(NOT "${_cuda_smoke_result}" STREQUAL "0")
                SET(_cuda_smoke_log "${_cuda_smoke_out}\n${_cuda_smoke_err}")
                STRING(STRIP "${_cuda_smoke_log}" _cuda_smoke_log)
                STRING(REGEX MATCH "nvcc error[^\n]*" _cuda_smoke_error "${_cuda_smoke_log}")
                IF(NOT _cuda_smoke_error)
                    STRING(SUBSTRING "${_cuda_smoke_log}" 0 600 _cuda_smoke_error)
                ENDIF()

                # The picked nvcc comes from CUDA_PATH or from the CMake cache, so a freshly
                # installed toolkit stays invisible after an update. List the other toolkits
                # installed next to it, which makes switching a single -D away.
                GET_FILENAME_COMPONENT(_cuda_used_root "${CUDA_NVCC_EXECUTABLE}" DIRECTORY)
                GET_FILENAME_COMPONENT(_cuda_used_root "${_cuda_used_root}" DIRECTORY)
                GET_FILENAME_COMPONENT(_cuda_install_parent "${_cuda_used_root}" DIRECTORY)
                SET(_cuda_alt_hint "")
                IF(IS_DIRECTORY "${_cuda_install_parent}")
                    FILE(GLOB _cuda_alt_nvcc "${_cuda_install_parent}/*/bin/nvcc.exe")
                    FOREACH(_cuda_other IN LISTS _cuda_alt_nvcc)
                        GET_FILENAME_COMPONENT(_cuda_other_root "${_cuda_other}" DIRECTORY)
                        GET_FILENAME_COMPONENT(_cuda_other_root "${_cuda_other_root}" DIRECTORY)
                        IF(NOT "${_cuda_other_root}" STREQUAL "${_cuda_used_root}")
                            SET(_cuda_alt_hint
                                "${_cuda_alt_hint}\n  -DCUDA_TOOLKIT_ROOT_DIR=\"${_cuda_other_root}\"")
                        ENDIF()
                    ENDFOREACH()
                ENDIF()
                IF(_cuda_alt_hint)
                    SET(_cuda_alt_hint
                        "\nOther CUDA toolkits are installed next to it; a newer one often supports"
                        " a newer MSVC, so try the following before giving up:${_cuda_alt_hint}")
                ENDIF()

                MESSAGE(WARNING
                    "[osgVerse] CUDA ${CUDA_VERSION} nvcc smoke test failed with "
                    "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} (MSVC ${MSVC_VERSION}).\n"
                    "CUDA targets are disabled for this configuration. Use a working MSVC/CUDA pair, "
                    "or configure with -DVERSE_BUILD_WITH_CUDA=OFF.\n"
                    "nvcc: ${CUDA_NVCC_EXECUTABLE}\nhost compiler: ${CMAKE_CXX_COMPILER}"
                    "${_cuda_alt_hint}\n"
                    "${_cuda_smoke_error}")
                SET(CUDA_FOUND FALSE)
            ELSE()
                MESSAGE(STATUS "[osgVerse] CUDA nvcc smoke test passed.")
            ENDIF()
        ENDIF()
    ENDIF()

    SET(CUDA_HOST_COMPILER ${CMAKE_CXX_COMPILER})
    SET(CUDA_NVCC_FLAGS ${CUDA_NVCC_FLAGS};${VERSE_NVCC_FLAGS})
ENDIF(CUDA_FOUND)

IF(MUSA_FOUND)
    CHECK_MUSA_FEATURE_CODE()
    SET(VERSE_MCC_FLAGS "--offload-arch=mp_${MUSA_GPU_FEATURE_CODE}"
        CACHE STRING "Musa MCC Flags. MTT S50: mp_10; MTT S80/MTT S3000: mp_21; MTT S4000: mp_22" FORCE)
    SET(MUSA_VERBOSE_BUILD ON)
    SET(MUSA_MCC_FLAGS ${MUSA_MCC_FLAGS} ${VERSE_MCC_FLAGS})

    IF(VERSE_USE_MTT_DRIVER)
        ADD_DEFINITIONS(-DVERSE_ENABLE_MTT)
    ENDIF(VERSE_USE_MTT_DRIVER)
ENDIF(MUSA_FOUND)
