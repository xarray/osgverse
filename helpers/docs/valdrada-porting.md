# Valdrada 场景移植：静态与动态对象的完整流程

本文记录在 osgVerse 里重建 valdrada（纽约）场景的**方法**：分层架构、可复用组件、移植一个“区块”的步骤、
验证手段、踩过的坑，以及**换城市时哪些能直接用、哪些必须重做**。
数据格式见 [`valdrada-data.md`](valdrada-data.md)。

---

## 0. 结论速览

| 层 | 归属 | 换城市是否复用 |
|---|---|---|
| 瓦片读取/渲染（`applications/valdrada/ctl1/*`） | 应用侧 | **复用**，只需数据同构 |
| 两个注册表（建筑过滤/收集、地面改裁）+ 放置排除 | 引擎侧 | **复用** |
| `valdrada_kit.h`（批次/盒体/柱体/墙面帧/UV） | 应用侧 | **复用** |
| 文字图集（`valdrada_ads.cpp`，Drawer2D） | 应用侧 | **复用**（换品牌文案即可） |
| 各区块构建器（`valdrada_tsquare/w125/bethesda/...`） | 应用侧 | **半复用**：结构照搬，数据/测量换新 |
| 客户端数据解析（`*.js` 常量） | 应用侧 | 需按新城市的数据重写（保持三种形状） |

一句话：**引擎侧与工具层是通用的；应用侧是“配方”，换城市改配料不改做法。**

---

## 1. 分层架构

```
applications/valdrada/ctl1 Ctl1Tile：把瓦片 section/bldg/roads/terrain 变成几何
  ├─ 地面 section 循环  → 标线剔除 → 地面改/裁（Ctl1GroundFilter）→ 材质
  ├─ makeTerrain        → 自动下沉 → 地面改/裁（applyTerrain）
  ├─ makeBuildings      → 地标替换 / 建筑过滤（Ctl1BuildingFilter）/ 收集（Collector）
  └─ buildRoadGraph     → Ctl1RoadGraphManager（全局路网，含 pedestrian 位）
readerwriter/
  ├─ Ctl1BuildingFilter / Ctl1BuildingCollector
  ├─ Ctl1GroundFilter（addCut / addLevel / addLevelPolygon / setSections）
  └─ Ctl1RoadGraph（Ctl1RoadEdge: width/lanes/rclass/pedestrian/name/mouth）
applications/valdrada/
  ├─ valdrada_kit.h        批次、addGeode、boxAt/cylinderAt/barAt、Frame3/box3/panel3、quadUV
  ├─ valdrada_placement.h  放置排除区（凸多边形）
  ├─ valdrada_ads.cpp      2048² 文字图集（Drawer2D/ThorVG）+ 广告牌放置
  ├─ valdrada_tsquare.cpp  时代广场（步行走廊、Duffy 岛、TF31/TF32、TKTS 台阶）
  ├─ valdrada_w125.cpp     西 125 街（Apollo、摊贩、州政府广场、Studio Museum）
  ├─ valdrada_bethesda.cpp Bethesda 露台（地面下沉、水池、台阶、拱廊）
  ├─ valdrada_cppark.cpp   中央公园（湖泊/岩石/车道/1.7 万棵树；避让排除区）
  ├─ valdrada_bryantpark.cpp / valdrada_park.cpp / valdrada_elevated.cpp / valdrada_bridges.cpp
  ├─ valdrada_traffic.cpp  车辆原型注册表（fleet24 GLB 拆分车体/四轮 + 车型元数据）+ 路缘停放车
  ├─ valdrada_roadnav.h    车道偏移/路口贝塞尔连接（车流与行人共用）
  ├─ valdrada_dynamic.cpp  运动学车流 + 信号灯相位动画（ctl1/Ctl1Signals.h 收灯杆）
  ├─ valdrada_peds.cpp     程序化关节行人 + 步态动画（CPU 驱动）
  └─ valdrada_trains.cpp   高架 IRT 列车（elevated.json 轨道）
```

**核心原则**：应用层只在“启动时注册意图 + 构建几何”，**不改插件内部**；
插件只暴露三样能力：改地面、过滤/收集建筑、给路网打标记。

---

## 2. 可复用组件（换城市不用改）

