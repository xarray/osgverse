# Tidewater 参考实现 vs C++/OSG 移植：村落 / 码头 / 摊位 / 道具 / 材质 审计

> 只读审计。没有改源码、没有重编译、没有提交。本文件与 `tmp/audit/village-props/` 下的截图是唯一写入。
> 代码标识符与文件路径保留英文；参考路径统一相对仓库根 `reference/…`，移植路径统一 `osgverse/applications/tidewater_demo/…`。

---

## 0. 结论摘要（给计划用）

1. **几何骨架是好的，材质/数据通道是坏的。** 村落的房屋/棚屋/码头/栈道几何大量已做到“逐三角形对齐”（见 §2），
   但参考把“细节”主要放在 **14 张 GPU-bake PBR 贴图（45.4 MB = 43.3 MiB）＋7 个 material shader＋per-vertex
   `vdata`** 里（`TextureBaker.js:574-584`、`VillageMaterials.js:124-683`、`GeoBuilder.js:11-12,548-691`）；
   移植把这一整层换成了 **per-vertex tint + 78 行程序化噪声**（`village.inc:20-22`、`wood.frag:10-77`），
   `vdata`（seed/paint/pattern/weather）在 bake 时被直接丢掉（`village.inc:86-97`、`gen/tw_gen_village.h:873-885`）。
   标题帧里 **≥50% 的像素**（前景栈道、S1 小屋、Joe 摊、码头）都由这套材质覆盖 ⇒ **P0**。
2. **缺失资产比 README 承认的更严重。** 缺的不只是 `props_atlas_a.raw`/`signs_2048x1024.raw`/`props_catalog.txt`：
   - 没有 catalog/meshes ⇒ `twScan::load()` 返回 0，Joe 摊上的 **9 个 photo-scan 道具（≈23.5k tris）全部消失**，
     其中两摞木箱在起始相机前 **约 3.3 m**（参考 `FishStand.js:316-321` 的 `place(-1.85,0,0.25)` 等）；
   - 且 `twScan::DIR` 写死成 `D:/OSG/...`（`props_scene.inc:490`），**即使把资产放回 `TW_ASSET_DIR` 也仍然加载不到**
     （实跑日志：`props_catalog.txt missing in D:/OSG/...`，`build/audit_vp_stall2.log`）；
   - 参考的手绘招牌/黑板/秤盘只靠 `signs.png`（`StallKit.js:35-40`，上游 2048×1024 RGBA，222 KB），现在走 204 灰的
     neutral fill（`textures.inc:671-710`）⇒ Joe 摊招牌是“灰蓝底+黑斑”，不是参考的深绿底奶油字（`wet2_stall.png`）。
3. **footprint 过滤掉了参考静态家族的 45.5%。** 用参考自己的 `tools_gen_village.mjs`（临时插桩，不改仓库）测得：
   参考村落全部静态几何 **137,656 tris**；现有 bake 只保留 **75,073**（54.5%）。分区：pier 32,454 / main boardwalk 4,898 /
   plaza 563 / market stall 2,367 / beachProps 11,167 / villageProps 7,357 / houses+sheds+boathouse(+2 side walks) 78,850。
   Pier/boardwalk/Joe 摊/S1/beach props 由移植另建，**但广场市场摊、广场长椅/路灯/木桶、villageProps、沉船、Chandlery 没有替代品**；
   同时有 **≈6,025 tris 的 beach/village props 既被保留在 bake 里、又被 `props_scene.inc` 重建**（重复/叠面，§3.3）。
4. **S1 的精确几何被“生成后丢弃”。** `gen/tw_gen_village.h:4264-4266` 把 S1 从 footprint 列表里排除（丢几何），
   改用 `props.inc:802-923` 的手搓简版（无门、只有正面有 batten、窗/窗帘/浮标/栏网等不全）。而 S1 是标题帧左侧最近的一栋房子
   （起始眼距约 19 m）。**这是最便宜的一处高价值修复（S）。**
5. **跨域但同画面：植被没有避开村落。** 参考 `Vegetation.js:31-53` + `Scatter.js:14-64` 用 Village 的
   footprints/paths 做 obstacleClear=2 m 避让；移植的生成器显式 `footprints: []`（`gen/tw_gen_veg.h:13-17`），
   所以广场/摊前/栈道边全是草（`village_street.png`、`stall_customer.png`）。建议与 vegetation 审计合并修（M）。
6. **夜景/动画是另一层。** 参考村落有 `lights[]`（`Village.js:754-758`，由 `App.js:234-235` 的 `addVillageLights` 使用）、
   玻璃 emissive（`VillageMaterials.js:486-515`，`frame.night`）、招牌/灯笼摆动（`Village.js:622-752`、`Pier.js:333-380`）。
   移植没有 local lights，`lights` 在生成器里被直接丢弃（`gen/tw_gen_village.h:4260-4274`），白天看也算细节债，夜景则完全黑窗。

**推荐顺序（详见 §5）**：先 P0a 资产 + 缺件 + 去重（S/M，1–2 天量级），再 P0b 材质系统（L，1–2 周量级），
最后 P1/P2（栈道/摊位几何、net、Chandlery、夜景/动画、植被避让）。**#1 推荐 = 村落/码头材质系统**（见 §4），
它是“好多细节没复刻到位”的主因；但如果计划要“先让用户马上看到变化”，P0a 的 signs/props/S1/广场摊是 1–2 天就能验收的一批。

---

## 1. 方法与证据

### 1.1 代码阅读
- 参考：`reference/src/world/Village.js`、`world/village/{Buildings,GeoBuilder,TextureBaker,VillageMaterials,Boardwalk}.js`、
  `world/Pier.js`、`world/Props.js`、`game/{FishStand,StallKit,Chandlery}.js`、`world/Vegetation.js`、`world/vegetation/Scatter.js`、
  `tools_gen_village.mjs`（oracle）。
- 移植：`village.inc`、`props.inc`、`props_detail.inc`、`props_scene.inc`、`textures.inc`、`gen/tw_gen_village.h`、
  `gen/tw_gen_veg.h`、`tidewater_main.cpp`、`assets/shaders/tidewater/{wood,prop}.{vert,frag}`。

### 1.2 量化“丢了什么”（参考 oracle 插桩）
在 `%TEMP%` 里复制 `reference/tools_gen_village.mjs`，只把 OUT/SRC 改为绝对路径并加计数（未改仓库文件），
按参考的构造顺序把各组几何分到独立 Builder 后统计，再用与 bake 完全相同的
`footprint+3.2 m` 规则过滤。结果（`triangles`）：

