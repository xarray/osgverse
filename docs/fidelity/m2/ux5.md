# Wave 14 — ux5：面板/操作手感、显示/帧率设置、启动/控制提示

执行：ux5（task-52），2026-12-15 15:20–16:20。**不 commit/push**。工作树同时含 perf4（window/全屏/帧率）、coast5、night5、forest5 的并行改动；本任务只改
`panel.inc`、`tunables.inc`、`player.inc`、`boat_controller.inc`、`shell.inc`（start/HUD/F1/overlay 文字与 HUD/fps 模式），**未改** `main`（`window.inc`/F11/Alt+Enter/H 释放鼠标/`cbSet*` glue 由 perf4 落盘；`tidewater_main.cpp` 的改动均非本任务）、未改渲染内容/village/veg/海岸/NPC/audio。

**交付 exe（最终内容 + 本任务）**：`build/verse/bin/osgVerse_Tidewater.exe` 16:17:52 / 3,392,512 B / sha256 `8915CAA510B7F6B62B5DBD7CF8E0F4BE00589048D3FEEB604FF8B38F953CD5E4`（含 in-flight 内容；lead 最终集成 exe 以 lead 重编为准）。证据全部在 `tmp/m2/ux5/`（119 张 PNG + 日志/CSV），控件总表 `tmp/m2/ux5/panel-list.tsv`。

---

## 0. 结论摘要

1. **新「显示」页（第 10 页，161 控件/10 页）**：分辨率 5 档、全屏、垂直同步、HUD 显示、帧率/CPU 浮层、当前窗口/输出·场景尺寸/主显示器/帧率信息行；「操作手感」组：鼠标灵敏度 0.4–2.5×、反转 X/Y、FOV 60–90°、镜头升降平滑、船油门响应、船转向响应、追尾相机跟随、恢复默认手感；`相机` 页的 FOV 行移到本页（范围 35–100 → 60–90，默认仍 62）。
2. **默认值 = 现状（逐字节可证）**：最终 exe 960×540 beach **`82DBE863B711DA9223244C4E114A8C2292501369EE69E33BC7A76A97FA09893D`**，两次运行一致，且**等于 lead 给出的最终内容基线 `82DBE863…`**；本任务不改任何 shader/uniform/渲染路径，默认灵敏度 1.0/FOV 62/反轴关/油门转向 1.0/跟随 6.0/eyeSpring 6.0 与旧常量逐值相同，`--shot` 下 shell/panel 不参与合成。960 与 HEAD 基线 `E9520CE6…` 的差异来自并行内容（ocean/village/wood/canopy 等），非本任务（见 §5）。
3. **交互闭合**：面板 `全屏` → `window: fullscreen 2560x1440`、`显示: fullscreen on`（日志）；面板 `垂直同步` → `window: vsync on` / `display: vsync on`；分辨率 chip → `window: resolution preset 1600x900` / `display: resolution -> 1600x900`；`恢复默认手感` → `feel: reset to defaults (...)`。F11/Alt+Enter/面板全屏↔窗口/面板贴右缘由 **perf4** 在交互模式实测（`tmp/m2/perf4/ui-*.png`），本任务补 `panelFollowHost()` 重锚（窗口尺寸变化时卡片贴右上，约 132px 偏移修复）。
4. **面板交互**：10 个 tab 全部完整显示（inactive 改 10.5px 字体，修复 2 字被截成「海…」）；行 hover/press 高亮 + 左侧 aqua 刻度；滑条轨道/值/拇指在 hover 轨道与拖动时点亮（`display_hover/active`）；按钮 press 态（`display_press`）；每页滚动位置记忆；滚动越界不再出现空白帧（`layout()` 先夹取再建 hit）；960×540/1600×900 自动封顶+滚动，2560×1440 整页 560×1274 无滚动条、无截断；`listControls()` 修复 `resSel=-1` 时 `opts[-1]` 崩溃（原 960 面板列表必崩）。
5. **start/F1/HUD**：start 保留 keyart 与英文 CTA，新增中文「点击画面，或按 Enter / Space 开始」+ 两行键位提示（移动/交互；开始后 H/F1/P/F/Esc）；F1 表新增 Tab / F11+Alt+Enter / Esc 两行，20 行无「…」截断；HUD 提示含 Shift/空格、交互提示改 aqua pill 大字（`E Board boat` 等）；HUD 与 fps 浮层可独立开关（`hud-full/no-fps/fpsonly/none` 四态截图）。
6. **手感**：鼠标灵敏度实测（面板滑条 1.00→2.00×：yaw Δ −2.1780 → −4.3560 rad，严格 2×）；反转 X（+2.1780，符号翻转）、反转 Y（pitch 符号翻转并对称夹限）；FOV 面板 62→85：日志 `projection fovy=85`，图像 hash 变化；E 0.3s 锁 + step-ashore 0.6s 宽限；board/drive 脚本全链路通过（`E Take the helm`/`E Step ashore` 稳定、离舵后 E 锁防立刻回舵、`E Jump overboard` 只在海上出现）。

