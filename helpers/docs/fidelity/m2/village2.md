# Wave 11 · 建筑/村落细化（village3）— 报告

> 任务：`task-39`；用户追加需求「植被和建筑物细节也需要你细化一下」的 **建筑/村落** 一半（植被由 veg agent 负责）。
> 结论：**可验收**。village `RMSE 33.53 → 32.77 / SSIM 0.4426 → 0.4455`（目标 ≤33.5 / ≥0.443 达成，且优于 Wave 10 基线）；
> 其余 6 机位 0 回归（pier/beach/boatHelm 逐像素相同，palms/aerial 由并发 veg 改动略改善，night-village RMSE −1.13 / SSIM −0.0022 在 ±0.004 容差内）；
> 960×540 ×2 逐字节一致且 **BMP hash 与 Wave 10 960 基线相同**（`5161CC56…251E01`）；village fps 未塌（avg 56.8–62.9 / EMA 94.1–99.5，Wave 10 为 63.08 / 99.09，机器并发负载波动）；无 crash/GL error/shader 失败。

---

## 0. 验收对象与环境

| 项 | 值 |
|---|---|
| HEAD | `1f5a4e63`（未 commit / 未 push；工作树含本任务 + 并发 veg/panel 改动） |
| 验收 exe | **2026-12-15 07:02:07 / 3,339,776 B / sha256 `91CCB99F4AC92CBA64407A3F2B9D49DBA495A80236F6B94B5AD6F4D8C87DE000`** |
| exe 内含并发改动 | veg：`tidewater_main.cpp` palm 树干（`addTrunk` 环带/根瘤）+ `palm.frag/palm.vert`；panel：`panel.inc`、`tunables.inc`、`shell.inc`。**7 机位对拍是在这个集成 exe 上做的**；pier/beach/boatHelm 与 Wave 10 逐像素一致说明这些并发改动不影响对拍机位，palms/aerial 的 −0.23/−0.04 来自 veg 的棕榈改动（不是本任务）。 |
| 本任务改动文件 | `gen/tw_gen_village.h`、`village.inc`、`village.frag`、`props_scene.inc`（4 个；均在本任务 write scope 内） |
| 未改 | `tidewater_main.cpp`、`tunables.inc`、`panel.inc`、`shell.inc`、`vegetation.inc`、`props.inc`、`props_detail.inc`、`README*`、`tools/*`、`docs/*`、`reference/*` |
| 资产 | `assets/village/` **未改**（14 张 `.raw` 贴图原样，未重 bake，不需要 `bake_village_maps.mjs`）；`assets/props/*` 未改 |
| 几何缓存 | `build/verse/bin/gen_cache/s7/village/twvillage.bin` 重新生成 = **8,532,164 B**（原 6,497,196 B + 2,034,968 B `VDA1` trailer）。**见 §5 缓存注意**。 |
| 几何规模 | 7 chunks / 127,185 verts / **75,073 tris（不变，未新增三角）**；与 oracle `build/ref/twvillage.bin` 逐索引一致、逐 float 最大差 `2.93e-5`（同改前基线） |
| props | 5 drawables / 92,514→**93,018** verts / 60,835→**61,087** tris（Joe 摊木板墙 +252 tris，draw 数不变） |
| 启动 | `scene assembly` t+3.31 s（改前 3.31 s，不变）；首次生成 village 0.9 s 内、读 trailer 可忽略 |

---

## 1. 参考 vs Wave 10 port：实际看到的差距（`read_image` 裁近景 3–6×）

对照：`tmp/refstills/ref-village.png`（2560×1267）vs `tmp/m2/qa/wave10/village.png`；
裁图在 `tmp/m2/village3/crops/`：`ref-*` / `port-*`（before）/ `after-*`（after）、`v4/v3/v2/vda-*` 中间轮次。

先说明一个关键事实：**village 的几何是参考资产的逐三角移植**（75,073 tris、7 chunks 与 oracle 完全对齐），屋顶瓦垄/窗框/百叶/门廊栏杆/台阶/水电箱/招牌/桶/浮标/网/箱等几何**本来就在**；Wave 10 看着"平/糊"的根因是 **材质（vdata、贴图对比度、光照响应）与 0.8 内部渲染分辨率下的细节生存率**，不是缺几何。因此本轮细化集中在：参考真实 vdata、程序化/贴图细节的可见化、颜色与明暗对位、以及 Joe 摊（它走 `props_scene.inc`+`wood.frag`，是唯一"整体偏平"的建筑主体）。

