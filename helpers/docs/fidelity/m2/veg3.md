# Wave 11 · 植被细化（veg3 / task-38）

> 用户追加需求「植被和建筑物细节也需要你细化一下」的植被部分。
> 验收 exe：**07:02:07 / 3,339,776 B / sha256 `91CCB99F4AC92CBA64407A3F2B9D49DBA495A80236F6B94B5AD6F4D8C87DE000`**（`build/verse/bin/osgVerse_Tidewater.exe`）。我自己的构建在 07:00:39（3,337,728 B，BUILD OK）；07:02:07 由同轮其他 agent（village3/panel-cn）再次重建并入树，**§3–§5 的全部截图/指标/fps/hash 都是在 07:02:07 这版 exe 上测的**。
> ⚠️ 该 exe 是**共享工作树**编译：包含同轮 village3（`village.inc` / `gen/tw_gen_village.h` 的 vdata 材质）与 panel-cn（`tunables.inc` 标签 / `panel.inc` / `shell.inc`）的 WIP；我的改动只在下表 3 个文件（`palm.frag`、`palm.vert`、`tidewater_main.cpp` veg 段）。**未 commit / 未 push**；未动 `tunables.inc`、`village/props`、`panel/shell`、README/tools/docs/reference、`veg_data.inc`、`vegetation.inc`、`broadleaf.inc`、`canopy.inc`。

## 1. 参考 vs port 近景差距清单（先看图再定改动）

对照 `tmp/refstills/ref-{palms,village,beach,aerial,tLowSun}.bgra` 与 `tmp/m2/qa/wave10/*.png`（2560×1267，同机位/同 TOD；已核对 `gen_cache/s7/vegetation/veg_2048.raw` 与 `build/ref/veg_2048.raw` 逐字节一致，palms 231 / trees 12733 / banana 236 / shrub 5598 / young 292 / fern 44551 …）：

| # | 差距（ref → port Wave10） | 证据（A/B 近景） | 本轮处理 |
|---|---|---|---|
| 1 | **棕榈叶冠读成"宽桨叶"**：参考同距离是羽状复叶（95 片小叶之间有天空缝隙、rachis 细线可见），port 的小叶在评审距离糊成整片宽叶，只在叶尖留锯齿 | `ab-palms-near.png` 左→右；`ref-palms-crown.png` vs `before-palms-crown.png` | 已修（§2.1）：0.8 render-scale+TAA 下把叶隙抗锯齿加宽压回去 |
| 2 | **参考每株棕榈有 6 颗椰果**（绿→黄→棕，悬在冠下 boot 纤维间），是"椰子树"最直观的特征；port 完全没有 | `ref-palms-near.png` 粗干旁黄绿果串；`before-palms-near.png` 无 | 已加（§2.2）：icosphere + material 5 + 配色；近/远 LOD 同步淡出 |
| 3 | **树干细节**：参考干基有外扩 + 根瘤凸起、冠下叶鞘 boot 外扩、环纹更清晰；port 是 11×7 均匀直筒（埋地 0.9 m 还把基部外扩吃掉了），干身偏光滑 | `ref-palms-near.png` 粗干 vs `before-palms-near.png` | 已改（§2.3）：参考的 17 行非均匀环（基部/冠下加密）+ 9 边 + `palmRootLumps`，外扩/根瘤按离地高度算 |
| 4 | **村内/林缘棕榈**：参考村屋后与小径旁棕榈冠更开、有黄/枯下垂老叶；port 冠更密更"塑料绿" | `ab-village-near.png`、`after-village.png` | 叶隙修复后冠自然变开；老叶黄/枯配色本来就在 `palm.frag`（hanging fronds `age=1`），现在可见（`after-palms-crown.png` 的黄褐垂叶） |
| 5 | **参考 palms 机位右前景有一株 ~15–20 m 的粗干棕榈 + 村内棕榈群，port 该处是 32 m 外的细干棕榈**（布局级差异） | `ref-palms-near.png` vs `after-palms-near.png` 右缘 | **未动**（见 §6 风险 1）：参考 demo 的 scatter 走 `hasVillage=true` 分支，bake 是 `footprints=[]` 分支；改它要重烘 65k 株 + 全机位指标，超出本轮范围 |
| 6 | **村后山坡 canopy**：参考是带枝干/细叶层次的暗绿林冠 + 少量黄褐枯斑；port 是偏暗、偏软的团块（impostor 形状由 bake 决定），且整体曝光/调色比参考暗 | `ab-village-near.png` 上半、`after-aerial.png` | 未动（canopy 几何/代理是 `canopy_near.bin`+`canopy_imp_*.raw` 烘焙，布局 18,331 株；色调小调未做，避免指标风险） |
| 7 | **林下/沙滩后缘**：参考棕榈林缘有深绿灌木+蕨的密实带；port 蕨偏亮、灌木团块感弱 | `after-palms-near.png` 底部 | 未动（属 canopy 近/远代理与林下烘焙；不新增 scatter 布局） |
| 8 | **阔叶/花**：banana 130/236、monstera 38/1632、elephant 3/26、heliconia 40/71、strelitzia 12/12 数据与参考一致；村内红花（heliconia）已可见；香蕉撕边/叶脉在 `palm.frag` 已有 | `after-village.png` 左下、`ab-village-near.png` 左下 | 未动（材质已具，本轮无可见差距证据，避免无谓指标风险） |
| 9 | **beach 机位**：参考/port 植被差异在左右岬角小树；本轮改动在该机位无棕榈入画 | `ab-beach-headland.png` | 无变化：`after-beach.bmp_0.bmp` 与 Wave10 **逐字节相同** `93119628AEBC4F28…` |