---

## 1. 改动清单（file:line，最终 exe 对应源码）

### `osgverse/applications/tidewater_demo/tunables.inc`（+236 行）
| 位置 | 内容 |
|---|---|
| `:322-340` | `Values` 新字段：显示 `fullscreen/vsync/showHud/showFps/winW/winH/outW/outH/deskW/deskH/dispReady`（全部运行态、不落盘）；手感 `mouseSens=1.0 / invertY=false / invertX=false / eyeSpring=6.0 / boatThrottle=1.0 / boatSteer=1.0 / chaseFollow=6.0`（默认=旧行为） |
| `:452-456` | 显示回调：`cbSetResolution(int,int)`、`cbSetFullscreen(bool)`、`cbSetVSync(bool)->bool`、`cbDisplaySync()`（perf4 在 main ~4902 赋值，调 `twWindow::*`） |
| `:529-535` | 新 `TW_FOV` / `TW_MOUSESENS` / `TW_EYESPRING` / `TW_BOATTHROTTLE` / `TW_BOATSTEER` / `TW_CHASEFOLLOW`（A/B 用）；`TW_INVERTX/Y`、`TW_HUD`（showHud+showFps） |
| `:754-878` | 显示/手感 helpers：`kResPresets[5]`、`infoWindow/infoOutput/infoDesktop/infoFpsCpu`、`syncResSel`、`applyResolution/applyFullscreen/applyVSync`、`resetFeel` |
| `:895-905` | `resetAll()`：恢复默认后把 HUD/fps 置 on、窗口回窗口化、vsync off |
| `:1017-1058` | `populate()`：`cbDisplaySync()+syncResSel()` 先同步；`相机` 页 FOV 行移出；新增第 10 页 `显示`（控件 138–160，见 §2） |
| `:1116-1124` | `listControls()` 修 `K_SELECT` 越界（`resSel=-1` 时不再读 `opts[-1]`，修 960 面板构建崩溃） |
| `:1230-1260` | `tick()`：新增 `K_BUTTON` 分支（`恢复默认手感`/`重置全部设置`/`自由相机` 可经 `TW_PANELACT` 走真实 handler） |
| `:1282-1308` | `panelVisible()`、`panelNextTab()`（Tab/Shift+Tab）、`hide(const char* how="photo mode")`（Esc 用 `"Esc"`） |
| `:1425-1445` | `apply()`：每帧 `cbDisplaySync(); syncResSel()`；`winW/winH` 变化时 `panelFollowHost()`（面板重锚） |

### `osgverse/applications/tidewater_demo/panel.inc`（+161 行）
| 位置 | 内容 |
|---|---|
| `:90-95` | `g_press`（按下反馈）、`g_tabScroll[32]`（每页滚动记忆） |
| `:125-135` | `kTabLabel`/`kTabLabelEn` 加 `显示/Display`，`kTabCount=10` |
| `:191-192` | 新值格式：`11` = `%.2f×`（灵敏度/油门/转向），`12` = `%.1f×`（升降平滑/追尾跟随） |
| `:259-370` | `drawIcon` 新增 case 9 显示器图标；case 8 音频（原 default） |
| `:510-520` | `layout()` 开头先按 `pageHeight` 夹取 `g_scroll`（修复滚轮越界后一帧空白/命中错位） |
| `:627-658` | `panelFollowHost()`：WS_CHILD 卡片随宿主 client 宽重锚右上（全屏/分辨率切换）；`panelExpand/panelShowExpanded` 先调用 |
| `:775-830` | tab 条：inactive 用 `g_fSmall` 10.5px，10 个中文标签全部完整 |
| `:940-1030` | 行 hover/press 背景+左刻度；滑条轨道/值/拇指 hover/拖动反馈；开关/按钮 press 态 |
| `:1200-1400` | `dumpAllTabs`：`tab0..9` + 新增 `display_hover/active/press/bottom`；`switchTab` 记忆每页滚动；`panelFoldAll` 清滚动记忆 |
| `:1690-1715` | `WM_LBUTTONDOWN/UP` 维护 `g_press`（脚本点击不置按下态） |

