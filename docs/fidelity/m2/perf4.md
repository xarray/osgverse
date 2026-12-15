# Wave 14 perf4：交互全屏 / 分辨率即时切换 + 2560×1440 交互帧率（prepass 半频）

执行：perf4（子 agent），2026-12-15 15:20–16:25；基线 HEAD `0d41a540`（exe 14:18:32）。
**只改**：`window.inc`（新）、`tidewater_main.cpp`（窗口创建/TimeScaleHandler/渲染循环 prepass mask/显示 glue）、`post_process.inc`（`g_presentW/H` + `syncPostViewport`）。（`shell.inc`/`tunables.inc`/`panel.inc` 的显示与 HUD 改动由 ux5 完成，我只提供 window API + glue；`gbuffer/shadow_map/scene_copy/fft_ocean` 未改。）
**未 commit/push**。exe：`build/verse/bin/osgVerse_Tidewater.exe` **15:52:13 / 3,392,512 B / sha256 `B93834F67E4526A3…`**（ux5 面板改动 + 我的 window/perf 代码）；**16:11:17 / 3,392,512 B / sha256 `3C59A45654089C6C…`** = lead 集成期间重编（含 night5/coast5/forest5 最终内容；后 7 行交互矩阵 + §4.2 重测 + §5 用此 exe）；**最终冻结 exe 以 lead 重编为准**，请用 §7 命令复核。**内容状态**：coast5/night5/forest5 已交付（树影代理默认关 → shadow 更轻）；`--shot` 960 默认 hash 已与 lead 最终内容 `82DBE863…` 一致。

## 0. 结论摘要

1. **方案 1（即时切换，不重启）落地并实测通过**：交互模式**内部输出/后处理固定 2560×1440（桌面尺寸）**、场景按 renderScale（默认 0.8 → 2048×1152）；窗口为无边框 client 预设（1280×720 / 1600×900 / 1920×1080 / 2400×1350）或全屏（monitor rect 2560×1440）。切换只改 Win32 窗口矩形 + **present 相机 viewport**，FBO/着色器/TAA/历史缓冲全部不重建 → **即时**、16:9 不变形。`--shot` 完全走旧路径（窗口/输出=请求尺寸），2560×1267/960 逐字节不受影响。
2. **F11 与 Alt+Enter 双向切换实测通过**（全屏 2560×1440 ↔ 窗口 2400×1350@80,45，各两次；`window: toggle fullscreen` 日志 + client rect 实测；Alt+Enter 用「Alt 按住 + Enter」的 WM_SYSKEYDOWN 路径，模拟真实键盘）。`-Fullscreen` / `TW_FULLSCREEN=1` 启动即全屏；`TW_RES=1600x900` 交互=窗口预设（内部仍 2560×1440）。桌面截图证据见 §2。
3. **面板 显示组联调通过**（ux5 面板 + 我的 glue）：`窗口分辨率` chip 切 1920×1080（`window: resolution preset 1920x1080`、client 1920×1080、`display: resolution -> 1920x1080`）✓；`全屏`/`垂直同步` 走 `cbSetFullscreen/cbSetVSync`（`setVSync` 运行时 wglSwapIntervalEXT 已接；面板默认关=TWin 旧默认 `TW_VSYNC=0`）；面板子窗口在窗口尺寸变化后由 ux5 `panelFollowHost()` 重锚右上（2400×1350 窗口截图可见面板贴右缘）✓。HUD/overlay 跟随 client rect（既有 shell 逻辑，全屏 2560×1440 与窗口 2400×1350 截图均正确）✓。
4. **帧率**：2560×1440 下 `--shot` 旧路径 avg 20/20 已 ≥60（beach 89.5 / aerial 70.0 / tLowSun 68.3 / night-aerial 62.2），唯一缺口是 **night-aerial EMA 64.8 < 70**（tLowSun EMA 71.4 边缘）。归因：**NormalDepth 与 SceneCopy 两个 prepass 各是完整几何 pass ≈1.8–1.9 ms**（不是 fill；半分辨救不了），shadow ≈0.7 ms，Haze/CloudT/Bloom/FFT cadence ≈0。
   → 实现 **仅交互模式的 prepass 半频**（lead 批准）：偶数帧 shadow cascades + NormalDepth，奇数帧 SceneCopy；`--shot` 默认不启用（`g_twPerfInteractive=false`），`TW_PERF=1/0` 可 A/B/强开/强关。**同 exe `--shot -Res 2560x1440` A/B**：night-aerial **62.10/64.54 → 68.66/71.84**（+6.6 avg/+7.3 EMA），tLowSun **68.31/71.22 → 77.53/76.42**（+9.2/+5.2）。**交互全屏 20 机位（干净重测，§4.3）：avg 20/20 ≥60（最低 night-aerial 70.2）、EMA 20/20 ≥70（最低 night-aerial 71.4，独立复测 71.8；tLowSun 78.6、aerial 79.9、boatFish 75.8）**；交互 `-Res 1600x900` night-aerial 67.4–69.0 avg / 69.1–70.4 EMA。
