# MongoDB GridFS reader/writer plugin.
# Requires the MongoDB C driver (libmongoc + libbson). Headers and libraries are
# searched directly so no pkg-config is needed and Windows builds are supported.
# The plugin is skipped automatically when the driver cannot be found.

SET(LIB_NAME osgdb_verse_mongodb)
SET(LIBRARY_FILES
    ReaderWriterMongoDB.cpp
)

#########################################
# Headers are installed either directly in include/ or in a driver-versioned
# folder such as include/mongoc-2.2.2 or include/libmongoc-1.0.
IF(NOT MONGOC_INCLUDE_DIR)
    FILE(GLOB MONGOC_HEADER_CANDIDATES
        ${THIRDPARTY_ROOT}/include/mongoc/mongoc.h
        ${THIRDPARTY_ROOT}/include/*mongoc*/mongoc/mongoc.h
        /usr/include/mongoc/mongoc.h
        /usr/include/*mongoc*/mongoc/mongoc.h
        /usr/local/include/mongoc/mongoc.h
        /usr/local/include/*mongoc*/mongoc/mongoc.h
    )
    FOREACH(VERSE_PREFIX_ITEM IN LISTS VERSE_PREFIX_INCLUDE_DIRS)
        FILE(GLOB VERSE_PREFIX_MONGOC_CANDIDATES
            ${VERSE_PREFIX_ITEM}/mongoc/mongoc.h
            ${VERSE_PREFIX_ITEM}/*mongoc*/mongoc/mongoc.h
        )
        LIST(APPEND MONGOC_HEADER_CANDIDATES ${VERSE_PREFIX_MONGOC_CANDIDATES})
    ENDFOREACH()
    IF(MONGOC_HEADER_CANDIDATES)
        LIST(GET MONGOC_HEADER_CANDIDATES 0 MONGOC_HEADER)
        GET_FILENAME_COMPONENT(MONGOC_INCLUDE_DIR "${MONGOC_HEADER}" DIRECTORY)
        GET_FILENAME_COMPONENT(MONGOC_INCLUDE_DIR "${MONGOC_INCLUDE_DIR}" DIRECTORY)
    ENDIF()
ENDIF()

IF(NOT BSON_INCLUDE_DIR)
    FILE(GLOB BSON_HEADER_CANDIDATES
        ${THIRDPARTY_ROOT}/include/bson/bson.h
        ${THIRDPARTY_ROOT}/include/*bson*/bson/bson.h
        /usr/include/bson/bson.h
        /usr/include/*bson*/bson/bson.h
        /usr/local/include/bson/bson.h
        /usr/local/include/*bson*/bson/bson.h
    )
    FOREACH(VERSE_PREFIX_ITEM IN LISTS VERSE_PREFIX_INCLUDE_DIRS)
        FILE(GLOB VERSE_PREFIX_BSON_CANDIDATES
            ${VERSE_PREFIX_ITEM}/bson/bson.h
            ${VERSE_PREFIX_ITEM}/*bson*/bson/bson.h
        )
        LIST(APPEND BSON_HEADER_CANDIDATES ${VERSE_PREFIX_BSON_CANDIDATES})
    ENDFOREACH()
    IF(BSON_HEADER_CANDIDATES)
        LIST(GET BSON_HEADER_CANDIDATES 0 BSON_HEADER)
        GET_FILENAME_COMPONENT(BSON_INCLUDE_DIR "${BSON_HEADER}" DIRECTORY)
        GET_FILENAME_COMPONENT(BSON_INCLUDE_DIR "${BSON_INCLUDE_DIR}" DIRECTORY)
    ENDIF()
ENDIF()

# mongo-c-driver 2.x uses mongoc2/bson2, 1.x uses mongoc-1.0/bson-1.0
FIND_LIBRARY(MONGOC_LIBRARY NAMES mongoc2 mongoc-1.0 mongoc
    PATHS ${THIRDPARTY_ROOT}/lib ${THIRDPARTY_ROOT}/lib/${FIND_LIB_POSTFIX}
    ${THIRDPARTY_ROOT}/lib/${FIND_SUBLIB_POSTFIX}
    /usr/lib /usr/lib/${FIND_LIB_POSTFIX} /usr/lib/${FIND_SUBLIB_POSTFIX}
    /usr/local/lib /usr/local/lib/${FIND_LIB_POSTFIX}
)
FIND_LIBRARY(BSON_LIBRARY NAMES bson2 bson-1.0 bson
    PATHS ${THIRDPARTY_ROOT}/lib ${THIRDPARTY_ROOT}/lib/${FIND_LIB_POSTFIX}
    ${THIRDPARTY_ROOT}/lib/${FIND_SUBLIB_POSTFIX}
    /usr/lib /usr/lib/${FIND_LIB_POSTFIX} /usr/lib/${FIND_SUBLIB_POSTFIX}
    /usr/local/lib /usr/local/lib/${FIND_LIB_POSTFIX}
)
#########################################

SET(MONGODB_FEATURE_ENABLED ON CACHE BOOL "Enable to search for MongoDB dependencies")
IF(MONGOC_INCLUDE_DIR AND BSON_INCLUDE_DIR AND MONGOC_LIBRARY AND BSON_LIBRARY
   AND MONGODB_FEATURE_ENABLED)

    SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_DEPENDENCIES "MONGODB")
    SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
    IF(VERSE_STATIC_BUILD)
        NEW_PLUGIN(${LIB_NAME} STATIC)
    ELSE()
        NEW_PLUGIN(${LIB_NAME} SHARED)
    ENDIF()

    SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
    TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
    TARGET_INCLUDE_DIRECTORIES(${LIB_NAME} PRIVATE ${MONGOC_INCLUDE_DIR} ${BSON_INCLUDE_DIR})
    TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter
                          ${MONGOC_LIBRARY} ${BSON_LIBRARY})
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

ELSE()

    MESSAGE("[osgVerse] Dependency MongoDB (libmongoc/libbson) not found. ${LIB_NAME} will be ignored.")

ENDIF()
