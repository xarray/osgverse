# M0 基线修复报告（task-1：确定性截图 + TW_DBGVIEW + S 级 bug）

> 执行者：m0-baseline；时间：2026-12-14 18:47–19:15（Asia/Shanghai）
> 最终证据绑定：exe `build/verse/bin/osgVerse_Tidewater.exe`，2748416 B，**2026-12-14 19:01:00**，
> SHA256 `7CAA43BDFB298250CF1C1E592BB0C7E9601D995F42A0C17E9126A945F8D38511`；
> shader 未改（`ocean.frag` 09:00:52、`post.frag` 00:19:23，均为基线版本）。
> 所有数字都是在这个 exe + 当时 `assets/`（含其他 M0 包已恢复的 props/whale/audio/fish）下取得；
> 换 exe 或换资产后应重拍，不要跨版本混用。

## 0. 一页结论

| 项 | 状态 | 关键证据 |
|---|---|---|
| B1 `--shot` 确定性 | ✅ | 同一命令两次运行 beach 960×540 的 `*.bmp_0.bmp` **SHA256 完全相同**：`6FA357B8…F15630`（3 次运行、含 18:57 与 19:01 两版 exe）；日志打印 `shot: fixed dt = 0.0166667 s, T0 = 0.26 s, capture frame = 120, warmup frames = 120`；TW_SEQ 3 帧两次运行逐帧 hash 相同且帧间不同 |
| B8 `TW_DBGVIEW` | ✅ | 28/28 个参考机位全部可拍（`tmp/m0/views/<name>.log` 各有 `TW_DBGVIEW <name> eye … target … timeOfDay …`）；`-View beach` / `-View pier` 在 2560×1267 下 eye/target 与 `tmp/parity/port-*.log` 逐位一致；3 个 lookSun 视图按 `Bench.js:298-305` 对准太阳 |
| B7 云反射单元冲突 | ✅ | 最终分配：云 `twCloudMap=21`、`twCloudWeather=22` 不动；scene copy 改到 **27/28**。A/B：`TW_CC=0` vs 0.49 在 `TW_WATER_DEBUG=12` 反射通道 mid RMSE=17.43 / 56% 像素变化；scene copy ON/OFF 的反射输出 **hash 完全相同**（证明不再读 scene copy） |
| B7 `waveAmp` | ✅（按 lead 修正语义） | 参考 `Wave height` 仅驱动 shore/breakers（保持参考语义）；删除从未被 shader 读取的 `waveAmp` uniform；新增 **port-only** `TW_WAVEAMP` / 面板 “Wave amplitude”，经 FFT 标定 gain 缩放 h0 → 位移/法线/白浪 Jacobian/CPU 查询同源缩放。`TW_WAVEAMP=1.0` 与不设 **hash 相同**（默认画面不变）；0.5 vs 1.5 浪高/法线明显变化 |
| B7 默认海况 | ✅ | 面板实测：Wind 7.0 / Dir 25 / Fetch 120 / Choppiness 0.90 / Swell 0.48 / Whitecaps 0.50 / Wave height 0.34；预设 chip 改为 `presetMatch()` 从值推导（`TW_WHITECAPS=0.7` 时无 chip 高亮，默认高亮 Breezy）；`foamBias = 0.58` |
| B7 T 键 | ✅ | `TimeScaleHandler` 新增 T：翻转 `g_v.advance`（面板 “Advance time” 同一字段）+ 日志；`TW_TKEYTEST=1` 用真实事件队列在 frame 30/60 注入：16.2 → frame 59 16.2242 → frame 60 暂停 16.225 → frame 90 仍 16.225 |
| B7 云增益 1/1 | ✅ | `cloudSunGain=1.00 / cloudAmbientGain=1.00`（`SkyProClouds.js:309`），面板实测 1 / 1；默认值下 beach RMSE 27.54（旧增益/旧海况的 harness 记录 27.90）；**对安静参考基线为 beach 27.63 / pier 35.11**（见 §4.2 噪声说明） |
| 附带 | ✅ | post pass 的 `sunDir` 改为共享 live uniform（原来快照 16.2 h，`TW_TOD`/`TW_DBGVIEW` 的 underwater/sunset 折射错太阳）；`TW_DBGVIEW` 的 `TW_TOD`/`TW_EYE` 优先级已实测 |

未做（按任务边界留给 M1/M2）：bloom/云 trace/海面泡沫/地形材质/夜景等大改；`boatFish`/`boatHelm`（Bench 姿态，不属于 DebugViews，未映射）。

---

## 1. 改动文件:行（最终源码行号）

只改了 write scope 内 4 个文件：`tidewater_main.cpp`、`tunables.inc`、`panel.inc`、`post_process.inc`。
`ocean.frag`、`post.frag`、`ocean.vert`、`fft_ocean.inc`、`shaderlib.inc` **未改**。

### 1.1 `osgverse/applications/tidewater_demo/tidewater_main.cpp`