| 组 | 参考全量 | 说明 |
|---|---:|---|
| houses + sheds + boathouse + 2 条 side boardwalk（广场→房屋的 1.1 m 木板路） | 78,850 | bake 保留 69,048。丢掉的 9,802 ≈ 被排除的 S1 精确几何（实测 ≈2.9k）+ 2 条 side boardwalk（≈2.7k）+ 伸出 footprint+3.2 m 的门廊台阶/annex 外沿 |
| pier | 32,454 | 移植 `props.inc:569-680` 另建 |
| main boardwalk | 4,898 | 移植 `props.inc:507-566` 另建（但退化成 215 段 ribbon ≈ 430 tris + 柱） |
| plaza（长椅/路灯/木桶） | 563 | **无替代品** |
| market stall（广场鱼摊） | 2,367 | **无替代品**（鱼类陈列是另一个 instanced mesh，未计） |
| beachProps（含 wreck/oars） | 11,167 | 移植 `props_scene.inc:305-480` 另建（漏 wreck/oars，且与 bake 保留部分重复） |
| villageProps（栅栏/晒衣/鱼架/杂物/倒扣船/路灯） | 7,357 | **基本无替代品**（只有落在 footprint 内的碎片被保留） |
| **合计** | **137,656** | 现有 bake 75,073 = 54.5%；保留的 props 中约 6,025 tris 与移植重建重复 |

### 1.3 demo 采样（3 次，只读）
`powershell -ExecutionPolicy Bypass -File .\run_tidewater.ps1 -Res 1600x900 --shot <tmp>/<name>.bmp`（`TW_TOD=16.2`；
相机用 `TW_EYE=ex,ey,ez,tx,ty,tz`，坐标为 scene = `(-refX, refZ, height)`）。日志在 `build/audit_vp_*.log`。
- `tmp/audit/village-props/stall_front.png` / `stall_customer.png` / `stall_customer.bmp_0.bmp`：Joe 摊 2.8–3.7 m 近景。
- `tmp/audit/village-props/village_street.png`：广场/前排房屋（A/B/G 一带）视线。
- **参考侧现成 live 截图**（并行 lighting 审计产出，本机可读）：`tmp/audit/lighting/ref_village_1550.png`（2560×1267，
  从起始栈道望向村内）、`ref_beach_1620.png`、`ref_pier_1550.png` 等；本文用它做 A/B（路径相对本文件写作
  `../lighting/ref_village_1550.png`）。该图里能直接看到参考的 lap siding/百叶/门廊白栏/窗棂窗帘/屋顶板缝锈、
  广场茅草 market stall + 长椅、Joe 摊的深色风化木 + 招牌 + 箱堆、逐板栈道与踢脚板。
- 另复用现有截图：`build/wet2.png`（=标题帧构图，17:18）、`build/d_pier.png`（村落全景）、`build/town.png`、
  `build/village_shot.png`、`build/crop_house.png`（S1 近景）、`build/crop_stall.png`。
- 证据裁剪：`wet2_s1.png`、`wet2_stall.png`、`wet2_arch.png`、`wet2_boardwalk.png`、`street_houses.png`、
  `street_plaza_empty.png`、`stall_counter_flat.png`。

### 1.4 上游资产可达性（只验证，不下载进仓库）
`https://raw.githubusercontent.com/dgreenheck/tidewater/main/...` 可访问；实测 `HEAD`/`GET`：
`public/models/props/signs.png` = 222,251 B（2048×1024 RGBA，内容已确认：Joe 招牌/粉笔价目/秤盘），
`props.bin` = 1,988,532 B，`props.json` = 3,386 B：14 个模型、15 个 texture layer、40,587 v / 43,950 tris。
`tools/props/build.mjs`（上游）说明了这些文件是怎么来的（Poly Haven CC0 → per-layer `p_*_a/n/r.jpg` + `signs.png`）。
`reference/package.json` 声明 devDependency `webgpu@^0.6.1`（Dawn），本机 **未安装**、`reference/` 无 `node_modules`；
`reference/public/` 在本 checkout 中不存在。⇒ 见 §4 的可行性评估。

> ⚠️ 给 lead 的更正：任务描述里“Dec 13 老截图是有资产时拍的”在这份 checkout 里**没有证据支持**——
> `build/*.log` 里最早的 `final.log` 也已报 `missing texture: ...props_atlas_a.raw`，且所有日志里 `props: 5 drawables,
> 69669 vertices, 33852 triangles` 恒定，说明本机这些 run 从来没加载过扫描道具。`build/crop_stall.png` 的“黑招牌”
> 是另一路 fallback 组合（没有 atlas 时的 K_SIGN 路径），不是真实 signs.png 的效果。

---

## 2. 已经复刻到位的部分（避免重复劳动）

| 项 | 证据 |
|---|---|
| 村落建筑**几何**：14 栋 A–N + S2/S3 + 4 shed + boathouse，7 chunks / 127,185 v / 75,073 tris | `gen/tw_gen_village.h:40-45,4118-4200`；oracle 对比 0 index 差、最大 float 差 2.93e-5；实跑日志 `village: 7 chunks, 127185 vertices, 75073 triangles` |
| 布局/朝向/尺寸/palette 颜色（PASTELS/TRIMS/ROOFS/CURTAINS）与参考逐项一致 | `Village.js:25-58,141-192`；`gen/tw_gen_village.h` 由 `tools_gen_village.mjs` 验证 |
| 房屋上的细节是**生成了的**：窗/门/百叶/窗帘/门廊/台阶/木堆/浮标/烟囱/水箱/天线/檐槽等 | `Buildings.js:54-1028`（生成器完整 port；被材质掩盖，不是没生成） |
| S2/S3 高脚屋在 bake 内（几何在）；S1 规格数值（位置 67.8/-64.6、4.0×4.2、floor 3.0、锈金属屋顶、红百叶、白 trim）与参考一致 | `Village.js:167-169`；`props.inc:798-923` |
| 海滩道具的位置/台架/船/木箱堆/浮标/绳圈：按参考坐标重建 | `village.inc`/`props_scene.inc:305-480` 对照 `Village.js:269-393` |
| 主栈道**路径/宽度/厚度规则**：Catmull-Rom、宽 1.8、lift 0.26、本地最高地面；起点 deck 2.8254 vs 参考实测 2.828（3 mm） | `Boardwalk.js:10-81`；`props.inc:364-473`；`build/live10.log` |
| 码头几何：T-head 尺寸、桩、栏杆、入口拱、招牌（青底红鱼，程序化）、灯柱、系缆桩/轮胎/救生圈/绳圈/长椅/清理台/木箱等（**缺 X 斜撑**，见 D11） | `Pier.js:15-33,37-690` → `props.inc:569-680` + `props_detail.inc:644-877`；`wet2_arch.png` 与 `Pier.js:318-384` 一致 |
| Joe 摊尺寸/朝向/位置（2.6×1.6，`STAND{49.9,-74.6,yaw 1.45}`）与主要部件清单（柱/屋面/柜台/冰槽/秤/浮球/网/招牌/黑板/表盘） | `FishStand.js:15,212-324`；`props_scene.inc:36-302` |
| 光照/阴影/AO 管线：村落作为 caster，wood.frag 采 shadow map、sky ambient、ground bounce、fog；后处理有 GTAO | `tidewater_main.cpp:2412-2460`；`wood.frag:66-77` |
| 运行时生成架构（无 6.2 MB village 资产也能出村；0.9 s，落 `gen_cache`） | `tidewater_main.cpp:2436-2460`；`gen/tw_gen_village.h` |

---

## 3. Gap 表

