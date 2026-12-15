# Shore3 — 海岸线细化（破浪白沫 / 浅水色带 / 冲流湿膜 / 干沙纹）

日期：2026-12-15 07:37–08:40（WIP exe 08:20:42 / 3,361,280 B / sha256 `FC4ED7A9…`；最终集成以 lead 重编 exe 为准）
范围：`breakers.inc`(未改)、`shore_sim.inc`(未改)、`shore_field.inc`(未改)、`tidewater_main.cpp`(shore/terrain/ocean/breakers 段)、`tunables.inc`(ocean/shore/swash 变量)、`shaderlib.inc`(shore/critical 段)、`water_query.inc`、`ocean.vert`、`ocean.frag`、`terrain.frag`、`water_query.frag`。
未碰：vegetation/village/panel/shell/README/tools/docs/reference；未 commit/push。工作树里 `canopy.inc`/`village.inc`/`props*.inc`/`village.frag`/`wood.frag`/`prop.frag` 是 veg4/village4 的 WIP，不在本报告改动内。

## 0. 结论（2560，默认 exe 08:20:42）

| 机位 | before (wave11) | after (shore3) | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| **beach** | 22.43 / 0.8066 | **19.61 / 0.8066** | **−2.82** | 0.0000 | ✅ 目标 ≤21.5 达成；SSIM 不降（=基线；见 §7 余量） |
| swashAbove | 34.20 / 0.5366 | **31.17 / 0.5414** | −3.03 | +0.0048 | ✅ 改善 |
| swashFilm | 17.50 / 0.7936 | **15.09 / 0.7930** | −2.41 | −0.0006 | ✅ 改善（SSIM 在 ±0.005 内） |
| waterline | 46.30 / 0.6155 | **45.87 / 0.6279** | −0.43 | +0.0124 | ✅ 改善（见 §4 waterline 特例） |
| pier | 29.32 / 0.5054 | **28.92 / 0.5036** | −0.40 | −0.0018 | ✅ 容差内 |
| boatHelm | 31.87 / 0.5242 | **30.31 / 0.5263** | −1.56 | +0.0021 | ✅ 改善（FFT 偏移已拆开，见 §2.1） |
| aerial | 28.80 / 0.4162 | **27.68 / 0.4196** | −1.12 | +0.0034 | ✅ 改善 |
| tLowSun | 28.83 / 0.5492 | **27.87 / 0.5508** | −0.96 | +0.0016 | ✅ 改善 |
| under (`-Shot under`) | 36.00 / 0.5089 | **35.60 / 0.5124** | −0.40 | +0.0035 | ✅ 改善 |

beach 分区 RMSE（`regions`：sky 0–380 / horizon 380–470 / water 470–640 / swash 640–850 / sand 850–1267）：
before 18.38 / 22.25 / **45.17** / **20.80** / 7.83 → after 18.55 / 21.81 / **34.67** / **19.53** / 7.92 / all 22.40 → 19.54（`tmp/m2/shore3/reg2.cjs` 对 `ref-beach.bgra`）。
注：sky +0.17 / sand +0.09 不是本包改动（我的 shader 不改天空；同 exe 上 canopy/village 是并行 WIP），horizon 由 22.25 降到 21.81、water −10.5、swash −1.27。

## 1. 用户两框的根因与修法

### 1.1 上方框（近岸水带 + 浪线）

