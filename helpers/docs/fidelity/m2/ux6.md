# Wave 15 — ux6：walker GL OOM 修复 · 设置持久化 · F1 中文化 · 非默认船手感 A/B

执行：ux6（task-58），2026-12-17 17:07 → 17:47（约 40 分钟）。工作树同步自 `f524d9a0` 后的新布局
`osgverse/applications/game_tidewater/`；**未 commit / 未 push**；未碰 ocean/terrain/village/veg/atmosphere
着色器、tools/docs/README（只读参考）。
最终 exe：`build/verse/bin/osgVerse_Game_TideWater.exe` **17:37:27 / 3,430,400 B / sha256
`F51143FA063103ACB78AFDA56C9CB76F4312E3D5DB325441AD774CB4E93DD18B`**（源码最后修改 17:37:2x）。
证据全部在 `tmp/m2/ux6/`（~324 MB：27 张面板 PNG、F1/start/HUD shell PNG、960/2560 静帧、CSV、日志、INI）。
同一时间 coast6 / night6 / forest6 / village6 仍在并行改内容并 build（`build/verse/shaders/tidewater`
在 17:43:53 被别的 agent 的 build 更新过），所以跨时间点的 RMSE/SSIM 对比要连同 shader 树状态一起看
（见 §6 与给 lead 的 QA 回执）。

---

## 0. 结论摘要

1. **walker GL OOM 已定位并修复**：触发者是 `rocks_debris.inc` 里**相机跟随卵石场（PebbleField）**——
   全 app 唯一一个把 DYNAMIC 顶点/索引数组和 VBO 组合起来的几何。它每一次 draw 都在
   `Geometry::drawImplementation()` 里抛 `GL_OUT_OF_MEMORY`（`--shot` 每帧 4 次：主相机 +
   normal-depth + scene-copy + shadow；OSG 默认检查合并成日志里的 2 条/帧）。改成 app 其它动态几何
   （birds / boat wake）同款的 **client-array 路径** + 修掉重建前 `count` 不清零的真 bug 后：
   `TW_WALKER=1` 960 静帧 **0 条**（修前 246 条）、walker 走 12.8 m **0 条**、交互 walker 走 11.7 m
   **0 条**、fps 110–112（修前 ~100，不塌），画面/960 hash 不变（同一 shader 树下逐字节一致）。
2. **设置持久化落地**：`tidewater_settings.ini` 在 exe 同目录（`TW_SETTINGS=<path>` 可改路径，
   `TW_SETTINGS=0` 关闭），6 节 29 键；交互模式启动加载、改动 **0.8 s 防抖自动保存** + 面板
   「保存设置」(idx 162) / 「恢复默认设置」(idx 163) + 退出时 flush；`--shot` / `--bake-assets`
   **不读不写**（日志明确 + 带设置文件仍渲染出相同 960 hash）；优先级
   **`-Res WxH` / `-Fullscreen` / `TW_*` env > 文件 > 内建默认**；损坏/缺省/未知键容错（默认回退）。
   实测：面板改 FOV 85 / sens 2 / invertY / 油门 0.6 / 跟随 3 / HUD off → 重启后 loaded 29 keys、
   window 1600×900（无 `TW_RES`）、`projection fovy=85`、sens=2、throttle=0.6、chase=3。
3. **F1 中英统一**：整个控制表改为中文主文案 + 英文键名（标题「控制表」，列「移动 / 交互 / 界面」，
   Tab+Shift+Tab、F11+Alt+Enter、Esc 两行、0 重置时间流速；底部 tagline 中文），与 start/HUD 的中文
   提示和面板按键标注一致。面板 **167 控件 / 10 页**（161 + 6：配置文件 folder、设置文件 info、
   保存/恢复默认 2 buttons、2 行说明），dump 27 张 PNG @1600×900。
4. **`TW_PANELACT` 多动作/滚动兼容**：分隔符 `;` 和 `,` 都行（`-ExtraEnv` 里现在也能串多动作）；
   动作前 `panelRevealItem(idx)` 自动切到目标控件所在页并滚动到可见区（日志 `panel reveal: item
   ... -> page ... scroll ...`）。实测跨页一条命令：`40:131:0.5`（音频/主音量）→ `45:154:0.9`
   （显示/FOV）→ `50:163:0`（恢复默认设置），全部命中。
5. **非默认船手感 A/B**（playlog CSV）：油门 0.6 → 船位置最大差 4.66 m；转向 0.6 → 航向最大差
   0.079 rad；追尾跟随 3.0 → 船位 0 差、追尾段镜头最大差 0.049 m；镜头升降平滑 2.5 → 下蹲
   eyeZ 曲线明显更慢（f8 4.339 vs 4.222、f30 4.063 vs 3.917、回弹 f85 4.161 vs 4.319）。默认
   board / drive 脚本全链路通过（step ashore、jump overboard、`E Leave helm | V camera` 等 prompt）。
6. **默认不变**：同 exe + 同 `build/verse/shaders/tidewater` 树，960×540 连跑 **逐字节一致**；
   2560 关键机位相对 17:10–17:14 base 无回归（多数更好 / 持平）；面板 10 页 dump、F1/start/HUD
   截图齐；面板/设置文件都在 `--shot` 被完全屏蔽。
7. **一条需要 lead/QA 知道的观察（非本任务改动引入）**：我的合成键盘测试里，**发出 Esc 之后**再
   `PostMessage` 的 WM_KEYDOWN 不再被 app 的按键 handler 看到（`TW_PANEL=0` 完全不建面板也复现；
   没有 Esc 时 T/H/Tab 都正常）。它和面板/设置改动无关，但可能是 OSG Win32 输入或我合成输入方式的
   问题，真键盘是否受影响未能验证；详见 §4.4。

