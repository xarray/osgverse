# M1-D 植被（m1-veg）报告

范围按 lead 确认的分工：**m1-veg2** 负责 palm / young palm / broadleaf / banana 路径与 `palm.*`；**m1-veg** 负责 V1 canopy（配色 0.85 / 透光乘 sunL / 阴影分组）、V2 蕨类（frond 几何 + 42–58 m fade + 出 casters）、V3 沙丘草（密度/高度/sea-oats/creeper/flower/tier fade），并协助 `vegetation.inc` 里 buildBroadleaf 的调用参数。`hexColor()` sRGB→线性、canopy near 朝向修复、palm 路径与 palm impostor 由 m1-veg2 完成（朝向修复已在 `109b2189`）。报告中的 beach/palms 对比也含 m1-light / m1-sky-post / m1-terrain2 / m1-veg2 的同期改动，不能全部归因于植被。

最终 exe：`build/verse/bin/osgVerse_Tidewater.exe` **21:57:44**，Build OK；shaders 已同步到 `build/verse/shaders/tidewater/`。临时 `[DBG]` stderr 打印已全部删除；保留 `TW_NOFERNS=1` 作为蕨层二分开关。

---

## 1. 改动清单（file:line）

### V1 冠层配色 / 透光 / 光照
- `canopy.inc:285-289`（已进 `109b2189`）：`buildTile` 把 bake 的 Y-up 坐标当 z-up 读，near 树全部"躺倒"（树冠高度变成地面纵深，只剩 impostor 立着）。改为 `ly = p[1]`（Y-up）、`lz = p[2]`，并按 `twWorldX=-x` 镜像 local x / normal。**这是 forest 从"稀疏贴地暗块"变成直立密林的主因。**
- `canopy.frag:51-55`：共享 `vegCanopyLeafColor`（shaderlib，属 sky/post 包）仍是 P13 的 0.70 饱和；在其后按 `mix(luma, c, 0.85/0.70)` 还原参考的 **0.85**（去饱和保持 luma，可精确还原）。`canopy_imp.frag:31-47` 新增本地 `twImpColor()` 做同样还原，impostor 与 near 一致。
- `canopy.frag:97-113`、`canopy_imp.frag:147-161`：透光项从"无光照 tint"改为参考 `vegTranslucency` ×**阴影后的太阳色** `sunL = sunColor * sh * (1-nightK)`；直射里的重复 `* cs` 去掉（M1 `sampleShadow()` 已含 cloud shadow，`twCloudInShadow=1`）。`nightK = smoothstep(0.02, 0.18, -sunDir.z)`（不依赖当时被写反的 `twNight`；m1-light 已修 main 的 `twNight`，两者现在等价）。
- 未动 `canopyGain = 2.2`（`canopy.inc:194,222`）：在 m1-light 当前基光下，最终叶/沙亮度比 1.05–1.15×参考（见 §2），2.2 仍落在参考附近；m1-light 标定完基光后应重新复核（见 §4）。

### V2 蕨类（reference `PlantGeometry.buildFern` + `VegMaterials` fern 分支）
- `vegetation.inc:282-446`：新增 `FernVert` / `FernTemplate`；`addFernFrond()` 按参考 `addFrond`（origin 0.05 m，segs 4，cross 1，bendPow 1.2，Lf 0.75–1.25 m，leafAngle 1.35，droop 0.12+0.2s，curl 0.08，minWidth 0.012）；`buildFernTemplate()` 用 mulberry32(3) 生成参考的 **9 条羽状 frond**（金角螺旋，a=0..1：长/仰角/下垂/扭转），180 verts / 144 tris；`buildFern()` 按记录 yaw/scale 实例化（含镜像与旋转、法线变换）。
- `vegetation.inc:525-563`：`buildFerns()` 单独成组（`Tidewater_Ferns`）；按参考 understory 近查询半径 **66 m**（`UNDER_FERN_FADE[1]+8`）只构建近处蕨（village/palms/beach 镜头 66 m 内只有 2–5 株，forest 近景 316 株；全岛 44 551 株×144 tris 会到 6.4 M tris）；非 caster。
- `fern.vert`：`vegPlantDeform` crown 分支（s² 阵风弯曲 + bounce + 小叶 flutter，绕根长度保持）；**`UNDER_FERN_FADE [42,58]`** 把整株缩到根上（≥58 m 消失），与参考 `vegLodScale/fernFade` 一致。
- `fern.frag`：参考 fern mask（`pinN=26` 圆羽片、亚像素加宽、中脉 `t<0.035`）+ 参考调色 `0x345c20→0x55802c`（乘 0.85–1.1 每羽片随机、背面 ×(0.74,0.8,0.84)）+ 透光 0.3 × sunL；无旧卡片 `atlasRepeat`/边缘 fade/`MATERIAL_GAIN`。
- 旧 `buildFern` 的 3 张 ~0.5 m 叶簇卡片（会投方块影）删除；`fern.frag` 不再用 leaf atlas。
- **崩溃修复**：`addFernFrond` 原先在填 `grid[k]` 的同一轮算法线、读尚未填充的 `grid[k+1]`（k=0 时 `grid[1]` 为空 vector → 越界读 0xC0000005，导致所有 `want("palm")` 场景在 `buildFerns` 崩溃）。改为两轮：先填满整片 wing 再统一算法线；`buildFern` 的模板索引补 `vbase`（同 tile 多株不再指向第一株）。

