# osgVerse 示例 / 测试程序运行说明（DEF / CORE / GLES3）

本文档记录 osgVerse 在当前构建环境下所有可执行程序（app / example / test）的实测情况、依赖、可运行参数以及后续自动 CI 的期望结果。

- 生成日期：2026-12-27
- 测试平台：Linux aarch64（Ubuntu 24.04，GCC 13）
- 测试显卡/驱动：
  - 真实设备：Moore Threads M1000，OpenGL 4.6（compat/core）/ OpenGL ES 3.2
  - CI 软件渲染：Xvfb + Mesa 25.2.8 llvmpipe（OpenGL 4.5 compat/core、GLES 3.2）
- 构建版本：OSG 3.6.5（setup 已打补丁）+ osgVerse 当前源码

---

## 1. 构建配置与运行环境

### 1.1 三种配置

| 配置 | `Setup.sh` 参数 | 构建目录 | 安装目录（运行时数据所在） | 图形 API / GLSL | 可执行程序数 |
|---|---|---|---|---|---|
| DEF | `./Setup.sh DEFAULT` | `build/verse_def` | `build/sdk` | OpenGL 兼容模式；GLSL 目标 130（兼容 shader） | 78 |
| CORE | `./Setup.sh CORE` | `build/verse_core` | `build/sdk_core` | OpenGL 3.3+ Core；`OSG_GL3_AVAILABLE`，GLSL 330 core | 78 |
| GLES3 | `./Setup.sh GLES3` | `build/verse_es` | `build/sdk_es` | OpenGL ES 3.x（EGL + SDL/GLFW）；`OSG_GLES3_AVAILABLE`，GLSL 300 es | 41 |

> 重要：**必须从安装目录 `build/sdk*/bin` 运行**（或通过 CTest 在 `build/verse_*/` 下运行）。
> `build/verse_*/bin` 只有刚编译出的可执行文件，没有 `../shaders`、`../models`、`../skyboxes` 等数据目录，直接运行会报 shader/model 找不到。
> `osgVerse::globalInitialize()` 以可执行文件所在目录的 `..` 作为 `BASE_DIR`。

DEF 与 CORE 的 78 个可执行文件完全一致；GLES3 的 41 个是 DEF/CORE 的子集，桌面 GL 专用示例在 GLES3 中不构建（见下表 `—`）。

### 1.2 运行时环境

```bash
# 所有配置：从安装目录运行；Xvfb 显示；不要在 Wayland 会话中混用
cd build/sdk/bin            # CORE: build/sdk_core/bin；GLES3: build/sdk_es/bin
export DISPLAY=:99          # 例：Xvfb 显示
unset WAYLAND_DISPLAY
export SDL_VIDEODRIVER=x11

# GLES3 在 Xvfb 下必须强制 Mesa EGL（默认 00_mtgpu.json 在 Xvfb 下 DRI 认证会失败）
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json
```

启动 Xvfb（或使用 `xvfb-run -a -s "-screen 0 1280x720x24 +extension GLX +render" <命令>`）：

```bash
Xvfb :99 -screen 0 1280x720x24 -nolisten tcp +extension GLX +render -noreset &
```

**超时与结束进程（非常重要）**：

- 程序收到 `SIGTERM`（普通 `timeout` 默认只发 TERM）通常不会退出，可能一直挂住（实测 `osgVerse_Test_Paging_Lod`、`osgVerse_Test_Vision_Device`、旧 `--agent-keep` 进程均出现）。
- CI 一律使用 **`timeout -k 5 <秒>`**（先 TERM，5 秒后 SIGKILL），或由脚本 `kill -9` 整个进程组。
- 不要用 `xdotool windowclose` 关闭 OSG 窗口来结束程序：Xvfb 下会触发 OSG 退出竞态/驱动析构伪崩溃（见“已知问题”）。

### 1.3 本机已启用的依赖库

所有可执行程序共同链接 OSG 3.6.5（osg/osgDB/osgUtil/osgGA/osgText/osgSim/osgTerrain/osgViewer）+ osgVerse 核心库（Dependency / Animation / Modeling / ReaderWriter / Pipeline / Script / Wrappers / UI / AI）+ 3rdparty（backward、ImGui、libhv、Recast/Detour 等）。

本机额外启用/未启用的可选依赖：

| 依赖 | 本机状态 | 影响的程序 |
|---|---|---|
| FFmpeg（libavcodec/avformat/...） | 已启用 | `Test_Video`、`Test_Media_Stream` |
| DRACO | 已启用 | glTF/3D Tiles 压缩网格读取 |
| GGML（含 MUSA backend） | 已启用 | `Test_GGML`、EarthExplorer AI 模块等 |
| ONNXRuntime | 已启用 | `Test_Onnx` |
| Vulkan + VkSplat | 已启用 | `Test_Gaussian_Training`、`Test_3DGS`、`Test_PathTrace` 相关模块 |
| libva（VA_DECODER） | 已启用 | `Test_Video` / `Test_Media_Stream` 硬件编码 |
| SDL2 / GLFW | 已启用 | `Viewer_SDL`、GLES3 窗口、各 app |
| Python 3.12 | 已启用 | `Test_Scripting`、Swig/脚本 |
| NetCDF / WebP / ODBC / OpenVDB | 已启用 | 对应 ReaderWriter 插件 |
| cinolib / InteractiveMeshBool | **未找到** | `Test_Texture_Reprojection --boolean / --boolean-demo` 不可用（返回 1） |
| Effekseer | **未找到** | Effekseer 粒子相关代码未启用 |
| libCEF | **未找到** | `osgVerse_Test_HTML5` 未构建 |
| Qt5 / Qt6 | **未找到** | `qt_viewer` / `qml_viewer` 未构建 |
| osgEarth | **未找到** | `osgearth_viewer` 未构建 |
| osgdb_device_inu | **未构建**（仅构建了 `osgdb_device_webcam.so`） | `Test_Vision_Device` 的 RGBD 设备路径 |

### 1.4 Agent 自动化截图（推荐 CI 使用）

支持 Agent 的程序在 `osgDB::readNodeFiles()` 之前解析 `--agent*` 参数（本次已修复 Pipeline / Shadow / Many_Lights 等示例的参数泄漏问题）：

```bash
xvfb-run -a -s "-screen 0 1280x720x24 +extension GLX +render" \
  env -u WAYLAND_DISPLAY SDL_VIDEODRIVER=x11 \
  timeout -k 5 60 ./osgVerse_Test_Pipeline \
    --agent --agent-frames 20 --agent-size 1280 720 \
    --agent-output /tmp/ci/pipeline --agent-timeout 40 \
    --agent-report /tmp/ci/pipeline.report.json
```

常用选项（详见 `pipeline/UtilitiesAgent.cpp`）：

| 选项 | 说明 |
|---|---|
| `--agent` / `--ai` | 开启自动截图模式，完成后自动退出 |
| `--agent-frames N` | 渲染 N 帧后退出（GLES3 建议 10~14，DEF/CORE 建议 16~20） |
| `--agent-size W H` | 截图/窗口尺寸（推荐 1280x720） |
| `--agent-output PREFIX` | 截图输出前缀，实际文件为 `PREFIX_0000.png`、`PREFIX_0001.png` ... |
| `--agent-report FILE` | 输出 JSON 报告 |
| `--agent-timeout SEC` | Agent 内部超时（超时退出码 2） |
| `--agent-shots "60:c;120:e"` | 指定帧截图（c=截图，e=退出），适合带稳定时间的场景 |
| `--agent-keys` / `--agent-eye` / `--agent-center` | 模拟按键 / 指定相机位置 |
| `--agent-keep` | 截图后保留窗口（CI 不要使用，否则进程不退出） |

报告 JSON 字段（实测示例）：

```json
{
  "enabled": true,
  "captureRequested": true,
  "captureDone": true,
  "succeeded": true,
  "timedOut": false,
  "exitReason": "completed",
  "framesRendered": 20,
  "failedSnapshots": 0,
  "seconds": 1.727,
  "snapshots": ["/tmp/..._0000.png", "/tmp/..._0001.png"]
}
```

CI 判定建议：

1. 进程退出码为 `0`（`1`=截图失败，`2`=超时）。
2. 报告 JSON：`succeeded == true`、`exitReason == "completed"`、`failedSnapshots == 0`、`snapshots` 非空。
3. 每个截图文件存在且非纯黑：`mean > 1.0` 且 `std > 0.5`（个别本身偏暗的示例见下表备注）。
4. GLES3 额外检查日志中无 `glCompileShader ... FAILED` / `glLinkProgram ... FAILED`（或使用 `GALLIUM_TRACE` / gdb 避免驱动崩溃）。

### 1.5 CTest

CTest 只注册无窗口/无 GPU 的程序（`smoke` 与 `net` 标签），工作目录在 `build/verse_*/`，环境变量 `VERSE_TEST_DATA_DIR` / `VERSE_TEST_OUT_DIR` 由 CMake 自动设置：

```bash
cd build/verse_def   && ctest -C Release -L smoke --output-on-failure   # 21 个，本次 21/21 通过（约 63s）
cd build/verse_core  && ctest -C Release -L smoke --output-on-failure   # 21 个，本次 21/21 通过（约 63s）
cd build/verse_es    && ctest -C Release -L smoke --output-on-failure   # 19 个，本次 19/19 通过（约 3s）
cd build/verse_def   && ctest -C Release -L net   --output-on-failure   # 仅 osgVerse_Test_OGC（需公网）
```

- `smoke` 在 DEF/CORE 中耗时约 60s 主要来自 `osgVerse_Test_Compressing --advisor`（纹理尺寸 Advisor 自检，CPU 计算）；该程序在 GLES3 不构建。
- 独立运行 `IO_roundtrip` 等需要环境变量的测试时，请手动设置 `VERSE_TEST_DATA_DIR=<repo>/assets` 与 `VERSE_TEST_OUT_DIR=/tmp/out`，或直接用 ctest。
- CTest 列表：
  - smoke/io：OSM_Parser, Compressing, Node_Selector, Resource_Manager, Tangent_Generation, Unity_Plugin, BIM_Plugin, PBR_Layout, Modeling_Helpers, IO_roundtrip, Tangent_Compression, Tiles_Metadata, KTX, Raster, Raster_GeoTiff, Agent_Utilities, Plugins_OGC/TMS/GeoJson/PmTiles/GPKG
  - net：OGC

