MACRO(VERSE_SET_OUTPUT_NAME TARGET_NAME)

    IF("${TARGET_NAME}" MATCHES "^osg")
        STRING(REGEX REPLACE "^osg" "${VERSE_OUTPUT_PREFIX}" _VERSE_PREFIXED_NAME "${TARGET_NAME}")
        SET_TARGET_PROPERTIES(${TARGET_NAME} PROPERTIES OUTPUT_NAME "${_VERSE_PREFIXED_NAME}")
    ENDIF()

ENDMACRO(VERSE_SET_OUTPUT_NAME)

MACRO(NEW_EXECUTABLE EXECUTABLE_NAME EXE_FLAG)

    LINK_DIRECTORIES(${PATH_LIST})
    ADD_EXECUTABLE(${EXECUTABLE_NAME} ${EXECUTABLE_FILES})
    VERSE_SET_OUTPUT_NAME(${EXECUTABLE_NAME})

    SET_TARGET_PROPERTIES(${EXECUTABLE_NAME} PROPERTIES DEBUG_POSTFIX "${CMAKE_DEBUG_POSTFIX}")
    SET_TARGET_PROPERTIES(${EXECUTABLE_NAME} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                        LIBRARY_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                        LIBRARY_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/bin"
                                                        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/bin")

    TARGET_INCLUDE_DIRECTORIES(${EXECUTABLE_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${EXECUTABLE_NAME} ${EXTERNAL_LIBRARIES})
    # BUNDLE DESTINATION is required when cross-compiling for iOS: CMake treats
    # executables as MACOSX_BUNDLE there and rejects INSTALL calls without it.
    # The entry is ignored for regular executables on all other platforms.
    INSTALL(TARGETS ${EXECUTABLE_NAME} RUNTIME DESTINATION ${INSTALL_BINDIR}
                                        BUNDLE DESTINATION ${INSTALL_BINDIR}
                                        LIBRARY DESTINATION ${INSTALL_ARCHIVEDIR}
                                        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} OPTIONAL)

ENDMACRO(NEW_EXECUTABLE)

MACRO(NEW_CUDA_EXECUTABLE EXECUTABLE_NAME EXE_FLAG)

    LINK_DIRECTORIES(${PATH_LIST})
    IF(MUSA_FOUND)
        MUSA_ADD_EXECUTABLE(${EXECUTABLE_NAME} ${EXECUTABLE_FILES})
    ELSE()
        CUDA_ADD_EXECUTABLE(${EXECUTABLE_NAME} ${EXECUTABLE_FILES})
    ENDIF()
    VERSE_SET_OUTPUT_NAME(${EXECUTABLE_NAME})

    SET_TARGET_PROPERTIES(${EXECUTABLE_NAME} PROPERTIES DEBUG_POSTFIX "${CMAKE_DEBUG_POSTFIX}")
    SET_TARGET_PROPERTIES(${EXECUTABLE_NAME} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                        LIBRARY_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                        LIBRARY_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/bin"
                                                        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/bin")

    TARGET_INCLUDE_DIRECTORIES(${EXECUTABLE_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${EXECUTABLE_NAME} ${EXTERNAL_LIBRARIES})
    INSTALL(TARGETS ${EXECUTABLE_NAME} RUNTIME DESTINATION ${INSTALL_BINDIR}
                                        LIBRARY DESTINATION ${INSTALL_ARCHIVEDIR}
                                        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} OPTIONAL)

ENDMACRO(NEW_CUDA_EXECUTABLE)

MACRO(NEW_LIBRARY LIBRARY_NAME LIBRARY_TYPE)

    LINK_DIRECTORIES(${PATH_LIST})
    ADD_LIBRARY(${LIBRARY_NAME} ${LIBRARY_TYPE} ${LIBRARY_FILES})
    VERSE_SET_OUTPUT_NAME(${LIBRARY_NAME})

    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES DEBUG_POSTFIX "${CMAKE_DEBUG_POSTFIX}")
    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/bin"
                                                     RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/bin")

    TARGET_INCLUDE_DIRECTORIES(${LIBRARY_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${LIBRARY_NAME} ${EXTERNAL_LIBRARIES})
    INSTALL(TARGETS ${LIBRARY_NAME} RUNTIME DESTINATION ${INSTALL_BINDIR}
                                    LIBRARY DESTINATION ${INSTALL_ARCHIVEDIR}
                                    ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} OPTIONAL)

ENDMACRO(NEW_LIBRARY)

MACRO(NEW_CUDA_LIBRARY LIBRARY_NAME LIBRARY_TYPE)

    LINK_DIRECTORIES(${PATH_LIST})
    IF(MUSA_FOUND)
        MUSA_ADD_LIBRARY(${LIBRARY_NAME} ${LIBRARY_TYPE} ${LIBRARY_FILES})
    ELSE()
        CUDA_ADD_LIBRARY(${LIBRARY_NAME} ${LIBRARY_TYPE} ${LIBRARY_FILES})
    ENDIF()
    VERSE_SET_OUTPUT_NAME(${LIBRARY_NAME})

    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES DEBUG_POSTFIX "${CMAKE_DEBUG_POSTFIX}")
    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/bin"
                                                     RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/bin")

    TARGET_INCLUDE_DIRECTORIES(${LIBRARY_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${LIBRARY_NAME} ${EXTERNAL_LIBRARIES})
    INSTALL(TARGETS ${LIBRARY_NAME} RUNTIME DESTINATION ${INSTALL_BINDIR}
                                    LIBRARY DESTINATION ${INSTALL_ARCHIVEDIR}
                                    ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} OPTIONAL)

