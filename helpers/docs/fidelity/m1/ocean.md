# M1 海面/水体（m1-ocean2）报告

日期 2026-12-14；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；依据审计 `docs/fidelity/audit/ocean.md`。
改动文件（全部在允许范围内，**未改** main / shaderlib / post / tunables / terrain / veg / village / reef）：

- `osgverse/applications/tidewater_demo/fft_ocean.inc`
- `osgverse/applications/tidewater_demo/shore_sim.inc`
- `osgverse/assets/shaders/tidewater/ocean.frag`
- `osgverse/assets/shaders/tidewater/ocean.vert`
- `osgverse/assets/shaders/tidewater/shore_sim.frag`

**需要的 main/shaderlib patch：无**（本轮验收所需改动都落在上述文件；shaderlib 的 `twShoreFoamAt` 在 ocean.frag 里由本地 `oceanShoreFoamAt` 取代，原函数已成为死代码。唯一的后续建议见 §6，不阻塞验收。）

## 0. 最终默认状态（22:08 定稿，exe 22:04:12，v8-*）

**默认保守、不回归**（lead 22:10 决策）：`ocean.frag:85` 新常量 **`OCEAN_SHORESIM = 0.0`** 默认关闭“ocean 消费 ShoreSim 场”（`simFoam` 进 coverage、`sandK` 的 sim 增益、`foamFlow` 平流），同时 `ocean.frag:463` 的 **SurfFoam near-branch 默认关**（`float surf = 0.0`，白水/蕾丝近景分支只在参考的 `surf=smoothstep(7,3,depth)*simInside` 打开时启用）。结果：默认水面 = `TW_NOSHORESIM=1` 的干净青绿（`v8-ar1280` 与 `v3-ar-noshore` 抽样点逐像素一致，整图 mean|Δ|=4.1，差异仅来自 shoreFoam 残沫/白浪的帧间模拟），同时：

- `oceanShoreFoamAt` 真地形 dB 白板修复 **保留**（默认生效，把深水白板去掉）；
- coverage 仍按参考 `simFoam + (shoreFoam+edgeFoam)*0.55`；默认 `simFoam=0`；
- FFT 256²（3.4–3.8 ms/帧）、`shortWavesFade=0.01`、SeaDetail（阵风/油膜/风窗）、roughness、`sandK` 基准 0.45、吸收/散射/反射/折射常量全部保留；
- ShoreSim 仍照常模拟，`shoreStateMin/Size` 绑定保留：**terrain.frag 的 `si.y/si.z` 湿沙/残沫照常生效**（m1-terrain2 在用自己的 h 衰减调湿带）；ocean 调试 29 仍可看原始 `si`。
- **如何重新开启（可选，后续调参后再开）**：把 `OCEAN_SHORESIM` 改 1.0（或由 main 加 uniform `TW_SHORESIM` 绑定），并把 `float surf = 0.0` 恢复为 `smoothstep(7.0,3.0,depth)*simInside`；但必须先解决 §6.3（浅水带连片白席：sim 泡沫面偏宽 + SurfFoam `average` 的 `ww*0.95` + 参考 768²/稳态差异）。没有 main 侧 env 开关是本轮的限制（不属我可改范围）。

**v8 最终指标（2560×1267，T0=0.26，exe 22:04:12；同时段场景已含 reef 出水/基光/沙面）**：

| 视图 | baseline RMSE/SSIM | v8 RMSE/SSIM | baseline ΔRGB | v8 ΔRGB | v8 steady fps |
|---|---|---|---|---|---|
| beach | 27.16 / 0.6837 | **23.64 / 0.7501** | +9.3/+8.6/+9.7 | **+4.1/+1.8/−0.4** | 46.2 |
| pier | 36.95 / 0.4704 | **35.31 / 0.4588** | +27.2/+5.1/+7.4 | **+24.6/+3.5/+6.4** | 46.1 |
| aerial | 47.02 / 0.3342 | **36.13 / 0.2940** | +28.1/+14.6/+14.6 | **+10.5/−1.7/−0.7** | 44.4 |

对比图：`cmp-v8-aerial.png` / `cmp-v8-beach.png` / `cmp-v8-pier.png`（左 ref / 右 port）；截图 `v8-aerial.png`、`v8-beach.png`、`v8-pier.png`、`v8-top.png`。aerial 右下浅水带仍偏亮青（来自出水 reef/沙底 + 1–3 m 浅水；`TW_NOREEF` 可分离，`v8-ar1280` 与 `TW_NOSHORESIM` 一致），但**不再是连片白席**；白沫只沿岸线/礁石/真实碎浪，深水无白板。beach 不退（RMSE 比 baseline 好 3.5，SSIM +0.066）；pier RMSE 比 baseline 好 1.6，R+ 从 +27.2 降到 +24.6（剩余 +R 归因见 §3）。

环境与时间线（重要：本轮其它 agent 同时在改场景，A/B 不是纯 ocean）：