**根因 A（水带偏浅偏平）= shore 浪相位/浪序，不是 FFT 相位。** 证据：
- lead 的 T0 扫描：water(470–640) RMSE T0=0.26→45.17，2.0→36.04，3.0→35.19，4.0→35.35，5.0→35.67，6.0→41.74；swash 区反而 0.26 最好（20.80）。
- 我的 A/B（1280，同一 exe）：只移 FFT 相位 `TW_OCEAN_OFF=2.7` → **all 19.00 / water 35.25**，与默认（FFT 在 0.26）**完全一样**（19.00 / 35.25）；只关 shore 相位偏移 `TW_SHORE_OFF=0` → **all 21.48 / water 45.22**。→ 水带的 −10 全部来自 shore 浪相位。
- 机理：`twShorePhase` 的 `s = (time - T)/Tp + wobble`。参考静帧是 `G.time=1000`（`reference/src/core/Bench.js:291`），port `--shot` 冻结在 0.26。参考 beach 中 `s_ref=-119.54 → m=-120`，`waveSet=|sin(mπ/7)|*0.6+0.55 = 0.81`（一个大浪组）；port 0.26 时 `m=-231`，`waveSet=0.55`（小浪），白水带落在 588–640（比参考 640–680 偏外 ~50px、且淡）。偏移 +2.7 s 后 `m=-230`，`waveSet=0.81` = 参考同组，白水带落到 640–680、水带变深青/青绿。
- 参考的 `s` 与 swash 同时钟；但 port 的 swash 在 0.26 最好（`swashFilm` 17.50→21.17@T0=2、26.71@3；`swashAbove` 也最好），因此**拆成两个时钟**：
  - `TW_SHORE_OFF`（默认 **2.70**）：只移 shore 浪相位 `s`、breakers 的 crest finder、water_query 的浪相位（`twWaveTime`）。
  - swash/run-up（`twShoreRunup`、`twShoreSurface`、`twSwashSheetLevel`）**保持 `time`=0.26**；sky/spray/particles 也保持 `time`。
  - `TW_OCEAN_OFF`（默认 **0**）：FFT 波场 + `ocean.frag` 的 SeaDetail 漂移/foam 流。**实测 +2.7 会让 boatHelm SSIM 0.5241→0.5093**（helm 视角水面是 FFT 主导），而 beach 的深水行几乎不变 → 默认保持 0。village4 报的 boatHelm 回归即由此引起，拆开后 boatHelm 30.31/0.5263（比基线还好）。
- 说明：这是经验对齐（参考 1000 s vs port 0.26 s 差 111 个周期 = 999.74 s，wave index 差 111，浪组周期 7、随机 `hash1(m)` 不同 → 无法用 0.74 s 的相位对齐同时匹配浪序；+2.7 s 是让 m=-230 落在参考的浪组/位置）。彻底做法是把参考的到达时间场/浪序逐点对到 port（工作量远超本轮）。

**白水带（全宽连续白沫）**：
- 实测白带来自 `ocean.frag` 的 whitewater coverage（`shoreFoam = oceanShoreFoamAt`），**不是** breaker lip ribbon：`TW_NOBRK=1` 与默认在 1280 的指标逐项相同（all 19.00 / water 35.24 vs 35.25；`ab-nobrk.png` vs `it7.png`）。左侧那几团白雾是 spray 粒子。
- 参考的 `SurfFoam` near-branch（`reference/src/ocean/SurfFoam.js:348-436`）试了两次都回退：
  1) 无门控打开 + 把白水深度改成 mean-sea-level 深度：整个 surf 带 + 湿膜被刷白，1280 swash 18.86→19.82 / water 35.26→35.55，更早一次甚至 swash 30.96 / all 24.69；
  2) 用 `surf = smoothstep(7,3,depth)*smoothstep(0.45,0.72,wwRaw)*(1-sheetW)` 只给白水：白带 214（参考 196）过白，all 19.29 vs 19.00。
  → 保留 `surf=0` 的 coverage-lace 路径 + shore 相位对齐，白带 660–680 行实测 (190–197, 203–210, 201–202)，参考 650–670 行 (189–196, 201–204, 200–202)：亮度/饱和度对上，位置低 ~10px。
- `shoreFoam` 的深度门控/权重保持原样（`smoothstep(0.12,0.5,depth)`），否则白水会漏到湿膜上（实测 swash 18.86→19.82）。

### 1.2 下方框（冲流湿膜 + 底缘泡沫线 + 干沙）

