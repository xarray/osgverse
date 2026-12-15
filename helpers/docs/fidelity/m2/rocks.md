# M1 Wave 5 — 岩石 / 杂物（Rocks + Debris + Pebbles）

> 任务：task-28（M1 岩石/杂物）。基线 `63a96436`（含 lead 的 `TW_PROF`/`TW_SKIPCAMS`/`TW_SKIPMAIN`）。
> **未 commit**（按约定留给 lead 提交）；工作树中 `rocks_debris.inc`、`rock.*`、`debris.*` 为本包新增/改动，
> `tidewater_main.cpp` 仅 2 处插入（include + build 调用），未改 `tunables.inc`（开关全部走 `TW_*` 环境变量）。
> 并行 agent 的未提交改动（water2 / taa / broadleaf / shadow 等）在验证期间同时演化，**每张截图的 exe 时间戳均已记录**。

## 0. 结论（TL;DR）

- **Rocks**：参考 `Rocks.js`/`RockGeometry.js` 的 4 形状 × 2 LOD（80/320 tris）程序化岩石，按参考 scatter 规则
  （海蚀柱碎石、岩岸巨石、崖脚 talus、山坡露头、湾端巨石群、rubble 海床石）放置 **366 实例 / 71,760 tris / 1 draw**，
  进 casters（日影+山影+云影+局部灯+雾）；`TW_ROCKS=0` 完全跳过；新增 71 个岩石碰撞圆柱。
- **Debris**：**768 件 / 59,360 tris / 2 draw**（cast 31,234 + small 28,126）：风暴线浮木 26（含根球/断枝/树皮）、
  潮线带中浮木/大枯枝 44、落棕榈叶、椰壳/椰子、贝壳/海螺、珊瑚碎块、马尾藻/海草垫、木板/浮球/绳/瓶、岩石湾卵石；
  `TW_DEBRIS=0` 回退；`TW_PEBBLES=0` 单独关闭 480 颗卵石/砾石（9,600 tris / 1 draw）。**4 draws / 140,720 tris** 总量。
- **视觉**：`-View village` 前景出现参考同位置的横卧浮木（含根球）、树枝、椰子和贝壳；`-View palms` 前景出现
  横卧浮木、长枝、椰子、贝壳/珊瑚与木板；`-View swashAbove` 沙滩上出现枯枝/木板/椰壳/小石；`-View beach`
  潮线带为贝壳/珊瑚/卵石小件（保持参考的干净湿沙，之前误加的"潮线海藻带"已移除）；headland/海蚀柱脚有乱石。
-- **指标**：2560 对拍（基线 exe 00:41 vs 当前 01:24 exe；因果隔离见同 exe A/B）：
  - `beach` 22.70 / **0.7730**（基线 23.19/0.7515）→ RMSE −0.49 / SSIM +0.0215；
  - `aerial` 33.70 / **0.3600**（35.26/0.3050）→ RMSE −1.56 / SSIM +0.055；
  - `palms` 36.45 / 0.6240（37.13/0.6272）→ RMSE −0.68 / SSIM −0.003；同 exe A/B：on 36.45/0.6240 vs
    debris off 35.93/0.6328 → **debris 使 RMSE +0.52 / SSIM −0.009**；
  - `village` 38.03 / 0.3970（36.40/0.3959）→ RMSE +1.63 / SSIM +0.001；同 exe A/B：on 38.03/0.3970 vs
    debris off 37.15/0.4058、rocks off 38.03/0.3969 → rocks 不可见（17 px），**debris 使 RMSE +0.88 / SSIM −0.009**；
  - `swashFilm` 22.80 / 0.7254（21.56/0.7071）→ RMSE +1.24 / SSIM +0.018（低机位潮线小件进入画面）；
  - `swashAbove` 39.41 / 0.4901（38.76/0.4499）→ RMSE +0.65 / SSIM +0.040。
  - 注意：01:24 exe 同时含并行 agent 的未提交 Wave-5 改动（grass/broadleaf、water/reef 等），并且 **m2-taa 的 TAA
    自 01:21:50 起默认开启**（`TW_TAA=1`；FXAA-only 回退 `TW_TAA=0`，对静态指标 SSIM +0.007~+0.03、RMSE 多数略降，
    如 village 38.44→37.47、aerial 35.12→34.75、palms 37.00→36.10）——所以 final-vs-before 不是纯本包改动，
    也更不是纯 rocks/debris；**因果隔离看同 exe 的 `TW_DEBRIS=0` / `TW_ROCKS=0` A/B**（village/palms 见上）。
    01:09 的 after-* 则是 FXAA-only、无 TAA 的 exe。
  - **原因**：参考的浮木/杂物是逐件随机撒点 + 扫描 GLB 形状，本包只能按规则+逆投影"相似位置"复刻；新增物体的位置/
    形状/颜色与参考像素并不逐件对齐，所以"加了参考里有的东西"在逐像素 RMSE 上会小幅变差（详见 §5）。
    静帧 `palms/village` 视觉内容显著更接近参考（前景浮木/贝壳/椰壳/树枝从无到有）。