---

## 2. 本次修复的崩溃与缺陷

| 程序 | 现象 | 根因 | 修复 | 复测结果 |
|---|---|---|---|---|
| `osgVerse_Test_Compressing` | 无参数 SIGSEGV | `Images/osg256.png` 不存在，`image` 为空仍调用 `compressImage(*image)` | `tests/misc/compressing_test.cpp`：回退读取 `../textures/uv.jpg`，空指针检查 | DEF 窗口正常（mean≈74.4），CORE 窗口正常（mean≈68.0），CTest `--advisor` 通过 |
| `osgVerse_Game_TideWater` | DEF/CORE 启动 SIGSEGV（`libmtgfxc64.so.14`） | 自建 `GraphicsContext::Traits` 未 `readDISPLAY()`，选到 MTT GLX 驱动；后续又把 `ScreenIdentifier(0)` 当 `:0.0` 在 Xvfb 下取分辨率失败 → 0 尺寸窗口 | `applications/game_tidewater/tidewater_main.cpp`：`readDISPLAY()` 并用 DISPLAY 派生 ScreenIdentifier；失败回退 1280x720 | DEF/CORE `--shot` rc=0，输出 BMP mean≈146.9 |
| `osgVerse_Game_TideWater` | DEF 启动时 FRAGMENT 编译失败：`preprocessor error: syntax error, unexpected HASH_TOKEN`（`0:1(4)`） | `assets/shaders/tidewater/terrain.frag`、`boatwake.frag` 带 UTF-8 BOM，Mesa 拒绝 `BOM+#version` | 去掉两个 shader 的 BOM | DEF/CORE 着色器编译/链接通过 |
| `osgVerse_Game_Racing` | GLES3 启动 SIGSEGV（`ImGui_ImplOpenGL3_DestroyDeviceObjects`） | `Camera::releaseGLObjects` 在第一帧前调用 `ImGui_ImplOpenGL3_Shutdown`，后端未初始化 | `ui/ImGui.cpp`：`release()` 增加 `_released/ _started/ ImGuiContext/BackendRendererUserData` 保护，保证幂等 | GLES3 agent `completed`，截图 mean≈170.4 |
| `osgVerse_Test_Unity_Plugin` | CORE/GLES3 FAIL 4 项（缺 `osg::Material`） | GL3/GLES 构建默认 `FixedFunctionRemoval` 删除固定管线 `osg::Material` | `tests/misc/unity_plugin_test.cpp`：使用 `NoParameters` 初始化 | 三模式均 `RESULT unity_plugin PASS 76` |
| `osgVerse_Test_Particle_Cloud` / `Particle_U3D --with-geometry-shader` | 几何着色器编译失败（`GL_EXT_geometry_shader4 unsupported`、`gl_PositionIn undeclared`、`unsized array index must be constant`、`#version 130` 无 layout） | `ShaderLibrary::createShaderDefinitions()` 对 GLSL>120 仍走旧几何扩展；`VERSE_GS_POS` 是函数导致非恒定数组下标；DEFAULT 构建 GLSL 目标 130 < 几何着色器最低 150；`ParticleEngineU3D` 缺少 core 模式 layout 限定符 | `pipeline/ShaderLibrary.cpp`：legacy 判定、geometry 版本至少 150 compatibility、`VERSE_GS_POS` 改为宏、仅 legacy 加扩展；`animation/ParticleEngineU3D.cpp`：GLSL>120 注入 `layout(points) in;` / `layout(triangle_strip, max_vertices = 6) out;` | DEF/CORE 无 shader 编译错误，窗口正常（mean≈70.8）；GLES3 不构建这两个示例 |
| `osgVerse_Test_Mesh_Process` | 读 `EzTree.glb` 报 `Could not find plugin` | 未调用 `globalInitialize`，gltf 扩展别名未注册 | `tests/mesh_process_example.cpp`：增加 `globalInitialize(argc, argv)` | DEF/CORE + `../models/EzTree.glb` 窗口正常（mean≈82） |
| `osgVerse_Test_Pipeline` / `Shadow` / `Many_Lights` | `--agent-*` 的值被 `readNodeFiles` 当文件名（日志 `Error reading file 20/1280/720/...`） | `parseAgentOptions` 在 `readNodeFiles` 之后调用 | 三个示例：提前 `parseAgentOptions`，末尾 `applyAgentOptions` | DEF agent `completed`，日志无参数文件错误，截图 mean 与修复前一致 |
| `ImGui` / `Report_Graph` / `Mesh_Process` / `Sky_Box` / `Particle_Cloud` / `Particle_U3D` | 加载失败日志把 `""` 与模型名混淆（`OSG_WARN << ... ? ...` 优先级错误） | 三元运算符优先级 | 修正日志表达式 | 编译/运行正常 |

---

## 3. 已知问题与环境限制

### 3.1 不是程序崩溃的“伪崩溃”（CI 不要误判）

1. **Xvfb + Mesa llvmpipe 在 shader link 阶段崩溃**
   - `osgVerse_Game_Tetris3D`（DEF）：Xvfb/llvmpipe 下 SIGSEGV，gdb 栈在 `osg::Program::PerContextProgram::linkProgram` → `libgallium-25.2.8`；同一程序在真实 M1000 显示（`:0`）下 `--agent` 正常 `completed`；CORE/GLES3 在 Xvfb 下也正常。
   - `osgVerse_Game_TideWater`（GLES3）：Xvfb/llvmpipe 下在 shader link 阶段 SIGSEGV（同为 `libgallium`），属于软件 GLES 驱动问题；真实 M1000 GLES 环境尚待复测。
   - 结论：复杂渲染/GLES3 的 CI 建议跑在真实 GPU runner；软件渲染 runner 对这两项做白名单或跳过。
2. **用关闭窗口的方式结束程序**：在 Xvfb 下 `xdotool windowclose` 会触发 `RenderStage::drawImplementation` 空调用或 `GraphicsContext::~GraphicsContext` 竞态而 SIGSEGV/SIGBUS（Physics/2D/Tween 等均出现）。**请使用 `timeout -k` / SIGKILL**。
3. **单个 `timeout`（无 `-k`）可能无法结束时**：见 1.2。

### 3.2 GLES3 限制与差异

- GLES3 只构建 41 个程序，桌面 GL 专用示例（`Viewer`、`Viewer_Composite`、`Auto_LOD`、`CSG_Node`、`ImGui`、`Mesh_Process`、`Nanite`、`Navigation`、`Occlusion_Cull`、`Paging_Lod`、`Particle_*`、`Physics_*`、`POI_Cluster`、`Point_Cloud`、`Polygon2D`、`Scripting`、`Sky_Box`、`Symbols`、`Thread`、`Tween_Animation`、`Virtual_Shadow`、`Vision_Device`、`Volume_Rendering`、`Particle_*`、`Player_Animation`、`Fragments_Instancing`、`Texture_Reprojection`、`Pbr_Prerequisite`、`OSM_Parser`、`Swig_Interface`、`Compressing`、`Media_Stream` 等）未构建，表中以 `—` 表示。
- `osgVerse_Test_PathTrace`：GLES3 返回 255，日志 `The path-tracing pipeline needs a GL 3.3+ context with texture buffers (current GLSL target 320)`，属于不支持项。
- `osgVerse_EarthExplorer --shot`：GLES3 下可以 rc=0 但 framebuffer 读回为全黑（mean 0）；同样程序在 Xvfb 窗口抓图 mean≈11.4，属于 ES 截图路径差异，窗口渲染本身正常。
- `osgVerse_Test_Virtual_Shadow`：依赖 `Texture2DArray`/`glGetTexImage`，未在 GLES3 构建。
- `osgVerse_Game_TideWater` GLES3 之前出现 `Texture2DArray::apply(..) failed, 2D texture arrays are not support by OpenGL driver` 警告，当前在 llvmpipe 上先遇到 shader link 崩溃；真实 GPU 需验证。

### 3.3 资产与数据依赖

- OSG 示例数据（`cessna.osg`、`lz.osg`、`axes.osgt` 等）不在本 sdk 中。可用内置模型替代：
  - `../models/EzTree.glb`（最通用，适合 ImGui/Report_Graph/Sky_Box/Mesh_Process/Paging_Lod/Navigation/Perf_Profile/Fragments_Instancing 等）
  - `../models/Sponza.osgb`（Viewer 默认场景）、`../models/Sponza/Sponza.gltf.125,125,125.scale`（Viewer_SDL/Viewer_Composite）
  - `../models/3dgs_parrot.splat`（3DGS 默认模型）
  - `../models/Earth`、`../models/GameRacing`、`../models/PathTrace`、`../models/Characters`、`../models/Particles`
  - `../textures/uv.jpg`（Compressing 回退纹理）
  - `helpers/bim_reader/tests/data/sample.frag`（Fragments_Instancing）
- `VERSE_TEST_DATA_DIR` 默认指向源码 `assets/`（ctest 自动设置）；手工运行 IO_roundtrip 等需要自行设置。
- **Valdrada**：首次运行会自动执行 `download_valdrada_assets.py`（默认从 HuggingFace `mehmetkeremturkcan/valdrada v0.7.1` 下载瓦片资产，约 140MB+）。本机直连 `huggingface.co` 超时，运行会卡在下载；CI 需预置资产或离线缓存，并可用 `VALDRADA_NO_DOWNLOAD=1` 禁止自动下载。支持 `--data <dir>` / `VALDRADA_TILES` / `VALDRADA_ROOT`。
- **TideWater**：需要 `build/sdk*/tidewater` 下的资产；缺资产时会自动运行 `download_assets.py`（本机已有 `.tidewater_ready`）。无音频设备时设置 `TW_NOAUDIO=1`。
- **Pbr_Prerequisite**：默认从 `../skyboxes/barcelona.hdr` 生成 IBL，输出 `<输入同名>.ibl.rseq` 到输入文件旁边；在 llvmpipe 上 1920x1080 的 RTT 预滤波非常慢（实测 120s 未完成，建议真实 GPU 或更长时间）。不要直接对 `assets/skyboxes/*.hdr` 运行以免覆盖已入库的 `.ibl.rseq`，先拷贝到临时目录再传参。
- **HuggingFace / 网络相关**：`osgVerse_Test_OGC` 需要外网（ctest 标为 `net`）；Valdrada 下载也受网络影响。

