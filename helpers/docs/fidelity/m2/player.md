# M2 N8 玩家交互（碰撞体 / E 上船·甲板·舵位 / V 相机 / 驾驶 / 脚步表面）— 报告

- 任务：task-21；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`
- 起始 HEAD `a6032554`（M1 Wave2 + M2 life）；**未 commit**。
- 验收用 exe：`build/verse/bin/osgVerse_Tidewater.exe`，**23:05:51，3,055,104 B**（`tools/build.ps1` 23:05:51 BUILD OK）。
  构建期间 fish/whale/shell/audio 等 agent 仍在改 main/场景；本报告所有 N8 截图在 22:44–23:08 之间抓取，灯光/材质/水体/鱼的视觉差异属于并行 M1/M2 包，不在 N8 范围。构建日志 `tmp/m2/player_build.log`。
  收尾时并行 agent 又重建了一次（当前 exe 23:08:24，同 3,055,104 B）；在当前 exe 上复跑 `TW_BOARD_TEST` 到舵位（`final_smoke_helm.log`：board→deck→take helm 正常，steady 51.3 fps）确认 N8 未被后续合并破坏。
- 改动文件（仅这些）：
  - 新建 `osgverse/applications/tidewater_demo/colliders.inc`（碰撞世界，120 boxes / 74 cylinders）
  - 新建 `osgverse/applications/tidewater_demo/boat_controller.inc`（deck/helm/chase/上下船/bench/脚本测试）
  - `player.inc`（K_V、mode 2/3、groundAt 接 colliders、胶囊碰撞、步频/表面、prompt、扩展 CSV、update 分支、TW_STEP_FROM_PLAYER）
  - `boat.inc`（playerControl 输入复用、船体 outline vs 碰撞体、benchPose 与 N8 API；**TW_BOAT_DRIVE 旧逻辑未改**）
  - `tidewater_main.cpp`：仅 include（`colliders.inc` 于 player.inc 前、`boat_controller.inc` 于 boat.inc 后）、DBGVIEW 警告静默 boatHelm/boatFish、player init 段的 bench 分支（4271-4300 附近）。其它 main 改动是并行 agent 的。
  - 未改 `boat.frag/vert`、tunables、shell/panel/audio/lighting/ocean/fish。

## 1. 键位 / mode 状态机

键位（都在 `player.inc` 的 `Input` handler / 脚本输入里；未动 TimeScaleHandler）：`W A S D`、`Shift`、`Space`、`C`、`F`（自由相机，原有）、`E`（交互）、`V`（船相机）。`E`/`V` 走 `g_in.hit()` 一次性消费，与真实 KEYDOWN 同一路径。

`twPlayer::State::mode`：`0 walk / 1 swim / 2 deck / 3 boat`（`TW_PLAYLOG` 的 mode 列同值）。`camMode`：`0 chase(3rd) / 1 helm(1st)`。

```
walk/swim --E nearBoat(4.2m,3.2m)--> deck (2)
deck: W/S/A/D 船体坐标系走；Space 跳；console/helmSeat/bench/hauler/baitBarrel/traps 推挤；
      船体范围 clamp（z∈[-3.59,4.0]，|x|≤sheerX-shell-0.24）；随船平移/摇晃
deck: E 在 helm seat 0.75m 内 -> boat (3)（默认第一人称舵位）；V 切 chase/helm；E 起身 -> deck
deck: 在 rail exitPoint 1.3m 内且 ashoreTarget 命中 -> E Step ashore -> walk；
      否则在 rail -> E Jump overboard -> swim（落水 splash）