- **性能**：2560 稳定帧率（final 01:24 exe）`beach 38.0 / palms 43.7 / swashFilm 42.0 / swashAbove 44.5 / aerial 40.3 /
  village 41.0`（01:09 exe 上 beach 42.7 / palms 45.6 / swashFilm 44.2 / swashAbove 45.0 / aerial 42.5 /
  village 40.8）；基线 38.2 / 41.2 / 40.8 / 44.2 / 29.8 / 39.2 → 无回归（并行负载 ±3 fps；village 一次 31.9 是并发离群，
  复测 40.8~41.0）。1280 的 `TW_DEBRIS=0`/`TW_ROCKS=0` A/B fps 落在 ±3 fps 噪声内（如 beach on 42.9 / debris-off 39.5 /
  rocks-off 40.2 / pebbles-off 44.2，无法分离出可靠增量；village 有一次 31.9 是并发 build/shot 造成的离群，复测 40.8）。
  新增 `osg-render` 约 +0~1 ms（beach 22.3 ms、village 22.7 ms，`TW_PROF=1`）。
- **960 确定性**：`--shot` 两次运行 BMP SHA256 完全一致（before `9CF7D410…C540`，01:09 exe `5C59DC31…46BA`，
  01:24 exe `3D835154…C53C`；
  默认画面 hash 变化 = 新增岩石/杂物，符合预期）。

---

## 1. 改动清单（文件:行）

| 文件 | 内容 |
|---|---|
| **新建** `osgverse/applications/tidewater_demo/rocks_debris.inc`（~2.2k 行） | 全部 rocks/debris/pebbles 的几何、放置、状态与节点；namespace `twRocksDebris` |
| **新建** `osgverse/assets/shaders/tidewater/rock.vert` / `rock.frag` | 岩石材质（程序化 triplanar 岩石 + 参考 TerrainShading 分区） |
| **新建** `osgverse/assets/shaders/tidewater/debris.vert` / `debris.frag` | 杂物材质（stone/coconut/weed/shell/coral/frond/drift/plank/hard 9 类） |
| `osgverse/applications/tidewater_demo/tidewater_main.cpp:2492` | `#include "rocks_debris.inc"`（colliders.inc 之后、player.inc 之前） |
| `tidewater_main.cpp:3759-3771` | 在 `nonCasters` 组装之后：`twRocksDebris::build(want("rocks"), want("debris"))`，rock/debris-cast → `casters`，debris-small/pebble → `nonCasters` |

**未改**：shaderlib / shadow_map / post / ocean / reef / terrain / vegetation / village / wood / prop / boat / player /
shell / audio / fish；未改 `tunables.inc`。`gen/tw_gen_terrain.h` 与 main 的 mask 修正是 lead/并行 agent 在本任务期间
提交到工作树的（见 §5.1），不是本包改动。

关键函数（`rocks_debris.inc`）：
- `coastProx():507`、`rockProxy():521`（rock mask 代理）；`placeRocks():582`；`emitRocks():756`
- `emitTube():804`、`emitBlob():878`、`emitDriftLog():910`、`emitBranch():1089`、`emitPlank():1130`、`emitFrond():1189`、
  `emitWeedMat():1266`、`emitCoral():1308`、`emitCoconut():1344`、`emitShell():1361`、`emitStone():1372`、`emitRope/emitFloat/emitBottle:1382/1401/1414`
- `dClear():1458`（避让）；`emitWrackItem():1536`；`placeWrack():1693`；`placePalmLitter():1761`；`placeCoves():1826`；`placePebbles():1866`
- `makeRockStateSet():1922`、`makeDebrisStateSet():1932`；`build():1964`
- `rock.frag`: `rdTriFbm:30`、`rdPerturb:39`、`main:56`；`debris.frag`: `main:34`，kind 分支 `52/78/94/108/126/139/154/172`。

---

## 2. Rocks（P0）

### 2.1 形状
- 直接移植参考 `terrain/RockGeometry.js`：icosphere（subdiv 1 = 80 tris，subdiv 2 = 320 tris）× 随机断裂平面
  （4 风格：boulder 10 面 / block 13 面 / slab 11 面 / spire 12 面，`cut`/`soft`/`rough` 同参考）、椭球比例、
  3D 值噪声 fbm、底部压平、顶点 cavity AO、面积加权法线；缓存在 `g_rockBase[4][2]`。
  参考有 near(1280 tris@≤60m)/far(320 tris) 两套 LOD + 每帧重分桶；port 因预算和"单合并 draw"取了
  **high=320 tris / low=80 tris（size<1.3m）**，无逐帧 LOD 切换（1 个合并 mesh，1 draw）。