---

## 1. 改动清单（file:line，最终源码）

### 1.1 `osgverse/applications/game_tidewater/rocks_debris.inc`（仅 OOM 修复；内容/造型未动）
| 行 | 内容 |
|---|---|
| `:2401-2409` | `g_pfb.geo->setUseVertexBufferObjects(false)`（+ 根因注释：唯一 DYNAMIC 数组+VBO 的几何；每次 draw 抛 GL_OUT_OF_MEMORY；bird/boat wake 同为 client-array；卵石场很小 ≤1300×12 vert） |
| `:2432-2439` | `pfbUpdate` 重建路径开头 **`g_pfb.count = 0;`**（原 bug：清空数组但不清 count，相机走 >1.2 m 后 `count>=kPfbMax` 立刻成立 → 卵石场只剩空数组/旧 count；走起来就消失） |
| `:2447` | 高相机清空分支补 `g_pfb.idx->dirty()` |
| `:2474` | 重建结尾补 `g_pfb.idx->dirty()`（原来只 dirty 顶点数组，EBO 不更新） |

### 1.2 `osgverse/applications/game_tidewater/tunables.inc`（设置持久化、面板按钮、TW_PANELACT）
| 行 | 内容 |
|---|---|
| `:348-860` | **Wave 15 设置持久化块**：`g_settingsPath/g_iniWinW/H/g_iniFullscreen/g_iniVsync/g_lastWinW/H/g_defWinW/H`、`SettingsSnap`、INI 解析（bool/float/int、section.key、容错计数）、`settingsWrite`（临时文件 + `MoveFileExA` 原子替换）、`loadSettings`、`settingsAutoSave`、`saveSettingsNow`、`flushSettingsOnExit`、`infoSettings` |
| `:687-744` | `loadSettings()`：`g_defaults = g_v`（默认=env+内建，不含文件值）；`[display] resolution/fullscreen/vsync` 走 `g_ini*`；每字段检查对应 `TW_*` env 是否设置（设置则 `envSkipped++` 不覆盖）；结束日志 `settings: loaded N key(s) ... (X invalid/unknown ignored, E overridden by env)` |
| `:745-765` | `settingsAutoSave()`：比较 `SettingsSnap`；变化打 dirty + 记录时刻，稳定 0.8 s 后 `settingsWrite`；首次快照登记不触发写盘（所以**不改设置不会生成文件**） |
| `:766-779` | `saveSettingsNow()`（面板「保存设置」；`--shot` 下无 path → 日志 nothing to save） |
| `:780-786` | `flushSettingsOnExit()`：退出时把还没到 0.8 s 的改动写盘 |
| `:1317-1349` | `resetAll()` 增加：窗口回到启动时计算的内建默认 preset（`g_defWinW/H`，不受文件/`TW_RES` 影响）；`resetAllAndSave()`（恢复默认 + 立即写盘） |
| `:1646-1657` | 第 10 页新增「配置文件」folder：`设置文件` info、`保存设置` button、`恢复默认设置` button、2 行说明（167 控件；其中 3 个控件是持久化/说明新增） |
| `:1826` | `readActs` 分隔符 `strpbrk(p, ";,")`（`;` 与 `,` 都行） |
| `:1899` | `tick()` 对非负 item 先 `panelRevealItem(idx)` |
| `:2153-2162` | `apply()`：`!fullscreen` 时记 `g_lastWinW/H`（保存用最后窗口 preset，而不是全屏时的桌面矩形） |
| `:2170` | `apply()` 末尾 `settingsAutoSave()` |

### 1.3 `osgverse/applications/game_tidewater/tidewater_main.cpp`（启动/参数/退出段）
| 行 | 内容 |
|---|---|
| `:3442-3479` | readEnv 之后：扫描 argv；`--shot` / `--bake-assets` → `setSettingsPath("")` + 日志 `settings: --shot mode: tidewater_settings.ini not read or written`；否则 path = `executableDir() + "/tidewater_settings.ini"`（`TW_SETTINGS` 可覆盖，`0` 关闭）→ `loadSettings()` |
| `:4623-4650` | 启动态优先级：`-Fullscreen`/`--fullscreen` > `TW_FULLSCREEN` > 文件 `fullscreen`；新增 `-Res WxH` / `-Res=WxH` / `--res` 命令行解析（`cliRes`） |
| `:4663` | `noteDefaultWindow(kWinW, kWinH)`（内建默认窗口，文件/TW_RES 覆盖之前） |
| `:4680-4705` | 交互窗口尺寸：`cliRes` > `TW_RES` > 文件 `resolution` > 默认；超过桌面 clamp |
| `:4820` | `noteStartupWindow(kWinW, kWinH)`（实际启动窗口 preset） |
| `:4759-4766` | `twVsyncStart`：`TW_VSYNC` 显式 > 文件 `vsync` > off |
| `:5976` | `return 0` 前 `flushSettingsOnExit()` |

