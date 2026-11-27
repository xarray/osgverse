SET(EXE_NAME osgVerse_Viewer)
SET(EXECUTABLE_FILES
    viewer_main.cpp viewer_inspector.cpp viewer_inspector.h
)

# BIM user-data objects are pretty-printed when the helper submodule is available.
# The inspector needs PropertyValue::toString(), so compile that single bim_reader
# translation unit directly into the viewer instead of linking a separate core library.
SET(VIEWER_HAS_BIM_TYPES OFF)
IF(VERSE_SUPPORT_CPP17 AND EXISTS "${CMAKE_SOURCE_DIR}/helpers/bim_reader/src/core/Types.cpp")
    SET(VIEWER_HAS_BIM_TYPES ON)
    INCLUDE_DIRECTORIES("${CMAKE_SOURCE_DIR}/helpers/bim_reader/include")
    LIST(APPEND EXECUTABLE_FILES "${CMAKE_SOURCE_DIR}/helpers/bim_reader/src/core/Types.cpp")
ENDIF()

NEW_EXECUTABLE(${EXE_NAME} SHARED)
SET_PROPERTY(TARGET ${EXE_NAME} PROPERTY FOLDER "APPLICATIONS")
TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseReaderWriter osgVerseAnimation osgVersePipeline
                      osgVerseWrappers osgVerseModeling osgVerseScript osgVerseUI osgVerseAI
                      osgVerseDependency ${EXTERNAL_LIBRARIES})
LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgSim osgTerrain osgViewer)
TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)

IF(VIEWER_HAS_BIM_TYPES)
    TARGET_COMPILE_DEFINITIONS(${EXE_NAME} PRIVATE VIEWER_INSPECTOR_HAS_BIM_VALUES=1)
ENDIF()

USE_MSVC_DEBUGGER(${EXE_NAME} "${THIRDPARTY_ROOT}/bin;${OSG_BUILD_INCLUDE_DIR}/../bin")
IF(MSVC AND VERSE_INSTALL_PDB_FILES)
    INSTALL(FILES $<TARGET_PDB_FILE:${EXE_NAME}> DESTINATION ${INSTALL_BINDIR} OPTIONAL)
ENDIF()
