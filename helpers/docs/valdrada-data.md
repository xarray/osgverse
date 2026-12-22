# Valdrada 的数据形式（换城市前的必读）

本文记录 valdrada（纽约）场景所依赖的**全部数据形式**：坐标系与高程基准、编译瓦片（tile）的二进制布局、
路网记录、以及客户端（three.js）各区域模块的数据文件。目标是：**换一个城市时，只要能产出同样形状的数据，
本仓库的移植代码不需要改结构**（见 `valdrada-porting.md` 的复用清单）。

---

## 0. 结论速览

| 数据层 | 形式 | 谁生产 | 我们用它做什么 |
|---|---|---|---|
| 坐标/高程 | `project(lon,lat) → (x east, z south)`，OSG 存 `(x, -z)` | `shared/geo.js` | 所有图层摆位 |
| 编译瓦片 | `<tx>_<tz>.json` 头 + `.bin` 分 section 的 float/byte 汤 | valdrada 编译器 | 城市本体（地面/建筑/家具/地形） |
| 路网 | 瓦片 `roads`（24B/条）+ `roadVerts` | 同上 | 街道、车道、步行街、桥 |
| 区域数据 | 每区域一个 `*.js`（数组/常量） | 客户端作者手写（多为 OSM 实测） | 广场家具、剧院、露台等“附加物” |
| 地标 | `landmarks.json` + `landmarks_l6.bin` | 客户端 | 需要替换体量的地标 |

**关键点**：城市本体是“数据”，区域附加物也是“数据”；我们没有任何一种情况需要改数据格式，
只依赖“位置 + 尺寸 + 朝向”三件事。

---

## 1. 坐标系与高程基准

`client/src/shared/geo.js`：

```js
const LAT0 = 40.7831, LON0 = -73.9712;
const mLat = 111132, mLon = 111320 * Math.cos(LAT0 * Math.PI / 180);
project = (lon, lat) => [(lon - LON0) * mLon, -(lat - LAT0) * mLat];  // (x east, z south)
```

* **客户端**：`x` 向东、`z` 向南（曼哈顿为负 z 表示更北，例如 125 街 `z ≈ -2980`）。
* **场景（OSG）**：`(x, y, z) = (data.x, -data.z, height)`，即 **+y 向北、+z 向上**。
* 方向向量同理：`(dx, dz) → (dx, -dz)`；以帧 `(o, u, n)` 描述的区域，`n` 也要取 `-nz`。
* 反算：`osg_y = (lat - LAT0) * mLat`，注意**不要**直接写 `-(lat-LAT0)*mLat`（那得到的是 client z）。

高程基准（实测，单位米）：

| 位置 | 值 | 说明 |
|---|---|---|
| 街道车行道（Times Square / 125 街） | 3.371–3.385 | 路网 `roadVerts` 的 y |
| 人行道 / 路缘顶 | 3.52 | 编译 section `sidewalk` / `curb` |
| 草坪（Duffy 岛、中央公园） | 3.512 | section `grass`，客户端称 `CP_DATUM = 3.51` |
| 公园地形 | `CP_DATUM + 起伏` | `cpRelief` 提供 bil 起伏 |
| Bethesda 下露台 | 上露台 − 5.79 | `DROP`，湖面再低 0.95（`FREE`） |

其它来源会混用 NAVD88 绝对值（例如 Bethesda 湖面 16.6 m、Belvedere 地板 39.6 m），
**不要直接拿来当场景高度**——要与上述本地基准对齐（客户端自己也用 `CP_DATUM` 而不是 NAVD88）。

---

## 2. 编译瓦片（`client/public/tiles/<tx>_<tz>.json|.bin`）

### 2.1 头部

