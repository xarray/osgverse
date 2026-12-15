# Tidewater 参考实现 vs C++/OSG 移植 —— UI / 输入 / 音频 / 游戏系统 审计

审计范围：`reference/src`（dgreenheck/tidewater，WebGPU 原版）与
`osgverse/applications/tidewater_demo`（C++17 + OSG 移植）在
**App 外壳/UI、玩家与控制、音频、游戏系统、URL/环境开关**五块的差距。
只读分析，未改源码、未构建、未提交；仅写本文件与 `tmp/audit/ui-game/` 下截图。

证据时间：2026-12-14。两次 demo 运行：

* `tmp/audit/ui-game/audit-launch.log` + `tmp/audit/ui-game/launch.png`（960×540，默认启动，无 `TW_PANEL`）
* `tmp/audit/ui-game/audit-panel.log` + `tmp/audit/ui-game/panel_tab0..7.png / panel_hover.png / panel_active.png`
  （`TW_PANEL=1 TW_PANELSHOT=... TW_PANELSHOT_EXIT=1`，无窗口交互的离屏面板导出）

---

## 0. 三句话结论

1. **场景/渲染层已经接近，缺的是"游戏外壳层"这一整层。** 参考的 `src/game` 17 个模块
   共 **5,495 行 JS**，`src/ui`（UI.js 3571 + AppUI.js 293 + ui.css 2610 + icons.js 127）共
   **6,601 行**，`src/audio` 共 **1,460 行**，`src/player`（含 BoatController/BoatSpray/FlyCamera）
   共 **1,742 行**；移植侧对应 `player.inc` 701 行、`audio.inc` 148 行、`panel.inc` 1222 +
   `tunables.inc` 1054 行，而 **game 与 HUD 为 0 行**。
2. 当前可执行程序的实际启动状态（`launch.png`）：**没有 loading 页、没有标题/开始覆盖层、
   没有 FPS/HUD、没有准星/提示/提示音；按 H 只弹一个独立的不透明子窗口设置面板**。
   参考启动流程是：`index.html` 的 keyart 加载页（进度条 + 8 条 tips）→ 隐藏 loader →
   "Click to explore" 开始覆盖层 → 点击后 pointer lock + 音频 resume。
3. 音频**全静音**：`audio.inc` 需要 `assets/audio/surf.wav|wind.wav|gulls.wav`，资产目录里
   `assets/audio/` 根本不存在；而且这三个文件名与上游 `public/audio` 的
   `surf_far.ogg / wind.ogg / gull.ogg` 不一致（`audio.inc:37-41` vs `soundBank.js:7-40`）。
   每次运行日志都打印 `audio: missing ...`（`build/live10.log:38-41`、`tmp/audit/ui-game/audit-panel.log`）。

---

## 1. 现状量化

| 子系统 | 参考 | 行数 | 移植 | 行数 | 覆盖 |
|---|---|---|---|---|---|
| 玩家/相机 | `player/Player.js`, `FlyCamera.js` | 807 + 63 | `player.inc` | 701 | 走/游/飞已移植；船/甲板/碰撞/交互无 |
| 碰撞世界 | `world/Colliders.js` + 各处 addBox | 152 + 44 盒 | 无 | 0 | 只用地形高度 + boardwalk/pier 板面 |
| UI 框架与 HUD | `ui/UI.js`, `AppUI.js`, `ui.css`, `icons.js` | 6,601 | `panel.inc` 面板 + `tunables.inc` | 2,276 | 只有设置面板（且是独立窗口） |
| 音频 | `audio/SoundScape.js`, `soundBank.js` | 1,460 | `audio.inc` | 148 | 3 层 MCI 概念，但 0 文件可播 |
| 游戏 | `game/*.js` 17 个模块 | 5,495 | 无 | 0 | 无 |
| 标题/加载/开始 | `index.html` + `main.js` + UI.js loader/start | — | 仅一个 12.4 MB 静态叠图（资产缺失） | — | 无开始流程 |

参考面板控件数：`AppUI.js` 里 `addSlider/addToggle/addSelect/addButton/addPresets/addTimeOfDay/addInfo`
共 **47 个控件调用、6 个 tab**（`AppUI.js:88-242`；`Cirrus` 等条件行在默认 SkyProClouds 下不出现）。
移植面板：**129 个 item、8 个 tab**（运行日志 `settings panel: 129 controls, 8 tabs, shown`，
`tunables.inc:488-688`，`panel.inc:121-124`）。"8 tab/129 控件"不是参考的镜像，是移植自建的超集。

---

## 2. App 外壳 / UI（含标题、加载、开始、HUD、覆盖层）