影响：**P0** = 主画面（标题帧/起始 5 m）就能看出来；**P1** = 走近/走两步必见；**P2** = 边角/远景/夜景/动效。
工作量：**S** ≤ 0.5 人日；**M** 1–3 人日；**L** 3–10 人日。

### 3.1 材质与贴图（主因，P0/P1）

| # | Gap | 参考（file:line） | 移植（file:line） | 影响 | 修复思路 | 工作量 |
|---|---|---|---|---|---|---|
| M1 | 参考有 14 张 GPU-bake 的 tileable PBR map（≈45.4 MB / 43.3 MiB）：`woodA/woodN`(1024²)、`paintN`(512²)、`roofA/roofN`(512×1024)、`thatchA/thatchN`(1024²)、`stoneA/stoneN`(1024²)、`hardA/hardN`(512²)、`grime`(512²)、`rope`/`net`(256²)，全 mip+aniso | `TextureBaker.js:7-41,178-507,574-584,641-703` | **0 张**；村落实跑不加载任何 village 贴图（`textures.inc` 只载 prop/sign atlas；`main:2343-2346`） | P0 | 两条路线见 §4：A=用参考 WGSL 一次性 headless bake 成 raw；B=把 WGSL 生成器 port 成 C++ 运行时生成（与仓库现有 terrain/veg/cloud 路线一致） | L（B 更 L） |
| M2 | 材质参数通道 `vdata`（vec4：seed/paint/pattern/weather；glass 用 kind/lit）被丢弃，参考的每块木板/每面墙/每扇窗才能“同材质不同样” | `GeoBuilder.js:11-12,548-607,678-691`；`Buildings.js:256-257`；`VillageMaterials.js:124-140,326-333` | TWV1 顶点只有 `pos/nrm/tint/uv2`（`village.inc:86-97`）；C++ Batch 只有 pos/nrm/uv/tint（`gen/tw_gen_village.h:873-885`），`Opt.data` 在 `Builder::add` 调用链里没有落到 Batch | P0 | 扩 TWV1 v2（+vdata 4f，可选保留 +1000/+2000 端面 uv 标志）；生成器 `Batch.add` 写 data；材质 shader 读 vdata | M |
| M3 | wood 材质：lap siding(0.2 m)/board&batten(0.42 m)/T&G(0.14 m)/louvers(0.07 m)/planks/staves/deck 钉板 pattern、漆面剥落 chip field、端面年轮、钉头、灰/盐/霉/潮线、行走磨损、鸟粪、rain streak、normal/roughness/AO | `VillageMaterials.js:124-337`（尤其 142-155,171-181,193-205,214-247,249-270,278-333） | `wood.frag:28-50` 只有 3 个分支（timber/painted/roof）、3 个 fbm/正弦，**无 normal/roughness/AO/emissive**；`wood.vert:19-27` 只传 tint+uv | P0 | 随 M1/M2 port；退路：先在现有着色器里用 vdata.pattern 画 siding/钉头/磨损（M） | L |
| M4 | thatch 有专属 straw/age 材质；移植把 materialId 3 映射成 **timber 分支**（“grain reads as straw at distance”） | `VillageMaterials.js:403-428` | `village.inc:106`；`wood.frag:28-50` | P1（B/F/H/M/S2/S3 的茅草屋顶） | 专属 thatch 分支 + thatchA/N（随 M1）；临时至少换成“无年轮、方向性条纹”的 straw 近似 | S/M |
| M5 | stone 有 rubble/plaster 材质；移植把 4 映射成 painted 分支（淡刷痕） | `VillageMaterials.js:526-570` | `village.inc:107` | P1（房基、boathouse 基座） | 随 M1；临时：灰度砖缝程序化 | M |
| M6 | hard（金属/橡胶/绳）有 hardA/N + rope map + 金属度/粗糙度/锈；移植把 1/rope 都映射成 painted 分支 | `VillageMaterials.js:439-475` | `village.inc:108`；`wood.frag:51-56` | P1（码头灯柱、系缆桩、链条、绳圈、工具） | 随 M1；rope 单独材质 | M |
| M7 | fabric（窗帘/旗/布）有褶皱/透光；移植映射 painted | `VillageMaterials.js:594-648` | `village.inc:109` | P2 | 随 M1 | M |
| M8 | net 是 **alpha cutout 的结节网**（net map 的 R=alpha，G=shade），带“远距离 alpha 兜底”；移植是**不透明深绿片**，且绕过阴影（防 acne） | `VillageMaterials.js:663-683`；`StallKit`/`Props.js:702-750` | `wood.frag:15-26`（mat=5，直接 sun 无 shadow）；`props_detail.inc:436-488`（netPanel 双面 4 mm） | P1（Joe 摊左侧网 → `wet2_stall.png` 的绿色锯齿；海滩晒网架） | net map + alpha test/混合；几何提到 1 层 shell 即可 | S/M |
| M9 | glass：参考 window/lantern 共用 wood 材质 pattern 9，含 interior/curtain folds/frame dirt、roughness 0.035~、**夜间 emissive（`frame.night` + flicker）** | `VillageMaterials.js:326-333,486-515` | bake 把 glass 折进 wood chunk（`gen/tw_gen_village.h:4126-4134`、`village.inc:100-111`），于是玻璃 = timber 分支 + tint；无 emissive/night | P1（白天窗色/反射不对；S1 近景窗出现怪暗块，`wet2_s1.png`）/P2（夜景） | 拆 glass chunk + 玻璃分支；夜景需要 night uniform + local lights（见 L1） | M（白天）/M（夜） |
| M10 | 全材质都有 **specular（metalness/roughness）+ normal map + AO**；标准材质还接 local lights | `VillageMaterials.js:94-109,124-337`（`metalness/roughness/normal/ao/emissive`） | `wood.frag`/`prop.frag` 只有 `albedo*(ambient+sun*NdotL/π)` + ground bounce；**没有任何高光/法线/材质 AO/发光** | P0（“塑料感”的主因） | 在 forward shader 里补：derivative 切空间法线、GGX/Blinn 高光、rough/AO 乘子、emissive；参考做法可直接照抄 `vlmNormalFromSlope`（`VillageMaterials.js:45-56`） | M（着色器框架） |
| M11 | 码头/栈道/Joe 摊同样用这套材质（wood pattern 7 钉板 + 磨损路径 + 潮线） | `Pier.js`（WOOD(…, pattern) 大量）；`StallKit.js:17-40` | 同一 `wood.frag`；`props.inc:154` 全部走它 | P0（标题帧前景） | 随 M1-M3 | — |
| M12 | 扫描道具材质是 `albedo + normal + ARM(R=AO,G=rough,B=metal)` 三套 array texture | `StallKit.js:86-105,107-313`；上游 `p_*_a/n/r.jpg` | `props_atlas_a.raw` 只有 albedo；`prop.frag:25-29` 只乘 albedo、无 spec/法线 | P1 | repack 时把 normal+ARM 也打包（见 A2），`prop.frag` 加法线/粗糙 | M |