ENDMACRO(NEW_CUDA_LIBRARY)

MACRO(NEW_PLUGIN LIBRARY_NAME LIBRARY_TYPE)

    LINK_DIRECTORIES(${PATH_LIST})
    ADD_LIBRARY(${LIBRARY_NAME} ${LIBRARY_TYPE} ${LIBRARY_FILES})
    VERSE_SET_OUTPUT_NAME(${LIBRARY_NAME})

    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES DEBUG_POSTFIX "${CMAKE_DEBUG_POSTFIX}")
    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/bin"
                                                     RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/bin")

    TARGET_INCLUDE_DIRECTORIES(${LIBRARY_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${LIBRARY_NAME} ${EXTERNAL_LIBRARIES})

    IF("${LIBRARY_TYPE}" STREQUAL "SHARED" AND INSTALL_PLUGINDIR)
        # Stage the plugin in install layout inside the build tree as well: osgDB looks for
        # <path>/osgPlugins-x.y.z/<name>.dll, so this is what lets ctest (and examples run
        # from <build>/bin) load the plugins without an install step
        ADD_CUSTOM_COMMAND(TARGET ${LIBRARY_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${PROJECT_BINARY_DIR}/${INSTALL_PLUGINDIR}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${LIBRARY_NAME}>"
                    "${PROJECT_BINARY_DIR}/${INSTALL_PLUGINDIR}/$<TARGET_FILE_NAME:${LIBRARY_NAME}>"
            VERBATIM)
    ENDIF()

ENDMACRO(NEW_PLUGIN)

MACRO(NEW_CUDA_PLUGIN LIBRARY_NAME LIBRARY_TYPE)

    LINK_DIRECTORIES(${PATH_LIST})
    IF(MUSA_FOUND)
        MUSA_ADD_LIBRARY(${LIBRARY_NAME} ${LIBRARY_TYPE} ${LIBRARY_FILES})
    ELSE()
        CUDA_ADD_LIBRARY(${LIBRARY_NAME} ${LIBRARY_TYPE} ${LIBRARY_FILES})
    ENDIF()
    VERSE_SET_OUTPUT_NAME(${LIBRARY_NAME})

    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES DEBUG_POSTFIX "${CMAKE_DEBUG_POSTFIX}")
    SET_TARGET_PROPERTIES(${LIBRARY_NAME} PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/lib"
                                                     LIBRARY_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/lib"
                                                     RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_BINARY_DIR}/bin"
                                                     RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_BINARY_DIR}/bin")

    TARGET_INCLUDE_DIRECTORIES(${LIBRARY_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${LIBRARY_NAME} ${EXTERNAL_LIBRARIES})

    IF("${LIBRARY_TYPE}" STREQUAL "SHARED" AND INSTALL_PLUGINDIR)
        ADD_CUSTOM_COMMAND(TARGET ${LIBRARY_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${PROJECT_BINARY_DIR}/${INSTALL_PLUGINDIR}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${LIBRARY_NAME}>"
                    "${PROJECT_BINARY_DIR}/${INSTALL_PLUGINDIR}/$<TARGET_FILE_NAME:${LIBRARY_NAME}>"
            VERBATIM)
    ENDIF()

ENDMACRO(NEW_CUDA_PLUGIN)

MACRO(FIND_DEPENDENCE_EX DEP_NAME INCLUDE_NAMES LIB_NAMES INC_PATH_POSTFIX BE_QUITE)

    SET(${DEP_NAME}_FOUND FALSE)
    SET(${DEP_NAME}_FEATURE_ENABLED ON CACHE BOOL "Enable to search for ${DEP_NAME} dependencies")
    IF(${DEP_NAME}_FEATURE_ENABLED)
        SET(USR_SEARCH_PATH /usr)
        SET(VERSE_DEP_DEFAULT_PATH_OPT "")
        # Cross-compiled targets must not pick up host /usr headers and libraries
        IF(USE_WASM_OPTIONS OR ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "OHOS")
            SET(USR_SEARCH_PATH ${THIRDPARTY_ROOT})
            IF(CMAKE_SYSTEM_NAME STREQUAL "OHOS")
                # Also ignore CMake's default host search paths on Linux build hosts
                SET(VERSE_DEP_DEFAULT_PATH_OPT NO_DEFAULT_PATH)
            ENDIF()
        ENDIF()

        SET(VERSE_DEP_INC_POSTFIX_LIST "${INC_PATH_POSTFIX}")
        IF(NOT "${INC_PATH_POSTFIX}" STREQUAL "")
            LIST(LENGTH VERSE_DEP_INC_POSTFIX_LIST INC_LIST_LENGTH)
            IF(INC_LIST_LENGTH EQUAL 0)
                FIND_PATH(${DEP_NAME}_INCLUDE_DIR ${INCLUDE_NAMES}
                    PATHS ${THIRDPARTY_ROOT}/include/${INC_PATH_POSTFIX}
                    ${USR_SEARCH_PATH}/include/${INC_PATH_POSTFIX}
                    ${USR_SEARCH_PATH}/local/include/${INC_PATH_POSTFIX}
                    NO_CMAKE_FIND_ROOT_PATH ${VERSE_DEP_DEFAULT_PATH_OPT}
                )
            ELSE(INC_LIST_LENGTH EQUAL 0)
                SET(${DEP_NAME}_INCLUDE_DIR "")
                FOREACH(INC_ITEM IN LISTS VERSE_DEP_INC_POSTFIX_LIST)
                    SET(VERSE_PREFIX_SUFFIXED_INC_DIRS "")
                    FOREACH(VERSE_PREFIX_ITEM IN LISTS VERSE_PREFIX_INCLUDE_DIRS)
                        LIST(APPEND VERSE_PREFIX_SUFFIXED_INC_DIRS "${VERSE_PREFIX_ITEM}/${INC_ITEM}")
                    ENDFOREACH()
                    FIND_PATH(TEMP_RESULT ${INCLUDE_NAMES}
                        HINTS ${VERSE_PREFIX_SUFFIXED_INC_DIRS}
                        PATHS ${THIRDPARTY_ROOT}/include/${INC_ITEM}
                        ${USR_SEARCH_PATH}/include/${INC_ITEM}
                        ${USR_SEARCH_PATH}/local/include/${INC_ITEM}
                        NO_CMAKE_FIND_ROOT_PATH ${VERSE_DEP_DEFAULT_PATH_OPT}
                    )

                    IF(TEMP_RESULT)
                        SET(${DEP_NAME}_INCLUDE_DIR ${TEMP_RESULT})
                        UNSET(TEMP_RESULT CACHE)
                        BREAK()
                    ENDIF()
                    UNSET(TEMP_RESULT CACHE)
                ENDFOREACH()
            ENDIF(INC_LIST_LENGTH EQUAL 0)
        ELSE()
            FIND_PATH(${DEP_NAME}_INCLUDE_DIR ${INCLUDE_NAMES}
                HINTS ${VERSE_PREFIX_INCLUDE_DIRS}
                PATHS ${THIRDPARTY_ROOT}/include
                ${USR_SEARCH_PATH}/include ${USR_SEARCH_PATH}/local/include
                NO_CMAKE_FIND_ROOT_PATH ${VERSE_DEP_DEFAULT_PATH_OPT}
            )
        ENDIF()

        IF(NOT "${LIB_NAMES}" STREQUAL "")
            # Search package prefix (e.g. vcpkg) first, so that its installed libraries
            # (including static *.a archives) take precedence over system ones.
            FIND_PATH(${DEP_NAME}_LIB_DIR ${LIB_NAMES}
                PATHS ${VERSE_PREFIX_LIB_DIRS} NO_DEFAULT_PATH)
            IF(NOT ${DEP_NAME}_LIB_DIR)
                FIND_PATH(${DEP_NAME}_LIB_DIR ${LIB_NAMES}
                    PATHS ${THIRDPARTY_ROOT}/lib ${USR_SEARCH_PATH}/lib
                    ${USR_SEARCH_PATH}/${FIND_LIB_POSTFIX} ${USR_SEARCH_PATH}/lib/${FIND_SUBLIB_POSTFIX}
                    ${USR_SEARCH_PATH}/local/lib ${USR_SEARCH_PATH}/local/${FIND_LIB_POSTFIX}
                    NO_CMAKE_FIND_ROOT_PATH ${VERSE_DEP_DEFAULT_PATH_OPT})
            ENDIF()

            IF(${DEP_NAME}_INCLUDE_DIR AND ${DEP_NAME}_LIB_DIR)
                # Don't add *_INCLUDE_DIR here, to avoid too many confusingly global include paths
                # But we have to add *_LINK_DIR so to ensure we can always find dependencies of libraries
                LINK_DIRECTORIES(${${DEP_NAME}_LIB_DIR})
                SET(${DEP_NAME}_FOUND TRUE)
            ELSE(${DEP_NAME}_INCLUDE_DIR AND ${DEP_NAME}_LIB_DIR)
                IF(NOT ${BE_QUITE})
                    MESSAGE("[osgVerse] Dependency ${DEP_NAME} not found. Some functionalities will be ignored.")
                ENDIF()
            ENDIF(${DEP_NAME}_INCLUDE_DIR AND ${DEP_NAME}_LIB_DIR)
        ELSE()
            IF(${DEP_NAME}_INCLUDE_DIR)
                SET(${DEP_NAME}_FOUND TRUE)
            ELSE(${DEP_NAME}_INCLUDE_DIR)
                IF(NOT ${BE_QUITE})
                    MESSAGE("[osgVerse] Dependency ${DEP_NAME} not found. Some functionalities will be ignored.")
                ENDIF()
            ENDIF(${DEP_NAME}_INCLUDE_DIR)
        ENDIF()
    ENDIF(${DEP_NAME}_FEATURE_ENABLED)

    IF(${DEP_NAME}_FOUND)
        SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_DEPENDENCIES "${DEP_NAME}")
    ENDIF()

ENDMACRO(FIND_DEPENDENCE_EX)

MACRO(FIND_DEPENDENCE DEP_NAME INCLUDE_NAMES LIB_NAMES INC_PATH_POSTFIX)

    FIND_DEPENDENCE_EX("${DEP_NAME}" "${INCLUDE_NAMES}" "${LIB_NAMES}" "${INC_PATH_POSTFIX}" FALSE)

ENDMACRO(FIND_DEPENDENCE)

MACRO(USE_MSVC_DEBUGGER EXECUTABLE_NAME PATH_ENV)

    IF(MSVC)
        SET_TARGET_PROPERTIES(${EXECUTABLE_NAME} PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_INSTALL_PREFIX}/bin")
        IF("${CMAKE_VERSION}" VERSION_GREATER 3.12)
            STRING(REPLACE "\\" "/" SAFE_PATH_ENV "${PATH_ENV}")
            SET_TARGET_PROPERTIES(${EXECUTABLE_NAME} PROPERTIES VS_DEBUGGER_ENVIRONMENT "PATH=${SAFE_PATH_ENV}")
        ENDIF()
    ENDIF(MSVC)

ENDMACRO(USE_MSVC_DEBUGGER)

MACRO(USE_STATIC_RUNTIME)

    IF(MSVC)
        FOREACH(FLAG_VAR
                CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE
                CMAKE_CXX_FLAGS_MINSIZEREL CMAKE_CXX_FLAGS_RELWITHDEBINFO)
            IF(${FLAG_VAR} MATCHES "/MD")
                STRING(REGEX REPLACE "/MD" "/MT" ${FLAG_VAR} "${${FLAG_VAR}}")
            ENDIF(${FLAG_VAR} MATCHES "/MD")
        ENDFOREACH(FLAG_VAR)
    ENDIF(MSVC)

ENDMACRO(USE_STATIC_RUNTIME)

MACRO(CHECK_CUDA_FEATURE_CODE)

    FIND_PROGRAM(NVIDIA_SMI nvidia-smi)
    IF(NOT NVIDIA_SMI)
        MESSAGE(STATUS "Notice: nvidia-smi not found, use default feature code")
    ELSE()
        EXECUTE_PROCESS(
            COMMAND ${NVIDIA_SMI} --query-gpu=compute_cap --format=csv,noheader
            OUTPUT_VARIABLE CAP_OUTPUT OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET RESULT_VARIABLE SMI_RESULT)
    
        IF(NOT SMI_RESULT EQUAL 0 OR NOT CAP_OUTPUT)
            MESSAGE(STATUS "Notice: nvidia-smi failed to run, use default feature code")
        ELSE()
            STRING(REGEX MATCH "^([0-9]+)\\.([0-9]+)" _ ${CAP_OUTPUT})
            IF(CMAKE_MATCH_1 AND CMAKE_MATCH_2)
                MATH(EXPR ARCH "${CMAKE_MATCH_1} * 10 + ${CMAKE_MATCH_2}")
                SET(CUDA_GPU_FEATURE_CODE ${ARCH})
            ENDIF()
        ENDIF()
    ENDIF()

ENDMACRO(CHECK_CUDA_FEATURE_CODE)

# mthreads-gmi/mthreads-smi do not report the compute capability, so compile and
# run a tiny driver-API probe at configure time. Falls back to the previous
# default (mp_21, MTT S80/S3000) when no device or compiler is available.
MACRO(CHECK_MUSA_FEATURE_CODE)

    SET(MUSA_GPU_FEATURE_CODE 21)
    IF(CMAKE_CROSSCOMPILING OR NOT MUSA_TOOLKIT_INCLUDE OR NOT MUSA_MUSA_LIBRARY)
        MESSAGE(STATUS "Notice: cannot detect MUSA feature code, use default mp_${MUSA_GPU_FEATURE_CODE}")
    ELSE()
        SET(_musa_probe_dir "${CMAKE_BINARY_DIR}/CMakeFiles/verse_musa_probe")
        FILE(MAKE_DIRECTORY "${_musa_probe_dir}")
        FILE(WRITE "${_musa_probe_dir}/probe.cpp"
"#include <musa.h>
#include <stdio.h>
int main() {
    MUdevice dev = 0; int major = 0, minor = 0, count = 0;
    if (muInit(0) != MUSA_SUCCESS || muDeviceGetCount(&count) != MUSA_SUCCESS || count < 1) return 1;
    if (muDeviceGet(&dev, 0) != MUSA_SUCCESS) return 1;
    if (muDeviceGetAttribute(&major, MU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, dev) != MUSA_SUCCESS) return 1;
    if (muDeviceGetAttribute(&minor, MU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, dev) != MUSA_SUCCESS) return 1;
    printf(\"%d%d\\n\", major, minor);
    return 0;
}
")
        EXECUTE_PROCESS(
            COMMAND ${CMAKE_CXX_COMPILER} "${_musa_probe_dir}/probe.cpp"
                    -o "${_musa_probe_dir}/probe" -I${MUSA_TOOLKIT_INCLUDE} ${MUSA_MUSA_LIBRARY}
            RESULT_VARIABLE _musa_probe_compile
            OUTPUT_QUIET ERROR_QUIET)
        IF(_musa_probe_compile EQUAL 0)
            EXECUTE_PROCESS(
                COMMAND "${_musa_probe_dir}/probe"
                OUTPUT_VARIABLE _musa_probe_output OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET RESULT_VARIABLE _musa_probe_run TIMEOUT 30)
            FILE(REMOVE "${_musa_probe_dir}/probe.cpp" "${_musa_probe_dir}/probe")
            IF(_musa_probe_run EQUAL 0 AND _musa_probe_output MATCHES "^([0-9])([0-9]+)$")
                MATH(EXPR ARCH "${CMAKE_MATCH_1} * 10 + ${CMAKE_MATCH_2}")
                SET(MUSA_GPU_FEATURE_CODE ${ARCH})
            ELSE()
                MESSAGE(STATUS "Notice: no usable MUSA device for feature code detection, use default mp_${MUSA_GPU_FEATURE_CODE}")
            ENDIF()
        ELSE()
            MESSAGE(STATUS "Notice: MUSA feature code probe did not compile, use default mp_${MUSA_GPU_FEATURE_CODE}")
        ENDIF()
    ENDIF()

ENDMACRO(CHECK_MUSA_FEATURE_CODE)