| ID | 参考（file:line） | 移植（file:line） | 差距 | 影响 | 修复方向 | 工时 |
|---|---|---|---|---|---|---|
| A1 | `index.html:23-54`、`UI.js:3220-3343` | 无（只有启动日志 `tidewater_main.cpp:3062-3063`） | 无 keyart 加载页：无 keyart 背景、品牌区、进度条/百分比/耗时、编译提示、8 条轮播 tips | P1 首屏观感 | 用 GDI+ 全屏 layered 窗口画 keyart + 进度 + tips；启动阶段已有 `twTick()` 可喂进度 | M 3-5d |
| A2 | `main.js:35-40`、`UI.js:2185-2203,3162-3211`、`App.js:355-361` | 无；启动直接进 walker（`tidewater_main.cpp:3008-3032`），点击只切换鼠标捕获（`player.inc:242-256`） | 无 "Click to explore" 开始覆盖层；无"首次点击才 pointer lock/音频 resume" | P1 | 全屏 overlay，点击/Enter/Space 关闭；第一次点击请求鼠标捕获（或真正的 pointer lock）并启动音频 | M 2-3d |
| A3 | 参考的"标题"= loader/start，无持久标题卡 | 烘焙静态叠图：`post_process.inc:200-216`、`textures.inc:540-568`、`tidewater_main.cpp:2346` | `assets/overlays/title_2400x1350.raw` 缺失 → `titleAmount=0`（`post_process.inc:204-209`）；即使补回资产，它也是**永久静态叠图**，没有关闭/开始逻辑（只能 `TW_TITLE=0`） | P1 | 不要恢复静态卡；用 keyart（`reference/public/ui/keyart*.jpg` 仍在）做 A2 的开始/加载页；`titleOverlay` 路径退役 | S-M |
| A4 | `App.js:562-587`、`UI.js:1920-1981`、`index.html:22` | 无屏幕 HUD；`g_fps` 只进日志和面板 info 行（`tunables.inc:366-371,618`） | 无 FPS/ms/max、无 sparkline、无品牌/模式 chip（Walking/Swimming/Diving/On deck/Boat） | P1 | 最小 HUD：fps/ms/模式；后续接 `AppUI.js:248-291` 的 mode/boat/depth 状态 | M 3-5d |
| A5 | `UI.js:1940-1947`、`AppUI.js:266-270` | 无 | 无 "TIDEWATER" 品牌行 + 模式图标/文字 | P2 | 并入 A4 | S |
| A6 | `UI.js:1952-1956,2719-2749`、`Player.js:163,682,750` | 无 | 无底部交互提示（kbd + 文本，如 E Board boat / Take the helm / R Take out the rod） | P1（与 B2 绑定） | 与交互键一起做 | S-M |
| A7 | `UI.js:1983-2061,2751-2914`、`AppUI.js:274-290` | 无 | 无船仪表（油门条、RPM 弧、速度、罗盘/艏向）、无深度表（浮潜/下潜） | P1（船驾驶层） | 船可驾驶后再做；GDI+ 画 arc/罗盘 | M 3-4d |
| A8 | `UI.js:2122-2183,2345-2357` | 无；面板 footer 只有 H/T/+/-（`panel.inc:859-862`） | 无 F1/`?` 控制说明卡（三栏：Move/Interact/Interface + 玩法说明 + Replay guide） | P1 | GDI+ 卡片；控件清单可直接从 README 表生成 | S-M 1-2d |
| A9 | `UI.js:3116-3158,2374-2377`、`ui.css:.is-photo` | 无 | 无 P 拍照模式（隐藏全部 UI、只留 `P Exit photo mode` 提示、2.4 s 淡出） | P2（但做参考截图对照很有用） | 用 `TW_PANEL=0`/新 `TW_PHOTO=1` 先替代，再加 P 键 | S 1d |
| A10 | `App.js:479-502,610` | `TimeScaleHandler` 只处理 `+/-/0/H`（`tidewater_main.cpp:195-211`），但 footer 宣传 `T 时间`（`panel.inc:859-862`） | **T 暂停时间未实现，且面板还在宣传它** | P1 | 在 handler 里 `g_v.advance=!g_v.advance`（同步面板 `sun.addToggle`），或直接映射参考 `toggleTime()` | S 0.5d |
| A11 | `App.js:618-623`、`SoundScape.js:244-257` | 无 | 无 M 静音；无总音量（参考 masterVolume 0..1，平方感知） | P1（有声后立即可感） | 随音频一起加；`audio.inc` 增加 master target 增益 | S |
| A12 | `UI.js:3021-3070` | 只有 `OSG_NOTICE` | 无 toast（顶部居中、最多 4 条、bump 动画） | P2 | HUD overlay 的文本队列 | S |
| A13 | `UI.js:2382-2400` | 无 | 无 5 s 无输入后 HUD 半隐（`is-idle`） | P2 | CSS 等价用 alpha 插值 | S |
| A14 | `game/Minimap.js:5-13,101-150` | 无 | 无右下角圆形小地图（地形烘焙、深度着色、Joe/Marta/船标记、罗盘 N、鱼探圈） | P2（游戏层） | 从 `terrain_data` 烘焙 640² 图 + GDI+ 圆形裁剪 | M 3-4d |
| A15 | `GameHUD.js:167-470`、`Guide.js:68-103` | 无 | 无钱包/冰箱、无钓线张力条、无咬钩 "!"、无抛竿力度条、无 I/Tab 背包、无鱼摊交易/商店面板、无全屏 catch card、无首次引导卡/一次性 tips | P0（若目标是"游戏复刻"） | 见第 6 节；需 HUD 基础设施（A4）先落地 | L 10-15d |
| A16 | 参考持久化只有：当前 tab `UI.js:2579-2585,2631-2639`；游戏存档 `GameState.js:4`；guide seen `Guide.js:13,212-226`。设置本身不持久化 | 无任何持久化（C++ 面板值只在进程内；没有 ini/registry/json 写入） | tab 记忆、游戏存档、guide seen 全缺 | P2（tab）；P0（游戏存档，若游戏层） | 面板值可选 ini；游戏存档用 `%APPDATA%/Tidewater/save.json` 之类 | S / 随游戏 |
| A17 | 面板：`ui.css:49,1169-1212`（宽 `340*--tw-u`≈340 px、右侧满高玻璃卡、rail 折叠、header 三个动作按钮 Photo/Help/Collapse、footer `H Hide · F1 Controls · P Photo`）、`UI.js:2063-2120` | `panel.inc`：独立子窗口 `g_win`，`474×760` 固定（`panel.inc:115-124,734-776`），位置右上，`WS_EX_NOACTIVATE`，实际是**不透明** child（日志 `panel is an opaque child...`），8 tab、无 rail、header 只有一个 ×、footer 中文 | 不是"镜像"：尺寸/定位/透明度/交互面积/动作按钮/rail 都不同；在 960×540 或 1280×720 下 760 px 高的面板高于窗口 | P2 | 在 GL 同一窗口内画（post 叠一层 GDI+/纹理 HUD），按 `--tw-u` 缩放，做成右侧满高玻璃卡；补 rail 折叠与 Photo/Help 按钮；`releasePointerOnPanel` 等价行为 | M-L 4-8d |
| A18 | 默认海况 = Breezy：`OceanFFT.js:90`（wind 7、dir 25、fetch 120、chop 0.9、swell 0.48）、`OceanFFT.js:102` chop .9、`ShoreWaves.js:180-188`、`AppUI.js:6-12,24-54` | `tunables.inc:45-48`：wind **9.0**、chop **0.92**；预设 chip 默认选中 Breezy（`tunables.inc:91,416-421`） | 面板显示 "Breezy" 已选中，但实际风 9.0 m/s、chop .92 ≠ Breezy 的 7.0/.90；白浪阈值随之从参考的 foamBias 0.58 变成 0.60（公式见 `AppUI.js:69-77`，移植 `tidewater_main.cpp:3150-3153`） | P1 | `wind=7.0f`、`chop=0.90f`；preset 选中态由"值等于预设值"推导，而不是硬编码 1 | S 0.5d |
| A19 | 参考面板 6 tab：Ocean/Shore/Sky/Camera/Effects/Performance；无 Cirrus（默认 SkyProClouds 无此参数）、无 Turbidity/Swash gain/Break push/云层手动参数、无 Debug 通道 | 移植 8 tab，多出 Sim/Debug；多出 Turbidity、Swash gain、Break push、Cirrus、6 个 Cloud tuning、Weight/水下/调试通道、MSAA/Shadow map/Scene copy/Normal-depth/Shore sim/Fixed pipeline/植被 LOD、Performance log 等 | 面向最终用户的面板被工程参数淹没；参考里这些值多数是自动/常量 | P2 | 保留但收进 Debug 页；默认页只放参考同级行 | S |
| A20 | 面板打开会 `document.exitPointerLock()`（`UI.js:2660-2687`），并把 UI 指针/滚轮/键盘与画布隔离（`UI.js:2322-2339`） | 面板是独立子窗口；打开时不会释放鼠标捕获（`player.inc` 的 `captured` 仍在），鼠标在 GL 窗口里移动仍会转视角 | 打开面板后操作别扭；两套输入焦点 | P2 | 面板 show 前 `captured=false` + 恢复箭头；面板内部不把键盘传给 GL | S 1d |