5. **GL OOM 警告定位（非本改动引入）**：交互/`TW_WALKER=1` 的第一人称 walker 路径每帧报 `GL_OUT_OF_MEMORY at after RenderBin::draw`（`--shot TW_WALKER=1 1600x900` 可复现 246 条；`TW_WALKER=0`/静态机位 0 条；`--shot` 默认 0 条；`TW_GLDBG=1` 的 KHR_debug 不报高严重度消息）。**渲染、fps、桌面截图均正常**（walker 全屏 beach 105 fps、截图画面正确）；与窗口/present/prepass 改动无关（`--shot` 非交互路径同样复现）。详见 §3，建议 player/boat/wildlife 属主后续排查（疑似 `lifeViewer`/walker 更新的某项 GL 资源）；测试时静态机位（`TW_DBGVIEW`）无此警告。

## 1. 实现（file:line）

### 1.1 `window.inc`（新，全局 `namespace twWindow`）
- 声明（被 main 在 `tunables.inc` 之前 include，panel.inc 可直接调用）：
  `ready() / isFullscreen() / isFullscreenSupported() / isVSync() / hasVSync() / setVSync(bool)->bool / setFullscreen(bool) / toggleFullscreen() / setResolution(int,int) / currentWindowSize() / currentOutputSize() / desktopSize()`，各 size 同时提供 `osg::Vec2i` 返回与 `(int&,int&)` 两个重载。
- 实现（main 在 `int main` 前以 `#define TW_WINDOW_IMPL` 二次 include）：
  - 状态：`HWND`、`GraphicsWindowWin32*`、monitor rect（`MonitorFromWindow`+`GetMonitorInfo` → 2560×1440）、最近窗口预设 `s_winW/H`、`s_fullscreen`、`s_vsync`。
  - 全屏：`gw->setWindowRectangle(monitor rect)` + `SetWindowPos(HWND_TOPMOST)`→`HWND_NOTOPMOST`（盖住任务栏且不常驻置顶）+ `SetForegroundWindow`。
  - 窗口化：居中 client 预设（2400×1350 → 80,45；1600×900 → 480,270；1920×1080 → 320,180）。
  - `setResolution` 在全屏时先退出全屏再窗口化到该预设；`setFullscreen(false)` 回到最近预设。
  - `setVSync`：`makeCurrent → gw->setSyncToVBlank(on) → releaseContext`（wglSwapIntervalEXT 作用于当前 context）。
  - 尺寸变化时 `twPlayer::g_in.haveLast=false`（避免鼠标相对位移首帧跳变）。
  - 所有切换打印 `[Tidewater] window: ...` 日志（证据）。
  - `currentOutputSize()` = `g_outW/g_outH`（交互=2560×1440；shot=请求尺寸）。
- 非 Win32 提供 no-op 桩（面板仍可链接）。

### 1.2 `tidewater_main.cpp`
- L~147：`#include "window.inc"`（仅声明，先于 `tunables.inc`）。
- L~226：`namespace twPlayer { static void releaseMouse(); }` 前向声明；`TimeScaleHandler` 增 `bool _altDown`：
  - KEYUP：Alt 释放清 `_altDown`；
  - KEYDOWN：`KEY_Alt_L/R` 置位；`F11` → `twWindow::toggleFullscreen()`；`KEY_Return && (altDown || GetAsyncKeyState(VK_MENU)&0x8000)` → 切换（**在 `tw_shell::onKey` 之前**，故 start/help 界面也可用）；H 分支加 `if (tw_tune::panelVisible()) twPlayer::releaseMouse();`（ux5 要求，保留）。
