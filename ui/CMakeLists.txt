SET(LIB_NAME osgVerseUI)
SET(LIBRARY_INCLUDE_FILES Utilities.h ImGui.h ImGuiComponents.h
    SerializerInterface.h SceneHierarchy.h SceneNavigation.h)
SET(LIBRARY_FILES ${LIBRARY_INCLUDE_FILES}
    Utilities.cpp ImGui.cpp ImGui3D.cpp ImGuiComponents.cpp ImGui.Internal.h ImGui.Styles.h
    SerializerInterface.cpp SceneHierarchy.cpp SceneNavigation.cpp
    serializers/object_serializer.cpp serializers/image_serializer.cpp
    serializers/bool_serializer.cpp serializers/string_serializer.cpp
    serializers/value_serializer.cpp serializers/vector_serializer.cpp
    serializers/enum_serializer.cpp serializers/matrix_serializer.cpp
    serializers/quat_serializer.cpp serializers/bound_serializer.cpp
    serializers/list_serializer.cpp serializers/empty_serializer.cpp
    serializers/stateset_serializer.cpp serializers/serializer_utils.cpp
    serializers/array_serializer.cpp serializers/primitive_set_serializer.cpp
    serializers/uniform_serializer.cpp serializers/program_serializer.cpp
    compontents/SpiderEditor.cpp compontents/Timeline.cpp
    compontents/VirtualKeyboard.cpp compontents/NavigationCube.cpp
)

IF(LIBCEF_FOUND)
    IF(VERSE_SUPPORT_CPP17)
        INCLUDE_DIRECTORIES(${LIBCEF_INCLUDE_DIR})
        SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} CefWebManager.h)
        SET(LIBRARY_FILES ${LIBRARY_FILES} CefWebManager.cpp CefWebManager.h)
    ELSE()
        MESSAGE("[osgVerse] C++ 17 standard is disabled at present. "
                "osgVerseUI features will be ignored: 'cef-web'.")
    ENDIF()
ENDIF(LIBCEF_FOUND)

INCLUDE_DIRECTORIES(../3rdparty/imgui)
ADD_DEFINITIONS(-DGLEW_STATIC -DGLEW_NO_GLU -DIMGUI_IMPL_OPENGL_LOADER_GLEW)
IF(VERSE_USE_EXTERNAL_GLES2)
    IF(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        # iOS has no EGL (it renders through EAGL); GLEW_EGL would pull in
        # <EGL/eglplatform.h>, which the iPhoneOS SDK does not provide
        ADD_DEFINITIONS(-DIMGUI_IMPL_OPENGL_ES2)
    ELSE()
        ADD_DEFINITIONS(-DGLEW_EGL -DIMGUI_IMPL_OPENGL_ES2)
    ENDIF()
ELSEIF(VERSE_USE_EXTERNAL_GLES3)
    IF(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        ADD_DEFINITIONS(-DIMGUI_IMPL_OPENGL_ES3)
    ELSE()
        ADD_DEFINITIONS(-DGLEW_EGL -DIMGUI_IMPL_OPENGL_ES3)
    ENDIF()
ENDIF()
NEW_LIBRARY(${LIB_NAME} STATIC)

TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseModeling osgVerseScript)
IF(LIBCEF_FOUND AND VERSE_SUPPORT_CPP17)
    IF(WIN32)
        TARGET_LINK_LIBRARIES(${LIB_NAME} libcef libcef_dll_wrapper)
    ELSE()
        TARGET_LINK_LIBRARIES(${LIB_NAME} cef cef_dll_wrapper)
    ENDIF()
ENDIF()

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_BINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
INSTALL(FILES ${LIBRARY_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse/ui COMPONENT libosgverse-dev)
