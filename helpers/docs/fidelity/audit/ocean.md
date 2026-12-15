# 海面/水体保真度审计（reference Tidewater vs C++/OSG 移植）

审计人：ocean-audit；日期 2026-12-14；只读分析，未改源码、未重建、未提交。
参考：`reference/src/ocean/*`、`reference/src/post/Underwater.js`、`reference/src/world/ShoreField.js`、`reference/src/fx/Spray.js`、`reference/src/player/BoatSpray.js`。
移植：`osgverse/applications/tidewater_demo/*.inc` + `assets/shaders/tidewater/*`。
本轮新增实验产物全部在 `tmp/audit/ocean/`（`seq_*`、`t012*`、`m_nobrk_dbg5*`，日志同名）。

---

## 0. 结论摘要（先看这里）

1. **lead 点名的三张“白片”截图是水面调试通道，不是最终画面**：`build/g_5.png / g_12.png / g_26.png` 与 `wd_12/13/26` 的数字正好对应 `ocean.frag:723-767` 的 `TW_WATER_DEBUG` 通道分档（5=泡沫场、12=反射项、13=透射项、26=coverage/foam/ww）。我用同一机位重跑正常画面（`tmp/audit/ocean/t012.png`）得到的是青绿海水+白色太阳高光，不是“整片白色”。g_12 的“白海”= `reflDbg`（反射项原样输出），g_5 的“黑海”= `vec3(foam)`（该机位泡沫≈0）。**所以“海面出现巨大白片”的证据链需要重做**，不能据此判断渲染坏了。

2. 真正的白片在正常画面里确实存在（`wet2.png` 岸线整条白带、`d_ocean/o_fix/o_lod/m_*` 俯视大量白色碎片），而且**白片在水面上、被 `TW_NOBRK=1` 与 `TW_NOWHALE/TW_NOREEF/TW_NOFISH/TW_NOSNOW` 全部保留**；在 `TW_WATER_DEBUG=5`（泡沫场）下同一批像素仍是 ~215/255 的白（周围海水泡沫为 0）。→ 白片来自**水面自身的泡沫/白水覆盖饱和**（shore/ShoreSim 白水路径），不是碎浪、不是鲸鱼/鱼/礁石，也不是“后处理泛光”。（`tmp/audit/ocean/m_nobrk_dbg5.png` + `build/m_noreef.png` 同机位对照。）

3. 另一个真实缺陷是**太阳高光块过大**：`seq_0.png / t012.png` 近处高光是几十像素的实心白斑而不是参考的细碎闪光；根因是 FFT 128²（参考 256²）+ 缺 SeaDetail 阵风/油膜 + 坡度方差过平滑 + bloom 扩散。

4. 还发现两个**确定性代码 bug**，与“白不白”无关但会直接降低保真：
   - 水体反射里的云反射读错纹理：ocean 的 StateSet 把 21/22 单元改成 scene copy（`tidewater_main.cpp:1153-1154`、`post_process.inc:466-467`），而 `twCloudMap/twCloudWeather` 就声明在 21/22（`shaderlib.inc:292-293`、`tidewater_main.cpp:561-563`）→ `ocean.frag:433` 的 `twCloudReflection()` 实际把“不透明场景颜色/深度”当云图/天气图采样。
   - 面板“浪高”滑杆无效：`waveAmp` uniform 已创建并绑定（`tidewater_main.cpp:1127-1129`、`tunables.inc:953`），但 `ocean.vert/ocean.frag` 里根本没有该 uniform，FFT 位移没有乘 amplitude。

5. 旧的 A/B 结论（“逐像素相同”“结果互相矛盾”）很大程度是**单帧截图时钟不确定**造成的：单帧仍用真实墙钟累积 `simTime`（`tidewater_main.cpp:3103-3108`），与注释（`3272-3274` 声称固定 1/60）不符；同一机位两次 `--shot` 的海洋相位/泡沫状态并不相同。这一条必须先修，否则所有 A/B 都不可信。

---

## 1. 白片/白斑专项：证据、根因与最小修复路径

### 1.1 被误读的“白片”证据（高置信）

