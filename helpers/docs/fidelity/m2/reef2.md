# M2 Wave 9：back-reef 贴地暗草甸 / 暗礁斑（pier / waterline 前景）

日期 2026-12-15；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；基线 HEAD `10aa9ad9`（Wave8）。
**最终 exe**：`build/verse/bin/osgVerse_Tidewater.exe`，**3,323,392 B @ 2026-12-15 03:50:31**（与 m2-water3 的最终默认同一次构建：sandK 0.71 / in-scatter 1.0 / waterScattering 回退 (0.010,0.017,0.026)；含本报告的 reef 改动）。
Reef bake（运行时生成，`build/verse/bin/gen_cache/reef/twreef.bin`）：146 chunks，**1,944,815 verts / 2,399,792 tris**（Wave8：1,916,423 / 2,382,582；**新增 28,392 verts / 17,210 tris**，全部为 surface 21 暗草甸/暗礁斑）。
默认：`TW_REEFMEADOW=1`（开启）；`TW_REEFMEADOW=0` 为同 exe 回退臂（reef.frag discard surface 21）。
产物全部在 `tmp/m2/reef2/`。

## 0. 结果速览（2560×1267 默认链，同 exe `03:50:31`，`TW_REEFMEADOW=1` vs `0` 同 exe A/B）

| 视图 | Wave8 基线 | **最终默认（REEFMEADOW=1）** | 同 exe 回退臂（=0） | 目标 / 判定 |
|---|---|---|---|---|
| **pier** | 29.51 / 0.5051 / ΔR +9.1 | **29.32 / 0.5052 / Δ(9.80, −0.49, 3.58)** | 29.42 / 0.5058 / Δ(10.06, −0.02, 4.04) | RMSE ≤29.6 ✓、SSIM ≥0.505 ✓、ΔR ≤+12 ✓；相对回退臂 **RMSE −0.10、ΔR −0.26**、SSIM −0.0006 |
| pier fg | 28.33 / 0.2979 / ΔR +9.75 | **27.82 / 0.2977 / Δ(11.24, −5.79, 5.50)** | 28.06 / 0.2990 / Δ(11.79, −4.87, 6.41) | fg RMSE −0.24、fg ΔR −0.55；SSIM −0.0013 |
| **waterline** | 46.30 / 0.6155 / Δ(+7.4,+12.2,+6.7) | **46.30 / 0.6155 / Δ(7.43, 12.24, 6.67)** | 同左（逐位相同） | 与 Wave8 完全一致（无水线区草甸；不回归） |
| **aerial** | 29.11 / 0.4146 | **28.91 / 0.4156** | 28.89 / 0.4159 | 不回归（RMSE −0.20、SSIM +0.0010 来自 water3；本层 −0.02 / −0.0003） |
| **beach** | 22.44 / 0.8062 | **22.43 / 0.8065** | 同左 | 不回归 ✓ |
| **swashAbove** | 34.54 / 0.5355 | **34.35 / 0.5362** | — | 不回归（更好） |
| **`-Shot under`** | 36.00 / 0.5089 | **36.00 / 0.5089** | — | 完全一致 ✓ |

> 注：QA/lead 03:43:59 抽测的 `waterline 49.01/0.5588`、`pier 29.94/0.5022` 是**上一版**（waterline 区 + pier 近带都铺满、色更黑、高叶更多；2,029,709 verts）。之后按 lead/QA 意见：**删除 waterline 区、pier 只留暗斑核心区（x 65–92.5, z 1.5–17.5）并减淡/缩小、高叶 28%→20% 且缩短**。当前版即上表。

- **960×540 beach 默认两次 SHA256**：`C24A457E4D3585E2C61D424F3F204DC59189111D8C4FACA13EAEFD1375F998AE`（两次逐字节一致；与 Wave8 不同，默认输出已变，符合预期）。
- **2560 fps（默认，`TW_PROF=1`，`tmp/m2/reef2/f-prof-pier.log`）**：`pre=0.05 fft=1.64 atmo=0.53 shadow=0.27 surf/life=1.25 osg-render=13.83 post=0.009 ms`；final fps 84.97（122 帧 2.14 s），steady 204.1。新增几何 +17,210 tris（+0.7%），新增 fragment 分支只落在 surface-21 像素（其余 discard 一次）；`osg-render` 相对 Wave8 seabed 13.03 的 +0.8 ms 是 exe 级（含 water3 的 ocean in-scatter 改动），本层估计 **<0.1–0.2 ms**。

## 1. 诊断（参考暗斑到底是什么）

