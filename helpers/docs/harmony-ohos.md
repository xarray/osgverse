# HarmonyOS / OpenHarmony (OHOS) build, HAP packaging and testing

This document describes the full OHOS path of osgVerse: cross-compiling the
native libraries, packaging a runnable HAP with DevEco Studio, and testing on
an emulator or a real device. It complements the short summary in the root
`README.md`.

## 1. Concepts and mapping

`Setup.bat|sh HARMONY` builds OSG + osgVerse libraries only. The equivalent of
an Android `.apk` on HarmonyOS is a `.hap` (HarmonyOS Ability Package), which is
assembled by the `harmony/` hvigor project. Android's Gradle corresponds to
hvigor + DevEco Studio.

| Item | Value / location |
|------|------------------|
| Command-line tools root | `HARMONY_CMD` (contains `sdk/default/openharmony/native`) |
| OHOS CMake toolchain | `$HARMONY_CMD/sdk/default/openharmony/native/build/cmake/ohos.toolchain.cmake` |
| OHOS CMake binary | `$HARMONY_CMD/sdk/default/openharmony/native/build-tools/cmake/bin` |
| DevEco SDK | `DEVECO_SDK_HOME` (DevEco Studio `sdk/`, e.g. `D:/DevEcoStudio/sdk`) |
| API level used here | 26; set `compatibleSdkVersion`/`targetSdkVersion` in `harmony/build-profile.json5` to match your installed SDK (e.g. `26.0.0` for command-line tools 26.0.0.821, `26.0.1` for DevEco SDK 26.0.1) |
| Native ABI: phone / arm64 | `arm64-v8a` -> sysroot `aarch64-linux-ohos` -> SDK `build/sdk_harmony` |
| Native ABI: emulator / x86_64 | `x86_64` -> sysroot `x86_64-linux-ohos` -> SDK `build/sdk_harmonyx86_64` |
| Native ABI: 32-bit arm | `armeabi-v7a` -> sysroot `arm-linux-ohos` -> SDK `build/sdk_harmonyarmeabi-v7a` |
| OSG sources | `../OpenSceneGraph` (cloned by the setup script) |
| Windowing system | `GraphicsWindowOHOS` (`readerwriter/GraphicsWindowOHOS.*`), selected by `windowingSystemPreference = "OHOS"` |

`GraphicsWindowOHOS` receives the XComponent's `OHNativeWindow`, creates an
EGL window surface on it (GLES3) and drives an `osgViewer::Viewer`. The ArkTS
page (`harmony/entry/src/main/ets/pages/Index.ets`) binds the NAPI module
(`libosgverse_ohos.so`), which forwards surface created/changed/destroyed and
touch events into the renderer (`harmony/entry/src/main/cpp/napi_init.cpp`,
`OsgVerseRenderer.cpp`).

The HAP mirrors the three-button demo picker of the Android app:

| Button | Implementation | Resources |
|--------|----------------|-----------|
| `PBR + Deferred` | `osgVerse::setupStandardPipeline()` over Sponza (deferred shading + IBL from `sunset.png`) | `shaders/`, `models/Sponza/`, `skyboxes/sunset.*` |
| `Earth + OSGB` | `wasm_demo::setupEarthScene()` from `wasm/shared/EarthScene.h` (NASA GIBS WMTS globe + local ContextCapture tiles) | `shaders/`, `models/TileData/`, network access to GIBS |
| `Gaussian Splatting` | `wasm_demo::setupGaussianScene()` from `wasm/shared/GaussianScene.h` (`RenderMethod=TEX2D`) | `models/3dgs_parrot.splat` |

All resources are stored in `entry/src/main/resources/rawfile/assets/`. Because
OSG reads files through the normal file API, `AssetExtractor.cpp` copies them
from rawfile into `<filesDir>/assets` once (guarded by a `.version` marker) when
the page starts; `napi_init.cpp` exposes this as
`prepareAssets(resourceManager, filesDir)` and the demo selection as
`selectDemo(index)` (0 = PBR, 1 = Earth, 2 = Gaussian). The renderer uses that
directory as `BASE_DIR`, registers the same plugins as `android/main/src/main.cpp`,
and builds a separate `osgViewer::Viewer` per demo on one shared
`GraphicsWindowOHOS` EGL context. The `返回` button returns to the picker.

`rawfile/assets/` is a **generated staging directory**, not a second copy of
`<repo>/assets`: hvigor only packages files inside
`entry/src/main/resources/rawfile/`, so the resources required by the HAP must
exist there, while the repository's `assets/` directory is the single source of
truth. `harmony/sync_assets.sh` mirrors the used subset (all of `shaders/`,
`models/Sponza/`, `models/TileData/`, `models/3dgs_parrot.splat` and
`skyboxes/sunset.*`) into `rawfile/assets/`; the directory
is listed in `harmony/.gitignore` and must be re-synced after changing
`assets/` (see section 4).