**可见性判断**：`village.inc:20-22` 说“30–60 m 看，墙/屋顶细节 sub-pixel，所以不做 PBR 贴图”。这对**从海上看村落**成立，
但对**实际相机**不成立：起始眼到 Joe 摊 4.4 m、到栈道 0 m、到 S1 19 m；`wet2.png` 里前景栈道 + S1 + 摊占 ≥50% 画面。
对照参考的 pier 截图（`reference/docs/screenshot.jpg`，板面是银灰的风化木 + 漆片 + 钉头 + 行走磨损）与
`wet2_boardwalk.png`（连续浅色板、只有 per-segment 色调）可以直接看出差距；`../lighting/ref_village_1550.png`
与 `village_street.png` 的 A/B 更直接：参考的墙面有 siding/漆面/窗棂/百叶立体细节，移植同位置是纯色块。

### 3.2 缺失资产 / 资产加载（P0/P1）

| # | Gap | 参考（file:line） | 移植（file:line） | 影响 | 修复思路 | 工作量 |
|---|---|---|---|---|---|---|
| A1 | `signs_2048x1024.raw` 缺失 → 204 灰 fill；Joe 摊 3 块需要 atlas 的面（招牌/粉笔价目/秤盘）颜色全错 | `StallKit.js:35-40`；`FishStand.js:252-298` | `main:2345`；`textures.inc:671-710`；`prop.frag:30-55`；`props_scene.inc:228-302`（UV 矩形是对的） | P1（标题帧右侧可见） | 下载上游 `signs.png` → 按 top-down RGBA8 转 `signs_2048x1024.raw`；校验：raw 的像素 SHA 与 PNG 解码一致；期望效果 = 深绿底 + 奶油 “JOE'S FRESH FISH” + 两条鱼（本次已下载到 %TEMP% 比对，未入库） | S |
| A2 | `props_atlas_a.raw` + `props_catalog.txt` + `props/meshes/*.obj` 全缺 → 扫描道具 **0 个加载** | `FishStand.js:257-321`（9 个 K.prop）；上游 `props.json`（14 模型/15 layer） | `props_scene.inc:548-576`（无 catalog 即 return 0）；`props.inc:996-1024`；日志 `props_catalog.txt missing` | P0/P1（起始 3.3 m 的两摞箱子、桶、案板/刀、救生圈、灯笼、帽子都没了；tris −23,486） | 写一次性 repack 脚本（`tools/props/…`）：`props.bin`+`props.json` 按 vOff/iOff 拆成 14 个 OBJ（位置/法线/uv），uv 重映射到 4×4×512² atlas 的 layer cell（props.json 的 `layers` 顺序正好 15 个），albedo 打成 2048² RGBA8 raw（可选 normal/ARM atlas），生成 `props_catalog.txt`（name/cell/vcount/icount/bbox）。注意：现有 OBJ loader 不做 sRGB，要么 packing 时线性化 albedo，要么改用 `GL_SRGB8_ALPHA8` | M |
| A3 | `twScan::DIR` 写死 `D:/OSG/osgverse/applications/tidewater_demo/assets/props/`，不跟 `TW_ASSET_DIR` | — | `props_scene.inc:490`（`DIR`）、`:999`（`twScan::load(twScan::DIR)`）；`main:1881-1891`（ASSET_DIR/TW_ASSET_DIR） | P1（“把资产放回仓库 assets 但不生效”的坑） | 改成 `g_assetDir + "props/"` 之类（`g_assetDir` 在 `main:1891` 已设置；确认 include 时序） | S |
| A4 | 扫描道具只用到 8 个模型 / 9 个实例（Joe 摊）；剩余 6 个（`WoodenTable_03`、`wooden_display_shelves_01`、`metal_toolbox`、`metal_jerrycan_green`、`plastic_jerrycan`、`life_jacket`，都是 Chandlery 的）没有场景 | `Chandlery.js:11-120,206-241`；上游 `props.json` | 无 Chandlery（见 G8） | P2 | 先 A2 全量打包，随 G8 使用 | S |
| A5 | 道具/招牌 atlas 走 `GL_RGBA8` 而非 sRGB，albedo 在 shader 里线性乘，颜色会偏亮/偏灰（参考是 sRGB 采样） | `StallKit.js:72,94`（srgb=true） | `textures.inc:671-710`（无 sRGB internal format）；`prop.frag:28` | P2 | repack 时线性化，或 `osg::Texture2D::setInternalFormat(GL_SRGB8_ALPHA8)` | S |
| A6 | 参考的 `props.bin` 是 9-float 顶点（pos/nrm/uv/layer），而移植的 OBJ/atlas 路径是二次 bake 产物（上游没有这个格式）；MANIFEST 里的 14 OBJ/atlas/catalog 是开发机上的 out-of-band drop，不可复现 | 上游 `tools/props/build.mjs`；`assets/MANIFEST.md` | `props_scene.inc:482-576` | P2（长期维护性） | 二选一：沿用 repack（A2）；或改移植直接读上游 `props.bin/props.json/p_*.jpg`（代码改动 M，但资产可重现） | M |

### 3.3 村落几何 / 道具缺失（P1）

