# M2 / task-27 — N5 生命收尾（ShadowBlobs / 鸟落栖 / 鲸 escort / AirMotes）

日期：2026-12-14 23:39 – 2026-12-15 00:22 ／ 执行：m2-life2
构建：`BUILD OK exe=3,096,576 B 2026-12-15 00:06:16`（含 lead 的 TW_PROF/TW_VSYNC/TW_NODB 拆分与 main 显式 advance/eventTraversal/updateTraversal/renderingTraversals；基准 HEAD `586fa839`；**本任务改动未 commit**，见 §7.7）
写入范围：新建 `shadowblobs.inc` + `assets/shaders/tidewater/shadowblobs.{vert,frag}`；改 `birds.inc`、`shorebirds.inc`、`crabs.inc`、`tidewater_main.cpp`（仅 life 段：include/log/create/begin/commit）、`tunables.inc`（仅 life 变量）；**未改** airmotes / whale / boat / ocean / post / shaderlib / shadow_map / fish / terrain / veg / village / player / shell / audio。slick 按与 m2-boat2 的约定保留原样（他本次不接管；`whale.inc`/`whalewake.frag` 未动）。

---

## 1. 结论一览

| 项 | 结果 | 证据 |
|---|---|---|
| **① ShadowBlobs（P0）** | ✅ 新建 `shadowblobs.inc` + `shadowblobs.vert/frag`：一个 instanced draw（capacity 160，uniform 数组 ×2，`gl_InstanceID`；与 shorebirds/crabs 同一 OSG 无 BIND_PER_INSTANCE 方案）。premultiplied black（`GL_ONE, GL_ONE_MINUS_SRC_ALPHA`，rgb=0、alpha=遮挡），深度测试 ON / 不写深度 / 不接收阴影，贴地 +1.2cm、跟随地形坡度（dh/dx, dh/dz）；太阳方向拉伸 `reach=min(height·|L.xz|/max(L.z,0.12), 4r)`、AO 随高度淡出、距相机 55→80m 淡出、夜间 ×0.4、真实太阳落山后无 sun 项——均按 `reference/src/world/wildlife/ShadowBlobs.js`。对象：**418 蟹池中当帧在相机附近且可见的 ghost/hermit（参考半径/高度/暗度公式）、21 岸鸟、4 只沙滩栖停鸥 + 低飞土地区域鸟（扩展，见下）**；`TW_SHADOWBLOBS=0` 回退（不建节点、不产生 blob）。 | beach 960 A/B：**47 px 改变 / maxΔ38**（对象小、距离远，符合参考物理尺寸：sanderling r=0.06 m、crab r≈0.03 m）；近景 A/B：gulls2 **788 px / maxΔ55**、shore2 **885 px / maxΔ64**、crabs4 **438 px / maxΔ61**（`tmp/m2/life2/*_on/off/diff.*`）；`beach_on.life.csv`：`# shadow blobs n=48 dropped=0`（4 kind3 + 21 kind2 + 23 kind0）；`beach_off.log`：`contact shadow blobs: TW_SHADOWBLOBS=0`；2560 A/B：beach 261 px、palms 18 px、village 114 px、**aerial 0 px（逐像素不变）**，fps 无回归（§3.2） |
| **② 鸟落栖/惊飞（P1）** | ✅ 参考 `Birds.js` 的 approach → land → perched 以简化形式移植：每只鸥/鹈鹕记住**自己的 home perch**（`px,py,pz`，不再乱选空位）；惊飞/restless 后 7–13 s（鸥）/9–16 s（鹈鹕）返航，先到 home 下风 10 m、高 3 m 的进场点，再 1.5 s 弧线下降落回；walker 距 home < 17.5 m（鸥，=参考 FLUSH·2.5）/13.75 m（鹈鹕）时中止进场。`TW_NOREST=1` 回旧行为；`TW_BIRDS=0` 关 33 只；33 只计数不变。 | `tmp/m2/life2/bird_rest2.life.csv`（walker 在沙滩鸥前 5.4 m 触发，随后后退到 ~20 m）：f30 四只沙鸥全部 `s2`(takeoff)；f90–180 `s0`(fly)；f900 `g8/g9/g10=s12`(approach)；f1200 `g9=s13`(land)；**f1590 三只沙鸥 `s1`(perched) 回到原坐标 `(31.03,-48.70) (35.55,-48.03) (27.90,-48.69)`**，g7 进入 S_CIRCLE（s3，10–30 s，之后同样会返航；本次 28 s 窗口内仍在盘旋）。`birds: 33 (15 gulls, 4 terns, 9 pelicans, 5 frigatebirds), 13 perched/resting, 20 aloft, 1 dynamic draw`。截图 `bird_rest2_1/8/14.png`、`bird_rest*.png`（walker 视角，落回时相机在 20 m 外，鸥约 10 px）；`TW_NOREST` 对照见 §4 |
| **③ 鲸 escort / 鱼验收（P1）** | ✅ `TW_WHALECAM=10,200,-1.0;TW_FISHLOG=1`（capture frame 300）：**escort 2 群 18 尾 + remora 1 群 4 尾全部 active**；`fish visible 21–22 on screen / 22 in range`，样本 `fish jack (escort) ndc=… pos=…` 在鲸头/胸鳍/腹侧；`Fish: 18 species, 62 groups, 1996 individuals` 与 18 种 mode 分布不变；`tools/fish_check.exe --no-dump` → **PASS**（62 行/1996 尾/30 字段 0 token diff）。未改 fish 代码/资产。 | `tmp/m2/life2/whale_escort.log`（L119–120、L177–199）、`whale_escort.png`（水下鲸+尾鳍周围鱼群/幼鱼/吸盘鱼）、`tmp/m2/life2/fish_check.txt` |
| **④ AirMotes 遮挡（P2，可选）** | ⚠️ 未改 `airmotes.inc/vert/frag`（保持 3000 计数与现有行为）。现状核对：该层已具备**逐像素深度遮挡**（透明 pass bin 21，`GL_DEPTH_TEST=ON`，在 opaque 深度之后绘制，被地形/建筑挡住）、近相机淡出（0.12–0.5 m）、水面以下剔除、日/夜密度与太阳仰角衰减；**未加**逐粒子 shadow cascade/云影/地形遮挡（参考的 `sunShadowCascadeHard`+`cloudsShadow`+`terrainSunShadowAt`）。可留作后置：把 `applyShadowUniforms` 绑到 airmotes StateSet，在 vertex 里用 `sampleShadow(p, up, sunDir.z)` 调 sun 项（约 12 tap × 12000 顶点/帧），本次因时间/与 shadow2 的 hill_shadow 接口并行而暂缓。 | `airmotes.inc` L61–73/98–101（未改）；日志 `air motes: 3000 quads (2904 motes, 48 seeds, 48 gnats), 12 m box` 不变 |