### `osgverse/applications/tidewater_demo/player.inc`（+62 行）
| 位置 | 内容 |
|---|---|
| `:273-288` | 左键：面板打开时**不捕获**；未捕获才抓取（点击不再误放），Esc 释放；面板打开时忽略鼠标位移 |
| `:358-386` | 手感 helpers：`lookSens()`（`LOOK_SENS*mouseSens`）、`lookDx/lookDy`（反轴）、`eyeSpring()`；`g_eLock` + `ePressed()`（E 0.3s 锁，命中总是消费）；`releaseMouse()`（H 开面板/Esc 释放，perf4 在 main 调用） |
| `:640-650, 700-760, 830-865` | 自由相机/行走/镜头更新用 `lookDx/lookDy/lookSens/eyeSpring`；`update()` 每帧递减 `g_eLock`；`E Board boat` 走 `ePressed()` |
| `:421-424` | `State.ashoreGrace`（step-ashore 宽限） |

### `osgverse/applications/tidewater_demo/boat_controller.inc`（+56 行）
| 位置 | 内容 |
|---|---|
| `:162, 187, 209, 302` | `boardBoat/takeHelm/leaveHelm/exitBoat` 置 `lockE()`；`exitBoat` 清 `ashoreGrace` |
| `:352-356` | 甲板视角 `lookDx/lookDy/lookSens` |
| `:430-470` | step-ashore 探针：成功 `ashoreGrace=0.60`；失败但 0.6s 内且仍在缓存出口 1.3m 内、船速<2.0 → 保持缓存（不再 0.25s 闪成 `E Jump overboard`）；priority 仍为 **near helm > step ashore > jump**；三处 E 改 `ePressed()` |
| `:487-500` | 油门/转向倍率 `boatThrottle/boatSteer`（1.0 时原值不变，clamp 仅对 >1.0 生效）；`ePressed()` 离舵 |
| `:512-535` | 舵/追尾视角反轴+灵敏度；追尾跟随 `exp(-dt*chaseFollow)`（默认 6.0 = 原 `exp(-dt*6)`） |

### `osgverse/applications/tidewater_demo/shell.inc`（+153 行）
| 位置 | 内容 |
|---|---|
| `:159-162` | `kHudHNoFps=90`、`kFpsW=182`、`kFpsH=40` |
| `:661-672` | `hudMode()`：2 完整 HUD / 1 仅 fps 浮层 / 0 无；start/help/photo 始终 0（`--shot` 默认不建 shell，保持原行为） |
| `:701-716` | Esc 顺序：help → photo → start → **面板开→`hide("Esc")` 消费** → 交回 player 释放鼠标；Tab/Shift+Tab：面板可见时切页 |
| `:758-772` | `idleHint()`：行走 `Shift 奔跑 · 空格 跳 · H 设置 · F1 控制 · P 拍照`；游泳 `Shift 快游 · 空格 上浮…`；甲板/驾驶 `E 交互 · V 视角…` |
| `:775-845` | `paintHud`：fps/CPU 行可隐藏（卡片缩为 90 高）；交互提示改 aqua pill + 13px 大字（`E Board boat` 等）；HUD 高度按 `Hd` 自适应 |
| `:847-870` | `paintFpsPill`：HUD 关、帧率浮层开时的 182×40 小卡 |
| `:1010-1025` | `paintAll`：HUD 三态；`layoutTarget` 使用 `hudMode()`（全屏/窗口由 perf4 跟随逻辑负责） |
| `:865-905` | start：保留英文 CTA；新增中文开始提示 + 两行键位条（620×58） |
| `:930-955` | F1：MOVE 6 + INTERACT 7 + UI 7 行（Tab / F11+Alt+Enter / Esc×2）；副标说明「点击抓取鼠标；面板开时 Esc 先关面板」 |