补充：参考 `UI.js:1901-1902` 会删掉 index.html 的临时 `#fps`，由 HUD 接管；移植没有这个"临时 FPS"，
所以 `launch.png` 上完全没有任何 UI 痕迹。

### 2.1 设置面板专项（对照 `panel_tab0.png` / `panel_tab5.png`）

| 项目 | 参考 | 移植现状 | 结论 |
|---|---|---|---|
| tab 数/标签 | 6：Ocean/Shore/Sky/Camera/Effects/Performance（`AppUI.js:89,123,155,188,200,224`） | 8："Ocean/Shore/Sky/Camera/Effects/Performance/Sim/Debug"（`panel.inc:121-124`） | 多出 2 页；`panel_tab5.png` 里 "Perfor..." 已被截断 |
| 控件数 | 47 个 add 调用 | 129 个 item | 超集，不是镜像 |
| 行标签语言 | 全英文 | 外壳中文（"画质设置""隐藏""时间""重启"），行标签英文（`panel.inc:532,674,859-862` + `g_items[i].label`） | 中英混杂；若要做中文版应统一，反之应回到英文 |
| 默认值 | 见 A18；haze 1.6、shafts 1.0、cloud cover 0.49、caustics 0.75、exposure 0.55（EV 0）、fov 62（`AirHaze.js:87,90`、`SkyProClouds.js:32`、`Caustics.js:159`、`App.js:76-81`、`Engine.js:31`） | 除 wind/chop 外基本一致；cirrus 0.25 是移植自加 | 只差 A18 两处 |
| 预设 | Calm/Breezy/Choppy/Storm 数值（`AppUI.js:7-12`） | 完全一致（`tunables.inc:416-421`） | 已对齐 |
| 每行 reset | `UI.js:340-360`（reset 按钮 + modified 高亮） | 有 modified 色与默认刻度（`panel.inc:486,668,688-698`），**没有每行 reset 按钮**；只有 Sim 页 "Reset all settings"（`tunables.inc:654`） | 缺 |
| tooltip | 每个 slider 有 `data-tip`（`UI.js:329-360`） | 无 | 缺（参考的 tooltip 是解释参数含义的主要途径） |
| 数值直接编辑 | 点击数值进入输入框（`UI.js:419,668-720`）、键盘方向键微调、Shift 精细拖动（`UI.js:539-668`）、双击行标签 reset（`UI.js:327-360`） | 只有拖动/点击（`panel.inc` 的 WM_MOUSEMOVE/LBUTTON） | 缺 |
| 时间选择盘 | SVG 24h 表盘（`UI.js:1273-1620`） | 普通 0-24 slider（`tunables.inc:539`） | 视觉差异 |
| 下拉/分段 | SelectControl 分段或下拉菜单（`UI.js:784-930`） | 分段按钮（`selectRow`） | 基本等价 |
| tab 记忆 | localStorage（`UI.js:2579-2585,2631-2639`） | 无 | 缺 |
| rail 折叠/展开 | `UI.js:2109-2118`、`togglePanel` | 无 rail；只能 H 关闭/打开 | 缺 |
| 重启标记 | 参考没有"重启才生效"的行（全部实时） | 多处 "重启"（`panel.inc:674,727,748`；如 MSAA/Shadow map/Render scale/Scene copy 等） | 语义不同；至少要在打开面板时提示 |
| 字号/对齐 | CSS 设计系统（`ui.css:5-49`，`--tw-u` 缩放） | GDI+ 固定像素再乘 DPI（`tunables.inc:457-480`），960×540/720p 下并不等比 | 视觉差异 |

---

## 3. 玩家与控制

参考 `Player.js` 有 4 种模式：`walk / swim / deck / boat`（`Player.js:29-34`），
加 `FlyCamera` 自由视角；移植 `player.inc:325-355` 只有 `mode 0 walk / 1 swim`。

