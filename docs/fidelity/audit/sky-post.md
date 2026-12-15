# Tidewater 天空 / 大气 / 云 / 环境 / 后处理链 迁移保真度审计

范围：`reference/src/sky/{Atmosphere,Sky,SkyProClouds,Clouds,Environment}.js`、
`reference/src/post/{PostFX,GTAO,AirHaze,LensFlare,LensDroplets,AntiAlias,TemporalUpscale,MotionBlur,Underwater,CameraVelocity}.js`、
`reference/src/materials/GroundBounce.js`、`reference/src/App.js`、`reference/src/ui/AppUI.js`；
port 对应 `osgverse/applications/tidewater_demo/{atmosphere,shaderlib,post_process,gbuffer,shadow_map,textures,tunables}.inc + tidewater_main.cpp`、
`osgverse/assets/shaders/tidewater/{sky,post,meter}.frag`。
只读审计，未改源码、未构建、未提交；仅写了本文件与 `tmp/audit/sky-post/` 下的截图。演示运行 3 次（960×540，同一机位 A/B），见 §6。

---

## 0. TL;DR

1. **参考代码默认是 `SkyProClouds`（App.js:120），没有卷云**；README/`docs/screenshot*.jpg` 展示的“低空离散积云 + 卷云”来自旧的 `Clouds.js`（`?oldClouds`，App.js:119-120 注释）。**参考截图与参考代码默认不是同一个云系统。**
2. port 的**存活云路径是 `SkyProClouds` 的缩减版**（shaderlib.inc:275-568，sky.frag:217-241 调用 `twCloudMarch(d,64,…)`），旧 2D 云在 sky.frag:17-89 已是**死代码**；同时又手写了一个来自旧 `Clouds.js` 的卷云（sky.frag:91-170，默认 0.25，tunables.inc:86）。**它既不是参考默认的完整 SkyProClouds，也不是参考截图的旧 Clouds.js**——这是天空最大的保真缺口。
3. 云差异可量化：参考为 **半分辨率×1/4 lattice 每帧 1/16 像素、最多 256 步 coarse/fine 自适应、天气图空区跳跃、5 个侵蚀密度光探针 + 3 步复用、512×160 panorama、256² 云影图**（SkyProClouds.js:51, 220-329, 712-796, 815-839）；port 为 **全分辨率 64 步 log 步进、光探针永远用 conservative 密度、无 temporal、无 panorama、云影为逐像素 6 步解析 march 且下限 0.50**（shaderlib.inc:428-450, 456-568）。远景步长 250-450 m vs 参考 38-113 m → 这正是“blobby / low detail”的直接来源。
4. **太阳白方点根因已确认：不是 lens flare、不是 shafts，是 port 的单遍 16-tap bloom**（post.frag:269-283）。`textureLod(sceneHDR, …, 1.5)` 采样的是**无 mip 链**的 HDR target（post_process.inc:50-73），太阳盘面亮度约 2500×T、直径约 6 px；16 个固定屏幕偏移各把一个太阳盘面“复制”成一个 ghost。实测：bloom 开=太阳周围**恰好 16 个 5-7 px 白块**（每个面积 23-28 px，与太阳盘面 28 px 相同）；`TW_BLOOM` 关=仅 1 个太阳盘面；关 flare / 关 shafts 仍是 16 个（build/sun_*.png，见 compare_sun_bloom_ghosts.png）。
5. **port 没有真正的 GTAO**：post.frag:179-242 是 6 方向×5 步的 horizon AO（HBAO 近似），全分辨率、无 temporal、无 half-res 上采样，并且 `c *= mix(1,ao,ao)`（post.frag:378）**对直射光也乘 AO**；参考是 three r186 GTAO 半分辨率 + temporal + 5+5 深度感知 blur + ambient-only 合成（PostFX.js:104-175, 258-295）。
6. **port 没有 TAAU/SMAA/FXAA，且 HDR 主 FBO 明确禁用 MSAA**（post_process.inc:444-452），面板的 “Anti-aliasing (MSAA)” 对场景实际无效（tunables.inc:155-158 的注释是误导）。参考默认 `aaMode='taa'`、4× jitter（PostFX.js:192，TemporalUpscale.js:104）。
7. **port 没有真正的 AirHaze / 体积神光**：参考是半分辨率 16 步体积 march（CSM+山体+云影遮挡、temporal、3×8 tap 屏幕空间 god rays，AirHaze.js:13-36, 46-49, 107-120）；port 是只在“天空像素”上做的 24 步 2D 径向模糊（post.frag:285-311），做不出棕榈/栈桥/云隙间的 crepuscular rays。
8. **port 没有 Environment cube/sh SH9/GGX prefilter**（Environment.js 全文件）；间接光用解析 `twSkyAmbient` + 手调云量修正 `K=(2.27,1.31,0.49)`（tidewater_main.cpp:637-651），云的水面反射用 24 步廉价 march（shaderlib.inc:543-546）。
9. 其它缺失/近似：motion blur 仅相机重投影 8 tap 且默认 0（参考默认 shutter 0.5，MotionBlur.js:56-57）；lens flare 只有 4 个软 ghost + 环，无 starburst/色散/云透过率/aboveWater 可见性（LensFlare.js:7-38, 85-114, 136-197）；lens droplets 完全缺失（LensDroplets.js）；无星空/月亮/月光天空/夜间 key light（Sky.js:101-155；App.js:447-456）；卷云默认 0.25 且实测**几乎不可见**（8× tau 时天空只有 <1% 像素变化 >5 level）。
10. **总体颜色证据**：参考 pier 截图（同为 16.2h）蓝天均值 (108,136,171)，port 默认 960×540 为 (136,159,187)（+28R,+23G，偏灰白）；参考云的高亮像素 (235.6,219.9,189.2) 偏暖，port (235.6,234.7,234.1) 中性。主因是云光照增益被改成 `CLOUD_SUN_GAIN=0.30 / CLOUD_AMB=3.20`（tunables.inc:94-95；参考 1/1，SkyProClouds.js:309），以及 bloom/AO/meter 的差异（机位不同，仅作色偏方向证据）。
11. **重要 caveat**：`build/g_5.png`、`g_26.png` 的**天空部分与当前默认设置逐像素一致**（top 180 行 mean|Δ|=0.03/255，太阳 ghost 坐标完全相同），但下半画面在默认设置下复现不出来（水域/岛约暗 2×，中间带 mean|Δ|≈60，低区≈120）。这两张图应是某个脚本里**未记录到 log 的 TW_* 变体**（仓库里找不到该脚本），可以用于“太阳方点”证据，**不能当作曝光/色调/水面保真度的基准**。
12. 工作量总览：`bloom 重做`=M、`云 trace/光照补齐`=M-L、`TAAU`=L、`真 GTAO`=M、`AirHaze+shafts`=L、`Environment cube`=M-L、`flare/droplets/MB/grade 细节`=S-M。建议顺序见 §5。

