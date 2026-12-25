# BIM reader/writer plugin based on the bim_reader sources
# (IFC / NWC / NWD / NWF / RVT / RFA / DWG / DXF / DGN / SVF / CAD /
#  Tekla / Archicad / SolidWorks / CATIA / STEP / IGES / Fragments / SketchUp).
# The sources live in the git submodule helpers/bim_reader. They are compiled
# directly into the plugin DLLs; no separate core library is created.
# If the submodule was not cloned, the plugins are skipped with a notice.

SET(BIM_READER_DIR "${CMAKE_SOURCE_DIR}/helpers/bim_reader")
SET(VERSE_WITH_BIM_READER ON)
# Optional OpenCASCADE backend (STEP/IGES exact B-rep). The default remains
# dependency-free and compiles the stub implementations.
OPTION(BIM_WITH_OCCT "Build the optional OpenCASCADE STEP/IGES backend" OFF)
# Self-contained boolean backend: the vendored web-ifc fuzzy CSG subset. It is
# the default backend when BIM_WITH_OCCT=OFF and only needs the header-only
# glm + CDT copies shipped with the submodule.
OPTION(BIM_WITH_WEBIFC_CSG
    "Use the vendored web-ifc fuzzy CSG as the boolean backend when BIM_WITH_OCCT=OFF" ON)
# Optional external cadmpeg CLI (CATPart/SLDPRT -> STEP -> OCCT). Requires OCCT
# because the converted STEP file is tessellated by the OCCT reader.
OPTION(BIM_WITH_CATMPEG "Enable the optional external cadmpeg converter" OFF)
SET(BIM_CATMPEG_EXECUTABLE "" CACHE FILEPATH
    "Path to the cadmpeg CLI executable (required when BIM_WITH_CATMPEG=ON)")
SET(BIM_CATMPEG_CACHE_DIR "" CACHE PATH
    "Directory for cached cadmpeg conversions (empty = <system temp>/bim_reader_cadmpeg)")


IF(NOT EXISTS "${BIM_READER_DIR}/include/bim/BimReader.h")
    MESSAGE(STATUS
        "[osgVerse] helpers/bim_reader submodule not found, ${LIB_NAME} will be ignored. "
        "Run 'git submodule update --init --recursive' to enable BIM support.")
    SET(VERSE_WITH_BIM_READER OFF)
ENDIF()

IF(VERSE_WITH_BIM_READER AND NOT VERSE_SUPPORT_CPP17)
    MESSAGE("[osgVerse] C++ 17 standard is disabled at present. bim_reader and ${LIB_NAME} will be ignored.")
    SET(VERSE_WITH_BIM_READER OFF)
ENDIF()

IF(VERSE_WITH_BIM_READER AND NOT VERSE_WITH_COMMON_LIBRARIES)
    # bim_reader needs zlib (NWC/NWD compressed blocks, Revit gzip, ifczip)
    FIND_PACKAGE(ZLIB QUIET)
    IF(NOT ZLIB_FOUND)
        MESSAGE(STATUS "[osgVerse] zlib not found, ${LIB_NAME} will be ignored.")
        SET(VERSE_WITH_BIM_READER OFF)
    ENDIF()
ENDIF()

IF(NOT VERSE_WITH_BIM_READER)
    RETURN()
ENDIF()

IF(BIM_WITH_CATMPEG AND NOT BIM_WITH_OCCT)
    MESSAGE(FATAL_ERROR
        "BIM_WITH_CATMPEG=ON requires BIM_WITH_OCCT=ON (converted STEP is read by the OCCT backend).")
ENDIF()
IF(BIM_WITH_CATMPEG AND NOT BIM_CATMPEG_EXECUTABLE)
    MESSAGE(FATAL_ERROR
        "BIM_WITH_CATMPEG=ON requires -DBIM_CATMPEG_EXECUTABLE=<path to cadmpeg CLI>.")
