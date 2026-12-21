# Wave 16 · ux7 — 交互/收尾 bug 修复报告（task-64）

日期：2026-12-20 14:43–15:45（Asia/Shanghai）。工作树：`D:\BaiduSyncdisk\wmj_work\XJ\OSG`（从 Wave15 最终树 22f6931a 起；**未 commit/push**，未动 README/docs/PLAN）。
基线：exe `0A4714CF92CD3743…` 3,430,400 B @ 12-17 17:47:31（`tmp/final16/exe-base`）；960×540 `D0E9D947…`、960×480 `29347F2C…`。

**报告时点（15:18）**：其他 agent（coast7/night7/forest7/village7）在同一棵树上并行修改 shader / canopy / local_lights / wood / sky / ocean 等；exe 已被反复重编：15:13:39 `9E2CEF17…` → **15:16:45 `7FB99DB845518613…`（3,436,544 B，本报告最终核对时点）**，之后仍可能再变。每次重编都来自同一工作树源码、含本报告全部 exe 侧改动（15:18 复核 hunk 仍在）。**本报告中的 exe 隔离实验证明：ux7 的 exe 侧改动对默认画面是逐字节中性的**；当前树 960 hash 的变化全部来自并行 shader 改动（见 §9）。

---

## 0. 结论（TL;DR）

| # | 项 | 结果 |
|---|---|---|
| ① | 合成/真实 Esc 后按键失效 | **找到根因并修复**：OSG `ViewerBase::_keyEventSetsDone` 默认 = `KEY_Escape`，`Viewer::eventTraversal` 收到 Esc KEYUP 就 `_done=true` → **整个主循环退出**（不是 handler 丢键）。main 加 `viewer.setKeyEventSetsDone(0)`；Esc 仍按 shell/player 的顺序关 help/photo/panel→放鼠标，窗口关闭仍退出。合成 PostMessage 与真实 `keybd_event` 都验证通过。 |
| ② | `TW_PANELSHOT_EXIT` → shot.ps1 FAIL/MISSING | **修复**：`TW_PANELSHOT_EXIT` 非 0、退出码 0、日志有 `panel dumped:` 且无 bmp 时判为正常面板取证（`OK … panel evidence only`，exit 0）。实测 27 PNG、exit 0；其它 shot 的 BMP/PNG 路径与退出码（2/124/n）不变。 |
| ③ | 设置损坏容错（999×999） | **修复**：`[display] resolution` 只接受 5 个窗口预设或 16:9、320..桌面的自定义尺寸；`999x999` 记 invalid 并回默认 2400×1350。FOV/sens/spring/throttle/steer/chase/render_scale/veg_detail/motion_blur/master 全部夹取到面板范围并逐条日志；坏 bool/枚举/无 `=` 行计 invalid。`TW_*` env 走同一夹取。保存→重启加载 29 键回归通过。 |
| ④ | `audio_drive.csv` voice 字段差 | **可接受，不改**：事件序列（frame/kind/name/gain/pan/rate/dur）与 W15 完全相同；差异是 `voice`/`active` 和 tick 里 engine 平滑 0.01；**同 exe 连跑两次彼此也有 11 行 voice/active 不同** → audio mixer 线程实时退休/平滑的时序噪声。 |
| ⑤ | `hud-none.shell.png` 缺失 | **修复**：`TW_SHELL_FORCE_DUMP=1` 时 HUD=0（overlay inactive、buf 未分配）也合成场景 still + 1×1 透明 overlay 到 `.shell.png`，日志 `forced=1`；不设时仍是旧 skip（并提示可设该 env）。GL bmp 与不带 force 的同一 hash。 |
| ⑥ | 其它 UX | 真实 Shift+Tab（`GetKeyState`）反向翻页、F1 开/关、P→Esc 顺序、Esc→H→Tab→Esc→T→H 顺序、start 屏 Esc 不再退出，均实测；未改默认手感/画面。 |
| ⑦ | 回归 | 960×540：**W15 exe+W15 shader = `D0E9D947…`；当前 exe（含 ux7 全部改动）+W15 shader = `D0E9D947…`**（exe 中性）；当前 shader 组合 → `3761B775…`（15:04 时点，其他 agent WIP）→ 现 build/verse/shaders 同步态 `3E36507A…`。board.csv `34D219DA…`、drive.csv `39A04545…` 与 W15 逐字节相同；walker OOM=0/GLwarn=0；960 两次逐字节一致；`--shot` 不读不写设置。 |
| — | gen_cache | **不是问题**：干净 exe 目录（无 gen_cache）首跑现场生成并写回缓存 → `D0E9D947…`，第二跑读缓存同样 `D0E9D947…`；`--bake-assets` 两次生成 19 文件逐字节相同且 == W15 缓存。之前 `F334218E` 是我跨目录调用时 `globalInitialize` 改 cwd 造成的混搭，见 §9.2。**无需提交/重生缓存**。 |

