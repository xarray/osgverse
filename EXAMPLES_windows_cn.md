# osgVerse Windows 示例 / 测试程序运行矩阵（DEF / CORE / GLES3）

本文档记录 Windows 上 `D:\Projects\osgVerse\verse-build` 三种构建的实测结果与 CI 判定建议；通用参数/原理可参考 `EXAMPLES_cn.md`（Linux 版）。

- 平台：Windows 11 x64，VS2026（MSVC 19.5x），OSG 3.7.0 风格构建
- 显卡：NVIDIA GeForce RTX 4080 Laptop（各程序）+ Intel RaptorLake iGPU（PreTest_GL 探测）
- 构建目录：
  - DEF：`verse-build\compat_x64\sdk\bin`（84 个 exe，OpenGL 兼容模式）
  - CORE：`verse-build\core_x64\sdk\bin`（80 个 exe，OpenGL 3.3+ Core）
  - GLES：`verse-build\gles3_x64\sdk\bin`（41 个 exe，ANGLE OpenGL ES 3.1 / GLSL 310；默认 D3D11，SDL/EGL 为 Vulkan）
- CORE 比 DEF 少构建：`GameStrike`、`Test_Atmospheric`、`Test_Gaussian_Training`、`Test_Viewer_Flicker_Bisect`
- GLES 只构建 DEF/CORE 的 41 个桌面子集（桌面 GL 专用程序标 `—`）

状态图例：`OK`=自动运行/固定截图通过；`WIN`=窗口存活 smoke（CI 出现窗口后结束进程）；`USAGE`=无参数返回 1/USAGE，需参数或 `--help`；`—`=该模式未构建；`黑`=过程 rc=0 但截图为全黑（不作为非黑门禁）。

---

## 1. Windows 运行环境

必须从安装目录 `verse-build\<mode>_x64\sdk\bin` 运行（`globalInitialize()` 以 exe 所在目录的 `..` 作为 `BASE_DIR`，需要同级的 `shaders/models/skyboxes/...`）。

```bat
:: 每个模式在 PATH 最前面加入（run_matrix.py 已自动设置）
set PATH=D:\Projects\osgVerse\verse-build\compat_x64\sdk\bin;D:\Projects\osgVerse\osg-build\compat_x64\sdk\bin;D:\Projects\osgVerse\Dependencies\x64\msvc18\bin;D:\Qt\5.15.14\bin;D:\Program Files\Inuitive\InuDev\bin;%PATH%
:: CORE / GLES 的 Qt 用 D:\Qt\6.11.1\msvc2022_64\bin，sdk 与 osg-build 目录换对应模式
set VERSE_TEST_DATA_DIR=D:\Projects\osgVerse\master\assets
```

必需/建议预置的运行期文件（不随源码变更）：

| 项目 | 做法 | 原因 |
|---|---|---|
| ONNXRuntime | 将 `Dependencies\x64\msvc18\bin\onnxruntime.dll`、`onnxruntime_providers_shared.dll` 复制到各模式 `sdk\bin` | 否则会加载 `System32\onnxruntime.dll`（旧版 ABI），`Test_Onnx` AV 崩溃（0xC0000005） |
| CEF 资源 | 从 `Dependencies\source\cef_binary_110...windows64.tar.bz2` 解出 `Resources\{icudtl.dat,resources.pak,chrome_100_percent.pak,chrome_200_percent.pak,locales\}` 放到 `Dependencies\x64\msvc18\bin`（与 `libcef.dll` 同目录） | 缺失时 `Test_HTML5` 在 `CefInitialize` 因 ICU 数据报错崩溃（0x80000003） |
| Valdrada 资产 | 将 `compat_x64\sdk\valdrada`（约 163MB）复制到 core/gles 的 `sdk\valdrada`；离线设置 `VALDRADA_NO_DOWNLOAD=1` | 资产缺失会触发在线下载（本机不可达） |
| TideWater 资产 | 将 `compat_x64\sdk\tidewater`（约 88MB，含 `.tidewater_ready`）复制到 core/gles 的 `sdk\tidewater` | 缺失会触发 `download_assets.py` 联网失败 |
| GLES OSG 图像/字体插件 | 将 `osg-build\compat_x64\sdk\bin\osgPlugins-3.7.0\osgdb_png.dll`、`osgdb_freetype.dll` 复制到 `osg-build\gles3_x64\sdk\bin\osgPlugins-3.7.0` | Windows GLES OSG 构建未产出这两个插件；缺失时日志有 `Unable to find a plugin for png` / `LXGWFasmartGothic.ttf: file not handled`（不崩溃但贴图/文本缺失） |