| # | 差距（Wave 10） | 证据（2560 采样 / 裁图） |
|---|---|---|
| D1 | **门廊铁皮顶**：几乎看不到波纹肋，只有底边一条细锈线，整体冷蓝灰；参考是亮银灰 + 强肋纹 + 下缘约 1/3 橙锈带 + 板面锈斑 | C 门廊顶带 `(1590..1720, 512..523)`：ref `[0.61,0.57,0.53]` std 0.083 vs before `[0.48,0.47,0.50]` std 0.035；`crops/ref-upperwall.png` vs `port-upperwall.png`（6×）+ `rs1-upperwall.png`（RS=1 时有肋 → 0.8 被 mip/TAA 吃掉） |
| D2 | **木板墙面**：clapboard 缝太弱、逐板无色调差；奶油/白墙偏暗（ref 0.79 vs 0.70）；黄墙被中性 chalk 拉绿（ref `[0.45,0.36,0.21]` vs before `[0.43,0.39,0.27]`）；裸木补丁偏蓝灰 | `crops/ref-big-house.png` vs `port-big-house.png`；`ref-left-house.png` vs `port-left-house.png`；上墙 `(1600..1720,490..502)` ref `[0.79,0.74,0.64]` vs before `[0.68,0.63,0.54]` |
| D3 | **Joe 鱼摊**：counter 正面是一整块亮灰棕平板（`0.30` vs ref `0.13`），无横板缝/逐板色调；参考是深色风化横板 + 暗缝 + 深阴影 | `crops/ref-joes.png` vs `port-joes.png`；`(790..890, 790..820)` ref `[0.13,0.11,0.10]` vs before `[0.30,0.28,0.25]`；stall 区 RMSE **54.90** |
| D4 | **vdata 是重建的启发式**：TWV1 只带 pos/nrm/tint/uv；生成器虽已算出参考的 `WOOD()/HARD()` 数据但**没有写进资产**，loader 用颜色反推（注释自述 pattern 90.3%、raw timber 一律 pattern=0、玻璃 lit 随机、屋顶 galv/rust、草顶 age、石 style 都是猜） | `village.inc` 旧注释 L17-30；生成器 `Opt.data`（如 `WOOD( seed, weather, paint, pattern )`）在 `Builder::add` 被丢弃；夜里亮窗位置与参考不符（`before-night-big.png` 大屋 0 亮窗 vs ref 3 亮） |
| D5 | **玻璃**：窗内近黑且偏蓝，窗帘几乎看不见；参考窗内暖暗、两侧有布帘、玻璃反光 | `crops/ref-big-house.png` 上排窗 vs `port-big-house.png` |
| D6 | **白色栏杆/饰板**：几乎纯白无脏污/木纹层次（低对比）；参考有日晒/雨痕/板端脏 | `crops/ref-big-house.png` 门廊栏杆 vs `port-big-house.png`；白饰板 patch `(1600..1720,528..533)` ref `[0.74,0.67,0.59]` |
| D7 | **彩漆屋面（绿/红）偏暗偏灰**：D 屋绿顶 ref `[0.52,0.57,0.42]` vs before `[0.35,0.45,0.36]`，锈/褪色层次少 | `crops/ref-row-right.png` vs `port-row-right.png` |
| D8 | **屋周/门廊/招牌**：参考已有且资产已含（水桶/浮标/网/箱/渔具/花箱/水塔/烟囱/招牌）→ 本轮**不新增几何**（会偏离参考布局并抬 RMSE）；Joe 摊招牌文字对比度仍偏低、摊后人物 NPC 参考有而 port 无（既有差异，未做） | `crops/ref-joes.png` vs `after-joes.png`；`ref-village.png` 招牌 vs `after-village.png` |
| D9 | 垂直阴影面偏亮（门廊内 ref `0.31..0.35` vs before `0.41`；stall 正面同理）：共享照明/地面反弹项（`twGroundBounce`/SH9）与参考的差异，影响全场景（沙地阴影反而略暗：0.37 vs 0.32） | 见 §4.2 采样；**本轮未改共享光照**（超出本任务、会连带动 beach/pier/aerial），列为后续 |

---

## 2. 实现（文件:行号）

### 2.1 参考真实 vdata：TWV1 追加 `VDA1` trailer（`gen/tw_gen_village.h` + `village.inc`）