### 1.4 `osgverse/applications/game_tidewater/shell.inc`（F1 中文化；HUD/start 未改）
| 行 | 内容 |
|---|---|
| `:979-1004` | 控制表三列全部中文主文案（键名保留）：`行走 / 游泳`、`视角（点击抓取）`、`奔跑 / 船加速`、`跳跃 / 上浮`、`下蹲 / 下潜`、`自由相机`；`上船 / 掌舵 / 上岸`、`船只视角（一 / 三人称）`、`手电筒`、`暂停时间`、`静音`、`时间流速`、`重置时间流速`；`设置面板`、`Tab / Shift+Tab 切换设置页`、`拍照（隐藏界面）`、`本控制表`、`切换全屏`、`关闭面板 / 控制表 / 拍照`、`释放鼠标（游戏中）` |
| `:1030-1034` | 标题 `控制表`；副标题 `点击画面抓取鼠标；Esc 依次关闭控制表 / 拍照 / 面板，再释放鼠标。Tab 与 Shift+Tab 切换设置页。` |
| `:1052-1054` | 列标题 `移动 / 交互 / 界面` |
| `:1080-1084` | 底部 tagline 中文化 + `F1 / Esc 关闭` |

### 1.5 `osgverse/applications/game_tidewater/panel.inc`
| 行 | 内容 |
|---|---|
| `:1478-1522` | 新增 `panelRevealItem(idx)`：算 item 所在 tab → `switchTab`；按 `layout()` 同款行高遍历求 rowTop；按当前 client 高度调 `g_scroll` 把目标行滚进可见区；`resizeToPage(); layout();`；仅在 tab/scroll 变化时日志 `panel reveal: item N -> page X scroll S` |

未改：player.inc、boat_controller.inc（本轮只读/测试）、window.inc、post_process.inc、所有内容 shader。

---

## 2. ① walker GL OOM：根因、修复、验证

### 2.1 现象与复现（修前）
- `--shot -Res 960x540 -View beach TW_WALKER=1`：日志 **246 条**
  `Warning: detected OpenGL error 'out of memory' at after RenderBin::draw(..)`（122 帧 ≈ 2/帧），
  fps 105.3、画面正常（`tmp/m2/ux6/oom-repro.log`，注意该次是 `TW_RES` 修复前所以实际 2400×1240）。
- 同 exe `TW_WALKER=0`/静态机位/默认 `--shot` 0 条（perf4 结论 + 本次复验）。

### 2.2 定位（`TW_ONLY` 二分，640×360，`TW_SEQ_START=8`，`tmp/m2/ux6/iso/`）
| run | 配置 | OOM |
|---|---|---|
| all1 | `TW_WALKER=1` 全层 | **22** |
| ocean / sot | `ocean` / `sky,ocean,terrain` | 0 / 0 |
| sot_+pier / village / palm / grass / birds / reef / rocks | 逐层加入 | 全 0 |
| **sot_debris** | `sky,ocean,terrain,debris` | **22** |
| **all_pfb0** | 全层 + `TW_PEBBLEFIELD=0` | **0** |
| **all_deb0** | 全层 + `TW_DEBRIS=0` | **0** |
| fix_all1 / fix_attr | 修复后全层 / +`OSG_GL_ERROR_CHECKING=ONCE_PER_ATTRIBUTE` | **0 / 0** |

- 加了 `OSG_GL_ERROR_CHECKING=ONCE_PER_ATTRIBUTE`（`TW_WALKER=1`，2–8 帧）后，报错点收敛为
  **`end of Geometry::drawImplementation().`**（不是 State::apply / 不是 vertex-arrays setup），
  每帧 **4 条** → 该几何在一帧里被画 4 次（主相机 + normal-depth + scene-copy + shadow 相机）。
- `TW_ONLY=sky,ocean,terrain,debris` 已可单独复现 22 条 → 只需 **debris 层**；再关卵石场
  (`TW_PEBBLEFIELD=0`) 归零 → **唯一 drawable = Tidewater_PebbleField**。
- 读码：`g_pfb.geo->setUseVertexBufferObjects(true)` 是 app 里**唯一**把 `setDataVariance(DYNAMIC)`
  的动态数组和 VBO 组合的几何（birds.inc / boat.inc wake / fish 都走 client arrays 或固定数组）。

### 2.3 根因
- PebbleField 的 DYNAMIC 顶点/索引数组 + VBO 在**每次 draw** 的 `glDrawElements`（EBO 绑定/上传）
  路径上让驱动返回 `GL_OUT_OF_MEMORY`（数据量很小：159 卵石 = 1908 顶点 / 9540 索引；fps/画面/
  KHR_debug 均正常 → 不是真实显存不足，是 OSG 动态 VBO 更新路径触发的驱动报错）。OSG 把它
  留到 `RenderBin::draw` 后的 `checkGLErrors` 打印，所以日志文案是 `after RenderBin::draw(..)`。
  默认 `ONCE_PER_FRAME` 聚合 → 2 条/帧；`ONCE_PER_ATTRIBUTE` 可见 4 次/帧。
- 附带真 bug：重建路径清空 `pos/nrm/col/uv/idx` 但**不清 `g_pfb.count`**；第一次相机移动 >1.2 m
  后 `if (count >= kPfbMax) break;` 立刻成立 → 卵石场变空（行走时消失）。且 `idx` 从未 `dirty()`。
- 归属：`rocks_debris.inc` 在本任务允许的 life 层 OOM 修复范围内（已按 lead 要求先消息确认根因）。

### 2.4 修复
1. `g_pfb.geo->setUseVertexBufferObjects(false)` → 与 birds / boat wake 相同的 client-array 动态
   上传路径（卵石场上限 1300×12 顶点，代价可忽略）。
2. 重建路径先 `g_pfb.count = 0`。
3. 重建与清空分支补 `g_pfb.idx->dirty()`。

