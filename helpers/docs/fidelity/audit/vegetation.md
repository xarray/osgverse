# 植被保真度审计（vegetation）

审计范围：棕榈 / 树 / 灌木 / 蕨类 / 阔叶草本 / 沙丘草 / 林下地被 / canopy 近景- impostor LOD / 风 / 材质。
只读审计，未改任何源码、未重编译、未提交。所有行号以当前工作区文件为准。

## 0. 结论摘要

1. **数量与放置没有缺失**：参考 `Scatter.js` 的 10 类植物共 65 382 条记录逐条进入移植（日志 231 palms / 12 733 trees / 5 598 shrubs / 44 551 ferns / …），ground-flora mask（1024²@2 m）也来自同一 bake。问题不在 "少种了"，而在**每株植物换成了更小/更简陋的替身**。
2. **渲染路径分裂成 4 套，只有 1 套是参考的实现**：
   - `canopy.*`（树/灌木，18 331 株）＝参考 `PlantGeometry.buildTreeNear/buildShrubNear` + `Impostors.js` 的移植（本次解析 `canopy_near.bin`：5 变体、tree 1 070 tris / shrub 110 tris、6×6×128 px atlas，与参考源码一致；生成器声明与参考 CPU bake 逐字节一致，本次未重跑对拍），是最忠实的一路；
   - 旧 `palm.*` 路径（棕榈 231 + 幼棕 292 + 香蕉 236 + 龟背竹 1 632 + 象耳 26 + 赫蕉 71 + 天堂鸟 12 = 2 500 株）是移植自研的 "条带 frond + 程序纹理"，**不是**参考的 `buildPalmNear/Far`、`buildBanana`、`buildMonstera`、`buildBroadleaf`；
   - `fern.*` 路径（44 551 株蕨）实际是**旧的树冠叶簇卡片 shader**，每株 3 张 ~0.5 m 平铺卡片，不是参考的 9 条拱形羽状 frond；
   - `grass.*`（165 564 根草叶）是静态自研草地，密度/高度/物种都比参考 `GrassField.js` 低一个档。
3. **"稀疏"的主因**：棕榈叶面积约为参考的 1/3、蕨类 frond 面积约为参考的 1/8~1/4、沙丘草叶密度约低 3.5×、高度约低 0.5×，且缺少 sea oats 穗、beach creeper、花；大叶草本只剩 3~5 张平面卡片。参考 beach 截图里最抢眼的 palm belt / dune-grass 带状地被在移植里几乎不存在。
4. **"发黑"的主因**：旧 palm/fern/grass 材质沿用旧调色板 + 全局 `MATERIAL_SAT/GAIN` 压暗（0.72/1.15、0.74/0.78），并把 sRGB 色当线性色用；蕨类还**错误地进入 shadow casters**，把林下打成一块块暗斑；`main.cpp` 的 under-canopy 地表涂装不按参考的相机距离门控，近距离林下也被涂成 canopy 地毯色。树/灌木本身相对忠实，但与这些暗地面/暗卡片叠在一起，整体读成 "稀疏暗斑"。
5. **LOD**：canopy 近景（32 m tile，眼周 ~93 m 内构建）与 octahedral impostor（6×6 帧、三帧重心混合、140–320 m 稀疏化）是忠实的；但 palm/fern/understory/banana/broadleaf 都**没有参考的逐类型距离 fade**（42–58 / 85–105 / 100–120 / 120–140 m），palm impostor 系统还是死代码（`g_palms` 从未填充、`TW_BILLBOARDS` 默认 false），canopy 也缺参考的 2600–2800 m 远 fade。

证据截图（本目录）：
- `beach_refcam.png`：按参考 beach 构图（海在左、棕榈带在右）的当前渲染，`TW_CAM=90,4,2.4 TW_TOD=16.2`；
- `compare_beach_ref_vs_port.png`：左 `reference/docs/screenshot-beach.jpg`，右移植同构图；
- `crop_palms_port.png`：棕榈带 2× 裁切；`forest_near.png` / `crop_tree_near.png` / `crop_ground_near.png`：林下近景；
- 日志：`build/veg_audit_beach.log`、`build/veg_audit_forest.log`（`[Tidewater] veg …`、`Vegetation:`、`Canopy:`、`Grass blades:` 行）。

> 机位/曝光 caveat：参考 `docs` 的两张截图不是 `DebugViews.js` 里可直接复现的机位（`beach/surf/palms` 都对不上），`TW_CAM=90,4,2.4` 只是近似构图（海左、棕榈带右）。另外本机位沙地比参考图更亮更冷（实测 mean RGB 214/200/172 vs 165/135/96），说明**全局曝光/色温本身有偏差，属于光照模块的审计范围**，不能把整帧的明暗直接归因给植被。本报告关于 "发黑" 的证据主要用**图内叶/沙相对亮度**与逐行材质对照，结构性结论（几何、密度、路径、LOD、阴影分组）不受机位/曝光影响。

---

## 1. 参考 vs 移植：物种覆盖与渲染路径

参考 `Vegetation.js:155-208` 定义每类植物的 near/far 层级与 draw order；`InstanceLOD.js:13-24` 说明 near 是实例化近景、far 是静态 impostor。