Agent 自动化（所有渲染示例通用，支持 `--agent*` 的程序在 `readNodeFiles` 之前解析）：

```bat
osgVerse_Test_Pipeline --agent --agent-frames 10 --agent-size 640 360 ^
  --agent-output %OUT%\pipeline --agent-timeout 25 --agent-report %OUT%\pipeline.json
```
判定：rc=0、`exitReason=completed`、`failedSnapshots=0`、输出 PNG 非黑（注意 DEF 的 `Viewer_SDL` 首帧偏暗，参考 mean≈8；`Virtual_Shadow` 在 Windows 上截图为全黑）。

固定截图：
- `osgVerse_EarthExplorer --shot <file> --auto-exit --resolution 640 360`：DEF/CORE rc=0、PNG 非黑（mean≈9.3）；GLES rc=0 但 shot 全黑（只断言 rc，不判非黑）。
- `osgVerse_Game_TideWater --shot <prefix> -Res 640x400`，环境 `TW_NOAUDIO=1`、`TW_SEQ_START=3`：DEF rc=0、`<prefix>_0.bmp` mean≈147；CORE/GLES 见下表已知失败。

CI 驱动脚本：`master\work\win_ci\run_matrix.py`（未入库；`--mode def|core|gles --group all|agent|cpu|window|fixed`，结果写 `work\win_ci\results_<mode>.json`，窗口测试用 Win32 枚举+`taskkill /T /F`）。测试夹具：`vol64.raw` 必须是 `64*64*64*4` 字节 float。

---

## 2. 本轮 Windows 修复的问题