---

## 1. 云系统裁决（a）

### 1.1 三个“参考”不是同一个东西

| 来源 | 实际云系统 | 伏笔 |
|---|---|---|
| `reference/src/App.js:117-123` | `SkyProClouds`（除非 `?oldClouds`） | 默认路径；`clouds.cirrus` 不存在，AppUI.js:169 的 Cirrus 滑条对该系统**不出现** |
| `reference/src/sky/SkyProClouds.js` 全文 | 单一积云壳层（4–9.2 km），“Partly cloudy” | **无卷云**；有 temporal lattice、panorama、云影图 |
| `reference/src/sky/Clouds.js:10-25, 247-261` | 旧 Nubis/Schneider 积云（750–2400 m）+ **9 km 卷云** | 只有 `?oldClouds` 才走；README 第 46 行与 `docs/screenshot*.jpg` 展示的正是它 |
| port 实际 | SkyProClouds 缩减版 + 手写卷云（来自旧 Clouds.js） | RUN.md 里“旧云路径”的说法已过时：旧 2D 云是 sky.frag:17-89 的死代码 |

结论：**参考默认（代码）没有卷云；参考截图/README 有卷云。** 用户说“好多细节没有复刻到位”时看的是 README/截图，因此验收基线应是**旧 `Clouds.js` 的样子**；如果团队以“参考代码默认”为基线，则应删掉 port 的卷云而不是“补卷云”。这是计划里必须先裁决的一项（§7）。

### 1.2 port 的存活云路径 = 缩减版 SkyProClouds

| 维度 | 参考 SkyProClouds | port | 影响 |
|---|---|---|---|
| 光束 trace | `QUALITY`: half internal res × lattice 4，每帧 1/16 像素 trace，最多 **256** 步；coarse/fine 自适应（fineStep=max(25 m, t·stepCone·1.5)）；用 64² weather-bounds 空区跳格（:51, :220-329, :943-957, :1039-1045） | 全分辨率单样本，`twCloudMarch(d, 64, hash)`（sky.frag:238），log 步进；无空区跳格、无 coarse/fine、无 temporal（shaderlib.inc:456-538） | **P0 观感**：20 km 处 dt≈250-450 m vs 参考 38-113 m；云缘/侵蚀体素被跳采 → 团块化、无细节 |
| 光线 march | 5 个侵蚀密度光探针（lightTaps=6 → i=1..5），非 cheap 时用 `scErodedDensity`，透射 <0.5 后才转 conservative；light reuse 3 步（:191-205, :292-302） | 同样 5 taps，但**永远用 conservative 密度**（shaderlib.inc:446 `twCloudDensityAt(..., true, …)`），每步重算，无复用（:428-450） | P1：云缘光照被“包围壳”化，缺 cauliflower 明暗；与增益叠加导致色偏 |
| 光照增益 | `light = direct·energy·powder·baseShadow + ambient`，两项系数都 1（:309） | `direct·…·cloudSunGain(0.30) + ambient·cloudAmbientGain(3.20)`（shaderlib.inc:517；tunables.inc:94-95） | **P1 色偏**：太阳项 -70%，天空项 +220% → 云偏中性/冷，参考是暖奶油色；实测云高亮像素 port (235.6,234.7,234.1) vs 参考 (235.6,219.9,189.2) |
| 地平线 | 球壳求交（`scShellRoots/scCloudInterval`，:145-168），支持向下到 -2°；`horizonCoverageAmount 0.12` 在 20-65 km 加宽 | 平面壳（shaderlib.inc:459-462），`if (d.z <= 0.012) return 0`（:458）→ **仰角 <0.69° 完全不画云**；t1 上限 120 km | **P1**：地平线上方一条约 20-30 px 的“无云带”，参考截图里贴着海平线的小积云消失 |
| 云影 | 256² r32f 云影图，围绕相机 12 km，1/4 行/帧；沿太阳 16 步；`T = 0.8·e^-τ + 0.2·e^-τ/4`，strength 0.85，边界淡出（:507-551, :815-839） | 逐像素 6 步解析 march，`clamp(1 - 0.60(1-e^-τ), 0.50, 1.0)`（shaderlib.inc:552-568） | P1：云影**最暗只有 50%**、无多次散射曲线、无软边；且每个片元都付 6 次 fetch |
| panorama / 反射 | 512×160 panorama，1/16 每帧（:800-812, :1027-1033）；水/环境/Snell 窗共用 | 水面用 `twCloudReflection`=24 步 march（shaderlib.inc:543-546）；无 panorama、无环境 cube | P1/P2：水面云反射是低步数近似 |
| 天气/漂移 | 1024²、`G.windDir=(0.35,0.94)` 归一、12 m/s、evolution 8.2 m/s（:45, :884-898, :959-968）；天气无 phase 偏移 | 512²（textures.inc:616-665，0.26 偏移已烘入，与参考一致）；`CLOUD_WIND=(4.6,2.7)`、`time*2.25`（shaderlib.inc:291, 330）；`cloudPhase=(3000,2000)` 构图匹配；**无 evolution 项**；`required -= 0.9(cov-0.49)` 滑条 hack（:388-389，默认 0.49 时无影响） | P2：云图案与参考完全不同（承认“不是同一片天气”）；形状不随时间演化 |
| LOD | `pixelConeAngle = 2·tanY/viewport.y`（:651-652） | 硬编码 `pixelCone = 0.0010`（shaderlib.inc:475，按 1080p 推的）；960×540 下真实 cone 是 0.00222 → LOD 低 1 级 | P2：540p 时远景采样偏细（闪/走样），4K 时偏糊 |
| 形状场 | 参考资产 `baseShape64.bin` 带 mip 链；`shapePosition` 含 `+windDir·evolution` 剪切 | 用参考 `cloudshape64.raw` + 硬件 mip（textures.inc:433-484，OK）；缺 `+windDir·evolution` | 细节：对比度/演化，P2 |

