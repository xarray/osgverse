# Coast5 — 海岸白带/湿膜/水带细节（Wave 14）

日期：2026-12-15 15:20–16:20。**源码最终态 = 仅 `osgverse/assets/shaders/tidewater/ocean.frag`（+26/−2，全部带 `coast5:` 注释）**；`shaderlib.inc` / `breakers.inc` / `water_query.inc` 的 along 镜像实验已回退到 HEAD（无净改动）；未碰 main/tunables/terrain/village/veg/panel/shell/tools/README；未 commit/push。运行时 shader 已同步到 `build/verse/shaders/tidewater/ocean.frag`（sha256 前缀 `9ADBD0A3E772`）。

2560 数值用的 exe：**15:52:13 / 3,392,512 B / sha256 `B93834F67E45…`**（并行 forest5/night5/perf4 WIP 已在内；我的 2560 矩阵在 16:05–16:09 拍）。exe 之后被别的 agent 重建过（16:10:54 起），**re-verify 时请以集成 exe 复测**；我的改动只有 ocean.frag，A/B 见 §1。参考机位 2560×1267；`tools/ref_capture/compare.mjs`；新图在 `tmp/m2/coast5/`。

## 0. 结论

| 机位 | Wave13 基线 (14:18 exe) | 同 exe 基线 (撤我 ocean 后) | **coast5 after** | Δ vs 同 exe | Δ vs W13 | 目标 | 判定 |
|---|---|---|---|---|---|---|---|
| **beach** | 19.12 / 0.8036 | 18.842 / 0.8039 | **18.219 / 0.8052** | **−0.623 / +0.0013** | −0.90 / +0.0016 | ≤18.9 / ≥0.805 | **达标**（RMSE −0.90；SSIM 0.8052） |
| **swashAbove** | 31.82 / 0.5401 | — | **30.747 / 0.5436** | — | **−1.07 / +0.0035** | ≤31.6 / ≥0.541 | **达标** |
| **swashFilm** | 14.82 / 0.7923 | — | **14.263 / 0.7931** | — | **−0.56 / +0.0008** | ≤14.7 | **达标** |
| **waterline** | 45.84 / 0.6278 | — | **45.691 / 0.6273** | — | −0.15 / −0.0005 | ≤45.7 | 基本达标（45.69；SSIM −0.0005 在噪声内） |
| **sunsetWest** | 31.26 / 0.7113 | — | **31.148 / 0.7126** | — | −0.11 / +0.0013 | SSIM ≥0.712 | **达标** |
| pier | 28.16 / 0.5064 | 27.046@1280 | **27.345 / 0.5092** | −1.17@1280 | −0.82 / +0.0028 | 不回归 | 改善 |
| boatHelm | 30.05 / 0.5271 | — | **28.379 / 0.5328** | — | −1.67 / +0.0057（含并行 WIP） | 不回归 | 改善 |
| aerial | 26.97 / 0.4299 | 24.869@1280 | **27.003 / 0.4380** | **+0.10@1280** | +0.03 / +0.0081 | ±0.15/±0.003 | RMSE +0.03、SSIM +0.008 → 通过 |
| tLowSun | 27.71 / 0.5540 | 26.452@1280 | **27.328 / 0.5612** | **+0.10@1280** | −0.38 / +0.0072 | ±0.15/±0.003 | 通过 |
| under | 35.60 / 0.5124 | — | **35.601 / 0.5124** | — | 持平 | 不回归 | 通过 |
| boatFish | 60.08 / 0.3649 | — | **58.495 / 0.3703** | — | −1.59 / +0.0054（含并行 WIP） | 不回归 | 改善 |
| night-beach | 34.78 / 0.6463 | — | **34.445 / 0.6497** | — | −0.34 / +0.0034 | 不回归 | 改善 |
| night-pier | 36.78 / 0.4684 | — | **36.663 / 0.4762** | — | −0.12 / +0.0078 | 不回归 | 改善 |