---

## 1. 改动清单（都在 task-64 允许范围内）

| 文件 | 位置 | 改动 |
|---|---|---|
| `osgverse/applications/game_tidewater/tidewater_main.cpp` | 约 4695（`viewer.setSceneData` 之后；并行改动会挪行号） | `viewer.setKeyEventSetsDone(0);` + 根因注释。其它 88+ 行新增是 forest7/night7/village7 的并行改动，不是 ux7。 |
| `osgverse/applications/game_tidewater/tunables.inc` | 360–375 | 新增 `FeelRange g_feelRanges[]`（10 个浮动值 + 环境变量名）＋ `twClampF` 共用； |
| | 522–551 | 把 `kResPresets[5]/kResCount` 上移（面板仍用同一表）+ `twDeskSize()` + `twValidWinRes()`； |
| | 558–577 | `settingsApplyKey("display.resolution")` 改为 `twValidWinRes` 校验，invalid 时 `settings: invalid resolution '…' ignored …`； |
| | 586–608 | 文件浮点值统一 clamp，越界时 `settings: <key>=<v> clamped to <c> (allowed lo..hi)`； |
| | 1057–1076（readEnv 内） | `TW_*` 环境变量走同一 `g_feelRanges` clamp（默认/合法值不变），越界打印 `TW_FOV=500 clamped to 90 (allowed 60..90)`； |
| | 1266–1271 | 删除重复的预设表定义（注释指向顶部）。 |
| `osgverse/applications/game_tidewater/shell.inc` | 1708–1782 `dumpShot()` | 新增 `TW_SHELL_FORCE_DUMP`：HUD=0（`hiddenState`、`hudMode()==0`、overlay inactive）时也合成；`active` 与 `forceDump` 分离，force 时 overlay 用 1×1 透明（`paintAll` 不跑），日志 `forced=1`；skip 日志加提示。 |
| `tools/shot.ps1` | 122–151 | `$panelExitOk`：仅当 `$env:TW_PANELSHOT_EXIT` 真、`$logText -match 'panel dumped:'` 且 `${bmp}_0.bmp` 不存在时，跳 BMP/PNG 处理并输出 `OK … panel evidence only (TW_PANELSHOT_EXIT; no bmp expected)`、exit 0。**其它路径原样**。 |

> 说明：`tidewater_main.cpp`/`tunables.inc`/`shell.inc` 同时被其他 agent 修改（writeScope 重叠）；我的 hunk 在 15:08 与 15:16 两次核对仍在。**未碰** `player.inc`/`boat_controller.inc`/`rocks_debris.inc` 等（无需）。

---

## 2. ① Esc 根因与修复

### 2.1 根因
`OpenSceneGraph/src/osgViewer/ViewerBase.cpp:59`：`_keyEventSetsDone = osgGA::GUIEventAdapter::KEY_Escape;`
`OpenSceneGraph/src/osgViewer/Viewer.cpp:1023-1039`：`eventTraversal()` 在**跑 handler 之前**遍历事件，`KEYUP && getKey()==_keyEventSetsDone` → `_done = true`（`if (_done) return;`）。
所以任何 Esc 的按键抬起（合成 PostMessage 或真实键盘）都会让 `while (!viewer.done())` 退出：日志直接出现 `final fps 0 (16 frames in 0.26887 s …)`（合成）或 `final fps 66.09 (35 frames in 0.532888 s)`（真实），进程随即结束——之后按 T/H/Tab 自然“没人收到”，因为进程已经没了。QA 观察到 `TW_PANEL=0` 也复现，正因它与 panel 无关。
`_keyEventSetsDone` 判定在 handler 之前，所以 shell 的 `onKey` 返回 true（消费）也救不了（Esc 在帮助/开始屏同样直接退出）。