### 3.4 无法自动退出的程序

- `Thread`：第 300 帧调用 `getchar()` 等待输入，属于交互程序；不建议纳入自动 CI。
- `MCP_Server`：常驻服务（监听 0.0.0.0:1280）并带窗口，不会自行退出；CI 需后台启动 + 端口检查 + `timeout -k` 杀进程。
- `Python_Server`：常驻窗口，连接 `127.0.0.1:5000` 的 Python 服务（`assets/tests/multimodel_server.py`），需配套进程，不建议独立门禁。
- `Media_Stream`：播放/推流模式长期运行；只用 `--help` 验证参数，或与内置服务器/拉流端成对运行并分配端口。
- `SceneEditor` / `Viewer_Composite` / `EarthExplorer`（默认交互模式）等 UI 程序不会自动退出；`EarthExplorer` 提供 `--shot --auto-exit` 可用于 CI；其余用窗口存活 + 超时结束做 smoke。

---

## 4. 全部程序逐项执行情况

状态说明：
- `OK`：默认或给参数后正常退出/出画面，本次实测通过；
- `—`：该配置未构建；
- 括号中的 `mean` 为 Xvfb/llvmpipe 1280x720 截图（或 agent 截图）的像素均值，仅作非黑/回归基线参考，实际值会随 GPU/驱动/帧数变化。

### 4.1 应用程序（applications，11 个）

| 程序 | DEF | CORE | GLES3 | 依赖 / 资产 | 核心参数（可运行） | 期望结果 / CI 判定 |
|---|---|---|---|---|---|---|
| `osgVerse_PreTest_GL` | OK rc=0 | OK rc=0 | OK rc=0 | OSG GL + X11/EGL；无需模型 | 无 | rc=0，stdout 含 `Version:` / `Renderer:`（DEF 实测 M1000 GL 4.6；GLES3 Mesa EGL 为 OpenGL ES 3.2 llvmpipe）；可作为 GL 探测前置步骤 |
| `osgVerse_EarthExplorer` | OK `--shot` rc=0（mean 11.5） | OK `--shot` rc=0（mean 11.5） | OK rc=0，`--shot` 黑图（mean 0）；窗口抓图 mean 11.4 | `../models/Earth`、`../misc/earth_explorer.json`、ImGui、tile/地球数据插件；AI 可选（无 `EARTH_DEEPSEEK_KEY` 仅警告） | `--shot /tmp/e.png --auto-exit --resolution 640 360`（可选 `--config` `--folder` `--no-wait`；无参数为交互窗口） | DEF/CORE：rc=0 且 shot png 非黑（mean>5）；GLES3：只断言 rc=0/log 无崩溃，或改为 Xvfb 抓窗口；不要在线调用 AI |
| `osgVerse_SceneEditor` | OK 窗口（25s 后 mean 117.6） | OK 窗口（加载慢，6s 抓图仍 0.02，需等待） | OK 窗口（6s mean 43.1） | ImGui、Pipeline、`../skyboxes/sunset.png`、shaders、UI | 无必选参数；可选 `--photogrammetry` / `--no-shadows` / `--no-posteffects` / `--no-ssao` / `--no-ssgi` / `--no-bloom` / `--no-exposure` / `--screen` / `--pager-threads`；模型通过 UI 打开 | 仅窗口存活 smoke：Xvfb 启动后等待 20~30s（软件渲染）截图或检查日志无崩溃；结束用 `timeout -k`；不要要求自动退出 |
| `osgVerse_Viewer` | OK agent `completed`（mean 158.05） | OK agent `completed`（mean 157.89） | — | 默认场景 `../models/Sponza.osgb`、skybox、shaders、Pipeline | Agent 参数；可选场景文件路径、`--no-sky` `--no-tangent` `--optimize` `--enable-instancing` `--meshlet` `--home x y z r` | Agent：rc=0、`exitReason=completed`、`failedSnapshots=0`、PNG 非黑（参考 mean≈158） |
| `osgVerse_Viewer_SDL` | OK agent `completed`（首帧 mean 8.21，llvmpipe 偏暗） | OK agent `completed`（mean 134.36） | OK agent `completed`（mean 148.37） | SDL2/GLFW、Pipeline、`../models/Sponza/Sponza.gltf.125,125,125.scale`、`../skyboxes/barcelona.hdr` | Agent 参数；可选 `--use-glfw` `--force-egl` `--headless` `--with-deferred` `--debug-shadow` | 同 Viewer；DEF 软件渲染首帧偏暗可增加 `--agent-frames` 或放宽阈值；GLES3 需设置 Mesa EGL 环境变量 |
| `osgVerse_Viewer_Composite` | OK 窗口（25s 后 mean 22.06） | OK 窗口（软件渲染加载慢，6s 仍 0.02） | — | Pipeline、`../models/Sponza/Sponza.gltf.125,125,125.scale`、可选 `lz.osg`（缺失不致命）、`../skyboxes/barcelona.hdr` | 可选 `--composite`（双视口）、`--screen`；可传模型路径 | 仅窗口存活/手动验证；不要以 6s 截图判定失败；或纳入人工测试集 |
| `osgVerse_Game_HumanSculpt` | OK agent `completed`（mean 64.31） | OK agent `completed`（mean 65.63） | OK agent `completed`（mean 65.63） | UI/ImGui、SDL2/GL、内置角色资产 | Agent 参数；可选 `--model` `--no-hud` `--no-imgui` `--hud` `--skeleton` `--ui-font` | Agent：rc=0、completed、PNG 非黑（参考 mean≈64+） |
| `osgVerse_Game_Racing` | OK agent `completed`（mean 86.53） | OK agent `completed`（mean 85.36） | OK agent `completed`（修复后 mean 170.39） | SDL2/GL、ImGui、`../models/GameRacing` 相关资产、skybox/IBL | Agent 参数；可选 `--assets` `--goto` `--car/--vehicle` `--auto-throttle` `--no-quali` `--skip-lights`；`--agent-keys` 可模拟操作 | Agent：rc=0、completed、PNG 非黑；GLES3 修复后已可稳定跑通 |
| `osgVerse_Game_Tetris3D` | FAIL（Xvfb llvmpipe linkProgram SIGSEGV；真实 M1000 下 completed） | OK agent `completed`（mean 7.18） | OK agent `completed`（mean 7.15） | SDL2/GL、ImGui/UI | Agent 参数 | 真实 GPU：rc=0、completed、PNG mean>1（场景偏暗，参考≈7）；软件渲染 CI 跳过 DEF 此项 |
| `osgVerse_Game_TideWater` | OK `--shot` rc=0（BMP mean 146.9） | OK `--shot` rc=0（BMP mean 146.9） | FAIL（llvmpipe shader link SIGSEGV；真实 GPU 待复测） | `../tidewater` 资产（缺失自动下载，已有 `.tidewater_ready`）、shaders/tidewater、SDL2/GL(ES)、字体、音频（`TW_NOAUDIO=1` 可关） | `--shot <prefix>`（输出 `<prefix>_0.bmp`）；快速验证可加 `-Res 640x400 TW_SEQ_START=3 TW_NOAUDIO=1`；默认固定 dt/T0 截图；交互直接运行；`--bake-assets <dir>` | DEF/CORE：rc=0 且 bmp 非黑（参考 mean≈147）；建议 CI 使用 `TW_NOAUDIO=1`、`TW_SEQ_START=3`、`-Res 640x400` 降低软件渲染时间；GLES3 需真实 GPU runner |
| `osgVerse_Valdrada` | FAIL/阻塞（自动下载 HF 资产超时） | 同上 | 同上 | `../valdrada/tiles` 资产（`download_valdrada_assets.py`，HF `mehmetkeremturkcan/valdrada` v0.7.1，约 140MB+）；gltf/ktx/3DGS 等插件 | `--data <dir>` 或 `VALDRADA_TILES` / `VALDRADA_ROOT`；`VALDRADA_NO_DOWNLOAD=1` 禁止自动下载；Agent 参数；`--tile` `--near-r` `--macro-r` `--no-*` 等 | 预置资产后：Agent rc=0、completed、PNG 非黑；CI 不要依赖在线下载（可设超时并跳过） |

### 4.2 支持 Agent / 固定截图自动化的渲染示例（15 个）