- 窗口创建（L~4400-4485）：`twShotMode = takeShot && !shotPath.empty()`；`twInteractive = !twShotMode`；`twStartFs = TW_FULLSCREEN || -Fullscreen/--fullscreen`；交互默认窗口 2400×1350（16:9，按桌面 clamp）+ `TW_RES` 覆盖为窗口预设 + 居中；shot 保持旧公式与 40,40 位置；日志 `mode = interactive|shot ... startFullscreen= interactivePerf=`。
- realize 后（L~4575）：`twWindow::init(gw, kWinW, kWinH, twVsyncStart)`；`twInteractive && twStartFs → setFullscreen(true)`；`fbWidth/fbHeight = 交互 ? screenW/H(2560×1440) : kWinW/H`；`renderW/H = fb × renderScale`（0.8 → 2048×1152）。
- 显示 glue（L~4860，紧邻 `tw_tune::cbFov = twOnFov`）：把 `cbSetResolution/cbSetFullscreen/cbSetVSync/cbDisplaySync` 接到 `twWindow::*`，`cbDisplaySync` 写回 `g_v.fullscreen/vsync/winW/winH/outW/outH/deskW/deskH/dispReady`（ux5 的 显示 组行/按钮/恢复默认靠它）。
- 预渲染循环（L~5110）与主循环（L~5650 前）：`twPerfPrepassMasks(frame, warmup)` 在 cull 前设置 node mask；present viewport 同步（`twWindow::currentWindowSize → g_presentW/H`）两处 `syncPostViewport` 调用点（warm-up + 每帧）。
- `twPerfPrepassMasks`（main 前，L~3210）：`g_twPerfInteractive` 为真且无 `TW_SKIPCAMS/TW_RMGROUPS/TW_RMCAMS` 时：偶数帧（或 warm-up）`g_gbuf.camera` + `g_shadow.cascade[0..2].camera` mask=~0，`g_sceneCopy.camera` mask=0；奇数帧相反。`TW_PERF=0` 关、`TW_PERF=1` 强开（shot 里可 A/B）。
  - 依据（§4.1 归因）：NormalDepth ≈1.8 ms、SceneCopy ≈1.9 ms、shadow ≈0.7 ms；每帧最多付其中一个 → 帧时间均匀（目标 ~14.2 ms 而不是 16.1/12.4 交替）。
  - 静态机位画面不变；运动时各 prepass 结果晚 1 帧（16 ms，同 walker/FFT 既有 1 帧延迟）；`--shot` 默认不启用。

### 1.3 `post_process.inc`
- L~73：`static int g_presentW=0, g_presentH=0;`（0=旧行为）。
- `syncPostViewport`（L~1200）：`w/h = g_presentW/H ?: g_outW/H`；仅当与当前 viewport 不同才重建 `osg::Viewport`。
- present 相机（`twPostPresentCamera`）仍 `FRAME_BUFFER` + NDC 全屏 quad；`Tidewater_Final`/TAA resolve/history 仍按 `outW×outH`（2560×1440）建；`taa_display.frag` 采样 `vUV`（不依赖 gl_FragCoord），故小窗口仅缩放呈现、不裁切（`resolution` uniform 保持 2560×1440 仅影响 dither 图案间距）。

## 2. 全屏 / 窗口 / 分辨率实测（exe 15:52:13）

复现：`powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/perf4/fs_test.ps1 -Mode toggle -Out tmp/m2/perf4/ui -StartFullscreen 1`
（脚本：按 pid 找 game hwnd → 截图 → H 开面板 → F11 → H → F11 → Alt+Enter → Alt+Enter → WM_CLOSE；`finally` 保证清理进程；日志 `tmp/m2/perf4/ui.log`、进度 `fs_out.txt`）

| 步骤 | 操作 | 实测 client / win | 证据 |
|---|---|---|---|
| 0 | `TW_FULLSCREEN=1` 启动 | **2560×1440** @ 0,0（win 2560×1440） | `ui-01-fullscreen-hud.png` |
| 1 | H 开设置面板（全屏） | 2560×1440 | `ui-02-fullscreen-panel.png` |
| 2 | H 关面板 → F11 | **2400×1350** @ 80,45 | `ui-03-f11-window-hud.png` |
| 3 | H 开面板（窗口化，重锚右上） | 2400×1350（面板贴右缘） | `ui-04-f11-window-panel.png`（已目视确认：HUD 左上、面板右上、画面无变形） |
| 4 | H 关 → F11 | **2560×1440** @ 0,0 | `ui-05-f11-fullscreen.png` |
| 5 | Alt+Enter（Alt 按住 + Enter） | **2400×1350** @ 80,45 | `ui-06-altenter-window.png` |
| 6 | Alt+Enter | **2560×1440** @ 0,0 | 日志 `toggle fullscreen (windowed -> fullscreen)` |