### 2.1 `valdrada_kit.h`
* `Batch`：合并三角形 + 可选 `texCoord0/1`（`quadUV`），一个材质一个 geode。
* `col(r,g,b)`：sRGB × `COLOUR_GAIN=0.72`（本管线曝光偏热，未贴图的顶点色会被冲白）。
* `boxAt/boxC/cylinderAt/barAt`：地面帧（`c + u*along + b*across`，z 上下）。
* `Frame3` + `box3/panel3`：**墙面帧**（`c + u*along + n*out`，y 上下），立面/雨棚/开洞都用它。
* `addGeode`：统一挂 ORM 1×1 纹理（unit 3）+ 解耦管线 mask（`DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK`）。

### 2.2 地面编辑 `Ctl1GroundFilter`
* `setSections({...})`：只改这些地面段。
* `addCut(polygon)`：多边形内的三角形**精确裁掉**（逐边 Sutherland–Hodgman；外部扇形 + 内部余量）。
* `addLevel(box, delta, feather)` / `addLevelPolygon(poly, delta)`：抬升/下沉，顶点级，跨边界自动细分。
* 插件在两处调用：section 生成前（`applySection`）、地形网格自动下沉后（`applyTerrain`）。

> 与客户端 `apply(tile, ox, oz)` 一一对应：客户端改 `tile.S[name]`，我们改同一份 section 汤。

### 2.3 建筑过滤/收集 `Ctl1BuildingFilter` / `Ctl1BuildingCollector`
* `addSkip(x, y, r, maxHeight, maxArea)`：整条记录丢弃（替换体量、清掉占位盒子）。
* `addRegion(x0,y0,x1,y1)`：把区域内建筑记录回传给应用（`ring/baseY/height/style`），
  用于“把东西挂到真实立面上”（广告牌）。`getRevision()` 变化即需要重建。

### 2.4 放置排除 `valdrada_placement.h`
`addExclusion(polygon)` / `excluded(x,y)`：让**按数据摆放**的图层（树、车道、家具）避开被挖开的区域。
Bethesda 的坑就是靠它把 1.7 万棵树中的侵入者挡在外面（日志 `skipped by exclusion: 8`）。

### 2.5 文字图集 `valdrada_ads.cpp`
`osgVerse::Drawer2D`（`osg::Image` + ThorVG 软件光栅，**无需 GL 上下文**）在启动时画 2048²、16 个 512² 单元：
渐变 + 光晕 + 词标 + 分隔线 + 文案 + 页脚，屏幕型加扫描线与滚动字幕。
贴图只挂 **unit 0（DiffuseMap）**，不挂 EmissiveMap——延迟管线把 emission 无条件相加，
本工程是固定白天曝光，双挂会把板面变成灯箱。`--dump-ads FILE` 可导出图集核查。

---

## 3. 移植一个“区块”的标准流程

以 W 125th 的 Apollo 为例，8 步：

1. **找数据**：`client/src/city/w125cData.js` 的 `APOLLO`（前墙两端点）、`FACADE`（比例）、`STREET`（帧）。
2. **建帧**：`Frame3 f; f.c = osg(west end); f.u = normalize(east-west)（注意 z 取负）; f.n = 外法线`。
   > 外法线必须是 `(-uz, -ux)`；写反会把整栋立面塞进楼里（我们踩过）。
3. **搭体量**：只用 `box3/panel3`，尺寸直接来自数据（如 `win2/span/win3/frieze/cornice/bal`）。
4. **细节**：洞口 → 玻璃面板 + 竖梃；挑出构件 → 从墙面帧向外；招牌 → 备用 `sign` 批次（浅色）。
5. **地面关系**：确认基准高度（人行道 3.52 / 车行道 3.385）；需要下沉就用 `Ctl1GroundFilter`。
6. **避让**：别的图层按数据摆的东西（树、家具）如果会被压住，注册排除区。
7. **接入**：`valdrada_main.cpp` 加开关（`--no-xxx`）与构建调用；依赖流式瓦片的（广告牌）用 FRAME 事件处理器
   在 `getRevision()` 稳定后构建一次。
8. **验证**：截图 + 日志计数 + A/B 开关 + 默认机位回归（见 §4）。

### 3.1 街区级（走廊）对象
`valdrada_tsquare.cpp` 是模板：从 `Ctl1RoadGraphManager` 取**有名字的 pedestrian 记录**作为步行带、
`inCarCorridor` 判定横穿车道、沿站号采样放家具；Duffy 岛用四条街线半平面裁剪出多边形。

### 3.2 立面级（挂件）对象
广告牌是模板：`Ctl1BuildingCollector` 给回真实记录 → 取朝向广场轴线的正面 → 按 4:3 出板 →
`Batch::quadUV` 映射图集单元 → 一个 draw call。

