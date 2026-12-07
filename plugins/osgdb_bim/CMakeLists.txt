# BIM reader/writer plugin based on the bim_reader sources
# (IFC / NWC / NWD / NWF / RVT / RFA / DWG / DXF / DGN / SVF / CAD /
#  Tekla / Archicad).
# The sources live in the git submodule helpers/bim_reader. They are compiled
# directly into the plugin DLLs; no separate core library is created.
# If the submodule was not cloned, the plugins are skipped with a notice.

SET(BIM_READER_DIR "${CMAKE_SOURCE_DIR}/helpers/bim_reader")
SET(VERSE_WITH_BIM_READER ON)

IF(NOT EXISTS "${BIM_READER_DIR}/include/bim/BimReader.h")
    MESSAGE(STATUS
        "[osgVerse] helpers/bim_reader submodule not found, osgdb_bim will be skipped. "
        "Run 'git submodule update --init --recursive' to enable BIM support.")
    SET(VERSE_WITH_BIM_READER OFF)
ENDIF()

IF(VERSE_WITH_BIM_READER AND NOT VERSE_SUPPORT_CPP17)
    MESSAGE(STATUS "[osgVerse] bim_reader requires C++17, osgdb_bim will be skipped.")
    SET(VERSE_WITH_BIM_READER OFF)
ENDIF()

IF(VERSE_WITH_BIM_READER AND NOT VERSE_WITH_COMMON_LIBRARIES)
    # bim_reader needs zlib (NWC/NWD compressed blocks, Revit gzip, ifczip)
    FIND_PACKAGE(ZLIB QUIET)
    IF(NOT ZLIB_FOUND)
        MESSAGE(STATUS "[osgVerse] zlib not found, osgdb_bim will be skipped.")
        SET(VERSE_WITH_BIM_READER OFF)
    ENDIF()
ENDIF()

IF(NOT VERSE_WITH_BIM_READER)
    RETURN()
ENDIF()

FILE(GLOB_RECURSE BIM_READER_SOURCES CONFIGURE_DEPENDS
    "${BIM_READER_DIR}/src/core/*.cpp"
    "${BIM_READER_DIR}/src/ifc/*.cpp"
    "${BIM_READER_DIR}/src/nwc/*.cpp"
    "${BIM_READER_DIR}/src/rvt/*.cpp"
    "${BIM_READER_DIR}/src/dwg/*.cpp"
    "${BIM_READER_DIR}/src/dxf/*.cpp"
    "${BIM_READER_DIR}/src/dgn/*.cpp"
    "${BIM_READER_DIR}/src/sld/*.cpp"
    "${BIM_READER_DIR}/src/catia/*.cpp"
    "${BIM_READER_DIR}/src/tdb/*.cpp"
    "${BIM_READER_DIR}/src/pla/*.cpp"
    "${BIM_READER_DIR}/src/svf/*.cpp"
    "${BIM_READER_DIR}/src/write/*.cpp"
    # Optional OpenCASCADE backend (STEP / IGES / booleans). We build the
    # zero-dependency stubs (mirroring bim_reader's default BIM_WITH_OCCT=OFF);
    # never GLOB the whole src/occt folder as it holds both real and stub
    # implementations of the same symbols.
    "${BIM_READER_DIR}/src/occt/OcctStub.cpp"
    "${BIM_READER_DIR}/src/occt/OcctGeometryStub.cpp")

