SET(CMAKE_EXECUTABLE_SUFFIX ".html")
SET(EXE_NAME osgVerse_EarthWASM)
SET(EXECUTABLE_FILES
    earth_viewer.h earth_viewer.cpp
)

SET(VERSE_WASM_TILE_DATA_DIR "${CMAKE_SOURCE_DIR}/assets/models/TileData" CACHE PATH
    "OSGB tile dataset (metadata.xml + Tile_*) preloaded into the Earth WASM demo")
SET(WASM_FLAGS_DATA "")
IF(EXISTS "${VERSE_WASM_TILE_DATA_DIR}/metadata.xml" AND EXISTS "${VERSE_WASM_TILE_DATA_DIR}/Tile_1/Tile_1.osgb")
    SET(WASM_FLAGS_DATA "--preload-file ${VERSE_WASM_TILE_DATA_DIR}@assets/models/TileData")
    MESSAGE(STATUS "[osgVerse] Earth WASM will include OSGB data from ${VERSE_WASM_TILE_DATA_DIR}")
ELSE()
    MESSAGE(STATUS "[osgVerse] OSGB demo data not found; Earth WASM will request it from assets/models/TileData")
ENDIF()

SET(WASM_FLAGS3 "--post-js ${CMAKE_CURRENT_SOURCE_DIR}/earth_init.js ${WASM_FLAGS_DATA} -s STACK_SIZE=1MB")
NEW_EXECUTABLE(${EXE_NAME} SHARED)
SET_TARGET_PROPERTIES(${EXE_NAME} PROPERTIES LINK_FLAGS
                      "${WASM_FLAGS0} ${WASM_FLAGS1} ${WASM_FLAGS2} ${WASM_FLAGS3} ${WASM_FLAGS_EX}")

SET_PROPERTY(TARGET ${EXE_NAME} PROPERTY FOLDER "APPLICATIONS")
TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseDependency osgVerseAnimation osgVerseReaderWriter
                      osgVersePipeline osgVerseScript osgVerseWrappers osgdb_verse_ogc)
LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgSim osgTerrain osgViewer)
TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
WASM_POST_OUTPUT(${EXE_NAME})