| 参考家族 | 参考数量 | 参考几何/材质 | 移植路径 | 移植几何 | 移植材质 |
|---|---|---|---|---|---|
| coconut palm | 231 | `PlantGeometry.buildPalmNear/Far`（18 fronds，`segs8 cross2`，95 小叶/侧，coconut，垂死 frond）；`createPlantLeafMaterial` | 旧 `palm.vert/palm.frag` | 自研 `addTrunk/addFrond`：22–30 条单条带 frond，`main.cpp:1575-1613,1733-1753` | 程序 `frondAlbedo/barkAlbedo/leafBroad` 纹理 + 全局 grade，`textures.inc:270-431` |
| young palm | 292 | `PlantGeometry.buildYoungPalm`（8 fronds，1.7–2.6 m） | 旧 palm 路径 | `buildYoungPalm` 5–7 条条带，`vegetation.inc:287-301` | 同上 |
| banana | 236 | `buildBanana`（4 根假茎 + 8/6/3/3 叶 + 死叶，2 变体） | 旧 palm 路径（broad leaf id 2） | `buildBroadleaf` 5 张卡片，`vegetation.inc:303-320,390-391` | 单张 broadleaf 纹理 |
| monstera | 1 632 | `buildMonsteraMesh`（叶柄+龟背竹叶，裂/孔） | 旧 palm 路径 | `buildBroadleaf` 4 张卡片 | 同上 |
| elephant ear / heliconia / strelitzia | 26/71/12 | `buildElephantEar/buildHeliconia/buildStrelitzia`（含花/苞片） | 旧 palm 路径 | `buildBroadleaf` 4/4/3 张卡片 | 同上 |
| ferns | 44 551 | `buildFern`：9 条羽状 frond，Lf 0.75–1.25 m，`segs4`；仅 42–58 m 内绘制（`VegNodes.js:55`） | 旧 `fern.vert/fern.frag`（实为叶簇卡片 shader） | `buildFern` 每株 3 张 ~0.52·s 卡片，`vegetation.inc:266-285,383-384` | 叶簇 atlas tile 3 + `MATERIAL_SAT/GAIN` |
| broadleaf trees | 12 733 | `buildTreeNear`（lobes/cards/buttress trunk，1070 tris/变体） | `canopy.vert/canopy.frag` | 参考 bake `canopy_near.bin`，`canopy.inc:238-323` | 参考 `createCanopyMaterial` 的移植 |
| shrubs | 5 598 | `buildShrubNear`（110 tris/变体） | `canopy_imp.vert/frag` | 同上 + octahedral atlas | 同上 |
| ground flora（dune/meadow/oats/creeper） | mask | `GrassField.js`：8 m cell，384 clump×7 blade + 12 oat slot + 28 creeper slot，三档 LOD | `grass.vert/grass.frag` | `createGrass` 静态网格，165 564 blade / 20 699 tuft，`main.cpp:1372-1494` | 自研 `grassBlade` 纹理 + 全局 grade |

渲染路径/提交统计（`build/veg_audit_beach.log`）：
- `Vegetation: 197 fern tiles, 187 plant tiles, 808 546 verts, 528 338 tris`（= ferns 267 k tris + palm 路径 2 500 株）；
- `Canopy: 18 331 plants, 796 near tiles of 32 m`（796 是**全岛有植物的 32 m tile 总数**，不是每帧构建数）；
- `Grass blades: 165 564 in 20 699 tufts`；
- 没有 `Impostor rig` / `Palm impostors` 日志 → 棕榈 impostor 从未生成（见 §2 P1-3）。

> 说明：参考的 fern/broadleaf/banana 等是 `createPlantLeafMaterial` 同一套 PBR 材质（`VegMaterials.js:441-508`），移植把它们拆成 3 条自研路径，这是后面大部分材质/几何差距的根源。

---

## 2. 差距表（reference | port | 影响 | 修复 | 工时 | 验收）

影响级别：P0 直接造成用户可见的稀疏/发黑；P1 明显降低保真度；P2 细节/性能。
工时：S ≤0.5 d；M 1–3 d；L >3 d（单人对当前代码库的估计）。

### P0-1 棕榈近/远景几何与材质完全没有移植（自研条带棕榈）