# Applied to each plugin that compiles the bim_reader sources directly.
# Keep the plain (non-keyword) TARGET_LINK_LIBRARIES signature because
# NEW_PLUGIN and LINK_OSG_LIBRARY use it too.
MACRO(APPLY_BIM_READER_SETTINGS TARGET_NAME)
    TARGET_INCLUDE_DIRECTORIES(${TARGET_NAME}
        PUBLIC "${BIM_READER_DIR}/include" "${CMAKE_SOURCE_DIR}/3rdparty"
        PRIVATE "${BIM_READER_DIR}/src")
    TARGET_COMPILE_DEFINITIONS(${TARGET_NAME} PRIVATE BIM_DATA_DIR="${BIM_READER_DIR}/data")
    IF(MSVC)
        # bim_reader sources are UTF-8 (no BOM); MSVC would otherwise decode them
        # with the system ANSI codepage and break CJK string literals.
        TARGET_COMPILE_OPTIONS(${TARGET_NAME} PRIVATE /utf-8 /W3)
    ELSE()
        TARGET_COMPILE_OPTIONS(${TARGET_NAME} PRIVATE -Wall -Wextra
            -Wno-unused-parameter -Wno-deprecated-copy)
    ENDIF()

    IF(VERSE_WITH_COMMON_LIBRARIES)
        # THIRDPARTY_LIBRARIES holds bare names ("zlib") in the in-tree build,
        # which a plugin subdirectory cannot resolve to a file.
        IF(ZLIB_LIBRARY_RELEASE)
            TARGET_LINK_LIBRARIES(${TARGET_NAME} ${ZLIB_LIBRARY_RELEASE})
        ELSE()
            TARGET_LINK_LIBRARIES(${TARGET_NAME} zlib)
        ENDIF()
        TARGET_INCLUDE_DIRECTORIES(${TARGET_NAME} PRIVATE ${THIRDPARTY_INCLUDE_DIRS})
    ELSE()
        TARGET_LINK_LIBRARIES(${TARGET_NAME} ZLIB::ZLIB)
    ENDIF()
    IF(NOT WIN32)
        FIND_PACKAGE(Threads REQUIRED)
        TARGET_LINK_LIBRARIES(${TARGET_NAME} Threads::Threads)
    ENDIF()
    LINK_OSG_LIBRARY(${TARGET_NAME} OpenThreads osg osgDB osgUtil)
ENDMACRO(APPLY_BIM_READER_SETTINGS)

######################################### osgDB plugin
SET(LIB_NAME osgdb_verse_bim)
SET(LIBRARY_FILES
    ReaderWriterBIM.cpp
    ${BIM_READER_SOURCES}
)

SET_PROPERTY(GLOBAL APPEND PROPERTY VERSE_PLUGIN_LIBRARIES "${LIB_NAME}")
IF(VERSE_STATIC_BUILD)
    NEW_PLUGIN(${LIB_NAME} STATIC)
ELSE()
    NEW_PLUGIN(${LIB_NAME} SHARED)
ENDIF()

SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY FOLDER "PLUGINS")
SET_PROPERTY(TARGET ${LIB_NAME} PROPERTY CXX_STANDARD 17)
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter ${CMAKE_DL_LIBS})
APPLY_BIM_READER_SETTINGS(${LIB_NAME})

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_PLUGINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
IF(NOT VERSE_STATIC_BUILD)
    IF(MSVC AND VERSE_INSTALL_PDB_FILES)
        INSTALL(FILES $<TARGET_PDB_FILE:${LIB_NAME}> DESTINATION ${INSTALL_PLUGINDIR} OPTIONAL)
    ENDIF()
ENDIF()

######################################### BIM UserData wrapper library
# osgDB::ObjectWrapperManager::findWrapper() loads "osgdb_serializers_<namespace>"
# on demand for unknown wrapper classes. Naming this library after the bim::
# namespace lets any OSG process (osgconv, osgVerse viewers, a fresh run that
# only opens the saved .osgt/.osgb) register the BIM wrappers while the library
# is being loaded. In static builds the reader plugin constructor already does
# the registration, so only the shared-library case needs this target.
IF(NOT VERSE_STATIC_BUILD)
    SET(SERIALIZER_LIB_NAME osgdb_serializers_bim)
    SET(LIBRARY_FILES
        BimSerializerPlugin.cpp
        ${BIM_READER_SOURCES}
    )

    NEW_PLUGIN(${SERIALIZER_LIB_NAME} SHARED)

    SET_PROPERTY(TARGET ${SERIALIZER_LIB_NAME} PROPERTY FOLDER "PLUGINS")
    SET_PROPERTY(TARGET ${SERIALIZER_LIB_NAME} PROPERTY CXX_STANDARD 17)
    TARGET_LINK_LIBRARIES(${SERIALIZER_LIB_NAME} ${CMAKE_DL_LIBS})
    LINK_OSG_LIBRARY(${SERIALIZER_LIB_NAME} osgText)
    APPLY_BIM_READER_SETTINGS(${SERIALIZER_LIB_NAME})

    INSTALL(TARGETS ${SERIALIZER_LIB_NAME} EXPORT ${SERIALIZER_LIB_NAME}
            RUNTIME DESTINATION ${INSTALL_PLUGINDIR} COMPONENT libosgverse
            LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
            ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
ENDIF()