> 未改：`main`（perf4 改窗口/loop/F11/Alt+Enter/H 释放鼠标/cbSet* glue）、shader、渲染内容、audio、README/docs。

---

## 2. 新控件表（第 10 页「显示」，`panel-list.tsv` 138–160；共 161 控件/10 页）

| idx | kind | 标签 | 值/范围/默认 | 绑定/行为 |
|---|---|---|---|---|
| 138 | folder | 显示 | — | — |
| 139 | select | 窗口分辨率 | 1280×720 / 1600×900 / 1920×1080 / 2400×1350 / 2560×1440；无匹配时不高亮 | `g_resSel` → `cbSetResolution`；每帧按实际窗口尺寸回选 |
| 140 | toggle | 全屏（F11 / Alt+Enter） | off（窗口化） | `g_v.fullscreen` → `cbSetFullscreen`；F11/Alt+Enter 由 perf4 改同一 `twWindow` 状态，面板每帧同步 |
| 141 | toggle | 垂直同步 | off（=现状） | `g_v.vsync` → `cbSetVSync`；失败自动回 off |
| 142 | info | 当前窗口 | `1600 x 900` / `2560 x 1440 (全屏)` | `twWindow::currentWindowSize/isFullscreen` |
| 143 | info | 输出 / 场景尺寸 | `2560 x 1440 (场景 2048 x 1152)`（交互）；`--shot` 为请求尺寸 | `currentOutputSize` + `g_renderW/H` |
| 144 | info | 主显示器 | `2560 x 1440` | `desktopSize` |
| 145 | info | 帧率 / 每帧 CPU | `93 fps / 8.2 ms` | 现有 `g_fps/g_cpuMs` |
| 146 | folder | HUD 与浮层 | — | — |
| 147 | toggle | HUD 显示 | on | `g_v.showHud`（shell 每帧读） |
| 148 | toggle | 帧率 / CPU 浮层 | on | `g_v.showFps`（HUD 内 fps 行 / 独立小卡） |
| 149 | note | 全屏/分辨率/鼠标 Esc 说明 | — | — |
| 150 | folder | 操作手感 | — | — |
| 151 | slider | 鼠标灵敏度 | 0.4–2.5，步 0.05，默认 **1.00×** | `g_v.mouseSens`；作用走/游/甲板/舵/追尾/自由相机 |
| 152 | toggle | 反转 Y 轴 | off | `g_v.invertY` |
| 153 | toggle | 反转 X 轴 | off | `g_v.invertX` |
| 154 | slider | 视野（FOV） | 60–90°，步 1，默认 **62°** | `g_v.fov` + `callFov()`（原 `相机` 页行移到此） |
| 155 | slider | 镜头升降平滑 | 2.0–10.0，步 0.5，默认 **6.0×** | `g_v.eyeSpring`（原 `EYE_SPRING=6.0`） |
| 156 | slider | 船油门响应 | 0.5–1.2，步 0.05，默认 **1.00×** | `g_v.boatThrottle` |
| 157 | slider | 船转向响应 | 0.5–1.5，步 0.05，默认 **1.00×** | `g_v.boatSteer` |
| 158 | slider | 追尾相机跟随 | 2.0–12.0，步 0.5，默认 **6.0×** | `g_v.chaseFollow`（原 `exp(-dt*6)`） |
| 159 | button | 恢复默认手感 | — | 重置手感/HUD/窗口化/vsync off，保留窗口尺寸与渲染设置 |
| 160 | note | 默认值=原版手感说明 | — | — |

`相机` 页：`船只视角 / 自由相机（F）/ 人眼适应 / 当前镜头`（FOV 行已移出）。

---

## 3. 验收证据