| 行 | 内容 |
|---|---|
| 195–220 | `TimeScaleHandler`：新增 `T`（`t`/`T`）暂停/恢复 `g_v.advance`，打印 `T key: time running/paused (Advance time = on/off, time speed, time of day)`；与面板 `toggle("Advance time", &g_v.advance)` 同一字段 |
| 583–593 | 云增益注释回参考 1/1（`SkyClouds.js:309`） |
| 950–1013 | `twWaveAmpNow()` / `twOnSpectrum()` / `twApplyWaveAmp()`：B7 waveAmp 实现（见 §3.2）；`swell × 2` 映射修正；启动时用面板值 seed `g_waveParams` |
| 1183–1186 | 删除死 `waveAmp` uniform（及 `g_waveAmpBase`） |
| 1209–1216 | ocean 的 `sceneCopyColor/sceneCopyDepth` uniform 改到 **27/28**（原 21/22） |
| 2369–2415 | `TW_DBGVIEW` 相机：28 机位表查找、`P_local=(-x,z,y)`、yaw/pitch 直用、lookSun 三视图用当前 TOD 太阳方向定 yaw/pitch 再加偏移、未知名字 warn + 回退 hero；优先级注释 |
| 2519–2529 | 启动时把 `g_waveParams` 从 `g_v` 同步（Breezy 默认值真正进入首次 FFT）；`g_oceanCalibGain = g_ocean.gain` |
| 3099–3120 | B1：`--shot` 单帧默认 `T0=0.26`（`TW_T0` 覆盖）、固定 `dt=1/60`（`TW_SEQ_DT` 覆盖）、`advance=false`；TW_SEQ 保留原语义（未设 `TW_T0` 时 `T0=simTime`） |
| 3133–3135 | `cameraOverride` 加入 `TW_DBGVIEW`（否则 walker 会覆盖机位） |
| 3206–3229 | `shot: fixed dt … T0 … capture frame … warmup …` 日志（**注意**：`OSG_NOTICE` 是 `if` 宏，必须用花括号包 if/else）；单帧 capture 帧由硬编码 120 改为 `seqStart`（默认仍 120） |
| 3243–3248 | 循环 `dtSec`：`wantShot || seqCount>1` 一律用 `seqDt` |
| 3278–3285 | `TW_TKEYTEST=1`：frame 30/60 通过 `gwPtr->getEventQueue()->keyPress('t')/keyRelease('t')` 走真实事件路径 |
| 3314–3316 | 每帧 `twApplyWaveAmp()`（只在幅度变化时重建 h0） |
| 3324–3328 | `simDtP14`：单帧/序列统一 `seqDt * g_timeScale` |
| 3437–3440 | 采集帧日志：`shot: warm-up complete; rendering capture frame 120 at shader time 0.26 s (simTime 2.01667, fixed dt 0.0166667)` |
| 3543–3550 | `TW_TKEYTEST` 状态日志（frame 29/30/59/60/90） |
| 3569–3572 | 单帧收尾：`frame >= seqLastFrame + 2` 即 break（旧单帧额外跑 18 帧到 138；画面在 frame 120 已同步写出，像素无差别） |

### 1.2 `osgverse/applications/tidewater_demo/tunables.inc`

| 行 | 内容 |
|---|---|
| 45–54 | Breezy 默认：`wind=7.0`、`chop=0.90`（dir 25 / fetch 120 / swell 0.48 / whitecaps 0.50 本来已对）；注释注明 OceanFFT.js:90/91/102 |
| 61–71 | `waveAmp=1.00`（**port-only**；TW_WAVEAMP）；注释明确参考 `Wave height` 只看 `AppUI.js:125 → shore.amplitude`，不缩放 FFT |
| 102–111 | `cloudSunGain=1.00`、`cloudAmbientGain=1.00`（B7） |
| 234–287 | `DbgView` 表 + `findDbgView`：28 个参考机位原值（与 `reference/src/core/DebugViews.js` 逐项核对） |
| 315 | `TW_WAVEAMP → g_v.waveAmp` |
| 386–397 | `TW_DBGVIEW` 在 `readEnv` 里 seed `timeOfDay` 并冻结时钟；之后 `TW_TOD` 覆盖（显式优先） |
| 441–492 | `SeaPreset` 表 + `presetMatch()`（从值推导，容差=半个最小步长）+ `presetSea()`；`g_presetSel` 删除 |
| 510–513 | `#include "panel.inc"` 移入 `#ifdef _WIN32`（面板 include 现在在 preset 定义之后，供 `presetMatch` 使用） |
| 622–627 | 面板 Shore>Surf 新增 “Wave amplitude” 行（0.25..3.0，默认 1.00，标注 port-only A/B） |
| 1060–1062 | `apply()`：删除 `u_waveAmp->set(...)`；`u_shoreAmp` 仍只吃 `waveHeight`（参考语义不变） |

### 1.3 `osgverse/applications/tidewater_demo/panel.inc`

| 行 | 内容 |
|---|---|
| 88–92 附近 | 删除 `g_presetSel` 硬编码选中态 |
| 799–805 | K_CHIPS 选中态改为 `presetMatch() == k`（从当前值推导） |

### 1.4 `osgverse/applications/tidewater_demo/post_process.inc`

| 行 | 内容 |
|---|---|
| 431 | `(void)sunDir;`（参数保留，post 改读 live uniform） |
| 464–473 | scene copy 绑定从 21/22 改到 **27/28**（注释写明 21/22 是云图/天气图） |
| 527–534 | post 的 `sunDir` 改为共享 `g_sunDir.get()`（原来用启动常量 16.2 h 快照） |

---

## 2. B1 确定性：改动 + 取证

### 2.1 做了什么

- 单帧 `--shot`（无 `TW_SEQ`）：`dt=1/60`（`TW_SEQ_DT` 覆盖）、warmup=120、capture=120（`TW_SEQ_START` 覆盖）、shader 时钟 `T0=0.26`（`TW_T0` 覆盖）；`advance=false`；`simTime` 仍按固定 dt 累积但不再喂 shader（仅日志）。CPU 仿真（`twShoreSimStep`/`twSpray::step`/`twWhale::step`/`twBoat::step`/`twFishUpdate`/`twGulls`/`twShorebirds`/`twCrabs`/`twCanopy`）全部吃同一固定 dt；`twBreakers::step(time)` / `twGulls::step(time)` 吃固定 `T0`。
- `TW_SEQ`：行为保持——`seqCount>1` 时 `T0` 默认取 `simTime`（`frame*dt`），固定 dt，`advance=false`；设了 `TW_T0` 则冻结 shader 时间（旧行为）。`TW_SEQ` 未加 `--shot` 仍走原路径。
- 交互模式：仅当 `--shot` 或 `TW_SEQ>1` 时改固定 dt；否则仍墙钟 dt。`T`/`+/-`/`0`/`H` 照常。