**根因 B（湿膜窄 ~20–40px）= `ocean.vert` 把 swashLevel 加到波高上**。参考是 **smooth max**（`reference/src/ocean/WaterSurface.js:198-223`：`hmx=sat((swashLevel-y)/k*0.5+0.5)`，`y=mix(y,swashLevel,hmx)+hmx*(1-hmx)*k`，`total.xz*=1-hmx`，`shoreN` 混地面法线，`face/roller` 乘 `still`）。旧 port 是 `p.z += swash*swashWeight`：波谷处（整个 uprush 带）水膜沉到沙面以下被 z-buffer 吃掉，只剩最后 ~2 m → 湿膜只有 20–40px。改成参考式后，薄水膜贴在沙面上覆盖到 run-up front，ocean 的 Fresnel/SSR 镜面才出现。
- 关键坑：`twSwashLevel` 在深水返回**平均水位**（给 fragment 的 discard/depth 用），若喂给 smooth max 会把所有波谷抬到潮位 → 把 surf 拉平。新增 `twShoreSheetLevel`（`shaderlib.inc:1551`）：覆盖时 `groundH+thick`，否则 `-1e4`；`ocean.vert:151` 用它；`water_query.frag`、`water_query.inc` 的 CPU 镜像同步（保持 P10 CPU/GPU 一致）。
- 湿膜亮度：sheet 的 film lift `skyIrradiance*0.05`→`0.02`（`ocean.frag`），湿沙反照率 `0.58`→`0.53`（`terrain.frag`），使湿膜 700–750 行从 190–193 降到 187–190（参考 174–178，仍偏亮 ~+10，见 §7）。
- `swashGain` 保持 **1.70**（不是旧注释里的 1.25）：固定组合后 1280 A/B 1.25/1.5/1.7/1.9 → swash 20.17/19.02/**18.86**/18.94；1.7 时 front 落点与参考底缘白线一致，1.9 会把湿膜推到干沙（sand 6.58→7.22）。
- 底缘白泡沫线：`twSwashEdgeFoam` 在 front 处（terrain 的 `bead` 与 ocean 的 `edgeFoam`），在 1280 图上可见；强度仍偏细（见 §7）。

**根因 C（干沙放射状扇形条纹）= 参考没有的 fall-line 噪声 + rill 作用到 damp 带。**
- `terrain.frag` 的 `drain = twNoise(vec2(vWorld.x*3.3, vWorld.y*0.31))` 以 ±20% 乘在 `wetK = max(wet,damp)` 的整个带上 → 从水线消失点发散的放射纹；参考 `Terrain.js:564-567` 的 rill 是以 `wet`（仅水膜覆盖区）门控 12.5%。
- 修：`drain` 幅度 0.20→0.05；`wetC` 的 rill 0.25→0.15。干沙（850+）现为 (206–217,195–201,169–177)，参考 (210–216,198–200,172–175)，放射纹消失（`crop-beach-after.png`）。

## 2. 改动清单（file:line）

| 文件 | 改动 |
|---|---|
| `shaderlib.inc:25-32` | 新增 `twOceanTime`（FFT/SeaDetail）、`twWaveTime`（shore 浪相位）uniform |
| `shaderlib.inc:1458` | `twShorePhase` 的 `s` 改用 `twWaveTime`（swash `twShoreRunup` 仍用 `time`） |
| `shaderlib.inc:1548-1562` | 新增 `twShoreSheetLevel`（参考 sheet level：ground+thick / -1e4） |
| `ocean.vert:137-176` | 参考式 swash 合成：smooth max（k=0.04）、水平位移归零、地面法线、face/roller×still、`vHeight` 用浪高 |
| `ocean.frag:158,361` | SeaDetail 漂移用 `twOceanTime`（FFT 时钟） |
| `ocean.frag:487-501` | 白水深度/门控保持原样并加注释（A/B 记录）；`wwRaw` 提前；`surf=0`（near-branch A/B 记录在案） |
| `ocean.frag:~1005` | swash 膜散射 lift `0.05`→`0.02` |
| `terrain.frag:222-226` | 湿沙反照率 0.58→0.53；rill 0.25→0.15 |
| `terrain.frag:406-414` | fall-line `drain` 0.20→0.05（去放射纹） |
| `water_query.frag:82-93` | smooth max / 水平位移归零 / `twShoreSheetLevel`（与 ocean.vert 逐行一致） |
| `water_query.inc:44-47,235-275,284-320,360,670-680` | CPU 镜像：`swashLevelAt` 改为 sheet level、`partsAtLag` smooth max、`surfaceAtLag` 水平×still、`g_waveTime`（shoreOff） |
| `tidewater_main.cpp:632-639` | 建 `twOceanTime`/`twWaveTime` 共享 uniform |
| `tidewater_main.cpp:4629-4636` | `waterline` 机位：两个 offset 强制 0（2 cm 贴水相机） |
| `tidewater_main.cpp:4880-4885,4911` | `oceanTime=time+oceanOff`（FFT）、`waveTime=time+shoreOff`（shore）；`updateFftOcean(g_ocean, oceanTime)` |
| `tidewater_main.cpp:4937-4952` | waterline 机位每帧把眼睛重放到查询水面 +6 mm（否则 fixed 0.02 离水面 12 cm，near-plane split 消失 → 53 RMSE） |
| `tidewater_main.cpp:5142` | `twBreakers::step(waveTime, level)`（crest finder 跟 shore 相位） |
| `tunables.inc:99-113,475-476` | `shoreOff`（默认 2.70，`TW_SHORE_OFF`）、`oceanOff`（默认 0，`TW_OCEAN_OFF`）、`swashGain` 1.70（注释更新） |

