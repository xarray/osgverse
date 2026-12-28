![osgVerse](assets/misc/logo.jpg)
# osgVerse
[![GitHub Actions CI](https://github.com/xarray/osgverse/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/xarray/osgverse/actions/workflows/ci.yml)
[![Gitee Go CI](https://img.shields.io/badge/Gitee%20Go-CI-blue?logo=gitee)](https://gitee.com/xarray/osgverse/gitee_go/pipelines)

#### Introduction
osgVerse, a complete 3D engine solution based on OpenSceneGraph.
| Operating System | Compiler                     | Supported          | Notes |
|------------------|------------------------------|--------------------|-------|
| Windows 10-11    | Visual Studio 2017-2026      | :heavy_check_mark: |       |
| Windows 7-11     | Visual Studio 2015           | :heavy_check_mark: | Requires VS2015 SP3 |
| Windows 10-11    | MSYS2 (GCC 10.2)             | :heavy_check_mark: |       |
| Windows 10-11    | Intel Compiler 2023          | :heavy_check_mark: | cmake -DCMAKE_C_COMPILER=icx -DCMAKE_CXX_COMPILER=icx -GNinja .. |
| Windows 10 UWP   | Visual Studio 2017-2022      | :heavy_check_mark: | (TODO) Need to compile an example app |
| Ubuntu 18-26     | GCC 7.5 (or later)           | :heavy_check_mark: |       |
| Debian 11.7.0    | GCC 10.2 (or later)          | :heavy_check_mark: |       |
| Kylin v10-11     | GCC 8.3 (or later)           | :heavy_check_mark: | If GL not found, set VERSE_FIND_LEGACY_OPENGL to ON |
| NeoKylin v7      | GCC 8.5 (built manually)     | :heavy_check_mark: | Must disable VERSE_USE_GLIBCXX11_ABI |
| UOS v20          | GCC 8.3 (or later)           | :heavy_check_mark: |       |
| Mac OS X >14.4   | XCode                        | :heavy_check_mark: | Use Googla Angle to switch to Metal |
| Android          | Android SDK 32 & NDK 27d     | :heavy_check_mark: | APK demo in `android/` folder |
| OpenHarmony      | HarmonyCmd-26.0 (or later)   | :heavy_check_mark: | HAP demo in `harmony/`, see HarmonyOS section below |
| IOS              |                              | :heavy_check_mark: | (TODO) Need a demo |
| WebAssmebly      | Emscripten 3.1.64 (or later) | :heavy_check_mark: | Supports GLES2 (WebGL1) and GLES3 (WebGL2) |
| WebGPU           | Emscripten 5.0.0 (or later) | :heavy_check_mark: | Supports GLES3 (with gles-on-webgpu) |

#### Main Features (ongoing to v1.0)
- [x] Supports from OSG 3.1.1 to the latest version, and GLSL 1.2 to 4.6, so to work with most hardware in the world.
- [x] Supports PBR-based rendering and deferred pipeline, with real-time shadowing and deferred lighting.
- [x] Supports physics simuation based on Box3D/Bullet3 library, and character animation based on OZZ library.
- [x] Supports complex model simplication, optimizing and tiling, and saving to OSGB format for better efficiency.
- [x] Provides database plugins (leveldb, mongodb, mbtiles, odbc), for reading models and tiles from database rather than local folders.
- [x] Provides media streaming plugin, which supports playing RTSP and streaming through WebRTC / Websockets.
- [x] Provides video decoding plugins based on GPU (with NVCUVID or LibVA), without CPU copying overload.
- [x] Provides scripting functionalities to support Python/JsonRPC scripting using OSGB serialization.
- [x] Supports GL3 Core profile, GLES2 and GLES3. Google Angle is also supported for bridging low-level APIs like Vulkan and DirectX.
- [x] Supports 3D Gaussian Splatting rendering and related formats: PLY, SPZ, SPLAT, PlayCanvas SOG and XGrids LCC.
- [x] Supports 3D Gaussian Splatting training from COLMAP datasets using an optional VkSplat submodule (`helpers/vksplat`) with a Vulkan-compute backend, exporting to PLY or GaussianGeometry.
- [x] Supports dependency-free earth scene construction and high quality terrain/atmosphere/ocean rendering. (without osgEarth)
- [ ] (PARTLY) Supports major desktop and mobile operating systems, including Windows, Linux, Mac OSX, Android, Harmony and IOS.
- [x] Supports major embedded devices with GPU supports, including ARM and RISC-V.
- [x] Supports Emscripten / WASM compilation and works with WebGL 1/2 and WebGPU based browsers.
- [ ] Provides an initial visual scene editing tool, comparing with the famous Unity Editor.

#### Screenshots
* osgVerse_Viewer: PBR and deferred pipeline with Desktop GL
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/sponza.jpg)
* osgVerse_ViewerWASM: PBR and deferred pipeline with WebGL 1.0/2.0, compiled from WASM
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/sponza_wasm.jpg)
* osgVerse_JsCallerWASM: Scriptable osgb rendering with WebGL 1.0/2.0, compiled from WASM
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/osgb_wasm.jpg)
* osgVerse_Test_3DGS: 3D Gaussian Splatting rendering (data from XGrids offical website)
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/3dgs_rendering.jpg)
* osgVerse_Test_Earth: Earth rendering with DEM/DOM tiles, atmosphere and ocean supports
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/earth_rendering.jpg)
* osgVerse_Test_Physics_Human: Human skeleton with physics and ragdoll supports
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/ragdoll_physics.jpg)
* osgVerse_Test_Nanite: NANITE clustering and dynamic ‌scheduling demonstration
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/nanite_algorithm.jpg)

