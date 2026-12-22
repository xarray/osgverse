# Wave 16 山坡/森林残余（forest7 / task-62）

> 范围：只动 `osgverse/applications/game_tidewater/tidewater_main.cpp`（createTerrain 地毯 + 每帧 gate）、`canopy.inc`（uniform/环境旋钮）、`osgverse/assets/shaders/tidewater/canopy.frag`、`canopy_imp.frag`。未碰 README/docs/PLAN/tools、ocean/terrain/village/atmosphere/post；**未 commit / 未 push**。
> 基线：Wave15 最终树 exe 17:47:31 `0A4714CF…`；本报告基线数 = 我在该 exe 上重拍（`tmp/m2/forest7/base/`，与 QA §20 逐位一致：aerial 26.40/0.4412、tLowSun 27.56/0.5591、swashAbove 30.45/0.5461、village 29.90/0.4770、palms 30.78/0.6557）。
> **最终树 exe**：2026-12-20 **15:24:18**，SHA256 `862DE7CE831BA33C3DAFB244E9A0C3A22DAE1BC05733396D817163EAEDABB9C3`（`tmp/m2/forest7/final7/` 全矩阵 = 该 exe；`final2/` 3 机位 + `final2b/` 8 机位，同一 exe）。15:16:45 `7FB99DB8…` 上先拍过同一矩阵，默认值结果一致；之后只把高日光 `twNoise` 放进 `if (hiK > 0)` 一致分支（低日光/夜不采样），在同 exe 复测 aerial/palms/tLowSun 数值逐位不变。
> **共享并发**：期间他人多次重建 exe/同步 shader（exe 15:16:45→15:20:08→15:24:18；runtime shader 树在 3 次 960 跑之间从 `8023afe6…`→`ce8e001f…`→`1a3ae417…`）。所有归因用同 exe 的 env 开/关对照。

## 1. 结论（先看）

1. **aerial 达标**：W15 26.40/0.4412 → **25.74/0.4443**（目标 ≤26.0 / ≥0.444）。密林 crop RMSE **22.49 → 19.58**，`dark<50` 13.9% → **34.1%**（ref 36.3%），mean (67.5,75.7,45.4) → **(56.9,65.0,42.6)**（ref (58.5,65.0,46.1)）。
2. **palms 达标**：30.78/0.6557 → **30.49/0.6567**（目标 ≤30.75 / ≥0.656）。右侧前景 crop 略变差 38.46→38.72，山坡 crop 36.31→**34.05**；整体净赚。
3. **tLowSun 未达（保持 W15）**：27.56/0.5591 不变。低日光暖补光做了 4 种形状 × 8 组强度的同 exe A/B（§4），全部 RMSE 小降但 SSIM 掉 0.005–0.03；默认关，不伤 sunset。左丘 crop 27.38、mean (65.7,65.0,50.2) 与 W15 相同。
4. **swashAbove 未动**：30.45/0.5460（W15 30.45/0.5461，SSIM −0.0001 属抖动），headland crop 49.67、greenDark 31.1% vs ref 15.5% 不变。棕榈/林下覆盖是几何问题，本轮不冒险改生成（§5）。
5. **village / sunset / pier / boatHelm 不回退**：village 29.90/0.4770、sunset 12.00/0.8370（W15 0.8372）、pier 27.11/0.5098、boatHelm 28.36/0.5329 逐位同 W15。beach 17.68/0.8046、night-village 12.40/0.8501 与 QA 旧值（17.91/0.8048、13.03/0.8481）的差经同 exe 开/关对照确认**非本轮**（共享 exe 上他人 WIP/night7 的漂移）：`TW_CHSC=0;TW_CHSUN=0` 与默认在 beach/village/swashAbove 的 BMP SHA256 **完全相同**；night-village 指标相同（12.40/0.8501）。
6. **机制**：
   - **地毯按太阳高度门控**（main）：createTerrain 记录每个顶点的森林漆权重（`forestW*0.85 + smoothstep(0.55,0.90,forestW)*0.85`），每帧按 `sunDir.z` 的 `smoothstep(0.62,0.68)` × `(1-twNight)` 把 R/G 最多压 30%、B 只压 15%（B-protect 0.5）；k 变化超过 0.003 才重写顶点色并 `dirty()` VBO（固定机位只写一次）。低日光（tLowSun 0.137）/swash（0.455）/village（0.596）/sunset（<0）**门控为 0**；aerial（0.685）与 palms（0.763）满档。
   - **高日光冠层内部压暗**（canopy.frag + canopy_imp.frag）：`hiK = smoothstep(0.62,0.68,sunDir.z)*(1-twNight)`；`albedo *= 1 - hiK*0.55*hiPatch*(0.62+0.38*hiDeep)`，`hiPatch = mix(1, 0.35+1.3*twNoise(world.xy*0.085), 0.8)`，`hiDeep` 按冠层烘焙 AO（`ex` / `aoIn`）压内部。近/远同一公式、同一噪声坐标，保持 LOD 交接。`if (hiK>0)` 一致分支：低日光/夜不采样噪声。
   - **低日光暖补光旋钮**（默认 0，仅 A/B 用，不启用）：`canopyWarmFill`（ambient gain / z 带 0.09–0.13 / add gain，ndl² 加权）+ `canopyWarmGamma`（阴影 gamma 提亮）；twNight 门控。