### 2.5 验证（修复后，`tmp/m2/ux6/` 与 `final/`）
| 用例 | 结果 |
|---|---|
| `--shot 960x540 -View beach TW_WALKER=1`（修后首验，walker960-a） | **OOM 0**（修前 246）；fps 99.7；122 帧 |
| `--shot 640x360 TW_WALKER=1` 全层 + `ONCE_PER_ATTRIBUTE`（fix_attr） | **OOM 0** |
| `--shot 960x540 TW_WALKER=1 TW_KEYS=w:0-260 TW_SEQ_START=265`（walker960-fixed） | **0 条**，fps 110.2，267 帧；playlog 从 (-53.6,-77) 走到 (-53.48,-64.19)（**12.8 m**，跨多次 >1.2 m 重建） |
| 交互模式 walker 走 360 帧（1600×900，TW_START=0；walk/win/walker-live.log） | **0 条**，fps 89.7；playlog 335 行，位移 **11.7 m** |
| 交互设置保存/加载/按键等 6 次运行（均 walker 默认激活） | 全部 **0 条** |
| 最终 exe `final/walker960.log` | **0 条**，fps 112.1 |
| 画面 | `walker960-fixed.png` 正常；默认 960 hash 与修前相同 shader 树逐字节一致（§6） |
| fps | 修前 walker 960 ≈99.7–105；修后 99.7–112（不塌） |

> 备注：修复删掉的只是 VBO 路线；卵石内容/世界坐标/发射逻辑没动，所以像素不变。走过的
> 12.8 m / 11.7 m 证明 `count` 归零 + `idx->dirty()` 后卵石场能跟随相机重建（不再消失）。

---

## 3. ② 设置持久化

### 3.1 位置 / 文件
- 默认：**exe 同目录** `build/verse/bin/tidewater_settings.ini`（`executableDir() + "/tidewater_settings.ini"`）。
- 覆盖：`TW_SETTINGS=<绝对路径>`；`TW_SETTINGS=0` 完全关闭（不读不写）。
- `--shot` / `--bake-assets`：**一律不读不写**（main `:3442-3479`；日志见 §3.5）。
- 文件当前**不存在**于 repo/exe 目录（默认运行不会生成；不改设置不写盘）。
- 写入：先写 `<path>.tmp` 再 `MoveFileExA(REPLACE_EXISTING)` 原子替换；失败仅 WARN（内存值不变）。

### 3.2 格式（`[section] key=value`，29 键；样例 = 17:xx 面板保存出的 settings_a.ini）
```ini
# Tidewater settings (Wave 15). Saved automatically by the settings panel (H); delete this
# file to return to the built-in defaults. --shot / --bake-assets never read or write it.
# TW_* env, -Fullscreen and TW_RES override these values at launch.
[display]
resolution=1600x900
fullscreen=0
vsync=0
[hud]
show=0
fps=1
[feel]
mouse_sensitivity=2.00
invert_x=0
invert_y=1
fov=85.0
camera_spring=6.0
[boat]
throttle=0.60
steer=1.00
chase_follow=3.0
camera_mode=0
[quality]
render_scale=0.80
msaa=4
shadow_resolution=4096
veg_detail=118.0
shadows=1
ssr=1
motion_blur=0.50
no_scene_copy=0
no_gbuf=0
no_shore_sim=0
no_prog=0
billboards=0
show_impostors=0
[audio]
master_volume=1.00
muted=0
```
（`#` / `;` 开头的行与空行忽略；`key`/`value` 两侧空白 trim；bool 接受 0/1/true/false/on/off/yes/no；
行内注释不支持（未知 key 计入 ignored）。未列出的设置不持久化（海况/天气/时间/调试开关等照旧默认，
保持 960 基线与可重复性）。）

| 节 | 字段 ↔ `Values` | env 优先级（同名字段被设置则跳过文件值） |
|---|---|---|
| display | `resolution`(WxH，窗口 preset；保存的是最后非全屏 client preset) ↔ `g_iniWinW/H`；`fullscreen` ↔ `g_iniFullscreen`；`vsync` ↔ `g_iniVsync` | `TW_RES` / `TW_FULLSCREEN` / `TW_VSYNC`（另 `-Res`/`-Fullscreen` 优先于 env） |
| hud | `show` ↔ showHud；`fps` ↔ showFps | `TW_HUD` |
| feel | `mouse_sensitivity`(0.4–2.5) ↔ mouseSens；`invert_x/invert_y`；`fov`(60–90)；`camera_spring`(2–10) ↔ eyeSpring | `TW_MOUSESENS` / `TW_INVERTX` / `TW_INVERTY` / `TW_FOV` / `TW_EYESPRING` |
| boat | `throttle`(0.5–1.2)；`steer`(0.5–1.5)；`chase_follow`(2–12)；`camera_mode`(0–2) | `TW_BOATTHROTTLE` / `TW_BOATSTEER` / `TW_CHASEFOLLOW` / `TW_BOATCAM_MODE` |
| quality | `render_scale`(0.5–1)；`msaa`(0/2/4/8)；`shadow_resolution`(2048/4096/8192)；`veg_detail`(60–400)；`shadows`；`ssr`；`motion_blur`(0–1)；`no_scene_copy`；`no_gbuf`；`no_shore_sim`；`no_prog`；`billboards`；`show_impostors` | `TW_RENDERSCALE` / `TW_MSAA` / `TW_SHADOW_RES0` / `TW_LOD` / `TW_SHADOWS` / `TW_SSR` / `TW_MOTIONBLUR`或`TW_MB` / `TW_NOSCENECOPY` / `TW_NOGBUF` / `TW_NOSHORESIM` / `TW_NOPROG` / `TW_BILLBOARDS` / `TW_SHOW_IMP` |
| audio | `master_volume`(0–1)；`muted` | `TW_MASTER` / `TW_MUTE` |