| Resource | Source in repo | Packed path in HAP |
|----------|----------------|--------------------|
| Shaders | `assets/shaders/` | `resources/rawfile/assets/shaders/` |
| Sponza model | `assets/models/Sponza/` | `resources/rawfile/assets/models/Sponza/` |
| OSGB tiles | `assets/models/TileData/` | `resources/rawfile/assets/models/TileData/` |
| Gaussian splat | `assets/models/3dgs_parrot.splat` | `resources/rawfile/assets/models/3dgs_parrot.splat` |
| IBL skybox | `assets/skyboxes/sunset.png`, `sunset.ibl.rseq` | `resources/rawfile/assets/skyboxes/` |

## 2. Prerequisites

1. HarmonyOS command-line tools (API 26 or later) **matching your build host**,
   unzipped to e.g. `D:\Android\harmony-cmdline`. Verify it contains
   `sdk/default/openharmony/native/build/cmake/ohos.toolchain.cmake`.
   The command-line tools are host-specific. The Windows archive ships
   `clang.exe` / `clang++.exe` / `ld.lld.exe`, while `ohos.toolchain.cmake`
   builds the compiler name as `clang${HOST_SYSTEM_EXE_SUFFIX}` — the suffix is
   `.exe` only when `CMAKE_HOST_SYSTEM_NAME` is `Windows`. On a Linux host the
   suffix is empty, so CMake looks for an unsuffixed `clang` and fails compiler
   detection. Use the **Linux** command-line tools with `Setup.sh HARMONY`; do
   not point it at a Windows SDK through WSL `/mnt/...` (the wrapper scripts and
   CMake's POSIX include/sysroot paths are not usable by the Windows `.exe`
   binaries through interop).
2. DevEco Studio, which supplies Node, hvigor, Java and the SDK used to build
   the HAP. The command-line tools SDK and the DevEco SDK must be the same API
   level, or the HAP will load incompatible native libraries.
3. (Windows) A POSIX shell such as Git Bash is convenient for `hdc`, but the
   build commands below use PowerShell for reliable PATH handling.

## 3. Step 1 — cross-compile the libraries

From the repository root, set the environment and run mode 6 (both scripts
accept the `HARMONY` argument, which is equivalent to choosing menu item 6):

```powershell
# Windows
$env:HARMONY_CMD = "D:\Android\harmony-cmdline"
& "D:\Solutions\osgverse\master\Setup.bat" HARMONY
```

```bash
# Linux / macOS
export HARMONY_CMD=/path/to/harmony-cmdline
./Setup.sh HARMONY
# x86_64 emulator libraries (optional, required for the dual-ABI HAP)
OHOS_ABI=x86_64 ./Setup.sh HARMONY
```

Results:

- arm64 (default): `build/sdk_harmony` (OSG install) and
  `build/verse_harmony*` (osgVerse build), native libs in
  `build/sdk_harmony/lib/`.
- x86_64 emulator: set `OHOS_ABI=x86_64` first; outputs go to
  `build/sdk_harmonyx86_64` / `build/osg_harmonyx86_64` /
  `build/verse_harmonyx86_64`. The arm64 directory is never overwritten.

The setup script applies a few OSG source patches for OHOS (notably disabling
`HAVE_PTHREAD_*` defines in OpenThreads and the `from_chars` fallback in
`helpers/bim_reader/src/core/DoubleConvert.h`) and reverts them when it
finishes. Build logs from a successful run are in `build/setup_harmony*.log`.

Verify the result:

```bash
# exported symbols must include GraphicsWindowOHOS::* and graphicswindow_OHOS
<ohos-llvm>/bin/llvm-nm -D build/sdk_harmony/lib/libosgVerseReaderWriter.so | grep OHOS
# dependencies must include libEGL.so, libGLESv3.so, libnative_window.so
<ohos-llvm>/bin/llvm-readelf -d build/sdk_harmony/lib/libosgVerseReaderWriter.so
```

## 4. Step 2 — package the HAP

The `harmony/` directory is a standard DevEco "Stage model" application. Its
`entry/src/main/cpp/CMakeLists.txt` links against `build/sdk_harmony*` and, at
configure time, copies every SDK `.so` (plus `libomp.so` and
`libc++_shared.so` from `DEVECO_SDK_HOME`, and the plugins required by the
three demos (`glsl`, `osg`, `verse_gltf`, `verse_image`, `verse_3dgs`,
`verse_ogc`, `verse_tiles`, `verse_ktx`, `verse_web` and the four OSG serializer
libraries) from `lib/osgPlugins-*`) into `entry/libs/<abi>/`, so
hvigor packages them into the HAP.