注：W13 基线来自 task 描述；本轮 exe 含 forest5/night5/ux5/perf4 的 WIP（当前 exe 撤掉我的 ocean 后 beach 已是 18.842/0.8039：sky 区因并行 WIP 变好、pier/boatFish 等也受益），故并列「同 exe 基线」以隔离我的贡献；不存在“只靠我”的 W13 对照，读取时请以 Δ vs 同 exe 为准。swashAbove/swashFilm/waterline 的 2560 after 用最终 shader 复拍；边缘 foam 权重 0.9 vs 1.3 对这三机位在 2560 上数值一致（见 §2.3）。

## 1. 归因（1280 同日 A/B，`tmp/m2/coast5/a-*`、`off-*`、`base-beach`）

- **错误图（2560 base，SSE 贡献 M=1e6）**：coast 相关（rows 560–680）≈ 410M；其中 **rows 560–640 水带 ≈ 240M**，集中在 x0–900（左/中：每块 30–40M）；**白带 rows 640–680 ≈ 140M**（x900–1300 过暗 +66R、x1500–2300 过亮 −56R）；湿膜 rows 700–840 ≈ 60M、底缘 16M。sky/山/树（rows 0–540）≈ 700M 非本轮范围。
- **水带**：rows 590–640 x430–900 ref (98,138,148) vs port (136,161,165) → 过亮 +38/+23/+17 且发灰；rows 560–590 x430–900 ref (80,99,111) vs port (142,160,165)。`TW_WATER_DEBUG=24/25/13`：rows 570–640 反射主导、F 偏高（tone-mapped ~180–190），transmitted 仅 (54,101,105)，天空镜面把水面抬成灰蓝；参考是暗蓝绿浪面（法线倾离天空 + 反射被浪面打散）。`TW_INSCATTER=0` 只降 ~6R 且水带 RMSE 23.1→25.2；`TW_SANDK=0.45`、`TW_TURBIDITY=0`、`TW_WHITECAPS=0`、`TW_SPRAY=0`、`TW_P8_FOAM=0` 对水带几乎无益（±0.02）；身体 in-scatter 压暗 0.6/0.7/0.76 会让 aerial +3.2、tLowSun +0.8（开水面大）→ **放弃 body 压暗，只压反射**。
- **白带**：沿 x 强弱与参考相反：ref 像素带 430–600/600–900/900–1300/1300–1700/1700–1900/1900–2300 = (217,220,218,176,152,167)；port 原 (206,191,175,194,202,218)。ref 强浪组在 world x −43..−15，port 的岸模型强浪组在 −2..+26。`TW_SHORE_OFF` 全周期扫描（0..8.5，`off-*`）：0.7 白带最好（band RMSE 27.6）但水带 44.3；2.7 水带 35.2/白带 34.5、全行 22.42 已是综合最优（1.4:22.56、2.1:23.16、3.6:22.99）→ 不改默认 2.7。
- **湿膜**：rows 700–840 已接近（delta R −2..+6）；`d12/d24` 反射/菲涅尔对位。主要差底缘 foam 线（ref 连续白沫边，port 稀疏）。
- **`twSwashEdgeFoam` 扩宽 no-op 复核**：改 `swEdge*1.3` 实测只影响 beach fg rows 840–890（+0.2 RMSE / −0.0035 SSIM @1280）且不改善 swashAbove（28.28 两者相同）→ 保持 0.9，不重复上一轮 no-op（改走 ocean.frag 侧已被证明无效，余量见 §3）。

## 2. 源码改动（仅 `osgverse/assets/shaders/tidewater/ocean.frag`，+26/−2）

