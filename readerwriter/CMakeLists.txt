SET(LIB_NAME osgVerseReaderWriter)
SET(LIBRARY_INCLUDE_FILES
    Utilities.h OsgbTileOptimizer.h DracoProcessor.h FileCache.h DatabasePager.h
    TextureSizeAdvisor.h TileCallback.h EarthManipulator.h OrbitObjectManipulator.h
    VisionDevice.h MaterialGraph.h NamedObjectFinder.h FeatureDefinition.h SolarPosition.h
    MeshInternalOptimizer.h TextureReprojector.h OsgbTileCreator.h GaussianTileCreator.h
    VectorTileCreator.h SaveScene3dtiles.h TileTopGrid.h GeoRaster.h Export.h
)
SET(LIBRARY_FILES ${LIBRARY_INCLUDE_FILES}
    LoadSceneFBX.cpp LoadSceneFBX.h SaveSceneFBX.cpp SaveSceneFBX.h
    LoadSceneGLTF.cpp LoadSceneGLTFv1.cpp LoadSceneGLTF.h SaveSceneGLTF.cpp SaveSceneGLTF.h
    LoadTextureKTX.cpp LoadTextureKTX.h SafeGltfInput.cpp SafeGltfInput.h
    DracoProcessor.cpp FileCache.cpp DatabasePager.cpp OsgbTileOptimizer.cpp FeatureDefinition.cpp
    GeoRaster.cpp
    TextureSizeAdvisor.cpp TileCallback.cpp EarthManipulator.cpp VisionDevice.cpp MaterialGraph.cpp
    OrbitObjectManipulator.cpp MeshInternalOptimizer.cpp TextureReprojector.cpp
    OsgbTileCreator.cpp GaussianTileCreator.cpp VectorTileCreator.cpp
    SaveScene3dtiles.cpp
    MimeTypes.cpp GLEnums.cpp Utilities.cpp UtilitiesEx.cpp XzDecode.cpp
    # LZMA SDK decoder (public domain) used by decompressXz() for .xz containers
    ../3rdparty/lzma/LzmaDec.c ../3rdparty/lzma/Lzma2Dec.c
)

IF(VERSE_USE_OHOS)
    # Native OpenHarmony window backed by the ArkUI XComponent's OHNativeWindow.
    SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} GraphicsWindowOHOS.h)
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowOHOS.cpp GraphicsWindowOHOS.h)
    # Examples still register the GLFW/SDL windows via USE_GRAPICSWINDOW_IMPLEMENTATION,
    # so keep their registration stubs to satisfy those references.
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowGLFW_Fallback.cpp)
ELSEIF(IOS)
    # iOS has no EGL for glfw3native.h; keep only the registration stub
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowGLFW_Fallback.cpp)
ELSE()
    SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} GraphicsWindowGLFW.h)
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowGLFW.cpp GraphicsWindowGLFW.h)
ENDIF()

IF(WIN32 AND NOT VERSE_USE_EXTERNAL_GLES)
    SET(LIBRARY_WIN32_INCLUDE_FILES GraphicsWindowWin32NV.h)
    SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} ${LIBRARY_WIN32_INCLUDE_FILES})
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowWin32NV.cpp ${LIBRARY_WIN32_INCLUDE_FILES})
ENDIF(WIN32 AND NOT VERSE_USE_EXTERNAL_GLES)

IF(SDL3_FOUND)
    INCLUDE_DIRECTORIES(${SDL3_INCLUDE_DIR})
ELSEIF(SDL2_FOUND OR USE_WASM_OPTIONS)
    INCLUDE_DIRECTORIES(${SDL2_INCLUDE_DIR})
ENDIF()

IF(SDL3_FOUND OR SDL2_FOUND OR USE_WASM_OPTIONS)
    IF(VULKAN_FOUND)
        SET(LIBRARY_SDL_INCLUDE_FILES VulkanExtension.h)
        INCLUDE_DIRECTORIES(${VULKAN_INCLUDE_DIR})
        ADD_DEFINITIONS(-DVERSE_WITH_VULKAN=1)
    ENDIF(VULKAN_FOUND)

    SET(LIBRARY_SDL_INCLUDE_FILES ${LIBRARY_SDL_INCLUDE_FILES} GraphicsWindowSDL.h)
    SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} ${LIBRARY_SDL_INCLUDE_FILES})
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowSDL.cpp ${LIBRARY_SDL_INCLUDE_FILES})
    IF(APPLE AND NOT USE_WASM_OPTIONS)
        SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowSDL_Utils.mm)
    ENDIF()
