# Native module for the osgVerse HarmonyOS demos.
#
# It links against the osgVerse + OSG libraries built by Setup.bat (mode 6) in
# ../../../../build/sdk_harmony. The OHOS toolchain, sysroot and NAPI libraries
# are supplied by the DevEco Studio / HarmonyOS SDK automatically.
CMAKE_MINIMUM_REQUIRED(VERSION 3.10)
PROJECT(osgverse_ohos_demo)

SET(CMAKE_CXX_STANDARD 14)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

# Repository root is five levels above this CMakeLists.txt:
#   harmony/entry/src/main/cpp -> <repo>/harmony/entry/src/main/cpp
#
# Setup.bat (mode 6) builds the osgVerse/OSG SDK for the OHOS ABI selected by
# OHOS_ABI. arm64 keeps the historical unsuffixed directory; every other ABI
# uses an ABI-suffixed one. DevEco's OHOS toolchain exports OHOS_ARCH when it
# builds the native module for each entry in abiFilters, so we pick the matching
# SDK automatically. The ENV{OHOS_ABI} fallback helps when configuring by hand.
IF(NOT DEFINED OHOS_ARCH OR "${OHOS_ARCH}" STREQUAL "")
    IF(NOT "$ENV{OHOS_ABI}" STREQUAL "")
        SET(OHOS_ARCH "$ENV{OHOS_ABI}")
    ELSE()
        SET(OHOS_ARCH "arm64-v8a")
    ENDIF()
ENDIF()
MESSAGE(STATUS "[osgVerse] OHOS_ARCH: ${OHOS_ARCH}")

IF("${OHOS_ARCH}" STREQUAL "arm64-v8a")
    SET(OSGVERSE_SDK_NAME "sdk_harmony")
    SET(OHOS_STL_ARCH "aarch64-linux-ohos")
ELSEIF("${OHOS_ARCH}" STREQUAL "armeabi-v7a")
    SET(OSGVERSE_SDK_NAME "sdk_harmonyarmeabi-v7a")
    SET(OHOS_STL_ARCH "arm-linux-ohos")
ELSEIF("${OHOS_ARCH}" STREQUAL "x86_64")
    SET(OSGVERSE_SDK_NAME "sdk_harmonyx86_64")
    SET(OHOS_STL_ARCH "x86_64-linux-ohos")
ELSE()
    MESSAGE(FATAL_ERROR "[osgVerse] Unsupported OHOS_ARCH: ${OHOS_ARCH}")
ENDIF()