### V3 沙丘草 / 地被（reference `GrassField.js`）
- `tidewater_main.cpp:1501-1860` 重写 `createGrass()`：改为**启动相机为中心**的静态 sward（参考是相机跟随；固定机位每条视线的草都在眼前），`g_grassFocus = eyeRef`（`tidewater_main.cpp:3060`）。
  - 参考分布：**6 clump/m² × 7 叶**（`CLUMPS=384/8m cell`、金角方位、lean/h/curve/base 公式），按 `duneF = dune/(dune+meadow)` 混合；presence 用参考 `mix(meadow, min(dune*1.1,1), duneF)`（旧实现四 mask 相加，dune/meadow 重叠处约 1.7× 过密，已修）。
  - 高度：参考 `grassH` 公式（meadow 0.7–1.3 m 起伏、dune 0.2–0.9 m、`lushH/jit/density` 因子）。参考 0.45 倍步长：<45 m 7 叶（tier 0,0,1,1,2,2,2），45–95 m 只建 2 条 tier-0 叶，95–160 m 稀疏 2 叶尾；每叶 4 行（0/0.3/0.62/1）+ 尖点 = 7 verts/5 tris（参考 `PatchBuilder.blade`），法线 = side×tangent。
  - **sea oats**：12 slot/64 m²（mask.b），3 杆（<60 m）/1 杆 + 8/3 个下垂 panicle（参考 `[0,0.3,0.6,0.85,1]` 的穗几何、hq/oatH 公式），金褐 palette。
  - **beach creeper + flower**：28 slot/64 m²（mask.a，28 m 内），12 段 runner ribbon + 每段 notched 叶 fan(7) + 每株 1 朵 10 瓣花（参考 notched/petals outline、magenta→white）。
  - 顶点属性：`color=(root xyz, hf)`、`uv=(across, kind*4+tier, duneF)`；`grass.vert` 用 root 做参考 tier fade（tier2 11–17 m、tier1 36–45 m、tier0 每叶 cut 62–87 m、oat 36–45 m、creeper/flower 11–17 m）绕根缩放 + 参考阵风场/相位/flutter/stiff；`g_grassFocus` 起点 = 相机。
- `grass.frag`：参考 palette（`MEADOW` 5 色 + dune base/tip 0x5d6232/0x7f8a40/0xb8ab6c/0x9aa452 + oat stalk/head + vine + flower）、根部 AO 0.32→1、枯叶比例、中脉、阵风 sheen、透光（`back^4 * 0.3`）× sunL；meadowTone 用 173 m/47 m 的 `twNoise` 近似参考 detail fbm；**无** `MATERIAL_SAT/GAIN`、**无**旧 `grassBlade` 贴图。
- `grass.frag`/`grass.vert` 不再采样 `grassBlade`，state 只保留 `applyCommonUniforms`。

### 其它
- `plant.frag/fern/grass/canopy` 统一 `nightK = smoothstep(0.02, 0.18, -sunDir.z)`；`sampleShadow` 含云影后直射不再乘 `cs`。
- `vegetation.inc:581-589`：按 m1-veg2 确认调大 broadleaf 调用（BANANA 1.90/12、MONSTERA 1.00/6、ELEPHANT 1.25/6、HELICONIA 1.05/5、STRELITZIA 0.90/4）。
- `canopy.inc` 未改 `canopyGain`；`buildShadowProxy()` 仍保留但未挂（见 §4）。