补充：port 的 **卷云**（sky.frag:91-170）声明“port of Clouds.js::cloudsHigh”，但参考旧卷云靠 **1024² 纤维纹理 FIB + 256² 天气纹理 SYN + 3-tap 各向异性 B-spline 过滤 + 曲earth壳**（Clouds.js:545-583, 585-640, 56-59, 369-374），而 port 用 3 个 domain-warped fbm 直接造纤维；默认量 0.25（参考 0.5），公式里 `E*…*0.55 + skyIrradiance*1.8`、`alpha=min(alpha,0.85)`、`smoothstep(0.05,0.17,d.z)` 都是自拟。实测：`TW_CIRRUS=1.0, TW_CIRG=2.0`（默认 tau 的 8×）与默认相比，天空 0-180 行只有 **1.65% 像素变化 >2 level、0.98% >5**；因此画面里几乎看不到卷云（见 diff_default_cirrus.png、port_cirrus_max_960x540.png）。参考截图中的纤缕卷云在 port 中**实际上不存在**。

### 1.3 云系统结论

- **“参考默认用哪个云系统”**：`SkyProClouds`（App.js:120），且没有卷云。
- **“port 用哪个”**：SkyProClouds 的**缩减实现**（不是 old path；old 2D 代码已死），外加**自制卷云**。
- **“是不是最大天空缺口”**：**是**。但缺口不是“port 用了 old path”，而是三点叠加：
  1. 参考默认的 temporal/lattice/256 步/侵蚀光探针/panorama/云影图全部没搬 → 细节与光照形态丢失；
  2. 验收目标（README/截图）是旧 Clouds.js 的低空小积云+纤维卷云，port 的 4–9.2 km 大积云 + 自制卷云**在系统层面就不一样**；
  3. 缺 TAAU，64 步 + per-pixel hash dither 的云噪点永远收敛不了（sky.frag:229-237 注释自己承认“sand-like grain”）。

---

## 2. 太阳白方点根因 + 曝光/色调/分级（b）

### 2.1 根因：单遍 16-tap bloom 把太阳盘面复制成 16 个 ghost

证据链（无需推测）：

- port bloom：`post.frag:269-283`，16 个固定 golden-angle 偏移，半径 `r·26 texel`（r∈[0.18,1]），`textureLod(sceneHDR, vUV+off, 1.5)`，阈值 `smoothstep(0.85,2.6,luma)`，结果 `bloom/16`。
- `g_post.hdr` 是单层 `GL_RGBA16F`（post_process.inc:50-73，无 mip 链）→ `textureLod(level 1.5)` 被 clamp 回 level 0，所以这不是“模糊”，而是**16 个点采样**。
- 太阳盘面：sky.frag:247-260，`2500·T·mask·limb`，角半径 0.005376 rad；fov 62°/540 px → 直径约 5-6 px（面积 28 px）。单像素亮度远超阈值。
- 于是对每个 tap i，所有满足“输出像素 + off_i 落在太阳盘面内”的像素都得到一份太阳亮度 → 输出图上出现 16 个**与太阳盘面等大**的白盘，中心在 `sun_pos - off_i`。实测：`build/sun_noflare.png` / `sun_noshafts.png` 太阳附近 **16 个 4-7 px 白块**（每块 22-28 px，与太阳盘面同面积）；`build/sun_nobloom.png` **只有 1 个**太阳盘面（28 px）；`g_5.png`、`g_26.png`、当前默认运行也**恰好 16 个**，坐标完全相同（见 compare_sun_bloom_ghosts.png）。
- 因此：**不是 lens flare**（TW_FLARE=0 仍 16 个）、**不是 shafts**（TW_SHAFTS=0 仍 16 个），**关 bloom 即消失**。
- 参考不会出现：bloom 是 13-tap downsample（第一级 Karis average 抑制单像素 firefly）+ 5 级 tent upsample 的链式 bloom，输入是 **TAAU resolve 后的图像**（PostFX.js:321-390, 508）；太阳会被多级滤波铺成连续辉光，并且太阳盘面还乘 `cloudsSunTransmittance`（Sky.js:195-196；PostFX.js:580 的 `cloudsSunTransmittance`）被云挡。

修复方向：按 PostFX.js:321-390 复刻 5 级 bloom（半分辨率起，13-tap down + Karis → tent up），输入取 beauty/AO/underwater 合成后的 HDR（不是 raw scene），并把 bloom 放到 TAAU 之后；若短期不搬 TAAU，至少对第一级 downsample 加 Karis/firefly clamp，并把太阳盘面写入 bloom 输入前 clamp（但这只是止血）。工作量 **M**。
验证：默认机位 `TW_EYE` 拍图，太阳周围应只有 0 个 5-7 px 离散块，径向亮度单调下降；`TW_BLOOM=0` 与开 bloom 的差异集中在太阳辉光半径内。