Before assembling the HAP, stage the demo resources into the HAP project:

```bash
./harmony/sync_assets.sh
```

This is a required pre-packaging step: hvigor only packages files under
`entry/src/main/resources/rawfile/`, and OSG cannot read from inside the HAP,
so the resources used by the renderer must be placed there. The script copies
the subset of `<repo>/assets` used by the demos (all `shaders/`,
`models/Sponza/`, `models/TileData/`, `models/3dgs_parrot.splat`,
`skyboxes/sunset.png` and `sunset.ibl.rseq`) into
`entry/src/main/resources/rawfile/assets/`. That directory is generated and
ignored by git (`harmony/.gitignore`), so there is no duplicated resource in
the repository; re-run the script whenever `assets/` changes. The packaged
resources make the HAP about 268 MB with both ABIs (including the Sponza
textures, OSGB tiles, Gaussian splat and skybox files).

`entry/build-profile.json5` declares `abiFilters: ["arm64-v8a", "x86_64"]`, so
one HAP supports both arm64 devices and the x86_64 emulator. To build only one
ABI, edit that list (for example to `["arm64-v8a"]` for a smaller release HAP).

Build with DevEco's own Node and Java (do not rely on the system `node`/`java`):

```powershell
$env:DEVECO_SDK_HOME = "D:\DevEcoStudio\sdk"
$env:PATH = "D:\DevEcoStudio\jbr\bin;D:\DevEcoStudio\tools\node;" + $env:PATH
Set-Location "D:\Solutions\osgverse\master\harmony"
& "D:\DevEcoStudio\tools\node\node.exe" `
  "D:\DevEcoStudio\tools\hvigor\bin\hvigorw.js" `
  --mode module -p module=entry@default -p product=default assembleHap
```

On Linux the command-line tools bundle Node and hvigor, so DevEco Studio is
not required. `hvigorw` sets `DEVECO_NODE_HOME` and `DEVECO_SDK_HOME` itself:

```bash
export HARMONY_CMD=/path/to/harmony-cmdline
./harmony/sync_assets.sh
cd harmony
"$HARMONY_CMD/bin/hvigorw" --mode module -p module=entry@default -p product=default assembleHap
```

Result: `harmony/entry/build/default/outputs/default/entry-default-unsigned.hap`
(about 268 MB with both ABIs). Verify its contents:

```bash
unzip -l entry-default-unsigned.hap | grep -E "libs/(arm64-v8a|x86_64)/lib(osgverse_ohos|osgVerseReaderWriter|osg)\.so"
```

If you changed `build-profile.json5` or the native CMakeLists, delete
`harmony/entry/.cxx` and `harmony/entry/build/default/outputs` first so hvigor
reconfigures and re-stages the libraries. Do not commit these generated
folders — `harmony/.gitignore` already excludes them.

`runtimeOS` is set to `"HarmonyOS"` in `harmony/build-profile.json5`, i.e. the
HAP targets HarmonyOS NEXT (纯血鸿蒙). The OHOS native ABI is compatible with
HarmonyOS NEXT, so libraries produced by the command-line tools work there.

## 5. Step 3 — install and run

`hdc` lives in `$HARMONY_CMD/sdk/default/openharmony/toolchains/hdc.exe`.

```powershell
$hdc = "D:\Android\harmony-cmdline\sdk\default\openharmony\toolchains\hdc.exe"
& $hdc list targets
Set-Location "D:\Solutions\osgverse\master\harmony\entry\build\default\outputs\default"
& $hdc app install "entry-default-unsigned.hap"
& $hdc shell aa start -a EntryAbility -b com.osgverse.harmonydemo
& $hdc shell "hilog -x | grep -i osgVerse"
```

Use a relative path when installing from PowerShell; an absolute Windows path
passed through Git Bash may be wrongly prefixed with the current directory.
If no device is listed, restart the daemon and connect the emulator bridge:

```powershell
& $hdc kill -r; & $hdc start -r; & $hdc tconn 127.0.0.1:5555
& $hdc list targets
```

## 6. Emulator setup

A DevEco emulator image (API 26, `abi: x86_64`) can be managed with
`D:/DevEcoStudio/tools/emulator/Emulator.exe`:

```bash
Emulator.exe -imageList -imageRoot "D:/Android/harmony-emulator-images" -downloaded true
Emulator.exe -license accept
Emulator.exe -create osgverse_phone -deviceType phone \
  -osVersion "HarmonyOS 7.0.0(26.0.1)" \
  -imageRoot "D:/Android/harmony-emulator-images" \
  -instancePath "D:/Android/harmony-emulator-instances"
Emulator.exe -start osgverse_phone \
  -imageRoot "D:/Android/harmony-emulator-images" \
  -instancePath "D:/Android/harmony-emulator-instances"
```