### 3.1 面板截图（`TW_PANEL=1;TW_SHELL=0;TW_PANELSHOT=<prefix>;TW_PANELSHOT_EXIT=1`，`--shot` 离屏 dump）
| 分辨率 | 输出 | 结论 |
|---|---|---|
| 960×540 | `p960_tab0..9.png` + hover/active/… + `display_hover/active/press/bottom`（27 张） | 卡片 560×508（宿主封顶），当前页可滚动；`tab9` 首屏显示分辨率/全屏/垂直同步/信息行/滚动条；`display_active` 滚到操作手感：灵敏度 1.00×、反轴、FOV 62° 轨道点亮；`display_bottom` 见 6.0×/1.00×/1.00×/6.0× 与恢复按钮/说明；无截断。日志 `161 controls, 10 tabs`，无 `panel dump ... missed`/WARN |
| 1600×900 | `p1600_*`（27 张） | 卡片 560×868（宿主封顶）可滚动；分辨率 chip 高亮 `1600 x 900`；当前窗口 `1600 x 900`、输出 `1600 x 900 (场景 1280 x 720)`（shot 模式=请求尺寸；交互模式见 §3.3） |
| 2560×1440 | `p2560_*`（27 张） | 卡片 560×1274 **整页无滚动条**；10 个 tab 完整（海面…显示）；操作手感全组+恢复按钮+说明全见；chip 高亮 `2560 x 1440`；当前窗口/输出 `2560 x 1440 (场景 2048 x 1152)`；无截断/溢出 |

关键图：`tmp/m2/ux5/p960_tab9.png`、`p960_display_active.png`、`p960_display_bottom.png`、`p960_display_press.png`、`p1600_tab9.png`、`p2560_tab9.png`。
控件表：`tmp/m2/ux5/panel-list.tsv`（162 行含表头）。

### 3.2 显示/全屏/垂直同步/重置（日志证据；交互联调由 perf4）
- 分辨率 chip（`TW_PANELACT=20:139:1`）：`window: windowed 1600x900 at 480,270 ...` → `window: resolution preset 1600x900` → `display: resolution -> 1600x900` → `panel action @frame 20: item 139 '窗口分辨率' pos 1`（`display-act.log`）。
- 全屏按钮（`20:140:0`）：`window: fullscreen 2560x1440 (monitor 0,0), internal output unchanged` → `display: fullscreen on`（`acttest.log`）。
- 垂直同步（`20:141:0`）：`window: vsync on` → `display: vsync on`（`act-vsync.log`）。
- 恢复默认手感（`20:159:0`）：`feel: reset to defaults (sens 1.00, FOV 62, invert off, eyeSpring 6.0, throttle/steer 1.0, chase 6.0, HUD/fps on, windowed, vsync off)`（`act-reset.log`）。
- HUD/浮层开关：`20:148:0` → `panel action @frame 20: item 148 '帧率 / CPU 浮层'` + `hud-nofps.shell.png`；`20:147:0` → `hud-fpsonly.shell.png`；`20:147:0;21:148:0`（交互脚本 env 直设，见 perf4 说明；shot 经 ExtraEnv 只能传首个动作）→ `hud-none.shell.png`。
- **F11 / Alt+Enter / 面板全屏↔窗口 / 面板贴右缘 / 真实 1600×900→1920×1080→全屏**：perf4 交互实测通过（`tmp/m2/perf4/ui-*.png`、`tmp/m2/perf4.md`）；本任务 `panelFollowHost()` 修复卡片在 2560×1440 下偏左 132px（perf4 发现，见 §1 panel.inc:627）。perf4 的交互日志亦见 `display: resolution -> 1920x1080`。
- 注意：`--shot` 下 `TW_PANELACT` 触发 `setFullscreen` 会真实改窗口（`acttest.log` 的 `window: fullscreen 2560x1440`），仅测试路径；默认 `--shot` 不构建/不操作面板，不影响静帧。

### 3.3 HUD / start / F1 / prompt（`-Res 960x540`，`TW_SHELL_SHOT=1`）
| 图 | 结论 |
|---|---|
| `shell-start.shell.png` | keyart 不变；CTA 保留 `Click / Enter / Space to start`；新增中文「点击画面，或按 Enter / Space 开始」；两行键位条：`WASD 移动 · 鼠标 视角 · Shift 奔跑 · 空格 跳/上浮 · E 交互` / `开始后：H 设置 · F1 控制表 · P 拍照 · F 自由相机 · Esc 释放鼠标`；无遮挡/无溢出 |
| `shell-f1.shell.png` | Controls 三列 20 行完整：E `Interact (board/helm/ashore)`、Tab、F11+Alt+Enter、Esc×2、副标含「面板开时 Esc 先关面板」；**无「…」截断**（首版 E 行加 `/jump` 被截，已回退） |
| `hud-full.shell.png` | 326×122 HUD；idle 提示 `Shift 奔跑 · 空格 跳 · H 设置 · F1 控制 · P 拍照` 单行不溢出 |
| `hud-nofps.shell.png` | HUD 关 fps 行 → 卡片缩为 326×90，品牌/时钟/模式/提示保留 |
| `hud-fpsonly.shell.png` | HUD 关 + 浮层开 → 182×40 小卡 `NN fps  CPU x ms` |
| `hud-none.shell.png` | 两者全关 → 无 overlay（`hudMode()==0`） |
| `prompt-board.shell.png` | 帧 5：HUD + aqua pill `E Board boat`（13px 大字），HUD 仍 326×122；prompt 替代 idle 提示行 |
| `shell-photo`（未重拍，逻辑未改） | `P` → photo；Esc 顺序 photo→panel→mouse 见 §1 |

