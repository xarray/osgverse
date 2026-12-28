# osgVerse - AI Coding Agent Guide

## Project Overview

**osgVerse** is a complete 3D engine solution based on OpenSceneGraph (OSG). It provides a modern rendering pipeline with PBR (Physically Based Rendering), deferred shading, real-time shadows, and comprehensive 3D functionality including physics, animation, and UI systems.

- **Language**: C++ (C++14/C++17)
- **Build System**: CMake 3.10+
- **License**: See LICENSE file

## 强制约束 / Hard build constraint

- **禁止绕过用户新建任何 library / CMake target / 独立模块。** Adding a new
  `osgVerse*` library or any standalone `ADD_LIBRARY`/`ADD_EXECUTABLE` target requires
  explicit user approval first. Do not create one “just because it is cleaner”.
- New functionality must be folded into an existing library: EnTT belongs to
  `osgVerseDependency`'s 3rdparty tree, EnTT/OSG glue to `osgVerseScript`, and the
  VkSplat backend plus `GaussianTrainer` to `osgVerseModeling`. Conditional features
  add source files, include dirs and link libs to an existing target inside `IF(...)`;
  when the feature is unavailable, skip it entirely instead of creating a stub target.
- Violating this rule is a build-system regression, even if the code compiles.

## Git commit messages

- All commit messages in this repository MUST be written in English. Do not use
  Chinese prose in commit subjects or bodies. This applies to commits created by
  AI agents as well as commits prepared for the user.
- Use concise imperative subjects, e.g. `Fix near-plane clipping in Valdrada`.

## Technology Stack

### Core Technologies
- **Graphics API**: OpenGL 2.0+, OpenGL 3.3+ Core Profile, GLES2/GLES3, WebGL 1/2
- **3D Framework**: (Minimum) OpenSceneGraph 3.1.1; (Preferred) OpenSceneGraph 3.6.5
- **Build System**: CMake 3.10+
- **Platforms**: Windows (10-11), Linux (Ubuntu/Debian/Kylin/UOS), macOS, Android, WebAssembly (Emscripten)

### Key Dependencies
- **OpenSceneGraph** (Required): Core 3D framework
- **OpenGL/GLES**: Graphics rendering
- **SDL2**: Windowing for Android/IOS/WASM
- **CUDA/MUSA** (Optional): GPU compute
- **Bullet3** (Optional): Physics simulation
- **Qt5/Qt6** (Optional): Qt-based applications
- **FFmpeg** (Optional): Video decoding/encoding
- **Draco** (Optional): Mesh compression
- **ZLMediaKit** (Optional): Media streaming

### Embedded 3rdparty Libraries (3rdparty/)
The project includes many embedded third-party libraries:
- **thorvg**: 2D vector graphics engine (Drawer2D)
- **imgui**: Immediate mode GUI (with extensions like ImGuizmo, implot)
- **leveldb**: Key-value storage
- **libhv**: High-performance network library
- **ktx**: Khronos texture format
- **ozz**: Animation runtime
- **recastnavigation**: Navigation mesh
- **marl**: Task scheduler
- **meshoptimizer**: Mesh optimization
- **Eigen**: Linear algebra
- **entt**: Header-only ECS (v3.16.0, MIT), C++17 only; part of osgVerseDependency
- **nanousd**: Portable USD Core Spec data layer (Apache-2.0, C++17 only), used by `osgdb_verse_usd`
- And many more (see THIRDPARTY_LICENSES.md for complete list)

Notes for the vendored ThorVG (`3rdparty/thorvg`): only the CPU rasterizer and the
`sfnt`/`raw`/`svg` loaders are included. `thorvg_config.h` is generated from
`thorvg_config.h.in` (the upstream `config.h` include was renamed to avoid clashing with
other 3rdparty `config.h`), `THORVG_AVX_SUPPORT` / `THORVG_NEON_SUPPORT` is enabled when
the host CPU supports it, and the global `operator new/delete` overrides were removed so
ThorVG does not hijack the host allocator.

Notes for the vendored EnTT (`3rdparty/entt`): v3.16.0 is header-only and needs C++17.
When `VERSE_SUPPORT_CPP17=OFF` the EnTT include path, `script/EnttBridge.*` and
`applications/game_tetris` are excluded from the build, so never add an unguarded
`#include <entt/...>` to a core engine header. See `script/README_EnttBridge.md`.

Notes for the vendored nanousd (`3rdparty/nanousd`): source/header-only from
`omniverse-labs-ovdnext-v0.2.21/projects/nanousd-labs/nanousd` (Apache-2.0, bundled
`unordered_dense.h` MIT). It needs C++17, so its sources are only appended to
`osgVerseDependency` and `plugins/osgdb_usd` is only built when `VERSE_SUPPORT_CPP17=ON`.
It is embedded statically with `NANOUSD_STATIC` + `NANOUSD_EMBEDDED_BACKEND` (the C API
dispatch calls the linked backend vtable directly instead of `dlopen`/`LoadLibrary`), and
`psapi` is linked on Windows for nanousd's optional memory diagnostics. No external
dependencies were added beyond the C++17 standard library and OS APIs. The `osgdb_verse_usd`
plugin registers `.usd/.usda/.usdc/.usdz` and exposes `USDSchemaRegistry` in
`plugins/osgdb_usd/USDLoader.h` for registering more schema/type builders or loading extra
schema JSON (`nanousd_register_schemas_json`); `pipeline/Utilities.cpp` maps the
`.usd/.usda/.usdc/.usdz` aliases to the `verse_usd` extension. Do not port nanousd down to C++14: `VERSE_SUPPORT_CPP17=OFF` removes nanousd sources, the plugin target, its static registration and the Windows `psapi` link as a unit (same pattern as EnTT).

Notes for C++14 builds (`VERSE_SUPPORT_CPP17=OFF`): libraries, plugins and applications that are built unconditionally (e.g. `osgVerse*`, `plugins/*`, `applications/game_humansculpt`) must compile as C++14. Do not use C++17-only library features there (`std::filesystem`, `std::optional`, `std::variant`, `std::string_view`, `if constexpr`, structured bindings, ...). osgVerse ships drop-in fallbacks in `3rdparty/`: use `ghc::filesystem` (`#include <ghc/filesystem.hpp>`) instead of `<filesystem>` (see `plugins/osgdb_unity/UnityArchive.cpp`, `readerwriter/Utilities.cpp`, `applications/game_humansculpt`), `nonstd::optional` from `3rdparty/optional.hpp` instead of `std::optional`, and the bundled versions in `3rdparty/variant.hpp` / `3rdparty/any.hpp` where needed. Features and targets that genuinely require C++17 (EnTT, nanousd, `applications/game_tetris`, `applications/game_tidewater`, ...) must stay guarded by `VERSE_SUPPORT_CPP17`. When touching an always-built target, compile it under C++14 (or configure with `-DVERSE_SUPPORT_CPP17=OFF`) to catch regressions.

## Project Structure

```
osgVerse/
├── CMakeLists.txt              # Root CMake configuration
├── Setup.sh / Setup.bat        # Automated build scripts
├── VerseCommon.h               # Main unified header
├── CODE_STYLE.md               # Coding style guidelines
│
├── 3rdparty/                   # Embedded third-party libraries
│   ├── thorvg/                # 2D vector graphics (Drawer2D)
│   ├── imgui/                 # GUI library
│   ├── leveldb/               # Database
│   ├── libhv/                 # Network library
│   ├── ktx/                   # Texture format
│   ├── ozz/                   # Animation
│   └── ...                    # Many more
│
├── pipeline/                   # Rendering pipeline (osgVersePipeline)
│   ├── Pipeline.h/cpp         # Core pipeline
│   ├── DeferredCallback.h/cpp # Deferred shading
│   ├── ShadowModule.h/cpp     # Shadow rendering
│   ├── LightModule.h/cpp      # Lighting system
│   ├── ShaderLibrary.h/cpp    # Shader management
│   └── ...
│
├── modeling/                   # Geometry processing (osgVerseModeling)
│   ├── MeshDeformer.h/cpp     # Mesh deformation
│   ├── GeometryMerger.h/cpp   # Geometry merging
│   ├── Math.h/cpp             # Math utilities
│   └── ...
│
├── readerwriter/              # I/O utilities (osgVerseReaderWriter)
│   ├── DracoProcessor.h/cpp   # Draco compression
│   ├── KTXProcessor.h/cpp     # KTX textures
│   ├── GLTFReader.h/cpp       # GLTF support
│   └── ...
│
├── animation/                  # Animation & physics (osgVerseAnimation)
│   ├── PhysicsEngine.h/cpp    # Bullet physics
│   ├── PlayerAnimation.h/cpp  # Character animation
│   ├── TweenAnimation.h/cpp   # Tweening
│   └── ...
│
├── ui/                         # User interface (osgVerseUI)
│   ├── imgui/                 # ImGui integration
│   ├── Canvas2D.h/cpp         # 2D canvas
│   └── ...
│
├── script/                     # Scripting (osgVerseScript)
│   └── ...
│
├── ai/                         # AI & navigation (osgVerseAI)
│   └── ...
│
├── wrappers/                   # Serialization wrappers (osgVerseWrappers)
│   └── ...
│
├── plugins/                    # OSG plugins
│   ├── osgdb_fbx/             # FBX format
│   ├── osgdb_gltf/            # GLTF format
│   ├── osgdb_unity/           # Unity .unitypackage / project scene reader
│   ├── osgdb_usd/             # USD/USDA/USDC/USDZ format (nanousd)
│   ├── osgdb_ktx/             # KTX format
│   ├── osgdb_3dgs/            # 3D Gaussian Splatting
│   ├── osgdb_ffmpeg/          # Video support
│   └── ...
│
├── tests/                      # Test applications and examples
│   ├── pipeline_example.cpp      # Pipeline testing (NEW_EXAMPLE, *_example.cpp)
│   ├── shadow_example.cpp        # Shadow testing
│   ├── physics_basic_example.cpp # Physics testing
│   ├── misc/                     # NEW_TEST programs (*_test.cpp) and unregistered leftovers
│   ├── deprecated/               # Legacy tests behind VERSE_BUILD_DEPRECATED_TESTS
│   └── ...
│
├── applications/               # Main applications
│   ├── viewer/                # Basic viewer
│   ├── viewer_composite/      # Multi-view viewer
│   ├── scene_editor/          # Scene editor
│   ├── earth_explorer/        # Earth visualization
│   ├── qt_viewer/             # Qt integration
│   └── ...
│
├── wasm/                       # WebAssembly specific code
├── android/                    # Android specific code
├── helpers/                    # Build helpers
│   ├── toolchain_builder/     # 3rdparty build tools
│   └── osg_builder/           # OSG build helpers
│
├── assets/                     # Assets (models, shaders, textures)
│   ├── models/                # 3D models
│   ├── shaders/               # GLSL shaders
│   │   ├── deferred/          # StandardPipeline per-frame stages (GBuffer, shadows,
│   │   │                      #   SSAO/SSGI, deferred lighting, post effects: std_*)
│   │   ├── forward/           # Forward path shaders (std_forward_render.*)
│   │   └── *.module.glsl      # Shared include modules (stay in the root on purpose:
│   │                          #   std_common_quad.*, IBL precomputation, skybox...)
│   ├── skyboxes/              # HDR skyboxes
│   └── textures/              # Textures
│
├── cmake/                      # CMake modules
│   ├── VerseMacros.cmake      # Build macros
│   └── ...
│
└── build/                      # Build output (generated)
```

## Module Dependency Chain

| Module | Dependencies | Optional External |
|--------|-------------|-------------------|
| osgVerseDependency | - | - |
| osgVerseModeling | Dependency | cinolib |
| osgVersePipeline | Dependency, Modeling | CUDA |
| osgVerseScript | Dependency, Pipeline | - |
| osgVerseAI | Dependency, Modeling | - |
| osgVerseAnimation | Dependency, Pipeline, Modeling | Bullet, Effekseer |
| osgVerseUI | Dependency, Modeling, Script | libCEF |
| osgVerseReaderWriter | Dependency, Animation, Modeling, Pipeline | libDraco, SDL |
| osgVerseWrappers | ALL | - |

## Build Instructions

### Quick Build (Recommended)

Use the provided setup scripts. The first argument selects the build mode
(`DEFAULT` | `CORE` | `GLES2` | `GLES3` | `WEBGL1` | `WEBGL2` | `ANDROID` |
`WEBGPU`); run without arguments to choose interactively. `WEBGL1/2` also
require the emsdk path as the second argument; `WEBGPU` (experimental, GLES 3
over WebGPU through gles-on-webgpu) requires the emsdk path and the
gles-on-webgpu wasm SDK (`include/` + `lib/*.a`) as the second and third ones.

**Windows:**
```cmd
Setup.bat DEFAULT       :: Desktop OpenGL -> build/verse_def, install -> build/sdk_def
Setup.bat GLES3         :: OpenGL ES 3   -> build/verse_es,  install -> build/sdk_es
Setup.bat WEBGL2 D:\emsdk   :: WebAssembly  -> build/verse_wasm2, install -> build/sdk_wasm2
Setup.bat WEBGPU D:\angle-wasm-sdk  :: WebGPU -> build/verse_wasm_webgpu, demos -> build/wgpu_{simple,earth,gaussian}_wasm/out
```

**Linux/macOS:** same modes with `./Setup.sh DEFAULT` etc.

The script will:
1. Download OpenSceneGraph if not present
2. Build third-party libraries
3. Build OpenSceneGraph
4. Build osgVerse

Each mode keeps its own build tree under `build/`, so multiple modes can be
built side by side (e.g. `verse_def` for desktop, `verse_wasm2` for web).

### Manual Build

```bash
# 1. Ensure OpenSceneGraph is built and OSG_ROOT is set
export OSG_ROOT=/path/to/osg

# 2. Create build directory
mkdir build && cd build

# 3. Configure
cmake .. -DOSG_ROOT=$OSG_ROOT

# 4. Build
cmake --build . --target install --config Release
```

### Key CMake Options

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `OSG_ROOT` | Path | - | OpenSceneGraph root directory |
| `VERSE_3RDPARTY_PATH` | Path | ../Dependencies | Third-party libraries path |
| `VERSE_BUILD_EXAMPLES` | Bool | ON | Build examples and tests |
| `VERSE_BUILD_WITH_QT` | Bool | ON | Build Qt-based applications |
| `VERSE_BUILD_WITH_CUDA` | Bool | ON | Build CUDA-based libraries |
| `VERSE_STATIC_BUILD` | Bool | OFF | Static library build |
| `VERSE_USE_OSG_STATIC` | Bool | OFF | Use static OSG |
| `VERSE_SUPPORT_CPP17` | Bool | ON | Enable C++17 features |
| `VERSE_BUILD_DEPRECATED_TESTS` | Bool | OFF | Build deprecated tests |

### Platform-Specific Builds

**WebAssembly (Emscripten):**
```bash
./Setup.sh WEBGL2 /path/to/emsdk
```

**Android:**
```bash
# Set ANDROID_SDK and ANDROID_NDK environment variables first
export ANDROID_SDK=/path/to/sdk
export ANDROID_NDK=/path/to/ndk
./Setup.sh ANDROID
```

**OpenGL ES:**
```bash
./Setup.sh GLES3        # or GLES2
```

**macOS (GoogleAngle GLES3 to Metal):** on macOS `Setup.sh` shows a different
menu (0 = GoogleAngle GLES3, 1 = iOS GLES3, 2 = native compatible GL, deprecated).
The quiet form takes the ANGLE SDK path (must contain `include/GLES3/gl3.h`):
```bash
./Setup.sh GLES3 /path/to/angle_sdk     # -> build/verse_es, install -> build/sdk_es
```

**iOS (experimental, static libs only):**
```bash
./Setup.sh IOS          # BuildMode 8: arm64 / iOS 15.0 cross build
                        # -> build/verse_ios (9 static libs), OSG statics -> build/sdk_ios
```

## Code Style Guidelines

See `CODE_STYLE.md` for full details. Key points:

### Formatting
- 4 spaces indent
- 8 spaces continuation indent  
- 100 columns max
- Opening brace `{` on new line
- Spaces around operators

### Naming Conventions
- **Constants**: UPPER_CASE (e.g., `FOO_COUNT`)
- **Global variables**: `g_` prefix (e.g., `g_globalWarming`)
- **Static/class variables**: `s_` prefix
- **Private/protected attributes**: `_` prefix (e.g., `_attributeName`)
- **Class names**: UpperCamelCase (e.g., `FooBar`)
- **Methods/variables**: lowerCamelCase (e.g., `methodName`)

### File Conventions
- Headers: `.h`
- Implementation: `.cpp`
- Inline includes: `.inline`
- Public headers: `#include <module/Header.h>`
- Private headers: `#include "Header.h"`

### Example:
```cpp
class FooBar
{
public:
    void methodName(int arg1, bool arg2);
    int sizeInBytes;
    
private:
    int _attributeName;
    static int s_globalAttribute;
    enum { ONE, TWO, THREE };
};
```

## Testing

### Test Organization
Tests are in `tests/` directory and categorized as:

**Regular Tests (NEW_TEST, `tests/misc/*_test.cpp`):**
- `osgVerse_Test_Compressing` - KTX/Draco compression
- `osgVerse_Test_Thread` - Marl task scheduler
- `osgVerse_Test_Volume_Rendering` - Volume rendering methods
- `osgVerse_Test_Auto_LOD` - Geometry merging/optimization
- `osgVerse_Test_Sky_Box` - Skybox and atmosphere

**Examples (NEW_EXAMPLE, `tests/*_example.cpp`):**
- `osgVerse_Test_Pipeline` - Basic pipeline usage
- `osgVerse_Test_Shadow` - Shadow algorithms
- `osgVerse_Test_Forward_Pbr` - Forward PBR rendering
- `osgVerse_Test_ImGui` - ImGui integration
- `osgVerse_Test_Earth` - Earth/atmosphere/ocean
- `osgVerse_Test_Perf_Profile` - Per-model GPU/counter/resource profiling with HUD
- `osgVerse_Test_Physics_Basic` - Physics simulation (requires Bullet)
- And many more...

### CTest (headless smoke tests)

`ctest` is wired up for the programs that run **without a window**: the top-level `CMakeLists.txt`
calls `ENABLE_TESTING()` and `tests/CMakeLists.txt` has

```cmake
ADD_VERSE_TEST(<target> <labels> [args...])   # labels: smoke | net (comma separated)
```

which sets `LABELS`, `TIMEOUT`, `WORKING_DIRECTORY=<bin>` and prepends the OSG SDK bin dir and
`${THIRDPARTY_ROOT}/bin` to `PATH` through `ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:..."`
(without the PATH modification the loader reports 0xc0000135 on Windows).

```bat
cd D:/Projects/osgVerse/verse-build/compat_x64
ctest -C Release -L smoke -V      :: CPU-only self tests + plugin loading checks
ctest -C Release -L net           :: tests that need internet (OGC service probe)
ctest -C Release                  :: everything registered
```
`-C Release` is mandatory with Visual Studio/multi-config generators: without it every test
degrades to `NOT_AVAILABLE` and `-L` matches nothing. When adding a case, only register programs
that return 0 on success and never open a GL context; GPU/visual examples stay manual.

#### Test conventions (`smoke` / `io` / `net`)

- Labels: `smoke` = fast CPU-only self test, always run; `io` = serialization/format round trip,
  CPU only, reads sample data from `assets`; `net` = needs internet, run explicitly with
  `-L net`; `gpu` is reserved for the offscreen screenshot cases (not registered yet).
- `ADD_VERSE_TEST(<name> <target> <labels> [args...])` also sets `SKIP_RETURN_CODE 77`,
  `VERSE_TEST_DATA_DIR=<source>/assets` and
  `VERSE_TEST_OUT_DIR=<build>/Testing/artifacts/<name>`, so a case never writes into its own
  `bin/` directory and never depends on a developer's `work/` folder. It also prepends
  `<build>/bin` to `OSG_LIBRARY_PATH`, which is where `NEW_PLUGIN` stages plugins in install
  layout, so plugin-loading cases work without an install step.
- A case uses `osgVerse::Test::Context` (`readerwriter/Utilities.h`):
  `fixture("models/VectorData/WorldCities.geojson")` to resolve a fixture relative to `assets`,
  `output("file.osgb")` for artifacts, `check(ok, what)` for assertions, and returns `finish()`,
  which prints `RESULT <name> PASS|FAIL <n>`. Return `skip("reason")` (77) when an optional
  fixture or plugin is missing, so CTest shows "Skipped".
- Fixture rules live in `assets/tests/README.md`: committed, synthetic/free, small, and each one
  used by a registered case. Sample data lives under the regular asset folders
  (`assets/models/...`) so examples can reuse it; big or non-redistributable samples are passed
  by environment variable instead (e.g. `VERSE_GPKG_TEST_FILE`).
- CTest only sees the exit code: never turn a real failure into a warning plus `return 0`.

### Running Tests
Tests are built when `VERSE_BUILD_EXAMPLES=ON` (default). In each mode's
build tree (e.g. `build/verse_def`), binaries land in `bin/` and are also
installed to `build/sdk_<mode>/bin`. To build and run a single test:

```bash
cd build/verse_def                      # or the mode you configured
cmake --build . --target osgVerse_Test_Pipeline --config Release
bin/osgVerse_Test_Pipeline              # Windows: bin\osgVerse_Test_Pipeline.exe
```

