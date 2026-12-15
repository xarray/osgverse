# M2 / N6 音频：事件音、脚步/水花/引擎/鲸歌、水下低通、环境层（Win32 软件混音扩展）执行报告

日期：2026-12-14 22:17–23:07 ｜ 执行：m2-audio（task-22）｜ 状态：**已交付可验收版**；build 绿（`osgVerse_Tidewater.exe` = 22:59:09；23:05:51 重建已含 m2-player 的 `boat_controller.inc` 跳海 splash hook，`t1_walk` 复跑通过）；未 commit。
写入范围：`osgverse/applications/tidewater_demo/audio.inc`（重写扩展，574→~1600 行）、新建 `tools/assets/convert_audio_events.mjs`、`osgverse/applications/tidewater_demo/tidewater_main.cpp` 的音频触发段（新增 `TwAudioTriggers` / `twAudioFrame()`，仅改 `tw_audio::update` 调用点 + 触发调用；`tw_audio::init/shutdown`/M 键未动）。未改 `player.inc`/`boat.inc`/`whale.inc`/`fish.*`/`panel.inc`/`tunables.inc`/`shell`/`shaderlib`/`sky`/`terrain` 等。
测试脚本与全部 CSV/日志在 `tmp/m2/audio/`（`run.ps1`、`summarize.mjs`、`t*.csv`、`t*.log`），报告即本文件。

---

## 1. 结论速览

| 验收项 | 结果 | 证据（tmp/m2/audio/） |
|---|---|---|
| 事件 WAV 转换（可重复） | ✅ 43/43 ogg → mono s16 22.05 kHz，**28.92 MiB**（687.6 s）；`--check` 43/43 OK；重跑 0 转换/43 up-to-date；`+bitexact` + 源/输出 sha256 记入 manifest | `node tools/assets/convert_audio_events.mjs --check`；`assets/audio/events/manifest.json`；`events/README.md` |
| 3 层环境不回退 | ✅ 每轮均 `audio: 3/3 layers started (surf, wind, gulls)`；默认 `bed=0.83/0.30/0.15`（fade 2.5 s 后与 M0 相同） | 所有 `t*.log`，如 `t1_walk.log` |
| 事件 bank / voice 池 | ✅ `event bank: 35/35 events loaded, 23.51 MB WAV`；`voice pool 16, events loaded 35/35 (9 loop channels, 16 one-shot voices)` | `t1_walk.log` |
| 脚步（分表面） | ✅ walker 在木栈道/沙滩上自动触发：`step_wood`×7 → `step_sand`（player.inc 调 `footstep()`，落点表面由 player 的 `surfaceType` 判定）；强制 `step_sand@f30` 也验证 | `t1_walk.csv`（footstep 行）、`t1_walk_player.csv`（`surface=`） |
| 入水/游泳/出水/下潜 | ✅ 走→涉水→`splash@f280`→`swim@297/330/362/395`→`submerge@f397`→`uw_swim@438/486`→`emerge@f572`；`underwater on/off` 状态边沿同步；`reef` 0.35→1.00→0.35 | `t10_water.csv` / `t10_water_player.csv` |
| 船引擎/水声/拍浪 | ✅ `boat_engine on`（gain 0.06→0.53，rate 0.78→~1.55）、`boat_rush on@f98`（0.00→0.37）、`boat_lap on@f0→off@f189`、`hull_slap@f146`；`TW_BOAT_PATH=sea`+`TW_BOATCAM` 下距离 14.7 m | `t4_boat.csv`、`t4_boat.log`、`t4_boat_boat.csv` |
| 鲸歌（距离+水下） | ✅ 水下 17 m 巡游：`whale_song` 自动 0.55（`t5c`，state 0，depth 2.7）；水上 27 m 浮头：0.0106（浮头 0.12×水上 0.16）；强制 `whale_song@40` → 0.55（`t2`/`t5`） | `t5c_whale_under.csv`、`t5b_whale_near.csv`、`t2_under.csv` |
| 鲸鱼一次性事件 | ✅ 状态触发：`whale_blow@f0`（`TW_WHALE_SKIP=24`，b.blow 上升沿，gain 0.8）；强制 `whale_blow@60` | `t5b_whale_near.csv`、`t1_walk.csv` |
| 近岸浪 crash/wash/backwash | ✅ 自动连锁：`surf_crash@72 → surf_wash@172 → surf_backwash@292`；第二轮 crash@252；gull@180、tern@299、bird_forest@120 | `t1b_surf.csv` |
| 夜间蟋蟀 | ✅ `-Tod 21`：`night on`、`night=1`、`crickets=0.28`、`palms=0.04`、gulls 床 0.04、`dawn=0`、无 gull/tern 事件；白天对照 `night=0, crickets=0` | `t3_night.csv`、`t1b_surf.csv` |
| 水下低通/闷 | ✅ `-Shot under`：`underwater=on`、`depth=2.7`、`reef=0.34`、whale 0.55、surf 被 0.30 压低；混音器对 above 总线做 520→260 Hz 一阶 LP + 0.58→0.42 衰减（按 depth 逐 buffer 交叉淡化），under 总线不滤 | `t2_under.csv`、`t2_under.log`；代码 `audio.inc:555-557, 863-874` |
| voice 并发上限 | ✅ 20 个强制事件 @f30：`active` 峰值 16；4 次 overflow（step 类上限 3、misc 上限 4）；26 个强制事件：峰值 16，10 次 overflow（7×crash 类上限 + 池满偷最旧）；**无任何行 active>16** | `t6_overflow.csv`、`t6b_pool.csv` |
| `TW_NOAUDIO=1` | ✅ 不加载/不开设备：`disabled by TW_NOAUDIO (0/3 layers started, events not loaded)`；强制事件记 `suppressed;TW_NOAUDIO=1`；exit 0；shutdown `loaded=0` | `t7_noaudio.csv`、`t7_noaudio.log` |
| `TW_MASTER`/`TW_MUTE` API | ✅ `TW_MASTER=0.5;TW_MUTE=1` → tick `master=0.50 muted=1`，`bed=0.00/0.00/0.00`；事件仍启动但被 master 门控（muted 时 emaster=0） | `t8_master.csv` |
| 2560×1267 fps 不塌 | ✅ 同一 `TW_KEYS=w:0-300`：audio on **49.11 fps** / off **52.21 fps**（steady，帧 120+，差 ~6%，在噪声内；同场景 m2/life beach 基线 48.8）。另一次并发负载下 on 45.59 / off 30.60（受机器噪声影响，off 反而慢，说明读数受并发影响） | `t9_2560.log`、`t9_2560_off.log` |
| 鲸鱼/船在 main 可见性 | ✅ 只读访问 `twWhale::g_w.brain`、`twBoat::g_b`（+`twBoat::toLocal`）、`twPlayer::g_s`/`getViewer`；**未改任何 owner 文件**，未加 getter | main 触发段 |
| 未完成/外部风险 | ⚠️ 见 §8：`TW_EYE` 贴近鲸鱼的水下视角崩溃（`TW_NOAUDIO=1` 下同样崩 → 与音频无关，外部）；无真实声卡失败路径未实测；M 键本轮未重跑（代码未动） | §8 |

