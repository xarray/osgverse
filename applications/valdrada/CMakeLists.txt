SET(EXE_NAME osgVerse_Valdrada)
SET(EXECUTABLE_FILES
    valdrada_main.cpp valdrada_water.cpp valdrada_bridges.cpp valdrada_elevated.cpp valdrada_landmarks.cpp valdrada_park.cpp valdrada_sky.cpp valdrada_cppark.cpp valdrada_traffic.cpp valdrada_bryantpark.cpp valdrada_tsquare.cpp valdrada_w125.cpp valdrada_ads.cpp valdrada_bethesda.cpp valdrada_w125e.cpp valdrada_w125w.cpp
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