GET_FILENAME_COMPONENT(OSGVERSE_SDK "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../build/${OSGVERSE_SDK_NAME}" ABSOLUTE)
GET_FILENAME_COMPONENT(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../" ABSOLUTE)
MESSAGE(STATUS "[osgVerse] Using SDK: ${OSGVERSE_SDK}")

INCLUDE_DIRECTORIES(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${REPO_ROOT}
    ${OSGVERSE_SDK}/include
    # wasm/shared/*.h use unprefixed <pipeline/...>, <readerwriter/...> includes
    ${OSGVERSE_SDK}/include/osgVerse
)

LINK_DIRECTORIES(${OSGVERSE_SDK}/lib ${OSGVERSE_SDK}/lib/osgPlugins-3.6.5)

# Stage the prebuilt OSG / osgVerse shared libraries (plus the OHOS C++ and
# OpenMP runtimes) into the HAP's native-libs directory so hvigor packages them.
# Symlinks are dereferenced into their SONAME-named files via cmake -E copy.
SET(OHOS_STL_LIB_DIR "$ENV{OHOS_SDK_HOME}/native/llvm/lib/${OHOS_STL_ARCH}")
IF(NOT EXISTS "${OHOS_STL_LIB_DIR}/libomp.so")
    SET(OHOS_STL_LIB_DIR "$ENV{DEVECO_SDK_HOME}/default/openharmony/native/llvm/lib/${OHOS_STL_ARCH}")
ENDIF()
IF(NOT EXISTS "${OHOS_STL_LIB_DIR}/libomp.so")
    # Fall back to a path relative to the C++ compiler (the OHOS NDK toolchain)
    GET_FILENAME_COMPONENT(OHOS_LLVM_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    GET_FILENAME_COMPONENT(OHOS_STL_LIB_DIR "${OHOS_LLVM_BIN_DIR}/../lib/${OHOS_STL_ARCH}" ABSOLUTE)
ENDIF()
SET(HAP_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../libs/${OHOS_ARCH}")
FILE(MAKE_DIRECTORY "${HAP_LIB_DIR}")
FILE(GLOB SDK_SO_FILES "${OSGVERSE_SDK}/lib/*.so*")
FOREACH(SO_FILE ${SDK_SO_FILES})
    GET_FILENAME_COMPONENT(SO_FILE_NAME "${SO_FILE}" NAME)
    EXECUTE_PROCESS(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${SO_FILE}" "${HAP_LIB_DIR}/${SO_FILE_NAME}")
ENDFOREACH()
FOREACH(RUNTIME_SO libomp.so libc++_shared.so)
    IF(EXISTS "${OHOS_STL_LIB_DIR}/${RUNTIME_SO}")
        EXECUTE_PROCESS(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${OHOS_STL_LIB_DIR}/${RUNTIME_SO}" "${HAP_LIB_DIR}/${RUNTIME_SO}")
    ENDIF()
ENDFOREACH()

# Stage the OSG/osgVerse plugins required by the three demos. These live in
# lib/osgPlugins-* (no "lib" prefix) and are registered explicitly via
# USE_OSGPLUGIN() / USE_SERIALIZER_WRAPPER_LIBRARY() in OsgVerseRenderer.cpp,
# so they must be loaded at startup. Keep this list in sync with android/main.
SET(DEMO_PLUGIN_NAMES
    osgdb_glsl.so
    osgdb_osg.so
    osgdb_verse_gltf.so
    osgdb_verse_image.so
    osgdb_verse_3dgs.so
    osgdb_verse_ogc.so
    osgdb_verse_tiles.so
    osgdb_verse_ktx.so
    osgdb_verse_web.so
    osgdb_serializers_osg.so
    osgdb_serializers_osgsim.so
    osgdb_serializers_osgterrain.so
    osgdb_serializers_osgtext.so
)
SET(DEMO_PLUGIN_LIBS)
FOREACH(PLUGIN_NAME ${DEMO_PLUGIN_NAMES})
    FILE(GLOB PLUGIN_SO "${OSGVERSE_SDK}/lib/osgPlugins-*/${PLUGIN_NAME}")
    IF(NOT PLUGIN_SO)
        MESSAGE(FATAL_ERROR "[osgVerse] Missing plugin ${PLUGIN_NAME} in ${OSGVERSE_SDK}")
    ENDIF()
    LIST(GET PLUGIN_SO 0 PLUGIN_SO_PATH)
    EXECUTE_PROCESS(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${PLUGIN_SO_PATH}" "${HAP_LIB_DIR}/${PLUGIN_NAME}")
    # The plugin files have no "lib" prefix, so a plain -losgdb_* fails. Use
    # the linker's -l:<exact-filename> form; LINK_DIRECTORIES above makes the
    # DT_NEEDED entry the bare file name present in the HAP's libs/<abi>/.
    LIST(APPEND DEMO_PLUGIN_LIBS "-l:${PLUGIN_NAME}")
ENDFOREACH()
MESSAGE(STATUS "[osgVerse] Demo plugins: ${DEMO_PLUGIN_LIBS}")

ADD_LIBRARY(osgverse_ohos SHARED
    napi_init.cpp
    OsgVerseRenderer.cpp
    AssetExtractor.cpp
)

# ace_ndk.z provides the OH_NativeXComponent APIs, hilog_ndk.z the OHOS log,
# and the rest are the OSG / osgVerse libraries produced by the OHOS build.
TARGET_LINK_LIBRARIES(osgverse_ohos
    ace_napi.z
    ace_ndk.z
    hilog_ndk.z
    rawfile.z
    native_window
    EGL
    GLESv3
    osgVerseReaderWriter
    osgVerseWrappers
    osgViewer
    osgGA
    osgDB
    osgUtil
    osgText
    osg
    OpenThreads
    # Plugins for the three demos: -l:<exact-filename> form (no "lib" prefix)
    ${DEMO_PLUGIN_LIBS}
)
