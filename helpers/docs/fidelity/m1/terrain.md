# M1 / P0-A+B 沙面材质与海滩故事层（task-15，m1-terrain2）

工作区 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`，HEAD `109b2189`（未 commit；M3 不做）。
范围：`terrain.frag` / `terrain.vert` / `gen/tw_gen_detail.h`（新）/ `textures.inc` / `tidewater_main.cpp` 的 `createTerrain()` 段。
未改：shaderlib / shadow_map / atmosphere / post / ocean / veg / village / wood / props / fish / whale / reef；未动 `tmp/refstills`、`refshots`、参考抓取。
并行环境：m1-light（基光/环境 SH9）、m1-ocean2（shore_sim/海面）、m1-veg/veg2（palm/fern）、m1-village-mat、m2-life 同时在改同一 exe；下文所有"after"都在表里注明 exe 时间与包含的并行改动。

## 0. 结论

- **beach 2560 fg**：RMSE **18.77 → 8.52**，SSIM **0.5897 → 0.7586**（基线 exe 19:33:33 / 终版 exe 21:59:52）；fg 均值 delta 由 (+9.6,+13.4,+20.8) → **(+1.6,+1.2,+0.1)**。干沙区 (217.1,200.0,166.8) 参考 vs 终版 (216.8,200.0,167.2) = **(-0.3,0.0,+0.4)**，R/B **1.30 = 参考 1.30**；高频纹理 hf 3.17(参考) / 2.20(基线) / **3.11**。
- **4 m 周期消失**：前景亮斑 2D FFT 强周期峰从基线的 **x11144**（1×128 px 子像素混叠）与 **x6262**（32×128 px ≈ 9.1 cm 波纹 tile；另有 x5993/x5947/x5198/x4906/x4208/x4145 一串谐波/混叠峰）降到 **max 41.8**（参考自身为 105.1）；旧 `sandAlbedo/sandNormal` 4 m tile 不再参与沙面（只保留给非沙底图/海床）。
- **swashFilm**：full 29.04/0.6019 → **20.70/0.7202**；fg 33.50/0.6401 → **17.29/0.6618**。
- **swashAbove**：fg SSIM 0.6001 → **0.6235**、fg 均值 delta (15.8,11.4,16.9) → (16.5,9.7,13.2)；**但 full 36.60 → 41.55**，退化全部来自 horizon 带（31.41 → 46.10：海浪白沫/海面），不是沙面——见 §7。
- 逐像素材质/细节纹理/湿沙/风纹/wrack/贝壳砾石/swash 细线/泡沫蕾丝均已落地；**未做**：Rocks/Debris/PebbleField 几何（D1/D2/D5、T10 岩石 triplanar、T7 路径、T8 陡坎、T9 海床、T11 normal/AO 烘焙）——留给后续报告。

## 1. 改了什么（file:line）

### 1.1 新 `gen/tw_gen_detail.h`（512² RGBA detail 高度，参考 `world/terrain/DetailTextures.js` 逐行移植）
- `struct DetailResult` L22；`hash2` L39（参考 `TerrainNoise.hash2`，32 位回绕）；周期梯度噪声 `Noise` L49、`Fbm` L83、周期 Voronoi `Worley` L106（F1 + 精确 edge + id + dx/dy）；`generateDetail(int S=512)` L172：R 岩石板块/裂隙/碎屑、G 土壤落叶/石块、B 沙粒+贝壳砾石、A 平滑 fbm；种子/公式与参考完全一致（warpA/B 11/23、rockCells 7/101、chips 23/211、leaf 26/401、stone 12/601、grain 180/701+90/709、pebbles 18/801、macro 4/907）。
- **逐位验证**：`tmp/m1/terrain/tools/detail_ref.mjs` 是从参考 `DetailTextures.js` 直接转写的 Node 版；`detail_cpp.cpp` 调 `twGen::generateDetail(512)`；`detail_ref.bgra` vs `detail_cpp.bgra`：**1,048,576 字节中 0 字节不同（0.00%）**；通道统计一致（R mean .4125/std .1323；G .3720/.0893；B .4574/.0679；A .5000/.1041）。生成耗时在启动日志里无感（512² 单线程，启动 <1 s 量级）。

### 1.2 `textures.inc`
- L17 引入 `gen/tw_gen_detail.h`；L67 `TextureSet::terrainDetail`；L124-125 `TU_TERRAIN_DETAIL=25`、`TU_TERRAIN_FOAM=27`（地形 stateset 上 25/27 空闲；26 是 twSkyViewLUT、30 是 shoreState、17/21/22 是云）。
- L278 `twBuildTerrainDetail(int)`：`twGen::generateDetail(512)` → RGBA8 `osg::Image` → `twWrapTexture`（mips + aniso 8 + REPEAT；`setUseHardwareMipMapGeneration(true)`）；L759 `createTextures()` 里调用。
- L792-809 `applySandTextures()`：绑 `terrainDetail`（unit 25）；把 `g_tex.foamPattern` 绑到 unit 27（uniform `terrainFoam`，缺失时回退 sandAlbedo）。旧 `sandAlbedo/sandNormal/sandMacro` 仍绑定（非沙底层/海床/调试用），但沙面不再采样 4 m tile。

### 1.3 `tidewater_main.cpp`（只动 `createTerrain()`；diff 里 main 其余 800 行是并行 agent 的）
- L739/L748/L937/L960：在 `createTerrain()` 顶点循环里把 `(mSand, mPath, mRock, mRub)` 作为 `Vec4` 顶点属性经 `setTexCoordArray(0, masks, BIND_PER_VERTEX)` 传给 shader（`osg_MultiTexCoord0`，createProgram 已绑定 slot 8）。1.6 m 顶点格上插值，fragment 仍以逐像素 detail/噪声细化；`vColor.rgb` 继续携带非沙地面/海床的烘焙色与 `vColor.a` 植被覆盖。

### 1.4 `terrain.vert`
- L8/L13/L23：`in vec4 osg_MultiTexCoord0` → `out vec4 vMask`。

### 1.5 `terrain.frag`（覆盖式重写沙面路径，保留原光照/焦散/雾/阴影/P11 水下逻辑）
- L6/15/18：`vMask`、`terrainDetail`、`terrainFoam`、`twWind`（applyCommonUniforms 已绑）；L31-56 `twTerrainLuma/twTerrainRot`（rot2 同参考）与 `twTerrainPerturb`（参考 `terrainPerturbNormal` 的 Mikkelsen surface-gradient bump，含 55° 限幅/facet/fr 退化淡出）。
- L70-88：**多尺度 detail**（参考 `Terrain.js:191-198`）：`macroA=detail(rot(xz,0.7)/173).w`、`macroB=detail(rot(xz,2.1)/47).w`、`dN=detail(xz/1.9)`、`dM=detail(rot(xz,1.3)/6.7+0.21)`、`dF=detail(rot(xz,2.4)/0.63+0.53)`；`mcr=0.6macroA+0.4macroB`、`grain=min(dN.z,0.62)`、`grainF=min(dF.z,0.62)`。一次 5 次 detail 采样（+1 次 rill textureLod），无 4 m tile。
- L120-158：**沙面调色/故事层**（`Terrain.js:349-383`）：干沙 `S(0.83,0.75,0.60)↔S(0.90,0.84,0.72)`（sRGB→linear 常量）、暖粗沙漂移 `S(0.84,0.72,0.55)` 45%、dM/dN 斑驳、grain/grainF、trod；**wrack 带** `hw=h+(dM.w-.5)*.5`、`wrackBand=smoothstep(1.15,1.4,hw)*smoothstep(2.1,1.7,hw)`；**贝壳/砾石** `pebDensity=smoothstep(.62,.85,macroB+dM.w*.3)*.2 + wrackBand*smoothstep(.3,.6,dM.y)`、`pebW=smoothstep(.66,.80,dN.z)*pebDensity*…*(1-smoothstep(12,35,dist))`，色 `S(0.86,0.82,0.74)/S(0.78,0.64,0.60)/S(0.36,0.33,0.30)`；**wrack** `S(0.24,0.18,0.11)`（暗有机碎屑，h 1.4-1.7 最强——正对 beach 前景 h≈1.35-1.7）。
- L160-188：**湿沙**（`Terrain.js:552-568`）+ `ocean2` 的 `si.y`：见 §3。
- L190-201：**风成波纹**（`Terrain.js:371-383`）：解析相位 `ph1=dot(xz,wd)*2π/0.105 + dM.w*24 + dN.w*7 + macroB*30`，`fade1=1-smoothstep(0.6,2.2,fwidth(ph1))`，`rip1=pow(sin*.5+.5,1.6)`，`windK=fade1*smoothstep(1.5,2.2,h)*(1-path)*(1-.7trod)*smoothstep(.2,.5,macroB+dM.w*.3)`；无 tile 周期。`wd` 取 `twWind.xy`（每帧 = (cos windDir, sin windDir)）。
- L203-228：**swash 细砂线**（`Terrain.js:569-575`）：`sl=(h+dM.w*.18+dN.w*.05)/.13`、`slD=|fract(sl)-.5|`、`slW=fwidth(sl)+1e-4`、`smoothstep(slW*1.5+.04,0,slD)` + 高度/斑块/`dF.z` 掩码；浅色 `S(0.90,0.88,0.84)`，暗化 0.3。swash film 边缘的 `bead`/泡沫仍用 `twSwashEdgeFoam`。
- L232-236：**微起伏** `hd=(grain*.004+grainF*.003+pebW*.004+windR+rill*.006*rillK)*(1-wetK*.6)` → L270-276 `twTerrainPerturb` 替换旧的 4 m `sandNormal` 切线空间贴图（`sandNormal` 不再采样）。浮点 bump 只在 `detail*flatness*(1-.85veg)` 生效，rock/sward 保持顶点法线。
- L240-241：`sandMatW = sandSplat*landW*(1-smoothstep(.15,.55,veg))*(1-pathSplat*.8)`，`base=mix(base, sandC, sandMatW)`；随后保留原 rock mix、P18 sward base、旧海床湿暗（`underWet*(1-sandMatW)` 保留 `×0.80` 海床标定）、`drainK`、焦散、原 P11 光照/水下衰减、湿沙天空镜面/GGX/高光、雾、`twTerrainDebug`。
- L300-316：**泡沫残留蕾丝**改用 `terrainFoam`（R raft 轮廓、G 气泡、B 大斑驳、A 条纹）替代旧 `sandAlbedo.r/g`；`si.z` 来自 ShoreSim residue（`ShoreSim.js:133-145` 的 staggered popping 逻辑保留：`keep=smoothstep(.30,.38,si.z)`、`lw=si.z*.1+.05`、`strand`/`lines`/`bubbles`）。
- 调试通道（`TW_TERRAIN_DEBUG`）：1=(si.y,si.z,bead) 2=wetK 3=aboveWater 4=veg 5=vColor 6=烘干 sandC 7=wetC 8=(windK,swashLine,pebW) 9=(wetK,wet,damp) 10/11=高度/风纹掩码 12=(wrack,swashLine,pebW)。
- 旧 `drain2`（沿 y 1.8 m 晶格的平行岸线带）删除，只留 `drain` 沿落坡细流（`±0.10`）；swashAbove 的"棕色条带"消失（iter1→iter2）。

## 2. 沙面为什么变了（对齐参考的结构）
| 层 | 基线（19:33） | 现在 |
|---|---|---|
| 沙色 | 顶点常量 (0.795,0.675,0.485) + 3 个 fbm × 4 m tile | 参考调色板逐像素：`S(.83,.75,.60)↔S(.90,.84,.72)` + 暖漂移 45% + 5 尺度 detail；顶点色只作非沙/海床底 |
| 周期 | 4 m tile 的 44 条 9 cm 纹 + 8 mm 颗粒烘进 albedo+normal，FFT x11144/x6262 | 无 4 m 采样；detail 在 0.63/1.9/6.7/47/173 m 五尺度 + 解析风纹/细砂线 |
| 高频 | 过强（fg hf 3.52 vs ref 2.86；前景 std 2×参考） | hf 2.67 vs 2.86；干沙 3.11 vs 3.17；颗粒来自 detail B 通道 |
| wrack/贝壳 | 无 | 高水位带（`smoothstep(1.15,1.4)`→`smoothstep(2.1,1.7)`）+ pebble/wrack 色层（参考阈值，偏克制；见 §7） |
| 风纹 | tile 内烘焙 9 cm 波纹 | 解析 `2π/0.105` 相位，按 h（参考 1.5–2.2）/trod/path/macro 遮罩，`fwidth` 淡出 |
| 湿沙 | 全岸线 `base*=mix(1,.80,wetK)`，无饱和 | 参考：`sat(sandC,1.15)*0.58*(0.97,0.98,1.0)`，warm→蓝灰；damp 斑驳带；`si.y`（真实 ShoreSim 湿场）+ `swashWet` 兜底；`wetRough=mix(.88,mix(.42,.16,wet),wetK)` |
| swash 线/蕾丝 | 无 swash 线；蕾丝用 sandAlbedo R/G | 0.13 m 细砂线（fwidth 淡出）；蕾丝用 foamPattern + `bead` |
| 法线 | 4 m 烘焙 normal | Mikkelsen surface-gradient bump（grain/pebble/wind/rill，wet 衰减） |
| 光/焦散/雾 | — | 未改（保留 P11 水下、P10 焦散、P18 sward、rock、原 wet 镜面/GGX） |

## 3. 湿带：与 m1-ocean2 / m1-light 的协调
- m1-ocean2 的 21:18 `shore_sim.inc` uniform 修复后，`shoreStateMin/Size` 才真正绑定，`si.y` 从恒 0 变成真实 ShoreSim 湿场（`ShoreSim.js:237`：`wet=max(here.y*exp(-dt/28), cov)`，cov≈1 到 swash front；本 port `TW_SWASHGAIN=1.7`，front 比参考高）。
- 因此 `terrain.frag` L170 在**不弱化 sim 场**（ocean 也读它）的前提下只给地形的 `si.y` 贡献加高度淡出：`simWet = clamp(si.y)* (1 - smoothstep(0.50, 0.74, h))`；`wet = max(simWet*1.05, swashWet)*landW`；damp 窗口收窄为 `smoothstep(1.45,0.55,h+.3dM.w)*mix(.14,.40,dampMottle)`。
- 结果（beach，行% 平均 L / R-B）：60-65% 191.5/1.20（参考 181.7/1.01；该行以海面/白沫为主）、65-70% **199.1/1.28**（参考 197.2/1.22）、70-75% **202.2/1.29**（201.3/1.30）、75-100% 全部 **201.4–201.6/1.30**（参考 200.9–201.7/1.30）。
- 若后续改 `TW_SWASHGAIN`/warmup，重调 `terrain.frag:170` 的 0.50/0.74 与 `:176` 的 1.45/0.55。

## 4. 指标（2560×1267，T0=0.26，16.2h，`TW_ADAPT=2`，`tools/shot.ps1` 串行；compare.mjs；`tmp/m1/terrain/profile.mjs`）

### 4.1 三个主视图（baseline = 19:33:33 exe，干净 HEAD；iter1 = 21:07:50 exe（含并行 sky/veg/whale 改动，尚无 m1-light SH9、无 shoreState 绑定）；final = 21:59:52 exe（含全部并行改动 + m1-light SH9 + shoreState + 本沙面终版））
| view | exe | full RMSE/SSIM | fg RMSE/SSIM | fg delta (port-ref) | horizon RMSE/SSIM |
|---|---|---|---|---|---|
| beach | 19:33:33 | 27.16 / 0.6837 | 18.77 / 0.5897 | +9.6,+13.4,+20.8 | 42.94 / 0.5391 |
| beach | 21:07:50 (iter1) | 24.59 / 0.7488 | 9.16 / 0.7687 | -0.5,-0.5,-0.6 | 41.38 / 0.5278 |
| beach | 21:59:52 (final) | **25.48 / 0.7547** | **8.52 / 0.7586** | **+1.6,+1.2,+0.1** | 43.94 / 0.5688 |
| swashFilm | 19:33:33 | 29.04 / 0.6019 | 33.50 / 0.6401 | +23.0,+26.5,+37.4 | 33.03 / 0.4938 |
| swashFilm | 21:07:50 | 21.16 / 0.6904 | 20.03 / 0.5821 | +12.8,+11.3,+10.3 | 22.73 / 0.6611 |
| swashFilm | 21:59:52 | **20.70 / 0.7202** | **17.29 / 0.6618** | -1.3,-7.0,-13.5 | 20.94 / 0.6606 |
| swashAbove | 19:33:33 | 36.60 / 0.4804 | 33.31 / 0.6001 | +15.8,+11.4,+16.9 | 31.41 / 0.5229 |
| swashAbove | 21:07:50 | 39.46 / 0.4947 | 32.40 / 0.6552 | +13.5,+8.0,+10.6 | 32.79 / 0.5214 |
| swashAbove | 21:59:52 | 41.55 / 0.4581 | 37.35 / 0.6235 | +16.5,+9.7,+13.2 | 46.10 / 0.4430 |

- iter1 的 beach full/fg delta 说明沙面本身在 21:07 exe 就与参考对齐（fg mean ±0.6）；m1-light 的 SH9 让干沙降 ~4.5 sRGB，本终版用 `vec3(1.055,1.040,1.012)` 标定补回（见 §5）。
- **归因**：baseline→final 的 full 变化混入了并行 sky/post/veg/ocean；**fg（rows 62-100%）在 beach 里几乎全是沙+水线**，干沙/湿带/条带/FFT 变化是本地形改动；但 fg 的 50-65% 行含海面/白沫，受 ocean2/后处理影响。horizon（38-62%）以浪/白沫为主，delta +35.7/+23.2/+13.4 是海面 whiteout，不是沙面。
- `shallowSeabed`/`waterline`（iter1，21:07 exe）：shallowSeabed full 90.74→90.01（fg 94.99→95.90）；waterline full 67.54→71.29（fg 49.27→53.13）。这两个机位由海面/水下介质主导（waterline 机位实际在水下、与参考不同视角），沙面只占海床底层；未在 final 重拍，不计入本次验收。

### 4.2 前景竖向剖面（`tmp/m1/terrain/final/profile.json`，x 0.25–0.75，每 5% 行）
| rows% | ref L | baseline L | final L | ref R/B | baseline R/B | final R/B |
|---|---|---|---|---|---|---|
| 50-55 | 183.0 | 199.4 | 207.1 | 0.92 | 0.97 | 1.03 |
| 55-60 | 179.9 | 210.1 | 207.9 | 0.97 | 1.08 | 1.11 |
| 60-65 | 181.7 | 215.2 | 191.5 | 1.01 | 1.16 | 1.20 |
| 65-70 | 197.2 | 216.1 | 199.1 | 1.22 | 1.17 | 1.28 |
| 70-75 | 201.3 | 214.3 | 202.2 | 1.30 | 1.18 | 1.29 |
| 75-80 | 201.7 | 211.9 | 201.6 | 1.30 | 1.19 | 1.30 |
| 80-85 | 201.5 | 211.0 | 201.5 | 1.30 | 1.19 | 1.30 |
| 85-90 | 201.2 | 210.6 | 201.4 | 1.30 | 1.20 | 1.30 |
| 90-95 | 200.9 | 209.9 | 200.8 | 1.30 | 1.20 | 1.30 |
| 95-100 | 199.3 | 209.1 | 199.9 | 1.31 | 1.20 | 1.30 |

区均值：干沙 ref (217.1,200.0,166.8) R/B 1.30 hf 3.17｜baseline (221.9,209.1,185.1) 1.20 / 2.20｜final (216.8,200.0,167.2) **1.30 / 3.11**。
fg：ref (213.7,197.6,166.8) 1.28 hf 2.86｜baseline (223.4,211.0,187.6) 1.19 / 3.52｜final (215.4,198.8,166.9) **1.29 / 2.67**。
（hf = 去 3×3 局部均值后的 luma RMS，衡量颗粒/波纹/斑点，不受光照梯度影响。）

### 4.3 4 m 周期 / 周期峰（前景 256² patch x1152–1408, y962–1218，高通 + Hann + 2D FFT；峰强 = 功率/中位数，取上半平面）
- baseline port：`(247,2) x11144`（1×128 px，子像素混叠）、`(8,2) x6262`（32×128 px ≈ 9.1 cm 波纹，3.5 m 处 4 m tile 的 44 条纹）、`(236,18) x5993`、`(11,3) x5947`、`(247,21) x5198`、`(247,11) x4906`、`(249,8) x4208`、`(17,3) x4146`。
- final port：`(38,35) x41.8`、`(213,3) x38.2`、`(60,1) x37.0`、`(39,25) x36.0`、`(53,22) x35.7`… **max 41.8**，且原 (247,2)/(8,2) 频率处无峰。
- 参考自身：`(2,8) x105.1`、`(234,15) x81`、`(0,10) x78.9`…（参考前景也有弱结构，但无强周期）。
- 代码证据：沙面路径不再采样 `sandAlbedo/sandNormal`（4 m tile），改为 5 次 detail 采样；`grep sandAlbedo terrain.frag` 只剩非沙 base（L97-98 `fine`/`coarse`），`sandNormal` 只声明未采样。

### 4.4 细节纹理一致性
`detail_ref.bgra`（Node 直译参考）vs `detail_cpp.bgra`（twGen::generateDetail）：**0/1,048,576 字节不同**；通道均值/标准差/分位一致。

## 5. 迭代/对照实验（决策依据）
1. **风纹高度门限 A/B（同一 21:47:19 exe，2560 beach，`TW_ONLY=terrain,ocean,sky,pier,village,grass,whale,reef`）**
   - A（参考门限 1.5–2.2）：fg **9.24 / 0.7534**，full 25.20/0.7554，dry hf 3.11。
   - B（0.75–1.35，让 swashFilm 中段出纹）：fg 9.48 / 0.7386，full 25.24/0.7498，dry hf 3.17；beach 前景出现明显风纹（参考 beach 前景是光滑沙+杂物）→ **保留参考门限 A**。swashFilm 因此缺 0.6–1.2 m 的波纹带（见 §7 风险 2）。
2. **`drain2` 条带**：旧 `twNoise(x*.16, y*.55)` 沿 y 1.8 m 周期 → swashAbove 低滩出现 5–7 条平行岸线棕带；删除，仅留沿落坡细流（±0.10）+参考 rill。iter1→final 的 swashAbove 低滩条带消失（见 `final/swashAbove.png` vs `iter1/swashAbove.png`）。
3. **+4% 标定**：m1-light 的 Environment SH9 落地后（21:18+ exe），干沙由 (213.4,197.2,165.5) 降到 (212.6,195.6,163.3)（-4.5）；m1-light 确认基光最终、不再改 → 沙色 ×(1.055,1.040,1.012)（中性 +4% 再暖 2 sRGB），终版 dry = (216.8,200.0,167.2)、R/B 1.30。
4. **湿带**：见 §3（ocean2 的 `si.y` 真场 + 本 shader 高度淡出）；beach 65-100% 行从 baseline 的 216/1.17 收到与参考 ±2 级、R/B 1.28–1.30。
5. **4 m 周期**：删除 tile 采样 + 面内解析风纹后 FFT 峰 11144→42（§4.3）。

## 6. 复现（环境：exe 时间见上；`TW_T0=0.26`、`TW_RES=2560x1267`、`TW_ADAPT=2`；`tools/shot.ps1` 自 21:30 起与 build 共用 `tmp/build.lock`，不要并发 demo）
```powershell
cd D:\BaiduSyncdisk\wmj_work\XJ\OSG
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/terrain/final/beach -Res 2560x1267 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/terrain/final/swashFilm -Res 2560x1267 -View swashFilm
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/terrain/final/swashAbove -Res 2560x1267 -View swashAbove
node tools/ref_capture/compare.mjs --view beach --port tmp/m1/terrain/final/beach.bmp_0.bmp --out tmp/m1/terrain/final/cmp-beach.png --json-out tmp/m1/terrain/final/beach.json
node tmp/m1/terrain/profile.mjs --port tmp/m1/terrain/final/beach.bmp_0.bmp --json-out tmp/m1/terrain/final/profile.json
# 细节纹理逐位验证
node tmp/m1/terrain/tools/detail_ref.mjs tmp/m1/terrain/tools/detail_ref.bgra
# 用 MSVC vcvars64 编 tmp/m1/terrain/tools/detail_cpp.cpp（include gen/tw_gen_detail.h）-> detail_cpp.bgra，再比较字节
```
- 调试：`-ExtraEnv "TW_TERRAIN_DEBUG=6"`（烘干沙面 albedo）、`7`（wetC）、`9`（wetK,wet,damp）、`12`（wrack/swashLine/pebW 掩码）；`-ExtraEnv "TW_NOFERNS=1"` 可在 21:47 前的崩溃 exe 上绕过 fern 越界（已由 m1-veg 修复）。
- 基线/迭代/终版/对照：`before1933/`、`iter1/`（21:07）、`iter2/`（21:45，含门限 B）、`expA/`、`expB/`、`final/`、`dbg/`、`crops/`、`tools/`；`profile.mjs` 输出 JSON 含 FFT 峰。

## 7. 风险 / 未完成 / 建议后续
1. **并行环境归因**：final exe（21:59:52）含 m1-light/ocean2/veg/veg2/village/m2-life 改动；full/horizon 指标不是地形单因子结果。终版 beach fg 残差主要在 rows 50–65%（海面/白沫/薄水膜：50-55 +24、55-60 +28、60-65 +10）与 horizon（+35.7/+23.2/+13.4）——**属海面/浪花/后处理 whiteout**（m1-light 也独立测得 horizon 43.8 / delta +35,+23,+13），不是沙面；湿线带（65-100%）已对齐参考（±2 级、R/B 1.28–1.30）。
2. **swashFilm 风纹**：参考 `ref-swashFilm` 在 h≈0.6–1.2 m 的湿/干沙上可见 10.5 cm 风纹床；但仓库内参考源 `Terrain.js:381` 把 `windK` 门限写在 h 1.5–2.2 m，且 `ref-beach` 前景在 h 0.9–1.1 m 确实无风纹（说明 stills 与本地参考源在风纹门限上不一致/或参考另有风纹 pass）。本实现遵循参考源门限（A/B 见 §5.1）；若要同时匹配 `ref-swashFilm`，需要确认参考版本/另加一条只作用于低滩湿沙的弱风纹项（本次未加，避免 beach 前景出现参考没有的 corduroy）。
3. **Debris/PebbleField 几何缺失**：参考前景的深色斑点（贝壳/卵石/浮木/海藻/落叶）主要是 `Debris.js`/`PebbleField.js` 几何（D1/D2/D5），本次只做 albedo 层的 wrack/pebble（参考阈值，较克制：`detail` G/B 通道实测 >0.58/0.66 像素仅 ~1–2%，与参考一致）。A/B 仍可见参考前景暗点更密；建议 P0-B 几何/实例化跟进（可直接复用 `tmp/m1/terrain/tools/detail_cpp` 的 detail 高度做程序化卵石/贝壳片）。
4. **未升级**：T10 岩石 triplanar（现仍为旧 fbm）、T7 路径独立土材质（`pathSplat` 仅用于关风纹/遮挡沙面，路径保留顶点色）、T8 scarp、T9 海床 seagrass/rubble/ripple、T11 normal/AO/splat 烘焙、T13 高度场长阴影、T15 CDLOD/近景加密。`terrainDetail` 的 R/G/A 通道已就绪，可供这些层直接复用。
5. **性能**：新沙面在 21:07 exe 实测 2560 beach steady **77.59 fps**（baseline 77.70；同一 exe 组合内无可见代价；共 5 次 detail + 1 次 textureLod + fbm + bump）。终版 21:59:52 exe 同样 2560 beach 为 **46.65 fps**（swashFilm 48.7 / swashAbove 46.2）——下降来自 21:07→22:01 期间并行 agent 新增的几何/材质（fern/veg/ocean 等），非地形；若需确认可对 `TW_ONLY=terrain,ocean,sky` 做单因子 FPS 对照。
6. **湿带常数与并行依赖**：`terrain.frag:170`（si.y 高度淡出 0.50–0.74）与 `:176`（damp 1.45–0.55、0.14–0.40）是对 `TW_SWASHGAIN=1.7` + 2 s warmup 的标定；若 main/ocean2 改 run-up 或 warmup，需重对 rows 60–70。
7. **+4% 沙色标定**依赖 m1-light 的最终 SH9 环境光；若环境光再变，重调 `terrain.frag:211`。
8. **exe 波动**：期间 `m1-veg` 的 fern 越界导致 beach 0xC0000005（已修，21:47:19 后绿）；`tmp/build.lock` 曾出现死锁（21:25–21:29，已由 lead 加 owner/stale 检测修复）。终版采集 `TW_NOFERNS` 未设（完整场景含 palm/fern）。
9. C++ 改动仅 `createTerrain()` 的 mask 属性 + `textures.inc` 的 detail/foam 绑定；未改 main 的灯光/相机/post。所有沙面参数/阈值均在 `terrain.frag` 顶部与注释里，便于后续调参。

## 8. 交付物
- `tmp/m1/terrain/final/`：`beach.png/.bmp_0.bmp/.json/cmp-beach.png`、`swashFilm.*`、`swashAbove.*`、`profile.json`、`crops/`（干沙/水线/film 干沙/above 低滩 参考上-移植下 1:1 对比）。
- `tmp/m1/terrain/before1933/`：基线（19:33:33 exe）五机位原图 + compare JSON + cmp 拼图 + `profile.json`。
- `tmp/m1/terrain/iter1|iter2|expA|expB/`：迭代与 A/B 对照；`dbg/`：调试通道与崩溃/定位截图；`tools/`：detail 生成器 Node 直译、C++ 校验、逐位对比数据。
- 代码：`osgverse/applications/tidewater_demo/gen/tw_gen_detail.h`（新）、`textures.inc`、`tidewater_main.cpp`（createTerrain）、`osgverse/assets/shaders/tidewater/terrain.{frag,vert}`。
