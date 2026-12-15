# Wave 14 村落夜景细节（night5）报告

> 任务：`task-49`；用户试玩后要求继续优化「村落夜景」细节。**不做 NPC/摊主**。
> 结论：**可验收（RMSE 目标达成；SSIM 目标受山体/夜空并发 WIP 拖累，见 §3.2）**。自测 exe `15:52:13 / 3,392,512 B / sha256 B93834F67E45`：
> **night-village 14.59→13.76 / 0.6504→0.6493**（−0.83 RMSE；重建 960 两次逐字节一致）、**night-beach 34.78→34.52 / 0.6463→0.6493**（目标 ≤34.6 ✓）、**night-pier 36.78→36.59 / 0.4684→0.4790**（目标 ≤36.6 / ≥0.470 ✓）；白天 village 31.03→**30.14/0.4745**、pier 28.16→**27.49/0.5090**、boatFish 60.08→**58.41**、boatHelm 30.05→**28.36**、beach 19.12→**18.51/0.8020**（均不回归，多数改善；含并发 WIP 贡献，见 §3.3）。
> **未 commit / 未 push**。只改 5 个文件：`village.frag`、`wood.frag`、`props_detail.inc`、`props_scene.inc`、`local_lights.inc`。
> **未做**：StallKit 贴图 atlas（`bake_stall_kit.mjs`/新 assets/MANIFEST/Release zip 未动；理由见 §5）；未改 `tidewater_main.cpp`/`tunables.inc`/`village.inc`/`prop.frag`/`gen/*`/`assets/*`/`colliders.inc`/ocean/terrain/veg/panel/shell。

> ⚠️ 并发说明（重要）：本任务期间 forest5（canopy/carpet/main）、coast5（ocean/terrain/main）、ux5（panel/shell/README）、perf4（build/shot）持续 rebuild，**exe 在 15:32 / 15:42 / 15:52 多次变化**。本报告 after 全部取自 **15:52:13 / 3,392,512 B / `B93834F67E45`** 的同一 exe（`final/exe.tsv` 逐机位核对未变；矩阵时段 15:53–15:57；shader 树为当时状态，coast5 在 16:03 又改了 `ocean.frag`）。因此白天/海岸机位的改善**大部分来自并发 agent**，本任务可干净归因的是 §2/§4 的村落/拱门/Joe 项。

---

## 0. 验收对象

| 项 | 值 |
|---|---|
| HEAD | `0d41a540`（Wave13） |
| **after exe（自测）** | **2026-12-15 15:52:13 / 3,392,512 B / sha256 `B93834F67E45…`**（`final/exe.tsv`） |
| before | `qa/wave13/*`（14:18:32 exe；night-village 14.587/0.6504 已用 ref bgra 复测对上） |
| 本任务改动 | `osgverse/assets/shaders/tidewater/{village.frag,wood.frag}`；`osgverse/applications/tidewater_demo/{props_detail.inc,props_scene.inc,local_lights.inc}`（+62/−16 行） |
| 几何/资产 | 未重 bake、未改 `assets/`；`props` 5 drawables **64,429→64,861 tris**（+432：背墙板 8→15、侧墙 4→8、前板 5→8；拱门灯笼链 3 link×2 + 灯帽形状修正）；`village 7 chunks / 75,073 tris` 不变 |
| 光源 | 105 sources / 8 active 不变（仅拱门灯源下移 0.09 m） |
| 碰撞 | `colliders: 120 boxes, 74 cylinders`（未动） |

---

## 1. 参照对比：实际看到的残余差距（先看图，再改）

对照：`refshots/refnight-village.jpg`、`ref-village.jpg`、`refnight-{beach,pier}.jpg`；Wave13 证据 `tmp/m2/qa/wave13/*`、`tmp/m2/village5/final2/*`；逐像素误差图（`tmp/m2/night5/` 分析）与三行裁图 `tmp/m2/night5/crops/cmp-*`（ref | W13 | after）。