| 文件 | 内容 | 判定依据 |
|---|---|---|
| `build/g_5.png` | 天空/岛正常，海面纯黑 | `TW_WATER_DEBUG=5` → `vec3(foam)`（`ocean.frag:731`）；该机位泡沫≈0 → 黑 |
| `build/g_12.png` | 海面整体亮白、暗纹为波浪 | `TW_WATER_DEBUG=12` → `reflDbg`（`ocean.frag:738`）；反射项在掠射角本来就接近天空亮度 |
| `build/g_26.png` | 海面暗、零星红/紫/蓝斑 | `TW_WATER_DEBUG=26` → `vec3(coverage, foam, ww)`（`ocean.frag:752`）。实测彩色像素 `(104,315)=(81,0,137)`、`(818,274)=(139,126,1)`、`(378,271)=(109,0,14)`：**G(泡沫)≈0 而 R/B 各自变化**，正是 (coverage, foam, ww) 的编码 |
| `build/wd_12/13/26.png` | 同三种通道，另一机位 | 文件名数字即通道号；13=`transDbg` 呈现正常青绿水体 |
| `tmp/audit/ocean/t012.png` | 同 g 机位、正常画面 | 青绿海+白色高光，**不是白片** |

命名/批次证据：g_5/g_12/g_26 同机位（`build/g_*.log` 的 `cam eye = -40 45 2.5 ...`），三次运行间隔 9 s，日志其它内容逐行相同，只可能是 `TW_WATER_DEBUG` 不同；数字 5/12/26 正好是 `ocean.frag` 调试分档的边界（5.5/12.5/26.5）。旁证：天空/后处理方向的审计（`tmp/audit/sky-post.md:223`）独立测得 `g_5/g_26` 的**天空 0–180 行与当前默认逐像素一致（mean|Δ|=0.031）**、只有下半画面（水）差 60–120，这正是“只改了水面着色器”的特征。

→ **结论：不要用 g_12/wd_12 当“白片”证据。** 但它们反过来证明了两件有价值的真事：(a) 反射项在掠射角几乎是纯天空镜像（`reflDbg` 全亮），(b) 泡沫场在该机位为 0（该有的白浪完全没有）。

### 1.2 正常画面里真正的白片（可复现）

证据：
- `wet2.png`（当前构建、用户视角海滩）：近岸整条**实心白色带**，海面平灰无浪、无白浪、无太阳闪。
- `d_ocean.png`（12/14 0:51，机位 0,300,6）：海面上大量**白色碎片**，带硬直边、有暗色接触边。
- `o_fix/o_lod/o_noface/o_nolife/o_onlyreef/o_noreef`（12/14 0:54–14:02）与 `m_noreef/m_nofish/m_nowhale/m_nosnow`（12/14 17:17，俯视机位 0,620,150）同一现象。
- 我的对照实验（`tmp/audit/ocean/m_nobrk_dbg5.*`）：同俯视机位，`TW_NOBRK=1` + `TW_WATER_DEBUG=5`。结果：碎浪被去掉后白片**仍在**；海水泡沫通道整体近黑（泡沫≈0），而白片像素约 215/255（明显高于周围 0，对应 foam≈0.6 以上）。正常画面下白片是暖白色（235,231,226），符合“太阳照亮的高覆盖泡沫”。

→ 交叉验证：白片 = **水面自身的中高覆盖泡沫/白水**（不是碎浪、不是生物节点、不是后处理）。

### 1.3 泡沫为什么会“糊成白板”

参考的泡沫覆盖公式（`WaterSurface.js:334-346`）与本端（`ocean.frag:339-361`）结构一致：`coverage = sat((foamSum + whitecaps) * foamCoverage)`，之后用 `thresh = 1.05 - 1.10*coverage` 把泡沫图切成蕾丝。**问题在 coverage 一旦接近 1，thresh 变负，阈值化完全失效**，图案层变成实心；再叠加本端额外实现的泡沫“块状自阴影/凹腔/前向散射”光照（`ocean.frag:560-611`），就得到白板 + 暗边。本端有几个把 coverage 顶到 1 的入口，参考里没有或权重更小：