7. **确定性/960**：见 §6。beach 960 三次逐字节相同；village 960 上**我们的功能开/关都出现 150–220 px 的冠层像素抖动**（`TW_CHSC=0;TW_CHSUN=0` 也复现，`TW_TAA=0` 也复现），**不是 carpet VBO/TAA 造成**，是既有问题（冠层树冠区，疑似地形/植冠 alpha 或 GPU 非确定性；village7 报的 `EF9EFF3B…` 正是功能关的输出）。
8. **性能**：无新增几何/绘制；固定机位 carpet VBO 只在首帧写一次（~446k 顶点，一次 ~1–2 ms，不在稳态帧）；每帧只多 1 次 `g_night->get` + 1 次 smoothstep（CPU ~0）；shader 高日光多 1 次 2D value-noise（4 hash），低日光/夜被一致分支跳过。同机位 final fps：aerial 75.3（base 63.9）、tLowSun 74.7（72.6）、swashAbove 75.2（81.5）、village 95.4（79.9）、palms 110.9（95.1）——在并发噪声内，**无回归**（+≤0.5 ms 内）。

## 2. 交付矩阵（2560×1267，exe 15:24:18 `862DE7CE…`，`tmp/m2/forest7/final7/`）

| 机位 | W15 基线 | **forest7** | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| aerial | 26.40 / 0.4412 | **25.74 / 0.4443** | −0.66 / +0.0031 | ≤26.0 / ≥0.444 | ✅ |
| tLowSun | 27.56 / 0.5591 | **27.56 / 0.5591** | 0 / 0 | ≤27.35 / ≥0.561 | ❌（未解，见 §4） |
| swashAbove | 30.45 / 0.5461 | **30.45 / 0.5460** | 0 / −0.0001 | ≤30.35 / ≥0.547 | ❌（未动，见 §5） |
| village | 29.90 / 0.4770 | **29.90 / 0.4770** | 0 / 0 | ≤29.85 / ≥0.478 | ⚠️ 持平（W15 余量，未动） |
| palms | 30.78 / 0.6557 | **30.49 / 0.6567** | −0.29 / +0.0010 | ≤30.75 / ≥0.656 | ✅ |
| sunset | 12.00 / 0.8372 | 12.00 / 0.8370 | 0 / −0.0002 | 不回归 | ✅ |
| beach | 17.91 / 0.8048（QA） | 17.68 / 0.8046 | −0.23 / −0.0002 | 不回归 | ✅ 漂移（开/关逐位同） |
| pier | 27.11 / 0.5098 | 27.11 / 0.5098 | 0 / 0 | 不回归 | ✅ |
| boatHelm | 28.36 / 0.5329 | 28.36 / 0.5329 | 0 / 0 | 不回归 | ✅ |
| night-village | 13.03 / 0.8481（QA） | 12.40 / 0.8501 | — | 不回退 | ✅ 开/关指标相同（漂移，非本轮） |
| night-aerial | 9.03 / 0.8738（QA） | 9.03 / 0.8737 | −0.0001 | 不回退 | ✅ |

（final2b 同 exe 复测：beach 17.68/0.8046、night-village 12.40/0.8501、swashAbove 30.45/0.5460、village 29.90/0.4770、sunset 12.00/0.8370、pier 27.11/0.5098、boatHelm 28.36/0.5329、night-aerial 9.03/0.8737；final2 同 exe：aerial 25.74/0.4443、palms 30.49/0.6567、tLowSun 27.56/0.5591。）

## 3. 改动（file:line，最终态）