### 3.3 行为
- **加载时机**：`readEnv()`（env 先）之后、场景构建与 `twWindow::init` 之前 → 启动即生效的
  `msaa` / `shadow_resolution` / `veg_detail` / `render_scale` / pass 开关等全部按文件值进入首帧。
- **保存时机**：改动后 **0.8 s** 防抖自动写（`apply()` 每帧比对 `SettingsSnap`；拖动滑条只在松手/
  停稳后写一次）；面板「保存设置」立即写；「恢复默认设置」`resetAll()` + 立即写；退出前
  `flushSettingsOnExit()` 把尚未到点的改动落盘。**不改设置不写文件**（首快照只登记不落盘）。
- **恢复默认**：`g_defaults` = 加载文件**之前**的（内建默认 + 当次 env）值；`resetAll()` 复原
  g_v、HUD/fps on、窗口回 `g_defWinW/H`（内建 16:9 默认 preset，不是文件里的 resolution）、
  全屏 off、vsync off，然后写盘。「恢复默认手感」沿用旧行为（不改分辨率）。
- **优先级**：`-Res` / `-Fullscreen` > `TW_*` env > 文件 > 内建默认。env 被显式设置时，文件对应键
  不生效但会被计入 `overridden by env`；**env/CLI 覆盖不会把该值写回文件**（首快照在首帧 apply
  之后才登记 → 未改动时不会 auto-save）。
- **容错**：文件不存在 → 日志 `not found (built-in defaults)`；打不开/过大(>128 KB) → 忽略，默认；
  未知 key / 坏 bool / 坏数字 / 无 `=` 行 → 忽略并计数，其余有效键照常生效；越界 float clamp 到
  合法区间；非法 enum（msaa=7、shadow_resolution、camera_mode）忽略；非法 resolution（非
  `WxH`/越界 640–8192 × 360–4320）忽略。`--shot` 永远不进这套路径。

### 3.4 面板 UI（第 10 页「显示」新增「配置文件」组；控件 167）
- `设置文件` info（`tidewater_settings.ini (已载入)` / `(自动保存)` / `--`）
- `保存设置` button（idx 162）；`恢复默认设置` button（idx 163）
- 2 行说明：保存位置/自动保存/--shot 不读写/env 优先；节与键格式/容错。
- 截图：`tmp/m2/ux6/panels/p1600_display_bottom.png`；整页 dump 27 张 + `panel-list.tsv`。

### 3.5 实测记录（`tmp/m2/ux6/win/*.log`、`tmp/m2/ux6/settings_*.ini`）
| 测试 | 命令要点 | 结果 |
|---|---|---|
| 面板改动→自动保存 | `set-save`：TW_SETTINGS=settings_a.ini, TW_PANEL=1, TW_START=0, TW_PANELACT=`40:154:0.8333,50:151:0.7619,60:152:0,70:156:0.1429,80:158:0.1,90:147:0` | 6 个 item 全部命中日志；`settings: saved 723 bytes -> settings_a.ini`；文件含 fov=85.0 / sens=2.00 / invert_y=1 / throttle=0.60 / chase=3.0 / hud show=0 / resolution=1600x900 |
| 重启加载 | `set-load`：TW_SETTINGS=settings_a.ini，无 TW_RES，无 TW_FOV… | `loaded 29 key(s) ... (0 invalid, 0 overridden)`；`window = 1600x900`（来自文件）；`projection fovy=85`；hud=0/1；sens=2；throttle=0.6；chase=3；fps 99.8；OOM 0 |
| env 优先 | `set-envprio`：settings_b.ini（fov 80/fullscreen 1/vsync 1/res 1920x1080/sens1.5/thr1.1/master.5）+ `TW_FOV=70;TW_RES=1280x720;TW_FULLSCREEN=0;TW_VSYNC=0` | `loaded 3 key(s) ... 4 overridden by env`；window=1280×720；`startFullscreen=0`；`fovy=70`；vsync=off；sens=1.5/throttle=1.1/master=0.5 仍来自文件 |
| 命令行优先 | `set-cli`：`-Res 1280x720 -Fullscreen` + settings_b.ini | window=1280×720、`startFullscreen=1`、`window: fullscreen 2560x1440`、`vsync=on`（来自文件）、fovy=80（文件）、fps 59.7（vsync 锁 60） |
| 损坏容错 | `set-corrupt`：settings_bad.ini（`fov=84` 有效；`mouse_sensitivity=abc`、`invert_y=maybe`、`unknown_key=1`、`msaa=7`、无 `=` 行 等坏行） | `loaded 3 key(s) ... (5 invalid/unknown ignored, 0 overridden)`；`fov=84`、`render_scale=0.7` 生效、其余默认（sens=1、throttle=1、chase=6）；不崩、fps 98.7、OOM 0 |
| 多动作 + 跨页 + 滚动 + 恢复默认 + 保存 | `set-reset`：settings_c.ini（=b，全屏/fov80）; TW_PANEL=1; `TW_PANELACT=40:131:0.5,45:154:0.9,50:163:0` | `panel reveal: item 131 -> page 音频 scroll 0` → action 主音量；`reveal item 154 -> page 显示` → FOV；`reveal item 163 -> page 显示 scroll 14` → 恢复默认设置；`window: windowed 2400x1350`、`resolution preset 2400x1350 (left fullscreen)`；`settings: saved 724 bytes`；之后文件 = 默认值（fov 62 / sens 1 / throttle 1 / chase 6 / hud 1 / fullscreen 0 / vsync 0 / resolution 2400x1350） |
| `--shot` 不读不写 | `960-c-settings`：`--shot -Res 960x540 -View beach TW_SETTINGS=settings_a.ini`（fov=85 等） | 日志 `settings: --shot mode: tidewater_settings.ini not read or written`；bmp hash **= 无设置文件默认 shot**（553ED020…，17:26 那轮） |
| 不改不写 | 交互默认运行（walker-live / set-load 前） | 日志 `not found (built-in defaults)`；`build/verse/bin/tidewater_settings.ini` 仍不存在；无 `settings: saved` |