---

## 2. 改动清单（file:line，行号基于 22:59:09 工作树）

### 2.1 `tools/assets/convert_audio_events.mjs`（新建，~430 行，自包含可重复）
- 解析 `reference/src/audio/soundBank.js` 的 `BANK` 字面量（43 事件名/源文件/loop/lufs/slices）→ 逐个 ffmpeg 转码。
- 输出：`assets/audio/events/<name>.wav`，**mono PCM s16le 22.05 kHz**（点声源 + 位置混音只需 mono；44.1k stereo 会是 ~116 MB）；`-fflags +bitexact -flags:a +bitexact` 保证字节确定；`manifest.json`（源/输出 sha256、frames、duration、bytes、slices、lufs、loop）+ `README.md`。
- `--check`（只校验：格式/源漂移/输出 sha256/缺文件）、`--force`、增量跳过（源 hash + 格式一致则 0 转换）。
- 实测：`events converted: 43, total 43; 28.92 MiB on disk, 687.6 s`；`--check`: `events OK: 43/43 WAVs, 28.92 MiB on disk (5.14 MiB ogg source)`；再跑：`converted: 0, up to date: 43`。
- `assets/audio/events/` 被 `assets/.gitignore` 忽略（git status 不出现）；`assets/audio/events` 目录 45 文件 / 28.96 MiB（含 manifest+README）。

### 2.2 `osgverse/applications/tidewater_demo/audio.inc`（重写扩展；保留 M0 3 层结构/API）
| 位置 | 内容 |
|---|---|
| `:43` | `#define TW_AUDIO_EVENTS_API 1`（player.inc 用 `#ifdef` 包住 `footstep()` 调用；m2-player 已接） |
| `:68-69` | `kVoiceCount = 16` 一次性 voice + `kLoopCount = 10`（9 个在用 loop 通道 + 1 备用） |
| `:107-113` | 13 个分类 + `kCatLimit`（对齐 SoundScape.LIMITS：step 3、swim 2、splash 3、trans 2、hull 3、gull 2、crash 7、wash 5、back 5、bird 4、tern 2、whale 4、misc 4） |
| `:117-143` | 25 组 slice 表（逐条抄自 soundBank.js；step 6 类、splash、surf_*、gull/tern/bird_*、whale_blow、hull_slap…） |
| `:157-201` | `g_events[]` **35 事件**：name/file/base/loop/under/cat/slices（base 注释里带参考 MIX LUFS） |
| `:393` | `loadEventWav()`：mono s16 任意 8–48 kHz，原采样率载入不预重采样（混音器按 `rate/44100 × pitch` 分数步进 + 线性插值）→ 22.05k 源只占一半内存 |
| `:464-537` | CSV 日志：`logCounts()`（持锁计数，避免与 mixer 线程 data race）、`logRow()`、`logTick()`；`TW_AUDIOLOG` 表头 `frame,time,kind,name,voice,active,loops,gain,pan,rate,uw,night,master,muted,detail` |
| `:537-651` | `fillBuffer()`：3 beds + 16 voices + 10 loops → above/under 两总线；above 在 underwater 时过一阶 LP（fc=520−260·depth/12，衰减 0.58−0.16·depth/12，按 buffer 交叉淡化）；events/loops 乘 `g_master`/`g_muted`（每 buffer 生效）；4 ms attack / 15 ms release 包络；constant-power pan（中心=1）；loop 按 `step` 播放并回绕 |
| `:891` | `startOneShot()`：分类上限 → 偷同分类最旧；池满 → 偷全局最旧（overflow 行记被偷者）；随机 slice；±6% pitch（footstep）；steal 计数；OSG_NOTICE `audio: event <name> (voice N, active A/16, ...)` |
| `:1018/1054` | `playEventPan(name, gain, pan)` / `playEvent(name, gain)`：按名查表（别名 `ui`/`click`→`bail_click`，`engine_start`/`engine_stop`→`boat_engine`）；loop 事件→启动并 `forced=true`（直到 `stopEvent`，触发段不再覆盖） |
| `:1061` | `stopEvent(name)`：loop 关通道/解除 forced；one-shot 立即切掉该事件所有 voice |
| `:1087` | `setLoopGain(name, gain)`（+`setLoopRate`、`setReef`、`setPierLap`、`setAmbientLoop`） |
| `:1110` | `footstep(int surface)`：0 sand 1 wetsand 2 grass 3 wood 4 rock 5 water；随机 slice + ±6% pitch + ±3 dB gain + 轻微 pan；**0.11 s 去抖**（双调用安全） |
| `:1134/1147` | `setUnderwater(bool)` / `setNight(bool)`（状态变化写 CSV `state` 行 + 日志） |
| `:1160` | `setSurface(surf, wind, gulls)`：bed 环境乘子（wind 跟 `g_v.wind`，gulls 夜间压低） |
| `:1169/1184` | `setBoat(rpm, throttle, speed, proximity)` / `setBoatEngine(rpm, throttle, proximity=1)`：engine=f(prox,rpm) + rate 0.78+0.9·rpm；rush=smooth(0.4,9,speed)；lap=1−smooth(1.5,5,speed) |
| `:1192` | `setWhale(distance, underwater, cruising=true)`：100 m 内（70–100 fade）、浮头 0.12、水下 ×1 / 水上 ×0.16 |
| `:1208` | `setFrame(frame, simTime)`：把主循环帧号/仿真时钟写入 CSV |
| `:1220` | `init()`：读 `TW_NOAUDIO`/`TW_AUDIOLOG`/`TW_MASTER`/`TW_MUTE`；初始化 CRITICAL_SECTION；载入 3 beds + 35 events（缺文件只报前 4 个并给出 `convert_audio_events.mjs` 提示）；解析 9 个 loop 通道；日志 `event bank`、`voice pool 16, events loaded 35/35`、`3/3 layers started`；无设备时 `0/3 layers started (waveOut unavailable)` 且不崩 |
| `:1407` | `update(dt, listenerZ, underwater)`：保留 M0 3 层增益模型（+ wind/gull 乘子 + `setSurface`），写 `g_uwTarget/g_uwDepth`；每 15 帧写 CSV `tick`（bed/engine/rush/lap/whale/crickets/palms/dawn/reef/pier/depth） |
| `:1481` | `shutdown()`：停线程/关设备、释放 samples、输出 `event stats: N one-shot starts (M footsteps), K loop starts, S voices stolen`、写 shutdown CSV 行、关闭日志、删锁 |