- 参考实例随机尺寸 0.6–4.3m、随机 yaw/tilt/贴地法线对齐、按最低地面下沉；均按参考公式实现（`addRock`）。

### 2.2 放置（参考 Rocks.js `_place`，参考坐标）
- **海蚀柱碎石**：10 个 `SEA_STACKS` 周围 `d=r*(0.9..2.3)`；参考 count=6+r*1.2、3 倍尝试（约 200 块），port 缩为
  `count=3+r*0.4`、2 倍尝试（≤24/stack）→ **95 块**（stack 类别）。
- **网格扫描**（x -640..640, z -880..330, step 2.2）：岩岸带 `h<3.5` 巨石场（cluster noise 成簇，bay 区 ×0.35）、
  `talus`（r>0.35 且 slope<0.75）、山坡露头（r<0.35, slope 0.25–0.9, h>6）→ shore 56 / talus 17 / outcrop 80。
- **湾端巨石群**（参考：左右各 3 组 anchor + 卫星石，x -195..-135 / 145..205, z -70..20）→ bay 53。
- **海床碎石**：rubble mask>170、h -10..-2，0.10 概率 → seabed 65。
- 避让：footpaths + boardwalk（`pathDist`）、pier、spawn、reef、collider boxes（村屋/道具/栈道）、湾内沙滩净空区
  （x -125..155, z -40..125, h>-1.2）、岩石间 2.5m 网格间距；`blocked` 规则同参考。
- **合计 366**：stack 95 / shore 56 / talus 17 / outcrop 80 / bay-end 53 / seabed 65，**71,760 tris**。
- 参考在 `Rocks` 里对 `size>=0.9 && top>-0.3` 的出水岩石加碰撞圆柱；port 通过 `twColliders::addCylR(...,"rock")`
  加 **71 个**（玩家可撞岩石；`TW_COLLIDERS=0` 时 collider 列表为空，不受影响）。

### 2.3 材质（`rock.frag`）
- 参考 `TerrainShading.js terrainRockSurface()` 的程序化版本：3 尺度 triplanar fbm（大块 12m / 板 3.6m / 粒 0.9m），
  层理条带（沿高度 warped）、节理、雨痕、干面地衣（pale/orange）、高处长苔、飞溅带黑带、潮间带藤壶/藻类、
  水下珊瑚藻、湿区变暗变亮；接触地面处混入 sand/soil（按顶点 contact + sand splat）+ 接触 AO。
- 法线：`rdPerturb`（参考 `terrainPerturbNormal` 的 Mikkelsen surface-gradient，含 55° 限幅/退化淡出）。
- 光照：`sampleShadow`（3 级联+云影/hill shadow 折入）、`twSkyAmbient`、`sunColor*ndl/π`、`twGroundBounce*twCloudShadow`、
  湿面高光、`twLocalLights`（夜里村庄灯/手电）、`twFog`。`vColor.rgb` = 每块 tone；`uv0=(seed, contact, sand, AO)`。
- `GL_CULL_FACE OFF`（第一版未逐一验证 winding，保守双面；实体闭合无视觉问题）。
- **TW_ROCKS=0**：`build()` 里不建节点、不打印实例（打印 `rocks: TW_ROCKS=0 (skipped)`）；debris 仍会用隐式
  rock 位置避让（避免杂物压在"本应存在的石头"上）。

### 2.4 可见性（几何+投影分析，见 `tmp/m2/rocks/vis.cjs` / `sim_rocks_proxy2.cjs`）
- `beach`：可见 rock ≈ 78 块，94% 在海蚀柱/海岬脚（320..330m 远，屏幕边缘）；A/B 只改 **88 px**（y 273–289），
  因为参考的"海蚀柱/岬角"主体是地形 heightfield（port 已有），本包补的是脚下乱石；变化小但方向正确。
- `swashAbove`：rock 214 px（y 17–58，西侧海蚀柱/海岬脚的上缘）；`aerial`：山脊露头/海蚀柱碎石散在，
  A/B 与指标受并行改动影响，视觉上是树冠间的零星露头；`village`：rock 17 px（村后山坡露头基本被树冠遮挡）。
- 自定义机位 `tmp/m2/rocks/rock-cove.png`（ref (-140,-20) 看西湾端）可看到湾端巨石 + 岩岸卵石；**湿区/飞溅带偏黑**
  （见 §5.2）。

---

## 3. Debris（P0/P1）

