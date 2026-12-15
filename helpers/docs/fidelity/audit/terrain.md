# Tidewater → osgVerse 保真度审计：地形 / 沙滩表面 / 地形材质 / 岩石与海滩杂物

审计时间：2026-12-14 · 只读审计（未改源码、未重编、未提交）· 工作区 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`
审计范围：参考 `reference/src/world/Terrain.js`、`TerrainData.js`、`TerrainGPU.js`、`world/terrain/*`、
`world/Rocks.js`、`world/Debris.js`、`world/debris/*`、`world/ShoreField.js` 的材质接口、`App.js` 的相关接线；
移植 `osgverse/applications/tidewater_demo/{terrain_data,textures,shore_sim,tidewater_main}.inc|cpp`、
`props*.inc`、`osgverse/assets/shaders/tidewater/terrain.*`、`shaderlib.inc`。

---

## 0. 一句话结论

**“沙面平 / 单色”不是平均色调问题**：在同一机位（参考 `DebugViews.js:6` 的 `beach`）实测，干沙平均色
参考 `(216,199,166)` vs 移植 `(212,197,169)`（每通道差 1–3 个 8bit 级），亮度基本一致。真正的差距是：

1. **材质从“逐像素分层”退化成“1.6 m 顶点色 + 4 m 平铺贴图”**——沙色漂移、wrack 带、贝壳/砾石、风纹、
   swash 线、湿/干斑驳、岩石 triplanar、海床 seagrass/rubble 这些**逐像素层全部缺失**（参考 `Terrain.js`
   的 surface 约 460 行 WGSL、~17 次 detail 采样；移植 `terrain.frag` 只有 253 行，做颜色 + 湿 + 焦散）。
2. **参考里占海滩画面近半的“内容”不存在**：`Debris.js` 的高水位 wrack 线、PebbleField 卵石/贝壳/碎珊瑚、
   照片扫描漂木与海螺、两条搁浅小艇 + 沉船残骸，以及 `Rocks.js` 的岸滩漂石/海蚀柱碎石/山坡露头，移植里
   **没有任何对应代码**（只有 `props_scene.inc` 里 4 条 Village.js 划艇 + 2 根手摆漂木）。
3. **岩石材质只剩一层 fbm 深灰**：参考是 3 尺度 triplanar + 层理/地衣/苔藓/浪溅带/藤壶/藻类/珊瑚藻 + 凹凸，
   移植 `terrain.frag:70-73` 只有 `vec3(0.165,0.156,0.148) * fbm` 再按坡度和 mask 混合。

建议先做 **逐像素沙面材质（P0）**，再做 **海滩杂物 + 卵石场（P0）**，然后才是岩石、海床、山体阴影、CDLOD。
（详见第 7 节。）

---

## 1. 方法与证据

### 1.1 代码对照

参考侧逐文件通读（行号均为 `reference/` 下原文件）：`Terrain.js`(568 行)、`TerrainShading.js`(296)、
`DetailTextures.js`(232)、`TerrainBake.js`(155)、`TerrainData.js`(741)、`TerrainGPU.js`(258)、
`Rocks.js`(474)、`RockGeometry.js`(189)、`Debris.js`(252)、`debris/DebrisPlacement.js`(1369)、
`DebrisShapes.js`(951)、`PebbleField.js`(421)、`ScannedDebris.js`(313)、`NatureMaterial.js`(239)、
`ocean/UnderwaterLighting.js`、`ocean/Caustics.js`、`App.js:156-201`、`core/DebugViews.js`。
移植侧通读：`terrain.frag/.vert`、`terrain_data.inc`、`textures.inc`(sand 段)、`shore_sim.inc`、
`tidewater_main.cpp:createTerrain()`、`props_scene.inc:twBeach`、`shaderlib.inc` 的 caustics / shadow / shore 段，
并用 grep 确认 **无 Rocks/Debris/Pebble 代码**（详见 4 节）。

### 1.2 截图 A/B（本次新跑 3 个机位）

| 文件 | 机位（环境变量） | 用途 |
|---|---|---|
| `tmp/audit/terrain/beach_refview.png` | `TW_EYE="-15,-58,3,-15,41.7,-5" TW_TOD=16.2`（`DebugViews.js:6` 的 `beach` 机位，经 `(-x,z,y)` 映射） | 与 `tmp/refstills/ref-beach.png` 同机位 A/B |
| `tmp/audit/terrain/beach_golden.png` | `TW_CAM="90,-6,2.1" TW_TOD=17.4` | 低太阳侧视沙滩（看波纹/杂物/颜色） |
| `tmp/audit/terrain/beach_east.png` | `TW_EYE="-115,-66,2.75,-60,-60,2.2" TW_TOD=17.4` | 东段沙滩（参考有 2 条 skiff/沉船/划艇处） |
| `tmp/audit/terrain/AB_sand_crop.png` | 上面第 1 对同世界区域的上下拼图 | 沙面细节 A/B |

参考静帧（已有、由运行中的参考页面抓取，2560×1267）：`tmp/refstills/ref-beach.png`、
`ref-swashAbove.png`、`ref-waterline.png`、`ref-shallowSeabed.png`、`ref-aerial.png` 等。

### 1.3 同机位实测（`ref-beach` vs `beach_refview`）

| 区域 | 参考 | 移植 | 判读 |
|---|---|---|---|
| 干沙前景（下半幅右中） | mean `(216.4,199.2,165.9)`，R/B=1.31，std `(4.6,5.3,6.3)` | `(211.8,196.7,169.1)`，R/B=1.25，std `(10.5,11.2,11.8)` | 亮度/色相接近；**移植高频方差约 2 倍**（4 m 平铺纹样），且略偏灰（R/B −0.06） |
| 竖向剖面（画面 60%→100% 每 5%） | L 191→203→199，R/B 1.10→1.30 | L 205→200→196，R/B 1.21→1.26 | 参考顶部有 1.10 R/B 的**蓝灰湿膜带**；移植该带缺失/被亮沙替代 |
| 水线带（画面 60–65%） | `(179.9,185.6,185.6)`，R/B=0.97 | `(201.9,199.9,190.2)`，R/B=1.06 | 参考是“半透明水膜 + 蕾丝泡沫边”，移植是更亮更暖的硬水线 |

> 注：`ref-beach.png` 由参考页面抓取，帧/浪相位与移植第 120 帧不同，因此**湿膜/水线相位只能作方向性证据**；
> 平均色、频域/结构、内容缺失是可靠的。R/B 差值里还含参考/移植的默认时钟差异（文档截图是 17.x 黄昏），
> 所以本审计**不把“整体偏暗/偏亮”列为主要问题**，只列结构性差异。

### 1.4 参考本地素材（重要：已具备）

本审计时 `reference/public/` 已存在：`models/` 45 MB（其中 `models/debris/` **8.4 MB = 4 个 GLB +
12 张 albedo/normal/arm JPG + CREDITS.md**，CC0 Poly Haven）、`audio/` 5.15 MB、`clouds/` 0.87 MB 等。
因此 Debris.js 的“照片扫描漂木/海螺”**不需要再抓上游**，直接可用；
其余海滩杂物/卵石/岩石/海蚀柱都是程序化的，无需外部资产。

---

## 2. 差距总表

标记：**影响** P0 决定性（用户一眼可见/直接造成“沙面假”）｜P1 明显｜P2 次要/远景。
**工作量** S ≈ ≤0.5 人日，M ≈ 1–3 人日，L ≈ 3–5+ 人日（单人，含对参考静帧的验证）。

### 2.1 地形 / 沙面材质

| ID | 参考（file:line） | 移植（file:line） | 影响 | 修复方案 | 工作量 | 验证 |
|---|---|---|---|---|---|---|
| T1 | `Terrain.js:169-626` 整个 surface 逐像素执行，`terrainSplat`/`terrainNormalRock` 为 1 m 贴图 + 多尺度噪声 | `tidewater_main.cpp:665-867` 全部烘焙进顶点色；`terrain.frag:17-65` 只做乘法；mask 只在顶点采样 `tidewater_main.cpp:717-722` | **P0** | 把分类/分层移回 fragment：把 7 张 mask（`terrain_data.inc:31-32` 已有）上传为纹理，按参考 `Terrain.js` 结构在 GLSL 里重建；顶点色只作 fallback | L | 同机位 A/B；`TW_TERRAINDEBUG=4` 看 raw albedo；过渡带宽度/锯齿 |
| T2 | `Terrain.js:349-357`：pale coral sand `S(0.83,0.75,0.60)…S(0.90,0.84,0.72)`、暖色粗沙漂移 `S(0.84,0.72,0.55)` 45%、grain/grainF、trod −7% | 干沙只有单常数 `(0.795,0.675,0.485)`（=参考亮端）`tidewater_main.cpp:697`；`terrain.frag:52-65` 仅宏观/小块 fbm；沙贴图均值≈1 的弱调制 `textures.inc:226-237` | **P0** | 在 fragment 用 3 个 fbm 通道重建调色板 + 暖漂移 + grain，颜色常量按 sRGB→linear 抄参考 | S（并入 T1） | A/B 的 mean/R-B；沙面色块的直方图 |
| T3 | `Terrain.js:358-367` 高水位带 `hw=1.15…2.1 m`：贝壳砂砾 `pebCol`、wrack（干海藻）混到 `S(0.24,0.18,0.11)` 80%、`pebW` 在 12–35 m 距离内 | **完全缺失** | **P0** | 在 fragment 加 wrack 带 + 贝壳/砾石色层；配合 D1/D2 的几何杂物 | S（着色）/ M（几何，见 D1） | A/B 上滩暗带与颗粒；`ref-swashAbove` 的 wrack 线 |
| T4 | `Terrain.js:371-383` 风成波纹：波长 0.105 m，相位含 3 个噪声、`fwidth` 淡出、只在高程 1.5–2.2 m、避开 path/trod；`592-608` 用解析高度场做 surface-gradient bump | `textures.inc:171-241`：512²/4 m tile 内 44 条 9 cm 纹 + 烘焙 normal；`terrain.frag:91-97` 全沙滩无遮罩地贴；无波纹 albedo | **P0** | 去掉/弱化 tile 内烘焙波纹，改为参考的解析相位波纹 + 高程/踩踏遮罩 + `fwidth` 淡化；tile 只保留 grain | M | 前景裁剪 A/B；FFT/自相关检查 4 m 周期峰消失 |
| T5 | `Terrain.js:552-568`：wetness 来自 ShoreSim（`App.js:190-201`），`wetDarken=0.58`（`Terrain.js:64`）、`terrainSaturation(...,1.15)`、damp 斑驳 0.22–0.5、backwash rill | `terrain.frag:99-142`：自算 `aboveWater` 带，`base*=mix(1,0.80,wetK)`、无饱和度提升、damp 均匀、且 wetK 作用于海床（参考 landW 内才湿） | **P1** | 直接用 `si.y`（ShoreSim wetness）+ 参考 0.58/1.15；damp 用 dM/dN/macro 斑驳；限制在陆地 | S | 水线带均值/R-B（当前 `(202,200,190)` vs 参考 `(180,186,186)`） |
| T6 | `Terrain.js:569-579` swash 细砂线（0.13 m 间隔、fwidth 稀释）+ foam residue 蕾丝（用 detail 纹理 x 通道，`ShoreSim.js:133-145` 的泡沫图案） | `terrain.frag:146-163`：没有 swash 线；residue 用 `sandAlbedo` 的 R/G 当蕾丝，`si.z` 未过泡沫纹理 | **P1** | 补 swash 细线；residue 用已有的 `g_tex.foamPattern`（`textures.inc:481/514`）并按 `ShoreSim.sandFoam` 做 staggered popping/近远淡化 | S–M | 水线特写 A/B；`ref-waterline` |
| T7 | `Terrain.js:340-341,497-503` 路径：深色土 `S(0.38,0.31,0.23)…`、林中偏红、碎石 `S(0.56,0.53,0.48)`、草侵入 | `tidewater_main.cpp:742`：path 只是 `wetSand*1.05*0.55`（略亮的湿沙） | **P1** | 路径独立材质（土色 + 车辙 + 草侵入），按 mask 与噪声混合 | S–M | 村口/海滩路口 A/B |
| T8 | `Terrain.js:512-550` 侵蚀陡坎 scarp：层理、根系、渗水、坡脚坍落；数据在 `TerrainData._scarp` | `terrain_data.inc:31-32` 有 `MASK_SCARP`，但全工程 grep 后**只被定义、从未使用** | **P2** | 按参考重建 scarp 材质（可先只做颜色/层理） | S–M | 后滩陡坎特写 |
| T9 | `Terrain.js:219-268,385-421` 海床：0.75 m 大波痕场、0.16 m 小波痕、seagrass 草叶条纹/边缘 clumps、rubble 珊瑚、礁坪 | `tidewater_main.cpp:745-766` 只按 mask 调一个 bed 色；`terrain.frag:165-186` 只有 caustics + 水下衰减，且 `terrain.frag:31` 水下把 detail 再压 `exp(-dist*0.075)` | **P1** | 海床按参考做 ripple 场 + seagrass/rubble 分层；保留现有 caustics/衰减 | M | `ref-shallowSeabed` / `under` 机位 A/B |
| T10 | `TerrainShading.js:152-234` 岩石：27/6.1/1.3 m 三尺度 triplanar、层理、节理、雨痕、地衣、苔藓、浪溅带、藤壶/藻/珊瑚藻、湿/粗糙度、bump | `terrain.frag:70-73`：`rock = vec3(0.165,0.156,0.148) * (0.62+0.52*fbm) * (0.80+0.40*fbm)`，再按 `slope` 混 | **P0/P1** | 实现 `terrainRockSurface()`（triplanar + 3 尺度 + 分区），至少先做 triplanar + bump + 湿/苔藓/浪溅 | M–L | `tStacks`/`tCove` 机位、崖壁特写 A/B |
| T11 | `TerrainBake.js:1-30,66-132`：烘焙 normal(AO/rock) + splat 贴图；`TerrainGPU.js:16-37,101-122`；fragment 用 `terrainNormalRock()` 取 1 m 宏观法线 + AO | `terrain_data.inc:25-37` 只有 7 张 mask；`terrain.frag:19-20` 用顶点法线；无地形 normal/AO 贴图 | **P1** | 移植 `TerrainBake.js`（S–M）：从高度场生成 normal/AO/splat，上传纹理；fragment 用 N0 + AO | M | 山体/断崖侧光 A/B；AO 通道调试图 |
| T12 | `TerrainShading.js:119-137` triplanar 采样 + `TerrainBake` 的 AO；`DetailTextures.js:5-11,149-232` 512² RGBA 细节高度（rock/soil/sand/fbm，梯度噪声 + Worley，mips + aniso4） | `textures.inc:60-92` 纹理集合里**没有** RGBA detail 纹理；沙面只有 sandAlbedo/Normal/Macro 三张 | **P1**（T1/T10 的前置） | 在 C++ 移植 `DetailTextures.js`（gradient noise + Worley，512² RGBA8，mips/aniso；约 150 行），供沙面/岩石/杂物共用 | S–M | 与参考抓图逐通道比对；无 4 m 周期 |
| T13 | `Terrain.js:14-16,109-110,140-143` 地形自身 `materialSunModulation`（高度场长阴影 + 低太阳草地压暗）；`UnderwaterLighting.js:259-267` 云影乘到直射光 | `terrain.frag:196-214`：只有 shadow map；云影只乘 ground bounce（`terrain.frag:204,214`）；`sampleShadow` 之外**没有** heightfield sun shadow；低太阳草地调制没有 | **P1** | 加高度场 sun shadow（`TerrainGPU.js` `terrainSunShadowAt`）+ 草地低太阳调制；云影是否乘直射需按参考决定（`terrain.frag:198-203` 的注释与参考代码不一致） | S–M（与光照组协同） | `ref-sunset*`、低太阳长影 A/B；谷地阴影 |
| T14 | `ocean/Caustics.js` 光子溅射 + 波面 slope/foam/detail，色散、贴图 512/256 | `shaderlib.inc:706-763` 程序化 Worley 多层（细节不错，但与真实波面焦点无关） | **P2** | 若要水下 1:1，可移植/烘焙 caustics 贴图；否则当前作为“风格近似”保留 | M | `ref-underwater` / `ref-shallowSeabed` |
| T15 | `Terrain.js:28-45` CDLOD：gridSize 40 / leaf 8 / 9 级 / rangeFactor 2，近摄 0.2 m 顶点、0.1–0.2 M 三角形，morph | `tidewater_main.cpp:110-126,869-888`：静态网格 1.6 m 细带 + 8 m 粗带，`final.log:37` **498 436 verts / 2 982 150 idx ≈ 994 k 三角形**；`terrain.vert` 只传属性 | **P1/P2** | 方案 A：移植 CDLOD（L）；方案 B：先给玩家附近加 0.4 m 加密补丁（M），远景仍用现有网格 | L / M | 三角数/帧时；近景沙面轮廓、海蚀柱边缘 A/B |

### 2.2 岩石散布与海滩杂物（几何/内容）

| ID | 参考（file:line） | 移植现状 | 影响 | 修复方案 | 工作量 | 验证 |
|---|---|---|---|---|---|---|
| D1 | `Debris.js:11-31,45-63`：5 类材质合并（wood/hard/nature/fabric/pebbles）+ 照片扫描；`DebrisPlacement.js:16-24` 村庄杂物/岸边 wrack 线/漂木/棕榈落叶/落果/岩石湾卵石 | 无 Debris 代码；只有 `props_scene.inc:475-477` 两根手摆漂木，及 `props_scene.inc:363-473` 的 Village.js 划艇/网架/浮标/木箱 | **P0** | 逐模块移植，或沿用村庄/船的“从运行中的参考页面导出静态几何”路线导出 wrack/杂物网格 + 位置；建议至少先做程序化部分 | L（代码）/ M（导出） | `ref-beach` / `ref-swashAbove` 同机位 A/B；杂物计数 |
| D2 | `PebbleField.js:10-26`：相机跟随 4 m cell，每 cell 18 cobble + 44 chip + 150 small，25 m 内，单 draw，距离缩小；`DebrisPlacement.js:1295-1367` 生成 1024² pebble mask（R 卵石/G 卵石/B 砂砾/A 石色） | **完全缺失** | **P0** | 移植 PebbleField（GPU 实例化）+ 在 C++ 生成同 mask；与 T3 的 pebble 色层配合 | M–L | 前景 2–10 m 特写 A/B；`ref-beach` 前景的斑点 |
| D3 | `Rocks.js:9-20,55-83,221-335` + `RockGeometry.js:95-189`：4 形态×2 LOD，海蚀柱碎石、岸滩漂石场、崩塌堆、山坡露头、滩头巨石组、水下藻石 | **完全缺失** | **P1** | 先移植 `RockGeometry.js`（icosphere + 切割 + 噪声 + cavity AO，~190 行）与 Rocks 放置（~350 行），用 2 LOD instancing；材质复用 T10 | M | `tStacks`/`tCove` 机位；海蚀柱脚部碎石 |
| D4 | `ScannedDebris.js:24-30,85-110`：trunk/branch_01/branch_02/lambis shell + 3×1K 纹理打成 2K atlas，3 LOD 单材质 | 无 | **P1** | 资产已在 `reference/public/models/debris`（8.4 MB）；osgVerse 有 GLTF 读入，可直接加载 GLB，或按参考打包 atlas + 实例化 | M | 漂木/贝壳特写 |
| D5 | `DebrisPlacement.js:737-776`：2 条 beached skiff（`(27,-62.5)` 翻扣绿、`(101,-61.5)` 白壳红底）+ 桨；`Village.js` 另有沉船 `(102.5,-49.8)`、2 支桨 | `props_scene.inc:363-377` 有 4 条 Village.js 划艇，但**无 skiff、无 wreck、无桨**，黄色划艇缺 `rz`；`props_scene.inc:476-477` 2 根漂木 | **P1** | 用现有 `rowboat()` 加 skiff（尺寸/朝向/颜色按参考）；wreck 用 `rowboat` 变体或导出；补桨/旋转 | S–M | `beach_east` 与 `ref-swashAbove` 中的船 |
| D6 | `DebrisPlacement.js:1051-1130` wrack 线：0.3–2.6 m 高程、0.5 m 扫描、按 `line/storm/swash` 概率放贝壳/珊瑚/椰壳/绳网/浮标/木板/海藻 | 无 | **P0** | 先做着色（T3），再几何（D1）；wrack 几何可用简单程序化片/管 + 实例化 | M | 上滩暗色线 + 近景点状物 |
| D7 | `DebrisPlacement.js:1259-1293` 岩石湾卵石 + 846 行棕榈树下落叶/椰果/棕榈叶 | 无 | **P2** | 随 D1/D2 | S–M | 岩石湾/棕榈带 A/B |
| D8 | `DebrisPlacement.js:737-832` 村庄杂物：板条堆/独轮车/火塘/圆木座椅/木箱/桶/陷阱/轮胎/水桶/柴堆/板堆 | `props_scene.inc:445-473` 有木箱/陷阱/桶、浮标/绳圈、网架；缺独轮车/火塘/柴堆/板堆/轮胎/水桶 | **P2** | 逐步补 | M | 村庄近景 A/B |
| D9 | `Debris.js:144-167` 木头/大件自然物投影，小物与卵石不投影；`Debris.js:195-213` 接触 AO 烘焙 | 无（漂木不投影） | **P2** | 随 D1 实现 | S | 低太阳影子/接触暗部 |

### 2.3 其他（与本次范围交叉）

| ID | 参考 | 移植 | 影响 | 备注 |
|---|---|---|---|---|
| X1 | 参考 `Terrain.js:11,459-465` GRASS_FADE 62–87 m 的 sward base | `terrain.frag:75-89` 用 35–60 m + 自定义 0.95 权重 | P2 | 移植注释自述为相机特调；建议随 T1 恢复参考值并用 `TW` 机位验证 |
| X2 | 参考地形 roughness 0.9/湿 0.42–0.16（`Terrain.js:59,581-590`）+ IBL 反射 | 移植简化光照 + 手写湿沙天空镜面（`terrain.frag:238-258`） | P2 | 该简化与当前光照链一致；若要逐像素 wet 高光，归入 T5 |
| X3 | 参考 canopy/meadow 调色板（`TerrainShading.js:66-73`） | `tidewater_main.cpp:729-861` 用自定深色 + 2.5× 曝光补偿 | P1（植被组） | 属于植被/地表绿色，不在沙面主诉内，但与地形材质同源 |

---

## 3. “沙面平 / 单色”的根因链（按重要性）

1. **逐像素 → 1.6 m 顶点色**：`createTerrain()` 对每个顶点算一次颜色，三角形内线性插值。参考的沙色漂移
   （`dM.w` 6.7 m、`dN.w` 1.9 m、`grain`、`macroB` 47 m）在移植里被压到 3 m/22 m 两个 fbm
   （`tidewater_main.cpp:688-689`）再插值；细于 3 m 的变化全部丢失。这是“像一张米色纸”的第一原因。
2. **4 m 平铺贴图**：`textures.inc:171-241` 的 512²/4 m 沙贴图把 9 cm 波纹烘进 albedo+normal，`terrain.frag:36,93`
   以世界 XY 直接重复。结果是 **周期 4 m 的“布纹”**（`AB_sand_crop.png` 下半幅清楚可见），
   而参考的砂粒/波纹来自逐像素解析（`Terrain.js:371-383,592-608`）+ 512² detail 纹理在 0.63/1.9/6.7 m
   多尺度采样，没有单一重复周期。
3. **缺 3 个沙面“故事层”**：高水位 wrack 带（暗色有机碎屑线）、沙砾/贝壳（`pebW`）、swash 细砂线 & 泡沫残留。
   参考里这三层把宽沙滩切成多条带（`ref-beach` 顶部蓝灰湿带 + 上滩暗线 + 前景点状物），移植全缺。
4. **湿/干过渡不对**：参考 `wetDarken=0.58` + 饱和度 1.15 + 斑驳 damp；移植 0.80、无饱和度、damp 均匀、
   还把湿暗作用到海床上。A/B 里参考水线是 `(180,186,186)` 蓝灰半透明膜，移植是 `(202,200,190)` 的亮硬线。
5. **没有地形 normal/AO 贴图**：参考 `N0` 来自 1 m 烘焙法线（`TerrainBake.js:111-132`）+ detail bump，移植用
   1.6 m 中央差分顶点法线，山体和沙面细坡都没有明暗变化，侧光下更像塑料。
6. **没有海滩内容物**：参考 `ref-swashAbove` 里成片的 wrack、卵石、椰壳、3 条船；移植 `beach_east` 只有空沙、
   小屋和木栈道。这个对“细节没复刻”的观感贡献不比材质小。

---

## 4. 岩石与海滩杂物：现状、缺什么、资产从哪来

### 4.1 现状（grep 证据）

- 全工程 `osgverse/applications/tidewater_demo/` 中 **没有** `Rocks` / `Debris` / `Pebble` / `ScannedDebris`
  的模块或 include；`props*.inc` 里与“岩石”相关的只有 `createPier()` 的木桩，`twBeach` 只有村庄道具。
- 唯一的海滩杂物：`props_scene.inc:475-477` 两根手摆漂木；`props_scene.inc:363-377` 4 条 Village.js 划艇；
  `props_scene.inc:398-420` 浮标/绳圈/网架；`props_scene.inc:445-473` 木箱/陷阱/桶。
- 参考侧 `App.js:156-160` **无条件**实例化 `Rocks` 和 `Debris`，所以它们是参考画面的一部分，不是可选项。
- 参考 `Rocks.js`：4 形态 × 2 LOD = 8 个 InstancedMesh（`Rocks.js:9-20,55-83`），放置内容见 `Rocks.js:221-335`；
  `RockGeometry.js:95-189` 的程序化 icosphere 切割 + cavity AO 是纯 CPU 代码，移植无资产依赖。
- 参考 `Debris.js` 的 draw 数：wood/hard/nature/fabric/pebbles 5 + 3 shadow = 8（`Debris.js:21-22`）；
  PebbleField 单 draw camera-following（`PebbleField.js:10-26`）；照片扫描 3 LOD + shadow（`ScannedDebris.js:24-30`）。

### 4.2 需要的资产

- **照片扫描漂木/海螺**：`reference/public/models/debris/`（已具备，8.4 MB）：`dead_quiver_trunk.glb`、
  `dead_quiver_branch_01/02.glb`、`lambis_shell.glb` + 每件 `_albedo/_normal/_arm.jpg`（1024²）；
  `CREDITS.md` 说明 CC0 + LOD 三角形数。移植侧可用 osgVerse GLTF 读入或按参考的 2×2 atlas 打包。
- **PebbleField / wrack / 卵石 / 岩石 / 海蚀柱碎石 / 海藻**：全程序化，无资产。
- **村庄杂物（独轮车/火塘/轮胎/水桶/柴堆/板堆）**：参考为程序化（`DebrisShapes.js` 的发射器），无资产。

### 4.3 可选的快捷路线

参考页面的世界/杂物导出路线在本仓库已用于村庄、船、礁石、鱼群（`build/ref/twvillage.bin` 等）。
海滩杂物静态量级不大（wrack 数百件 + 卵石单 draw + 岩石 8 instanced），
可以**先导出静态合并几何**覆盖海滩/村庄，再补相机跟随卵石场（必须动态）。
但长期维护/任意机位/物理遮挡更建议直接移植代码（`DebrisPlacement.js` + `DebrisShapes.js` 共约 2.3k 行，
可分批：先 wrack + stones + logs + skiff，再村庄杂项）。

---

## 5. 地形几何与 LOD

| 项 | 参考 | 移植 | 后果 |
|---|---|---|---|
| 网格 | CDLOD（`Terrain.js:28-45`）：40 grid、8 leaf、9 级、rangeFactor 2，近摄 0.2 m，0.1–0.2 M tris，morph 到相机（`Terrain.js:72-80`） | 静态网格（`tidewater_main.cpp:110-126`）：1.6 m 细带 + 8 m 粗带，994 k tris（`final.log:37`） | 近景 8× 粗、总三角形 5–10×；海滩的 cusp/berm/陡坎/海蚀柱边缘发方；没有 LOD 过渡，远处也不省 |
| 法线 | 顶点只给 up，片元用 1 m 法线图 + detail bump（`Terrain.js:72-80,179-199,620`） | 1.6 m 中央差分顶点法线 + 4 m 沙 normal | 山体/沙面细坡无明暗 |
| 地貌 | `TerrainData` 的 ridge/海蚀柱/波切台/海滩 cusp/bar/berm/dune/scarp/海床生态 | **高度场/mask 已逐位相同**（`gen/tw_gen_terrain.h`；`build/ref/terrain_2048.raw` 可用；`final.log:15` 高度 −90..305.77 与参考一致） | **地貌本身没丢**，丢的是“表面”和“散布物”；海蚀柱等只被 1.6 m 网格和单层 fbm 岩石材质削平了观感 |
| 网格可见缺陷 | — | 远处山体上白色点状物（植被 impostor，属植被组）；海滩上大块硬边阴影（低太阳阴影/cascade 边界，归光照组） | 本次只记录，不归入地形材质 |

结论：**地形高度数据是忠实的**；几何/LOD 是“可见但非第一优先”的差距。P0 阶段用 1.6 m 网格 + 逐像素材质
已能消除大部分“平”的观感；如果之后要修近景轮廓/海蚀柱，再做 CDLOD 或 0.4 m 近景补丁。

---

## 6. 已经忠实/接近的部分（不要重做）

- **高度场与 7 张 mask**：`gen/tw_gen_terrain.h` 由参考 `TerrainData.js`/`TerrainNoise.js`/`IslandShape.js` 移植，
  启动日志 `final.log:15` 高度 `-90..305.771 m` 与参考一致；海域/海蚀柱/海滩剖面/cusp/bar/berm/dune/scarp/
  海床 seagrass/rubble 都在数据里。
- **沙面平均色调**：同机位 A/B 差 1–3 luma，干沙基色就是参考亮端 `S(0.9,0.84,0.72)` 的线性值
  （`tidewater_main.cpp:690-697`）。不需要“整体调亮/调黄”。
- **已有且方向正确的层**：沙粒 tile + macro 贴图、距离淡出；ShoreSim 的湿/泡沫残留/湿边（`shore_sim.inc`）；
  swash 边缘泡沫 `twSwashEdgeFoam`（`shaderlib.inc:1187`）；焦散 + 水下衰减（`terrain.frag:165-186,215-235`）；
  湿沙天空反射 + 太阳高光（`terrain.frag:238-258`）；地面反弹、雾/空气透视；地形投影。
- **村庄海滩道具**：4 条 Village.js 划艇、网架、浮标/绳圈、木箱/陷阱/桶、2 根漂木已经在
  `props_scene.inc:363-477`（缺 skiff/wreck/桨，见 D5）。
- **性能**：1280×720 实测 55–60 fps（`tmp/audit/terrain/*.log`），逐像素沙面材质有预算空间，
  但要注意参考 surface 约 17 次纹理采样；建议按材质分支（参考本身就是分支 + explicit gradient）。

---

## 7. 建议修复顺序（含验收）

前置（0.5 人日）：把本次 3 个机位 + `DebugViews` 的 `beach/swashAbove/tCove/tStacks/underwater` 固化成
`TW_SHOT`/`TW_EYE` 预设；加一个区域统计脚本（mean / R-B / std / 竖向剖面 / 4 m 周期检测，见附录 C）。
**先存当前基线**（本审计的数值），避免“感觉修好了”。

| 阶段 | 内容 | 人日 | 验收 |
|---|---|---|---|
| **P0-A** | T1+T2+T3+T4+T5+T6 + T12 的 detail 纹理；沙面逐像素材质、湿/干、wrack、贝壳、swash、泡沫蕾丝 | ~4 | `beach` 同机位 A/B：干沙 mean 每通道 ≤3、R/B 1.31±0.02；4 m 周期峰消失；水线带 R/B ≈0.97–1.05；前景可见砂粒/贝壳/上滩暗线 |
| **P0-B** | D1 程序化 wrack/杂物 + D2 PebbleField + D5 skiff/wreck/oars + D4 scanned debris（资产已在本机） | ~5 | `ref-beach`/`ref-swashAbove` 同机位：上滩 wrack 线、前景卵石/贝壳斑点密度、2 条 skiff + 桨 + 沉船可见；卵石 <25 m 无 popping |
| **P1-A** | D3 Rocks（RockGeometry + 放置）+ T10 岩石材质 | ~3.5 | `tStacks`/`tCove`：海蚀柱脚碎石、岸滩漂石场、崖壁三尺度层理/苔藓/浪溅带 |
| **P1-B** | T11 normal/AO/splat 烘焙 + T9 海床 seagrass/rubble + T7 路径 + T8 scarp | ~3 | 山体侧光法线/AO、`ref-shallowSeabed`、村路与陡坎特写 |
| **P1-C** | T13 高度场长阴影 + 云影直射 + 低太阳草地 | ~1.5 | `ref-sunset*` 长影；云影下的沙面亮度 |
| **P2** | T15 CDLOD 或 0.4 m 近景补丁；T14 caustics 光子图 | ~6 | 近景轮廓/海蚀柱边缘；`ref-underwater` |

**从“用户第一眼”收益最高的是 P0-A（逐像素沙面）→ P0-B（海滩杂物/卵石）**；这两步做完，
“沙面平/单色、细节没复刻”的主诉应能消掉大半。岩石（P1-A）是海岬/海蚀柱机位的第二大头。
总计：P0 ≈ 9 人日，全部 ≈ 20–23 人日。

风险与注意事项：
- 逐像素材质会增加片元开销（参考沙面分支后约 17 次采样）；用 mips + 按 mask 分支 +
  先只做沙种子集（先不加海床/岩石），逐步上量，保持 720p ≥55 fps。
- 参考 `Terrain.js` 是 MIT，可直接逐段转 GLSL；但 `terrainPerturbNormal` 依赖 `dpdx/dpdy/fwidth`，
  GLSL 330 支持；三平面采样的 explicit gradient 要沿用参考写法，否则会重新引入他们注释里说的
  “CDLOD 细长三角形亮线/陡面 chrome”。
- `MASK_SCARP` 已在数据里，直接可用；`twTerrain::mask()` 目前只有 CPU 端，需加 3D texture 上传。
- 不要再用 `sandAlbedo` 通道当泡沫蕾丝（T6）：`g_tex.foamPattern` 已经存在且与参考同源。

---

## 8. 附录

### A. 本次截图/日志

```
tmp/audit/terrain/beach_refview.png   (A/B 主证据，1280x720)
tmp/audit/terrain/beach_refview.bmp_0.bmp / .log
tmp/audit/terrain/beach_golden.png
tmp/audit/terrain/beach_east.png
tmp/audit/terrain/AB_sand_crop.png    (参考上 / 移植下，同世界区域)
tmp/refstills/ref-beach.png, ref-swashAbove.png, ref-waterline.png,
              ref-shallowSeabed.png, ref-aerial.png, ref-underwater.png
```

复现命令（PowerShell；脚本未签名，必须 `-ExecutionPolicy Bypass`）：

```powershell
$d='D:\BaiduSyncdisk\wmj_work\XJ\OSG\tmp\audit\terrain'
$env:TW_TOD='16.2'; $env:TW_EYE='-15,-58,3,-15,41.7,-5'; $env:TW_RES='1280x720'
powershell -NoProfile -ExecutionPolicy Bypass -File .\run_tidewater.ps1 -Res 1280x720 --shot "$d\beach_refview.bmp"
node bmp2png.cjs "$d\beach_refview.bmp_0.bmp" "$d\beach_refview.png"
```

### B. 建议固化的参考验证机位（参考 `DebugViews.js` → 移植 `TW_EYE`，映射 `(-x_ref, z_ref, y_ref)`）

| 名称 | 参考 p / yaw / pitch / time | 移植建议 |
|---|---|---|
| beach（已用） | `(15,3.0,-58)`, π, -0.08, 16.2 | `TW_EYE="-15,-58,3,-15,41.7,-5"` |
| swashAbove | `(46.08,23.35,-53.27)`, 1.87, -0.57, 16.2 | `TW_EYE="-46.08,-53.27,23.35,34.4,-28.3,-30.7"` |
| tStacks | `(-240,8,300)`, 0.15, -0.05, 16.5 | `TW_EYE="240,300,8,254.9,201.2,3"` |
| tCove | `(-160,2.2,-30)`, 1.35, -0.08, 10.5 | `TW_EYE="160,-30,2.2,257.3,-51.8,-5.8"` |
| underwater | `(-70,-2.5,50)`, 0.8π, 0.25, 13.0 | `TW_SHOT=under`（已有） |

> 移植 `TW_EYE` 的 target 用 `eye + dir*100` 即可；`TW_TOD` 与参考 `time` 对齐。

### C. 建议的量化验收指标

- 干沙区域（与参考同机位、同世界区域）：mean RGB 每通道差 ≤3；R/B 1.31±0.02；
  竖向剖面应出现参考的“湿带 R/B≈1.0–1.15 + 干沙 1.29–1.31”形状。
- `AB_sand_crop` 的 **4 m 周期**：对前景沙面做自相关/FFT，修复后 4 m 对应频点应无显著峰。
- 水线带：mean ≈ `(180,186,186)`，R/B ≈0.97；至少 << 干沙 R/B。
- 内容物：同机位 `ref-beach` 前景 5×5 m 内应能数到参考同量级的卵石/贝壳斑点（建议做半自动
  “局部对比度斑点计数”）；`ref-swashAbove` 的 wrack 线连续可见、3 条船/桨/沉船存在。
- 性能：1280×720，`beach` 机位 ≥55 fps；新增片元材质后对比 `final.log` 的帧率。

### D. 关键参考数值备忘

- 沙：`S(0.83,0.75,0.60)`→线性≈`(0.656,0.522,0.319)`；`S(0.90,0.84,0.72)`→`(0.788,0.674,0.478)`；
  暖漂移 `S(0.84,0.72,0.55)`→≈`(0.675,0.478,0.264)`；wrack `S(0.24,0.18,0.11)`。
- 海床：`S(0.84,0.78,0.64)` → `S(0.72,0.70,0.58)`（深），seagrass `S(0.12,0.16,0.07)…S(0.27,0.29,0.15)`，
  rubble `S(0.2,0.19,0.15)…S(0.36,0.33,0.26)`，珊瑚藻 `S(0.58,0.38,0.44)`。
- 湿沙：albedo ×0.58、饱和度 ×1.15、`(0.97,0.98,1.0)`；roughness 0.42（刚排干）..0.16（水膜）。
- 岩石调色板：`PALETTE`（`TerrainShading.js:48-61`）；层理带 14 m、雨痕 3.1/41 m、triplanar 27/6.1/1.3 m。
- 地形：CDLOD 近摄 0.2 m 顶点、0.1–0.2 M tris；移植 1.6 m / 994 k tris（`final.log:37`）。
- 参考静帧：`tmp/refstills/*` 均为 2560×1267；移植默认 1280×720（垂直 FOV 两者都是 62°，行向可比）。
