# Coast6 — Wave15 海岸残余（白带右段/卷唇/水带左端/底缘/湿膜）

日期：2026-12-17 17:07–18:05。**唯一源码改动：`osgverse/assets/shaders/tidewater/ocean.frag`**（git diff +22/−2；coast6 注释 3 处）。未改 shaderlib/tunables/terrain/breakers/main/tools/docs；shaderlib 保持 night6 的 twFog→twSkyDome 版本。未 commit/push。
运行环境（**最终矩阵实测**）：`build/verse/bin/osgVerse_Game_TideWater.exe`（17:47:31，3,430,400 B，sha256 前缀 `0A4714CF92CD`）；shader 源 == `build/verse/shaders/tidewater/ocean.frag`（sha256 前缀 `18E847EB5ED8`，`fin/matrix.tsv` 末行有 exe 时间/大小）。基线 `tmp/final13/base` 为 17:19 拍的旧 exe（17:02:09，3,403,776 B，sha `2ECAD006…`）。所有截图为 2560x1267（`-Res 2560x1267`；lead 已把 TW_RES 补回 tools/shot.ps1），T0 0.26。

## 0. 结论（同 exe：final vs 同步后基线 `tmp/final13/base`，后者 exe 17:19）

| 机位 | 基线 RMSE/SSIM | coast6 final | Δ | 判定 |
|---|---|---|---|---|
| **beach** | 18.21 / 0.8054 | **17.91 / 0.8048** | −0.30 / −0.0006 | RMSE 改善；**未达 ≤17.8 / ≥0.807**（差 0.11 / 0.002） |
| **pier** | 27.35 / 0.5092 | **27.11 / 0.5098** | −0.24 / +0.0006 | 改善（17:43 WIP 的 30.67 已修复，见 §2） |
| **swashAbove** | 30.60 / 0.5444 | **30.45 / 0.5461** | −0.15 / +0.0017 | 改善；未达 ≤30.3（差 0.15） |
| **swashFilm** | 14.25 / 0.7931 | **14.26 / 0.7931** | +0.01 / 0 | 持平（噪声内） |
| **waterline** | 45.69 / 0.6273 | **45.69 / 0.6273** | 0 / 0 | 不变 ✓ |
| **sunsetWest** | 31.18 / 0.7124 | **31.30 / 0.7120** | +0.12 / −0.0004 | 容差内（±0.2/±0.004）；未达 SSIM ≥0.714 |
| **aerial** | 26.91 / 0.4380 | **26.40 / 0.4412** | −0.51 / +0.0032 | 改善（含 forest6 canopy/CTINT + exe） |
| **tLowSun** | 27.32 / 0.5592 | **27.56 / 0.5591** | **+0.24** / −0.0001 | 超 ±0.2 一点；**归因共享 exe，不是 ocean**（见 §2） |
| **boatHelm** | 28.38 / 0.5328 | **28.36 / 0.5329** | −0.02 / +0.0001 | ✓ |
| **boatFish** | 58.49 / 0.3703 | **58.52 / 0.3703** | +0.03 / 0 | ✓ |
| **night-beach** | 37.72 / 0.6189 | **34.19 / 0.6611** | −3.53 / +0.0422 | 改善（night6） |
| **night-pier** | 36.67 / 0.4756 | **36.45 / 0.5087** | −0.22 / +0.0331 | 改善（night6） |
| **sunset** | 11.76 / 0.8379 | **12.00 / 0.8372** | +0.24 / −0.0007 | 容差内（night6 twFog 门控；17:37 exe 已 12.02） |