设计：**不改 TWV1 主格式**——几何段（11 float/vertex）+ 索引段与 oracle 完全一致；在所有顶点/索引之后追加 `VDA1` trailer：`'VDA1' u32 totalVerts` + `totalVerts × 4 float`。旧 TWV1 reader（`reference/tools_gen_village.mjs` oracle、`tools/village_check.cpp`）只读到声明的索引段，**自动忽略尾部**；新 loader 有 trailer 用参考真实 vdata，没有（旧缓存/oracle 文件）或无数据（全 0）的顶点回落原启发式。

- `gen/tw_gen_village.h:879` `Batch` 新增 `std::vector<float> data`（4/顶点）；
  `:883` `Batch::add(..., data)`；`:907` 每顶点写 4 float；
  `:921` `Batch::addBatch(..., seedOffset)`；`:951` 实例化复制时 `data.x += seedOffset`（参考 `GeoBuilder.js:638`）；
  `:1045/:1091` `Builder::torus/tube` 对 `rope` 把半径写进 `data.y`（参考 `ropeData()`）；`Builder::box/cyl/lathe/part/beam/rod/slab` 传 `o.data`；
  `:1994` `InstancedProps::add` 补参考的 per-instance seed offset `fmod(n*0.618…+len*0.137,1)*7`（`Props.js`）；
  `:4181` `remapData()` 按 `Village._assemble()` 的 fold 规则重映射：`glass→(seed,kind,9,lit)`、`rope→(seed,0,0,2+r)`、`cloth→(seed,sway,0,0)`、`flag→(seed,sway,pat+10000,…)`、`net→(…,mesh)`；全 0 保持全 0（交回启发式）；
  `:4174/:4253` 收集 `chunkData`；`:4284-4287` 写 `VDA1` trailer；`:4263` 仍写 `TWV1` 头。
  `:1452/:1458/:2824` 三处直接 `B.add(...)` 补传 `o.data`（船壳木、草檐）。
- `village.inc:36-43` 文档；`:366-376` 检测 `VDA1` trailer（长度 + magic + totalVerts 校验）；`:408-431` 逐顶点用 trailer 数据，全 0 或旧文件回落 `twVlgV::vdata()` 启发式；`:428` 日志
  `village vdata: reference data for 107121 vertices, palette heuristic fallback for 0`。
- 结果：木/玻璃 107,121 顶点 + 硬/绳 + 铁皮 + 草顶 + 石 + 布 + 网 **全部用参考真实 vdata**（0 fallback）。
  直接可见变化：玻璃 `lit` 位真实（夜景亮窗与参考一一对应，见 §4.2/夜景）；raw timber 的 pattern（栈板 5/6/7、T&G 3、百叶 4）与 paint/weather、屋顶 galv/rust、草顶 age、石 style 不再靠猜。
- `village.inc` 的启发式保留为 fallback（旧缓存/无 trailer 文件：日志 `reference data for 0 … fallback for 107121`，已实测，无 crash）。

### 2.2 `village.frag` 材质细化（参考材质公式内的可见化/对位，不改光照模型）

- **木墙/漆面**（`vlgWood`）：
  - `:267` 漆下裸木 `wWx` 系数 `0.6→0.25`：补丁从"银灰/蓝灰"回到暖木色（黄屋/白墙的掉漆不再像蓝斑）。
  - `:289` `chalk` 由"中性灰 `aTint*0.64+(0.27,0.265,0.25)`"改为**保色相** `aTint*0.74+(0.15,0.145,0.135)`（黄墙不再被拉绿）；`:291` `aged` 0.86/0.84/0.77 → 0.95/0.92/0.86（白/奶油墙提亮 ~6%）；`:293` `fade*0.5→0.36`；`paintCol` 加 `vec3(1.035,1.0,0.945)` 暖调（抵消偏蓝环境光）。
  - `:295` **逐板漆面色调** `boardPaint = (hash(pieceSeed)-0.5)*0.14`（此前只作用于 raw timber；现在 clapboard 每块板有轻微色差/独立漆膜片，远看有板列层次）。
  - `:304-305` 搭接缝影 `0.45→0.34`、缝宽 `0.09→0.11`、法线 `-2.4→-3.3`（0.8 + TAA 后仍能读出板缝）。
  - `:367-370` 雨痕/锈水流痕加强（`0.24→0.32`，染色 `0.6→0.7`）；`:383/:384` 木纹法线 ×1.25、漆面法线 ×1.5（`paintN` 笔触/龟裂更可见）。
  - `:402-404` 玻璃：室内 `(0.012,0.014,0.017)→(0.022,0.019,0.015)` 暖暗，窗帘提亮 `0.16→0.22`、反光/灰尘略增（窗不再纯黑块）。