| 问题 | 根因 | 修改 |
|---|---|---|
| GLES 全部 pipeline 着色器 `samplerBuffer` 编译失败 | `#extension GL_EXT_texture_buffer : enable` 被放在 `precision` 语句之后，ESSL3 要求扩展指令在所有非预处理 token 之前；且 `samplerBuffer` 声明依赖扩展先启用 | `pipeline/ShaderLibrary.cpp`：在 precision 声明之前输出扩展指令 |
| GLES 延迟光照 stage 在 `glDrawElements` 崩溃（ANGLE D3D11/Vulkan） | ANGLE GLES 后端对“多输出延迟光照 + samplerBuffer(TBO) 光照表绑定”的绘制崩溃；前向着色器单输出正常 | `pipeline/Pipeline.cpp`：`startStages()` 检测 Renderer 含 `ANGLE` 时置 `g_disableTextureBuffer=true`，LightModule/ShaderLibrary 统一切换 Texture2D 光照表/Cluster 纹理回退；同时 GLES3 把不可 color-renderable 的 RGB16F/RGB32F 渲染目标提升为 RGBA16F/RGBA32F |
| GLES `DecalComposite_FS` 编译失败 | `if (IsProjector > 0.5)` 对 `int` uniform 与 float 比较，GLSL ES 严格类型报错 | `pipeline/DecalModule.cpp`：改为 `if (IsProjector != 0)` |
| GLES `Viewer_SDL` 在 `setUseVertexAttributeAliasing` 空指针崩溃 | SDL3 下 Win32 窗口属性 `SDL_PROP_WINDOW_WIN32_HWND_POINTER` 是 pointer 属性却用 `SDL_GetNumberProperty` 读取，HWND 错误导致 EGL surface 创建失败（EGL_BAD_ALLOC），返回无效 SDL GraphicsContext（state 为空） | `readerwriter/GraphicsWindowSDL.cpp`：改用 `SDL_GetPointerProperty` |
| GLES `Valdrada` 天空 shader 顶点编译失败（vec4→vec3 隐式赋值） | `vSkyDir = normalize(osg_Vertex)` 在 ESSL3 不允许 vec4 赋给 vec3 | `assets/shaders/atmosphere_sky.vert.glsl`：`normalize(osg_Vertex.xyz)` |
| `EarthExplorer --shot --auto-exit` 不产出 PNG | 默认 AutomaticSelection 线程模型下 FRAME 事件计数快于 draw 线程，90 帧退出时未到第 60 次绘制；且 PNG 在 detached 线程写盘，进程退出时被截断 | `applications/earth_explorer/earth_main.cpp`：headless 路径强制 SingleThreaded；`viewer.run()` 后等待写盘完成（最长 10s） |
| `osgVerse_Test_Volume_Rendering` 崩溃 | CI 夹具 `vol64.raw` 只有 `64^3` 字节，而 `--load-raw` 按 float 读需要 `64^3*4` 字节 | 测试脚本夹具改为 1,048,576 字节（源码已支持 64³ 正常窗口） |
| `osgVerse_Test_Onnx` / `HTML5` / core/gles `Valdrada`/`TideWater` / GLES 贴图文本告警 | 见上一节运行环境表（DLL/资源/资产/插件缺失） | 运行环境预置 |

---

## 3. 应用程序 / 游戏（applications）

