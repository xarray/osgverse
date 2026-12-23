#
# osgVerse's 3D Gaussian Splatting demo rendered with WebGPU instead of WebGL 2.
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
PROJECT(osgverse_wgpu_gaussian_demo LANGUAGES C CXX)

SET(CMAKE_CXX_STANDARD 17)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)

FOREACH(_var ANGLE_WASM_ROOT OSG_SDK VERSE_BUILD OSGVERSE_SRC THIRDPARTY_WASM)
    IF(NOT ${_var})
        MESSAGE(FATAL_ERROR "[wgpu_gaussian_demo] ${_var} must be passed by Setup.sh")
    ENDIF()
ENDFOREACH()

IF(NOT EMSCRIPTEN)
    MESSAGE(FATAL_ERROR "[wgpu_gaussian_demo] this project is meant to be built with the Emscripten toolchain")
ENDIF()

SET(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/out")
SET(CMAKE_EXECUTABLE_SUFFIX ".html")

SET(CANVAS_WIDTH 960)
SET(CANVAS_HEIGHT 640)
SET(PAGE_TITLE "osgVerse Gaussian Splatting on WebGPU")
SET(PAGE_HEADING "osgVerse / OpenSceneGraph &mdash; Gaussian Splatting over WebGPU")
SET(PAGE_DESC "3D Gaussian Splatting (TEX2D instancing) rendered by the browser's WebGPU through gles-on-webgpu.")
CONFIGURE_FILE("${OSGVERSE_SRC}/wasm/shared/wgpu_shell.html.in"
               "${CMAKE_CURRENT_BINARY_DIR}/shell.html" @ONLY)

INCLUDE("${OSGVERSE_SRC}/wasm/shared/wgpu_demo_common.cmake")

SET(VERSE_WASM_GAUSSIAN_MODEL "${OSGVERSE_SRC}/assets/models/3dgs_parrot.splat" CACHE FILEPATH
    "Gaussian splat model preloaded into the Gaussian WebGPU demo")
IF(NOT EXISTS "${VERSE_WASM_GAUSSIAN_MODEL}")
    MESSAGE(FATAL_ERROR "[wgpu_gaussian_demo] Gaussian model not found: ${VERSE_WASM_GAUSSIAN_MODEL}")
ENDIF()

ADD_EXECUTABLE(osgVerse_WebGPUGaussian webgpu_gaussian.cpp)
wgpu_demo_configure(osgVerse_WebGPUGaussian
    VERSE_PLUGINS verse_3dgs)

OPTION(WEBGPU_OFFSCREEN "Render into an EGL pbuffer and dump PNG frames to MEMFS (headless verification)" OFF)
IF(WEBGPU_OFFSCREEN)
    TARGET_COMPILE_DEFINITIONS(osgVerse_WebGPUGaussian PRIVATE WEBGPU_OFFSCREEN)
ENDIF(WEBGPU_OFFSCREEN)

IF(WEBGPU_DEBUG)
    TARGET_COMPILE_OPTIONS(osgVerse_WebGPUGaussian PRIVATE -O0 -g)
ENDIF(WEBGPU_DEBUG)

TARGET_LINK_OPTIONS(osgVerse_WebGPUGaussian PRIVATE
    "--shell-file=${CMAKE_CURRENT_BINARY_DIR}/shell.html"
    "--preload-file=${OSGVERSE_SRC}/assets/shaders@assets/shaders"
    "--preload-file=${VERSE_WASM_GAUSSIAN_MODEL}@assets/models/3dgs_parrot.splat"
    "--use-port=emdawnwebgpu"
    "-sASYNCIFY"
    # Same yielding import as the WebGL WASM build (readerwriter/Utilities.cpp).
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
    # The Gaussian sorter creates one worker thread; leave a small pool.
    "-sPTHREAD_POOL_SIZE=4")

SET_PROPERTY(TARGET osgVerse_WebGPUGaussian APPEND PROPERTY LINK_DEPENDS
             "${OSGVERSE_SRC}/wasm/shared/wgpu_shell.html.in")

IF(WEBGPU_DEBUG)
    TARGET_LINK_OPTIONS(osgVerse_WebGPUGaussian PRIVATE "-g" "-sASSERTIONS=2")
ENDIF(WEBGPU_DEBUG)

ADD_CUSTOM_COMMAND(TARGET osgVerse_WebGPUGaussian POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo
            "[wgpu_gaussian_demo] ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/osgVerse_WebGPUGaussian.html"
    VERBATIM)