| ID | 参考（file:line） | 移植（file:line） | 差距 | 影响 | 修复 | 工时 |
|---|---|---|---|---|---|---|
| B1 | `Player.js:240,341`（`colliders.resolveCapsule`）、`Player.js:112-120`（`groundHeightAt`）、`Colliders.js:5-150`；盒由 `Village.js`(15)、`Pier.js`(11)、`Buildings.js`(10)、`FishStand.js`(2)、`Chandlery.js`(2)、`Boardwalk.js`(2)、`Rocks.js/Props.js`(各 1) 注册，共 44 个 | `player.inc:10-13` 自认"无 collider 列表"；`player.inc:376-387` 只用 `islandHeight + twBoardwalk::walkDeckAt + twPier::walkDeckAt`；`RADIUS/HEIGHT` 常量定义了但**从未使用**（`player.inc:41-42`） | 可穿过房屋、鱼摊柜台、护墙、栏杆、灯柱、木桶、船体；不能站上楼梯/栈桥板以外的可走盒 | P0（探索沉浸感；走在参考里被挡的物件会立刻出戏） | 新增 `twColliders`：盒/圆柱 + `resolveCapsule` + `groundHeightAt`；数据从参考 44 个盒的布局（或从 Village/Pier 的布局数据重新导出）烘焙成表 | M 5-8d |
| B2 | `Player.js:160-170`（E Board boat）、`Player.js:680-717`（E Take the helm / Step ashore / Jump overboard）、`Game.js:355-375`（E 交易）、`UI.js` prompt | 无：E 只出现在自由相机的"下降"（`player.inc:505-506`），`K_E` 有定义但无交互 | 不能上船/掌舵/下船/交易；参考的 E 是探索核心 | P0（进入游戏循环的前置） | 先做交互框架（最近目标 + prompt + hit('E')），再挂船/摊贩 | M 3-5d |
| B3 | `Player.js:122-130,413-465,587-726,728-805`（boardBoat/takeHelm/leaveHelm/exitBoat/updateDeck/updateBoat；V 切换 1/3 人称） | 无 deck/boat 模式；船是自动/脚本驱动：`boat.inc:671-713` 的 `TW_BOAT_DRIVE=1` 才 W/S/A/D，`boat.inc:1530`；相机用面板 `TW_BOATCAM_MODE`（`tunables.inc:161`、`tidewater_main.cpp:3167-3175`） | 不能走上甲板（船在晃、人会跟着晃）、不能掌舵、不能 V 切视角；参考的"walk the deck / wheelhouse"完全没有 | P0（"船"是参考主玩法） | deck 模式（船体局部坐标 + 可走盒 + 墙推挤）、helm 输入、V、上下船；船物理已有 | L 6-10d |
| B4 | `Player.js:374-409`（梯子：Space/W 爬，`tag:'ladder'`）、`Player.js:692-712`（岸上落点缓存） | 无 | 水中不能爬梯上岸；只能游到浅滩站起 | P1 | 随 B1/B3 | S-M |
| B5 | `Player.js:254-269,286-297`（每跨一步按表面 `footstep(surface)`：sand/wetsand/wood/water/grass/rock）、`Player.js:661`（甲板 wood） | `player.inc:559-565` 只累加 `bob/stepDist`，无 `surface` 类型、无脚步声 | 走路/甲板没有声音反馈；参考的"表面相关脚步"是音频卖点之一 | P1（有音频后） | 表面判定（板/湿沙/水/草/石/木）+ 音频 cue | S-M |
| B6 | `Player.js:345-362`（划水/入水/出水音）、`Player.js:280`（跳水 splash） | 无音频调用 | 游泳无划水声、无下水/出水声 | P1（有音频后） | 随 C 层 | S |
| B7 | `App.js:505-552`：关自由相机时把玩家"丢"到相机位置（水中则直接 swim，空中则下落） | `player.inc:441-469` 关自由相机时**恢复保存的 walker 位姿** | 参考允许用自由相机取景后直接落到该处继续走；移植回到原点 | P2 | 照抄 `dropPlayerAtCamera()`（含水中/空中分支） | S 0.5d |
| B8 | 自由相机 = FlyCamera（WASD/QE/Shift，`FlyCamera.js:36-61`） | 面板 "Free camera (F)" 按钮（`tunables.inc:568` → `tidewater_main.cpp:157-161`）只切换 `TrackballManipulator`，而 `g_v.freeCam` 永远为 false、玩家自己的 `s.freeCam` 由 F 键单独切换（`player.inc:299,442-469`）；两者不联动 | 面板按钮按下"看似无反应"；两套自由相机语义并存 | P2 | `callFreeCam` 直接 `twPlayer::toggleFreeCam()`，删掉 Trackball 分支或只留 TW_DEBUG_CAM | S 0.5d |
| B9 | C 键在参考里**只用于游泳下潜**（`Player.js:313,329`），陆地上没有蹲（README 的 "Crouch" 与代码不符） | 移植额外加了陆地蹲（`player.inc:60,658-664,671`） | 比参考多一个功能；不算缺陷，但与"复刻"不一致 | P2 | 保留（贴合 README）或改为仅游泳 | — |
| B10 | pointer lock：`Input.js:57-69`；鼠标在锁定时才累积 look，或按住左/右键拖动看 | 点击切换 `captured`，光标变 NoCursor（`player.inc:242-256,289-295`）；不锁光标，且有 250 px 跳变过滤 | 手感接近；但 LMB 被"捕获鼠标"占用，与参考 LMB=抛竿/收线冲突 | P1（接钓鱼前必须重做输入分层） | 按 A2 改为 pointer lock 或右键拖拽看；LMB 留给钓鱼 | S-M |
| B11 | 键位集合：WASD、鼠标、Shift、Space、C、E、V、R、LMB、RMB、I/Tab、F、T、L、M、H、P、F1/?、Esc（`UI.js:2142-2166`） | 实际可用：WASD、Shift、Space、C、F、Q/E（仅自由相机）、Esc、H、+/-/0（`player.inc:72-75,238-311`、`tidewater_main.cpp:195-211`） | 参考 22 个绑定里只实现 ~8 个；缺 E/V/R/LMB/RMB/I/Tab/T/L/M/P/F1 | P0（按键表大半无效） | 建统一 keymap（GL 窗口 + 面板隔离），按层启用 | S-M 2-3d |
| B12 | 参考跳/蹲/游泳/眼高弹簧 | `player.inc:39-60,471-484,513-624` 常数与状态机基本逐行对应；wade 0.42、SWIM_DEPTH 1.35、STAND_DEPTH 1.1、EYE_SPRING 6、look 0.0022 都一致 | 走/游手感已接近（除去音频/碰撞） | — | 保持 | — |
| B13 | 夜间局部灯 + 手电：`App.js:232-238`（`LocalLights`：灯笼/路灯/窗光/船灯/手电）、`App.js:611-616`（L 切换 + toast）、`materials/LocalLights.js:8-14,148-238`、`Village.js:253,488,754`（光源列表）、`world/boat` 灯位 `LocalLights.js:240-251` | 无：移植没有 local-light uniform/数组，也没有 flashlight；只有天空/月光与自发光材质（`grep flashlight/local lights` 为空） | 黄昏/夜间参考里最出彩的一层完全缺失；L 键无效 | P1（夜景截图/夜钓）/P2（白天） | 材质侧加最多 N 个 local light（颜色/强度/范围/可选 spot/闪烁），数据从参考的 Village/Boat 光源表移植；L 键切换手电（含水下） | M-L 5-8d（跨材质/世界区域） |

另：`player.inc:11-13` 引用 `round18/REPORT18.md`、`tidewater_main.cpp:3136` 也引用并不存在的 report；
`tunables.inc:11` 引用 `round31/REPORT31.md`。这些是**失效注释**，不能当证据（本次结论都按 reference/src 复核）。

---

## 4. 音频

### 4.1 资产与文件名

| ID | 参考 | 移植 | 差距 | 影响 | 修复 | 工时 |
|---|---|---|---|---|---|---|
| C1 | `public/audio` 有 **43 个 .ogg（5.14 MB）+ CREDITS.md**（本地 `reference/public/audio` 就在；README 文字写 42 段录音，实际目录 43 个，且 `soundBank.js:6-51` 的 43 个条目全部被引用：14 个循环 + 29 个切片音效） | `assets/audio/` **目录不存在**；`audio.inc:66-91` 打开 `surf.wav / wind.wav / gulls.wav` 全部失败；`assets/MANIFEST.md:49-57` 声称应有 14 文件 6.5 MiB | 完全静音（只有日志） | P0 | 从 `reference/public/audio` 复制 43 个 ogg；用 `ffmpeg`（本机 `C:\Program Files\nodejs\ffmpeg.exe`）转 3 个 wav：`surf_far→surf.wav`、`wind→wind.wav`、`gull→gulls.wav`；保留 CREDITS.md | S 0.5-1d |
| C2 | 上游文件名 `surf_far.ogg / wind.ogg / gull.ogg / ...`（`soundBank.js:7-40`） | `audio.inc:37-41` 用 `surf.wav / wind.wav / gulls.wav`；注释（`audio.inc:2-6`）称"同样的三个文件、原样复制"——**不成立** | 连文件名都对不上，说明音频路径从未真正跑通过 | P0 | 统一文件名/映射表；在 `audio.inc` 里写明来源文件 | S |
| C3 | MCI `type waveaudio`（`audio.inc:76`）只能播 WAV(PCM)；参考的 43 个是 Ogg Vorbis | 即使 copy ogg 也不能直接 MCI 播放 | 需要预转码或换解码路径 | P1 | 走 C1 的 wav 转码；长期换 waveOut/WASAPI + stb_vorbis/miniaudio 软件混音 | S / L |