### 3.3 地形级（挖填）对象
Bethesda 是模板：注册 `addLevelPolygon`（地面下沉）+ 排除区（植被）→ 建挡土墙/铺装/台阶/水池。
需要“干净坑口”而不是缓坡时，用 `addCut`（注意：跨坑的大草坪面要能细分，否则留在原地）。

---

## 4. 验证手段

| 手段 | 用法 |
|---|---|
| 截图 | `work/shot_tsq.ps1 -name X -eye x,y,z -center x,y,z -extra "--fov 65 --no-xxx"`，出图 + 日志 |
| A/B | 每个图层一个 `--no-*` 开关，对比差异区域（注意 **PowerShell 别用 `$args`** 传参） |
| 建筑记录 | `--dump-buildings`（先注册收集区域）核对质心/高度/面积 |
| 图集 | `--dump-ads FILE` 导出 PNG |
| 计数日志 | 每层启动打一行：ribbons / furniture / panels / trees / skipped by exclusion |
| 回归 | 默认机位一张 + Times Square 街景一张，确认无空洞/破面 |

**构建坑**：MSBuild 增量有时不重链 → 删 `compat_x64\bin\osgVerse_Valdrada.exe` 再 build；
DLL 要同步到 `sdk\bin`（和 `osg-build\compat_x64\sdk\bin` 的插件目录）；
日志是 UTF-16，用 `iconv -f UTF-16LE` 或 `Get-Content -Encoding Unicode` 读。

---

## 5. 坑位清单（都真实踩过）

1. **过期的客户端测量**：Studio Museum 注释写 22.3 m/930 m²，编译记录实际 42.4 m/1420 m² → 过滤器永不命中，
   新体量埋在旧楼里。**先 dump 再设阈值**。
2. **地块被合并**：小地块会被并进整块建筑（同一条记录），想只替换其中一段做不到，只能整体替换或做贴面。
3. **`cylinderAt` 的盖是实心圆**：水池用“实心鼓 + 水盖在上面”或专门的 `ringAB`，否则水面被石盖挡住。
4. **ThorVG 自上而下、`osg::Image` 自下而上**：图集画完要整体翻转行序，否则上下镜像。
5. **EmissionMap 是无条件相加**：白天场景双挂 Diffuse+Emissive = 灯箱。
6. **顶点色在热曝光下过曝**：统一 ×0.72，必要时按构件再压。
7. **墙面外法线**：`(-uz, -ux)`（client 外法线 `(-uz, ux)` 转到 OSG）。
8. **1 cm 级 z-fighting**：水面/池沿、铺装/地面，间距给到 10 cm 以上。
9. **地面三角形很粗**：按顶点抬升必须细分（我们实现为“按 level 差二分到 6 cm/1.5 m”），
   否则大面会整体倾斜盖住坑。
10. **`--agent` A/B 参数**：PowerShell 里 `$args` 是自动变量，赋值会被丢弃 → 用 `$exeArgs`。
11. **机位**：街景相机常落进行道树冠/楼里；先用高空俯视定位再拍近景。
12. **编译瓦片的“占位物”**：老图层（`valdrada_park` 的喷泉）可能用别的基准（NAVD88）悬空 13 m，
    新图层上线时要一并关掉旧占位（开关方向别写反）。

---

## 6. 换城市：能直接搬什么、要重做什么

**直接搬（0 改动）**
* `applications/valdrada/ctl1/*`（前提：瓦片数据同构，section 名字一致）
* `valdrada_kit.h`、`valdrada_placement.h`、`Ctl1GroundFilter`、`Ctl1BuildingFilter/Collector`
* `valdrada_ads.cpp`（换文案/配色即可）、静态车流框架

**改数据不改代码**
* 区域帧与标量位置（`STREET/C0/TH/o,u,n` 那一套）
* 图集里的品牌/文案
* 树木、车道、家具列表

**要重写**
* 每个区域的**构建器**（几何形状来自该城市自己的测量；结构照 §3 的模板）
* 高程基准表（人行道/车行道/草地三档）
* 图层的启用开关排序（谁覆盖谁）

**最小验收**：默认机位不崩、每层有计数日志、A/B 开关能单独关掉、截图里没有空洞/浮空/穿插。

---

## 7. 当前完成度与已知限制

已完成（均有截图与日志）：