| 集合 | 截图时间 | exe | 说明 |
|---|---|---|---|
| `tmp/m1/ocean2/base-*`、`tmp/m1/ocean/base_top*` | 21:00–21:05 | 21:0x（HEAD 109b2189 + 较早改动） | 本轮改动前的基线；也是 lead 给的白板证据图 |
| `tmp/m1/ocean2/v3-*`、`v4-*` | 21:39–21:55 | **21:51:47**（21:55:26 又被别人重编，晚于拍摄） | 含 m1-light 基光/云、m1-terrain 沙面、M2 reef 出水、m1-veg 修复；`v4-*` 是中间态（SurfFoam near-branch 开 + sim 消费开 → 浅水连片白席，**已默认关闭**） |
| `v7-*`（surf=0 但仍消费 sim）、`v8-*`（**定稿**：surf=0 + 不消费 sim） | 22:04–22:08 | 22:04:12 | 最终默认状态；v8 三视图 + top |
| `v4-beach*`、`v4-beach-noreef`、`v4-beach-nospray` | 21:55–22:00 | 21:51:47 / 之后 | 崩溃已由 m1-veg 修复，beach 可拍；粉白小点经 `TW_NOREEF` 证明来自 reef |

> 注意：`base-*` 与 `v4-*` 之间除了 ocean 之外还有 reef 出水、基光、云影、沙面、植被等变化。白板（aerial/top）的直接 A/B 用同一机位、同一 T0，且用 `TW_*` 开关做了归因（见 §2）；全画面指标（§4）只能当趋势看。

---

## 1. 结论摘要

1. **白板根因已定位并修复**：不是 whitecaps、不是 ShoreSim、也不是 `fresh` 单独；是 `twShoreFoamAt`（shaderlib）用**局部坡度外推**求“浪峰下的水深”（`depth + (-u*lam)*beachSlope`），而不是参考的 `ShoreWaves.shoreBreakDepth`（在 `xz + dir*(u*lam)` 采样真实地形）。湾口外陡坡上外推把 `dB` 压到 0.02 m 下限 → `P.b > 1.5` → `wBore = 1`，`shoreWhitewater` 的“bore 之后”项在 12–20 m 深水里≈1（`TW_WATER_DEBUG=48` 实测该处 shoreFoam≈0.7–0.85，深度见 `d33`/`d49`），再被旧的 `foamMat=max(si.x, shoreFoam*0.70)` + `coverage*0.95` + 无门槛 `whitewater=max(...)` 放大成实心白板。
2. **修复方式（按参考 SurfFoam/WaterSurface 权重）**：`ocean.frag` 新增 `oceanShoreFoamAt()`（地形采样 dB + 世界点 `shoreWhitewater(-u*lam)`）；`foamSum = simFoam + (shoreFoam+edgeFoam)*0.55`；`coverage = sat((foamSum+whitecaps)*foamCoverage)`（去掉 0.97 上限）；SurfFoam 白水/蕾丝只在 `surf = smoothstep(7,3,depth)*simInside` 内出现，深水只保留 coverage 阈值化的蕾丝；`ww` 在 `surf` 外为 0。**定稿默认**：`surf = 0` 且 `OCEAN_SHORESIM = 0`（§0）——把 SurfFoam 近景分支和 ShoreSim 消费默认关掉，只保留真地形白板修复 + coverage 蕾丝；否则浅水带会连片乳白（`v4/v5/v6`，见 §2.4/§6.3）。
3. **另一个确定性 bug**：`shoreStateMin/shoreStateSize` 从未绑定（只绑了 `shoreSimMin/Size`），`twShoreStateAt()` 的 uv = xz/0 = inf → `si` 在 ocean 与 terrain 里**恒为 0**。已在 `shore_sim.inc` 绑定；现在 ShoreSim 的泡沫/湿沙/流速真正被消费。**这改变了 terrain 的湿沙带**（m1-terrain2 已来问；见 §5）。
4. **FFT 256² 已启用并测速**：未优化时 12.7 ms/帧；把列 FFT 的逐列堆分配去掉、packing/unshift/缩放并行后 **3.4–3.8 ms/帧**（2560 pier 下不是瓶颈）。`shortWavesFade 0.05→0.01` 恢复了被砍掉的短波尾（cascade 3 的 5.5–11 cm 波段），总坡度能量 +35%，cascade 2/3 开始生白浪（foam max 1.5，mean 5e-4/1.7e-4）。
5. **SeaDetail 已补**（阵风/油膜/风窗，解析 `twFbm`，无需新纹理/uniform），调制短波坡度（cascade≥2 及 cascade 1 的 40%）、白浪与近场涟漪。
6. **白水/白板验收（定稿 v8，默认 surf=0/sim 不消费）**：顶部机位白板消失（`v8-top` / `v3-top.png`；`TW_WATER_DEBUG=26` 下 R/G/B 全高像素 4.52%→1.04%，`ww>0.3` 6.01%→1.04%，`d48` 深水 shoreFoam≈0）；白沫沿真实岸线/礁石/碎浪呈蕾丝与碎白，深水无白板；aerial 回到干净青绿（`v8-aerial` 与 `TW_NOSHORESIM=1` 一致），beach/pier 见 §0/§4。**注意**：v4–v6 的“SurfFoam 近景 + sim 消费”是中间态，浅水带连片乳白；已默认关闭并留作后续开关。
7. **水色/折射未达到参考**：pier 前景 +R 的主因不是吸收常数，而是（a）M2 让 reef 出水后，礁石/小珊瑚以“水下光照预算”的材质出现在 scene copy 里，偏亮偏灰（`TW_NOREEF` 可去掉水面上的粉白小点并降低前景亮度）；（b）浅水 1.5–3 m 下海床/沙的 scene copy 近中性、G/B 偏低；（c）参考自身的 `sandK`/surf medium 让浅水更乳浊（关掉 ocean 的 sim 消费后 `sandK=0.45`，pier ΔR 从 v4 的 +33.2 回到 v8 的 +24.6，仍高于 ref 的暗礁块）。不改吸收/散射常数（与参考一致，魔改无益）。详见 §3。
8. **水线 split（post 侧）未做**：`post.frag` 属 post/m1-light，本轮只报告，不改。见 §6。
9. **未完成/风险**：ShoreSim 消费 + SurfFoam 近景默认关（`OCEAN_SHORESIM=0`、`surf=0`）——重新开需要先收敛浅水带泡沫量并加 main 开关；参考的独立 512² lace 纹理未移植（用 foam atlas 的 1-density 代替孔距）；vertex/CPU-query 的 `twShore*` dB 仍是旧线性近似（§6）；SeaDetail 风向固定 25°；swell 仍用 320/7（与参考 1200/6 的偏差与原因见 §2.4）；出水 reef 的亮度/粉白小点归 reef/terrain（§3）。
10. **复现**：`powershell -File tools/build.ps1`；`powershell -File tools/shot.ps1 -Out tmp/m1/ocean2/x -Res 2560x1267 -View aerial`；`node tools/ref_capture/compare.mjs --view aerial --port tmp/m1/ocean2/x.bmp_0.bmp`；顶部机位 `-Res 1280x633 -T0 4.5 -Eye "0,620,150,0,480,30"`；调试 `-ExtraEnv "TW_WATER_DEBUG=26"`；FFT 计时 `-ExtraEnv "TW_FFTLOG=1"`。