### 2.2 曝光 / 色调 / 分级偏差（与参考逐项）

| 项 | 参考 | port | 影响 |
|---|---|---|---|
| 自动曝光取样源 | 从 bloom 链的 `D[3]`（1/16）log 均值；该图是 **TAAU resolve 后的 beauty**，即已含 AO+haze+underwater（PostFX.js:86-96, 388, 392-454, 685） | `meter.frag` 读 raw `sceneHDR`（**不含 AO/haze/underwater**），32×32 格 × 每格 2×2 点采样（meter.frag:33-61；post_process.inc:220-330） | P1：雾天/水下/贴地的曝光目标与参考不同；port 只能用“水下 target≤0.92”补丁（meter.frag:56，参考无此 cap） |
| 夜间 clamp | `mix(ae.max=6, 2.0, frame.night)`（PostFX.js:445） | 恒 6.0（meter.frag:55） | P2（默认白天无影响；夜间会过曝） |
| 读回延迟 | 每帧 GPU 写 storage，下一帧用 | 每 8 帧 `glGetTexImage` 读回（post_process.inc:355-408）→ 最多 ~0.1 s 额外滞后 | P2：快速明暗切换/出入水下时适应慢 |
| ACES / sRGB / dither | 同一 fitted ACES + linearToSrgb + ±1 LSB dither（PostFX.js:36-57, 535-539） | 已逐行对齐（post.frag:36-84, 592-599） | 忠实 |
| grade | warmth 0.02、saturation 1.06、contrast 1.04、vignette 0.28、grain 0.012；`vignette = 1 - smoothstep(.25,.75,len((uv-.5)*(1,.8)))·0.28`；grain 为三角白噪声、每帧变（PostFX.js:517-534） | 同数值（tunables.inc:109-112），但 vignette 改成 `1 - 0.28·dot(q,q)·1.35`（post.frag:546-549）→ 形状/角落强度不同；grain 为 `fract(sin)·(n-0.5)` 且**不随帧变化**（post.frag:589-590）；dither 也不带 frame index → 静止图案 | P2：可见的暗部 grain 图案、暗角形状不同 |
| bloom 能量分布 | 多级 bloom，`bloom=0.05` 乘在 HDR（PostFX.js:508） | 单遍 16 tap，26 px 半径随分辨率变化；默认 0.05（post.frag:269-283, 379） | P1：太阳辉光形状/大小与分辨率相关，且带 ghost |
| AO 合成 | ambient-only，`k=aoStrength·mix(0.35,1,ambientOnly)`，多散射近似 aMB（PostFX.js:288-295） | `c *= mix(1, ao, strength)`（post.frag:378）→ 直射光也被压暗 | P1：接触处直射面变暗，沙滩/物体阴影更死，整体反差与参考不同 |

补充：参考画面里云是暖的、天是更饱和的深蓝，port 云中性、天偏灰白。除增益外，`no TAAU + 64 步 dither` 会让天空出现细噪；单遍 bloom 又把高光铺成一片白，进一步“洗白”上半天。**建议修完 bloom + 云光照增益回到 1/1 之后，再重新做颜色标定**，不要在现增益下继续调色。

---

## 3. Gap 表（c）

### 3.1 云 / 天空 / 环境