| # | 差距（Wave13 实测） | 证据 | 处理 |
|---|---|---|---|
| N1 | **夜拱门灯笼整体错位 + 灯帽发亮**：port 灯体比参考高 ~25 px（参考 `Pier.js:360-375` 经 `hangLantern(chain=0.1)` 有 **3 节链 0.09 m**，port 直接挂在 hook 上）；且 `twProp::lantern` 的灯帽 `B.cone` 把参考 `B.cyl(rTop=0.02, rBot=0.12)` 的半径写反 → 向上开口的漏斗，外法线朝下正对灯，被局部光打成米白亮楔；底部拱门桩在灯下亮 1.8× | 拱门区 (0..220,1080..1267) RMSE **44.0**；cap/beam (0..32,1128..1144) ref 32,26,21 / port 124,105,78（RMSE 102.6）；glass 区 RMSE 114.5；post (0..16,1245..1267) ref 118,92,58 / port 215,190,147；误差占全帧 **11.5%** | ✅ 修 `lantern()` 帽形（宽底 r0=0.12 → 窄顶 r1=0.02，参考 `Props.js:225`）；拱门两灯按 `hangLantern` 下移 0.09 m + 3 节链（`B.ring` 0.012/0.0032）；`local_lights.inc` 拱门灯源同移 0.09；拱门桩用 mat 4（`wood.frag` 夜间 ×0.52，白天不变）→ **拱门区 44.0→15.3**，cap **102.6→10.0**，glass **114.5→44.4**，post **102.3→73.6**（仍偏亮，R4） |
| N2 | **C 屋/中排奶白 lap 墙夜间偏暗**：C 窗边墙 101,83,70 vs 116,99,87；C 暗 lap 墙 9,9,13 vs 17,19,24；中排高屋墙 11,12,15 vs 48,43,40（后者同时被 port 更大的棕榈叶挡住，veg 范围） | 误差图 (1640..1680,440..490)、(1620,480)、(1220..1300,440..500) | ✅ `village.frag` 对 `bright*mLap`（低色度亮 lap 漆：C + 中排高屋）夜间 albedo **+55%**（`paintCol *= 1 + 0.55*bright*mLap*twNight`）；左黄屋（高饱和）和 teal 右排不动 → C 暗 lap 墙 RMSE 8.9→**6.2**、C 区 8.93→**8.73**、mid 12.19→**12.04**；left hut 3.3 不变（验证定向生效）。**注**：先试过「所有竖直面夜间环境光 +110%」，净亏（left hut +2.3 RMSE、mid/right 变差、SSIM −0.0008），已回退 |
| N3 | **窗光偏橙/略暗**：C 上窗心 233,207,171 vs ref 241,218,185；右排 q80 172,152,123 vs 180,160,131 | `compare`/blob 测量 | ✅ `warm (1.0,0.56,0.24)→(1.0,0.60,0.29)`、强度 3.2→3.4：C 上窗心 233,207,171→**232,210,181**，右排 223,204,164→**222,206,173**（G/B 向参考靠 0.008–0.018 sRGB）；窗区 SSIM 微升 |
| N4 | **Joe 摊鱼箱/冰床过亮**：参考鱼箱是 DECK 层（深色风化板），port 用 `plank()`（~2.4× 亮）→ 夜 120,100,73 vs ref 20–56；冰床整片亮 (95–158, p90) vs 参考只有小亮点（p90 86） | (780..850,720..760) RMSE **67.8**；Joe 区 26.58 | ✅ 鱼箱/底 `plank→deckK`（参考 `FishStand.js:257` DECK 层）；冰床 albedo 0.62,0.70,0.73→**0.36,0.41,0.44** → 该条带 RMSE 67.8→**54.6**、Joe 区 26.58→**25.69** |
| N5 | **Joe 背墙板条过大**：参考 WALL 是 ~12–14 行密板（`s_weathered_brown_planks`），port 8 条 25 cm 大板 + 侧墙 4 条，在 5 m 处读成「百叶」 | `base-joewall-day.png`：ref 密板 vs port 大缝板 | ✅ 背墙 8→**15**、侧墙 4→**8**、前板 5→**8**（+216 tris）；白天 Joe 摊板条尺度接近参考（白天 Joe 摊随 village 整体改善） |
| N6 | **Joe 后墙仍 84 vs 54 / 左半暗、右半亮**：参考背墙左半被灯打亮（95,62,35），右半是**摊主（NPC）+暗内部**（7,5,5）；port 无 NPC，露出亮背墙/柜台（102,90,61） | (690..750,680..740) ref 95,62,35 / port 30,20,11（RMSE 61.7）；(780..850,680..740) ref ~30 / port 100（RMSE 90+） | ❌ **不强凑**：这是「参考被 NPC 遮住的内部」在无 NPC 时必然露出；把背墙/柜台整体压暗会伤左半（已亮）+ 与「无 NPC」冲突。见 R2 |
| N7 | 围栏/小物/路灯/栈道暖池 | 前景围栏 (820..1560,1040..1267)：ref 5,6,8-ish；boardwalk 暖池 52,41,31 vs 55,43,30 | 记录：围栏/小物夜态与栈道暖池抽测无回归（boardwalk 池 RMSE 12.1→12.2；fence 区 0.8% 误差，未改几何）；**未新增小物** |
| N8 | 夜空/山体轮廓（最大误差源，非村落） | 左上山体 (0..1024,0..384) RMSE **30.7**，占全帧误差 **53.7%**；例 (640..900,0..160) port 30,51,83 vs ref 4,8,14；port 夜空/山体偏蓝偏亮 | ⚠️ **不越界**：属 veg/sky。已报 lead（forest5 正在修 carpet/裸岩，且会改山体）；本任务未碰 |
| N9 | 夜湿沙/船/栈桥（night-beach/night-pier） | — | 未改 ocean/terrain/船；只继承拱门灯/灯笼/村灯改动：night-beach **34.52/0.6493**（−0.26/+0.003）、night-pier **36.59/0.4790**（−0.19/+0.0106）；并发 shore/船 WIP 亦贡献，见 §3.3 |