| 入口 | 本端 | 参考 | 后果 |
|---|---|---|---|
| `foamMat = max(si.x, shoreFoam*0.70)` | `ocean.frag:339` | `foamSum = simFoam + shoreFoam*0.55`，且 `simFoam = extraFoam*(1-face*0.72)`（`WaterSurface.js:281-282,334`） | ShoreSim 泡沫场 `si.x` 直接进 max，一旦场饱和就 coverage→1；参考对“正面/水膜”有折减 |
| `max(edgeFoam, filmLace)` 直接加进 coverage；`filmLace` 常数 0.16 | `ocean.frag:329-335,343` | 边缘泡沫并进 `vShoreFoam + edgeFoam` 后按 0.55 加权（`WaterMaterial.js:275,280`） | 浅水膜区无条件抬 coverage |
| `whitewater` 再取 max | `ocean.frag:372-380` | `SurfFoam` 的 density/relief/selfShadow 只改外观，不改 coverage（`SurfFoam.js:331+`） | 本端 `whitewater` 可以单独把 foam 推到 1，且不受 `foamCoverage` 控制 |
| `coverage` 上限 0.97 | `ocean.frag:343` | `sat(...)` 上限 1 | 同上 |

外加一个**放大因素**：`foam` 的光照是“亮漫反射 + 天空环境 + 自阴影”（`ocean.frag:560-611`），饱和度天然接近白；只要 coverage>~0.8 就必然读成白板。参考靠 `SurfFoam` 的密度/高度/凹腔把白水做成“有体积的泡沫”，本端是近似版。

### 1.4 与旧 A/B 矛盾的调和（关键方法学问题）

旧结论“SSR、whitecaps、碎浪、岸线模拟、喷溅、后处理介质全部逐像素相同；四个生物节点一起关才消失”与 1.2 的复现矛盾。原因有两个，都已定位：

1. **单帧截图时钟不确定**：`simTime += frameDt*timeScale` 用真实墙钟（`tidewater_main.cpp:3098-3108`），单帧 `--shot` 在 frame 120 捕获时的 simTime≈数秒且每次不同；而海洋相位/泡沫场/岸线模拟都吃这个时间。注释（`3272-3274`）说“单帧按固定 1/60 预热”与实现不符。→ 同一机位两次截图看到的是不同时刻的海，A/B 自然时灵时不灵。
2. **A/B 用的机位看不到白片**：g 机位是低掠角近岸，白片最明显的是俯视机位（`0,620,150`，即 m_* 那批）和近岸机位（wet2/o_*）。在看不到白片的机位做 A/B，当然“逐像素相同”。

### 1.5 决定性实验（建议按顺序，全部固定 `TW_T0`）

1. `TW_T0=4.5 TW_WATER_DEBUG=26` + 俯视机位 `TW_EYE=0,620,150,0,480,30`：白片像素应读出 G(foam)≈1、R(coverage)≈1；同时 `TW_WHITECAPS=0` 重跑一次，若白片不变 → 确认来自 shore/ShoreSim 白水路径而非 open-sea whitecaps。
2. `TW_NOSHORESIM=1`（`tunables.inc:293`）同机位、同 `TW_T0`：若白片消失/显著减弱 → 根因锁定 ShoreSim 泡沫场饱和。
3. `TW_P8_FOAM=0`、`TW_P8_FLOW=0`、`TW_P8_ALPHA=0`（`ocean.frag:59-62`）逐项对照，把入口缩到 `foamMat=si.x` 还是 `whitewater`。
4. 若 1–3 都不能减弱，再怀疑非水面节点：`TW_ONLY=ocean` + `TW_NOSPRAY=1` / `TW_NOBOAT=1` / `TW_NOGULLS=1,TW_NOBIRDS=1,TW_NOCRABS=1`（矩阵，俯视机位）。本轮 `TW_NOBRK=1` 已经排除碎浪。

### 1.6 最小修复路径（不动大结构）