| 区块 | 状态 |
|---|---|
| 编译城市本体（地面/建筑/家具/地形/路网/停放车） | 完成 |
| 时代广场：步行带、Duffy 岛铺装、TF31 家具 408 件、TF32 街道件 9 件、TKTS 台阶、广告牌 28 块、43 街岛征兵站 | 完成 |
| 西 125 街：Apollo 立面/雨棚/竖招牌、19 组摊贩、州政府广场 110 件、Studio Museum 体量、Park Ave 站房 + 4 个 Lexington 地铁口、Dinosaur BBQ、Riverside 高架 | 完成 |
| Bethesda 露台：地面下沉/挡土墙/大台阶/水池+天使像/拱廊/湖面/栏杆 | 完成（见下） |
| 中央公园：湖泊/岩石/车道/1.7 万棵树 + 排除区 | 完成 |
| Bryant Park、公园石拱/桥、高架铁路、跨河桥、天空/水 | 完成 |
| 动态层：车流/信号灯/行人/列车 + 环境预设/灯光/写实人群（2026-12-22/23） | 完成（见 §8） |

已知限制：

1. Bethesda 坑的**北半部仍露出一条草地**（未解决，但已排除了四条路径）：
   * 染色 `GROUND_STYLES.grass` → 该带变成品红，说明它用**草坪风格**上色；
   * `applySection` 在喷泉以北 30m 内**打印不到任何 grass 三角形**（`[GD]` 诊断），所以不是近瓦片 section；
   * 地形网格已按 16m 邻域跟随下沉，不是 `applyTerrain`；
   * 远地形（`terr`）与**远城市地毯**（`makeFarCity`）都已按编辑区丢格（`insideEdit`），仍不变。

   也就是说它来自第四条以外的路径——最可能是**宏观瓦片的 `pos` 网格**里被当作“地面”的三角面（同一 `makeFarCity`
   的另一段）、或某个仍带草坪色的 section（如 `grassU`/`path` 的混合）。下一步建议：在插件里用
   `osgUtil::IntersectionVisitor` 对该点取 drawable 名，或把 `applySection` 的探针改成“打印所有名字 + 顶点”。
   目前该带被挡土墙包住，视觉上像露台内的种植带，暂不影响整体。
2. Bethesda 台阶是叠箱近似，栏杆只有柱+扶手；拱廊内部未做。
3. 剧院雨棚（Kestrel，MQ32）已贴图集；店面招牌与街名牌仍待“按立面挑位置”的放置层。
4. Duffy/Cohan 铜像已建（共享参数化人像，Duffy 带凯尔特十字、Cohan 持杖带礼帽）；
5. W 125 街东段/西段已做（站房、4 个地铁口、Dinosaur BBQ、Riverside 高架）；Park Ave 的轨道与岛式站台由 elevated 层负责。
6. 广告牌只在 28 块（客户端 200+），密度按面积取前 N，可通过 `--billboards N` 调整。
7. 动态层目前是**绘制/动画**阶段：没有 IDM 跟驰、换道、避碰与信号联动（那属于下一步仿真）；昼夜环境预设、
   路灯/车灯 glow 与写实 `peds24` 人群已于 2026-12-23 移植；建筑窗光、雨雪天气与坐姿人群仍未移植；动态层是
   新的 TODO 行，见 `TODO_cn.md`。

---

## 8. 动态物体绘制与动画层（2026-12-22）

模块（均在 `applications/valdrada/`）：