---

## 2. 验收指标（2560×1267，`tools/shot.ps1 -View ...`，`tmp/m1/veg/final-*.bmp_0.bmp`）

`tmp/m1/veg/metrics.mjs`：leaf = 绿主导像素（G>R+3, G>B+2, G>18），sand = 暖亮像素（R>G>B, R>120, G>100），L/S = 叶均值亮度 / 沙均值亮度；green = 全帧绿色覆盖。参考为 `tmp/refstills/ref-*.bgra`。

| 视图 | 指标 | 参考 | 基线 (19:15, 旧 exe) | 最终 (21:57) | 终/参 |
|---|---|---|---|---|---|
| beach (16.2) | 叶均值 / 沙均值 / **L/S** | 144.4 / 199.5 / **0.724** | 174.9 / 198.7 / 0.880 | 153.0 / 201.4 / **0.760** | 1.05 |
| | 叶像素绿色覆盖 | 1.53% | 2.75% (1.80×) | 1.19% (0.78×) | |
| | full RMSE / SSIM | — | 27.63 / 0.5997 (M0) | **25.47 / 0.7548** | |
| palms (9.5) | 叶 / 沙 / **L/S** | 79.0 / 221.3 / **0.357** | 88.4 / 223.0 / 0.396 | 91.2 / 222.3 / **0.410** | 1.15 |
| | 绿色覆盖 | 14.27% | 8.27% (0.58×) | 13.07% (0.92×) | |
| | full RMSE / SSIM | — | 42.19 / 0.6283 (19:33 仅朝向修) | **40.02 / 0.6270** | |
| village (15.5) | 叶 / 沙 / **L/S** | 62.2 / 199.7 / **0.311** | 81.7 / 198.9 / 0.411 | 68.2 / 205.6 / **0.332** | 1.07 |
| | 绿色覆盖 | 13.65% | 13.63%（但 fg 草 7.92% vs 2.81%） | 19.62%（fg 5.27%） | 1.44 |
| | full RMSE / SSIM | — | 40.68 / 0.3308 (19:15)；40.52 / 0.3954 (19:33 朝向修) | **40.14 / 0.3806** | |

说明：
- 审计里"叶/沙 0.40 vs 0.62"是另一种 ROI/阈值（beach_refcam 机位）；本表是同一脚本在 `-View` 机位上的**同口径前后对比**：beach 叶相对沙从 1.22× 参考 → **1.05×**，palms 1.11→1.15×，village 1.32→1.07×（基线与最终都含全局曝光/光照差异）。
- palms 的绿色覆盖 0.58×→0.92× 主要来自 canopy 朝向修复 + 新 palm 冠层（m1-veg2）+ grass；beach/village 的 RMSE/SSIM 还受 post/sky/terrain/light 同期改动影响；village SSIM 在 19:33 到 21:57 之间随基光/棕榈偏亮波动（delta 从 -6.7 变 +2.2,+6.0,+3.6），需要 m1-light 标定后复核。
- 日志证据：`final-village.log` `Grass: 102135 blades in 35331 tufts, 250 sea-oats, 109 creepers (focus -62,-62)`；`final-palms.log` `Grass: 81367 blades in 33090 tufts, 205 sea-oats, 2 creepers (focus 30,-58)`；`v2-forest.log` `Ferns: 316 frond plants (9 fronds each) in 7 tiles, 56880 verts, 45504 tris (near query 66 m, fade 42-58 m; no shadow casting)`、`Grass: 127160 blades in 54918 tufts, 89 sea-oats`。dune 区按 mask 0.29–0.36 折算 ≈ **11–13 叶/m²**（6 clump/m² × 7 叶 × 0.3），与参考同源公式；旧实现为 2.5–3.1。
- 4× 近景：`tmp/m1/veg/v2-forest.png`（1600×900，`TW_EYE=-40,-185,12.3,-40,-235,30`）：蕨从"平铺方块+方块阴影"变为 9 条羽状 frond 丛，地面无方块影；森林树冠直立。
- 对照图：`tmp/m1/veg/{base,canopyfix,final}-{beach,palms,village}.png`；对比 json/png 由 `tools/ref_capture/compare.mjs --port ...` 可复现。