1. **pier 参考暗斑位置**：对 `ref-pier.bgra` 前景（y>0.62H）逐像素做 Snell 折射反投（水面 y=0，1.333，步进求 terrain 交点，`tmp/m2/reef2/diag2.cjs` / `diag3.cjs`），暗像素落在参考世界坐标 **x 69..86, z 5..14，水深 2.2–2.9 m**（2m 网格 bin；暗 bin bbox x 69..86, z 5..14）。该区参考 mean RGB：暗像素(<110 luma) **(40,97,100)**，中间 (110–135) **(62,145,134)**，亮沙 (>150) **(112,181,161)**；port 回退臂在该暗区 (102,154,149)、亮处 (101,156,148) → 前景几乎无对比。
2. **参考暗斑来源**：把参考 `reference/tools_gen_reef.mjs` 的 83,601 个实例 dump 出来（`tmp/m2/reef2/ref_items.txt`），暗区附近（20 个最暗 2m bin ±1.8 m）实例计数：rubble 85、bayBoulder 85、meadow 29、brain 14、bayRock 7、shoreRock 7…；参考的 "覆盖件数 → ref luma" 单调：cov0 152 → cov1 149 → cov2 141 → cov3 132 → cov4 122 → cov5 115，且暗像素 89% 落在 meadow/cucumber/starlet/anemone/rod 等低矮暗色实例上。即 **参考的暗斑 = 参考自己的 bay 散布（bayRock/baySlab/shoreRock + bayBoulder + rubble + T_MEADOW 草甸）在 2–3 m 浅滩上的高密度簇**，与 `Reef.js:415/951/975/1065` 的 back-reef/seagrass 逻辑一致；不是 terrain mask（该处 sg=0）。
3. **port 已有同层几何但"看不见"**：port 的 BAKE_BAY 层在 x 69..86, z 5..14 已有 36k tris（rock 6.1k、rubble 2.9k、grass 0.45k、urchin/anemone/sponge…），但 `TW_NOREEF=1` A/B 显示 reef 对该区只贡献 **−3.1 luma（平均）/ max −27**；其中 T_MEADOW 用的是参考最低 LOD（16 shoots），在 15–25 m 水柱下几乎消失；bayRock/bayBoulder 用参考色（0x8c7a68 等）呈亮褐。
4. **关键限制（给 lead/water owner）**：把运行时 `build/verse/shaders/tidewater/ocean.frag` 的 `OCEAN_BEDCOVER` 临时改 1.0（=浅滩 bed 压到 ~0.08×，仅实验后还原）复测 pier：暗区 (99,156,158)→**(99,150,143)**，fg mean (97,155,155)→(96,148,140) → **R 完全不动（99→99），G −6，B −15**。即 **pier fg 的 R 基本全来自水体项（掠射角反射 + in-scatter），bed 对 R 贡献≈0**；参考暗区 R=40–66、亮沙 R=103–105，而 port 若把 bed 压黑 R 仍≈99。因此本层能做到的是把 G/B 压低、把暗斑"画出来"并把 ΔR 往下拉一点；**暗区 R 的差距（+40~+55）只能由 water（反射/in-scatter，尤其掠射角段 y 786–900 的 Fresnel 反射）解决**。
   - 该段实测：y 786–900（映射到 z 5..14 的暗区顶部）本层 on−off 只有 −1.5/−2.8；y 1100–1267（亮近带）反而 −3/−6 —— 因为暗区像素是掠射角、水面反射占比高，床面的暗被反射盖住。这也是为什么参考暗斑"更黑"而 port 的暗斑只能到 (100,150,145)。
5. **waterline 为什么不做**：waterline 相机在 (5, 0.02, -10)，离水面 2 cm；port 的 waterline 是**水面上/下 split 机位**，前景映射被掠射折射压到相机正前方 ~2×1 m 的床面（平水面 Snell 反投：整条 fg 带落在 x 4–7, z −9..−7；实际被波面斜率放大到 x 0–14, z −9..−2）。参考的 waterline 是从水面上方透过水面看到草甸暗斑（范围小）；在 port 的近带铺暗草甸会把下半画面整体拉黑：**E1 版（水线区+近带铺满）**：waterline 49.01/0.5588（fg Δ −31/−17/−17；同 exe 回退臂 45.98/0.6096），比 Wave8 46.30/0.6155 明显回归 → **已删除 waterline 区**，waterline 回到 Wave8 基线（见 §0）。

## 2. 改动（file:line）