ENDIF()
IF(BIM_WITH_CATMPEG AND NOT EXISTS "${BIM_CATMPEG_EXECUTABLE}")
    MESSAGE(FATAL_ERROR "cadmpeg executable not found: ${BIM_CATMPEG_EXECUTABLE}")
ENDIF()

SET(BIM_OCCT_INCLUDE_DIRS "")
SET(BIM_OCCT_LIBRARIES "")
IF(BIM_WITH_OCCT)
    FIND_PACKAGE(OpenCASCADE REQUIRED)
    LIST(APPEND BIM_OCCT_INCLUDE_DIRS ${OpenCASCADE_INCLUDE_DIR} ${OpenCASCADE_INCLUDE_DIRS})
    IF(TARGET TKDESTEP)
        SET(BIM_OCCT_LIBRARIES TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo
            TKTopAlgo TKPrim TKShHealing TKBO TKBool TKMesh TKCDF TKLCAF TKCAF TKVCAF
            TKXCAF TKXSBase TKDE TKDESTEP TKDEIGES)
    ELSEIF(TARGET TKSTEP)
        SET(BIM_OCCT_LIBRARIES TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo
            TKTopAlgo TKPrim TKShHealing TKBO TKBool TKMesh TKCDF TKLCAF TKCAF TKVCAF
            TKXCAF TKXSBase TKSTEP TKSTEPBase TKSTEPAttr TKSTEP209 TKIGES)
    ELSE()
        MESSAGE(FATAL_ERROR
            "OpenCASCADE found but neither TKDESTEP nor TKSTEP target is available.")
    ENDIF()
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
    "${BIM_READER_DIR}/src/f2d/*.cpp"
    "${BIM_READER_DIR}/src/fragments/*.cpp"
    "${BIM_READER_DIR}/src/skp/*.cpp"
    "${BIM_READER_DIR}/src/rvm/*.cpp"
    "${BIM_READER_DIR}/src/vue/*.cpp"
    "${BIM_READER_DIR}/src/write/*.cpp")

# Optional OpenCASCADE backend (STEP / IGES / booleans). Never GLOB the whole
# src/occt folder: it holds both real and stub implementations of the same
# symbols. In the default configuration only the stubs are compiled.
SET(BIM_CSG_ENABLED OFF)
IF(BIM_WITH_OCCT)
    LIST(APPEND BIM_READER_SOURCES
        "${BIM_READER_DIR}/src/occt/OcctReader.cpp"
        "${BIM_READER_DIR}/src/occt/OcctGeometry.cpp")
ELSE()
    LIST(APPEND BIM_READER_SOURCES
        "${BIM_READER_DIR}/src/occt/OcctStub.cpp")
    # The CSG headers cannot go on the include path: boolean-utils/math.h would
    # shadow the system <math.h>. The adapter includes them by relative path.
    IF(BIM_WITH_WEBIFC_CSG
       AND EXISTS "${BIM_READER_DIR}/third_party/web-ifc-csg/boolean-utils/fuzzy-bools.h"
       AND EXISTS "${BIM_READER_DIR}/third_party/glm/glm/glm.hpp"
       AND EXISTS "${BIM_READER_DIR}/third_party/cdt/CDT/include/CDT.h")
        SET(BIM_CSG_ENABLED ON)
        # Compiled straight into the plugin targets, like every other bim_reader
        # source: no extra library target is created. The vendored CSG headers are
        # kept C++17-compatible (see APPLY_BIM_READER_SETTINGS).
        LIST(APPEND BIM_READER_SOURCES
            "${BIM_READER_DIR}/src/occt/WebIfcBoolean.cpp")
    ELSE()
        LIST(APPEND BIM_READER_SOURCES
            "${BIM_READER_DIR}/src/occt/OcctGeometryStub.cpp")
        MESSAGE(STATUS "[osgVerse] web-ifc CSG not available, bim booleans report unavailable")
    ENDIF()
