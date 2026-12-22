SET(LIB_NAME osgdb_verse_points)
SET(LIBRARY_FILES
    ReaderWriterPoints.cpp
    PclTypes.cpp
    PclRead.cpp
    PclReadLas.cpp
    PclReadText.cpp
    PclReadPly.cpp
    PclReadPcd.cpp
    PclSupport.cpp
    PclReadRecap.cpp
    PclReadLeica.cpp
    PclReadFaro.cpp
    PclReadPinPoint.cpp
    PclReadSimple.cpp
    PclReadE57.cpp
    PclReadPtx.cpp
    PclReadCopc.cpp
    PclExport.cpp
)

ADD_DEFINITIONS(-DLASZIPDLL_EXPORTS)

# ReCap projects use deflated ZIP entries and FARO FLS stores its sample planes
# as gzip streams. Prefer the in-tree zlib (VERSE_BUILD_3RDPARTIES); fall back to
# a system ZLIB package. Without zlib the gzip/deflate-based formats report a
# clear error instead of failing the whole plugin.
SET(VERSE_POINTS_WITH_ZLIB OFF)
IF(VERSE_WITH_COMMON_LIBRARIES)
    SET(VERSE_POINTS_WITH_ZLIB ON)
    SET(VERSE_POINTS_ZLIB_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/helpers/toolchain_builder/zlib")
ELSE()
    FIND_PACKAGE(ZLIB QUIET)
    IF(ZLIB_FOUND)
        SET(VERSE_POINTS_WITH_ZLIB ON)
    ENDIF()
ENDIF()
SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
# osgVerseDependency compiles the in-tree zstd decoder; expose its header here.
TARGET_INCLUDE_DIRECTORIES(${LIB_NAME} PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/ktx/basisu/zstd)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil)

IF(VERSE_POINTS_WITH_ZLIB)
    TARGET_COMPILE_DEFINITIONS(${LIB_NAME} PRIVATE VERSE_POINTS_WITH_ZLIB=1)
    IF(VERSE_WITH_COMMON_LIBRARIES)
        TARGET_INCLUDE_DIRECTORIES(${LIB_NAME} PRIVATE ${VERSE_POINTS_ZLIB_INCLUDE_DIR})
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