### 2.2 修复
`main()` 里 viewer 创建后（`setSceneData` 之后、`realize` 之前）加：
```cpp
viewer.setKeyEventSetsDone(0);
```
只关掉“按键即退出”的快捷方式；`_quitEventSetsDone` 仍为 true → `WM_CLOSE`/`QUIT_APPLICATION` 仍能退出。
Esc 的语义保持 shell/player 既有顺序（`shell::onKey` → help → photo → panel → player `Input` 释放鼠标）。

### 2.3 验证矩阵（`tmp/m2/ux7/win/*.log`，全部 `oom=0`）

| run | 注入 | 结果 |
|---|---|---|
| baseline `base-t` | 无 Esc，PM T @1.1s | `T key: time running`；fps 50.5；472 帧（对照正常） |
| baseline `base-esc-t` | PM Esc @0.9s → PM T @2.3s | **`final fps 0 (16 frames in 0.269 s)`，无 T 行** → 复现（循环已退） |
| baseline `base-real-esc-t` | 真 `keybd_event` Esc @0.9s → T | **`final fps 66.09 (35 frames in 0.533 s)`，无 T 行** → 真实键盘同样退出（不是 PostMessage 专属） |
| `fix-t2` / `fix-esc-t2` | 无 Esc / PM Esc@0.8s→T@1.8s | T 都打印；`fix-esc-t2` 403 帧/7.44s、fps 51.83（`fix-esc-t`：467 帧/8.23s、fps 56.59）；`preCloseExited=False postCloseExited=True`（WM_CLOSE 能退出） |
| `fix-real-esc-t` | 真 Esc@0.9s → PM T@2.3s → 真 T@3.7s | T 打印；566 帧/9.5s；fps 53.3；postCloseExited=True |
| `fix-esc-panel` | TW_PANEL=1：H（隐藏）→Esc（放鼠标）→H→Tab→Esc→T→H | `shown`→`hidden (H key)`→`shown (H key)`→`page -> 海岸 (Tab)`→`hidden (Esc)`→`T key: time running`→`shown (H key)`；637 帧/9.5s |
| `fix-esc-start` | TW_START=1：Esc@0.6s→Enter@1.2s→T@2.2s | Esc 不退出；`start hidden (Enter)`；`T key: time running`；285 帧 |
| `fix-shifttab-f1-photo` | 真 Shift 按住 + Tab；F1×2；P→Esc；T | `page -> 显示 (Tab)` → `page -> 海面 (Tab)`（反向生效）→ `photo mode on (P)` → `photo mode off (Esc)` → `F1 shown/hidden` → `T key`；717 帧/10.6s，fps 62.0 |
| `final-esc-t`（15:13 exe，含别人重编） | PM Esc@0.7s→T@1.5s | T 打印；351 帧/7.4s → 修复在重编 exe 仍有效 |
| `final2-esc-t`（15:16:45 exe `7FB99DB8…`） | PM Esc@0.7s→T@1.5s | T 打印；**462 帧/7.52s，fps 53.18**，oom=0 → 最新 exe 仍有效 |

> 说明：`ready at N ms` 是 harness 在日志出现 `start-up … s` 行后的相对计时；它不影响键的先后顺序（steps.txt 有每个键的真实注入时间与 fg）。所有列出的 fix run 的 key 都在事件循环内被处理（日志顺序与键序一致）。

---

## 3. ② shot.ps1 `TW_PANELSHOT_EXIT` 误报

**修前**：`TW_PANELSHOT_EXIT=1` → 面板 `dumpAllTabs()` 写 27 PNG 后 `main` 在 `g_panelShotDone` 处 `return 0`（未写 `--shot` BMP）→ shot.ps1 走到 `NO OUTPUT (see log); exit 2`（W14/W15 QA 的 FAIL/MISSING）。
**修后**（`tools/shot.ps1:122-151`）：`$panelExitOk = ($env:TW_PANELSHOT_EXIT 为真) -and ($logText -match 'panel dumped:')`；仅当 `${bmp}_0.bmp` 不存在时触发；跳过 BMP/PNG 步骤，输出
`OK tmp/m2/ux7/p1600  (1600x900)  panel evidence only (TW_PANELSHOT_EXIT; no bmp expected)  log=…`，**exit 0**。
**实测**：`tools/shot.ps1 -Out tmp/m2/ux7/p1600 -Res 1600x900 -ExtraEnv "TW_SHELL=0;TW_PANEL=1;TW_PANELLIST=1;TW_PANELSHOT=<abs>/tmp/m2/ux7/p1600;TW_PANELSHOT_EXIT=1"`
→ exit 0，`p1600_*.png` **27 张**，无 `p1600.bmp_0.bmp`；日志 `settings panel: 167 controls, 10 tabs, shown` + `panel dumped: … p1600_tab0..9.png + hover/active + … + display_hover/active/press/bottom`。
**其它 shot 不受影响**：同脚本普通 `-View beach` 仍 `OK … log=…`（见 §9 的所有 shot；无 BMP 时仍 `NO OUTPUT` exit 2；`EXIT n` / `TIMEOUT` 124 逻辑未改）。