### 3.1 形状（参考 `debris/DebrisShapes.js`）
- **driftLog**：沿轴 tapered + 弯曲 + 螺旋凹槽（flute）+ 节疤 + 端部锥形断口 + 0–2 断枝 stub + 可选根球
  （5–8 条根从端部放射扎入沙中）；radial 9/7、rows 6–14；贴地（两端地面取 min）+ 下沉 0.15–0.32。
- **branch/twig**：贴地曲线管 + 0–2 侧枝（参考 radius/长度分布）。
- **coconut/husk**：icosphere(1)（80 tris）椭球；husk 用 subdiv 0（20 tris）压扁；age/husk 参数进 shader。
- **shell/conch**：压扁椭球（clam）或更厚 raised 椭球（turban），param = hue(+1)。
- **coral**：细枝鹿角（主枝 7–19cm + 1–3 侧枝，radius 1–2cm），bleach 0.6–1.0（与参考 `coralPiece` 一致）。
- **frond**：rachis ribbon（9 段）+ 8 对下垂小叶（每片 2 个三角 quad），按地面起伏贴地，dry 0.35–1.0。
- **weedMat/seagrass**：1–3 条贴地波浪带（宽 0.3–0.55R，长 2R·aspect），干湿参数进 shader。
- **plank**：6 面盒体，沿地面倾斜，可选 residual paint + 彩色 tint；flip-flop 复用为小扁板。
- **rope**：7 点螺旋/缠绕管；**float**：浮球（icosphere 1，彩色）；**bottle**：4 段细管。

### 3.2 材质（`debris.frag`，参考 `NatureMaterial.js`）
- 9 类 kind：0 stone（basalt/grey/limestone/ochre + 孔/石英脉 + 湿藻膜）、1 coconut/husk（青→棕→灰 + 纤维）、
  2 weed（金褐→黑 + 漂白 + 叶脉 + 气囊）、3 shell（白/奶油/粉/橙 + 肋/生长纹/螺旋）、4 coral（漂白多孔 + 藻染 + 珊瑚头沟槽）、
  5 frond（橄榄→稻草→棕 + 平行脉 + 中肋）、6 driftwood（银灰/暖斑 + 顺纹 + 裂纹 + 树皮残片）、
  7 plank（木纹 + 剥落漆）、8 hard（绳/浮球/瓶，tint 颜色 + 绳股）。
- 光照同 rocks：`sampleShadow`/`twSkyAmbient`/`twGroundBounce*twCloudShadow`/`twLocalLights`/`twFog`；顶点 alpha = 接触 AO
  （`contactAo`，参考 `_bakeContact`：离地 <0.14m 的侧面/底面压暗至 ~0.62）。
- 所有杂物 **cast 与否**：cast mesh = 浮木/大枯枝/椰/木板/海湾石≥0.2m；small mesh = 贝壳/海螺/珊瑚/细枝/海藻/落叶/小石/绳/浮球/瓶
  （对应参考 "wood 是唯一 shadow caster，hard + 大自然件随 wood 的 draw range 进 shadow" 的简化：本包让全部 wood+椰+大石
  进 casters，small 只接收）；`TW_DEBRIS=0` 两个 mesh 与 pebbles 都不建。

### 3.3 放置（参考 `DebrisPlacement.js`）
- **风暴线浮木**（`_logs` 前半）：候选 h 1.9–3.2、sand>0.55、x -190..190/z -95..-20，shuffle，沿下坡方向外移 2m，
  沿等高线 ±0.45rad；len 2.6–6.4m，r0 0.16–0.32m，42% 带根球；**26 根**。同时加 `log` 碰撞盒（可跨过）。
- **潮线带中浮木/大枯枝**（`_logs` 后半）：h 1.3–2.0 → 外移 2m；len 1.1–3.1m，r0 0.06–0.14m；50% 短树干、50% 大枯枝；
  **44 根**（其中优先中央沙滩 x -10..85，保证 swashAbove/village 可见）。
- **参考位置 hero 件**（逆投影自参考静帧）：`village` 前景浮木 (63.5,-72.5)/(67,-74)/(69.5,-75)、短木 (67,-77)、
  枝 (62.5,-71.5)；`palms` 前景长枝 (-39.5,-70)、细枝 (-38.5,-60.5)、小枝 (-33,-63)。若与既有障碍冲突则跳过。
- **棕榈下**（`_palmLitter`）：用 port 的 `g_palms`（233 株参考 scatter 记录）；`open=max(sand,path,dv<75)`；椰子（顺坡
  滚落 0.45–2.25m 聚簇）、椰壳、落叶（径向 0.5m 起、2.4–4.0m，避开 path/岩石/已有件）；共 86 椰 / 45 壳 / 46 叶。
