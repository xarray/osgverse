SET(LIB_NAME osgdb_device_webcam)
SET(LIBRARY_FILES
    ReaderWriterWebcam.cpp
    WebcamDevice.cpp WebcamDevice.h WebcamCapture.h
)

IF(WIN32)
    LIST(APPEND LIBRARY_FILES WebcamCaptureMF.cpp)
ELSEIF(UNIX AND NOT APPLE)
    LIST(APPEND LIBRARY_FILES WebcamCaptureV4L2.cpp)
ELSE()
    # No capture backend on this platform (e.g. macOS): provide a NULL factory
    LIST(APPEND LIBRARY_FILES WebcamCaptureFallback.cpp)
ENDIF()

SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil osgGA)

IF(WIN32)
    # Media Foundation capture (mfplat/mf/mfreadwrite provide the APIs,
    # mfuuid provides the GUID data symbols).
    TARGET_LINK_LIBRARIES(${LIB_NAME} mfplat mf mfreadwrite mfuuid)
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