---

## 4. ③ 设置损坏容错 + TW_SETTINGS 回归

### 4.1 规则（`tunables.inc`）
- **显示分辨率**：合法 = 5 预设 `1280x720 / 1600x900 / 1920x1080 / 2400x1350 / 2560x1440`，或 16:9（`|w*9−h*16|≤16`）且 `320≤w≤桌面宽, 200≤h≤桌面高`；否则 `invalid`，`g_iniWinW/H` 保持 0 → main 用默认窗口（本机 2400×1350）。窗口创建处仍会 clamp 到桌面。
- **浮点范围**（文件与 env 同表，默认值都在范围内，合法输入 bit 不变）：
  `mouse_sensitivity 0.4–2.5`、`fov 60–90`、`camera_spring 2–10`、`boat.throttle 0.5–1.2`、`boat.steer 0.5–1.5`、`boat.chase_follow 2–12`、`quality.render_scale 0.5–1.0`、`veg_detail 60–400`、`motion_blur 0–1`、`master_volume 0–1`。
  越界 **clamp** 并打印：`settings: feel.fov=250 clamped to 90 (allowed 60..90)`；env 越界：`TW_FOV=500 clamped to 90 (allowed 60..90)`。
- 既有校验保留：bool 值 `1/0,true/false,on/off,yes/no`；`camera_mode 0–2`；`msaa ∈{0,2,4,8}`；`shadow_resolution ∈{2048,4096,8192}`；未知键/无 `=`/无法解析 float 计 invalid。
- 非法分辨率额外日志：`settings: invalid resolution '999x999' ignored (use a panel preset, or a 16:9 size within 320..desktop)`。

### 4.2 回归（`tmp/m2/ux7/win/set-*.log` + `settings_*.ini`）

| run | 输入 | 结果 |
|---|---|---|
| `set-corrupt` | `settings_bad_ux7.ini`：resolution=999x999、fullscreen=maybe、invert_y=notabool、camera_mode=9、msaa=7、shadow_resolution=1023、no_scene_copy=bogus、unknown_key、无 `=` 行；fov=250、sens=99、spring=-5、throttle=50、steer=0.01、chase=999、render_scale=7.5、veg=-50、motion_blur=5、master=9 | `loaded 15 key(s) … (9 invalid/unknown ignored, 2 overridden by env)`（2 = TW_HUD 覆盖 hud.show/fps）；**`resolution=0x0 fullscreen=-1`**；`window = 2400x1350`、`window: ready … windowed=2400x1350`、`projection fovy=90`；10 条 clamp 日志全部命中（2.5/90/2/1.2/0.5/12/1/60/1/1）；**不出现 999×999**；OOM 0、fps 59.95 |
| `set-bounds` | `settings_bounds_ux7.ini`：resolution=320x180 → 3840x2160 → **1440x810**；fov=60/sens=0.4/spring=2/throttle=.5/steer=.5/chase=2/render_scale=.5/veg=60/motion_blur=0/master=0 | `loaded 13 key(s) … (2 invalid/unknown ignored)`；`resolution=1440x810`；`window = 1440x810` / `windowed=1440x810`；`projection fovy=60`；下界值原样接受（无 clamp 日志）；fps 92.5 |
| `set-envclamp` | `TW_FOV=500;TW_MOUSESENS=99`（TW_SETTINGS=0） | `TW_MOUSESENS=99 clamped to 2.5`、`TW_FOV=500 clamped to 90`；`projection fovy=90`；窗口默认 2400×1350；fps 40.96（其他 agent 并发） |
| `set-save` | 新文件 + `TW_PANEL=1;TW_START=0;TW_PANELACT=40:154:0.8333,50:151:0.7619,60:152:0,70:156:0.1429,80:158:0.1,90:147:0` | 6 动作命中（`panel reveal: item 154…` 等）；`settings: saved 724 bytes -> tmp/m2/ux7/settings_saved_ux7.ini`；文件含 `fov=85.0`、`mouse_sensitivity=2.00`、`invert_y=1`、`throttle=0.60`、`chase_follow=3.0`、`show=0`、`resolution=2400x1350` |
| `set-load` | 仅 `TW_SETTINGS=settings_saved_ux7.ini`、TW_START=0 | `loaded 29 key(s) … (0 invalid/unknown ignored, 0 overridden)`；`resolution=2400x1350 … sens=2 fov=85 throttle=0.6 steer=1 chase=3`；`window = 2400x1350`；`projection fovy=85`；fps 85.7 |
| `--shot` 不读不写 | `final960-settings`：960×540 beach + `TW_SETTINGS=settings_saved_ux7.ini` | 日志 `settings: --shot mode: tidewater_settings.ini not read or written`；bmp hash = `final960` 的 `3E36507A…`；ini sha256/mtime 前后一致（`settings untouched: True`） |