- 参考：`reference/src/world/vegetation/PlantGeometry.js:230-328`（`palmFrondParams`、`addPalmCrown`、`buildPalmNear/Far`），frond 构建 `PlantGeometry.js:80-176`；小叶 mask 每侧 95 片 `VegMaterials.js:265-329`；棕榈树皮程序化 albedo/relief `VegMaterials.js:23-98`；叶 albedo/age/垂死 frond `331-435`；translucency 0.2–0.3、背面变暗 `441-508`。
- 移植：`osgverse/applications/tidewater_demo/tidewater_main.cpp:1496-1569`（`addTrunk`，7 边×11 段）、`1571-1613`（`addFrond`，8 段单条带，宽 0.26–0.42 半宽，长 2.6–4.5 m）、`1733-1753`（`addPalmTree`，22–30 fronds，无 coconut、无 dead frond）；材质 `palm.vert:18-49`、`palm.frag:35-111`、程序纹理 `textures.inc:299-375`（frond 图每 tile 只有 6 片叶，`textures.inc:352-356`）。
- 影响：beach 截图里棕榈带是主景。参考每株叶面积 ≈ 18×4.5 m×2.3 m；移植 26×3.5 m×0.6 m，约为 1/3，且小叶粗 6 片/tile → 远看是细辐条伞骨，不是分层羽状树冠；树皮被 `bark.rgb*0.52`（`palm.frag:70`）再压暗。`compare_beach_ref_vs_port.png` 右侧 crown 明显稀疏、细、暗。
- 修复：把参考 `buildPalmNear/buildPalmFar` + `palmFrondParams/addFrond` 几何化（含 coconut、dead frond、棕榈树皮 relief），移植 `plantModule` 的 mask/albedo/translucency（`VegMaterials.js:264-509`）到 GLSL（与 P0-2 共用材质）；把倾斜从二次曲线改为参考的 `lean` 线性 + `vegPlantDeform` 的 crown 跟随。
- 验收：同构图下棕榈 crown 的 leaf 像素占比 ≥ 参考的 80%；单 frond 可见宽度 ≥1.5 m、小叶数 ~95/侧（可截屏计数）；`palm.frag` 中 `MATERIAL_GAIN/SAT` hack 删除后与参考 beach 同曝光对比。
- 工时：**L（3–5 d）**。

### P0-2 蕨类：几何/材质/距离全错，且错误投影

- 参考：`PlantGeometry.js:357-381`（9 条拱形羽状 frond，`segs4`，Lf 0.75–1.25 m，`bend 1.3–2.1`，叶长 0.2·Lf）；`VegNodes.js:55` `UNDER_FERN_FADE=[42,58]`；`Vegetation.js:172-175` understory `castShadow:false`，`169-171` 与 `162-175` 的 `qr` 让蕨只在近处绘制；mask 走 fern frond 分支 `VegMaterials.js:296-308`。
- 移植：`osgverse/applications/tidewater_demo/vegetation.inc:266-285`（每株 **3 张**单面卡片，`addCard`，尺寸 `0.52·s`；法线 pitch 0.42–0.95 rad 以朝上偏外，所以叶片呈"斜铺/平铺"的暗色 patch，而不是拱起的 frond）、`383-384`（44 551 株全岛全部构建，无 fade）；shader 是旧的叶簇卡片 `fern.vert:20-41` + `fern.frag:25-85`（tile 3、`atlasRepeat=1.75` 重复纹样、边缘 fade hack）；且 `main.cpp:2421` 把 `twVeg::build()` 整体放进 **casters**。
- 影响：林下近景（`crop_ground_near.png`）里蕨类是一块块带阴影的暗色平铺矩形，既不是 radiance 也不是 3D 叶丛；远处则变成满地斑点（因为无 42–58 m fade）。这是 forest 近景 "暗斑 + 稀疏" 的第一元凶。
- 修复：移植 `buildFern` + understory 合并网格（young palm + fern，`kind` 走 seed 整数部分，参考 `Vegetation.js:162-175`），用参考 fern 小叶 mask/ albedo（`VegMaterials.js:296-308,389-391`）与 `vegTranslucency`；加 `UNDER_FERN_FADE=[42,58]` 的 `vegLodScale/vegLodDither`；把 understory 移出 casters。
- 验收：420–580 m 外 0 株蕨（代码/日志/画面计数）；近景 10 m 内蕨冠直径 ≈2 m、9 条 frond 可见；与参考同机位 diffuse 亮度与 alpha 覆盖率对比；shadow map 中不再出现 fern 卡片投影。
- 工时：**M（1–2 d，若与 P0-1 共用 plant 材质则更省）**。

### P0-3 沙丘草/地被：密度、高度、物种、材质全面偏低