| 行 | 改动 |
|---|---|
| 553 | `wwBand = smoothstep(0.24,0.46,shoreFoam)` → `smoothstep(0.16,0.37,shoreFoam)`：给白带外缘/弱段补 coverage（抬高+加厚） |
| 554–561 | 新增 `bandAlong`：左/中 world x −42..−12 提亮 ×1.30（−20..−12 回落）、右 −10..−5 压暗 ×0.62、+22..+30 回落到 ×0.84（参考浪组沿滩强弱；仅 `bandGrazing` 掠射机位） |
| 562 | `coverage` 的 band 充填 `wwBand*0.34*bandGrazing` → `wwBand*0.52*bandGrazing*bandAlong` |
| 750–758 | 浅水 surf 反射压暗：`surfReflW = smoothstep(1.8,3.2,depth)*(1−smoothstep(11,17,depth))`；`reflCol *= mix(1,(0.50,0.58,0.64),surfReflW)`。depth<0.6 的湿膜/白带核心（0.5–1.5m）与深水不动 |
| 1018–1021 | `foamCol *= mix(1.0, bandAlong, wwBand*bandGrazing)`：白带自身亮度随沿滩浪组（右段压暗、左中提亮） |
| 524–527 | 边缘 foam 权重保持 0.9（实测 1.3 无益，注释记录 A/B） |

**A/B 方案记录**（1280 beach）：`refl dim (0.58,0.66,0.72)` beach 18.31→17.81、pier 27.05→25.75、aerial +0.08、tLowSun +0.09；更强 `(0.36,0.46,0.53)` beach 17.70 但 aerial +0.31 → 取中间 `(0.50,0.58,0.64)`（aerial +0.10、tLowSun +0.10，均在 ±0.15 内）。`contribute` 白带填充/沿滩增益：band rows 648–676 RMSE 32.2→**26.5**；沿 x：430–600 222（ref 217）、600–900 218（220）、900–1300 202（218，原 177）、1300–1700 200（176）、1700–1900 191（152）、1900–2300 209（167）。

## 3. along 镜像实验（已回退，记录）

假设：port world x = −ref x（TW_WORLD_SX=−1），而 `along = dot(xz,(-dir.y,dir.x))` 在 shaderlib/breakers/water_query 三处都按 port 世界 x 算 → 沿滩浪组/沙坝/卷唇/冲流 lobe 相对参考镜像。三处一致翻转并重编（exe 15:38:31；随后 15:42:14 还原）。
- 1280 beach 全帧：未翻 21.93（x240–950 行段；整帧 18.33）→ 翻转 24.23（最佳 off=2.5；0.5:25.11、1.5:24.44、2.5:24.23、3.5:24.95）。
- 白带沿 x 没对上参考（翻转 off1.5: [197,199,218,221,224,195]，亮区 900–1900；ref 亮 430–1300）。
- **湿膜/冲流区变差**：rows 700–800 RMSE 6.5→14.7、rows 800–840 13.0→21.2（swash 前沿/lobe 分布变差）；水带 560–630 仅 35.2→34.4。
结论：不同时改善白带/水带/底缘，且湿膜回归 → 回退，along/默认 shoreOff 不动（与 lead 约定一致）。

## 4. 2560 证据（`tmp/m2/coast5/`）

