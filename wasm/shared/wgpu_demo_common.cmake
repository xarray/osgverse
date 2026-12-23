# Common library lists and compile setup for the standalone WebGPU demo projects
# (wasm/wgpu_*_demo). The caller must have defined these variables before
# including this file:
#   ANGLE_WASM_ROOT OSG_SDK VERSE_BUILD OSGVERSE_SRC THIRDPARTY_WASM
#
# Usage:
#   wgpu_demo_configure(<target>
#       [VERSE_PLUGINS verse_ogc verse_tiles ...]
#       [OSG_PLUGINS jpeg hdr ...])
#
# The target still has to set its own link options (shell, preloads, emdawnwebgpu
# port, pthread/asyncify flags).

SET(_angle_libs
    "${ANGLE_WASM_ROOT}/lib/libGLESv2_EGL.a"
    "${ANGLE_WASM_ROOT}/lib/liblibANGLE.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_wgpu_backend.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_translator.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_preprocessor.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_common_shader_state.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_image_util.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_gpu_info_util.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_version_info.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_gl_enum_utils.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_frame_capture_mock.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_common.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_compression_utils.a"
    "${ANGLE_WASM_ROOT}/lib/libangle_zlib.a")

SET(_osg_libs
    "${OSG_SDK}/lib/libosgViewer.a"
    "${OSG_SDK}/lib/libosgGA.a"
    "${OSG_SDK}/lib/libosgUtil.a"
    "${OSG_SDK}/lib/libosgDB.a"
    "${OSG_SDK}/lib/libosgText.a"
    "${OSG_SDK}/lib/libosgSim.a"
    "${OSG_SDK}/lib/libosgTerrain.a"
    "${OSG_SDK}/lib/libosg.a"
    "${OSG_SDK}/lib/libOpenThreads.a")

SET(_thirdparty_libs
    "${THIRDPARTY_WASM}/freetype/libfreetype.a"
    "${THIRDPARTY_WASM}/jpeg/libjpeg.a"
    "${THIRDPARTY_WASM}/png/libpng.a"
    "${THIRDPARTY_WASM}/zlib/libzlib.a")

SET(_verse_libs
    "${VERSE_BUILD}/lib/libosgVersePipeline.a"
    "${VERSE_BUILD}/lib/libosgVerseReaderWriter.a"
    "${VERSE_BUILD}/lib/libosgVerseAnimation.a"
    "${VERSE_BUILD}/lib/libosgVerseModeling.a"
    "${VERSE_BUILD}/lib/libosgVerseScript.a"
    "${VERSE_BUILD}/lib/libosgVerseWrappers.a"
    "${VERSE_BUILD}/lib/libosgVerseUI.a"
    "${VERSE_BUILD}/lib/libosgVerseAI.a"
    "${VERSE_BUILD}/lib/libosgVerseDependency.a")

FILE(GLOB _osg_plugin_dirs "${OSG_SDK}/lib/osgPlugins-*")
LIST(GET _osg_plugin_dirs 0 _osg_plugin_dir)

SET(_osg_static_plugins_common
    glsl trans rot scale osg rgb bmp png
    deprecated_osg deprecated_osgsim deprecated_osgtext
    deprecated_osgviewer deprecated_osgterrain
    serializers_osg serializers_osgtext serializers_osgterrain
    serializers_osgsim)

FUNCTION(wgpu_demo_configure TARGET)
    CMAKE_PARSE_ARGUMENTS(ARG "" "" "VERSE_PLUGINS;OSG_PLUGINS" ${ARGN})

    SET(_verse_plugins "")
    FOREACH(_p ${ARG_VERSE_PLUGINS})
        LIST(APPEND _verse_plugins "${VERSE_BUILD}/lib/libosgdb_${_p}.a")
    ENDFOREACH()

    SET(_osg_plugins "")
    FOREACH(_p ${_osg_static_plugins_common} ${ARG_OSG_PLUGINS})
        LIST(APPEND _osg_plugins "${_osg_plugin_dir}/libosgdb_${_p}.a")
    ENDFOREACH()

    # VERSE_NO_NATIVE_WINDOW keeps USE_OSG_PLUGINS() from asking for USE_GRAPHICSWINDOW()
    # (OSG's X11 windowing system is not part of this build; the window is ours).
    TARGET_COMPILE_DEFINITIONS(${TARGET} PRIVATE
                               OSG_LIBRARY_STATIC VERSE_NO_NATIVE_WINDOW)
    TARGET_INCLUDE_DIRECTORIES(${TARGET} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${OSGVERSE_SRC}/wasm/shared"
        "${ANGLE_WASM_ROOT}/include"
        "${OSG_SDK}/include"
        "${OSGVERSE_SRC}"
        "${OSGVERSE_SRC}/helpers/toolchain_builder/freetype/include"
        "${OSGVERSE_SRC}/helpers/toolchain_builder/jpeg"
        "${OSGVERSE_SRC}/helpers/toolchain_builder/png"
        "${OSGVERSE_SRC}/helpers/toolchain_builder/zlib")
    TARGET_COMPILE_OPTIONS(${TARGET} PRIVATE -pthread)

    # The libraries are listed dependent-first and the cycle-carrying groups twice
    # (wasm-ld has no link groups). Everything is static at this point.
    TARGET_LINK_LIBRARIES(${TARGET} PRIVATE
        ${_verse_plugins}
        ${_verse_libs}
        ${_osg_libs}
        ${_thirdparty_libs}
        ${_angle_libs}
        ${_verse_plugins}
        ${_verse_libs}
        ${_osg_libs}
        ${_thirdparty_libs}
        ${_angle_libs}
        ${_osg_plugins})
ENDFUNCTION()
