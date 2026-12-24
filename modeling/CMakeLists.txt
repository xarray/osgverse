SET(LIB_NAME osgVerseModeling)
SET(LIBRARY_INCLUDE_FILES
    MeshDeformer.h MeshTopology.h MeshBoolean.h GeometryMerger.h GeometryMapper.h
    TextureMapping.h FFDModeler.h AnnotationMaker.h DynamicGeometry.h GaussianGeometry.h
    GaussianSimplifier.h GaussianTrainer.h Math.h Octree.h Utilities.h MeshFixer.h Predicates.h
    NaniteGeometry.h GeoReference.h)
SET(LIBRARY_FILES ${LIBRARY_INCLUDE_FILES}
    MeshDeformer.cpp MeshTopology.cpp MeshBoolean.cpp MeshFixer.cpp Predicates.cpp
    FFDModeler.cpp AnnotationMaker.cpp DynamicGeometry.cpp TextureMapping.cpp
    GeometryMerger.cpp GeometryMapper.cpp GaussianGeometry.cpp GaussianSimplifier.cpp
    Math.cpp Utilities.cpp UtilitiesEx.cpp NaniteGeometry.cpp GeoReference.cpp
)
IF(MSVC AND MSVC_VERSION LESS 1909)
    # Disable supercluster in VS2015
ELSE()
    SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} AnnotationCluster.h)
    SET(LIBRARY_FILES ${LIBRARY_FILES} AnnotationCluster.cpp AnnotationCluster.h)
ENDIF()

ADD_DEFINITIONS(-DUSINGZ -DGLEW_STATIC -DGLEW_NO_GLU -DIMGUI_IMPL_OPENGL_LOADER_GLEW)
IF(VERSE_USE_EXTERNAL_GLES2)
    ADD_DEFINITIONS(-DGLEW_EGL -DIMGUI_IMPL_OPENGL_ES2)
ELSEIF(VERSE_USE_EXTERNAL_GLES3)
    ADD_DEFINITIONS(-DGLEW_EGL -DIMGUI_IMPL_OPENGL_ES3)
ENDIF()

IF(CINOLIB_FOUND)
    INCLUDE_DIRECTORIES(${CINOLIB_INCLUDE_DIR})
    ADD_DEFINITIONS(-DVERSE_WITH_CINOLIB)
ENDIF(CINOLIB_FOUND)

# Optional VkSplat backend: add its sources to this library instead of creating
# a separate target. helpers/vksplat_utils exports these variables before this
# subdirectory is processed.
IF(VERSE_WITH_VKSPLAT)
    LIST(APPEND LIBRARY_FILES GaussianTrainer.cpp ${VERSE_VKSPLAT_SOURCES})
ENDIF()

NEW_LIBRARY(${LIB_NAME} STATIC)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil)
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
IF(VERSE_WITH_VKSPLAT)
    # Do not add ${CMAKE_CURRENT_SOURCE_DIR}: it contains Math.h, which shadows
    # MSVC's <math.h> on case-insensitive filesystems and breaks <cmath>/<istream>.
    TARGET_INCLUDE_DIRECTORIES(${LIB_NAME} PRIVATE
        ${VERSE_VKSPLAT_INCLUDE_DIRS} ${VERSE_VKSPLAT_PRIVATE_INCLUDE_DIRS})
    TARGET_LINK_LIBRARIES(${LIB_NAME} ${VERSE_VKSPLAT_LIBRARIES})
ENDIF()

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_BINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
INSTALL(FILES ${LIBRARY_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse/modeling COMPONENT libosgverse-dev)