### 2.2 墙钟审计（为什么现在不会再有隐藏时间源）

- 全 demo 源码里 `GetTickCount/timeGetTime/chrono/std::time/clock/QueryPerformance` 仅剩：`tunables.inc` 面板重绘节流（仅隐藏面板 repaint，不影响画面）、`water_query.inc` 的计时 probe（仅日志）、`tidewater_main.cpp` 的 loop/startup/profiling timer。
- 曝光：`twUpdateExposure` 的递推用固定 `frameDt`；读回节流是 **帧号** `(g_snapFrameNow & 7)`（`post_process.inc:370`），不是墙钟；`TW_ADAPT=2`（shot.ps1 默认）或默认单帧 `adaptShot` 都冻结 1.0；TW_SEQ 下 mode 1 也按固定 dt 递推。
- RNG：spray 的 `g_frameSeed` 每步递增、boat `g_rand`、whale `mulberry32`、gulls/crabs xorshift、fish/reef/canopy 等均固定 seed；`twSpray::integrate` 的 gust 用传入 `time`（固定 T0）。
- `twShoreSim` 是 GPU ping-pong + `twSimDt` uniform，帧号/ping-pong 固定；`updateFftOcean` 的 `dt` 来自 `time`（T0 固定 → 首帧后 dt=0；TW_SEQ 固定 dt）。
- 无其它墙钟源；`g_fps/g_cpuMs` 只进面板/日志。

### 2.3 取证

构建：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# BUILD OK  exe=2748416  2026/12/14 19:01:00  …\osgVerse_Tidewater.exe
```

**同一命令两次运行（`tools/shot.ps1`，T0=0.26、TW_ADAPT=2、-View beach、960×540）**
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/det-beach-c -Res 960x540 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/det-beach-d -Res 960x540 -View beach
Get-FileHash tmp/m0/det-beach-c.bmp_0.bmp,tmp/m0/det-beach-d.bmp_0.bmp -Algorithm SHA256
```
```
6FA357B806060DC0A958C4F5DD837FC2E901F0D0643D9CFF3843E1C61DF15630  det-beach-c.bmp_0.bmp
6FA357B806060DC0A958C4F5DD837FC2E901F0D0643D9CFF3843E1C61DF15630  det-beach-d.bmp_0.bmp
```
- 18:57:53 的旧 exe 上跑出的 `det-beach-a.bmp_0.bmp` 也是同一 hash：**跨两次构建逐像素一致**。
- 日志（`tmp/m0/det-beach-c.log`）：
  ```
  [Tidewater] TW_DBGVIEW beach eye = -15 -58 3 target = -15 81.5522 -8.18806 yaw = 3.14159 pitch = -0.08 timeOfDay = 16.2
  [Tidewater] shot: fixed dt = 0.0166667 s, T0 = 0.26 s, capture frame = 120, warmup frames = 120, sequence = 1 x every 60
  [Tidewater] snapshot schedule: 1 frames -> …\det-beach-c.bmp_<i>.bmp
  [Tidewater] shot: warm-up complete; rendering capture frame 120 at shader time 0.26 s (simTime 2.01667, fixed dt 0.0166667)
  ```

**不带 `TW_T0` 的默认 T0 路径（直接跑 exe）**
```powershell
# 清空 TW_T0/TW_SEQ，TW_ADAPT=2、TW_DBGVIEW=beach、TW_RES=960x540，--shot tmp/m0/det-defaultT0-{a,b}.bmp
```
- 两次 hash 均 `6FA357B8…F15630`（与显式 `TW_T0=0.26` 完全同一张图）；日志 `T0 = 0.26 s`。→ 单帧默认 T0=0.26 生效且确定。

**TW_SEQ 运动序列（未设 TW_T0；`TW_SEQ=3;TW_SEQ_EVERY=30;TW_SEQ_START=120`，beach 960×540）**
```
det-seq2-a/b 第 0/1/2 帧：
5EEDDAA310839B53533D2F1785FC6E483DDC04E872566AD2DC1459BBB4C5EF0B
CB09978D60915B2B28389C7A7765D85223AF6369B720A0CEAA47DEC15D1EFC44
C9414F3EDF61761A579D844877030DE176C4F82D5B76F47D4ED82E98406ACDD4
```
- 两次运行的 3 帧逐帧 hash 相同；三帧互不相同（有运动）。
- 日志：`shot: fixed dt = 0.0166667 s, T0 = simTime (frame * dt), capture frame = 180, warmup frames = 120, sequence = 3 x every 30`；`warm-up complete; rendering capture frame 120 at shader time 2.01667 s (simTime 2.01667, fixed dt 0.0166667)`。

**关于 `tmp/m0/determinism.txt`（lead 问）**：已与 m0-harness 核对，该文件是**参考侧重复抓取**记录（`tmp/refstills/ref-beach.bgra` vs `tmp/m0/probe1-beach.bgra` 两次参考抓取，`SSIM=1.0000`），**不是**移植输出、也不是“参考 vs 移植”的对比；它不构成 port 确定性的证据。port 侧确定性以本报告上面两次**移植**独立运行的 SHA256 为准（beach 960×540 三次运行同 hash `6FA357B8…F15630`；TW_SEQ 两次运行逐帧同 hash）。harness 已在 `determinism.txt` 注明“Port-side determinism … verified separately by m0-baseline (tmp/m0/baseline.md)”。

**已知边界**：hash 绑定“同 exe + 同 assets + 同 GPU/驱动”；换 exe（任何 agent 重新构建）、换资产或换机器后需重拍。`tools/shot.ps1` 固定写 `TW_T0=0.26`，所以 **TW_SEQ 运动序列请直接跑 exe（不设 TW_T0）**；若要走 shot.ps1，需要 lead 给 shot.ps1 加 `-NoT0`（`-T0 ""` 在 PowerShell 5.1 会变成“缺参数”，实测不可用）。