| # | Gap | 参考（file:line） | 移植（file:line） | 影响 | 修复思路 | 工作量 |
|---|---|---|---|---|---|---|
| G1 | **footprint+3.2 m 过滤**只保留房屋附近三角形，丢掉 45.5% 静态几何；且该规则**不是参考的规则**（参考 `_assemble` 全量合并） | `Village.js:498-620`（无过滤） | `gen/tw_gen_village.h:4118-4200`（`GRASS=3.2`）；`village.inc:3-10` | P0/P1 | 改导出规则：拆两个 Builder —— buildings(按 footprint 保留) + loose props(plaza/villageProps/beachProps/market stall/wreck 全量，不按 footprint)；同一次生成可仍输出一个 TWV（chunks 不变） | M |
| G2 | **S1 精确几何被丢弃**，换手搓简版：无门、只有前墙有 batten、少窗/窗帘、无浮标/栏网；生成器其实已生成完整 S1 | `Buildings.js:207-1028`；`Village.js:167` | `gen/tw_gen_village.h:4264-4266`（排除 S1 footprint）；`props.inc:802-923`（手搓） | P1（标题帧左侧 19 m） | 把 S1 加回 footprints（一行），删/停用 `buildStiltHut()`；S1 的全部窗/门/porch/stair/buoys 随几何进 bake；验证 `village_check` + 截图 | S |
| G3 | **广场市场摊缺失**：3.4×2.4 茅草 hip 棚、4 柱、柜台、3 个鱼盆（冰/香蕉叶+鱼+龙虾）、7 条挂鱼、灯笼、3 个木箱 | `Buildings.js:1174-1331`（`buildMarketStall`） | 生成器只 `STALL_DRAWS` 烧随机流，未 port（`gen/tw_gen_village.h:22-24,81,4272`）；bake 后的过滤也把它丢了；`props_scene.inc` 只建 Joe 摊 | P1（上到广场即见；`village_street.png` 右侧空沙地；参考位置见 `../lighting/ref_village_1550.png` 栈道尽头的茅草棚） | 把 `buildMarketStall` port 进 `gen/tw_gen_village.h`（柜台/棚/盆用现成 GeoBuilder；鱼/龙虾用 FishProps 或 stub 后续补） | M |
| G4 | **广场道具缺失**：2 张长椅、1 盏路灯、2 个木桶 | `Village.js:243-265` | 无（`gen/tw_gen_village.h:3778 plaza()` 已 port 但 `generateVillage` 没调用；即使调用也会被 footprint 丢掉） | P1 | 随 G1 把 plaza 几何纳入 loose props；路灯要同时导出光源位置（见 L1） | S |
| G5 | **villageProps 缺失**：4 段栅栏、3 条晒衣线、鱼干架(67,-118.5)、晒网架(5.5,-136.5)、16 处杂物、倒扣船+3 个架、水桶、3 盏路灯 | `Village.js:397-494`；`Props.js:245,643,702,751,792` | `gen/tw_gen_village.h:3893-3970` 已 port `villageProps`，但被 footprint 过滤；移植只重建 beachProps；只有 14 处杂物 + 部分栅栏/晒衣落在 footprint 内侥幸留下（碎片） | P1 | 随 G1 全量纳入；不完整的栅栏/晒衣会变成“悬空半截”，必须先去过滤 | M |
| G6 | **沉船 wreck 与 2 支桨缺失** | `Village.js:299-308`；`Props.js:643-698` | 无（grep `wreck`=0）；`props_scene.inc:359-478` 没建 | P2（海滩远景，Boathouse 西侧） | port `wreck()` + 2 个 `oar()` 到 `props_scene.inc`；坐标 wreck=(102.5,-49.8)，oars≈(22.1,-55.7)/(22.4,-55.4)（参考 `48.1+BX`、`BX=-26`） | S |
| G7 | **重复几何**：bake 保留了 9 个 beach clutter + 1 buoy + 1 rope coil + 晒鱼架，`props_scene.inc` 又在同一位置重建一遍（≈6,025 tris） | 参考只有一份 | `gen/tw_gen_village.h` 过滤保留 + `props_scene.inc:359-478` 重建 | P1（叠面 z-fight/双影；不可见但浪费） | 首选随 G1 重构（loose props 只来自一个来源，并删掉移植里对应的重建）；临时可在 `props_scene` 跳过这 12 个位置（S，不推荐长期） | S（临时）/M（正解） |
| G8 | **Chandlery（Marta 摊）整体缺失**：扫描 work table + 工具箱 + 线轴/卷线轮 + 展示架 + 鱼竿架 + 油桶 + 护舷 + 招牌 | `Chandlery.js:11-120,117-201`；`CHANDLERY={85.5,-60.5}` | 无 | P2（海滩东侧/船库旁；不在标题帧） | 资产 A2 恢复后 port `buildChandleryKit`（可复用 Joe 摊的 kit 结构）；至少先放 fallback `buildTable()` | M |
| G9 | **植被没避开村落**：草长进广场/摊内/栈道边，村里棕榈也没有 “villagePalms=10 / villageRadius=100” 的约束。注意参考**本来就有**沙地杂草（`../lighting/ref_village_1550.png` 前景也有），问题是参考用 `obstacleClear=2` 把它们挡在建筑/栈道/摊 2 m 外；移植是“哪里都长” | `Vegetation.js:31-53`；`Scatter.js:14-20,49-64`（obstacleClear=2） | `gen/tw_gen_veg.h:13-17`（`footprints: []`）；`village_street.png`/`stall_customer.png` 里草直接穿过摊内和广场 | P1/P2（近景很扎眼） | 把 village 生成时的 footprints + boardwalk paths（`Village.js:760-765`、`path`/`sidePaths`）导出，喂给 veg 生成器/openable 的 `VegSite.setObstacles`；或运行时在 village 生成后剔除障碍圆内的 ground flora 实例 | M |
| G10 | 生成器丢了 `lights[]`（路灯/灯笼/摊灯位置），移植无任何 local light | `Village.js:754-758`；`App.js:234-235` | `gen/tw_gen_village.h:4260-4274`（lights 只传给 build，不导出）；`assemble` 无光源 | P2（夜景黑窗，见 M9/L1） | 导出 lights 列表（位置/颜色/强度/kind）到 `.bin`/侧车文本；在移植里建简单点光源列表 | S/M |
| G11 | 摊位/家具的**落地细节**：Joe 摊靠在地面而非参考的 STALL_FLOOR 找平？实跑看摊前沙面/草穿过；贴地关系与参考的 colliders 无关但视觉要平 | `FishStand.js:17-18`（STALL_FLOOR 0.06） | `props_scene.inc:39,46-61` | P2 | 与 G9 一起（地面植被避让 + 摊底压沙） | S |
| G12 | **两条 side boardwalk 缺失**：广场 → 房屋的 1.1 m、lift 0.2 的木板路；生成器已生成（`gen:4269-4270`）但 footprint 过滤把大部分板/柱丢掉，只剩靠房子的碎片；移植也没有重建 | `Village.js:120-124` | `gen/tw_gen_village.h:4269-4270`（生成后被过滤）；`props.inc:507-566` 只建主栈道 | P1（广场/房屋之间的连接感；`village_street.png` 前景） | 随 G1 把 sidePaths 纳入 loose props；或按参考坐标在 `props_scene` 逐板重建（约 2.7k tris） | S |

### 3.4 码头 / 栈道 / 摊位（P1/P2）