日志（`ui.log`）：`screen = 2560x1440 window = 2400x1350 mode = interactive ... startFullscreen=1 interactivePerf=1`；`window: ready ... monitor 0,0 2560x1440 windowed=2400x1350`；`window: fullscreen 2560x1440`；`window: toggle fullscreen (fullscreen -> windowed)`；`window: windowed 2400x1350 at 80,45`；`window: toggle fullscreen (windowed -> fullscreen)`；`window: fullscreen 2560x1440`；`window: toggle fullscreen (fullscreen -> windowed)`；…；`window: fullscreen 2560x1440`；`drawable = 2560x1440 render = 2048x1152`、`postVp = 2560x1440`、`Post chain: ... TAA 2560x1440 -> present blit`。
（该次 toggle 运行含 H/F11/桌面截图，另有 OOM 警告，见 §3；画面/fps 正常：`final fps 88.5` / `steady 55.4`，期间其他 agent 并发负载。）

**面板分辨率切换**（`fs_test.ps1 -Mode panel -Res 1600x900 -PanelAct "res:2"`，`TW_PANELACT="120:139:2"` 走真实 `applyResolution()`）：
`start client=1600x900` → 帧 120 动作 → `window: windowed 1920x1080 at 320,180`、`window: resolution preset 1920x1080`、`display: resolution -> 1920x1080`、`panel action @frame 120: item 139 '窗口分辨率' pos 2` → `afterAct` 截图 `tmp/m2/perf4/ui-panel-res-panel.png`（1920×1080 桌面）；本次 `final fps 119.1 / steady 114.4`（1600×900 步行 beach）。面板/overlay 跟随 1920×1080 client 正常。
**`-Res 1600x900` 交互**：窗口 1600×900@480,270、内部 2560×1440；night-aerial **avg 69.0 / EMA 69.1 / steady 69.6**（`tmp/m2/perf4/win/ifs-na-1600.log`）。
**面板 显示 组联调**：`TW_PANELLIST=1` 列出 139 窗口分辨率 / 140 全屏 / 141 垂直同步 / 147 HUD / 148 fps 浮层（`tmp/m2/perf4/pl/panellist.log`）；全屏/VSync/恢复默认走 `cbSetFullscreen/cbSetVSync`（`display: fullscreen on/off`、`display: vsync on/off` 日志；VSync 默认关=旧默认）。

**已知小问题（非阻塞）**：
- 面板子窗口重锚由 ux5 `panelFollowHost()` 在 `winW/winH` 变化时触发（`tunables.inc:1544`）；已实测 2400×1350 窗口面板贴右缘 ✓。全屏 2560×1440 面板在右上 ✓。
- `-Mode toggle` 截图里 HUD 的 fps 显示为 "1"（启动后首次 HUD 绘制取到瞬时低值；日志 `shell hud: fps=97/89/87/100` 正常）——HUD 显示细节属 ux5，可在 F11/大 stall 后强制刷新一次 fps 读数。

## 3. GL `out of memory` 警告定位（非窗口/全屏改动引入）

现象：部分**交互**运行每帧打印 `Warning: detected OpenGL error 'out of memory' at after RenderBin::draw(..)`（数百~2100 条）。**渲染、fps、桌面截图均正常**（例：1600×900 步行 beach `fps 111.4`、面板切 1920×1080 后 `119.1`、全屏 beach `105`）。

A/B 证据（同 exe 15:52:13）：
| 运行 | OOM 条数 | 备注 |
|---|---|---|
| 交互全屏，`TW_DBGVIEW=beach`（静态机位），shell/HUD on | **0** | `win/oom-d1.log` |
| 交互 1600×900，`TW_DBGVIEW`，shell on | **0** | `win/oom-e1.log` |
| 交互全屏，`TW_DBGVIEW`，`TW_PANEL=1` 面板显示 | **0** | `win/oom-e3.log` |
| 交互全屏，`TW_DBGVIEW`，`TW_HUD=0` | **0** | `win/oom-d2.log` |
| **交互全屏，walker（默认第一人称，`-View player`）** | **759** | `win/oom-walk1.log`（105 fps，画面正常） |
| 交互全屏，`-View player` + `TW_WALKER=0`（静态机位） | **0** | `win/oom-walk0.log` |
| `--shot -Res 1600x900 -View beach`（静态，默认） | **0** | `ab/static-beach.log` |
| **`--shot -Res 1600x900 -View beach` + `TW_WALKER=1`** | **246**（2/帧） | `ab/walk-shot.log`、`ab/walk-gldbg.log`：`GLDBG=1` 的 KHR_debug 无高严重度消息 |
| 交互全屏 `TW_DBGVIEW` + 桌面截图（`-DesktopShot 1`） | **0** | `win/oom-deskshot.log` |