- 参考：`GrassField.js:26-42`（CELL=8 m、R_NEAR/MID/FAR=18/46/88、`CLUMPS=384`、`BLADES=7`、`OATS=12`、`VINES=28`、`BLADE_TIER`）、`234-266`（blue-noise clump + 每 clump 随机）、`269-345`（sea oat stalk+8 panicles、creeper fan/ribbon、flower）、`400-475`（三档 LOD + frustum culling）、`638-645,673-684`（MEADOW 调色与 meadowTone）、`687-692,750-807`（tier fade、高度 0.7–1.3 m、风 gust）、`832-875`（根部 AO 0.32、半透、dry blade）。
- 移植：`main.cpp:1395-1418`（1 m 网格、每格最多 1 tuft、`probability=dune*0.95+meadow*0.85+oats*0.55+vine*0.40`、<0.05 直接丢弃）；`1425-1437`（6–10 叶/簇，高度 0.20–0.62 m × 1.15）；`1439-1445`（自研 root/tip 色）；无 sea oat 穗、无 creeper、无花；shader `grass.vert:20-33`（单正弦 sway）、`grass.frag:23-51`（旧纹理+grade+简单 AO）。
- 量化（本次 bake 统计）：参考 dune 区域密度 ≈0.29–0.36（mask 0–1），折合 **2688 blades/64 m² × 0.3 ≈ 11–13 叶/m²**；移植同区域 ≈0.29–0.36 tuft/m² × 平均 8.5 叶 ≈ **2.5–3.1 叶/m²**（约 1/4），高度 0.23–0.71 m vs 参考 0.7–1.3 m（meadow）/dune 可达 ~0.85 m。参考 `reference/docs/screenshot-beach.jpg` 的 dune-grass 带在移植 `beach_refcam.png` 中几乎不存在。
- 修复：按 `GrassField.js` 重建（8 m cell + blue-noise clump + 三档 LOD + 相机跟随），或用静态网格但把密度提到 ~10–12 叶/m²、高度 0.7–1.3 m、加 sea-oats（stalk+panicle）、creeper 条带、花；材质改为参考 meadowTone + 根部 AO + 半透 + wind sheen；加 tier fade。
- 验收：同 beach 机位 10 m 内可见草叶数比 ≥3×（同 mask）；dune band 在 30–60 m 内有连续覆盖；无 `beach_refcam` 那样的大片裸沙；高度与参考同相机像素高度比 0.8–1.2。
- 工时：**M–L（2–3 d）**。

### P1-1 大叶草本（banana/monstera/elephant/heliconia/strelitzia）被压成平面卡片

- 参考：banana `PlantGeometry.js:388-448`（4 假茎 + 20 片被风撕裂的叶 + 死叶，2 变体）；monstera/elephant/heliconia/strelitzia `PlantGeometry.js:909-1280`（叶柄+叶身网格、花/苞片）；broad mask/albedo `VegMaterials.js:100-253,423-429`；fade `BROAD_FADE=[85,105]`、`BANANA_FADE=[100,120]`（`Vegetation.js:89-91`）。
- 移植：`vegetation.inc:303-320` 统一 `buildBroadleaf`（每株 3–5 条 `addBroadLeaf` 条带），`390-399` 把 5 个物种都映射到这一函数；没有假茎/叶柄/花；无距离 fade。
- 影响：林下和 beach 棕榈带下应有的大叶层缺失，只剩贴地单叶；参考 beach 右侧棕榈带底层可见大片香蕉/龟背竹叶丛，移植里是零散几片叶。
- 修复：移植上述 4 个 builder + `vegBroadShape/vegBroadAlbedo`；加 per-type fade。
- 验收：林下近景可见 2–3 层叶（叶柄、成叶、死叶/花）；同数量 1 632 monstera 的可见叶面积与参考同机位方差匹配。
- 工时：**L（2–4 d，可与 P0-1 共用 plant 材质）**。

### P1-2 旧材质调色板 + 全局压暗（"dark"根因之一）

- 参考：`VegNodes.js:271-277` 的 `C()` 把 hex **线性化**；`VegMaterials.js:441-508` 用 albedo + `translucency` + `sophisticated roughness/specular`；palm frond 调色 `VegMaterials.js:359-388`；grass 调色/半透 `GrassField.js:638-645,832-875`。
- 移植：`vegetation.inc:33-36` 的 `hexColor` 把 sRGB 值**直接当 0..1 用**（未线性化）；`fern.frag:18-19` `MATERIAL_SAT 0.74 / GAIN 0.78`、`grass.frag:3-5,31-34` 同、`palm.frag:9-10` `0.72/1.15`；`palm.frag:64-71` 用旧 frond/broad 图并对 bark ×0.52；蕨/草用旧纹理而非参考 palette。
- 影响：同机位沙地亮度已接近参考（`beach_refcam` 沙色 ~225/205/170），但植被明显更黑、更灰；棕榈 `shadowDisable=1`（`main.cpp:1786`）完全不接收阴影仍然偏暗，说明问题在材质而非阴影。
- 修复：删除这三个路径的全局 SAT/GAIN hack；统一用 `twSrgbHex()`（`shaderlib.inc:1538-1543`，已是线性化实现）+ 参考 albedo 表 + translucency/AO/underside tint；保留场景自身的 exposure/ACES。
- 验收：参考 beach 与移植同构图 ROI 的 foliage 平均亮度/饱和度差 <10%；沙/叶亮度关系（叶 < 沙）保持；无 ACES shoulder 截断。
- 工时：**M（1–2 d，随 P0-1/2 一起改最省）**。

### P1-3 非 canopy 类型缺距离 fade/LOD；palm impostor 是死代码