| # | 项 | reference(file:line) | port(file:line) | 影响 | 修复 | 工作量 | 验证 |
|---|---|---|---|---|---|---|---|
| C1 | 云目标系统（默认 SkyProClouds vs 截图为旧 Clouds.js；port 是混合体） | App.js:117-123；Clouds.js:10-25, 247-261；README:46 | shaderlib.inc:275-568；sky.frag:17-89（死代码）, 91-170, 217-241；tunables.inc:85-97 | **P0** | 先裁决目标（§7）；按目标整体重做，不要继续混合 | S（裁决）/ L（旧路全量） | 与 README/截图同机位比天空覆盖率、积云尺寸/高度、卷云可见度 |
| C2 | trace 质量：64 步 log vs 256 步 coarse/fine+空区跳跃，half-res temporal lattice | SkyProClouds.js:51, 220-329, 712-796, 943-957 | sky.frag:238；shaderlib.inc:456-538 | **P0** | 至少 128-256 步 + 空区跳跃 + fine stepping；理想搬半分辨率 lattice+TAAU | M（无 temporal）/ L（全量） | 同机位云缘 MTF/细节；步长<60 m @20 km；帧间噪点 |
| C3 | 云光照：侵蚀密度光探针、light reuse、cheap 阈值 | SkyProClouds.js:191-205, 292-302 | shaderlib.inc:428-450 | P1 | 非 cheap 时用 `twCloudDensityAt(...,false)` 做 tap；加 reuse | S-M | 云缘明暗/银边；A/B TW_CSUN |
| C4 | 云光照增益 0.30/3.20 vs 1/1 | SkyProClouds.js:38-42, 309 | tunables.inc:94-95；shaderlib.inc:517 | **P1** | 回到 1/1，用曝光/色调整体标定 | S | 云高亮色调（参考暖奶油）；天空均值 |
| C5 | 地平线剔除 + 平面壳 + 无 panorama | SkyProClouds.js:145-168, 584-596, 800-812 | shaderlib.inc:458-462, 543-546 | P1 | 去掉 0.012 剔除、球壳求交、panorama（或至少允许低仰角） | M | 贴着海平线的小积云；地平线云带 |
| C6 | 云影：逐像素 6 步、下限 0.50 vs 256² 图 16 步、MS 曲线、0.85+软边 | SkyProClouds.js:507-551, 815-839 | shaderlib.inc:552-568 | P1 | 搬 256² 云影图（1/4 行/帧）+ 双线性 | M | 阴天云影深度（τ=3 时参考 T≈0.13） |
| C7 | 卷云：参考默认没有；port 手写且默认 0.25、实测不可见；旧参考是 FIB+SYN 纹理 + 各向异性 | SkyProClouds.js（无）；Clouds.js:56-59, 369-374, 545-640 | sky.frag:91-170；tunables.inc:86-87 | P1（截图目标）/ P2（代码目标） | 删掉，或按旧 Clouds.js 纹理+过滤重做；默认量按目标定 | S（删）/ M（重做） | 卷云条带在 10-30 km 可见；`TW_CIRRUS` 0→1 天空差异 >10 level 面积占比 |
| C8 | 天气/漂移：windDir、evolution、phase、1024² | SkyProClouds.js:45, 884-898, 959-968 | shaderlib.inc:291, 330；textures.inc:616-665 | P2 | 用 `G.windDir`、加 evolution 项、1024² 天气、去掉/重标 phase | S | 与参考同相位云型（若要求同一天气） |
| C9 | 云 LOD pixelCone 硬编码 0.0010 | SkyProClouds.js:651-652 | shaderlib.inc:475 | P2 | 由 viewport/tanY 计算 | S | 540p/1080p/4K 云细节一致 |
| C10 | Environment：无 cube/GGX/SH9；ambient 手调 K；水面云反射 24 步 | Environment.js:9-24, 52-80, 87-248, 279-309 | tidewater_main.cpp:637-651；shaderlib.inc:543-546；`twSkyAmbient` shaderlib.inc:270-273 | P1 | 先搬 SH9（便宜），再 GGX cube；标定云对环境光的贡献 | M-L | 同机位地面的背光/反射亮度；水面云反射形状 |
| C11 | 无星空/月亮/月光天空/夜间 key light/夜间 AE clamp | Sky.js:101-155；App.js:447-456, 472-474；PostFX.js:445 | 无（grep 无 moon/star/night；sunColor 有夜间 fallback：tidewater_main.cpp:620-629，但方向不切月亮） | P2（默认 16.2h）/ P1（用时间滑条时） | 搬 Sky.js night 部分 + key light 切换 + AE clamp | M | 22:00 画面：星、月、月光天光；与参考夜拍对比 |
| C12 | 太阳盘不乘卷云/云的 `smoothstep(0.004,0.04,T)` 抑制；卷云不遮太阳 | Sky.js:86-96, 192-197 | sky.frag:211-215, 247-260 | P2 | 用合透过率（cumulus+cirrus）乘太阳；加 `cloudsSunTransmittance` | S | 厚云后太阳不闪白 |
| C13 | 地平线下用 fogColor 填 | Sky.js:192-197（统一 skyRadiance） | sky.frag:262-265 | P2 | 用同一天空函数 | S | 海平线无暗缝/接缝 |

### 3.2 后处理链