---

## 3. B7 五个 S 级 bug

### 3.1 云反射纹理单元冲突（21/22 → scene copy 改 27/28）

**根因**：`applyCommonUniforms` 对每个材质绑 `twCloudMap=21`（`textures.inc:115`）、`twCloudWeather=22`（`:116`）；`ocean.frag:433` 的 `twCloudReflection()` 在 shaderlib 里采样 `twCloudWeather`。旧 `tidewater_main.cpp:1153-1154` 把 `sceneCopyColor/Depth` 也声明在 21/22，`post_process.inc:466-467` 又把 scene copy 纹理绑到 21/22 → 水面云反射把“不透明场景颜色/深度”当天气图/云图采样。

**最终单元分配（ocean StateSet）**：

| 单元 | 用途 | 备注 |
|---|---|---|
| 0 | `HeightMap`（海床） | ocean |
| 1 | `WaveTex`（FFT 位移/泡沫，2D array） | ocean |
| 2/3/4 | `shadowMap0/1/2` | `applyShadowUniforms` |
| 17 | `twCloudShape`（3D base shape） | 共用 |
| 21 | `twCloudMap`（2D fallback，仅 sky.frag 读） | 共用，ocean 不采样但保留绑定 |
| 22 | `twCloudWeather`（3D 云 march 的天气场，**水面反射用**） | 共用 |
| 23 | `shoreField` | ocean（与 prop atlas 的 23 只在不同 pass 冲突，互不影响） |
| 24 | `WaveDeriv`（法线/坡度/位移梯度） | ocean |
| 25 | `foamTex` | ocean |
| 26 | `twSkyViewLUT` | 共用（atmosphere.inc `TEX_UNIT`） |
| **27** | **`sceneCopyColor`** | ocean（新） |
| **28** | **`sceneCopyDepth`** | ocean（新） |
| 30 | `shoreState`（shore sim 状态） | ocean/terrain |

27/28 在 ocean StateSet 上原先空闲：spray 的 27–29、shore_sim 的 28–30、boat 的 26/27、breakers 的 25/31 都是各自 StateSet，不叠加到 ocean。`water_query` 的 probe 只复制 ocean 的 0/1/23 三张纹理，不受影响。

**验证 A/B**（`-View sunGlitter`，960×540，`TW_WATER_DEBUG=12` 输出 `reflDbg` 反射项）：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/refl-cc049 -Res 960x540 -View sunGlitter -ExtraEnv "TW_WATER_DEBUG=12"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/refl-cc0   -Res 960x540 -View sunGlitter -ExtraEnv "TW_WATER_DEBUG=12;TW_CC=0"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/refl-nocopy-cc049 -Res 960x540 -View sunGlitter -ExtraEnv "TW_WATER_DEBUG=12;TW_NOSCENECOPY=1"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/refl-nocopy-cc0   -Res 960x540 -View sunGlitter -ExtraEnv "TW_WATER_DEBUG=12;TW_NOSCENECOPY=1;TW_CC=0"
node tmp/m0/abdiff.mjs tmp/m0/refl-cc049.bmp_0.bmp tmp/m0/refl-cc0.bmp_0.bmp --bands
node tmp/m0/abdiff.mjs tmp/m0/refl-nocopy-cc049.bmp_0.bmp tmp/m0/refl-nocopy-cc0.bmp_0.bmp --bands
```
- 反射项随云变化：`CC .49` vs `CC 0`：full RMSE **26.86**（meanRGB 125.80/146.50/167.05 → 115.95/139.32/163.47）；**mid（水面为主）RMSE 17.43、56.0% 像素变化**；bot38 RMSE 33.54、41.3% 变化。（top38 是天空像素本身随 CC 变，不作为反射证据。）
- **不再读 scene copy**：scene copy ON 与 OFF 的反射输出 **hash 逐字节相同**：
  - CC=.49：`56E59936AAC04E563CB0618EB76596B2FDD1A0EB7FE231C299FBEE697F8F15FE` = `refl-cc049` = `refl-nocopy-cc049`
  - CC=0：`9C71C84CF771117B1954F0911FCDC01166488D315B37A29702A5FE8D1C81FD9E` = `refl-cc0` = `refl-nocopy-cc0`
  - 若仍是旧 bug（21/22 被 scene copy 覆盖）：ON 时 22=深度的伪影、OFF 时 22=真实天气图，两者不可能相同。现在 ON/OFF 完全相同且仍随 `TW_CC` 变化 → 云反射只走 22 的真实天气场。（sunGlitter 这个俯视机位没有 SSR 命中，所以 scene copy 的有无只影响旧错误路径，正好做隔离。）

### 3.2 `waveAmp`（按 lead 2026-12-14 review 修正语义）

**参考语义确认**：`reference/src/ui/AppUI.js:125` 的 “Wave height” 只写 `shore.amplitude.value`（Breezy=0.34），**不参与 FFT**；开放海面由 `OceanFFT.js:90-102` 的 wind/fetch/chop/swell 决定。原 `waveHeight→u_shoreAmp`/breakers 路径一直生效，“浪高滑杆无效”对参考语义是审计误判。

**最终做法**：
- 保留参考语义：`waveHeight` 只驱动 `twShoreAmplitude`（ocean shader 的 `twShoreEvaluate`）与 `breakers.inc` 的 `waveAmp`；**不缩放 FFT**。
- 删除死 `waveAmp` uniform（`ocean.vert/ocean.frag` 从未声明/采样它）与 `g_waveAmpBase`。
- 新增 **port-only** `TW_WAVEAMP`（面板 Shore>Surf “Wave amplitude”，默认 1.00，范围 0.25–3.0；代码/面板注释都标明不是参考控件），作为隔离的 FFT 振幅 A/B。
- 实现：把幅度因子折进 FFT 标定 gain。`fft_ocean.inc` 的 `buildSpectrum()` 每次重新生成 h0 后乘 `ocean.gain`；`twApplyWaveAmp()` 在 `g_v.waveAmp` 变化时设 `g_ocean.gain = g_oceanCalibGain * waveAmp` 并 `buildSpectrum()`（同一 `mt19937(1337)` 相位），随后 `updateFftOcean()` 用新 h0 生成 `dz/dx/dy`、`derivTexture`（坡度/位移梯度）、Jacobian/白浪、以及 `cascades` CPU 数组（`water_query`/船/浮体读同一份）→ **位移、法线、泡沫、CPU 查询同源线性缩放**，比“只在顶点乘 uniform”更一致。
- `TW_WAVEAMP=1.0`（默认）**不触发重建**，h0 与基线逐位相同；实测 hash 相同（见下）。没有改 `fft_ocean.inc`（write scope 之外）。

**验证 A/B**（`-View sunGlitter`，960×540，T0=0.26）：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/wave-default -Res 960x540 -View sunGlitter
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/wave-050 -Res 960x540 -View sunGlitter -ExtraEnv "TW_WAVEAMP=0.5"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/wave-150 -Res 960x540 -View sunGlitter -ExtraEnv "TW_WAVEAMP=1.5"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/slope-{default,050,150} -Res 960x540 -View sunGlitter -ExtraEnv "TW_WATER_DEBUG=1[;TW_WAVEAMP=…]"
node tmp/m0/abdiff.mjs tmp/m0/wave-default.bmp_0.bmp tmp/m0/wave-050.bmp_0.bmp --bands
node tmp/m0/abdiff.mjs tmp/m0/wave-default.bmp_0.bmp tmp/m0/wave-150.bmp_0.bmp --bands
```
日志：
```
wave-050.log: FFT wave amplitude = 0.5 (TW_WAVEAMP 0.5, effective gain 13013.9)
wave-150.log: FFT wave amplitude = 1.5 (TW_WAVEAMP 1.5, effective gain 39041.8)
```
正常画面（`wave-default` vs 0.5 / 1.5）：
| 区域 | 0.5 vs default | 1.5 vs default |
|---|---|---|
| top38（天空） | RMSE 0.00（只动水） | RMSE 0.00 |
| mid | RMSE 17.59，44.8% 变化 | RMSE 20.79，47.3% 变化 |
| bot38 | RMSE **33.46**，**92.0%** 变化 | RMSE **37.77**，**92.7%** 变化 |