→ 触发条件是 **walker 更新路径**（`useWalker`），与窗口模式、present viewport、prepass 半频无关（`--shot` 非交互、`TW_PERF` 不生效时同样复现；静态机位、`TW_WALKER=0` 全为 0）。OOM 起于 loop 第 0 帧，与 fps 无关（walker 全屏 beach 105 fps）；KHR_debug 不报 → 疑似 driver 对 walker 路径某个 GL 调用/资源的错误标志（walker-only 分支：`twPlayer::update`、`lifeViewer`（gulls/crabs/shorebirds 等 wildlife 以 walker 为 viewer）、`twAudioFrame(walkerActive)` 等；`player.inc`/`boat_controller.inc` 本轮有他人改动）。**不在 perf4 写权限内**，建议 player/wildlife 属主后续排查；窗口/全屏/分辨率验收可用静态机位（`TW_DBGVIEW`）或忽略该警告（不影响输出与帧率）。ux5 之前 1600×900 交互 OOM 复现与 walker 相符（ux5 的交互证据用 default walker）。

## 4. 帧率

口径：`--shot` = `tools/shot.ps1` / `tmp/m2/perf4/one.ps1`（`TW_ADAPT=2; TW_T0=0.26`，122 帧 avg + `final fps` EMA，`TW_RENDERWARM=4`）；交互 = `tmp/m2/perf4/win_fps.ps1`（真实窗口/实时 dt/启动→9s→WM_CLOSE，`final fps`/avg/steady，shell+HUD on、`TW_START=0` 模拟已进入游戏；静态机位 `TW_DBGVIEW`，避免 §3 的 walker OOM 警告）。2560×1440 时 `--shot` 与交互默认的内部尺寸完全一致：输出 2560×1440、场景 2048×1152（rs0.8）。

### 4.1 归因（`--shot -Res 2560x1440`，night-aerial TOD 21，旧路径 prepass 全开；`tmp/m2/perf4/attr/`）
| 臂 | avg / EMA | Δavg |
|---|---|---|
| 基线（同窗口） | 62.2 / 64.8 | — |
| `TW_RMGROUPS=NormalDepth` | **70.1 / 72.2** | **+7.8** |
| `TW_RMGROUPS=SceneCopy` | **69.3 / 73.6** | **+7.1** |
| `TW_RMGROUPS=ShadowPass` | 65.3 / 67.1 | +3.1 |
| `TW_RMGROUPS=Haze,CloudT` | 62.3 / 65.0 | ~0 |
| `TW_RMGROUPS=Bloom` | 62.5 / 65.2 | ~0 |
| `TW_FFT_EVERY=6` | 62.6 / 64.4 | ~0 |
| 去 NormalDepth+SceneCopy+Shadow+Haze+CloudT+Bloom | 83.1 / 88.5 | +20.9 |
→ 两个 prepass 是完整几何 pass（各 ~1.8–1.9 ms，非 fill；NormalDepth 半分辨收益有限，未采用），shadow ~0.7 ms；FFT/Haze/Bloom 无收益。基础矩阵（旧路径，`tmp/m2/perf4/base1440/`）：beach 89.5/96.1、aerial 70.0/72.3、tLowSun 68.3/71.4、night-aerial 62.2/64.8。

### 4.2 半频 A/B（同 exe，`--shot -Res 2560x1440`，`tmp/m2/perf4/ab/`）
| 机位 | `TW_PERF=0`（全 prepass） | **`TW_PERF=1`（半频）** | Δ |
|---|---|---|---|
| night-aerial | 62.10 / 64.54 | **68.66 / 71.84** | +6.6 / +7.3 |
| tLowSun | 68.31 / 71.22 | **77.53 / 76.42** | +9.2 / +5.2 |

