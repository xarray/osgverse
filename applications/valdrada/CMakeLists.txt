SET(EXE_NAME osgVerse_Valdrada)
SET(EXECUTABLE_FILES
    valdrada_main.cpp valdrada_water.cpp valdrada_bridges.cpp valdrada_elevated.cpp valdrada_landmarks.cpp valdrada_park.cpp valdrada_sky.cpp valdrada_cppark.cpp valdrada_traffic.cpp valdrada_dynamic.cpp valdrada_peds.cpp valdrada_crowd.cpp valdrada_trains.cpp valdrada_glow.cpp valdrada_bryantpark.cpp valdrada_tsquare.cpp valdrada_w125.cpp valdrada_ads.cpp valdrada_bethesda.cpp valdrada_w125e.cpp valdrada_w125w.cpp
    # Valdrada-only CTL1 city tile format: decoder/renderer, shared state and the in-process reader
    ctl1/Ctl1Shader.h ctl1/Ctl1Shader.cpp ctl1/Ctl1RoadGraph.h ctl1/Ctl1RoadGraph.cpp
    ctl1/Ctl1BuildingFilter.h ctl1/Ctl1BuildingFilter.cpp ctl1/Ctl1GroundFilter.h ctl1/Ctl1GroundFilter.cpp
    ctl1/Ctl1Tile.h ctl1/Ctl1Tile.cpp ctl1/ReaderWriterCtl1.h ctl1/ReaderWriterCtl1.cpp
)

NEW_EXECUTABLE(${EXE_NAME} SHARED)
SET_PROPERTY(TARGET ${EXE_NAME} PROPERTY FOLDER "APPLICATIONS")
TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseReaderWriter osgVerseAnimation osgVersePipeline
                      osgVerseWrappers osgVerseModeling osgVerseScript osgVerseUI osgVerseAI
                      osgVerseDependency ${EXTERNAL_LIBRARIES})
LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgSim osgTerrain osgViewer)
TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)

USE_MSVC_DEBUGGER(${EXE_NAME} "${THIRDPARTY_ROOT}/bin;${OSG_BUILD_INCLUDE_DIR}/../bin")
IF(MSVC AND VERSE_INSTALL_PDB_FILES)
    INSTALL(FILES $<TARGET_PDB_FILE:${EXE_NAME}> DESTINATION ${INSTALL_BINDIR} OPTIONAL)
ENDIF()

# Copy the asset downloader next to the executable; the program resolves its runtime assets at
# <exe_dir>/../valdrada and invokes this script on first launch when they are missing.
ADD_CUSTOM_COMMAND(TARGET ${EXE_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/download_valdrada_assets.py"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/download_valdrada_assets.py"
)
INSTALL(FILES "${CMAKE_CURRENT_SOURCE_DIR}/download_valdrada_assets.py" DESTINATION ${INSTALL_BINDIR})
TARGET_COMPILE_DEFINITIONS(${EXE_NAME} PRIVATE
    VALDRADA_ASSET_DOWNLOADER_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/download_valdrada_assets.py")