`TW_WATER_DEBUG=1`（R≈2·|slope|，法线/坡度通道）bot38 的 R 均值：
- default **105.63** → 0.5x **65.18** → 1.5x **134.65**；0.5 vs 1.5 bot38 RMSE **57.86**、99.5% 像素变化；mid 45.49 → 75.77。
→ 浪尖/坡度/画面明显随 `TW_WAVEAMP` 变化；默认 1.0 不变（`wave-default` vs `wave-default2`（显式 `TW_WAVEAMP=1.0`）diff RMSE=0.00，hash 同为 `D6484AF181454E1179F29FFAFE0C5A5EAF5316E6B52BC86E49181AA5F5364275`）。CPU 查询/船/浮体与渲染读同一份 `cascades`（`water_query.inc:98/107`），随 FFT 同步缩放；shore/breakers 仍由 `waveHeight` 驱动（参考语义，`TW_SHOREAMP` 不再影响 FFT）。

### 3.3 默认海况（Breezy）+ 预设 chip 推导

- `tunables.inc:45-54`：`wind 9.0→7.0`、`chop 0.92→0.90`（dir 25 / fetch 120 / swell 0.48 / whitecaps 0.50 保持）。
- 首次 FFT 真正使用这些值：`tidewater_main.cpp:2519-2527` 在 `initFftOcean` 前把 `g_v` 写入 `g_waveParams`（原 `fft_ocean.inc` 的 `WaveParams` 默认 swell=1.0，启动时并未取面板值）。
- **swell 字段映射**：参考 `s.swell` 就是 `fft.swell.scale`（`AppUI.js:spectrum()` 直接赋值；`OceanFFT.js:91` Breezy=0.48）。port `fft_ocean.inc` 里 `sys[1].scale = 0.50 * wp.swell`，所以 `twOnSpectrum()`（`main:974-990`）与启动 seed 都写 `g_waveParams.swell = g_v.swell * 2.0`，使面板 0.48 → `sys[1].scale = 0.48`（原来 0.48→0.24，且启动默认 1.0→0.5，面板与实际不一致）。启动 FFT 标定 gain 26027.9（旧 25715.7，来自 swell 0.5→0.48 的 4% 差）。**建议 M1 把 `fft_ocean.inc` 的 `sys[1].scale` 直接改成 `wp.swell` 并修 `WaveParams` 默认值，去掉 main 里的 ×2**（本次因 write scope 未动该文件）。
- chip 选中态：`presetMatch()`（`tunables.inc:460-476`，容差=半个滑块步长）从 `g_v` 的 7 个海况值推导；`panel.inc:804` 用它画高亮；`presetSea` 不再写 `g_presetSel`。
- `foamBias`（`main:3317-3318`）公式未改：Breezy 下 `0.5 + 0.16*0.5 + 0.01*clamp(7-7,-5,12) = 0.58`（旧 wind=9 是 0.60）；`foamDecay = 0.6-0.35*0.5 = 0.425`。