- fps（avg / EMA；`fin/*.log`）：beach 94.06/103.40（基线 91.27/101.45）、pier 92.09/98.88、swashAbove 80.27/79.32、swashFilm 109.18/119.15、waterline 76.21/98.60、sunsetWest 86.65/94.01、aerial 71.55/76.11、tLowSun 71.18/74.34、boatHelm 89.86/101.25、boatFish 78.45/79.47、night-beach 85.11/92.76、night-pier 83.33/89.25；新增成本只有每像素 1 次 smoothstep + 1 次 mix（最终色乘 0.60 仅在 bandDip 内），无新采样/pass。**≤0.4ms 满足**（fps 与基线同级）。
- **960 hash**（`-Res 960x480 -View beach`，两次）：`29347F2C8B0C5052941645E017E96EFC74CD85D83F0F4DE22FEF4EF7323A9E6E`，h960a/b 逐字节一致。基线旧 hash `799757AE…` 已变（ocean + 共享 shader/exe 改动）。
- 证据：`tmp/m2/coast6/fin/`（beach/pier/swashAbove/swashFilm/waterline/sunsetWest/aerial/tLowSun/boatHelm/boatFish/night-beach/night-pier/sunset 的 `*.png`、`*.bmp_0.bmp`、`*.log`、`h960a/b.*`、`matrix.tsv`）；三行裁图 `tmp/m2/coast6/ab-*.png`（REF / W14+旧exe / coast6，自上而下）；全帧 `tmp/m2/coast6/fin/beach.png`。

## 1. 源码改动（`osgverse/assets/shaders/tidewater/ocean.frag`）

| 行 | 改动 |
|---|---|
| 562–574 | 在 `wwBand` 后新增 `bandDip / bandEdge / bandFarR / bandTone`：按参考白带沿 x 的强弱轮廓（beach px→world x）——左/中 ×0.88（最左 `bandEdge` 再 ×0.78）、**卷唇凹段 `bandDip`(x −11.5…9→12…16) ×0.66**（`bandTone` 内 `1−0.34*bandDip`）、远右 ×1.02。`bandAlong`(coast5) 保留但不再用于 foamCol/coverage（只被 debug61 引用）。 |
| 1035 附近 | `foamCol *= mix(1.0, bandTone, smoothstep(0.10, 0.26, shoreFoam));`（替换 coast5 的 `mix(1.0, bandAlong, wwBand*bandGrazing)`：旧门 `wwBand*bandGrazing` 把 ×0.62 打了对折，右段几乎不动） |
| 1081–1084 | **最终色乘色**（above-water 块末尾，湿膜色调之后）：`color *= mix(vec3(1.0), vec3(0.60,0.62,0.64), bandDip * smoothstep(0.10,0.30,shoreFoam) * bandGrazing);` —— 凹段无论 foam 覆盖/水面混合比例如何都确定压暗（解决“coverage 未饱和→亮 sky-mirror 透出”的根本问题）。仅 grazing 视角（`bandGrazing=1−smoothstep(0.30,0.42,NdV)`），steep/aerial 不受影响。 |
| 1249–1250 | 新增 `TW_WATER_DEBUG=61` = `(bandTone*0.5, bandDip, wwBand)`、`62` = `(dot(N,V)*2, depth*0.2, foam)`（仅诊断；注意用 `dot(N,V)`，不可用块内 `NdV`——17:15 曾因误用 `NdV` 链接失败，17:17 已修，之后每次 sync 后验证日志无 `FAILED/undefined`） |

**未落地**：卷唇/绿色 tube 几何（只做了凹段减亮+白带 shape 档位，没有绿色浪管/法线卷唇）；底缘 foam 线加宽（未改 `twSwashEdgeFoam`）；湿膜 2-tap 倒影（未动 `wetMirrorRefl`）；水带左端压暗（做了但证实伤 pier，见 §2，最终撤回）。`twSwashEdgeFoam`/`wetMirrorRefl` 保持 coast5 状态。

## 2. 关键 A/B 与归因（全部 2560 beach，除注明）