### 3.4 输入/手感 A/B（960×540，walker + `TW_LOOK`，playlog 取 f20→f119 的 yaw/pitch 变化）
| 运行 | 设置 | yaw Δ (rad) | pitch Δ | 结论 |
|---|---|---|---|---|
| `look-def` | 默认 | **−2.1780** | 0 | 基准 = `10px × 0.0022 × 99`，与旧 `LOOK_SENS` 完全一致 |
| `look-sens2` | `TW_PANELACT=20:151:0.7619`（面板灵敏度 → 2.00×） | **−4.3560** | 0 | 严格 2×（−2.1780×2）；**面板滑条路径生效** |
| `look-invx` | `TW_INVERTX=1` | **+2.1780** | 0 | X 反轴生效（符号翻转） |
| `look-defy` | `TW_LOOK=0,10` 默认 | 0 | f20 0.4120 → f119 1.5000（夹限） | 基准 |
| `look-invy` | `TW_LOOK=0,10;TW_INVERTY=1` | 0 | f20 −0.5120 → f119 −1.5000 | Y 反轴生效（对称翻转/夹限） |
| `fov-panel` | `TW_PANELACT=20:154:0.8333`（面板 FOV→85°） | — | — | 日志 `projection fovy=62` → `projection fovy=85`；hash `5A3C0E6E…` ≠ 默认 |
| `fov-env` | `TW_FOV=85` | — | — | hash `C2B63331…` ≠ 默认（启动即 85，与帧 20 改的 TAA 历史不同） |

- 默认 exe 无参数 960 图：`82DBE863…`；`fov-panel`/`fov-env` 均改变输出且无异常 → FOV 生效且默认 62 不变。
- 船油门/转向/追尾跟随/eyeSpring：默认值 1.0/1.0/6.0/6.0 与旧代码常量逐值相同（`player.inc:358-386`、`boat_controller.inc:487-535`）；**未单独做非默认 A/B**（drive 默认链路通过；见 §7 残余）。
- 鼠标捕获：左键只在未捕获时抓取（不再点第二下误放）；面板打开时不捕获、不累积鼠标；H 开面板由 perf4 在 main `twPlayer::releaseMouse()` 释放；Esc 顺序见 §1（面板开→关面板不释放；面板关→player 释放）。交互实测由 perf4 的 F11/面板用例覆盖鼠标可用性；本任务未拍桌面捕获对比（见 §7）。

### 3.5 board / drive 脚本（`TW_BOARD_TEST` / `TW_DRIVE_TEST`，960×540，playlog CSV）
**board**（`board.csv` 351 行，capture frame 348）：
`f0 walk prompt='E Board boat' → f8 E → deck(2) → f71 prompt='E Take the helm' → f95 E → helm(3) → f96 prompt='E Leave helm | V camera' → f155 E leave helm → deck(2) → f156 prompt='E Take the helm'（离舵后站在舵位旁；E 锁 0.3s 防连按立刻回舵）→ f197 prompt='E Step ashore'（**稳定**，不再先闪 `E Jump overboard`）→ f316 E → walk(0) at (-61.7464, 33.5368, 2.3) → f317 prompt 恢复 'E Board boat' → f350`。
日志：`board boat -> deck`、`take helm -> boat mode (camera=helm, V toggles chase)`、`boat camera -> chase/helm`、`leave helm -> deck (boat speed 0.0093)`、`step ashore -> walk at -61.7464 33.5368 2.3 (boat speed 0.00915 dockDist 0.00378)`。
**drive**（`drive.csv` 423 行 / `audio_drive.csv`）：`f0 E Board boat → f8 deck → f71 E Take helm → f95 helm → f100-150 W → f170-195 D → f235 E leave helm → f236 prompt='E Take the helm'（E 锁）→ f271 prompt='E Jump overboard'（仅海上；step-ashore 不再误报）→ f389 E → swim(1) at (-66.3664, 43.4414, 0.1578) → f422 last mode=1(swim) boatSpeed=1.887`；日志 `jump overboard -> swim`、`audio: event splash`、`audio: stopped`。
与 Wave13 差异（均为预期）：① dock 处 `E Step ashore` 从 f197 起稳定（Wave13 为 f197 Jump→f259 Step 的切换）；② 离舵后 0.3s 内 E 被锁，不会立刻回舵；③ step-ashore 落点 -61.7464/33.5368 比 Wave13 (-61.667/33.553) 偏 ~8cm、船速 0.0091 vs 0.0147 —— 来自并行内容对水面/浮力的改动（coast5 water query/boat），非本任务逻辑；流程/模式/提示全部通过。