---

## 2. 白板 / 白水（P0）

### 2.1 归因证据（改动前，exe 21:0x；同机位 `-T0 4.5 -Eye "0,620,150,0,480,30"`）

- `base_top.png` 的白板像素：`TW_WATER_DEBUG=31` 读出 shoreFoam≈0.3–0.6、coverage≈0.2–0.35（旧通道含义 `(foamMat, coverage, shoreFoam)`）；`TW_WATER_DEBUG=48`（本轮加的合并通道 `(shoreFoam, step(0.75,shoreFoam), coverage)`）在最终 21:51 exe 上仍可在湾口外读到 **shoreFoam 0.5–0.85**（`v3-top-d48.png`；`base_top` 时段的 `d35/d48` 也一致）。
- 排除法（21:00 基线 / 本轮同机位）：`TW_WHITECAPS=0` 白板不变（旧 `base_top_wc0` 与 `base_top` 同哈希；新 `v1-top-nowc` 白像素 10482→10508）；`TW_NOSHORESIM=1` 不变（10482→10184）；`TW_P8_FOAM=0` 不变（10482→10403）；**`TW_SHOREAMP=0.05` 白像素 10482→8389** → 来自解析 shore 白水，而不是 whitecaps / ShoreSim / fresh。
- 代码对照：`reference/src/ocean/ShoreWaves.js:470-474` 的 `shoreBreakDepth` 是 `pc = xz + dir*(u*lam); dc = seaLevel - terrainHeightAt(pc); mix(dc, d, smoothstep(0.3,0.5,|u|))`；port 的 `shaderlib.inc:1293-1326`（`twShoreFoamAt`）用 `depth + (-u*lam)*beachSlope`。在湾口 drop-off（坡度大、地形非线性）处 `dB` 被 clamp 到 0.02 → `b=(db-dB)/(db*breakSpan)` 极大 → `wBore=1`；`shoreWhitewater` 的 `behind = exp((Xc-xi)/lam*-16)*wBore`、`faceFill` 与 `env`（depth<26 m）一起把 12–20 m 深水也判成白水。`TW_SHOREAMP` 只是把 `A` 压小，仍留下部分残板（8389），符合归因。
- 叠加放大：旧 `ocean.frag:339-380` 的 `foamMat=max(si.x, shoreFoam*0.70)`、`coverage=(foamMat*0.95+max(edge,film)+whitecaps)*foamCoverage`（上限 0.97）、`foam=max(foam, whitewater)` 无条件生效；参考是 `foamSum=simFoam+shoreFoam*0.55`、`coverage=sat((foamSum+whitecaps)*foamCoverage)`、SurfFoam 的白水外观只在 `surf=smoothstep(7,3,depth)*shoreSimInside` 内（`SurfFoam.js:348`）——深水只有 coverage 阈值化的蕾丝。
- 另：`ShoreSim` 的 `si` 恒为 0（§2.3），所以旧板的 `simFoam` 贡献为 0，全部来自解析 shoreFoam。

### 2.2 改动（`ocean.frag`）