- 参考：`Vegetation.js:86-92`（PALM_NEAR 120、UNDER_FADE 120–140、BROAD 85–105、BANANA 100–120、CANOPY_FAR 2600–2800）、`155-203` 每类 near/far；`InstanceLOD.js:13-24` near 实例化重填；`VegNodes.js:137-155` `vegLodScale/vegLodDither`；palm 用 `palmNear/palmFar` 两套几何（`PlantGeometry.js:292-328`）。
- 移植：`vegetation.inc:404-411` 给 palm 路径 `lodNear=0`（永不 retire）；`impostor.inc:26` LOD_DIST=118、`79-176` bake rig、`180-258` billboards，但 `g_palms` 从未 push（`main.cpp:1761,1845-1850`），且默认 `billboards=false`（`tunables.inc:170`）→ 无 palm LOD；fern/broadleaf/banana 无 fade；`canopy_imp.vert:36-39` 只有 near 起点，没有参考的 `CANOPY_FAR` 远端 fade。
- 影响：231 株全细节棕榈 + 44 551 株蕨永远全量提交；远处蕨/阔叶变成斑点噪声；无 palm 远近切换，与参考 LOD 行为不一致。
- 修复：为每类型加 `lodRange/fade` + `vegLodScale/vegLodDither`；把 palm 几何做成 near/far 两档（参考 `buildPalmFar`），或修复 `g_palms` 填充并默认启用 billboard；canopy impostor 加 2600–2800 m fade。
- 验收：日志出现各类型实例数/三角数；`TW_LOD=1/5000` 画面可区分且无闪烁；`TW_BILLBOARDS=1` 日志出现 `Palm impostors: 231 quads`；55 m 外无蕨。
- 工时：**M（1–2 d）**。

### P1-4 阴影 caster 分组反了（近树不投影、蕨类投影）

- 参考：`Vegetation.js:155-203`：palms/banana/monstera/broadleaf/canopy near `castShadow:true`；understory `castShadow:false`（`174`）；canopy far impostor 不投影；grass `castShadow=false`（`GrassField.js:519`）。
- 移植：`main.cpp:2418-2421` 把 `createPalms()`（含 44 551 蕨）放在 `casters`；`2466-2487` 把 canopy 近景/impostor 放在 `nonCasters`；`vegetation.inc:326-368` 的 `buildShadowProxy()` 从未被调用（无 caller）。
- 影响：`crop_ground_near.png` 中蕨类卡片投下方块暗影（错误）；beach 的棕榈/树冠不在地面投长影（参考 beach 有强烈棕榈/树影）；近景 canopy 无投影使森林缺乏层次。
- 修复：把 fern（以及 grass）移出 casters；把 canopy near 加入 caster（可用 `buildShadowProxy` 作为 far crown 的 caster）；保持 impostor 不投影。
- 验收：关/开 `TW_SHADOWS` A/B，beach 沙面应出现与参考同向长棕榈影；林下无方块暗斑；shadow pass 三角数下降（fern 移除）。
- 工时：**S（0.5 d）**。

### P1-5 under-canopy 地表涂装过暗且未按相机距离门控

- 参考：`Terrain.js:423-486`：`jungleW` 由高度/坡度/沟谷决定，`cover` 在 40–160 m 渐入；canopy carpet 只在 `canopyW>0` 时生效，`canopyW = jungleW * max(slope 0.2–0.4, camDist 90–260) * smoothstep(25,70,camDist) * notRock * (1-scree*0.7)`（`Terrain.js:476`）；近处是 meadow/litter，不是 canopy 地毯。
- 移植：`main.cpp:775-861` 用 `twGround` crown stamp（`veg_data.inc:228-294`，tree 峰 235、shrub 110）无条件把树/灌木下方地表混到 `canopyTone`（`0.0092–0.1403` 线性，`main.cpp:793-805`，`×2.5` 曝光补偿）与 `floorCol(0.0331,0.0350,0.0120)`（`843-856`），不区分相机距离。
- 影响：近处（5–50 m）林下地面被涂成深色 canopy 地毯，参考此距离应是 litter/meadow + 大叶/蕨；这放大了 "暗斑" 与 "稀疏" 的观感（`forest_near.png` 地面几乎统一暗橄榄）。
- 修复：按参考公式以 `camDist`/slope 门控 canopy carpet（`smoothstep(25,70)`、`90–260`）；近处用 jungle/litter 亮一档；crown stamp 只保留为过渡项并降低强度。
- 验收：5 m 处树下地面亮度与参考同机位差 <10%；90–260 m 远景仍保持参考的 canopy 观感；A/B 截图对比。
- 工时：**S（0.5 d，调参 + 截图验证）**。

### P1-6 canopy 调色板 P13 去饱和 + `canopyGain` 偏移

- 参考：`VegMaterials.js:585-607`（`mix(luma, c, 0.85)`）；`canopy` 无额外 gain；impostor color `625-634`。
- 移植：`shaderlib.inc:1584-1587` 把饱和度改成 **0.70**（P13）；`canopy.inc:194,222` 与 `canopy.frag:78`、`canopy_imp.frag:116` 施加 `canopyGain=2.2`；参考 canopy material 见 `VegMaterials.js:657-726`。
- 影响：远树偏灰偏暗，与参考 "深橄榄/青绿" 的色相/饱和度不一致（A/B 仍在 P18 处校准过，属待复核项）。
- 修复：饱和度恢复到参考 0.85；`canopyGain` 随统一 exposure 重新标定后归 1 或删除；用参考的三类树+灌木 palette 校验色相直方图。
- 验收：同机位 canopy ROI 色相直方图/饱和度与参考差 <5%；aerial 与 beach 两个机位同时通过。
- 工时：**S（0.5 d，含与光照模块联调）**。