---

## 5. ④ `audio_drive.csv` 个别 voice 字段差 — 结论：可接受

对比（`tmp/m2/ux7/audio_diff.cjs` / `audio_diff2.cjs`）：W15 `audio_drive.csv` 51 行 vs ux7 run1/run2 各 51 行。
- **事件序列完全一致**：`frame:kind:name:gain:pan:rate`（+ detail 的 dur/surface）逐条相同（`event sequence identical w15/run1/run2: true true`）。
- 差异只在：`voice`（哪条空闲 voice 被分配）、`active`（当前活跃数）、以及 `tick` 行 `detail` 里 `engine=0.41/0.42/0.39/0.38/0.32/0.33` 的 **±0.01** 平滑值。
- **同 exe 连跑两次之间**：run1 `401A8453…` vs run2 `D6495BD9…` 也有 **11 行 voice/active 不同**；与 W15 的差异是同类。
- 机制（`audio.inc:889-975`）：`startOneShot` 取**最小空闲 voice 槽**；voice 由 mixer 线程按实时播放进度退休（`playedOut>=totalOut`），main 线程事件到达时哪些槽空了取决于 mixer 线程时序；engine 平滑值也是按 audio buffer 时间更新。静止 `kCatLimit` 才 steal 时才 `overflow`；本 run 无 overflow 变化、事件数一致。
→ 属 audio 实时线程固有的运行间抖动，**非 W14→W15 逻辑变化**；事件/增益/声像/音高/持续时长均一致，非门禁项，无需改（也未改 audio.inc）。

---

## 6. ⑤ HUD=0 的 `hud-none.shell.png`（`TW_SHELL_FORCE_DUMP`）

- `dumpShot()` 原来 `!g_s.tgtVisible` 就 skip；HUD=0 时 `hudMode()==0` → overlay inactive、`g_s.buf` 未分配。
- 新逻辑：`hiddenState = !start && !help && !photo && hudMode()==0`；`forceDump = getenv("TW_SHELL_FORCE_DUMP") && enabled && hiddenState`；`active = enabled && buf.bits && tgtVisible`。`active || forceDump` 才进入合成；force 时 overlay 用 1×1 全透明（不跑 `paintAll`），等价于“场景 still + 空 overlay”。
- 实测（960×540 beach，`TW_SHELL_SHOT=1;TW_HUD=0;TW_SHELL_LOG=1`）：
  - 不设 force：`shell: dump skipped (overlay not active) -- HUD off; set TW_SHELL_FORCE_DUMP=1 for the empty-overlay composite`；无 `.shell.png`（旧行为）。
  - `TW_SHELL_FORCE_DUMP=1`：`shell: composite saved …hud-none-force.shell.png (scene 960x540 + overlay 1x1 at 0,0; start=0 help=0 photo=0 hud=0 forced=1)`；文件 656,612 B，目检为**无 HUD 的纯场景**；bmp hash 与无 force 的运行相同 `3E36507A…`（GL 未受污染）。证据：`tmp/m2/ux7/hud-none-force.shell.png` / `.log`、`hud-none.log`。

---

## 7. ⑥ 其它 UX 小修（只验证/未改默认）