| # | Gap | 参考（file:line） | 移植（file:line） | 影响 | 修复思路 | 工作量 |
|---|---|---|---|---|---|---|
| D1 | **栈道从“独立木板”退化成连续 ribbon**：参考 215 块 0.182 m 板（pattern 7 钉板 + 每块随机色调/起拱/厚度）、2 根 stringer/1.2 m、edge kick board、每 1.8 m 柱 | `Boardwalk.js:84-143` | `props.inc:507-566`（一段连续 ribbon、4.5 cm 薄片、无 stringer/kickboard、柱在 deck 下）；`wet2_boardwalk.png`/`street_plaza_empty.png` 可见板缝只来自 shader 的 world.y 条纹 | P1 | port 参考的板/梁/踢脚板（用现成 `PropBuilder.box/beam`，≈4,898 tris 的预算很小）；板缝改回几何缝，shader 的 `N.z>0.5` 世界 y 条纹要移除或只用于码头 | M |
| D2 | **栈道/广场路灯缺失**：参考沿主栈道 `lightEvery:70`（14 m）从 5.6 m 处开始布 pathLight（约 3 盏），广场另有 1 盏 lampPost | `Boardwalk.js:166-181`；`Village.js:98-100,252-254` | `props.inc:507-566` 无任何灯；`props_detail.inc` 有 `lampPost` 但没被栈道调用 | P1（起始帧前方 5.6 m 处本该有一盏） | port `pathLight`（`Props.js:245-258`）并沿 `twBoardwalk::g_s` 每 70 样本放；同时导出光源 | S |
| D3 | 码头甲板材质：参考 `pattern 7` 钉板 + 行走磨损 + 边缘脏污/潮线；移植 shader 用 `world.y/0.252` 的世界条纹 + 无钉 | `VillageMaterials.js:249-254,278-293`；`Pier.js:232-300` | `wood.frag:40-47` | P1 | 随 M3；临时在 `wood.vert/frag` 判断“甲板”并加钉头/磨损 | M |
| D4 | Joe 摊**摊体**是手搓 box（背墙/侧墙/柜台正面都是单块 quad），不是参考的 scanned kit（4 套 1K 台面纹理 + 扫描道具），也不是参考 fallback 的多板条几何；近景是一整块平黑/平面 | `FishStand.js:110-189`（fallback 逐板）、`212-324`（scanned）；`StallKit.js:17-42,86-105` | `props_scene.inc:66-221`（单 quad 墙/柜台）；`stall_customer.png`/`stall_counter_flat.png` 是纯平面 | P1（起始 2.8 m） | 两条：① 先把墙/柜台拆成参考 fallback 的逐板块（M，复用 `PropBuilder.box`）；② 或 port StallKit（surface array + 扫描道具 + 材质）（L，依赖 A2） | M / L |
| D5 | 摊上的**内容物**缺失：案板/刀/救生圈/灯笼/帽子/木箱/桶（9 个扫描道具）、秤盘、冰下鱼（FishProps）、Joe 本人 | `FishStand.js:257-321`；`FishStand.iceFish`；`Chandlery/Vendor` | `props_scene.inc:609-634`（实例表在，但资产 0 加载）；无 FishProps；无 vendor | P1（箱/桶在起始 3.3 m 内）/P2 | A2 修好即可恢复 9 个扫描道具；鱼/龙虾另属 fish props（可与 fish 审计协调）；vendor 属角色审计 | S（道具，依赖 A2） |
| D6 | **网**：参考是 alpha 结节网（带浮标）；移植是不透明深绿双面片 + 每 quad 法线抖动 → 绿色锯齿（`wet2_stall.png` 的绿色三角） | `FishStand.js:384-413`；`Props.js:702-750`；`VillageMaterials.js:663-683` | `props_detail.inc:436-488`（`netPanel`）；`wood.frag:15-26` | P2（2–5 m 明显） | 随 M8；临时：alpha 噪声 cutout + 单层 shell + 更强透光色 | S |
| D7 | 招牌/黑板/秤盘的**几何**已有（UV 矩形与 `ATLAS` 一致），只缺 atlas 与显式字色；但 scale dial 的盘面在移植里被塞进“scan geometry”，和参考的 `LAYER.DIAL` 位置/朝向可再核对 | `FishStand.js:253,327-344,278-298`；`StallKit.js:35-40` | `props_scene.inc:228-302` | P1 | 修 A1 后逐块对照上游 `signs.png`（Joe 招牌/粉笔价目/表盘） | S |
| D8 | 参考的**摆动动画**全缺：码头鱼招牌（双链摆）、3 盏吊灯笼、各灯笼/风铃；布料/网/旗有 GPU sway | `Village.js:622-752`（sign/lantern 物理）；`Pier.js:333-380`；`VillageMaterials.js:578-593`（sway） | 全是静态几何 | P2 | 先做招牌/灯笼两组 pendulum（位置/枢轴参考已写死：`Village.js:626-648,652-690`）；布料 sway 随材质 port | M |
| D9 | 码头鱼招牌的鱼形比参考少细节（参考 14 边椭圆鱼身 + 两片尾鳍 + 黑眼）；移植是简化红鱼；参考的招牌是独立摆动 mesh | `Pier.js:341-357` | `props_detail.inc:767+` | P2 | 按参考多边形补鱼尾/眼（S）；摆动随 D8 | S |
| D10 | 栈道端头/码头边缘没有参考的踢脚板、端封板；`street_plaza_empty.png` 里 deck 端是悬空薄片 | `Boardwalk.js:131-143`；`Pier.js` edge boards | `props.inc:507-566` | P2 | 随 D1 | S |
| D11 | **码头桩间 X 斜撑缺失**：参考每个 bent 在走道下方两桩之间、以及 T-head 柱列之间都有 `xBrace`（还刻意做了“风暴里丢失一根/高度不齐”的差异）；移植只有竖直桩，没有斜撑 | `Pier.js:142-188`（walkway）、`:430-460`（T-head） | `props.inc:569-680`（piles/rails，无 brace；grep `brace` 只命中注释/S1 舱底） | P1（`../lighting/ref_beach_1620.png` 的码头木架轮廓 / 从海滩看码头） | 用现成 `PropBuilder.beam` 在两桩间加 X 撑（参考坐标/clearBottom 逻辑已在 `Pier.js:142-188`），量级很小 | S |

### 3.5 夜景（P2，依赖材质/灯光）
| # | Gap | 参考 | 移植 | 影响 | 修复 | 工作量 |
|---|---|---|---|---|---|---|
| L1 | 夜间窗光 + 灯笼光：`frame.night` 驱动的 emissive + 每个灯的 local light（村落/码头/摊/路灯），灯光位置来自 `lights[]` | `VillageMaterials.js:486-515`；`Village.js:652-758`；`App.js:234-235` | 无 night uniform/local lights；`lights` 丢弃（G10）；`wood.frag` 无 emissive | P2（但“夜晚细节”完全缺失） | night uniform + 简单点光列表 + glass emissive；先做 3–5 个关键灯（码头/广场/Joe 摊） | M |

### 3.6 与其它审计的交界（只登记，不展开）
- **角色/vendor、钓鱼/商店玩法**：Joe/Marta 与摊位交互属角色/玩法审计；但 Joe 本人就在标题帧摊后（起始眼 4.4 m），视觉上属于“摊位缺一块”。建议在角色审计里确认。
- **鱼/龙虾/冰/香蕉叶（FishProps）**：既是市场摊内容物也是 Joe 摊冰槽内容物，和 fish 审计共用 `FishProps`；我这边只登记“摊位内容物缺鱼”。
- **植被**：G9 需要 village footprints/paths 数据，建议由我这边生成导出、veg 审计接入手动/运行时剔除。
- **HUD/title overlay**：`title_2400x1350.raw` 缺失属 UI/后处理审计（README 已列）。

---

## 4. 材质大项：可行性、路线与风险（重点评估）

### 4.1 参考这层到底是什么（可照抄的部分）
- `TextureBaker.js` 的 9 个 SETS 用 2 个 compute kernel 生成：fields（height/rough/occ + albedo/mask）→ derive（Sobel normal + horizon AO，打包 RG=n.xy, B=rough, A=AO）。
- 全部是**自包含、无外部资产**的 WGSL（periodic noise/fbm/worley），大小 45.4 MB decimal（43.3 MiB，mip 后）：
  `woodA/woodN` 1024²、`thatchA/thatchN` 1024²、`stoneA/stoneN` 1024²、`roofA/roofN` 512×1024、`hardA/hardN`+`paintN`+`grime` 512²、`rope`/`net` 256²。
- `VillageMaterials.js` 7 个材质（wood+glass、roofMetal、thatch、hard+rope、stone、fabric、net）约 700 行 WGSL，全部只依赖这些 map + `vdata` + 世界坐标 → 可以逐段翻译成 GLSL 330。