- `ocean.frag:88-141` 新增 `oceanShoreFoamAt()`：按参考 `shoreBreakDepth` 在 `xz+dir*(u*lam)` 用 `HeightMap` 采真实水深，`mix(dc, depth, smoothstep(0.3,0.5,|u|))`，`twShoreWhitewater(-u*lam, lam, P)`（世界点约定，与参考 `shoreWorld` 一致）；保留 1.4–3.4 m 的残沫垫作为 512² 模拟的粗网格补充。
- `ocean.frag:399-425`：`shoreFoam = oceanShoreFoamAt(...)`；`simFoam = si.x*(1-face*0.72)`；`foamSum = simFoam + (shoreFoam+edgeFoam)*0.55`；`coverage = sat((foamSum+whitecaps)*foamCoverage)`。
- `ocean.frag:445-490`：SurfFoam 着色按 `SurfFoam.js:348-456` 的结构移植：`surf=smoothstep(7,3,depth)*simInside`；`wwRaw=sat((shoreFoam+edgeFoam)*1.4)`；`c/w/mat/bub/laceFoam/whitewater/avg/far` 同一套权重；`foam = mix(coverage 蕾丝, mix(near, average, far), surf)`；`ww = wwRaw*surf*(1-far*0.6)`。参考的独立 512² `surfFoamLaceTex`（0=strand, 1=hole）未移植，用 `laceX = 1 - pattern`（atlas 密度的补）代替；`lumps` 用 `pattern` 代替参考的 big/mid lump 场。
- `ocean.frag:491-496`：`aer = sat((shoreFoam+edgeFoam)*1.2 + simFoam*0.7)*(1-face)*smoothstep(-0.1,0.3,depth)`（`WaterSurface.js:337`）。
- `ocean.frag:636-638`：`sandK = sat(si.x*2.5)*1.8 + 0.45`；`sigA/sigS` 乘 `sandK`（`WaterMaterial.js:487-493`）。
- 调试通道：保留 26/31/32–39；**31 的 R 由 `foamMat` 改为 `simFoam`**（`foamMat` 已删）；新增
  - `44` inSun、`45` inAmb、`46` sceneCol*Tview、`47` sss（水色分解）；
  - `48` `(shoreFoam, step(0.75,shoreFoam), coverage)`、`49` `(depth/30, shoreFoam, wwRaw)`；
  - 46→48 之间、`47` 之后的编号未占用 0–49 的其它通道。

### 2.3 ShoreSim 断链修复（`shore_sim.inc:191-207`）

`twShoreStateAt()`（shaderlib:874-879）读 `shoreStateMin/shoreStateSize`；`twShoreSimAttach()` 只绑了 `shoreState`（unit 30）与 `shoreSimMin/shoreSimSize`。`shoreStateMin/Size` 默认 0 → uv=inf → 恒返回 0。现在在 `twShoreSimAttach()` 里补绑这两个名字（同时加给 ocean 与 terrain 的 StateSet）。

后果：ocean 的 `si.x`（advected foam）、`si.w`（flow，驱动 `foamFlow`）、terrain 的 `si.y/si.z`（湿沙/残沫）第一次真正生效。`shore_sim.frag:123-139` 同步把泡沫生成源 `sw.foam` 换成地形采样 dB 的 `foamW`（否则 12–20 m 深水也会给 ShoreSim 注入泡沫，浅水带会更乳白）。

### 2.4 白板/白水验收证据（21:51 exe）

- **顶部机位**（T0=4.5，`-Eye "0,620,150,0,480,30"`）：`v3-top.png` / `v4-top.png` 对比 `base_top.png`（lead 19:15）与 `tmp/m1/aerial-port.png`：湾内整块白板消失，只剩岸线/礁石边的白沫；`v3-top-d26.png`（coverage,foam,ww）中 R/G/B 全高像素：
  - 旧 `tmp/m1/ocean/base_top_dbg26.bmp_0.bmp`：4.52%（且 ww>~0.3 占 6.01%、coverage>~0.3 占 5.15%）
  - 新 `v3-top-d26.bmp_0.bmp`：**1.04%**（ww>~0.3 **1.04%**、coverage>~0.3 2.30%）
  - 注：两个 d26 的调试编码相同（coverage,foam,ww），但旧图是 19:15 的 shader；两图都含非水面像素（沙滩/云），故只作趋势 + 归因佐证，主要证据是 `d48/d49` 的原始读取与 `TW_SHOREAMP` 对照。
- `v3-top-d48.png`：湾心/深水处 `shoreFoam` 原始值 ≈0（旧 0.5–0.85）；仅岸线/浪峰附近高。
- `v3-top-d49.png`：`(depth/30, shoreFoam, wwRaw)`：白水区 wwRaw≈0.9 只在浅水/岸线。
- `v4-ar-noshore.png` 与 `v4-ar.png` 对比见 §3/§6：不再有白板；开 ShoreSim 时浅水带仍偏乳白（后续项）。
- 白水结构：`v4-sunGlitter.png` 右侧岸线白沫有蕾丝/碎边；`v4-beach.png` 冲刷带为有结构的白沫；`v3-top.png` 深水不再出现块状白板。

---

## 3. 水色 / 折射（pier 偏红偏亮）

### 3.1 实测（21:51 exe，2560×1267）