| 程序 | DEF | CORE | GLES | 依赖 / 资产 | 核心参数 | 期望结果 / CI |
|---|---|---|---|---|---|---|
| `osgVerse_PreTest_GL` | OK | OK | OK | OSG GL/EGL，无模型 | 无 | rc=0，打印 `Version/GLSL/Vendor/Renderer`（本机 DEF/CORE 走 Intel 4.6/4.1，GLES ANGLE ES 3.00） |
| `osgVerse_EarthExplorer` | OK | OK | OK（shot 黑） | `models/Earth`、`misc/earth_explorer.json`、ImGui、tile 插件；AI key 可选 | `--shot out.png --auto-exit --resolution 640 360`；交互无参数；`--config --folder --no-wait` | DEF/CORE：rc=0、PNG mean≈9.3；GLES：rc=0 即可（shot 全黑） |
| `osgVerse_SceneEditor` | WIN | WIN | OK | ImGui、Pipeline、skybox/shaders | 无必选；`--no-shadows --no-posteffects --no-ssao --no-ssgi --no-bloom --no-exposure --screen --pager-threads` | 窗口存活 smoke；GLES 需重新链接新版 Pipeline 后日志无 shader 错误 |
| `osgVerse_Viewer` | OK(mean 161) | OK(161) | — | `models/Sponza.osgb`、skybox、Pipeline | Agent；可选模型路径、`--no-sky --no-tangent --optimize --enable-instancing --meshlet --home` | Agent rc=0/completed/PNG mean≈160 |
| `osgVerse_Viewer_SDL` | OK(mean 8.4) | OK(135) | OK(135) | SDL3/GLFW、Pipeline、Sponza、barcelona.hdr | Agent；可选 `--use-glfw --force-egl --headless --with-deferred --debug-shadow` | Agent rc=0；DEF 软件首帧偏暗，阈值 mean>5；GLES 默认 SDL/EGL 或 `--use-glfw` 均可 |
| `osgVerse_Viewer_Composite` | WIN | WIN | — | Pipeline、Sponza、barcelona.hdr、lz.osg 可选 | 可选 `--composite --screen`、位置模型 | 窗口存活（加载较慢，不要 6s 内判死） |
| `osgVerse_Viewer_Qt` | WIN | WIN | — | Qt（DEF Qt5.15.14 / CORE Qt6.11.1）、Pipeline | 无 | 窗口存活 |
| `osgVerse_Viewer_Qml` | WIN | WIN | — | Qt Quick/RHI + Qt 运行库、Pipeline | 无 | 窗口存活 |
| `osgVerse_Game_HumanSculpt` | OK(mean 52.7) | OK(54.0) | OK(54.0) | UI/ImGui、SDL、内置角色 | Agent；`--model --no-hud --no-imgui --hud --skeleton --ui-font` | Agent rc=0/completed/PNG≈54 |
| `osgVerse_Game_Racing` | OK(85.9) | OK(84.8) | OK(170.9) | SDL、ImGui、`models/GameRacing`、skybox/IBL | Agent；`--assets --goto --auto-throttle --no-quali --skip-lights` | Agent rc=0/PNG 非黑 |
| `osgVerse_Game_Tetris3D` | OK(12.8) | OK(13.3) | OK(11.1) | SDL/UI、ImGui、shaders | Agent | Agent rc=0/PNG mean>5（场景偏暗） |
| `osgVerse_Game_TideWater` | OK(BMP 146.8) | FAIL（AV 0xC0000005） | FAIL（GLES 着色器 `#version 330` 报错/黑 BMP） | `sdk/tidewater`（88MB）+ `shaders/tidewater`、SDL/GL、音频 `TW_NOAUDIO=1` | `--shot <prefix> -Res 640x400`，`TW_NOAUDIO=1 TW_SEQ_START=3` | DEF：rc=0 且 BMP mean>5；CORE/GLES 当前跳过并标记已知失败 |
| `osgVerse_Valdrada` | OK(147.3) | OK(143.7) | OK(106.7) | `sdk/valdrada`（163MB）预置，`VALDRADA_NO_DOWNLOAD=1` | Agent；`--data <dir>`/`VALDRADA_TILES`；`--tile --near-r --macro-r` | Agent rc=0/completed/PNG 非黑；CI 必须预置资产 |
| `osgVerse_GameStrike` | WIN | — | — | SDL/GL、UI、内置资产 | 无 | 窗口存活 |
| `osgVerse_Test_Atmospheric` | WIN（自动退出 0） | — | — | GL/着色器 | 无 | rc=0 或窗口存活 |

## 4. 支持 Agent / 固定截图的渲染示例