ENDIF()

# Applied to each plugin that compiles the bim_reader sources directly.
# Keep the plain (non-keyword) TARGET_LINK_LIBRARIES signature because
# NEW_PLUGIN and LINK_OSG_LIBRARY use it too.
MACRO(APPLY_BIM_READER_SETTINGS TARGET_NAME)
    TARGET_INCLUDE_DIRECTORIES(${TARGET_NAME}
        PUBLIC "${BIM_READER_DIR}/include" "${CMAKE_SOURCE_DIR}/3rdparty"
        PRIVATE "${BIM_READER_DIR}/src"
                "${BIM_READER_DIR}/src/fragments"
                "${BIM_READER_DIR}/third_party/flatbuffers/include"
                ${BIM_OCCT_INCLUDE_DIRS})
    TARGET_COMPILE_DEFINITIONS(${TARGET_NAME} PRIVATE BIM_DATA_DIR="${BIM_READER_DIR}/data")
    IF(BIM_WITH_OCCT)
        TARGET_COMPILE_DEFINITIONS(${TARGET_NAME} PRIVATE BIM_HAS_OCCT=1)
    ENDIF()
    IF(BIM_WITH_CATMPEG)
        TARGET_COMPILE_DEFINITIONS(${TARGET_NAME} PRIVATE
            BIM_HAS_CATMPEG=1
            BIM_CATMPEG_PATH="${BIM_CATMPEG_EXECUTABLE}")
        IF(BIM_CATMPEG_CACHE_DIR)
            TARGET_COMPILE_DEFINITIONS(${TARGET_NAME} PRIVATE
                BIM_CATMPEG_CACHE_DIR="${BIM_CATMPEG_CACHE_DIR}")
        ENDIF()
    ENDIF()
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
    IF(APPLE)
        # DWG/DGN/DXF code page conversion uses iconv. glibc provides it
        # implicitly on Linux and win32_iconv.h covers MSVC; Apple SDKs only
        # expose the symbols through libiconv, so link it explicitly.
        TARGET_LINK_LIBRARIES(${TARGET_NAME} iconv)
    ENDIF()
    IF(BIM_OCCT_LIBRARIES)
        TARGET_LINK_LIBRARIES(${TARGET_NAME} ${BIM_OCCT_LIBRARIES})
    ENDIF()
    IF(BIM_CSG_ENABLED)
        # The vendored web-ifc CSG is patched to stay C++17 (its upstream
        # GetSegments() used std::views, see third_party/web-ifc-csg), so the
        # plugin keeps the project-wide standard. The CSG headers stay off the
        # include path on purpose: boolean-utils contains a `math.h` that would
        # shadow the system one, and WebIfcBoolean.cpp includes them by relative
        # path instead.
        TARGET_INCLUDE_DIRECTORIES(${TARGET_NAME} PRIVATE
            "${BIM_READER_DIR}/third_party/glm"
            "${BIM_READER_DIR}/third_party/cdt/CDT/include")
        TARGET_COMPILE_DEFINITIONS(${TARGET_NAME} PRIVATE NOMINMAX)
        IF(MSVC)
            TARGET_COMPILE_OPTIONS(${TARGET_NAME} PRIVATE /bigobj /wd4267 /wd4244 /wd4305)
        ENDIF()
    ENDIF()
    LINK_OSG_LIBRARY(${TARGET_NAME} OpenThreads osg osgDB osgUtil)
ENDMACRO(APPLY_BIM_READER_SETTINGS)

######################################### osgDB plugin
SET(LIB_NAME osgdb_verse_bim)
SET(LIBRARY_FILES
    ReaderWriterBIM.cpp
    FragmentsInstancing.cpp FragmentsInstancing.h
    FragmentsGpuDriven.cpp FragmentsGpuDriven.h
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
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseReaderWriter osgVersePipeline ${CMAKE_DL_LIBS})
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