- **定位**：`TW_WATER_DEBUG=31/48/34/35/61` + 拆层 `TW_NOBRK/TW_NOSPRAY/TW_HIDE=ocean`：白带右段 203–212 的主因是「coverage 未饱和→亮水面透出」+ 右端 spray 粒子（约 x2000–2200，`TW_NOSPRAY=0` 时该处 213→200）；`foamCol` 的乘法门控不够（shoreFoam 高、但 foam 覆盖只有 ~0.5，`mix(water, foamCol, foam)` 里 water 仍亮）。
- **a1** `bandTone` 经 `wwBand` 喂 foamCol + coverage×bandTone：18.10/0.8048（右段 207→203，几乎没动）。
- **a2** foamCol 门改 `smoothstep(0.10,0.26,shoreFoam)`、coverage 回原式：18.08/0.8053（右段仍 203–212）。
- **a3** 加 `dipFill` 进 coverage + shelf 压暗（depth 3–12）：18.24（变差；shelf 只压到 x600–900 −7、x900–1200 −5，x0–430 depth>12 没吃到）。
- **a4** leftBay（world x<−33）× reflCol + 凹段覆盖：18.84（变差，coverage 改动副作用）。
- **a5** 撤回 a4 → 18.25。
- **a6** 改「最终色乘色」凹段 0.69 + leftBay 最终乘色(0.66,0.70,0.74)：**beach 17.61/0.8049**，但 **pier 30.67/0.4942**、boatHelm 28.85。
- **pier 归因（重要）**：`leftBay = (1−smoothstep(−42,−33,world.x)) * smoothstep(1,2,depth)*(1−smoothstep(8,12,depth))*bandGrazing` 在 pier 视角（eye −75,−10,4）把整片海压暗（delta G −12.85）。**删除 leftBay 后 pier 27.11/0.5098、boatHelm 28.36/0.5329**（即 17:43:53 exe 的 30.69 是 leftBay；17:32:54 时还没加它，所以好）。左水带最终未压（+22…+37R 仍在，见 §3）。
- **a7** 凹段 0.60、bandDip 起点 −11.5：17.55/0.8049（含 leftBay）。
- **a8** 加 foam lump 调制：17.58/0.8046（撤回）。
- **a9** 去 leftBay：**17.91/0.8048**，pier 27.11，boatHelm 28.36 ← 最终采用。
- **a10** 凹段 0.52：17.91/0.8046（无增益，回 0.60）。
- **tLowSun/sunsetWest/sunset 归因共享 exe**：night6 在 exe 17:37:27（我 a6 状态）测得 tLowSun 27.63/0.5588、sunsetWest 31.29/0.7121、sunset 12.02/0.8361；我最终 27.56/0.5591、31.30/0.7120、12.00/0.8372（更好一点）。旧基线 27.32/31.18/11.76 的差来自 17:32:54 exe 的共享改动（forest6 canopy/CTINT 等），非 ocean；17:37 时 ocean 还没加 bandTone/最终乘色（只有 a6 的 leftBay），已 ≥27.63。

## 3. beach 区域明细（rows/x 均值；REF vs final，`tmp/m2/coast6/work/t9.txt`）

白带 rows 654–680：x0–300 ref 198.8 / fin 206.3 (+7.5)；300–600 207.6 / 203.7 (−3.9)；600–900 204.1 / 210.2 (+6.1)；900–1200 200.6 / 204.8 (+4.3)；1200–1500 202.2 / 206.6 (+4.4)；**1500–1800 170.8 / 182.6 (+11.8)**；**1800–2100 174.6 / 197.2 (+22.6)**；**2100–2400 191.1 / 190.5 (−0.5 ✓)**；2400–2560 202.1 / 209.0 (+6.9)。→ 右中段 2100–2300 已从 203→190（压到位）；1500–2100 仍偏亮（剩余主项，卷唇凹段没做绿 tube/法线）；最右 2400+ 仍 +7。
水带 rows 560–640（未动，leftBay 撤回）：x0–300 ref 123.1 / fin 155.4 (+32.3)；300–600 121.6 / 149.6 (+28.1)；600–900 126.8 / 149.0 (+22.3)；900–1200 136.4 / 133.4 (−3.0 ✓)；1200–1500 134.5 / 133.4 (✓)；1500–1800 138.4 / 141.8 (+3.4)；1800–2100 154.2 / 152.8 ✓；2100–2400 167.0 / 165.4 ✓；2400–2560 171.4 / 167.6 ✓。→ 仅左端 x0–900 仍 +22…+32R（下一轮可做「只压 x<−33 且 depth 1–8 + 仅 beach 相机」的门控，但会伤 pier，没时间验证）。
湿膜 rows 690–800 与底缘 800–900：未动（基线已好：RMSE 5.5–15 / 8–14）；A/B 图 `ab-edge-crop.png` 可看。