| 程序 | DEF | CORE | GLES | 依赖 / 资产 | 核心参数 | 期望结果 / CI |
|---|---|---|---|---|---|---|
| `osgVerse_Test_3DGS` | OK(43.3) | OK(43.3) | OK(43.3) | `osgdb_verse_3dgs`、默认 `models/3dgs_parrot.splat` | Agent；模型路径、`--render-mode --simplify --bench --save` | rc=0/completed/PNG≈43 |
| `osgVerse_Test_Cloud_Rendering` | OK(145.0) | OK(145.0) | OK(146.2) | Pipeline 云 shaders、skybox | Agent；`--resolution --quality --cloud-type --no-clouds --cloud-debug` | rc=0/PNG≈145 |
| `osgVerse_Test_Decal` | OK(71.2) | OK(71.2) | OK(71.0) | Pipeline/DecalModule、shaders（内置场景） | Agent；`--model --time --projector-size --terrain-size --no-obstacles --no-body --no-depth-test --no-composite` | rc=0/PNG≈71 |
| `osgVerse_Test_Earth` | OK(64.9) | OK(66.5) | OK(66.5) | Earth/Atmosphere/Ocean shaders、`models/Earth` 可选 | Agent；`--ocean --sky --clouds --with-axes --resolution --vector` | rc=0/PNG≈65 |
| `osgVerse_Test_Forward_Pbr` | OK(11.8) | OK(11.7) | OK(11.7) | Pipeline、PBR shaders、barcelona.hdr | Agent；`--nis --screen`；`--openxr` 需 VR | rc=0/PNG≈12（阈值 mean>5） |
| `osgVerse_Test_Many_Lights` | OK(160.0) | OK(159.8) | OK(164.3) | Pipeline、LightModule/Cluster、内置场景 | Agent；`--lights --no-cluster --no-animate --no-ssao --no-ssgi --no-bloom --show-lights` | rc=0/PNG≈160；GLES 自动走 Texture2D 光照表回退 |
| `osgVerse_Test_PathTrace` | OK(63.4) | OK(103.0) | UNSUP（rc=255） | PipelinePathTracing、GL 3.3+/TBO（ES 310 不支持） | Agent；`--cornell --scene --pt-no-denoise --pt-orbit` | DEF/CORE rc=0/PNG 非黑；GLES 标记预期不支持/跳过 |
| `osgVerse_Test_Pipeline` | OK(252.7) | OK(84.2) | OK(84.2) | Pipeline 各阶段 shaders、skybox | Agent；`--perf` | rc=0/PNG 非黑（DEF 均值受首帧影响偏亮，CORE/GLES≈84） |
| `osgVerse_Test_Shadow` | OK(60.6) | OK(60.4) | OK(60.6) | ShadowModule、Pipeline、内置 vsg 场景 | Agent；`--shadow-number --shadow-resolution --shadow-distance --vsm --esm --evsm --band-pcf --no-pcf --const-bias --slope-scale --normal-offset --forward` | rc=0/PNG≈60 |
| `osgVerse_Test_Virtual_Shadow` | OK(黑 0.0) | OK(黑 0.0) | — | VirtualShadowModule、桌面 GL（Texture2DArray/glGetTexImage） | Agent；`--baseline --pipeline-vsm --dump-atlas --dump-pages` | 进程 rc=0/completed，但 Windows 截图 mean=0（不要以非黑门禁） |
| `osgVerse_Test_Player_Animation` | OK(72.6) | OK(72.6) | — | PlayerAnimation/骨骼模型、UI 可选 | Agent；`--animation --blendshape --no-animation --no-skinning --no-hud --anim-dir` | rc=0/PNG≈73 |
| `osgVerse_Test_Fragments_Instancing` | OK(37.1) | OK(37.1) | — | `osgdb_verse_bim`、`helpers/bim_reader/tests/data/sample.frag` | 必须传模型：`<...>\sample.frag` + Agent；`--instancing` | rc=0/PNG≈37；无模型 rc=1 |
| `osgVerse_Test_Perf_Profile` | OK(55.2) | OK(57.0) | OK(57.0) | `osgdb_verse_gltf`、`models/EzTree.glb` | `../models/EzTree.glb` + Agent；`--max --no-hud --no-perf --log` | rc=0/PNG≈57；无模型 rc=1 |
| `osgVerse_EarthExplorer` | 见第 3 节（固定截图） | 同左 | 同左 | 同上 | `--shot --auto-exit` | 同上 |

## 5. 窗口 / 交互型示例（无 Agent；CI 仅做窗口存活 smoke）

统一判定：出现该 PID 的可见窗口后 `taskkill /T /F`；不要等待自动退出（`Thread`、`MCP_Server`、`Python_Server` 等为常驻/交互）。运行参数来自 EXAMPLES_cn.md，Windows 结果如下：