### 4.2 混音与事件

| ID | 参考 | 移植 | 差距 | 影响 | 修复 | 工时 |
|---|---|---|---|---|---|---|
| C4 | WebAudio 图：limiter、master、above/under 两条总线、两级 lowpass（`SoundScape.js:460-555`），HRTF Panner（`:485-496,681-707`），按距离/水下/昼夜的 `_mix`（`:1025-1100`） | MCI 3 个独立 stream，只有 `setaudio volume`（`audio.inc:58-64`），4 Hz 更新（`:122-131`） | 无 HRTF/无滤波/无总线/无 limiter；最多 3 层同时 | P1 | 短期保留 3 层 MCI（贴合参考的"最响的是 surf"观感）；中期做 16-32 voice 软件混音（waveOut 已链接 winmm，或 WASAPI）；不要用 MCI 堆事件音效 | L 10-15d |
| C5 | 海浪**按每个破浪事件**触发：沿岸 9 个站点 × 11 m 间距，读 shore field 传播时间/暴露度，`surf_crash/wash/backwash` 切片（`SoundScape.js:721-950`、`App.js:715-743` 提供 surfIntensity/coastDistance/waveHeight） | `audio.inc:95-132` 只有"离水面越高越轻" + `sin(clock*0.37)` 的假涌浪；没有海岸距离、没有破浪事件 | 参考的"看浪听声"是音频最重要的一层；移植是恒定白噪 | P1 | 需要 shore breakers 的 crest 事件（移植已有 `twBreakers`）→ 触发 surf 切片；先用 3 层近似也行 | M 3-5d |
| C6 | 事件音列表：footstep(5 表面)、splash、swimStroke、submerge/emerge、engineStart/Stop、hullSlap、rodReady、whoosh、bail、lineOut、plop、fishSplash、fishFlop、lineSnap、coin、rodLoop（`SoundScape.js:288-439`；调用点 `Player.js:265,280,350,357-358,443,460,505,512,661`、`Game.js:381,474,512,523,539`、`FishingRod.js:225,387,413,432-433,469`） | 0 个事件音 | 除环境声外全部缺失 | P1 | 先做脚步/水花/入水/引擎（不依赖游戏）；钓鱼音随游戏 | M 3-5d（含 B5/B6） |
| C7 | 水下：两级 lowpass 随深度下切（`SoundScape.js:1030-1035`），under_reef/uw_swim/submerge/emerge 淡入（`:1036-1044`） | `audio.inc:102-116` 只把 surf/wind 增益乘 0.30/0.45，gulls 关掉 | 水下仍是"空中声音变小"，不是"闷" | P2 | 软件混音后加 lowpass；短期可整体降高频不可行（MCI 无滤波） | M |
| C8 | mute/masterVolume（`SoundScape.js:244-257`） | 无 | 无法静音/调音量 | P1 | 与 A11 一起 | S |

**可行性结论**：恢复"能听见"是 S（本地资产 + ffmpeg，0.5-1 天）；恢复"3 层像参考的环境声"是 S-M；
恢复"按破浪/位置/水下/事件"的完整声景是 L。MCI 不适合做完整 SoundScape（无滤波/无 HRTF/无采样级调度），
建议保留 MCI 只做 3-5 条环境 bed，新增软件混音器承载事件音。

---

## 5. 游戏系统（17 个模块）

参考 `src/game` 共 5,495 行；移植为 0。下表是"忠实移植需要什么"。

| 模块 | 参考行数 | 作用 | 移植可复用资产 | 忠实移植需要 | 工时 |
|---|---|---|---|---|---|
| `FishTable.js` | 53 | 18 种鱼（学名、长重关系、栖息地权重、kg 范围、价格、fight/stamina、时段、稀有度） | `fish.inc` 已有 18 种鱼的模型/学校 | C++ 数据表 + `fishValue`/`fishLengthCm` | S |
| `Gear.js` | 89 | 8 条升级线（线/轮/竿/冰箱/油箱/引擎/鱼探/甲板灯）、油价、油耗 | — | C++ 表 + `gearStats` | S |
| `Bites.js` | 96 | 栖息地权重（shallow/reef/pier/bay/deep）、时段活动、加权选种、重量偏小分布、咬钩延迟 | 有 `twWaterQuery`、reef/pier 坐标 | 直接移植；需要 bobber 位置与深度 | S |
| `CatchMinigame.js` | 88 | 线张力搏鱼：surge/stamina/绿区/断线/脱钩/逃逸 | — | 纯逻辑，可做 headless 测试 | S 1d |
| `GameState.js` | 264 | 钱包、鱼护、鱼日志/记录、升级、油量、存档（`localStorage` `tidewater.save.v1`） | — | 同上 + 存档到 `%APPDATA%`（C++ 无 localStorage） | S-M 2-3d |
| `Game.js` | 571 | 总装：R/抛竿/咬钩/搏鱼/钓鱼上岸/冷却箱/交易/油/鱼探/提示 | 船、地形、水查询已有 | 状态机移植；与 B1-B3 交互耦合 | M 4-6d |
| `FishingRod.js` | 759 | 程序化纺车轮竿（导环、绕线、弯曲、bail/rotor/crank 顶点动画）+ 线/浮标物理 + 状态机（stowed/idle/windup/flick/flying/floating/fighting/landing/retrieving） | `twProp`/`GameMaterials` 式程序化网格框架已有 | 竿+轮+线+浮标几何与动画；线用 ribbon shader | L 5-8d |
| `GameHUD.js` | 475 | 钱包/冰箱、张力条、咬钩 "!"、抛竿力度、背包、鱼摊/商店面板、全屏 catch card | — | 依赖 A4/HUD 基础；GDI+/OSG overlay | L 10-15d |
| `CatchDisplay.js` | 101 | 鱼护里的鱼（挂在线上的鱼 + 冰上的鱼） | `fish.inc` 的 whole-fish 几何可直接用 | 取鱼模型 + 摆位/动画 | S-M |
| `FishPortrait.js` | 410 | 全屏 catch card 的"摄影棚"离屏渲染（自己的 MeshRenderer、STUDIO_LIGHTING、thumbnail） | 鱼模型 | 在现有 exe 内加一个离屏相机/RTT 视图，或降级为 2D 卡片 | L 5-8d（可砍） |
| `FishStand.js` | 415 | Joe 鱼摊：StallKit 摊位、冰上鱼、叫卖文本、柜台 collider | `props_scene.inc:36-260` 已建 Joe 摊位几何 | 交易 UI + Vendor + 冰鱼 | M 3-4d |
| `Chandlery.js` | 253 | Marta 船具店：第二套 StallKit 摊位、升级/加油 UI | 无（`village.inc` 只烘焙 Village.js，没有 Chandlery） | 第二摊位几何 + 商店 UI | M 3-4d |
| `Vendor.js` | 183 | 交易 NPC：程序化 stand-in 小人（帽子/围裙）+ 可选 Rocketbox GLB 蒙皮动画（idle/talk/greet） | 无 | 先做 stand-in 小人（S）；蒙皮角色需 GLB/动画导入（M-L） | S / M-L |
| `Minimap.js` | 428 | 640² 地形烘焙小地图 + 玩家/摊贩/船标记 + 鱼探圈 | 有地形数据 | GDI+ 烘焙 + 旋转裁剪 | M 3-4d |
| `Guide.js` | 379 | 首次 3 张引导卡 + 一次性 tip 队列；seen 存 localStorage | — | 静态卡片 + 存档标记 | S-M 2-3d |
| `StallKit.js` | 727 | Poly Haven 扫描摊位资产（`public/models/props` 61 文件 7.48 MB）+ signs atlas | Joe 摊位已烘焙进 `props_scene.inc` | chandlery 变体 | M（仅 Chandlery 时） |
| `GameMaterials.js` | 204 | 竿/鱼/摊位的材质 pattern（碳布/线/皮肤/软木/锈金属/编织线） | 已有 procedural props 材质框架 | 复用 + 新增几种 | S-M |