- **Shift+Tab**：`GetKeyState(VK_SHIFT)` 依赖真实键盘状态 → 用 `keybd_event` 真按下 Shift + PM Tab，从「海面」反向到「显示」；松开后 Tab 正向回「海面」（`fix-shifttab-f1-photo.log`）。结论：真实键盘反向翻页有效；合成 PostMessage 不带键状态是 harness 限制，不是 bug。
- **F1 / ?**：F1 开→关正常（同上 log）。
- **Esc 顺序**：panel visible → `hidden (Esc)` 且不释放鼠标（shell 消费）；photo → `photo mode off (Esc)`；help → close；无面板时落 player 释放鼠标；均与 `shell::onKey` 设计一致，且不再退出。
- **start 屏 Esc**：以前会退出（`_keyEventSetsDone`），现在 no-op；Enter/Space/click 仍开始。
- **Tab**（面板可见时翻页）、**H** 开/关/收 mini→展开 路径不变（`fix-esc-panel`）。
- **船手感/`.inc`**：没有动 `boat_controller.inc`/`player.inc`；默认驱动 `drive.csv` 与 W15 逐字节相同（§9.3）。
- **panel 保存提示**：既有 `settings: saved N bytes -> …` 日志仍在（`set-save`）；未改 UI 文案。

---

## 8. 未做 / 残留

- 未改 README/docs/PLAN、未 commit/push。
- 未重构 audio 实时 voice 分配（不值得为 CSV 的 voice 列动 mixer 线程；且 audio.inc 不在本轮允许范围）。
- `hud-none` 的 **GL GL still** 与旧一致；`TW_SHELL_FORCE_DUMP` 只在需要 QA 证据时开启（默认行为不变，不设时仍 skip）。
- 设置 clamp 是“夹取到范围”（brief 允许“夹取/非法回默认”）：非法字符串/枚举/分辨率回默认；数值越界 clamp；均在日志显式说明。
- `TW_FOV` 等 env 现也被 clamp（例如 TW_FOV=500→90）；此前无此保护，合法值不受影响。
- 当前树 960 hash 由并行 shader 决定，不由 ux7 决定；见 §9.1 的隔离证据，最终冻结以 lead 收尾后的 shader 为准。
- 3 个既存噪声不变：`title overlay missing`、`invalid primitiveset`（under/waterline）、部分 WARN。
- 并发提示：本树 `tidewater_main.cpp`/`tunables.inc`/`shell.inc` 有多个 agent 同时改；最终合并前请复核 §1 的 hunk 仍在（15:16 核对仍在）。

---

## 9. 回归证据

### 9.1 960×540 确定性与“ux7 是否改默认画面”的隔离 A/B

（`tmp/m2/ux7/iso/{base,bs,cs,cs2}` 各含 exe + `shaders/tidewater` + 共享 W15 `gen_cache/s7`；命令等价于 `shot.ps1 -Res 960x540 -View beach`；15:04 时点）

| case | exe | shaders | 960×540 bmp sha256 |
|---|---|---|---|
| `base` | W15 基线 `0A4714CF…` | W15 基线（`tmp/final16/shaders-base`） | **`D0E9D947398A58F29C026AF96501CA9BE5955A974A3CC41B01238BD08553A019`** |
| `cs` | **当前 exe（含 ux7 全部改动 + 其他 agent exe 侧改动）** | W15 基线 | **`D0E9D947…`（逐字节相同）** |
| `bs` | W15 基线 | 当前树 shaders（15:04 时点） | `3761B775B603DCC418ABBC71FD4D2E7112E42B34E472D20D6FA1BEDF63040554` |
| `cs2` | 当前 exe | 当前树 shaders（同上） | `3761B775…`（与 `bs` 相同） |

→ **exe 侧（含 ux7 全部改动）对默认 960×540 逐字节中性**；差异 100% 来自并行 shader 工作（`canopy*.frag`、`wood.frag`、`ocean.frag`、`sky.*`）。
- 15:00 时点（另一套 shader 同步态）：`det540-a`=`det540-b`=`3E36507AEC61B6DE6AE08B45D40566A590C811184B33FABF9D1C5E93F64CE650`（两次一致）。
- 15:16 时点（最新 exe 15:13 + 当前 `build/verse/shaders`）：`final960`=`final960-settings`=`3E36507A…`（两次一致）。
- `--shot` + `TW_SETTINGS=settings_saved_ux7.ini`：同 hash，文件未读写（§4.2）。
- 结论：ux7 不改默认画面；当前树 hash 偏离 `D0E9D947` 是其他 agent 的 shader WIP（待其收尾）。960×480 未单独重跑（同一 exe/shader 中性结论适用；W15 基线仍 `29347F2C…`）。