- **wrack 线**（`_wrack`）：0.5m 网格扫 x -200..200/z -90..-25、h 0.3–2.6、sand>0.5；hLine=1.5+0.22·noise(19) 高斯带
  ×patch(noise 8.5)、storm 线 2.15+0.25·noise(31)×0.6、swash 带 0.35–1.15；按参考概率表（conch/scanBranch/twig/coral/
  pumice/shell/coconut/husk/rope/float/litter/plank/stone）+ **海藻垫/海草带（仅 wrack 线，任务要求，参考 P 表里没启用）**；
  采样后沿下坡外移 2m。结果：wrack 388 件 + weed 32 + 部分椰/壳/珊瑚/木/石合计 ~420；贝壳/珊瑚/卵石在潮线带随机散落。
- **岩湾卵石**（`_coves`）：h -0.35..2.6、rockProxy>0.3、slope<0.55、dv<320；0.10–0.44m 石块 → **69 块**
  （其中 ≥0.2m 进 casters）；cove 区被 rock/occupancy 大量拒绝，所以数量低于参考。
- **卵石/砾石/贝壳小件**（`_PebbleField` 的静态版）：wrack 带 + swash + 干沙稀疏场（x -190..190/z -92..-35, h 0.35–2.9，
  sand>0.45），size 1.8–7.3cm，icosphere(0)（20 tris）；另在湾端/岩岸石头周围散 3–6 颗；→ **480 颗 / 9,600 tris / 1 draw**
  （进 nonCasters，不投影；`TW_PEBBLES=0` 关闭）。参考是相机跟随 4m cell（20–25m 内高密度）；port 用固定 wrack 带 +
  岩石周围，近景数量少于参考（village A/B 只改 24 px，palms 220 px）。
- **避让**（`dClear`）：footpaths + boardwalk 折线、pier、spawn、collider boxes/cylinders（含 stairs/porch/stoop 0.9m pad、
  boardwalk/pier 0.4m、walkable 0.3m）、岩石（size*0.8+0.15）、棕榈干（0.33+r）、已放置件（2m 网格 occupancy，
  spacing 0.55–3.5 按类型）、`logClear` 沿轴 5 点采样。
- **TW_DEBRIS=0**：跳过全部 debris/pebble 放置与节点（日志 `debris: TW_DEBRIS=0 (skipped)`）；**TW_PEBBLES=0**：
  日志 `2 draws (TW_PEBBLES=0)`。

### 3.4 计数/预算（当前 01:24:15 exe）
`debris: 768 items (logs 26+44, coconuts 86, husks 45, fronds 46, wrack 420, weed 32, cove stones 69),
59,360 tris (cast 31,234 / small 28,126), 2 draws + pebbles 480 (9,600 tris)`；
rocks `366 / 71,760 tris / 1 draw`；**总计 140,720 tris / 4 draws**（预算 ~150k / 少量 draw）。
`logs 26+44` 中 44 含 8 个 hero 件（5 木 + 3 枝）；cast 的 70 个 logs/branches 来自 hero + 随机中浮木/大枝（wrack 的 scanBranch
计入 "wrack" 而不计入 mid）。**注**：实际 `g_nMidLogs` 把 wrack 的 scanBranch 已经改为 `g_nWrack`，但日志中"casters: 70
logs/branches"为近似值（hero+mid+scanBranch 合计），仅作参考。

---

## 4. 验收证据

所有文件位于 `tmp/m2/rocks/`。基线 `before-*` 拍于 **exe 00:41:23**（tw 未含本包；`after-*` 拍于 **exe 01:09:39**，
`after3-*`/`final-*` 拍于 **exe 01:24:15**，两者之间含并行 agent 的 Wave-5 未提交改动：grass/broadleaf、TAA、water/reef 等）。

### 4.1 2560×1267 对拍（ref 静帧 `tmp/refstills/ref-*.bgra`；`tools/ref_capture/compare.mjs`）

| view | before（00:41 exe）full RMSE/SSIM | after（01:09 exe） | final（01:24 exe, 当前） | 说明 |
|---|---|---|---|---|
| beach | 23.19 / 0.7515 | 22.79 / 0.7531 | **22.70 / 0.7730** | fg 8.51→9.12（+0.61，潮线小件），fg SSIM 0.759→0.787；full −0.49/+0.0215 |
| palms | 37.13 / 0.6272 | 35.70 / 0.6152 | **36.45 / 0.6240** | 当前 exe 上 debris off=35.93/0.6328 → debris +0.52/−0.009；仍好于基线 RMSE |
| swashFilm | 21.56 / 0.7071 | 22.41 / 0.6998 | **22.80 / 0.7254** | +1.24/−0.007 的 RMSE/SSIM 反向：SSIM +0.018（低机位进画小件） |
| swashAbove | 38.76 / 0.4499 | 38.72 / 0.4445 | **39.41 / 0.4901** | RMSE +0.65 / SSIM +0.040（并行改动 + 顶部海蚀柱脚乱石） |
| aerial | 35.26 / 0.3050 | 34.75 / 0.3227 | **33.70 / 0.3600** | RMSE −1.56 / SSIM +0.055（并行改动为主） |
| village | 36.40 / 0.3959 | 37.47 / 0.3845 | **38.03 / 0.3970** | 当前 exe debris off=37.15/0.4058 → debris +0.88/−0.009；同 exe 下并行改动已 +0.75；SSIM 略高于基线 |