### 4.3 交互全屏 20 机位（`tmp/m2/perf4/ifs-matrix.txt` + `win/fs-*.log`；`-Fullscreen 1`、`TW_DBGVIEW` 静态机位、shell+HUD on、`TW_START=0`；真实全屏 2560×1440、实时 dt、每机位启动→9s→WM_CLOSE）
**exe**：前 13 行 = 15:52:13 / `B93834F6…`；后 7 行 + 4 个重测 = 16:11:17 / `3C59A456…`（lead 集成期间重编；含 night5/coast5/forest5 最终内容）。`avg` 含启动后残差，`EMA`=`final fps`（末 500ms），`steady`=frame120+ 平均。**首轮**有 4 行 EMA 出现行尾外部负载/关闭瞬间停顿离群（swashFilm 37.2 / boatHelm 57.3 / night-pier 12.9 / night-aerial 53.8，avg/steady 正常）；**下表取干净重测值**（`ifs-matrix.txt` 里 `fs2-*` 与 `fs-na-clean` 行），首轮值留档。

| 机位 | avg | EMA | steady | | 机位 | avg | EMA | steady |
|---|---|---|---|---|---|---|---|---|
| beach | 107.5 | 112.5 | 108.6 | | swashFilm | 124.5 | 125.6 | 125.6 |
| pier | 103.5 | 101.7 | 104.0 | | sunset | 101.3 | 105.2 | 102.4 |
| village | 88.0 | 105.8 | 86.3 | | sunsetWest | 102.4 | 106.1 | 103.0 |
| aerial | 79.2 | 79.9 | 80.0 | | boatHelm | 98.2 | 99.3 | 99.7 |
| palms | 92.2 | 119.5 | 89.6 | | boatFish | 87.5 | 75.8 | 87.7 |
| sunGlitter | 75.1 | 93.3 | 72.7 | | under | 107.6 | 109.5 | 109.2 |
| tLowSun | **77.4** | **78.6** | 78.9 | | night-beach | 83.0 | 99.2 | 82.4 |
| sunFlare | 120.9 | 133.5 | 123.2 | | night-pier | 91.2 | 93.6 | 92.3 |
| waterline | 92.1 | 108.3 | 105.8 | | night-village | 88.7 | 93.4 | 91.5 |
| swashAbove | 89.0 | 92.7 | 89.5 | | **night-aerial** | **70.2** | **71.4** | 70.4 |

**汇总（干净重测后）**：**avg ≥60 20/20**（最低 night-aerial 70.2、sunGlitter 75.1、tLowSun 77.4，其余 79–125）；**EMA ≥70 20/20**（最低 night-aerial 71.4、boatFish 75.8、tLowSun 78.6、aerial 79.9）。**night-aerial 交互全屏**：`fs2` 70.2 / 71.4 / steady 70.4；独立重测 `fs-na-clean` 70.9 / 71.8 / 71.1（`win/fs-night-aerial.log` 首轮 67.2/53.8 为外部负载；`fs-na-clean.log`、`fs2-night-aerial.log`）。**同 exe `--shot -Res 2560x1440 TW_PERF=1`：night-aerial 69.2 / 71.7（TW_PERF=0: 62.1/64.7）** —— 交互全屏与 shot 等价口径一致（±1 fps）。tLowSun 77.4/78.6、aerial 79.2/79.9、under 107.6/109.5、night-beach 83.0/99.2、night-village 88.7/93.4、night-pier 91.2/93.6。
> 注：外部并发负载（其他 agent 的 shot/构建/交互游戏）会让单次运行 avg 掉到 50–60、EMA 抖动 ±20；矩阵首轮 4 行离群即此。**复测前确认 `Get-Process osgVerse_Tidewater` 为空**。

### 4.4 交互 `-Res 1600x900`（内部仍 2560×1440）
night-aerial：**69.0 / 69.1 / steady 69.6**（15:52 exe，`win/ifs-na-1600.log`）与 **67.4 / 70.4 / steady 68.0**（16:11 exe，`win/ifs-na-1600b.log`）——与全屏同量级（present 更小但窗口化 DWM 合成略不同）；面板切 1920×1080 后 beach **119.1 / 114.4**（`ui-panel-res.log`，walker 路径）；全屏 night-aerial 干净值 70.2–70.9 / 71.4–71.8（§4.3）。