- **P0-a**：先修 A/B 基础设施——单帧仍改用固定时钟（`TW_T0` 或统一 1/60 预热），否则后续所有验证不可信；把 `simTime` 与截图帧号的关系写进日志。
- **P0-b**：泡沫覆盖限幅/去饱和：`coverage` 引入 `foamSharpness`（参考已有该参数 `WaterSurface.js:43`，本端没实现），并对 `whitewater`/`filmLace` 做乘性权重而不是再取 max；对深水（depth>26 m）强制 `si.x=0`（参考的 shore 白水本来只到 26 m，`WaterSurface.js:143`）；把 `foamMat` 从 max 改为参考的加权和。
- **P0-c**：修 21/22 纹理单元冲突（云反射读成 scene copy）——见 §2 表。
- **P1**：补 `SeaDetail`（阵风/油膜/风窗）调制 `rough` 与 `whitecaps`，把“整片均匀”的海打破。
- 验收：固定 `TW_T0` 后，俯视机位白片面积显著下降、白片内部重新出现蕾丝（`TW_WATER_DEBUG=26` 下 coverage 呈斑块而不是 0.97 满值）；wet2 岸线白带变成有结构的白水。

---

## 2. 保真度差距表（参考行为 | 本端现状 | 影响 | 修法 | 工作量）