---

## 4. ③ F1 / 面板 / 提示一致性 / TW_PANELACT

### 4.1 F1 中文化（截图 `tmp/m2/ux6/f1.shell.png` / `f1.png`）
- 改前：标题 `Controls`，列 `MOVE / INTERACT / INTERFACE`，行 `Move / Look (click to grab) / Sprint,
  boat boost …`，仅 `H 设置面板`、`Tab 切换设置页…` 两行中文 → 中英混排。
- 改后：标题「控制表」；副标题中文；三列「移动 / 交互 / 界面」；全中文行（见 §1.4），键名仍为
  `W A S D / Mouse / Shift / Space / C / F / E / V / L / T / M / +/- / 0 / H / Tab / Shift+Tab / P /
  F1 ? / F11 / Alt+Enter / Esc`；底部 `TIDEWATER · 沿沙滩漫步，浅滩游弋，驾船出海探索海湾。` +
  `F1 / Esc 关闭`。13 行（6+7+7）全部可见、无截断（960×540 图已目检）。
- HUD idle hint（未改，但已核对一致）：`Shift 奔跑 · 空格 跳 · H 设置 · F1 控制 · P 拍照` /
  游泳 `Shift 快游 · 空格 上浮 …` / 驾船 `E 交互 · V 视角 …`。
  start（未改，已核对）：中文 `点击画面，或按 Enter / Space 开始` + 两行键位条 `开始后：H 设置 ·
  F1 控制表 · P 拍照 · F 自由相机 · Esc 释放鼠标`，与 F1 条目一致。
- 面板控件 vs F1：`自由相机（F）`、`静音（M）`、`全屏（F11 / Alt+Enter）`、`船只视角`、
  `视野（FOV）`、`切换设置页（Tab）` 等命名与按键一致；F1 的 `上船/掌舵/上岸` 对应 prompt
  `E Board boat / E Take the helm / E Step ashore / E Jump overboard`（prompt 保留英文键首短语，
  是既有验收/日志 token，本轮未改，避免破坏 ux5/qa 脚本 grep）。

### 4.2 面板 dump / 控件
- `TW_PANEL=1;TW_SHELL=0;TW_PANELLIST=1;TW_PANELSHOT=<abs>/p1600;TW_PANELSHOT_EXIT=1`，
  `--shot -Res 1600x900 -View beach`：`settings panel: 167 controls, 10 tabs, shown`；
  `panel dumped: ..._tab0..9.png + hover/active + hover_close/pagepop/pageclose/folderpill +
  folderclosed/open + pageclosed/open + mini/mini_hover + popout + display_hover/active/press/bottom`
  → `tmp/m2/ux6/panels/p1600_*.png`（27 张）。控件总表 `tmp/m2/ux6/panel-list.tsv`（168 行含表头）。
- 新控件 idx：160 `配置文件` folder；161 `设置文件` info；162 `保存设置`；163 `恢复默认设置`；
  164-166 note。旧 0-159 索引未变（139/140/141/147/148/151/154 等 ux5 脚本索引仍有效）。
- 注意：`TW_PANELSHOT` 的 prefix 要写**绝对路径**（相对路径是 exe 工作目录 `build/verse/bin`）。

### 4.3 `TW_PANELACT` 多动作 / 滚动 / 切页
- 分隔符 `;` 或 `,`；一次可给多个 `frame:item:pos`（同帧多条也按顺序执行）。`-ExtraEnv` 里用 `,`
  即可（`;` 会与 `-ExtraEnv` 分隔冲突）——例如
  `-ExtraEnv "TW_PANEL=1;TW_PANELACT=40:154:0.8333,50:151:0.7619"`。
- 每个非负 item 动作前 `panelRevealItem(idx)`：自动切 tab、把目标行滚进可视区（会重排 hit list）。
  实测跨 3 页：音频(131) → 显示(154) → 显示(163, scroll 14)，日志见 §3.5 set-reset。
- 负 id（面板 chrome：-1 顶栏关闭/-2 mini 弹出/-3 page 弹出/-4 page 关闭）与 folder 的 pill
  仍走 `panelScriptClick` 真实 hit 路径。

### 4.4 Tab / Esc / H 最终确认（`tmp/m2/ux6/win/keys-*.log`）
- **H**：`TW_PANEL=1` 启动 → 日志 `settings panel: ... shown`；按 H → `settings panel hidden (H key)`；
  再 H → `settings panel shown (H key)` ✓。隐藏→显示、显示→隐藏都正常。
- **Tab**：面板可见时 `settings panel page -> 海岸 (Tab)`、`-> 天空 (Tab)` ✓；面板隐藏时 Tab
  不消费（落到 player，不切页）。`Shift+Tab` 反向走 `GetKeyState(VK_SHIFT)`（代码路径确认；合成
  PostMessage 不更新键盘状态，未用合成键实按 Shift）。