- 三行裁图：`ab-beach-crop.png`（REF / W13 / coast5）、`ab-wet-crop.png`、`ab-band-crop.png`、`ab-edge-crop.png`、`ab-water-crop.png`、`ab-left-crop.png`；单图 `fin-{beach,swashAbove,swashFilm,waterline}.png`、`after-*.png`（其余 9 机位）、`*_0.bmp` 原图。
- compare JSON：`cmp-beach.json`（18.219/0.8052）、`cmp-base2560-beach.json`（同 exe 撤我 ocean：18.842/0.8039）、`cmp-{swashAbove,swashFilm,waterline,sunsetWest,pier,boatHelm,aerial,tLowSun,under,boatFish,night-beach,night-pier}.json`。
- 2560 A/B（同 exe，beach）：base 18.842/0.8039（hz 28.74/0.5972、fg 8.55/0.8317）→ after 18.219/0.8052（hz 27.02/0.6029、fg 8.55/0.8317）；RMSE −0.62 全部来自 horizon（水带+白带），fg 持平（湿膜未动）。
- 960 两次 hash（最终 shader）：`82DBE863B711DA9223244C4E114A8C2292501369EE69E33BC7A76A97FA09893D`。`h960-a`/`h960-b`（15:52 exe）逐字节一致；BOM/注释修正后的最终 shader 在 **16:11:17 exe** 上复测 `h960-d`/`h960-e` 仍是同一 hash（四次一致；说明最终源码与拍 2560 的代码像素等价，且换 exe 后 beach 960 像素未变）。
- fps（122 帧 `final fps`/`steady EMA`，并发负载，仅记录）：beach 82.2/91.7、swashAbove 79.7/78.1（avg/EMA 字段序见日志）、swashFilm 113.2/123.5、waterline 92.1/99.1、sunsetWest 88.1/94.4、pier 92.7/100.1、boatHelm 89.9/101.6、aerial 72.0/75.8、tLowSun 71.4/75.5、under 100.1/111.0、boatFish 79.3/81.7、night-beach 86.3/93.6、night-pier 83.8/89.4（日志原文 `final fps X (… = Y fps including warm-up)`：X=steady EMA、Y=avg；上表按 avg/EMA 记）。**新增成本：仅每片元 1 次 smoothstep + 1 次 mix（反射向量化乘）+ 2 个标量增益，无新采样/pass/几何；fps 与并行 WIP 同量级，无可见增量（≤0.5ms 满足）。**

## 5. 未完成 / 余量 / 风险

1. **白带右段仍偏亮**：1300–2300 目标 152–176，现 191–209（coverage 已饱和，foamCol×0.62 只降 ~10）；左中 900–1300 仍 202 vs 218。根因是岸模型浪组沿滩分布与参考不同（不是亮度标定），要彻底解决需 along/arrival-time 场或浪组相位对齐（本轮的 along 翻转方案被证伪；默认 shoreOff 已最优）。
2. **卷唇/绿色 tube**：参考右侧 x≈1470–1560 有明显卷唇（绿色浪管+白沫尾），port 只有小白团；属 `twShoreCurl`/P.b 几何与浪组，本轮未动（怕伤 swashAbove/pier；`TW_CURL` 默认 1.0 已标定）。
3. **水带左端（pier 下 x0–430 rows 560–640）仍 +40–50R**：ref 是暗浪面+白沫条纹；port 反射压暗后仍亮。再压反射会伤 aerial/tLowSun（+0.10 边界），body 压暗会毁 aerial（+3.2）→ 留作结构项。
4. **底缘 foam 线**：仍偏稀疏（ref 左/中段有连续白沫团）；`swEdge*1.3` 实测无益已回退；要更连续需在岸模型/ShoreSim 侧改变前沿 foam 宽度或让 terrain 与 ocean 的 swash front 对齐（`twSwashEdgeFoam` 扩宽 in shaderlib 上一轮已证 no-op，未重复）。
5. **湿膜倒影质量**：本轮到 18.219/0.8052 未动 `wetMirrorRefl`（上一轮 40m 投影已可接受；ref 的桩影更完整是 40m 预测的固有局限，真 SSR 成本高未做）。
6. **swashAbove**：30.747/0.5436 达标；后滨树色/布局 tradeoff 属 forest5（task-50），我未动树/山；当前 exe 已把 31.82→30.75。
7. **exe 变动**：2560 矩阵用 15:52:13 exe（sha B93834F6…）；16:10 后别的 agent 重建过 exe，最终集成后请复测（我的改动只有 ocean.frag，可独立 A/B：把 `ocean.base.frag` 拷到 assets 重编/同步即可复现 base）。
8. 未跑 20 机位全矩阵（只跑任务相关 13 机位）；sunsetWest/night 机位数值如上不回归。