结论：最能在 `palms / village / beach` 近景看出来的差距是 **1+2+3**（棕榈冠羽状、椰果、树干根瘤/叶鞘/环纹），本轮集中做这三项；其余按 lead 指示不做 layout/density 大改。

## 2. 改动明细（文件:行）

### 2.1 叶隙抗锯齿 —— 让羽状复叶可见（`osgverse/assets/shaders/tidewater/palm.frag`）

- `palm.frag:428`：小叶半宽 `hw`: `0.22` → `0.14`（参考 `VegMaterials.js:286` 的 0.22；0.8×render-scale + TAA 下 0.22 的亚像素缝隙会被糊死，参考同距离读作"细绿条 + 更宽暗缝"）。
- `palm.frag:432-436`：亚像素加宽 `hwE = max(hw, min(fwS*(N*0.6), 0.5))` → `max(hw, min(fwS*(N*0.26), 0.28))`（参考 `VegMaterials.js:292` 的 0.6/0.5）。默认帧是 0.8 渲染分辨率，1 个 fragment 覆盖参考 1.25 个成品像素，`fwS*N` 被放大 1.25×；原式在 35 m 处 `hwE≈0.35–0.43`，小叶占 70–86%，缝隙 <1 渲染像素 → TAA 后完全并成整片。改后 35 m 处 `hwE≈0.14–0.19`，缝隙在 0.8 渲染 + TAA 下仍能读出；70 m 以外 cap 0.28 仍保留部分缝隙，远棕榈 LOD（12/13）走同一 mask，aerial/village 指标未回归（§3）。
- 说明：这是对参考公式的**有依据的偏离**（不是改参考布局/数据）；`ref` 原生 2560 下同公式 OK，port 因 render-scale 需补偿。

### 2.2 椰果（material 5）—— `palm.frag` + `palm.vert` + `tidewater_main.cpp`