### 3.1 `osgverse/applications/game_tidewater/tidewater_main.cpp`
- `:1089-1132` 新增 carpet gate 状态与 `twCarpetSunGate(sunZ)`：`g_carpetGate=0.30f, z0=0.62f, z1=0.68f, g_carpetBProtect=0.5f`；读 `g_night`，`hs=smoothstepf(z0,z1,sunZ)*(1-night)`，`k=1-gate*hs`；R/G `f=1-(1-k)*w`，B `fb=1-(1-k)*w*(1-bProtect)`；只在 `|k-applied|≥0.003` 时写回 `g_carpetColors` 并 `dirty()`。
- `:1141-1161` createTerrain：`g_carpetBase/g_carpetWeight` 逐顶点记录（`colors->push_back` 后 `:1382-1389`）；`TW_CHSC="strength,z0,z1,bProtect"` 仅 A/B（`:1154`）。
- `:5430`（warm-up）/`:5708`（主循环）在读到 `sunDirNow` 后调用 `twCarpetSunGate((float)sunDirNow.z())`（`twApplyAtmosphere()` 已先跑，`g_night` 为本帧值）。
- `colors->setDataVariance(osg::Object::DYNAMIC)`（`:1417`）。
- 顶点漆权重在 `:1244/1319-1320`：`carpetWeight = min(1, forestW*0.85 + smoothstepf(0.55,0.90,forestW)*0.85)`。

### 3.2 `osgverse/applications/game_tidewater/canopy.inc`
- `:63-67` 默认：`g_hiSunShade=0.55f, g_hiSunZ0=0.62f, g_hiSunZ1=0.68f, g_hiSunNoise=0.8f`；`g_warmAmb/g_warmAdd/g_warmGamma=0`（不启用）。
- `:225-228`（nearState）与 `:262-265`（impState）加 `canopyHiSun`、`canopyWarmFill`、`canopyWarmGamma` uniform。
- `:657-662` `TW_CHSUN="shade,z0,z1,noise"`、`TW_CWARM="amb,z0,z1,add"`、`TW_CWGAM=gamma` A/B 覆盖。

### 3.3 `osgverse/assets/shaders/tidewater/canopy_imp.frag`（`canopy.frag` 同款、同位置）
- `:23-25` 三个新 uniform。
- `:205-217` 高日光冠层压暗（在 `albedo` 之后、光照之前；`hiDeep=1-smoothstep(0.20,0.72,ex)`）。
- `:241-252` 低日光带 `lowWarmK = smoothstep(0.09,0.13,sunDir.z)*(1-smoothstep(0.25,0.42,sunDir.z))*(1-twNight)`：ambient 乘 `1+gain*vec3(1.06,0.98,0.90)`；加 `albedo*vec3(1.05,0.96,0.88)*add*ndl²`（默认 gain/add=0）。
- `:264` `pow(color, 1-lowWarmK*gamma)`（默认 gamma=0）。
- `canopy.frag` 对应：`:21-23` uniform、`:150-160` 高日光压暗（`hiDeep=1-smoothstep(0.62,1.0,aoIn)`）、`:191-199` 暖补光、`:215` gamma。

## 4. A/B（2560×1267，同 exe；全部 env 仅用于本轮，未写入脚本默认）

### 4.1 高日光方案（aerial / palms）
| tag | exe | env | aerial | palms |
|---|---|---|---|---|
| n3 / n4 中性 | 14:59:54 / 15:05:49 | — | 26.40/0.4412 | 30.78/0.6557 |
| c1 地毯仅 0.30（无 B 保护） | 14:59:54 | `TW_CHSC=0.3,0.62,0.68` | 25.72/0.4415 | 30.30/0.6567 |
| s1 冠层压暗仅 0.30 | 14:59:54 | `TW_CHSUN=0.3,0.62,0.68,0.5` | 26.33/0.4425 | 30.82/0.6557 |
| cs1 两者 0.30 | 14:59:54 | 上两者 | 25.69/0.4432 | 30.35/0.6568 |
| b2 地毯 0.30 + B protect 0.5 | 15:05:49 | `TW_CHSC=0.3,0.62,0.68,0.5` | 25.74/0.4415 | 30.36/0.6567 |
| **b1 = 最终默认** | 15:05:49 | `TW_CHSC=0.3,0.62,0.68,0.5;TW_CHSUN=0.55,0.62,0.68,0.8` | **25.74/0.4443** | **30.49/0.6567** |
| b3 B protect 0.8 + shade 0.50 | 15:13:39 | `TW_CHSC=0.3,0.62,0.68,0.8;TW_CHSUN=0.5,0.62,0.68,0.8` | 25.75/0.4441 | 30.51/0.6567 |

→ 地毯门控拿走几乎全部 RMSE（−0.66），高日光冠层压暗主要补 SSIM（+0.0028，RMSE 不变）；B 保护 0.5 让青色通道不过暗（c1 B=42.2 → b1 B=42.6，ref 46.1）。b1 为默认。