> 当前 exe 的隔离 A/B（`TW_DEBRIS=0` / `TW_ROCKS=0`，同一 01:24:15 exe）：
> - village：on 38.03/0.3970，**debris off 37.15/0.4058**，rocks off 38.03/0.3969 → rocks 不可见（17 px），debris 可见但
>   使 RMSE +0.88 / SSIM −0.009；
> - palms：on 36.45/0.6240，**debris off 35.93/0.6328**，rocks off 36.43/0.6241 → debris 使 RMSE +0.52 / SSIM −0.009。
> 即：在**同一 exe** 下，逐像素指标上"加杂物"小幅变差（RMSE +0.5~0.9、SSIM −0.009），原因是参考的每件杂物都是
> 固定随机种子+扫描 GLB，本包只能用参考规则+逆投影近似位置；参考静帧里没有本包新增件的像素位置无法对齐。
> **视觉内容（浮木/贝壳/椰/枝）从无到有，更接近参考。**

### 4.2 A/B 像素差（1280×633，同一 exe 01:09:39；`diff.cjs`，Δ>4/255）

| view | `TW_ROCKS=0` | `TW_DEBRIS=0` | `TW_PEBBLES=0` | 日志 |
|---|---|---|---|---|
| beach | 88 px（0.01%，bbox y 273–289） | 453 px（0.06%，y 382–467 潮线带） | 176 px（0.02%） | `rocks: TW_ROCKS=0 (skipped)`；`debris: TW_DEBRIS=0 (skipped)`；`2 draws (TW_PEBBLES=0)` |
| village | 17 px（0.00%） | **21,760 px（2.69%，bbox 全屏 y 214–573，含浮木投影）** | 24 px（0.00%） | 同上 |
| swashAbove | 214 px（0.03%，y 17–58 海蚀柱脚） | **6,241 px（0.77%，y 18–632）** | 220 px（0.03%） | 同上 |

A/B 图：`ab-{view}-{on,norocks,nodebris,nopeb}.png`；日志：`ab-*.log`；rock 特写：`rock-cove.png`
（ref (-140,-20)→(187,-27)，可见湾端巨石 + 岩岸卵石；湿区偏黑，见 §5.2）。`rock-cove.log` 计数一致。

### 4.3 960 确定性
`--shot`（默认 hero 机位，960×540）两次运行 BMP SHA256：
- before：`9CF7D41046EE7E32913C5E00FE279DD896AF520EBA06AD8BCD19C7C88451C540`（a == b）
- 01:09 exe：`5C59DC3179341A22C6F740CEBD85E27F31FF2441B49F8D87CB26D661EAA446BA`（`after-960a` == `after-960b`）
- 01:24 exe（当前）：`3D835154AE712FD975A03B7DE9A87512AFCCDB17C1247584F9720D2C8C65C53C`（`final-960a` == `final-960b`）
- 默认画面 hash 变化（9CF7…→5C59…→3D83…）符预期（前景岩石/杂物 + 并行改动进入画面）。

### 4.4 2560 fps 与 `TW_PROF=1`
| view | before 稳定 fps | after/final 稳定 fps | `prof ms/frame`（osg-render） |
|---|---|---|---|
| beach | 38.24 | 42.67（01:09）/ 40.24（重测）/ 38.04（01:24） | 23.75（01:24；并行负载） |
| palms | 41.17 | 45.55（01:09）/ 43.73（01:24） | 22.11（01:09） |
| swashFilm | 40.81 | 44.22（01:09）/ 41.97（01:24） | 23.26（01:24） |
| swashAbove | 44.22 | 45.02（01:09）/ 44.47（01:24） | 22.61（01:24） |
| aerial | 29.77 | 42.52（01:09）/ 40.28（01:24） | 23.23（01:24） |
| village | 39.20 | 31.94（离群）/ 40.82（重测 01:09）/ 40.99（01:24） | 22.70（重测 01:09） |

`TW_PROF=1` 显示新增成本主要落在 `osg-render`（+~0–1 ms）；A/B 1280 fps：village on 43.6 vs debris-off 44.6 vs rocks-off 37.1
（噪声主导）；beach on 42.9 vs debris-off 39.5 / rocks-off 40.2；swashAbove on 41.1 vs debris-off 43.1 / rocks-off 44.6。
结论：**在并行负载噪声范围内，没有可测的帧率回归**；一次 village 2560 的 31.9 是并发 build/shot 造成的离群（复测 40.8）。