### 9.2 gen_cache（对 lead 四问的回答）

- **① 无 `gen_cache/s7` 时现场生成 vs 缓存**：用 `--bake-assets` 在空 cwd 连跑两次（`iso/bakeA`、`iso/bakeB`，exit 0），**19 个文件 A==B 全 True**，且与 `build/verse/bin/gen_cache/s7`（W15 缓存）逐字节相同：
  `cloudmap_2048.raw 76B50E7F0C6F14F0`、`weather_512.raw(=weather_1024.raw) A31C5A6F182E02D8`、`cloudshape64.raw 0F7AD7A174A5A5F8`、`ocean/foam_1024.raw 124CBADE866BA1F1`、`terrain_2048.raw 6779580B66BEA452`、`leaf_atlas_1024.raw B3109CE6CCAFDB76`、`veg_2048.raw 1468C2FB20D02C33`、`canopy_near.bin 2E7B01F115E3E8B0`、`canopy_imp_a.raw 30D927BB7D3B17A4`、`canopy_imp_b.raw E34596B7977DAD98`、`twvillage.bin A47612F769328C3D`、`twboat.bin C4C9708CD96DC756`、`twreef.bin F180197FC4BD89BA`、`twfish.bin AE6AE04EF36F5BC9`…（完整表 `tmp/m2/ux7/bake_compare.json`）。
- **② 同条件连跑两次是否一致**：**一致且等于缓存**。`iso/cleanCheckout`（新 exe 目录，仅 W15 exe + W15 shaders，无任何 gen_cache）：run1 现场生成 terrain/veg/cloud/foam/canopy/leaf/village/boat/reef 并写满 `gen_cache/{boat,reef,s7/...}` → **`D0E9D947…`**；run2 读缓存 → **`D0E9D947…`**。另 `iso/cleanA`、`iso/cleanB` 两个空 cwd 两次也都 `D0E9D947…`。
- **③ 无缓存时 hash/视觉**：run1=run2=W15 基线，**无退化**；首跑只多约 3 s 生成，并写回缓存供后续使用（缓存文件 = 生成结果逐字节）。
- **④ cwd 说明（我 15:00 的 F334218E 是 harness 误用）**：`osgverse/pipeline/Utilities.cpp:294-298` 的 `globalInitialize` 里 `osgDB::setCurrentWorkingDirectory(osgDB::getFilePath(argv[0]))` 会把 cwd 切到 **exe 所在目录**（日志 `[osgVerse] Working directory: ../bin/`）。我当时把 baseline exe 放在 `iso/base/bin/` 却把**启动 cwd 设为 `build/verse/bin`** → terrain/veg 在 chdir 前从 build/verse/bin 缓存读，cloud/foam 在 chdir 后从 iso/base/bin（缺 s7/clouds）现场生成 → 混搭状态 `F334218E…`。正常 `shot.ps1`（argv[0]=build/verse/bin、cwd=build/verse/bin）一致；`cleanCheckout`（argv[0] 相对、cwd=exe 目录）也一致。**结论：不需要提交/重生 `gen_cache`；干净树首跑即可复现 `D0E9D947…`。** 唯一注意：跨目录手工调用 exe 会混合两处缓存（既有行为）。
- 附带：`build/verse/bin/gen_cache/s7` 与仓库根 `gen_cache/s7` 内容一致（我比对的 8 个关键文件全同）；`tmp/audit/life/stage` 的 12/17 副本 reef/boat 也与现缓存相同。

### 9.3 board / drive / walker / fps