---

## 2. 改动清单（file:line）

### 2.1 新建 `shadowblobs.inc`（约 250 行）+ shader
- `shadowblobs.inc`
  - `:32` `CAP=160`；`Blob{x,z,groundY,radius,height,darkness,sx,sz,kind}`；`begin()/add()/commit()/count()/dropped()/logBlobs()`。
  - `:64` `add(x, z, radius, height, darkness, kind)`：内部用 `islandHeight(x,z)` 取地面高度，中心差分（e=0.6 m）取 dh/dx、dh/dz——与参考“记录里带 ground position/slope”等价，调用方只给水平位置，保证和沙面/地形网格同一表面。
  - `:88` `create(parent)`：`TW_SHADOWBLOBS=0`/`showShadowBlobs=false` → 直接返回 NULL（不建节点）；单位 quad（x=侧向、z=沿影方向），`setNumInstances(0)` 起步；`createProgram("shadowblobs.vert","shadowblobs.frag")` + `applyCommonUniforms`；`GL_BLEND ON`、`BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA)`、`Depth(LEQUAL, 0, 1, false)`、`CULL OFF`、`RenderBin 4`（opaque/ocean(bin3) 之后、spray(5)/wake(6) 之前）；uniform 数组 `aBlob`/`bBlob`（各 160×vec4，DYNAMIC）。
  - `:181` `commit()`：`aBlob=(world x, world y(horizontal z), ground z, radius)`、`bBlob=(height, darkness, slopeX, slopeZ)`（shader 世界 = OSG 世界：x, y 水平, z 向上）；`setNumInstances(count)`。
  - `:205` `logBlobs()`：`# shadow blobs n=… dropped=…` + 每 blob 一行（kind: 0 ghost crab / 1 hermit / 2 sanderling / 3 bird），进 `TW_LIFELOG`。