- `tidewater_main.cpp:2416-2442`：新增 `addCoconut()`（参考 `PlantGeometry.addIcosphere`：12 顶点/20 三角 icosphere，径向法线，z 轴拉长 1.12；6 颗/株、黄金角螺旋 + 参考的随机顺序：az、rr、y、size、age、seed）。
- `tidewater_main.cpp:2488-2501`：`addPalmTree()` 在 18 片 frond 之后生成 6 颗椰果：`top + (cos(az)*rr, sin(az)*rr, -0.30..-0.65)`、半径 0.12–0.155 m，`vColor=(seed, age, 0, 0.97)`、`uv=(0.5,0.5,5.0)`。几何共用 palm mesh → 不新增 draw call。
- `tidewater_main.cpp:2073-2120`：树干 `addTrunk()` 重写（见 2.3）。
- `palm.frag:391`：`isNut = matId∈(4.5,5.5)`；`palm.frag:539-552`：椰果配色（参考 `VegMaterials.js:431-433`：`0x68762a → 0x9c8a34 → 0x5c4122`，按 `vColor.y` age；加少量 mottling + 部分干壳 `0x7a5a2c` 让 6 颗能分开读）；`leafMask=0`（不参与透光）。
- `palm.frag:571`：近/远 LOD 淡出补上 `isNut`（`matId<1.5 || isNut` → `keep=1-t`）；`palm.vert:55,67`：`isNut` 在 `palmLod` 远距剔除里与近棕榈一起 collapse（避免 >128 m 只剩悬空椰子）。`palm.vert` 其余 wind 分支让椰果随冠摆动（h=0.97，flut=0）。

### 2.3 树干 —— 参考行分布 + 根瘤 + 9 边（`tidewater_main.cpp:2065-2142`）

- `tidewater_main.cpp:2073-2077`：`uRows[]` = 参考 `PlantGeometry.buildPalmNear` 的 17 行（`-0.05, 0, 0.015, 0.04, 0.08, 0.14, 0.22, 0.32, 0.43, 0.54, 0.65, 0.76, 0.86, 0.94, 0.975, 0.992, 1.0`），替换原来的 11 段均匀；`sides` 7→9。
- `tidewater_main.cpp:2092-2119`：半径改用**离地高度** `u`：`0.155+0.045(1-u)+0.19·exp(-u·H/0.42)` + 环状起伏 + 冠下 boot `+0.07·smooth(.955,.99) − 0.1·smooth(.995,1.02)`；原实现用含 0.9 m 埋地的 `t` 采样，地面处 `exp(-0.8/0.42)=0.15` → 基部外扩几乎没了。另加 `palmRootLumps`：`y<0.62 m` 时 `exp(-y/0.3)·(0.16·max(0,sin(5a+0.7)) + 0.08·sin(11a+2.1))`（参考同式）；每环半径抖动 0.94–1.06 → 0.97–1.03（避免 17 行下锯齿）。
- 埋地起点 `y=-0.05H`（-0.4..-0.7 m），仍低于沙面；顶点数 231 株 × (17×9 + 6×12) ≈ 52k → 增量 < 0.05 ms，fps 见 §4。

### 2.4 未改但确认
- `palm.frag` 的棕榈老叶/黄叶/枯叶配色、banana/monstera/elephant/heliconia/strelitzia 材质、fern/grass/canopy 均沿用 Wave10 已移植版本；`TW_NOFERNS=1` 仍生效（960 palms hash `6B4331E2…` ≠ 默认，见 §5）。
- `tunables.inc` 未加任何变量/行（panel-cn 的中文标签表不受影响；我与其在开工时对齐过）。

## 3. 指标（2560×1267，默认 rs0.8+TAA，compare.mjs vs `tmp/refstills/ref-*.bgra`）

before = Wave10 冻结 exe（`tmp/m2/qa/wave10/*.bmp_0.bmp`，与 docs 值一致）；after = 07:02:07 exe（**含 village3/panel-cn 同轮 WIP**）。

| 机位 | before RMSE / SSIM | after RMSE / SSIM | ΔRMSE | ΔSSIM | 目标 | 判定 |
|---|---|---|---|---|---|---|
| palms | 33.81 / 0.6466 | **33.58 / 0.6477** | −0.23 | +0.0011 | ≤33.6 / ≥0.646 | ✅ 改善 |
| village | 33.53 / 0.4426 | **32.77 / 0.4455** | −0.76 | +0.0029 | ≤33.53 / ≥0.4426 | ✅ 改善（含 village3 WIP） |
| beach | 22.43 / 0.8066 | **22.43 / 0.8066** | 0 | 0 | ≤22.43 / ≥0.8066 | ✅ 持平（BMP 逐字节同 Wave10 `93119628…`，本机位无棕榈入画） |
| aerial | 28.84 / 0.4158 | **28.80 / 0.4162** | −0.04 | +0.0004 | ≤28.84 / ≥0.4158 | ✅ 改善 |
| tLowSun | 28.83 / 0.5487 | **28.83 / 0.5492** | 0 | +0.0005 | ≤28.83 / ≥0.5487 | ✅ 不回归（SSIM 略升） |
| night-village | 17.61 / 0.6394 | **16.48 / 0.6372** | −1.13 | −0.0022 | 观测项 | ⚠️ RMSE 大改善、SSIM −0.0022（<0.003；含 village3 材质 WIP，见 §6 风险 2） |

