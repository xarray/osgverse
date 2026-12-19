SET(CMAKE_EXECUTABLE_SUFFIX ".html")
SET(EXE_NAME osgVerse_GaussianWASM)
SET(EXECUTABLE_FILES gaussian_viewer.cpp)

SET(VERSE_WASM_GAUSSIAN_MODEL "${CMAKE_SOURCE_DIR}/assets/models/3dgs_parrot.splat" CACHE FILEPATH
    "Gaussian splat model preloaded into the Gaussian WASM demo")
IF(NOT EXISTS "${VERSE_WASM_GAUSSIAN_MODEL}")
    MESSAGE(WARNING "[osgVerse] Gaussian model not found: ${VERSE_WASM_GAUSSIAN_MODEL}; ${EXE_NAME} will be ignored")
    RETURN()
ENDIF()

SET(WASM_FLAGS3 "--preload-file ${VERSE_WASM_GAUSSIAN_MODEL}@assets/models/3dgs_parrot.splat --post-js ${CMAKE_CURRENT_SOURCE_DIR}/gaussian_init.js")
NEW_EXECUTABLE(${EXE_NAME} SHARED)
SET_TARGET_PROPERTIES(${EXE_NAME} PROPERTIES LINK_FLAGS
                      "${WASM_FLAGS0} ${WASM_FLAGS1} ${WASM_FLAGS2} ${WASM_FLAGS3} ${WASM_FLAGS_EX}")

SET_PROPERTY(TARGET ${EXE_NAME} PROPERTY FOLDER "APPLICATIONS")
TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseDependency osgVerseAnimation osgVerseModeling
                      osgVerseReaderWriter osgVersePipeline osgVerseScript osgVerseWrappers)
LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgSim osgTerrain osgViewer)
TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
WASM_POST_OUTPUT(${EXE_NAME})
