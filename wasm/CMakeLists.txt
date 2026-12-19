IF(VERSE_STATIC_BUILD)
    GET_PROPERTY(PLUGIN_LIBRARIES_TO_LINK GLOBAL PROPERTY VERSE_PLUGIN_LIBRARIES)
    SET(EXTERNAL_LIBRARIES ${EXTERNAL_LIBRARIES} ${PLUGIN_LIBRARIES_TO_LINK})

    IF(VERSE_USE_OSG_STATIC)
        SET(OSGPLUGIN_LIBRARIES osgdb_glsl osgdb_trans osgdb_rot osgdb_scale osgdb_osg osgdb_rgb osgdb_bmp)
        SET(OSGPLUGIN_LIBRARIES ${OSGPLUGIN_LIBRARIES}
            osgdb_deprecated_osg osgdb_deprecated_osgsim osgdb_deprecated_osgtext
            osgdb_deprecated_osgviewer osgdb_deprecated_osgterrain)
        SET(OSGPLUGIN_LIBRARIES ${OSGPLUGIN_LIBRARIES}
            osgdb_serializers_osg osgdb_serializers_osgtext osgdb_serializers_osgterrain osgdb_serializers_osgsim)
        SET(EXTERNAL_LIBRARIES ${EXTERNAL_LIBRARIES} ${OSGPLUGIN_LIBRARIES})
    ENDIF(VERSE_USE_OSG_STATIC)
ENDIF(VERSE_STATIC_BUILD)

SET(WASM_FLAGS_EX "-s GL_PREINITIALIZED_CONTEXT=1 -s GL_POOL_TEMP_BUFFERS=0 -s OFFSCREEN_FRAMEBUFFER=1")
IF(VERSE_WASM_USE_PTHREAD)
    # The pool is started before main() by default, so its size directly delays the startup.
    # Using the reported core count avoids creating useless idle workers on small machines.
    # PTHREAD_POOL_DELAY_LOAD is not used here: osgVerse blocks on created threads (pthread_join),
    # which may deadlock if the pool is still being set up in background
    STRING(APPEND WASM_FLAGS_EX " -pthread -s PTHREAD_POOL_SIZE=navigator.hardwareConcurrency -s WASM_BIGINT -s ASYNCIFY_STACK_SIZE=24576")
ENDIF(VERSE_WASM_USE_PTHREAD)

# https://emscripten.org/docs/optimizing/Optimizing-WebGL.html
IF(VERSE_USE_EXTERNAL_GLES3)
    # WebGL2 Browser Compatibility:
    # - IE     : none
    # - Edge   : 79.0
    # - Chrome : 56.0
    # - Firefox: 51.0
    # - Safari : 15.6 (iOS ver 15.2)
    # - Android: 97.0
    STRING(APPEND WASM_FLAGS_EX " -s MIN_WEBGL_VERSION=2 -s MAX_WEBGL_VERSION=2 -s FULL_ES3")
    SET(VERSE_WEBGL_NAME "webgl2")
ELSE()
    # WebGL1 Browser Compatibility:
    # - IE     : 11.0
    # - Edge   : 12.0
    # - Chrome : 8.0
    # - Firefox: 4.0
    # - Safari : 5.1 (iOS ver 8.1)
    # - Android: 97.0
    STRING(APPEND WASM_FLAGS_EX " -s MIN_WEBGL_VERSION=1 -s MAX_WEBGL_VERSION=2 -s FULL_ES2")
    SET(VERSE_WEBGL_NAME "webgl")
ENDIF()

