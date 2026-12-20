SET(EXE_NAME osgVerse_Game_HumanSculpt)
SET(EXECUTABLE_FILES
    GameHumanSculpt.cpp MhrAsset.cpp MhrAsset.h
    BodyParameters.cpp BodyParameters.h
    FaceParameters.cpp FaceParameters.h FaceSculpt.cpp FaceSculpt.h
    ProjectState.cpp ProjectState.h CharacterExport.cpp CharacterExport.h
    MhrAnimation.cpp MhrAnimation.h MhrCorrectives.cpp MhrCorrectives.h
    MhrMaterials.cpp MhrMaterials.h SculptUI.cpp SculptUI.h
)
NEW_EXECUTABLE(${EXE_NAME} SHARED)
SET_PROPERTY(TARGET ${EXE_NAME} PROPERTY FOLDER "APPLICATIONS")
TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseUI osgVerseAnimation osgVersePipeline
                      osgVerseReaderWriter osgVerseModeling osgVerseWrappers
                      osgVerseDependency ${EXTERNAL_LIBRARIES})
LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgViewer)
TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_COMPILE_DEFINITIONS(${EXE_NAME} PRIVATE
    HUMANSCULPT_MODEL_SOURCE="${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_base_v1.mhrc")
USE_MSVC_DEBUGGER(${EXE_NAME} "${THIRDPARTY_ROOT}/bin;${OSG_BUILD_INCLUDE_DIR}/../bin")
IF(MSVC AND VERSE_INSTALL_PDB_FILES)
    INSTALL(FILES $<TARGET_PDB_FILE:${EXE_NAME}> DESTINATION ${INSTALL_BINDIR} OPTIONAL)
ENDIF()

# Stage the compact base asset next to the executable so a build-tree run works
# without relying on the source-tree fallback path.
ADD_CUSTOM_COMMAND(TARGET ${EXE_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_base_v1.mhrc"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/mhr_base_v1.mhrc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/LICENSE.txt"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/NOTICE.md"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/NOTICE.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_body_params.json"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/mhr_body_params.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_face_params.json"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/mhr_face_params.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_face_landmarks.json"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/mhr_face_landmarks.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_correctives_v1.mhrp"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/mhr_correctives_v1.mhrp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/HUMANOIT_NOTICE.md"
            "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/HUMANOIT_NOTICE.md"
)
FOREACH(TEX skin_albedo.webp skin_normal.webp skin_orm.webp eye_albedo.webp teeth_albedo.webp)
    ADD_CUSTOM_COMMAND(TARGET ${EXE_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/textures"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/textures/${TEX}"
                "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mhr/textures/${TEX}")
    INSTALL(FILES "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/textures/${TEX}"
            DESTINATION "models/Characters/mhr/textures")
ENDFOREACH()
INSTALL(FILES
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_base_v1.mhrc"
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_body_params.json"
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_face_params.json"
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_face_landmarks.json"
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/mhr_correctives_v1.mhrp"
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/LICENSE.txt"
        "${CMAKE_SOURCE_DIR}/assets/models/Characters/mhr/NOTICE.md"
        "${CMAKE_CURRENT_SOURCE_DIR}/HUMANOIT_NOTICE.md"
        DESTINATION "models/Characters/mhr")

# Stage the Mixamo animation clips used by the M4 retargeting layer.
FOREACH(CLIP Climbing Dying Kneeling Taunt WalkStrafeLeft)
    ADD_CUSTOM_COMMAND(TARGET ${EXE_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mixamo"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/assets/models/Characters/mixamo/${CLIP}.fbx"
                "$<TARGET_FILE_DIR:${EXE_NAME}>/../models/Characters/mixamo/${CLIP}.fbx")
    INSTALL(FILES "${CMAKE_SOURCE_DIR}/assets/models/Characters/mixamo/${CLIP}.fbx"
            DESTINATION "models/Characters/mixamo")
ENDFOREACH()