复现：
```
powershell -File tools/shot.ps1 -Out tmp/m1/veg/final-beach -Res 2560x1267 -View beach
powershell -File tools/shot.ps1 -Out tmp/m1/veg/final-palms -Res 2560x1267 -View palms
powershell -File tools/shot.ps1 -Out tmp/m1/veg/final-village -Res 2560x1267 -View village
powershell -File tools/shot.ps1 -Out tmp/m1/veg/v2-forest -Res 1600x900 -Eye "-40,-185,12.3,-40,-235,30"
node tmp/m1/veg/metrics.mjs palms tmp/m1/veg/final-palms.bmp_0.bmp
node tools/ref_capture/compare.mjs --view palms --port tmp/m1/veg/final-palms.bmp_0.bmp
```

---

## 3. 未完成 / 风险（明确后续）

1. **树冠投影未挂（V1 的 canopy shadow proxy / casters）**：`canopy.inc` near 仍在 nonCasters；`vegetation.inc::buildShadowProxy()` 仍无人调用。原因：`shadow_map.inc` 的 depth-only pass 没有 alpha test，把 near 叶片卡片直接放 casters 会给整张卡片投实心方块影（比蕨卡片更糟）；正确做法是**实心低模树冠 proxy**（每棵 3 个椭球/团，按 32 m tile 与 near tiles 一起动态加减，挂到 casters），只让近处树投影。本次时间不足未做（需要改 canopy.inc + main caster 段并 A/B，约 1–1.5 h）；因此 beach 的沙面长棕榈影/树影仍缺，village 山坡无树影。建议 M1 收尾或 M2 优先补。palm 当前也在 nonCasters（m1-veg2 因同样无 alpha-test 自遮蔽问题移出）→ 棕榈长影也缺，可用同类 proxy（树干 + 稀疏 frond 条带）或给 shadow pass 加 alpha test。
2. **canopyGain=2.2 未重新标定**：见 §2，当前叶/沙比 1.05–1.15×参考；m1-light 基光定稿后需复核（可能回 1.8–2.0 或改 1.0 配合曝光）。
3. **草是"启动相机为中心"的静态网格**：不是参考的相机跟随 8 m cell 实例化；自由飞行/行走离开起点 ~160 m 后无草；固定机位/再启动正常。`TW_DBGVIEW` 每条视图各自启动进程，所以验收视图正确。若要做成运行时相机跟随，需按 8 m cell 分块并在 frame loop 增量重建（参考 `GrassField.update`）。
4. **蕨只构建 66 m 内**：与参考 near query 一致，但同样是"启动相机"静态；forest 视图正常（316 株），beach/palms/village 几乎无蕨（参考这些机位 66 m 内也只有 2–5 株）。参考的 understory 还含 young palm（m1-veg2 的 addPinnateFrond 已在 palm 组，未做 120–140 m fade/按相机裁剪）。
5. **creeper/flower 数量少**：village 109、palms 2、forest 0——受 mask.a（vine）本身稀疏 + 28 m 半径限制；参考 creeper 也是 near-only，但若要在 village 前景更明显可放宽半径/补 slot。
6. **palm impostor**：m1-veg2 已修 `g_palms` 填充/billboard 尺寸，`TW_BILLBOARDS=1` 出 `Palm impostors: 231 quads`；默认仍 false（atlas 用初始 sun 捕获，92 m 外成片发绿、视觉不如 mesh），且 near/far 无参考的 120 m 交叉溶解；建议保留 mesh 或后续按参考 `buildPalmFar` 做几何 far LOD。`canopy` 缺参考 2600–2800 m 远 fade（当前 VEG_THIN 140–320 m 稀疏）。
7. **creeper v1 的 `u/t` 与草色**：草色略偏黄绿/亮（village 前景），主要受基光与 `MEADOW` 近似（用 `twNoise` 代替 detail fbm）；等 terrain/light 定的草地色调统一后可再对齐。
8. 本次未改 `terrain.frag` 的林下地表门控（P1-5，属 terrain 包）；forest 近景地面仍是浅沙/草皮混合，与参考的深色林下 litter 差异明显。

---

# 附：m1-veg2 子报告 — palm / young palm / broadleaf / palm impostor