- `assets/shaders/tidewater/shadowblobs.vert`：按参考公式生成 quad 世界位置（shadow 方向/拉伸、坡度跟随、+0.012 m）；输出 `vBlobUV/vBlobInfo(radius,reach,darkness,height)/vBlobWorld`。
- `assets/shaders/tidewater/shadowblobs.frag`：`ao=exp(-2.2q²)·0.55`（高度 0.5–2.2 m 淡出）、`sun=exp(-1.6c²)·0.6·step(0,twRealSunDir.z)`（真实太阳落山即关）、`alpha=max(ao,sun)·darkness·((1-twNight)·0.6+0.4)·distFade`；`fragColor=(0,0,0,alpha)`（premultiplied black）；`distFade=1-smoothstep(55,80,|world-eyePos|)`；`discard` a<0.002。

### 2.2 `shorebirds.inc`（`:390-402`）
- 上传循环内：`if (!b.flying) twShadowBlobs::add(b.x, b.z, 0.06·k, 0.06·k, 0.85, 2)`（参考 `Shorebirds.js:118-122`：站立时半径/高度 0.06·baseScale、暗度 0.85；飞起无 blob；`k=lifeBig?25:1`）。

### 2.3 `crabs.inc`（`:643-650` ghost、`:658-664` hermit）
- ghost：`radius=scale·0.0375`（= 体长×0.75；`scale=size/0.05 m×距离淡出`）、`height=scale·0.05·(lift+0.12)`、`darkness=smoothstep(0.35,0.8,out)`；仅 `scale>0.005`（可见/在绘制的蟹）加——参考 `Crabs.js:186`。
- hermit：`radius=scale·0.04`、`height=scale·0.05·0.45`、`darkness=0.9`——参考 `Crabs.js:195`。418 个 burrow 中实际只对当帧近处/出洞的 20–30 只加，不逐个画 418。

### 2.4 `birds.inc`
- `:46` State 增 `S_APPROACH`（12）、`S_LAND`（13）；`Bird.canRest`（有 home perch）。
- `:233` 前向声明 `homeBusy/stepReturn`；`:253`、`:263`、`:479` 给 11 只鸥/2 只鹈鹕置 `canRest=1`。
- `:679` `stepReturn()`：approach（home 下风 10 m、高 3 m，7.5 m/s，16 s 超时；`homeBusy`=walker 距 home < `flush·2.5` 时中止）→ land（1.5 s 二次弧线、yaw 对准、收翅/flap 淡出）→ 落回 home 置 S_PERCH、timer=25–85 s。
- `:300/307/526` 起飞时按 `birdRest` 置返航计时（鸥 7–13 s、鹈鹕 9–16 s；`TW_NOREST` 则 26 s 仅作 rest，不再返航）；`:329` S_FLY 里计时到点且不在 home 2.5×flush 内 → S_APPROACH；`:548` 鹈鹕 S_FORAGE 同理。参考 `Birds.js:479-600`（perched/takeoff/fly/approach/land）与 `:889-1069`（pelican）。
- `:739` `addShadowBlobs()`（扩展，参考本身不给鸟 blob）：`S_PERCH` 且离地 <0.45 m（4 只沙滩鸥）→ r=0.20、h=max(alt,0.10)、dark=0.58；非栖停且**在岛上/沙滩上空 alt∈(0.35,6) m** → r=0.14+0.03·alt、dark=0.55·sstep(6,1.5,alt)（AO 在 shader 里随高度淡出）；rail/轮舱栖停跳过（接触影应落在甲板/顶棚，需 deck 高度查询；且码头结构自身已有 shadow-map 投影）；水面上的鸟交给海面 shadow map。
- `:1061` step 末尾调用 `addShadowBlobs()`。