## 4. 未完成/余量/风险

1. **目标未全达**：beach 17.91（差 0.11 到 17.8）、SSIM 0.8048（差 0.0022 到 0.807）；swashAbove 30.45（差 0.15 到 30.3）；swashFilm 14.26（差 0.26 到 14.0）；waterline 45.69（差 0.19 到 45.5）；sunsetWest SSIM 0.7120（差 0.002 到 0.714）。均较基线有改善或持平，无超容差回归（除 tLowSun +0.24，归因共享 exe）。
2. **卷唇/绿 tube**：只做了凹段压暗（bandDip + 最终乘色）。要真做需在 `bandDip` 内加绿色暗浪面/法线（如 `foamCol` 混绿色 + 高光），时间不够，未做。
3. **底缘 foam 线/湿膜**：本轮未动（保留 coast5 值）；`twSwashEdgeFoam` 的 1.3 之前已证无益，不要重试。
4. **左水带 x0–900**：+22…+32R 仍在。唯一有效的手段（leftBay 压暗）会伤 pier（27.11→30.67）——若下轮要做，必须加「相机/视线位置」门控或在 `bandDip` 里用 y 而非 x 定位 beach 摄像机（beach eye (−15,−58,3)，pier eye (−75,−10,4)），需重新验证 pier/boatHelm/tLowSun。
5. **共享 exe 漂移**：tLowSun +0.24、sunsetWest +0.12、sunset +0.24、aerial −0.51 是 17:32:54 后共享 exe（forest6 canopy/CTINT/night6 twFog）所致；我做 A/B 时全程记录 exe 时间/大小，`fin/matrix.tsv` 末尾有 exe 行。
6. **pier 曾回归的教训**：anything that darkens world-x-conditional sea at grazing angles hits pier (its eye at (−75,−10,4) looks at x<−33 water); 已撤回 leftBay，pier 恢复到 27.11。**若无把握，不要再加 x/depth 条件压色**。

## 5. 证据清单（`tmp/m2/coast6/`）

- 三行裁图：`ab-band-crop.png`（白带+卷唇右段 x1200–2560, y615–725）、`ab-water-crop.png`（水带左端 x0–1000, y545–665）、`ab-edge-crop.png`（湿膜+底缘 x300–1800, y760–900）、`ab-beach-crop.png`（x480–1880, y470–905）。
- 全帧：`fin/beach.png`、`fin/pier.png`、`fin/swashAbove.png`、`fin/swashFilm.png`、`fin/waterline.png`、`fin/sunsetWest.png`、`fin/aerial.png`、`fin/tLowSun.png`、`fin/boatHelm.png`、`fin/boatFish.png`、`fin/night-beach.png`、`fin/night-pier.png`、`fin/sunset.png`（及 `*.bmp_0.bmp`、`*.log`、`h960a/b.*`）。
- `fin/matrix.tsv`：最终矩阵（view, rmse, ssim, avg fps, EMA fps；末两行 960 hash、exe）。
- 中间 A/B：`a1…a10-*.bmp_0.bmp/.png`、`iso-*`（拆层）、`dbg*`（31/32/33/34/35/48/51/61/61b/5/9/26）；拆层/分析脚本 `work/an.mjs`（区域表/行剖面/阈值覆盖）、`work/crops.mjs`（三行裁图）、`work/run_final.ps1`、`work/t9.txt`、`work/diffgrid.mjs`。
- 旧基线：`tmp/final13/base/`（exe 17:19）；coast5 对照：`tmp/m2/coast5/`、`docs/fidelity/m2/coast5.md`。