**验证**（`TW_PANELLIST=1` 输出 `tmp/m0/panellist.log`）：
```
Wind speed 7 m/s | Wind direction 25 | Fetch 120 km | Choppiness 0.9 | Ocean swell 0.48 | Whitecaps 0.5
Wave height 0.34 | Wave amplitude 1 | Wave period 9 | Advance time off | Time speed 0.05
Cloud sun gain 1 | Cloud ambient gain 1
```
chip 推导（`TW_PANELSHOT` 离屏面板图）：
- `tmp/m0/panel-breezy_tab0.png`（默认值）sha256 `AED52DB2…C683A833`：Breezy 高亮，数值 7.0/25/120/0.90/0.48/50%。
- 设 `TW_WHITECAPS=0.7` 后 `tmp/m0/panel-custom_tab0.png` sha256 `3F8EBBA0…AB7652F`：Whitecaps 70%，**四个预设 chip 均无高亮**（值不再匹配任何预设）。
- 修复前 `g_presetSel=1` 常亮，拖任何滑杆都不会变；现在由值决定。

### 3.4 T 键

- `TimeScaleHandler`（`main:206-220`）：`T` 翻转 `tw_tune::g_v.advance`；该字段正是面板 `toggle("Advance time", &g_v.advance)` 绑定（`tunables.inc:541`），下一帧 `apply()`（`main` 每帧）按 `advance && g_frameDt>0` 累加 `timeOfDay`（`tunables.inc:1038-1042`）；即参考 `App.js:480-498 toggleTime()` 的“暂停/恢复时间 + 同步面板开关”。动画时钟（`simTime` / shader `time`）按参考 `G.time` 语义继续走。
- 日志：`T key: time running/paused (Advance time = on/off, time speed = 0.05 h/s, time of day = 16.2 h)`。
- **验证（真实按键注入）**：`TW_TKEYTEST=1` 在 frame 30/60 通过 `gwPtr->getEventQueue()->keyPress('t')/keyRelease('t')` 排队，走 `TimeScaleHandler` 同一路径（不是直接写字段）：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/tkey -Res 960x540 -View beach -ExtraEnv "TW_TKEYTEST=1"
```
`tmp/m0/tkey.log`：
```
T key test frame 29: Advance time = off, time of day = 16.2 h
T key: time running (Advance time = on, time speed = 0.05 h/s, time of day = 16.2 h)
T key test frame 30: Advance time = on, time of day = 16.2 h
T key test frame 59: Advance time = on, time of day = 16.2242 h       ← 30 帧 × 0.05 h/s × 1/60 s = +0.025 h
T key: time paused (Advance time = off, time speed = 0.05 h/s, time of day = 16.225 h)
T key test frame 60: Advance time = off, time of day = 16.225 h
T key test frame 90: Advance time = off, time of day = 16.225 h      ← 暂停后不再走
```
（`TW_KEYS` 是 player.inc 的脚本输入状态，不走 viewer event，不能用来测 TimeScaleHandler；所以新增了 `TW_TKEYTEST`，它才是真实事件路径。）

### 3.5 云增益 1/1

- `tunables.inc:102-111`：`cloudSunGain 0.30→1.00`、`cloudAmbientGain 3.20→1.00`（`SkyProClouds.js:309`：`light = direct*energy*powder*baseShadow + ambient`，两项系数 1；`shaderlib.inc:516` 的环境项已自带 `0.70*1.99`）。
- 面板/`TW_PANELLIST` 实测 `Cloud sun gain 1`、`Cloud ambient gain 1`；`TW_CSUN`/`TW_CAMB` 仍可 A/B 覆盖。
- 影响：天空/云亮度与色偏改变（旧 0.30/3.20 是“太阳 -70%、环境 +220%”的本地调色）；这是 M1 重新标定前的参考起点。harness 的参考对比：旧增益/旧海况的 beach 27.90 → 现在 **27.54 / SSIM 0.5997**（pier 37.12 → **35.06 / SSIM 0.4472**）；该组对比的是 18:52 繁忙参考变体，对安静基线为 **beach 27.63 / pier 35.11**（差 0.66 = 参考噪声地板，见 §4.2）。方向正确但仍有 M1 的云/bloom/海面差距。

### 3.6 附带：post pass 的 `sunDir` 用 live uniform

- `post_process.inc:527-534`：原来 `ss->addUniform(new Uniform("sunDir", 初始常量 16.2h))` 只快照启动太阳方向，`TW_TOD`/`TW_DBGVIEW` 的 underwater/sunset 视图里 post 的 Snell 窗/光束用错太阳。改为共享 `g_sunDir`（`applySunPath()` 每帧写）。
- 验证：`-View underwater`（TOD 13.0）与 `-View sunset`（TOD 18.35）不再用 16.2 的太阳；图像见 `tmp/m0/views/underwater.png`（礁石/鱼/水体正常）。参考 `ref-sunset` 本身也是近黑夜色（M2 N1 范围），port 的 sunset 近黑与参考一致，不是本次回归。

---

## 4. B8 `TW_DBGVIEW`（28 机位）

### 4.1 映射与优先级

- 表：`tunables.inc:251-280`，28 项与 `reference/src/core/DebugViews.js` 逐项抄录（p/yaw/pitch/time；lookSun 3 项带偏移）。
- 机位：`P_local = (-x_ref, z_ref, y_ref)`；`yaw/pitch` 两坐标系数值相同；本地前向 `(sin(yaw)cos(pitch), -cos(yaw)cos(pitch), sin(pitch))`；`target = eye + fwd*140`。
- `time` → `timeOfDay` 在 `readEnv` 设置并冻结（`TW_DBGVIEW` 块在 `TW_TOD` 之前，**TW_TOD 显式覆盖**）。
- lookSun：`sunFlare/swashFilm/swashFilmE` 在相机建立时调用 `tw_tune::applySunPath()` 取当前 TOD 的太阳方向（本地坐标），`yaw = atan2(d.x, -d.y) + lookYaw`、`pitch = asin(d.z) + lookPitch`（对应 `Bench.js:298-305`）。
- lookSun 的偏移单位：参考 `lookSun` 是弧度偏移；本地 yaw/pitch 数值一致，直接相加。
- 优先级（实测）：
  1. `TW_DBGVIEW` 覆盖 hero / `TW_SHOT` / `TW_CAM`；
  2. `TW_EYE`、`TW_VIEW`（轨道）在其后应用，**显式覆盖 TW_DBGVIEW**；
  3. `TW_TOD` 覆盖视图的 `time`。
- `TW_DBGVIEW` 加入 `cameraOverride`（`main:3133`），所以不会启动 walker 覆盖机位。
- 未知名字：`TW_DBGVIEW: unknown view '…' (expected one of 28 reference views); keeping the authored camera` + 保持 hero 静态相机（实测 `prio-bad.log`）。

### 4.2 验证

**28/28 全部可拍**（`tools/shot.ps1 -Res 640x400 -View <name> -NoPng`，`tmp/m0/views/<name>.log`）：
```
beach/surf/surfSide/swash/sunGlitter/deepBlue/aerial/shallowSeabed/underwater/waterline/sunset/sunsetWest/
pier/village/pierShallows/pierShallowsE/sunFlare/swashFilm/swashFilmE/swashAbove/palms/tHeadW/tLowSun/
tValley/tSummit/tStacks/tCove/tMorning   → 28 / 28 OK
```
每个日志都有 `TW_DBGVIEW <name> eye = … target = … yaw = … pitch = … timeOfDay = …`。lookSun 三个：
```
sunFlare   eye = -15 -58 3    target = -65.7614 -17.4733 127.02    yaw = -2.24455 pitch = 1.08833  timeOfDay = 11   (lookSun)
swashFilm  eye = -10 -44 1.7  target = 101.371 -91.1981 -68.7901   yaw = 1.16995  pitch = -0.527645 timeOfDay = 16.2 (lookSun)
swashFilmE eye = -30 -39 1.7  target = 87.294 -88.7082 -56.3621     yaw = 1.16995  pitch = -0.427645 timeOfDay = 16.2 (lookSun)
```
`tmp/m0/views/sunFlare.png`：太阳在画面内（带已知 16-ghost bloom 方点，M1 S1），偏移后不在正中心；`swashFilm.png` 朝下看湿沙/水膜反光（与参考 lookSun 描述一致）。

**beach / pier 与参考同机位（2560×1267，最终 exe）**：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/view-beach-2560b -Res 2560x1267 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/view-pier-2560b -Res 2560x1267 -View pier
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/view-beach-2560b.bmp_0.bmp --out tmp/m0/cmp-beach-2560.png --json-out tmp/m0/cmp-beach-2560.json
node tools/ref_capture/compare.mjs --view pier  --ref tmp/refstills/ref-pier.bgra  --port tmp/m0/view-pier-2560b.bmp_0.bmp  --out tmp/m0/cmp-pier-2560.png  --json-out tmp/m0/cmp-pier-2560.json
```
- 相机日志 vs `tmp/parity/port-*.log`（旧审计同机位）：
  - beach：`eye -15 -58 3 target -15 81.5522 -8.18806` ↔ 旧 `-15 81.55 -8.19`（一致）
  - pier：`eye -75 -10 4 target -138.241 114.118 -9.97668` ↔ 旧 `-138.24 114.12 -9.98`（一致）；TOD 15.5
