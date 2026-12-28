# IoT point source plugin: Modbus TCP / RTU drivers registered into
# osgVerse::IotPointDriverRegistry (readerwriter/IotPoint.h).
#
#   osgDB::readObjectFile("site.iot") returns an IotConfigObject holding the point
#   configuration JSON; pass its url/options to IotPointDriverRegistry::createDataSource().
#
# Point URL forms:
#   modbus-tcp://192.168.1.10:502?unit=1&timeout=1000
#   modbus-rtu:///dev/ttyUSB0?baud=9600&databits=8&parity=N&stopbits=1&unit=1

SET(LIB_NAME osgdb_verse_iot)
SET(LIBRARY_FILES
    ModbusDataSource.h ModbusDataSource.cpp
    ReaderWriterIOT.cpp
)

INCLUDE_DIRECTORIES(../../3rdparty ../../3rdparty/libhv ../../3rdparty/libhv/all)
SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_COMPILE_DEFINITIONS(${LIB_NAME} PRIVATE HV_STATICLIB)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil)
IF(WIN32)
    TARGET_LINK_LIBRARIES(${LIB_NAME} ws2_32)
ENDIF(WIN32)

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_PLUGINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
IF(NOT VERSE_STATIC_BUILD)
    IF(MSVC AND VERSE_INSTALL_PDB_FILES)
        INSTALL(FILES $<TARGET_PDB_FILE:${LIB_NAME}> DESTINATION ${INSTALL_PLUGINDIR} OPTIONAL)
    ENDIF()
ENDIF()