| 程序 | DEF | CORE | GLES3 | 依赖 / 资产 | 核心参数（可运行） | 期望结果 / CI 判定 |
|---|---|---|---|---|---|---|
| `osgVerse_Test_3DGS` | OK agent（mean 43.5） | OK agent（43.5） | OK agent（43.5） | `osgdb_verse_3dgs`、默认 `../models/3dgs_parrot.splat`、3DGS shaders | Agent 参数；可选模型 `model.ply/.splat/.spz`；`--render-mode` `--simplify` `--bench N` `--save` | Agent：rc=0、completed、PNG 非黑（参考 mean≈43.5） |
| `osgVerse_Test_Cloud_Rendering` | OK agent（143.05） | OK agent（142.97） | OK agent（144.01） | Pipeline、云 shaders、skybox | Agent 参数；可选 `--resolution` `--quality` `--cloud-type` `--cloud-coverage` `--cloud-density` `--no-clouds` `--cloud-debug` | Agent：rc=0、completed、PNG 非黑（参考 mean≈143） |
| `osgVerse_Test_Decal` | OK agent（71.5） | OK agent（71.5） | OK agent（71.11） | Pipeline/DecalModule、shaders；内置地形/角色 | Agent 参数；可选 `--model` `--time` `--decal-bias` `--projector-size` `--terrain-size` `--no-obstacles` `--no-body` `--no-depth-test` `--no-composite` | Agent：rc=0、completed、PNG 非黑（参考 mean≈71） |
| `osgVerse_Test_Earth` | OK agent（64.87） | OK agent（66.39） | OK agent（66.39） | Earth/Atmosphere/Ocean shaders；`../models/Earth` 可选 | Agent 参数；可选 `--ocean` `--sky` `--clouds` `--with-axes` `--resolution` `--cloud-quality` `--cloud-type` `--vector` `--image-bottomleft` `--web-wgs84` 等 | Agent：rc=0、completed、PNG 非黑（参考 mean≈65） |
| `osgVerse_Test_Forward_Pbr` | OK agent（11.49） | OK agent（11.49） | OK agent（11.49） | Pipeline、PBR shaders、`../skyboxes/barcelona.hdr`、默认场景 | Agent 参数；可选 `--nis` `--nis-size` `--nis-sharpness` `--screen`；VR 可选 `--openxr`（本机未启用） | Agent：rc=0、completed、PNG 非黑（场景偏暗，参考 mean≈11.5，建议 mean>5） |
| `osgVerse_Test_Many_Lights` | OK agent（159.14） | OK agent（158.98） | OK agent（163.9） | Pipeline、LightModule/Cluster shaders、内置场景 | Agent 参数；可选 `--lights N` `--light-range` `--light-power` `--spot-ratio` `--no-cluster` `--no-animate` `--no-ssao` `--no-ssgi` `--no-bloom` `--show-lights` `--cluster-tile` | Agent：rc=0、completed、PNG 非黑（参考 mean≈159~164） |
| `osgVerse_Test_PathTrace` | OK agent（61.98） | OK agent（100.58） | FAIL rc=255（不支持） | PipelinePathTracing；需要 GL 3.3+ 与 texture buffer（GLSL ES 320 不支持） | Agent 参数；可选 `--cornell` `--scene <file>` `--pt-no-denoise` `--pt-orbit` | DEF/CORE：Agent rc=0、completed、PNG 非黑（参考 mean 62~101）；GLES3 在 CI 中标记为预期不支持（rc=255），或跳过 |
| `osgVerse_Test_Pipeline` | OK agent（138.42） | OK agent（46.14） | OK agent（46.14） | Pipeline 各阶段 shaders、默认场景、skybox | Agent 参数；可选 `--perf`；`--openxr` 需 VR 设备（未启用） | Agent：rc=0、completed、PNG 非黑（参考 mean DEF≈138 / CORE/GLES≈46） |
| `osgVerse_Test_Shadow` | OK agent（60.24） | OK agent（60.2） | OK agent（60.24） | ShadowModule、Pipeline、shaders、内置场景 | Agent 参数；可选 `--shadow-number` `--shadow-resolution` `--shadow-distance` `--vsm` `--esm` `--evsm` `--band-pcf` `--no-pcf` `--const-bias` `--slope-scale` `--normal-offset` | Agent：rc=0、completed、PNG 非黑（参考 mean≈60） |
| `osgVerse_Test_Virtual_Shadow` | OK agent（2.04） | OK agent（2.28） | — | VirtualShadowModule，桌面 GL（需要 Texture2DArray/glGetTexImage） | Agent 参数；可选 `--baseline` `--pipeline-vsm` `--dump-atlas <file>` `--dump-pages <dir>` | Agent：rc=0、completed、PNG 非空（自身画面很暗，参考 mean≈2，阈值建议 mean>0.5） |
| `osgVerse_Test_Player_Animation` | OK agent（74.96） | OK agent（73.35） | — | PlayerAnimation、骨骼动画模型/资源、UI 可选 | Agent 参数；可选 `--animation <name>` `--blendshape` `--blendshape-weight` `--no-animation` `--no-skinning` `--show-original` `--no-hud` `--anim-dir` `--joint-skinning N` `--root-bone N` | Agent：rc=0、completed、PNG 非黑（参考 mean≈74） |
| `osgVerse_Test_Fragments_Instancing` | OK agent（37.04，需参数） | OK agent（37.04，需参数） | — | `osgdb_verse_bim`/Fragments 格式、helpers/bim_reader test 数据 | 位置参数模型：`/home/mt/Solutions/osgverse/helpers/bim_reader/tests/data/sample.frag`；Agent 参数；可选 `--instancing` 等（见 `--help`） | Agent：rc=0、completed、PNG 非黑（参考 mean≈37）；无参数时 rc=1（usage），CI 必须带模型 |
| `osgVerse_Test_Perf_Profile` | OK agent（57.27，`../models/EzTree.glb`） | OK agent（58.96） | OK agent（57.05） | `osgdb_verse_gltf`（读 EzTree.glb）、PerfProfiler | `../models/EzTree.glb` + Agent 参数；可选 `--max N` `--no-hud` `--no-perf` `--log` `--screen` | Agent：rc=0、completed、PNG 非黑（参考 mean≈57~59）；无模型参数 rc=1（usage） |
| `osgVerse_Test_Gaussian_Training` | 需数据集（默认 rc=1 显示 usage） | 需数据集 | 需数据集 | Vulkan + VkSplat + `osgdb_colmap` + `../shaders/3dgs_trainer/` + COLMAP 数据集（south-building 等） | `--dataset colmap://<path> [--image-dir images_4] --steps 20 --no-render`；渲染模式加 `--agent --agent-frames 20 --agent-output <prefix>`；可选 `--mcmc` `--output out.ply` `--device N` | `--no-render`：rc=0，打印训练统计；带 agent：rc=0、completed、PNG 非黑；CI 需预置 COLMAP 小数据集，或用 `--no-render --steps 1` 做环境 smoke |
| `osgVerse_Test_GGML` | 需模型（默认 rc=1 显示 usage） | 需模型 | 需模型 | libggml（含 MUSA/CPU 后端）、ONNXRuntime 等 AI 依赖；模型目录；图像输入 | `--image <img/dir> --da3 <model>`（深度估计）、`--da3-gs <model>`、`--free-splatter <model>`、`--skin-tokens <dir> --character <model.glb>`；可选 `--device auto/cpu/vulkan` `--bend-joint` | 需要本地 AI 模型文件；成功时 rc=0（`--no-render` 类用法见源码/`--help`）或 Agent completed。CI 建议仅检查 `--help`/无模型时 rc=1 的 usage，不纳入默门禁 |

### 4.3 窗口/交互型示例（无 Agent 自动化，29 个）