- **Esc**：面板可见 → `settings panel hidden (Esc)`（先关面板、不释放鼠标，键被 shell 消费）；
  面板不可见时 Esc 由 `twPlayer::Input` 置 `captured=false` 并恢复箭头光标（`player.inc:322-326`，
  该处无日志行），随后 main 的 `releaseMouse` 路径同样清 captured。顺序 = help → photo → panel →
  player release（`shell.inc:694-702`）✓。可读代码确认，按既有顺序未改。
- **发现（合成输入）**：一旦在运行中发出过 Esc（不论面板是否可见、包括 `TW_PANEL=0` 完全不建
  面板），**之后 PostMessage 的 WM_KEYDOWN 不再被 app 的按键 handler 看到**（`keys-afteresc-nopanel`：
  Esc → T 不打印；`keys-t-alone`：不按 Esc，T 正常；`keys-panel1`：H→隐藏、H→显示、Esc→隐藏都正常，
  但 Esc 之后的 H 不再出现）。因为 `TW_PANEL=0` 也复现，跟本轮 panel/设置改动无关；是否真键盘也
  这样未能验证（合成键与真实键盘的 `GetKeyboardState`/光标路径不同）。**建议 lead / QA 用真键盘
  复核一次**；本轮未改 player/OSG 输入处理。

---

## 5. ④ 非默认船手感 A/B（`tmp/m2/ux6/ab/*.csv`，960×540 `--shot`，TW_DRIVE_TEST / TW_BOARD_TEST）

| 运行 | 覆盖 | 结果（对默认 CSV） |
|---|---|---|
| drive-default | — | f421 boat=(-64.0867, 44.0074, 0.0882) speed 1.8879，prompt 最终 `E Board boat`（跳海后）；日志：take helm → chase → helm → leave helm → `jump overboard -> swim`；OOM 0 |
| drive-throttle06 | `TW_BOATTHROTTLE=0.6` | 船位最大差 **4.658 m**（@f421：y 39.37 vs 44.01），航向最大差 0.081 rad；f120 throttle 0.218 vs 0.364；f421 speed 0.29 vs 1.89 → 油门响应明显变柔 |
| drive-steer06 | `TW_BOATSTEER=0.6` | 航向最大差 **0.0793 rad**；f180 heading 0.00126 vs 0.00106；船位最大差 0.256 m → 转向响应变柔 |
| drive-chase3 | `TW_CHASEFOLLOW=3.0` | 船位 **0.000 m** / 航向 **0.0000 rad**（同一物理）；追尾段（f150–190）**eye 最大差 0.049 m**；全段最大 0.049 m → 只影响追尾相机跟随速度 |
| jump-default / jump-spring25 | `TW_EYESPRING=2.5`，`TW_KEYS=space:4-8` | 跳跃中 eyeZ 无差（跳跃 eyeY 恒定、不经过 spring）→ 改为下蹲 A/B |
| crouch-default / crouch-spring25 | `TW_KEYS=c:4-70`，`TW_EYESPRING=2.5` | eyeZ：f8 **4.222 vs 4.339**、f14 4.067 vs 4.237、f30 **3.917 vs 4.063**、回弹 f85 **4.319 vs 4.161** → 升降平滑变慢（方向正确） |
| board-default | `TW_BOARD_TEST=1`，capture 350 | 日志 board boat → take helm → chase → helm → leave helm → `step ashore -> walk at (-61.7464, 33.5368, 2.3)`；CSV prompt f100 `E Leave helm  |  V camera`、f200 `E Step ashore`、f330 `E Board boat`；OOM 0；fps 107 |

所有 A/B 均 OOM 0；默认 drive fps EMA 波动是既有现象（ux5 drive final fps 也 8.55，平均 65.6 f/s 本机正常），board 107 f/s。

---

## 6. ⑤ 默认不变 / 回归

### 6.1 960×540 `--shot -View beach` 确定性（**QA 阻断项回复**）
| 时间 / shader 树 | hash (sha256 of `.bmp_0.bmp`) | 说明 |
|---|---|---|
| 17:26 轮（exe 17:20 构建，设置代码在） | `553ED0206BDCA03142FC0D663791AE06D4FBD421126AAF1A0E7E7B66D5E359EA` ×3（960-a / 960-b / 960-c-settings） | 包括带 `TW_SETTINGS=settings_a.ini`（fov 85）的 `--shot` → 同 hash ⇒ shot 完全忽略设置文件 |
| 17:43:4x（exe 17:37:27，shader 树=B3531EB6…） | `22918B7D40B0D210C6D53A00149BDE552A18235DE66BD3E1D4CD826C70DDA2CE` ×2（final/960-a,b） | 连续两次逐字节一致 |
| 17:44:0x 起（**17:43:53 别的 agent build 同步了 shader 树**，之后 shader SHA 未变） | `F92530E5F31F96B66D479CA75EC88E4FB068D75964C00E1215764DD6B27B30DD` ×3（960-c / 960-d / 960-e） | c 是 shader 同步后的第一次；d/e 再验证两次一致；hashes 前后 shader 目录内容 hash 均为 B3531EB600597493 |
- 结论：**同 exe + 同 shader 树 = 逐字节一致**；跨 build（`build/verse/shaders/tidewater` 被别的
  agent 同步，17:43:53）才出现差异（19732 px、max 11/255，bbox 0..959 × 114..445，树冠/天空/TAA
  区），非本任务 / 非非确定性。已消息 lead 建议 QA 每对 960 前后记 shader 树 hash + exe sha256。
