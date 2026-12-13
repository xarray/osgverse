# Valdrada 场景移植：静态与动态对象的完整流程

本文记录在 osgVerse 里重建 valdrada（纽约）场景的**方法**：分层架构、可复用组件、移植一个“区块”的步骤、
验证手段、踩过的坑，以及**换城市时哪些能直接用、哪些必须重做**。
数据格式见 [`valdrada-data.md`](valdrada-data.md)。

---

## 0. 结论速览

| 层 | 归属 | 换城市是否复用 |
|---|---|---|
| 瓦片插件（`plugins/osgdb_terrain`、`readerwriter/Ctl1*`） | 引擎侧 | **复用**，只需数据同构 |
| 两个注册表（建筑过滤/收集、地面改裁）+ 放置排除 | 引擎侧 | **复用** |
| `valdrada_kit.h`（批次/盒体/柱体/墙面帧/UV） | 应用侧 | **复用** |
| 文字图集（`valdrada_ads.cpp`，Drawer2D） | 应用侧 | **复用**（换品牌文案即可） |
| 各区块构建器（`valdrada_tsquare/w125/bethesda/...`） | 应用侧 | **半复用**：结构照搬，数据/测量换新 |
| 客户端数据解析（`*.js` 常量） | 应用侧 | 需按新城市的数据重写（保持三种形状） |

一句话：**引擎侧与工具层是通用的；应用侧是“配方”，换城市改配料不改做法。**

---

## 1. 分层架构

```
plugins/osgdb_terrain     Ctl1Tile：把瓦片 section/bldg/roads/terrain 变成几何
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
  └─ valdrada_traffic.cpp  静态车流（fleet24 车型；跳过 pedestrian 边）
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
* `plugins/osgdb_terrain` + `readerwriter/Ctl1*`（前提：瓦片数据同构，section 名字一致）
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
| 编译城市本体（地面/建筑/家具/地形/路网/静态车流） | 完成 |
| 时代广场：步行带、Duffy 岛铺装、TF31 家具 408 件、TF32 街道件 9 件、TKTS 台阶、广告牌 28 块、43 街岛征兵站 | 完成 |
| 西 125 街：Apollo 立面/雨棚/竖招牌、19 组摊贩、州政府广场 110 件、Studio Museum 体量、Park Ave 站房 + 4 个 Lexington 地铁口、Dinosaur BBQ、Riverside 高架 | 完成 |
| Bethesda 露台：地面下沉/挡土墙/大台阶/水池+天使像/拱廊/湖面/栏杆 | 完成（见下） |
| 中央公园：湖泊/岩石/车道/1.7 万棵树 + 排除区 | 完成 |
| Bryant Park、公园石拱/桥、高架铁路、跨河桥、天空/水 | 完成 |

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