Common usage (see each test's own `arguments.read(...)` calls for the full list):
```bash
bin/osgVerse_Test_Pipeline --screen 1              # select monitor for multi-screen
bin/osgVerse_Test_Pipeline --with-history          # enable history buffer pass
bin/osgVerse_Test_Pipeline --user-module-pre       # add a pre-final-stage UI pass
bin/osgVerse_Test_Pipeline --openxr                # XR rendering
```

Note: `osgVerse_Test_Physics_Basic` etc. only build when their optional deps
(Bullet/FFmpeg/Draco) are found; missing targets usually mean a dep was not
detected, not a build failure.

### Real-world Geodata Test Files (BBBike)

BBBike publishes ready-to-use OSM extracts in many formats and is the preferred
source for exercising the geodata plugins:

```
https://download.bbbike.org/                       # index of all extracts
https://download.bbbike.org/osm/bbbike/Beijing/    # one city, every format
```

Useful files and the plugin each one targets:

| File | Plugin / notes |
| --- | --- |
| `Beijing.osm.pbf` | `osgdb_osm`, read directly |
| `Beijing.osm.gz` | `osgdb_osm`; gzip is decompressed internally |
| `Beijing.osm.geojson.xz` | `osgdb_geojson`; xz is decompressed internally |
| `Beijing.osm.shp.zip` | `osgdb_shp`; unzip and load an individual `.shp` layer |
| `Beijing.osm.mbtiles-shortbread.zip` | `osgdb_mbtiles` + `osgdb_mvt`, tile protocol |
| `Beijing.osm.pmtiles-shortbread.zip` | `osgdb_pmtiles` + `osgdb_mvt`, tile protocol |
| `Beijing.osm.csv.xz` | plain TSV dump, no plugin (useful for custom parsing tests) |

Compressed inputs are read through the pseudo extension so OSG selects the right
plugin first (`osgviewer Beijing.osm.gz.verse_osm`,
`osgviewer Beijing.osm.geojson.xz.verse_geojson`). `osgVerse::decompressData()`
in `readerwriter/Utilities.h` handles gzip and xz transparently.

Tile access uses a `z-x-y` suffix, e.g.
`mbtiles:///data/Beijing.mbtiles/14-13506-6191.mvt` or
`pmtiles:///data/Beijing.pmtiles/14-13506-6191.mvt`. The row number is the one the
osgVerse tile pyramid uses (bottom-up, the same order MBTiles stores internally), so
tiles produced by `verse_tms`/`TileCallback` need no conversion; a path copied from a
slippy-map/web source is top-down and needs `-O "TileRowOrder=XYZ"` on MBTiles
(`plugins/osgdb_mbtiles`).

**Hidden pitfall:** OSG picks a plugin from the file extension (`.pbf` maps to
`osgdb_pbf`, not to this repo's `osgdb_verse_osm`). Before calling
`osgDB::readNodeFile`/`readImageFile` on `Beijing.osm.pbf`, either load the
library explicitly:

```cpp
osgDB::Registry::instance()->loadLibrary("/path/to/osgdb_verse_osm.so");
osgDB::readImageFile("Beijing.osm.pbf");
```

or use the pseudo-extension registered by the plugin, `verse_osm` (same trick
applies to the other `verse_*` plugins).

### Verifying Rendering Changes (Agent Workflow)

Rendering work must be **run and inspected**, not only compiled: the pipeline is
multi-pass, feature-flag driven and version dependent, and most regressions (state leaks,
wrong buffers, flicker) only show up at draw time. The following workflow is what an agent
should use, in order.

**1. Build *and install* the target for the mode under test.** Each mode owns a build tree
and an SDK prefix, so a library edit is only visible after `install`:

```bash
# core (desktop GL3):  build/verse_core -> build/sdk_core
cmake --build build/verse_core --target osgVerse_Viewer -j8
cmake --build build/verse_core --target install -j8
# compat (desktop GL2): build/verse_def  -> build/sdk
cmake --build build/verse_def  --target osgVerse_Viewer -j8
cmake --build build/verse_def  --target install -j8
```

Run the installed binary from `build/sdk_<mode>/bin` (RPATH is `$ORIGIN:$ORIGIN/..:
$ORIGIN/../lib`). Check `CMAKE_INSTALL_PREFIX` in the mode's `CMakeCache.txt` if unsure.

**2. Drive the viewer head-lessly-ish and capture images.** `configureViewerForAgent()`
(`pipeline/Utilities.h`, impl `pipeline/UtilitiesAgent.cpp`) turns any test or the viewer into
a scriptable case: it renders N frames, presses optional keys, writes PNGs and quits. It is
already wired into `viewer`, `valdrada`, `Game_Tetris3D`, `sdl_es_viewer` and
`cloud_rendering_test`; adding it to another example is one call before the render loop:

```bash
cd build/sdk_core/bin
./osgVerse_Viewer --agent --agent-frames 90 --agent-size 1280 720 \
    --agent-eye 0 0 120 --agent-center 0 0 0 \
    --agent-keys "c" --agent-output /tmp/shot
# -> /tmp/shot_<index>.png, then the process exits
```

Options: `--agent`/`--ai` enable it; `--agent-frames N` (default 60); `--agent-output PREFIX`;
`--agent-fps N` (`0` = every frame); `--agent-eye/--agent-center/--agent-up X Y Z`;
`--agent-size W H` (the window is resized on the first frame, so screenshots really have that
size — before 2026-12 it silently kept the desktop resolution and the picture sat in a corner);
`--agent-keys "c,s"` (single chars or numeric key codes, pressed a couple
of frames before the capture so their effect is in the image); `--agent-keep` (don't quit).
`--agent-keys` is how you A/B a feature in one run: e.g. `many_lights_test` toggles light
clustering with `[C]`, animation with `[A]`, light wireframe with `[L]`.

Machine readable results (what CI and agents should use instead of grepping stdout):

- `--agent-shots "60:c;120:e"` captures after frame 60 with `c` pressed and after frame 120 with
  `e` pressed, writing `PREFIX_shot1_<idx>.png` and `PREFIX_shot2_<idx>.png`. Both images come
  from **one process**, so an A/B difference can only come from the toggled feature.
- `--agent-timeout SEC` ends a stuck run (exit code 2) instead of blocking CI forever.
- `--agent-report FILE` writes the run state as JSON: `exitReason`, `framesRendered`,
  `failedSnapshots`, `seconds` and the list of written `snapshots`.
- Programs return `getAgentExitCode()` instead of `0` (`viewer`, `valdrada`, `Game_Tetris3D`,
  `sdl_es_viewer`, `cloud_rendering_test` already do): 0 = ok or agent mode off, 1 = capture
  failed/nothing captured, 2 = timeout. `getAgentRunState()` exposes the same state in-process,
  and `parseAgentOptions()` + `applyAgentOptions()` split parsing from viewer wiring when a
  program needs to inspect or override the options first.

For a plain `timeout N ./osgVerse_Viewer` run (no `--agent`), the window is still created on
the machine's display; redirect the log to a file and inspect it as below.

**3. Turn the log into a pass/fail signal.** Rendering bugs surface as repeated driver
messages long before they are visible. Count and classify them:

```bash
grep -c  "invalid enumerant"        /tmp/viewer.log   # must NOT scale with frames
grep -oE "after applying GLMode 0x[0-9a-f]+" /tmp/viewer.log | sort | uniq -c
grep -n  "AlphaFunc::apply\|Invalid primitive mode\|not supported" /tmp/viewer.log
```

Compare against a case known to be clean (e.g. `osgVerse_Test_Many_Lights`) to separate
pre-existing noise from a regression: a handful of notices on the first realized frames is
normal; a count that grows every frame is the bug.

**4. Localize a GL error to the call that produced it.** OSG's default is
`ONCE_PER_FRAME`; set `OSG_GL_ERROR_CHECKING=ONCE_PER_ATTRIBUTE` to make it report the
attribute/mode right after which the error was raised:

```bash
OSG_GL_ERROR_CHECKING=ONCE_PER_ATTRIBUTE ./osgVerse_Viewer 2>&1 | grep "invalid enumerant"
# e.g. "... after applying GLMode 0xde1"  -> GL_TEXTURE_2D enable is the culprit
```

**5. Use an `LD_PRELOAD` GL shim when the error is not inside `State::apply`.** Hook
`glEnable`/`glDisable`/`glDrawArrays`/`glDrawElements`/`glTexBuffer`/`glBindBuffer` (and,
if needed, OSG's mangled `osg::State::apply(StateSet*)` / `osg::State::applyMode`) and
print a `backtrace()` when a removed enum is seen. This is what identified the
`GL_QUADS`, `GL_TEXTURE_2D` and `GL_NORMALIZE` sources. `nm -D` the `.so` and keep it in
`/tmp` — it is a diagnostic tool, not part of the build.

**6. Use the engine's own GL debug callback.** `pipeline/PipelineStandard.cpp` sets up
`glDebugMessageCallback` (KHR_debug) in `RealizeOperation` for GL3 builds and prints each
unique message once (`[GLDebug HIGH/MEDIUM/...]`), with a repeat counter to avoid flooding.
If you see no `[GLDebug]` line while `invalid enumerant` still appears, the callback is not
being installed (check that `RealizeOperation` actually runs on the presenting context) —
that is itself a bug worth fixing, as the driver message names the offending call.

**7. Diff images for a visual regression.** Capture the same view with the feature ON and
OFF (`--agent-keys`, `--no-shadows`, `--no-ssao`, `--no-ssgi`, `--no-bloom`,
`--no-cluster`, `--cluster-tile`, `--cluster-slices`, ...), then compare the PNGs
pixel-wise. A non-zero
diff is expected where the feature is visible; a diff *outside* that region is a
regression. `osgVerse::ScreenSnapshotCallback` (`pipeline/Utilities.h`) can be attached
directly to a camera's `FINAL_DRAW` when a test needs custom capture timing.

**8. Confirm the correct camera is being watched.** The main camera is detached in a
pipeline viewer (see "Presentation detail" above); attach snapshot/debug callbacks to the
last slave with a graphics context, or to the specific stage camera
(`pipeline->getStage("Lighting")->camera`), never to `viewer.getCamera()` by default.

## Development Conventions

### Adding a New Library

1. Add source files to appropriate module's `CMakeLists.txt`
2. Use `NEW_LIBRARY()` macro for regular libraries
3. Use `NEW_CUDA_LIBRARY()` for CUDA/MUSA libraries
4. Link dependencies using `TARGET_LINK_LIBRARIES()`

### Adding a New Plugin

1. Create subdirectory in `plugins/`
2. Create `ReaderWriterXXX.cpp` implementing OSG plugin interface
3. Add subdirectory to `plugins/CMakeLists.txt`
4. Use `NEW_PLUGIN()` macro

### Adding a New Test

1. Add the `.cpp` file to `tests/misc/` (unit/regression test) or `tests/` (example program)
2. Add `NEW_TEST(exe_name misc/source.cpp)` to `tests/CMakeLists.txt`
3. Or use `NEW_EXAMPLE(exe_name source.cpp)` for example applications

### Export Macros

Use export macros for cross-platform compatibility:
```cpp
#include <wrappers/Export.h>
// For pipeline: OSGVERSE_PIPELINE_EXPORT
// For modeling: OSGVERSE_MODELING_EXPORT
// etc.
```

## Key Architecture Patterns

### Pipeline Architecture
The rendering pipeline uses a stage-based architecture:
- `Pipeline` (`pipeline/Pipeline.h/cpp`): Main orchestrator; owns the ordered list of
  `Stage`s, the registered modules, the framebuffer graph and the GL/GLSL version state
- `Pipeline::Stage`: one render pass. `Stage::outputs` is a `name -> osg::Texture` map
  (the buffers it produces), `Stage::getOrCreateStateSet()` gives the state set to set
  its program/inputs on. A `Stage` is normally an `osg::Camera`, but a deferred stage is
  an RTT `RttGeometryRunner` (see below)
- Modules extend behavior: `LightModule`, `ShadowModule`, `UserInputModule`. Each
  registers itself with `pipeline->addModule(name, this)` (names: `"Light"`, `"Shadow"`,
  and the user-input module) and gets `getModule("Light")` / `getModule("Shadow")`
- `StandardPipelineParameters` (`pipeline/Pipeline.h`): config struct passed to
  `setupStandardPipeline()`; carries masks, shadow settings, SSAO/bloom/TAA toggles,
  `enableUserInput`, resolution, etc.

**Stage helpers and typical order.** `setupStandardPipeline()` builds the graph with
`addInputStage()`, `addWorkStage()`, `addDeferredStage()`, `addDisplayStage()` in roughly
this order (exact set depends on the parameters):

```
GBuffer (input, mask = deferredMask)
  -> Ssao -> SsaoBlur1 -> SsaoBlur2            (when enableAO)
  -> Lighting                                   (3 MRT outputs: ColorBuffer +
                                                 IblAmbientBuffer + IblSpecularBuffer)
  -> Shadowing                                  (shadow combine; when shadows are on)
  -> Ssgi -> SsgiBlur1 -> SsgiBlur2            (when enableGI; traces the *shadowed*
                                                 radiance written by Shadowing)
  -> [user "Forward" input stage]               (added by addUserInputStage())
  -> [Brighting -> downsample chain -> combining]  (when enableBloom)
  -> DeferredSky                                (when useDeferredSky / TAA is on)
  -> ToneMapping (composes indirect light, see below)
  -> AntiAliasing (FXAA or TAA) -> Final (display stage)
```

**Indirect-light fallback chain.** The deferred lighting stage keeps diffuse and specular
ambient in *separate* MRT buffers on purpose: screen-space effects can then be composed at
tone mapping time as `indirectDiffuse = ssgi.rgb + (1 - ssgi.a) * iblDiffuse`, where
`ssgi.a` is hemisphere *coverage* (how much of the pixel's hemisphere actually sees other
geometry). Where nothing is traced, the IBL stays — this is the pluggable chain
screen-space → (future: probes/DDGI) → IBL. The exposure (luminance) stage meters the
specular IBL but deliberately leaves the GI out of the average: the GI radiance field
carries per-frame sampling noise, and metering it made the exposure wander slowly enough
to read as the whole image breathing/flickering.

**Pipeline masks** decide which pass draws which node — set them with
`Pipeline::setPipelineMask(node, mask)`; several masks can be OR-ed:

| Mask | Value | Meaning |
|------|-------|---------|
| `DEFERRED_SCENE_MASK` | `0xff000000` | opaque geometry fed to the G-buffer |
| `FORWARD_SCENE_MASK` | `0x000000ff` | geometry drawn in forward passes (sky, HUD, 3DGS) |
| `SHADOW_CASTER_MASK` | `0x00100000` | geometry rendered into the shadow maps |
| `CUSTOM_INPUT_MASK` | `0x00010000` | geometry for a custom/user input stage |

**Presentation detail (important when debugging "nothing shows up").** In a pipeline
viewer the *main* camera is detached (`mainCam->setGraphicsContext(NULL)`); the image on
screen is produced by the last `View::Slave` that still owns a graphics context (the
forward pass or the final stage). Anything that must act on the real back buffer — a
snapshot callback, a `glEnable`, a debug hook — has to go on that slave camera, not on
`viewer.getCamera()`. `configureViewerForAgent()` scans the slaves in reverse for exactly
this reason.

**Deferred vs work stages.** Deferred stages use `osgVerse::DeferredRenderCallback`
(`pipeline/DeferredCallback.h/cpp`): their work is done by an `RttGeometryRunner`
geometry, so `Stage::getOrCreateStateSet()` returns the *geometry's* state set and the
stage's outputs are the RTT textures of that runner. Work stages are plain
`osg::Camera`s. `Pipeline::getDeferredCallback()` gives access to the shared callback
(and to `isJitterEnabled()` for TAA).

**Integration pattern (all examples/tests use it):** subclass `osgViewer::Viewer`,
override `createRenderer(camera)` and return `pipeline->createRenderer(camera)`.
Or use `osgVerse::StandardPipelineViewer` (defined in `pipeline/Pipeline.h`,
implemented in `pipeline/PipelineStandard.cpp`) for a ready-made viewer. See
`tests/pipeline_example.cpp` and `tests/shadow_example.cpp`. A `Global.h`
`osgVerse::globalInitialize(argc, argv)` call must run before creating the viewer.

**Shader compatibility layer:** shaders must NOT use raw GLSL keywords. Write them
with the `VERSE_*` macros injected by `ShaderLibrary::createShaderDefinitions()`
(see `pipeline/ShaderLibrary.cpp`): `VERSE_MATRIX_MVP`, `VERSE_TEX1D/2D/3D/CUBE`,
`VERSE_VS_IN/OUT`, `VERSE_FS_IN`, `VERSE_FS_FINAL`, `VERSE_lambertDiffuse`,
`VERSE_blinnPhongSpecular`. This keeps one shader source working on OpenGL,
GLES and WebGL. Without these macros shaders will fail on ES/WASM.

**Static build plugin registration:** with `VERSE_STATIC_BUILD`/`OSG_LIBRARY_STATIC`,
each test/plugin must call `USE_OSG_PLUGINS()`, `USE_VERSE_PLUGINS()`, and
`USE_GRAPICSWINDOW_IMPLEMENTATION(SDL/GLFW)` at the top of `main()` or plugins
won't load. See `tests/pipeline_example.cpp` for the exact `#ifdef` block.

### Light & Shadow Systems

**LightModule + LightCluster (`pipeline/LightModule.*`, `pipeline/LightCluster.*`).** The
light parameter table is uploaded either as an `osg::TextureBuffer` (TBO, read with
`samplerBuffer`/`texelFetch`) or as a legacy `Texture2D`. The default is chosen from the
*runtime* GL/GLSL versions via `isTextureBufferSupported(glVer, glslVer)`
(`glVersion >= 310 && glslVersion >= 140`, `pipeline/Pipeline.h`), so a desktop GL3 core
context **and** a compatibility-profile context on a modern driver both get TBO, while
GLES2/WebGL1 keeps Texture2D. Force it with `LightModule::setUseTextureBuffer()`.
`ShaderLibrary::createShaderDefinitions()` emits the matching `VERSE_LIGHT_BUFFER` /
`VERSE_LIGHT_CLUSTER` defines from the same runtime versions, so the shader path and the
upload path can never disagree.

Clustered light culling is on by default whenever the TBO path is active
(`LightCluster::setEnabled()`, `LightModule::setClusterEnabled()`). It splits the screen
into tiles x logarithmic depth slices (grid size depends on tile pixels and slice count,
e.g. 128 px / 16 slices covers a 1920x1080 view with ~15x9x16 = 2160 clusters). Two
`osg::TextureBuffer`s are produced: a per-entry light-index buffer (`GL_R32F`, read with
`texelFetch`) and a per-cluster `(offset, count)` buffer. Uniforms: `LightNumber`,
`LightClusterEnabled`, `LightClusterGrid`, `LightClusterTile`. `setMaxLightsInPass()` must
cover the total light count (main light + dynamic lights) or the extra lights are dropped.

**ShadowModule (`pipeline/ShadowModule.*`).** Techniques are selected with
`setTechnique()` and **must be set before `createStages()`**: `DefaultSM`, `BandPCF`,
`PossionPCF`, `VSM`, `ESM`, `EVSM` (see `ShadowModule::TechniqueItem`). Several cascades
are packed by view range, and the VSM/EVSM paths add a blur chain the receiver-side combine
shader consumes. `shadowNumber`, `shadowResolution` and the bias/exponent parameters come
from `StandardPipelineParameters`.

### Screen-Space Lighting Effects: SSAO / SSGI / Exposure

**SSAO (`deferred/std_ssao*.frag.glsl`)** produces a hemisphere occlusion factor applied
*only to indirect light* (diffuse uses `min(materialAO, SSAO)`, specular uses the GTSO
function of Jimenez 2016), never to direct light — applying it to direct light double-
darkens shadowed areas.

**SSGI (`deferred/std_ssgi*.frag.glsl`, `enableGI`, default on; GLES2 and
`debugShadowCombination` skip it)** is a one-bounce SSDO-style tracer: 16 golden-angle
spiral samples in a screen-space disk around the pixel; a sample counts if it is above the
horizon, inside the radius and not on the same surface. It returns the sample's own
*outgoing* radiance (read from the **Shadowing** stage's combined buffer, so bounced light
already respects shadows and albedo) times its weight, and accumulates hemisphere
*coverage* in alpha. Output is `rgb = radiance * coverage` (premultiplied so the bilateral
blur never erodes uncovered regions), `a = coverage`. Tone mapping composes
`ssgi.rgb + (1 - ssgi.a) * iblDiffuse + iblSpecular`.

Radius policy: with `GIRadius > 0` it is a world-unit radius (projected at the pixel
depth); with `GIRadius <= 0` (the default) a constant on-screen radius (~40 px, ~5% of
viewport height) is used and the corresponding world radius is derived per pixel — osgVerse
scenes range from centimeter objects to a globe, so no single world radius fits all.

Resolution policy: the GI chain (Ssgi → SsgiBlur1 → SsgiBlur2) runs at **full render
resolution**. A half-resolution variant with a joint bilateral upsample
(`SsgiUpsample`, `std_ssgi_upsample.frag.glsl`) existed and was **reverted** together with
the temporal accumulation (below): the half-res chain visibly sharpened the noise after
upsampling and the whole scheme showed no quality gain the user could see, while its
residual flicker was unacceptable.

**REVERTED: temporal accumulation of SSAO/SSGI** (was plan item 1, `std_temporal_accumulate
.frag.glsl`, `SsgiTemporal`/`SsaoTemporal`/`SsgiUpsample` stages, per-frame `TemporalOffset`
pattern rotation). The full machinery worked (velocity reprojection via `PrevWorldToClip`
in the g-buffer vertex shader, AABB clip, history double-buffering) and reduced the
frame-to-frame noise statistically, but the user rejected it: the per-frame rotating
sampling pattern makes the noise field itself churn every frame, and any history rejection
(fast-moving edges, nDot weighting, AABB clip) leaks it to the screen as visible flicker —
the frozen per-pixel noise of the plain tracer has none. With `--no-ssgi` the flicker
disappeared instantly, which identified the chain. Lesson recorded: **for a temporal
filter to be invisible, the history weight must effectively dominate (≥0.9 in *every*
pixel, every frame) — any systematic rejection turns a frozen-grain artifact into a
flicker artifact**, and a screen-space effect without temporal accumulation should keep
its noise pattern frozen in screen space. The `VelocityBuffer` MRT output and the
`PrevWorldToClip` delivery in `DeferredRenderCallback::applyAndUpdateCameraUniforms` are
KEPT for future motion-vector consumers, but note the current TAA resolve reprojects with
the previous view-projection matrix and depth instead (it does not sample the velocity
buffer yet), and the buffer was reduced to `RG_FLOAT16` to halve its bandwidth. One piece
of the experiment stayed even after the revert: the **firefly clamp in the SSGI tracer**
(each sample radiance clamped to an absolute luminance cap 4.0 and 8x the running mean of
the accepted samples). Without it
the 16-tap pattern hits bright light pools in some pixels and not the neighbors, and the
blocky radiance spikes come out of the bloom as bright square patches on white surfaces.
Uniform-set-on-stage-camera-StateSet never
reaches an input stage's draw (see git history for the readback proof); the
`TaaMatrixCallback` `TemporalOffset` update remains as harmless generic code.

**TAA (--taa) note**: the TAA resolve runs WITHOUT the
   sub-pixel projection jitter by default. **The old "jitter washes the whole chain out"
   bug is now root-caused**: it was the missing `PreviousWorldToClip` delivery (uniforms set
   on a stage camera's own StateSet never reach an input stage's draw — see the velocity
   section above); with the delivery fixed the jitter runs stably (verified: normal frames,
   no washout, during orbit motion). It stays off by default for a different reason: the 3x3
   neighborhood clamp of the resolve turns the sub-pixel texture-aliasing phase shifts of
   the jitter into a visible static shimmer on 1-texel detail (brick joints, cloth weave;
   frame delta 1.5-2.7 with the jitter on vs 0.000 without, barely damped by the history
   weight because the clamp re-amplifies — a variance-clip style filter is the proper cure).
   `spp.taaJitter` (`--taa-jitter`) turns it on. Without the jitter the TAA is perfectly
   stable: static/settle frame delta 0.000. Two fixes landed in the history plumbing:
   (1) `HistoryBufferCallback` re-applies the ping-pong texture binding EVERY frame now — it
   used to bind only when the texture was first created, freezing the binding on one texture
   and desynchronizing the accumulation chains; (2) its default history size is 1 (a valid
   single-buffer history whose index wraps every frame — do not "fix" that into a 2-buffer
   ping-pong without also creating both textures up front).

**Next steps planned for the lighting system (see TODO_cn.md for tracking).** The A/B
harness for all of this is `many_lights_test`: keys **1-6** switch at runtime between
forward/deferred x no-lights/many-lights x no-GI/GI (or `--mode N` head-less), so every
plan item can be validated against the same view with one keypress:
1. **Forward output into the post chain.** ~~done~~: the forward shader now samples the
   exposure buffer and applies the same exposure + ACES mapping as the deferred tone
   mapping (`ForwardExposureEnabled`); `ExposureController::setForwardExposureEnabled`
   toggles it at runtime (many_lights switches it off in the forward modes, where the
   adaptation does not run and the exposure would be stale).
harness for all of this is `many_lights_test`: keys **1-6** switch at runtime between
forward/deferred x no-lights/many-lights x no-GI/GI (or `--mode N` head-less), so every
plan item can be validated against the same view with one keypress:
1. **Forward output into the post chain.** The forward pass draws to the back buffer after
   the display stage, so forward results skip tone mapping/exposure (visible as blown-out
   highlights in modes 1/2 of `many_lights_test`). Either render the forward scene into a
   buffer that the tone mapping reads, or append a tonemap pass after the forward pass;
   until then, forward modes are for structural comparison only, not photometric A/B.
2. ~~**Half-resolution SSGI + joint bilateral upsample**~~ — **implemented then reverted**
   (see the resolution policy above): the upsample hid the noise at half the cost but
   sharpened it as well, and without temporal accumulation (also reverted, see above) the
   half-res chain read as worse than the stable full-res one.
3. **Second bounce / bent normals**: the Ssgi stage output is already a pluggable slot in
   the fallback chain; a second trace reading the blurred GI buffer (or feeding GI into
   the specular occlusion) can build on it without touching tone mapping again.
4. **Deferred contact shadows** for point lights (screen-space raymarch against the depth
   buffer in the lighting stage) — a cheap win on top of the existing cluster lighting.
5. **Fallback chain level 2 — probe-based GI (DDGI-style)**: replace/augment the IBL
   diffuse fallback for pixels with low screen-space coverage.
6. `standard_pipeline*.json` still embed the old shader sources (2-MRT ambient, RGB
   normals, no GI); they are self-consistent variants but drift further with every shader
   change — either regenerate them from the .glsl files or drop the embedding.

### 3DGS Training (VkSplat, Vulkan)

- Optional submodule: `helpers/vksplat` (Apache-2.0 upstream). The osgVerse-specific adapter lives in `helpers/vksplat_utils/` (Eigen instead of glm, neutral `VkSplatDataset` instead of upstream COLMAP loader, STB wrapper). It creates no library: it exports source/include/link info to `modeling/CMakeLists.txt`. Run `git submodule update --init helpers/vksplat` before enabling. The backend is compiled into `osgVerseModeling` only when `VERSE_BUILD_WITH_VKSPLAT=ON`, `VERSE_SUPPORT_CPP17=ON`, Vulkan is found, the submodule is checked out, and the target is desktop Linux/Windows; otherwise all related sources and the test are skipped.
- Public API: `modeling/GaussianTrainer.h` (`TrainerInput`, `GaussianTrainerParameters`, `GaussianTrainer`). Its implementation (`modeling/GaussianTrainer.cpp`) and the VkSplat sources are part of `osgVerseModeling` when the backend is enabled — no separate `osgVerseGaussianTrainer` / `osgVerseVkSplat` target exists.
- Dataset IO: `plugins/osgdb_colmap` registers the `colmap` protocol/extension and returns a `TrainerInput`; use `osgDB::readObjectFile("colmap://path")` or `"path.colmap"`. `globalInitialize()` preloads the plugin so the protocol is registered before reading.
- Shaders: `assets/shaders/3dgs_trainer/` (`slang/` sources, `generated/` and `radix_sort/` SPIR-V). They are stored explicitly and loaded from disk at runtime; `compile_shaders.py` in the same folder regenerates the SPIR-V (requires `slangc`/`glslc`).
- The trainer owns its own `VkDevice` and compute queue and never touches the GL context during training. `createGeometry()` performs a one-time readback and builds a `GaussianGeometry` (INSTANCING) for the existing `GaussianGeometry`/`GaussianSorter` path; there is no per-step GL readback and no GL-Vulkan interop.
- Test: `osgVerse_Test_Gaussian_Training` (`tests/gaussian_training_example.cpp`) is built only under the same `VERSE_WITH_VKSPLAT` condition, e.g. `--dataset colmap:///data/garden --steps 200 --no-render`, or with `--agent ...` to capture a rendered image.

### GL Core Profile & Fixed-Function State

A desktop GL core profile (and GLES/WebGL) has **removed** the whole fixed-function
pipeline: the fixed-function texture enables (`GL_TEXTURE_1D/2D/3D/CUBE_MAP`,
`GL_TEXTURE_RECTANGLE`), `GL_NORMALIZE`, `GL_ALPHA_TEST`/`AlphaFunc`, `GL_LIGHTING`,
`GL_FOG`, `GL_COLOR_MATERIAL`, `GL_AUTO_NORMAL`, `GL_TEXTURE_GEN_*`, the smoothing modes
(`GL_POINT_SMOOTH`, `GL_LINE_SMOOTH`, `GL_POLYGON_SMOOTH`) and the legacy `GL_CLIP_PLANE0-5`.
Enabling any of them makes the driver report `invalid enumerant` **for every draw that uses
the state set**, which floods the log (tens of thousands of lines) — and
`osg::AlphaFunc::apply()` even prints `not supported`.

The removal is done **once at load time**, not at draw time, by
`osgVerse::FixedFunctionOptimizer` (`readerwriter/Utilities.h/cpp`): `ModeChecker` keeps
only the modes that are still legal for the current build, and `removeUnusedStateAttributes()`
also drops the fixed-function texture modes, `TEXENV`/`TEXGEN`/`TEXMAT`, `AlphaFunc`,
`Material` (converted to a color array), `Fog`, `Light*`, `ShadeModel`, and fixes old
compressed-image internal formats. It is invoked automatically through the global
`ReadFileCallback` — **but only when `FixedFunctionRemoval` is part of the init flags**:

```cpp
// readerwriter/Utilities.h
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
    DefaultParameters = FixedFunctionRemoval | TangentCreation | GaussianSorting
#else
    DefaultParameters = TangentCreation | GaussianSorting   // desktop GL2: keep it working
#endif
```

Rules of thumb:
- Pass `osgVerse::defaultInitParameters()` (or `osgVerse::DefaultParameters`) to
  `globalInitialize()`; do **not** hand-build the flags with just
  `TangentCreation | GaussianSorting`, or loaded models keep their legacy state and the
  core-profile build floods with `invalid enumerant`.
- If some state is still not handled, extend `FixedFunctionOptimizer` /
  `ModeChecker` in `readerwriter/Utilities.cpp` — do not add a second removal pass.
- State sets created **by the engine at runtime** never go through the load-time
  optimizer, so bind them with `osgVerse::applyTextureAttributeAndModes()`
  (`pipeline/Utilities.h`) instead of `StateSet::setTextureAttributeAndModes()`: in a
  GL3/GLES build it sets the texture attribute without the removed enable (and it never
  sets a mode for a buffer texture).
- The only accepted core-profile error report is the handful of one-time notices during
  the first realized frames (also present in the clean test cases); a repeating report is
  a real bug.

### Known Pitfalls

- **Shader `#include` is resolved by OSG's `osgdb_glsl` plugin, relative to the *including
  shader's directory*.** `ReaderWriterGLSL::readShader` pushes the current file's directory
  onto the options' `databasePathList` and resolves every bare `#include "x.module.glsl"`
  against it. After the `deferred/`/`forward/` reorganization, shaders in those
  subdirectories must write `#include "../x.module.glsl"`. The include pass in
  `ShaderLibrary::processIncludes` is only a fallback (for scripts that bypass the plugin)
  and resolves data-file → including-shader-relative → `SHADER_DIR` → `SHADER_DIR/deferred`
  → `SHADER_DIR/forward`.
- **Symptoms of a failed include are delayed and misleading:** the plugin logs
  `Error reading file x.module.glsl: file not found` at *shader load* time, but the GL
  compiler only complains much later with `undefined variable <function>` at link time.
  Treat any `file not found` during load as fatal for that shader — do not debug the
  "undefined variable" first.
- **After moving/renaming shader files**, three things must be updated together: the C++
  load paths (`PipelineStandard.cpp` ctor `READ_SHADER`s, `ShadowModule.cpp`, plus direct
  loads in `tests/pipeline_example.cpp`, `tests/shadow_example.cpp`,
  `tests/forward_pbr_example.cpp`, `wasm/pbr_demo/wasm_viewer.cpp`), the *runtime* shader
  tree (`verse-build/<mode>/sdk/shaders` — mirror it with
  `robocopy assets/shaders <runtime>/shaders /MIR` so stale flat copies are deleted, plain
  copy leaves both old and new files), and the include paths above.
- **There is no `osgVersePipeline.dll` on Windows** — the pipeline library is linked
  statically into each test/viewer exe, so rebuilding the test target *is* rebuilding the
  pipeline. But running the exe still needs the full PATH
  (`osg-build\compat_x64\sdk\bin` first for OSG/plugins, then
  `Dependencies\x64\msvc18\bin`, then `verse-build\compat_x64\bin`), and
  `OSG_LIBRARY_PATH=verse-build\compat_x64\sdk\bin`.
- **Do not mix cmd and PowerShell in one command line.** Inside `cmd /c "..."` anything
  with `$` is mangled by the outer PowerShell, and `findstr /c:"a" /c:"b" /i` silently
  mis-parses with several qualifiers. For anything non-trivial write a temporary `.ps1`
  script and run it with `powershell -ExecutionPolicy Bypass -File`, or keep one cmd
  `set ... && exe` line and post-filter the log with `Select-String` in a separate call.
- **"Coverage ≈ 0 on surfaces facing open sky is correct, not a bug"** for SSAO and SSGI
  alike: a wall whose hemisphere sees only the sky has no occluders/bouncers, so the
  fallback (IBL) takes over entirely. Verify GI on interior/corner views (e.g. inside
  Sponza), never judge it from an exterior wall; and remember eye adaptation is disabled
  with `--no-exposure` (`--no-bloom` only turns the bloom off now), so A/B brightness
  changes are real, not exposure-compensated.
- **Runtime stage toggling pattern** (used by the 1-6 mode switcher in
  `many_lights_test`): set the stage camera's node mask to 0 to disable a stage (the cull
  visitor skips the whole slave, so its buffers keep stale content), then rebind every
  consumer of that stage's outputs with `Stage::applyDefaultTexture(...)` (zero texel) or
  `Stage::applyBuffer(...)` when re-enabling. Rebinding only on the consuming side is not
  enough if an exposure/metering stage also reads the buffer. See `LightStatHandler::
  applyGi` for the full pattern (Ssgi chain + tone mapping unit 6 + luminance unit 4).
- **"No lights" cannot be done by masking the light geode**: the light table is fed by the
  per-drawable cull callback (`LightCullCallback` → `LightGlobalManager`), and entries are
  only pruned after several frames of not being culled. A masked geode keeps lighting the
  scene with the stale table. Zero the `LightDrawable` colors instead (instant, see
  `LightStatHandler::setLights`).
- **`HeadUpDisplayCanvas` has two traps** (hit while moving the many_lights_test HUD):
  1. Its `Anchor` enum values do **not** match `3rdparty/layout.h`'s flags: `BOTTOM` maps
     to `LAY_TOP`, `TOP` maps to `LAY_BOTTOM` — the createText anchor of a multi-line text
     block is effectively unpredictable. Pin the `osgText::Text` object directly instead
     (`setAlignment(LEFT_TOP)` + explicit position after `createText`).
  2. The canvas size must come from the **real framebuffer**, not a hardcoded 1920x1080:
     a DPI-scaled window (1280x720 request on a 200% Windows display → 2560x1600
     framebuffer) renders a 1920x1080 canvas 1:1 into the bottom-left of the framebuffer,
     so content can never reach the top third of the screen. In tests, create the canvas
     after realize() using the master camera's viewport (`viewer->getCamera()->
     getViewport()` — its GraphicsContext is often NULL because the stages render via
     slaves; the viewport is the reliable size source).
- **`--agent-keys` presses are delivered as real key events** (keyPress+keyRelease through
  the event queue at the capture frame), but verify the *effect* numerically — a wrong
  toggle assumption cost a debug round here: compare the capture against the expected
  configuration's reference image, not against "it changed something".
- **The forward pass output is NOT tone mapped** in the standard pipeline: the forward
  camera draws to the back buffer after the display stage. Expect modes 1/2 of
  `many_lights_test` (forward) to look blown out versus deferred — that is the pipeline's
  known limitation, not a bug in the test (see plan item 2 above).
- **`osg::TextureBuffer` + `setImage()` needs `dirtyTextureObject()`.** `apply()` calls
  `glTexBuffer()` only when the GL texture object is first created; `setImage()`
  (through `setBufferData()`) swaps the `BufferData`/`BufferObject` without touching the
  texture object. The texture then keeps sampling the *previous* buffer forever. Whenever
  a buffer texture's storage is re-allocated (e.g. `LightCluster::ensureIndexCapacity`),
  call `dirtyTextureObject()` afterwards or the shader reads stale data — which shows up
  as cluster-shaped artifacts that appear once the buffer grows and never go away.
- **Never set a fixed-function texture enable for a TBO** (`GL_TEXTURE_BUFFER` is not a
  valid `glEnable` target); see `applyTextureAttributeAndModes()`.
- **Landing a change in the right place:** after editing a library or a test you must
  rebuild *and* `install` the mode's build tree, otherwise `build/sdk_<mode>` keeps the
  stale binaries and the old behaviour.

### Compatibility Profile on Modern Drivers (Moore Threads M1000)

- A compatibility context can report GL 4.6 / GLSL 4.60, so `Pipeline` keeps its modern
  target version and `ShaderLibrary` emits `#version 460 compatibility`. Some drivers then
  reject MRT writes through `gl_FragData` even though `GL_MAX_DRAW_BUFFERS` is 8: the M1000
  reports `Active array size for gl_FragData is 2, greater than number of draw buffers
  supported: 1` (the same shader compiles at `#version 330 compatibility` *and* in core).
  Do not "fix" this by lowering the version blindly — use explicit fragment outputs.
- MRT shaders write `layout(location = N) VERSE_FS_OUT ...` whenever `VERSE_GLES3`
  (GL3/GLES3 builds) or `VERSE_FS_MRT` (compatibility builds with GLSL >= 330, defined in
  `ShaderLibrary::createShaderDefinitions`) is set, and fall back to `gl_FragData` only on
  older contexts. The same `#if defined(VERSE_GLES3) || defined(VERSE_FS_MRT)` guard is used
  in `standard_pipeline.json`, `standard_pipeline_wasm.json` and the `.glsl` modules.
- Reproduce a compiler verdict without the engine before blaming osgVerse: create a 4.6
  compatibility context (`GLX_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB`) and compile a tiny
  fragment shader writing `gl_FragData[0..3]`. The M1000 compiler also prints
  `Maybe unsupported #version profile: compatibility`, but that line is only a warning.

### SIGSEGV at Exit (`_dl_fini` / Driver Teardown)

- A crash after the last frame whose stack ends in `_dl_fini` -> `mtgpu_dri.so` ->
  `dlclose("libdrm.so.2")` -> `unlink_chunk`/`malloc_consolidate` is **not** a GL bug of the
  pipeline: the `main` arena is already corrupt when the driver's destructor runs. Here the
  origin is OSG's static destruction order: `s_extensions`, `s_glExtensionSetList`,
  `s_glRendererList` and `s_glInitializedList` in `src/osg/GLExtensions.cpp` are
  function-scope statics, while the `ContextData` map (and the `VertexArrayState`s it
  keeps) can release the last `GLExtensions` reference later. `~GLExtensions()` then resets
  buffers that were already destroyed and corrupts the heap. The bloom / eye-adaptation
  chain makes it visible because it registers many more geometries (and their per-context
  `VertexArrayState`s), so the last reference survives until static destruction.
- `Setup.sh` patches those four statics to intentionally leak their single instance, which
  removes the dependency on the destruction order (a few kB leaked once at exit). See the
  "Automatically patching source code" block and the comment in the patched OSG source.
  The patch is applied only when Setup.sh rebuilds OSG: after updating an existing tree,
  answer `n` to "Would you like to use current OSG built" once so the patched libosg is
  compiled and installed.
- Diagnosis that actually works: `MALLOC_CHECK_=3` (or
  `GLIBC_TUNABLES=glibc.malloc.check=3:glibc.malloc.tcache_count=0`) reports
  `corrupted double-linked list`; under `gdb` the same chunk address appears on every run
  with `set disable-randomization on`. Break on `exit` and call `malloc_trim(0)` (after a
  malloc/free loop that drains the tcache bins) to prove the heap is still sane *before*
  the exit handlers: if it is, the corruption happens in destructors, not while rendering.
- `osgviewer` from the same SDK may abort earlier for an unrelated reason
  (`std::string` constructed from a null extension name in
  `osg::isGLExtensionOrVersionSupported`); validate the driver with the osgVerse tests
  (`osgVerse_Test_Pipeline`, `osgVerse_Test_Many_Lights`) instead of plain `osgviewer`.

### Serialization Wrappers (wrappers/)
Custom osgVerse classes are serialized through `osgDB::ObjectWrapper`
serializers. Each wrapper is a cpp file in `wrappers/` that builds an
`osgDB::ObjectWrapper` using macros like `ADD_USER_SERIALIZER`,
`ADD_VECTOR_SERIALIZER`, `REGISTER_METHOD` (see `wrappers/Geometry_FixedWrapper.cpp`
and `wrappers/WrapperMethods.cpp`). These keep `.osg/.osgb` scenes with custom
node types working with stock `osgDB::readNodeFile`. `updateOsgBinaryWrappers()`
fixes binary wrappers after loading; it is called by external tools via
`osgVerse::updateOsgBinaryWrappers(...)`.

### Memory Management
- Uses OSG's reference counting (`osg::ref_ptr`)
- Custom allocators available via `VERSE_USE_MIMALLOC`

### SIMD Support
Automatic SIMD detection and compilation:
- SSE/SSE2/SSE3/SSSE3/SSE4.1/SSE4.2
- AVX/AVX2/AVX512
- Automatic flags applied via `VERSE_SIMD_FEATURES`

## Security Considerations

1. **Buffer Overflow**: Use OSG's array classes and bounds checking
2. **Shader Injection**: Validate all shader inputs
3. **File I/O**: Use OSG's virtual file system for sandboxing
4. **Network**: libhv includes mbedtls for TLS support

## Troubleshooting

### Common Build Issues

**OpenSceneGraph not found:**
- Set `OSG_ROOT` environment variable or CMake variable
- Or place OSG source at `../OpenSceneGraph`

**GLES libraries not found:**
- For GLES builds, provide path to libEGL.so and libGLESv2.so
- Use `Setup.sh <path_to_gles_libs>`

**CUDA/Compiler incompatibility:**
- Version ranges live in `cmake/CudaVersionChecker.cmake`, and a configure-time `nvcc` smoke test
  (`VERSE_CUDA_SMOKE_TEST`, on by default) disables CUDA with a warning when the pair cannot
  compile even a trivial kernel. `-DVERSE_BUILD_WITH_CUDA=OFF` silences the search entirely.
- Verified working pair on this machine: CUDA 13.5 (V13.5.79) + MSVC 19.52 (VS 18) on an
  sm_89 GPU. CUDA 13.3 with the same MSVC crashed inside `cudafe++` (0xC0000005), which the
  smoke test reports instead of leaving a broken target behind.
- After updating CUDA the build can keep using the old toolkit, because `nvcc` is picked from
  `CUDA_PATH` and cached in `CMakeCache.txt`. Reconfigure with
  `-DCUDA_TOOLKIT_ROOT_DIR=<new toolkit>` (the smoke-test failure warning lists the other
  installed toolkits), or clear the cache entries with `-U "CUDA*"`.
- `VERSE_NVCC_FLAGS` is generated from `nvidia-smi --query-gpu=compute_cap`, so the cubin matches
  the local GPU (`-gencode arch=compute_89,code=sm_89` here).

**Static build issues:**
- Enable `VERSE_USE_OSG_STATIC` to use static OSG
- This forces `VERSE_STATIC_BUILD` automatically

### Platform-Specific Notes

**Linux (Kylin/UOS):**
- May need `VERSE_FIND_LEGACY_OPENGL=ON`
- May need `VERSE_USE_GLIBCXX11_ABI=OFF` for older systems

**macOS:**
- Uses `.so` suffix for shared libraries (dynamic) and `.a` for iOS static builds
- GLES3 is rendered through GoogleAngle -> Metal; pass the ANGLE SDK path to
  `Setup.sh GLES3` (see "macOS / iOS 构建实战经验" below)
- Native compatible GL profile still works (menu item 2) but is deprecated by Apple

**iOS:**
- Experimental GLES3 static cross-build (`./Setup.sh IOS`), compile-only support
- Requires full Xcode; OSG looks for the iPhoneOS SDK under `/Applications/Xcode.app`
- Produces `build/verse_ios` (osgVerse) + `build/sdk_ios` (static OSG), no install step

**Windows:**
- Use Visual Studio 2017-2022 recommended
- MSYS2/MinGW also supported
- PDB files installed with `VERSE_INSTALL_PDB_FILES=ON`

**HarmonyOS / OHOS (HAP demo in `harmony/`):**
- `Setup.bat|sh HARMONY` only cross-compiles OSG/osgVerse libraries into
  `build/sdk_harmony*`; the runnable package is a `.hap`, built separately by
  the `harmony/` hvigor/DevEco project (see `helpers/docs/harmony-ohos.md`).
- `HARMONY_CMD` must point at the command-line tools root that contains
  `sdk/default/openharmony/native`; the SDK used to package the HAP is a
  separate `DEVECO_SDK_HOME` (DevEco Studio `sdk/`). Both must be the same API
  level (26.x) or the HAP will load mismatched native libraries at runtime.
- `Setup.sh HARMONY` needs Linux-host command-line tools: the Windows SDK
  only has `clang.exe` while CMake looks for unsuffixed `clang` on Linux, and
  WSL interop cannot translate CMake's POSIX include/sysroot paths.
- ABI must match the target: phones/emulators with arm64 use `arm64-v8a`
  (default, `build/sdk_harmony`); the DevEco x86_64 emulator needs
  `OHOS_ABI=x86_64` (`build/sdk_harmonyx86_64`). Installing an arm64-only HAP
  into an x86_64 emulator fails with `install parse native so failed / Abi type
  ... does not match` (code 9568347). The committed `harmony/` project builds
  both ABIs into one HAP.
- In `harmony/entry/src/main/cpp/CMakeLists.txt` the SDK/library directory is
  derived from `OHOS_ARCH`; keep the ABI -> directory mapping in sync with
  `Setup.bat|sh` (`sdk_harmony` + ABI suffix, arm64 keeps the unsuffixed name).
- `hvigorw` must run with DevEco's own Node (v24+) and Java; on Windows put
  `<deveco>/tools/node` and `<deveco>/jbr/bin` at the front of PATH, otherwise
  an old system Node fails with `SyntaxError: Use of const in strict mode` or
  packaging fails with `spawn java ENOENT`.
- After changing `harmony/entry/build-profile.json5` (`abiFilters`) or the
  native CMakeLists, delete `harmony/entry/.cxx` and
  `harmony/entry/build/default/outputs` so hvigor reconfigures; the native
  libraries are staged into `harmony/entry/libs/<abi>/` at configure time.
- HAP build outputs, `entry/libs/` and `local.properties` are gitignored inside
  `harmony/`; do not commit them. Only the demo source/config belongs in Git.
- The produced HAP is unsigned: `hdc app install` / DevEco debug work, but a
  real device release needs a signingConfigs profile. `GraphicsWindowOHOS`
  maps the XComponent `OHNativeWindow` to an EGL window surface; surface
  callbacks must forward through the NAPI bridge in `napi_init.cpp` or nothing
  renders. See `helpers/docs/harmony-ohos.md`.

## Windows 构建/调试实战经验（agent 必读）

以下均来自实际踩坑，处理本仓库 Windows 构建与验证时先对照检查。

### 双平台构建树与产物安装

- 本地常用两套构建树：`verse-build\compat_x64`（桌面 GL 兼容模式）与
  `verse-build\core_x64`（GLCore），配置一律 `RelWithDebInfo`。
  另有 `osg-build\compat_x64`（旧 sdk 副本，部分启动脚本仍指向它）。
- 改完代码后**必须把产物复制进 sdk**，否则运行时用的还是旧版。一次完整的安装 =
  三个位置 × 每位置的 { exe + 库 DLL + 插件 DLL }，例如：
  - `verse-build\compat_x64\sdk\bin\`、`verse-build\core_x64\sdk\bin\`、
    `osg-build\compat_x64\sdk\bin\`
  - 插件装到 `sdk\bin\osgPlugins-3.7.0\`
- shader 是运行时从 `sdk\shaders\` 读的（`SHADER_DIR`）：改 `master\assets\shaders\*.glsl`
  后必须同步 `Copy-Item` 到 `verse-build\{compat_x64,core_x64}\sdk\shaders\`。

### MSBuild 增量链接会静默不更新 DLL（最坑的一条）

- 现象：`cmake --build` 输出正常、显示 `-> xxx.dll`，源文件也确实重编了，但目标
  DLL/EXE 的 `LastWriteTime` 不变——链接器跳过或增量链接失败被吞掉（日志里偶见
  `LINK : 没有找到 xxx 或上一个增量链接没有生成它；正在执行完全链接`）。
- 后果：agent 会基于"编译成功"得出"已修复"的错误结论，反复浪费验证轮次。
- **纪律**：改动源码后构建前先 `Remove-Item` 掉目标 DLL/EXE 强制完全链接；构建后用
  `Get-Item ... | % LastWriteTime` 确认时间戳已更新；仍不放心就用
  `[System.Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes(dll)).Contains('特征字符串')`
  验证内容真的是新版。
- 注意链接关系：`readerwriter/*.cpp`（含 LoadSceneGLTF.cpp）编译进 **`osgVerseReaderWriter.dll`**，
  `osgdb_verse_gltf.dll` 等插件只是薄入口。只复制插件 DLL 不会带上 loader 的修改；
  `pipeline/*.cpp` 是静态库，改了要重编最终 exe。

### 3rdparty/miniz 兼容层的 zlib 能力边界（pmtiles 插件实测）

- `UtilitiesEx.cpp` 里的 `inflateInit2/deflateInit2` 解析到的是 **miniz 兼容宏**
  （`mz_inflateInit2` 等），而 miniz 的 `mz_inflateInit2` 只接受 `window_bits = +15`
  （zlib）或 `-15`（raw deflate），**传 31（gzip）直接返回参数错误**——因此
  `CompressAuxiliary::GZ` 的解码/编码不能靠 `inflateInit2(16+MAX_WBITS)` 实现。
- `CompressAuxiliary` 的 GZ 支持已改为手工 gzip 容器：解压 `gzipInflateRaw`（解析
  RFC1952 头后用 raw inflate），压缩 `gzipDeflateRaw`（10 字节头 + raw deflate +
  CRC32 + ISIZE）。**web 插件的 gzip 响应解码此前也一直潜在失效，此修复对其同样生效。**
- PMTiles v3 规范细节（plugins/osgdb_pmtiles 实测）：① JSON 元数据段也用
  `internal_compression`（gzip）压缩，`pmtiles.exe show` 对未压缩元数据报
  "gzip: invalid header"（`verify` 却能通过）；② `go-pmtiles convert` 对 mbtiles
  format=mvt 写出的 tile_type 是 UNKNOWN(0)，插件要从瓦片键的扩展名兜底；③ 未知
  内容格式应写 TILETYPE_UNKNOWN 而非默认 MVT。
- 用 osgconv 验证插件时，exe 同目录的旧版 `osgVerseReaderWriter.dll` 会先于 PATH
  被加载（DLL 搜索顺序），改动后必须把新 DLL 复制到 `osg-build\compat_x64\sdk\bin\`
  （exe 所在目录），否则出现"新代码编译了但行为没变"的假象。

### 运行时环境变量

- `OSG_NOTIFY_LEVEL=INFO`（或 DEBUG）才可见 `OSG_INFO` 日志；很多 loader 关键信息
  （如 "Found GLTF extensions"、"EXT_mesh_gpu_instancing: N instances"）都是 INFO 级。
- `OSG_GL_ERROR_CHECKING=ONCE_PER_ATTRIBUTE` 让 GL 错误日志直接指认触发它的 attribute/mode。
- PATH 顺序：`verse-build\bin`（新构建产物）优先于 `osg-build\...\sdk\bin`（旧副本），
  再加 `Dependencies\x64\msvc18\bin` 与 `sdk\bin`；`OSG_LIBRARY_PATH` 指向 sdk\bin 供插件搜索。
- PowerShell 内联命令里 `$` 会被外层 shell 吃掉，复杂逻辑写成 `work\*.ps1` 再执行；
  `-File` 方式下数组参数（`-CmdArgs "a","b"`）只会传进第一个元素——用单个字符串参数、
  脚本内 `-split '\s+'` 拆分，并**在日志里确认参数真的进去了**再下结论。

### 文件占用与编辑假成功

- 残留的 `cl.exe`/`mspdbsrv.exe` 进程会独占源文件或 pdb：编辑工具可能"表面成功"实际
  被缓存回滚。编辑报成功但读回内容没变时，先 `Stop-Process -Name cl,mspdbsrv` 再重试。
- IDE 的 safe-delete shim（`sitecustomize.py`）hook 了 Python 的文件删除 API：**长驻
  Python 子进程**（如 `huggingface_hub` 后台下载、任何大量创建/释放锁文件的工具）在
  filelock 释放删 `.lock` 时可能触发批量删除保护并抛 `TypeError: NoneType is not
  subscriptable` 直接死掉。对策：启动该类进程前单独设置
  `$env:CODEBUDDY_SAFE_DELETE_ENABLED='0'`（仅该子进程禁用，IDE 其他保护不受影响）。

### 验证纪律

- 渲染问题以**日志客观证据**（GL 错误计数、attribute location、实例数）为准，
  截图判读只能作辅助——相机角度/背景差异极易造成误判。
- 修 bug 时先造**对照实验**（如 plain vs instanced 同场景跑日志对比错误计数），
  能把根因从猜测变成实证。
- 验证渲染行为前，先用 `OSG_NOTIFY_LEVEL=INFO` 确认新代码路径真的被执行了
  （如临时一次性 INFO 日志），否则可能在调试一个根本没加载的旧 DLL。

## macOS / iOS 构建实战经验（agent 必读）

以下均来自实际踩坑。macOS 为 GoogleAngle→Metal 的 GLES3 动态构建，iOS 为
实验性 GLES3 静态交叉编译；所有 iOS 专属修复都必须加平台保护，其他平台不受影响。

### bim_reader 子模块的浮点转换（Apple 兼容）

- `helpers/bim_reader` 大量使用 `std::from_chars/std::to_chars`。libc++ 把这两个
  模板的**浮点重载**标注为 macOS 13.3（to_chars）/ 26.0（from_chars）起才可用，
  在旧部署目标下直接编译报错：`'from_chars' is unavailable: introduced in macOS 26.0`。
- 修复：`src/core/DoubleConvert.h` 提供 `bim::detail::parseDouble/formatDouble`，
  在 `__APPLE__` 下回退到 `strtod` + `snprintf("%.*g")`（15→17 位最短可回读表示），
  其他平台仍走 `<charconv>`。**新增浮点转换代码必须使用该头**，整数重载可继续直接
  用 `std::from_chars/to_chars`。改动子模块后注意 `git status` 会显示 dirty。
- OHOS 的 libc++ 完全没有浮点 `std::from_chars` 重载（double 重载被删除），`Setup.bat|sh HARMONY` 会在编译期用 sed 临时给 `parseDouble` 的 `__APPLE__` 加上 `|| defined(__OHOS__)`（`0,/re/` 只改第一处，不影响 `formatDouble`），结束前自动还原。不要手动改子模块源码：那样 `git status` 会显示 dirty，且改动只能随主仓库提交到一个未推送的子模块 commit。
- DWG/DGN/DXF 的代码页转 UTF-8 使用 iconv：Linux glibc 自带、MSVC 走子模块的
  `src/dwg/win32_iconv.h`、Apple 平台需在 `plugins/osgdb_bim/CMakeLists.txt` 中显式
  `TARGET_LINK_LIBRARIES(... iconv)`；否则链接期报
  `Undefined symbols: _iconv / _iconv_open / _iconv_close`。

### 构建模式与目录

- macOS 的 `Setup.sh` 菜单与 Linux 不同：`0` = GoogleAngle GLES3→Metal，
  `1` = iOS GLES3（静态库），`2` = 原生 OpenGL 兼容模式（Apple 已废弃）。
  静默形式：`./Setup.sh GLES3 <angle_sdk>`、`./Setup.sh IOS`。Linux 菜单不变。
- 目录：mac `build/osg_es`（OSG 构建）→ `build/sdk_es`（OSG 安装 + ANGLE dylib），
  `build/verse_es` → 安装到 `build/sdk_es`；iOS `build/osg_ios` → `build/sdk_ios`，
  `build/verse_ios`（9 个静态库，无 install 步骤）。
- **macOS 与 iOS 构建绝不能并行**：两者共用 `../OpenSceneGraph` 源码树，
  Setup.sh 构建前 sed 打补丁、结束后自动 unpatch，并行会互相踩踏。
- SkipOsgBuild 检查器：mac 为 `build/sdk_es/lib/libosgViewer.dylib`，iOS 为
  `build/sdk_ios/lib/libosgViewer.a`；删除该文件可强制重跑 OSG 构建/安装。
  若只删除 `build/verse_*` 与 SDK 目录、保留 `build/osg_es|osg_ios`，OSG 阶段会用
  缓存对象快速完成，适合"从零验证 osgVerse 而不重编 OSG"。

### macOS GLES3（ANGLE）

- `Setup.sh GLES3 <path>` 要求 `<path>/include/GLES3/gl3.h` 存在；OSG 以
  `OSG_WINDOWING_SYSTEM=None` + GLES3 配置构建，ANGLE dylib 被拷入 `build/sdk_es`。
- OSG 的 `cmake_minimum_required 2.8.0` 触发 CMP0042 OLD，安装的 dylib 是裸
  install name（如 `libOpenThreads.21.dylib`），裸名绕过 exe 的 LC_RPATH，运行时报
  `Library not loaded`。修复：mac GLES 的 OSG ExtraOptions 增加
  `-DCMAKE_INSTALL_NAME_DIR=@rpath`；用 `otool -D build/sdk_es/lib/libOpenThreads.21.dylib`
  验证得到 `@rpath/...`。改动后需删除 SkipOsgBuild 检查器强制重链接。
- macOS 没有 `timeout` 命令；`osgVerse_Viewer_SDL` 需要真实窗口/GPU 会话，
  自动验证用 `--agent`（见 "Verifying Rendering Changes"）渲染 N 帧后自行退出。
- 运行验证信号：日志出现 `GL_RENDERER = "ANGLE (Apple, ANGLE Metal Renderer: ...)"`、
  `OpenGL ES 3.0.0 (ANGLE ...)`，且 `invalid enumerant` 等 GL 错误计数不随帧增长；
  `--agent-output` 生成的 PNG 可用于对比。
- 无害噪音：预编译 3rdparty 库的 `ld: warning: ... built for newer 'macOS' version
  (26.0) than being linked (11.0)` 与 CMake 政策告警，不要当错误处理。

### iOS GLES3（静态交叉编译，实验性）

- 前置：完整 Xcode；OSG 写死从 `/Applications/Xcode.app/...` 寻找 iPhoneOS SDK。
  产物为 arm64、minos 15.0 静态库；本机无运行路径，只做编译级验证。
- **必须 `-DOSG_WINDOWING_SYSTEM=IOS`**（字面量 "IOS"，不是 "IPHONE"），否则
  osgViewer 不选任何平台实现，`GraphicsWindowIOS.mm` 不参与编译。
- `OPENGL_INCLUDE_DIR` 必须显式设为 `$IosSdk/System/Library/Frameworks`；留
  NOTFOUND 会让所有模块报 "Found relative path while evaluating include directories"
  （并伴随误导性的 nanoid/Eigen 报错）。verse_ios configure 已加 `|| exit 1` 快速失败。
- CMake 把 iOS 可执行文件视为 MACOSX_BUNDLE，`INSTALL(TARGETS ...)` 缺
  `BUNDLE DESTINATION` 直接报错（`cmake/VerseMacros.cmake` 的 NEW_EXECUTABLE 已加，
  其他平台忽略该项）；iOS 模式同时设 `VERSE_ENABLE_GLFW=OFF`（GL 验证工具仅宿主可用）。
- iOS 没有 EGL（只有 EAGL / OpenGLES.framework）：
  - GLEW_EGL 不能定义（`3rdparty/CMakeLists.txt` 与 `ui/CMakeLists.txt` 仅在非 iOS
    定义），保留 `IMGUI_IMPL_OPENGL_ES3`；
  - `readerwriter` 改用 `GraphicsWindowGLFW_Fallback.cpp`（`glfw3native.h` 依赖
    `EGL/egl.h`），与 OHOS 相同的注册 stub 方案。
- 平台宏惯用法：C/C++ 文件先 `#if defined(__APPLE__)` 再
  `#include <TargetConditionals.h>`，然后用
  `#if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE` 包住 iOS 分支；CMake 侧用
  `IF(APPLE AND CMAKE_SYSTEM_NAME STREQUAL "iOS")`。
- 已入内的 iOS 特判（改动时不要破坏）：
  - `3rdparty/metis/gklib/fs.c`：iOS 沙箱无 `system()`，`gk_mkpath/gk_rmpath`
    直接返回 -1（仅调试 dump 使用）。
  - `readerwriter/UtilitiesEx.cpp`：miniaudio 定义 `MA_NO_COREAUDIO`——AVFoundation
    的 ObjC 头无法在 C++ TU 中解析，且 libhv 的 `hplatform.h` 把 `BOOL` typedef 成
    int，与 ObjC 的 `bool BOOL` 冲突。
  - `ui/ImGui.cpp`：iOS 跳过 `#include <GL/glew.h>`（glew 的 gl*→__glew* 宏重映射
    与 Apple `<OpenGLES/ES3/gl.h>` 原型冲突），也跳过 `glewInit/glewIsSupported`
    （直接链接 OpenGLES.framework）；文件顶部 `GL_GLES_PROTOTYPES 0` 防止重定义。
- 验证：`lipo -info` 确认 arm64；`vtool -show-build <目标文件>` 确认 `platform IOS`、
  `minos 15.0`。

## Resources

- **README.md**: Full project documentation
- **CODE_STYLE.md**: Detailed coding standards
- **TODO_cn.md**: Current TODO table (Chinese). Update notes and completed items live in
  **helpers/docs/todo-history_cn.md**; register new work only in the table, move finished rows there.
- **THIRDPARTY_LICENSES.md**: Third-party license information

## Tiling（OsgbTileCreator / VectorTileCreator / SaveScene3dtiles）调试经验

Tiling 工具链（`readerwriter/OsgbTileCreator.cpp`、`readerwriter/VectorTileCreator.cpp`、
`readerwriter/SaveScene3dtiles.cpp`，测试入口 `tests/paging_lod_example.cpp`）的实战经验：

### 插件 / DLL 加载失败排查法

OSG 报 `DynamicLibrary::failed loading "osgPlugins-3.7.0/osgdb_xxx.dll"` 或
"Could not find plugin" 时，文件其实被 FindFileInPath 找到了，失败发生在
`LoadLibrary`。两步定位根因：

1. P/Invoke `LoadLibrary` 直接加载该 DLL，用 `Marshal.GetLastWin32Error()` 区分：
   `126 ERROR_MOD_NOT_FOUND` = 缺依赖 DLL；`127 ERROR_PROC_NOT_FOUND` = 导入符号缺失。
2. `dumpbin /IMPORTS`（按被依赖 DLL 过滤）对比该 DLL 的 `/EXPORTS`，找出缺失符号。

实际踩过的坑：`osgdb_verse_gltf.dll` 是旧编译产物，导入的 `saveGltf/saveGltf2`
是旧签名（缺尾部 `bool&` 参数），与当前 `osgVerseReaderWriter.dll` 导出不匹配 →
127 错误。**修 lib 接口签名后必须重编所有引用它的插件**；重编后记得把
`verse-build\compat_x64\bin\` 下的 DLL 同步拷贝到
`verse-build\compat_x64\sdk\bin\`（插件还要进 `sdk\bin\osgPlugins-3.7.0\`）。

运行时 PATH 顺序：`verse-build\compat_x64\bin`（新 osgVerse DLL）必须在
`osg-build\compat_x64\sdk\bin`（只有这里有 OSG 核心 `osg202-osg.dll` /
`ot21-OpenThreads.dll`）之前，再接 `Dependencies\x64\msvc18\bin`。

### SaveScene3dtiles 规范性

- picojson `value(double)` 遇 NaN/Inf 抛 `std::overflow_error`（空 `what()`）。
  tileset.json 编码要用 `finiteOr` 守卫；OSGB-content 模式下 tile 无几何时
  box 为默认无效 BoundingBox，必须回退用节点 bound 填充。
- OSGB-content 的 `content.uri` 必须是相对 URI。OSG 的
  `osgDB::makeRelativePath` 不可靠（返回空/绝对路径），用
  `TileUtils::makeRelativeUri`（前缀匹配 + 逐段 `../` 计算）。注意它在
  `TileUtils` 命名空间内，`osgVerse` 侧调用要加限定。
- `Parameters::tileSubdirectories`（默认 true）：倾斜摄影式布局，顶层网格根是
  **唯一**的目录层级——该块的所有 LOD/四叉树瓦片直接放在
  `<outputDir>/<TopGridRoot>/<TileName>.b3dm`，`tileset.json` 在 `outputDir`
  根目录、虚拟根 children 指向各网格根；不要为每个 tile 再套一层子目录。
  `TileUtils::topGridRootName` 同时识别 `_L<depth>` 与 `_LOD<level>` 后缀
  （模型 LOD 链用后者）。高斯多根同样把每个根金字塔整体放到
  `<outputDir>/<GaussianTile_+xxx_+yyy>/`（无 `tiles` 父目录），因为 osgb
  内部 PagedLOD 子元素按裸文件名解析，必须同目录。
  `OSGB_CONTENT` 模式保持 osgb 文件平铺，因为 PagedLOD 子元素按裸文件名解析；
  多根高斯可把每个根金字塔整体移入自己的子目录，内部引用仍有效。
- picojson `serialize()` 会把 URI 里的 `/` 写成 `\/`（引号本身不转义）。
  手工改 tileset.json 时替换模式要用 `"Name\/`，别写成 `\"Name/`。
- b3dm 写出用 `std::ofstream(..., std::ios::binary)`，文本模式会破坏 GLB body。
- 验证：`osgconv file.b3dm.verse_tiles out.osgt`（伪扩展路由）+ 解出
  Geometry/DrawElements 即为通过；osgt 读回 "Unsupported wrapper class
  osgVerse::GaussianGeometry" 是无 wrapper 的已知噪音，不影响数据。

### 切分器稳定性（OsgbTileCreator）

- **悬垂引用**：切割路径里 `va/vb/vc = obj.vertices[tri.i0]` 若是引用，
  切割顶点 `push_back` 使 vector 重分配后立即悬垂 → 大模型上非确定性的堆
  损坏（表现为在某次 `[cut]` 打印之间崩溃、重跑位置漂移）。所有对顶点/法线/
  UV/颜色数组的读取必须用值拷贝（`const osg::Vec3 va = ...`）。
- NaN/Inf 顶点三角形要过滤（会污染 `nth_element` 中位数与 bbox）。

### VectorTileCreator

- `assignPaths` 会给**根节点**也追加 `_L0_{x}_{y}` 后缀，因此
  `getRootTileFileName` 必须用 `root->tilePath` 而不是 `params.rootTileName`，
  否则 SaveScene3dtiles 报 "Root tile not found"。
- 度→米坐标转换后必须重建 `features->bound`，否则切分用旧度空间 bound →
  0 tiles。
- 海量特征（如 440 万 feature 的 SHP）会内存爆炸，用 `--max-features N`
  先采样再切分。

### 顶层 NxM 网格（倾斜摄影式多根金字塔）

三个 creator 共用 `readerwriter/TileTopGrid.h`（`TileTopGridOptions` +
`TileTopGrid`，header-only）。`Parameters::topGrid` 的四种模式：

- `SINGLE`（默认）：单根 `Tile_+000_+000`，与旧行为完全一致；
- `AUTO_COUNT`：按总量自动算 NxM，使每根不超过 `maxItemsPerRoot`
  （nx = ceil(sqrt(N * 宽高比))，ny = ceil(N/nx)）；
- `GEOGRAPHIC`：对齐全局经纬度格网（`floor(min/cell)*cell`），空格网自动跳过；
  矢量 creator 必须在度→米转换**之前**在度空间计算，之后把格网矩形变换到米制；
  非地理数据（bound 不在 ±180/±90）回退 SINGLE 并告警；
- `MANUAL`：用户指定 gridX x gridY。

要点：顶层划分**按质心/位置归属**，不切三角形（每个三角形只属于一个根金字塔，
顶层之间天然无裂缝）；内部四叉树照旧做真实切割。测试 CLI：
`--top-grid auto|geo|manual|single --top-per-root N --top-grid-manual X Y
--geo-cell LON LAT`（manual 尺寸是独立选项 `--top-grid-manual`，别写成
`--top-grid manual 2 2`，那样 2 2 会被当成位置参数）。

调度侧：osgb 各根独立金字塔、无需索引根；`SaveScene3dtiles::run` 有多根重载
（`run(vector<string> roots, dir)`），多根时写虚拟根（box 取并集、无 content，
geometricError = max(子GE)*2）；单根保持原有 tileset 结构不变。测试里的
`save3dtiles` 命令同样支持多根：除最后一个位置参数是输出目录外都是根文件。

### BIM / RVT 单体与属性保留（对象保全模式）

- `OsgbTileCreator` 本来就是**每个源 Geometry 一个 Drawable**，不会跨对象合并；BIM 场景真正丢的是
  属性与元素名：`ElementInfoObject` / `PropertySetObject` 挂在元素 Group 上，几何体本身无名。
- 新参数（`--object-properties` / `--object-snap-tris N` / `--object-snap-size S`）：
  `keepObjectMetadata` 沿父链收集 UserData、最近的语义节点名和 `MetadataJSON` user value，
  写到每个 tile Drawable（名称 + 浅拷贝 UserData + `MetadataJSON`）；
  `maxObjectTrianglesToCut` / `maxObjectExtentToCut` 让小对象整体归入一侧、不被切面切成两块
  （顶层网格也按对象 bbox 中心归属）；粗 LOD 中它们可能因体积太小被整体丢弃（远视不可见）。
- 根/中间瓦片体积：内部节点以前会把整棵子树的几何内联进自己的文件，BIM 有数千个互不相连的
  小壳体，meshopt 无法合并，于是根瓦片会有几百 MB（RF 抽样根 osgb 376MB / b3dm 567MB）。
  现在 `parentTriangleBudget`（CLI `--parent-tris N`，默认 10000，0 关闭预算）让内部节点只写
  一个远视 proxy：按对象三角形数降序保留到预算，再按 StateSet 合并、按份额简化；叶子瓦片的
  粗 LOD 也用同样的“先丢最小对象再简化”策略。实测 F3 单根 osgb 7.0MB→549KB、b3dm
  9.5MB→755KB；RF 抽样根 376MB→607KB、b3dm 567MB→837KB。注意叶子瓦片仍按原始分辨率输出，
  单瓦片过大时应调小 `--tri-per-tile`（并给足 `--max-level`）让它继续细分。
- `ReaderWriterBIM` 读入时默认给每个元素节点挂 `MetadataJSON`（guid/name/category/level/
  typeName/sourceClass/material/sourceId + 全部 property sets；`MetadataJson=0` 可关），
  这样切分工具不需要链接 bim_reader 也能拿到属性。
- 3D Tiles：`--batch-table` 打开 b3dm batch table（`BATCH_LENGTH` + `"user_data": [{}, ...]`，
  每个 Drawable 一条）；`SaverGLTF` 只在 Geometry 有 `BatchId` user value 时写常量 `_BATCHID`
  和 node `extras.batchId`。读取时整块 tile 只保留一份 `osgVerse::BatchTable`（挂在内容根节点的
  UserData 里，Inspector 会隐藏），每个 Geometry/Geode 只存 `BatchId`，随后按 id 把
  `MetadataJSON` / 扁平字段 / `Pset.Property` 物化到各自 UserData；需要惰性补齐时调用
  `osgVerse::resolveBatchMetadata(ownerNode, target)`。`_BATCHID` 支持 1/2/4 字节常量，
  可直接读取第三方工具生成的 b3dm。Description 只写 `name (guid)` 摘要，绝不写整段 BIM JSON；
  `LoadSceneGLTF` 的 scene extras 现在只加到根节点一次（旧代码在循环里按对象重复添加，
  会在 tile 根节点刷出几百条空 Description）。Viewer 的 Object Inspector 会先列 Drawable 级
  UserData 再列节点链，Description 放进带滚动条的只读子窗口并跳过空条目。远视 proxy 的
  batch 条目是 `{}`，现在会打上 `LODProxy` 标记并显示 “far-view LOD proxy” 提示，不再只看到
  一个 BatchId。`_BATCHID` 按 accessor componentType 解码（我们导出的是 **float**，早先按整数
  读取会得到浮点比特位的怪异 BatchId），并兼容 1/2/4 字节整数。
  注意 OSG 的 `IntersectionVisitor` 在 PagedLOD 精化内容未加载时会**回退到内联 proxy**，
  所以 Ctrl+点击很容易选到 `TileLOD` 代理（只有 BatchId）。Inspector 现在用
  `findAllIntersections` 优先选择非 proxy 结果；`OSG_NOTIFY_LEVEL=INFO` 时会打印
  `[Inspector] picked ...` 以及每级节点的 userObjects 数量，便于确认点到的是代理还是真对象。
  另有一个坑：`createTile()` 里**没有 children 的叶子瓦片**曾走 `uri + ".verse_gltf"`，
  被 glTF 插件直接解析，绕过了本插件的 batch table 处理，于是 viewer 里叶子对象只有
  `_BATCHID` 映射出的 `BatchId`；现在 `b3dm` 统一走 `.verse_tiles`，日志会打印
  `b3dm batch table applied to <tile> (...)`，可直接确认每块叶子是否应用了属性表。
- 验证命令：`verify <dir> --no-border-check`（snapping 会让不同 tile 的顶点坐标偶然重合，
  共享顶点启发式会误报 lost>0；实际几何没有裂缝）、`verify-3dtiles <tileset.json>`、
  `b3dm-info <tile.b3dm> --read`。
- 资源量级参考：F1/F2/F3/F4 每个 0.07~1.0M 三角形，切分 ~500MB RSS；金属屋面 RF 有
  48.7M 三角形 / 8.3 万对象，峰值 **~11GB RSS**，全量输出可达数十 GB（注意 `/tmp` 常为
  tmpfs，容易写满导致 "write error"，请输出到磁盘目录）。超大模型可用 `--max-roots N`
  或 `--top-grid manual --top-grid-manual X Y --max-roots 1` 只生成部分区域做抽样/增量。
- 退出崩溃修复：BIM 插件注册的 ObjectWrapper 由 osgDB::Registry 在静态析构时销毁，而插件
  可能已被 OSG 卸载，`~ObjectWrapper` 会跳进已卸载代码（SIGSEGV in `__cxa_finalize`）。
  `ReaderWriterBIM` 与 `osgdb_serializers_bim` 现在会用 `dlopen(RTLD_NODELETE)` /
  `GetModuleHandleEx(PIN)` 把自己钉在进程里，命令行工具不应再以 139 退出。
- 查看切分结果时“看不到模型”的常见原因**不是**坐标轴：RVT 里常有少量元素的放置矩阵缺失，
  几何落在世界原点（F3 有 36 个 `25mm`/`SysPanelFamSym` 之类的小构件在 (0,0,0)），把
  tileset 根包围盒从 ~120m 撑到 ~8km，osgVerse_Viewer 的自动 home 框住整个 8km 盒子，
  建筑只剩几个像素。用 `osgVerse_Viewer --home cx cy cz r` 把视点放到主体上
  （如 F3: `--home 4900 4100 2110 200`）；`--home` 内部同时调用 `setByInverseMatrix`，
  因为流水线 viewer 的 stage camera 不保证响应 home()。`--no-sky` 可去掉天空盒。
  ImGui 报 `[imgui-error] Could not load font file!` 是运行目录的 `../misc/` 缺少
  `LXGWFasmartGothic.otf`（例如从 `build/bin` 启动，而数据装在 `build/sdk`）；现在缺字体时
  会警告并回退默认字体，`globalInitialize` 也会在 `<base>/misc` 不存在时自动改用 `<base>/sdk`。
- 直接读单个 `.b3dm`（`xxx.b3dm.verse_tiles`）时没有 tileset 的 `gltfUpAxis` 上下文，
  gltf 读取器按默认 Y-up 旋转模型（世界坐标变成 (x, -z, y)）；看 3D Tiles 请始终打开
  `tileset.json.verse_tiles`，此时 `UpAxis=1` 传入、保持 Z-up。

### 超大 BIM 场景切分内存爆炸（20200109_test.nwd 案例）

现象：3400 万三角形 / 6080 万顶点 / 18.7 万独立对象的 NWD，用八叉树
`--max-level 12` 切分时内存一路涨到 12GB+ 崩溃（4 层上限也爆）。日志显示
第一层切分的近中值平面（`median≈1e-10`，大量顶点重合）使三角形总量从
3400 万膨胀到 1.42 亿（**4.2×/层**），4 层就是百亿级条目。

两个根因与修复（`OsgbTileCreator.cpp`）：
1. 切割平面把跨面三角形复制到两侧 → BIM 海量小对象场景每层净增数倍。
   修复：`Parameters::autoSnapObjects`（默认 true）；当场景对象数 ≥1 万且
   平均每对象 ≤2000 三角形、且未设置显式 `--object-snap-tris/size` 时，
   全部对象整块归属（按 bbox 中心分侧），不产生切点也不复制三角形。
   另加膨胀保护：若一层切分后三角形总量 > 父节点 1.5×，停止继续细分。
2. 每个内部节点都保留完整 `node.tris`，内存随 深度×场景总量 增长。
   修复：切分完成时即用 `parentTriangleBudget` 预算内的对象构建父节点代理
   `TileNode::proxy`（先按对象三角形数选对象，再构建几何），随后
   `swap` 释放 `node.tris`；`buildTileLods` 内部节点直接用该代理。

验证：朋友原参数（tri-per-tile 10000 / min 500 / max-level 12 / lod 4 / octree /
weld）跑通，7042 瓦片、5.44GB、峰值 8.86GB、约 1.5 小时。
**整对象吸附模式没有跨瓦片切割顶点**，verify 的边界顶点检查会大量误报 lost，
要加 `--no-border-check`（该开关原本就为此场景准备）；引用完整性 verify PASSED。
调试时可用 `--no-auto-snap` 关掉自动吸附复现旧行为。

### 已知限制

- Gaussian creator 的 `--lcc2` 索引只支持单根模式（多根时告警跳过）；
- `verify` / `verify-gaussian` 只校验单个根（多根数据集需逐根调用）；
- 验证命令：`osgVerse_Test_Paging_Lod create / vector / gaussian / verify /
  verify-gaussian / save3dtiles <rootTile...> <outDir> [--origin lon lat h]`，
  完整三数据集流水线脚本在 `TODO\test_tiling_pipeline.ps1`。

## OGC 网络地图服务（osgdb_ogc：WMS / WMTS / OGC API）

`plugins/osgdb_ogc/ReaderWriterOGC.cpp`（目标 `osgdb_verse_ogc`，伪扩展名 `verse_ogc`）在
`osgdb_tms` 的基础上前进了一步：**先读服务元数据，再为每个瓦片生成请求 URL**。osgdb_tms 只
能展开 `{z}/{x}/{y}` 模板，无法表达 WMS 的 BBOX 或 WMTS 的矩阵标识。

### 支持范围与请求方式

| 类型 | 元数据 | 每瓦片请求 |
|------|--------|-----------|
| WMS 1.1.1 / 1.3.0 | GetCapabilities XML | `GetMap` + 逐瓦片 BBOX（1.3.0 地理 CRS 用 lat,lon 轴序，1.1.1 恒为 lon,lat） |
| WMTS 1.0.0 | GetCapabilities XML | KVP `GetTile`，或 RESTful `ResourceURL` 模板（`{TileMatrixSet}/{TileMatrix}/{TileRow}/{TileCol}` + `{Dimension}`） |
| OGC API - Tiles | landing → collections → TileMatrixSets JSON | `/collections/{id}/tiles/{tms}/{z}/{y}/{x}?f=png\|mvt` |
| OGC API - Maps | collection 的 `map` 链接 | `/collections/{id}/map?bbox=…&width=…&height=…` |
| OGC API - Features | collection `itemType=feature` | `items?f=json&limit=N&bbox=…` → 交给 `verse_geojson` 建场景 |

用法（`0-0-0` 是 TMS 兼容的根名）：
```
osgviewer 0-0-0.verse_ogc -O "URL=https://demo.mapserver.org/cgi-bin/wms Service=WMS Layer=bluemarble"
osgviewer 0-0-0.verse_ogc -O "URL=https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/1.0.0/WMTSCapabilities.xml Service=WMTS Layer=BlueMarble_ShadedRelief_Bathymetry"
osgviewer 0-0-0.verse_ogc -O "URL=https://demo.pygeoapi.io/master Service=OGCAPI-Features Layer=lakes UseEarth3D=0"
```
瓦片路径三种形式：`0-0-0`（根：起始矩阵全部瓦片）、`t<级别>-<列>-<行>`（单瓦片）、
`m<级别>-<列>-<行>`（该瓦片的子瓦片组，PagedLOD 子文件名就用它）。

### 关键设计

- **矩阵驱动金字塔**：层级 = 服务声明的 TileMatrix 下标，几何直接由矩阵的
  `TopLeftCorner + ScaleDenominator(0.00028) + TileWidth/MatrixWidth` 算出，不假设 2^z。
  GIBS 的 `EPSG4326` 2km 集（2x1、3x2、5x3…）因此能对齐。子瓦片按父子矩形求交得到
  （`addSubTiles`），比例异常（>32 个）时告警跳过。
- **起始级别启发式**：选“第一个 ≥2x2 且网格与覆盖范围完全吻合”的矩阵。GIBS `EPSG4326`
  的 0..2 级矩阵大于世界范围（144°/72° 瓦片），直接使用会出现黑楔形空洞 + 挤压纹理；
  3 级（10x5，36°）才精确，启发式会自动选它。
- **extent space 约定**（与 `TileCallback` 一致）：X 恒为经度；Y 在
  `setUseWebMercator(true)` 时是“半墨卡托度”（`yMetres = R*radians(2*value)`，±90 对应
  整个墨卡托方形），否则是真实纬度。CRS 只支持 CRS84/EPSG:4326 与 EPSG:3857/900913。
- 影像下载走 `TileCallback::createLayerImage()`（DatabasePager 线程），失败时仍保留几何与
  子树（标记 FAILED），不像 osgdb_tms 那样整块丢弃，避免局部 404 杀掉整棵金字塔。
- 元数据在进程内按选项串缓存（`OgcConfigCache`），6MB 的 GIBS capabilities 只解析一次。

### 测试与坑（2026-12-12 实测）

`tests/ogc_service_example.cpp`（`osgVerse_Test_OGC`）：`--service wms|wmts|wmts-4326|ogcapi|
ogcapi-items|wfs|wcs`，可加 `--dump-only`、`--view`、`--snapshot <png>`、`--options "k=v"`、
`--caps <本地capabilities>`。已通过：demo.mapserver.org（WMS 1.1.1/1.3.0）、
gibs.earthdata.nasa.gov（WMTS 3857 + 4326 非 2^z）、demo.pygeoapi.io（OGC API Tiles→MVT 栅格化、
Features→GeoJSON）。WFS/WCS 仅打印“计划中”提示（见 TODO_cn.md）。

- **OSG_NOTICE 必须用 `std::endl` 结尾**：`ConsoleHandler` 只在流刷新时派发消息，用 `"\n"`
  的消息会**静默丢失**（本插件最初所有提示都看不到，排查耗时）。`OSG_WARN` 同理。
- **rapidxml 用 `doc.parse<0>()`**（在我们自己的 buffer 副本上破坏性解析）。用
  `parse_non_destructive` 时节点名没有结束符，`node->name()` 会一路读进属性区，
  表现为“不支持的根元素”。
- **WMS 1.3.0 的 `<BoundingBox CRS="EPSG:4326">` 是 lat,lon 顺序**（minx 其实是纬度），
  与 1.1.1 的 `LatLonBoundingBox` 相反；`EX_GeographicBoundingBox` 的
  west/east/south/north 才是无歧义的，解析优先级最高。
- **GIBS 4326 的 `ScaleDenominator` 才是权威**（`matrixWidth = ceil(360 / 瓦片跨度)`），
  所以粗层矩阵会“超出”世界范围；按矩阵取瓦片后再把几何裁剪到覆盖范围（否则经度 252°
  会绕回球背面）。
- OGC API 的矢量瓦片集（`rel=…tilesets-vector`）默认 `f=mvt`，由 `verse_mvt` 的
  `readImage` 栅格化；为此在 `readerwriter/MimeTypes.cpp` 增加
  `application/vnd.mapbox-vector-tile → mvt` 映射，web 插件才能按 Content-Type 找到插件。
- 服务端点没有 `GetCapabilities` 关键字时按 `Service=` 拼查询串；`URL` 给的是 landing page
  且未指定 `Service` 时按原样请求并用内容自动识别（JSON → OGC API，XML 根元素 → WMS/WMTS，
  `ExceptionReport` → 直接报服务器异常文本）。

## GeoPackage（osgdb_gpkg）

`plugins/osgdb_gpkg/ReaderWriterGPKG.cpp`（目标 `osgdb_verse_gpkg`，扩展名 `gpkg` + 伪扩展名
`verse_gpkg`，`globalInitialize()` 里注册 `gpkg → verse_gpkg` 别名）。**不重复写绘制代码**：把选中的
要素表转成内存里的 GeoJSON FeatureCollection，交给 `verse_geojson` 建几何（属性列变成 properties）。

```
osgviewer D:/data/sample.gpkg
osgviewer D:/data/sample.gpkg.verse_gpkg -O "Layer=cities Limit=2000 Debug=1"
# 导出中间 GeoJSON 排查（Layer/Limit 之外的所有选项都可这样传）
osgviewer D:/data/sample.gpkg.verse_gpkg -O "Layer=cities DumpJson=D:/tmp/out.json"
```

- 依赖：sqlite3.c 已在 `osgVerseDependency` 里编译，插件只加 `INCLUDE_DIRECTORIES(../../3rdparty)`
  与 `<sqlite3.h>`，**不要**再引入 SQLite amalgamation。
- 表/几何列发现：`gpkg_contents`（`data_type='features'`）→ `gpkg_geometry_columns`；缺失时用
  `PRAGMA table_info` 退化为"第一个 BLOB 列"。`sqlite3_column_type()` 在首次 `step()` 之前恒为 NULL，
  所以不能用它探测列类型。
- 几何 BLOB：`"GP"` + version + flags（bit0 字节序、bit1-3 包络类型、bit4 空几何）+ srs_id +
  可选包络（4/6/6/8 个 double）+ WKB；WKB 类型高位的 Z/M/EWKB-SRID 标志要用 `& 0x0FFFFFFF` 剥掉，
  坐标按需丢弃 Z/M。EPSG:3857 用 `2*atan(exp(y/R)) - pi/2` 转回纬度。
- **坑**：拼 GeoJSON 时几何字符串必须从空串开始（我曾初始化成 `"null"` 再 append，得到
  `"geometry":null{...}`，`verse_geojson` 直接忽略整个集合，表现为"features 解码成功但场景为空"）。
- `verse_geojson` 会把整层要素合并成**一个** geometry：要素数体现在顶点数上；点图层的包围盒只反映
  一个原型顶点（位置放在顶点属性里），所以断言点坐标要看 `DumpJson` 的 JSON，不要看 bound。
- 验证：`python work/verify_gpkg.py`（生成 `work/test_gpkg.gpkg`：points/lines/polygons/3857 四表，
  跑 7 个用例）；`osgVerse_Test_GPKG --file <gpkg> [--layer/--limit/--expect-vertices/--expect-bounds]`；
  设置 `VERSE_GPKG_TEST_FILE` 后再 configure，会把该用例以 `gpkg` 标签注册进 ctest。

## WebGPU（gles-on-webgpu）延迟管线光照排查记录（2026-12-14）
> 2026-12-15 最终更新：青绿棋盘格已定位并修复。根因不是模型/材质/IBL，而是 `gles-on-webgpu`
> 写入 FBO 时在顶点着色器镜像 `gl_Position.y`，导致三角形绕序翻转；管线仍按原 `frontFace`
> 剔除，于是把正面剔除、渲染了模型背面（内表面法线朝内），在 PBR 天空 IBL 下表现为青绿棋盘格。
> 详见本节末尾 **2026-12-15 最终根因与修复**；下面“当前状态与距离”“当前结论”等旧判断已被推翻。


### 背景与目标
- 目标：让 `wasm/wgpu_pbr_demo`（WebGPU/Gles-on-WebGPU 版 Sponza PBR 延迟管线）的光照/阴影效果
  与桌面端 `osgVerse_Viewer --no-sky` 对齐。
- 症状：WebGPU 版本屋顶/庭院等**朝上表面**出现青/绿色的块状“倒映天空”棋盘格（`compare_shot_4` 最明显），
  整体偏暗；桌面端为干净的米色石材。

### 复现/取证环境（headless，可复用）
- 构建（offscreen 取证版）：`source /home/wangrui/Public/emsdk/emsdk_env.sh`；
  `export PATH="$HOME/.nvm/versions/node/v26.0.0/bin:$PATH"`；
  `cd build/wgpu_pbr_offscreen && rm -f out/osgVerse_WebGPUPbr.html out/osgVerse_WebGPUPbr.data && make`
  —— **必须删 `.data`**，shader 是预载进 `.data` 的，否则改 shader 不生效。
- 运行：`python3 wasm/run_webserver.py`（端口 8000，cwd=`build/wgpu_pbr_offscreen/out`）+
  headless Chrome（`--headless=new --enable-unsafe-webgpu --use-angle=vulkan
  --remote-debugging-port=9222 --user-data-dir=/tmp/chrome-cdp-profile`）。
- 抓图：`/tmp/cdp_grab2.mjs`（CDP 读 MEMFS 里的 PNG。`PAGE_URL`/`OUT_DIR`/`FILES`/`WAIT_MS` 环境变量）；
  抓控制台：`/tmp/cdp_console.mjs`（`PAGE_URL`）。输出图默认 `/tmp/<dir>/shot_N.png`。
- 页面 A/B 开关（`webgpu_pbr.cpp`，一个 build 即可切）：`?noao=1` 关 SSAO、`?nopost=1` 关
  bloom/exposure/色调映射、`?noshadow=1` 关级联阴影。注意 **`nopost` 不是“仅直接光”**，它只是关掉
  后处理，得到的是未色调映射的 HDR 近黑图，不能用作“直接光照”探针。

### 已确认结论（重要，避免重复走弯路）
1. `std_gbuffer.vert.glsl` 的 166 行 diff **纯粹是 CRLF→LF 换行符变化**，内容逐字节相同，排除。
2. **G-Buffer 本身正常**：把 offscreen 调试网格指向 G-Buffer 四缓冲、从 shot-4 机位截图，
   albedo（DiffuseMetallic）是正确的米色石材、法线也正常 ⇒ **青绿棋盘格问题出在 Lighting/IBL 阶段，
   不是 G-Buffer 纹理或材质**。
3. 光照主逻辑在 `assets/shaders/deferred/std_pbr_lighting.frag.glsl`：
   `radianceOut`(直接光, 写 `ColorBuffer`) / `ambientDiffuse`(irradiance, 写 `IblAmbientBuffer`) /
   `ambientSpecular`(prefiltered env, 写 `IblSpecularBuffer`)，最终由 ToneMapping stage 合成。
4. **运行时 `StateSet::setDefine()` 改不动 Lighting 这个 WorkStage 的 shader**：已验证
   `pipeline->getStage("Lighting")` 非空、`setDefine("VERSE_DEBUG_TERM","1")` 调用成功，页面控制台
   也打印了 `dbg term=1, lighting stage=0x...`；但把 shader 内该 define 分支改成输出纯红，**截图仍不是红色**
   ⇒ 该运行时 define 没有进入实际编译的 program。想临时改 shading 行为，**直接改 shader 源码 + 删 `.data` 重建**
   最可靠（不要依赖运行时 setDefine）。

### 当前状态与距离
- 演示（`build/wgpu_pbr_wasm`、`wasm/wgpu_pbr_demo`）**可正常运行/可看**，未被我方诊断代码破坏；
  遗留的只是“青绿块状平面”这一光照观感问题。
- **未解决**：根因尚未定论，最强假设是 **`.ibl.rseq` 的 3 通道 (GL_RGB16F / GL_RGB) IBL 纹理在 WebGPU
  下被映射成 `rgba16float`（`wgpu_format_table_autogen.cpp` 里 `R16G16B16_FLOAT → R16G16B16A16_FLOAT`，
  走 `Initialize4ComponentData` 补 alpha=1）**，若 3→4 通道的逐像素重排没正确发生，采样会整体错位，
  正好表现为“块状棋盘格”。次要假设：irradiance（index2，`GL_RGB8`）无 mipmap 却被
  `createTexture2D` 的 `LINEAR_MIPMAP_LINEAR` 采样（`Utilities.cpp:1079`），导致采样未定义。
- 距离：**根因定位约 80%，修复为 0%**。下一步只需做一个可判定的实验即可锁定：
  1. 直接改 shader 源码，删 `.data` 重建，令 `radianceOut`/`ambientDiffuse`/`ambientSpecular` 各自单独输出
     （并分别配纯红/绿/蓝），跑 `shot_4` 看青绿来自哪一项；
  2. 若来自 ambient ⇒ 在 IBL 纹理创建处（`pipeline/PipelineStandard.cpp` 约 1137-1307）把 3 通道 IBL
     图片转成 4 通道（`GL_RGBA16F`/`GL_RGBA`）再上传，或补齐 mipmap，再看是否消除。

### 本文件相关改动（相对 HEAD，均非 TEMP）
- `pipeline/LightModule.cpp`/`.h`：`__EMSCRIPTEN__` 下把光表按 `floatToHalf` 预转半精度上传（WebGPU 后端
  把 `GL_FLOAT` 图像逐字节塞进 RGBA16F，不执行 Load32FTo16F 转换）。
- `wasm/wgpu_pbr_demo/webgpu_pbr.cpp`：新增 `HasPageFlag`/`GetPageQuery` 页面开关，offscreen 抓图逻辑。

### 调试工具（helpers/agent_tools/，跨平台）
headless 抓图 / 抓控制台的常用流程已固化成 Node 脚本。**只依赖 Node ≥ 22**（自带全局 `fetch` /
`WebSocket`，纯内置模块，不调用任何 POSIX 专属命令），因此 **Linux / macOS / Windows 通用**；参数一律
用 `--xxx` 传（bash、PowerShell、cmd 写法一致，避免 `FOO=bar node ...` 这种平台差异）。

- `launch_chrome.mjs`：按平台自动查找 Chrome/Chromium，以 `--headless=new --enable-unsafe-webgpu`
  起一个带 CDP 端口（默认 9222）的**独立**实例；Linux 默认加 `--use-angle=vulkan`（Windows 走 D3D12、
  macOS 走 Metal，即默认后端）；Linux root/容器下自动补 `--no-sandbox`。已在本机验证可复用已开实例。
- `cdp_grab.mjs`：导航页面后把 Emscripten MEMFS 里的文件（如离屏渲染写出的 PNG）拉出来；
  或 `--screenshot out.png` 截页面。
- `cdp_console.mjs`：导航后打印页面 `console` 与浏览器 `log`；`--eval "<expr>"` 可在页面里求值。
- `cdp_client.mjs`：上面几个脚本共用的 CDP 客户端。

典型流程（bash 与 PowerShell 通用；服务用仓库自带的 `wasm/run_webserver.py`，它会加 COOP/COEP 头，
pthreads/SharedArrayBuffer 需要它；**在目标 out 目录下启动，它 serve 当前工作目录**）：

```
# 1) 起本地服务（跨平台，Python3；需在含 .html/.wasm/.data 的目录内启动）
python3 wasm/run_webserver.py                        # Windows: python wasm\run_webserver.py
# 2) 起一个可被 CDP 控制的 headless Chrome（WebGPU）
node helpers/agent_tools/launch_chrome.mjs --port 9222
# 3) 抓离屏构建写出的图（MEMFS）
node helpers/agent_tools/cdp_grab.mjs --url http://127.0.0.1:8000/osgVerse_WebGPUPbr.html \
     --out work/shots --files shot_0.png,shot_4.png --wait 45000
# 4) 看控制台日志 / 在页面里求值
node helpers/agent_tools/cdp_console.mjs --url http://127.0.0.1:8000/osgVerse_WebGPUPbr.html --wait 12000
node helpers/agent_tools/cdp_console.mjs --url http://127.0.0.1:8000/osgVerse_WebGPUPbr.html --eval "Module.FS.readdir('/')"
```

### 通用调试技巧（WebGPU / wasm 离线取证）
1. **shader 改动必须删 `.data` 再重链**：`rm -f out/<x>.html out/<x>.data && make`，否则预载进 `.data`
   的 shader 还是旧的（`wasm` 的 shader 是打包进 `.data` 的）。
2. **延迟管线 WorkStage 的运行时 `StateSet::setDefine()` 改不动它的 shader**（本任务已实测）：
   `getStage("Lighting")` 非空、`setDefine` 调用成功，但编译出的 program 没用上该 define。
   要临时改变 shading 行为，**直接改 shader 源码**最可靠。
3. 判断“某个渲染项对不对”，最省事的办法是把调试用屏幕四边形指向该 stage 的 buffer
   （`pipeline->getStage("X")->getBufferTexture("Y")`，配 `std_common_quad` 铺满屏）再截图；
   **不要**靠后处理开关判断光照项——`?nopost` 会连带关掉色调映射，得到的是未映射的 HDR 近黑图，极易误判。
4. `Runtime.enable` / `Log.enable` 会**回放附加客户端之前**已产生的日志，别把上一轮导航的日志当成本轮新增。
5. 抓图等待时间要覆盖“预热帧数 + 机位×每机位帧数”；离屏构建跑完机位扫描会自动
   `emscripten_cancel_main_loop()`（本例 6 机位共约 48 帧，2048 级联阴影下约 40–60s）。
6. 离屏构建走 EGL pbuffer（`GraphicsWindowWGPU::setOffscreen(true)`），`Page.captureScreenshot`
   抓到的 canvas 往往是空白——要拿渲染结果请走 **MEMFS 读取**（`cdp_grab.mjs --files ...`）。
7. 若 `[log.*]` 里出现 WebGPU adapter/device 请求失败，通常是环境没有可用 GPU/Vulkan（CI、无显卡容器）；
   先解决适配器再谈渲染差异。

### 2026-12-15 Windows 原生复验与根因收敛

#### 已验证的 Windows 构建流程
- 本机是 Windows 原生（非 WSL）。emsdk 在 `D:\Solutions\osgverse\emsdk`，
  gles-on-webgpu 在 `D:\Solutions\osgverse\gles-on-webgpu`，WebGPU SDK 在
  `D:\Solutions\osgverse\gles-on-webgpu\wasm-sdk`。
- em++ 在 MSYS/Git Bash 下会误调用 Windows Store 的 `python` 执行别名，报
  `Python was not found`。构建前必须显式把 emsdk Python 放到 PATH 最前：

```bash
export EMSDK=D:/Solutions/osgverse/emsdk
export EMSDK_NODE=D:/Solutions/osgverse/emsdk/node/24.19.0_64bit/node.exe
export EMSDK_PYTHON=D:/Solutions/osgverse/emsdk/python/3.13.3_64bit/python.exe
export PATH="/d/Solutions/osgverse/emsdk/python/3.13.3_64bit:/d/Solutions/osgverse/emsdk:/d/Solutions/osgverse/emsdk/upstream/emscripten:$PATH"
```

- gles-on-webgpu 的 WASM SDK 用 `emcmake -GNinja` 配置到 `out-wasm`；源码改动后
  `cmake --build out-wasm -j8`，再把 `out-wasm/libangle_wgpu_backend.a` 复制到
  `wasm-sdk/lib/`。配置/构建日志见 `build/gles_wasm_build.log`。
- `Setup.bat WEBGPU <wasm-sdk>` 已端到端跑通（日志 `build/webgpu_setup_final.log`）。
  为让 WEBGPU 分支工作，本轮保留的 `Setup.bat` 修复包括：传 `!ThirdDepOptions!` 给 OSG 的
  Emscripten cmake；临时放开 PNG 插件的 `OSG_CPP_EXCEPTIONS_AVAILABLE` 条件并在收尾恢复；
  显式构建 `osgdb_verse_ktx`、`osgdb_verse_image`；清除 `LC_ALL/LANG` 并修正 delayed expansion。
- `wasm/wgpu_simple_demo/CMakeLists.txt` 和 `wasm/wgpu_pbr_demo/CMakeLists.txt` 都加了
  `-fopenmp=libomp`，否则 standalone demo 链接 osgVerse 静态库时会报
  `__kmpc_serialized_parallel`、`omp_get_max_threads` 未定义。
- `Setup.bat WEBGPU` 只会构建 simple demo；PBR demo 需单独构建，且改 shader 后必须删预载数据：

```bash
rm -f build/wgpu_pbr_wasm/out/osgVerse_WebGPUPbr.data build/wgpu_pbr_wasm/out/osgVerse_WebGPUPbr.html
cmake --build build/wgpu_pbr_wasm -j8
```

- 验证时用 emsdk Node 24，不要用系统 Node（系统 `node` 是 v0.12.2）：

```bash
NODE=D:/Solutions/osgverse/emsdk/node/24.19.0_64bit/node.exe
'$NODE' helpers/agent_tools/launch_chrome.mjs --port 9222 \
  --chrome "C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
cd build/wgpu_pbr_wasm/out
D:/Solutions/osgverse/emsdk/python/3.13.3_64bit/python.exe ../../../wasm/run_webserver.py
```

  `run_webserver.py` 的第一个位置参数会被当作 HTTPS 证书路径，因此普通 HTTP 验证**不要传端口或任何参数**；
  服务固定监听 `127.0.0.1:8000`。`launch_chrome.mjs` 在 Windows 下不会自动找到 Edge，必须显式给 `--chrome`。

- 最终验证结果：simple demo 与 PBR demo 都能渲染（截图 `build/wgpu_shots/simple_final.png`、
  `build/wgpu_shots/pbr_final.png`）。PBR 页初始化日志为 `EGL 1.5 - Google Inc. (WebGPU)`、
  `ANGLE (WebGPU, WebGPU, )`、GLSL 320。

#### 青绿棋盘格的运行时证据（推翻旧假设）
在 gles-on-webgpu 纹理层加临时日志（验证后已全部撤销）得到：
1. `PrefilterBuffer` 的 5 级确实上传：`setImage level=0..4 size=512x256..32x16`，
   `syncState base=512x256 enabled=5 allocated=5 first=0 max=4 generate=0`。
   因此“mip 链没上传、`textureQueryLod≈0`”的旧结论不成立，那次近黑截图不足以证明 LOD。
2. RGB16F→RGBA16F 的 3→4 通道重排正确：输入前 6 字节 `BF 2C 1C 2D 89 2D` 输出为
   `BF 2C 1C 2D 89 2D 00 3C`，alpha 写成 half-float 1.0。
3. 1024×1024 材质纹理的 `enabled=11 allocated=11`，材质贴图并非缺少 mipmap。
4. 深度纹理采样镜像曾只把深度写 `.r`，而 osgVerse PCF 读 `.z`；实验性改成 `.rgb` 后画面不变，
   该改动已撤销，说明它不是当前棋盘格的来源。

隔离实验（均临时改 shader 并在验证后撤销）：
- 旁路级联阴影、接触阴影、SSAO 和后处理后，原始 `prefilteredColor` 与原始 `irradiance`
  仍带同样条纹；因此它不是阴影或后处理产物。
- 对同一张 IBL 纹理用固定 UV `(0.5, 0.5)` 采样，画面完全均匀；纹理采样路径本身正常。
- 把解码后的 `eyeNormal*0.5+0.5` 直接输出，庭院区域出现密集彩虹棋盘；把 G-Buffer 里的
  八面体 `.rg`、甚至未经矩阵变换的 `osg_Normal.xy` 输出，也都有相同高频结构。
  法线贴图的 `.rg` 是平坦的 `(0.5,0.5)`，旁路法线贴图也不改变图案。
- `assets/models/Sponza/Sponza.gltf` 的 primitive 101 有 11890 个顶点、837 种不同法线：
  庭院/水面网格本身就带高频顶点法线。
- 试过把 IBL 粗糙度下限抬到 0.4，并对 NormalBuffer 做 4 邻域空间滤波，图案仅略微减弱、未消除；
  这些无效缓解已从工作树撤销。

**当时的错误结论（已被 2026-12-15 最终定位推翻）**：曾把青绿棋盘格归因于 Sponza 庭院/水面
高频几何法线在天空 IBL 下的镜面反射，并认为应改模型/材质。实际是背面剔除绕序错误导致的
模型背面渲染：看到的“反向/高频法线”是屋面板底面和墙体内表面，不是模型本身的问题；
模型、材质、IBL 均无需修改。

#### 2026-12-15 追加：更换 IBL 与 gles-on-webgpu 状态
- 按建议把 demo 临时切到 `sunset.png` + `sunset.ibl.rseq`（同步改 `webgpu_pbr.cpp` 和
  `wasm/wgpu_pbr_demo/CMakeLists.txt` 的预载项，删 `.data/.html` 后重建）。截图
  `build/wgpu_shots/pbr_sunset.png` 明显更亮、更暖，说明 `sunset.ibl.rseq` 已实际加载；但庭院水面的
  棋盘状反射仍然存在。随后已把默认资源恢复为 `barcelona.hdr` / `barcelona.ibl.rseq`。
- 另试过把 IBL 方向改为从深度重建的几何法线（`dFdx/dFdy(eyePosition)`），棋盘仍存在；该实验已撤销。
- 纹理上传、mipmap 和 RGB16F→RGBA16F 重排均已用运行时日志证实正常；诊断期的纹理/缓冲临时日志
  已全部撤销。`gles-on-webgpu` 现在只保留最终的 `frontFace` 绕序修复（见下），另多出未跟踪的
  构建产物目录 `wasm-sdk/`。

#### 2026-12-15 最终根因与修复：FBO Y 镜像导致正反面剔除翻转

**现象与定位过程**
- 桌面 GL3 core 与 WebGPU 用同一相机、同一 Sponza.osgb 和同一诊断 shader：
  `std_gbuffer.vert.glsl` 把 `normalize(osg_Normal)*0.5+0.5` 写入 `texCoord0`，G-Buffer 写
  NormalBuffer，Lighting 原样输出。桌面原始法线为：前墙青绿 `(0,177,177)`、屋顶绿 `(167,250,182)`；
  修复前 WebGPU 为前墙粉红 `(243,177,177)`、屋顶洋红 `(182,19,182)`，且 `G/B` 与桌面一致，
  只有法线的轴向符号相反。
- 单独用常量 `texCoord0=(0.2,0.4,0.6)` 测试，桌面与 WebGPU 输出像素级一致 ⇒ G-Buffer/
  NormalBuffer/光照/色调映射/显示链路本身相同，差异只在顶点法线属性读取的值。
- 浏览器侧通过 CDP 拦截确认：传给 `device.createShaderModule` 的 WGSL 正确
  （`@location(1) _uosg_Normal: vec3<f32>`），`createRenderPipeline` 的顶点布局正确
  （slot1 stride=12 float32x3 offset=0），`setVertexBuffer(1, buf, 38100)` 正确；从 GPU 缓冲
  `copyBufferToBuffer` 读回偏移 38100 的字节等于 Sponza glTF 法线（如 `-0.6519,0.0427,0.7571`），
  大网格 p101 屋面缓冲法线统计也与 glTF 完全一致（`+Y=3878/-Y=2280`）。因此**不是顶点数据、
  顶点布局、偏移或 buffering 问题**。
- 将浏览器侧 `createRenderPipeline` 中 `cullMode !== 'none'` 的 `primitive.frontFace` 翻转后，
  WebGPU 诊断画面立刻与桌面一致 ⇒ 修复前 WebGPU 实际绘制的是**模型背面**：Sponza 屋面板/墙体是
  有厚度的双层几何，正面被剔除后看到的是内表面（法线朝内），所以原始法线看起来“整体反向”。

**根因**
- `gles-on-webgpu/src/libANGLE/renderer/wgpu/ContextWgpu.cpp` 的
  `handleDirtyDriverUniforms()` 中，`flipXY.w` 在“FBO (`flipY()==false`) + 默认
  `LowerLeft` clip origin”时为 `-1`，WGSL 顶点着色器会执行
  `gl_Position.y *= flipXY.w`，把 FBO 渲染内容上下镜像以匹配 GL 纹理坐标原点。
- 这个镜像会同时**翻转三角形绕序**。但 `RenderPipelineDesc::createPipeline()` 仍直接使用
  `gl_wgpu::GetFrontFace(glState.frontFace)`（GL 默认 `CCW`）作为 WebGPU `primitive.frontFace`，
  没有补偿镜像；于是 `GL_CULL_FACE ON + GL_BACK`（`LoadSceneGLTF` 对非 double-sided 材质开启）
  实际剔除了 GL 正面、保留背面。桌面 GL 渲染到 FBO 没有该镜像，因此两边画面不同。
- 之前怀疑的 IBL 通道重排、mipmap、材质法线贴图、阴影、法线缓冲都不是原因；模型/材质无需修改。

**修复（仅改 `D:/Solutions/osgverse/gles-on-webgpu`）**
- `src/libANGLE/renderer/wgpu/wgpu_pipeline_state.h`：在 `PackedPrimitiveState` 中用原本空闲的
  `pad0` 位新增 `flipFrontFace : 1`；增加 `RenderPipelineDesc::setFlipFrontFace(bool)` 声明。
- `src/libANGLE/renderer/wgpu/wgpu_pipeline_state.cpp`：实现 `setFlipFrontFace()`（变化时返回
  true，使管线缓存键/当前管线失效）；`createPipeline()` 中若 `flipFrontFace` 为真，则把
  `pipelineDesc.primitive.frontFace` 在 `CCW/CW` 间互换。
- `src/libANGLE/renderer/wgpu/ContextWgpu.cpp`：
  - `DIRTY_BIT_DRAW_FRAMEBUFFER_BINDING` 分支：按
    `framebufferWgpu->flipY() != (glState.getClipOrigin() == gl::ClipOrigin::LowerLeft)`
    计算顶点着色器是否镜像 Y，并调用 `setFlipFrontFace()`，变化时 `invalidateCurrentRenderPipeline()`。
  - `DIRTY_BIT_CLIP_CONTROL` 分支同样重算该位（clip origin 改变也会影响是否镜像）。
  - `ContextWgpu.cpp` 是 `cmake/angle.cmake` 生成到 `out-wasm/patched_sources` 的受补丁文件；
    本次改动位于未被现有补丁匹配的区域，重新执行 `emcmake cmake -S . -B out-wasm -GNinja` 后
    已自动进入 patched_sources；修改后必须重新 configure，再 `cmake --build out-wasm -j8`，
    并把 `out-wasm/libangle_wgpu_backend.a` 复制到 `wasm-sdk/lib/`。
  - 验证：重新链接 `build/wgpu_pbr_wasm` 后，原始法线诊断页面在干净浏览器（无任何 CDP 注入）
    输出与桌面一致：前墙 `(0,177,177)/(0,182,182)`、屋顶绿 `(167,250,182)`；
    恢复干净着色器重建后，WebGPU PBR 截图 `build/wgpu_shots/web_clean_final.png` 青绿棋盘格消失，
    墙面/屋顶恢复正常石材外观；simple demo 重新链接后截图
    `build/wgpu_shots/simple_frontface_final.png` 也正常。页面日志仍为 `EGL 1.5 - Google Inc. (WebGPU)`、
    `ANGLE (WebGPU, WebGPU, )`；旧的 `invalid enumerant` 警告是既有噪声。
  - 未运行 gles-on-webgpu 原生单测（本机为 Windows 原生，无该仓库的 Linux 原生测试环境）。

#### 2026-12-21 追加：近距阴影“跑偏”的根因与修复

**现象**：`wasm/wgpu_pbr_demo` 默认总览视角阴影正常；把相机推进 Sponza 内部、贴近墙面时，
阴影看起来“跑偏/滑动”，像投影没对齐接收面。

**定位过程（全部在 offscreen 抓图 + A/B 开关下完成）**
1. **排除接收面平面偏置**：`base` vs `?noplanebias`（令 `shadowPlaneBiasClamp=0`）像素差极小
   （mean 0.057–0.539）⇒ 跑偏与平面偏置无关。
2. **排除 `zNearTotal` 假设**：`_retainLightPos` 默认 false 且 demo 从不调用，原代码本就不对
   `zNearTotal` 收窄，不存在“近距拟合参考点丢失”的问题。
3. **确认近距阴影确实强烈存在**：`?noshadow` A/B 显示近距机位（shot_6/7/8）阴影贡献
   mean=5.87/16.22/16.50，不是“没有阴影”。
4. **关键证据**：`base` vs `?bigbias` 的差异放大图里，shot_6 **出现斜向条纹（shadow acne）**，
   shot_7/8 只在阴影边缘微移 ⇒ “跑偏”实为掠射面自阴影的斜条纹。
5. **逐项 A/B（全部 shot_6）**：
   - `base` vs 仅 `shadowPlaneFixedBias=2e-3`：mean=0.481 ⇒ 固定偏置几乎无效；
   - `base` vs 仅 `shadowSlopeScale=2.0`：mean=3.260 ⇒ **斜条纹被清除**；
   - `shadowPlaneBiasClamp=1e6`（解除 clamp，让平面偏置的 slope 项起作用）：mean=3.287，效果与
     slope-scale 一致，进一步佐证瓶颈在“slope 边距”，而非固定边距。
   放大图确认：**固定偏置无法消除斜条纹，slope-scale 偏置（或解除 clamp）才能消除**。

**根因**
- WebGPU 路径把阴影深度写进 **RGBA16F 颜色通道**（见 `std_shadow_cast.frag.glsl`），半精度在
  `|z|≈1` 处的量化步长约 **4.9e-4**，与桌面默认平面固定偏置 `5e-4` 同量级，却远粗于桌面路径真正
  比较的那张深度缓冲。
- 级联拟合出的光空间深度范围达 2400–3900 世界单位，使
  `texelDepthDelta = 2*texelSize/depthRange`（`ShadowModule.cpp` 的 `biasScales[i]`）极小；接收面
  平面偏置被 `shadowPlaneBiasClamp * texelDepthDelta` 限制，其 slope 项不足以提供边距。
- 于是**掠射光的表面**（法线与光接近垂直）在一到两个量化步长内自阴影，呈斜向条纹。默认远视角下
  条纹为亚像素、不可见；贴近/进入场景后掠射面铺满屏幕，条纹读起来就是“阴影在表面上滑动”。

**修复（`wasm/wgpu_pbr_demo/webgpu_pbr.cpp`，仅此一处）**
- 新增 `spp.shadowSlopeScale = 2.0f;`（保留 `shadowPlaneFixedBias = 5.0e-4f;`）。
  slope-scale 只在掠射面按 `tan(入射角)` 补足边距，正好覆盖量化误差又不造成大面积 peter-panning。
- `pipeline/ShadowModule.cpp` **无需改动**（已核对与基线 `99de004a` 逐字节一致）。
- 验证：删 `.data` 重建 pipeline + demo 后，总览机位（shot_0）与贴近掠射墙机位（shot_3）均干净无条纹。

**要点（备忘）**：把偏置存成“以阴影贴图 texel 为单位”的设计（fixed/slope/normal-offset 都是 texel 的
倍数，注释见 `assets/shaders/shadowing.module.glsl`）对 float 深度缓冲成立；**一旦深度落到半精度颜色
通道，必须靠 slope-scale 边距补偿量化误差，单纯抬高 fixed bias 无效**（fixed bias 只在整幅图上平移，
而 acne 出现在掠射面，属于 slope 项缺失）。这与 `project_memory.md` 里“WebGPU 阴影需把
`shadowPlaneFixedBias` 抬到 ~2e-3 以消除 acne”的旧结论不同：实测最有效的是 `shadowSlopeScale`。


## game_tidewater 在 Linux/GCC 下的编译修复（2026-12-16）

新加入的 `applications/game_tidewater` 在 Windows/MSVC 下正常，但在 Linux/GCC 下编译/链接报错。
根因共 7 处，均为平台差异，逐一修复（不改动 Windows 行为）：

1. `gl_debug.cpp` 是 Win32 专用（`windows.h` + `wglGetProcAddress`），调用点本就包在 `#ifdef _WIN32`。
   → `CMakeLists.txt` 中改为 `IF(WIN32)` 才加入 `EXECUTABLE_FILES`。
2. `audio.inc`：`namespace tw_audio` 整体在 `#ifdef _WIN32` 内，非 Windows 无任何符号，而
   `TW_AUDIO_EVENTS_API` 恒定义、调用点未加保护 → 在文件末尾补 `#else` 分支，提供全部入口的
   `inline` 空实现（init/update/shutdown/setMasterVolume/masterVolume/setMuted/isMuted/toggleMute/
   playEvent(Pan)/setLoopGain/footstep/setUnderwater/setNight/setSurface/setBoat/setWhale/setReef/
   setPierLap/setAmbientLoop/setFrame）。
3. `window.inc`：非 Win32 桩分支缺少 `twWindow::init`（Windows 分支靠定义先于 `main()` 可见）→
   在桩里补 `bool init(osgViewer::GraphicsWindow*, int, int, bool) { return false; }`。
4. `tunables.inc`：`apply()`（在 `#ifdef _WIN32` 块之外）调用 `syncResSel()` 和 `g_panelBuilt`，
   二者只定义在 Windows 面板块内 → 在 `#else` 桩分支补空实现 `syncResSel()` 与 `g_panelBuilt`。
5. `gen/tw_gen_veg.h`：`allowed(..., const AllowedOpts& o = AllowedOpts())` —— 嵌套类 `AllowedOpts`
   的默认成员初始化器被要求在**外层类完成前**求值，GCC 报
   “default member initializer ... required before the end of its enclosing class”。所有调用点都显式
   传参，直接去掉默认实参即可（保留 NSDMI 本身）。
6. `gen/tw_gen_village.h`：`Tint( { 0.95, 0.92, 0.88 } )` 在 GCC 下与
   `Tint(double,double,double)` / `Tint(const std::array<double,3>&)` 产生歧义 → 改为
   `Tint( 0.95, 0.92, 0.88 )`。
7. `whale.inc`：`static const int Brain::HN = 2048;` 被 `std::min(...)` 以引用 odr-use，GCC 需要类外
   定义（MSVC 容忍）→ 改为 `static constexpr int HN = 2048;`（C++17 隐式 inline，无需类外定义）。
   game_tidewater 仅在 `VERSE_SUPPORT_CPP17` 下构建，constexpr 安全。

验证：`cmake -S . -B build && cmake --build build --target osgVerse_Game_TideWater -j4`
→ `[100%] Built target osgVerse_Game_TideWater`，产物 `build/bin/osgVerse_Game_TideWaterd`。

## 抑制 fscanf 的 `-Wunused-result` 警告（2026-12-16）

现象：Linux 下构建报出大量
`warning: ignoring return value of 'int fscanf(FILE*, const char*, ...)' declared with attribute 'warn_unused_result'`。

根因：Ubuntu 的 GCC（如 14.3.0）通过内置 specs 默认注入 `-D_FORTIFY_SOURCE=3`（`gcc -dumpspecs` 可见），
glibc 据此把 `fscanf`/`fread` 等经 `__REDIRECT` 指向带 `__wur`（`__attribute_warn_unused_result__`）的变体；
再叠加顶层 `CMAKE_C_FLAGS` 的 `-Wall`（`-Wunused-result` 由 `-Wall` 打开），于是仓库内大量第三方 C 源码
（metis/gklib、libhv、box3d、pmp、filters 等）的“忽略返回值”调用全部告警。仓库自身忽略 `fscanf` 返回值的
裸调用极少，绝大多数来自 vendored 3rdparty。

处理：不改第三方源码，在顶层 `CMakeLists.txt` 的非 Windows 分支给 C 与 CXX 追加 `-Wno-unused-result`，
仅关闭这一类告警。

验证：`gcc -Wall -O2 -D_FORTIFY_SOURCE=3 -Wno-unused-result -c t.c` 无告警；去掉该 flag 则复现告警。
（flag 需重新 configure 才生效：`cmake -S . -B build`。）

## game_tidewater 的 GLES 兼容（2026-12-16）

现象：`./Setup.sh GLES3 <gl_lib_dir>`（BuildMode=2，OpenGL ES）下构建报
`error: 'glGetTexImage' was not declared in this scope`。

根因：GLES 不提供桌面 GL 的 `glGetTexImage`，而 demo 有 4 处未加保护地使用它：
`breakers.inc:734`（TW_BRKLOG2 调试读回）、`shore_sim.inc:252`（TW_SHORESIMLOG 调试读回）、
`water_query.inc:631`（GPU 验收探针 TW_WQLOG 读回）、`post_process.inc:739`（曝光表 1x1 读回）。

处理：保留 demo（不从 GLES 构建排除），用 `OSG_GLES1/2/3_AVAILABLE` 宏做预处理保护——
- 两处纯调试读回（breakers / shore_sim）整体 `#if ... #else (void)renderInfo; #endif` 编译掉；
- water_query 的 GPU 探针读回在 GLES 下不执行（该探针仅用于验收对比，游戏逻辑走 CPU 的
  `sample()`，不受影响）；
- post_process 的曝光表读回在 GLES 下不执行（此回调里 glReadPixels 会读到默认帧缓冲而非嵌套
  FBO，无等价替代），自动曝光在 GLES 上退化为固定目标值。

验证：`cmake --build build/verse_es --target osgVerse_Game_TideWater -j4` 及整包
`cmake --build build/verse_es -j4` 均通过，无 glGetTexImage 相关报错。

## 让 Tidewater / Valdrada 在 Linux/macOS 下也能自动下载资源（2026-12-16）

现象：两个 demo 在非 Windows 下提示 `Automatic asset download is only implemented on Windows.`。

根因：两个 Python 脚本本身是跨平台的，但 C++ 侧 `twRunAssetDownloader()` / `valdradaRunDownloader()`
整体被 `#ifdef _WIN32` 包住，且进程启动用 Windows 专用的 `_spawnvp`（Windows 的 `py -3` 兜底
也只适用于 Windows）；另外 `*ExecutableDir()` 在非 Windows 下固定返回 "."。

处理（`applications/game_tidewater/tidewater_main.cpp`、`applications/valdrada/valdrada_main.cpp`）：
- `*ExecutableDir()`：Linux 用 `readlink("/proc/self/exe")`，macOS 用 `_NSGetExecutablePath`+`realpath`。
- 新增 `*SpawnAndWait()`：Windows 维持 `_spawnvp`；POSIX 用 `posix_spawnp` + `waitpid`，
  返回子进程退出码，解释器不存在时置 `missing=true` 以尝试下一个候选。
- 下载函数去掉 `_WIN32` 门禁；POSIX 解释器顺序为 `python3, python`，`py -3` 仍只留在 Windows 分支。

验证：`cmake --build build --target osgVerse_Game_TideWater osgVerse_Valdrada -j4` 通过；
用 `TW_PYTHON=/bin/echo` / `VALDRADA_PYTHON=/bin/echo` 冒烟可看到脚本路径解析与子进程启动成功；
真实运行 `osgVerse_Valdradad` 可见 `[valdrada-assets]` 开始从 Hugging Face 下载（timeout 中止属预期）。

## 资源下载共通化与 CTL1 格式剥离（2026-12-16）

1) 资源下载共通代码：`ProcessAuxiliary`（`readerwriter/Utilities.h/.cpp`）新增
`executableDir()`、`isFileNonEmpty()`、`runProcess()`、`runPythonScript()`；
`tidewater_main.cpp` 与 `valdrada_main.cpp` 删除各自的 `*ExecutableDir` / `*FileNonEmpty` /
`*SpawnAndWait` 与 Python 候选循环，改为调用上述接口；Python 脚本定位和各 app 的提示语保留在应用侧。

2) CTL1 格式剥离到 `applications/valdrada/ctl1/`：
- `readerwriter/Ctl1Shader.*`、`Ctl1RoadGraph.*`、`Ctl1BuildingFilter.*`、`Ctl1GroundFilter.*`
  与 `plugins/osgdb_terrain/Ctl1Tile.*` 整体 `git mv` 到 `applications/valdrada/ctl1/`，
  去掉 `OSGVERSE_RW_EXPORT`（不再作为共享库导出）并改本地 include。
- 新增 `ctl1/ReaderWriterCtl1.h/.cpp`（进程内 osgDB ReaderWriter，支持 `ctl1`/`bin`/`verse_ctl1`），
  在 `valdrada_main.cpp` 中 `osgDB::Registry::instance()->addReaderWriter()` 注册；
  PagedLOD stub 路径由 `.verse_terrain` 改为 `.verse_ctl1`。
- `plugins/osgdb_terrain/ReaderWriterTerrain.cpp` 移除 CTL1 扩展与分支，插件只保留
  quantized-mesh / terrarium；`pipeline/Utilities.cpp` 删除 `ctl1`/`bin` 扩展别名，
  `readerwriter/TileCallback.cpp` 删除对应 handler 扩展映射；相关 CMakeLists 同步调整。
- 文档路径引用同步更新（`helpers/docs/valdrada-porting.md`、`valdrada-data.md`）。

验证：`cmake -S . -B build && cmake --build build --target osgVerseReaderWriter osgdb_verse_terrain osgVerse_Valdrada osgVerse_Game_TideWater -j4` 全部通过；
`/bin/echo` 冒烟两个 demo 的资源下载启动路径正常。

## osgdb_bim 增补 SketchUp SKP / DWG 写出与选项（2026-12-16）

背景：`helpers/bim_reader` 子模块更新到 `0a5958d`（新增 SketchUp SKP VFF 2021+ 读写），
插件侧同步接入：
- `plugins/osgdb_bim/CMakeLists.txt` 的 `BIM_READER_SOURCES` 新增 `src/skp/*.cpp`
  （否则 `Reader.cpp`/`Writer.cpp` 对 `readSkp*/writeSkp` 的引用会链接失败）。
- `ReaderWriterBIM.cpp`：新增 `skp` 扩展（读/写）并在 `acceptsExtension` 中放行；写出目标扩展到
  `dwg`（pre-R13 AC1009）与 `skp`（VFF）；`FeatureCollection` 写出也支持 `dwg`；
  新增读选项 `MeshAngularDeflection`、`MeshInParallel`，写选项 `WriteMaterials`、
  `IncludeGeometrylessProxies`、`Schema`（`applyWriteOptions()` 统一处理 NoProperties 与这些选项）；
  className 注释同步。
- `pipeline/Utilities.cpp` 增加 `skp → verse_bim` 扩展别名；`tests/paging_lod_example.cpp`
  的 bimExtensions 补 `frag`/`skp`。
- `plugins/osgdb_bim/DATA_CONVERSION.md` 更新能力表、选项表、写出说明与限制（SKP 仅 VFF 2021+、
  DWG 写出仅 AC1009、NWD 单位声明已解码）。

验证：`cmake --build build --target osgdb_verse_bim osgdb_serializers_bim -j4` 通过。

## 修复 Game_Tidewater 启动在 debris 之后卡死（2026-12-16）

现象：启动日志打印到 `[Tidewater] debris: ...` 后程序 100% CPU 卡死，不进入 viewer 也不退出。
原因：`applications/game_tidewater/gen/tw_gen_reef.h` 的 `ReefGen::placeReefMeadow()` 中
`const Zone zones[1] = { ... };` 只有 1 个元素，但循环写成 `for (int zi = 0; zi < 2; ++zi)`。
越界读取的 `zones[1]` 在 Linux 栈上是随机值（`x1/z1` 巨大），导致双层 `for (double z/x ...)`
成为事实上的死循环；Windows 栈恰好读到 0/小值，所以未暴露。
修复：循环上限改为 `sizeof(zones) / sizeof(zones[0])`（仅遍历实际 zone 数）。
验证：重建并安装 `osgVerse_Game_TideWater` 后运行，日志出现 `reef generated from code` /
`boat generated from code`，继续进入 `scene assembly` / `Root children` / viewer 帧循环。

## 修复纹理共享误合并与 --taa 强制启用（2026-12-18）

1) `ResourceManager::shareTexture()` 快速路径问题：`getTextureName()` 在图片无 `fileName` 时
回退使用 `texture->getName()`，而 glTF 的 `constructOcclusionRoughnessMetallic()` 生成的 ORM
纹理全部名为 `OcclusionRoughnessMetallic_` 且图片无文件名，导致所有相同尺寸/格式的 ORM 纹理
被合并成第一个（粗糙度/金属度/遮蔽错误，表现为杂乱斑点；normal 贴图因 URI 文件名唯一未受影响）。
修复：`getTextureName()` 只返回真实 `image->getFileName()`，没有源文件名时走完整内容 hash。
验证：`osgVerse_Test_Resource_Manager` 全部 70 项通过；读取 `Sponza.gltf` 后 ORM 纹理从 1 个恢复为
20 个不同内容纹理（24 个材质按真实 roughness 图内容去重）。

2) `--taa` 强制启用：删除 `setupStandardPipeline()` 中按 `performanceTier() < 2` 自动关闭 TAA 的
逻辑（TAA 默认关闭，显式 `--taa` 表示用户接受性能损失）；同时天空盒移除条件补上
`Pipeline::getStage("DeferredSky") != NULL`，使关闭 jitter 时 TAA 的 deferred sky 路径也能正确替换
前向天空盒。验证：GTX 1070（score 68, tier 1）下 `--taa` 日志不再出现关闭提示，出现
`Sky box is rendered in deferred pass when TAA is enabled.`，画面与默认相比明显变化（deferred sky
生效，整体略暗）。

3) 追加排查 `Sponza.gltf` 与 `Sponza.osgb` 近景（房檐）凹凸差异：两者 103 个几何体的
normal/tangent 顶点数据完全一致（192496 顶点 maxDiff=0），法线贴图也没有被错误共享
（24 个 normal 纹理中仅 2 组共 6 张源图本就像素完全相同，按内容 hash 合并）。差异来自
`Sponza.osgb` 由 `TextureOptimizer` + `UseBASISU=1` 生成，法线贴图经 BasisU 转成了
DXT1/BC1（`GL_COMPRESSED_RGB_S3TC_DXT1_EXT`，11 级 mip），而 gltf 加载的是原始 JPEG
（RGB8）。实测同一张法线图 DXT1 解码相对原件法线角度误差 mean=4.44°、p95=11.5°、
p99=18.5°、max=78.9°（30% 像素 >5°），近景高光下会表现为凹凸细节不同。

## WebGPU（gles-on-webgpu）重新构建与控制台验证（2026-12-18）

- 重新配置并构建 `gles-on-webgpu/out-wasm-pthread`（`GLES_ON_WEBGPU_WASM_PTHREAD=ON`），
  重新打包 `out-wasm-pthread/angle-wasm-sdk`；随后重建 `build/verse_wasm_webgpu`
  库目标、`build/wgpu_pbr_wasm` 与 `build/wgpu_simple_wasm` 均成功。
- Linux 下 Chrome 159 必须用真实 GPU 才能验证 canvas swap-chain/WebGPU 行为：headless 或
  默认沙箱会落到 SwiftShader/EGL 初始化失败，页面在首帧后反复
  `Aborted(Unexpected failure in GPUShaderModule.getCompilationInfo())`。可用参数：
  `--ozone-platform=x11 --no-sandbox --disable-gpu-sandbox --enable-unsafe-webgpu
  --enable-features=Vulkan --use-angle=vulkan`（此时 adapter 为 NVIDIA Pascal）。
- 验证结果：PBR demo 页面连续运行 30s（1500 帧提交）控制台 **未再出现**
  `Destroyed texture used in a submit`；只剩 `rgba8unorm` canvas 格式提示、WGSL 非一致控制流
  警告和堆扩容提示。Simple demo 页面同样未出现该错误。

## WebGPU 后续修复（2026-12-18 第二轮）

- **屏幕尺寸 0x0**：`pipeline/Utilities.cpp` 的 `obtainScreenResolution()` 增加 `__EMSCRIPTEN__`
  分支，先用 `emscripten_get_canvas_element_size("#canvas")`，失败再用
  `emscripten_get_screen_size()`；实测页面日志从 `Get screen size 0 x 0` 变为 `800 x 600`。
- **Canvas 格式警告**：`gles-on-webgpu` 的 `WindowSurfaceWgpu::initializeImpl()` 优先使用
  surface 首选的 RGBA8/BGRA8 unorm 格式（浏览器/Dawn 的 preferred format），Dawn 的
  `WebGPU canvas configured with a different format...` 警告消失，避免额外拷贝。
- **浏览器控制台复查**（真实 GPU Chrome，非 headless）：`Destroyed texture`、空文件名
  `Error reading file :`、屏幕尺寸 0x0、canvas 格式警告均不再出现；剩余仅为 WGSL
  `textureSample` 非一致控制流编译警告与单光源下不生效的 TBO/light clustering 回退提示
  （`GL_MAX_TEXTURE_BUFFER_SIZE = 0`，见 `gles-on-webgpu/TODO_DEFERRED_PIPELINE.md`）。
- **P2 性能项（gles-on-webgpu）已完成**：非压缩纹理上传改走 `queueWriteTexture`（不再每次
  更新创建 staging buffer）；深度镜像 pass 改为仅对绑定过 sampler 的深度纹理执行，首次采样
  在 draw 打开 render pass 前刷新，后续随深度写入更新。
- 重建流程：`out-wasm-pthread` 重新 configure + build，复制根目录 `*.a` 到
  `out-wasm-pthread/angle-wasm-sdk/lib/`；重建 `build/verse_wasm_webgpu` 的
  `osgVersePipeline` 与 `build/wgpu_pbr_wasm`（删 `.data/.html`）。

## Unity 场景读取插件（osgdb_unity，2026-12-18）

- 新增纯 C++ 插件 `plugins/osgdb_unity`（目标 `osgdb_verse_unity`，伪扩展名 `verse_unity`，
  扩展别名 `unitypackage`/`unity`/`prefab` 在 `pipeline/Utilities.cpp::globalInitialize` 注册），
  用于读取 `.unitypackage`（内置 gzip + tar 解析，zlib 解压）或解压后的 Unity 工程目录
  （`loadProject` 扫描 `Assets/**/*.meta` 构建 GUID 目录）。
- 文件：
  - `UnityYaml.h/.cpp`：Unity 受限 YAML 子集解析（多文档 `--- !u!<classID> &<fileID>`、
    flow map/seq、块标量、`.meta` 的 importer/mainObjectFileID/名称表）。
  - `UnityArchive.h/.cpp`：`AssetStore` 统一封装 package 与工程文件，支持 GUID/路径/路径后缀匹配。
  - `UnitySceneLoader.h/.cpp`：场景构建；坐标转换 `B = scale(-1,1,1) * rotate(Y_AXIS, Z_AXIS)`，
    局部矩阵 `Binv * (scale*rotate*translate) * B`；支持 GameObject/Transform、静态 MeshFilter/MeshRenderer/
    SkinnedMeshRenderer、内置 primitive（Cube/Sphere/Cylinder/Plane 等）、Prefab/PrefabInstance +
    `m_Modifications` 覆盖（名称/激活/TRS/材质）、Unity Standard/PBR 材质槽位（0 Diffuse/1 Normal/
    2 Specular/3 ORM/5 Emissive）、TextureImporter wrap/filter meta、Light（LightDrawable）与
    Camera 元数据（user value `unity_camera_fov/near/far/enabled`）。
  - 模型资源（fbx/glb/gltf）复用 `osgVerse::loadFbx2/loadGltf2`，不依赖外部 `unitypackage_util`/`FBX2glTF`。
  - `ReaderWriterUnity.cpp` options：`UnityScene`/`UnityPrefab`/`UnityAsset`/`Asset`（资产路径、后缀或 GUID）、
    `UnityRoot`/`ProjectRoot`（工程根目录）、`Debug=1`。
- 回归测试：`tests/misc/unity_plugin_test.cpp`（`osgVerse_Test_Unity_Plugin`，labels `smoke;io`），
  用合成 PNG + tar.gz `.unitypackage` 与工程目录夹具验证层级、坐标转换、内置网格、材质纹理槽位、
  TextureImporter meta、Prefab 修改、灯光/相机与插件 options；当前 76 项检查通过。
- 修复：`UnityYaml` 的 `BlockParser` 在序列最后一项（`hasFirst` 且 `_index == lines.size()`）时会跳过解析，
  导致文档末尾的组件/材质颜色列表项丢失；循环条件改为 `while (first || _index < _lines.size())`。
- 首版限制：动画、骨骼蒙皮、特效、Timeline、复杂 Shader 语义、嵌套 Prefab 深层覆盖尚未实现；
  SkinnedMeshRenderer 按静态网格加载；Camera 只写入元数据不创建 OSG Camera。
- 真实资源验证（`LowPolyAnimatedDinosaurs.unitypackage`，295 个资产、3 个场景、24 个 FBX）：
  - 首次加载暴露两个真实包兼容问题并已修复并加入回归夹具：
    1) 导出器在 `<guid>/pathname` 末尾附带 `\n00` 等首行后杂字符，现按 Unity 语义只取首个
       `\n`/`\r`/`\0` 之前的内容作为路径（`UnityArchive.cpp`）；
    2) Unity 会把过长的 flow map/seq 引用折行（如
       `m_CorrespondingSourceObject: {fileID: ..., guid: ...,\n  type: 3}`），`BlockParser`
       现会收集未闭合的 `{...}`/`[...]` 续行后再解析，否则 stripped Transform 的
       `m_PrefabInstance` 和 PrefabInstance 的 `target` 会丢失（`UnityYaml.cpp`）。
  - 结果：默认自动选择 `01 - Dinosaurs.unity` 正常加载（774 transforms、23 geometries、15 materials、
    21 textures）；`02 - Dino World.unity`（392 transforms/33 geometries）与
    `03 - Dino TestScene.unity`（975 transforms/41 geometries）均正常；`T-Rex.prefab`（87 transforms/
    1 geometry/1 material/7 textures）与 `palm.prefab` 可直接按 `UnityAsset` 加载。
  - 场景 02/03 中禁用物体 `Sphere` 引用了包外材质 `c9075647...`，仅输出
    `material asset not found` 警告并回退默认材质；FBX 内嵌的旧机器绝对路径贴图无法读取会输出
    `LoaderFBX Failed to load texture image`，但最终贴图由 Unity 材质 `_MainTex` 正确覆盖。
  - 使用安装版 viewer 的 agent 模式验证渲染（`build/sdk/bin/osgVerse_Viewer ... --agent --agent-frames 40`,
    `OSG_LIBRARY_PATH` 指向 `build/verse_def/bin` 以加载新插件）成功出图；截图见
    `/tmp/unity_dino2_0000.png`（非黑，约 6.9 万种颜色）。
  - 回归测试现已覆盖 pathname 尾随 `\n00` 与折行 flow map，`osgVerse_Test_Unity_Plugin` 76 项通过。

## Nanite 阶段 0/1：数据层重构 + 无 Compute 回退路径（2026-12-18）

- 新增 `modeling/NaniteGeometry.h/.cpp`（纳入 `osgVerseModeling`）：将 `nanite_test.cpp` 中的
  meshoptimizer `clusterlod` DAG 构建迁移到数据层；提供 view-driven cut、按 level cut、
  按物体空间误差的固定 cut（含 `makeFixedCutErrors`：按三角形缩减量挑选切分层级，避免
  靠近全分辨率的冗余层），以及 `buildCutMesh`（按 cluster 复制顶点，保留 clusterId/level
  供调试图着色）。
- 新增 `pipeline/NaniteRenderer.h/.cpp`（纳入 `osgVersePipeline`）：实现阶段 1 无 compute
  的 `NaniteFallbackRenderer`。启动时预生成多级固定 cut 的索引网格；每帧 CPU 按相机距离与
  像素误差预算给每个实例选择 cut level，写入每级实例矩阵 uniform（最多 64 实例，使用
  `instanceMatrices[]` + `gl_InstanceID` 的 core shader 实例化）；单实例走普通 MVP 路径。
  支持 `--instances N`、`--levels N`、`--level N`、`--error px`、`--color cluster|depth|white`。
- 新增着色器 `assets/shaders/nanite/fallback.vert.glsl` / `fallback.frag.glsl`（简单 core
  光照 + 顶点色/实例矩阵）；`ShaderFiles` 目录同步已包含该子目录。
- 改造 `tests/misc/nanite_test.cpp`：默认走新的 fallback 渲染；保留 `--mode viewcut`
  （旧的 CPU 逐帧精确 cut，改用数据层）与 `--mode clusters`（cluster 包围球调试），保留
  `--color`/`--wireframe`/`--unlit`/`--max-tris`/`--interval` 等参数；另加 `--frames`/
  `--screenshot` 便于自动化验证。修复相机设置：改用显式透视相机 + TrackballManipulator
  显式 home 位置，避免旧的 `alignCameraToBox` 正交姿态被 manipulator 自动 home 覆盖导致
  几何被深度裁剪。
- 修复 `plugins/osgdb_mesh/ReaderWriterMesh.cpp` 纹理加载：MTL 中 Windows 反斜杠路径
  （如 `textures\xxx.png`）在 Linux/macOS 下无法解析；现统一归一化 `\` 为 `/`，去除引号
  与前导 `./`，按绝对路径/相对 OBJ 目录/当前目录依次查找，并对空纹理指针不再绑定到材质。
  用带 `map_Kd textures\color.png` 的合成 OBJ 及真实 San_Miguel 低模/高模验证无
  `failed to load texture` 日志。
- 验证：`osgVerse_Test_Nanite` 在 DamagedHelmet 与 San_Miguel 低模（544 万三角形）/
  高模（977 万三角形，`san-miguel.obj.verse_mesh`）上运行正常；高模启动约 45s（DAG
  15.7s），默认 5 级固定 cut 为 9.77M / 4.85M / 1.21M / 296k / 78k 三角形，2px 误差下
  只回退绘制 level 3（约 30 万三角形）并成功截图。

## Nanite 空间分块实例（2026-12-18）

- `modeling/NaniteGeometry.h/.cpp` 新增 `NaniteChunkStrategy`（`NANITE_CHUNK_NONE` /
  `NANITE_CHUNK_GRID` / `NANITE_CHUNK_OCTREE`）与 `NaniteBuildOptions`（`maxTriangles`、
  `chunkStrategy`、`gridResolution`、`targetChunkTriangles`、`octreeMaxDepth`、`verbose`），
  策略由调用方通过 options 切换。
- 新增 `NaniteGeometry::buildChunks(vertices, indices, options)`：将模型按空间切成多个
  独立 `NaniteGeometry`（各自拥有完整 cluster DAG，保留世界空间坐标）。GRID 按 bbox 长宽比
  自适应每轴分辨率（`gridResolution<=0` 时按 `targetChunkTriangles` 推导），按三角形质心
  归入单元并丢弃空格；OCTREE 在包围盒最长轴用 `std::nth_element` 按中位数二分，直到三角形
  数不超过目标（默认 131072）或达到 `octreeMaxDepth`（默认 8）。
- 新增 `NaniteGeometry::makeFixedCutErrors(vector<const NaniteGeometry*>, numLevels)`：
  汇总所有 chunk 的 group error 候选并通过事件 sweep 统计各阈值 cut 三角形数，使所有 chunk
  共享同一套固定 cut 误差阈值（每级至少缩减 25% 三角形）；原单实例方法转发到多 chunk 版本。
- `pipeline/NaniteRenderer.h/.cpp` 改为按 chunk 持有 DAG/包围盒/固定级网格；每帧用
  `osg::Polytope`（由 `update()` 传入的 `viewProjection` 变换）做 chunk 级球体视锥剔除，
  并按各自包围球半径独立选择 cut level；`Options` 新增 `frustumCulling`，`Stats` 新增
  `activeChunks/totalChunks`，不同 chunk 选级不一致时 `Stats::level = -1`。支持
  `std::vector<osg::ref_ptr<NaniteGeometry>>` 构造。
- `tests/misc/nanite_test.cpp` 新增 `--chunk none|grid|octree`、`--grid N`、`--chunk-tris N`、
  `--octree-depth N`、`--no-frustum-cull`，HUD 显示 `activeChunks/totalChunks` 及
  `level X` / `mixed levels`。
- 验证：DamagedHelmet（15452 三角形，`--levels 4 --frames 3`）下 `--chunk grid --grid 4`
  得到 62 chunks（0.016s）、`--chunk octree --chunk-tris 2000` 得到 8 chunks（0.019s），
  均可正常渲染出图，与 `--chunk none` 结果视觉一致。

## Nanite P2：GPU-driven 剔除与合批（2026-12-18）

- `pipeline/NaniteRenderer.h` 的 `NaniteFallbackRenderer::Options` 新增 `gpuDriven`
  （默认 false，保持原有 CPU 回退路径为默认）；`tests/misc/nanite_test.cpp` 暴露
  `--renderer cpu|gpu` 与 `--gpu`，并在 GPU 模式下请求 GL 4.3 上下文。GPU 路径需要
  compute shader、SSBO 与 multi-draw indirect，GL 4.3 以下绘制体只警告不绘制。
- GPU 路径在 `initialize()` 中把每个固定 cut level 的所有 chunk 合并为一份交错顶点/索引
  缓冲（顶点布局 pos3/normal3/uv2/color4，chunk 索引保持局部并用命令 `baseVertex` 偏移），
  同时记录 level-major 的每 chunk-level `(firstIndex,indexCount,baseVertex,clusterCount)`、
  chunk 包围球与实例平移偏移，上传为 SSBO；每个 chunk/level 只存一份几何，draw call 从
  “每 chunk × level 一个 Geode”降为每 (instance, level) 一次 `glMultiDrawElementsIndirect`。
- 新增 `assets/shaders/nanite/gpu_cull.comp.glsl`：按 (chunk, instance, level) 每项一个
  invocation，从当前渲染相机矩阵提取 Gribb-Hartmann 视锥平面做包围球剔除、按与 CPU 相同的
  屏幕误差预算选级，并直接写 `DrawElementsIndirectCommand`（不可见/非选中级写 count=0），
  同时用原子操作累计每级 item/triangle/cluster 数与每 chunk 可见标记。相机矩阵/eye/
  projScale/znear/viewport 高度在 `NaniteGpuDrawable::drawImplementation()` 中直接读取
  `osg::State`（与当前渲染相机严格同步，不受 `update()` 帧序影响），`update()` 在 GPU 模式
  只同步 `pixelError/fixedLevel/frustumCulling` 等实时选项。
- 新增 `assets/shaders/nanite/gpu.vert.glsl` / `gpu.frag.glsl`：属性 `layout(location)`
  固定绑定，顶点着色器用状态矩阵与每实例矩阵变换，片元着色与原有 fallback 双面 headlight
  一致；原始 GL 资源（program/VAO/SSBO/indirect buffer）在首次 draw 时懒创建，绘制后
  解除 SSBO/indirect 绑定并重置 OSG 缓存的 program/VAO 状态，避免污染后续 OSG 节点。
- GPU 路径每帧通过 `glGetBufferSubData` 读回很小的统计 SSBO（`3*levels + chunks` 个 uint）
  填充 `Stats`，以便测试与 HUD 显示真实的 GPU 剔除结果；当前会触发驱动性能提示
  （ShaderStorageBuffer 读回），后续可改为可选/异步读回。
- `tests/misc/nanite_test.cpp` 设置 `SingleThreaded` 查看器线程模型，
  保证首帧 draw 的 GPU 统计在随后的 `refresh()` 中同步可见；HUD 额外标注 `[GPU]/[CPU]`，
  GPU 模式跳过首次预渲染的 `refresh(true)`。
- 验证：DamagedHelmet 上 GPU 与 CPU 的统计与画面一致（默认 62/62 chunks、level 0、
  162 clusters、15452 triangles；`--level 1`、`--error 100` 选级、octree 8 chunks 以及
  `--instances 4` 的 248 instances / 61808 triangles 均逐项一致，截图像素差异仅位于 HUD
  文本区域）；San_Miguel 低模（544 万三角形，`--chunk grid --grid 2 --levels 4`）
  成功以 2 chunks 渲染，GPU 统计 level 3、1799 clusters、169027 triangles，截图非空。

## Nanite P2 收尾优化（2026-12-18）

- **异步/可选统计读回**：`NaniteGpuDrawable` 为每个 context 维护 3 个 stats SSBO 槽位
  与 `GLsync` fence；compute/draw 后发 fence，下一帧用 `glClientWaitSync(...,0)` 轮询
  已完成的槽位并用 `glMapBufferRange` 读取，不再每帧同步 `glGetBufferSubData` 阻塞管线。
  新增 `Options::gpuStats`（默认 true）与测试参数 `--no-gpu-stats` 关闭读回；关闭时不发
  fence/map，HUD 仅显示总 chunk 数与 draw calls。NVIDIA 驱动在启用读回时仍会输出 map
  SSBO 的 performance 提示（非阻塞），关闭读回可完全消除该提示。
- **按 GL context 管理资源**：`NaniteGpuDrawable` 将 program/VAO/VBO/IBO/SSBO/fence 封装
  在 `ContextResources` 中，按 `State::getContextID()` 存入 map；实现
  `releaseGLObjects()` 按 context 删除 fence/program/buffer/VAO。`GpuData` 中合并后的
  主机端顶点/索引缓冲保留（不再上传后立即释放），从而同一 drawable 可被多个 GL context
  重复初始化。
- **GPU 不可用时自动回退 CPU**：drawable 初始化失败（GL 缺少 compute/SSBO/multi-draw
  函数或着色器加载/编译失败）时设置 `GpuData::failed`；`update()` 检测到失败后移除 GPU
  geode、清空 GPU 主机缓冲，并懒加载 `fallback.vert/frag`、调用抽出的
  `buildCpuGeometry()` 构建 CPU 几何，随后继续走原有 CPU 剔除/选级路径；`isGpuDriven()`
  随之为 false。通过临时移除 `gpu_cull.comp.glsl` 验证：首帧空白后自动切换为
  `[CPU]` 统计并正常渲染（62 draws / 15452 triangles）。`loadCpuProgram()` /
  `buildCpuGeometry()` 同时被 CPU 模式初始化复用，shader 路径统一用
  `joinNaniteShaderPath()` 拼接。
- **draw call 统计**：`Stats::drawCalls` 记录实际提交的绘制调用数——CPU 路径为活跃
  chunk-level Geode 数（实例化仍算 1 次），GPU 路径为非空 level 数 × 实例数；HUD/日志
  一并显示。
- **基准测试**：`tests/misc/nanite_test.cpp` 新增 `--benchmark`（输出 firstFrame /
  steadyAvg / avg / total / setup）与 `--gl-version`（默认 4.3，用于测试回退）；统计打印
  为每个模式只输出一次，GPU 异步统计在后续帧发布后才打印；新增 `--no-gpu-stats`。
- 基准（关闭垂直同步 `__GL_SYNC_TO_VBLANK=0`）：
  - DamagedHelmet `--chunk grid --grid 8`（280 chunks、2 fixed cuts）：CPU steadyAvg
    0.831ms / 280 draws，GPU `--no-gpu-stats` 0.564ms / 2 draws；`--grid 4`（62 chunks）
    CPU 0.707ms / 62 draws vs GPU 0.626ms / 3 draws。
  - San_Miguel 低模（544 万三角形，`--chunk grid --grid 2 --levels 4`，2 chunks）：
    CPU steadyAvg 0.445ms / 2 draws vs GPU 0.839ms / 4 draws（低 chunk 数下 compute+barrier
    固定开销大于收益）；setup 约 26.7s vs 27.1s。GPU 首帧 467ms（一次性上传全部 fixed-cut
    level 的合并缓冲），CPU 首帧约 21ms（OSG 只按需上传当前可见 level 的 VBO），后续可为
    GPU 路径增加分帧/懒上传优化。

## Nanite：GLES/WebGL 与兼容模式回退原因（2026-12-18）

- 新增编译期开关 `VERSE_NANITE_GPU_SUPPORTED`（`OSG_GLES2_AVAILABLE`/`OSG_GLES3_AVAILABLE`
  或 `VERSE_EMBEDDED_GLES2/GLES3` 时为 0）：GLES/WebGL 构建中 `initialize()` 直接跳过
  GPU 数据构建并走 CPU 路径，记录 `_fallbackReason = "requires desktop OpenGL 4.3+
  (GLES/WebGL build)"`；`NaniteRenderer.cpp` 已用 `build/verse_es` 的编译命令验证
  可在 GLES3 构建下编译通过。外置 GLES 构建原本通过 `NOT VERSE_USE_EXTERNAL_GLES`
  排除了 `osgVerse_Test_Nanite` target。
- 新增 `NaniteFallbackRenderer::getFallbackReason()`：GPU 请求未能使用时返回原因，CPU
  路径正常时不设置。失败原因在 drawable 初始化中写入 `GpuData::failureReason`：
  `"OpenGL 4.3+ not available"`（缺少 compute/SSBO/multi-draw 函数）、
  `"GPU shaders not found"`、`"GPU shader compile/link failed"`；`update()` 回退 CPU 时
  复制到 `_fallbackReason` 并输出 WARN。HUD / 日志的 fallback 行现在会带原因，例如：
  `Nanite fallback [CPU] [GPU shaders not found] (3 fixed cuts, ...)`。
- 新增静态辅助 `NaniteFallbackRenderer::requestGpuContext(version = "4.3")`（与 NIS 一致）：
  在创建窗口前调用；桌面 GL3 构建设置 `setGLContextVersion`，GL2-only（compatibility）
  构建额外设置 `setGLContextProfileMask(0x00000002)` 以保留兼容 profile，同时仍可获得
  OpenGL 4.x compute/SSBO；GLES/WebGL 构建为空操作。`nanite_test.cpp` 的
  `--renderer gpu` 改用它，并仅在桌面构建中请求上下文。
- 验证：`build/sdk/bin`（`verse_def` compat 构建）在 `--renderer gpu` 下获得 OpenGL
  4.6 compatibility 上下文并成功走 `[GPU]`（62 chunks、3 draws）；模拟缺失 GPU shader
  时日志输出 `GPU-driven path unavailable (GPU shaders not found)`，HUD 行为
  `[CPU] [GPU shaders not found]` 并正常渲染 62 draws。
- `tests/misc/nanite_test.cpp` 默认渲染器改为 GPU（`--renderer gpu` 默认；`--renderer cpu`
  或 `--cpu` 强制 CPU，`--gpu` 兼容保留）；GPU 初始化失败时自动回退 CPU 并在 fallback
  行显示原因。验证：core 构建默认 GL 4.3.0 走 `[GPU]` 3 draws；compat 构建默认 GL 4.6.0
  compatibility 走 `[GPU]` 3 draws；`--cpu` 走 `[CPU]` 62 draws；缺失 GPU shader 时显示
  `[CPU] [GPU shaders not found]` 并正常渲染。

## 修复 Drawer2D（ThorVG）文本缩放与包围盒偏差（2026-12-18）

- 背景：`Drawer2D` 从 Blend2D 切到 ThorVG 后，文本按 `textSize` 绘制时出现偏大、顶部被画布裁切的问题。
- 根因 1（字号单位）：ThorVG 的 `Text::size()` 按 96 DPI 的 point 解释（`FontLoader::DPI = 96/72`），
  直接传像素字号会放大 4/3；现统一在 `setupText()` 中换算 `size * 72/96`，与 Blend2D 的像素 em 语义一致。
- 根因 2（包围盒约定）：旧 Blend2D 的 `getUtf8TextBoundingBox` 返回
  `(左bearing, descent(正值), 宽度, lineGap + size)`，而 ThorVG 版返回了 `y - ascent + descent`
  且高度叠加了 tight glyph height + size，调用方按 `bbox[1] / 2` 定位基线时会把文本推到画布外。
  现恢复旧约定：`getUtf8TextBoundingBox` 返回 `(x, |descent|, w, lineGap + size)`，
  `getTextBoundingBox` 返回 `(x, 0, w + ascent, lineGap + size)`；`drawText/drawUtf8Text` 仍以 pos 为基线，
  通过 `translate(pos.x, pos.y - ascent)` 对齐 ThorVG 的 top-left 原点。
- 验证：用 `assets/misc/LXGWFasmartGothic.ttf` 按调用方算法（`canvasW = maxWidth + size`,
  `canvasH = size*1.5 + size*1.1*(lines-1)`, `x=(W-width)/2-bbox[0]`, `y=size+bbox[1]/2`）绘制
  `Hello World` / `Ag` / `你好世界` / 多行文本，修改前像素包围盒顶边为 y=0（被裁切），修改后全部落在画布内且水平居中。

## WebGPU 版 Earth / Gaussian 示例与 wasm/shared（2026-12-23）

- 新增独立 WebGPU 示例 `wasm/wgpu_earth_demo`（目标 `osgVerse_WebGPUEarth`）与
  `wasm/wgpu_gaussian_demo`（`osgVerse_WebGPUGaussian`），场景搭建与 WebGL 版共用 `wasm/shared`：
  - `EarthScene.h`（WMTS 地球 + 预载 OSGB TileData、500m 偏移、`LocalEarthManipulator`、径向 up 的
    home 视角、`EarthProjectionMatrixCallback`）
  - `GaussianScene.h`（`3dgs_parrot.splat` TEX2D 路径、`GaussianSortCallback` 等）
  - `DemoCommon.h`（状态/帧计数上报）、`WgpuInput.h`（canvas 输入转发）、`OffscreenDump.h`
    （pbuffer 回读/ASCII 图/PNG）、`wgpu_demo_common.cmake`（ANGLE/OSG/osgVerse 静态库链接顺序）、
    `wgpu_shell.html.in`（不调用 `canvas.getContext()` 的 shell）
- `wasm/earth_demo/earth_viewer.cpp`、`wasm/gaussian_demo/gaussian_viewer.cpp` 重构为仅保留 SDL 主循环，
  场景构建调用 shared 实现。
- `assets/shaders/gaussian_splatting.vert.glsl`：TEX2D 顶点着色器在 `VERSE_GLES3` 下改用
  `textureLod(t, uv, 0.0)`，避免 WGSL 禁止 vertex 阶段带导数 `textureSample`。
- WebGPU 示例补 `-sASYNCIFY_IMPORTS=["emscripten_sleep_using_raf"]`（与 WebGL WASM 一致，远程 fetch
  等待所需）与 `USE_OSGPLUGIN(png)`（离屏截图写出 PNG）。
- 修补 gles-on-webgpu（外部仓库，重新打包进 `out-wasm-pthread/angle-wasm-sdk/lib`）：
  - `cmake/angle.cmake` 新增 `wgpu_pipeline_state.h` 补丁：`PackedVertexAttribute.format` 位宽
    5 → 6（`pad1 : 2`）。原 5 位会截断 `WGPUVertexFormat_Uint32 (0x20)` 等整数顶点格式为
    Undefined，`createRenderPipeline` 报 attribute `format` undefined（3DGS `osg_UserIndex`）。
  - `cmake/angle.cmake` 的 wasm 设备特性补丁追加请求可选 `float32-filterable`（适配器支持时），
    使 RGBA32F 属性纹理可按 GLES `sampler2D`（Float）绑定；否则报
    `supported sample types (UnfilterableFloat) ... expected (Float)`（3DGS TEX2D 属性纹理）。
- 验证（Linux + NVIDIA GPU Chrome）：
  - `wgpu_earth_offscreen`（pbuffer 回读）：120 帧无 WebGPU 错误，`earth_60/120.png` 默认视角可见中央
    OSGB 与周边地球。
  - `wgpu_gaussian_offscreen`：60 帧，`gaussian_20/60.png` 中鹦鹉约 1.2 万非清屏像素
    （bbox 344,68–483,298），无错误。
  - 非离屏 `osgVerse_WebGPUEarth.html` / `osgVerse_WebGPUGaussian.html` 在真实 GPU Chrome 首帧正常提交、
    无 WebGPU 错误；headless SwiftShader 下 3DGS 单帧极慢，只用于离屏回读验证。
  - 回归：WebGL 版 `osgVerse_GaussianWASM.html`（840 帧、`Parrot loaded`）与
    `osgVerse_EarthWASM.html`（240 帧、`Earth globe and OSGB tiles loaded`）正常；
    `wgpu_simple_demo` / `wgpu_pbr_demo` 重链后仍可用。
- `Setup.sh` / `Setup.bat` 的 WEBGPU 模式现在构建 `wgpu_simple_demo`、`wgpu_earth_demo`、
  `wgpu_gaussian_demo`，并额外构建 `osgdb_verse_tiles/ogc/web/3dgs` 插件。

## 体积云重建：移植 cloud-lab 的种子化云体与光照缓存（2026-12-23）

- 参考工程：`/home/wangrui/Public/Misc/Rendering/cloud-lab`。其做法：
  - 每种云型在 CPU 用带种子的椭球配方（`forms.mjs`）splat 出 112×80×112 的粗 SDF scaffold；
  - GPU 把 `structure()`（按 kind 区分的侵蚀/域扭曲/卷云纤维/荚状波/乳状囊/超单胞/云海等）
    烘焙为 160×112×160 的 RG8 密度场与 96×72×96 的 RGBA8 光照缓存（太阳方向光深、
    openSky、邻域散射质量、下半球可见度）；
  - 相机 pass 再采样 `cells` 3D 噪声做平流（shear/lift/swirl）、边界侵蚀、多阶散射相位+
    环境/反弹填充、近场雾、空中太阳可视度光柱，并用时间累积/诊断通道与胶片曲线收尾。
- osgVerse 实现（不新增库/目标，全部并入 `osgVersePipeline`）：
  - 新增 `pipeline/CloudFormBaker.{h,cpp}`：C++ 移植 `noise.mjs` 的 96³ cells 噪声、
    8 种云型 + Stratus 配方、`volume.glsl` 的 `structure()`、场烘焙（含 CPU mip 链）与
    光照缓存烘焙（含 CPU mip 链），多线程并行（Wasm 无 pthread 时退化为单线程）。
  - `pipeline/VolumetricCloud.{h,cpp}`：
    - `CloudLayerSettings` 新增 `Lenticular/Mammatus/Supercell/SeaOfClouds` 类型（保留原 0~4 序号）
      以及 `formation/seed/formDensity/formExtinction/formErosion/scattering/haze/rays/windTime/
      flow(x=shear,y=lift,z=swirl)/formationCenter/formationScale/formationTiling` 参数；
    - 形成模式：`ensureFormation()` 按 key 懒烘焙/复用，纹理原地 `setImage` 保持 StateSet 绑定；
      场/光照纹理用 `osg::Image::setMipmapLevels` 打包 CPU mip（避免 core profile 下 OSG
      `Texture3D` 的 `GL_GENERATE_MIPMAP_SGIS` 触发 GL_INVALID_ENUM）；世界坐标 Z-up 与
      cloud-lab Y-up 在着色器内做轴交换；`formationTiling>1` 用 XZ 镜像重复铺满“云海”，
      blanket 类型（Stratus/Stratocumulus/SeaOfClouds）按 cloud-lab 方式在 ±70km 内镜像无限延展。
    - 大气结合：保留原 `planet mode`/天气层路径与 Earth LUT 接口；新增
      `cloud_formation_atmosphere.frag.glsl`，形成模式同样可用 `setAtmosphereIntegration()` 做
      大气消光雾化。`_planetMode` 下自动回退到天气层路径（球壳模式）。
  - 新增着色器：`assets/shaders/nature/cloud_formation.module.glsl`、
    `cloud_formation.frag.glsl`、`cloud_formation_atmosphere.frag.glsl`（`textureLod` 对 mip 有效，
    GLES3 下声明 `precision highp sampler3D`）。
  - `tests/cloud_rendering_example.cpp`：默认启用形成模式；`--cloud-type 0..9`、`--cloud-seed`、
    `--cloud-erosion`、`--cloud-form-density`、`--cloud-extinction`、`--cloud-tiling`、
    `--cloud-scatter/--cloud-haze/--cloud-rays/--cloud-wind/--cloud-flow`、`--cloud-center`、
    `--cloud-legacy`；按键 `1..9` 切换 9 种云型并按 cloud-lab 的 `focus/distance/pitch/fov` 复位视角，
    `[ ]` 调侵蚀、`- =` 调密度、`, .` 调散射、`; '` 调雾；`--cloud-debug 1/2` 可看云缓冲 RGB/alpha。
  - `wrappers/pipeline/VolumetricCloud.cpp` 补齐新增参数的序列化。
- 验证（Linux/GTX1070，`build/verse_core` → `build/sdk_core`）：
  - `--cloud-type 0..8` 全部烘焙成功且无 GL 报错；烘焙耗时（High）：field ≈ 40–83ms，
    light cache ≈ 50ms；Medium 约 24ms + 16ms。
  - 1280×720 默认 High 约 33fps，Medium（`--quality 1`）约 75fps。
  - 切类型触发原地重烘焙（`--agent-keys "5"`）与实时调参（`--agent-keys "."`）正常；
    `--cloud-tiling 3` 与单块相比边缘像素产生镜像副本；`--cloud-legacy` 旧路径回归正常；
    `osgVerse_Test_Earth`、Wrappers 编译通过。
- 已知取舍/后续：形成模式目前只处理第 0 层（多层叠置仍待做）；太阳方向变化会重烘光照缓存；
  地球球壳上的形成实例化需要给 formation 增加球面放置/朝向变换；WebGPU/WGSL 下 sampler3D 的
  `textureLod` 与 mip 上传需实测。

## 体积云后续：多层 formation 同 pass + 文档/TODO（2026-12-23）

- 已提交首批云重建：`fb5dba4a Rebuild volumetric clouds with seeded cloud-lab formations and lighting cache`。
- 多层 formation 同 pass：
  - `cloud_formation.module.glsl` 改为 uniform 数组（`CloudFormSpan/Origin/Offset/OriginWorld/Scale/
    Extinction/Erosion/Scattering/Haze/Rays/Time/Kind/FadeStart/FadeEnd/Flow/Tiling` 各 3 个元素）+
    `CloudFormLayerCount`，纹理单元：`CloudCellsVolume=8`，每层 `CloudFieldVolume0..2`(9/11/13) 与
    `CloudLightVolume0..2`(10/12/14)（去掉了运行时不再使用的 form 体积绑定）。
  - 相机 pass 对最多 3 层分别求交、按最近命中世界距离插入排序，再按近→远做 `sum += T*rad; T *= trans` 合成；
    距离 fade 移入每层 `clIntegrate()` 内；空中太阳光柱的加性辉光改为每像素只由最近层加一次
    （原先每层都加一次，会让空路径也整体变亮）。
  - `VolumetricCloud::prepareFormationSlots()/bindFormationTextures()` 为 3 个槽位建立占位 3D 纹理并绑定，
    保证运行中增删层仍能原地替换图像；`ensureFormation(slot, layer)` 以槽位为索引。
  - 示例加 `--cloud-stack`：在主云层之上叠加一个高空 Cirrus 层（`formationCenter + (0,7000,3800)`，
    `formDensity=0.35`），用于验证多层排序、缓冲与合成；单层与叠加对比 changed>2 = 16.5%、无 GL 报错。
  - 回归：`--cloud-legacy`、`--cloud-atmosphere`、`--cloud-stack` 与按键切换/调参均正常，
    `osgVerse_Test_Earth` 继续编译通过。
- 按用户要求，WebGPU/WASM 版本的云验证先写入根目录 `TODO_cn.md`（体积云后续项第①条：WGSL
  `sampler3D`+`textureLod`、RG8 手动 mip 上传、必要时 RGBA8/无 mip 回退、headless wasm 回归）。

## 体积云示例全屏铺满与 HUD 提示（2026-12-23）

- 全屏只占左下角的根因：`ResizeProjectionHandler` 在首个 `FRAME` 事件里用 `ea.getWindowWidth/Height()`，
  无边框全屏窗口刚创建时事件里仍是 OSG 默认尺寸（1280×1024），HUD `displayCamera` 的视口因此固定在
  左下 1280×1024；后续窗口没有 RESIZE 事件便一直错位。
- 修复：处理函数改为从 `GraphicsWindow::getWindowRectangle()`（回退 traits / 相机视口 / 事件）查询真实
  窗口尺寸，并在尺寸变化时同步更新主相机投影、合成 HUD 视口以及 `HeadUpDisplayCanvas` 相机视口与正交投影。
- 示例新增 `HeadUpDisplayCanvas` 屏幕文字：顶部状态行（当前云型/种子/侵蚀/密度/散射/雾/模式）随切换与
  调参实时刷新；底部两行操作提示（云型按键 1~9、参数键 `[ ] - = , . ; '` 与鼠标旋转），白字黑色描边。
- 验证（Linux/GTX1070）：默认无边框全屏 1920×1080 下清屏色区域 0%（场景铺满四象限）；窗口 640×360
  与按 `f` 切全屏均铺满且 HUD 正常；单层/`--cloud-stack`/`--cloud-legacy`/`--cloud-atmosphere` 无错误。

## 栅格格式读取（osgdb_tiff / osgdb_raster，2026-12-24）

参考 `/home/wangrui/Public/Misc/GIS/RasterNet.Core`（Apache-2.0）的 GDAL 语义实现，不引入新依赖：

- 分层：`modeling/GeoReference.h/.cpp` 放纯地理数学与 CRS 文本识别（`GeoTransform` 六参数仿射、
  `parseEPSGCode`、`detectCRSFromWKT`，与 `modeling/Math.h` 的 `Coordinate` 投影换算并列，
  无文件 IO 依赖，`GeoTransform` 方法 header-only）；`readerwriter/GeoRaster.h/.cpp` 放栅格
  元数据与文件约定（`GeoRasterInfo` = GeoTransform + CRS/NoData/PixelIsPoint、user value 读写、
  world file/.prj/sidecar/Options 路径）。`FeatureDefinition::detectFeatureCRSFromWKT` 保留为
  `detectCRSFromWKT` 的薄包装，`parseFeatureCRS` 复用 `parseEPSGCode`。
- user value 约定（`GeoRasterInfo`）：`GeoTransform` = GDAL 顺序 `x0,dxCol,dxRow,y0,dyCol,dyRow`，
  col 从左、row 从上；`GeoExtent`、`CRS`、`NoData`、`GeoPixelIsPoint`。注意 osg::Image 数据按 OSG
  习惯自底向上存放（`rowFromTop = height - 1 - t`），GeoTIFF/ESRI 等插件都遵守这个约定。另有
  world file（`.tfw/.tifw/.wld`，按 GDAL 半像素归角）、`.prj`（WKT→EPSG 走 modeling 的
  `detectCRSFromWKT`）与大小写不敏感 sidecar 查找工具。
- `plugins/osgdb_tiff`（`verse_tiff`）：GeoTIFF 标签读取直接用 libtiff 匿名字段约定
  （`TIFFFindField(tag, TIFF_ANY)` + `TIFFFieldPassCount` + `uint32`/`uint16` count 区分，取
  `TIFFGetField(tag, &count, &ptr)`），注意最后一个参数是 `**` 指针要写 `*data = ptr`（曾因此
  segfault）。优先级：内部标签 > world file > `.prj`。读取方面补了 YCbCr（JPEGCOLORMODE_RGB）、
  平铺调色板/MINISWHITE、8-bit 异常布局（CMYK/separate tiles/非 JPEG YCbCr）走
  `TIFFReadRGBAImageOriented(..., ORIENTATION_BOTLEFT)` 回退。多目录 TIFF 的 w/h 仍取第一个目录。
  用法：`path.tif.verse_tiff`（`tiff` 别名仍保持注释状态）。
- `plugins/osgdb_raster`（`verse_raster`）：SRTM `.hgt`（大端 int16/float32/uint8 按文件大小推断
  尺寸，经纬度来自 `N47E016` 文件名，EPSG:4326，NoData -32768，半格原点）、ESRI `.hdr`
  （BIL/BIP/BSQ/`.flt`，ulxmap/ulymap 与 xllcorner/cellsize 两种地理参考、byteorder、skipbytes、
  `.clr` 调色板）、Esri ASCII grid `.asc`、XYZ 网格（表头列索引、十进制逗号、行列组织与缺失值
  规则）。输出：单波段 float/整数 → GL_RED GL_FLOAT GL_R32F（原始值，不归一化）；8-bit 单波段
  → GL_RED byte；带 `.clr` 的单波段 → RGBA（NoData 透明）；多波段默认前 3 波段 → RGB/RGBA
  （UInt8 / UInt16 / 其它转 float）。选项：`Bands=3,2,1`、`Band=N`（1-based）、`Normalize=1`。
  别名：`hgt/bil/bip/bsq` → `verse_raster`（`pipeline/Utilities.cpp`）；`asc/xyz` 因已被
  osgdb_points 使用、`flt` 是 OSG OpenFlight 别名，需用伪扩展 `dem.asc.verse_raster` /
  `grid.xyz.verse_raster` / `dem.flt.verse_raster`。
- 测试：`tests/misc/raster_test.cpp` 生成小型合成夹具（含手写最小 GeoTIFF writer：tiepoint+scale、
  ModelTransformation、PixelIsPoint、GDAL_NODATA、world file+`.prj`、标签优先级），注册两条 CTest：
  `osgVerse_Test_Raster`（`--mode raster`）与 `osgVerse_Test_Raster_GeoTiff`（`--mode geotiff`，
  libtiff 缺失时返回 77 skip）。回归命令：
  `cd build/verse_def && ctest -R osgVerse_Test_Raster -V`。
- 暂缓：J2K/HTJ2K 解码器（Formats/Jpeg2000，5056 行 C#）以及 COG HTTP range、LERC、Arc/Info ADF、
  HFA `.aux` 金字塔，均记录在 `TODO_cn.md` 后续计划。

## 云渲染 / WebRTC 测试与编码机制排查（2026-12-24）

- `tests/media_stream_example.cpp` 去掉 `MEDIA_PUSHER / MEDIA_SERVER / MEDIA_WEBRTC_COMMANDS` 宏，
  改为命令行参数：`--pusher` / `--player`（默认 player）、`--server`（内置 ZLMediaKit 服务器）、
  `--stream <url>`（默认 `rtmp://127.0.0.1:<rtmp-port>/live/stream`）、`--page <html>`（默认按
  `VERSE_TEST_DATA_DIR`/相对路径查找 `assets/tests/webrtc/index.html`）、`--http-port`(8080)、
  `--rtsp-port`(8554)、`--rtmp-port`(1935)、`--rtc-port`(8000)、`--ws-port`(0，保留旧 WebSocket
  命令通道)、`--help`。`HttpApiCallback` 通过 archive 的 `HttpAPI` 用户对象提供静态页面；
  `CaptureCallback` 每帧 `_msServer->readObject("rtcp")` 取出 datachannel 消息，经
  `dispatchStreamCommand` 派发到 `viewer` 的事件队列（页面坐标为归一化 x 从左、y 从下；
  同时兼容旧 `cmd,x,y` 三字段格式与 `wheel`）。`assets/CMakeLists.txt` 增加把 `tests/webrtc`
  拷到 `${CMAKE_INSTALL_PREFIX}/webrtc`。
- `plugins/osgdb_mediastream/ReaderWriterZLMedia.cpp`：`PusherContext::create/createHEVC` 在
  `mk_media_init_video` 后补 `mk_media_init_complete`，否则 ZLMediaKit 会等 3 秒看是否有音频轨
  才注册媒体源。内置服务器 + `mk_media_create` 本地源 + 同一 RTMP URL 时，
  `onMkRegisterMediaSource` 会尝试用 `mk_pusher` 再向本机推一份而报
  `Publish.BadName` 警告，不影响本地源注册与 WebRTC/RTMP 播放（后续可跳过本机地址自推）。
- 实测结论（Linux/GTX1070，`--pusher --server` + `assets/models/Sponza.osgb`，headless Chrome
  CDP 驱动页面）：`assets/tests/webrtc` 页面**目前可用且与 datachannel 机制对应**。
  `/index/api/webrtc?app=live&stream=stream&type=play` 返回 answer SDP，视频 800x600
  `readyState=4`/`currentTime` 持续增长，datachannel `open`；`ZLMRTCClient.js` 的事件经
  `on_mk_rtc_sctp_received`（`ZLMediaServerArchive::onMkGetSCTP` 入队 `_rtcpMessages`）→
  `readObject("rtcp")` → `dispatchStreamCommand` 到达 OSG：发送 `press,0,0.5,0.5` + 5 次
  `move` + `release` 时相机 view matrix 随之连续变化、松开后停止，证明交互闭环有效。
- 注意：`if (...) OSG_INFO << ...; else OSG_NOTICE << ...;` 会出现悬空 else——`OSG_NOTIFY` 宏
  展开为 `if (osg::isNotifyEnabled(level)) osg::notify(level)`，用户写的 `else` 会绑定到宏内层
  `if` 上，导致非 `move` 分支完全不输出日志（曾误以为消息未派发）。使用 `OSG_*` 日志宏作为
  `if/else` 分支体时务必加花括号。
- 当前推流视频编码位置：**全 CPU 路径 + ZLMediaKit 软件编码**。`CaptureCallback` 在 final draw
  callback 里 `glReadBuffer(GL_BACK)` + `image->readPixels(GL_RGB)`（约 60fps）+
  `flipVertical()` → `writeImage` → `PusherContext::pushNewFrame(const osg::Image*)`：
  `osgVerse::convertRGBtoYUV(image, YV12)`（`readerwriter/UtilitiesEx.cpp`，CPU，alignWidth=16，
  全范围）→ `mk_media_input_yuv` → `libmk_api.so` 内由 FFmpeg/libx264 编码 H264。另已有预编码
  输入通道：`writeObject(EncodedFrameObject FRAME_H264/H265)` → 数据前**无条件插入**
  `00 00 00 01` → `mk_media_input_h264/h265`，可作为未来 NVENC 输出的接入点（需避免双起始码）。
- `tests/video_example.cpp` 的 GPU 解码：`viewer.setUpViewOnSingleScreen(0)` 后用
  `CudaAlgorithm::initializeContext(0)` 建 CUDA context（非 CUDA 时用 `eglDisplay`），通过
  `Options::setPluginData("Context", ...)` 传给 `decoder.codec_nv` / `decoder.codec_va`；
  demuxer 来自 `.mp4`(osgdb_video/minimp4，含 SPS/PPS 注入)/`.verse_ffmpeg`/`.verse_ms`；
  `ExternalTexture2D` 的更新回调每帧调用 reader：demux → `NvDecoder::Decode` → CUDA 内核
  `Nv12ToColor32/YUV444ToColor32/P016ToColor32` 转 BGRA32 写设备缓冲 → 纹理 `subload` 经
  CUDA-GL PBO 互操作（`cuGraphicsGLRegisterBuffer`/`cuMemcpyAsync`）或 VAAPI EGLImage 上传。
- `GpuResourceWriterBase` + NVENC 现状与可行性（本次不实现）：
  - `pipeline/ExternalTexture2D.h/.cpp` 中 `GpuResourceWriterBase` 只是 `DrawCallback` 骨架：
    `operator()` 为空，`Muxer` 只有 `getVideoCodec/getWidth/getHeight`，没有抓帧、CUDA 互操作或
    码流输出接口；`video_example.cpp --record` 里 `container->getWriter()` 为空且 TODO 标注
    "add ... to camera drawcallback"，目前录制不可用。
  - `osgdb_codec_nv` 的 encode 分支只有 `// TODO: container->setReader(new CuvidResourceWriter(...))`
    （`CuvidResourceWriter` 不存在且误用 `setReader`）；`osgdb_codec_va` 明确不支持编码。
    `NvEncoderCuda`/`NvEncoder` 源码已在 `plugins/osgdb_nvcodec/NvEncoder/`，支持 NV12/YV12/
    ARGB/ABGR 与 `NV_ENC_INPUT_RESOURCE_TYPE_CUDADEVICEPTR`；本机 `nvEncodeAPI.h`、
    `libnvidia-encode.so` 存在，`build/verse_core` 已编出 `osgdb_codec_nv.so`（`build/verse_def`
    尚未配置/编出该插件目标，需重新 configure）。
  - 可行路线：`GpuResourceWriterBase` 作为 `Camera::DrawCallback` 在绘制后取 GL 纹理/PBO，经
    CUDA-GL 互操作（参考 `pipeline/CudaUtils/CudaUtilities.cu` 的 `convertGLTextureToTensor`）
    或 device 拷贝送入 `NvEncoderCuda::GetNextInputFrame()`，GPU 上转 NV12/YV12（或先评估
    ARGB/ABGR 输入），`EncodeFrame()` 得 Annex-B 包 → `EncodedFrameObject(H264/H265)` →
    `writeObject` → `mk_media_input_h264/h265`。
  - 需注意：宽高对齐（偶数）、GL 自底向上行序与编码器顶行方向（当前 CPU 路径用
    `flipVertical`）、共享 CUDA context/线程、时间戳（`pushNewFrame` 用 `getFrameStamp()` 作 dts、
    now 作 pts，PusherContext 默认 fps=25 而实际约 60fps）、`pushNewFrame(EncodedFrameObject*)`
    无条件前插起始码、`mk_media_init_video` 在预编码输入路径下是否仍会初始化软件编码器，以及
    `video_example` 还需把 writer 挂到相机绘制回调；VAAPI 硬件编码需另行实现。
- 工作区备注：`assets/tests/webrtc/index.html` 的按钮文字 `Start Earth` → `Start` 在本次工作前
  已被修改（非本次改动）；运行示例时若工作目录不在 `build/*/bin`，shader 相对路径会报缺失
  （不影响推流），可设置 `OSG_FILE_PATH`/工作目录或安装 `shaders`。

## GPU 视频编码链路（NVENC / CUDA-GL 互操作，2026-12-24）

- `GpuResourceWriterBase`（`pipeline/ExternalTexture2D.h/.cpp`）补全骨架：`Muxer` 增加
  `getFrameRate()`、`setVideoInfo(codec,w,h)`、`mux(data,bytes,dts,pts,keyFrame)`、`close()`；
  writer 增加 `setState/getState`（`_state` 为 mutable，`operator()` 为 const）。`pipeline`
  不依赖 readerwriter，所以码流接口用通用字节包 + `VideoCodecType`。
- `pipeline/CudaUtils/ColorSpace.h/.cu` 新增 `RGBA32ToNv12(...)`：复用已有 `SetMatRgb2Yuv`
  的 BT.709/BT.601 有限范围矩阵常量，把 GL 回读的 RGBA8 2x2 块转成 NV12（Y 平面 + UV 交织，
  平均 4 像素生成 UV），`flipY` 把 GL 自底向上转为编码器顶行；`nWidth/nHeight` 偶数，
  `nChromaOffset` 用 NVENC 输入帧的 `chromaOffsets[0]`。
- `plugins/osgdb_nvcodec/ReaderWriterCodecNV.cpp` 实现 `CuvidResourceWriter`：
  - `operator()` 在最终绘制回调里 `glReadBuffer(GL_BACK)` + `glReadPixels(GL_RGBA)` 写入 PBO
    （不落 CPU），用 `cuGraphicsGLRegisterBuffer` + `cuGraphicsMapResources` 映射为 CUDA 设备
    指针，`RGBA32ToNv12` 写入 `NvEncoderCuda::GetNextInputFrame()` 的设备帧（NV12），
    `cuCtxSynchronize()` 后 `EncodeFrame()` 取 Annex-B 包按 keyframe 标志送 `Muxer::mux`；
    首帧 `NV_ENC_PIC_FLAG_FORCEIDR`，每 100 帧打印 `[CuvidResourceWriter] Encoded ...`。
  - 编码器配置：`NvEncoderCuda(ctx,w,h,NV_ENC_BUFFER_FORMAT_NV12,0,false,false,false)`（无 B 帧、
    无延迟缓冲），P4 + LOW_LATENCY 预设，CBR（average=max=`Bitrate`，lookahead 0，
    `zeroReorderDelay=1`），`gopLength=idrPeriod=2*fps`，`repeatSPSPPS=1`，VUI 写 BT.709 有限
    范围；`openResource` 从 muxer 取 `FrameRate`，`createResources` 成功后调 `setVideoInfo`。
  - `readObject` 的 `encode*` 分支创建 writer（修正原 TODO 误用 `setReader`）；Options 支持
    `Codec=H264/H265`、`Bitrate`、`FrameRate`，文件名含 `265/hevc` 也可选 HEVC。
  - 关键坑：PBO 用 `cuGraphicsGLRegisterBuffer(..., CU_GRAPHICS_REGISTER_FLAGS_NONE)` 才对；
    曾用 `READ_ONLY`，第一帧正常但第二帧 `cuGraphicsMapResources` 卡死（NVIDIA 580 驱动）。
    另：`cuCtxSetCurrent` 需在 GL 互操作/编码/销毁前调用；`closeResource` 里 `EndEncode` 冲刷
    延迟包、取消注册 PBO、经 observer_ptr<GraphicsContext> `makeCurrent` 删除 GL buffer、
    `Muxer::close()`。
- `plugins/osgdb_video/ReaderWriterVideo.cpp` 新增 `MP4ResourceMuxer`（复用 minimp4 的
  `MP4E_open` / `mp4_h26x_write_init` / `mp4_h26x_write_nal`），伪文件
  `muxer.mp4.verse_video` + Options `Output/Codec/Width/Height/FrameRate` 返回带 muxer 的
  `GpuResourceDemuxerMuxerContainer`；sample duration 按 `pts` 实际间隔换算 90kHz（无时间戳时
  按 frameRate），使 60Hz 采集 + 30fps 配置录制时长仍为真实时间；`pipeline/Utilities.cpp`
  增加 `mp4/m4v -> verse_video` 扩展名别名，`--file record.mp4` 可直接播放。
- `plugins/osgdb_mediastream/ReaderWriterZLMedia.cpp`：`pushNewFrame(EncodedFrameObject*)` 改为
  仅在数据没有 Annex-B 起始码（`00 00 00 01` / `00 00 01`）时才插入，避免 NVENC 输出双起始码。
- 示例接入：
  - `tests/video_example.cpp`：`--record` 分支改为 `encoder.codec_nv`（非 CUDA 构建用
    `encoder.codec_va`）+ `muxer.mp4.verse_video`，writer 设为相机 final draw callback；
    新增 `--frames N`（自动录制/播放 N 帧后退出）、`--codec H264|H265`、命令行场景文件；
    默认输出改为 `record.mp4`（同时修复 `--record` 时 `--file` 不被解析的问题）；退出前
    `closeResource()`、解绑回调、释放容器后再 `deinitializeContext`。
  - `tests/media_stream_example.cpp`：新增 `--gpu` / `--gpu-codec h264|h265`，使用
    `CudaAlgorithm::initializeContext(0)` + `encoder.codec_nv` + `MediaStreamMuxer`
    （把包封装成 `EncodedFrameObject` 调 `verse_ms` 的 `writeObject`）；CaptureCallback 保留
    rtcp 轮询，有 GPU writer 时改调 `(*_gpuWriter)(renderInfo)`，否则走原 CPU 路径；退出时先
    closeResource 再清回调并销毁 CUDA 上下文。
- 实测（`build/verse_core`，Release + CUDA，GTX 1070/驱动 580.196.07）：
  - 录制：`osgVerse_Test_Video --record --file /tmp/record.mp4 --frames 120 Sponza.osgb`
    → `[CuvidResourceWriter] NVENC initialized: H264 1920x1080 @30fps`、`Encoded 100 frames`，
    ffprobe: h264 1920x1080 yuv420p `color_range=tv` `color_space=bt709` 119 帧、时长
    1.97s（实际 60Hz 采集）；`--codec H265` 输出 hevc 1920x1080 mp4（含跨 GOP 的第二 IDR）
    可被 ffmpeg 正常解码；录制文件用 `osgVerse_Test_Video --file /tmp/record.mp4 --frames 30`
    走 NVDEC 解码成功（`Session Initialization Time: 12 ms`、`CuvidResourceReader` 有输出）。
  - 云渲染：`osgVerse_Test_Media_Stream --pusher --server --gpu Sponza.osgb` 日志显示
    `[MediaStream] GPU encoding enabled (H264)`、约 60fps 连续 `Encoded N frames (800x600...)`；
    headless Chrome 打开内置 WebRTC 页：video `800x600 readyState=4`、`RTC connected`、
    datachannel `open`；`ffmpeg -i rtmp://127.0.0.1:1935/live/stream -frames:v 1` 可解出 PNG
    （306KB，与同场景 CPU 推流帧平均色接近：GPU (69.4,67.7,101.2) vs CPU (68.6,68.6,106.0)；
    上下翻转对比差异更大，确认 NV12 方向/色彩正确）。
  - 非 CUDA 构建 `build/verse_def` 也能编译通过（`--gpu` 打印 fallback 警告，CUDA 功能用
    `pipeline/CudaUtilities_Fallback.cpp`；该构建没有 `osgdb_codec_nv.so`）。
- 后续可选：GL 纹理/FBO 直接与 CUDA 互操作省去 PBO 回读、GPU 端缩放/奇数尺寸补齐、VAAPI 编码
  插件、更多编码参数（preset/GOP/码控模式）通过 Options 暴露。

## ROS bag 归档插件（osgdb_verse_ros）

- 目标：通过 `osgdb_verse_ros` 插件以 `osgDB::Archive` 方式读取 ROS1 `.bag`（v2.0）、ROS2 `.db3`
  （SQLite）与 `.mcap` 内容，接口形式参考 `osgdb_zip`。
- 文件：`plugins/osgdb_ros/RosBagInput.h/.cpp`（格式解析后端）、
  `plugins/osgdb_ros/ReaderWriterROS.cpp`（`ROSArchive` / `ReaderWriterROS` 插件）。
- 注册：`plugins/CMakeLists.txt` 加入子目录 `osgdb_ros`（工程名/目标仍为 `osgdb_verse_ros`）；`pipeline/Utilities.cpp` 预加载
  `verse_ros` 并添加 `bag/rosbag/db3/mcap -> verse_ros` 扩展名别名；`pipeline/Utilities.h` 的静态插件
  列表加入 `USE_OSGPLUGIN(verse_ros)`；`plugins/osgdb_verse/ReaderWriterVerse.cpp` 也预加载该插件。
- 功能：
  - `osgDB::openArchive("sample.bag", READ)` 返回 `ROSArchive`，`getFileNames()` 返回 topic 列表
    （如 `/camera/image_raw`、`/chatter`），`fileExists`/`getFileType` 同步可用。
  - `archive->readImage(topic)` 解码 `sensor_msgs/Image`（rgb8/bgr8/rgba8/bgra8/mono8）与
    `sensor_msgs/CompressedImage`（按 format 或魔数分派 jpg/png/webp/bmp，交给 OSG 图像插件）；
    `readNode(topic)` 把图像 topic 包成带纹理的四边形节点。
  - `archive->readObject(topic)` 返回 `ROSMessageObject`，通过 UserValue 暴露 `Topic`、
    `MessageType`、`Serialization`、`TimestampNs`/`TimestampSec`、`MessageIndex`/`MessageCount`、
    `RawSize`、`RawData`（原始消息字节，ROS2 已去除 zstd 压缩）。
  - option `MessageIndex=<n>` 选择 topic 内第 n 条消息（默认 0）；OSG 归档路径语法
    `sample.bag/camera/image_raw`（或 `sample.db3/...`）在插件注册归档扩展名后可直接读取。
  - ROS1 `.bag`：解析 header / connection / chunk_info 索引，按 chunk 懒加载并解析 message record；
    chunk 压缩支持 `none`、`lz4`（内置 LZ4 frame + block 解码）、`bz2`（CMake 找到 BZip2 时启用
    `VERSE_ROS_USE_BZ2`）、`zstd`（复用 3rdparty KTX 内嵌的 zstd 解码器）。
  - ROS2 `.db3`：通过 `3rdparty/sqlite3` 只读打开，查询 `topics` 与 `messages` 表，按时间戳排序
    `LIMIT 1 OFFSET ?` 精确取第 n 条消息；检测 zstd 魔数 `28 B5 2F FD` 后解压单条 message blob。
  - `.mcap`：扫描顶层 record 收集 Schema/Channel/Statistics/Chunk 索引与顶层 Message；按需读取并
    解压 chunk（`""/none`、`zstd`、`lz4`、`bz2`），解析内部 Message record；topic 类型取自 schema
    name，序列化格式取自 channel `message_encoding`（`cdr` 用于 CDR 图像解码，`ros1` 标记为 `ros1`）。
  - 消息解码假设：ROS1 使用无对齐的 packed 序列化；ROS2/CDR 严格按封装头（4 字节）后相对偏移
    对齐（8 字节类型按 CDR 规则对齐），与 BAGEL 的 `@foxglove/rosmsg(2)-serialization` 行为一致。
- 验证：用 Python 合成多 chunk/多 topic 的 `.bag`（none/lz4/bz2 压缩，含 ROS1 `sensor_msgs/Image`
  与 `std_msgs/String`）、`.db3`（CDR Image/CompressedImage、zstd 压缩 message blob），通过
  `osgDB::openArchive` 列出条目并逐个 `readObject`/`readImage`/`readNode` 验证；同时验证了
  `readImageFile("sample.bag/camera/image_raw")` 的归档路径语法与 `MessageIndex` 选项；并用 BAGEL
  仓库的 `tests/fixtures/golden/lz4-chunks.mcap`（真实 lz4 chunk）与 `public/sample-bags/tour.mcap`
  （17MB zstd chunk，20 topics，`/camera/image_raw` 解码为 480x360）验证 MCAP 路径。

## Drawer2D 最小接口与字体管理（2026-12-28）

- 为后续文档/PDF/DOCX 渲染补齐 `pipeline/Drawer2D.h/.cpp` 基础能力，其他文档插件工作暂缓：
  - 裁剪栈：`pushClipRect` / `pushClipPath(path, evenOdd)` / `popClip` / `getClipDepth`。
    实现上每次 push 创建一个带 ThorVG `Shape` clipper 的 `Scene`，后续 paint 自动加入当前
    clip scene 形成嵌套；clipper 在 push 时记录当前 `transform`；`start`/`finish`/`clear`
    都会清空裁剪栈，最多嵌套 64 层。
  - 显式图片与 SVG：`drawImage(image, rect, uvRect, opacity)`、
    `drawSvg(svgData, rect, opacity)`。`drawImage` 支持归一化左上角 `uvRect` 裁剪，并按
    `osg::Image::getOrigin()`（`TOP_LEFT`/`BOTTOM_LEFT`）处理行序，内部转为 RGBA 顶行序后
    交给 ThorVG raw loader；`drawSvg` 使用已内嵌的 ThorVG SVG loader，默认不解析外部资源。
    同时修正 `StyleData` 图片填充在 `TOP_LEFT` 图像上的 Y 翻转。
  - 字体管理：新增 `loadFontData`、`hasFont`、`getFontNames`、`setDefaultFont`/
    `getDefaultFont`、`setFontFallbacks`/`addFontFallback`/`getFontFallbacks`、
    `getUtf8TextMetrics`、`getUtf8TextAdvance`。策略为：首个加载字体成为默认字体（可覆盖），
    请求字体不存在时回退到默认/首个字体；配置 fallback 列表后，绘制时按 UTF-8 codepoint
    检测主字体 glyph 覆盖（ThorVG `Text::metrics`，按字体+codepoint 缓存于 `TvgCore`），
    对缺失字符切分字体 run，用缓存 glyph advance 推进光标分 run 绘制；无换行且仅主字体
    可覆盖时仍走原有单 Text paint 路径。注意跨字体切换不做复杂 shaping/kerning，含显式
    换行的文本也沿用单 paint 路径；ThorVG 字体全局按名称缓存，暂不提供单独卸载。
  - `getUtf8TextMetrics` / `getUtf8TextAdvance` 不要求处于 `start()/finish()` 绘制期间，
    仅要求目标字体已在本 Drawer2D 中加载，便于后续排版阶段预先量测。
- 验证：临时 C++ 测试验证了矩形/路径嵌套裁剪、变换后裁剪、`clear` 重置裁剪栈、SVG 绘制、
  `TOP_LEFT`/`BOTTOM_LEFT` 图像及 `uvRect` 裁剪绘制，以及 DejaVuSans + LXGWFasmartGothic
  的主字体/默认字体/fallback 查询、metrics、advance 和混合文本绘制；重新编译
  `osgVersePipeline` 通过。

## WebAuxiliary MQTT 封装（2026-12-28）

- 在 `readerwriter/Utilities.h/.cpp` 的 `WebAuxiliary` 中基于 libhv 已编入的
  `mqtt_client.c`/`mqtt_protocol.c` 增加 MQTT 3.1.1 客户端封装（不新增库/目标）：
  - `MqttOptions`（clientId、username/password、TLS 的 `caFile/certFile/keyFile` 与
    `useSsl/verifyPeer`、keepalive、connectTimeout、重连 min/max delay、cleanSession、
    will topic/payload/qos/retain）与 `MqttMessage`（topic、payload、qos、retain）。
  - `mqttClient(host, port, options, cb)`：自建 `hloop_t`（`hloop_new(0)`，不自动释放）并在后台
    线程运行 `mqtt_client_run`，返回 `osg::Referenced*`；回调在 MQTT I/O 线程触发，
    `MQTT_CONNECTED` / `MQTT_UNCONNECTED` / `MQTT_RECEIVED` 对应连接状态与消息。
  - `mqttPublish` / `mqttSubscribe` / `mqttUnsubscribe` / `mqttConnected`。订阅记录在客户端
    实例中，`CONNACK` 时自动重放（重连后无需手动重新订阅）；未连接时调用 `mqttSubscribe`
    返回负值但订阅仍会被记录并在连上后生效。
  - 析构时向 loop post 一个调用 `hloop_stop` 的事件再 join 线程、释放 client 和 loop，
    保证 loop 尚未开始运行或已运行时都能退出。
- 验证：临时 Python MQTT broker + C++ 测试验证了连接、订阅、QoS 1 发布与回显、broker 断开后
  自动重连并恢复订阅、取消订阅后不再收到消息，以及客户端销毁在毫秒级返回；重新编译
  `osgVerseReaderWriter` 通过。

## IoT Point 抽象与 Modbus 插件（osgdb_iot，2026-12-28）

- 核心 Point 抽象位于 `readerwriter/IotPoint.h/.cpp`（编入 `osgVerseReaderWriter`）：
  - `IotPointValue`（bool/int16..uint64/float/double/string + quality/timestamp，含类型解析与转换）；
  - `IotPointDescriptor`（id/name/address/type/scale/offset/access/attributes）；
  - `parseIotPointUrl`（scheme/host/port/path/query，如 `modbus-tcp://host:502?unit=1`）；
  - `IotPointConfig` + `loadIotPointConfig`/`loadIotPointConfigString`（`.iot` JSON）与
    `IotPointConfigObject`（osg::Object 包装，供 osgDB 返回）；
  - `IotPointDataSource` 抽象（connect/disconnect/isConnected/readPoint/writePoint + 批量默认实现）；
  - `IotPointDriverRegistry` 全局驱动注册表（scheme → factory；URL query 与显式 options 合并，显式优先）。
- 新插件 `plugins/osgdb_iot`（目标 `osgdb_verse_iot`，文件 `ModbusDataSource.h/.cpp`、
  `ReaderWriterIOT.cpp`）：
  - 加载插件时向 registry 注册 `modbus-tcp` 与 `modbus-rtu`；
  - Modbus TCP（libhv `ConnectTimeout` 同步 socket + MBAP）与 Modbus RTU（POSIX termios 串口 +
    CRC16；Windows 本版返回不支持）；
  - 地址写法 `coil:12`/`discrete:12`/`input:12`/`holding:12`（别名 co/di/ir/hr 或 0/1/3/4，
    或纯数字配合 `attributes.area`）；
  - 类型：bool（线圈/离散位或保持/输入寄存器非零）、int16/uint16（1 寄存器）、
    int32/uint32/float（2）、int64/uint64/double（4）、string（`attributes.count` 个寄存器）；
  - `byteOrder`（ABCD/BADC/CDAB/DCBA）、`scale/offset`、点属性 `unit` 可覆盖连接 unit；
    写支持 FC5/FC6/FC16，只读区与异常响应返回错误（exception + code），失败自动重连并按
    `retries` 重试；
  - `osgDB::readObjectFile("site.iot")` 返回 `IotPointConfigObject`（JSON 含 url/options/points，
    points 顶层 `byteOrder`/`unit`/`count`/`area` 键也写入 attributes）；
  - 接线：`plugins/CMakeLists.txt` 加 `osgdb_iot`；`pipeline/Utilities.cpp` 预加载 `verse_iot`
    并加 `iot -> verse_iot` 扩展别名；`pipeline/Utilities.h` 静态插件列表加入
    `USE_OSGPLUGIN(verse_iot)`；`plugins/osgdb_verse/ReaderWriterVerse.cpp` 预加载 `verse_iot`。
- 验证：临时 Python 服务（Modbus TCP server + PTY 虚拟串口 RTU slave）与 C++ 测试验证了
  URL/类型/配置解析、插件加载与驱动注册、osgDB 读取 `.iot`、TCP/RTU 的 FC1/2/3/4/5/6/16
  读写、字节序（CDAB/BADC/DCBA）、缩放、字符串、异常响应、只读区写拒绝、未知 scheme 拒绝；
  `osgVerseReaderWriter`、`osgdb_verse_iot`、`osgdb_verse`、`osgVersePipeline` 编译通过。

## ONVIF IP 相机插件（osgdb_onvif，2026-12-28）

- 参考库评估：`/home/wangrui/Public/Misc/PROTOCOL/onvif` 为 Go 实现（Device/Media/PTZ/
  Imaging/Event/Discovery/SOAP/WS-Security），`onvif2` 为 TypeScript/Node 实现（Media2、
  Digest SHA-1/SHA-256、WS-Security、WS-Discovery 等）。两者均实现了较完整的 ONVIF 控制协议
  （SOAP + WS-Security + HTTP Digest），但都不负责 RTSP/视频解码，也不能直接作为 C++ 库链接；
  因此本插件用 C++ 重写了所需的 ONVIF 客户端子集，并复用 osgVerse 已有的 libhv 与 FFmpeg。
- 新增独立插件 `plugins/osgdb_onvif`（目标 `osgdb_device_onvif`）：
  - `OnvifClient.h/.cpp`：基于 libhv HTTP/HTTPS 的 SOAP 1.2 客户端；自动同步设备时间并生成
    WS-Security UsernameToken PasswordDigest；HTTP Digest（MD5/SHA-1/SHA-256，SHA-256 使用
    libhv 内嵌 mbedtls）与 Basic 认证；`GetServices` 发现服务 XAddr，失败回退 `GetCapabilities`，
    支持 `PreserveAddress` 及连接失败时自动回退到设备主机；XML 解析基于 rapidxml，忽略前缀匹配
    本地名。
  - 支持 Device（`GetSystemDateAndTime`/`GetServices`/`GetCapabilities`/
    `GetDeviceInformation`）、Media1 + Media2 回退（`GetProfiles`/`GetVideoSources`/
    `GetStreamUri`/`GetSnapshotUri`/`GetVideoEncoderConfiguration(s)`/
    `SetVideoEncoderConfiguration`）、Imaging（`GetImagingSettings`/`SetImagingSettings`/
    `GetOptions`/`Move`/`Stop`）以及 PTZ（连续/绝对/相对移动、停止、预置位增删查跳转、Home、
    `GetStatus`）。
  - `OnvifDevice.h/.cpp`：实现 `VisionInputDevice`（仅 RGB 流）。RTSP 模式在有 FFmpeg 时用
    libavformat/libavcodec/libswscale 解码（可设置 `RtspTransport=tcp/udp`、超时与中断回调，
    `VERSE_ONVIF_FFMPEG` 未定义时仅保留快照模式）；Snapshot 模式定时 HTTP GET JPEG（Digest
    认证）并经 osgDB 解码；`StreamMode=Auto` 时 RTSP 失败自动回退 Snapshot。额外公开完整的
    成像、编码器与 PTZ 控制方法，并通过 `configure()` 支持运行时 options 设置。
  - `ReaderWriterOnvif.cpp`：注册 `device_onvif` 伪扩展，文件名主干作为地址（如
    `192.168.1.13.device_onvif`），也支持 `Address`/`Username`/`Password`/`Profile`/
    `StreamMode`/`RtspTransport`/`Timeout`/`SnapshotInterval`/`PreserveAddress`/
    `UseWSSecurity`/`StreamUri`/`SnapshotUri` 及运行时成像/编码器 options。
  - 接线：`plugins/CMakeLists.txt` 增加 `osgdb_onvif`；`README.md` 插件列表增加说明。
- 验证：临时 Python ONVIF mock 服务（校验 HTTP Digest 与 WS-Security PasswordDigest，支持
  Media1、Media2-only、GetCapabilities 回退、错误 XAddr 的 PreserveAddress、快照与 HTTP MP4
  流）配合 C++ 测试验证了插件加载、设备信息/Profile、快照解码、成像读写/范围、视频编码器读写、
  PTZ 全套操作、Snapshot 轮询流、RTSP/FFmpeg 解码流、配置 options；mock 统计
  `digest_failures=0`、`wsse_failures=0`，`osgdb_device_onvif` 编译通过。
- 说明：未实现 WS-Discovery、Events 订阅、录像/回放、Analytics、设备管理写操作与相机标定
  （`getCalibration()` 返回 false）；RTSP 播放依赖构建时找到 FFmpeg，否则自动使用快照轮询。

### ONVIF 压缩码流输出与硬件解码路径（2026-12-28 追加）

- 新增 `OnvifVideoDemuxer.h/.cpp`：实现 `GpuResourceReaderBase::Demuxer`，只做 RTSP/HTTP
  流的解封装，不做软件解码；支持 H264/HEVC/MPEG4/MPEG2/VC1/JPEG/VP8/VP9/AV1 码流类型映射，
  对 MP4/FLV/MKV 输入使用 `h264_mp4toannexb`/`hevc_mp4toannexb` 转换为 Annex-B，对 RTSP 等
  原本为 Annex-B 的流在关键帧前补入 SDP extradata 参数集；带中断回调与 RTSP 断流重连退避。
- `OnvifDevice::createVideoDemuxerContainer()` 通过当前已连接的 ONVIF 设备获取 StreamUri（含
  凭证注入），返回 `GpuResourceDemuxerMuxerContainer`，可直接交给 `codec_nv` / `codec_va` /
  `codec_mt` 的 `GpuResourceReaderBase::openResource` 使用；原有 `VisionInputDevice` 的 RGB
  帧与 FFmpeg 软件解码路径保持不变。
- `ReaderWriterOnvif` 新增选项 `Output=Demuxer`（兼容 `stream`/`encoded` 值）：通过同一个
  `xxx.device_onvif` 伪文件名返回 demuxer 容器而不是 VisionDevice。
- `tests/video_example.cpp` 新增 `-O <options>` 透传给 `osgDB::readObjectFile`，示例：
  `osgVerse_Test_Video --file 192.168.1.13.device_onvif -O "Output=Demuxer Username=admin Password=xxx"`。
- 验证：mock ONVIF 的 HTTP MP4 流经 `OnvifDevice::createVideoDemuxerContainer`、
  `Output=Demuxer` 伪加载和直接 `OnvifVideoDemuxer` 三种路径均输出 30 个 Annex-B 包
  （320x240，`badStart=0`），导出码流经系统 ffmpeg 完整解码 30 帧；另以直接 HTTP 提供的
  raw Annex-B H264 流（无 BSF 路径）验证 30 包 `bad=0`；原 VisionDevice 软件解码与快照测试
  回归通过；`osgdb_device_onvif` 与 `osgVerse_Test_Video` 编译通过。真实硬件解码仍需目标机器
  上已构建对应的 `codec_nv`/`codec_va`/`codec_mt` 插件与驱动。

## 当前 Linux (x86_64 + NVIDIA) 全量示例/测试回归（2026-12-28）

- 平台：Ubuntu 26.04 x86_64，GTX 1070 / NVIDIA 580.196.07，原生 `DISPLAY=:0`（Xwayland）；DEF 79 个程序、CORE 81 个（多 Qt 查看器）、GLES3 42 个。完整结果见 `EXAMPLES_cn.md` 第 6 节。
- 环境修正（非源码）：`build/verse_core` 旧缓存 `VERSE_SUPPORT_CPP17=OFF` 导致 BIM 插件、HTML5/GGML/Tetris/TideWater 未构建，改为 ON 并重编；`build/sdk_core/lib/libosg.so.3.6.5` 为旧版未安装 `GLExtensions.cpp` 补丁库，重装 `build/osg_core` 后 CORE 退出段错误全部消失。`sdk_core`/`sdk_es` 缺 CEF runtime、Valdrada/TideWater 资产；Onnx/GGML 需 `LD_LIBRARY_PATH=/home/wangrui/Public/Dependencies/x86_64/lib`；CORE Qt 查看器需 Qt6 库路径。
- 本次修复与验证：
  - `Game_Tetris3D` DEF 黑屏（Pipeline 自建 4.6 core context + fixed-function HUD 报 invalid enumerant）：`GameMain.cpp` 在 realize 前加 `setUpViewOnSingleScreen(0)`，三模式截图正常（DEF≈5.2/CORE≈4.3/ES≈3.4）。
  - `Test_Virtual_Shadow` Agent 快照抓错 RTT page camera（512x512 近黑）：`UtilitiesAgent.cpp` 跳过 `FRAME_BUFFER_OBJECT`/有 attachment 的 slave，快照恢复 1280x720（mean≈27）。
  - `Test_Video` CORE(CUDA) `--test` 需 `--frames N` 才退出，且默认多线程下 CUDA/GL 上下文跨线程导致 `cuGraphicsResourceGetMappedPointer` 间歇 SIGSEGV：`video_example.cpp` 设 `SingleThreaded`，`ExternalTexture2D.cpp` 在 subload 的 CUDA/MUSA 分支先 set current context；连续 5 次 rc=0。
- 结果：CTest smoke DEF 21/21、CORE 21/21、ES 19/19 全过；逐项 DEF 78 PASS + 1 LIMIT（无 `/dev/video0`），CORE 79 PASS + 1 FAIL，ES 40 PASS + 1 SKIP + 1 FAIL；最终无卡死/超时。
- 遗留：`Game_TideWater` CORE 在 NVIDIA core context 绘制 `TwBirds` 动态网格时驱动内 SIGSEGV（`TW_NOGULLS=1` 可绕过且 BMP mean≈146.7，与 DEF 一致），待定位；GLES3 的 TideWater 着色器仍为 `#version 330`，编译失败后 SIGABRT，需做 300 es 适配；`Test_PathTrace` GLES3 预期 rc=255；`Test_Vision_Device` 无摄像头 rc=1。
- CI 注意：CUDA/EGL 的 `Test_Video` 带 `--frames`；无 Xvfb 时用 `DISPLAY=:0` + unset `WAYLAND_DISPLAY` + `SDL_VIDEODRIVER=x11`，Xwayland 下 root 抓图全黑需抓窗口 pixmap；`Test_Paging_Lod` 产生 56 个 `Tile_*.osgb` + `Tile_root.osgb`。

## vcpkg 依赖清单补全（2026-12-28）

- `vcpkg.json` 升到 0.9.5，仅保留必要依赖 `osg`、`zlib`；其余 CMake 中按可选方式查找的库全部改为 opt-in features：`bzip2`、`bullet`、`draco`、`ffmpeg`、`ggml`、`libva`(linux)、`mimalloc`、`mongodb`、`netcdf`、`odbc`(linux/osx)、`onnxruntime`、`opencascade`、`openvdb`、`osgearth`、`python`、`qt`(qtbase+qtdeclarative)、`sdl2`、`sdl3`、`vulkan`、`webp`、`zlmediakit`(mp4/openssl/webrtc/sctp)。默认不启用任何 feature，可用 `-DVCPKG_MANIFEST_FEATURES="draco;webp;..."` 或 `vcpkg install --x-feature=draco ...` 按需开启。
- 已核对 baseline `4b77da7` 中 24 个端口/feature 引用全部有效（vcpkg 无 cef/effekseer/oidn/cinolib/libgbm 端口，未列入；`open-image-denoise` 等需手工提供）。
- 为让 vcpkg 前缀下的库真正被检测到：`CMakeLists.txt` 从 `CMAKE_PREFIX_PATH` 汇总 `VERSE_PREFIX_INCLUDE_DIRS/LIB_DIRS`；`cmake/VerseMacros.cmake` 的 `FIND_DEPENDENCE_EX` 优先在包前缀中查找头文件与库（含静态 `.a`），并修复 `INC_PATH_POSTFIX` 作为宏参数时 `LIST(LENGTH INC_PATH_POSTFIX ...)` 恒为 0、导致多后缀（如 `SDL2;SDL`）循环分支不生效的问题；各插件 `FIND_DEPENDENCE` 补全 Linux 静态库 `lib*.a` 名称，`osgdb_vdb`/`osgdb_mongodb`/`osgearth_viewer` 同步支持前缀路径。
- 验证：vcpkg.json 可解析且端口/feature 全部存在；普通配置（`OSG_ROOT=build/sdk`）与模拟 vcpkg 前缀配置（仅 `CMAKE_PREFIX_PATH`、无 `OSG_ROOT`）均 configure 成功，且 `DRACO/BULLET/SDL2` 的头与库路径落在前缀中。未执行完整 vcpkg 依赖编译（本机无 vcpkg 环境）。

## Contributing

When contributing:
1. Follow the code style in `CODE_STYLE.md`
2. Test on multiple platforms if possible
3. Update this file if build processes change
4. Add tests for new features
