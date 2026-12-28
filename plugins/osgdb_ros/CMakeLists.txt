# ROS bag archive reader plugin (ROS1 .bag v2.0, ROS2 .db3 on sqlite3, and .mcap):
#   osgDB::openArchive("sample.bag", READ) -> getFileNames() lists topics
#   osgviewer --image sample.bag/camera/image_raw       (sensor_msgs/Image / CompressedImage)
#   osgviewer sample.bag/camera/image_raw               (wrapped as a textured quad)
#   osgDB::Archive::readObject("/imu") returns raw message bytes + metadata as user values
# Options: MessageIndex=<n> selects the message of the topic (default 0).
# ROS1 lz4 chunks are decoded in-tree, zstd via the embedded KTX zstd decoder, and bz2 is
# enabled automatically when CMake finds BZip2.

SET(LIB_NAME osgdb_verse_ros)
SET(LIBRARY_FILES
    RosBagInput.h RosBagInput.cpp
    ReaderWriterROS.cpp
)

INCLUDE_DIRECTORIES(../../3rdparty)
FIND_PACKAGE(BZip2 QUIET)
IF(BZIP2_FOUND)
    ADD_DEFINITIONS(-DVERSE_ROS_USE_BZ2)
    INCLUDE_DIRECTORIES(${BZIP2_INCLUDE_DIR})
ENDIF(BZIP2_FOUND)

SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter)
IF(BZIP2_FOUND)
    TARGET_LINK_LIBRARIES(${LIB_NAME} ${BZIP2_LIBRARIES})
ENDIF(BZIP2_FOUND)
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