### 2.5 `tidewater_main.cpp`（仅 life 段；改前重读）
- `:2426-2430` `#include "shadowblobs.inc"`（在 birds/shorebirds/crabs 之前）。
- `:2472` `twLifeLog` 追加 `twShadowBlobs::logBlobs(g_lifeLog)`。
- `:4052-4054` `twShadowBlobs::create(root.get())`（在 `twCrabs::create` 之后；不依赖 `want("birds")`，`TW_ONLY` 不含 birds 时蟹/岸鸟仍有影）。
- `:4802` `twShadowBlobs::begin()`（`twBirds::step` 之前）；`:4815` `twShadowBlobs::commit()`（`twCrabs::step` 之后）。

### 2.6 `tunables.inc`（仅 life 变量）
- `:180-181` `bool showShadowBlobs=true; // TW_SHADOWBLOBS=0`、`bool birdRest=true; // TW_NOREST=1`。
- `:448-450` env：`TW_BIRDS`（= `TW_NOGULLS` 别名）、`TW_SHADOWBLOBS`、`TW_NOREST`。
- `:727` 面板 Shore life 增 `Contact shadows` 开关。

---

## 3. ShadowBlobs A/B 与 2560 验收

> 所有 A/B 均为同一 exe、相邻两次 shot（固定 dt / T0=0.26 / capture frame 120；`TW_SHADOWBLOBS=0` 为唯一变量）。diff 工具 `tmp/m2/life2/diff.cjs`（threshold Δ>4/255，24-bit BMP），原始图 `*_off.bmp_0.bmp` / `*_on.bmp_0.bmp`，热图 `*_diff.png`。

### 3.1 960×540 定向 A/B
| 场景（`-Eye` 本地世界 x,水平y,向上z,target…） | 改变像素 | 最大通道差 | 改动区域 | 备注 |
|---|---|---|---|---|
| `-View beach`（默认沙滩视角） | 47（0.009%） | 38 | (172,320)-(912,345) 沙滩带 | 21 岸鸟 + 近处蟹；物理尺寸小/远，符合参考 |
| 沙鸥近景 `33,-55.5,3.2,33,-48.4,0.45` | 788（0.152%） | 55 | (138,261)-(779,337) | 4 只沙滩鸥的 AO+太阳影；`gulls2_diff.png` |
| 岸鸟近景 `-22,-49.5,2.6,-22,-44.6,0.35` | 885（0.171%） | 64 | (236,235)-(908,339) | 21 只 sanderling；`shore2_diff.png` |
| 蟹近景 `-15,-58,2.0,-15.86,-56.92,1.0`（`TW_SEQ_START=30`） | 438（0.084%） | 61 | (454,10)-(711,249) | 1.4 m 处 ghost crab（r≈4.4 cm）+ 远处蟹/鸟；`crabs4_diff.png` |
| 低机位（1.1 m）`32,-55,1.1,33,-48,0.55` / `-22,-50,1.1,-22,-44.5,0.35` | 105 / 210 | 27 / 52 | 鸥/岸鸟脚下 | 低视角时贴地影被压成细线（物理正确）；**这两张里海面是黑的，与 blob 无关（on/off 海面一致），见 §7** |

- `TW_SHADOWBLOBS=0`：`beach_off.log` 打 `[Tidewater] contact shadow blobs: TW_SHADOWBLOBS=0`，无 `blob,` 日志；ON/OFF 除 blob 外逐像素相同（diff 只落在上述区域）。
- 计数：`beach_on.life.csv` `# shadow blobs n=48 dropped=0`：kind3=4（4 沙鸥）、kind2=21（岸鸟）、kind0=23（可见 ghost；hermit=0 当帧）；`TW_LIFE_BIG`/`TW_NOBIRDS`/`TW_NOCRABS` 时对应类别自动消失；capacity 160，未 drop。
- 低飞鸟影：在 palms/aerial/village 的 2560 life log 里可见 kind3 > 4（飞出沙滩的鸥在岛上低空 <6 m 时叠 sun shadow）；见 §3.2。