### 4.2 两条实现路线

**路线 A：一次性 headless WebGPU bake（推荐先做）**
1. `reference/package.json` 已声明 devDependency `webgpu@^0.6.1`（Dawn）。`npm i`（只装进 `reference/`）后，写一个
   `reference/tools_bake_village_tex.mjs`：`import './test/headless.mjs'` → `GPU.init({headless:true})`（照 `test/engine-smoke.mjs`）
   → `new VillageTextures()`、`bake()` → 每个 `job.albedo/nra` readback 成 RGBA8 → 写 `*.raw`（或 PNG）。
   （并行 lighting 审计目录里有 `ref_*` / `port_*` 成对的参考页截图（`tmp/audit/lighting/`），说明本机已经做过
   参考页对比；若该 harness 能复用，在同一页面里做 texture readback 是路线 A 的另一种实现，具体见 lighting 审计。）
2. 产物按现有 `textures.inc` 的 `twLoadRawRGBA` 约定放 `assets/village/tex/*.raw`（45 MB，和 terrain/veg/reef 同级的 out-of-band drop；或走 `--bake-assets` 模式）。
3. 移植侧：`village.inc` 的 wood.frag 扩成 village.frag（或直接 port `VillageMaterials` 的 7 段），`wood.vert` 增加 `vdata` 属性与端面 uv 保留；
   法线用屏幕导数（`dFdx/dFdy`）构造切空间（参考 `vlmNormalFromSlope` 是同样思路，不需要烘焙 tangent）；补 specular/AO/emissive。
4. 优点：**贴图与参考逐像素一致**，工作量集中在 shader 翻译；不需要改运行时生成器。
   缺点：引入 45 MB 资产（但仓库本来就接受 226 MB drop；且这一项是“视觉性价比”最高的 45 MB）。

**路线 B：把 WGSL 生成器 port 成 C++（长期最一致）**
- 仓库此前的“程序化生成移植”已经把 terrain/veg/cloud/leaf/reef 从 bake 改成 C++（`RUN.md`），village 纹理同理可以进 `gen/tw_gen_village.h` 或独立 `tw_gen_village_tex.h`：
  noise/fbm/worley + 9 组 generator + derive，全 CPU、多线程；参考示例的 `gen_check` 可以逐 texel 对比 headless bake 输出。
- 优点：不增加资产、与项目方向一致；缺点：工作量和风险显著更高（u32 hash/bit 语义、`toPrecision` 常量、f32 舍入；需要逐 texel 容差验证）。
- **建议**：先 A 做出来用于验收/当 oracle，再择机 B 替换（和 terrain 一样“生成 B 与 A 的产物比对”）。

**路线 C：临时程序化材质 v1（如果 L 的工作量这个迭代拿不到）**
- 不烘 45 MB：给 TWV1 加 `vdata`，在 `wood.frag` 里按 pattern 画 lap/BB/TG/louver 条纹、按 paint 画 chip 遮罩、加钉头/端面/潮线/污渍，增加一个简单的法线扰动（噪声导数）、粗糙度/高光、glass/emissive 分支、thatch/stone/hard 独立分支。
- 工作量 M；视觉可拿到参考的 ~50–70%（结构/明暗/接缝对，但缺真实风化的随机细节和 normal 贴图），适合作为 P0b 的“先落地版”。

### 4.3 风险
- **TextBaker 的 bit/语义**：hash/fbm 的 integer/f32 细节要照抄（`TextureBaker.js:44-172`），Sobel/AO 的 `SLOPE/AO` 常量（`:523-535`）不能拍脑袋。
- **颜色管理**：参考的 albedo texture 是 sRGB 采样（`StallKit`/`Texture` 里 srgb=true），移植是线性；bake 成 raw 后要么标 SRGB internal format，要么在 shader 里 pow(2.2)（当前 props/sign 就有 A5 的问题）。
- **vdata 扩展是硬前置**：不扩 TWV1，材质 port 只能对“每块木头长一样”，参考的 board-by-board 变化/漆面磨损/玻璃亮灯都做不出。
- **perf**：45 MB 14 张 mip 纹理（最大 1024²）+ aniso 8x 在 1600×900 无压力；但要注意 `smpAnisoRepeat`（GL 需 `GL_TEXTURE_MAX_ANISOTROPY_EXT`），现有 `textures.inc` 已有 `setMaxAnisotropy(4)` 可复用。

---

## 5. 推荐顺序（按“可见收益 / 工作量”排序）

### Phase P0a（1–2 天量级，S/M）— 让“缺的东西”先回来
1. A1 signs atlas（S）→ 立刻让 Joe 摊招牌/价目/秤盘正确（标题帧右侧）。
2. A3 `twScan::DIR` 修复（S）+ A2 props repack（M）→ 恢复起始 3.3 m 的箱堆/桶/案板/刀/救生圈/灯笼，Joe 摊不再空。
3. G2 S1 精确几何（S）→ 标题帧左侧从“手搓简版”变成参考的窗/门/porch/浮标。
4. G4 plaza 道具 + G3 market stall（S/M）→ 广场从空沙地变成参考的市集（鱼盆/挂鱼/长椅/路灯/木桶）。
5. G7 去重 / G1 过滤规则重构（S/M，和 4 一起做，避免边改边叠）。
6. G9 植被避让（M，与 veg 审计协调）→ 草不再穿过广场/摊/栈道。
验收：起始帧 + 广场帧 + 摊近景三张图，对照参考坐标清单逐项打勾；日志断言 `scanned props loaded: 14 meshes`、`market stall present`、`plants in footprint+2 = 0`。

### Phase P0b（1–2 周量级，L）— 材质系统（#1 推荐）
7. A（headless bake 14 maps）→ `vdata` 扩 TWV1 → port `VillageMaterials`（wood→roof→thatch→hard/stone→fabric/net→glass）→ 补 specular/normal/AO/emissive（M1-M12）。
8. 同步把 Joe 摊摊体换成参考 fallback 的逐板几何（D4，M）或 port StallKit（L）；net alpha（M8）。
验收：14 maps 与 headless bake 逐像素（或容差）一致；`wet2.png` 与参考 title/pier 截图的板面/墙面 crop 目视同源；木纹/漆片/锈/灰泥/窗光在对应 view 可见；specular 在金属/湿面可见。

### Phase P1（3–5 天量级，M）
9. D1/D2 栈道逐板 + stringer/kickboard + path lights；D11 码头 X 斜撑；D3 甲板钉板/磨损。
10. M12 扫描道具 normal/ARM、A5 sRGB；G6 wreck/oars；G10 导出 lights。

### Phase P2（按需）
11. G8 Chandlery；D8 摆动动画（招牌/灯笼）；D9 招牌鱼形；L1 夜景窗光/点光；鱼/龙虾内容物（与 fish 审计）。