| # | 参考行为（file:line） | 本端现状（file:line） | 影响 | 修法 | 工作量 |
|---|---|---|---|---|---|
| 1 | FFT 256²（`OceanFFT.js:26`） | 128²（`fft_ocean.inc:15`） | P0：波面细节少 4 倍，近处高光成大块、坡度统计偏平滑 | 升到 256² 或分两档质量；CPU IFFT 成本约 4×（0.9 s 启动里占比小，逐帧成本需测） | M |
| 2 | 两套波系统默认：local{7 m/s,120 km,25°,spread.85,swell .05,shortWavesFade .01}、swell{scale .48,6 m/s,5°,fetch 1200,swell .9,fade .1}（`OceanFFT.js:90-91,47`，App 不传 options，`App.js:173`） | local 一致但 shortWavesFade=.05；swell 改成 scale .50、wind 7、dir -20、fetch 320（`fft_ocean.inc:239-253`） | P1：长涌浪周期/能量与参考不同，“远处海平线起伏”不同；短波衰减更快 | 回参考默认，或至少把 fetch/wind 做成 panel 并标注偏差 | S |
| 3 | 无经验增益，谱能量即波高（`OceanFFT.js:243-347`） | 实测 RMS 校准出 gain=25715.7（`fft_ocean.inc:392-424`） | P1：Hs 对了但“短波/长波能量分配”被整体缩放，谱形不保真 | 用参考的 E|h0|² 定义直接出波高，删增益（或只在短波段补偿） | M |
| 4 | CDLOD 自适应网格 + 顶点 morph：`spacing` 来自 LOD 节点，跨级连续（`WaterSurface.js:124-141,162-171`） | 固定极坐标网格，`spacing` 用距离公式硬编码（`tidewater_main.cpp:1001-1022`，`ocean.vert:53-56`） | P1：远处波峰走样、LOD 边界可见、近处密度不能随视角调整 | 移植/近似 CDLOD，或至少按屏幕空间误差动态增减 rings | L |
| 5 | 岸线波浪只在 depth<26 m 求值（`WaterSurface.js:180-194`，`WATER_SHORE_DEEP=26`） | 所有顶点无条件 `twShoreEvaluate`（`ocean.vert:137`） | P1：深水顶点白付成本；shore 法线/泡沫外溢是白片嫌疑之一 | 加深水 early-out（`twShoreEvaluate` 内部已有 env<=0 返回，但仍在算 `beachSlope` 等） | S |
| 6 | 泡沫 coverage：`sat((simFoam + shoreFoam*0.55 + whitecaps)*foamCoverage)`，`foamSharpness` 参与（`WaterSurface.js:43,334-346`） | `foamMat=max(si.x, shoreFoam*0.7)` 直接进 coverage；`whitewater` 再 max；无 `foamSharpness`（`ocean.frag:339-344,372-380`） | P0：覆盖饱和→实心白板（见 §1） | 按参考权重 + 增加 sharpness/上限 | S |
| 7 | SurfFoam：泡沫体积（density/height/relief/selfShadow/cavity），`surfFoamLight`（`SurfFoam.js:331+`，`WaterMaterial.js:531`） | 自写近似（`ocean.frag:560-611`） | P1：白水外观“像贴纸/像白板”，缺翻滚体积感 | 按 SurfFoam.js 逐条核对 relief/selfShadow/cavity 参数 | M |
| 8 | SeaDetail：阵风（~620/230 m）、油膜（1100×70 m）、风窗（380×11 m）调制短波坡度与白浪（`SeaDetail.js:51-80`，`WaterSurface.js:245-246,287,345`） | **完全没有**：`rough=1.0`（`ocean.frag:264`），无 gust/slick/streak | P0：海面整片均匀发亮/发灰，失去参考的“猫爪暗斑+油膜亮带” | 移植 SeaDetail（256² 噪声纹理 + 3 个 offset，量小） | M |
| 9 | 太阳光 = 日照 × 阴影贴图 × 云影 × 岛屿投影（`WaterMaterial.js:236-241`） | 只有 `sunColor*sampleShadow`（`ocean.frag:392`）；`twCloudShadow` 未调用 | P1：云影下海面不暗、岛影不落在海上 | 加 `twCloudShadow(vWorld)` 与地形水平线阴影 | S |
| 10 | 太阳高光 GGX + Cox-Munk 未分辨方差 + `waterSurface.slopeScale`，且 `alpha2` 受 SeaDetail rough 调制（`WaterMaterial.js:305-312,366-374`） | 公式一致（`ocean.frag:382-389,453-461`），但无 SeaDetail→`rough` 调制、无 `amplitude/slopeScale` 面板联动 | P0：近处高光成大片实心白斑（`t012.png`） | 随 #8 一起；再按参考 `sunLight` 上限/曝光标定 | S |
| 11 | 反射 = 天空+云（`skyReflectionRadiance(R)`），并用 `sigmaUnres` 抬升采样方向（`WaterMaterial.js:333-344`） | 3-tap 圆锥 + `twSkyDome` + `twCloudReflection`（`ocean.frag:410-436`）——3-tap 是本端改进，但**云反射读错纹理**（21/22 单元冲突，`shaderlib.inc:292-293` vs `tidewater_main.cpp:561-563,1153-1154`、`post_process.inc:466-467`） | P0：水面云反射是场景拷贝的伪影；本端 g_12（reflDbg）全亮也说明反射缺“阵风/油膜/粗糙度”调制 | 云 unit 与 scene copy 分离（例如 cloud→30/31，scene copy 保持 21/22） | S |
| 12 | planar reflection 模块虽存在，但参考 App **未挂载**（`App.js:246-248` 构造 WaterMaterial 时没有传 `reflection`，水面只有 SSR），`WaterMaterial.js:358-362` 是可选分支 | 无 planar reflection | —（不是差距；确认后可从计划中删掉） | — | — |
| 13 | RefractionPass：仅水下、带 guard band，深度用 `textureLoad`（`RefractionPass.js:136+`，`WaterMaterial.js:410-448`） | 直接采样 scene copy 颜色/深度，无 guard band，depth 当 `sampler2D` 过滤（`ocean.frag:482-497`，`scene_copy.inc:47-57`） | P1：船体/桩子会把“水下像素”糊到海面（ref 专门规避）；屏幕边缘折射失效 | 移植 guard band + `texelFetch` 严格采样 | M |
| 14 | `viewPositionFromViewZ` / 深度用精确 texel（`WaterMaterial.js:12-40,658-663`） | `sceneViewZ()` 用 `textureLod` 采样 depth（`ocean.frag:139-144`） | P2：驱动差异下深度不稳定 | 改 `texelFetch` | S |
| 15 | 船体遮挡：船内水面 discard（`WaterMaterial.js:125-136,223-230`，hullMask） | 无 | P2：船身内会看到海 | 增加 hull mask（或简化：船区域内 discard） | M |
| 16 | WakeSim 接入水面：`wakeDisplacement/wakeFragment` 进顶点位移+法线+泡沫+充气（`WaterSurface.js:195,307-313`） | 独立 wake 网格（`boat.inc:1369-1440`、`boatwake.*`），不位移水面、无 aeration、非 Kelvin 谱 | P1：船尾迹“贴在海面上”，没有真实尾迹波 | 把 wake 场并入 ocean 顶点/片元（参考结构），或至少加位移与斜率 | L |
| 17 | WhaleWater：6 个解析 patch 并入水面（`WhaleWater.js`，`WaterMaterial.js:282-284`） | 独立 6 个 quad（`whale.inc:1336-1372,1169-1208`），不并入水面 | P2：鲸鱼白水是贴片 | 并入水面 `foam=max(foam,whaleW.x)` | S |
| 18 | 水下合成 / 水线分屏：`src/post/Underwater.js`，README 明确“split underwater/above-water view at the waterline” | `post.frag:442-530` 只有“整屏在水下”的介质；无分屏、无出水镜头水滴 | P1：水线视角（本作卖点）缺失 | 增加 split composite（按深度/水线切）+ 水滴 | L |
| 19 | 焦散：`Caustics.js` + `UnderwaterLighting.js`（海床/水体/光柱三处一致） | `shaderlib.inc` `twCausticCell` 近似 + `twCaustics`；`ocean.frag:637`、`terrain.frag` 各自调用 | P2：焦散形状/尺度与参考不同 | 对照 Caustics.js 参数重标定 | M |
| 20 | 白浪：谱 Jacobian 持久泡沫 + 风窗 streak（`OceanFFT.js:505-524`，`WaterSurface.js:341-346`） | 有持久泡沫与 `fresh`（`ocean.frag:299-315`），但实测 `meanJ≈1.0009`、泡沫场近 0（`TW_DEBUG_OCEAN` 日志）→ **完全看不到白浪** | P0：参考里最显眼的“白浪/风窗”在本端不存在 | 检查 spectrum 能量/choppiness/J 标定；补 SeaDetail streak | M |
| 21 | FoamTexture 4 通道（bubbles/mottle/streak）以 `smpAniso4Repeat` 采样（`FoamTexture.js`，`WaterSurface.js:350-354`） | 两通道两张图旋转叠加，无各向异性（`ocean.frag:346-361`） | P2：远距泡沫纹理糊/闪 | 加 anisotropy 4× | S |
| 22 | `ComputeMips.js` 自建 mip 链 | `generateMipmap` 每次 apply（`fft_ocean.inc:203-211`） | P2：每帧多余 mipmap 开销；与参考 mip 数据统计等价 | 可选优化 | S |
| 23 | 水下光照：`UnderwaterLighting.js` 深度衰减/光柱与水体一致 | `post.frag:454-530` 有介质与光柱；但 `ocean.frag:640-717` 与 post 的水体参数是两套 | P1：水上/水下颜色不连续 | 统一 sigA/sigS 与相位 | M |

