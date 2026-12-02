# Test data (BBBike publishes ready-to-use OSM extracts):
#   https://download.bbbike.org/osm/bbbike/Beijing/
# Use a pseudo extension so OSG routes the file to this plugin:
#   osgviewer Beijing.osm.pbf.verse_osm
#   osgviewer Beijing.osm.gz.verse_osm        # gzip is decompressed internally
#   osgviewer Beijing.osm.xz.verse_osm        # xz is decompressed internally
#   osgviewer --image Beijing.osm.pbf.verse_osm

SET(LIB_NAME osgdb_verse_osm)
SET(LIBRARY_FILES
    ReaderWriterOSM.cpp
    # Self-contained OSM reader (XML + PBF).  No libosmium, bz2 or expat.
    mini_osm/osm_reader.cpp
    mini_osm/osm_xml.cpp
    mini_osm/osm_pbf.cpp
)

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