额外依赖（不在 17 个模块内但被 game 使用）：

| 依赖 | 参考 | 移植 | 工时 |
|---|---|---|---|
| 世界碰撞 | `world/Colliders.js`（44 盒） | 无 | M 5-8d |
| 船甲板/驾驶 | `Player.js` deck/boat 模式 + `BoatController.js` | 船物理已有，玩家模式无 | L 6-10d |
| 存档 | `GameState.js:4`、`Guide.js:13`（localStorage） | 无 | S |
| 输入 LMB/RMB | `Game.js:182-210`、`FishingRod` | 无（LMB 被捕获鼠标占用） | S（随 B10） |

**总工作量（单人、熟悉该工程）**：  
核心游戏循环（状态/数据/咬钩/搏鱼/钓竿/交互/交易/存档 + 最小 HUD）≈ **25-35 人日**；  
完整外观（全屏 catch card/FishPortrait/小地图/引导/蒙皮 NPC/完整音频）再 **25-40 人日**；  
加上第 3、4 节的玩家/音频基础，**完整游戏复刻 ≈ 70-110 人日**（不含已完成场景）。

---

## 6. URL 选项 / `TW_*` 对照

参考 `App.js`/`main.js` 的 URL 开关（README `:110-122`）：

| 参考选项 | 参考实现 | 移植等价 | 差距 |
|---|---|---|---|
| `?fly` | `App.js:317` 起始自由相机（fly pose 20,6,-20） | 无。`TW_WALKER=0` 是静态机位，`TW_DEBUG_CAM=1` 是 Trackball，面板 Free camera 按钮是坏的（B8） | 建议加 `TW_FREECAM=1`（起始 `player.inc` freeCam 或 FlyCamera pose） |
| `?noAudio` | `App.js:340` 不创建 SoundScape | 无开关（音频本来也没声）；无 M 静音 | 加 `TW_NOAUDIO=1`（现有 `audio.inc` 非常容易） |
| `?noClouds` | `App.js:117` 不建云 | 无跳过；只能把 Cloud cover 拉 0（不等于不建/不渲染） | 加 `TW_NOCLOUDS=1`（构建期跳过云节点/云渲染） |
| `?noHaze` | `App.js:329` 不建 AirHaze | 无；`TW_HAZE=0` 只是密度 0（后处理仍在） | 加 `TW_NOHAZE=1` |
| `?noCaustics` | `App.js:183` 不建 Caustics | 无；面板 Intensity=0 不等于跳过 | 加 `TW_NOCAUSTICS=1` |
| `?noVeg` | `App.js:143` 不建 Vegetation | 无；没有 sh owVeg 开关 | 加 `TW_NOVEG=1`（世界层） |
| `?noSim` | `App.js:186` 跳过 ShoreSim（swash） | `TW_NOSHORESIM=1` 语义最接近（`tunables.inc:293`） | 已覆盖，但命名/文档不一致 |
| `?oldClouds` | `App.js:120` | 无 | P2 |
| `?scale=` | `App.js:335` | `TW_RENDERSCALE`（`tunables.inc:285`） | 已覆盖 |
| `?G=` | `App.js:176` ocean LOD grid | 无 | P2 |
| `?bench`, `?auto`, `?shots`, `?tag`, `?dt`, `?seq`, `?every`, `?wdbg` | `main.js:25-34`、`core/Bench.js`、`DebugViews.js` | 由 `--shot`、`TW_SEQ*`、`TW_ONLY` 等本地 CLI/env 覆盖 | 语义接近，不需要完全照搬 |

移植已有大量 `TW_*`（`tunables.inc:230-323`）：`TW_TS/BLOOM/AO/SHAFTS/SHARPEN/FLARE/BOUNCE/EV/CIRRUS/CIRG/SHOREAMP/SHOREPERIOD/GAMMA/CURL/SPRAY/LIPSHEET/WHITECAPS/HAZE/CB/CT/CC/CSUN/CAMB/TURBIDITY/SWASHGAIN/BRK_PUSH/UW_*/.../SHADOWS/SHADOW_RES0/MSAA/BOATCAM_MODE/RENDERSCALE/MOTIONBLUR/ADAPT/SSR/...`，
但**缺少的正好是 URL 选项对应的 `NOAUDIO/NOCLOUDS/NOHaze/NOCAUSTICS/NOVEG/FLY`**。
另 `TW_TITLE` 只在 `post_process.inc:203` 读，`TW_PANEL`、`TW_TAB`、`TW_PANELSHOT`、`TW_WALKER`、`TW_KEYS`、
`TW_POSE`、`TW_EYE/SHOT/CAM/VIEW`、`TW_SEED` 等是移植自加的测试开关。

---

## 7. 已经复刻到位的部分（不要回退）

1. **起始机位/标题帧**：`tidewater_main.cpp:2185-2223` 逐项引用了 `WorldLayout.js` 的 start（53.6,-77）、
   yaw π、pitch -0.05、EYE 1.62、fov 62；运行日志 boardwalk deck 2.8254 m vs 参考实测 2.828 m，
   eye 4.448 m。`launch.png` 与 `reference/public/ui/keyart-720.jpg` 构图一致。
2. **太阳/时间默认**：`timeOfDay 16.2`、`timeSpeed 0`、fov 62、exposure 0.55（EV 0）与 `App.js:75-81`、
   `Engine.js:31` 一致；太阳路径公式在 `tunables.inc:332-353` 与 `Sky.js` 对齐。