### 3.6 960 确定性与 2560 关键机位（最终 exe 8915CAA5…）
- **960×540 beach ×2**：`82DBE863B711DA9223244C4E114A8C2292501369EE69E33BC7A76A97FA09893D` 两次一致（`final960-a/b.bmp_0.bmp`）；**= lead 给出的最终内容基线 `82DBE863…`**。本任务在 `--shot` 默认下不进入 shell/panel/输入/手感路径（灵敏度 1.0、FOV 62、反轴关、油门/转向 1.0、跟随 6.0、eyeSpring 6.0；无 shader/uniform 改动），故默认静帧不变。HEAD 基线 `E9520CE6…` 与本 exe 的差异来自并行内容（`git diff --stat`：ocean.frag/terrain/village/wood/canopy_imp 等），与本任务无关。
- **2560×1267 关键机位**（最终 exe，`-View`，night 用 `TW_TOD=21`；与 Wave13 `tmp/m2/qa/wave13/` 不同内容基线，仅记录 hash 供 lead/QA 对最终集成 exe 做同内容对拍）：
  - beach `B7472FA6AF2D4DEB…`；village `84D695EB453085D3…`；night-village `673720145B3CCBE7…`；boatHelm `68B1573452B9EC08…`（`k2560-*.bmp_0.bmp`）。
  - 备注：16:11:17 构建（sha 3C59A456）时 village = `883BEDE3…`，16:17:52 最终构建变为 `84D695EB…`（期间 village/wood 内容被并行更新；其余三机位不变），进一步说明 hash 变化来自内容而非本任务。
  - **未做同内容 pre-ux5 2560 基线对拍**（本任务无独立渲染改动可开关；960 hash 与最终内容基线逐字节相同已隔离证明默认不变），请 lead/QA 在最终集成 exe 上以 20 机位对拍确认。

---

## 4. 交互联调（与 perf4）
- API 对齐：`twWindow::{ready,isFullscreen,setFullscreen,toggleFullscreen,setResolution,isVSync,setVSync,hasVSync,currentWindowSize,currentOutputSize,desktopSize}`；tunables 用 `cbSetResolution/cbSetFullscreen/cbSetVSync/cbDisplaySync`（main ~4902 glue）。F11/Alt+Enter 与 H 释放鼠标归 perf4（`TimeScaleHandler`）；`window.inc` include 在 `tunables.inc` 前。
- perf4 实测结论（`tmp/m2/perf4.md`）：F11 全屏↔2400×1350、Alt+Enter 双向、H 开面板（全屏/窗口面板贴右缘）、`TW_PANELACT` 139 chip→1920×1080、HUD/面板桌面截图均通过；`window.inc` + glue 已落地。
- **OOM 现象**：交互模式日志每帧 `Warning: detected OpenGL error 'out of memory' at after RenderBin::draw(..)`；perf4 A/B 定位为 **walker 更新路径**（`twPlayer::update`/lifeViewer/`twAudioFrame`），与窗口/present/prepass/面板无关：静态机位 `TW_DBGVIEW=beach`/`TW_WALKER=0` → 0 条；`--shot -View beach` → 0 条；`--shot + TW_WALKER=1` → 2/帧。**非本任务引入**（本任务未改 wildlife/audio；默认 shot 不触发）；本任务交互桌面截图因此未完成（脚本在 walker OOM 刷屏下未走完），改用 `--shot`/`TW_PANELSHOT`+perf4 交互证据；建议 lead 后续单独排查 walker/lifeViewer OOM（不影响 fps/画面，但污染日志）。
- 清理：测试脚本均带超时；已确认当前无本任务遗留交互窗口（`Get-Process osgVerse_Tidewater` 为空或仅他人在跑）。