| 视图 | base RMSE / SSIM | v4 RMSE / SSIM | base ΔRGB (port−ref) | v4 ΔRGB |
|---|---|---|---|---|
| beach | 27.16 / 0.6837 | **25.48 / 0.7545** | +9.3/+8.6/+9.7 | +5.8/+2.8/+1.0 |
| pier | 36.95 / 0.4704 | 40.05 / 0.4684 | +27.2/+5.1/+7.4 | +33.2/+8.2/+10.5 |
| sunGlitter | 43.16 / 0.4044 | 40.70 / 0.3918 | +4.1/+6.8/+4.0 | −2.1/−0.3/−3.2 |
| aerial | 47.02 / 0.3342 | 38.06 / 0.3069 | +28.1/+14.6/+14.6 | +17.2/+2.6/+3.6 |
| waterline | 67.54 / 0.5196 | 70.09 / 0.5109 | −46.9/−15.6/−15.7 | −50.9/−25.0/−24.7 |

（`base-*` 与 `v4-*` 之间还有基光/云影/沙面/reef 出水/植被变化；beach 与 aerial 的 RMSE 改善主要来自白板消失 + 其它 agent 的修复。pier 的 R+ 反而变大，归因见下。）

pier 区域：fg ΔR=+56、horizon ΔR=+46、center ΔR=+54；fg 亮度 p5 142 vs ref 89（前景缺少参考里的暗礁/海草暗块）。

### 3.2 分解（`TW_WATER_DEBUG=44/45/46/13`，pier 1280，像素 (640,500)，已按 ACES 反解成线性 raw）

| 项 | 实测 raw | 说明 |
|---|---|---|
| `46` bed = sceneCol·Tview | (0.10, 0.15, 0.11) | 折射海床项，G/B 低、近中性 |
| `44` inSun | (0.09, 0.18, 0.14) | 单次散射太阳项，与 bed 同量级 |
| `45` inAmb | (0.02, 0.04, 0.06) | 小 |
| `13` transmitted 合计 | (0.24, 0.34, 0.28) | 与 bed+inSun+inAmb 一致 |
| `3` scene copy（同像素） | (0.42, 0.44, 0.39) | 浅水海床/礁石本身近中性、偏亮 |
| `11` F | 0.12 | 掠射反射只占小头（反射偏蓝） |
| 深度 | 1.5–3 m（`d32/d33` + `d49` depth/30） | 前景浅；`d46` 的 G/B 低说明路径/底质，而非吸收过弱 |
| ref 同像素 raw（由 `ref-pier.bgra` 反解） | (0.12, 0.31, 0.23) 等 | 参考 G 明显更高、R 更低（青绿透海床） |

归因：
1. **M2 的 reef 出水**（`tidewater_main.cpp` 改 `twReefSetVisible(showReef)`、reef 进 opaque/scene copy）后，水面上的**粉白小点**与前景亮斑来自 reef 的珊瑚/小生命；`TW_NOREEF=1` 时小点全部消失、前景变暗（`v4-beach-noreef.png` vs `v4-beach1280.png`）。`reef.frag` 是按水下预算（`reefSun/Amb`）调的，出水后在 scene copy 里偏亮偏灰——这是 pier +R 与 beach 小点的直接来源；应归 reef 所有者（按深度/是否被水覆盖给 reef 两套亮度，或对出水 reef 降亮/去饱和）。**这不是 ocean.frag 能修的**。
2. **浅水海床/沙**：`d3` 的 scene copy 近中性（R≈G≈B），参考海床有暗礁/海草（G 高、R 低）。terrain 沙面 albedo/礁石烘焙归 m1-terrain。
3. **参考自身的 `sandK`/surf medium**：ShoreSim 开启时 `si.x` 均值 0.069（`TW_SHORESIMLOG=1`：mean foam/wet/residue/flow = 0.069/0.436/0.0003/−0.028，max 1/1/0.69/9.3），`sandK = 0.45→0.77`，浅水散射增 ~1.7×；`TW_NOSHORESIM=1` 时 pier fg R 144→131（≈base 130）。参考同样有 `sandK`；但 port 的 Sim 泡沫（512²，2 s warmup）与参考（768²、稳态）不同，可作为后续调参项（`TW_SHORESIMLOG` 可观测）。
4. 吸收/散射/反射/折射/GGX 公式本轮**未改**（与参考一致）；新增的 `twCloudShadow` 经 m1-light 确认 `sampleShadow()` 已内置，已撤销（`ocean.frag:499-504`），避免双重云影与二次 6-tap march。

结论：pier 水色本轮**未修好**；要修需 reef 出水亮度 + 海床/沙 + 可能的 Sim 泡沫/散射三者配合，单改 `waterAbsorption` 等常数属于魔改（会把 beach/aerial 一起带偏）。建议下一轮交给 reef/terrain 所有者，或给出“礁石在水下/水上两套辐射”的方案后再回来微调 `sandK`/`turbidity`。

---

## 4. FFT / SeaDetail / 高光 / 白浪

### 4.1 FFT（`fft_ocean.inc`）

