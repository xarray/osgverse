SET(LIB_NAME osgVersePipeline)
SET(LIBRARY_INCLUDE_FILES
    Pipeline.h DeferredCallback.h UserInputModule.h ShadowModule.h DecalModule.h LightModule.h LightCluster.h
    HistoryBufferCallback.h ResourceManager.h LightDrawable.h SkyBox.h NodeSelector.h MultiEffectNode.h
    ExternalTexture2D.h SymbolManager.h Drawer2D.h IncrementalCompiler.h IntersectionManager.h Rasterizer.h
    ShaderLibrary.h RenderCallbackXR.h NISUpscaler.h VRSImageModule.h MeshletDrawable.h Allocator.h VolumetricCloud.h
    CloudFormBaker.h CSGNode.h PipelinePathTracing.h PathTracingMaterial.h
    Utilities.h Global.h PerfProfiler.h PerfAnalyzer.h NaniteRenderer.h GpuDriven.h
)
SET(VSM_INCLUDE_FILES
    vsm/VirtualShadowTypes.h vsm/VirtualShadowPageTable.h vsm/VirtualShadowTilePool.h
    vsm/VirtualShadowScheduler.h vsm/VirtualShadowMap.h vsm/VirtualShadowPageRenderer.h
    vsm/VirtualShadowModule.h
)
SET(LIBRARY_FILES ${LIBRARY_INCLUDE_FILES} ${VSM_INCLUDE_FILES}
    Pipeline.cpp PipelineStandard.cpp PipelineLoader.cpp DeferredCallback.cpp UserInputModule.cpp
    ShadowModule.cpp DecalModule.cpp LightModule.cpp LightCluster.cpp LightDrawable.cpp HistoryBufferCallback.cpp
    SkyBox.cpp NodeSelector.cpp MultiEffectNode.cpp SymbolManager.cpp Drawer2D.cpp IncrementalCompiler.cpp
    IntersectionManager.cpp Rasterizer.cpp ShaderLibrary.cpp RenderCallbackXR.cpp ExternalTexture2D.cpp
    NISUpscaler.cpp VRSImageModule.cpp MeshletDrawable.cpp VolumetricCloud.cpp CloudFormBaker.cpp CSGNode.cpp CSGNodeRenderer.cpp
    ResourceManager.cpp PipelinePathTracing.cpp PathTracingMaterial.cpp GpuDriven.cpp
    Utilities.cpp UtilitiesEx.cpp UtilitiesAgent.cpp PerfProfiler.cpp PerfAnalyzer.cpp NaniteRenderer.cpp
    vsm/VirtualShadowPageTable.cpp vsm/VirtualShadowTilePool.cpp vsm/VirtualShadowScheduler.cpp
    vsm/VirtualShadowMap.cpp vsm/VirtualShadowPageRenderer.cpp vsm/VirtualShadowModule.cpp
)

IF(MSVC AND NOT VERSE_USE_EXTERNAL_GLES)
    SET(LIBRARY_FILES ${LIBRARY_FILES} TsfFramework.cpp TsfFramework.h)
ENDIF()

IF(CMAKE_SIZEOF_VOID_P EQUAL 8 AND "avx2" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DVERSE_ENABLE_RASTERIZER)
ENDIF()
IF(VERSE_USE_NVGPU_ON_OPTIMUS)
    ADD_DEFINITIONS(-DVERSE_ENABLE_OPTIMUS_NVGPU)
ENDIF()

ADD_DEFINITIONS(-DGLEW_STATIC -DGLEW_NO_GLU)
IF(VERSE_USE_EXTERNAL_GLES2)
    ADD_DEFINITIONS(-DGLEW_EGL)
ELSEIF(VERSE_USE_EXTERNAL_GLES3)
    ADD_DEFINITIONS(-DGLEW_EGL)
ENDIF()

IF(VERSE_USE_EXTERNAL_GLES)  # FIXME: enable EGL under X11?
    IF(GBM_FOUND AND UNIX)
        ADD_DEFINITIONS(-DVERSE_WITH_GBM=1)
    ENDIF()
ENDIF()

IF(CUDA_FOUND AND VERSE_BUILD_WITH_CUDA)
    # Under Ubuntu with CUDA 12.8-13.0, see below to solve the math_functions.h exceptions:
    # https://forums.developer.nvidia.com/t/error-exception-specification-is-incompatible-for-cospi-sinpi-cospif-sinpif-with-glibc-2-41/323591/3
    SET(LIBRARY_FILES ${LIBRARY_FILES}
        chisel_gpu/cuda_integrator.cpp chisel_gpu/cuda_integrator.h
        chisel_gpu/fusion_kernel.cu chisel_gpu/kernel_launcher.h
        CudaUtils/BitDepth.cu CudaUtils/ColorSpace.cu CudaUtils/ColorSpace.h
        CudaUtils/Letterbox.cu CudaUtils/CudaUtilities.cu)
    ADD_DEFINITIONS(-DCCCL_IGNORE_MSVC_TRADITIONAL_PREPROCESSOR_WARNING -DVERSE_WITH_CUDA=1)
    NEW_CUDA_LIBRARY(${LIB_NAME} STATIC)
    TARGET_LINK_LIBRARIES(${LIB_NAME} ${CUDA_CUDA_LIBRARY})
ELSEIF(MUSA_FOUND AND VERSE_BUILD_WITH_MUSA)
    SET(LIBRARY_FILES ${LIBRARY_FILES}
        chisel_gpu/cuda_integrator.cpp chisel_gpu/cuda_integrator.h
        chisel_gpu/fusion_kernel.mu chisel_gpu/kernel_launcher.h
        MusaUtils/BitDepth.mu MusaUtils/ColorSpace.mu MusaUtils/ColorSpace.h
        MusaUtils/Letterbox.mu MusaUtils/CudaUtilities.mu)
    ADD_DEFINITIONS(-DVERSE_WITH_CUDA=1)
    NEW_CUDA_LIBRARY(${LIB_NAME} STATIC)
    TARGET_LINK_LIBRARIES(${LIB_NAME} ${MUSA_MUSA_LIBRARY})
ELSE()
    SET(LIBRARY_FILES ${LIBRARY_FILES} CudaUtilities_Fallback.cpp)
    NEW_LIBRARY(${LIB_NAME} STATIC)
ENDIF()

TARGET_LINK_LIBRARIES(${LIB_NAME} ${OPENGL_LIBRARIES} osgVerseDependency osgVerseModeling)
LINK_OSG_LIBRARY(${LIB_NAME} OpenThreads osg osgDB osgUtil osgGA osgViewer)
IF(OIDN_FOUND)
    INCLUDE_DIRECTORIES(${OIDN_INCLUDE_DIR})
    TARGET_LINK_LIBRARIES(${LIB_NAME} OpenImageDenoise)
ENDIF()
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)

INSTALL(TARGETS ${LIB_NAME} EXPORT ${LIB_NAME}
        RUNTIME DESTINATION ${INSTALL_BINDIR} COMPONENT libosgverse
        LIBRARY DESTINATION ${INSTALL_LIBDIR} COMPONENT libosgverse
        ARCHIVE DESTINATION ${INSTALL_ARCHIVEDIR} COMPONENT libosgverse-dev)
INSTALL(FILES ${LIBRARY_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse/pipeline COMPONENT libosgverse-dev)
INSTALL(FILES ${VSM_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse/pipeline/vsm COMPONENT libosgverse-dev)
