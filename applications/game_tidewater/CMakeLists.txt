SET(EXE_NAME osgVerse_Game_TideWater)
SET(EXECUTABLE_FILES
    tidewater_main.cpp
)

# gl_debug.cpp is the Win32 KHR_debug hook (windows.h + wglGetProcAddress); it has no non-Windows
# equivalent and its only call site is already inside #ifdef _WIN32.
IF(WIN32)
    LIST(APPEND EXECUTABLE_FILES gl_debug.cpp)
ENDIF()

NEW_EXECUTABLE(${EXE_NAME} SHARED)
SET_PROPERTY(TARGET ${EXE_NAME} PROPERTY FOLDER "APPLICATIONS")
TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseReaderWriter osgVersePipeline osgVerseWrappers
                      osgVerseDependency ${EXTERNAL_LIBRARIES})
LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgViewer)

# winmm + comctl32: the ambience (Win32 waveOut mixer, no MCI) and the parameter panel (trackbar controls).
# gdiplus + gdi32: tunables.inc/panel.inc rasterize the UI with GDI+ (Chinese text, glass cards).
# All ship with Windows; none is an OSG dependency, so they are added by hand.
IF(WIN32)
    TARGET_LINK_LIBRARIES(${EXE_NAME} winmm comctl32 gdiplus gdi32)
ENDIF()
TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)

# The demo's sources (and the panel's labels) are UTF-8. MSVC otherwise decodes them with the
# system ANSI code page, where a multi-byte sequence can swallow a closing quote and turn the
# rest of a line into part of the literal (C2001 at panel.inc). /utf-8 makes MSVC read them as
# UTF-8 on every machine, which is what MinGW does by default.
IF(MSVC)
    TARGET_COMPILE_OPTIONS(${EXE_NAME} PRIVATE /utf-8)
    # The procedural generators mark their per-pixel loops with #pragma omp parallel for (clouds,
    # foam atlas, leaf atlas). MSVC needs /openmp for those to have any effect, otherwise a
    # 2048^2 cloud map costs 2.4 s of the start-up on one core.
    TARGET_COMPILE_OPTIONS(${EXE_NAME} PRIVATE /openmp)
ENDIF()

# GCC defaults to -ffp-contract=fast and the osgVerse release flags enable FMA (-mfma), so
# `a*b+c` gets fused into an FMA instruction. That changes the CPU-side camera/terrain math in
# the last bits, which moves silhouettes by up to a pixel against the P19 reference frames
# (round30\after was built with SSE2 only and no FMA). Keep strict IEEE contraction so the
# framework build reproduces the P19 stills bit-exactly (measured: max channel diff 228 -> 0).
IF(NOT MSVC)
    TARGET_COMPILE_OPTIONS(${EXE_NAME} PRIVATE -ffp-contract=off)
ENDIF()

# Runtime data: the demo resolves shaders at <exe_dir>/../shaders/tidewater and assets at
# <exe_dir>/../tidewater (or TW_ASSET_DIR). Copy the shaders and the asset downloader next to
# the executable so an out-of-tree build/install runs without extra steps.
ADD_CUSTOM_COMMAND(TARGET ${EXE_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/assets/shaders/tidewater"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../shaders/tidewater"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/download_assets.py"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/download_assets.py"
)
INSTALL(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/shaders/tidewater" DESTINATION "shaders")
INSTALL(FILES "${CMAKE_CURRENT_SOURCE_DIR}/download_assets.py" DESTINATION ${INSTALL_BINDIR})
TARGET_COMPILE_DEFINITIONS(${EXE_NAME} PRIVATE
    TW_ASSET_DOWNLOADER_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/download_assets.py")

# The scanned props load through osgVerse's verse_mesh plugin with a .obj.verse_mesh pseudo extension.
# Building the demo alone used to skip the plugin (tools/build.ps1 builds only this target), which
# silently left all 14 props unloaded. Build it as a dependency when the plugin directory is enabled.
IF(TARGET osgdb_verse_mesh)
    ADD_DEPENDENCIES(${EXE_NAME} osgdb_verse_mesh)
ENDIF()