### 为什么 #1 是材质而不是先做全部几何
- 几何丢失的项（市场摊 2.4k tris、广场 0.6k、villageProps 7.4k、S1 ≈2.9k、side boardwalk ≈2.7k、wreck/oars ≈1–2k）加起来不到 20k tris，**补起来很快**；
- 但标题帧 + 前 10 m 的观感主要由 wood/roof/thatch/stone/glass 材质决定（当前是纯 tint + 3 个噪声），
  **这是用户“好多细节没复刻到位”的第一来源**；几何补完若材质不补，近景仍是“扁平色块”。
- 所以 P0a 先把“东西缺失”补齐，P0b 立刻接材质；两项不要互等。

---

## 6. 验证清单（建议写进实施任务的 acceptance）

| 项 | 度量/行为 | 参考依据 |
|---|---|---|
| 材质 map | 9 SETS/14 maps，尺寸与 mip 数正确；与 headless bake 的 SHA/逐像素容差；总字节 ≈45.4 MB | `TextureBaker.js:574-584,641-703` |
| wood 材质 | 近景 2 m 内可见 0.2 m lap / 0.42 m batten / 0.14 m TG / 0.07 m louver 与钉头；漆片率随 paint 值变化；端面年轮；潮湿线 | `VillageMaterials.js:142-155,171-205,214-247,249-270,278-293` |
| roof/thatch/stone/hard | 各自 map 生效；thatch 不再有木纹年轮；stone 有砖缝；hard 有锈/金属高光；rope 三股 | `VillageMaterials.js:346-475,526-570` |
| 玻璃/夜景 | 白日：窗内暗、有窗帘折/框污；夜晚：`TW_TOD` 到夜间，选中窗户/灯笼亮度上升（截图亮度阈值） | `VillageMaterials.js:486-515` |
| signs | `signs_2048x1024.raw` 像素 = 上游 PNG 解码（SHA）；Joe 招牌 = 深绿底+奶油字+鱼；价目板/表盘正确 | 上游 `signs.png`（已下载确认）；`StallKit.js:35-40` |
| scan props | 日志 `scanned props loaded: 14 meshes`；TWV/几何 tri +≈43,950（全 14 个）或 +23,486（仅 Joe 摊 9 个）；起始帧 3.3 m 的箱堆可见 | 上游 `props.json` |
| 过滤/缺件 | 场景中按参考坐标清单存在：market stall(40.2,-113.2)、2 bench、lampPost(44.3,-106.2)、2 barrel；wreck(102.5,-49.8)；villageProps 全清单 | `Village.js:243-265,299-308,397-494`；`Buildings.js:1174-1331` |
| 去重 | 12 个重复位置只出现一次（可在日志里 dump 实例位置计数）；无 z-fight 闪烁 | 本审计 §1.2/§3.3 的 footprints 判定 |
| S1 | `village_check`（oracle 改为含 S1 footprint）通过；S1 有门/多窗/窗帘/porch 台阶/浮标；手搓 `buildStiltHut()` 不再被调用 | `Buildings.js:207-1028`；`Village.js:167` |
| 栈道 | tris ≈4,898（200+ 板）；215 块板、2 根 stringer、kickboard、3 盏 pathLight；起点 5.6 m 有灯 | `Boardwalk.js:84-181` |
| 码头结构 | 每个 bent 与 T-head 的 X 斜撑存在（含参考的“缺失/不齐”变化） | `Pier.js:142-188,430-460` |
| 植被避让 | footprints+2 m 内 ground flora 实例 = 0；村内棕榈数 ≈10（villageRadius=100） | `Vegetation.js:31-53`；`Scatter.js:14-20` |
| 灯光/动画 | 导出 light 数 = 参考 `Village.getStats().lights`；夜景有点光；招牌/灯笼摆角随 `TW_*` 风速变化 | `Village.js:692-752,754-781` |

---

## 7. 证据索引

**本次审计写入的截图**（`tmp/audit/village-props/`）：
- `wet2_s1.png` — S1 近景：纯色墙面、无唇板/漆片；窗户出现异常暗三角；无参考的 curtains/玻璃语义。
- `wet2_stall.png` — Joe 摊侧面：招牌是 neutral-fill 的灰蓝+黑斑；网是不透明绿色锯齿；扫描道具缺失。
- `wet2_arch.png` — 码头入口招牌（程序化部分基本正确，作为“几何/配色已对”的对照）。
- `wet2_boardwalk.png` — 前景栈道：连续 ribbon，只有 per-segment 色调；无板缝几何/钉头/磨损/踢脚。
- `stall_customer.png`、`stall_counter_flat.png` — 摊前 2.8 m：整块平面黑柜台，无板条/扫描道具/案板/刀/箱。
- `village_street.png`、`street_houses.png` — 广场/前排房屋：平涂墙面无 siding/paint/屋顶锈；窗/百叶是纯色块。
- `street_plaza_empty.png` — 广场应是市场摊+长椅+路灯+木桶的位置，当前是空沙地+草；栈道端是悬空薄片。

**代码/日志**：
- `build/live10.log`、`build/audit_vp_stall2.log`：`missing texture ... props_atlas_a.raw (neutral fill)`、
  `missing texture ... signs_2048x1024.raw`、`props_catalog.txt missing in D:/OSG/...`、`village: 7 chunks ... 75073`。
- `build/d_pier.png`、`build/town.png`、`build/village_shot.png`、`build/crop_house.png`、`build/crop_stall.png`：历史状态对照。

**参考/上游**：
- `reference/docs/screenshot.jpg`（pier 第一人称：风化木/钉板/绳圈）、`reference/docs/screenshot-beach.jpg`（海滩 boat 阴影/沙）。
- 并行 lighting 审计的 live 参考截图（本机可读）：`tmp/audit/lighting/ref_village_1550.png`（村落 A/B 主证据）、
  `ref_beach_1620.png`、`ref_pier_1550.png`、`ref_palms_0950.png` 等；用它们可直接对照材质/道具/栈道/摊位。
- 上游 raw：`signs.png` 222,251 B（已下载比对内容）、`props.bin` 1,988,532 B、`props.json` 3,386 B（14 模型/15 layer/43,950 tris）。

---

## 8. 备注 / 需要 lead 决策的点
1. **材质路线 A vs B**：A 最快（S bake + L shader），但引入 45 MB 资产；B 与仓库“程序化生成”方向一致但 L+。建议 A 先落地、B 作为后续替换（两者可用 `gen_check` 式逐 texel 对比）。
2. **是否重写 vdata/TWV1 格式**：这是材质 M2 的硬前置；格式变更会影响 `village_check.exe` 与缓存 `gen_cache/`，需要一次性带版本号/缓存失效策略。
3. **G1/G7 的重构会改变村庄资产三角形预算**（75k → ~100k+），但这是 trivial 的量级；反而能删掉“部分道具漂浮碎片”和重复几何。
4. **S1 的“生成后丢弃”** 与 `village.inc:9`、`props.inc:925` 的注释不符（注释说“verbatim”，实际是手搓）。计划里应把这条注释一并修正，避免后续再被误导。
5. 本审计没有修改 `MANIFEST.md`/`RUN.md`；两者对资产/流程的描述已与当前 `TW_ASSET_DIR`/生成器现状不一致，恢复资产时应同步更新（尤其 `props/DIR` 的写死路径）。