补充：`scene_copy.inc` 的 depth 纹理是 `GL_DEPTH_COMPONENT24` + `sampler2D`（`scene_copy.inc:47-57`），参考专门用 `unfilterable-float` + `textureLoad`（`WaterMaterial.js:165-166`）；这在部分驱动上也是不稳定来源。

---

## 3. 已经忠实的部分（可以不打）

- FFT 谱：JONSWAP + TMA 浅水修正 + cos^{2s} 方向谱 + 有限水深色散 + 频域到波数的 Jacobian（`OceanFFT.js:243-292` vs `fft_ocean.inc:106-324`），逐条公式一致（含 `0.5` 幅值与 `dk²`）。
- 级联划分与切分：733/157/33.3/7.1、`(2π/size)*6` 带分、foamWeights `{0.35,0.45,0.5,0.25}`、浅水衰减 `d0=min(40,size*0.08)`/floor `{0,0.05,0.25,0.5}`（`OceanFFT.js:32,204-205`、`WaterSurface.js:53,60-61` vs `fft_ocean.inc:330`、`ocean.vert:40-57`、`ocean.frag:130-136`）。
- 泡沫生成/衰减/累积公式（`OceanFFT.js:505-524` vs `fft_ocean.inc:581-591`），参数 0.58/3.0/0.35/2.5 一致。
- 水体光学常数 `waterAbsorption=(0.42,0.075,0.035)`、`waterScattering=(0.012,0.018,0.024)`、`backscatter=0.035`、`sss=1.0`、`waterRoughness=0.035`（`Frame.js:50,52`、`WaterMaterial.js:72-77` vs `tidewater_main.cpp:505-506,1164-1168`）。
- 精确介电 Fresnel、HG 相位、GGX+Smith、Cox-Munk mss、折射光线/水体体积积分/Gordon 多次散射/crest SSS/太阳高光 400 上限：`ocean.frag:92-121,382-389,453-461,522-557` vs `WaterMaterial.js:12-40,305-312,366-374,496-527`。
- 泡沫图案两层旋转叠加 + 阈值化（`ocean.frag:346-361` vs `WaterSurface.js:348-361`）。
- 岸线波浪模型（shoaling/plunge/bore 解析截面、swash run-up、crest path、whitewater、surf medium）、碎浪 ribbon、Spray、ShoreSim 半拉格朗日、water query、caustics、水下 Snell 窗/TIR/rim/sun disc 都有对应实现（`shaderlib.inc:840-1460` 等，`breakers.inc`、`spray.inc`、`shore_sim.inc`、`water_query.inc`、`post.frag:442-530`）。
- 大气/天空与海面的共用 LUT：`twSkyDome` 与 sky.frag 同源（`shaderlib.inc:237-262`），这是参考 `skyReflectionRadiance` 的对齐做法。