#### User Gallery
* Digital-twin city rendering by Pizza Team (Smart Yunzhou)
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/syz_city.jpg)
* Vibe coding earth by Frank Lee (Mthreads Academy)
![Image](https://gitee.com/xarray/osgverse/raw/master/assets/misc/vibe_earth.jpg)

#### Dependencies
1. Please use CMake 3.0 or higher version. (https://cmake.org/download/)
2. Please use a C++ compiler supporting C++ 14 at least (C++ 17 is recommended).
3. OpenSceneGraph is always required for building osgVerse. (https://github.com/openscenegraph/OpenSceneGraph) Current project mainly depends on OSG 3.7.0, but can compile on OSG 3.1.1 or later versions.
4. Important (but optional) dependencies:
  - 4.1 SDL2 (https://github.com/libsdl-org/SDL): for windowing system supports on Android, IOS and WebAssembly builds.
  - 4.2 Google Angle (https://github.com/google/angle): for cross-Graphics API uses and Vulkan integrations.
  - 4.3 Emscripten SDK (https://emscripten.org/docs/getting_started/downloads.html): for WebAssembly builds.
  - 4.4 NVIDIA CUDA (https://developer.nvidia.com/cuda-downloads): for CUDA related functionalities.
    - With MooreThreads devices and VERSE_USE_MTT_DRIVER=ON, CUDA can be replaced with MUSA without extra operations.
5. Optional external dependencies:
  - 5.1 osgEarth 2.10.1 or later, for earth related applications and examples. (https://github.com/gwaldron/osgearth)
  - 5.2 Bullet 3.17 or later, for optional physics plugin verse_bullet. (https://github.com/bulletphysics/bullet3). Remember to enable INSTALL_LIBS (for correct installation) and USE_MSVC_RUNTIME_LIBRARY_DLL (for /MD flag) while compiling Bullet.
  - 5.3 Entwine 2.0 or later, for EPT point cloud octree constructing. (https://github.com/connormanning/entwine)
  - 5.4 Qt 5.5 or later, for Qt related applications and examples. (https://www.qt.io/licensing/open-source-lgpl-obligations)
  - 5.5 ZLMediaKit (git version), for media streaming plugin. (https://github.com/ZLMediaKit/ZLMediaKit) Remember to uncheck the ENABLE_MSVC_MT option while compiling. To support WebRTC-based cloud rendering, you may have to also enable WebRTC with SRTP and UsrSCTP supports.
  - 5.6 OpenVDB 10.0 or later, for VDB point cloud and 3D image reader/writer plugin. (https://github.com/AcademySoftwareFoundation/openvdb)
  - 5.7 libDraco 1.5 or later, for Draco mesh compression support in osgVerseReaderWriter library. (https://github.com/google/draco)
  - 5.8 cinolib 1.0 or later, for Mesh Boolean and other functionalities in osgModeling library. (https://github.com/mlivesu/cinolib)
  - 5.9 Vulkan 1.3 or later, for Vulkan extensions based on Google Angle's cross-Graphics API. (https://vulkan.lunarg.com/sdk/home)
  - 5.10 Effekseer 1.70 or later, for particle support in osgVerseAnimation module and related examples. Remember to check the USE_MSVC_RUNTIME_LIBRARY_DLL option while compiling. (https://github.com/effekseer/Effekseer)
  - 5.11 libCEF 127.3 or later, for HTML5/CSS page rendering support in osgVerseAnimation module and related examples. (Binaries download: https://cef-builds.spotifycdn.com/index.html)
  - 5.12 mimalloc 2.17 or later, for general purpose memory allocator with excellent performance. (https://github.com/microsoft/mimalloc)
  - 5.13 NVIDIA Video Codec SDK 12 or later, for video decoding/encoding based on codec_nv plugin. (https://developer.nvidia.com/video-codec-sdk)
    - Linux & EGL developers can use libVA (apt install libva-dev) and libGBM (apt install libgbm-dev) to implement the codec_va plugin.
  - 5.14 The netCDF-C 4.9.3 or later, for NetCDF/HDF data reading plugin. (https://github.com/Unidata/netcdf-c)
  - 5.15 FFmpeg 6.0 or later, for video parsing and CPU based decoding/encoding. (https://github.com/FFmpeg/FFmpeg)
  - 5.16 GGML 0.13 or later, for AI/LLM based functionalities like human body reconstruction. (https://github.com/ggml-org/ggml)
  - 5.17 Vulkan 1.3 or later, for the VkSplat-based 3D Gaussian Splatting trainer (desktop Linux/Windows only). (https://vulkan.lunarg.com/sdk/home)
  - 5.18 OIDN 2.0 or later, for real-time denoising of the path-tracing pipeline. (https://github.com/RenderKit/oidn)

#### Supported Hardware
To use osgVerse libraries and applications, OpenGL version must be higher than 2.0. Both core profile and compatible profile will work. Our project uses the GLSL functionality, and supports from GLSL 120 to the latest GLSL version.
Our project is already tested on graphics cards listed as below:
| Graphics Card             | OpenGL Version | Supported          | VerseViewer | Notes |
|---------------------------|----------------|--------------------|-------------|-------|
| NVIDIA RTX Series         | 4.6 / GLSL 4.6 | :heavy_check_mark: | 60fps       | |
| NVIDIA 10** Series        | 4.6 / GLSL 4.6 | :heavy_check_mark: | 60fps       | |
| NVIDIA 1070 (Nouveau)     | 4.3 / GLSL 4.3 | :zap:              | 60fps       | Display has broken problems with Nouveau driver |
| NVIDIA GT720              | 4.6 / GLSL 4.6 | :heavy_check_mark: | < 12fps     | |
| NVIDIA Quadro K2200       | 4.6 / GLSL 4.6 | :heavy_check_mark: | 60fps       | |
| AMD Radeon RX5500         | 4.6 / GLSL 4.6 | :heavy_check_mark: | 60fps       | |
| AMD Radeon (TM) Graphics  | 4.6 / GLSL 4.6 | :heavy_check_mark: | < 15fps     | |
| Intel UHD Graphics        | 4.6 / GLSL 4.6 | :heavy_check_mark: | ~= 30fps    | |
| MooreThreads X300         | 4.3 / GLSL 4.3 | :heavy_check_mark: | 60fps       | Need VERSE_USE_MTT_DRIVER (automatically enabled with MUSA) |
| MooreThreads S80/S1000    | 4.6 / GLSL 4.6 | :heavy_check_mark: | ~= 30fps    | Need VERSE_USE_MTT_DRIVER (automatically enabled with MUSA) |
| LISUAN 7G100              | 4.6 / GLSL 4.6 | :heavy_check_mark: | ~= 45fps    | |
| XiangDiXian FUXI R2900E   | 4.6 / GLSL 4.6 | :heavy_plus_sign:  | 60fps       | PCF Shadow failed (VSM/ESM OK) |
| Phytium D3000M (FTG340)   | GLES 3.2       | :heavy_plus_sign:  | < 10fps     | GLES only; PCF Shadow failed (VSM/ESM OK) |
| Phytium D2000+X100        | 3.0 / GLSL 3.3 | :heavy_plus_sign:  | < 10fps     | |
| JingJia Micro JM7201      | 3.0 / GLSL 1.3 | :heavy_plus_sign:  | < 5fps      | Core only; PCF Shadow failed (VSM/ESM OK); glBlitFrameBuffer failed |
| LJmicro GP201/202         | 4.0 / GLSL 4.0 | :heavy_plus_sign:  | < 10fps     | glBlitFrameBuffer failed |
| Zhaoxin C-960 (SIS)       | 3.2 / GLSL 1.5 | :zap:              |             | Segment fault in osg::Texture at present  |
| VirtualBox SVGA 3D        | 4.1 / GLSL 4.1 | :heavy_check_mark: | 60fps       | |
| VirtualBox (Only Mesa)    | 4.5 / GLSL 4.5 | :heavy_plus_sign:  | < 5fps      | glBlitFrameBuffer failed |

#### Modules
1. osgVerseDependency: contains all embedded 3rdparty dependencies.
2. osgVersePipeline: modern rendering pipeline supporting PBR materials, realtime shadows, deferred lighting and effects.
3. osgVerseReaderWriter: full featured reader-writer support for FBX, GLTF and KTX formats, and for more later.
4. osgVerseAnimation: tween-based path animation, physics simulation, particle animation and character animation supports.
5. osgVerseModeling: model simplification pipeline, modeling operators, computational geometry utilities, and the optional VkSplat-based 3DGS trainer (compiled in only when the submodule and VERSE_WITH_VKSPLAT are available)
6. osgVerseUI: IMGUI based quick UI support, HTML based UI solution, and related utilities.
7. osgVerseScript: Scripting support based on OSG serialization functionalities. Currently Python and JsonRPC, plus a C++17-only EnTT entity bridge (`EnttBridge.h`).
8. osgVerseAI: Artificial-Intelligence related classes, including navigation-mesh, AI models (onnx) loading and so on.
9. osgVerseWrappers: All serialzier wrappers of osgVerse and extended OSG classes.
10. TBD...

3D Gaussian Splatting training from COLMAP datasets is part of `osgVerseModeling` (not a
separate library) and is only compiled when `VERSE_WITH_VKSPLAT` is enabled; the
`osgVerse_Test_Gaussian_Training` example is built under the same condition.

##### Module dependency chain
|     Name     |               Depended Module             | Optional External Dependency |
|--------------|-------------------------------------------|------------------------------|
| Modeling     | Dependency                                | cinolib, Vulkan (VkSplat)    |
| Pipeline     | Dependency, Modeling                      | CUDA                         |
| Script       | Dependency, Pipeline                      |                              |
| AI           | Dependency, Modeling                      |                              |
| Animation    | Dependency, Pipeline, Modeling            | Effekseer            |
| UI           | Dependency, Modeling, Script              | libCEF                       |
| ReaderWriter | Dependency, Animation, Modeling, Pipeline | libDraco, SDL                |
| Wrappers     | ALL                                       |                              |

#### Applications
1. osgVerse_SceneEditor: a forward-looking scene editor for osgVerse scene & components.
2. osgVerse_Viewer: a single-camera viewer with modern rendering pipeline support.
3. osgVerse_ViewerComposite: a multi-camera (multi-view) viewer with modern rendering pipeline support.
4. osgVerse_ViewerGLES: an example demostrating how to integrate osgVerse with SDL2, mainly with GLES2/3.
5. osgVerse_EarthViewer: an example demostrating how to integrate osgVerse with osgEarth.
6. osgVerse_QtViewer: an example demostrating how to integrate osgVerse with Qt.
7. osgVerse_ViewerWASM (wasm/pbr_demo): an example of WASM, with modern rendering pipeline support.
8. osgVerse_JsCallerWASM (wasm/script_demo): an example of WASM, demostrating how to use OSGB scripts with JS.
9. osgVerse_Game_Tetris3D: an EnTT-based 3D Tetris game (C++17 only), see script/README_EnttBridge.md for the porting workflow.
10. TBD...

#### Examples and Tests
All examples and tests live in `tests/`: windowed demos are `tests/*_example.cpp` (`NEW_EXAMPLE`), regression/utility checks are `tests/misc/*_test.cpp` (`NEW_TEST`), and legacy tests are under `tests/deprecated/`. Most windowed examples support the common `--agent*` options (e.g. `--agent --agent-frames 20 --agent-output shot`) for scripted rendering and screenshot capture.

##### Examples (`tests/*_example.cpp`)
- Rendering, shadows and post-processing:
  - `osgVerse_Test_Pipeline`: basic pipeline usage and GL profile/platform compatibility test.
  - `osgVerse_Test_Forward_Pbr`: forward PBR rendering pass example, with optional NIS upscaling and OpenXR.
  - `osgVerse_Test_Shadow`: shadow algorithm (VSM/ESM/EVSM/PCF) debugging and optimization example.
  - `osgVerse_Test_Virtual_Shadow`: virtual shadow map page/atlas test (desktop GL only; needs `Texture2DArray`/`glGetTexImage`).
  - `osgVerse_Test_Many_Lights`: clustered many-light rendering demo with optional SSAO/SSGI/Bloom.
  - `osgVerse_Test_Decal`: screen-space decal / overlay module example.
  - `osgVerse_Test_Cloud_Rendering`: volumetric cloud rendering example.
  - `osgVerse_Test_PathTrace`: progressive GPU path tracing pipeline example (needs GL 3.3+ with texture buffers; not supported on GLES).
  - `osgVerse_Test_Perf_Profile`: per-model GPU/counter/resource profiling example with HUD.
  - `osgVerse_Test_Shader_Library`: shader library loading and platform testing example.
  - `osgVerse_Test_Earth`: lightweight Earth creation with atmosphere, ocean, clouds and vector tiles.
  - `osgVerse_Test_OGC`: OGC web service example/smoke test (WMS, WMTS and OGC API).
  - `osgVerse_Test_Report_Graph`: scene graph structure printer utility.
  - `osgVerse_Test_Plugins`: plugin dependency / extension lookup utility (`<extension_name or lib_name>`).
  - `osgVerse_Test_CSG_Node`: OpenCSG (SCS) based CSG node example.
  - `osgVerse_Test_ImGui`: IMGUI-based UI example.
  - `osgVerse_Test_MCP_Server`: MCP server support example (window plus local service port).
- Geometry, modeling and 3D Gaussian Splatting:
  - `osgVerse_Test_3DGS`: 3D Gaussian Splatting viewer, simplification and FPS benchmark.
  - `osgVerse_Test_Gaussian_Training`: trains 3DGS from COLMAP data with VkSplat/Vulkan compute, then renders it with the OpenGL 3DGS path. Requires Vulkan and the `helpers/vksplat` submodule.
  - `osgVerse_Test_Fragments_Instancing`: forward-only Fragments instancing benchmark/capture harness (needs `osgdb_verse_bim` and a `.frag` model).
  - `osgVerse_Test_Mesh_Process`: 3D mesh processing and simplification example.
  - `osgVerse_Test_Pbr_Prerequisite`: pre-computes global PBR textures and saves them to IBL OSGB files.
  - `osgVerse_Test_Paging_Lod`: paged LOD dataset toolset (create, Gaussian/vector tiling, verify, adjacency and topology optimization).
  - `osgVerse_Test_Point_Cloud`: point cloud viewing and picking example.
  - `osgVerse_Test_Polygon2D`: 2D polygon operations example.
  - `osgVerse_Test_Particle_U3D`: Unity-like particle system example.
  - `osgVerse_Test_Particle_Cloud`: converts mesh/data to particle effects example.
  - `osgVerse_Test_Symbols`: ThorVG/Drawer2D based massive symbol and text rendering example.
  - `osgVerse_Test_Player_Animation`: character animation loading/playing example with Mixamo clips and HUD controls.
  - `osgVerse_Test_Tween_Animation`: tween path and data-driven animation example.
  - `osgVerse_Test_POI_Cluster`: POI feature reading and clustering example.
  - `osgVerse_Test_Navigation`: recast/detour navmesh based navigation example.
  - `osgVerse_Test_Occlusion_Cull`: soft-rasterizer based occlusion culling example.
- Physics:
  - `osgVerse_Test_Physics_Basic`: rigid bodies and kinematics, switchable between Box3D and Bullet3.
  - `osgVerse_Test_Physics_Character`: physics character walking/controller example.
  - `osgVerse_Test_Physics_Joint`: physics joint and constraint types example.
  - `osgVerse_Test_Physics_Human`: human skeleton, physics and ragdoll example.
- Media, AI, scripting and devices:
  - `osgVerse_Test_Media_Stream`: media streaming / pixel streaming player and pusher, with optional built-in server.
  - `osgVerse_Test_Video`: GPU video demuxing, decoding and encoding example (NVIDIA/MooreThreads/VAAPI codec plugins).
  - `osgVerse_Test_Vision_Device`: webcam and RGBD vision device capture example.
  - `osgVerse_Test_Scripting`: scripting based on OSGB serialization (Python / JsonRPC).
  - `osgVerse_Test_GGML`: GGML-based AI model load and inference example (built when GGML is found).
  - `osgVerse_Test_Onnx`: ONNX Runtime AI model load and inference example (built when ONNX Runtime is found).
  - `osgVerse_Test_HTML5`: libCEF based HTML5 page loading/rendering example (built when libCEF is found).

##### Tests and utilities (`tests/misc/*_test.cpp`)
- Headless regression tests (CTest `smoke` / `io` / `bim`):
  - `osgVerse_Test_Compressing`: KTX texture compression (DXT/ETC) and Draco geometry compression (`--advisor` runs the CPU self-test).
  - `osgVerse_Test_OSM_Parser`: OSM XML/PBF parser checks.
  - `osgVerse_Test_Node_Selector`: NodeSelector overlay state and selection bookkeeping.
  - `osgVerse_Test_Resource_Manager`: ResourceManager sharing, lifetime and optimizer hooks.
  - `osgVerse_Test_Unity_Plugin`: `osgdb_unity` package/project loading checks.
  - `osgVerse_Test_Raster`: `osgdb_raster` formats and GeoTIFF georeferencing (`--mode raster|geotiff`).
  - `osgVerse_Test_BIM_Plugin`: `osgdb_bim` options and `bim_reader` fixture regression (needs `helpers/bim_reader`).
  - `osgVerse_Test_Tangent_Generation`: TangentSpaceVisitor regression.
  - `osgVerse_Test_Tangent_Compression`: lossless tangent attribute compression round trips.
  - `osgVerse_Test_IO_roundtrip`: OSGB/OSGT/OSG scene serialization round trip.
  - `osgVerse_Test_Tiles_Metadata`: ContextCapture `metadata.xml` SRS conversion checks.
  - `osgVerse_Test_Agent_Utilities`: AgentUtilities option parsing, state and report checks.
  - `osgVerse_Test_PBR_Layout`: `pbrlayout` pseudo-loader ORM channel packing checks.
  - `osgVerse_Test_Modeling_Helpers`: MathExpression and PointCloudQuery checks.
  - `osgVerse_Test_KTX`: KTX2 BasisU preconditions and round trip checks.
  - `osgVerse_Test_GPKG`: GeoPackage reader smoke check (registered when `VERSE_GPKG_TEST_FILE` is set).
- Windowed tests and utilities:
  - `osgVerse_Test_Volume_Rendering`: compares different volume rendering methods.
  - `osgVerse_Test_Auto_LOD`: GeometryMerger usage (combination / indirect / octree) and automatic LOD.
  - `osgVerse_Test_Nanite`: nanite-like cluster LOD DAG baking and visualization.
  - `osgVerse_Test_Sky_Box`: changeable skybox and atmospheric scattering test.
  - `osgVerse_Test_Thread`: Marl task scheduler with osgViewer (interactive; waits for a key).
  - `osgVerse_Test_Swig_Interface`: SWIG interface test.
  - `osgVerse_Test_Python_Server`: MultiModelClient and Python script server integration.
  - `osgVerse_Test_Texture_Reprojection`: orbit capture and re-texturing tool (`--model <file>`).
- Unregistered reference sources in `tests/misc/`: `atmospheric_scattering.cpp`, `particle_effekseer_test.cpp` and `reverse_depth_test.cpp` (kept for reference, not regular CMake targets).
- CTest only registers headless cases (labels `smoke`, `io`, `bim`, `net`, `gpkg`); GPU examples stay manual. Typical commands in a configured build tree:
  - `ctest -C Release -L smoke --output-on-failure` — CPU/headless smoke set used by CI.
  - `ctest -C Release -L net --output-on-failure` — network-dependent OGC test.
  - `osgVerse_Test_Plugins` is also exercised by CTest cases `osgVerse_Test_Plugins_OGC`, `osgVerse_Test_Plugins_TMS`, `osgVerse_Test_Plugins_GeoJson`, `osgVerse_Test_Plugins_PmTiles` and `osgVerse_Test_Plugins_GPKG`.

##### Deprecated tests (enable with `VERSE_BUILD_DEPRECATED_TESTS=ON`)
- `osgVerse_Test_FastRtt`: RTT draw callback test.
- `osgVerse_Test_CubeRtt`: render-to-cubemap (6 faces) demonstration.
- `osgVerse_Test_Obb_KDop`: OBB/KDOP bounding volume creation test.
- `osgVerse_Test_Mesh_Boolean`: mesh cutting with a self-defined method.
- `osgVerse_Test_Auto_Imposter`: converts models to crossed billboards.
- `osgVerse_Test_Texture_Mapping`: GLSL texture tri-mapping implementation test.
- `osgVerse_Test_HUD_Text`: HUD text rendering test.
- `osgVerse_Test_CSG`: stencil-based CSG test.
- `osgVerse_Test_Restful_Server`: libhv based RESTful HTTP API test (MSVC only).
- `osgVerse_Test_Indirect_Draw`: OpenGL 4.x indirect drawing demo.
- `osgVerse_Test_Tessellation`: OpenGL 4.x tessellation shader demo.
- `osgVerse_Test_MultiView_Shader`: geometry-shader based multi-view rendering test.
- `osgVerse_Test_Instance_Param`: texture LUT vs. vertex-attrib divisor comparison.

#### 3D Gaussian Splatting training
- Build option: `VERSE_BUILD_WITH_VKSPLAT` (default ON). It is enabled only when Vulkan is found, the optional `helpers/vksplat` submodule is checked out (`git submodule update --init helpers/vksplat`), and the target is desktop Linux/Windows; macOS, Android and WebAssembly builds skip the trainer. The osgVerse-specific adapter is `helpers/vksplat_utils`.
- Input: a COLMAP SfM dataset (`sparse/0/{cameras,images,points3D}.bin|txt` plus an image folder). Read it with the `osgdb_colmap` plugin using `colmap://path` or `path.colmap`; options include `imageDir`, `maskDir`, `evalInterval` and `globalScale`.
- Shaders: `assets/shaders/3dgs_trainer` contains the Slang sources and prebuilt SPIR-V. Run `compile_shaders.py` in that folder (requires `slangc`/`glslc`) to regenerate them after editing the Slang code.
- The trainer runs on its own Vulkan device and never touches the OpenGL context during training. `createGeometry()` performs a one-time readback and returns a `GaussianGeometry` for the existing 3DGS renderer.
```cpp
osg::ref_ptr<osg::Object> obj = osgDB::readObjectFile("colmap:///data/mipnerf360/garden");
osg::ref_ptr<osgVerse::TrainerInput> input = dynamic_cast<osgVerse::TrainerInput*>(obj.get());
osgVerse::GaussianTrainerParameters params;
params.shaderDir = SHADER_DIR + "3dgs_trainer/";
params.maxSteps = 30000;  // set useMCMC = true for the MCMC strategy
osg::ref_ptr<osgVerse::GaussianTrainer> trainer = new osgVerse::GaussianTrainer;
if (trainer->initialize(input.get(), params)) trainer->train();
osg::ref_ptr<osgVerse::GaussianGeometry> geom = trainer->createGeometry();
```

#### OSG-style Plugins
Plugins are located in `plugins/`; a plugin is skipped automatically (with a CMake notice) when its optional dependency is not found. Some plugins are also registered as OSGB/OSG pseudo-loaders, so standard tools like `osgviewer` and `osgconv` can open the corresponding formats directly.

1. Mesh, terrain, tiles and BIM:
  - osgdb_verse_fbx: full-featured FBX format support (read/write, binary 7.4 or ASCII).
  - osgdb_verse_gltf: full-featured glTF / GLB format support (read/write), also with Cesium `.b3dm`, `.i3dm`, `.cmpt` and `.pnts` tiles, and VRM characters.
  - osgdb_verse_usd: a plugin for reading/writing Universal Scene Description (USD/USDA/USDC/USDZ) via the embedded nanousd data layer. It supports Xform hierarchies, Mesh, implicit shapes (Sphere/Cylinder/Capsule/Cube/Cone), Points, BasisCurves, UsdPreviewSurface materials with texture connections, lights, and an extensible schema-builder registry. Options: `UpAxis` (0 = Y-up converted to OSG Z-up, 1 = Z-up; default from stage metadata), `ApplyMetersPerUnit` (default 1; 0 disables root scale), `Time`, and `Mode` (`ascii` default or `binary` for `.usd` output).
  - osgdb_verse_mesh: a plugin for reading/writing common mesh formats like OBJ, PLY, STL and OFF.
  - osgdb_verse_unity: reads Unity `.unitypackage` archives, `.unity` scene YAML and `.prefab` files (scene hierarchy, primitives, materials/textures and prefab instances).
  - osgdb_verse_bim: a plugin around the `helpers/bim_reader` library for BIM formats: IFC/ifczip, NWC/NWD/NWF, RVT/RFA, DWG/DXF, DGN, SVF, SolidWorks/SLD, CATIA, STEP/IGES, Tekla, Archicad, SketchUp, AVEVA RVM, SmartPlant VUE and That Open Fragments (`.frag`), with optional OCCT and web-ifc CSG backends and DXF/GLB/IFC4/DWG/SketchUp/Fragments writers.
  - osgdb_verse_terrain: a plugin for reading Cesium quantized-mesh terrain (`.terrain`) and Terrarium PNG elevation tiles.
  - osgdb_verse_tiles: a plugin for reading Cesium 3D Tiles (`tileset.json`) and OSGB datasets (`metadata.xml` or a root folder), including ContextCapture metadata SRS conversion.
  - osgdb_verse_tms: a plugin to read tiles from a TMS geographic server or local tile pyramid and render them with paging LOD support.
  - osgdb_verse_ogc: a plugin for OGC web map services (WMS 1.1.1/1.3.0, WMTS 1.0.0 KVP/RESTful, OGC API Tiles/Maps/Features) with per-tile requests and optional 3D earth rendering.
2. Point cloud and 3D Gaussian Splatting:
  - osgdb_verse_3dgs: reads/writes 3D Gaussian Splatting data: `.ply`, `.splat`, `.ksplat`, `.spz`, PlayCanvas `.sog`, XGrids `.lcc`/`.lcc2` and Spark `.rad`/`.radc`.
  - osgdb_colmap: reads COLMAP SfM datasets (cameras/images/points3D, bin or txt) as `osgVerse::TrainerInput` objects (`colmap://path` or `path.colmap`).
  - osgdb_verse_ept: a plugin for massive point clouds based on Entwine EPT and paging them for rendering.
  - osgdb_verse_potree: a plugin for massive point clouds based on Potree and paging them for rendering.
  - osgdb_verse_points: a plugin for common point cloud formats: LAS/LAZ/COPC, PLY, PCD, E57, PTX, FLS, Leica LGS/LGSX/PTG, Autodesk ReCap RCS/RCP, PinPoint SRF/SMF, EdgeWise C3DB/C3PTX, CloudCompare BIN and XYZ/ASC/TXT/CSV text clouds.
  - osgdb_verse_vdb: reads OpenVDB (`.vdb`) point volumes and renders them to point clouds or 3D images.
3. Vectors, maps and GIS:
  - osgdb_verse_geojson: reads GeoJSON / FlatGeobuf (`.geojson`, `.json`, `.fgb`) geometry data and attribute properties.
  - osgdb_verse_mlt: reads MapLibre Tiles (`.mlt`) geometry data.
  - osgdb_verse_mvt: reads Mapbox Vector Tiles (`.mvt` / `.pbf`) geometry data.
  - osgdb_verse_osm: reads OpenStreetMap XML/PBF (`.osm`, `.pbf`, `.gz`, `.xz`) geometry data.
  - osgdb_verse_shp: reads ESRI shapefiles (`.shp`) geometry data.
  - osgdb_verse_kml: reads Keyhole Markup Language (`.kml` / `.kmz`) data.
  - osgdb_verse_s57: reads IHO S-57 ENC charts (`.000` / `.s57`).
  - osgdb_verse_gpkg: reads OGC GeoPackage (`.gpkg`) feature tables (SQLite based, delegates geometry to verse_geojson).
  - osgdb_verse_pmtiles: reads/writes PMTiles v3 archives, supporting raster and vector tiles through other plugins.
  - osgdb_verse_raster: reads elevation/imagery grids: SRTM `.hgt`, ESRI `.hdr` (BIL/BIP/BSQ/FLT), Esri ASCII `.asc` and XYZ grids.
  - osgdb_verse_mbtiles: a plugin for reading/writing Sqlite databases using the MBTiles specification.
4. Images, animations and videos:
  - osgdb_verse_image: a plugin for reading/writing common image formats like JPEG, PNG, PSD and HDR. It mainly works for WASM case.
  - osgdb_verse_ktx: a plugin for reading/writing KTX/BasisU image formats. It can work as a GLTF/3dtiles extension.
  - osgdb_verse_exr: reads/writes OpenEXR image files.
  - osgdb_verse_lottie: plays Lottie / dotLottie vector animations via rlottie.
  - osgdb_verse_netcdf: a plugin to read NetCDF and HDF5 files and try parsing image data from them.
  - osgdb_verse_tiff: a plugin for TIFF, GeoTIFF and 3D TIFF image (experimental) reading.
  - osgdb_verse_webp: a plugin for reading/writing WEBP formats. It can work as a GLTF/3dtiles extension.
  - osgdb_verse_ffmpeg: a plugin for video decoding/encoding with FFmpeg (enhanced with demuxer support).
  - osgdb_verse_ms: a plugin for reading/writing from media streaming protocols like RTSP/RTMP/WebRTC (enhanced with demuxer support, needs ZLMediaKit).
  - osgdb_verse_video: a plugin for demuxing common video formats and working with decoders to play them.
5. Video decoder and encoder:
  - osgdb_codec_nv: a plugin for CUDA based video decoding/encoding support and connecting with demuxers/muxers and players.
  - osgdb_codec_va: a plugin for libVA / libGBM based video decoding support and connecting with demuxers and players.
  - osgdb_codec_mt: a plugin for MooreThreads MUSA based video decoding/encoding support.
6. Vision devices and IoT:
  - osgdb_device_inu: a plugin to implement interfaces of VisionDevice with InuDev RGBD cameras and sensors.
  - osgdb_device_onvif: a plugin to implement ONVIF IP camera control (media/RTSP, snapshot, imaging, PTZ) with VisionDevice; also exports a compressed-stream demuxer for hardware codec plugins (codec_nv/codec_va/codec_mt).
  - osgdb_device_webcam: a plugin to implement interfaces of VisionDevice with common webcams. (Windows / Linux)
  - osgdb_verse_iot: reads `.iot` JSON point configurations and registers Modbus TCP/RTU drivers into `IotPointDriverRegistry`.
7. Database supports:
  - osgdb_verse_leveldb: a plugin for reading/writing from LevelDB database.
  - osgdb_verse_mongodb: a plugin for reading/writing from MongoDB GridFS, with filename and 2D tile-center indexes.
  - osgdb_verse_odbc: a plugin for reading/writing from ODBC database (e.g., mysql) and Sqlite.
8. Physics low-level engines:
  - osgdb_verse_bullet: a plugin to implement interfaces of PhysicsEngine with Bullet3.
9. Others:
  - osgdb_verse: an osgVerse pseudo-file plugin (`.verse` / `.osgverse`) that pre-loads wrappers and protocol/database/streaming plugins before loading a file.
  - osgdb_verse_web: a plugin for HTTP/HTTPS/FTP/FTPS protocols based on libhv, which may replace the curl plugin; supports `Extension`, `RequestHeaders` options and `*.verse_web` pseudo extensions.
  - osgdb_verse_ros: a ROS bag archive reader supporting ROS1 `.bag` v2.0, ROS2 `.db3` and `.mcap`, exposing topics as archive entries for images, nodes and raw messages.
  - osgdb_pbrlayout: a pseudo-plugin to change PBR textures' layout to osgVerse standard. It supports following options:
    - Diffuse (D), Specular (S), Normal (N), Metallic (M), Roughness (R), Occlusion (O), Emissive (E), Ambient (A), Omitted (X)
    - Every source texture is defined by a option character and a channel number (1-4), and separated with a ','.
    - Example input: model.fbx.D4,M1R1X2,N3.pbrlayout (Tex0 = Diffuse x 4, Tex1 = Metallic+Roughness, Tex2 = Normal)
    - All layouts will be converted to osgVerse standard: D4,N3,S4,O1R1M1,A3,E3

#### Assets
1. models: 3D models for test use, mainly in GLTF format. `USDPBRMaterials.usda` is a small USD PBR material sample (5 UsdPreviewSurface metal/dielectric spheres) for testing `osgdb_verse_usd`.
2. shaders: Shaders for osgVerse rendering pipeline use.
3. skyboxes: Skyboxes for test use, may be one HDR image or 6 cubemaps.
4. misc: Chinese IME CiKu files, font files, screenshots...
5. tests: Some test data

#### Prepare and build third-party libraries
1. By default, osgVerse will find third-party libraries as follows:
  - OpenGL: from the system. Note that some Linux distributions (e.g., Qilin) should enable VERSE_FIND_LEGACY_OPENGL first.
  - OpenSceneGraph: from environment variable $OSG_ROOT.
  - SDL, Draco, Bullet, etc.: from CMake variable ${VERSE_3RDPARTY_PATH}, which is `<osgverse_folder>`/../Dependencies by default.
    - Actually path to find includes and libraries will be automatically set to '${VERSE_3RDPARTY_PATH}/`<platform>`'.
    - For x86/x64 build: `<platform>` is 'x86_64', 'x64', or 'x86'.
    - For Android build: `<platform>` is 'android'.
    - For MacOSX/IOS build: `<platform>` is 'apple' or 'ios'.
    - For WebAssembly (WASM) build: `<platform>` is 'wasm' or 'wasm64'.
    - For Windows UWP build: `<platform>` is 'uwp'.
    - For ARM64 build: `<platform>` is 'aarch64'.
2. Build Draco:
  - Clone from https://github.com/google/draco.git
  - For WebAssembly (WASM):
    - $ export EMSCRIPTEN=`<emsdk_folder>`/upstream/emscripten
    - $ cmake -DCMAKE_TOOLCHAIN_FILE=$EMSCRIPTEN/cmake/Modules/Platform/Emscripten.cmake -DDRACO_WASM=ON
              -DDRACO_JS_GLUE=OFF -DCMAKE_INSTALL_PREFIX=`<your_path>`/Dependencies/wasm `<draco_folder>`
    - $ make install
  - For common platforms:
    - (Windows) $ make -DCMAKE_INSTALL_PREFIX=`<your_path>`/Dependencies/`<arch>` `<draco_folder>` & make install
    - (Linux)   $ apt-get install libdraco-dev
3. Build ZLMediaKit:
  - Prepare related dependencies:
    - FFmpeg/x264:
      - (Windows) Download from https://github.com/ShiftMediaProject/FFmpeg/releases
                            and https://github.com/ShiftMediaProject/x264/releases
      - (Linux)   $ apt-get install libavdevice-dev libavformat-dev libavutil-dev libavcodec-dev
                                    libswscale-dev libswresample-dev libx264-dev
    - OpenSSL: (Win) vcpkg install openssl (Linux) $ apt-get install libcrypto++-dev libssl-dev
    - libFAAC: (Linux) $ apt-get install libfaac-dev
    - libSCTP: (Win) vcpkg install usrsctp (Linux) $ apt-get install libusrsctp-dev
    - libSRTP: (Win) vcpkg install libssrtp (Linux) $ apt-get install libsrtp2-dev
  - Clone recursively from https://github.com/ZLMediaKit/ZLMediaKit.git
  - $ cmake -DENABLE_API=ON -DENABLE_CXX_API=ON -DENABLE_FFMPEG=ON -DENABLE_OPENSSL=ON -DENABLE_SCTP=ON
            -DENABLE_SERVER=ON -DENABLE_WEBRTC=ON -DENABLE_X264=ON
            -DCMAKE_INSTALL_PREFIX=`<your_path>`/Dependencies/`<arch>` `<zlmediakit_folder>`
    - You may have to manually specify some library paths in cmake-gui
  - $ make install
4. Build Bullet3:
  - Clone from https://github.com/bulletphysics/bullet3.git
  - $ cmake -DINSTALL_LIBS=ON -DUSE_DOUBLE_PRECISION=ON
            -DCMAKE_INSTALL_PREFIX=`<your_path>`/Dependencies/`<arch>` `<bullet_folder>`
  - $ make install
5. TBD...

#### Build osgverse from Source (with shell script)
0. Assume that osgVerse source code is already at `<osgverse_folder>`.
1. Linux Host
  - Run commands below in terminal:
  - $ cd `<osgverse_folder>`
  - $ ./Setup.sh `<optional_path>`
  - OSG source code will be downloaded automatically and placed at ../OpenSceneGraph
  - Select from the menu and start compiling all libraries:
    - `<0>`: OpenGL Compatible profile
      - Result will be saved at `<osgverse_folder>/build/sdk`
    - `<1>`: OpenGL Core profile
      - Result will be saved at `<osgverse_folder>/build/sdk_core`
    - `<2>`: OpenGL ES
      - `<optional_path>` must be set to path of libEGL.so and libGLESv2.so, e.g., `/usr/lib/x86_64-linux-gnu`
      - You may select to build GLES2 or GLES3 in the following steps.
      - Result will be saved at `<osgverse_folder>/build/sdk_es`
    - `<3>` or `<4>`: WebAssembly 1 or 2
      - `<optional_path>` must be set to path of Emscripten SDK.
      - You may select to build WASM64 in the following steps.
      - More information about osgEarth related dependencies can be found below.
      - Result will be saved at `<osgverse_folder>/build/verse_wasm` or `<osgverse_folder>/build/verse_wasm2`
    - `<5>`: Android GLES3
      - Java SDK and Gradle must be installed first.
      - Environment variable ANDROID_SDK and ANDROID_NDK must be set.
2. MacOSX Host
  - Install Ninja, Python3 and CMake first (e.g., from Homebrew).
  - Build a GoogleAngle SDK for macOS first (Desktop GLES3); the SDK folder must
    contain `include/GLES3/gl3.h` and the EGL/GLES dylibs. See
    helpers/osg_builder/README.md for details.
  - Run commands below in terminal:
    - $ cd `<osgverse_folder>`
    - $ ./Setup.sh `<angle_sdk_folder>`
  - The macOS menu differs from Linux:
    - `<0>`: Desktop / OpenGL ES 3 (GoogleAngle to Metal)
      - Result will be saved at `<osgverse_folder>/build/sdk_es`
    - `<1>`: IOS / OpenGL ES 3 (experimental, static libraries only)
      - Requires Xcode; the OSG build expects the iPhoneOS SDK under /Applications/Xcode.app.
      - OSG static SDK at `build/sdk_ios`, osgVerse static libraries at `build/verse_ios`.
    - `<2>`: Desktop / OpenGL Compatible Mode (native, deprecated by Apple)
      - Result will be saved at `<osgverse_folder>/build/sdk`
  - Quiet mode is also supported: `./Setup.sh GLES3 <angle_sdk_folder>` or `./Setup.sh IOS`.
3. Windows Host
  - Run Visual Studio commandline prompt (x64) to make sure NMake can be found.
  - Run commands below:
    - $ cd `<osgverse_folder>`
    - $ Setup.bat `<optional_path>`
    - See `Linux Host` for more details

#### Build osgverse from Source (traditional way)
0. Assume that osgVerse source code is already at `<osgverse_folder>`.
1. Desktop Windows / Linux
  - Make sure you have a compiler environment (e.g., Visual Studio).
  - Download and install CMake tool.
  - Download OSG prebuilt libraries or build them from source, extracting to `<osg_sdk_folder>`.
  - Declare an environment variable OSG_ROOT, to indicate OSG root directory:
    - (Windows) $ set OSG_ROOT=`<osg_sdk_folder>`
    - (Linux)   $ export OSG_ROOT=`<osg_sdk_folder>`
  - Run commands below in terminal:
    - $ cd `<osgverse_folder>`
    - $ mkdir build
    - $ cd build
    - $ cmake ..
    - $ cmake --build .
  - You may also choose to use cmake-gui and set OSG related options in GUI mode.
  - For MinGW build (UCRT64):
    - First download OpenSceneGraph prebuilt libraries:
      - $ pacman -S mingw-w64-ucrt-x86_64-OpenSceneGraph
    - Run commands below in terminal:
      - $ cmake -G "MSYS Makefiles" `<osgverse_folder>`
  - For UWP build:
    - First download Windows Store SDK or latest Windows 11 SDK (with VS2022).
    - Download Angle for UWP: https://www.nuget.org/packages/ANGLE.WindowsStore
    - Rename the .nuget file to .zip and extract it. Find libraries and include files there.
    - Build OSG for GLES2/GLES3 (Desktop / GoogleAngle). See herlps/osg_builder/README.md for details.
    - Run commands below in terminal:
      - $ cmake -G "Visual Studio 17 2022" -DCMAKE_SYSTEM_NAME=WindowsStore -DCMAKE_SYSTEM_VERSION="10.0" `<osgverse_folder>`
2. Desktop Mac OSX
  - Prepare Ninja, Python3 and CMake first. (from Homebrew on MacOSX)
  - Download and compile GoogleAngle (Desktop GLES3) as described in helpers/osg_builder/README.md
    - The SDK folder must contain `include/GLES3/gl3.h` plus the EGL/GLES dylibs.
  - Configure OpenSceneGraph with `-DOPENGL_PROFILE=GLES3`; when installing, also pass
    `-DCMAKE_INSTALL_NAME_DIR=@rpath`, otherwise the installed dylibs get bare install
    names and dyld cannot resolve them at runtime.
  - Configure osgverse with `OSG_ROOT` pointing to that OSG SDK; the ANGLE dylibs must be
    copied next to the osgVerse binaries (Setup.sh does this automatically).
  - The recommended way is simply: $ ./Setup.sh GLES3 `<angle_sdk_folder>`
3. Android
  - Download OpenJDK 17 from: https://jdk.java.net/archive/
    - Unzip and set the JAVA_HOME variable to `<jdk_folder>`
  - Download Android command-line tools from: https://developer.android.com/studio#command-line-tools-only
    - Install SDK following the instructions: https://developer.android.com/tools/sdkmanager
    - $ `<commandline_folder>`/bin/sdkmanager "platform-tools" "platforms;android-32"
  - Download Android NDK from: https://developer.android.com/ndk/downloads/
  - Download Gradle and add `<gradle_folder>`/bin to PATH: https://gradle.org/releases/
  - Under Windows, run commands below in terminal:
    - $ cd `<osgverse_folder>`
    - $ ./Setup.bat
    - Select "5. Android / GLES3" and start building. Note: local.properties and settings.gradle will be regenerated if necessary.
  - TBD...
4. HarmonyOS / OpenHarmony (OHOS)
  - Download the HarmonyOS command-line tools (API 26 or later) from
    https://developer.huawei.com/consumer/cn/download/ and unzip them to
    `<harmony_cmd_folder>` (it must contain `sdk/default/openharmony/native`).
  - Download and install DevEco Studio (needed for Node, hvigor and the SDK used by the HAP demo):
    https://developer.huawei.com/consumer/cn/deveco-studio/.
  - Step 1: cross-compile the OSG + osgVerse libraries with the setup script:
    - (Windows) $ set HARMONY_CMD=`<harmony_cmd_folder>` && Setup.bat HARMONY
    - (Linux)   $ export HARMONY_CMD=`<harmony_cmd_folder>` && ./Setup.sh HARMONY
      (Linux needs the Linux build of the command-line tools; a Windows SDK
      mounted via WSL cannot be used by CMake.)
    - Results: `build/sdk_harmony` (arm64-v8a). To build for the x86_64 emulator,
      set `OHOS_ABI=x86_64` first; that produces `build/sdk_harmonyx86_64` instead.
  - Step 2: package the runnable HAP (the HarmonyOS equivalent of an Android APK).
    The `harmony/` project links the libraries from step 1 and copies them into the HAP:
    - First stage the demo resources into the HAP project (required because
      hvigor only packages files under `harmony/entry/src/main/resources/rawfile/`
      and OSG cannot read directly from inside the HAP):
      - $ ./harmony/sync_assets.sh
        (Git Bash on Windows works too; it copies `assets/shaders`,
        `assets/models/Sponza`, `assets/models/TileData`,
        `assets/models/3dgs_parrot.splat` and `assets/skyboxes/sunset.*` into
        `harmony/entry/src/main/resources/rawfile/assets/`, which is generated
        and excluded from git. Re-run it whenever `assets/` changes.)
    - $ set DEVECO_SDK_HOME=`<deveco_folder>`/sdk
    - $ cd `<osgverse_folder>`/harmony
    - $ node `<deveco_folder>`/tools/hvigor/bin/hvigorw.js --mode module -p module=entry@default -p product=default assembleHap
    - Result: `harmony/entry/build/default/outputs/default/entry-default-unsigned.hap`
      (contains both `libs/arm64-v8a` and `libs/x86_64` native libraries).
      The app presents three buttons: `PBR + Deferred` (Sponza with deferred
      shading and IBL), `Earth + OSGB` (NASA GIBS globe + local OSGB tiles) and
      `Gaussian Splatting` (3dgs_parrot.splat), with scene setup shared from
      `wasm/shared`. Resources are packed in `resources/rawfile/assets/` and
      unpacked into the app sandbox on first launch (HAP is ~268 MB).
  - Step 3: install and run on a device or emulator with hdc:
    - $ hdc list targets
    - $ hdc app install `entry-default-unsigned.hap`
    - $ hdc shell aa start -a EntryAbility -b com.osgverse.harmonydemo
    - Select one of the three demo buttons in the app; tap "返回" to return.
      For automated tests, `hdc shell aa start -a EntryAbility -b com.osgverse.harmonydemo
      --pi demo <0|1|2>` opens a demo directly (`Earth + OSGB` needs internet access).
    - $ hdc shell "hilog -x | grep -i osgVerse"
  - See `helpers/docs/harmony-ohos.md` for detailed SDK setup, ABI rules, emulator
    configuration, hilog/screenshot verification and real-device signing steps.
5. IOS
  - Requires a full Xcode installation: the OpenSceneGraph build expects the
    iPhoneOS SDK under /Applications/Xcode.app/Contents/Developer/Platforms/.
  - Run commands below in terminal:
    - $ cd `<osgverse_folder>`
    - $ ./Setup.sh IOS
  - This experimental mode builds static libraries only (arm64, iOS 15.0 deployment target):
    - OpenSceneGraph static libraries and headers at `<osgverse_folder>`/build/sdk_ios
    - osgVerse static libraries (Dependency/Animation/Modeling/ReaderWriter/Pipeline/
      Script/Wrappers/UI/AI) at `<osgverse_folder>`/build/verse_ios
  - Examples, tests and the install step are skipped; link the static libraries into
    your own iOS application.
6. WebAssembly
  - Download emsdk from https://emscripten.org/docs/getting_started/downloads.html, extracting to `<emsdk_folder>`.
  - Update and activate emsdk as required at the page above.
  - Download OSG source code and extract it to `<osgverse_folder>`/../OpenSceneGraph
  - (Optional) Download osgEarth-WASM source code and extract it to `<osgverse_folder>`/../osgearth-wasm
    - Repository: https://gitee.com/xarray/osgearth-wasm
    - osgEarth-WASM can only be built with WebGL 2.0
    - Build GDAL, GEOS, etc. (https://github.com/bugra9/gdal3.js)
      - Modify GDAL_EMCC_FLAGS.mk to add '-pthread' to flags
      - $ sudo apt install automake sqlite3
      - $ curl -o- https://raw.githubusercontent.com/nvm-sh/nvm/master/install.sh | bash
      - $ nvm install node
      - $ npm install -g pnpm@8.0
      - $ source `<emsdk_folder>`/emsdk_env.sh
      - $ pnpm install
      - $ pnpm run build
      - Copy bin/include/lib/share from gdal3.js\build\native\usr to `<osgverse_folder>`/../Dependencies/wasm
  - Under Windows with Ninja:
    - Run commands below in terminal:
      - $ `<emsdk_folder>`/emsdk_env.bat
      - $ cd `<osgverse_folder>`
      - $ ./Setup.bat
  - Under Linux or WSL (Windows Sub-System for Linux):
    - Start a UNIX ternimal (under Windows, please install WSL v1 and start it).
    - Run commands below in terminal:
        - $ cd `<osgverse_folder>`
        - $ ./Setup.sh `<emsdk_folder>`
  - Select "3. WASM / WebGL 1.0" or "4. WASM / WebGL 2.0" and start building WASM at `<osgverse_folder>`/build/verse_wasm.
  - Start an HTTPS server at `<osgverse_folder>`/build/verse_wasm/bin. See `<osgverse_folder>`/wasm/run_webserver.py as an example.
  - Copy `<osgverse_folder>`/assets to the same root folder of the server, and enjoy our WebGL examples.
  - (Experimental) WebGPU rendering: build gles-on-webgpu (https://github.com/xarray/gles-on-webgpu) for wasm first, then use mode "6. WASM / WebGPU (Experimental)".
    - Linux/WSL: $ ./Setup.sh WEBGPU `<emsdk_folder>` `<gles-on-webgpu_folder>`/out-wasm-pthread/angle-wasm-sdk
    - Windows: $ Setup.bat WEBGPU `<gles-on-webgpu_folder>`\out-wasm-pthread\angle-wasm-sdk
    - Demo pages are generated in `build/wgpu_simple_wasm/out` (source: wasm/wgpu_simple_demo),
      `build/wgpu_earth_wasm/out` (wasm/wgpu_earth_demo) and `build/wgpu_gaussian_wasm/out`
      (wasm/wgpu_gaussian_demo), served the same way. Code shared by the WebGL and WebGPU
      demos lives in `wasm/shared`.

#### Core CMake options
| Option                      | Type    | Default Value | Notes |
|-----------------------------|---------|---------------|-------|
| OSG_INCLUDE_DIR             | Path    |               | (Required) Set to path of osg/Node |
| OSG_BUILD_INCLUDE_DIR       | Path    |               | (Required) Set to path of osg/Version |
| OSG_LIB_DIR                 | Path    |               | (Required) Set to path of libosg.a or osg.lib |
| OSG_DEBUG_POSTFIX           | String  | d             | Set a postfix for OSG debug built-libraries |
| OSG_GLES_INCLUDE_DIR        | Path    |               | Set to path of GLES2/gl2.h or GLES3/gl3.h, for GLES build only |
| OSG_GLES_LIBRARY            | Path    |               | Set to path of libGLESv2.so or libGLESv2.lib, for GLES build only |
| OSG_EGL_LIBRARY             | Path    |               | Set to path of libEGL.so or libEGL.lib, for GLES build only |
| SDL2_INCLUDE_DIR            | Path    |               | Set to path of SDL.h |
| SDL2_LIB_DIR                | Path    |               | Set to path of libSDL2.so or SDL2.lib |
| VERSE_3RDPARTY_PATH         | Path    |               | Set to path of third-party libraries |
| VERSE_INSTALL_PDB_FILES     | Boolean | ON            | Enable to install PDB files along with executables and dynamic libraries |
| VERSE_BUILD_EXPORTERS       | Boolean | OFF           | Enable build of exporters of other software (e.g., 3dsmax) |
| VERSE_BUILD_3RDPARTIES      | Boolean | ON            | Enable build of common libraries like FreeType, Jpeg and PNG |
| VERSE_BUILD_WITH_QT         | Boolean | ON            | Enable build of Qt based applications and tests |
| VERSE_BUILD_WITH_CUDA       | Boolean | ON            | Enable build of NVIDIA CUDA based libraries and tests |
| VERSE_BUILD_WITH_MUSA       | Boolean | ON            | Enable build of MooreThreads MUSA based libraries and tests |
| VERSE_BUILD_WITH_ANGLE      | Boolean | OFF           | Enable to support Vulkan interface if use Google Angle as GLES interface  |
| VERSE_BUILD_DEPRECATED_TESTS| Boolean | OFF           | Enable build of deprecated tests |
| VERSE_SUPPORT_CPP17         | Boolean | ON            | Enable build of libraries using C++ 17 standard; when OFF, EnTT, the Script entity bridge and osgVerse_Game_Tetris3D are skipped |
| VERSE_STATIC_BUILD          | Boolean | OFF           | Enable static build of osgVerse |
| VERSE_USE_OSG_STATIC        | Boolean | OFF           | Use static build of OpenSceneGraph (will force osgVerse to be static) |
| VERSE_USE_DWARF             | Boolean | OFF           | Enable detailed debug-info and symbols. 'libdw-dev' must be installed |
| VERSE_USE_GLIBCXX11_ABI     | Boolean | ON            | Enable to use libraries built with GCC compiler newer than 4.9 |
| VERSE_USE_MIMALLOC          | Boolean | ON            | If mimalloc is found, this option is used for improving memory allocation |
| VERSE_USE_MTT_DRIVER        | Boolean | OFF           | Enable to use MooreThreads MTT drivers correctly |
| VERSE_USE_FORCED_MULTIPLE   | Boolean | OFF           | Enable to solve LNK2005 problem when compiling OSG 3.2 and lower under MSVC |
| VERSE_NO_SIMD_FEATURES      | Boolean | OFF           | Enable to ignore all SIMD features (when struggling with compile errors) |
| VERSE_WASM_USE_PTHREAD      | Boolean | ON            | Enable Pthread for WASM, which requires COOP / COEP on server-side, for WASM build only |
| VERSE_WASM_OPTIMIZE_SIZE    | Boolean | OFF           | Enable -O3 for WASM, which is slow but with small generated size |
| VERSE_USE_WEBGPU            | Boolean | OFF           | Enable WebGPU support (GLES 3 over gles-on-webgpu), which compiles GraphicsWindowWGPU |
| VERSE_FIND_LEGACY_OPENGL    | Boolean | OFF           | Enable to use legacy mode to search OpenGL libraries, for some Linux systems like Kylin |