- compare 结果：
  - `beach`: `delta=(-4.19,-5.71,-5.71) RMSE=27.54 MAE=19.71 SSIM=0.5997 histL1=0.1987`
  - `pier`: `delta=(10.00,-11.72,-8.68) RMSE=35.06 MAE=27.10 SSIM=0.4472 histL1=0.2162`
  - 并排图：`tmp/m0/cmp-beach-2560.png`、`tmp/m0/cmp-pier-2560.png`（左参考、右移植；构图/栈桥/山体/地平线/船位对齐，海面色/沙面/云/bloom 差异属 M1）。
  - **参考基线噪声说明（m0-harness 19:10 澄清）**：上表对比的是 18:52 繁忙时段抓的参考变体（GPU 繁忙时默认云路径整帧均匀暗 ~0.42/255）。harness 已用 19:07 安静环境重抓（= 17:51 旧图，beach hash `7B6F6AE8…`）作为最终基线并重生成 `refshots/`；**相对安静基线，最终数值为 beach RMSE 27.63 / SSIM 0.5997（delta -4.60,-6.13,-6.15）、pier 35.11 / SSIM 0.4471（delta +9.48,-12.19,-9.12）**；两组差 0.66 即参考侧噪声地板（`determinism.txt`：ref-vs-ref 繁忙变体 RMSE 0.66 / SSIM 0.9982，oldClouds 不受影响）。我的 `cmp-*-2560.png` 与 harness 的 `cmp-*.png` 只差这 0.66，不影响结论；后续回归建议以安静基线（27.63 / 35.11）为准。
  - 与 harness 的数值对齐：同一 19:01 exe 下，我对繁忙变体基线得 27.54 / 35.06，harness 对安静基线得 27.63 / 35.11；差 0.66 属参考噪声。
- 18:57:53 与 19:01:00 两版 exe 的 2560 输出 hash 相同：beach `67ACD86D…F31B9E`，pier `F3C3310B…45DF7B`（两版仅差 TW_SEQ 日志花括号，像素无变化）。
- 优先级实测：`prio-tod.log`（`-View pier -Tod 16.2` → `timeOfDay = 16.2`）；`prio-eye.log`（`-View pier -Eye …` → `TW_EYE eye = -15 -58 3 …`，机位被 TW_EYE 覆盖）；`prio-bad.log`（未知 view → warn + hero）。

**仍需注意**：`boatFish`/`boatHelm` 是参考 Bench 的船载姿态，不在 `DebugViews` 28 项里；本次未映射（harness 报告 3.4 已注明 port 缺口）。

---

## 5. 证据文件清单（均在 `tmp/m0/`）