| 文件 | 内容 |
|---|---|
| `valdrada_roadnav.h` | 共享路径工具：车道偏移 `laneOffsetAt`（与客户端 `traffic._laneOffsetAt` 同式）、`buildEdgeLeg`（按行车方向+右侧偏移生成腿）、`appendCubic`（路口三次贝塞尔连接） |
| `valdrada_traffic.{h,cpp}` | 车型原型注册表与停放车。扫描 `models/fleet24/*.glb`（优先 `taxi/suv/van/taxi2/...`，`--fleet-kinds N` 上限，缺省 8）；解析 GLB JSON 的 node `extras`（`hubs` 四轮轴心/半径、`wheelbase`、灯位）；用加载器导出的 `_WHEEL` 标签把每个 LOD 的几何拆成**车体 + 四轮**共享几何（原型坐标 +Y 前、+X 右、+Z 上、地面原点）。实例 = 根 `MatrixTransform` + `osg::LOD`（24m/78m 两档切换）+ 每车每档四个轮子的矩阵节点 |
| `valdrada_dynamic.{h,cpp}` | `ValdradaTrafficSystem`：运动学车流（沿路网边按车道偏移行驶、路口自动选下一段并平滑转弯、车轮转动/前轮转向、LOD、相机周围生成/远离回收）与信号灯（读取 `Ctl1Signals` 注册的瓦片灯杆位置，按 40s 相位批量开关红/黄/绿与行人手/走灯片；灯片按最近道路主轴分 NS/EW） |
| `valdrada_peds.{h,cpp}` | `ValdradaPedestrianSystem`：程序化关节人形（盒体+低模头部，顶点色衣/裤/肤/发/鞋），CPU 按髋-膝、肩-肘关节链驱动步态（摆臂、抬腿、步频随速度、步态起伏），沿路网人行道偏移（车行道半宽+0.65m；人行道标高 +0.14m）行走，路口三次贝塞尔衔接，相机周围生成/回收 |
| `valdrada_trains.{h,cpp}` | `ValdradaTrainSystem`：解析 `data/elevated.json` 的 `IRT Broadway–Seventh Avenue Line` 轨道折线（Catmull-Rom 平滑到 4m），两条轨道各一趟 6 节 R62A 风格低模列车（共享车厢几何，沿轨弯道贴线），到轨道尽头循环 |
| `ctl1/Ctl1Signals.h` | 信号灯杆实例注册表（每 tileId 可增删，互斥锁保护），`Ctl1Tile.cpp` 在家具记录 kind 5/6 时写入；静态红/黄灯片从瓦片原型移除，改由动态批绘制 |
| `ctl1/Ctl1Lamps.h` | 路灯（kind 2/3）实例注册表，`Ctl1Tile.cpp` 在家具记录处写入，动态层据此生成灯头 glow |
| `valdrada_glow.{h,cpp}` | 共享加法光晕：前向 shader（交叉四边形 + UV 径向衰减）、`GL_ONE/GL_ONE`、不写深度、`glowIntensity` uniform（白天 0 隐藏）；供路灯（core+halo）、车辆前后灯复用 |
| `valdrada_crowd.{h,cpp}` | 写实人群 `ValdradaCrowdLibrary`：peds24 `manifest.json`/`clips.json`+`clips_gen2.bin` 解析（gen2 66 骨、`s_neutral_walk` 步态、fixLoop 髋部归中、按 hips 高度缩放与地速配速）、GLB LOD2 顶点/关节/权重/`_SLOT/_CLS/_PART` 标签提取、CPU 线性混合蒙皮（G*IBM 层次四元数、glTF Y-up/+Z→Z-up/+Y）、`tex/albedo.ktx2`+`hair.ktx2` 所需图层打包装 2D atlas（sRGB 原样字节，避免与 PBR 的 pow(2.2) 二次线性化）并重映射 UV；**贴图必须走 DiffuseMap（unit 0）逐像素采样**，发丝卡片保留 alpha 交给 GBuffer `diffuse.a < 0.1` discard；`--crowd-templates N`（默认 6 模板，peds24 位于 `<exe>/../valdrada/models/peds24` 或 `--data` 的 `client/public/models/peds24`），加载失败或 `--no-crowd` 自动回退程序化行人 |
| `readerwriter/LoadSceneGLTF.cpp` | 通用加载器只保留 glTF/3D Tiles/3DGS 标准属性，并通过 `osgDB::Options` 的 `CustomAttributeFunction`（`setPluginData`，回调签名见 `LoadSceneGLTF.h` 的 `CustomAttributeFunc`）把未知属性交给调用者；提供 `LoaderGLTF::readScalarAttribute()` 供回调解码量化 byte/short/float 标量。Valdrada 在 `applications/valdrada/valdrada_gltf.h` 注册回调，把 fleet24 的 `_WHEEL`/`_LAMP` 与 crowd 的 `_SLOT`/`_CLS`/`_PART` 转为 `osg::FloatArray`（用户数据 `WheelIds`/`LampRoles`/`SlotIds`/`ClsIds`/`PartIds`）；`JOINTS_*` 额外导出 `JointIds`、量化 `WEIGHTS_*` 导出 `JointWeights` |
| `readerwriter/LoadTextureKTX.{h,cpp}` | 新增 `loadKtxLayers(file, layers, out, opt)`：KTX2 整图转码 RGBA32 后按需拷出指定数组图层（RGBA8、TOP_LEFT），供 peds24 人群贴图使用 |

命令行（默认全开，逐层 A/B）：