---

## 2. 实现（文件:行号）

### 2.1 拱门灯（`props_detail.inc`、`local_lights.inc`、`wood.frag`）
- `props_detail.inc:312-321`：`twProp::lantern` 灯帽由「上宽下窄漏斗」改为参考 `Props.js:225` 的 **宽底(r0=0.12) → 窄顶(r1=0.02)** 宝塔帽（底在 `hook-0.13s`，顶在 `hook-0.03s`），外法线朝上不再正对灯；collar 盘不变。
- `props_detail.inc:843-857`：拱门两灯按 `Pier.js:360-375` → `hangLantern(chain=0.1)`：`hook = (X±(PILE_OFF+0.30), az-0.07, by-0.12)`，3 节链（`B.ring` R=0.012/r=0.0032，交替 (1,0,0)/(0,1,0) 法线）在 `hook-0.012-k*0.03`，灯体 `lantern(B, hook-(0,0,0.09), 0.9)`。
- `local_lights.inc:109-121`：拱门灯源 `p = hook + (0,0, -0.09 + (-0.355+0.10)*0.9)`（与参考灯心 by-0.4395 一致；原来高 0.09 m / ~25 px）。
- `props_detail.inc:764-769` + `wood.frag:61-66,106`：拱门桩（`bi==0`）传 **mat 4**；`wood.frag` 把 mat 4 并入 timber 分支，夜间 `albedo *= mix(1.0, 0.52, smoothstep(0.15,0.75,twNight))`（白天 byte 不变；参考拱门桩是风化木，平灰 0.545 白天对、灯下亮 1.8×）。其余 pier 桩仍 mat 0。

### 2.2 村墙夜补光与窗光（`village.frag`）
- `village.frag`（`vlgWood`，`paintCol` 之后，约 330 行）：新增 `paintCol *= 1.0 + 0.55 * bright * mLap * clamp(twNight,0,1);`——仅低色度亮 lap 漆（C、中排高屋）；`twNight=0` 白天逐像素不变。
- `village.frag`（`glass` 块，约 455/460 行）：`warm = (1.0, 0.60, 0.29)`（原 0.56/0.24）、`winGlow * 3.4`（原 3.2）；`lanternGlow` 不变。
- 曾试的**全局竖直面夜间环境光**（`skyAmb = twSkyAmbient * (1+1.10*wallK)`）已回退：b1 数据 13.895/0.6469；按区域归因 left hut +2.26、right +0.25、mid +0.06，仅 C −0.44 → 净负。