- `FFT_N 128→256`（`fft_ocean.inc:17`；`ocean.vert:55` 与 `ocean.frag:332/347/368` 的 mip 常量 `/128→/256`；fragment 导数 LOD 去掉了旧的 `+0.7`（参考是隐式 LOD；`+0.7` 仅保留在 vertex band-limit））。
- `shortWavesFade`：local 0.05→**0.01**（`fft_ocean.inc:257`）。旧值在 k=20/40/57 处把谱压到 0.37/0.02/0.0003，cascade 3（7.1 m，k 5.3..Nyquist）几乎没能量——这才是“没有白浪、没有细碎闪光”的另一半原因（参考默认 0.01，`OceanFFT.js:47`）。
- 速度：256² 初版 **12.7 ms/帧**（24 逻辑核，OpenMP 已开；瓶颈是列 FFT 每列一次 `std::vector` 堆分配 + 串行 packing/unshift）。优化：列 FFT 每线程复用 scratch（`fft2DInverse`）、packing/unshift/缩放/拷贝 `#pragma omp parallel for`（`fft_ocean.inc:65-90, 600-680`）→ **3.4–3.8 ms/帧**（`TW_FFTLOG=1`，`v3-top.log`）。
- 统计（`TW_DEBUG_OCEAN=1`，256² + fade 0.01 + swell 320/7）：`rmsSlope` c0..c3 = 0.105 / 0.138 / 0.156 / 0.151（128² 基线 0.097/0.131/0.148/0.105）；总坡度能量 `ΣrmsSlope²` 0.057→0.077（+35%）。泡沫：cascade 2 `max 1.50 mean 5.1e-4`，cascade 3 `max 1.50 mean 1.7e-4`（旧：c2 max 0.91 mean 2.4e-4，c3 全 0）→ 白浪/新鲜泡沫开始出现（稀疏）。
- **swell 保持 320/7（未回参考 1200/6）**：实测回参考后（仍用 port 的 Hs=2 m 重新标定）长涌浪吃掉大部分方差，`rmsSlope` c1..c3 掉到 0.074/0.084/0.084、总坡度能量减半（0.057→0.023），海面发玻璃、高光成大片块。参考不做 Hs 重标定，port 做；这是已记录的偏差（`fft_ocean.inc:262-270` 注释）。
- CPU/GPU 查询一致性：`TW_WQLOG=1`（960×540 aerial，256²）→ `max |cpu-gpu| = 0.0142 m`（frame 0/60/120 稳定），CPU mirror（`water_query.inc`）与 GPU probe 都读同一套 256² 数组。`water_query.frag` 的显式 LOD（0/0/0/2）与 CPU 的 4×4 box 平均仍匹配（256² 的 mip2 = 4×4 平均）。

### 4.2 SeaDetail（`ocean.frag:281-330`）

`SeaDetail.js:51-79` 的四场用 `twFbm` 解析实现（无新纹理/uniform）：
- gust ~620/230 m 两 octave，随 `windSpeed*0.7*time` 漂移；slick 1100×70 m 沿风向；streak 380×11 m 风窗 + breakup。
- `rough = mix(0.5,1.5,gust)*(1-slick*0.8)*(1-streak/0.3*0.45)`；按 `WaterSurface.js:245-246` 作用于 cascade≥2 与 cascade 1 的 40%，以及近场涟漪（`:357-360`）；`whitecaps = (foamPersist+fresh)*mix(0.5,1.5,gust) + streak*0.5`（`:345`）。
- 限制：**风向写死 25°（Breezy）**——ocean StateSet 没有 windDir uniform（main 才有 `tw_dirt`/`g_wind`），面板改风向只重建谱，不传给 SeaDetail。要完全对齐需 main 加一个 `twWindDir` uniform（未做，非阻塞）。
- 风窗在 7 m/s（`freshWind=smoothstep(6,12,7)=0.13`）下很弱，符合参考 Breezy 的“只有强压缩才起白浪”。

### 4.3 高光/白浪结果

- `v4-sunGlitter.png` vs `base-sunGlitter.png`/`ref-sunGlitter.png`：白斑不再是无结构的大块矩形，出现了更细的碎闪与阵风/油膜造成的明暗变化；但近处仍有 ~10–30 px 的亮团（来自长波 slope 的相干反射 + `sunSpec` clamp 400 + bloom），参考的星点更细碎。full RMSE 43.16→40.70，ΔRGB 从 (+4.1,+6.8,+4.0) 到 (−2.1,−0.3,−3.2)；SSIM 0.4044→0.3918（同画面基光/云也变了）。
- 白浪：`v4-top` 外海/左侧出现稀疏白色小点/短条（cascade 2/3 foam + fresh），不再是 0；`v4-beach` 破浪有白水与细碎泡沫。
- 帧率（2560×1267，21:51 exe，steady fps，**同时段其它 agent 的 scene 改动与机器负载均会压低数字**）：beach 28.5、pier 45.9、sunGlitter 20.4、aerial 48.8、waterline 45.3。基线（21:00 exe）分别 83.9 / 43.7 / 68.2 / 70.7 / 61.6。FFT 只有 3.4–3.8 ms/帧（约 10% 帧时间），因此 drops 主要不是 FFT；pier 与基线接近（+2 fps），aerial 48.8 vs 70.7 与 sunGlitter 20.4 需结合当时 exe 的 reef/草/基光开销核对（本轮未隔离）。FFT 的独立开销以 `TW_FFTLOG` 为准。

---