```
--moving-cars N      （默认 110，0 或 --no-moving-traffic 关闭）
--moving-radius M    （默认 420，出生环约 0.25R..R，回收 1.55R）
--peds N             （默认 90，0 或 --no-peds 关闭）
--ped-radius M       （默认 160）
--no-signals         （关闭动态灯片，保留瓦片灯杆）
--no-trains          （关闭高架列车）
--fleet-kinds N      （默认 8，只加载前 N 个存在的车型 GLB）
--time-of-day NAME   （day/golden/dusk/night 昼夜预设；快捷 --night/--dusk/--golden/--hour H）
--no-crowd           （关闭写实人群，回退程序化关节人形）
--crowd-templates N  （默认 6，peds24 写实模板数量上限）
--no-parked-cars / --parked-cars N （停放车：按道路 park 0/1/2 标志、路口 mouth 留空、单行方向与路缘 1.30m 偏移）
```

验证（compat_x64，默认已下载资产 + 原工程全量资产都跑过）：

* 构建：`cmake --build verse-build/compat_x64 --target osgVerseReaderWriter --config Release` 与 `... --target osgVerse_Valdrada --config Release`。
* 日志：`fleet taxi/suv/van: ... tris LOD0/1/2=.../wheels=1111`、`signals: N masts -> animated lens batches`、`signals t=...: NS=green EW=red → t=15.0s NS=amber`、`trains: 2 consists, 12 cars`、`parked cars: 420 vehicles`；无 `_WHEEL` Unsupported 警告。
* 场景：Times Square W46/7 AVE 街景可见黄色出租车沿单行方向驶过斑马线、路缘停放车辆与红车朝向正确、信号灯杆红/绿/黄灯片、近距离可见关节行人摆臂迈步；`--center 1088 3623 --data <上游全量 tiles>` 可见两列高架列车在曼哈顿谷高架上行驶。
* 性能：960×540、无停放车时约 122–127 fps；默认全开约 60 fps 量级。
* A/B：关闭各层的开关（`--no-*`）均能独立工作；同机位 `--no-peds --no-moving-traffic --no-signals --no-trains` 与全开对比确认新增物只来自动态层。
* 2026-12-23 第二阶段（绘制层遗留）：`LoadSceneGLTF`/`LoadTextureKTX` 重建后 `osgVerse_Valdrada` 通过；日志 `[Crowd] template ... atlas=2048x1024 (7 cells)`、`[Crowd] loaded 6 templates (24 albedo layers, 5 hair layers, clip 's_neutral_walk')`、`crowd layer: 6 templates`、`lamp glow: N luminaires`；街景截图（`-1225 -2699 4.3`→`-1238 -2690 4.3`，`--peds 24 --ped-radius 22`）可见 6 种写实男女行人（夹克/牛仔裤/肤色/背包/发丝）自然迈步；`--no-crowd` 回退程序化关节人形正常；`--time-of-day night|golden|dusk` 与默认 day 截图无回归（夜景路灯/车辆光晕可读、亮度正常）。
* 坑：①`std_pbr_lighting.frag.glsl` 对 DiffuseMap 采样值再做 `pow(..., 2.2)`，图集/贴图必须存**原始 sRGB**；若提前线性化，深色衣料会被压成纯黑并被蓝色天空高光主导（看起来像"深蓝噪点"）。②peds24 的 refT/refR/IBM 与 GLB 网格都在 glTF Y-up/+Z 前空间，蒙皮须在 glTF 空间计算后再旋转到 Z-up/+Y 前；不能先套加载器根的 Y→Z 矩阵。③`LoadTextureKTX.h` 需自带 `<osgDB/Options>` 才能被应用单独包含。

**仿真第一阶段（2026-12-23 已开始）**：绘制层遗留（环境预设、路灯/车灯 glow、写实 peds24 人群）已完成；剩下的
绘制项只有建筑窗光、天气雨雪与坐姿人群。`ValdradaTrafficSystem` 已接入 IDM 纵向控制（前车 60m 锥内找领航车 +
信号停止线虚拟前车；红必停、黄可停则停；`--no-idm` 回退运动学）与信号停止线联动：道路图 `Ctl1RoadNode::signal`
与边端点几乎不连通（176 个信号节点仅 1 个有出边），因此信号路口改用 `Ctl1Signals` kind 5 灯杆的 24m 邻域判定；
相位按车头朝向取 NS/EW 40s 周期。验证日志 `[Valdrada][Sim]`：EW 红灯期间 stopped(signal)=2、队列渐长
（avgSpeed 9.2→4.4），t=20 转绿后归零并恢复 9.0。剩余仿真：换道/避碰/路口让行、行人信号过街与避让、
ATRK/协议回放。