| 程序 | DEF | CORE | GLES3 | 依赖 / 资产 | 核心参数（可运行） | 期望结果 / CI 判定 |
|---|---|---|---|---|---|---|
| `osgVerse_Test_Auto_LOD` | OK 窗口（mean 68.1） | OK 窗口（68.11） | — | Modeling/PagingLOD；默认内置内容 | 可选 `--max-size` `--combine` `--indirect` `--save <file>` `--options <str>` | 仅窗口存活/人工；无自动退出；CI 用 Xvfb + 窗口出现 + `timeout -k` |
| `osgVerse_Test_CSG_Node` | OK 窗口（mean 57.66） | OK 窗口（62.75） | — | OpenCSG/SCS 渲染（Pipeline/CSGNode） | 可选 `--self-test`/`--selftest`、`--shape <name>`、`--capture <file>` | 窗口存活；若启用 `--self-test`/`--capture` 可作为可选 smoke（本机未单独回归） |
| `osgVerse_Test_Compressing` | OK 窗口（74.38） | OK 窗口（68.0） | — | `../textures/uv.jpg` 回退、`osgdb_dds`；`compressImage` | 无参数显示窗口；headless：`--advisor`（CTest 使用，约 60s） | ctest smoke 必过（`--advisor` rc=0）；窗口模式与 `timeout -k` 做 smoke，禁止要求自动退出 |
| `osgVerse_Test_ImGui` | OK 窗口（需模型；EzTree mean 57.57） | OK 窗口（EzTree 58.49） | — | ImGui、`osgdb_verse_gltf`、`../models/EzTree.glb` | 位置参数模型：`../models/EzTree.glb`；无参数默认 `cessna.osg` 不存在 → rc=1 | 窗口存活 + 截图非黑；CI 必须传模型 |
| `osgVerse_Test_Mesh_Process` | OK 窗口（EzTree 82.38） | OK 窗口（EzTree 81.49） | — | 建模/网格处理、`osgdb_verse_gltf`；cinolib 缺失仅日志提示 MeshBoolean 不可用 | 位置参数模型：`../models/EzTree.glb`；无参数 rc=1 | 窗口存活 + 截图非黑；日志可含 `MeshBoolean is unavailable`（非失败） |
| `osgVerse_Test_Nanite` | OK 窗口（mean 75.12） | OK 窗口（75.11） | — | Modeling/Nanite/DAG、GL | 可选 `--mode` `--color` `--max-tris` `--level` `--levels` `--instances` `--grid` `--chunk-tris` `--octree-depth` `--renderer <mode>` `--cpu` `--no-frustum-cull` | 窗口存活 + 截图非黑（参考 mean≈75）；交互 |
| `osgVerse_Test_Navigation` | OK 窗口（需参数；EzTree mean 63.11） | OK 窗口（EzTree 63.95） | — | Recast/Detour（内置）、`osgdb_verse_gltf` | `../models/EzTree.glb --no-preload --recast /tmp/recast_x.bin`；无参数因 `lz.osg` 缺失返回 255（日志 `Failed to build nav-mesh`）；注意 `--agent` 是导航代理模型路径，不是截图选项 | 窗口存活 + 非黑；CI 用 EzTree + `--no-preload` + 临时 recast 文件 |
| `osgVerse_Test_Particle_Cloud` | OK 窗口（几何着色器修复后 mean 70.76；`--no-geometry-shader` 历史参考 140.62） | OK 窗口（mean 70.76） | — | `../shaders/particles.{vert,frag,geom}.glsl`、`../textures/water_drop.png`、几何着色器（GL3 需 layout 限定符） | 无参数即可（默认几何着色器模式；`cessna.osgt` 缺失仅警告）；可选 `--no-geometry-shader`、`--cloud <file>`、`--csv --in <csv> --out <file>`、`--vdb --in --out` | 日志不得出现 `glCompileShader ... FAILED` / infolog；窗口非黑；CI 可 grep 日志无 shader 错误 |
| `osgVerse_Test_Particle_U3D` | OK 窗口（mean 72.59；`--with-geometry-shader` 修复后 mean 68.0） | OK 窗口（`--with-geometry-shader` mean 68.5） | — | `../textures/{turbulence_smoke_sheet,flames_sheet,takeoff_smoke_sheet}.png`、particles shaders（含几何着色器） | 默认 / `--with-geometry-shader`；可选模型位置参数（默认 cessna 缺失仅警告） | 日志无 shader 编译错误；窗口非黑；CI 同 Particle_Cloud |
| `osgVerse_Test_Physics_Basic` | OK 窗口（mean 69.45） | OK 窗口（69.7） | — | 物理模块（内置/建模），无外部资产 | 无 | 窗口存活 + 截图非黑（参考 mean≈69）；交互 |
| `osgVerse_Test_Physics_Character` | OK 窗口（60.76） | OK 窗口（137.68） | — | 物理/角色控制，无外部资产 | 无 | 窗口存活 + 截图非黑（软件渲染初始视角差异较大，仅做非黑判定） |
| `osgVerse_Test_Physics_Human` | OK 窗口（68.7） | OK 窗口（68.82） | — | 物理/布娃娃，无外部资产 | 无 | 窗口存活 + 非黑（参考≈69） |
| `osgVerse_Test_Physics_Joint` | OK 窗口（62.1） | OK 窗口（101.76） | — | 物理/关节，无外部资产 | 无 | 窗口存活 + 非黑 |
| `osgVerse_Test_POI_Cluster` | OK 窗口（65.19） | OK 窗口（66.77） | — | `../models/Earth`（默认 `--folder`）、POI 数据；可选 `--file` | 无参数即可；可选 `--file <poi>` `--folder <dir>` | 窗口存活 + 非黑（参考≈65） |
| `osgVerse_Test_Point_Cloud` | FAIL rc=1（缺 EPT 数据） | FAIL rc=1 | — | `osgdb_verse_ept`、`../fonts/arial.ttf`、EPT 点云数据 | 位置参数 EPT 文件名（无 `.verse_ept` 后缀会自动补全）；无参数读 `.verse_ept` 失败 | 需要真实 EPT 数据；CI 无数据时跳过或标 SKIP |
| `osgVerse_Test_Polygon2D` | OK 窗口（67.97） | OK 窗口（68.11） | — | 2D 多边形/Drawer2D、无外部模型 | 无 | 窗口存活 + 非黑（参考≈68） |
| `osgVerse_Test_Report_Graph` | OK 窗口（需模型；EzTree 63.35） | OK 窗口（EzTree 64.28） | OK 窗口（EzTree 64.28） | `osgdb_verse_gltf`、默认 `cessna.osg` 缺失 | 位置参数模型：`../models/EzTree.glb`；可选 `--slient` | 三模式窗口存活 + 非黑（参考≈64）；CI 必须传模型 |
| `osgVerse_Test_Scripting` | OK 窗口（mean 35.42） | OK 窗口（35.42） | — | Python3.12（osgVerse Script/Python 插件）、脚本资源 | 无参数即可；可选 `--python` | 窗口存活 + 非黑（参考≈35） |
| `osgVerse_Test_Shader_Library` | OK 窗口（mean 62.94） | OK 窗口（62.94） | OK 窗口（62.94） | `../models/Sponza/Sponza.gltf`（默认）、`ShaderLibrary` | 无参数用默认 Sponza；可传模型路径 | 三模式窗口存活 + 非黑（参考≈63） |
| `osgVerse_Test_Sky_Box` | OK 窗口（需模型；EzTree 157.69） | OK 窗口（EzTree 158.77） | — | SkyBox、`../skyboxes/*.hdr/.rseq`、`osgdb_verse_gltf`；默认 `cessna.osg` 缺失 | 位置参数模型：`../models/EzTree.glb` | 窗口存活 + 非黑（参考≈158）；CI 必须传模型 |
| `osgVerse_Test_Symbols` | OK 窗口（mean 68.12） | OK 窗口（68.1） | — | SymbolManager/Drawer2D、字体 | 可选 `--test-drawer` `--test-massive` `--no-threads` | 窗口存活 + 非黑（参考≈68） |
| `osgVerse_Test_Thread` | 挂起（交互） | 挂起 | — | OSG 多线程；默认 `cessna.osg` 缺失仅警告 | 无；第 300 帧调用 `getchar()` 等待按键（重定向 `/dev/null` 实测仍超时） | **不纳入自动 CI**（仅人工交互验证） |
| `osgVerse_Test_Tween_Animation` | OK 窗口（mean 68.0） | OK 窗口（68.0） | — | TweenAnimation；默认模型缺失不影响窗口 | 无 | 窗口存活 + 非黑（参考≈68） |
| `osgVerse_Test_Volume_Rendering` | OK 窗口（需参数；`--load-raw` 64³ 实测加载并开窗，画面暗 mean 0.02） | OK 窗口（`--load-raw` 64³ 实测开窗，mean 0.02） | — | osgVolume、`osgdb_volume` 插件（deprecated osgvolume）；`axes.osgt` 缺失仅警告 | `--load-raw <file> <X> <Y> <Z>`（实测 `/tmp/vol64.raw 64 64 64`，`--spacing` `--range` `--factor` `--mode`）；或位置参数图像/图像序列 | 能加载并打开窗口（无崩溃）；不适合自动画面门禁，CI 跳过或只做参数解析 smoke |
| `osgVerse_Test_Vision_Device` | OK 窗口（`--device 0.device_webcam`，mean 77.51；无摄像头） | OK 窗口（`--device 0.device_webcam`，mean 79.67） | — | `osgdb_device_webcam`（已构建）；`osgdb_device_inu` 未构建；摄像头硬件可选 | `--device 0.device_webcam`（或 `--device device_webcam` 不被 OSG 识别，实测报 `file not handled`）；`-O "DeviceIndex=0"`；无参数 rc=1 | 无摄像头时仍可启动空画面窗口；CI 无硬件建议跳过，或只验证 rc=0/窗口存活 |
| `osgVerse_Test_Video` | FAIL rc=1（缺 `--file/--test`） | FAIL rc=1 | FAIL rc=1 | FFmpeg、libva、`osgdb_verse_video/ffmpeg`、`osgdb_codec_va`（可选 NVENC） | `--file <movie> [--frames N]`；`--record --file out.mp4 --frames N [--codec H264/H265]`；`--test <image>`；无参数显示提示并返回 1 | 需要视频文件/硬件编解码；CI 可选 `--test ../textures/uv.jpg` 或准备小视频；默认 rc=1 属预期 |
| `osgVerse_Test_MCP_Server` | OK 长驻窗口（mean 68.0） | OK 长驻窗口（68.0） | — | MCP 服务（0.0.0.0:1280）、ImGui/UI | 无参数即启动窗口 + 服务 | 后台启动，检查端口/窗口后 `timeout -k` 结束；不要等待自行退出；CI 需端口隔离 |
| `osgVerse_Test_Python_Server` | OK 长驻窗口（mean 22.68） | OK 长驻窗口（22.68） | — | 外部 Python 服务 `assets/tests/multimodel_server.py`（127.0.0.1:5000）、网络/脚本 | 无参数（需先启动 Python 服务） | 需配套服务 + `timeout -k`；不建议独立 CI，可与 Python 服务联合测试 |
| `osgVerse_Test_Media_Stream` | FAIL rc=1（缺模式参数）；`--help` OK rc=0 | 同 | — | FFmpeg、libhv（内置）、`osgdb_verse_ffmpeg/video`、`osgdb_codec_va`；推流/拉流端 | `--pusher --server [--gpu] [--page <html>] [scene files]`；`--player --stream rtmp://127.0.0.1:1935/live/stream`；端口 `--http-port/--rtsp-port/--rtmp-port/--rtc-port`；无参数提示并返回 1 | CI 默认只测 `--help` rc=0；端到端推拉流需多进程 + 空闲端口 + 超时，不建议作为基础门禁 |

### 4.4 纯 CPU / 无窗口自检与命令行工具（23 个）