### 4.2 低日光 tLowSun 暖补光（全负结果，默认全关）
| tag | exe | env | tLowSun |
|---|---|---|---|
| 中性 | 15:05:49 | — | 27.56/0.5591 |
| warm1 | 14:53:31 | `TW_CWARM=0.25,0.09,0.13,0.06`（旧 ndl 线性） | 27.52/0.5566 |
| warm2 | 14:53:31 | `TW_CWARM=0.5,0.09,0.13,0.1` | 27.50/0.5542 |
| w3 | 15:05:49 | `TW_CWARM=0,0.09,0.13,0.5`（纯 additive） | 27.49/0.5466 |
| w4 | 15:05:49 | `TW_CWARM=0,0.09,0.13,1.0` | 27.39/0.5327 |
| w5 | 15:05:49 | `TW_CWARM=1.0,0.09,0.13,0`（纯 ambient 1.0） | 27.50/0.5533 |
| w6 | 15:05:49 | `TW_CWARM=2.5,0.09,0.13,0`（ambient 2.5） | 27.51/0.5436 |
| g1 | 15:13:39 | `TW_CWGAM=0.12` | 27.45/0.5513 |
| g2 | 15:13:39 | `TW_CWGAM=0.22` | 27.56/0.5368 |
| g3 | 15:13:39 | `TW_CWGAM=0.35` | 28.57/0.5051 |
| w7 | 15:16:45 | `TW_CWARM=0,0.09,0.13,0.6`（ndl² 锐化） | 27.54/0.5536 |
| w8 | 15:16:45 | `TW_CWARM=0,0.09,0.13,1.2`（ndl²） | 27.57/0.5477 |

→ 左丘残差是**结构性**的：任何单调提亮（乘/加/gamma，含只在日高 5–8° 带内、只作用冠层、twNight 门控）都把参考里亮/暗冠层的对比压平，SSIM 掉得比 RMSE 收益大。与 forest6 结论一致（TW_CLOW/TW_CSHD/TW_CARPET 都不行）。**默认全关，tLowSun 保持 27.56/0.5591**。负结果旋钮保留（`TW_CWARM/TW_CWGAM`，默认 0 = 无操作），后续若有人做低日光透光/法线相关方案可直接 A/B。

## 5. 残余与归因

- **swashAbove 30.45/0.5460**：headland crop (1700,0,860,700) 49.67（W15 49.67）；`dark<70` p=15.1% r=7.1%，greenDark p=31.1% r=15.5%，亮沙 ~2× 差。差异在**棕榈/林下覆盖几何**（ref 是稀疏高冠+可见沙，port 是连片低垂大冠）——`addPalmTree`（18 叶、len 3.8–5.3 m）/fern/grass 生成改动的爆炸半径覆盖 palms/village/beach 三个已达标机位，本轮没动。建议单列用 headland 世界区域局部裁冠/疏植或 `TW_PALMSCALE` 先 A/B。
- **aerial 深水 G/B 偏低**：与 forest 无关，属 ocean/水体。三块水下区（final vs ref）：左 (0,400,900,860) d(−12.2,−20.0,−12.2)、中 (900,400,900,860) d(0.1,−12.4,−6.8)、右 (1800,400,760,860) d(−8.4,−11.5,−0.6)；整帧 final mean (81.3,112.0,103.3) vs ref (87.0,122.4,109.2) → 修复森林后残差主要在湾内 G/B，需 coast7 的 ocean（本任务不碰 ocean.frag）。
- **village 29.90/0.4770**：本轮门控在 village（sun z 0.596）全关，逐位不变；目标 ≤29.85/≥0.478 仍差 0.05，需要 village7/其他条线。
- **aerial 深暗**：crop `dark<70` 52.1→**72.4%**（ref 64.1%，略多 8pp），`dark<50` 13.9→**34.1%**（ref 36.3%，基本对齐）；mean 现在 R −1.6 / G ±0.0 / B −3.5（B 略低）。如果 lead 想要更接近 ref 可微调 `TW_CHSC=0.27,…` 或 `bProtect=0.6`；当前 b1 是 RMSE/SSIM 折中（25.74/0.4443）。

## 6. 确定性 / 960（lead 要求，`tmp/m2/forest7/det*`）

固定树：exe **15:24:18 `862DE7CE831BA33C3DAFB244E9A0C3A22DAE1BC05733396D817163EAEDABB9C3`**；runtime shader 树 `build/verse/shaders/tidewater`（全文件 SHA256 汇总；期间他人仍在 sync，树 hash 有变但 exe 未变）。