### 2.3 `tidewater_main.cpp`（仅音频触发段；行号为当前工作树）
- `:2505-2557`：`TwAudioForced` / `TwAudioPending`（8 槽 surf 后续事件队列，避免下个 crash 覆盖待发的 backwash）/ `TwAudioTriggers` 状态 + `twAudioRand()` / `twAudioClamp()` / `twAudioPan()`。
- `:2559-2931`：`twAudioFrame(frame, time, dt, eye, level, walkerActive, cam)`：
  - `:2566` 解析 `TW_AUDIO_EVENT`（逗号分隔；默认第 i 个在 `30*(i+1)` 帧；`name@frame` 覆盖；loop 由 playEvent 置 forced）。
  - `:2590` listener 由 eye×view 矩阵算 right；`ground=islandHeight` → `onLand` / `shoreDist`（陆上 `(ground−level)*14`，水下 `(level−ground)*5`，clamp 0–200）；一次性日志 `audio: listener eye ... shoreDist ...`。
  - `:2608` 时段：`hour=g_v.timeOfDay`；`day`/`nightF`/`awake`/`chorus`/`lull`/`dusk`/`act`/`inland`/`hab`（对齐 SoundScape `_birdActivity` 与 `_mix` 的 night）。
  - `:2634` 水下判定：walker 在 `mode==1` 时仅 `floating==false` 且 eye < level−0.08 才算水下（**水面游泳不闷**）；步行/码头/船按 eye < level−0.06；非 walker（`-Shot under`/`TW_EYE`）按 eye 高度带滞回。结果同时传给 `setUnderwater()` 与 `update(..., prevUw)`（替换原来 `eye.z()<level`）。
  - `:2664` `setNight(nightF>0.5)`、`setSurface(1, wind/7, 0.35+0.65·day)`。
  - `:2671` 强制事件触发（先于自动触发；`TW_AUDIO_EVENT frame N -> name` 日志）。
  - `:2681` 玩家：`mode 0→1` → 慢速 `swim` / 快速 `splash`；`1→0` → `emerge`+软 splash；`uw` 边沿 → `submerge`/`emerge`（0.30/0.45 s 去重）；`stepDist` 回绕 → `swim`/`uw_swim`（按速度与时间轻微浮动）；`#ifndef TW_STEP_FROM_PLAYER` 的兜底步频（player 已 `#define TW_STEP_FROM_PLAYER 1`，当前编译为关闭）。
  - `:2759` 环境 loop：风 gust 状态（2–8 s 随机目标、τ=1.4 s）；`palms`=inland·wind·gust·day（水下 ×0.25）；`crickets`=night·(0.35+0.65·inland)；`birds_dawn`=chorus·inland（水下 0）；`reef`=uw?1:浅水近岸 0.35；`pier_lap` 距栈桥（ref x55→local −55，z −64..40）<14 m。
  - `:2786` 近岸浪：`presence=1−smooth(45,150,shoreDist)`；crash 周期 2.6–4.2 s + 0.012·shoreDist；队列 wash（+1.6–2.4 s、shoreDist<70）、backwash（+3.6–4.4 s、shoreDist<60）；`!uw` 才触发。
  - `:2829` gull/tern：`day>0.35 && !uw`；gull 6–19 s、tern 8–22 s，按 `nearShore=1−smooth(20,120,shoreDist)` 概率与增益。
  - `:2851` 林鸟：`rate=act·hab`；间隔 `(4+18r)/rate`；15–40% dove（随 lull 增加）；`!uw`。
  - `:2870` 鲸鱼：`twWhale::g_w.ready`；local `(-pos.x, pos.z, pos.y)`；`setWhale(d, uw, state==0)`；`d<100` 时按 `nearG` + pan 触发 `whale_blow`（blow 上升沿）、`big_splash`（breaches 增）、`big_splash`+`surf_crash`（splashes 增）、`emerge`（flukeUp 上升）、`big_splash`（flukeUp 回落）。
  - `:2903` 船：`bp = twBoat::toLocal(g_b.position)`（**g_b.position 是参考系**，直接用会偏 132 m——已修）；`prox=1−smooth(12,75,bd)`；`setBoat(rpm, throttle, speed, prox)`；`prox>0.15 && speed>1.2 && !uw` 时 0.3–2.5 s 随机 `hull_slap`；driven 边沿打 `audio: boat driven (engine on) ... dist ...`。