（本附录由 m1-veg2 追加；正文 §1–§3 为 m1-veg 的 ferns/grass/canopy 报告。两套指标脚本 ROI/阈值不同：正文用 `tmp/m1/veg/metrics.mjs`（绿主导+暖亮沙），本附录用 `tmp/m1/veg2_metric*.cjs`（G>R+6∧G>B+6 的叶像素 + 固定 ROI 沙）。结论方向一致：叶/沙 0.36–0.46，处于参考 0.35–0.40 的同量级。

环境：HEAD `109b2189` + 各 agent 未提交工作区；**exe 22:04:12 build 绿**（`build/verse/bin/osgVerse_Tidewater.exe`，2862592 B，与 21:59:52 同尺寸；含本附录全部 palm 改动 + m1-veg/m1-light 改动）；本附录 final2 截图摄于 21:57:44 构建（palm 代码与后续构建相同），基线摄于 21:00 构建。**未 commit**。（m1-village-mat：village assets 15 文件已还原/完整，22:04 exe 14/14 maps 加载；之前的 0xC0000005 已确认为 buildFerns 越界，已修。）

## A. 我改的文件

| 文件 | 改动 |
|---|---|
| `tidewater_main.cpp` | `addTrunk` 重写（参考 `palmRadius`、`uv=(a,y,0)`、`color=(H,seed,0,t)`）；新增 `addPinnateFrond`（参考 `PlantGeometry.addFrond`：2 翼 × segs × cross、V 形翼、逐顶点网格法线、`uv=(s,t,matId=1)`、`color=(fseed,age,Ll,s)`）；旧条带更名 `addStrapFrond` 给 pandanus（matId 4）；`addPalmTree` 重写为参考 18 frond 参数（含 2 条垂死）；`applyFoliageStates`：`shadowDisable 1→0`；caster 段把 `createPalms()` 从 `casters` 移到 `nonCasters`。 |
| `vegetation.inc` | `hexColor()` 精确 sRGB→线性；`buildPalm` 填 `g_palms`（base/height/variant）；`buildYoungPalm` 改参考 8 fronds（`addPinnateFrond`，Lf 1.7–2.6·s，冠基 0.35s+(0.10−0.15a)s）；palm SS `lodNear = TW_BILLBOARDS ? vegLod : 0`。 |
| `impostor.inc` | `ImpostorAtlas::rigHeight[4]`；billboard 按真实 H 只纵向缩放（`kx=1`, `ky=(H+3.5)/(rigH+3.5)`）。 |
| `palm.frag` | 全重写：线性 `twHex`；`vegPalmBark` 移植；`vegPlantMask` 95 小叶 + `vegPlantAlbedo` frond 调色；broad 去 grade×0.78；strap 旧贴图；透光 `vegTranslucency`×`sunColor*sh*(1−night)`；直射不重复 `*cs`；`nightK` 本地；删除 `MATERIAL_SAT 0.72/GAIN 1.15`、`bark×0.52`、无阴影 `+skyIrr*0.55`。 |
| `palm.vert` | 未改（`vUv`/`vColor`/`vHeight` 语义沿用）。 |
| broadleaf 调用 | m1-veg 代改：BANANA 1.90/12、MONSTERA 1.00/6、ELEPHANT 1.25/6、HELICONIA 1.05/5、STRELITZIA 0.90/4。 |

未改：shaderlib/shadow/atmosphere/post/ocean/terrain/village/wood/props/fish；canopy.*/fern.*/grass.*（m1-veg）。

## B. V1 配色 / 透光

- 参考：`VegNodes.C()`（线性化）；`VegMaterials.vegPlantAlbedo` 0x728c33→0x445f27→0x69702f、褐尖、垂死、叶脉；`vegPlantMask` 95 小叶；`vegPalmBark`；`vegTranslucency` + `lighting.js:429`（`translucency*lightColor`，`lightColor=sunColor*shadow*cloud`；强度 0.3 叶 / 0.2 broad）。
- **twNight 反向 bug**：`twApplyAtmosphere()` 原 `smoothstepf(-dir.z(),0.02,0.18)` 参数序反 → 白天 `twNight=1`：`(1−twNight)` 直射清零、meter `maxClamp` 白天被压到 2.0（整帧偏亮）。已报 m1-light/lead，lead 在 main:688 修正；植被 shader 用本地 `nightK=smoothstep(0.02,0.18,-sunDir.z)`（等价）。实测：仅把 palm 的 `(1−twNight)` 改为 `nightK`，crown 绿通道 44→116。
- **cloud shadow 重复**：m1-light 已把 cloud shadow 折进 `sampleShadow()`（`twCloudInShadow=1`）；palm/fern/grass/canopy 直射与透光不再乘 `cs`。
- 指标（`tmp/m1/veg2_metric2.cjs`，叶=G>R+6∧G>B+6；ROI 见脚本；palms: 冠右上/沙下；village: 山坡/沙下；beach: 左树/沙下）：