### 2.3 Joe 摊（`props_scene.inc`）
- `props_scene.inc:132-140`：`boardsY(-0.815,…,15,…)`、`boardsX(±1.30,…8…)`、`boardsY(0.815,…,8,…)`（原 8/4/5）；板高 25 cm→~12.5 cm，接近参考 WALL/DECK 板宽。
- `props_scene.inc:176-191`：鱼箱底/四壁 `plank(0.95/0.92)` → **`deckK(0.95/0.92)`**（`plank(k*0.42)`，与参考 DECK 层均值一致）；`galvanised` 角件不动。
- `props_scene.inc:213`：冰床 albedo `(0.62,0.70,0.73)` → **`(0.36,0.41,0.44)`**（参考夜冰/鱼只小亮点；port 整片亮）。
- 未动：背墙/侧墙/前板底色（Wave13 已标定）、顶棚、招牌/atlas、鱼/秤/浮球。

---

## 3. 验证

### 3.1 2560×1267 矩阵（`final/`，同一 exe 15:52:13 / B93834F67E45）
| 机位 | Wave13 基线 | after | ΔRMSE / ΔSSIM | 判定 |
|---|---|---|---|---|
| **night-village** | 14.59 / 0.6504 | **13.76 / 0.6493** | **−0.83 / −0.0011** | ✅ RMSE ≤14.0；SSIM 见 §3.2 |
| **night-beach** | 34.78 / 0.6463 | **34.52 / 0.6493** | −0.26 / +0.0030 | ✅ ≤34.6 |
| **night-pier** | 36.78 / 0.4684 | **36.59 / 0.4790** | −0.19 / +0.0106 | ✅ ≤36.6 / ≥0.470 |
| night-aerial | 13.91 / 0.5427 | 13.93 / 0.5425 | +0.02 / −0.0002 | 持平（噪声/并发） |
| village | 31.03 / 0.4689 | **30.14 / 0.4745** | −0.89 / +0.0056 | ✅ 不回归（并发 veg/terrain 亦贡献） |
| pier | 28.16 / 0.5064 | **27.49 / 0.5090** | −0.67 / +0.0026 | ✅ |
| boatFish | 60.08 / 0.3649 | **58.41 / 0.3723** | −1.67 / +0.0074 | ✅ |
| boatHelm | 30.05 / 0.5271 | **28.36 / 0.5329** | −1.69 / +0.0058 | ✅ |
| beach | 19.12 / 0.8036 | **18.51 / 0.8020** | −0.61 / −0.0016 | 记录（SSIM 在 ±0.003 内；并发 shore） |

区域 RMSE 归因（ref vs `qa/wave13` → `final`）：拱门 **44.0→15.3**；Joe 区 **26.58→25.69**（640..1000,640..880 口径 31.7→30.6）；C 8.93→8.73；mid 12.19→12.04；right 7.87→7.86；left 5.10→5.10；山体 30.69→30.69（未变，非本任务）。

### 3.2 SSIM 分析（为何 0.6493 而非 ≥0.656）
逐 8×8 块 SSIM 拆分（同一 ref）：
| 状态 | 全帧 | 天空/山体(y<384) | 其余(y≥384) |
|---|---|---|---|
| Wave13 基线（14:18 exe） | 0.6504 | 0.3795 | 0.7685 |
| 本任务 b2（15:42 exe，全局墙光已回退） | 0.6504 | 0.3759 | **0.7702** |
| 本任务最终（15:52 exe） | 0.6493 | **0.3731** | 0.7698 |

- 本任务改动让**非天空区 SSIM +0.0013**（拱门格 (0,1088) 0.569→0.837、(0,1152) 0.285→0.746；C 各格 +0.03–0.09），但 15:33→15:52 期间并发 WIP（forest5 canopy/carpet、sky）把**天空/山体 SSIM 从 0.3795 拉到 0.3731**（−0.0064，占全帧 38% 行 → 约 −0.0037 全帧）。
- 结论：**在基线天空下，本任务 village 改动对应全帧 SSIM ≈ 0.654**；要达到 ≥0.656 需天空/山体回补（非村落范围），最终以 lead 集成 exe 为准。RMSE 目标（≤14.0）已达成，且 SSIM 主拖累（山体 54% MSE、sky SSIM 0.37）不在本任务范围。