- `:4586` 调用：`twAudioFrame(frame, simTime, frameDt, eye, level, useWalker && !debugCam, viewer.getCamera())`；`:4590` `tw_audio::update(frameDt, eye.z()-level, g_twAudioTriggers.prevUw)`。
  - **注意**：触发时钟用 `simTime` 而不是 `time`：`--shot` 把 shader 时钟 `time` 冻结在 T0=0.26，用 `time` 会让 wash/backwash/鲸/船的时间表永远不到期（实测 t1b 只出 crash 不出 wash 后修正）；CSV `time` 列因此是仿真时钟。
- 未改：`tw_audio::init`（:3541 原样）、`tw_audio::shutdown`（:4806 原样）、`twAudioToggleMute`（:529）与 M 键（:227）、player/boat/whale/fish/panel 文件。

---

## 3. 事件表（35 项；`audio.inc:157-201`；base 为 gain=1 的线性增益；触发来源见 §4）

| 事件 | loop | base | 分类/上限 | slices | 触发 |
|---|---|---|---|---|---|
| step_sand / step_wetsand | – | 0.36 / 0.36 | step 3 | 5 / 5 | `footstep(0/1)` |
| step_grass / step_wood / step_rock | – | 0.42 / 0.42 / 0.38 | step 3 | 5 / 5 / 5 | `footstep(2/3/4)` |
| step_water | – | 0.36 | step 3 | 5 | `footstep(5)`（wade>0.12） |
| splash | – | 0.72 | splash 3 | 4 | 快步入水/强制 |
| big_splash | – | 0.90 | whale 4 | 2 | 鲸 breach/splash/fluke；强制 |
| fish_splash / plop / fish_flop | – | 0.36 / 0.32 / 0.30 | misc 4 | 5 / 2 / 4 | 事件 API（M3 钓鱼未接） |
| swim / uw_swim | – | 0.36 / 0.36 | swim 2 | 4 / 4 | 划水（水面/水下） |
| submerge / emerge | – | 0.52 / 0.56 | trans 2 | 2 / 1 | 水下/出水边沿；鲸 fluke 用 emerge |
| hull_slap | – | 0.60 | hull 3 | 5 | 船速>1.2 m/s 近船随机 |
| surf_crash / surf_wash / surf_backwash | – | 0.80 / 0.62 / 0.56 | crash 7 / wash 5 / back 5 | 7 / 6 / 6 | 近岸浪队列；强制 |
| gull / tern | – | 0.36 / 0.36 | gull 2 / tern 2 | 6 / 6 | 白天近岸随机 |
| bird_forest / bird_dove | – | 0.34 / 0.36 | bird 4 | 13 / 5 | 林中按时段随机 |
| whale_blow | – | 0.80 | whale 4 | 3 | 鲸 b.blow 上升沿（<100 m）；强制 |
| bail_click（别名 `ui`/`click`） | – | 0.50 | misc 4 | 4 | UI/测试 |
| coins | – | 0.50 | misc 4 | 1 | M3 未接 |
| boat_engine / boat_rush / boat_lap | **loop** | 0.55 / 0.42 / 0.22 | – | – | `setBoat` 每帧；强制 |
| whale_song | **loop** (under) | 0.55 | – | – | `setWhale` 每帧；强制 |
| crickets / palms / birds_dawn | **loop** | 0.30 / 0.26 / 0.26 | – | – | 夜间/林风/晨鸣 loop |
| under_reef (under) / pier_lap | **loop** | 0.34 / 0.22 | – | – | 水下 / 近栈桥 |

未进表（still converted）：`surf_far`/`wind`（由 M0 的 44.1k stereo beds 播放）、`reel_wind`/`reel_drag`/`line_strain`/`rod_swish`/`line_out`/`line_snap`（M3 钓鱼不做）→ 43−8=35。
参考 MIX 平衡说明：port 的 3 层床增益（0.78/0.30/0.15）远高于参考 −31 LUFS 的 surf 床，因此事件用**实用线性 base**（0.22–0.90，注释保留参考 MIX 值），并按参考相对关系排序（crash≈0.8/0.9 > splash 0.72 > 船引擎 0.55 > 脚步 0.36–0.42 > 林鸟/蟋蟀 0.26–0.36）。这是有意的 port 级校准，不是逐 LUFS 复刻。

---

## 4. 触发条件/状态机（main `twAudioFrame`，每帧一次）