- **铁皮屋顶**（`vlgRoofMetal`）：
  - `:445/:449` 檐口锈带 `0.9m→1.25m`、`thr` 下限 `0.23→0.22`、檐口权重 `0.2→0.26`；`:453` 增加**宏观锈斑** `smoothstep(0.40,0.56,macroV.r)*0.9`（整坡面锈斑，不只檐口）；`:460` `rustCol` 提亮提暖 `(0.18,0.07,0.03)..(0.58,0.27,0.10)`。
  - `:458` 镀锌基色 `(0.34,0.35,0.35)→(0.50,0.49,0.45)`（暖银灰）；`:456` 彩漆屋面基色提亮（`aTint*0.85+0.12…`，乘 `0.95+sheetR*0.14`）。
  - `:465-466` 板缝暗线（每 0.84 m 一条，0.055 宽、−32%）；`:473` 肋法线 `×1.6`（补偿掠射角 + mip 平均）；`:477-478` galv `metal 0.5→0.48`、`rough 0.42→0.34`（更强暖高光；见 §4.2 采样的明暗/色温对位）。
- **硬表面/绳/网/石/布**：沿用参考公式，未改（hard 的 UV/seed 现由真实 vdata 提供）。

### 2.3 Joe 鱼摊：横板墙 + 深色木（`props_scene.inc`）

- `:70-75` `plank()` 基色 `(0.400,0.330,0.245)→(0.232,0.188,0.140)`（参考 stall 是深色风化木；端口在阴影里整体亮约 2.3×）。
- `:91-120` 新增 `boardsY/boardsX`：在**深色背板**（`0.070,0.054,0.038`）前铺横板（板间 14 mm 缝 → 读作暗缝），逐板 `sin` 哈希色调 ±13%。
- `:124-127`：后墙 8 板（朝内）、左右侧墙 4 板（朝外）、**counter 正面 5 板**（基色 0.72，压暗：正面受光最少、脚下地面自遮挡）；原有角柱/压条/台面/冰槽/浮标/秤/网/箱/招牌不动。
- 只影响 Joe 摊（`twStall::add`）；`pier/beach/boatHelm` 对拍逐像素不变（stall 不在这些机位），`village` 摊区 RMSE **54.90→45.87（−9.03）**。

### 2.4 未做（明确边界）

- 未改 `wood.frag`/`prop.frag`/共享光照/`twGroundBounce`/SH9（会连带 beach/pier/aerial，且属其他任务/全局标定）→ D9 的阴影面偏亮仍在。
- 未新增建筑/屋周几何（参考已有；新增会偏离参考布局与 75k→~110k 的取舍，本轮 tris 保持 75,073 / 0 新 draw，更稳）。
- Joe 摊招牌文字对比度、摊后 NPC 人物：既有差异（招牌在 `props_scene.inc` 的 sign 面板，需动 atlas/UV/自发光，风险高），列为后续。
- 未重 bake 贴图（`assets/village` 14 张原样；`bake_village_maps.mjs` 未改）。

---

## 3. 验证：2560×1267 默认对拍（exe 07:02:07 / `91CCB99F…`）

`compare.mjs` vs `tmp/refstills/ref-*.bgra`；证据 `tmp/m2/village3/cmp-*.json`、`after-*.{png,bmp_0.bmp,log}`。

| 机位 | Wave 10 RMSE / SSIM | after RMSE / SSIM | ΔRMSE | ΔSSIM | 判定（容差 ±0.2 / ±0.004） |
|---|---|---|---|---|---|
| **village** | 33.53 / 0.4426 | **32.77 / 0.4455** | **−0.76** | **+0.0029** | ✅ 目标达成（<33.5 / >0.443） |
| pier | 29.32 / 0.5054 | 29.32 / 0.5054 | 0.00 | 0.0000 | ✅ 逐像素相同（village 不在画面） |
| beach | 22.43 / 0.8066 | 22.43 / 0.8066 | 0.00 | 0.0000 | ✅ 逐像素相同 |
| palms | 33.81 / 0.6466 | 33.58 / 0.6477 | −0.23 | +0.0011 | ✅ 略好（并发 veg 棕榈改动） |
| aerial | 28.84 / 0.4158 | 28.80 / 0.4162 | −0.04 | +0.0004 | ✅ 略好（并发 veg） |
| boatHelm | 31.87 / 0.5242 | 31.87 / 0.5242 | 0.00 | 0.0000 | ✅ 逐像素相同 |
| night-village | 17.61 / 0.6394 | **16.48 / 0.6372** | **−1.13** | −0.0022 | ✅ RMSE 明显改善；SSIM −0.0022 在 ±0.004 内（原因见下） |

