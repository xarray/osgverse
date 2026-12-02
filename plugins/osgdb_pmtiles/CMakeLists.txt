# Test data (BBBike publishes Shortbread PMTiles with MVT tiles):
#   https://download.bbbike.org/osm/bbbike/Beijing/
# Download Beijing.osm.pmtiles-shortbread.zip, unzip it, then read a tile
# (path order is z-x-y with XYZ row numbers):
#   osgviewer pmtiles:///path/Beijing.pmtiles/14-13506-6191.mvt
#   osgviewer --image pmtiles:///path/Beijing.pmtiles/14-13506-6191.mvt

SET(LIB_NAME osgdb_verse_pmtiles)
SET(LIBRARY_FILES
    ReaderWriterPmTiles.cpp
)

INCLUDE_DIRECTORIES(../../3rdparty)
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

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_PLUGINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
IF(NOT VERSE_STATIC_BUILD)
    IF(MSVC AND VERSE_INSTALL_PDB_FILES)
        INSTALL(FILES $<TARGET_PDB_FILE:${LIB_NAME}> DESTINATION ${INSTALL_PLUGINDIR} OPTIONAL)
    ENDIF()
ENDIF()