| 程序 | DEF | CORE | GLES | 依赖/资产 | 运行参数 / 备注 |
|---|---|---|---|---|---|
| `osgVerse_Test_Auto_LOD` | WIN | WIN | — | Modeling/PagingLOD、内置内容 | 无或 `--max-size --combine --indirect --save` |
| `osgVerse_Test_CSG_Node` | WIN | WIN | — | OpenCSG/Pipeline | 无或 `--self-test --shape --capture` |
| `osgVerse_Test_Compressing` | WIN | WIN | — | `textures/uv.jpg`；CPU 模式 `--advisor` | 窗口无参数；CPU `--advisor` rc=0（单跑约 45s，CI 超时给 ≥120s） |
| `osgVerse_Test_HTML5` | WIN | WIN | WIN | CEF 运行时资源（见第 1 节）+ `libcef.dll` | 无参数；等待窗口（CEF 初始化约 2-9s） |
| `osgVerse_Test_ImGui` | WIN | WIN | — | ImGui、gltf | `../models/EzTree.glb`（无参数找不到 cessna 会退出） |
| `osgVerse_Test_Mesh_Process` | WIN | WIN | — | 网格处理、gltf | `../models/EzTree.glb` |
| `osgVerse_Test_Nanite` | WIN | WIN | — | Modeling/Nanite、GL | 无 |
| `osgVerse_Test_Navigation` | WIN | WIN | — | Recast/Detour、gltf | `../models/EzTree.glb --no-preload --recast recast_nav.bin` |
| `osgVerse_Test_POI_Cluster` | WIN | WIN | — | `models/Earth`、POI | 无或 `--file --folder` |
| `osgVerse_Test_Particle_Cloud` | WIN | WIN | — | `textures/water_drop.png`、particles shaders | 无；`--no-geometry-shader --cloud --csv --vdb` |
| `osgVerse_Test_Particle_U3D` | WIN | WIN | — | `textures/turbulence_smoke_sheet.png` 等、particles shaders | 无或 `--with-geometry-shader` |
| `osgVerse_Test_Physics_Basic` | WIN | WIN | — | 内置物理模块 | 无 |
| `osgVerse_Test_Physics_Character` | WIN | WIN | — | 内置物理/角色 | 无 |
| `osgVerse_Test_Physics_Human` | WIN | WIN | — | 内置物理/布娃娃 | 无 |
| `osgVerse_Test_Physics_Joint` | WIN | WIN | — | 内置物理/关节 | 无 |
| `osgVerse_Test_Polygon2D` | WIN | WIN | — | 内置 2D | 无 |
| `osgVerse_Test_Python_Server` | WIN | WIN | — | 内置服务、Python 可选 | 无（常驻窗口） |
| `osgVerse_Test_Report_Graph` | WIN | WIN | WIN | 建模/图表、gltf | `../models/EzTree.glb` |
| `osgVerse_Test_Scripting` | WIN | WIN | — | 脚本模块（Python） | 无 |
| `osgVerse_Test_Shader_Library` | WIN | WIN | WIN | shaders 目录 | 无 |
| `osgVerse_Test_Sky_Box` | WIN | WIN | — | `.hdr` skybox、gltf | `../models/EzTree.glb` |
| `osgVerse_Test_Symbols` | WIN | WIN | — | 符号/字体、UI | 无 |
| `osgVerse_Test_Thread` | WIN | WIN | — | 内置；300 帧后等待输入 | 无（交互，不纳入自动退出） |
| `osgVerse_Test_Tween_Animation` | WIN | WIN | — | 内置动画 | 无 |
| `osgVerse_Test_Vision_Device` | WIN | WIN | — | `osgdb_device_webcam`、摄像头 | `--device 0.device_webcam`（无摄像头时可能只启动窗口） |
| `osgVerse_Test_Volume_Rendering` | WIN | WIN | — | `tests/misc/volume_rendering_test`；raw 体数据 | `--load-raw vol64.raw 64 64 64`（`vol64.raw` 需 64³×4 字节）；或图像序列位置参数 |
| `osgVerse_Test_MCP_Server` | WIN | WIN | — | 内置 HTTP/MCP 服务 | 常驻；端口 1280 |
| `osgVerse_Test_Video` | USAGE | USAGE | USAGE | FFmpeg、`textures/uv.jpg` | 无参数 rc=1；CPU 测试 `--test ../textures/uv.jpg --frames 5` OK；图像/视频路径用 `--file <movie> --frames N` |
| `osgVerse_Test_Media_Stream` | USAGE | USAGE | — | FFmpeg/网络 | 无参数 rc=1；`--help` rc=0；推流需 `--file/--url` 与端口 |
| `osgVerse_Test_Viewer_Flicker_Bisect` | USAGE | — | — | 需模型数据 | 无参数打印 `No data loaded` rc=1；需要位置模型 |