### P2-1 风：palm/fern/grass 没有参考的 gust 场/相位/形变

- 参考：`VegNodes.js:96-267` `vegGustAt/vegPlantDeform`（整株 sway、树干曲线、crown tilt、frond bend/bounce/flutter，phase 来自 seed），canopy `VegMaterials.js:517-562`，grass `GrassField.js:796-807`。
- 移植：canopy 忠实（`canopy.vert:34-54`，gust 用 `twCanopyGust` 近似同形）；但 `palm.vert:22-26`、`fern.vert:27-33`、`grass.vert:20-24` 都是世界坐标单正弦，无 gust 场、无 per-plant phase、无 crown 跟随。
- 影响：静帧影响小，动态下缺乏参考的 "阵风扫过草地/棕榈整体倾倒"；LOD 切换时相位不连续。
- 修复：palm/fern 移植 `vegPlantDeform`；grass 移植 `vegGustAt` + per-blade phase + gust sheen。
- 验收：连续帧（TW_SEQ）上阵风波前方向/速度与参考一致；帧间顶点位移幅度匹配公式。
- 工时：**M（1–2 d）**。

### P2-2 fern 的 `atlasRepeat=1.75` 与边缘 fade 是自研 hack

- 参考：leaf cluster 采样固定 0..1（`LeafTextures.js:84-88`）；fern 根本不用 leaf atlas（用 frond mask）。
- 移植：`vegetation.inc:131` `atlasRepeat=1.75`；`fern.frag:31-32,43-45` 用 `fract(uv*1.75)` + 边缘 smoothstep 掩盖接缝。
- 影响：`forest_near.png` 中蕨卡片出现规则重复/棋盘纹（`crop_forest_mid_port.png` 右侧明显），暴露 "这是贴图"。
- 修复：随 P0-2 一并删除，改用 frond mask。
- 验收：无规则重复纹；与 foliage 邻接处无硬边。
- 工时：**随 P0-2（S）**。

### P2-3 canopy near tile 的 CPU 重建/首帧全建

- 参考：`InstanceLOD.js:114-140, 280-368` 用 InstancedMesh + 每帧少量重填、near/far GPU 逐实例切换。
- 移植：`canopy.inc:334-376` 用 CPU 按 32 m tile 重建，`budget = built==0 ? 1<<30 : 4`（首帧把眼周 ~93 m 内所有 tile 一次建完），离开 125 m 丢弃；`canopy.inc:238-323` 每 tile 重新拼顶点。
- 影响：首帧/快速飞行有卡顿与重建尖峰（热启动剩余 2.33 s 的一部分）；功能正确但不是参考的实例化方案。
- 修复：改为实例化近景（或沿用 tile 但预算/异步化）；首帧分批构建。
- 验收：首帧时间与帧时间尖峰下降；视觉不变。
- 工时：**M（1–2 d）**。

### P2-4 棕榈细节：coconut、垂死 frond、lean 形态

- 参考：`PlantGeometry.js:300-312`（6 个椰子）、`240-250`（每株 2 条 hanging frond，dead 状态）、`vegPlantDeform` 的 lean 曲线。
- 移植：`addPalmTree` 无椰子/垂死 frond；lean 用二次曲线 `cos(la)*lean*H*1.1`（`vegetation.inc:254-261`），参考为 `leanDir*lean*H` 线性 + crown 跟随。
- 影响：crown 轮廓/倾斜形态不同，属 P0-1 的补充项。
- 修复：随 P0-1 一并移植。
- 验收：同机位棕榈 silhouette 与参考相似；每株 18 fronds 中 2 条下垂。
- 工时：**含 P0-1**。

### P2-5 grass 是静态全世界网格（无相机跟随、无 88 m 外 hand-off）

- 参考：`GrassField.js:400-475, 532-592` 以相机为中心 8 m cell、R_FAR=88 m 内绘制，`terrain` 的 `GRASS_FADE` 62–87 m 接管远处。
- 移植：`main.cpp:1372-1474` 一次性生成全世界网格（日志 boundRadius 660），无 tile/culling，无 LOD；且只围绕 `focus=(x_ref 6, z=-60)` 半径 ≤900 m。
- 影响：远离该圆的 headland 没有草；常年 165 k 叶全量提交；远处与地形 meadow 过渡不一致。
- 修复：随 P0-3 改成 patch 实例化 + 相机跟随，或至少按 8 m cell 切块并 frustum cull。
- 验收：任意机位 88 m 内草密度一致；draw/三角数下降。
- 工时：**M（含 P0-3）**。

---

## 3. 根因分析（为什么现在 "稀疏 + 发黑"）

### 3.1 稀疏