- **board**（`TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=348`，960×540）：`board.csv` 351 行，sha256 前 16 `34D219DA6791069A` = W15 逐字节相同（`tmp/m2/ux7/board.csv`）。
- **drive**（`TW_DRIVE_TEST=1;TW_SEQ_START=420`）：`drive.csv` 423 行，`39A04545DD32B71B` = W15 逐字节相同；`drive2.csv` 同一 hash；日志含 take helm → chase → helm → leave helm → jump overboard → swim → board boat。
- **walker OOM**：`walker960`（TW_WALKER=1 beach 960×540）与 `walker960-walk`（`TW_WALKER=1;TW_KEYS=w:0-260;TW_SEQ_START=265;TW_PLAYLOG=…/walker_walk.csv`）→ `out of memory` **0**、`Warning: detected OpenGL error` **0**；walk 268 行 CSV。
- **fps**：`--shot` 960×540：~100–117 fps（各次 log `final fps`）；交互 2400×1350（无 HUD）：早先 49–62，15:16 最新 exe `final-esc-t` 30.3（同时有其他 agent 的 shot 并发，非 ux7 改动可归因）；未出现塌陷型回退。`det540` 稳定 100+。
- 其它：全部 ux7 相关 log `oom=0`；`board/drive` 的 `audio_drive` 分析见 §5。

---

## 10. 证据索引（`tmp/m2/ux7/`）

- **交互 harness**：`win.ps1`（PostMessage / 真实 `keybd_event` / `SendInput`，`PM|REAL|SEND|REALDOWN|REALUP`，按 `start-up` 行计时，带窗口关闭退出/退出码记录）。`win/*.log` + `win/*.steps.txt`（含每键时间、fg、pre/postCloseExited）。
  - Esc 基线/修复：`win/{base-t,base-esc-t,base-real-esc-t,fix-t2,fix-esc-t2,fix-real-esc-t,fix-esc-panel,fix-esc-start,final-esc-t}.log`
  - UX：`win/fix-shifttab-f1-photo.log`
  - 设置：`win/{set-corrupt,set-bounds,set-envclamp,set-save,set-load}.log`；`settings_bad_ux7.ini`、`settings_bounds_ux7.ini`、`settings_saved_ux7.ini`
- **shot.ps1 面板退出**：`p1600.log` + `p1600_*.png`（27）→ exit 0
- **HUD=0**：`hud-none.log` / `hud-none.bmp_0.bmp`（无 png）；`hud-none-force.log` / `.bmp_0.bmp` / `.png` / **`.shell.png`**
- **960/设置隔离**：`det540-a/b/settings.{log,bmp_0.bmp,png}`、`final960`、`final960-settings`、`final960.log`
- **board/drive/audio**：`board.csv/.log`、`drive.csv/.log`、`drive2.csv/.log`、`audio_drive.csv`、`audio_drive2.csv`、`audio_diff.cjs`、`audio_diff2.cjs`
- **walker**：`walker960.{log,bmp_0.bmp,png}`、`walker960-walk.{log,bmp_0.bmp,png}`、`walker_walk.csv`
- **960 隔离 A/B**：`iso/{base,bs,cs,cs2}/{bin,shaders,out.log,out.bmp_0.bmp}`；`iso_run.ps1`
- **gen_cache 验证**：`iso/{bakeA,bakeB}/out/...`、`iso/{cleanA,cleanB,cleanCheckout}/...`、`bake_compare.json`、`cmp_bake.ps1`、`iso/cwdtest/out.log`
- 报告：本文件 `tmp/m2/ux7.md`

---

## 11. 给 lead 的合并/收尾提示

1. 我的 exe 侧 hunk（§1）在 `tidewater_main.cpp:4691`、`tunables.inc:360-608/1057-1076`、`shell.inc:1708-1782`、`tools/shot.ps1:122-151`。合并前 `git diff` 复核是否仍在（并发 agent 多）。
2. `960×540` 的最终值请等并行 shader 收尾后由 lead/QA 统一重测；ux7 的隔离 A/B 已证明 exe 侧中性。若把 W15 shader 换回，当前 exe 仍精确得 `D0E9D947…`。
3. 不需要提交 `gen_cache`；干净树首跑可复现；不要跨目录混用 exe 与缓存。
4. `TW_SHELL_FORCE_DUMP=1` 仅 QA 取证用；`TW_PANELSHOT_EXIT` 现在 shot.ps1 返回 0；`--shot` 仍不读写设置。
5. 建议 QA 复测：`tools/shot.ps1 … TW_PANEL=1 … TW_PANELSHOT_EXIT=1`（应 exit 0/27 PNG）、`TW_SHELL_SHOT=1;TW_HUD=0;TW_SHELL_FORCE_DUMP=1`（出 hud-none.shell.png）、真实键盘 Esc（不再退出）、`set-corrupt`（999x999→2400x1350）。

（完）