### 3.2 2560×1267 白天四视角 A/B 与性能
数值来自 `tmp/m2/life2/day/` 的 `*_on/off.log`、`*_on.life.csv`、`*_diff.bmp`（`diff.cjs`，Δ>4/255）。四视角均为同一 exe 相邻两拍 ON/OFF；并行 agent 同时 build/shot，fps 有 ±几 fps 抖动（见注）。

| view | ON steady fps | OFF steady fps | blob 数（kind0/1/2/3） | 改变像素（Δ>4） | 最大Δ | 区域 (x0,y0)-(x1,y1) |
|---|---|---|---|---|---|---|
| beach | 42.47 | 42.30 | 48（0=23, 2=21, 3=4） | 261（0.008%） | 68 | (538,744)-(2297,812) |
| palms | 44.54 | 44.15 | 48（0=23, 2=21, 3=4） | 18（0.001%） | 40 | (707,575)-(1905,771) |
| village | 40.78* | 41.16* | 49（0=23, 1=1, 2=21, 3=4） | 114（0.004%） | 164 | (252,703)-(2501,1124) |
| aerial | 40.26** | 38.02** | 25（2=21, 3=4） | **0** | 0 | — |

\* village 第 3 对按 **OFF→ON** 顺序复测：40.78 vs 41.16（差 1%）；前两对按 ON→OFF 顺序得到 ON 38.46/36.68 vs OFF 43.89/43.68，顺序反测后差异消失 → 是并行负载/顺序噪声，不是本层开销。
\*\* aerial 第 2 对复测 ON 40.26 vs OFF 38.02（ON 反而更快）；第 1 对为 36.47 vs 41.26。aerial 视角下所有 blob 距相机 >80 m，被 shader `distFade` 完全淡出，**ON/OFF 像素完全相同（0 px）** → 2560 aerial 指标逐像素不变。

- 2560 下变化量都很小且只落在 blob 所在像素：beach 261 px（沙滩带 y 744–812，sanderling/蟹）、palms 18 px、village 114 px 为前景沙地上的蟹/岸鸟小点（投影核对：8 个 ghost crab blob 在 17.7–28.3 m、屏幕 px 257–2173 / y 704–945；最大Δ164 = 17.7 m 处 r=4.6 cm 蟹影压亮沙）；没有整帧亮度/色调变化。
- `aerial` 的 0 px 是**预期**：2560 俯瞰相机到沙滩 >200 m，参考的接触影在同样距离也是亚像素；地面/沙滩在 aerial 中逐像素不变（也验证了本层不污染其它指标）。
- 2560 基线对照（旧记录）：beach 23.64 s/0.7501、pier 35.31/0.4588、village 40.11/0.3805、aerial 36.13/0.2940；本表是当前多 agent 并行 build 下同一 exe 的 ON/OFF 对照，不以旧 fps 作回归判据（当前 build 的 fps 受同期 post/shadow/boat 改动与并行负载影响）。

- 基线（22:10 与 23:20 记录）：beach 23.64 s / 0.7501、pier 35.31 / 0.4588、village 40.11 / 0.3805、aerial 36.13 / 0.2940（2560 旧指标）；本层只增加 1 个 instanced draw（<100 quad）与每帧 <100 次地形高度/坡度采样（约 5 次 `islandHeight`/blob），CPU 增量可忽略。
- 白天对比指标：仅 blob 落在的区域有差异（见上表）；没有整帧亮度/色调变化（ON/OFF 除 blob 外逐像素相同）。

---

## 4. 鸟落栖/惊飞：复现与 TW_NOREST 对照