| 文件:行 | 内容 |
|---|---|
| `osgverse/applications/tidewater_demo/gen/tw_gen_reef.h:1745-1808` | **`createReefMeadow(rng, lod)`**：新暗草甸几何。低矮不规则暗垫（radius 0.62–1.0 m，中心高 0.10–0.17 m，带 0.24 m 埋入裙边防露沙；11/16 边，`t=0`）+ 密集暗叶冠（LOD1=46、LOD0=78 片，长 0.22–0.68 m、宽 0.010–0.018 m，20% 高叶、随涌浪倾倒；`blade()`，双面）。局部系 x/z 水平、y 向上。 |
| `gen/tw_gen_reef.h:2236-2237` | `T_REEFMEADOW=44, T_PATCHHEAD=45`；`M_REEFMEADOW=36`。 |
| `gen/tw_gen_reef.h:2289-2291` | 两个新 TypeDef（surface **21**）：`reefmeadow`（M_REEFMEADOW，lods 2，solid=false，align 0.8，flex 0.55；暗橄榄/褐 c1 `0x3a4a2a,0x44522c,0x4a5630,0x364428,0x4e5232,0x3e4a2c`，c2 `0x26321c,0x2c3420`）与 `patchhead`（M_BOULDER，scale 0.55–1.25、sy 0.5–0.9 → 0.3–0.8 m 暗礁头；暗褐绿 c1 `0x464634…`）。 |
| `gen/tw_gen_reef.h:2334` | `modelTable` 追加 `reefmeadow → createReefMeadow`（2 variants / 2 lods）。 |
| `gen/tw_gen_reef.h:3072-3119`（`placeReefMeadow()`，在 `placeLayers()` 末尾 `placeMeadows()` 之后调用，`:2886`） | **只铺 pier 暗斑核心区**：zone `x 65–92.5, z 1.5–17.5`（参考 flat-Snell 反投的可见暗区 + 四周），1.0 m 抖动网格；条件：水深 1.45–4.4 m、不在栈桥/桥头范围；两级 fbm 破边（3.6 m/1.7 m 尺度，留 1–2 m 沙缝）；核心权重 `0.10 + 0.95·exp(-((x-78)²/180 + (z-9)²/42))`（近带 z<1 仅零星，亮沙保留；暗区中心最密）；近栈桥权重 `0.80+0.20·nearPier`；12% 放 patchhead、88% 放 reefmeadow（层 3，allow 0.42/0.34，彼此可交叠成密草甸）。所有新实例都在 BAKE_BAY 范围（x −25..95, z −25..75）内，进现有 bay 层；solid=false → 不进 fish 高度场、不投影。 |
| `osgverse/assets/shaders/tidewater/reef.frag:27` | `uniform float reefMeadow;` |
| `reef.frag:110-112` | `if (stype > 20.5 && reefMeadow < 0.5) discard;`（`TW_REEFMEADOW=0` 回退；其余 20 个 surface 与 bay 散布不变）。 |
| `reef.frag:345, 358-374` | sargassum 分支改 `else if (stype < 20.5)`；新增 **surface 21** 分支：暗草甸/暗礁头，`albedo = base * mix(0.70,1.10,fz) * (1 + (blade−0.5)·0.34·reefFade(0.012,px))`，叶尖 mix `(0.020,0.034,0.015)`（参考 Terrain.js:240 海草色域），无 pale margin / 无亮 turf；rough 0.88、thin 0.22（避免半透增亮）。 |
| `osgverse/applications/tidewater_demo/reef.inc:215-221` | 绑定 `reefMeadow` uniform（`tw_tune::u_reefMeadow`）。 |
| `osgverse/applications/tidewater_demo/tunables.inc:206-210,337,468,1327` | `float reefMeadow = 1.00f;`（`TW_REEFMEADOW`）、`u_reefMeadow`、env 表、`apply()`。 |
| `tidewater_main.cpp` / 其它 reef 段 | **未改**（新层走现有 `twReefCreate` / buildReefNow / 可见性；不改 createOcean 1460–1495）。 |

> `TW_REEFMEADOW` 属 reef 变量；与 m2-water3 的 `TW_INSCATTER/TW_SANDK/waterScattering`、main 1460–1495 无重叠。改动前均重读 main/tunables；未动 post/shaderlib/shadow/terrain/veg/village/boat/rocks/player/shell/audio/fish。`shell.inc` 的改动不是本 agent 的。

## 3. 参考对照 / 实际效果

- 参考 pier 前景：暗橄榄绿斑块（~2–4 m 簇，`ref-pier` y 800–1000 / x 1400–2400）散布在亮青沙上，暗像素 (40,97,100)；近带（y>1050）是亮沙/水 (92,165,144)。
- 当前默认 pier 前景（`tmp/m2/reef2/crop-f-pier-fg.png` vs `crop-ref-pier-fg.png`）：**暗斑已出现**，落在参考的暗区（中/右部、z 5–14），大小 1–2.5 m、暗绿（比参考更浅、数量略少）；近带保持亮沙；无高叶穿出水面（高叶 0.42–0.68 m、水深 ≥1.45 m；pier 机位 4 m 高，不会穿面）。底部仍有少量 0.3–0.5 m 细叶（z 3–6）可见，属参考草甸尺度。
- 量化：ref 暗像素 (<110) 处回退臂 (102,154,149) → 本层 (100,150,145)（R −2、G −4、B −4）；ref 亮像素 (>150) 回退臂 (101,156,148) → (99,153,145)（−2/−3/−3）；即本层把前景整体压暗了 ~1–2 luma 并给暗区加了 G/B 对比；R 仍受 §1.4 水体限制。