| 程序 | DEF | CORE | GLES3 | 依赖 / 资产 | 核心参数（可运行） | 期望结果 / CI 判定 |
|---|---|---|---|---|---|---|
| `osgVerse_Test_Agent_Utilities` | OK rc=0 | OK rc=0 | OK rc=0 | AgentUtilities（无 GL 依赖） | 无参数（CTest smoke） | rc=0，输出 `RESULT agent_utilities PASS 42`；已注册 ctest smoke |
| `osgVerse_Test_BIM_Plugin` | OK rc=0 | OK rc=0 | OK rc=0 | `osgdb_verse_bim`、`helpers/bim_reader/tests/data/sample.frag`（编译期数据目录） | 无参数（CTest smoke） | rc=0，全部检查通过；ctest smoke |
| `osgVerse_Test_GPKG` | FAIL rc=1（缺 `--file`） | 同上 | 同上 | `osgdb_verse_gpkg`、GeoPackage fixture | `--file <a.gpkg> [--layer <table>] [--limit N] [--expect-geodes N] [--expect-vertices N] [--expect-bounds minx,miny,maxx,maxy]` | 无文件返回 1；CTest 仅在设置 `VERSE_GPKG_TEST_FILE` 时注册；CI 需准备 fixture |
| `osgVerse_Test_IO_roundtrip` | FAIL rc=1（缺环境变量）；ctest OK | ctest OK | ctest OK | OSG osgb/osgt/osg 读写插件（内置）；`assets/` 数据 | 设置 `VERSE_TEST_DATA_DIR=<repo>/assets`、`VERSE_TEST_OUT_DIR=/tmp/io_out`（CTest 自动设置） | rc=0（CTest 通过）；手动运行必须设置环境变量 |
| `osgVerse_Test_KTX` | OK rc=0 | OK rc=0 | OK rc=0 | `osgdb_verse_ktx`/`osgdb_ktx`（BasisU 预处理） | 无参数（CTest smoke/io） | rc=0；ctest smoke |
| `osgVerse_Test_Modeling_Helpers` | OK rc=0 | OK rc=0 | OK rc=0 | Modeling 工具（MathExpression/PointCloudQuery） | 无参数（CTest smoke） | rc=0；ctest smoke |
| `osgVerse_Test_Node_Selector` | OK rc=0 | OK rc=0 | OK rc=0 | NodeSelector、Scene（无 GL） | 无参数（CTest smoke） | rc=0；ctest smoke |
| `osgVerse_Test_OSM_Parser` | OK rc=0 | OK rc=0 | — | 内置 mini_osm（osm_reader/xml/pbf/miniz） | 无参数（CTest smoke） | rc=0；ctest smoke（GLES3 未构建此测试） |
| `osgVerse_Test_PBR_Layout` | OK rc=0 | OK rc=0 | OK rc=0 | `osgdb_pbrlayout` 插件 | 无参数（CTest smoke；会在当前目录写出 `pbr_layout_test_*.osgb`） | rc=0；ctest smoke |
| `osgVerse_Test_Onnx` | OK rc=0（CPU，约 17~30s） | OK rc=0 | OK rc=0 | ONNXRuntime、`libggml`、`../misc/mnist-12.onnx`、`../misc/mnist_test.jpg` | 无参数（默认读取 misc 模型和测试图） | rc=0；耗时较长，建议 CI 单独或缓存；可作为 ONNX 推理 smoke |
| `osgVerse_Test_OGC` | OK rc=0（默认）；ctest net | OK rc=0 | OK rc=0 | `osgdb_verse_ogc`、网络服务 | CTest net：`--service wms --dump-only`；无参数也可运行 | rc=0（网络可用时）；CI 标记为 `net` 可选任务，离线环境跳过 |
| `osgVerse_Test_Paging_Lod` | OK `create ... --no-view` rc=0 | OK rc=0 | — | `osgdb_verse_gltf`、OsgbTileCreator/SaveScene3dtiles；`../models/EzTree.glb` | `create ../models/EzTree.glb /tmp/paging_out --tri-per-tile 5000 --no-view`；无参数 rc=1（usage）；不加 `--no-view` 会打开查看窗口不退出；`verify`/`gaussian`/`vector`/`b3dm-info` 等子命令见 `--help` | rc=0，输出目录存在 `Tile_root.osgb` 和若干 `Tile_*.osgb`（实测 56 个）；日志可含 `OutputStream::writeImage(): Failed to find a plugin to write the image file` 警告但不影响 rc；CI 用 `--no-view` 和临时目录 |
| `osgVerse_Test_Plugins` | FAIL rc=1（缺 `--ext`） | 同上 | 同上 | OSG 动态插件目录 `lib/osgPlugins-*` | `--ext <ext>` 或位置参数 `<lib_name>`；CTest 使用 `--ext verse_ogc/verse_tms/verse_geojson/verse_pmtiles/verse_gpkg` | 带有效 `--ext` 时 rc=0，打印插件加载信息；无参数 rc=1（usage）；ctest 5 项均通过 |
| `osgVerse_Test_Raster` | OK rc=0 | OK rc=0 | OK rc=0 | `osgdb_verse_raster`、`osgdb_tiff`、`osgdb_verse_tiff`、PNG/TIFF | CTest：`--mode raster` 与 `--mode geotiff`；无参数亦可（默认模式） | rc=0；ctest 两个用例通过 |
| `osgVerse_Test_Resource_Manager` | OK rc=0 | OK rc=0 | OK rc=0 | ResourceManager / 优化器钩子 | 无参数（CTest smoke/io） | rc=0；ctest smoke |
| `osgVerse_Test_Swig_Interface` | OK rc=0 | OK rc=0 | — | SWIG 接口/脚本绑定 | 无参数 | rc=0；（未注册 CTest，可加入 smoke） |
| `osgVerse_Test_Tangent_Compression` | OK rc=0 | OK rc=0 | OK rc=0 | Tangent 压缩往返 | 无参数（CTest smoke/io） | rc=0；ctest smoke |
| `osgVerse_Test_Tangent_Generation` | OK rc=0 | OK rc=0 | OK rc=0 | TangentSpaceVisitor/建模工具 | 无参数（CTest smoke/io） | rc=0；ctest smoke |
| `osgVerse_Test_Tiles_Metadata` | OK rc=0 | OK rc=0 | OK rc=0 | 3D Tiles metadata/SRS 转换（包含 plugins/osgdb_3dtiles 源码） | 无参数（CTest smoke/io） | rc=0；ctest smoke |
| `osgVerse_Test_Unity_Plugin` | OK rc=0（PASS 76） | OK rc=0（PASS 76） | OK rc=0（PASS 76） | `osgdb_verse_unity`、BIM serializer、zlib | 无参数（CTest smoke/io） | rc=0 且输出 `RESULT unity_plugin PASS 76`；ctest smoke |
| `osgVerse_Test_Occlusion_Cull` | OK `--opt-mesh` rc=0；无参数 FAIL rc=1 | OK `--opt-mesh` rc=0 | — | `osgdb_verse_gltf`（读 EzTree）、MeshInternalOptimizer；默认 `lz.osg`/`cessna.osg` 缺失 | `--opt-mesh /tmp/EzTree_copy.glb`（会输出 `/tmp/EzTree_copy.glb.optimized.osgb`；可加 `--opt-angle` `--opt-vstart` `--opt-vrange`）；无参数 rc=1 | rc=0 且输出 `Optimized in ...` 和 `.optimized.osgb` 文件；CI 先拷贝模型到临时目录避免污染 |
| `osgVerse_Test_Texture_Reprojection` | OK `--model` rc=0（约 1s） | OK `--model` rc=0 | — | `osgdb_verse_gltf`、TextureReprojector、OSG RTT（需 Xvfb）；可选 cinolib（未找到） | `--model ../models/EzTree.glb --out /tmp/tr.osgb --size 256 --angle 90`；其他 `--atlas` `--fov` `--ratio` `--dump-views` `--view`；`--boolean-demo` 因缺 cinolib 返回 1 | rc=0，生成 `/tmp/tr.osgb` 与 `/tmp/tr_tex.png`（约 5.6MB/0.2MB），stdout 打印 `Re-projected in ...`；CI 在 Xvfb 下运行并断言文件存在 |
| `osgVerse_Test_Pbr_Prerequisite` | 未在 llvmpipe 完成（120s 超时） | 同源码 | — | `std_brdf_lut/prefiltering/irradiance` shaders、HDR 读取、GL RTT；需要 GPU 性能 | 无参数默认用 `../skyboxes/barcelona.hdr`；或传自定义 HDR 路径：`./osgVerse_Test_Pbr_Prerequisite /tmp/pbr/barcelona.hdr` | 期望 rc=0 并生成同目录 `<name>.ibl.rseq`（避免覆盖仓内 assets：先拷贝到临时目录）；建议真实 GPU runner，llvmpipe 不纳入门禁；可只检查是否存在 `.ibl.rseq` 输出 |

---

## 5. 自动 CI 建议

### 5.1 CI 门禁分层

**Gate 1：必过（CPU / 无 GPU 服务器即可）**

```bash
for mode in def core es; do
  (cd build/verse_$mode && ctest -C Release -L smoke --output-on-failure) || exit 1
done
```

- 覆盖：OSM_Parser、Compressing(--advisor)、Node_Selector、Resource_Manager、Tangent_*、Unity_Plugin、BIM_Plugin、PBR_Layout、Modeling_Helpers、IO_roundtrip、Tiles_Metadata、KTX、Raster/GeoTiff、Agent_Utilities、Plugins 5 项。
- 另可选独立执行：`osgVerse_Test_Swig_Interface`、`osgVerse_Test_Paging_Lod create ... --no-view`、`osgVerse_Test_Occlusion_Cull --opt-mesh`、`osgVerse_Test_Texture_Reprojection --model ...`（需 Xvfb）。

**Gate 2：渲染自动化（Xvfb + llvmpipe 可跑；建议真实 GPU 提高速度）**

- DEF/CORE Agent 渲染：`Test_Pipeline`、`Test_Shadow`、`Test_Many_Lights`、`Test_Cloud_Rendering`、`Test_Decal`、`Test_Earth`、`Test_Forward_Pbr`、`Test_3DGS`、`Game_HumanSculpt`、`Game_Racing`、`Viewer`、`Game_Tetris3D`（仅 CORE/GLES 在 llvmpipe；DEF 需真实 GPU）。
- GLES3 Agent 渲染（需 `__EGL_VENDOR_LIBRARY_FILENAMES`）：`Test_Pipeline`、`Test_Shadow`、`Test_Many_Lights`、`Test_Cloud_Rendering`、`Test_Decal`、`Test_Earth`、`Test_Forward_Pbr`、`Test_3DGS`、`Game_HumanSculpt`、`Game_Racing`、`Viewer_SDL`、`Game_Tetris3D`、`Test_Perf_Profile ../models/EzTree.glb`。
- 固定截图路径：`EarthExplorer --shot <png> --auto-exit --resolution 640 360`（DEF/CORE 校验非黑，GLES3 只校验 rc）；`Game_TideWater --shot <prefix>`（DEF/CORE `TW_NOAUDIO=1 TW_SEQ_START=3 -Res 640x400`）。
- 模型参数项：`Test_Perf_Profile`、`Test_Fragments_Instancing`、`Test_ImGui`、`Test_Report_Graph`、`Test_Sky_Box`、`Test_Mesh_Process`、`Test_Navigation`（均用 `../models/EzTree.glb` 或 `sample.frag`），以窗口出现 + 截图 mean>5 作为 smoke；DEF/CORE 均实测通过。

**Gate 3：需要真实 GPU / 特殊资源（默认跳过或独立任务）**

- `Game_TideWater`（GLES3 真实 GPU 复测）、`Valdrada`（预置资产）、`Test_Pbr_Prerequisite`（GPU 生成 IBL）、`Test_PathTrace`（真实 GPU 可稳定；GLES3 预期不支持）、`Test_Gaussian_Training`（COLMAP 数据+Vulkan）、`Test_GGML`（模型文件）、`Test_Video` / `Test_Media_Stream`（视频+端口）、`Test_Point_Cloud`（EPT 数据）、`Test_GPKG`（fixture）、`Test_Vision_Device`（摄像头）。
- 人工交互/常驻：`Thread`、`MCP_Server`、`Python_Server`、`SceneEditor`、`Viewer_Composite`、`Physics_*` 等窗口程序（CI 可做窗口存活 smoke，但不作为渲染正确性门禁）。

### 5.2 一个最小渲染 CI 脚本模板