| 视图/文件 | 叶 mean RGB | 叶像素占比 | 叶 G/B | 沙 mean RGB | 叶/沙 G 比 |
|---|---|---|---|---|---|
| ref-palms | 72/89/35 | 38.3% | 2.54 | 237/228/209 | 0.39 |
| base-palms（21:00，旧 palm） | 80/104/61 | 37.2% | 1.70 | 239/233/220 | 0.45 |
| veg2-palm3-palms（新 palm，旧 light，1280） | 87/116/35 | 50.7% | 3.31 | 233/223/202 | 0.52 |
| **veg2-final2-palms**（2560） | **77/104/29** | **49.4%** | **3.59** | 234/225/204 | **0.46** |
| ref-village | 61/74/41 | 19.0% | 1.80 | 222/209/182 | 0.35 |
| base-village（21:00） | 65/84/49 | 21.2% | 1.71 | 224/214/196 | 0.39 |
| **veg2-final2-village**（2560） | **53/74/29** | **30.5%** | **2.55** | 218/208/189 | **0.36** |
| ref-beach | 71/81/64 | 1.7% | 1.27 | 217/199/166 | 0.40 |
| base-beach（21:00） | 62/76/47 | 0.7% | 1.62 | 222/209/185 | 0.36 |

解读：palms 蓝通道 61→29（参考 35），G/B 1.7→3.6（参考 2.5），叶占比 37%→49%（参考 38%），叶/沙 0.45→0.46（参考 0.39）——从"蓝灰暗绿"回到参考黄绿，叶面积/覆盖恢复；不是简单加亮（SAT/GAIN 已删，palette 为参考线性值）。补翼网格法线后 G 比从 0.52 降到 0.46。village 叶/沙 0.36≈参考 0.35。沙绝对亮度在 palms 视角与参考一致（234/225/204 vs 237/228/209）；beach 视角沙仍偏亮属 m1-terrain/m1-light。

## C. V4 棕榈几何

| 项 | 旧 | 现在（参考 `PlantGeometry.js:80-176,230-328`） |
|---|---|---|
| frond 数 | 22–30 | **18**（2/5 叶序） |
| 长 | 2.6–4.5 m | `(3.8+1.5·smooth(0,0.45,a))·(0.88+0.24rand)` ≈ 3.3–5.3 m |
| 宽 | 0.52–0.84 m 单条带（贴图 6 小叶/tile） | 2 翼 × 0.23·Lf ≈ 1.0–1.2 m/侧（95 小叶/侧，程序 mask、V 形、叶尖渐短） |
| 垂死 frond | 无 | 2 条 hanging（elev≈−1.05..−1.30、age=1、黄化/枯褐） |
| 姿态 | 平面扇形 | rachis `elev−bend·sm^bendPow`、`bend=0.55+1.15a+rand·0.4`、twist/roll、attachY=0.32−0.5a、origin 0.14 m |
| 法线 | 全 frond `Nup` | 翼网格有限差分（朝上侧；两翼外倾） |
| 树皮 | 贴图×0.52 | `palmRadius` + `vegPalmBark` 程序化（环痕/裂纹/地衣/湿基/根/boot） |
| 叶色 | vColor/frondRef+SAT/GAIN | 参考 age/iv/per-leaflet/褐尖/叶脉 |

young palm：8 fronds（原 5–7），Lf `(1.7+0.9a)(0.85+0.3rand)s`、elev 1.35−0.8a、bend 0.6+0.7a、leafLen 0.21Lf、droop 0.25+0.4age+0.2s、冠基 0.35s+(0.10−0.15a)s。pandanus 走 `addStrapFrond`（旧贴图，matId 4）。

