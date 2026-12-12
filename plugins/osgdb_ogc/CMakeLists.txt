# OGC web service client (WMS / WMTS / OGC API). Service metadata is fetched at run time,
# so no third-party OGC library is needed: XML uses the bundled rapidxml, JSON uses picojson.
#
#   osgviewer 0-0-0.verse_ogc -O "URL=https://demo.mapserver.org/cgi-bin/wms Service=WMS Layer=bluemarble UseEarth3D=1"
#   osgviewer 0-0-0.verse_ogc -O "URL=https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/1.0.0/WMTSCapabilities.xml Service=WMTS Layer=BlueMarble_ShadedRelief_Bathymetry"
#   osgviewer 0-0-0.verse_ogc -O "URL=https://demo.pygeoapi.io/master Service=OGCAPI Layer=lakes UseEarth3D=0"
#
# See tests/ogc_service_test.cpp for an automated service smoke test.

SET(LIB_NAME osgdb_verse_ogc)
SET(LIBRARY_FILES
    ReaderWriterOGC.cpp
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