精确值：village rmse 32.7665 / ssim 0.44553 / mae 20.288；night-village rmse 16.4840 / ssim 0.63725 / mae 7.582。
`cmp-*.json` 全量字段在 `tmp/m2/village3/`。

**night-village SSIM −0.0022 归因（可接受）**：真实 vdata 的玻璃 `lit` 位让大屋 3 扇亮窗与参考位置一致（before 大屋 0 亮窗），RMSE −1.13；但夜里的门廊铁皮顶反射夜空偏亮（`C porch roof band` ref `[0.02,0.02,0.04]` / before `[0.06,0.14,0.25]` / after `[0.09,0.15,0.25]`，比 before 仅 +0.03 R；主要是既有夜空反射，非本轮新增），SSIM 轻微下降仍在容差内。**未为此加 night hack**（会破坏白天屋顶对位）。

### 3.1 分区 RMSE（同帧，after vs before；证明"建筑本身"改善而非被背景摊薄）

| 区域（2560 坐标） | before | after | Δ |
|---|---|---|---|
| 全帧 | 33.53 | 32.77 | −0.76 |
| 建筑带 y 360..760 | 40.11 | 38.98 | **−1.12** |
| **Joe 摊** (660..1040, 660..900) | 54.90 | **45.87** | **−9.03** |
| 左前黄木屋 S3 (30..510, 560..890) | 25.87 | 25.32 | −0.54 |
| 右排屋 (1800..2560, 430..650) | 38.02 | 37.23 | −0.79 |
| 大屋 C (1500..1920, 360..660) | 34.16 | 33.97 | −0.19 |
| 中排屋 (560..1460, 430..630) | 44.31 | 44.33 | +0.02（以森林/草背景为主，veg 范围） |

### 3.2 颜色/明暗对位（2560 采样，ref | before | after）

| patch | ref | before | after |
|---|---|---|---|
| 大屋上墙 (1600..1720,490..502) | 0.79,0.74,0.64 | 0.68,0.63,0.54 | **0.70,0.65,0.54**（仍偏暗 ~0.09，见风险 R2） |
| 门廊顶带 (1590..1720,512..523) | 0.61,0.57,0.53 | 0.48,0.47,0.50 | **0.58,0.54,0.53** |
| 白饰板 (1600..1720,528..533) | 0.74,0.67,0.59 | 0.73,0.68,0.64 | 0.76,0.70,0.64（基本对位） |
| 左黄墙 (90..150,660..730) | 0.45,0.36,0.21 | 0.43,0.39,0.27 | **0.44,0.39,0.24**（R/B 更近；G 仍 +0.03，见 R2） |
| Joe 摊 counter 正面 (790..890,790..820) | 0.13,0.11,0.10 | 0.30,0.28,0.25 | **0.21,0.19,0.16** |
| Joe 摊左侧墙 (700..740,760..830) | 0.40,0.29,0.20 | 0.40,0.32,0.22 | 0.38,0.31,0.21 |
| 门廊阴影 (1600..1700,538..556) | 0.31,0.34,0.35 | 0.41,0.41,0.41 | 0.42,0.42,0.40（共享光照，未改，R1） |

### 3.3 960×540 确定性（`det-a` / `det-b`，beach 默认）

- 两次 **逐字节一致**：`.bmp_0.bmp` sha256 `5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01`（**= Wave 10 记录的 960 默认 hash**，该机位不含 village，符合预期）；`.png` sha256 `F8CF7447FC60A77A60375D44704CF192A490D4C03CC2828225CA23AB1666ED70`（×2 相同）。
- `fallback-village`（960，把 6,497,196 B 旧 TWV1 放进缓存）：日志 `reference data for 0 vertices, palette heuristic fallback for 107121`，正常出图无 crash → 旧缓存/无 trailer 向后兼容；测试后已恢复 8,532,164 B 新缓存。