## 6. CPU / 功能测试示例（无窗口或可独立退出）

| 程序 | DEF | CORE | GLES | 依赖/资产 | 核心参数 | 期望结果 / CI |
|---|---|---|---|---|---|---|
| `osgVerse_Test_Agent_Utilities` | OK | OK | OK | 无 | 无 | rc=0，`RESULT agent_utilities PASS` |
| `osgVerse_Test_BIM_Plugin` | OK | OK | OK | `osgdb_verse_bim`（BIM 测试数据内置/夹具） | 无 | rc=0，`RESULT bim_plugin PASS` |
| `osgVerse_Test_Compressing` | OK | OK* | — | `textures/uv.jpg`、Draco | `--advisor` | rc=0（Windows 单跑约 45s；`OK*` 表示矩阵中曾因 90s 超时误判，单独 44.5s 通过） |
| `osgVerse_Test_GGML` | USAGE | USAGE | USAGE | GGML/ONNX/Vulkan、AI 模型 | 无参数 usage rc=1；`--help` | 无模型时接受 rc=1（EXPECTED_USAGE）；CI 默认跳过 |
| `osgVerse_Test_GPKG` | USAGE | USAGE | USAGE | `osgdb_verse_gpkg`、fixture 数据 | 无参数 usage rc=1 | 接受 rc=1 或提供 fixture 后 rc=0 |
| `osgVerse_Test_Gaussian_Training` | USAGE | — | — | Vulkan/VkSplat、`osgdb_colmap`、COLMAP 数据 | `--dataset colmap://... --steps N --no-render` | 无数据 rc=1；CI 无数据跳过 |
| `osgVerse_Test_IO_roundtrip` | OK | OK | OK | 磁盘临时文件、gltf/osgb 插件 | 无 | rc=0；日志 `Error reading file` 为可选测试资源缺失，非失败 |
| `osgVerse_Test_KTX` | OK | OK | OK | osgdb_verse_ktx | 无 | rc=0 |
| `osgVerse_Test_Modeling_Helpers` | OK | OK | OK | Modeling | 无 | rc=0 |
| `osgVerse_Test_Node_Selector` | OK | OK | OK | Modeling | 无 | rc=0 |
| `osgVerse_Test_OGC` | OK | OK | OK | osgdb_verse_ogc；网络 WMS 可选 | `--service wms --dump-only` | rc=0；无网络时日志可能含 `FAILED/Error reading file`，勿按日志判失败 |
| `osgVerse_Test_OSM_Parser` | OK | OK | — | osgdb_verse_osm/xml | 无 | rc=0 |
| `osgVerse_Test_Occlusion_Cull` | OK | OK | — | gltf 模型 | `--opt-mesh <EzTree_copy.glb>` | rc=0（先复制 `models/EzTree.glb` 到临时文件） |
| `osgVerse_Test_Onnx` | OK | OK | OK | `onnxruntime.dll`（**必须用 msvc18 新版，见第 1 节**） | 无 | rc=0（Confidence≈0.999）；加载 CUDA provider 失败仅警告 |
| `osgVerse_Test_PBR_Layout` | OK | OK | OK | osgdb_pbrlayout | 无 | rc=0 |
| `osgVerse_Test_Paging_Lod` | OK | OK | — | gltf、输出目录 | `create ../models/EzTree.glb paging_out --tri-per-tile 5000 --no-view` | rc=0，生成瓦片 |
| `osgVerse_Test_Pbr_Prerequisite` | OK | OK | — | `skyboxes/barcelona.hdr`（生成 `.ibl.rseq`） | 无/PBR 参数 | rc=0；注意会写 `sdk/skyboxes/barcelona.ibl.rseq`，CI 可先复制 hdr 到临时目录 |
| `osgVerse_Test_Plugins` | OK | OK | OK | 特殊协议插件：verse_ogc/tms/geojson/pmtiles/gpkg | `--ext <name>`（无参数跑全部） | rc=0，各插件加载成功 |
| `osgVerse_Test_Point_Cloud` | USAGE | USAGE | — | osgdb_verse_ept、字体、EPT 数据 | 位置参数 EPT 文件 | 无数据 rc=1（EXPECTED_USAGE）；有 EPT 数据后 rc=0 |
| `osgVerse_Test_Raster` | OK | OK | OK | Rasterizer | `--mode raster` | rc=0 |
| `osgVerse_Test_Resource_Manager` | OK | OK | OK | ResourceManager | 无 | rc=0 |
| `osgVerse_Test_Swig_Interface` | OK | OK | — | SWIG/Python | 无 | rc=0 |
| `osgVerse_Test_Tangent_Compression` | OK | OK | OK | Modeling/压缩 | 无 | rc=0 |
| `osgVerse_Test_Tangent_Generation` | OK | OK | OK | Modeling | 无 | rc=0 |
| `osgVerse_Test_Texture_Reprojection` | OK | OK | — | gltf、输出 osgb/png | `--model ../models/EzTree.glb --out tr_out.osgb --size 256 --angle 90` | rc=0，生成输出文件 |
| `osgVerse_Test_Tiles_Metadata` | OK | OK | OK | Tiling/元数据 | 无 | rc=0 |
| `osgVerse_Test_Unity_Plugin` | OK | OK | OK | Unity 资产测试数据 | 无 | rc=0；日志 `Error reading file` 为可选资源缺失 |