## 4. 复现

```powershell
# 构建（改 gen/tw_gen_reef.h / reef.inc / reef.frag / tunables.inc 后；-SyncOnly 只同步 shader）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 2560 验收（exe 03:50:31）
foreach ($v in 'pier','waterline','aerial','beach','swashAbove') {
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "tmp/m2/reef2/f-$v-on" -Res 2560x1267 -View $v
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "tmp/m2/reef2/f-$v-off" -Res 2560x1267 -View $v -ExtraEnv "TW_REEFMEADOW=0"
  node tools/ref_capture/compare.mjs --view $v --port "tmp/m2/reef2/f-$v-on.bmp_0.bmp"
}
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/reef2/f-under-on -Res 2560x1267 -Shot under
node tools/ref_capture/compare.mjs --view underwater --port tmp/m2/reef2/f-under-on.bmp_0.bmp
# 960 确定性 / fps
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/reef2/f-960a -Res 960x540 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/reef2/f-960b -Res 960x540 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/reef2/f-prof-pier -Res 2560x1267 -View pier -ExtraEnv "TW_PROF=1"
```

## 5. 未完成 / 风险 / 结论

1. **默认保留 `TW_REEFMEADOW=1`**：同 exe A/B 下 pier 三项全过（29.32/0.5052/ΔR +9.80），waterline 与 Wave8 逐位一致（46.30/0.6155），aerial/beach/swashAbove/under 不回归；代价是 full SSIM −0.0006、aerial −0.0003（在目标阈值内）。若 lead 要求 SSIM 绝对不低于回退臂，可 `TW_REEFMEADOW=0`（视觉回到 Wave8 的 bay 散布，仅水面/terrain/water 其它改动生效），或把 `?0.10` 核心权重/密度再减半。
2. **pier 暗区 R 仍 +40~+55 高于参考**：根因是水体（掠射角反射 + in-scatter）；`TW_INSCATTER=0/1`、`TW_SANDK` 在本版默认下不影响该 R floor 的本质（bed 对 R 贡献≈0，见 §1.4）。后续若要继续压 pier 暗区，应查 **water：y 786–900 掠射角段的反射/透射**（而非 reef/terrain）。m2-water3 的 `sandK 1.0` 会再抬 R（其自测 fg R +9.8→+14.0），最终版 sandK 0.71 已折中。
3. **waterline**：本层不覆盖 waterline 近床（保留 Wave8 46.30/0.6155）。m2-water3 自测的 waterline 45.98/0.6096（回退臂、03:47 exe）与 Wave8 的 SSIM 0.6155 差 0.006，属水/bench 侧，非本层。目标"RMSE ≤46.0"当前为 46.30（=基线）；若要 <46.0 需 water 侧或 terrain 侧另一轮。
4. **`TW_REEFMEADOW=0` 只是视觉回退**：几何仍在 bake 内（+17,210 tris，约 +1.8 MB/4.5s 启动时间无可感变化），shader 里 discard。要完全移除需把 `placeReefMeadow()` 也关掉（可加 env 检查或删函数）；本报告保留可选实现。
5. **参考暗斑形状**：本层是按参考实例密度/核心区（x 65–92.5, z 1.5–17.5）+ 核心高斯权重做的程序化簇，不是逐实例复刻参考的 bay 实例（参考的 500 个 bay 实例仍由原 BAKE_BAY 层绘制）；参考暗斑略大略黑、数量略多（§3）。`patchhead` 0.3–0.8 m 小暗礁头已含，视觉上以草甸垫为主。
6. **诊断脚本/产物**（`tmp/m2/reef2/`）：`ref_items.txt`（参考 83,601 实例 dump）、`diag2/diag3/itemsvis2/ab1/ab2.cjs`（折射反投、参考/port 归因、A/B）、`proj.cjs`、`bake3.cjs`、`crop.cjs`（bgra/bmp→png 裁剪）、`crop-{ref,base,f}-pier-fg.png`、`crop-{ref,port}-wl-mid/b.png` 等；截图 `f-*`、`m4-*`（aerial on/off）、`m3-*`（上一版水线/近带 A/B，含回归证据）、`exp-*`（bed 压黑/暗 albedo 实验）。
7. **保留的 lead 诊断开关**：`TW_PROF` / `TW_SKIPCAMS` / `TW_RMCAMS` / `TW_HIDE` / `TW_FFT_EVERY` / `TW_OMP` / `TW_EV_BENCH` / `TW_SEABED` / `TW_INSCATTER` / `TW_SANDK` / `TW_REEFSUN/AMB/ALB` 均未动；新增 `TW_REEFMEADOW`。