| # | 项 | reference(file:line) | port(file:line) | 影响 | 修复 | 工作量 | 验证 |
|---|---|---|---|---|---|---|---|
| P1 | Bloom：16-tap 单遍 + 无 mip `textureLod` → 太阳 ghost | PostFX.js:321-390, 508 | post.frag:269-283 | **P0**（明显 artifact） | 5 级 13-tap Karis down + tent up；输入用合成后 HDR；clamp 太阳 | M | 16 ghost → 0；径向亮度单调 |
| P2 | AA：无 TAAU/SMAA/FXAA；HDR FBO 禁 MSAA | PostFX.js:177-198；TemporalUpscale.js:1-40, 78, 104；AntiAlias.js:1-40 | post_process.inc:444-452；tunables.inc:155-158 | **P1** | 搬 TAAU（需要 velocity MRT，参考 SceneRenderer.js:22-47；port gbuffer.inc 只有 normal+depth）；短期至少 FXAA | L（TAAU）/ S（FXAA） | 棕榈/栏杆边缘锯齿、静止帧抖动；renderScale 0.5 的重建 |
| P3 | “GTAO” 名不副实：port 是 6 方向×5 步 horizon AO（**HBAO 近似，不是 three GTAO 也不是 SSAO**）、全分辨率、无 temporal、直射光也乘 AO、无多散射 | GTAO.js:10-18；PostFX.js:104-175, 258-295 | post.frag:179-242, 378 | P1 | 搬 three GTAO + 5+5 blur + ambient-only + aMB；或至少改 ambient-only | M | AO 只作用于间接光；接触阴影噪点/闪烁 |
| P4 | AirHaze 体积神光缺失；只有 2D 天空径向模糊 | AirHaze.js:13-36, 46-49, 107-120；PostFX.js:180-182, 659-664 | post.frag:285-311 | **P1**（参考招牌特性） | 半分辨率 16 步 march（CSM+hill+cloud shadow）+ temporal + 3×8 tap god rays | L | 棕榈/栈桥/云隙间的光束；`TW_SHAFTS=0/1` A/B |
| P5 | 空气透视：per-material `twFog`（公式接近参考两层指数 + fSun）而非 post 合成；无 haze 的材质/天空/反射不参与 | AirHaze.js:47-49, 357-376 | shaderlib.inc:784-839；各 frag 调用（terrain.frag:260 等） | P2 | 改为 post pass（beauty 合成处），按深度采样 | M | 远处岛/海平线与天空一致；材质间无断层 |
| P6 | Exposure meter 取样源/精度/夜间 clamp/读回延迟（注：任务稿里的 “32×32 grid” 是 port 的实现，**不是参考**；参考是 1/16 bloom mip 的逐 texel log 均值，960×540 下约 60×34） | PostFX.js:86-96, 392-454, 685 | meter.frag；post_process.inc:220-353；post.frag:261-267 | P1/P2 | meter 读 beauty（AO+haze+underwater）的 1/16；夜间 clamp；可保留 CPU 但别降频读回 | S-M | `TW_METERLOG` 与参考同机位 adapted/target；水下亮度 |
| P7 | Motion blur：仅相机 reprojection 8 tap、默认关闭；无 velocity buffer/tile max/物体运动 | MotionBlur.js:10-33, 56-57；PostFX.js:195-198, 650 | post.frag:313-338；tunables.inc:165 | P2 | 默认 0.5 shutter；加 velocity MRT + tile/neighbor max + gather；sky 用 far-plane 重投影 | M-L | 移动时船体/棕榈拖影；静止帧零差异 |
| P8 | Lens flare：4 个软 ghost + 环；无 aperture/starburst/色散/云透过率/aboveWater/时间缓动 | LensFlare.js:7-38, 85-114, 136-197, 203-219 | post.frag:551-587 | P2 | 搬 halo/14-spike/veiling + visibility kernel（深度 24 taps × cloud T × aboveWater，14/s 缓动） | M | 太阳被棕榈遮挡时 flare 消失/闪烁；星芒形状 |
| P9 | Lens droplets 缺失 | LensDroplets.js:3-10, 16-30, 125-157 | 无 | P2 | 搬（出水后 9 s 湿镜头；两层 drop + trail） | S-M | 出水镜头有水滴；9 s 后消失 |
| P10 | Underwater：整帧 medium（`underwater` 是全局 uniform）而非逐像素 lens medium；无镜头水线 | PostFX.js:228-231；Underwater.js:11-36（LENS_REACH=0.35） | post.frag:454-536 | P2 | 搬 `underwaterMedium` per-pixel + waterline；保留现 march 作为 shafts | M | 半潜镜头水线；水下边缘不变色 |
| P11 | 分级细节：vignette 公式、grain 不随帧、dither 静态、flare 加在 grade 之后而非 HDR | PostFX.js:517-540；LensFlare 在 `lensSharp` 内 | post.frag:538-599 | P2 | 按参考顺序/公式 | S | 暗角形状；暗部 grain 动起来、无固定斜纹 |
| P12 | Render scale：纯 FBO 缩放 + 线性放大，无 TAAU 重建 | PostFX.js:546-598, 615-644 | post_process.inc:26-28；tunables.inc:163-164 | P1（与 P2 合并） | 同 TAAU | L | 0.5/0.75/1.0 缩放画质 |
| P13 | Shadow cascade 参数与参考不同（仅作为 shafts/后处理的遮挡输入） | App.js:126-131（2048²，10/60/400 m，normalBias .015/.06/.3） | shadow_map.inc:186-200（MSAA 关闭）；shaderlib.inc:570-696（cascade0 4096² @45 m，1/2 2048² @130/420 m，splits 48/138） | P2（本区域） | 若要 A/B 后处理遮挡，先对齐 shadow 参数 | M | 同机位阴影长度/软度；shafts 遮挡 |
| P14 | 锐化：参考 RCAS（对比自适应、在 tone-mapped proxy 上做、天空只给 0.3 权重、resolved image 上做） | PostFX.js:477-499 | post.frag:340-368（4-tap 深度门控 unsharp，clamp ±0.6，系数 1.35，作用在 raw HDR 上） | P2 | 搬 RCAS；至少把天空强化权重压到 0.3 | S-M | 边缘锐度/光晕；天空云细节不被锐化出颗粒 |
| P15 | GroundBounce：参考烘焙 albedo·cos(sun,ground)·hill-shadow − ENV_GROUND 的模糊 map，lookup 时再乘 cloud shadow / view / selfShade；port 是解析式 `down·0.060·sunColor` | GroundBounce.js:9-32, 99-182 | shaderlib.inc:598-608；各材质 `twGroundBounce(N)*twCloudShadow()` | P2 | 至少补 hill shadow 与 ENV_GROUND 扣除；若要严格对齐则搬 map | M | 背光面/屋檐/船底的补光；与参考同机位漫反射比 |

---

## 4. 已经做得忠实的部分（d）

- **Hillaire 大气**：`atmosphere.inc` 从 Atmosphere.js 逐常数搬了 BG/RT、Rayleigh/Mie/ozone、LUT 尺寸 256×64/32×32/192×108、sky-view warp（`twSkyDome`，shaderlib.inc:225-263）、transmittance/多散射/sky-irradiance/horizon 的 CPU 版（atmosphere.inc:233-517）。常量、公式、采样 warp 与参考一致；CPU 重建触发条件（太阳角 >0.004 rad 或量化相机高度变化）也对（atmosphere.inc:589-642 vs Atmosphere.js:471-512）。差异仅在于参考在 GPU fp16 上算、port 在 CPU double 上算（最终仍上传 RGBA16F），可视为等价。
- **ACES fitted + linearToSrgb + dither**：post.frag:36-84, 592-599 与 PostFX.js:36-57, 535-539 逐行一致（旧 `twAces` 已替换，post.frag 注释正确）。
- **太阳位置/时间**：`tw` 用 Sky.js:258-267 的同一太阳位置模型（tunables.inc:326-350，纬度 24°/赤纬 6°），默认 16.2h、exposure 0.55、renderScale 1 与 App.js:75-81 一致；太阳盘 `2500`、limb darkening、0.005376 rad 与 Sky.js:86-96 一致。
- **云密度模型**：`twCloudDensityAt`（shaderlib.inc:371-415）的天气场/floor/base dilation/2 级侵蚀/edge falloff 公式与 SkyProClouds.js:104-139 一致；天气图生成器（gen/tw_gen_cloud.h:562-）与 WEATHER_WGSL 一致（含 0.26 偏移）；使用参考自己的 `cloudshape64` 资产并生成 mip（textures.inc:433-484）；同一密度服务天空/水面/地面云影（架构正确，参考也是单次定义多点消费）。
- **云的相位函数/HG/三阶多次散射/Beer-Powder/base shadow/天空可见性/地面反弹**：twCloudPhase/twCloudLightEnergy（shaderlib.inc:339-363）、march 内 ambient/bounce（:508-517）与 SkyProClouds.js:82-90, 201-205, 288-309 对齐。
- **空气透视公式**：`twFog`（shaderlib.inc:784-839）确实是 AirHaze.js:47-49 的两层指数（1.5e-4/110 m + 3.2e-5/1400 m）+ AirHaze.js:357-376 的 fSun 前向散射衰减，参数默认 1.6 也和参考一致；只是应用位置在材质里而非 post。
- **自动曝光的“公式”**：refLum 0.25、ratio^0.8、min 0.6、max 6.0、1.6/1.1 速率（post_process.inc:335-353；meter.frag:52-56），以及 ACES 前的 `hdr*adapted`（post.frag:376）。
- **Underwater 介质模型**：Beer-Lambert + HG0.85/0.25 iso + Gordon 多散射 + 20 步 shaft（post.frag:442-536）是 Underwater.js 的忠实移植（除“逐像素水线”之外）。
- **负一层的辅助通道**：normal-depth prepass、scene copy、CSM、cloud shadow 消费点、sunScreen 投影、meter 读回等管线结构都在。