`Vegetation`（palm/young/broadleaf）：**261k → 510k tris**、485k verts；`Ferns` 独立（forest 316 株/45.5k tris；palms 5 株）。

## D. broadleaf / banana（V4 部分）

仍共用 `buildBroadleaf`→`addBroadLeaf`（6 段弧形条带 + `leafBroad`，matId 2）；本次去 grade、×0.78、每丛叶片数/长度提到参考量级（见 A 表）。`veg2-final2-forest.png` 可见成丛大叶，`veg2-final2-palms.png` 棕榈带下有大叶层（旧图裸沙）。**未移植**参考 `buildBanana/buildMonstera/...` 的假茎/叶柄/花/死叶/风撕裂与 `vegBroadShape/vegBroadAlbedo`、`BROAD_FADE/BANANA_FADE`（P1-1，L）——建议 Phase B 与 `buildPalmFar` 一起做。

## E. palm impostor（V5）

- `buildPalm` 填 `g_palms`（231）；`rigHeight[4]`；billboard 只纵向缩放（之前整体 `H/rigH` 把 13 m 棕榈拉成 ~25 m 绿墙）；palm `lodNear` 与 `TW_BILLBOARDS/vegLod` 联动。
- `TW_BILLBOARDS=1`：日志 `Palm impostors: 231 quads, cells 13.8 x 13.8 m`，不崩（`veg2-final-palms-imp.png`）。
- **默认仍 false**：92 m 外 billboard 成连续亮绿带、与近景 mesh 明度/色相不连续；atlas 由 rig 启动时用初始太阳/`shadowDisable=1` 捕获。参考的 palm 远 LOD 是 `buildPalmFar` 几何 + `CANOPY_FAR`，不是 billboard；建议保持全网格或后续实现 `buildPalmFar`。

## F. 阴影分组（与正文 §3.1 一致，P1-4 留 gap）

`casters` = terrain + props + boardwalk + village + boat；`nonCasters` = grass + ferns + palms/young/broadleaf + canopy impostors；canopy near 仍在 nonCasters；**canopy shadow proxy 最终未挂**（正文 §3.1）。原因：depth-only shadow pass 无 alpha test；palm frond 进 casters 会自遮蔽成黑团（crown 26/44/18）并投实心卡片影。palm `shadowDisable=0`，接收地形/village 的影；**palm/canopy 的长叶影仍缺**。后续：shadow pass 加 alpha-cutout（参考 `vegPlantMask`/`vegCanopyMask`）或 shadow-only 节点，再把 palm 移回 casters。

## G. 复现 / 截图

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/veg2-final2-palms -Res 2560x1267 -View palms
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/veg2-final2-village -Res 2560x1267 -View village
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/veg2-final2-forest -Res 1280x633 -Eye "-40,-185,12.3,-40,-235,30"
node tmp/m1/veg2_metric2.cjs tmp/m1/veg2-base-palms.bmp_0.bmp tmp/m1/veg2-final2-palms.bmp_0.bmp
node tmp/m1/veg2_metric3.cjs
```
截图（`tmp/m1/`）：`veg2-base-{palms,village,beach}.png`（21:00 基线）、`veg2-palm3-palms.png`（新 palm/旧 light，1280）、`veg2-wing-palms.png`（翼法线 1280）、**`veg2-final2-{palms,village}.png`（2560）**、**`veg2-final2-forest.png`（1280）**、`veg2-final-palms-imp.png`（TW_BILLBOARDS=1 1280）。参考：`refshots/ref-{palms,village,beach}.jpg`、`tmp/refstills/ref-*.bgra`。调试截图/日志已清理；`veg2_metric*.cjs` 保留供复算。

## H. 遗留（m1-veg2 侧）

1. foliage 阴影缺（见 F）；2. broadleaf 假茎/叶柄/花与 fade（见 D）；3. `buildPalmFar` 远 LOD；4. palm 风仍为世界 x 双正弦（参考 `vegPlantDeform` 未移植）；5. 树皮 height 法线为贴图近似、9.5 h 机位树干相对偏暗（相机侧 ndl≈0.225）；6. canopyGain=2.2 待 m1-light 基光定稿后复核；7. 绿/蓝比 3.6 vs 参考 2.5（palm）略偏饱和，可随旧叶/褐尖比例微调（勿再用全局 sat/gain）；8. 未 commit。