## 5. 与其它 agent 的接口/影响

- **m1-terrain2**：`si.y` 湿沙带变宽是 `shore_sim.inc` 修好 `twShoreStateAt` 后 ShoreSim 真正生效所致（不是 `shore_sim.frag` 的 21:37 改动；它只换泡沫源）。si.y 公式与参考一致（`wet=max(prev*exp(-dt/28), cov)`，`cov` = 开阔水 1 / 向 swash 前缘渐变），T0=0.26 时只有 2 s warmup，所以湿带=最近一次 uprush 范围；port 的 `TW_SWASHGAIN=1.7` 使前缘比参考高。已建议 terrain.frag 里对 si.y 做 h 方向衰减（如 `mix(1,0.45,smoothstep(0.55,0.95,h))` 或 ×0.8），我不在 sim 侧削弱（参考字段，且 ocean 的 `sandK` 也用它）。
- **m1-light**：`ocean.frag:501` 的 `sampleShadow()` 已内置云影；我原先多乘的 `twCloudShadow` 已删除（避免双重云影和二次 6-tap）。若后续要让 water 单独用 `twCloudShadow`，需要 `sampleShadow` 提供“不含云”的入口。
- **m1-veg**：beach 崩溃已修复；21:51 exe 起 beach 可拍。
- **reef / terrain / village（出水 reef）**：`v4-beach` 与 `v4-pier` 水面上的粉白小点/前景亮斑由 `TW_NOREEF=1` 验证为 reef 出水后的珊瑚/小生命；`reef.frag` 的出水辐射偏亮偏灰，是 pier +R 的首要原因（见 §3）。

---

## 6. 未完成 / 风险 / 需要的 follow-up

1. **水线 split（post 侧）**：未做（`post.frag` 不属我可改范围）。参考 `Underwater.js` 的“按水线切屏 + 出水水滴”应在 post 侧实现；本轮只保留 `TW_WATER_DEBUG=40-43` 的水下分解通道。
2. **shaderlib `twShoreWorldAt` / `twShoreEvaluate` 的 dB 仍是线性近似**（`shaderlib.inc:1243,1310`）：fragment（`oceanShoreFoamAt`）与 `shore_sim.frag`（`foamW`）已按参考地形采样修正；**vertex 的 `twShoreEvaluate`（位移/法线/vShoreFoam→spray）和 `water_query.inc` 的 CPU/GPU shore 项仍用旧公式**，且 `water_query.inc` 与 `ocean.vert` 互相一致。深水处位移很小（`b` 极大时 `Hb≈0`，位移 ~0.1–0.5 m），本轮未见可见问题；但正确修法需要 shaderlib 能采到地形（不可用），建议后续在 shaderlib 增加“地形深度回调/采样器”或在 `shore_field` 里烘焙 crest 深度，并同步 `water_query.inc`、`ocean.vert`、`shore_sim.frag`。**未写 main patch**（当前无阻塞）。
3. **aerial 浅水带偏乳白**：`TW_NOSHORESIM=1` 干净青绿（`v3-ar-noshore.png`），开 sim 时 `foamSum` 的 sim 分量 + `sandK` 让浅水带泛白（`v4-aerial.png` 左/右浅水 feathers）。参考在浅水也偏亮，但 port 更明显；可调项：Sim 分辨率 512→768、`foamGen`/`breakersPlungeFoam` 增益、`sandK` 强度、`turbidity`；属于 ocean/shore 后续调参（有 `TW_SHORESIMLOG`/`TW_P8_FOAM`/`TW_NOSHORESIM` 可做 A/B）。
4. **参考的独立 lace 纹理未移植**：SurfFoam 的 strand/hole 场用 `1-pattern` + `pattern` 代替（`lumps` 用 `pattern`）；外观已从“白板”变为“蕾丝/碎白”，但细节统计与参考不会逐像素一致。若要更接近，需要在 `textures.inc`/`gen` 生成 `makeLaceTexture`（不属于我可改范围）并绑定到 ocean。
5. **SeaDetail 风向固定 25°**：需 main 传 `twWindDir`（`tw_tune::g_v.windDir` 已有）才能跟随面板；否则 Breezy 默认正确。
6. **FOAM/whitecaps 标定**：`foamBias=0.58` 未动；256² + fade 0.01 后白浪稀疏出现，但比参考的“风窗/白浪”仍偏少；`TW_WHITECAPS` 可调（映射 foamBias 0.5+0.16*whitecaps）。`foamSharpness` 在参考里只声明未使用，故未补。
7. **`TW_WATER_DEBUG` 通道变更**：31 的 R 改为 `simFoam`（原 `foamMat` 已删）；新增 44–49；26/32–39 不变。`twShoreFoamAt` 在 shaderlib 中已无调用者（死代码，可后续删）。
8. **性能**：FFT 3.4–3.8 ms/帧（256²）；2560 整帧 fps 受其它 scene 改动影响很大（§4.3），建议在场景收敛后复测一次 `TW_FFTLOG=1` 与五视图 fps。

---

## 7. 产物索引（`tmp/m1/ocean2/`）