| 文件 | 内容 |
|---|---|
| `baseline.md` | 本报告 |
| `det-beach-a/c/d.bmp_0.bmp` + `.log` | 两次/三次同命令 beach 960×540，hash 相同（a 为 18:57 exe，c/d 为 19:01 exe） |
| `det-defaultT0-a/b.*` | 不设 `TW_T0` 的默认 T0 路径；hash 与显式 0.26 相同 |
| `det-seq2-a/b.bmp_*` + `.log` | TW_SEQ=3 两次运行逐帧 hash 相同、帧间不同；`T0 = simTime` 日志 |
| `view-beach-2560{,b}` / `view-pier-2560{,b}` + `cmp-*-2560.{png,json}` | TW_DBGVIEW 2560×1267 与参考对比（两版 exe 同 hash） |
| `views/<28 名>.log` | 28 机位全量验证；`views/sunFlare.png` / `swashFilm.png` / `underwater.png` / `sunset.png` |
| `wave-default*.bmp_0.bmp`、`wave-050/150.*`、`slope-*.*` | waveAmp A/B（画面 + `TW_WATER_DEBUG=1` 坡度） |
| `refl-cc049/cc0/nocopy-*` | 云反射 A/B（`TW_WATER_DEBUG=12`）+ scene copy ON/OFF hash 相同 |
| `tkey.*` | T 键真实事件注入日志 |
| `panellist.log`、`panel-breezy_tab0.png`、`panel-custom_tab0.png` | 面板默认值（Breezy / 增益 1/1 / Wave amplitude）；chip 由值推导 |
| `prio-{tod,eye,bad}.*` | TW_DBGVIEW 与 TW_TOD/TW_EYE 优先级、未知名字回退 |
| `abdiff.mjs` | BMP 对比小工具（mean/RMSE/变化像素%/分带） |
| `harness.md`、`tools/ref_capture/*`、`refshots/` | m0-harness 的参考对拍套件（非本包产出，引用） |
| `determinism.txt` | m0-harness 的**参考侧**重复抓取记录（ref vs ref，SSIM=1.0）；文件内已注明 port 侧确定性见本报告 |

---

## 6. 未完成 / 风险 / 交接

1. **`waveAmp` 不再是 uniform**：如果后续有人 grep `waveAmp` 期望 shader uniform，请读 `twWaveAmpNow`/`twApplyWaveAmp`（`main:967-1013`）。若 M1 想改回 shader 侧，需要同时缩 `ocean.vert`（位移）与 `ocean.frag`（`WaveDeriv` 坡度、Jacobian/foam）并让 `water_query.inc` 的 CPU 数组同步——建议保持现在的 gain 方案直到 FFT 结构重做。
2. **`fft_ocean.inc` 的 swell 语义仍是 ×2 映射**：本包为守 write scope 只在 `main` 里 `g_waveParams.swell = g_v.swell * 2.0`；M1 建议把 `sys[1].scale` 改成 `wp.swell`、`WaveParams.swell` 默认 0.48，并删除 main 的 ×2 与启动 seed 里的重复映射（否则以后改 `fft_ocean.inc` 容易双乘）。
3. **默认海况的 `TW_*` 环境变量不全**：目前只有 `TW_SHOREAMP/TW_SHOREPERIOD/TW_WHITECAPS/TW_WAVEAMP` 等；`TW_WIND/TW_WINDDIR/TW_FETCH/TW_CHOP/TW_SWELL` 仍无（改海况需通过面板或 `TW_PANELACT`）。`TW_CHOP=…` 实测无效（不在 `readEnv`）。M1 可一并补上（本包未加，避免再动 exe 与 harness 的基线绑定）。
4. **`u_chop` 仍是死 uniform**（`apply` 每帧写、`ocean.frag` 没声明）；实际 chop 由 `g_ocean.choppiness` 在 `updateFftOcean` 里生效。属既有遗留，未清理。
5. **云增益 1/1 会改变天空/云色**：这是 M1 重新标定的正确起点，不要拿旧 0.30/3.20 的调色当基线。当前 beach/pier 仍有明显云/bloom/海面/沙面差距（见 compare 分带与 `harness.md`），属 M1（S1/S2/O1/O2/T1…）。
6. **lookSun 的精度**：按 `Bench.js` 用当前 TOD 太阳方向定 yaw/pitch 再加离线偏移；参考是“sky 更新后”再 aim。port 第一帧 `apply()` 才更新 sun uniform，但相机在 setup 时已用相同公式算出太阳方向，与参考数值一致（见 §4.2 日志）；GPU 上 sun 屏幕位置仍受 cloud/fov 等影响，未做像素级断言。
7. **确定性的边界**：同 exe + 同 assets + 同 GPU 逐像素一致；换 exe/资产/驱动不保证。`--shot` 默认 `T0=0.26` 是本次新增的默认行为（以前直接跑 `--shot` 是墙钟时间）；需要“旧式墙钟单帧”的脚本必须显式改写（目前无此需求）。
8. **`shot.ps1` 固定 `TW_T0=0.26`**：TW_SEQ 运动序列需直接跑 exe（步骤见 §2.3）或给 shot.ps1 加 `-NoT0`；`-T0 ""` 在 PS5.1 不可用。shot.ps1/build.ps1 本包未改。
9. **`tmp/m0/determinism.txt`**：`view=ref-beach, SSIM=1.0000` 只能是两次移植输出互比（参考 vs port 当前 SSIM 0.5997）；已请 harness 注明输入。以本报告 §2.3 的两次移植 SHA256 为准。
10. **未改 M1 大项**：bloom 太阳方点（sunFlare 图里仍可见 16-ghost）、云 trace、泡沫白片（beach 图右侧白团）、沙面/植被/村落材质、夜景等均留 M1/M2；`ocean.frag`/`post.frag`/`shaderlib.inc`/`ocean.vert`/`fft_ocean.inc` 未改。