A/B 调参记录（palms 机位，2560）：AA 0.48 → 33.59/0.6477；0.30 → 33.70/0.6472；0.26+hw0.14 → **33.58/0.6477**（选定）；0.22 → 33.64/0.6474。全在 before 33.81 之上；视觉上只有 ≤0.30 才读得出羽状。

> 隔离说明：palms 机位村外段只有我的改动 → 33.81→33.58、0.6466→0.6477 可完全归因于本轮植被改动。village / night-village 的 Δ 同时包含 village3 的 `village.inc`/`tw_gen_village.h` vdata 材质改动（其在大约同一时刻合入构建）。

## 4. fps（exe 内 122 帧 avg / steady，2560×1267；同一台机，独占运行；“other-demos”列=测得时并发的其他 demo 数）

| 机位 | before（Wave10 log） | after（本轮，独占） | 备注 |
|---|---|---|---|
| palms | 68.14 avg / 107.79 | **67.51 avg / 109.73**（复测 66.01 / 101.17） | 持平（±1–2 fps 噪声）；新增几何 ≈52k 顶点/231 株、0 新 draw call |
| village | 63.08 / 99.09 | **63.06 / 99.76** | 持平 |
| beach | 60.03 / 100.97 | **66.03 / 103.71** | 不降 |
| tLowSun | 54.02 / 75.46 | **53.53 / 75.88** | 持平 |
| aerial | 54.26 / 75.79 | **53.53 / 76.21** | 持平 |
| night-village | 59.03 / 93.00 | **59.09 / 91.03** | 持平 |

说明：共享机上有其他 agent 并发跑 demo/build 时 fps 会明显被压（实测 palms 42–59 avg、aerial 37 avg），本文取**独占**测量值；`tmp/m2/veg3/after-*.log` 保留完整日志。fps 未塌，60 fps 口径（20 机位）不受影响（本机位均 ≥53.5 avg）。

TW_PROF（960×540 palms，`tmp/m2/veg3/prof-palms.log`）：
`prof ms/frame: pre=0.030 fft=1.690 atmo=0.556 canopy=0.012 shadow=0.266 exposure=0.011 fish=0 surf/life=1.250 osg-update=0.051 osg-render=10.346 post=0.008`（CPU 侧；植被几何增长未在 prof 中形成可测项）。

## 5. 确定性与开关

- **960×540 默认（`-View beach`）两次逐字节一致**：`5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01`（= Wave10 值，**未变**；本机位无棕榈入画，植被改动不影响默认 hash）。
- `TW_NOFERNS=1`（960 palms）：`6B4331E2FFF9160E74A8E31B…` ≠ 默认 → 开关仍生效、不崩。
- `TW_PALMFAR` 远/近棕榈交叉淡出、`TW_BILLBOARDS`/impostor 路径未改逻辑；远棕榈（mat 12/13）走同一新叶隙参数，aerial/village/tLowSun 无回归。
- headless 截图：`-View palms/village/beach/aerial/tLowSun` + `-View village -Tod 21`（night-village）。

## 6. 未完成 / 风险