Wait for `hdc list targets` to show `127.0.0.1:5555` (the emulator's hdc
bridge) and confirm `hdc shell uname -m` returns `x86_64`. The x86_64 image
requires an x86_64 native library set, which is why `OHOS_ABI=x86_64` exists.

## 7. Verification on a running app

1. **Process**: `hdc shell ps -ef | grep harmonydemo` shows
   `com.osgverse.harmonydemo` running.
2. **Startup**: `hilog -x | grep osgVerse` shows
   `osgVerseAsset: extracting rawfile assets ...` on the first launch (then
   "already extracted"), followed by `osgVerseRender: selectDemo ...` and
   `Standard pipeline ready` for the PBR demo, or `[EarthOHOS]` /
   `[GaussianOHOS]` status messages for the other two.
3. **Rendering**: `hilog -x | grep DGLES` shows repeated
   `eglSwapBuffers_special ... API_num` lines from the app PID — proof that
   the EGL surface is drawing frames. These are software-GPU throughput
   messages (level E) in the emulator, not errors.
4. **Screenshot**: HarmonyOS has no `screencap`/`input` shell commands; use
   `snapshot_display`:

```powershell
& $hdc shell snapshot_display -f /data/local/tmp/osg.jpeg
& $hdc file recv /data/local/tmp/osg.jpeg ".\osg.jpeg"
```

The picker shows three buttons (`PBR + Deferred`, `Earth + OSGB`,
`Gaussian Splatting`); a correct PBR screenshot shows the Sponza atrium with
IBL lighting inside the XComponent (not a black screen), and `返回` goes back
to the picker. `Earth + OSGB` needs network access to the NASA GIBS WMTS
server (`ohos.permission.INTERNET` is declared in `entry/src/main/module.json5`).
The first launch spends a few seconds unpacking ~100 MB into the
sandbox before the scene appears. Touch gestures (drag to orbit, pinch to zoom)
cannot be injected with `hdc shell input` on this emulator; they are tested by
hand in the DevEco emulator window or on a real device. For headless testing,
`aa start -a EntryAbility -b com.osgverse.harmonydemo --pi demo <0|1|2>`
invokes the same `startDemo()` path as the buttons (0=PBR, 1=Earth, 2=Gaussian).

## 8. Real-device testing and signing

The default HAP is unsigned. `hdc app install` and DevEco's Run configs accept
it for debugging, but installing on a released device requires signing:

1. In DevEco Studio open `File > Project Structure > Signing Configs`, sign in
   with a Huawei account and let DevEco generate the certificate (`.cer`),
   profile (`.p7b`) and key store (`.p12`).
2. Add the generated `signingConfigs` entry in `harmony/build-profile.json5`
   and reference it from the product's `signingConfig`.
3. Rebuild `assembleHap`; DevEco produces a signed HAP (no `-unsigned` suffix)
   that can be installed with `hdc app install` or by clicking Run in DevEco.

For the real device: enable Developer options and USB debugging, connect via
USB, confirm `hdc list targets` shows the device, then follow step 5. The
default `abiFilters` already include `arm64-v8a`, so no rebuild is needed for
an arm64 phone. Keep `runtimeOS: "HarmonyOS"` for HarmonyOS NEXT devices; for
pure OpenHarmony devices change it to `"OpenHarmony"` and rebuild.

## 9. Known pitfalls (see also root AGENTS.md)

- ABI mismatch is the most common install failure (code 9568347); rebuild the
  matching SDK with `OHOS_ABI` and re-stage the HAP.
- `Setup.sh HARMONY` requires Linux-host command-line tools. Mounting the
  Windows SDK under WSL (`/mnt/d/...`) fails at compiler detection: CMake looks
  for unsuffixed `clang` but the SDK only has `clang.exe`, and WSL interop does
  not translate CMake's POSIX include/sysroot paths for the Windows binaries.
- `chcp 65001` in `Setup.bat` consumes scripted stdin, so drive mode 6 via the
  `HARMONY` argument instead of piping a menu selection.
- `Setup.bat` used to return exit code 0 even when a build failed (the `endlocal`
  at `:exit` cleared `errorlevel`); it now captures the code before `endlocal`.
- On OHOS libc++ there is no floating-point `std::from_chars`; the BIM reader
  falls back to `std::strtod` under `__OHOS__`.
- Examples reference `graphicswindow_GLFW` and `tinyfd_*`; the OHOS build adds
  `GraphicsWindowGLFW_Fallback.cpp` and `tinyfiledialogs.c` to satisfy them.
- Build outputs are large (164 MB for the dual-ABI HAP); keep them out of Git.