---

## 5. 风险 / 未做 / 说明
1. **未做 `tidewater_settings.ini` 持久化**（任务可选）：为规避 `--shot` 确定性/读写污染，本轮不做；设置仅在会话内生效（`恢复默认手感`/`重置全部设置` 可复位）。建议后续加时用 `TW_SHOT`/argv 检测或独立 `--settings` 开关。
2. **船油门/转向/追尾/eyeSpring 的非默认 A/B 未跑**：默认值与旧常量逐值一致（1.0/1.0/6.0/6.0），drive 默认链路通过；高倍率 clamp 行为（油门 −1.0..1.2、转向 ±1.5）未做手感实测。
3. **2560 同内容基线对拍**：见 §3.6；960 hash = 最终内容基线已证明默认不变。village hash 在并行内容更新间变化，需以 lead 最终 exe 为准。
4. **交互桌面截图**：本任务未产出（walker OOM 刷屏 + 多实例抢 GPU）；全屏/分辨率/面板贴边/F11/Alt+Enter 由 perf4 交互实测截图（`tmp/m2/perf4/`）。面板按钮到 `twWindow` 的日志链在本任务 `--shot` 路径已逐项验证。
5. **Tab 顺序**：新页 `显示` 放第 10 个（索引 9），保留原 0–8 页索引（`TW_TAB=0..8` 语义不变）；`TW_PANELSHOT` dump 变为 `tab0..9`。
6. **F1 表**：混合英文行 + 中文 H/Tab 行（沿用 Wave11 风格）；行数 20（原 19）；`kHelpUi` 7 行在 960×540 内不越界（截图验证）。
7. **start 文案**：保留英文 CTA（QA/截图兼容），新增中文开始提示；若希望 CTA 本身中文化可改 `g_f.subtitle` 绘制，但会与既有 QA 描述不一致，故保留。
8. `TW_PANELACT` 经 `tools/shot.ps1 -ExtraEnv` 只能传首个动作（`;` 与 ExtraEnv 分隔符冲突，既有约定；多动作需直设 env 或 `TW_PANELACT_PIPE` 翻译）；本任务为每个动作单独跑一次，交互脚本内直设 env 可多动作。
9. 面板 10 页/161 控件（参考 6 tab/47）仍为中文扩展设计；`显示` 页在 960×540 需滚动（宿主封顶 508；滚动条可见、`display_bottom` 证据），1600×900 也需滚动（868），2560×1440 整页显示。

---

## 6. 证据文件索引（`tmp/m2/ux5/`）
- 面板：`p960_*`（27）、`p1600_*`（27）、`p2560_*`（27）；`panel-list.tsv`；日志 `panel960.log`、`panel1600.log`、`panel2560.log`。
- 显示动作：`display-act.log`（分辨率）、`acttest.log`（全屏）、`act-vsync.log`、`act-reset.log`。
- HUD/start/F1：`shell-start.shell.png`、`shell-f1.shell.png`、`hud-full/nofps/fpsonly/none.shell.png`、`prompt-board.shell.png`（+ `.log`、`.bmp_0.bmp`）。
- 手感：`look-def/sens2/invx/defy/invy.csv`（+ `.log`）、`fov-panel.log`、`fov-env.log`。
- 交互：`board.csv/.log`、`drive.csv/.log`、`audio_drive.csv`；`board.bmp_0.bmp`/`drive.bmp_0.bmp`；`board.png`/`drive.png`。
- 回归：`final960-a/b.bmp_0.bmp`；`k2560-{beach,village,night-village,boatHelm}.bmp_0.bmp` + `.log`。
- 参考：`base960.*`（开工前 14:18:32 exe / HEAD 内容，hash `E9520CE6…`，用于说明内容差异来源）；对照 `tmp/m2/panel_cn/`（Wave11 面板）、`tmp/m2/qa/wave13/`（Wave13 矩阵）。