1. **布局级（最大残留差距，未动）**：参考 demo 的 scatter 用真实村屋 footprints/paths（`VegSite.hasVillage=true`），`beachPalm` 在村半径 100 m 内被排除、村内 10 株棕榈按 `between`/`beach` 权重选；本 port 的 bake 是 `footprints=[]` 分支（`reference/tools_gen_veg.mjs` 头注明），10 株都落在海滩边。结果：`palms` 机位参考右前景的粗干近棕榈、村口棕榈群位置与 port 不同（`ref-palms-near.png` vs `after-palms-near.png`）。**修法**：从参考 demo 导出 `window.__app.vegetation.records`（或带真实 footprints/paths 重跑 Scatter）后重烘 `gen_cache/s7/vegetation/veg_2048.raw`，并同步 `tw_gen_veg.h` 回退路径；会改 65,382 株中的村周植株→所有机位指标需重测。建议作为后续 Wave 单独做（本轮按 lead「别改参考里没有的大布局」未做）。
2. **共享工作树归属**：验收 exe 07:02:07 同时含 village3（村屋材质 vdata）与 panel-cn（中文标签/shell）WIP；`village`/`night-village` 的指标变化是合并结果。`night-village` SSIM −0.0022（RMSE −1.13）未单独归因；若最终需要严格单项归因，请在合并后重测或用只含 veg 的构建复测。若其他 agent 之后再次重建，`palms/beach/aerial/tLowSun` 由植被主导、基本不变；`village/night-village` 会随村屋材质 WIP 微漂。
3. **canopy 远景**：村后山坡仍是偏暗偏软的 impostor 团块（参考带枝干/细叶层次与黄褐枯斑），属 canopy bake 几何/色调层面；本轮未动（18,331 株布局/代理不变）。`aerial` 的 −0.04 RMSE 主要来自近景棕榈，不是山坡。
4. **林下层次**：参考棕榈林缘深绿灌木带比 port 密（canopy 灌木代理/林下烘焙）；本轮未增 density（避免布局/指标风险）。
5. **性能测量噪声**：共享机并发时 fps 明显波动；报告中 after fps 为独占复测值。若 lead 最终验收时机器被占用，请以 `tmp/m2/veg3/after-*.log` 对比或复测。
6. 叶隙参数是对参考值的补偿性偏离（0.22→0.14、AA 0.6→0.26）；若将来默认 render-scale 改回 1.0，可考虑回到参考值 0.22/0.6（或把补偿做成 uniform）。

## 7. 截图 / 对比图（`tmp/m2/veg3/`）

- 全帧 after（2560×1267）：`after-palms.png`、`after-village.png`、`after-beach.png`、`after-aerial.png`、`after-tLowSun.png`、`after-night-village.png`；before 对应 `tmp/m2/qa/wave10/{palms,village,beach,aerial,tLowSun,night-village}.png`。
- 近景 A/B（左 before / 右 after）：
  - `ab-palms-near.png`（palms 右缘冠/干/椰果，660×600×2）
  - `ab-village-near.png`（村屋后棕榈 + 山坡，700×360 ×2 → 1400×720×2）
  - `ab-beach-headland.png`（左岬角，逐字节不变）
  - `after-palms-crown.png` / `before-palms-crown.png` / `ref-palms-crown.png`（2× 冠部放大）
- 单图：`before-palms-near.png`、`after-palms-near.png`、`ref-palms-near.png`；`before-village-near.png`、`after-village-near.png`、`ref-village-near.png`；`before-beach-headland.png`、`after-beach-headland.png`、`ref-beach-headland.png`。
- 其它：`prof-palms.log`（TW_PROF）、`det-a.bmp_0.bmp`/`det-b.bmp_0.bmp`（960 确定性）、`noferns.bmp_0.bmp`、`after-*.log`。

## 8. 交付清单

- 改：`osgverse/assets/shaders/tidewater/palm.frag`（35 行）、`palm.vert`（5 行）、`osgverse/applications/tidewater_demo/tidewater_main.cpp`（+69/−10，veg 段 `addTrunk`/`addCoconut`/`addPalmTree`）。
- 未改：`tunables.inc`、`village.inc`、`props*`、`panel.inc`、`shell.inc`、`README*`、`tools/*`、`docs/*`、`reference/*`、`veg_data.inc`、`vegetation.inc`、`broadleaf.inc`、`canopy.inc`、`gen/*`。
- 未 commit / 未 push。