- 旧“960 hash 799757AE…”是 `TW_RES` 修复前实际 2400×1240 的；960×540 正确值以 shader 冻结后
  连跑 2 次为准。

### 6.2 2560×1267 关键机位（RMSE / SSIM vs `tmp/refstills`；base=17:10–17:14）
| 机位 | base（17:10–14） | 17:27（exe 17:20，旧 shader） | 17:45（final exe，shader 17:43:53） |
|---|---|---|---|
| beach | 18.21 / 0.8054 | 18.10 / 0.8048 | **17.58 / 0.8046** |
| village | 30.01 / 0.4757 | 30.01 / 0.4756 | **29.89 / 0.4772** |
| night-village | 14.17 / 0.6483 | 13.57 / 0.6515 | **13.03 / 0.8478**（night6 等并行内容改进） |
| boatHelm | 28.38 / 0.5328 | 28.36 / 0.5329 | **28.85 / 0.5330** |
（差异归因 / 归功于并行内容改动；本任务只改卵石场 VBO→client、设置/UI，不动画面。无回归；夜景
SSIM 大幅提升是 night6 的。最终以 lead 冻结 exe+shader 后的复测为准。）

### 6.3 其它
- **面板**：10 页 / 167 控件 / 27 张 PNG @1600×900（§4.2）；`TW_PANELLIST` 168 行。
- **F1 / start / HUD**：`tmp/m2/ux6/f1.shell.png`（+f1.png）、`start.shell.png`、`hud.shell.png`；
  F1 已目检中文完整；HUD 文案 `Shift 奔跑 · 空格 跳 · H 设置 · F1 控制 · P 拍照` 正常；start 未改（中文
  caption + 键位条）。
- **board / drive**：默认脚本均通过（§5）。
- **fps**：960 shot ≈ 92–112；1600×900 交互 ≈ 85–99；`-Fullscreen` + vsync on ≈ 59.7（锁 60）；
  walker 修复后 99.7–112（不塌）。

---

## 7. 证据索引 / 复现
```
tmp/m2/ux6/
  oom-repro.log                 修前 walker 960（实际 2400×1240）246 条
  iso/                           TW_ONLY 二分日志（all1 22；sot_debris 22；all_pfb0 0；all_deb0 0；fix_* 0）
  walker960-a.log/.png            修后 walker 960，0 条，fps 99.7
  walker960-fixed.log/.png        走 12.8m 的 walker 960，0 条，fps 110
  walker_move.csv                 上述 playlog
  final/960-{a,b,c,d,e}.*, final/walker960.*, final/k2560-*.*
  panels/p1600_*.png (27), panel1600.log, panel-list.tsv
  f1.shell.png / f1.png, start.shell.png, hud.shell.png
  ab/{drive-default,drive-throttle06,drive-steer06,drive-chase3,board-default,jump-*,crouch-*}.{csv,log}
  win/{set-save,set-load,set-envprio,set-corrupt,set-cli,set-reset,keys-*,walker-live}.log
  settings_a.ini (面板保存样例) settings_b.ini settings_c.ini settings_bad.ini
  bmpdiff.js, runq.ps1, win.ps1 (测试脚本)
```
复现（在 repo 根）：
```powershell
# walker OOM
powershell -File tools/shot.ps1 -Out tmp/m2/ux6/x -Res 960x540 -View beach -ExtraEnv "TW_WALKER=1"
# 面板 dump
powershell -File tools/shot.ps1 -Out tmp/m2/ux6/x -Res 1600x900 -View beach -ExtraEnv "TW_PANEL=1;TW_SHELL=0;TW_PANELLIST=1;TW_PANELSHOT=D:/.../tmp/m2/ux6/panels/p1600;TW_PANELSHOT_EXIT=1"
# F1 / start / HUD（产出 <Out>.shell.png）
powershell -File tools/shot.ps1 -Out tmp/m2/ux6/f1 -Res 960x540 -View beach -ExtraEnv "TW_SHELL_SHOT=1;TW_F1=1"
# 设置交互（TW_SETTINGS 指到临时文件，避免污染 exe 目录）
powershell -File tmp/m2/ux6/win.ps1 -Tag t -WaitMs 6000 -ExtraEnv "TW_SETTINGS=D:/.../s.ini;TW_START=0;TW_PANEL=1;TW_PANELACT=40:154:0.8333"
# 船手感 A/B
powershell -File tools/shot.ps1 -Out tmp/m2/ux6/ab/d -Res 960x540 -ExtraEnv "TW_DRIVE_TEST=1;TW_SEQ_START=424;TW_PLAYLOG=D:/.../d.csv"
```

## 8. 局限 / 备注
- 所有跨时间点 RMSE/SSIM 受并行 agent 内容改动 + 17:43:53 shader 同步影响；确定性结论以“同
  exe + 同 shader 树”为准。
- 设置持久化的“画质”仅覆盖面板里可改的渲染字段（不持久化海况/天气/时间/调试通道）；res 只接受
  窗口 preset 尺寸范围；其它未知键忽略。
- `--shot`/`--bake-assets` 完全不走设置代码；env/CLI 显式覆盖不会回写文件；env 值若被当作
  “当前值”在会话中又改了别的项，则保存的将是会话当前值（与面板显示一致，属预期）。
- Esc 后合成 PostMessage 键失效的观察（§4.4）非本轮引入，未修，建议真键盘复核。
- 本轮没 commit / 没 push；最终 exe 以 lead 冻结/重编为准（源码已含本轮全部改动）。