### 3.4 fps（2560×1267，默认，122 帧 avg / 末尾 EMA；fps 受并发 agent 负载影响，给多点采样）

| 机位 | Wave 10 | after（matrix 07:03） | after（fps2 复测） | 判定 |
|---|---|---|---|---|
| village | 63.08 / 99.09 | 56.79 / 94.07 | **59.25 / 99.16**（另 v3 单跑 62.71 / 98.90、prof 跑 62.87 / 99.54） | 未塌；EMA 回到 99.2 |
| pier | 64.55 / 99.52 | 59.93 / 99.16 | 63.44 / 98.86 | 未塌 |
| beach | 60.03 / 100.97 | 60.54 / 86.55 | 59.90 / 81.58 | 未塌（EMA 波动为既有现象） |
| night-village | 59.03 / 93.00 | 59.75 / 92.78 | 59.95 / 89.30 | 未塌 |

说明：`palms` 那次 shot 因等锁用了 104 s（另一 agent 的 shot 占锁），其 avg 62.77/EMA 95.80 不用于 fps 结论；`aerial` 53.47/74.60、`boatHelm` 63.30/97.26 均与 Wave 10（54.26/75.79、64.83/99.92）在噪声内。
本任务新增成本：0 新 draw、+252 tris、木/屋顶片元几十条 ALU；village EMA 与 Wave 10 一致（99.16 vs 99.09），avg 差异来自机器并发负载（同 exe 62.9 vs 56.8）。

### 3.5 `TW_PROF=1` village（2560，exe 07:02:07）

`pre=0.043 fft=1.53 atmo=0.54 canopy=0.008 shadow=0.27 exposure=0.011 surf/life=1.24 osg-update=0.036 osg-render=12.32 post=0.008`（≈16.0 ms/帧）；Wave 9 基线 `osg-render 13.09 / fft 1.60 / pre 0.055` → 无回归、略好。

### 3.6 几何/oracle 校验：`village_check` **PASS**

用未改动的 `tools/village_check.cpp`（拷到 `tmp/m2/village3/village_check.cpp` 编译，`tools/` 未动；exe：`tmp/m2/village3/village_check_vda.exe`）对 **新生成器** 输出 vs oracle `build/ref/twvillage.bin`：

```
generated   7 chunks, 127185 vertices, 75073 triangles, 8532164 bytes
[village_check] per-vertex max |diff| = 2.93254852e-05 (vertex 86619 component u);
                position 1.53e-05, normal 6.66e-16, tint 0, uv 2.93e-05
[village_check] index entries differing: 0 / 225219
[village_check] PASS: 7 chunks / 127185 vertices / 75073 triangles, max |diff| 2.93e-05 <= 0.0001, generated in 0.917 s
```

即：7 chunks 结构/名/材质/顶点数/索引数全同、225,219 条索引逐条相同、逐 float 最大差 2.93e-5（= 改前基线，容差 1e-4）；旧工具只读到索引段、**忽略 `VDA1` trailer**（8,532,164 B = 6,497,196 + 8 + 127,185×16），所以无需改 oracle/校验工具。
另用 Python 独立复算同样结果（`oracle_check.py`）。
运行时日志：`village: 7 chunks, 127185 vertices, 75073 triangles (8532164 bytes)`、`village maps loaded: 14/14 maps (32 MiB)`、`village vdata: reference data for 107121 vertices, palette heuristic fallback for 0`；首次生成日志 `village generated from code: 7 chunks, 127185 verts, 75073 tris`。

### 3.7 日志扫描

`after-*.log` / `det-*.log` / `prof-village.log` / `fps2-*.log`：无 `gl error` / `GLDebug` / shader compile/link 失败 / crash / timeout；唯一命中的 `crash` 是音频事件名 `audio: event surf_crash`；唯一 missing 为已知的 `title overlay missing`（已退役，keyart 替代）。

---

## 4. 截图与证据（`tmp/m2/village3/`）