### 4.5 画面一致性
- **`--shot` 默认路径（`g_twPerfInteractive=false`）**：prepass 全开、窗口/输出=请求尺寸、`g_presentW/H=0` → 与改动前逐字节同路径（960 / 2560×1267 校验见 §5）。
- **静态机位半频 vs 全 prepass**：`--shot -Res 2560x1440` `TW_PERF=1` vs `TW_PERF=0` 的图像 A/B（night-aerial / tLowSun）见 §5.2；预期仅移动物体（1 帧滞后）有微小差异，静态部分一致。
- **交互截图 vs `--shot`**：`ui-01-fullscreen-hud.png` 等桌面截图场景正确、无变形、无黑边；`ui-04` 2400×1350 窗口画面与全屏同一构图（仅缩放）。
- **运动视觉**：静态机位无差异；运动时 SceneCopy（湿膜倒影/折射/SSR）与 NormalDepth（AO/水下/Snell）各晚 1 帧（16 ms）。本次时间盒内**未**做长时运动录屏/肉眼抖动评估——**遗留验证项**（见 §6）；若 lead 认为湿膜/折射 1 帧滞后可见，可改「仅 NormalDepth 半频（SceneCopy 每帧）」：预计 night-aerial EMA ≈68–69（略低于 70），或保留半频并接受 1 帧滞后。

## 5. 保底校验（`--shot` 不回归）

### 5.1 960 / 2560×1267
- **960×540 beach（默认，新 exe 16:11:17）两次**：`82DBE863B711DA92…FA09893D` ×2（= lead 给出的最终内容 hash `82DBE863…`）→ **与 lead 最终内容基线一致**；`--shot` 默认路径（`twInteractive=false`、`g_twPerfInteractive=false`）逐字节未变。
- **2560×1267 beach（默认，新 exe）**：`B7472FA6AF2D4DEB…A27EDB5D`（内容已自 14:18 基线漂移，绝对 hash 与 `A81776A1…` 不同属内容；最终以 lead 集成 exe + QA 参考图 compare 为准）。`tmp/m2/perf4/ab/b960a|b960b|beach1267.log`。
- `--shot` 路径不在 my 改动执行范围内：`twInteractive=false` → `fbWidth=kWinW`、`g_presentW/H=0`（`syncPostViewport` 用 `g_out`）、`twPerfPrepassMasks` 直接 return、窗口仍在 40,40；`TW_PERF=0/1` 仅影响交互默认。

### 5.2 静态机位半频图像 A/B
`--shot -Res 2560x1440 -View aerial -Tod 21`（新 exe）：`TW_PERF=0` vs `TW_PERF=1` 的 `bmp_0` 逐像素（`tmp/m2/perf3/bmpdiff.mjs`，`ab/na2-perf0.bmp_0.bmp` / `na2-perf1.bmp_0.bmp`）：
`pixels=3686400 diffPixels=369484 (10.0%) maxDiff=45 meanAbs=0.0408 rmse=0.2371 bbox=全幅`。
→ 静态几何/主体一致（90% 像素逐字节相同）；差异集中在移动元素（1 帧滞后的海面/Snell/AO 与水面折射/反射中的船/浪），meanAbs 0.041 很小但 RMSE 0.237 略高于 QA compare 容差 0.2（该容差针对 shot 对参考图；交互实时帧本就不与 shot 逐字节比）。若 lead 要求「交互半频截图 vs shot」也 ≤0.2 RMSE，回退选项：`TW_PERF=0`（交互全 prepass，night-aerial EMA ~65）或改为仅 NormalDepth 半频（SceneCopy 每帧，未实测，预计 EMA ~68–69）。

## 6. 风险 / 回退 / 遗留