3. **玩家运动常数**：`player.inc:39-60`（EYE/RUN/JUMP/GRAVITY/SWIM/SWIM_DEPTH/STAND_DEPTH/look/EYE_SPRING/
   WADE_SLOW）、`player.inc:471-484` 的眼高临界阻尼、`player.inc:513-624` 的 walk/swim 状态机，
   与 `Player.js:7-13,156-200,204-411` 基本逐行对应；boardwalk/pier 可走面也按参考板面高度实现。
4. **FlyCamera**：`player.inc:54-58,486-511` = `FlyCamera.js:36-61`（8 m/s、×6、`1-exp(-dt*8)`、pitch 1.55、Q/C 下降）。
5. **输入语义**：`player.inc:77-312` 的 keys/hits/consumeLook/`isLetter`/Esc 释放捕获，对应 `Input.js`；
   look 敏感度 0.0022 与参考一致。`TW_KEYS/TW_LOOK/TW_PLAYLOG` 是很好的可复现测试钩子（参考没有）。
6. **设置面板数值树**：Ocean/Shore/Sky/Camera/Effects/Performance 六页的标签、范围、步长、单位大部分一致；
   Calm/Breezy/Choppy/Storm 四组预设数值逐值一致（`tunables.inc:416-421` vs `AppUI.js:7-12`）；
   有 modified 高亮、fold、chips、slider 双击/拖动、Reset all。
7. **`TW_*` 覆盖**：几乎所有参考面板值都有同名 env 种子，且 panel 与 env 写同一个字段（工程性优于参考）。
8. **音频设计意图**：3 层（surf 最响 + wind + gulls）、按离水面高度/水下衰减、2.5 s 淡入、
   4 Hz 增益更新（`audio.inc:93-132`）与参考"距离/水下混合"的概念一致——**只差资产和几层实现**。
9. **船/鲸/鱼/蟹的物理与模型**：`boat.inc` 有 BoatController 的 32 浮力采样/甲板/尾流，`fish.inc` 有
   18 种鱼模型，这些是游戏层可以直接复用的资产（减少第 5 节工作量）。

---

## 8. 范围切分：只复刻场景 vs 完整游戏

用户反馈"好多细节没有复刻到位"，需要先定目标；两种目标的清单不同：

| 能力 | 只做"场景复刻"（可玩可看） | 完整游戏复刻 | 说明 |
|---|---|---|---|
| 加载页/开始覆盖层/点击进入 | **必须** | 必须 | 这是"第一眼"的差距，成本 M |
| FPS/模式 HUD、F1 控制表、T/M/P 键、photo mode | **建议必须**（演示交互需要） | 必须 | 均可复用 GDI+ overlay |
| 设置面板与参考对齐（默认值/tooltip/尺寸/语言） | **建议**（用户会按 H） | 必须 | 至少修 A18/A17 的明显项 |
| 3 层环境声（surf/wind/gulls）、M 静音 | **必须** | 必须 | 资产就在 reference/public/audio，成本 S |
| 碰撞世界（不能穿房/柜台） | 建议 | **必须** | 场景探索的手感；成本 M |
| NPC 静态替身（Joe/Marta 站在摊位后）+ Marta chandlery 摊位 + 冰上的鱼 | **必须**（场景里明显空） | 必须 | stand-in 是 S；蒙皮是 L |
| 夜间局部灯（灯笼/路灯/窗光/船灯）+ L 手电 | 建议（如果做黄昏/夜景截图） | 必须 | 需要材质/光照系统配合（跨区域） |
| E 交互 / 船 board/helm/deck / V / 梯子 | 否（可只做 E 提示的壳） | **必须** | 成本 L，是游戏核心 |
| 钓竿/浮标/抛竿/咬钩/搏鱼/上岸 | 否（除非要复刻宣传图里的竿） | **必须** | 成本 L；宣传图 `docs/screenshot.jpg` 里有竿 |
| 冷却箱/鱼日志/交易/升级/存档/HUD 全套 | 否 | **必须** | 成本 L |
| 小地图/首玩引导/全屏 catch card/鱼探 | 否 | 建议必须 | 成本 M-L |
| 完整 SoundScape（按破浪/位置/事件/水下滤波） | 否（3 层足够） | 建议必须 | 成本 L |

**场景复刻 add-on 估算（只做上表"必须/建议"中非游戏项）**：约 **15-25 人日**：
资产恢复 1 + 开始/加载 4 + 最小 HUD/控制表 4 + 3 层环境声 2 + 静态 NPC/Chandlery/冰鱼 4-6 +
夜间灯 5-8（跨材质区域）。

**完整游戏 add-on 估算**：在上面的基础上再 **55-85 人日**（见第 5 节），合计 70-110。

---

## 9. 推荐实施顺序

### 若目标是"场景复刻"（建议先走这条，收益/成本最高）

1. **恢复 out-of-band 资产（跨区域，先做）**：按 `assets/MANIFEST.md` 把
   `audio/`（43 ogg + 3 个 wav）、`overlays/title_2400x1350.raw`、`props/`、`whale/` 等补回；
   音频转换见 C1。**0.5-1 人日**，解锁 P0 的"静音/空启动"。
2. **App 外壳**：用 `reference/public/ui/keyart*.jpg` 做加载页 + "Click to explore" 开始
   + 最小 HUD（fps/ms/模式）+ F1 控制表 + T/M 键 + photo mode；`TW_TITLE` 静态卡退役。**5-8 人日**。
3. **面板收尾**：修 A18 默认海况（wind 7/chop .9，preset 选中态按值推导）、A17 的尺寸/透明度/
   中英混排/截断、补每行 reset 与 tooltip、tab 记忆。**3-5 人日**。
4. **音频**：3 层 bed 用正确文件 + 距离/水下近似 + M 静音；再补脚步/水花/入水（可脱离游戏）。
   **3-5 人日**。
5. **场景人物/摊位**：Joe/Marta 的 `Vendor.buildFigure` 静态替身、Marta Chandlery 摊位（`StallKit` 第二变体）、
   Joe 冰上的鱼。**4-6 人日**。
6. **夜间光照**：移植 `LocalLights.js` 的灯笼/路灯光/窗光/船灯 + 手电（L），需要材质 shader 配合。
   **5-8 人日**（跨区域，建议与材质/世界审计合并排期）。
7. **（可选）碰撞 + E 提示**：即使不做游戏，也建议补世界碰撞与"最近可交互物"提示，避免穿模出戏。
   **5-10 人日**。

### 若目标是"完整游戏"

1-6 同上；然后把 **B1 碰撞（必须先于交互）→ B2/B3 交互+船甲板 → 钓鱼核心（FishTable/Bites/
CatchMinigame/FishingRod/GameState）→ HUD（A4/A15）→ 交易/升级 → 存档 → 小地图/引导 → 音频事件层
→ 蒙皮 NPC** 排成依赖链。**碰撞和钓鱼输入分层（LMB）是两条前置，不能并行跳过。**