- **脚步**：player.inc 在 walker 自己的步频处调用 `tw_audio::footstep(surface)`（`player.inc:489-499`，`surfaceType()` 0 sand/1 wetsand/2 grass/3 wood/4 rock/5 water；木=栈道/码头/碰撞体甲板，石=陡坡）；本轮 `player.inc` 已接（`#define TW_STEP_FROM_PLAYER 1`），main 的 `stepDist` 兜底编译关闭；`footstep()` 内置 0.11 s 去抖，即使双调用也不连响。
- **水**：`mode 0→1`（`waterMean−feet > SWIM_DEPTH 1.35`）→ 速度<约 2 m/s 播 `swim`，否则 `splash`；`1→0` → `emerge` + 软 `splash`；水下边沿（`floating=false` 且 eye<level−0.08）→ `submerge`，恢复（floating 或 eye 回到水面）→ `emerge`；`stepDist` 回绕且速度>0.25 → `swim`/`uw_swim`。水面游泳（`floating=true`，eye 在波面上 +0.1 m）**不**触发水下/闷。
  - **wade-in 的软水花 = `swim` 片段**：参考 `splash(0.2)` 在 `s<0.6` 时 `_shot('swim','splash', above, MIX.splashSoft+…)`，即软水花用的是 `swim` bank（不是 `splash` bank）；本实现 `s<0.6 → playEvent("swim", 0.78)` 与之同构（`t10` 的 `splash@280` 是 6.2 m/s 冲入深水的硬分支；普通沙滩涉水会落在 `swim` 分支）。
  - **从船上跳海（mode 2/3→1）**：不在本段 `0→1` 分支内；m2-player 在 `boat_controller.inc` 的 `exitBoat(overboard)` 直接 `tw_audio::playEvent("splash", 0.85f)`（`#ifdef TW_AUDIO_EVENTS_API`，对齐参考 `exitBoat` 的 `splash(0.8,p)`），与本段无重复；船/甲板状态下落水后的 `submerge`、划水、`emerge` 仍由本段 `mode==1` 的 `floating`/`stepDist` 逻辑接管。23:05:51 重建（含该 hook）后 `t1_walk` 复跑通过（50.94 fps，footsteps/事件不变）。
- **船**：`twBoat::g_b`（参考系）→ `toLocal`；`prox=1−smooth(12,75,bd)`；`engine = prox·clamp(rpm/0.15)·(0.45+0.55·rpm)`，`rate=0.78+0.90·rpm`；`rush = prox·smooth(0.4,9,speed)`；`lap = prox·(1−smooth(1.5,5,speed))·0.8`；`hull_slap` 在 `prox>0.15 && speed>1.2 && !uw` 时 0.3–2.5 s 随机（增益随 speed 与 prox）。`rpm=0`（未驾驶/系泊）引擎为 0；`TW_BOAT_DRIVE` 保持原语义（W/S 驾驶），演示路线用 `TW_BOAT_PATH=sea`。
- **鲸**：`twWhale::g_w.brain` → local `(-pos.x, pos.z, pos.y)`；`setWhale(d, uw, state==0)`；`d<100` 时 `whale_blow`（blow 上升沿）、`breaches` 增→`big_splash`、`splashes` 增→`big_splash`+`surf_crash`、`flukeUp` 0→>0.05→`emerge`、>0.8→0→`big_splash`；`d≥100` 仅循环增益 0。
- **浪**：`!uw`；`presence=1−smooth(45,150,shoreDist)`；crash 周期 `2.6+2.8r+0.012·shoreDist`；`shoreDist<70` 排 wash、`<60` 排 backwash；队列 8 槽。
- **鸟/夜**：`day` 由 `g_v.timeOfDay` 计算（04.7–06.0 升、18.4–19.6 落）；`nightF=1−smooth(0.12,0.30,day)`；`crickets=nightF·(陆上 0.35+0.65·smooth(5,40,shoreDist)，水面 0.10)·(水下 0.30)`；`palms` inland≥6 m、gust、wind/7、day、水下 ×0.25；`birds_dawn`=chorus·(陆上 0.3+0.7·inland / 海面 0.3·(1−smooth(20,150)))·(水下 0)；gull/tern 仅 `day>0.35 && !uw`；森林鸟 `rate=act·hab`，`!uw`。
- **栈桥/水下**：`nearPier` 距 local (−55, z∈[−64,40]) <14 m 且 eye.z<12 → `pier_lap`（水下 ×0.25）；`under_reef` = uw?1.0 : (!onLand && eye.z<level+1 ? 0.35 : 0)。
- **水下总处理**：`setUnderwater` 状态 + `update` 里 above 总线一阶 LP/衰减；under 总线（whale_song/under_reef/uw_swim/submerge/emerge）不过 LP。原 surf×0.30 / wind×0.45 / gulls×0 的 M0 水下行为保留。

---

## 5. 混音器结构（`audio.inc:537-651`）

- 输出：Win32 waveOut，44.1 kHz stereo s16，4×1024 帧 ring（~93 ms），事件线程同 M0。
- 每 buffer：3 beds（按层 ramp）→ 16 voices（slice、分数步进、线性插值、4 ms/15 ms 包络、pan、ramp）→ 10 loops（gain ramp、rate、回绕、under 标志）。
- 总线：`above = beds + above events`；`under = under events`（whale_song/under_reef/uw_swim/submerge/emerge，不 LP）。`underwater` 时 `above` 过 `lp += (above−lp)·coef`（fc 520→260 Hz 按 depth/12），输出 `above·(1−u) + lp·uwAtt·u + under`，`uwAtt` 0.58→0.42；`u` 每 buffer 线性过渡（~23 ms）。
- master：beds 在 `update()` 里按 `g_master`/`g_muted` 写入（4 Hz）；events/loops 在 mixer 里每 buffer 乘 `emaster`（M 键/音量下一 buffer 生效）。
- 并发：main 线程只在 `CRITICAL_SECTION` 内分配/重定向 voice/loop；mixer 在整个 buffer 持锁（~0.5 ms/23 ms），从不等待其它对象；beds 沿用原无锁约定（main 写 volatile gain，mixer 只读 pcm/pos/ramp）。采样数据在 `init` 线程启动前载入、`shutdown` join 后释放。
- 过载：分类上限按参考；池满偷全局最旧；CSV `overflow` 行记 `stole=<被偷事件>`。CSV 行 count 持锁读取。
- 内存：35 events（22.05k mono 源）约 23.5 MB + 9 loop 通道复用同一 Sample；3 beds 21 MB（原样）。