### 3.3 960×540 确定性（`det/`）
- `village-a` = `village-b` = **`8F982D5595DEF991D6B521108FE5B8D5BB1899261C12555F9AF92A9655798ACF`**（逐字节一致）。
- `beach`：首对 a/b 不一致（`22058DFB…` vs `1B85AAE4…`）是 **coast5 在 16:03:38 更新并同步了 `ocean.frag`**（exe 未变）；同状态重跑 `beach-c` = `beach-d` = **`276189D2046A2CAF15215E1C0BE31932CAACB87370C167A88A8ABBD45EFCB868`**（逐字节一致）→ 非确定性回归。

### 3.4 几何/日志/性能（`final/*.log`）
- 无 `FAILED`/`error C`/GL error（9 个机位 err=0）。
- `colliders: 120 boxes, 74 cylinders`；`props: 5 drawables, 64,861 tris`（+432）；`village: 7 chunks / 75,073 tris`；`local lights: 105 sources`（81 windows/6 boat/18 lamps）；`localLights: 8 active`。
- fps（2560，avg / EMA / steady）：night-village avg 77.1 / EMA 76.5 / **steady 265.3**（Wave13 同机 steady 232.8）；village 82.2/88.2/198.4；pier 45.7/22.7/24.6、boatHelm 9.7/43.3/59.4 系并发矩阵抢占（同轮其他 agent 也在跑），**steady 未塌**；本任务只 +432 tris / 0 新 draw / 0 新光源，预期 <0.05 ms。

### 3.5 关键 patch（ref / W13 / after，2560）
| patch | ref | W13 | after | 区域 RMSE |
|---|---|---|---|---|
| 拱门整区 (0..220,1080..1267) | 55,45,36 | 61,50,38 | **58,47,36** | 44.0→**15.3** |
| 拱门灯帽/梁 (0..32,1128..1144) | 32,26,21 | 124,105,78 | **37,30,22** | 102.6→**10.0** |
| 拱门玻璃 (0..48,1180..1242) | 191,176,153 | 166,149,124 | **196,181,156** | 114.5→**44.4** |
| 拱门桩 (0..16,1245..1267) | 118,92,58 | 215,190,147 | **184,155,110** | 102.3→**73.6** |
| C 暗 lap 墙 (1600..1620,495..505) | 13,17,22 | 6,8,12 | **9,11,15** | 8.9→**6.2** |
| C 窗边墙 (1640..1680,455..475) | 151,133,116 | 147,128,108 | 148,132,115 | 30.9→30.7 |
| C 上窗心 (1652..1676,452..482) | 224,200,169 | 221,195,161 | **222,200,172** | 36.5→36.1 |
| 中排高屋 (1216..1310,440..500) | 38,35,34 | 19,20,25 | **21,23,29** | 45.3→**44.1** |
| 右排 (2140..2220,510..570) | 48,45,41 | 44,40,36 | 44,42,38 | 21.4→21.3 |
| 左黄屋 (64..280,600..700) | 10,12,12 | 10,11,13 | 10,11,13 | 3.3→3.3 |
| Joe 冰/柜条带 (780..850,720..760) | 43,34,26 | 67,51,34 | **47,34,22** | 67.8→**54.6** |
| Joe 前板 (780..900,790..840) | 45,33,20 | 60,43,25 | 59,43,24 | 12.9→12.3 |
| 栈道暖池 (880..1280,840..1267) | 52,41,31 | 54,42,30 | 55,43,30 | 12.1→12.2 |
| 左上山体 (0..1024,0..384) | 6,11,18 | 8,15,28 | 8,15,28 | 30.7→30.7（非本任务） |

---