```jsonc
{
  "res": 32,                      // 地形网格分辨率（格子数，顶点 = res+1）
  "origin": [ox, oz],             // 瓦片原点（client x, z）
  "names": ["Broadway", ...],     // 路名表（roads 里的 nameIdx 指向它）
  "nodes": [[x,z,y,...], ...],    // 路网节点表
  "sections": [
    {"name":"asphalt", "type":"f32", "offset":1234, "bytes":5678, "length":1419}
  ]
}
```

* `offset` 相对“头之后对齐到 4 字节”的位置；`bytes` 是该 section 的字节数。
* `type`：`f32`（float 汤）或 `u8`（记录数组）。
* **同一 section 名可能出现在多个瓦片里**，坐标是 tile-local；world = `origin + local`（z 取负）。

### 2.2 section 表（地面）

`asphalt` `sidewalk` `curb` `paintW` `paintY` `paintG` `gutter` `busred` `warn` `warnIron`
`grass` `grassU` `path` `plaza` `gravel` `brick` `apron` `rsteel` `rbal` `rtop` `rtopA` `rwall`

每个都是**无索引三角形汤**，顶点 `(x_local, y_absolute, z_local)` 三个 float。
插件按名字分配材质（颜色/程序纹理/粗糙度），见 `Ctl1Tile.cpp` 的 `GROUND_STYLES`。

> 地面三角面**很大**（草坪单面可达 30–60 m）。任何按顶点做的抬升/下沉都必须先细分（见移植文档 §5）。

### 2.3 地形

* `terrain`：`(res+1)²` 个 float，绝对高程，行优先（先 x 后 z）。
* 绘制时整体下移 0.12 m，并在有 section 的地方再压到 section 之下（`lowerTerrainUnderSections`）。

### 2.4 建筑：`bldg`（44 B/条）+ `bldgXZ`（float 足迹）

```
u32 start        // bldgXZ 起始（顶点下标）
u16 len          // 足迹顶点数
i16 landmarkId   // >0 = 用地标网格替换；<0 = 在地标上“加装饰”
f32 baseY, height
u8  floors, style, r, g, b, roofKind, flags, lit
f32 floorH, winW, storeH
u32 blind
u16 area         // 足迹面积 m²
u8  colorVar, frontIdx
```

* 足迹是 `bldgXZ[start .. start+len]` 的 `(x_local, z_local)` 对；插件转成 world 并保证 **CCW**（外法线 = `(dy,-dx)`）。
* `bholes`（12 B/条）：内院环，紧跟在父建筑足迹之后。
* **重要**：编译器会把小地块**合并**成一条大地块记录（Studio Museum 的 15×62 m 地块就是这样变成 42 m 高、
  1420 m² 的一条记录）。客户端注释里的旧测量（22.3 m/930 m²）可能是过期值——**以 `--dump-buildings` 实测为准**。

### 2.5 路网：`roads`（24 B/条）+ `roadVerts`（float x,z,y）

```
u32 start        // roadVerts 起始（点下标）
u16 len          // 点数
u8  rclass       // 0..3 车道；bit7 = noTraffic（步行街/园路）
i8  oneway
f32 width        // 全宽（含车道），米
u8  lanes, park, level, speed
u16 nameIdx      // 指向头部 names
u8  mouthA, mouthB   // ×0.25 的车道口宽度
u32 segId
```

插件解析为 `Ctl1RoadEdge`（`applications/valdrada/ctl1/Ctl1RoadGraph.h`），并额外给出：

| 字段 | 含义 |
|---|---|
| `park` | 路缘停车标志：0 禁停、1 单侧、2 双侧（客户端 `traffic._parkTile` 使用） |
| `pedestrian` | `rclass bit7`（本仓库新增）：步行街，**车辆层必须跳过**，家具/铺装层可以用 |
| `name` / `nodeA`/`nodeB` / `mouthA/B` | 建图与桥接用 |

> 客户端把 CSCL 在广场两侧断开的同名路口按端点对桥接，我们也照做（`valdrada_tsquare.cpp` 的 ribbon 合并）。

### 2.6 其它