---

## 6. 测试与 CSV 摘要（全部在 `tmp/m2/audio/`；`run.ps1` 可重跑；`node tmp/m2/audio/summarize.mjs <name>...` 汇总）

命令形态：`powershell -File tools/shot.ps1 -Out tmp/m2/audio/<name> -Res 960x540 [-Shot under] [-Tod 21] -ExtraEnv "TW_AUDIOLOG=<abs>;..."`；单 still 默认 capture frame 120（120 帧 warm-up），`TW_SEQ_START=N` 可拉长。

| run | 关键 env | CSV 证据（frame 为渲染帧） | steady fps |
|---|---|---|---|
| `t1_walk` | `TW_KEYS=w:0-300;TW_AUDIO_EVENT=step_sand,whale_blow,surf_crash;TW_STEPLOG=1` | 3/3、35/35；footstep：`step_wood@15,28,41,54,67,80,93` → `step_sand@118`；`step_sand@30`(强制)、`whale_blow@60`(0.8)、`surf_crash@72`(0.895，自动)、`surf_crash@90`(强制 0.8)、`bird_forest@120`；`palms`/`pier_lap` on@0；max active 5；tick f120 `bed=0.58/0.21/0.11; palms=0.15; pier=0.22` | 43.8 |
| `t1b_surf` | `TW_SEQ_START=360` | `surf_crash@72(g0.895) → surf_wash@172(g0.528) → surf_backwash@292(g0.396)`；`surf_crash@252(g0.769)`；`gull@180(g0.332)`、`tern@299(g0.320)`、`bird_forest@120(g0.351)`；max active 3；tick bed 0.83/0.30/0.15 | 42.8 |
| `t2_under` | `-Shot under; TW_AUDIO_EVENT=submerge@40,whale_song@60` | `state underwater=on@0`；`under_reef on`(0.34)；`boat_lap` 0.014（船 14.7 m 外，LP 后极弱）；`submerge@40(g0.52)`；`whale_song@60 start;forced`(0.55)；tick `uw=1 depth=2.7 whale=0.55 reef=0.34 bed=0.17/0.10/0.00`；max active 1 | 37.2 |
| `t3_night` | `-Tod 21; TW_AUDIO_EVENT=whale_blow@40` | `night on@0`；`crickets on`(0.278)、`palms on`(0.039)、gulls 床 0.04；`dawn=0`；`gull/tern` 无事件；`whale_blow@40(0.8)` 强制；`surf_crash@72(0.895)` 自动；tick `night=1 crickets=0.28`（f45/f120） | 47.7 |
| `t4_boat` | `TW_BOAT_PATH=sea;TW_BOATCAM=14,12,4.5;TW_SEQ_START=240` | `boat_engine on@f1`(gain 0.0045→0.06@15→0.37@90→0.53@240；rate 0.78→~1.55)；`boat_rush on@98`(0.00→0.37)；`boat_lap on@0(0.175)→off@189`；`hull_slap@146(g0.235)`；`boat driven (engine on) rpm 0.0028 speed 0.013 dist 14.71`；tick f240 `engine=0.53 rush=0.37 lap=0.00`；max active 3 | 43.6 |
| `t5_whale` | `TW_AUDIO_EVENT=whale_song@40,whale_blow@70` | `whale_song@40 start;forced`(0.55)、`whale_blow@70(0.8)`；tick `whale=0.55`；其余如常 | 48.1 |
| `t5b_whale_near` | `TW_WHALECAM=26,200,4;TW_WHALE_SKIP=24;TW_SEQ_START=130` | 距离 26.5 m、浮头(state 1)：`whale_song on`(mult 0.02→gain 0.0106 = 距离 1 × 浮头 0.12 × 水上 0.16 × 0.55)；**状态触发** `whale_blow@f0(g0.799)`；`bird_forest@120`；max active 2 | 39.8 |
| `t5c_whale_under` | `TW_EYE=-40,150,-2.5,-41.8,134,-5.5;TW_WHALE_SKIP=8;TW_SEQ_START=120` | 水下、鲸 17 m、巡游(state 0)：`state underwater=on@0`；`whale_song on`(0.55，距离 1 × 巡游 1 × 水下 1)、`under_reef`(0.34)；tick `uw=1 depth=2.7 whale=0.55 reef=0.34`；max active 0 | 42.3 |
| `t6_overflow` | 20 个事件 @f30 | `active` 峰值 16；overflow 4：`step_wood(stole=step_sand)`、`step_rock(stole=step_wood)`、`step_water(stole=step_rock)`（step 类上限 3）、`coins(stole=step_water)`（池满偷最旧）；20 个均 `event` 行有记录；无 active>16 | 49.3 |
| `t6b_pool` | 26 个事件 @f30（8×surf_crash 等） | `active` 峰值 16；overflow 10：第 8 个 crash `stole=surf_crash`（crash 上限 7）、steps 链、`hull_slap`/`fish_splash`/`plop`/`coins`/`whale_blow`/`bird_forest` 依次偷池内最旧；tick `active=16` | 49.9 |
| `t7_noaudio` | `TW_NOAUDIO=1;TW_AUDIO_EVENT=step_sand,whale_blow` | `audio disabled@f0: TW_NOAUDIO=1`；`step_sand@30`/`whale_blow@60`/`surf_crash@72`/`bird_forest@120` → `suppressed;TW_NOAUDIO=1`；`audio shutdown: oneShots=0;...;loaded=0`；无 `3/3 layers` 行、无设备/采样加载；exit 0 | 38.5 |
| `t8_master` | `TW_MASTER=0.5;TW_MUTE=1;TW_AUDIO_EVENT=step_sand@30,whale_blow@40` | 所有 tick `master=0.50 muted=1`、`bed=0.00/0.00/0.00`；事件仍分配（`step_sand@30(v0)`、`whale_blow@40(v1)`），mixer 侧 emaster=0 → 静音；`palms/pier_lap` 目标照常（被 master 门控） | 44.6 |
| `t9_2560` / `t9_2560_off` | `TW_KEYS=w:0-300`；off 加 `TW_NOAUDIO=1` | steady **49.11** / **52.21** fps（2560×1267，音频 on/off，差 ~6%，噪声内；另一次并发读数 45.59/30.60 是外部负载噪声） | — |
| `t10_water` | `TW_POSE=-53.6,-39,0.5,3.1416,-0.2;TW_KEYS=w:0-500,shift:0-500,c:390-480,space:510-590;TW_SEQ_START=620` | 涉水 `step_water`×17(f31–263)；`splash@280(g0.688)`；`swim@297/330/362/395`；`submerge@397(g0.442)` + `underwater=on@397`；`uw_swim@438/486`；`emerge@572(g0.504)` + `underwater=off@572`；`reef 0.35→1.00@397→0.35@572`；`pier_lap 0.25↔1.00`；`surf_crash@72/231/607`、`wash@172/346`、`backwash@292/572`、`gull@180`、`tern@299`、`bird_forest@120`；tick f397–571 `uw=1 reef=1.00`；max active 6 | 42.5 |
| `t11_pier` | `TW_POSE=-53.6,-60,2.83,3.1416,-0.1` | `pier_lap on`(0.22)、`palms on`(0.18·0.26=0.047)；`surf_crash@72`、`bird_forest@120`；**无** `boat_engine`/`boat_lap`（船系泊、rpm=0、96 m 外 → 引擎静音，符合预期） | 48.6 |