- 基线：`base-beach/pier/sunGlitter/aerial/waterline.*`、`base-top*`、`base-pier-d*.png`（21:00–21:05，exe 21:0x）。
- 最终：`v4-beach/pier/sunGlitter/aerial/waterline.*`、`v4-top.*`、`v4-beach1280.*`、`v4-beach-noreef.*`、`v4-beach-nospray.*`（21:51:47 exe）。
- 白板对比：`v3-top.png`、`v3-top-d26.png`、`v3-top-d48.png`、`v3-top-d49.png`；旧 `tmp/m1/ocean/base_top*`。
- 并排图：`cmp-v4-aerial.png`、`cmp-v4-pier.png`、`cmp-v4-beach.png`、`cmp-v4-sunGlitter.png`。
- 中间 A/B：`v1-top*`（256² + SeaDetail 首版）、`v2-*`（terrain-sampled shore）、`v3-ar*`、`v3-pier*`。
- 日志：`v3-top.log`（FFT 统计/计时）、`v3-wq.log`（water query）、`v3-ar-simlog.log`（ShoreSim 均值）、`v4-*.log`（fps）。

---

## 8. 定稿补记（22:08，lead 22:10 决策后；与上文冲突处以本节为准）

1. **中间态更正**：§1.2/§2.2/§4.3 描述的 SurfFoam near-branch 与 ShoreSim 消费在 v4–v6 中为开，造成 aerial 浅水带一条连片乳白席（比 baseline 白片更连片；`TW_NOSHORESIM=1` 才干净）。根因二选一实测：
   - `TW_P8_FOAM=0` 与默认逐像素相同 → 不是 `simFoam` 进 coverage；`TW_P8_FLOW=0` 同 → 不是 flow 平流；
   - 把 `surf=0`（关 SurfFoam near-branch）后 `v7-ar` 在抽样点与 `TW_NOSHORESIM=1` 一致（148/179/174 等）→ **白席 = SurfFoam near-branch 的 `average=max(..., wwRaw*0.95)` 在 0–7 m 浅水带接管**，叠加 world-point shoreFoam 偏宽（0.5–0.8）与 2 s warmup/512² 的 sim 泡沫；
   - 再把 ocean 的 sim 消费默认关（`OCEAN_SHORESIM=0`）后 `v8-ar1280` 与 `v3-ar-noshore` 抽样点逐像素相同、整图 mean|Δ|=4.1。
2. **定稿默认（当前 source + build/verse/shaders，exe 22:04:12）**：
   - `ocean.frag:85` `const float OCEAN_SHORESIM = 0.0;` → ocean 不消费 `si.x`（simFoam/sandK 增益/flow）；`sandK` 基准 0.45。
   - `ocean.frag:463` `float surf = 0.0;` → SurfFoam near-branch 默认关；coverage 仍按参考 `simFoam + (shoreFoam+edgeFoam)*0.55`（simFoam=0）→ 全是 coverage 蕾丝 + 真地形 `oceanShoreFoamAt` 白水。
   - 保留：`oceanShoreFoamAt` 地形 dB、`shoreStateMin/Size` 绑定（terrain 湿沙/残沫照常）、`shore_sim.frag` 的 `foamW`、FFT 256²（3.4–3.8 ms）、`shortWavesFade=0.01`、SeaDetail、roughness、`sandK` 基准 0.45、云影只在 `sampleShadow` 内、吸收/散射/反射/折射常量。
   - 开关：无 main env 开关（main 不属我可改）；重开需把 `OCEAN_SHORESIM` 改 1.0（或 main 绑 `TW_SHORESIM`）并把 `surf` 恢复 `smoothstep(7.0,3.0,depth)*simInside`，且先解决 §6.3（建议：`average` 的 `wwRaw*0.95` 降权/`wwRaw` 仅在 `shoreFoam` 浪峰处、`simFoam` 权重 ≤0.5、`sandK` 1.8→0.6、ShoreSim 512→768 或更长 warmup）。
3. **v8 定稿指标（2560×1267，exe 22:04:12；场景含 reef 出水/基光/沙面/植被）**：
   - beach：**RMSE 23.64 / SSIM 0.7501**（base 27.16/0.6837；Δ +4.1/+1.8/−0.4）；fps 46.2
   - pier：**RMSE 35.31 / SSIM 0.4588**（base 36.95/0.4704；Δ +24.6/+3.5/+6.4）；fps 46.1
   - aerial：**RMSE 36.13 / SSIM 0.2940**（base 47.02/0.3342；Δ +10.5/−1.7/−0.7）；fps 44.4
   - 对比图 `cmp-v8-aerial/beach/pier.png`；截图 `v8-aerial/beach/pier/top.png`；1270 校验 `v8-ar1280.png`。
4. **结论**：默认状态不回归——aerial 回到干净青绿（无白板/无连片白席，白沫只沿岸线/礁石/真实碎浪）、beach 明显优于基线、pier 的 RMSE 优于基线（+R 降到 +24.6，剩余来自 reef 出水亮度/海床，归 reef/terrain，见 §3）。ShoreSim 生态白水（advected foam + SurfFoam near 白水）留作后续可选，未在默认开启；水线 split 仍未做（post 侧）；vertex/CPU-query 的 shore dB 后续项见 §6.2；FFT 256²/SeaDetail/白板修复已交付。