boat: W=0.7 / Shift+W=1.0 油门，S=-0.6，A 左舵(+1)，D 右舵(-1)，E 起身，V 切 helm/chase
```
- `boardPoint=(0,0.35,-1.75)`、`helmSeat=(-0.55,0.22)`、`HELM_REACH 0.75`、`DECK_RADIUS 0.24`、`DECK_STEP 0.36`、`helmEye=(-0.55,1.85,0.3)` 全部取自 `BoatModel.js:154-162`、`Wheelhouse.js:23-24`、`Player.js:25-27`。
- 相机：`deck` 与 `helm` 用参考的半稳定基 `base = slerp(boatQ*yaw(π), yawOnly(heading+π), 0.55)` + 参考相机基 `(-sin y,cos p, sin p, -cos y,cos p)`（`boat_controller.inc:99-127`）；chase 用 `target=(0,1.4,0)` + orbit(yaw 0.22/pitch/dist 13) + 平滑 + 速度>2 自动回正（`Player.js:769-802`）。
- **游戏内 takeHelm 默认第一人称**（Task 要求的驾驶位）；V 切 chase。**bench `boatHelm` 显式用 chase**（参考 Bench.js 默认 camMode='third'，见 §3）。
- 脚本钩子：`TW_BOARD_TEST=1`（或 `TW_HELM_TEST=1`）：瞬移到码头 T-head 船侧 → E 上船 → W 走到舵位 → E 掌舵 → V chase → V helm → E 起身 → S+D 到左舷尾 → E 上岸（walk）。`TW_DRIVE_TEST=1`：同上登船 → W 油门约 2.2s + D 舵 → V chase → V helm → E 起身 → S+A 到右舷尾 → E 跳海（swim）。脚本通过 `g_in.keys`（持续键）与 `g_in.hits`（一次性）注入，走真实输入路径（`boat_controller.inc:593-690`）。CSV 由 `TW_PLAYLOG` 写出；`TW_STEPLOG=1` 打脚步；`TW_BOATCTLDBG=1` 打 ashore 探针。

## 2. 碰撞体（`colliders.inc`）

`twColliders`：yaw 旋转盒 + 竖圆柱，坐标用**参考系数字**建表（`addBoxR(refX, refZ, yawRef, refY, hx, hyDepth, hzVert, walkable, solid, tag)`），内部转到渲染局部系 `(-x_ref, z_ref, y_ref)`；`_toLocal/_toWorldDir` 对应参考 `Colliders.js:38-49`。`resolveCapsule` 为参考 `Colliders.resolveCapsule`（`Colliders.js:69-120`）的移植（`colliders.inc:110-161`）；`groundHeightAt` 对应 `Colliders.groundHeightAt`（`:90-108`）。`TW_COLLIDERS=0` → `enabled()==false`：不建表、`groundAt` 回退旧 terrain+boardwalk+pier、`resolveCapsule`/船体 outline 全部不生效。

`ensureBuilt()`（`colliders.inc:167-391`）来源：
- **房屋 16**：13 镇屋 A–N + 2 吊脚屋 S2/S3（`Village.js:141-183`；S1 未在 port bake 中）。主体盒 half = `w/2+0.06, d/2+0.06`，底 `g-0.8`、顶 `g+6.2`（`Buildings.js:1020`）。`floorY = g+0.55`（stilt 用 3.05/3.15）。
- **门廊 10**（A,C,D,F,G,H,J,K,L,N）：walkable+solid，top=floorY；**台阶 60**（每门廊 6 级、0.18m 升、0.26m 深、宽 1.36m；0.18<stepHeight 0.4 可逐级走上）；D 用 `doorX=-0.6`。
- **棚 4**（`Buildings.js:1336`，1.9×1.7）；**船屋 3 面墙**（后墙+两侧，前开口，`Buildings.js:1086-1088`）；**集市摊 1**（`Buildings.js:1174`，3.4×2.4 → g+2.8）；**Joe 鱼摊 5**（`FishStand.js:21` STAND(49.9,-74.6,yaw 1.45) + 4 个道具盒）。
- **码头**：run 两侧栏杆 2 + T-head 南/西/北(两段) 4（`Pier.js:290-300, 485-497`；**东侧（船侧）留空可上船**）；**桩 63 圆柱**（run 24×2 + T-head 5×3 + 2 系缆桩，r 0.17/0.22，z −4.0..2.3，`Pier.js:159-190`）；码头道具 7（箱/笼/桌/椅 `Pier.js:574-644`）。
- **村落道具 8**（`Village.js:249-480`）：广场长椅 2、灯柱、桶 2、鱼干架、晒网架柱 6（圆柱）、滩上划艇 4、沉船。
- 统计：**120 boxes / 74 cylinders**，日志 `[Tidewater] colliders: 120 boxes, 74 cylinders (TW_COLLIDERS=1)`（懒构建；第一次 walker/船物理用到时建）。

**未移植**（见 §8）：程序化大石（`Rocks.js`，运行时按 seed 散布，port 未导出可对位的实例表）、码头爬梯（`Player.js:375-409` 的 ladder 攀爬）、`pierCap` 横梁、房屋附属 annex/烟囱/柴堆/围栏。`TW_COLLIDERS=0` 是回退。

### 2.1 A/B 证据（同一 `TW_POSE` + `TW_KEYS`，只差 `TW_COLLIDERS`）

**A. 走进 House A**（pose `-14.33,-99.65,0,0.12,-0.05`，`TW_KEYS=w:10-300`，`--shot`，`TW_SEQ_START=300`；`coll_house_on/off.csv`）：

| frame | ON (TW_COLLIDERS=1) | OFF (TW_COLLIDERS=0) |
|---|---|---|
| 30 | (-14.227, -100.505, 3.065) 走向台阶 | 同 |
| 60 | (-14.048, -101.993, **3.640**) 已上台阶/门廊 | (-14.048, -101.993, 3.085) 沙地高度 |
| 120 | (-13.846, **-103.661**, 3.640) **撞墙停住** | (-13.688, -104.971, 3.095) 穿入屋内 |
| 299 | (-13.846, **-103.661**, 3.640) 不动 | (-12.617, **-113.856**, 3.411) 穿屋到屋后 |

ON 停在门前墙：`house front = center + Ay*(d/2+0.06)`, 加胶囊 R=0.30 → 期望 `(-13.846,-103.661)`，实测一致。门廊/台阶 ground 生效（z 从地面 3.05 → 门廊 3.64）。OFF 直穿。

**B. 码头栏杆**（pose `-55,0,2.3,-1.5708,-0.05`，`TW_KEYS=w:10-120`，`TW_SEQ_START=130`；`coll_rail_on/off.csv`）：

| frame | ON | OFF |
|---|---|---|
| 30 | x=**-55.810**（停在栏边；rail 在 -56.2，+0.09+0.30） | x=-55.861 |
| 50 | -55.810 | -56.860, z=2.088 已跌出甲板 |
| 90 | -55.810, mode 0 | -58.815, z=-1.216, **mode 1 (swim)** |
| 129 | -55.810, mode 0 | -60.002, z=-0.154, mode 1 |

ON 全程留在 2.3m 甲板；OFF 从 1.8m 外缘（-56.3）掉海并转游泳。

## 3. Bench 机位（`-Shot boatHelm/boatFish` / `-View boatHelm/boatFish`）

`boatHelm`/`boatFish` 是参考 `Bench.js:154-176` 的船载姿态（不在 28 个 DebugViews 里）：船归位到 ref `(30,0,150)`、heading 0.6、`moored=true`、零速度；`benchPose()` 用泊系弹簧**保持**在 bench 位（参考先 `moored=true` 再 `enterBoat()` 会解缆，port 为保证 120/2560 帧静止可重复而不解缆，视觉等价）。
- `boatHelm`：`mode=3, camMode=0 (chase)`，`orbitYaw=heading+π, orbitPitch=0.22, orbitDist=13` → 第三人称船尾 13m。
- `boatFish`：`mode=2`，`deckPos=boardPoint(0,0.35,-1.75)`，`deckYaw=π/2`，`pitch=-0.12` → 甲板左舷看海。
- `-Shot`（TW_SHOT）与 `-View`（TW_DBGVIEW）都支持：main 对 `boatHelm/boatFish` 强制 `useWalker=true`、静默 “unknown view” 警告并调 `twBoatCtl::bench(1|2)`（`tidewater_main.cpp:3486-3491, 4271-4300`）。**未破坏** 28 个 DebugViews / TW_EYE / TW_SHOT=surf/under/reef 的固定相机路径（walker 之外不经过 player 相机）。

对拍（2560×1267，`tools/shot.ps1 -Shot boatHelm|boatFish -Res 2560x1267`；`node tools/ref_capture/compare.mjs --ref tmp/refstills/ref-*.bgra --port tmp/m2/player/*256.bmp_0.bmp`）：

| 机位 | full RMSE | MAE | SSIM | 说明 |
|---|---|---|---|---|
| `boatHelm` | **37.28** | 23.67 | 0.4704 | 构图/船位/岛与海蚀柱位置对齐；port 水色偏青绿偏亮，参考深蓝（ocean/场景并行改动） |
| `boatFish` | **71.57** | 49.77 | 0.2993 | 机位、地平线、岛/滩/船顶/舷缘位置对齐；差异主要是岛体植被/地形/水色（M1/M2 并行）+ 参考有鱼竿/船舱右侧细节（M3 游戏层不做） |

并排图：`tmp/m2/player/cmp-boatHelm.png`、`cmp-boatFish.png`；单帧 `boatHelm.png`、`boatFish.png`（1280×720）、`boatHelm256.png`、`boatFish256.png`。

2560×1267 帧率（`TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1`，与其它 agent 并行运行，负载偏高）：`boatHelm` steady **49.6 fps**，`boatFish` steady **46.4 fps**。

## 4. 上船 / 甲板 / 舵位 / V / 下船（`TW_BOARD_TEST=1` / `TW_HELM_TEST=1`）

命令（CSV 全量）：
```
tools/shot.ps1 -Out tmp/m2/player/board_ashore -Res 1280x720 -ExtraEnv "TW_WALKER=1;TW_BOARD_TEST=1;TW_PLAYLOG=<abs>/tmp/m2/player/board.csv;TW_SEQ_START=348;TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1"
```
（无 NOFISH 的完整默认音频/鱼/鲸跑法在 §6；`TW_HELM_TEST=1` 同 `TW_BOARD_TEST=1`，已验证 alias 日志 `helm_test_alias.log`。）

`tmp/m2/player/board.csv`（新增列：`cam,prompt,boatX,boatY,boatZ,boatHeading,boatSpeed,throttle,steer`）：

| frame | mode | cam | 位置/事件 |
|---|---|---|---|
| 8 | 2 | 0 | 在码头 T-head 船侧 (-61.4,35.6,2.3)，E → `board boat -> deck`（deckPos 0,0.35,-1.75） |
| 12–88 | 2 | 0 | W 沿甲板走向舵位；footstep surface=3（木甲板） |
| 88 | 2 | 0 | prompt `E Take the helm`（距 helm 0.55m） |
| 95 | 3 | **1** | E → `take helm -> boat mode (camera=helm)` |
| 120 | 3 | 1 | 第一人称舵位截图 `board_helm.png` |
| 125 | 3 | **0** | V → `boat camera -> chase (3rd person)`；140 截图 `board_chase.png` |
| 150 | 3 | 1 | V → helm |
| 155 | 2 | 1 | E → `leave helm -> deck`（deckPos -0.10,0.35,0.12） |
| 158–312 | 2 | 1 | S+D 沿左舷向船尾走（traps/helmSeat 推挤，停在 (-1.14,-2.54) 附近） |
| 300 | 2 | 1 | prompt `E Step ashore`（aft-port exit 命中，距 0.5m） |
| 316 | **0** | 1 | E → `step ashore -> walk`，feet `(-61.667, 33.553, 2.300)` 站上码头甲板 |
| 322–347 | 0 | 1 | W 在码头走 0.5m，prompt 恢复 `E Board boat`（距 boardPoint 3.2m）；348 截图 `board_ashore.png` |

截图（1280×720，均在 `tmp/m2/player/`）：
- `board_deck.png`（f70）：轮舵室/驾驶台内视角（甲板相机随船摇晃）；
- `board_helm.png`（f120）：舵位第一人称（方向盘/仪表/挡风玻璃/船头）— 与 `helmEye(-0.55,1.85,0.3)` 对齐；
- `board_chase.png`（f140）：船尾第三人称，船在码头 T-head 旁；
- `board_ashore.png`（f348）：上岸后站在码头 T-head 木甲板（船在左、灯柱/桌/栏杆/海）。
- 另：`board_dbg.log` 保留 `TW_BOATCTLDBG=1` 的 ashore 探针记录（各 exit×reach 的 out/g/up/score）。

## 5. 驾驶 / 跳海（`TW_DRIVE_TEST=1`）

命令：`... TW_DRIVE_TEST=1;TW_PLAYLOG=.../drive.csv;TW_AUDIOLOG=.../audio_drive.csv;TW_SEQ_START=420`（完整默认：音频/鱼/鲸全开；`TW_STEPLOG=1`）。

`drive.csv`：

| frame | mode | cam | 事件/数值 |
|---|---|---|---|
| 95 | 3 | 1 | take helm |
| 100 | 3 | 1 | 按住 W（throttle→0.69；rpm 起转） |
| 150 | 3 | 0 | V → chase；180 截图 `drive_chase.png`（船已前进、尾流/船后刚起） |
| 170–194 | 3 | — | 按住 D → steer→−0.36；heading 0.0005 → −0.077（右转；A/D 符号与参考 `Player.js:747-748` 一致） |
| 190 | 3 | 1 | V → helm；215 截图 `drive_helm.png`（行驶中舵位） |
| 229 | 3 | 1 | boat speed **1.90 m/s**，boat ref pos ≈ (64.50, 37.86)（从 36.50 前进 1.36m；2.2s 加速） |
| 235 | 2 | 1 | E → `leave helm`（boat speed **2.10 m/s**，船继续滑行，dockDist 1.37m） |
| 238–385 | 2 | 1 | S+A 走到右舷尾；船继续滑行到 ref ≈ (64.18, 43.0) |
| 389 | **1** | 1 | E → `jump overboard -> swim` at local (-66.18, 43.44, 0.45)；**audio: event splash gain 0.612** |
| 396–418 | 1 | 1 | W 划水；420 截图 `drive_swim.png`；CSV 末 mode=1、boatSpeed≈1.88 |

- 船移动/尾迹/水花：`boat.inc` 的物理/尾迹/喷溅/发动机完全复用；`TW_DRIVE_TEST` 的 `W/D` 通过 `twBoat::setPlayerControl` → `applyInput` 的 `playerControl` 分支写入 `g_b.throttle/steer`，`driven=true, moored=false`；航速/heading/尾迹数据见 CSV 与 `drive_chase.png`/`drive_helm.png`。
- 撞岸/浅水：沿用 `boat.inc:448-469 groundContacts`（8 个船体接触点对地形高度）；新增 `stepPhysics` 的船体 outline（7 点）vs `twColliders::resolveCapsule`（`boat.inc:612-641`，对应 `BoatController.js:504-525`）→ 船会顶住码头桩/系缆桩而不是穿过。`TW_COLLIDERS=0` 时该段跳过（只有地形接地）。
- 离泊/系泊：`takeHelm` → `beginDriving`（`driven=true,moored=false`）；`leaveHelm` → `stopDriving`（`driven=false,throttle=0,steer=0`）；`exitBoat` 时若 `distToDock<14 && speed<1.5` → `moorHere()`（`moored=true, anchor=pos`，对应 `Player.js:483-489`）；否则船自由漂（拖曳减速）。
- `drive_swim.png` 说明：跳跃点 eye 紧贴水面（`SWIM_EYE≈0.16` + 1 帧水查询延迟），画面呈水线分屏（上=水面/船壳，下=海床焦散），属参考“浪会漫过眼睛”的游姿；色调/水下过渡由 post/ocean 包决定。

## 6. 脚步表面与事件（与 m2-audio 分工）

- **player.inc 只调 `tw_audio::footstep(surface)`**（`#ifdef TW_AUDIO_EVENTS_API`），在 walk 步频（stride 0.62/0.90m）与 deck 步频（0.6m，木=3）触发；`TW_STEP_FROM_PLAYER` 已定义 → main 的 fallback 步频编译掉，无双重触发。surface enum：`0 sand / 1 wetsand / 2 grass / 3 wood / 4 rock / 5 water`。
- `surfaceType()`（`player.inc:452-488`）：步深 >0.12 → 5，>0.02 → 1；boardwalk/pier/collider walkable 高于地形 → 3；地形 >3.6 → 草(2)/陡坡>0.85 → 石(4)；地形 <0.6 → 湿沙(1)；否则沙(0)（对应 `Player.js:286-297`）。
- 入水/出水/游泳/引擎/鲸歌/海鸟由 m2-audio 在 main 音频段按 player/boat/whale 状态触发（`audio.inc` 的 `TW_AUDIO_EVENTS_API`/voice pool 已落地）；**跳海（2/3→1）** 是 audio edge（0→1）覆盖不到的路径，`exitBoat` 直接 `tw_audio::playEvent("splash", 0.85f)`（对应参考 `exitBoat` 的 `audio.splash(0.8,p)`）；已与 m2-audio 对齐，不重复。
- 实测（`TW_STEPLOG=1` + `TW_AUDIOLOG`）：
  - 沙滩走（`walk_beach_audio.log` / `audio_walk.csv`）：surface 0 → `step_sand`；surface 1 → `step_wetsand`；进入浅水 surface 5 → `step_water`；`audio: 3/3 layers started`、events 含 surf_crash/bird_forest/tern/gull。
  - 深水游泳（`walk_swim_audio.log` / `walk_swim.csv` / `audio_swim.csv`）：frame 707 walk→swim；`audio: event swim`（wade-in 软水花，m2-audio 确认对应参考 `splash(0.2)` 用 swim bank）；`mode=1` 56 帧。
  - 草地（`walk_grass2.log`）：surface **2**（`grass`）@ ref(40,-140) 村后坡；`walk_grass.log` 沙滩仍 0。
  - 木：board/drive 测试 surface=3；`step_wood` 见 audio agent 的 t1；stone(4) 仅代码路径（未找到合适陡坡实走点，未单测）。
  - 跳海：`drive_swim.log` → `audio: event splash (voice 1, active 2/16, gain 0.612)`。

## 7. 回归验证（`TW_WALKER=0/1`、`-View beach`、`TW_BOAT_DRIVE`）

| 用例 | 命令要点 | 结果 |
|---|---|---|
| `TW_WALKER=0`（静态 authored 机位） | `-ExtraEnv "TW_WALKER=0"`，`reg_walker0.log` | Camera eye = `-53.6 -77 4.448`（原 authored 起点）；无 `player:` 行；`colliders: 120 boxes, 74 cylinders`（仅船物理懒建表）；图像 `reg_walker0.png` 正常 |
| `TW_WALKER=1` 默认起点 | `reg_walker1.log` | `player: first-person walker at (-53.6,-77,2.828)`；Camera eye 同上；`reg_walker1.png` 与起点一致（栈道起点视角） |
| `-View beach` | `-View beach`，`reg_beach.log` | `TW_DBGVIEW beach eye = -15 -58 3 … timeOfDay 16.2`；固定相机路径不变；`check_beach_now.png` 白天正常（star 不出现；night=0） |
| `TW_BOAT_DRIVE=1` 旧手控 | `TW_BOAT_DRIVE=1;TW_KEYS=w:30-150`，`reg_boatdrive_boat.csv` / `_player.csv` | 船 ref `(64.50,36.50)` → `(64.44,43.46)`，speed 0→4.92，throttle 0.96；walker 同时在栈道走（mode 0，未上船）；旧 keysDrive 分支（含 A/D 旧符号、E moor）**代码未改**；仅当 `playerControl=true` 时让位 |
| `TW_COLLIDERS=0` | 见 §2.1 | 旧 `groundAt`/无胶囊/无桩碰撞；overboard 后仍可游泳等（`coll_rail_off`） |

并行包注意：`fish.inc` 22:30–22:42 的在途编辑一度导致 build 红（`vfade` 等，已由 m2-fish 修复）；`TW_DRIVE_TEST` 默认（无 `TW_NOFISH`）在 23:05 的 exe 上跑通，但日志仍有 `Warning: invalid primitiveset passed to osg::Geometry::addPrimitiveSet`（fish 段，不是 N8；建议 m2-fish 看一眼）。22:42 之前一次默认跳海测试曾因 fish.frag `atan2` 编译失败 + fish 段异常崩溃（`EXIT -1073741819`）；22:42 后 fish 改用 `atan` 并修复，当前默认跑法不再崩。

## 8. 未完成 / 风险 / 已知差异

1. **未移植碰撞**：程序化大石（`Rocks.js` 用 seed 散布，port 无对应实例表；强行近似会造隐形墙）、码头爬梯攀爬（`Player.js:375-409`；目前只能从码头/岸边/船边上下，不能游到梯子爬上来）、`pierCap` 横梁、房屋 annex/烟囱/柴堆/围栏/棚屋内部陈设、码头灯柱（仅 1 根广场灯柱 + 系缆桩/桩/栏杆）。`TW_COLLIDERS=0` 可回退。
2. **甲板可达范围**：console/helmSeat/traps 阻挡 + 船体 clamp；参考的前甲板阶梯（`foredeck` 三段 walkable）未做（玩家在驾驶台/舵位区与船尾甲板活动，进不到船头）。`DECK` 边界用 `sheerX-shell-0.24` 近似 `halfBreadth`（舯部误差 <5cm，船尾/船头收紧处略松）。
3. **船-岸/桩碰撞**：地形靠既有 `groundContacts` 软推；码头桩/系缆桩/近岸固体盒由新增 outline 胶囊推离；尚无“船撞房子/岩壁”的专用船体碰撞（离岸开到村里会浮在浅水/被地形托起）。`TW_BOAT_DRIVE` 的 A/D 旧符号（A=-1）与参考/玩家 A=+1 相反——按要求**保留旧行为**；玩家掌舵走参考符号（实测 D 右转 heading 减小）。
4. **相机/船的视觉差异**（非 N8）：`boatHelm`/`boatFish` 对拍中 port 水色/海面泡沫/岛体植被与参考仍有差距（并行 ocean/terrain/veg 包在改；22:50 前后水面亮暗变化明显）；`boatFish` 参考里的鱼竿/游戏层不进 M3，所以不追平。bench 用 `moored=true` 保持位置（参考解除系泊，差异只在 120 帧内微小漂移）；bench 的 `sy`/`sx` 初始偏航/`TOD` 由参考 Bench 固定为 16.2/sun，port 用默认 16.2（`-Shot` 未强制改 TOD）。
5. **1 帧延迟**：player 更新在 `twBoat::step` 之前（main 原顺序），deck/boat 相机与位置用上一帧船姿；参考也是 player→boat 顺序，行为等价；如后续要把船物理放到 player 前需评估 wake/spray 依赖（未改）。
6. **游泳贴水面**：`SWIM_EYE` + 1 帧水查询滞后 + `g_underwater` 用全局 `level`（不是局部波高）→ 贴水游泳时可能短暂出现半水下/水下后期；属 P10/post/ocean 现有语义，未在 N8 改动。
7. **提示 UI**：`s.prompt` 已写入 State/CSV（`E Board boat` / `E Take the helm` / `E Step ashore` / `E Jump overboard` / `E Leave helm  |  V camera`），HUD 绘制由 m2-shell 接（已与 shell 约定字段名/模式值）。
8. **测试脚本帧号**：`TW_BOARD_TEST` 的 348 / `TW_DRIVE_TEST` 的 422 依赖固定 dt=1/60（`--shot` 语义）；交互运行下不启用脚本。脚本瞬移到码头边是测试捷径（真实从起点走到船边需绕码头 ~100m），不改变运行逻辑。

## 9. 证据文件清单（`tmp/m2/player/`）

- 截图：`boatHelm.png` `boatFish.png`（1280×720）、`boatHelm256.png` `boatFish256.png`（2560×1267）、`cmp-boatHelm.png` `cmp-boatFish.png`（并排）、`board_deck.png` `board_helm.png` `board_chase.png` `board_ashore.png`、`drive_chase.png` `drive_helm.png` `drive_swim.png`、`coll_house_on.png` `coll_house_off.png`、`coll_rail_on.png` `coll_rail_off.png`、`reg_walker0.png` `reg_walker1.png` `reg_beach.png` `reg_boatdrive.png`、`walk_beach_audio.png` `walk_swim_audio.png` `walk_grass*.png`、`bench_view_boatHelm.png`、`helm_test_alias.png`。
- CSV/日志：`board.csv` `drive.csv` `coll_house_on/off.csv` `coll_rail_on/off.csv` `reg_boatdrive_boat.csv` `reg_boatdrive_player.csv` `audio_walk.csv` `audio_swim.csv` `audio_drive.csv` `walk_swim.csv`；对应 `*.log`（含 `colliders:`/`player:`/`audio: event` 行）。
- 构建日志：`tmp/m2/player_build.log`。
