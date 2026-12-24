MACRO(NEW_SIMPLE_EXECUTABLE EXECUTABLE_NAME IS_CUDA SOURCE_FILE)

    SET(EXE_NAME ${EXECUTABLE_NAME})
    SET(EXECUTABLE_FILES ${SOURCE_FILE})
    IF(${IS_CUDA})
        NEW_CUDA_EXECUTABLE(${EXE_NAME} SHARED)
    ELSE(${IS_CUDA})
        NEW_EXECUTABLE(${EXE_NAME} SHARED)
    ENDIF(${IS_CUDA})

    IF(VERSE_STATIC_BUILD)
        GET_PROPERTY(PLUGIN_LIBRARIES_TO_LINK GLOBAL PROPERTY VERSE_PLUGIN_LIBRARIES)
        SET(EXTERNAL_LIBRARIES ${EXTERNAL_LIBRARIES} ${PLUGIN_LIBRARIES_TO_LINK})

        IF(VERSE_USE_OSG_STATIC)
            SET(OSGPLUGIN_LIBRARIES osgdb_glsl osgdb_trans osgdb_rot osgdb_scale osgdb_osg osgdb_rgb osgdb_bmp)
            SET(OSGPLUGIN_LIBRARIES ${OSGPLUGIN_LIBRARIES}
                osgdb_deprecated_osg osgdb_deprecated_osgsim osgdb_deprecated_osgtext
                osgdb_deprecated_osgviewer osgdb_deprecated_osgterrain)
            SET(OSGPLUGIN_LIBRARIES ${OSGPLUGIN_LIBRARIES}
                osgdb_serializers_osg osgdb_serializers_osgtext osgdb_serializers_osgterrain osgdb_serializers_osgsim)
            RELINK_OSGPLUGINS(OSGPLUGIN_LIBRARIES2 ${OSGPLUGIN_LIBRARIES})
            SET(EXTERNAL_LIBRARIES ${EXTERNAL_LIBRARIES} ${OSGPLUGIN_LIBRARIES2})
        ENDIF(VERSE_USE_OSG_STATIC)
    ENDIF(VERSE_STATIC_BUILD)

    TARGET_COMPILE_OPTIONS(${EXE_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
    TARGET_INCLUDE_DIRECTORIES(${EXE_NAME} PUBLIC ${EXTERNAL_INCLUDES})
    TARGET_LINK_LIBRARIES(${EXE_NAME} osgVerseAI osgVerseUI osgVerseReaderWriter osgVerseAnimation osgVersePipeline
                          osgVerseWrappers osgVerseModeling osgVerseScript osgVerseDependency ${EXTERNAL_LIBRARIES})
    LINK_OSG_LIBRARY(${EXE_NAME} OpenThreads osg osgDB osgUtil osgGA osgText osgSim osgTerrain osgViewer)
    IF(NOT VERSE_STATIC_BUILD)
        IF(MSVC AND VERSE_INSTALL_PDB_FILES)
            INSTALL(FILES $<TARGET_PDB_FILE:${EXE_NAME}> DESTINATION ${INSTALL_BINDIR} OPTIONAL)
        ENDIF()
    ENDIF()

ENDMACRO(NEW_SIMPLE_EXECUTABLE)

MACRO(NEW_TEST EXECUTABLE_NAME SOURCE_FILE)
    NEW_SIMPLE_EXECUTABLE(${EXECUTABLE_NAME} FALSE ${SOURCE_FILE})
    SET_PROPERTY(TARGET ${EXECUTABLE_NAME} PROPERTY FOLDER "TESTS")
ENDMACRO(NEW_TEST)

MACRO(NEW_EXAMPLE EXECUTABLE_NAME SOURCE_FILE)
    NEW_SIMPLE_EXECUTABLE(${EXECUTABLE_NAME} FALSE ${SOURCE_FILE})
    SET_PROPERTY(TARGET ${EXECUTABLE_NAME} PROPERTY FOLDER "EXAMPLES")
ENDMACRO(NEW_EXAMPLE)

# --- CTest registration ------------------------------------------------------
# Only programs that run without a window/GPU are registered here, because they must return 0
# on success and must not hang on a driver: `ctest` (or `ctest -L smoke`) then works on a
# headless machine. Labels: smoke = fast CPU self-test, net = needs internet access.
# GPU/visual examples stay manual (`osgVerse_Test_Xxx --view`); add them with a "gpu" label
# only after a real offscreen path exists.
ENABLE_TESTING()

# OSG binaries (and its osgPlugins folder) live next to OSG_LIB_DIR on Windows; putting that
# directory into PATH is what the run-time loader needs, so ctest works outside the IDE too
IF(OSG_LIB_DIR)
    GET_FILENAME_COMPONENT(VERSE_OSG_SDK_DIR "${OSG_LIB_DIR}" DIRECTORY)
    SET(VERSE_OSG_BIN_DIR "${VERSE_OSG_SDK_DIR}/bin")
ENDIF()

MACRO(ADD_VERSE_TEST TEST_NAME TEST_TARGET TEST_LABELS)
    IF(TARGET ${TEST_TARGET})
        ADD_TEST(NAME ${TEST_NAME} COMMAND $<TARGET_FILE:${TEST_TARGET}> ${ARGN})
        SET_TESTS_PROPERTIES(${TEST_NAME} PROPERTIES
            LABELS "${TEST_LABELS}"
            TIMEOUT 300
            SKIP_RETURN_CODE 77
            WORKING_DIRECTORY "$<TARGET_FILE_DIR:${TEST_TARGET}>")
        # Shared test conventions (see readerwriter/Utilities.h): fixtures come from assets/,
        # artifacts go to a per-test folder inside the build tree, so a case never writes into
        # its own bin folder nor depends on a developer's work/ directory
        SET_PROPERTY(TEST ${TEST_NAME} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "VERSE_TEST_DATA_DIR=set:${CMAKE_SOURCE_DIR}/assets")
        SET_PROPERTY(TEST ${TEST_NAME} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "VERSE_TEST_OUT_DIR=set:${CMAKE_BINARY_DIR}/Testing/artifacts/${TEST_NAME}")
        IF(VERSE_OSG_BIN_DIR)
            # path_list_prepend keeps the platform separator right (Windows ';' vs ':' elsewhere);
            # OSG_LIBRARY_PATH is what makes the stock osgPlugins-* folder searchable
            SET_PROPERTY(TEST ${TEST_NAME} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${VERSE_OSG_BIN_DIR}")
            SET_PROPERTY(TEST ${TEST_NAME} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "OSG_LIBRARY_PATH=path_list_prepend:${VERSE_OSG_BIN_DIR}")
        ENDIF()
        # Verse plugins are staged into <build>/bin/osgPlugins-* by NEW_PLUGIN, mirroring the
        # install layout; prepended last so the freshly built copies win over an installed set
        IF(VERSE_PLUGIN_STAGE_DIR)
            SET_PROPERTY(TEST ${TEST_NAME} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "OSG_LIBRARY_PATH=path_list_prepend:${VERSE_PLUGIN_STAGE_DIR}")
        ENDIF()
        IF(EXISTS "${THIRDPARTY_ROOT}/bin")
            SET_PROPERTY(TEST ${TEST_NAME} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${THIRDPARTY_ROOT}/bin")
        ENDIF()
    ENDIF()
ENDMACRO(ADD_VERSE_TEST)

MACRO(NEW_CUDA_EXAMPLE EXECUTABLE_NAME SOURCE_FILE)
    NEW_SIMPLE_EXECUTABLE(${EXECUTABLE_NAME} TRUE ${SOURCE_FILE})
    SET_PROPERTY(TARGET ${EXECUTABLE_NAME} PROPERTY FOLDER "EXAMPLES")
ENDMACRO(NEW_CUDA_EXAMPLE)

INCLUDE_DIRECTORIES(. ../3rdparty/libhv ../3rdparty/libhv/all)
ADD_DEFINITIONS(-DHV_STATICLIB)
# Layout: NEW_EXAMPLE sources (windowed demos) live here as *_example.cpp; NEW_TEST sources
# (unit/regression checks) live in misc/ as *_test.cpp. misc/ also keeps a few unregistered
# programs for reference, and deprecated/ holds the legacy tests behind VERSE_BUILD_DEPRECATED_TESTS.
IF(CUDA_FOUND AND VERSE_BUILD_WITH_CUDA)
    ADD_DEFINITIONS(-DVERSE_WITH_CUDA=1)
ENDIF()

IF(NOT VERSE_USE_EXTERNAL_GLES)
    NEW_TEST(osgVerse_Test_Compressing misc/compressing_test.cpp)
    NEW_TEST(osgVerse_Test_OSM_Parser misc/osm_parser_test.cpp)
    TARGET_INCLUDE_DIRECTORIES(osgVerse_Test_OSM_Parser PRIVATE ${CMAKE_SOURCE_DIR}/plugins/osgdb_osm)
    TARGET_SOURCES(osgVerse_Test_OSM_Parser PRIVATE
        ${CMAKE_SOURCE_DIR}/plugins/osgdb_osm/mini_osm/osm_reader.cpp
        ${CMAKE_SOURCE_DIR}/plugins/osgdb_osm/mini_osm/osm_xml.cpp
        ${CMAKE_SOURCE_DIR}/plugins/osgdb_osm/mini_osm/osm_pbf.cpp
        ${CMAKE_SOURCE_DIR}/plugins/osgdb_osm/mini_osm/miniz_impl.cpp)
    NEW_TEST(osgVerse_Test_Thread misc/hybrid_thread_test.cpp)
    NEW_TEST(osgVerse_Test_Volume_Rendering misc/volume_rendering_test.cpp)
    NEW_TEST(osgVerse_Test_Auto_LOD misc/auto_lod_test.cpp)
    NEW_TEST(osgVerse_Test_Nanite misc/nanite_test.cpp)  # Cluster LOD (nanite-like) DAG baking and visualizing
    IF(EXISTS "${CMAKE_SOURCE_DIR}/helpers/bim_reader/include/bim/BimScene.h")
        NEW_EXAMPLE(osgVerse_Test_Fragments_Instancing fragments_instancing_example.cpp)  # Forward-only Fragments instancing (A/B) benchmark example
        TARGET_INCLUDE_DIRECTORIES(osgVerse_Test_Fragments_Instancing PRIVATE
            ${CMAKE_SOURCE_DIR}/helpers/bim_reader/include)
        IF(TARGET osgdb_verse_bim)
            ADD_DEPENDENCIES(osgVerse_Test_Fragments_Instancing osgdb_verse_bim)
        ENDIF()
    ENDIF()
    NEW_TEST(osgVerse_Test_Sky_Box misc/sky_box_test.cpp)
    NEW_TEST(osgVerse_Test_Swig_Interface misc/swig_interface_test.cpp)
    NEW_TEST(osgVerse_Test_Python_Server misc/python_server_test.cpp)
    NEW_TEST(osgVerse_Test_Texture_Reprojection misc/texture_reprojection_test.cpp)  # Orbit capture and re-texturing example
ENDIF(NOT VERSE_USE_EXTERNAL_GLES)

NEW_EXAMPLE(osgVerse_Test_3DGS gaussian_splatting_example.cpp)  # 3D gaussian splatting load and render example
IF(VERSE_WITH_VKSPLAT)
    # VkSplat/GaussianTrainer are compiled into osgVerseModeling under the same flag.
    NEW_EXAMPLE(osgVerse_Test_Gaussian_Training gaussian_training_example.cpp)  # VkSplat-based 3DGS training example
ENDIF(VERSE_WITH_VKSPLAT)
NEW_EXAMPLE(osgVerse_Test_Earth earth_example.cpp)  # Lightweight earth, atmosphere and ocean creation example
NEW_EXAMPLE(osgVerse_Test_OGC ogc_service_example.cpp)  # OGC web services (WMS / WMTS / OGC API) smoke test example
NEW_TEST(osgVerse_Test_Node_Selector misc/node_selector_test.cpp)  # NodeSelector overlay state and selection bookkeeping
NEW_TEST(osgVerse_Test_Resource_Manager misc/resource_manager_test.cpp)  # ResourceManager sharing, lifetime and optimizer hooks
NEW_TEST(osgVerse_Test_Unity_Plugin misc/unity_plugin_test.cpp)  # osgdb_unity package/project loading checks
NEW_TEST(osgVerse_Test_Raster misc/raster_test.cpp)  # osgdb_raster formats + osgdb_tiff GeoTIFF georeferencing
IF(TARGET osgdb_verse_raster)
    ADD_DEPENDENCIES(osgVerse_Test_Raster osgdb_verse_raster)
ENDIF()
IF(TARGET osgdb_verse_tiff)
    ADD_DEPENDENCIES(osgVerse_Test_Raster osgdb_verse_tiff)
ENDIF()
IF(TARGET osgdb_verse_unity)
    ADD_DEPENDENCIES(osgVerse_Test_Unity_Plugin osgdb_verse_unity)
ENDIF()
IF(VERSE_WITH_COMMON_LIBRARIES)
    TARGET_INCLUDE_DIRECTORIES(osgVerse_Test_Unity_Plugin PRIVATE
        "${CMAKE_SOURCE_DIR}/helpers/toolchain_builder/zlib")
    IF(ZLIB_LIBRARY_RELEASE)
        TARGET_LINK_LIBRARIES(osgVerse_Test_Unity_Plugin ${ZLIB_LIBRARY_RELEASE})
    ELSE()
        TARGET_LINK_LIBRARIES(osgVerse_Test_Unity_Plugin zlib)
    ENDIF()
ELSE()
    FIND_PACKAGE(ZLIB REQUIRED)
    TARGET_LINK_LIBRARIES(osgVerse_Test_Unity_Plugin ZLIB::ZLIB)
ENDIF()
IF(EXISTS "${CMAKE_SOURCE_DIR}/helpers/bim_reader/tests/data/sample.frag")
    NEW_TEST(osgVerse_Test_BIM_Plugin misc/bim_plugin_test.cpp)  # osgdb_bim options and bim_reader fixture regression
    TARGET_INCLUDE_DIRECTORIES(osgVerse_Test_BIM_Plugin PRIVATE ${CMAKE_SOURCE_DIR}/helpers/bim_reader/include)
    TARGET_COMPILE_DEFINITIONS(osgVerse_Test_BIM_Plugin PRIVATE
        VERSE_BIM_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/helpers/bim_reader/tests/data")
    IF(TARGET osgdb_verse_bim)
        ADD_DEPENDENCIES(osgVerse_Test_BIM_Plugin osgdb_verse_bim)
    ENDIF()
ENDIF()
NEW_TEST(osgVerse_Test_Tangent_Generation misc/tangent_generation_test.cpp)
NEW_TEST(osgVerse_Test_IO_roundtrip misc/io_roundtrip_test.cpp)  # osgb/osgt/osg scene round trip (label: io)
NEW_TEST(osgVerse_Test_Tangent_Compression misc/tangent_compression_test.cpp)  # optional lossless tangent compression round trips
NEW_TEST(osgVerse_Test_Tiles_Metadata misc/tiles_metadata_test.cpp)  # ContextCapture metadata.xml SRS conversion checks
TARGET_INCLUDE_DIRECTORIES(osgVerse_Test_Tiles_Metadata PRIVATE ${CMAKE_SOURCE_DIR}/plugins/osgdb_3dtiles)
NEW_TEST(osgVerse_Test_Agent_Utilities misc/agent_utilities_test.cpp)  # AgentUtilities option/state/report checks
NEW_TEST(osgVerse_Test_GPKG misc/gpkg_test.cpp)  # GeoPackage reader smoke check (needs VERSE_GPKG_TEST_FILE)
NEW_TEST(osgVerse_Test_PBR_Layout misc/pbr_layout_test.cpp)  # pbrlayout pseudo-loader ORM packing check
NEW_TEST(osgVerse_Test_Modeling_Helpers misc/modeling_helpers_test.cpp)  # MathExpression / PointCloudQuery checks
NEW_TEST(osgVerse_Test_KTX misc/ktx_test.cpp)  # KTX2 BasisU format preconditions and round trip
NEW_EXAMPLE(osgVerse_Test_Cloud_Rendering cloud_rendering_example.cpp)  # Volumetric cloud rendering example
IF(MSVC)
    # The HUD text in this example uses Chinese UTF-8 literals; tell MSVC to decode the
    # source as UTF-8 instead of the system code page.
    TARGET_COMPILE_OPTIONS(osgVerse_Test_Cloud_Rendering PRIVATE /utf-8)
ENDIF()
NEW_EXAMPLE(osgVerse_Test_Forward_Pbr forward_pbr_example.cpp)  # Forward PBR rendering pass example
NEW_EXAMPLE(osgVerse_Test_PathTrace pathtrace_example.cpp)  # Progressive GPU path tracing pipeline example
NEW_EXAMPLE(osgVerse_Test_Pipeline pipeline_example.cpp)  # Basic pipeline usage and platform-testing example
NEW_EXAMPLE(osgVerse_Test_Report_Graph report_graph_example.cpp)  # Scene graph structure printer example
NEW_EXAMPLE(osgVerse_Test_Shader_Library shader_library_example.cpp)  # Shader library loading and platform-testing example
NEW_EXAMPLE(osgVerse_Test_Shadow shadow_example.cpp)  # Shadow algorithm and efficiency testing example
NEW_EXAMPLE(osgVerse_Test_Decal decal_example.cpp)  # Screen-space decal / overlay module example
NEW_EXAMPLE(osgVerse_Test_Many_Lights many_lights_example.cpp)  # Many lights with clustered light culling example
NEW_EXAMPLE(osgVerse_Test_Perf_Profile perf_profile_example.cpp)  # Per-model GPU/counter/resource profiling example with HUD

IF(NOT VERSE_USE_OHOS)
    NEW_EXAMPLE(osgVerse_Test_Video video_example.cpp)  # Hardware video decoding/encoding example (NV Codec or libVA)
ENDIF()

IF(MSVC AND MSVC_VERSION LESS 1909)
    # Disable some modern examples and tests in VS2015
ELSE()
    NEW_EXAMPLE(osgVerse_Test_Plugins plugins_example.cpp)  # Auto-check dependencies and printing out example
ENDIF()

IF(VERSE_SUPPORT_CPP17)
    IF(GGML_FOUND)
        NEW_EXAMPLE(osgVerse_Test_GGML ggml_related_example.cpp)  # GGML-based AI model load and inference example
    ENDIF(GGML_FOUND)

    IF(LIBCEF_FOUND)
        NEW_EXAMPLE(osgVerse_Test_HTML5 html5_cef_example.cpp)  # HTML5 page loading and rendering example based on libCEF
    ENDIF(LIBCEF_FOUND)
ENDIF()

IF(ONNXRUNTIME_FOUND)
    NEW_EXAMPLE(osgVerse_Test_Onnx onnx_engine_example.cpp)  # ONNX-based AI model load and inference example
ENDIF(ONNXRUNTIME_FOUND)

IF(NOT VERSE_USE_EXTERNAL_GLES)
    NEW_EXAMPLE(osgVerse_Test_CSG_Node csg_node_example.cpp)  # OpenCSG (SCS) based CSG node example
    NEW_EXAMPLE(osgVerse_Test_ImGui imgui_example.cpp)  # Basic IMGUI-based UI example  // FIXME: add Drawer2D usage
    NEW_EXAMPLE(osgVerse_Test_MCP_Server mcp_server_example.cpp)  # Basic MCP server support example
    NEW_EXAMPLE(osgVerse_Test_Media_Stream media_stream_example.cpp)  # Media pushing/playing example with RTC data channel commands
    NEW_EXAMPLE(osgVerse_Test_Mesh_Process mesh_process_example.cpp)  # Basic mesh processing example  // FIXME: with simple hint UI
    NEW_EXAMPLE(osgVerse_Test_Navigation navigation_example.cpp)  # Mesh-based path-finding and navigating example with recast-nav
    NEW_EXAMPLE(osgVerse_Test_Occlusion_Cull occlusion_cull_example.cpp)  # Soft-rasterizer based culling example  // FIXME: with huge data...
    NEW_EXAMPLE(osgVerse_Test_Paging_Lod paging_lod_example.cpp)  # Paging LOD optimization and creation example  // FIXME: with simple UI
    NEW_EXAMPLE(osgVerse_Test_Particle_U3D particle_u3d_example.cpp)  # Unity-like particle effect example  // FIXME: more effects
    NEW_EXAMPLE(osgVerse_Test_Particle_Cloud particle_cloud_example.cpp)  # Convert data to particle example  // FIXME: merge with last example
    NEW_EXAMPLE(osgVerse_Test_Pbr_Prerequisite pbr_prerequisite_example.cpp)  # PBR necessary textures creator example
    NEW_EXAMPLE(osgVerse_Test_Player_Animation player_animation_example.cpp)  # Player animation example with Mixamo clips and HUD controls
    NEW_EXAMPLE(osgVerse_Test_Point_Cloud point_cloud_example.cpp)  # Point cloud with simple picking example  // FIXME: add eye-doming, UI
    NEW_EXAMPLE(osgVerse_Test_Polygon2D polygon2d_example.cpp)  # 2D polygon processing example  // FIXME: with simple hint UI
    NEW_EXAMPLE(osgVerse_Test_Symbols symbols_example.cpp)  # Massive symbol/label example  // FIXME: show on earth, with picking and UI
    NEW_EXAMPLE(osgVerse_Test_Tween_Animation tween_animation_example.cpp)  # Tween animation path example  // FIXME: with simple UI
    NEW_EXAMPLE(osgVerse_Test_Virtual_Shadow virtual_shadow_example.cpp)  # Virtual shadow map page/atlas test example  // FIXME: needs desktop GL (glGetTexImage, Texture2DArray)
    NEW_EXAMPLE(osgVerse_Test_Vision_Device vision_device_example.cpp)  # Vision device (webcam, RGBD...) example  // FIXME: with simple UI

    NEW_EXAMPLE(osgVerse_Test_Physics_Basic physics_basic_example.cpp)  # Basic rigid physics example  // FIXME: with simple hint UI
    NEW_EXAMPLE(osgVerse_Test_Physics_Character physics_character_example.cpp)  # Physics character walking example  // FIXME: with simple hint UI
    NEW_EXAMPLE(osgVerse_Test_Physics_Joint physics_joint_example.cpp)  # Physics joint/constraint types example  // FIXME: with simple hint UI
    NEW_EXAMPLE(osgVerse_Test_Physics_Human physics_human_example.cpp)  # Physics human (ragdoll) example  // FIXME: with simple hint UI
    
    IF(MSVC AND MSVC_VERSION LESS 1909)
        # Disable some modern examples and tests in VS2015
    ELSE()
        NEW_EXAMPLE(osgVerse_Test_POI_Cluster poi_cluster_example.cpp)  # POI features reading and clustering example  // FIXME: with simple UI
    ENDIF()

    IF(OSG_MAJOR_VERSION GREATER 2 AND OSG_MINOR_VERSION GREATER 5)
        NEW_EXAMPLE(osgVerse_Test_Scripting scripting_example.cpp)  # Script usage example  // FIXME: with simple hint UI
    ENDIF()

    IF(VERSE_SUPPORT_CPP17)
        SET(CMAKE_CXX_STANDARD 17)
    ENDIF(VERSE_SUPPORT_CPP17)
ENDIF(NOT VERSE_USE_EXTERNAL_GLES)

IF(VERSE_BUILD_DEPRECATED_TESTS)
    IF(NOT VERSE_USE_EXTERNAL_GLES)
        NEW_TEST(osgVerse_Test_FastRtt deprecated/fast_rtt_test.cpp)
        NEW_TEST(osgVerse_Test_CubeRtt deprecated/render_to_cube_test.cpp)
        NEW_TEST(osgVerse_Test_Obb_KDop deprecated/obb_kdop_test.cpp)
        NEW_TEST(osgVerse_Test_Mesh_Boolean deprecated/mesh_boolean_test.cpp)
        NEW_TEST(osgVerse_Test_Auto_Imposter deprecated/auto_imposter_test.cpp)
        NEW_TEST(osgVerse_Test_Texture_Mapping deprecated/texture_mapping_test.cpp)
        NEW_TEST(osgVerse_Test_HUD_Text deprecated/hud_text_test.cpp)
        NEW_TEST(osgVerse_Test_CSG deprecated/csg_stencil_test.cpp)
        IF(MSVC_VERSION GREATER 1900)
            NEW_TEST(osgVerse_Test_Restful_Server deprecated/restful_server_test.cpp)
        ENDIF(MSVC_VERSION GREATER 1900)

        IF(OSG_MAJOR_VERSION GREATER 2 AND OSG_MINOR_VERSION GREATER 5)
            NEW_TEST(osgVerse_Test_Indirect_Draw deprecated/indirect_drawing_test.cpp)
            NEW_TEST(osgVerse_Test_Tessellation deprecated/tessellation_test.cpp)
            NEW_TEST(osgVerse_Test_MultiView_Shader deprecated/multiview_shader_test.cpp)
            NEW_TEST(osgVerse_Test_Instance_Param deprecated/instance_param_test.cpp)
        ENDIF()
    ENDIF(NOT VERSE_USE_EXTERNAL_GLES)
ENDIF(VERSE_BUILD_DEPRECATED_TESTS)

# Headless smoke tests (CPU only or network only, no GL context required).
# ADD_VERSE_TEST(<test name> <target> <labels> [args...])
ADD_VERSE_TEST(osgVerse_Test_OSM_Parser osgVerse_Test_OSM_Parser smoke)
ADD_VERSE_TEST(osgVerse_Test_Compressing osgVerse_Test_Compressing smoke --advisor)
ADD_VERSE_TEST(osgVerse_Test_Node_Selector osgVerse_Test_Node_Selector smoke)
ADD_VERSE_TEST(osgVerse_Test_Resource_Manager osgVerse_Test_Resource_Manager "smoke;io")
ADD_VERSE_TEST(osgVerse_Test_Tangent_Generation osgVerse_Test_Tangent_Generation "smoke;io")
ADD_VERSE_TEST(osgVerse_Test_Unity_Plugin osgVerse_Test_Unity_Plugin "smoke;io")
IF(TARGET osgVerse_Test_BIM_Plugin)
    ADD_VERSE_TEST(osgVerse_Test_BIM_Plugin osgVerse_Test_BIM_Plugin "smoke;bim")
ENDIF()
ADD_VERSE_TEST(osgVerse_Test_PBR_Layout osgVerse_Test_PBR_Layout smoke)
ADD_VERSE_TEST(osgVerse_Test_Modeling_Helpers osgVerse_Test_Modeling_Helpers smoke)
ADD_VERSE_TEST(osgVerse_Test_IO_roundtrip osgVerse_Test_IO_roundtrip "smoke;io")
ADD_VERSE_TEST(osgVerse_Test_Tangent_Compression osgVerse_Test_Tangent_Compression "smoke;io")
ADD_VERSE_TEST(osgVerse_Test_Tiles_Metadata osgVerse_Test_Tiles_Metadata "smoke;io")
ADD_VERSE_TEST(osgVerse_Test_KTX osgVerse_Test_KTX "smoke;io")
ADD_VERSE_TEST(osgVerse_Test_Raster osgVerse_Test_Raster "smoke;io" --mode raster)
ADD_VERSE_TEST(osgVerse_Test_Raster_GeoTiff osgVerse_Test_Raster "smoke;io" --mode geotiff)
ADD_VERSE_TEST(osgVerse_Test_Agent_Utilities osgVerse_Test_Agent_Utilities smoke)
ADD_VERSE_TEST(osgVerse_Test_OGC osgVerse_Test_OGC net --service wms --dump-only)

# Plugin loading: proves that the built plugin set is found and instantiated without a GL context
ADD_VERSE_TEST(osgVerse_Test_Plugins_OGC osgVerse_Test_Plugins smoke --ext verse_ogc)
ADD_VERSE_TEST(osgVerse_Test_Plugins_TMS osgVerse_Test_Plugins smoke --ext verse_tms)
ADD_VERSE_TEST(osgVerse_Test_Plugins_GeoJson osgVerse_Test_Plugins smoke --ext verse_geojson)
ADD_VERSE_TEST(osgVerse_Test_Plugins_PmTiles osgVerse_Test_Plugins smoke --ext verse_pmtiles)
ADD_VERSE_TEST(osgVerse_Test_Plugins_GPKG osgVerse_Test_Plugins smoke --ext verse_gpkg)

# The GeoPackage case needs a fixture (work/verify_gpkg.py generates it), so it is registered
# only when the environment variable points at one; see AGENTS.md "CTest"
IF(EXISTS "$ENV{VERSE_GPKG_TEST_FILE}")
    ADD_VERSE_TEST(osgVerse_Test_GPKG osgVerse_Test_GPKG gpkg --file "$ENV{VERSE_GPKG_TEST_FILE}")
ENDIF()