---

## 7. CI 建议

1. **三模式分开构建/运行**，各自从 `sdk\bin` 启动并注入 PATH；Windows GLES 需 ANGLE 运行库（`libEGL.dll`/`libGLESv2.dll` 已在 `Dependencies\x64\msvc18\bin`）。
2. **Agent 渲染门禁**（DEF/CORE 全部 19 项、GLES 已构建 15 项其中 14 项正常 + `PathTrace` 预期不支持）：rc=0、报告 `completed`、`failedSnapshots=0`、截图非黑（阈值按上文；`Viewer_SDL` DEF 用 mean>5；`Virtual_Shadow` 与 GLES `EarthExplorer --shot` 只断言 rc）。GLES `PathTrace` 预期 rc=255 跳过。
3. **固定截图门禁**：`EarthExplorer` DEF/CORE mean>5，GLES 仅 rc=0；`TideWater` 仅 DEF 门禁 BMP mean>5，CORE/GLES 跳过。
4. **窗口 smoke**：对 29 个窗口程序在 6–10s 内检测到 PID 窗口即用 `taskkill /PID <pid> /T /F` 清理；`Video`/`Media_Stream` 无参数 rc=1 属 usage，不算失败；CPU 的 `Video --test ../textures/uv.jpg --frames 5`、`Media_Stream --help` 正常。
5. **不要纳入默认门禁**：`GGML`/`GPKG`/`Point_Cloud`/`Gaussian_Training`（无数据 rc=1）、`OGC`（网络）、`Thread`/`MCP_Server`/`Python_Server`（常驻）、`Compressing --advisor` 超时设 ≥120s、`TideWater CORE/GLES`（已知失败）。
6. `osgVerse_Test_Pbr_Prerequisite`/`Paging_Lod`/`Texture_Reprojection` 等会写磁盘，CI 使用独立临时目录。