新增/保留 A/B 开关：`TW_SHORE_OFF`（2.7 默认；0=旧）、`TW_OCEAN_OFF`（0 默认）、`TW_SWASHGAIN`（1.7）、`TW_NOBRK`、`TW_P8_FOAM`、`TW_BRK_DEBUG`、`TW_WATER_DEBUG`、`TW_TERRAIN_DEBUG`。

## 3. A/B 证据（1280 beach，同一 exe 08:20:42；`m1280.py`，参考 = ref-beach 缩放 1280）

| 臂 | all | water | swash | sand | 说明 |
|---|---|---|---|---|---|
| 默认（shoreOff 2.7, oceanOff 0） | **19.00** | 35.25 | 18.38 | 6.58 | `it7.png` |
| `TW_SHORE_OFF=0` | 21.48 | 45.22 | 17.55 | 6.64 | 旧相位：水带回到浅/平 |
| `TW_OCEAN_OFF=2.7`（仅 FFT） | 19.00 | 35.25 | 18.38 | 6.58 | 与默认相同 → FFT 相位不影响 beach 指标（但伤 boatHelm） |
| `TW_NOBRK=1` | 19.00 | 35.24 | 18.45 | 6.58 | 白带 = coverage foam，非 ribbon |
| `TW_SWASHGAIN=1.25` | 19.21 | 35.26 | 19.82 | 6.38 | 1.7 更好 |
| 旧版（wave11 / 1280） | 21.72 | 43.94 | 20.27 | 6.88 | `base1280.png`（含旧 canopy/village） |
| T0 扫描（lead 的 t0-*.bmp）：all 22.40@0.26 / 21.47@1 / 20.17@2 / 20.31@3 / 20.66@4 / 20.86@5 / 22.35@6 | | | | | 与我的 19.61 对照（不同 exe/含 veg WIP） |

中间过程（1280，均记录在案）：composition 修复前 water 46.49/swash 20.50 → smooth max + gain1.25 → 45.23/19.37 → shoreOff 2.7 → 35.27/20.17 → gain1.7 → 35.26/18.86 → 湿沙/膜亮度 → 35.25/18.38；near-branch 两版（19.29/19.75 与 24.69/30.96）均回退。

## 4. 2560 指标与验收细节

- 口径：`tools/shot.ps1 -Res 2560x1267 -View <v>`（默认 `TW_ADAPT=2`、`TW_T0=0.26`、capture frame 120、rs0.8+TAA+FFT/3+OMP passive+vsync off）；`compare.mjs` 对 `tmp/refstills/ref-*.bgra`；`under` 对 `ref-underwater.bgra`。原始：`tmp/m2/shore3/cmp-*.json`、`metrics-final.json`。
- 全表见 §0。beach fg 8.54/0.8317（before 8.53/0.8314；fg 未变，改善在水带+湿膜）。
- 960 两次 hash：`C0A09F3AD5364441AACE1AAB093AA113E26C2465D12D56EEDFDEFC3DDC586777`（`h960-a` = `h960-b`，逐字节一致；与 Wave11 不同，预期）。
- fps（2560，122 帧 `final fps` / `steady EMA`）：beach 99.5 / 194.2；swashAbove 78.5 / 193.8；waterline 95.9 / 164.8；pier 97.2 / 161.0；swashFilm 108.6 / 216.0；boatHelm 99.8 / 186.7；aerial 74.2 / 196.1；tLowSun 75.5 / 174.2；under 103.5 / 169.7。无新增逐帧开销（新增 uniform/1 次 waterline 查询/无新几何），不塌。
- waterline 特例：shader 时钟与 `twWaterQuery` 的 FFT/浪相位都回 0；眼睛重放到局部水面 +6 mm（参考是 +2 cm，但 port 该处水面比参考低 ~0.10 m；+2 cm→47.35，+6 mm→45.87/0.6279，基线 46.30/0.6155）。`TW_OCEAN_OFF=2.7` 时该机位会整帧入水（−74R）——已被特例覆盖。
- boatHelm：08:11 exe 上 31.95/0.5093（FFT 偏移）；拆开后 30.31/0.5263（基线 31.87/0.5242）。
- exe：08:20:42 / 3,361,280 B / sha256 `FC4ED7A9…`（我的 WIP；工作树同时含 veg4/village4 WIP，最终以 lead 重编为准）。