1. **棕榈**：frond 从 "两翼网格 + 95 小叶 mask" 退化成 "单条带 + 6 叶/tile"，叶面积约 1/3、单叶粗 15×，所以 231 株全都在也读成细辐条（`crop_palms_port.png`）。
2. **蕨类**：3 张 ~0.5 m 的平铺叶簇卡片，而参考是 9 条 2 m 直径的羽状 frond；且无 42–58 m fade，远处变成斑点（`forest_near.png` 上半部）。
3. **地被**：草叶密度 ≈1/4、高度 ≈1/2，且没有 sea oat 穗、beach creeper、花；参考 beach 右侧 30–60 m 的 dune-grass 带在移植里不存在（`compare_beach_ref_vs_port.png`）。
4. **大叶草本**：4 个物种被并成 3–5 张平面 broadleaf 卡片，缺少叶柄/假茎/花，林下层次消失。
5. **LOD/fade 缺失**：本该在近处占满屏幕的 understory 元素没有参考的近距范围管理，而远处元素又全量绘制，近景视觉密度被远处斑点稀释。

### 3.2 发黑

1. **旧材质调色**：`hexColor()` 把 sRGB 当线性（`vegetation.inc:33-36`）+ `MATERIAL_SAT/GAIN` 压暗（`palm.frag:9-10`、`fern.frag:18-19`、`grass.frag:3-5`）+ 旧程序纹理偏暗。图内实测：同机位绿色叶像素平均亮度 / 沙面平均亮度 ≈ **0.40**（85 / 214）；参考图为 **0.62**（103 / 165）→ 叶相对沙约暗 35%，这是"植被发黑"最可量化的证据（绝对亮度受全局曝光影响，见前 caveat）。
2. **蕨类错误投影**：ferns 在 casters（`main.cpp:2421`），把林下打成方块暗斑（`crop_ground_near.png` 的黑色矩形）。
3. **地表涂装**：`main.cpp:775-861` 的 canopy carpet + crown stamp 未按参考的相机距离门控，近距离林下被涂成 `0.009–0.14` 的深色（参考 `Terrain.js:476`：`smoothstep(25,70,camDist)` 使 25 m 内根本不出现 canopy carpet，陡坡或 90–260 m 远处才渐入；近处应是 jungle/litter/meadow）。
4. **canopy 调色**：P13 把饱和度降到 0.70（参考 0.85），再用 `canopyGain=2.2` 补亮度，结果是"亮但灰"的远树，与参考"深而饱和"不符。
5. **正确的东西没投阴影**：canopy near 在 nonCasters，所以 beach/林下缺少参考的长树影，明暗节奏丢失，读起来更像贴片。

---

## 4. 已经忠实复刻的部分（不要重做）

1. **scatter 放置**：10 类 65 382 条记录字段/位置与参考 `Scatter.js` bake 一致（日志逐类计数；`veg_data.inc:55-124`；`gen/tw_gen_veg.h` 运行时生成）。没有缺任何一株。
2. **ground-flora mask**：1024²@2 m，与参考 `buildGrassMask` 同源（`Scatter.js:638-740`），移植只是采样方式不同（`veg_data.inc:189-212`）。
3. **叶片 atlas**：参考 `LeafTextures.js` 的 rosette 表达式、2×2 tile、4× supersample、mip、V 翻转都对（`gen/tw_gen_leaf.h`；`vegetation.inc:77-119`；`shaderlib.inc:1611-1617` 的 tile 映射与 v 翻转已验证正确）。
4. **树/灌木近景几何 + octahedral impostor**：`canopy_near.bin`（本次解析：5 变体，3 tree / 2 shrub，tree 1 390 verts/1 070 tris，shrub 208 verts/110 tris；atlas 6×6×128 px）由 `gen/tw_gen_canopy.h` 按参考 `PlantGeometry/Impostors` 生成（该生成器头注释声明与参考 CPU bake 逐字节一致；本次未重跑对拍）。运行时三帧重心混合、view 投影、`VEG_LOD_BAND=0.12` dither、`BLEND_DIST=100`、`THIN=[140,320] fraction 0.5` 已逐行对照 `Impostors.js:22-25,174-303` 移植（`canopy_imp.vert/frag`、`shaderlib.inc:1508-1534`）。
5. **canopy 材质主体**：species palette、leaf tile、coverage threshold、edge-on thinning、crown AO、translucency 0.5 都对（`canopy.frag:32-106` vs `VegMaterials.js:639-726`），只有 §P1-6 的饱和度/gain 两处偏差。
6. **canopy 风公式**：`canopy.vert:34-54` 与 `VegMaterials.js:517-562` 同形（gust 用同形噪声替代 detail texture，幅度一致）。
7. **LOD 阈值**：TREE_NEAR 65 / SHRUB_NEAR 45 与参考一致（`canopy.inc:183`；`Vegetation.js:87-88`）。
8. **位置/朝向映射**：`vegetation.inc` 的 z-up 展开、yaw/lean 翻转与 `twWorldX` 一致（`canopy.inc:266-300`；`veg_data.inc:96-101`）。

---

## 5. 推荐实施顺序

1. **Phase A（M，1 周内，最快见效）— "林下+地被"**
   - P0-2 蕨类：真 frond 几何 + 参考 fern 材质 + 42–58 m fade + 移出 casters；
   - P0-3 草：密度/高度/oat/creeper/花 + meadowTone + tier fade + 相机跟随；
   - P1-4 阴影分组 + P1-5 地表涂装门控。
   → 直接改善 forest 近景 "暗斑"、beach "裸沙" 两个用户最直观的问题，且不依赖 palm 大改。**#1 推荐：Phase A（最高收益/成本比，约一周；先让 beach 有 dune-grass 带、forest 有真正蕨丛，并把错误阴影/地表涂黑止住）。**