### 4.5 截图与文件
- 2560：`before-{beach,palms,swashFilm,swashAbove,aerial,village}.png`；`after-{beach,palms,swashFilm,swashAbove,aerial,village}.png`
  （01:09 exe）；`after3-{village,palms}.png`（01:24 exe）；`final-{beach,swashFilm,swashAbove,aerial}.png`（01:24 exe）。
- 并排对比图：`cmp-before-*.png`、`cmp-after-*.png`、`cmp-final-*.png`；JSON：`before-*.json`、`after-*.json`、`after3-*.json`、`final-*.json`。
- 1280 试验图：`t1-*`…`t4-*`、`ab-*`、`rock-cove.png`；局部放大：`crop-*`。
- 分析脚本（tmp，不入库）：`probe_*.cjs`（地形/掩码/坐标）、`sim_rocks*.cjs`（参考 scatter 模拟与计数/可见性）、`vis.cjs`、
  `proj*.cjs`/`inv_*.cjs`（投影/逆投影）、`diff.cjs`、`sum*.cjs`、`samp*.cjs`。

---

## 5. 未完成 / 风险 / 诚实说明

### 5.1 地形 mask 相关（已由 lead/并行 agent 在本任务期间修复；记录供核对）
- `gen/tw_gen_terrain.h:822`：rock 平面对 `0..1` float 直接 `jsRound` 未 ×255 → 缓存 raw 中 rock 平面只有 0/1，
  `twTerrain::mask(MASK_ROCK)` 最大 0.004；lead 已改为 `*255`（工作树）。**但** `build/verse/bin/gen_cache/s7/terrain/terrain_2048.raw`
  仍是旧缓存（0/1），除非删缓存或 `TW_GEN=1` 重烘，运行时 rock mask 仍≈0。本包因此用
  `rockProxy = max(真 mask, 沙 mask+坡度+近岸代理)`，两种缓存下都能工作（真 mask 修好后自动接管）。
- `main:910-915` `createTerrain()` 把 local x 传给参考坐标的 mask 平面（镜像错位），lead 已改为 `twWorldX(x)`。
  本包放置全程用**参考坐标**直接调 `islandHeight(twWorldX(rx), rz)` 与 `twTerrain::mask(m, rx, rz)`，不受该问题影响。
- 本包**没有**改 terrain/gen/terrain_data；rock 代理公式在 `rocks_debris.inc:507-530`，如 terrain owner 后续重烘
  rock mask 可把 `rockProxy` 简化为 `max(mask, proxy)` 直接保留现状即可（已如此）。

### 5.2 岩石
- **湿区/飞溅带偏黑**：`rock-cove.png` 里湾端石头与岩岸卵石在水线附近接近黑色（basalt + wet ×0.55 + splash/algae 叠加）。
  参考的礁石/湾石是偏深灰褐仍可读。六个验收机位里这些石头很小（beach 88px、swashAbove 214px），影响有限；若重拍
  `tCove/tStacks` 等近景需要调亮（建议：wet `0.55→0.68`，albedo 在 h<1.2 处限制下限）。
- **参考 LOD 未做**：参考 near 1280 tris / far 320 tris + 60m 切换 + 每帧重分桶 + frustum cull；port 单 mesh 单 LOD
  （80/320 tris 按尺寸），整块常驻绘制（72k tris 面数、1 draw；fps 未回归，但远处/屏外仍在提交）。
- **数量低于参考**：stack 95（模拟参考约 200+）、cove 69、shore 56；talus 17 / outcrop 80（受 rock 代理阈值影响，
  参考实际数量未知）。如果 rock mask 重烘后 `rockProxy` 更接近参考，数量可能变化（当前 `max()` 会偏向更大的值）。
- **bay-end 石群**在 6 个验收机位里基本在视野外（beach 的 hFOV 半角 50°，湾端在其侧后），只有 `rock-cove` 自定义机位能看清；
  参考里同样如此（ref-beach 两侧看到的是远处岬角/海蚀柱）。
- 山影/云影/局部灯：rock/debris 都走 `sampleShadow`（含 hill shadow + 云影折入）与 `twLocalLights`；没有单独 A/B 阴影图
  （夜间/低太阳机位未拍）；建议 lead 在最终夜景/`tLowSun` 抽查。