1. **OOM 警告（§3）**：walker 路径既有现象，非本改动；建议属主跟进。若 lead 的最终验收脚本把 `GL error|out of memory` 当 WARN（`tools/shot.ps1` 的 `-match` 判据），**`--shot` 默认无 OOM**，不受影响；交互测试脚本若检查日志需排除或改用静态机位。
2. **交互视觉（§4.5）**：半频 prepass 的 1 帧滞后未做运动录屏评估；静态画面一致。回退：`TW_PERF=0`（交互全 prepass，night-aerial EMA ≈65–66 → 不达 70）；或 lead 选择「仅 NormalDepth 半频」。
3. **外部并发负载**：本机同时有多个 agent 的 shot/构建/交互游戏，fps 行若明显偏低（如 <50）为外部负载；矩阵中标注/重测。复现请在 `Get-Process osgVerse_Tidewater` 为空时跑。
4. **`--shot` 绝对 hash**：内容自 14:18 基线后已变（forest5 carpet 等），960/2560 的 hash 与 QA 旧基线不同属内容漂移；我的改动在 shot 路径不执行（A/B 与代码路径见 §5）。最终以 lead 集成 exe + QA 参考图 compare 复核。
5. **`-Res` 语义**：交互模式 `TW_RES` 现为**窗口预设**（内部输出固定 2560×1440）；`--shot` 下 `TW_RES` 仍为请求分辨率/输出（旧行为）。`-Res 2560x1267` 只在 shot 有意义；交互窗口预设均为 16:9。
6. **非 16:9 桌面**：内部输出=桌面尺寸；预设 16:9 窗口在非 16:9 桌面会轻微拉伸（本机 16:9 无影响）。全屏用 monitor rect（含任务栏区域，实测盖住任务栏）。
7. **VSync**：运行时 `setVSync` 已接（`wglSwapIntervalEXT`），本次未逐一实测开/关帧率（`TW_VSYNC=1` 旧行为保留）；面板默认关。
8. **面板/HUD/鼠标/相机**：H 开面板释放鼠标（ux5 提供）；鼠标相对 look 不依赖窗口尺寸（player 用相对位移；窗口切换时 `haveLast=false` 防跳）；点击/键盘事件经 OSG 事件队列（F11/Alt+Enter/H/Esc 实测/联调）。HUD 的 fps 显示启动瞬间可能为 "1"（ux5，非阻塞）。
9. **窗口位置**：窗口化预设居中（2400×1350→80,45；1600×900→480,270；1920×1080→320,180）；`TW_RES` 任意值也居中。`--shot` 仍 40,40。
10. **`run_tidewater.ps1`**：`-Fullscreen` 已转发 `TW_FULLSCREEN=1`，默认 `-Res 1280x720` 作为窗口预设（退出全屏回到 1280×720）；`-Res 2560x1440` 或 `-Fullscreen` 得全屏/等大窗口。

## 7. 复现命令
```powershell
# build
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 全屏/窗口/F11/Alt+Enter/面板截图（自清理；日志+进度+PNG）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/perf4/fs_test.ps1 -Mode toggle -Out tmp/m2/perf4/ui -StartFullscreen 1
# 面板切 1920x1080（TW_PANELACT 120:139:2）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/perf4/fs_test.ps1 -Mode panel -Res 1600x900 -PanelAct "res:2" -Out tmp/m2/perf4/ui-panel-res
# 交互 20 机位全屏矩阵（每机位启动→9s→WM_CLOSE；确保无其他 osgVerse_Tidewater）
#   fs-<view>.log / -desktop 截图在 tmp/m2/perf4/win/，结果 ifs-matrix.txt
# shot 2560x1440 A/B（TW_PERF=0/1）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/perf4/one.ps1 -View night-aerial -Tod 21 -ExtraEnv "TW_PERF=1" -Res 2560x1440 -Tag na-perf1 -OutDir tmp/m2/perf4/ab
# 960 / 2560x1267 hash
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/perf4/one.ps1 -View beach -Res 960x540 -Tag b960 -OutDir tmp/m2/perf4/ab
```
证据目录：`tmp/m2/perf4/`（`ui-*.png`、`ui.log`、`fs_out.txt`、`iframe` 矩阵 `ifs-matrix.txt`+`win/fs-*.log`、`win/*.log`、`ab/`、`attr/`、`attr2/`、`pl/`、`base1440/`、脚本 `fs_test.ps1`/`win_fps.ps1`/`one.ps1`/`run_matrix.ps1`）。

## 8. 文件清单（本 agent 改动）
- 新：`osgverse/applications/tidewater_demo/window.inc`
- 改：`osgverse/applications/tidewater_demo/tidewater_main.cpp`（~+150 行：window.inc include/impl、TimeScaleHandler F11/Alt+Enter/H、窗口创建、init/全屏、glue、prepass mask、present viewport 同步）
- 改：`osgverse/applications/tidewater_demo/post_process.inc`（`g_presentW/H` + `syncPostViewport` 9 行）
- 未改：`panel.inc`（ux5）、`gbuffer.inc`、`shadow_map.inc`、`scene_copy.inc`、`fft_ocean.inc`、`tunables.inc`（ux5 显示/HUD 变量与回调）、`shell.inc`（ux5 HUD/键；窗口跟随沿用既有逻辑）。
- 未 commit/push。