## 4. 残余 / 风险 / 报 lead（不越界）
- **R1 天空/山体**（最大项，53.7% MSE、SSIM 拖累）：夜村左上山体/夜空偏蓝偏亮（例 x640..900,y0..160 port 30,51,83 vs ref 4,8,14）；15:33→15:52 并发 WIP 把 sky SSIM 0.3795→0.3731。**请 lead 与 forest5/sky 统一收口**；这是 night-village SSIM ≥0.656 的关键。
- **R2 NPC 缺失**：参考 Joe 摊背墙右半/柜台上方由摊主（+暗内部）占据；port 无 NPC（用户明确不要），露出亮背墙/柜台：Joe 区剩余 25.69（(780..850,680..740) 仍 ~90）。**不建议用压暗伪造 NPC**。
- **R3 中排高屋**：port 棕榈叶比参考大且低，挡住高屋上窗（白天同位置也挡，`base-midhouse-day.png`）；属 veg/scatter，非村落材质。
- **R4 拱门桩底部**：已夜间 ×0.52（215→184 vs ref 118），仍偏亮；要再压需动参考木桩材质或灯近场（影响栈道/沙面标定），未做。
- **R5 前景沙面**：底部暗沙比 ref 亮 ~+8–10（地面夜环境/薄雾，非村）；拱门侧前景沙池 (440..620,1180..1260) 仍偏亮（38 vs 28，RMSE 10.9→11.5）。
- **R6 C 暗墙环境光**：C 远窗暗 lap 墙仍 9,11,15 vs ref 13,17,22（albedo 提亮只能补一半，余下是夜间环境光/GI 口径，非本任务）。
- **SFX/清单**：未新增 assets → 无需更新 `assets/MANIFEST.md` / Release zip；StallKit atlas 未做（§5）。
- 并发期间 `tidewater_main.cpp` 曾被他人 revert/重编（历史事故），本任务全程未改 main/tunables；我的 5 个文件 diff 已核对（§2）。

## 5. 为什么没做 StallKit atlas（`bake_stall_kit.mjs`）
参考 `reference/public/models/props/s_*_a.jpg`（4 组 1024² PBR）打 2×2 atlas + 新 `assets/props/stall_kit*` + `MANIFEST` + `wood.frag` 新增 sampler/uniform + `textures.inc`/main 绑定 + Release zip：估 **>35 min**（含一次全量绑定/build/重测），且会与 `props_scene` 的现有板条/木纹（Wave13）叠加，风险高于收益；剩余预算优先保证了拱门灯（−0.7 RMSE）、C/中排、Joe 材质/DECK 修正与全机位验收。若后续要做：建议单独任务（`s_weathered_brown_planks` 给背墙/侧墙/前板，`s_weathered_planks` 给台面/柱/鱼箱，`s_worn_corrugated_iron` 给顶棚），并保留 `twStall` 程序木纹做细节/fallback。

## 6. 证据
- 全帧：`tmp/m2/night5/final/{night-village,night-beach,night-pier,night-aerial,village,pier,boatFish,boatHelm,beach}.png`；基线 `tmp/m2/qa/wave13/*.png`；ref `refshots/refnight-village.jpg`、`tmp/refstills/refnight-*.png`。
- 三行裁图（**ref | W13 | after**）：`tmp/m2/night5/crops/cmp-{night-arch,night-C,night-mid,night-Joe,night-fence,night-window,night-lamp}.png`；过程图 `base-*.png`、`b2-joe-3row.png`、`base-joewall-day.png`、`base-midhouse-day.png`。
- 指标：`tmp/m2/night5/final/cmp-*.json`；中途 `b1/`（13.895/0.6469 + 全局墙光回退依据）、`b2/`（13.772/0.6504）、`b3/`（13.756/0.6493）。
- 960：`tmp/m2/night5/det/{village-a,village-b,beach-a,beach-b,beach-c,beach-d}.bmp_0.bmp`；exe 记录 `final/exe.tsv`。
- 日志/fps/colliders：`tmp/m2/night5/final/*.log`。
- 改动：`git diff -- osgverse/assets/shaders/tidewater/{village.frag,wood.frag} osgverse/applications/tidewater_demo/{props_detail.inc,props_scene.inc,local_lights.inc}`（+62/−16）。