### 5.3 杂物
- **逐像素 RMSE 小幅变差（village +0.88、palms +0.52，同 exe 隔离 A/B）**：见 §4.1 说明。参考的浮木/杂物是
  参考自己的随机种子+扫描 GLB（`dead_quiver_trunk/branch_01/02`、`lambis_shell`）+ 精确碰撞/避让；本包全程序化、
  位置为规则近似+8 个逆投影 hero 件。**若要进一步压 RMSE**：把 `palms/village` 前景随机木/枝密度减半、或只保留 hero 件并
  接受更空的沙滩；本包选择"内容更接近参考"（P0 可辨识）而非"像素 RMSE 最优"。
- **参考 `ref-swashAbove` 前景的"两根浮木"其实是冲浪板+桨**（`Props.js` 沙滩道具，`crop-ref-swashAbove-logs.png` 可见：
  灰蓝板 + 红蓝板 + 两支桨），不在 `Debris.js` 里；port 的 `props.inc` 没有冲浪板，本包也没有加（不是 rocks/debris 范围，
  且属于 Props 扫描/程序道具）。swashAbove 前景的"横卧"观感因此仍弱于参考。
- **浅水石头**：参考 `ref-swashAbove` 左下浅水里的深色石是 `Reef.js` 的 `bayBoulder`/`bayRock`（`m1-water2` 的 reef 范围），
  不是 `Rocks.js`；本包的 `seabed` 只覆盖参考 Rocks.js 的 rubble 斑块（2–10m 深，65 块），在 swashAbove 多数离屏/很小。
- **参考未放置海藻**：`DebrisPlacement._wrack` 的 P 表里没有 `weed`/`grass`（`_wrackItem` 的 case 是死代码）；本包按任务
  要求只在 wrack 线加了 32 件马尾藻/海草垫（dry 0.25–1.0），潮线带不加（第一版曾在 swash 加海藻，`beach` 前景出现
  黑色条带，已移除；`t1-beach` → `t3-beach` 对比可见）。
- **未做 P2 村落杂物**（crates/barrels/traps/tyres/board piles/skiffs/firewood/wheelbarrow/dry-stone walls）：port
  `props.inc` 已有扫描的 crate/trap/barrel 簇（`twBeach::add`/`Clutter`），本包没有重复；参考里村落杂物多数在屋后/
  棚边，6 个验收机位里基本不可见。
- **碰撞**：只给 26 根大浮木（含 hero 木）+ 71 块岩石加了 collider（`twColliders::addBoxR/addCylR`）；中等浮木/枯枝/
  木板/石块/杂物无碰撞（玩家可穿过）；参考对 r>0.1 的木材也加 collider。`colliders.inc` 未改。
- **小件投影**：small mesh 不投影（参考也是小件不投影）；cast mesh 的 70 个 logs/branches + 椰/板/大石进 3 级联 shadow
  pass（shadow depth 额外 ~31k tris ×3）。fps 未见回归，但远处（>420m）石头/浮木不会被级联覆盖仍会进 shadow pass（无视觉错）。
- **pebbles**：静态分布，参考为相机跟随 20–30m 高密度场；本包在 6 机位近景只改 24–220 px，近景"砾石/贝壳碎"密度
  低于参考（参考还有 terrain albedo 的贝壳/砾石层，port 已有）。
- **TW_ONLY**：本包节点按 `want("rocks")`/`want("debris")` 建；`TW_ONLY=terrain` 等隔离时会跳过；默认 `all` 正常。
- **并发**：`tidewater_main.cpp` 期间被 water2/taa/broadleaf 改过；本包只加 2 处（include 2492、build 块 3759-3771），
  最后构建 01:24:15 绿；若后续 main 再被改写，按这两处锚点重新合并即可（`#include "rocks_debris.inc"` 必须在
  `colliders.inc` 之后；build 调用必须在 `createPalms()` 之后、`createShadowMaps` 之前——当前在 `opaque->addChild(nonCasters)` 之后，
  满足）。

## 6. 复现

```powershell
# build (also syncs shaders)
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 2560 验收（-View 可选 beach/palms/swashFilm/swashAbove/aerial/village）；-ExtraEnv 开关
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/rocks/final-beach -Res 2560x1267 -View beach -ExtraEnv "TW_PROF=1"
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m2/rocks/final-beach.bmp_0.bmp --json --json-out tmp/m2/rocks/final-beach.json --out tmp/m2/rocks/cmp-final-beach.png
# A/B
... -ExtraEnv "TW_ROCKS=0" | "TW_DEBRIS=0" | "TW_PEBBLES=0"
# 960 确定性（两次）
... -Res 960x540   # 比较 .bmp_0.bmp 的 sha256
# 调试机位（湾端巨石）
... -View "" -Eye "140,-20,3,187,-27,1"
```
日志关键行：`[Tidewater] rocks: 366 instances (...) 71760 tris, 1 draw, casters`、
`[Tidewater] debris: 768 items (...) 59360 tris (cast 31234 / small 28126), 2 draws + pebbles 480 (9600 tris), casters: ...`。