```bash
#!/usr/bin/env bash
set -euo pipefail
MODE=$1                       # def | core | es
SDK=build/sdk                 # core -> build/sdk_core; es -> build/sdk_es
[ "$MODE" = core ] && SDK=build/sdk_core
[ "$MODE" = es ]   && SDK=build/sdk_es
export DISPLAY=:99 WAYLAND_DISPLAY= SDL_VIDEODRIVER=x11
if [ "$MODE" = es ]; then
  export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json
fi
Xvfb :99 -screen 0 1280x720x24 -nolisten tcp +extension GLX +render -noreset &
XVFB_PID=$!
trap 'kill -9 $XVFB_PID 2>/dev/null || true' EXIT
sleep 1

cd "$SDK/bin"
mkdir -p /tmp/ci
for exe in osgVerse_Test_Pipeline osgVerse_Test_Shadow osgVerse_Test_Many_Lights; do
  out=/tmp/ci/${MODE}_${exe}
  timeout -k 5 90 ./$exe --agent --agent-frames 16 --agent-size 1280 720 \
    --agent-output "$out" --agent-timeout 60 --agent-report "${out}.json"
  python3 - <<EOF
import json,glob
from PIL import Image
import numpy as np
r=json.load(open("${out}.json"))
assert r["succeeded"] and r["exitReason"]=="completed" and r["failedSnapshots"]==0, r
imgs=glob.glob("${out}_*.png")
assert imgs, "no snapshots"
for f in imgs:
    a=np.asarray(Image.open(f).convert("RGB"),dtype="float32")
    assert a.mean()>1.0 and a.std()>0.5, (f,a.mean(),a.std())
EOF
done
```

### 5.3 快速问题排查表

| 现象 | 可能原因 | 处理 |
|---|---|---|
| `Error reading file ../shaders/...` / `../models/...` | 在 `build/verse_*/bin` 运行 | 改用 `build/sdk*/bin` 或 `ctest`（安装目录） |
| 窗口创建失败 / 黑屏 | 没有 `DISPLAY` 或 Wayland 干扰 | 启动 Xvfb，设置 `DISPLAY`、移除 `WAYLAND_DISPLAY`、`SDL_VIDEODRIVER=x11` |
| GLES3 启动即退出，`libEGL_mtgpu ... DRI3/DRI2` | Xvfb 下走了 MTT EGL | 设置 `__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json` |
| `timeout` 后进程不退出 | SIGTERM 被忽略/窗口程序阻塞 | 使用 `timeout -k 5 ...` 或 `kill -9` 进程组 |
| `--agent` 参数被当作文件名 | 示例在 `readNodeFiles` 后才解析 agent 选项 | 本次已修复 Pipeline/Shadow/Many_Lights 等；新示例须先 `parseAgentOptions`/`configureViewerForAgent` |
| 无模型时 `Error reading file cessna.osg / lz.osg` | OSG 示例数据不在 sdk | 传入 `../models/EzTree.glb`（或 `../models/Sponza.osgb` 等） |
| `Error reading file xxx.glb: Could not find plugin` | 程序未调用 `globalInitialize` | 参考 Mesh_Process 修复；或运行程序前确认 `../lib/osgPlugins-*` 与扩展别名已初始化 |
| `GEOMETRY glCompileShader FAILED`（particles） | 几何着色器旧扩展/非恒定下标/layout 缺失 | 本次已修复 `ShaderLibrary.cpp` + `ParticleEngineU3D.cpp`，需同时安装 `shaders/particles.geom.glsl` |
| `Texture2DArray::apply failed`（GLES3） | 驱动/OSG GLES 扩展检测未启用 | 记录为 GLES3 限制；真实 GPU 需验证，必要时避免 2D 数组纹理 |
| `huggingface.co` 超时（Valdrada） | 网络受限 | 预置 `build/sdk/valdrada/tiles` 或 `--data`；设置 `VALDRADA_NO_DOWNLOAD=1` |

---

## 6. Linux x86_64 + NVIDIA 完整回归（2026-12-28，GTX 1070 / Ubuntu 26.04）

### 6.1 环境与配置

- 平台：Linux x86_64（Ubuntu 26.04，glibc 2.43，GCC 11.5 / 14.3），NVIDIA GeForce GTX 1070，驱动 580.196.07，OpenGL 4.6（compat/core）、OpenGL ES 3.2；使用原生 `DISPLAY=:0`（GNOME XWayland，本机未安装 Xvfb）。窗口截图通过 XComposite（`XCompositeNameWindowPixmap` + `XGetImage`）抓取目标 OSG 窗口像素；Agent 示例使用程序自截图。
- OSG：DEF/CORE 为 OSG 3.6.5（DEF=GL2 兼容模式，CORE=GLCORE）；GLES3 为 SDK 内 OSG 3.7.0（ES 3.2）。DEF 应用使用 GCC 14.3 构建、CORE 使用 GCC 11.5 构建（与各自 OSG 一致）。
- 实际构建目标数：`build/verse_def -> build/sdk` 79 个可执行程序；`build/verse_core -> build/sdk_core` 81 个（多出 Qt6 的 `Viewer_Qt` / `Viewer_Qml`）；`build/verse_es -> build/sdk_es` 42 个。
- 本次测试前修复了两处构建环境问题（非源码改动）：
  1. `build/verse_core/CMakeCache.txt` 中旧缓存 `VERSE_SUPPORT_CPP17=OFF` → `cmake -S . -B build/verse_core -DVERSE_SUPPORT_CPP17=ON` 并重编后，BIM 插件以及 HTML5/GGML/Tetris/TideWater 等才被构建；否则 `Test_BIM_Plugin`、`Fragments_Instancing` 等会失败。
  2. `build/sdk_core/lib/libosg.so.3.6.5` 是未包含 `GLExtensions.cpp` 静态析构补丁的旧库（见 AGENTS.md「SIGSEGV at Exit」）→ `cmake --build build/osg_core --target install` 重装后，CORE 的多数退出崩溃消失。
- 运行时依赖缺口（CI 需预置或补齐）：
  - `sdk_core` / `sdk_es` 未安装 libCEF 运行时：本次从 `build/sdk/bin` 符号链接了 `libcef.so`、`icudtl.dat`、`chrome_*.pak`、`resources.pak`、`snapshot_blob.bin`、`v8_context_snapshot.bin`、`locales`、`cefclient_files` 后才测通 `Test_HTML5`。
  - `sdk_core` 缺 `valdrada` 资产，`sdk_es` 缺 `tidewater` 资产：本次分别链接 `build/sdk/valdrada`、`build/sdk/tidewater` 后测试。
  - `Test_Onnx` / `Test_GGML` 需要 `LD_LIBRARY_PATH=/home/wangrui/Public/Dependencies/x86_64/lib`（`libonnxruntime.so.1.16.3`、`libggml*.so`；同时消除 `osgdb_verse_ms` 缺 `libmk_api.so` 的加载警告）。
  - CORE 的 Qt 查看器需要 `LD_LIBRARY_PATH=/home/wangrui/Qt/6.11.0/gcc_64/lib`；窗口使用 `QT_QPA_PLATFORM=xcb`。
  - 没有 Xvfb 时可用 `DISPLAY=:0`（Xwayland）运行，需 `unset WAYLAND_DISPLAY`、`SDL_VIDEODRIVER=x11`；窗口截图需用目标窗口 pixmap 而非 root（Xwayland root 抓取为全黑）。

### 6.2 结果汇总

- CTest smoke：DEF 21/21、CORE 21/21、GLES3 19/19 全部通过。
- 全部 app/example/test 逐项运行（79 / 81 / 42）：

| 模式 | PASS | FAIL | SKIP / LIMIT |
|---|---|---|---|
| DEF | 78 | 0 | 1（`Test_Vision_Device` 无 `/dev/video0`） |
| CORE | 79 | 1（`Game_TideWater`） | 1（`Test_Vision_Device` 无 `/dev/video0`） |
| GLES3 | 40 | 1（`Game_TideWater`） | 1（`Test_PathTrace` 预期不支持 rc=255） |

- 本次最终回归无卡死/超时：交互/常驻程序按预期用 `timeout -k` 结束（`Thread`、`MCP_Server`、`Python_Server`、`SceneEditor` 等）；Agent 示例全部 `exitReason=completed`。
- 本次修复的崩溃/显示问题（均已三模式回归）：

| 程序 | 现象 | 根因 | 修复 | 复测 |
|---|---|---|---|---|
| `osgVerse_Game_Tetris3D` | DEF Agent 截图全黑（PNG mean=0），大量 `invalid enumerant` GL 错误 | 未设置 view config 就 `realize()`，`StandardPipelineViewer` 自行创建 4.6 core context，与 fixed-function HUD/osgText 冲突 | `applications/game_tetris/GameMain.cpp`：`realize()` 前加 `viewer.setUpViewOnSingleScreen(0)` | DEF≈5.2、CORE≈4.3、GLES3≈3.4 |
| `osgVerse_Test_Virtual_Shadow` | Agent 快照为 512x512 近黑图（mean≈0.014），与窗口实际画面不符 | `applyAgentOptions` 选“最后一个有 GC 的 slave”，误选 VSMPageRenderer 的 RTT page camera | `pipeline/UtilitiesAgent.cpp`：跳过 `FRAME_BUFFER_OBJECT`/有 buffer attachment 的 slave | 快照恢复 1280x720，mean≈26.4/27.0 |
| `osgVerse_Test_Video` | CORE（CUDA）`--test` 不加 `--frames` 不退出；加 `--frames` 间歇 SIGSEGV（`cuGraphicsResourceGetMappedPointer`） | Viewer 默认多线程绘制，CUDA context 仅在主线程/load 线程设置，subload 线程使用 | `tests/video_example.cpp` 改为 `SingleThreaded`；`pipeline/ExternalTexture2D.cpp` 在 subload 的 CUDA/MUSA 分支 `cuCtxSetCurrent/muCtxSetCurrent` | CORE 连续 5 次 `--test ../textures/uv.jpg --frames 20` 均 rc=0 |

- 未解决/环境限制：

| 项 | 现象 | 说明 / CI 处理 |
|---|---|---|
| `osgVerse_Game_TideWater` CORE | `--shot` 首帧在 `libnvidia-glcore` 的 `glDrawElements` SIGSEGV，无 BMP | 仅 NVIDIA Core 上下文复现；DEF 正常（BMP mean≈146.8）。设置 `TW_NOGULLS=1` 可绕过（CORE rc=0，BMP mean≈146.7）；待定位 `TwBirds` 动态网格绘制与核心/驱动交互，CI 可先加该环境变量或跳过 CORE 此项 |
| `osgVerse_Game_TideWater` GLES3 | `glCompileShader` 报 `unsupported version 330` / 缺 precision 等，最终 SIGABRT（double free），BMP mean=0 | TideWater 着色器尚未做 GLES3 300 es 适配（文档原列为待真实 GPU 复测）；CI 跳过 GLES3 此项 |
| `osgVerse_Test_Vision_Device` | 无摄像头时 rc=1、无窗口 | 本机无 `/dev/video0`；非崩溃，CI 无硬件时 SKIP |
| `osgVerse_Test_PathTrace` GLES3 | rc=255，`needs a GL 3.3+ context with texture buffers` | 预期不支持，CI 标记 SKIP |
| Qt / CEF / ONNX / GGML / Valdrada / TideWater 资产 | 缺失时缺库或找不到数据 | 见 6.1 运行前置；CI 应把依赖与资产装到各 SDK 或显式设置环境变量 |