`furniture` / `props`（长椅、消防栓、路灯等记录）、`water`、`bholes`、`bldgXZ`、
以及宏观瓦片（`isMacro`）的 `city` / `terrain` 简化版本。

---

## 3. 客户端区域数据模块（`client/src/city/*.js`）

这些文件是**附加物**的数据源，全部是“常量 + 数组”，没有运行时依赖（除了从共享的 `geo.js` 取坐标系）。

| 文件 | 关键导出 | 内容 |
|---|---|---|
| `tsqPlaza.js` | `PLAZA`（走廊线、CSCL 桥接）、`MQ32`、`TF31`、`TF32` | 时代广场：步行带、广告位、长椅/桌椅、售货亭 |
| `tsqKit.js` | 几何构建函数 | TKTS 台阶、长椅、桌椅、亭子 |
| `billboards.js` / `adArt.js` | `BRANDS`/`COPY`、16 格图集 | 广告牌：**位置由算法从高楼正面挑**，不靠坐标表 |
| `w125cData.js` | `APOLLO` `FACADE` `STREET` `VENDORS` `STUDIO` | 125 街中段：Apollo 剧院、街边摊、博物馆 |
| `w125cbData.js` | `PLAZA`（quads/planters/benches/bollards/monument）`VENDORS` | 州政府大楼广场 |
| `fk/specs/bid3.js` + `fk/custom/bid3.js` | `w125-144` 规格 + `SM` 常量 | Studio Museum 的实测体量（H/D/退台/深框） |
| `cpBethesda.js` / `cpBethesdaKit.js` | `C0` `TH` `PLAN` `cpbLevels()` | Bethesda 露台：帧、平面、标高、地面编辑 |
| `cpFloraData.js` / `cpDrivesData.js` | `CP_TREES_37`（1.7 万棵，分米）、车道折线 | 中央公园植被与车行道 |
| `cpRelief.js` | bil 起伏网格 | 公园地形 |
| `bryantParkData.js` | 419 棵树 + 草坪/广场/喷泉 | Bryant Park |
| `landmarks.json` + `landmarks_l6.bin` | 地标体量表 | 需要替换编译体量的地标 |

**数据形状的统一性**：这些文件都只提供

1. **一个局部坐标帧**（原点 `o` + 轴向 `u`/`n`，或 `C0` + 航向 `TH`）；
2. **沿帧的标量位置**（`t/b`、`a/b`、`u/out`）；
3. **尺寸/高度/材质**。

换城市时只要产出这三样，构建器不用改。

---

## 4. 换城市需要提供什么（最小清单）

| 需要 | 对应本仓库读的东西 | 备注 |
|---|---|---|
| 瓦片编译器 | §2 的 `sections` + `bldg` + `roads` + `terrain` | 名字与字段**必须一致**，否则插件要改 `GROUND_STYLES` / 记录解析 |
| 高程基准 | 每类地面一个绝对高度 | 没有统一 `CP_DATUM` 也行，但要有“人行道/车行道/草地”三档 |
| 坐标系 | 一个 `project(lon,lat)`（或直接用米制局部坐标） | 只要线性、可逆 |
| 区域数据 | §3 的帧 + 标量 | 可以是 JSON，不必是 JS |
| 地标/广告位 | 建筑记录（`bldg`）即可，广告牌按正面算法挑 | 见移植文档 §4.3 |

**不需要**：城市级的 GIS 数据库、路网拓扑外的东西、任何在线服务。全部是离线静态数据。

---

## 5. 许可与来源

* 客户端：`mkturkcan/valdrada`（开源项目）与其 HuggingFace 数据包（tiles/models/textures）。
* 区域测量多来自 **OpenStreetMap**（ODbL 1.0）与 NYC 公开影像/3D；
  移植时代码注释中保留来源（如 `docs/notes/area-w125c.md` 的引用）。
* 广告牌/店面文字一律为**虚构品牌**，不出现真实商标。