---

## 5. 建议顺序（e）

按“用户可见度 / 依赖 / 成本”排序：

1. **【P0，S-M】裁决云目标**：以 README/`docs/screenshot*.jpg` 为准（旧 `Clouds.js` 外观），还是以参考代码默认（`SkyProClouds`，无卷云）为准。写进计划的验收标准；**不要继续混合体推进**。
2. **【P0，M】重做 bloom**：5 级 Karis downsample + tent upsample，输入用 AO/haze/underwater 合成后的 HDR。一次解决太阳 16 方点和辉光形状/能量。
3. **【P0/P1，M】按裁决目标重建云 trace**：
   - 若目标 = 参考默认：把 `twCloudMarch` 补到 256 步 coarse/fine + weather-bounds 空区跳跃 + 侵蚀密度光探针 + light reuse，去掉 0.012 地平线剔除，pixelCone 由 viewport 计算，`CSUN/CAMB` 回 1/1；随后再考虑 half-res temporal lattice/panorama/云影图。
   - 若目标 = README 截图：把旧 `Clouds.js` 的 cumulus（750-2400 m Nubis/Schneider + Worley 侵蚀 + SDF 跳格）和卷云（FIB/SYN 纹理 + 各向异性过滤）整体移植，或至少先补“低空、小尺度、离散 + 可见卷云”两件事，再逐项对齐。
4. **【P1，S】云光照/曝光标定**：C4 回 1/1；P6 meter 改读合成 beauty（含 AO/haze/underwater）、恢复夜间 clamp；再统一重标 exposure/grade，不要在旧增益上继续调。
5. **【P1，L】TAAU（+ velocity MRT）**：参考默认 AA 就是它，且 renderScale、体积云噪点、shafts dither、AO 噪点都依赖它。没有它，云的 64 步 dither 和所有半分辨率效果都会“颗粒化”。短期可先 FXAA 止血。
6. **【P1，M】真 GTAO**：搬 three r186 GTAO + 5+5 深度感知 blur + ambient-only 合成；修正 `c *= mix(1,ao)` 对直射光的问题。
7. **【P1，L】AirHaze 体积 pass + god rays**：CSM/山体/云影遮挡 + temporal；这是参考画面里“热带空气感”的主要来源。
8. **【P1，M-L】Environment cube/SH9/GGX**：先 SH9（便宜，直接改善背光/地面反弹），再 GGX prefilter + 水面环境反射。
9. **【P2，S-M】细节**：flare 可见性/starburst、lens droplets、motion blur 默认与 velocity、underwater 逐像素水线、vignette/grain/dither、云影图、地平线云带、C12/C13。
10. **【P2，M】夜间**：星空/月亮/月光 key light/夜间 AE clamp（如果时间滑条要作为卖点）。

---

## 6. 证据、复现与保留意见

### 6.1 本轮运行（960×540，同一机位 `TW_EYE=-40,45,2.5,40,55,2`，默认除注明外）

| 文件 | 设置 | 用途 |
|---|---|---|
| `port_default_960x540.png` | 默认 | 当前基线；16 个 bloom 太阳 ghost；云与卷云现状 |
| `port_cloudgains_reference_960x540.png` | `TW_CSUN=1.0 TW_CAMB=1.0` | 云光照增益 A/B：天空 0-180 行 mean|Δ|=3.15，p99=27，27% 像素 >5；说明现增益明显改变云/天色，但**不是**云“低细节”的主因 |
| `port_cirrus_max_960x540.png` | `TW_CIRRUS=1.0 TW_CIRG=2.0` | 卷云 8× tau 仍几乎不可见（天空只有 1.65% 像素 >2 level）→ 卷云缺失是结构问题，不是滑条没调大 |
| `compare_reference_vs_port.png` | 参考截图 vs port 默认 | 参考：低空小积云 + 明显卷云；port：高空大团积云 + 无卷云 + 太阳方点 |
| `compare_sun_bloom_ghosts.png`、`toggle_no_bloom.png`、`toggle_no_lensflare.png`、`toggle_no_shafts.png` | `build/sun_*.png`（17:43，同机位 eye -40,5,3） | 16 ghost 只在 bloom 开时出现；关 flare/shafts 仍在 |
| `g5_capture_960x540.png`、`g26_capture_960x540.png` | 17:19 旧 capture | 与当前默认天空逐像素一致（top 180 行 mean|Δ|=0.031，ghost 坐标相同）；下半画面暗，默认设置复现不出（见 6.3） |
| `diff_default_cirrus.png`、`diff_default_csun.png`、`diff_g5_default.png` | 4× 放大的差异图 | 量化 A/B 位置 |