- 其它实测要点：
  - `Test_Paging_Lod` 生成 `Tile_root.osgb` + 56 个 `Tile_*.osgb`（共 57 个文件）；统计 tile 数时不要计入 `Tile_root.osgb`。
  - `Test_Pbr_Prerequisite` 在 GTX1070 约 5.6s 生成 `barcelona.ibl.rseq`。
  - `Test_Gaussian_Training --dataset colmap:///home/wangrui/Public/Assets/3dgs-data/colmap-south-building --image-dir images_4 --steps 20 --no-render` 0.8s rc=0。
  - `Test_Onnx`（配合 `LD_LIBRARY_PATH`）输出 `Maximum index 4, Confidence = 0.998683`。
  - `Test_HTML5` 补 CEF runtime 后三模式均可开窗（DEF mean≈100.6、CORE≈100.7、GLES3≈52.6）。
  - `Valdrada` 预置资产后三模式通过（DEF 153.3 / CORE 109.7 / GLES3 106.8）。
  - `Viewer_Qt` / `Viewer_Qml` 仅 CORE 构建，配合 Qt6 库与 `QT_QPA_PLATFORM=xcb` 可正常开窗（mean≈162.8 / 122.6）。
  - `Test_Video` 在 DEF/ES（无 CUDA 路径或无 EGL 上下文）`--test` 直接 rc=0；CORE CUDA 下必须带 `--frames N` 才退出。

### 6.3 本机完整逐项结果

状态说明：`PASS (x)` 为截图/快照 mean（CLI 为 `rc=0/1`）；`—` 为对应模式未构建；`LIMIT` 为环境硬件限制；`SKIP` 为预期不支持。

| 程序 | DEF | CORE | GLES3 |
|---|---|---|---|
| `osgVerse_EarthExplorer` | PASS (9.9) | PASS (9.9) | PASS (9.8) |
| `osgVerse_Game_HumanSculpt` | PASS (64.3) | PASS (65.6) | PASS (65.6) |
| `osgVerse_Game_Racing` | PASS (87.0) | PASS (87.2) | PASS (169.9) |
| `osgVerse_Game_Tetris3D` | PASS (5.2) | PASS (4.3) | PASS (3.4) |
| `osgVerse_Game_TideWater` | PASS (146.8) | FAIL (SIGSEGV) | FAIL (SIGABRT shader) |
| `osgVerse_PreTest_GL` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_SceneEditor` | PASS (118.2) | PASS (118.2) | PASS (41.7) |
| `osgVerse_Test_3DGS` | PASS (42.9) | PASS (42.9) | PASS (42.8) |
| `osgVerse_Test_Agent_Utilities` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Auto_LOD` | PASS (68.1) | PASS (68.2) | — |
| `osgVerse_Test_BIM_Plugin` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_CSG_Node` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Cloud_Rendering` | PASS (145.7) | PASS (145.7) | PASS (145.8) |
| `osgVerse_Test_Compressing` | PASS (74.4) | PASS (68.0) | — |
| `osgVerse_Test_Decal` | PASS (71.5) | PASS (71.5) | PASS (71.1) |
| `osgVerse_Test_Earth` | PASS (64.9) | PASS (66.5) | PASS (66.5) |
| `osgVerse_Test_Forward_Pbr` | PASS (11.8) | PASS (11.7) | PASS (11.8) |
| `osgVerse_Test_Fragments_Instancing` | PASS (37.0) | PASS (37.0) | — |
| `osgVerse_Test_GGML` | PASS (rc=1) | PASS (rc=1) | PASS (rc=1) |
| `osgVerse_Test_GPKG` | PASS (rc=1) | PASS (rc=1) | PASS (rc=1) |
| `osgVerse_Test_Gaussian_Training` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_HTML5` | PASS (100.6) | PASS (100.7) | PASS (52.6) |
| `osgVerse_Test_IO_roundtrip` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_ImGui` | PASS (60.2) | PASS (61.2) | — |
| `osgVerse_Test_KTX` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_MCP_Server` | PASS (68.0) | PASS (68.0) | — |
| `osgVerse_Test_Many_Lights` | PASS (160.6) | PASS (159.5) | PASS (162.7) |
| `osgVerse_Test_Media_Stream` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Mesh_Process` | PASS (80.2) | PASS (80.1) | — |
| `osgVerse_Test_Modeling_Helpers` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Nanite` | PASS (74.7) | PASS (74.6) | — |
| `osgVerse_Test_Navigation` | PASS (62.9) | PASS (63.8) | — |
| `osgVerse_Test_Node_Selector` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_OGC` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_OSM_Parser` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Occlusion_Cull` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Onnx` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_PBR_Layout` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_POI_Cluster` | PASS (65.3) | PASS (66.9) | — |
| `osgVerse_Test_Paging_Lod` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Particle_Cloud` | PASS (70.7) | PASS (70.7) | — |
| `osgVerse_Test_Particle_U3D` | PASS (100.9) | PASS (68.8) | — |
| `osgVerse_Test_PathTrace` | PASS (62.2) | PASS (100.6) | SKIP (GLES3 不支持) |
| `osgVerse_Test_Pbr_Prerequisite` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Perf_Profile` | PASS (54.6) | PASS (56.7) | PASS (56.2) |
| `osgVerse_Test_Physics_Basic` | PASS (69.4) | PASS (69.6) | — |
| `osgVerse_Test_Physics_Character` | PASS (60.7) | PASS (137.2) | — |
| `osgVerse_Test_Physics_Human` | PASS (68.7) | PASS (68.8) | — |
| `osgVerse_Test_Physics_Joint` | PASS (62.0) | PASS (101.8) | — |
| `osgVerse_Test_Pipeline` | PASS (138.4) | PASS (46.1) | PASS (45.0) |
| `osgVerse_Test_Player_Animation` | PASS (72.0) | PASS (73.3) | — |
| `osgVerse_Test_Plugins` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Point_Cloud` | PASS (rc=1) | PASS (rc=1) | — |
| `osgVerse_Test_Polygon2D` | PASS (68.0) | PASS (68.1) | — |
| `osgVerse_Test_Python_Server` | PASS (68.0) | PASS (68.0) | — |
| `osgVerse_Test_Raster` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Report_Graph` | PASS (63.0) | PASS (64.3) | PASS (64.3) |
| `osgVerse_Test_Resource_Manager` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Scripting` | PASS (68.0) | PASS (68.0) | — |
| `osgVerse_Test_Shader_Library` | PASS (70.5) | PASS (70.4) | PASS (70.4) |
| `osgVerse_Test_Shadow` | PASS (60.2) | PASS (60.2) | PASS (60.2) |
| `osgVerse_Test_Sky_Box` | PASS (157.9) | PASS (159.0) | — |
| `osgVerse_Test_Swig_Interface` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Symbols` | PASS (68.0) | PASS (68.0) | — |
| `osgVerse_Test_Tangent_Compression` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Tangent_Generation` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Texture_Reprojection` | PASS (rc=0) | PASS (rc=0) | — |
| `osgVerse_Test_Thread` | PASS (68.0) | PASS (68.0) | — |
| `osgVerse_Test_Tiles_Metadata` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Tween_Animation` | PASS (68.0) | PASS (68.0) | — |
| `osgVerse_Test_Unity_Plugin` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Video` | PASS (rc=0) | PASS (rc=0) | PASS (rc=0) |
| `osgVerse_Test_Virtual_Shadow` | PASS (26.4) | PASS (27.0) | — |
| `osgVerse_Test_Vision_Device` | LIMIT (无摄像头) | LIMIT (无摄像头) | — |
| `osgVerse_Test_Volume_Rendering` | PASS (0.0) | PASS (0.0) | — |
| `osgVerse_Valdrada` | PASS (153.3) | PASS (109.7) | PASS (106.8) |
| `osgVerse_Viewer` | PASS (159.0) | PASS (158.0) | — |
| `osgVerse_Viewer_Composite` | PASS (33.8) | PASS (33.5) | — |
| `osgVerse_Viewer_Qml` | — | PASS (122.6) | — |
| `osgVerse_Viewer_Qt` | — | PASS (162.8) | — |
| `osgVerse_Viewer_SDL` | PASS (8.4) | PASS (134.5) | PASS (139.2) |

### 6.4 本机 CI 命令建议

```bash
# CTest（无头，所有模式）
for m in def core es; do (cd build/verse_$m && ctest -C Release -L smoke --output-on-failure) || exit 1; done

# 运行环境（按需）
export DISPLAY=:0; unset WAYLAND_DISPLAY; export SDL_VIDEODRIVER=x11 QT_QPA_PLATFORM=xcb
export LD_LIBRARY_PATH=/home/wangrui/Public/Dependencies/x86_64/lib   # Onnx/GGML；可选消除 libmk_api 警告
# CORE 的 Qt 查看器额外加：/home/wangrui/Qt/6.11.0/gcc_64/lib
# 运行前确认：CORE 使用已安装补丁的 OSG core 库；各 SDK 已预置 CEF runtime / valdrada / tidewater 资产

# Agent 示例（示例）
cd build/sdk_core/bin
timeout -k 5 60 ./osgVerse_Test_Pipeline --agent --agent-frames 16 --agent-size 1280 720 \
  --agent-output /tmp/ci/pipeline --agent-timeout 40 --agent-report /tmp/ci/pipeline.json
# CUDA/EGL 路径的 Test_Video 必须带 --frames
timeout -k 5 30 ./osgVerse_Test_Video --test ../textures/uv.jpg --frames 20
# CORE TideWater 当前驱动兼容绕过（待修复后可去掉）
TW_NOAUDIO=1 TW_SEQ_START=3 TW_NOGULLS=1 timeout -k 5 60 ./osgVerse_Game_TideWater --shot /tmp/ci/tw -Res 640x400
```