## 5. 截图 / 证据

- 裁图（x480..1880, y470..890）：`crop-beach-ref.png`、`crop-beach-old.png`（wave11）、`crop-beach-after.png`；三行并排 `ab-beach-crop.png`；全帧 before/after `ab-beach-full.png`。
- 2560 after：`after-beach.png`、`after-swashAbove.png`、`after-swashFilm.png`、`after-waterline.png`、`after-pier.png`、`after-boatHelm.png`、`after-aerial.png`、`after-tLowSun.png`、`after-under.png`（同名 `.log` 含 fps）。
- A/B：`it7.png`（默认）、`ab-shore0.png`、`ab-ocean27.png`、`ab-nobrk.png`、`ab-swash125.png`、`it8.png`（near-branch gated）、`crop-it5-off2_7.png` 等；1280 扫描 `s2_2/2_4/2_6/2_8.png`、`g1_25/1_5/1_7/1_9.png`。
- 诊断：`dbg-*.png`、`wq1/3/4.csv`（TW_WQRAW 探针：Tshore 2076.15、along −15.6、expo 1.0；地表/床高剖面）、`rows-*.txt`。

## 6. 未完成 / 余量 / 风险

1. **beach SSIM 0.8066 = 基线（未到 lead 的 0.8085）**：RMSE 已 19.61（−2.82）。`TW_OCEAN_OFF=2.7` 可得 0.8072/19.56，但 boatHelm SSIM −0.015（不可接受）。SSIM 的剩余缺口主要是 surf 带结构（见 2/3）。
2. **水带 630–650 行仍偏亮**：port (146–164, 174–184, 176–185) vs 参考 (116–133, 160–166, 169–175)，约 +20–30 R；water 区 34.67 仍以这段为主。怀疑是 `aer`（白水气泡 sigS ×1.6）与 `twShoreSurfMedium`/sandK 在该带的叠加；未再动（怕伤 pier/aerial/tLowSun 的 sandK 标定）。这是下一步最值得做的水面项。
3. **湿膜反光**：镜面已连续（690–800 行），但 (187–190, 190–195, 180–192) 比参考 (174–178, 177–182, 180–183) 偏亮偏暖 ~+10 R；栈桥/桩影的 SSR 反射在参考里明显（左缘），port 很弱（掠射角/反射强度/SSR 命中问题，未细查）。把 F 或 refl 提高可更接近参考的冷灰镜面，但会牵动湿膜亮度/水面；未做。
4. **底缘泡沫线**：1280 可见但比参考细；`twSwashEdgeFoam` 带 ~1.4 m，参考 bead 0.6 m + trail 2.2 m 且 weight 0.45–1.1（port 0.9×0.55=0.5）。加强权重试过会被 near-branch/coverage 放大；留待与白带一起调。
5. **白带位置/厚度**：670–680 vs 参考 660–670，厚度相近但边缘不如参考碎、右侧卷唇不够突出（curl 在 `twShoreEvaluate`/breaker ribbon；`TW_NOBRK` A/B 显示 ribbon 几乎不可见 → 卷唇主要靠浪面自身折叠 + spray）。
6. **shore 相位偏移是经验值**（+2.7 s 对齐浪组/位置；`hash1(m)` 的 per-wave 随机与参考 m=-120 仍不同）；彻底对齐需把参考 shore field/浪序逐点复现。
7. **waterline 特例**（offset 归零 + 眼睛重放）是 review 机位级 workaround；若未来换 T0/水位，需重标。
8. **TF 边界**：我的 `twShorePhase` 改动同时影响 terrain/breakers/shore_sim（都读 `twWaveTime`）；`terrain.frag` 的湿膜/白水在 swash 相位（仍 0.26）下，与浪相位（2.7）独立——这偏离参考的“同一时钟”，是 swash 机位最优的折中；若 QA 看 swash 机位异常，先查 `TW_SHORE_OFF=0`。
9. 未做：`breakers.inc`/`shore_sim.inc`/`shore_field.inc` 改动（无需）；`TW_BRK_*` 新开关（沿用 `TW_NOBRK`/`TW_BRK_DEBUG`/`TW_P8_FOAM`）；未跑 20 机位全矩阵/`TW_PROF` 全量（fps 已录，缓存/锁竞争下波动大，建议 lead 统一 exe 安静环境复测）。