2. **Phase B（L，1–2 周）— "plant 路径"统一重写（P0-1 + P1-1 + P1-2）**
   - 一次把参考 `plantModule`（mask/albedo/translucency/PBR 参数）+ `buildPalmNear/Far`、`buildYoungPalm`、`buildBanana`、`buildMonsteraMesh`、`buildBroadleaf` 移植进来，替掉旧 `palm.frag`/`fern.frag` 与程序纹理；
   - 同时完成 P1-3 的非 canopy 类型 fade/LOD 与 palm impostor 激活。
   → 这是 beach 棕榈带保真的决定性一步（执行顺序上紧跟 Phase A，Phase A 的 fern 先临时复用同一种 frond mask，Phase B 再统一换正式材质，避免做两遍）。

3. **Phase C（S–M，随 Phase B 收尾）— 调色/光照对拍**
   - P1-6 canopy 饱和度恢复 0.85、`canopyGain` 重标定；
   - 与光照/后处理负责人联合用参考 beach/pier 两图做 ROI 对拍（沙-叶亮度关系、色相直方图）。

4. **Phase D（M，收尾）— 动态与性能**
   - P2-1 wind（palm/fern/grass 用 `vegPlantDeform/vegGustAt`）；
   - P2-3 canopy tile 实例化/分批；
   - P2-5 grass tile 化。

---

## 附录 A：本次审计的量化数据

- 记录数（`build/veg_audit_beach.log` / bake 解析）：palm 231、tree 12 733、banana 236、shrub 5 598、young palm 292、fern 44 551、monstera 1 632、elephant ear 26、heliconia 71、strelitzia 12；合计 65 382。
- 起点 150 m 内：palm 101、tree 99、banana 109、shrub 88、young 68、fern 315、monstera 14、elephant 1、heliconia 36、strelitzia 12。
- 蕨类尺寸 s：0.75–1.45（mean 1.09）；参考 frond Lf 0.75–1.25×s → 冠幅 ~1.6–2.2 m；移植卡片尺度 0.52×s×0.8–1.15 ≈ 0.4–0.6 m。
- 棕榈 H：6.8–16.7（mean 11.2）。
- canopy bake 变体：tree verts 1 390 / idx 3 210（1 070 tris），shrub 208 / 330（110 tris）。
- 草：参考 2 688 blades/64 m²；dune mask mean 0.23–0.27 → ~11–13 叶/m²；移植按 mask 采样概率 0.29–0.36 tuft/m² × 8.5 叶 ≈ 2.5–3.1 叶/m²；高度 0.23–0.71 m vs 参考 0.7–1.3 m。
- 移植三角数：`Vegetation` 528 338 tris（含 44 551 蕨 ×6 tris = 267 306）；grass 165 564 blades（idx 2 980 152 ≈ 993 k tris）。
- 图内相对亮度（同机位 ROI，只统计绿通道>红通道的叶像素）：移植叶 85 / 沙 214 = 0.40；参考叶 103 / 沙 165 = 0.62。→ 叶相对沙偏暗约 35%。
- `Canopy: 796 near tiles` 是 `g_tiles.size()`（全岛含植物的 32 m tile 数），不是每帧/当前相机实际构建数；实际构建发生在 `twCanopy::update`（`canopy.inc:334-376`）：`reach=max(65,45)*1.06+TILE*0.75≈93 m`，首帧 `budget=1<<30` 一次建完，之后每帧最多 4 个，`drop=reach+TILE≈125 m` 丢弃。
- 参考截图机位未知（`DebugViews.js` 的 `beach/surf/palms` 都对不上 `screenshot-beach.jpg`），故本报告以代码逐行为主、近似机位截图为辅。
- 日志缺失项：无 `Palm impostors` / `Impostor rig` 行（=`impostor.inc` 未被启用）。

## 附录 B：复现命令（本次使用的两条）

```powershell
$root='D:\BaiduSyncdisk\wmj_work\XJ\OSG'
$env:PATH="$root\build\verse\bin;$root\build\sdk\bin;"+$env:PATH
$env:OSG_LIBRARY_PATH="$root\build\sdk\bin\osgPlugins-3.6.5"
$env:TW_ASSET_DIR="$root\osgverse\applications\tidewater_demo\assets"
$env:TW_RES='1600x900'; $env:TW_TOD='16.2'
# beach 构图（海左/棕榈带右）
$env:TW_CAM='90,4,2.4'
Set-Location "$root\build\verse\bin"
.\osgVerse_Tidewater.exe --shot "$root\tmp\audit\vegetation\beach_refcam.bmp"
# 林下近景
$env:TW_EYE='-40,-185,12.3,-40,-235,30'
.\osgVerse_Tidewater.exe --shot "$root\tmp\audit\vegetation\forest_near.bmp"
```

截图在 `--shot` 路径后自动加 `_0.bmp`；PNG 由 `node bmp2png.cjs <in.bmp> <out.png>` 转换。