CONFIGURE_FILE(shell.html.in "${CMAKE_CURRENT_BINARY_DIR}/shell.html" @ONLY)
FILE(COPY "${CMAKE_SOURCE_DIR}/assets/shaders" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")
SET(WASM_FLAGS0 "--preload-file ${CMAKE_CURRENT_BINARY_DIR}/assets@assets --shell-file ${CMAKE_CURRENT_BINARY_DIR}/shell.html")
SET(WASM_FLAGS1 "-s ASYNCIFY_IMPORTS=[\"emscripten_sleep_using_raf\"] -s USE_SDL=2 -s FETCH=1 -s WASM=1 -s ASYNCIFY=1")
IF(EMSCRIPTEN_VERSION VERSION_GREATER_EQUAL "4")
    STRING(APPEND WASM_FLAGS1 " -s MALLOC=emmalloc -s EXPORTED_FUNCTIONS=\"['_realloc', '_emscripten_builtin_realloc', '_main']\"")
ENDIF()

# https://developer.chrome.com/blog/faster-wasm-debugging
# Memory: the engine loads and unloads data dynamically, so keep a small initial heap and let it
# grow. Note MAXIMUM_MEMORY is only meaningful together with ALLOW_MEMORY_GROWTH
SET(WASM_FLAGS2 "")
IF(BUILD_WASM_64)
    STRING(APPEND WASM_FLAGS2 " -s MEMORY64=1")
ENDIF()
STRING(APPEND WASM_FLAGS2 " -s INITIAL_MEMORY=${VERSE_WASM_INITIAL_MEMORY} -s MAXIMUM_MEMORY=${VERSE_WASM_MAX_MEMORY}")
IF(VERSE_WASM_MEMORY_GROWTH)
    STRING(APPEND WASM_FLAGS2 " -s ALLOW_MEMORY_GROWTH=1 -Wno-pthreads-mem-growth")
ENDIF()

# The optimization level of the link step must follow CMAKE_BUILD_TYPE, which already drives the
# compile flags of all libraries. Otherwise wasm-opt / binaryen passes are skipped (at -O0), and
# the whole program stays unoptimized while debug info and assertions still cost a lot
IF(VERSE_WASM_OPTIMIZE_SIZE)
    STRING(APPEND WASM_FLAGS2 " -Oz -s ASSERTIONS=0")
ELSEIF(CMAKE_BUILD_TYPE MATCHES "Debug")
    STRING(APPEND WASM_FLAGS2 " -O0 -g -gsource-map -s ASSERTIONS=2 ${VERSE_WASM_SANITIZE_FLAGS}")
ELSE()
    STRING(APPEND WASM_FLAGS2 " -O3 -s ASSERTIONS=0")
ENDIF()

# Compress the generated WASM outputs (xxx.html / .js / .wasm / .data), so that a web server can
# serve them with "Content-Encoding" and browsers will decompress them automatically, without any
# change in HTML or the loader script (see wasm/run_webserver.py for the server-side part).
# The original files are always kept, which helps local debugging and other web servers.
SET(VERSE_WASM_OUTPUT_FORMAT "gz" CACHE STRING
    "Compression format of WASM outputs: gz (default) / brotli / empty to disable it")
STRING(TOLOWER "${VERSE_WASM_OUTPUT_FORMAT}" VERSE_WASM_OUTPUT_FORMAT_LC)

SET(WASM_OUTPUT_COMPRESSOR "")
SET(WASM_OUTPUT_COMPRESS_ARGS "")
IF(VERSE_WASM_OUTPUT_FORMAT_LC STREQUAL "gz")
    FIND_PROGRAM(GZIP_EXECUTABLE NAMES gzip)
    SET(WASM_OUTPUT_COMPRESSOR "${GZIP_EXECUTABLE}")
    SET(WASM_OUTPUT_COMPRESS_ARGS -9 -k -f)
    SET(WASM_OUTPUT_TOOL_NAME "gzip")
ELSEIF(VERSE_WASM_OUTPUT_FORMAT_LC STREQUAL "brotli")
    FIND_PROGRAM(BROTLI_EXECUTABLE NAMES brotli)
    SET(WASM_OUTPUT_COMPRESSOR "${BROTLI_EXECUTABLE}")
    SET(WASM_OUTPUT_COMPRESS_ARGS -q 11 -k -f)
    SET(WASM_OUTPUT_TOOL_NAME "brotli")
ELSEIF(VERSE_WASM_OUTPUT_FORMAT_LC STREQUAL "")
    MESSAGE(STATUS "[osgVerse] WASM outputs will not be compressed")
ELSE()
    MESSAGE(STATUS "[osgVerse] Unknown VERSE_WASM_OUTPUT_FORMAT '${VERSE_WASM_OUTPUT_FORMAT}', no compression will be applied")
ENDIF()

IF(WASM_OUTPUT_TOOL_NAME AND NOT WASM_OUTPUT_COMPRESSOR)
    MESSAGE(STATUS "[osgVerse] Compressor ${WASM_OUTPUT_TOOL_NAME} is not found, WASM outputs will not be compressed")
ENDIF()

# Post-process the built WASM outputs, which should be called after NEW_EXECUTABLE() of your target
FUNCTION(WASM_POST_OUTPUT TARGET)
    IF(NOT WASM_OUTPUT_COMPRESSOR)
        RETURN()
    ENDIF()
    SET(OUTPUT_PREFIX "$<TARGET_FILE_DIR:${TARGET}>/$<TARGET_FILE_BASE_NAME:${TARGET}>")
    ADD_CUSTOM_COMMAND(TARGET ${TARGET} POST_BUILD
        COMMAND ${WASM_OUTPUT_COMPRESSOR} ${WASM_OUTPUT_COMPRESS_ARGS}
                "${OUTPUT_PREFIX}.html" "${OUTPUT_PREFIX}.js"
                "${OUTPUT_PREFIX}.wasm" "${OUTPUT_PREFIX}.data"
        COMMENT "[osgVerse] Compressing outputs of ${TARGET} in ${VERSE_WASM_OUTPUT_FORMAT} format"
        VERBATIM)
ENDFUNCTION()

ADD_SUBDIRECTORY(pbr_demo)
ADD_SUBDIRECTORY(script_demo)
ADD_SUBDIRECTORY(earth_demo)
ADD_SUBDIRECTORY(gaussian_demo)
ADD_SUBDIRECTORY(osgearth_demo)