- **beach 960×540 ×3（`det7-a/b/c`）**：`3E36507AEC61B6DE6AE08B45D40566A590C811184B33FABF9D1C5E93F64CE650` ×3 **完全相同**。期间 exe sha 3 次均为 `862DE7CE…`；shader 树 hash START `8023afe6cf5712ca…` → a 后 `ce8e001f656c0965…` → b 后 `1a3ae417ea18429a…`（是别人在 sync ocean/wood 等，不是我们；beach 输出仍逐字节不变）。当前树 hash `1a3ae417ea18429af144aee3ac77949cb4c58e90c2ff1f75e682a5499d09f696`。
- **village 960×540（village7 报 `EF9EFF3B…` vs `F5AC95A4…`）**：同一 exe 下 **功能开/关都复现抖动**：
  - 默认（功能开）：a/b/c/d = `84DD76FABC930FF2786B688EBCD0DEB116C995DE092028F5F66D7FE350F05F08` ×4，**e = `A00C0BBE…`** → 与 a 差 **222 px / max 58 / bbox (455,17)-(959,308)**（树冠区）。
  - `TW_CHSC=0;TW_CHSUN=0`（**我们的功能全关**）：a/b = `EF9EFF3BA914D2A4059E6996EE3178381B46CAB885C846800F916B065EB91C3D`（= village7 的 a），**c = `66E6E2AC…`** → a vs c 差 **167 px / max 21 / bbox (455,64)-(959,307)**。
  - **on vs off**：169 px / max 21 / bbox (455,64)-(959,307)，与 off 的两次抖动**落在同一批像素（164/167 重叠）**、量级相同 → 只是同一随机场的另一次采样，不是我们的系统性改动；且 village（sun z 0.596）在我们门控 0.62–0.68 之外、shader `hiK=0`，逻辑上应为 no-op。
  - `TW_TAA=0`（FXAA）下 3 次：a=b=`B1F81747…`，**c=`3D7C1982…`**（差 153 px/max 77，仍抖动）→ **也不是 TAA history**。`--shot` 的 `time` 已被钉在 0.26、dt 固定 1/60，风相固定，故不是风。
  - 结论：**非 carpet VBO（固定机位只首帧 k 变化写一次，且 village k=1 不写入）/ 非 TAA/非本轮 shader**；是既有冠层像素的非确定性（bbox 全在树冠），village7 的 `EF9EFF3B` 恰为功能关的输出。建议由 lead 按“既有问题”收口；若必须逐位复现，可查冠层 impostor/near 的 alpha 浮点排序或 MSAA/云影采样，但不属本轮文件。
- **960×480**：本轮未重拍（baseline `29347F2C…`）；如需要我可在最终集成 exe 上补。
- 960 beach 默认（门控开）= 关（`TW_CHSC=0;TW_CHSUN=0`）= `3E36507A…`（beach 16.2 h z=0.455 门控为 0）。

## 7. 产物
- 报告：`tmp/m2/forest7.md`（本文件）
- **三行裁图（上=ref，中=W15，下=after=forest7 最终）**：`tmp/m2/forest7/crops/`
  `<name>-ref-w15-after.png` + 单行 `*-ref.png`/`*-w15.png`/`*-after.png`：`aerial-forest`、`aerial-dense`、`tLowSun-left`、`village-hillside`、`swashAbove-headland`、`palms-rightfore`、`palms-hill`。
- 全帧 2560×1267 bmp/json/log/png（exe 15:24:18）：`tmp/m2/forest7/final7/`（aerial,tLowSun,swashAbove,village,palms,sunset,beach,pier,boatHelm,night-village,night-aerial）；`final2/`+`final2b/` 为同一 exe 的两个分段（最终集由此拼出）；`final/` 为 15:16:45 首拍（同值，期间 exe 变动，只作参考）。
- 960 确定性：`tmp/m2/forest7/det7-a/b/c.*`（beach ×3）、`detv-a..e.*`（village 功能开 ×5）、`detvoff-a/b/c.*`（village 功能关 ×3）、`detv-notaa-a/b/c.*`（TW_TAA=0 ×3）。
- A/B 中间态：`base`、`noop`、`n2/n3/n4`、`c1`、`s1`、`cs1`、`b1/b2/b3`、`warm1/2`、`w3..w8`、`g1..g3`、`def`、`final2/final2b/final7`、`gateon/gateoff`。
- 脚本：`tmp/m2/forest7/run.ps1`、`stats.mjs`、`crops7.mjs`；备份 Wave15 源文件 `tmp/m2/forest7/w15-base/`。
- **未 commit / 未 push**。