CSV 列：`frame,time,kind,name,voice,active,loops,gain,pan,rate,uw,night,master,muted,detail`；`kind` ∈ event/footstep/loop/state/tick/overflow/audio。`detail` 内用 `;` 分隔（无逗号）。`active`=一次性 voice 数，`loops`=有声 loop 通道数；`tick` 每 15 帧。

日志关键行样例（`t1_walk.log`）：
```
audio: event bank: 35/35 events loaded, 23.51 MB WAV (mono 22.05 kHz -> 44.1 kHz mixer), slices + loop flags mirrored from reference soundBank.js
audio: voice pool 16, events loaded 35/35 (9 loop channels, 16 one-shot voices)
audio: 3/3 layers started (surf, wind, gulls)
audio: listener eye -53.6 -77 4.4454 level 0.151414 ground 2.4835 onLand 1 shoreDist 32.6492 m
audio: event step_sand (voice 2, active 3/16, gain 0.36, rate 1)
audio: stopped (3 layers closed, 8.06 s rendered to the output device)
audio: event stats: 13 one-shot starts (8 footsteps), 0 loop starts, 0 voices stolen
```

---

## 7. 回归/兼容

- **3 层环境**：每轮 `3/3 layers started`；`update()` 保留原 surf/wind/gulls 增益公式与 4 Hz 平滑、2.5 s fade-in；默认 tick 最终 `bed=0.83/0.30/0.15` 与 M0 一致（`setSurface` 默认 1/1/1，wind 乘子=g_v.wind/7=1.0，gull 乘子白天=1.0）。
- **M 键静音**：`twAudioToggleMute`（main:529）与 `KeyHandler` 的 `m` 分支（main:227）未改；`toggleMute/masterVolume` 语义未变（`TW_MUTE=1`/`TW_MASTER=0.5` 已实测）。本轮未重新模拟 `m` 键（shot 模式无键事件注入，原 M1 测试流程仍适用）。
- **`TW_NOAUDIO=1`**：完全静音（不读 WAV、不开设备）；API 安全 no-op；`TW_AUDIOLOG` 仍工作（suppressed 行）。
- **2560 fps**：见 t9（音频线程不阻塞主线程；混音在独立线程，每 23 ms 约 0.5 ms；主线程每帧只做几十次标量计算/字符串日志，日志仅 `TW_AUDIOLOG` 开启时写）。
- **其它 agent 接口**：`tw_audio::footstep(int)`（player.inc 已调）、`playEvent(name, gain)` 等按 22:17 与 m2-player 的约定；m2-shell 的声音 tab 直接调 `setMasterVolume/setMuted/isMuted/masterVolume`（均保留原语义；`setMuted` 立即对事件生效、对 beds ≤0.25 s）。
- **构建**：无新增库/target；仅 `audio.inc`、`tidewater_main.cpp`、`tools/assets/convert_audio_events.mjs`；`winmm` 原已链接。22:59:09 build OK（期间与 m2-fish/m2-player/m2-night/m2-shell 的并发改动共存）。

---

## 8. 未完成 / 风险 / 外部阻塞