```
# 惊飞→盘旋→落回（walker 起始在沙鸥旁 5.4 m，后退到 ~20 m；capture frames 100..1600）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life2/bird_rest2 -Res 960x540 -ExtraEnv 'TW_POSE=37,-54,0.35,3.14159,-0.05;TW_KEYS=s:40-330;TW_LIFELOG=D:/.../tmp/m2/life2/bird_rest2.life.csv;TW_SEQ=16;TW_SEQ_EVERY=100;TW_SEQ_START=100'
# TW_NOREST=1 对照（同 pose/keys，frames 100..800）
... -ExtraEnv 'TW_POSE=37,-54,0.35,3.14159,-0.05;TW_KEYS=s:40-330;TW_NOREST=1;TW_LIFELOG=.../norest.life.csv;TW_SEQ=8;TW_SEQ_EVERY=100;TW_SEQ_START=100'
# TW_BIRDS=0（关 33 只）
... -View beach -ExtraEnv 'TW_BIRDS=0;TW_LIFELOG=.../nobirds.life.csv'
```

**`bird_rest2.life.csv` 状态轨迹（state: 1=perch, 2=takeoff, 3=circle, 0=fly, 12=approach, 13=land）**

| frame | g7 | g8 | g9 | g10 |
|---|---|---|---|---|
| 30 | s2 (36.98,-47.76) | s2 (30.30,-48.82) | s2 (35.19,-47.87) | s2 (26.13,-49.38) |
| 180 | s0 (33.41,-31.10) | s0 (11.46,-46.42) | s0 (24.67,-34.44) | s0 (8.55,-45.72) |
| 600 | s3 (95.59,-31.11) | s0 (-44.25,-20.40) | s0 (47.84,5.27) | s0 (-42.44,-21.61) |
| 900 | s3 (72.18,-47.56) | **s12** (-8.59,-17.15) | **s12** (33.19,-5.03) | **s12** (-31.96,-36.00) |
| 1200 | s3 (63.07,-13.99) | s12 (24.32,-35.62) | **s13** (42.80,-40.76) | s12 (5.26,-40.57) |
| 1500 | s3 (97.85,-12.91) | **s1 (31.03,-48.70)** | **s1 (35.55,-48.03)** | s13 (28.70,-47.96) |
| 1590 | s3 (102.78,-23.69) | **s1 (31.03,-48.70)** | **s1 (35.55,-48.03)** | **s1 (27.90,-48.69)** |

- 三只沙鸥落回**原 home 坐标**（与 `bird_rest.life.csv`/`beach_on.life.csv` 初始值一致）；g7（id=7）返航计时到点后在 f≈600 进入 S_CIRCLE（参考同样会先盘旋 10–30 s），本次窗口内未落回，之后会走同一 approach/land 路径。
- 落回后 `S_PERCH` 的 `timer=25–85 s` 会再次触发 restless 起飞并再返航；`TW_NOREST=1` 时 S_FLY 不触发 approach，飞走后不再落回：`norest.life.csv` 末帧 f780：`g7/g8/g10=s0 (fly)`、`g9=s3 (circle)`，无 s12/s13/s1；对照 `bird_rest2.life.csv` f900–1590 出现 s12→s13→s1 并回到 home 坐标。
- `TW_BIRDS=0`：`nobirds.log` 中**无 `birds:` 行**（33 只未创建），`air motes: 3000`、`shorebirds: 21`、`contact shadow blobs` 仍在；33 只默认计数与 `birds: 33` 日志行不变。
- 鹈鹕 T-head 2 只（id 26/27）也走同一 `stepReturn`：惊飞 → forage → 9–16 s 后返航 T-head；本次 sand-gull 序列未单拍鹈鹕返航（同代码路径，风险低）。
- 局限：参考 `pickPerch` 会选任意空栖位、海滩鸥被惊后沿滩跳；本移植简化为“各回各家”。gull 的 `S_CIRCLE` 期间返航计时暂停（参考也无 mid-circle 返航），所以最坏 10–30 s 额外延迟。

---

