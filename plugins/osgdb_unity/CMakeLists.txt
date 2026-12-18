SET(LIB_NAME osgdb_verse_unity)
SET(LIBRARY_FILES
    ReaderWriterUnity.cpp
    UnityYaml.cpp
    UnityArchive.cpp
    UnitySceneLoader.cpp
)

SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter osgVerseAnimation osgVersePipeline)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil)

# gzip decompression of .unitypackage (bundled/third-party zlib used by osgVerse)
IF(VERSE_WITH_COMMON_LIBRARIES)
    # Prefer the in-tree zlib; when common libraries are supplied from outside
    # (e.g. WASM/WSL) only an absolute path exists, because a bare name would
    # become -lzlib and wasm-ld cannot resolve it
    TARGET_INCLUDE_DIRECTORIES(${LIB_NAME} PRIVATE
        "${CMAKE_SOURCE_DIR}/helpers/toolchain_builder/zlib")
    IF(ZLIB_LIBRARY_RELEASE)
        TARGET_LINK_LIBRARIES(${LIB_NAME} ${ZLIB_LIBRARY_RELEASE})
    ELSE()
        TARGET_LINK_LIBRARIES(${LIB_NAME} zlib)
    ENDIF()
ELSE()
    FIND_PACKAGE(ZLIB REQUIRED)
    TARGET_LINK_LIBRARIES(${LIB_NAME} ZLIB::ZLIB)
ENDIF()

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_PLUGINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
IF(NOT VERSE_STATIC_BUILD)
    IF(MSVC AND VERSE_INSTALL_PDB_FILES)
        INSTALL(FILES $<TARGET_PDB_FILE:${LIB_NAME}> DESTINATION ${INSTALL_PLUGINDIR} OPTIONAL)
    ENDIF()
ENDIF()