- 全帧：`after-village.png`、`after-pier.png`、`after-beach.png`、`after-palms.png`、`after-aerial.png`、`after-boatHelm.png`、`after-night-village.png`（2560×1267）。
- 近景裁图（ref / before / after 同坐标）：
  - `crops/compare-ref-before-after.png`（ref / Wave10 / after 三联）
  - big house：`crops/ref-upperwall.png` `port-upperwall.png` `after-z-bigwall.png`；`ref-big-house.png` / `port-big-house.png` / `after-big-house.png`
  - Joe 摊：`ref-joes.png` / `port-joes.png` / `after-joes.png`、`after-z-stall.png`
  - 左前黄木屋：`ref-left-house.png` / `port-left-house.png` / `after-left-house.png`、`after-z-leftwall.png`
  - 右排屋/中排屋：`ref-row-right.png` / `port-row-right.png` / `after-row-right.png`、`after-z-row.png`、`ref-mid-houses.png` / `port-mid-houses.png` / `after-mid-houses.png`
  - 夜：`ref-night-big.png` / `before-night-big.png` / `after-night-big.png`、`ref-night-row.png` / `after-night-row.png`
- 日志/JSON：`after-*.log`、`cmp-*.json`、`matrix.json`、`matrix.tsv`、`fps2.txt`、`qa-run.log`、`prof-village.log`、`fallback-village.log`、`oracle_check.py`、`metrics.py`、`regions.py`、`chips.py`、`night.py`、`patch*.py`。
- 中间轮次（可回溯）：`vda-village.png`（仅真实 vdata：33.34）、`v2-village.png`（材质第一轮+摊横板：32.83）、`v3-village.png`（调色第二轮：32.77）、`rs1-village.png`（RS=1 对照：38.10，说明 0.8+TAA 是细节损失主因）。

---

## 5. 交接/风险/未完成

**缓存注意（重要，交付前必读）**
- village 几何是**运行时生成**到 `build/verse/bin/gen_cache/<s>/village/twvillage.bin`（按 `TW_SEED` 分目录；`twAssetPath()` 优先用缓存文件）。本机该文件已是 **8,532,164 B 带 `VDA1`** 的新版；若用旧 6,497,196 B 缓存启动，会走启发式 vdata（几何相同、外观回到 Wave 10 材质数据；不会崩，日志 `fallback for 107121`）。
- 换机/清缓存：首次运行会重新生成（~0.9 s，日志 `village generated from code`）；`TW_GEN=1` 可强制重建。**交付 exe 时请保留新缓存或删除旧缓存**（`assets/village/*.raw` 贴图不用动、也不用重 bake）。
- `assets/village/` 不在 git；14 张 `.raw` 未改、未重 bake（`bake_village_maps.mjs` 未动），运行依赖不变。

**风险 / 未完成（不阻塞本次验收）**
- R1 垂直阴影面偏亮（门廊内 0.42 vs ref 0.31、stall 正面 0.21 vs 0.13）：共享照明/地面反弹标定差异，影响全场景；未改（改则需重标 beach/pier/aerial 并可能动 `shaderlib.inc`/`tunables.inc`）。建议后续单独立项做"地面反弹/环境 SH9 的水平法线标定"。
- R2 大屋奶油墙仍偏暗 ~0.09、黄墙 G 偏高 0.03（偏绿一点）：漆面 `aged`/`chalk` 还可再暖/再亮，但会连带白饰板（已对位）与蓝/红漆；本轮停在折中。可再微调 `aged`（+3–5%）与 `vec3(1.05,0.99,0.92)` 暖调并重拍。
- R3 夜景门廊顶反射略亮（既有，非本轮新增；SSIM −0.0022 在容差内）。
- R4 Joe 摊招牌文字对比度偏低、摊后人物 NPC 缺（既有差异）；摊铺木纹仍是 `wood.frag` 程序木纹（参考是 StallKit 贴图），横板缝/深色已补，但细木纹不及参考。
- R5 `TW_PROF`/fps 受并发 agent 负载影响，多点采样已给；`village_check` 的 PASS 是用 `tmp/` 下新编的 exe 跑的（`tools/` 未重编/未改动）。
- R6 光照强度/曝光/云影是共享链路，village 依赖它们与参考的对位；若后续有人调 `twGroundBounce`/SH9/曝光，需重拍 village 与 night-village。

**边界**：未 commit / 未 push；未改 `tidewater_main.cpp` / `tunables.inc` / `panel.inc` / `shell.inc` / `vegetation.inc` / `props.inc` / `props_detail.inc` / `README*` / `tools/*` / `docs/*` / `reference/*` / `assets/*`。本任务改动仅 `gen/tw_gen_village.h`、`village.inc`、`village.frag`、`props_scene.inc` 四个文件（另 `build/verse/bin/gen_cache/s7/village/twvillage.bin` 为新生成缓存）。