1. **外部（非音频）崩溃**：`TW_EYE` 贴近鲸鱼的水下视角（`-48.9,164.4,-3.0` 等）会 `EXIT -1073741819`；**`TW_NOAUDIO=1` 下同样复现**，且 `TW_NOFISH=1` 也复现 → 与音频无关（场景/渲染/鲸/礁/灯光在水下鲸鱼位置；非本人写入范围）。改用 17 m 外的水下视角（`t5c`）正常，已覆盖“水下鲸歌距离/水下加权”验收。建议 owner（m2-life/m2-fish/m2-night）后续定位。
2. **无真实声卡失败路径未实测**：本机有 waveOut；`waveOutOpen` 失败分支（`0/3 layers started (waveOut unavailable)`）仅代码审查，未通过拔设备/禁用音频服务验证。`TW_NOAUDIO=1` 覆盖了其余 no-op 路径。
3. **`stopEvent`/`setLoopRate`/`setBoatEngine`**：已实现并有参数校验，但当前触发段未调用（只用 `setBoat`/`setLoopGain`/`setWhale`）；未单独写测试。`setBoatEngine(rpm, throttle, proximity)` 语义=只调引擎（rush/lap 归 0），供未来 boat 系统直接调用。
4. **鲸鱼一次性事件的时间窗**：`TW_WHALE_SKIP=24` 使 `b.blow` 在 frame 0 已>0，故 `whale_blow` 在 f0 触发（上升沿 `prev=0`）；真实交互流程中浮头后 `blow` 会在 0.6–2.0 s 窗口内出现，逻辑相同。`big_splash`（breach/splash/fluke）与 `emerge`（fluke-up）已按 `breaches/splashes/flukeUp` 上升沿接线，但本轮未抓到自然 breach 窗口（`TW_WHALE_SKIP` 落在呼吸段）；强制事件表可单独验证 `big_splash`（t6b 中 `big_splash@30(v11)` 已播放）；breach 自然触发建议用 `TW_WHALE_BREACH=1` + 更长 `TW_SEQ_START` 复验。
5. **脚步依赖 player.inc**：`footstep()` 由 `player.inc:489-499` 在步频处调用（已接合并 `#define TW_STEP_FROM_PLAYER 1`）；若后续 player 改动移除调用，main 兜底仅在未定义该宏时编译（可临时去掉宏验证）。兜底表面判定与 player 的 `surfaceType()` 同规则但**不含** `twColliders` 甲板；主路径（player 调用）含 colliders。
6. **CSV `time` 列为仿真实时钟**（`simTime`，shot 模式从 0 累加 1/60），与 `TW_PLAYLOG`/`TW_BOATLOG` 的 `time`（shader 时钟，冻结在 T0=0.26）不同；对照请用 `frame`。
7. **未做真实听感验证**：本任务环境无法录/听音频，所有结论来自 CSV/日志/代码路径；混音电平（base 表）是按参考 MIX 相对关系与 port 床增益手工校准的，若实际听感偏差可只调 `g_events[].base`（或在 `TW_MASTER` 下调）。
8. **fishing/coins**：资产已转换；`fish_splash`/`plop`/`fish_flop`/`coins` 可经 `playEvent` 播放，但 M3 钓鱼/交易不做，未接触发（`coins` 仅作 overflow 测试）。UI 点击为 `ui`→`bail_click` 别名，供 shell 调用（本轮未接 UI 点击事件）。
9. **`TW_AUDIO_EVENT` 强制 loop 的释放**：forced loop 会一直被测试占用（触发段不覆盖），直到 `stopEvent()` 或进程结束；这是为强制测试设计的行为，已在 `audio.inc:1043-1048, 1018-1052` 注释。
10. **build 竞争**：共享 main 在 22:26–22:59 被其他 agent 连续修改，期间遇到 `fish.frag atan2`（GLSL 无 `atan2` → m2-fish 已修）、`fish.inc far`（Windows 宏 → m2-fish 已修）、`twFishUpdate` 参数不一致（m2-fish 已对齐）等外部编译/运行错误，均已由对应 owner 修复；最终 22:59:09 build 绿。
11. **船上跳海 / wade-in 映射（与 m2-player 对齐，23:06）**：`exitBoat(overboard)` 的 `splash` 由 `boat_controller.inc` 直接播（mode 2/3→1 不经过本段 0→1 分支，不重复）；wade-in 在参考里是 `splash(0.2)` → 软水花 `swim` bank，本实现同构（见 §4）。23:05:51 build（含 `boat_controller.inc`）绿，`t1_walk` 复跑 OK；从船跳海的实际 `splash` 触发未在 shot 流程里脚本化验证（需 W/E 登船/跳海输入脚本），由 m2-player 的交互测试覆盖。

---

## 9. 复现

```powershell
# 1) 事件 WAV（可重复；--check 只校验；--force 强制重转）
node tools/assets/convert_audio_events.mjs
node tools/assets/convert_audio_events.mjs --check

# 2) 构建（锁串行）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1

# 3) 全部音频验收（约 2 分钟；脚本内 13 个 case；CSV 落在 tmp/m2/audio/<name>.csv）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/audio/run.ps1
# 单个 case：-Only 't2_under|t3_night'
node tmp/m2/audio/summarize.mjs t1_walk t2_under t3_night t4_boat t5b_whale_near t5c_whale_under t6b_pool t7_noaudio t8_master t10_water
```

交付物：`audio.inc`、`tidewater_main.cpp`（音频触发段）、`tools/assets/convert_audio_events.mjs`、`assets/audio/events/`（43 WAV + manifest + README，28.96 MiB，gitignored）、`tmp/m2/audio.md` + `tmp/m2/audio/` 全部证据。