复现命令（注意：`run_tidewater.ps1` 在本机被执行策略挡住，需直接调 exe；脚本只设置 PATH/OSG_LIBRARY_PATH/TW_ASSET_DIR/TW_RES）：

```powershell
$root='D:\BaiduSyncdisk\wmj_work\XJ\OSG'
$env:PATH="$root\build\verse\bin;$root\build\sdk\bin;"+$env:PATH
$env:OSG_LIBRARY_PATH="$root\build\sdk\bin\osgPlugins-3.6.5"
$env:TW_ASSET_DIR="$root\osgverse\applications\tidewater_demo\assets"
$env:TW_RES='960x540'
$env:TW_EYE='-40,45,2.5,40,55,2'
$env:TW_CSUN='1.0'; $env:TW_CAMB='1.0'   # 可选 A/B
Set-Location "$root\build\verse\bin"
& .\osgVerse_Tidewater.exe --shot "$root\tmp\audit\sky-post\name.bmp" *> "$root\tmp\audit\sky-post\name.log"
# 产物 name.bmp_0.bmp；PIL 转 png
```

### 6.2 关键测量值

- bloom ghost：默认/`g_5`/`g_26` 均为 **16 个** 4-7 px 白簇，面积 22-28 px（太阳盘面 28 px）；`TW_BLOOM` 关时 **1 个** 28 px 太阳盘面；理论 16 tap 半径 4.6-25.6 px，观测簇半径 4.4-38 px（含盘面半径）。
- 天空像素（960×540，默认）：`port_default` top 180 行 mean RGB=(143.9,164.5,189.3)；蓝色天空均值=(135.7,159.0,187.3)。参考 pier 截图 top 30% 蓝色天空均值=(110.6,136.8,170.2)（不同机位，仅作色偏方向证据）；参考云高亮=(235.6,219.9,189.2) vs port=(235.6,234.7,234.1)。
- 卷云：`TW_CIRRUS=1, TW_CIRG=2` vs 默认，天空 0-180 行 mean|Δ|=0.073/255、p99=2、只有 0.98% 像素 >5。
- 云增益：`CSUN=1/CAMB=1` vs 默认，天空 mean|Δ|=3.15、p99=27、27.3% 像素 >5。
- `g_5` vs 当前默认：天空 0-180 mean|Δ|=0.031；中段 180-320 mean|Δ|=59.8；低段 320-540 mean|Δ|=120.1。

关键证据图（相对 `tmp/audit/`）：

![参考截图 vs port 默认](sky-post/compare_reference_vs_port.png)

![bloom 太阳 ghost A/B](sky-post/compare_sun_bloom_ghosts.png)

![卷云拉到 8x 仍几乎不可见](sky-post/port_cirrus_max_960x540.png)

### 6.3 保留意见 / 未验证

1. **`g_5`/`g_26` 的下半画面不可复现**：同一 exe（17:05:56）、同一机位、日志除输出路径外完全一致，但 `g_5` 的水/岛比当前默认暗约 2×；天空逐像素一致说明相机/天空/后处理相同，差异只在场景辐亮度（水域/陆地）。仓库里没有生成 `g_5` 的脚本，日志也不记录多数 `TW_*`；推测是某个**未记录的实验环境**（AO/水面/植被/云影等）。因此：`g_5` 可以用来证明“太阳方点”这一天空/后处理缺陷（其天空坐标与当前默认完全一致），**不要**用它作为曝光/色调/水面的验收帧。建议找 `g_*` 系列的脚本或重跑固定默认帧作为基准。
2. 未运行参考 WebGPU 应用（本机无可用浏览器/GPU 环境），参考侧结论全部来自源码 + `docs/screenshot*.jpg`；云“像不像”只能用截图的视觉判断（低空小积云、卷云可见性）和代码量化特征（步长、分辨率、lattice、阴影、panorama）来约束。
3. 参考截图与参考代码默认的云系统冲突（§1.1），无法从仓库历史判定截图对应哪个 commit（`reference/` 不是 git 仓库；`docs/` 文件时间戳一致，无法追溯）。这必须由团队裁决。
4. 性能没有在目标分辨率做基准；port 的 64 步 × 5 taps × (2-3 次 3D fetch) × 全分辨率是当前天空主要成本，参考的 1/16 lattice 反而更便宜。补 trace 质量时要注意帧预算，最理想仍是 TAAU + half-res lattice。

---

## 7. 待裁决问题（给计划评审）

1. **云验收目标**：`README/docs/screenshot*.jpg` 所代表的旧 `Clouds.js`（低空小积云 + 纤维卷云），还是参考代码默认 `SkyProClouds`（高空积云、无卷云）？port 现在是两者混合，必须先选一个，否则“卷云该不该有/积云高度”无法验收。
2. **是否接受 L 级工作**：若选截图目标，旧 `Clouds.js` 的 cumulus 部分需要整体移植（1621 行 JS、Nubis/Worley/SDF/panorama/阴影，M-L）；若选代码默认，则需要补 temporal lattice/panorama/云影图（M-L），但 port 已有 60% 的密度/光照公式。
3. **TAAU 是否列入本轮**：它是参考默认 AA，且体积云 dither、shafts、AO 噪点、renderScale 都依赖它；不搬则这些效果都要用全分辨率/静态噪声的降级方案，观感上限会明显低于参考。
4. **太阳方点修复范围**：只换 bloom（M）即可去掉；但要让太阳辉光“像参考”还需把 bloom 接到合成后的 HDR 并重标颜色（§5 第 2/4 项）。