## 5. 鲸 escort / 鱼验收

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life2/whale_escort -Res 1280x633 -ExtraEnv 'TW_WHALECAM=10,200,-1.0;TW_FISHLOG=1;TW_SEQ_START=300'
```
`whale_escort.log` 摘要：
```
Fish: 18 species, 62 groups, 1996 individuals
fish modes (18): bait 1/900, school 4/298, hover 10/180, mill 5/102, forage 10/97, pair 3/6, lurk 2/2, solo 3/3,
 patrol 3/20, cruise 2/4, glide 3/3, turtle 1/1, surface 3/6, jumper 2/16, fry 4/300, pile 3/36, escort 2/18, remora 1/4
fish group 56 pilot mode=escort n=12 home=(-0,200,-9.59775)
fish group 57 juvenile mode=escort n=6  home=(-0,200,-9.59775)
fish group 58 remora mode=remora n=4  home=(-0,200,-8.00775)
fish visible 21 on screen / 22 in range (8022 verts, 2674 tris, drawn 25, culled 0)
  fish jack (escort) ndc=(0.132,0.230) size=0.375 m pos=(-50.14,184.83,-5.47) d=17.0
  ...
fish states: active escort 2/18, remora 1/4
```
- 截图 `whale_escort.png`：水下跟随鲸（escort 相机 h=-1.0），鲸头/胸鳍/腹侧周围可见 jack 幼鱼与吸盘鱼小群（叠加 12 m 空气尘/海雪小点）；鲸体为 warp 后的可视状态。**观察**：鲸尾柄/尾鳍附近有一块很亮的青绿色高光/尾流（`whale_escort.png` 左侧），非 life 层改动（whale.frag 未改；疑似鲸 wet/specular 或 fluke 贴片在低机位下的反射，建议 lead 转给 whale/light 负责人确认，不在本任务范围）。
- `tools/fish_check.exe --no-dump` → **PASS**（`tmp/m2/life2/fish_check.txt`：bin 字节一致 / 0 float diff / 62 行 30 字段 0 token diff）。
- 未改 `fish.inc/fish.frag`、未动鱼群表/资产；whale slick 仍为原 6 顶点平贴片（boat2 确认不接管，`whale.inc`/`whalewake.frag` 未动）。
- 备注：本机 `TW_WHALECAM` 自动跟随使 eye 在鲸体上方约 1 m 内；如要做更近的 escort 特写可试 `TW_WHALECAM=6,170,-1.2` 或 `TW_FISHMODE=escort`（未再跑，时间关系）。

---

## 6. AirMotes（P2，未改）

- 维持 `3000 quads (2904 motes, 48 seeds, 48 gnats), 12 m box`，`TW_NOMOTES=1` 仍可关。
- 现有“遮挡/衰减”能力（已核对代码，未改）：`ss->setMode(GL_DEPTH_TEST, ON)`、`setRenderBinDetails(21)`（opaque 之后，逐像素被地形/建筑遮挡）；`fade` 里近相机 `smoothstep(0.12,0.5,dist)`、盒边 `edge`、水下剔除 `smoothstep(0.25,0.9,p.z-waterLevel)`；`day = 1-0.75*(1-smoothstep(-0.08,0.12,sunDir.z))` 控制日/夜密度（gnat 夜出）。
- 未做：逐粒子的太阳/云影/地形遮挡（参考的 `sunShadowCascadeHard`+`cloudsShadow`+`terrainSunShadowAt`）；不破坏现有 3000 计数的前提下，下一步可把 `applyShadowUniforms(ss)` 绑到 airmotes 并按 §1 方案在 vertex 调 `sampleShadow`，但需与 shadow2 的 hill_shadow 接口稳定后再上。

---

## 7. 未完成 / 风险 / 交接

1. **Rail / 轮舱栖停鸥仍无接触影**（参考也没有）：给 rail 上的鸥做 blob 需要甲板/顶棚高度和遮挡裁剪；当前由码头结构自身的 shadow-map 影接地。沙鸥 + 低飞鸟 + 岸鸟 + 蟹已覆盖。船/鲸仍由 shadow-map 投影（ocean 已 `sampleShadow`），未加重复水面 blob（避免与 shadow map 双暗 + 波面 z-fight）。
2. **低机位海面变黑（观察）**：`-Eye` 高度 1.1 m 的 `gulls_on/off`、`shore_on/off` 里海面是黑的（带青色条纹），ON/OFF 一致 → 与 blob 无关；3 m 的默认 beach 视图正常。怀疑与当前 ocean/post 并行改动或低机位下 ocean 的 scene-copy/反射有关，建议 boat2/post2 复核（本任务未碰 ocean/post）。
3. **鲸尾亮斑**：见 §5，疑似 whale 材质/尾流，未在本任务范围。
4. **A/B 时序噪声**：多 agent 并行 build/shot 时，不同 build 间的 sky/cloud/post 变化会把“整帧差异”混进 A/B；本报告只采用**同一 exe 相邻两拍**的 on/off 对，diff 只落在 blob 区域。2560 fps 受并行负载/先后顺序影响（village 按 ON→OFF 顺序 ON 低 5 fps，按 **OFF→ON** 复测 40.78 vs 41.16 差 1%；aerial 复测 ON 40.26 vs OFF 38.02）→ 本层无实质性能开销；建议 lead 收尾后安静环境复测一次 2560 基准。
5. **`S_CIRCLE` 延迟返航**：g7 这类进 circle 的鸥返航要等 10–30 s；如验收要求 15 s 内全部落回，可在 S_CIRCLE 里继续递减返航计时并提前退出 circle（一行改动，未做以避免偏离参考盘旋行为）。
6. **gull 落点复用 home**：`TW_NOREST` 可回旧行为；若需要“换位置落栖”（参考 pickPerch），可后续在 `stepReturn` 里从栖位表挑空位（当前每只固定 home，足够验收）。
7. **文件/构建**：基准 HEAD `586fa839`（lead 已提交 TW_PROF/TW_VSYNC/TW_NODB+HUD）；**本任务未 commit**。未跟踪新增：`osgverse/applications/tidewater_demo/shadowblobs.inc`、`osgverse/assets/shaders/tidewater/shadowblobs.{vert,frag}`（需 lead `git add`）；已修改（仅本任务部分）：`birds.inc`、`shorebirds.inc`、`crabs.inc`、`tidewater_main.cpp`（life 段 6 处）、`tunables.inc`（life 变量/面板 4 处）。工作树里其它 modified/untracked（boat/wake_sim/ocean/boat.frag、canopy/vegetation/hill_shadow/shadow_map/shaderlib/shadow_alpha、post_process/beauty/post/cloudt/haze、airmotes 未改）均为 m2-boat2 / m2-shadow2 / m2-post2 的并行改动，非本任务。无新资产/新 target。`tmp/m2/life2/` 下是全部证据（`*.log`、`*.life.csv`、`*_on/off.bmp_0.bmp`、`*_diff.png`、`day/`、`diff.cjs` + `project.cjs` 两个一次性分析脚本，未入库）。`tmp/m2/life2.md` 本报告。
8. **证据目录索引**：
   - 接触影 A/B：`beach_on/off`、`gulls2_*`、`shore2_*`、`crabs4_*`、`gulls_*`、`shore_*`、`day/{beach,palms,village,aerial}_{on,off,diff}`。
   - 鸟落栖：`bird_rest2.life.csv`、`bird_rest2_*.png`、`norest.life.csv`、`nobirds.life.csv`。
   - 鲸/鱼：`whale_escort.{png,log}`、`fish_check.txt`。
   - 日志：`beach_on.log`（`contact shadow blobs: one instanced draw, capacity 160` / `birds: 33` / `air motes: 3000` / `P10 shorebirds: 21` / `P10 crabs`）。
9. **复现**：
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life2/beach_on -Res 960x540 -View beach
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life2/beach_off -Res 960x540 -View beach -ExtraEnv 'TW_SHADOWBLOBS=0'
   node tmp/m2/life2/diff.cjs tmp/m2/life2/beach_off.bmp_0.bmp tmp/m2/life2/beach_on.bmp_0.bmp tmp/m2/life2/beach_diff.bmp
   node bmp2png.cjs tmp/m2/life2/beach_diff.bmp tmp/m2/life2/beach_diff.png
   ```
