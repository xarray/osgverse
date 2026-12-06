SET(LIB_NAME osgdb_verse_3dgs)
SET(LIBRARY_FILES
    ReaderWriter3DGS.cpp
    SplatReaderLCC.cpp
    SplatReaderLCC2.cpp
    SplatReaderRAD.cpp
    SplatReaderSOG.cpp
)

INCLUDE_DIRECTORIES(../../3rdparty/GaussForge ../../3rdparty/spz)

# Spark RAD stores each chunk property as raw-deflate data, so SplatReaderRAD.cpp
# needs zlib. Prefer the in-tree zlib built by helpers/toolchain_builder
# (VERSE_WITH_COMMON_LIBRARIES, bare target without exported include dirs);
# fall back to a system ZLIB package. If neither exists, drop the RAD reader
# instead of failing the whole plugin.
SET(VERSE_3DGS_WITH_ZLIB OFF)
IF(VERSE_WITH_COMMON_LIBRARIES)
    SET(VERSE_3DGS_WITH_ZLIB ON)
    SET(VERSE_3DGS_ZLIB_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/helpers/toolchain_builder/zlib")
ELSE()
    FIND_PACKAGE(ZLIB QUIET)
    IF(ZLIB_FOUND)
        SET(VERSE_3DGS_WITH_ZLIB ON)
    ENDIF()
ENDIF()

IF(NOT VERSE_3DGS_WITH_ZLIB)
    MESSAGE(STATUS "[osgVerse] zlib not available, Spark RAD support is disabled in ${LIB_NAME}.")
    LIST(REMOVE_ITEM LIBRARY_FILES SplatReaderRAD.cpp)
ENDIF()

SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil)

IF(VERSE_3DGS_WITH_ZLIB)
    TARGET_COMPILE_DEFINITIONS(${LIB_NAME} PRIVATE VERSE_3DGS_WITH_ZLIB=1)
    IF(VERSE_WITH_COMMON_LIBRARIES)
        TARGET_INCLUDE_DIRECTORIES(${LIB_NAME} PRIVATE ${VERSE_3DGS_ZLIB_INCLUDE_DIR})
        # In-tree builds have a "zlib" target, but when common libraries are
        # supplied from outside (e.g. WASM/WSL) only an absolute path exists.
        # A bare name would become -lzlib and wasm-ld cannot resolve it.
        IF(ZLIB_LIBRARY_RELEASE)
            TARGET_LINK_LIBRARIES(${LIB_NAME} ${ZLIB_LIBRARY_RELEASE})
        ELSE()
            TARGET_LINK_LIBRARIES(${LIB_NAME} zlib)
        ENDIF()
    ELSE()
        TARGET_LINK_LIBRARIES(${LIB_NAME} ZLIB::ZLIB)
    ENDIF()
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