---

## 4. 建议顺序（按“用户可见度 / 风险 / 工作量”）

1. **P0-0 修 A/B 可信度**：单帧固定时钟（`TW_T0` 或固定 1/60 预热），日志打印 capture simTime。之后所有结论才有意义。
2. **P0-1 白片**：`TW_WATER_DEBUG=26` + 俯视机位 + 固定 `TW_T0` 做矩阵（`TW_WHITECAPS=0`、`TW_NOSHORESIM=1`、`TW_P8_FOAM=0`），确定是 `si.x`、`shoreFoam` 还是 `whitewater`；按 §1.6 限幅、恢复参考权重、补 `foamSharpness`、深水强制无 shore 白水。
3. **P0-2 太阳高光/海面质感**：FFT 256²、补 SeaDetail、`sunLight` 加云影/岛影、按参考重标定 `slopeScale/waterRoughness`；验收用固定 T0 的高光能量统计（参考细碎、本端块状）。
4. **P0-3 两个确定性 bug**：21/22 纹理单元冲突；`waveAmp` 不生效。
5. **P1**：白浪几乎为零（J/谱能量标定）、反射缺阵风调制、RefractionPass guard band、WakeSim 并入水面、水下分屏。
6. **P2**：planar reflection、hull mask、水下光照统一、焦散/泡沫纹理 anisotropy、ComputeMips。

---

## 5. 本轮实验记录（可复现）

| 文件 | 命令要点 | 结论 |
|---|---|---|
| `tmp/audit/ocean/seq.bmp_*` | `TW_SEQ=8 TW_SEQ_EVERY=30 TW_SEQ_START=240 TW_EYE=-40,45,2.5,40,55,2` | 固定 dt 下 t=4.0..7.5 s 海面稳定青绿；泡沫场近 0；近处高光成大块白斑 |
| `tmp/audit/ocean/t012.*` | `TW_T0=12` 同机位（正常画面） | 与 g_12（reflDbg）完全不同 → 证明 g_12 是调试通道；高光块问题清晰可见 |
| `tmp/audit/ocean/m_nobrk_dbg5.*` | 俯视 `TW_EYE=0,620,150,0,480,30` + `TW_NOBRK=1` + `TW_WATER_DEBUG=5` | 白片仍在，且 foam≈1；周围海水 foam≈0 → 白片是水面泡沫/白水，不是碎浪 |
| `TW_DEBUG_OCEAN=1` 日志 | 同上 | `rmsSlope≈0.10–0.15`、`meanJ≈1.0009`、foam `max≈0.12` → 白浪模型基本不触发 |

注：本轮 3 次运行均未修改任何被跟踪文件；截图/日志只在 `tmp/audit/ocean/`。