### 不建议现在做

* 不做 `FishPortrait` 的专用离屏渲染管线（可用 catch card 2D + 复用鱼模型替代），除非要逐像素复刻卡片。
* 不恢复 `title_2400x1350.raw` 静态叠图（形态与参考的加载/开始流程不同）。
* 不在 MCI 上继续堆事件音（无滤波/无 HRTF，越堆越不像）。

---

## 10. 验证方法

| 改动 | 验证 |
|---|---|
| 启动/标题/HUD | `.\run_tidewater.ps1 -Res 960x540 --shot ...\tmp\audit\ui-game\launch2.bmp`，与 `launch.png`/keyart 对照；HUD 元素位置按参考 1600×900 截屏像素比对 |
| 面板 | `TW_PANEL=1 TW_PANELSHOT=... TW_PANELSHOT_EXIT=1` 导出 8 页 + hover/active（已有）；日志应含 `settings panel: ...` 行；默认值用 dump 读像素/文本对照 A18 |
| 面板交互 | `TW_PANELACT="30:3:0.5;60:5:0.9"` 走真实拖动路径；配 `--shot` A/B 证明值生效（现有机制，别绕过） |
| 键位 | `TW_KEYS="w:0-90,space:100-101,e:120-121"` + `TW_PLAYLOG`；对 T/M/L 增加日志/状态行，固定 dt 下 `TW_SEQ` 断言时间推进/暂停 |
| 碰撞 | `TW_PLAYLOG` 让角色朝鱼摊/房屋直走：参考应停在盒外，移植当前会穿过去；修好后用同一脚本对比 feet 坐标 |
| 音频 | 日志清除 `audio: missing`，并加 `audio: 3 layers started (surf 1.1s/wind 1.8s/gulls 1.3s)` 类证据；`TW_NOAUDIO=1` 应静音；无自动响度测试，需人工听辨 + 频谱（水下滤波） |
| 游戏逻辑 | 参考已有 `test/game-logic.mjs`（咬钩/搏鱼/背包/存档断言），可移植成 exe 的 `--test-game` 子命令（不要新建 target，遵守 `osgverse/AGENTS.md` 的 target 约束） |
| 参考对照截屏 | 本机已有 `tmp/chrome-ref-headless` 痕迹，可继续用无头 Chrome 抓参考的 loader/start/HUD 截图做像素级对照（需要跑 reference 页面/WebGPU） |

---

## 11. 失效注释与风险

**失效注释（不要当证据）**：

* `player.inc:11-13` 与 `tidewater_main.cpp:3136` 引用 `round18/REPORT18.md`；`tunables.inc:11` 引用
  `round31/REPORT31.md` —— 这些文件不存在。
* `audio.inc:2-6` 声称"同样的三个文件，原样复制到 assets/audio" —— 资产不存在，文件名也不一致。
* `tunables.inc:3` 声称参数树是"参考项目自己的" —— 实际是 129 项超集，且默认值与参考不符（A18）。
* `panel.inc:5` 声称"与参考相同的面板" —— 实际是独立 GDI+ 窗口，布局/尺寸/交互语义不同（A17）。
* README 声称 "C Crouch" —— 参考代码只在游泳里用 C 下潜（`Player.js:313,329`），陆地无蹲。

**风险/依赖**：

1. **资产恢复是跨区域前置**：音频/标题/道具 atlas/signs/whale rig 都在同一个缺失的 asset drop 里；
   audio 和 title 属本审计，其余属世界/材质审计，建议 lead 统一一次恢复，避免两拨人重复找资产。
2. **HUD 技术路线要先定**：参考是 DOM/CSS（Inter/JetBrains Mono/Caveat Brush/Kalam 字体、CSS 动画、
   `--tw-u` 响应式）。C++ 侧有三条路：GDI+ layered overlay（与现有 panel 一致）、OSG HUD camera + 纹理、
   或嵌入 Web 视图。选型会决定 A4/A15/A17 的总工时（差 2-3 倍），建议先做最小 HUD 验证。
3. **audio 与 MCI**：MCI 的 `setaudio volume` 只有 4 Hz，且一个 alias 一个播放；做事件音会很快撞到瓶颈。
   若用户要"像参考的声景"，必须立软件混音器（waveOut/WASAPI + 解码），这是 L 级决策。
4. **蒙皮角色**：`joe.glb 4.52 MB`、`marta.glb 5.25 MB`（`reference/public/models/characters`）。
   移植的自定义材质/阴影管线没有 glTF 蒙皮路径；用 osgVerse GLTF/ozz 或把角色烘焙成静态顶点动画是另一条
   大工程。**场景只求"有人站在摊位后"用 stand-in 小人即可，不要一上来做蒙皮。**
5. **输入分层**：现在 LMB=鼠标捕获与参考 LMB=抛竿/收线冲突；在做钓鱼前必须先把 pointer lock/开始流程
   落定（A2/B10），否则后续要返工。
6. **LMB 之外的视角行为**：移植是"点击切换 captured"，参考是"pointer lock + Esc 释放/点击画布锁定"；
   多显示器/DPI 下 250 px 过滤（`player.inc:276-278`）是本地补丁，换 pointer lock 后可删。

---

## 12. 附：截图/日志索引

| 文件 | 内容 |
|---|---|
| `tmp/audit/ui-game/launch.png` | 960×540 默认启动：无 loader/标题/start/HUD；场景构图与 keyart 一致 |
| `tmp/audit/ui-game/panel_tab0.png` | 设置面板 Ocean 页：**Wind speed 9.0 m/s** 但 Breezy 选中（参考应为 7.0） |
| `tmp/audit/ui-game/panel_tab5.png` | Performance 页：tab 标签 "Perfor..." 截断、129 控件、多处"重启"、中英混排 |
| `tmp/audit/ui-game/panel_hover.png` / `panel_active.png` | hover / 拖动高亮状态（面板视觉证据） |
| `tmp/audit/ui-game/audit-launch.log` | 默认启动日志：`title overlay missing`、3 个 `audio: missing`、无 UI 行 |
| `tmp/audit/ui-game/audit-panel.log` | 面板导出日志：`settings panel: 129 controls, 8 tabs, shown`、`panel is an opaque child`、`title overlay missing`、`audio: missing` |
| `build/live10.log:38-41` | 同一组音频缺失（历史证据，问题一直存在） |
| `reference/public/ui/keyart-720.jpg` | 参考加载页底图（仍在本地，可用来重建加载/开始页） |
| `reference/docs/screenshot.jpg` | 参考宣传图：第一人称手持钓竿在栈桥上（移植没有竿/无 HUD 之外 UI） |
| `reference/docs/screenshot-beach.jpg` | 参考海滩场景（纯场景，无 UI） |
