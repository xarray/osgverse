# GeoPackage reader plugin. The .gpkg container is an SQLite database, so no extra library is
# needed: sqlite3.c is already compiled into osgVerseDependency. The reader converts the selected
# feature table into a GeoJSON FeatureCollection and hands it to verse_geojson, which builds the
# geometry (and keeps the attribute columns as user data).
#
#   osgviewer D:/data/sample.gpkg
#   osgviewer D:/data/sample.gpkg.verse_gpkg -O "Layer=points Limit=2000 Debug=1"
#
# See work/verify_gpkg.py for a fixture generator and smoke check (ctest label: gpkg).

SET(LIB_NAME osgdb_verse_gpkg)
SET(LIBRARY_FILES
    ReaderWriterGPKG.cpp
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
