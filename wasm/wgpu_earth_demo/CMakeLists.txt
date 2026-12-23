#
# osgVerse's Earth + OSGB demo rendered with WebGPU instead of WebGL 2.
#
# Same standalone-project structure as wasm/wgpu_simple_demo: a WebGPU build
# links different libraries than the WebGL 2 build configured by osgverse/CMakeLists.txt
# (every gl*() call resolves to gles-on-webgpu's libGLESv2_EGL.a, and Emscripten's
# GL emulation switches must not be passed).
#
# Inputs (all passed by Setup.sh or on the cmake command line):
#   ANGLE_WASM_ROOT  gles-on-webgpu wasm SDK (include/ + lib/*.a)
#   OSG_SDK          OpenSceneGraph installation built against that SDK
#   VERSE_BUILD      osgVerse build tree (contains lib/libosgVerse*.a)
#   OSGVERSE_SRC     osgVerse source tree (for the pipeline/ headers)
#   THIRDPARTY_WASM  freetype / jpeg / png / zlib built for wasm
#

CMAKE_MINIMUM_REQUIRED(VERSION 3.13)
PROJECT(osgverse_wgpu_earth_demo LANGUAGES C CXX)

SET(CMAKE_CXX_STANDARD 17)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)

FOREACH(_var ANGLE_WASM_ROOT OSG_SDK VERSE_BUILD OSGVERSE_SRC THIRDPARTY_WASM)
    IF(NOT ${_var})
        MESSAGE(FATAL_ERROR "[wgpu_earth_demo] ${_var} must be passed by Setup.sh")
    ENDIF()
ENDFOREACH()

IF(NOT EMSCRIPTEN)
    MESSAGE(FATAL_ERROR "[wgpu_earth_demo] this project is meant to be built with the Emscripten toolchain")
ENDIF()

SET(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out")
SET(CMAKE_EXECUTABLE_SUFFIX ".html")

SET(CANVAS_WIDTH 960)
SET(CANVAS_HEIGHT 640)
SET(PAGE_TITLE "osgVerse Earth + OSGB on WebGPU")
SET(PAGE_HEADING "osgVerse / OpenSceneGraph &mdash; Earth + OSGB over WebGPU")
SET(PAGE_DESC "NASA GIBS WMTS globe and local ContextCapture OSGB tiles rendered by the browser's WebGPU through gles-on-webgpu.")
CONFIGURE_FILE("${OSGVERSE_SRC}/wasm/shared/wgpu_shell.html.in"
               "${CMAKE_CURRENT_BINARY_DIR}/shell.html" @ONLY)

INCLUDE("${OSGVERSE_SRC}/wasm/shared/wgpu_demo_common.cmake")

SET(VERSE_WASM_TILE_DATA_DIR "${OSGVERSE_SRC}/assets/models/TileData" CACHE PATH
    "OSGB tile dataset (metadata.xml + Tile_*) preloaded into the Earth WebGPU demo")
SET(_preload_flags "--preload-file=${OSGVERSE_SRC}/assets/shaders@assets/shaders")
IF(EXISTS "${VERSE_WASM_TILE_DATA_DIR}/metadata.xml" AND EXISTS "${VERSE_WASM_TILE_DATA_DIR}/Tile_1/Tile_1.osgb")
    LIST(APPEND _preload_flags
        "--preload-file=${VERSE_WASM_TILE_DATA_DIR}@assets/models/TileData")
    MESSAGE(STATUS "[wgpu_earth_demo] preloading OSGB data from ${VERSE_WASM_TILE_DATA_DIR}")
ELSE()
    MESSAGE(STATUS "[wgpu_earth_demo] OSGB demo data not found; it will be requested from assets/models/TileData")
ENDIF()

ADD_EXECUTABLE(osgVerse_WebGPUEarth webgpu_earth.cpp)
wgpu_demo_configure(osgVerse_WebGPUEarth
    VERSE_PLUGINS verse_tiles verse_ogc verse_web verse_ktx
    OSG_PLUGINS jpeg)

OPTION(WEBGPU_OFFSCREEN "Render into an EGL pbuffer and dump PNG frames to MEMFS (headless verification)" OFF)
IF(WEBGPU_OFFSCREEN)
    TARGET_COMPILE_DEFINITIONS(osgVerse_WebGPUEarth PRIVATE WEBGPU_OFFSCREEN)
ENDIF(WEBGPU_OFFSCREEN)

IF(WEBGPU_DEBUG)
    TARGET_COMPILE_OPTIONS(osgVerse_WebGPUEarth PRIVATE -O0 -g)
ENDIF(WEBGPU_DEBUG)

TARGET_LINK_OPTIONS(osgVerse_WebGPUEarth PRIVATE
    "--shell-file=${CMAKE_CURRENT_BINARY_DIR}/shell.html"
    ${_preload_flags}
    "--use-port=emdawnwebgpu"
    "-sASYNCIFY"
    # Same yielding import as the WebGL WASM build (readerwriter/Utilities.cpp): remote
    # tile/asset fetches wait by suspending until the next animation frame.
    "-sASYNCIFY_IMPORTS=[\"emscripten_sleep_using_raf\"]"
    "-sASYNCIFY_STACK_SIZE=1048576"
    "-sALLOW_MEMORY_GROWTH"
    "-sINITIAL_MEMORY=268435456"
    "-sSTACK_SIZE=8388608"
    "-sENVIRONMENT=web"
    "-sWASM_BIGINT"
    "-sFETCH=1"
    "-sUSE_SDL=2"
    "-pthread"
    # osgVerse's libraries are compiled with OpenMP; link its runtime explicitly.
    "-fopenmp=libomp"
    # The offscreen build reads frames back through Module.FS.
    "-sEXPORTED_RUNTIME_METHODS=FS"
    # DatabasePager workers + async fetch need more than the default 0-size pool.
    "-sPTHREAD_POOL_SIZE=8")

SET_PROPERTY(TARGET osgVerse_WebGPUEarth APPEND PROPERTY LINK_DEPENDS
             "${OSGVERSE_SRC}/wasm/shared/wgpu_shell.html.in")

IF(WEBGPU_DEBUG)
    TARGET_LINK_OPTIONS(osgVerse_WebGPUEarth PRIVATE "-g" "-sASSERTIONS=2")
ENDIF(WEBGPU_DEBUG)

ADD_CUSTOM_COMMAND(TARGET osgVerse_WebGPUEarth POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo
            "[wgpu_earth_demo] ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/osgVerse_WebGPUEarth.html"
    VERBATIM)