ELSE()
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowSDL_Fallback.cpp)
ENDIF()

# WebGPU windowing system, only used by the WebGPU (gles-on-webgpu) build
IF(VERSE_USE_WEBGPU)
    SET(LIBRARY_INCLUDE_FILES ${LIBRARY_INCLUDE_FILES} GraphicsWindowWGPU.h)
    SET(LIBRARY_FILES ${LIBRARY_FILES} GraphicsWindowWGPU.cpp)
ENDIF(VERSE_USE_WEBGPU)

INCLUDE_DIRECTORIES(../3rdparty ../3rdparty/libhv ../3rdparty/libhv/all
                    ../3rdparty/stb ../3rdparty/rapidjson ../helpers/toolchain_builder)
ADD_DEFINITIONS(-DVERSE_RW_LIBRARY -DKHRONOS_STATIC -DHV_STATICLIB
                -DIDXTYPEWIDTH=32 -DREALTYPEWIDTH=32)  # METIS
IF(DRACO_FOUND)
    ADD_DEFINITIONS(-DVERSE_USE_DRACO)
    INCLUDE_DIRECTORIES(${DRACO_INCLUDE_DIR})
ENDIF(DRACO_FOUND)

IF(VERSE_WITH_COMMON_LIBRARIES)
    ADD_DEFINITIONS(-DVERSE_USE_ZLIB)
ENDIF(VERSE_WITH_COMMON_LIBRARIES)

IF(VERSE_STATIC_BUILD)
    NEW_LIBRARY(${LIB_NAME} STATIC)
ELSE()
    NEW_LIBRARY(${LIB_NAME} SHARED)
ENDIF()

TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
TARGET_LINK_LIBRARIES(${LIB_NAME} osgVerseDependency osgVerseAnimation osgVerseModeling osgVersePipeline)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgViewer)
IF(APPLE)
    TARGET_LINK_LIBRARIES(${LIB_NAME} "-framework QuartzCore")
    TARGET_LINK_LIBRARIES(${LIB_NAME} objc)
ENDIF(APPLE)

IF(VERSE_USE_OHOS)
    # GraphicsWindowOHOS queries the XComponent surface size via
    # OH_NativeWindow_NativeWindowHandleOpt(), provided by libnative_window.so.
    IF(OSG_EGL_LIBRARY)
        GET_FILENAME_COMPONENT(OHOS_NATIVE_LIB_DIR "${OSG_EGL_LIBRARY}" DIRECTORY)
        TARGET_LINK_LIBRARIES(${LIB_NAME} "${OHOS_NATIVE_LIB_DIR}/libnative_window.so")
    ENDIF()
ELSE()
    TARGET_LINK_LIBRARIES(${LIB_NAME} glfw)
ENDIF()

IF(SDL3_FOUND)
    TARGET_LINK_LIBRARIES(${LIB_NAME} SDL3)
ELSEIF(SDL2_FOUND)
    TARGET_LINK_LIBRARIES(${LIB_NAME} SDL2 SDL2main)
ENDIF()

IF(DRACO_FOUND)
    #TARGET_LINK_LIBRARIES(${LIB_NAME} debug draco${VERSE_DEBUG_POSTFIX} optimized draco)
    TARGET_LINK_LIBRARIES(${LIB_NAME} draco)
ENDIF(DRACO_FOUND)

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_BINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
INSTALL(FILES ${LIBRARY_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse/readerwriter COMPONENT libosgverse-dev)
IF(NOT VERSE_STATIC_BUILD)
    IF(MSVC AND VERSE_INSTALL_PDB_FILES)
        INSTALL(FILES $<TARGET_PDB_FILE:${LIB_NAME}> DESTINATION ${INSTALL_BINDIR} OPTIONAL)
    ENDIF()
ENDIF()
