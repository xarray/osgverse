# PagedLOD 切块工具（paging_lod_test）使用说明

`osgVerse_Test_Paging_Lod`（源码 `tests/paging_lod_example.cpp`）把切块、LOD 生成、
校验、数据库导入和查看合并到一个可执行文件里。本文按“日常用法 → 数据库 →
MongoDB 插件实现细节 → 排错”的顺序说明。

切分策略、LOD 简化参数、3D Tiles 导出等设计层面的经验，见同目录的
[tiling-and-lod.md](tiling-and-lod.md)。

---

## 1. 命令总览

```text
osgVerse_Test_Paging_Lod <command> [args]

  create         从任意网格场景生成切块 + LOD 金字塔
  gaussian       从 3DGS 模型生成切块金字塔
  vector         从矢量要素生成切块
  save3dtiles    把已有 PagedLOD 金字塔导出为 3D Tiles
  verify         校验 PagedLOD 引用、切面边界顶点
  verify-gaussian 校验 3DGS 金字塔
  verify-3dtiles 校验 b3dm / batch table
  b3dm-info      查看 b3dm 头部与 batch 条目
  adj / top      对已有金字塔补邻接 LOD / 地面层 LOD
  opt            批量重存（Draco 几何 + KTX 纹理），可写入数据库
  opt-single     单文件重存
  archive        把模型打包为 osgDB::Archive
  import         把已有切块目录整体导入数据库（不重新切分）
  view           查看 osgb / 3DGS 文件（无命令时的默认行为）
```

示例：

```bash
# 生成切块 + LOD，完成后直接打开查看
./osgVerse_Test_Paging_Lod create model.ifc ./tiles \
    --tri-per-tile 12000 --max-level 8 --lod-levels 4 --lod-ratio 0.5 \
    --pixel 512 --top-grid auto --no-view

# 只校验
./osgVerse_Test_Paging_Lod verify ./tiles

# 查看
./osgVerse_Test_Paging_Lod view ./tiles/Tile_root.osgb
```

---

## 2. create：常用参数

### 2.1 切分与 LOD

| 参数 | 默认 | 说明 |
|---|---|---|
| `--tri-per-tile N` | 10000 | 单个叶子瓦片的三角形预算 |
| `--min-tris N` | 500 | 低于该值的桶不再继续切分 |
| `--max-level N` | 8 | 最大切分层级 |
| `--lod-levels N` | 4 | 每个叶子的 LOD 级数（含最细级） |
| `--min-lod-tris N` | 64 | LOD 简化的最小三角形数 |
| `--lod-ratio R` | 0.5 | 每级简化比例 |
| `--lod-max-error E` | 1.0 | 简化最大误差（米） |
| `--lod-keep-all` | off | 不丢小对象（连续网格/建筑外壳保持边界） |
| `--pixel P` | 512 | `PIXEL_SIZE_ON_SCREEN` 切换阈值 |
| `--no-weld` | off | 关闭顶点焊接 |
| `--draco` | off | 几何写为 Draco 压缩 |
| `--octree` | off | 八叉树切分（默认四叉树） |

### 2.2 对象 / BIM

| 参数 | 说明 |
|---|---|
| `--object-properties` | 把元素身份、MetadataJSON 下推到每个 Drawable |
| `--object-snap-tris N` | 三角形数 ≤ N 的对象整体归属一个瓦片，不切碎 |
| `--object-snap-size S` | 尺寸 ≤ S 米的对象整体归属一个瓦片 |
| `--no-auto-snap` | 关闭自动吸附 |
| `--bim-metadata` | 让 BIM 读取器输出 MetadataJSON |
| `--max-roots N` | 只生成前 N 个顶层金字塔（增量生成） |
| `--parent-tris N` | 内部节点远视 proxy 的三角形预算，0 表示保留整棵子树 |

### 2.3 纹理

| 参数 | 说明 |
|---|---|
| `--textures-external` | 纹理只在 `<out>/textures` 存一份，瓦片用相对路径引用 |
| `--keep-ktx-payload` | 保留原始 KTX2/BasisU 载荷，不回编码为 DXT |
| `--no-tile-subdirs` | 回到扁平布局（默认每个顶层瓦片一个子目录） |

默认布局：

```text
<out>/
  Tile_root.osgb                 # 常驻粗粒度基底 + 所有顶层 PagedLOD 的入口
  textures/                      # --textures-external 时的共享纹理
  Tile_+000_+000/
    Tile_+000_+000.osgb          # 本金字塔根
    Tile_+000_+000_L1_....osgb   # 子块
    ..._LOD0.osgb / _LOD1.osgb   # 叶子 LOD 链
```

### 2.4 常驻基底与占地优先

| 参数 | 默认 | 说明 |
|---|---|---|
| `--base-budget N` | 150000 | 全局常驻基底（`Tile_root.osgb` 内联）的三角形预算 |
| `--no-base-layer` | off | 不生成常驻基底 |
| `--footprint-boost B` | 1.0 | 按对象实际占地提高 PagedLOD 加载优先级；0 关闭 |

`footprint` 取对象包围盒最大面的面积：地形、建筑外壳占地大、面数不一定多，
因此会比室内杂物更早加载。

### 2.5 顶层网格（倾斜摄影）

| 参数 | 说明 |
|---|---|
| `--top-grid single` | 不切顶层网格（默认） |
| `--top-grid auto` | 按 `--top-per-root N` 自动分 N×M 根 |
| `--top-grid manual X Y` | 手工指定 X×Y 根 |
| `--top-grid geo` + `--geo-cell LON LAT` | 按经纬度网格对齐 |
| `--top-per-root N` | auto 模式每个根包含的顶层项数 |

### 2.6 3D Tiles

| 参数 | 说明 |
|---|---|
| `--3dtiles <dir>` | 生成 tileset.json 并转换为 b3dm |
| `--3dtiles-osgb` | tileset 直接引用 osgb，不做 b3dm 转换 |
| `--origin LON LAT H` | 增加 ENU→ECEF 变换 |
| `--batch-table` | 写 b3dm batch table（`user_data` 每 Drawable 一条） |
| `--batch-table-name KEY` | 自定义 batch table 数组名 |
| `--geometric-error-scale S` | 调整 geometricError |
| `--merge-batches --generate-normals` | b3dm 合并批次 / 补法线 |

### 2.7 实战参数对照：广交会场地（15M 三角形 / 53 个 osgb）

一个"大场地 + 多单体 + 每单体按楼层导出"的实测案例，用于说明默认参数在什么规模下需要
调整、每项改动依据什么数据。源数据 `DataSet\广交会模型\*.osgb`：53 个文件 690 MB，
合计 **15,036,852 三角形 / 6,786 个对象**，范围 3.1 km × 2.1 km × 74 m，几何已是 Draco、
纹理已是 DXT(KTX)。成品 `DataSet\GJH_Tiles`：1.2 GB、2,422 个瓦片（728 个叶子）、
14 个非空顶层网格、926 张共享纹理（452 MB）。

```bash
osgVerse_Test_Paging_Lod create <53 个 osgb> D:/Projects/osgVerse/DataSet/GJH_Tiles \
  --top-grid manual --top-grid-manual 4 4 \
  --tri-per-tile 40000 --min-tris 2000 --max-level 8 \
  --lod-levels 3 --lod-ratio 0.5 --lod-max-error 1.0 --min-lod-tris 64 --lod-keep-all \
  --pixel 512 --parent-tris 15000 --base-budget 200000 --footprint-boost 1.0 \
  --draco --textures-external --no-view
```

| 参数 | 默认 | 本次 | 依据（实测） |
|---|---|---|---|
| `--top-grid` | `single`（单根） | `manual 4 4` | 3.1 km × 2.1 km 的场地单根金字塔深度过大、无法按区域调度；4×4 后每格约 780 × 525 m，顶层按质心归属不切三角形（顶层天然无缝），并可用 `--max-roots` 做分区增量生成。另用 6 个源文件做过 `8 8` 对照（45 个格）：全景 20~28 fps，4×4 同子集 27~41 fps，中景两者都在 17~28 fps —— 8×8 没有收益却多出 3 倍根节点与绘制调用，故取 4×4。 |
| `--tri-per-tile` | 10000 | 40000 | 15M 三角形按 1 万切会产生 ~1500 个叶子、文件数翻数倍；4 万时 728 个叶子、2,422 个文件、最大单瓦片 845 KB（利于流式请求与显存）。注意膨胀保护会在"切分后三角形 > 父层 1.5×"时停止细分，因此实际叶子是 1 万~8.7 万（日志会打印 `Split plane duplicates too much geometry`）。 |
| `--min-tris` | 500 | 2000 | 每格约 100 万三角形，500 会切出大量几百面的碎片瓦片，请求数换来的是空转。 |
| `--lod-levels` | 4 | 3 | 该数据每个对象在瓦片里都是独立 Drawable 且锁边界，meshopt 简化几乎无效：同一叶子实测 `_LOD0` 27,201 / `_LOD1` 26,691 / `_LOD2`（根文件内联）26,565 三角形。多一级只是多一份文件，故取 3 只为 LOD 切换平滑；若更在意体积，这一数据用 1 级即可。 |
| `--lod-keep-all` | off（丢小件） | on | 默认的"粗级丢最小构件"会丢掉跨瓦片切面上的小件：单个 22,868 三角形楼层文件 `verify` 报 lost=155/768、FAILED；打开后同文件 0/768 PASSED。全量数据 lost=6,869/6,088,131（0.11%，只在粗 LOD）。连续建筑网格必须开。 |
| `--textures-external` | off（内嵌） | on | 同一楼层：内嵌模式 `Tile_root.osgb` 7.78 MB + 瓦片 7.79 MB（22,868 三角形）；外置+按内容去重后 13 个文件合计 6.5 MB。源数据每个文件都内嵌一份同名材质图，去重把 6,831 张 / 2,015 MB 压到 926 张 / 452 MB。 |
| `--draco` | off | on | 同样 6 个源文件：Draco 250 MB vs 未压缩 564 MB（2.25×）。瓦片内仍是"每个源 Geometry 一个 Drawable"，Draco 只压几何不影响对象分离。 |
| `--parent-tris` | 10000 | 15000 | 内部节点只保留远视代理。实测每格根瓦片的代理为 6.7k~24k 三角形 / 4~25 个 Drawable，整个场地全景只需要约 21 万三角形即可显示地形与建筑外轮廓；1.5 万能在预算内保住展厅外壳。 |
| `--base-budget` | 150000 | 200000 | `Tile_root.osgb` 内联的常驻基底，决定"第一帧能看到多少全貌"。20 万时首帧已能看到道路、地块与建筑轮廓。 |
| `--pixel` | 512 | 512（不变） | 512 是"瓦片包围球半径在屏幕上达到 512 px"才细化，配合 3 级 LOD 链在近景（100~300 m）足够；调大只会让近景更糊。 |
| `--lod-ratio` / `--lod-max-error` / `--min-lod-tris` | 0.5 / 1.0 / 64 | 不变 | 该数据简化收益本来就低（见 `--lod-levels`），调参无意义。 |
| `--footprint-boost` | 1.0 | 1.0（不变） | 占地大的展厅/屋面优先请求，正是"重要建筑先出来"需要的默认行为。 |
| `--object-properties` / `--object-snap-tris` | off / 0 | 不变 | 数据没有 BIM 属性；6,786 个对象少于自动吸附的 1 万阈值，`autoSnapObjects` 不会生效，切面仍是真实切割（边界顶点共享，`verify` 无需 `--no-border-check`）。 |

`--min-lod-tris 64`、`--weld`（默认开）、`--tile-subdirs`（默认开）、`--add-base-layer`
（默认开）均保持默认。

#### 与参数无关、但影响"能否跑满 60 fps"的两点

1. **Read 端 bug（已修）**：块压缩 KTX1 的 `glFormat/glType` 按规范写 0，旧代码把它们直接传给
   `setImage()`，瓦片读回来 `pixelFormat=0`、纹理全部失效（模型变黑）。切"已带 DXT 纹理"的
   osgb 时务必确认 `LoadTextureKTX` 已按 `internalFormat` 回填 `pixelFormat`。
2. **阴影 pass 与 PagedLOD 的相互作用**：阴影用正交相机裁剪，而
   `PIXEL_SIZE_ON_SCREEN` 依赖 `CullingSet::computePixelSizeVector()`，正交投影下该向量退化为
   `(0,0,0,1)` → `required_range` 变成"包围球半径（世界单位）"。于是半径 > `--pixel` 的瓦片
   （本数据顶层网格 600~900 m）会被阴影相机逐层请进来，全景时整个数据库都被加载并各画 3 遍。
   实测（RTX 4080 Laptop，1280×720）：同一个数据集全景 15~18 fps，加 `--lod-scale 2` 到 60 fps、
   `--no-shadows` 到 145~190 fps、`--photogrammetry` 到 238~240 fps；中景 17~28 → 92~157 fps；
   街区 90~115 → 96~131 fps。**结论：瓦片划分本身不是瓶颈，全景帧率由阴影级联决定**，
   大模型建议直接用 `--photogrammetry`（见 4.4）。

---

## 3. 校验

```bash
# 报告不可读的 PagedLOD 引用、相邻叶子共享切面顶点、LOD 是否保留边界顶点
./osgVerse_Test_Paging_Lod verify ./tiles

# 跳过边界检查（对象吸附可能造成跨瓦片顶点重合的假阳性）
./osgVerse_Test_Paging_Lod verify ./tiles --no-border-check

# 校验 tileset 的 b3dm / batch table
./osgVerse_Test_Paging_Lod verify-3dtiles ./tiles/tileset.json
./osgVerse_Test_Paging_Lod b3dm-info tile.b3dm --read
```

---

## 4. 数据库存储

### 4.1 import：整体导入已有切块目录

`import` 不重新切分、不重新优化，只把目录树按相对路径写入数据库：

```bash
osgVerse_Test_Paging_Lod import <src_dir> <db_base> \
    [--external-textures] [--plugin-option key=value]
```

| 模式 | 行为 |
|---|---|
| 默认 | 每个 osgb/osgt/osg 重新序列化，纹理以 `WriteImageHint=IncludeFile` **内嵌**；`textures/` 目录不需要导入 |
| `--external-textures` | 瓦片保留原始 `../textures/...` 相对引用；纹理文件按原始字节写入同一个数据库（KTX 走 pass-through，不重新编码） |
| `--transcode-textures` | 导入时把 KTX2(BasisU) 解码为 DXT/KTX1 再写入；加载不再做 CPU 转码，代价是纹理体积变大（v4 子集实测约 1.8×，冷读 575ms→194ms） |
| `--plugin-option k=v` | 透传给读写插件，可重复。例如 ODBC 的 `Connector=sqlite` |

导入时会清除 PagedLOD 中记录的源目录 `DatabasePath`，读取时由数据库 URL
重新填充，因此导入后不再依赖源目录。

示例：

```bash
# MongoDB GridFS（推荐 --external-textures，保持原始纹理大小）
./osgVerse_Test_Paging_Lod import ./tiles \
    mongodb://127.0.0.1:27017/osgverse/ --external-textures

# LevelDB（相对当前工作目录）
cd /data && /path/to/osgVerse_Test_Paging_Lod import /data/tiles leveldb://osgverse.db/

# SQLite（ODBC 插件的 sqlite 后端）
./osgVerse_Test_Paging_Lod import ./tiles odbc://tiles.sqlite/ \
    --plugin-option Connector=sqlite

# 也可以写到普通目录，用于验证导入逻辑
./osgVerse_Test_Paging_Lod import ./tiles ./tiles-copy/
```

导入后的数据库根文件就是 `Tile_root.osgb`。

### 4.2 opt：边优化边写入数据库

`opt` 会读取 `<src_prefix>/<dir>/<file>`，应用几何压缩与纹理优化，再写到
`<db_base>/<dir>/<file>`，最后生成一个根文件：

```bash
./osgVerse_Test_Paging_Lod opt ./tiles/ mongodb://127.0.0.1:27017/osgverse/ \
    ./db_root.osgb
```

注意：默认会**内嵌**纹理（`WriteImageHint=IncludeFile`），适合小规模数据；
大规模倾斜摄影建议用 `import --external-textures`，避免同一贴图被多个 LOD
重复内嵌。

### 4.3 从数据库读取

```bash
# MongoDB GridFS
./osgVerse_Viewer mongodb://127.0.0.1:27017/osgverse/Tile_root.osgb.verse_mongodb

# 也可以用 osgVerse 的 .verse 伪扩展（会自动预加载数据库插件）
./osgVerse_Viewer mongodb://127.0.0.1:27017/osgverse/Tile_root.osgb.verse

# LevelDB / SQLite(ODBC)
./osgVerse_Viewer leveldb://osgverse.db/Tile_root.osgb.verse_leveldb
./osgVerse_Viewer "odbc://tiles.sqlite/Tile_root.osgb.verse_odbc" \
    -O "Connector=sqlite"
```

`PagedLOD` 子节点的相对文件名、格内贴图 `../textures/...` 都由数据库插件结合
当前文件 URL 解析，不需要设置工作目录。

### 4.4 读取性能调优（倾斜摄影）

以 v4 数据（3655 个瓦片、4.06 GB）实测：GridFS 下载一个 10.5 MB 瓦片约 **27 ms**，
但单瓦片 osgb 解析 + 几十~两百张 KTX2(BasisU) 转码要 **0.5–1.9 s**；
OSG 默认只有 2 个数据库线程，视角变化时排队会让末尾瓦片出现 5 位数 ms。

| 参数 | 默认 | 说明 |
|---|---|---|
| `--pager-threads N` | 4 | 数据库读取线程数（另加 1 个 HTTP 线程），也可用 `VERSE_PAGER_THREADS` |
| `--lod-scale S` | 1.0 | 放大 LOD 切换阈值，减少远处高精瓦片的请求 |
| `--pager-max-lod N` | 3000 | 常驻 PagedLOD 上限；降低可减小显存与绘制压力 |
| `--no-shadows` | 关 | 倾斜摄影通常不需要实时阴影，可显著降低绘制开销 |
| `--no-tangent` | 关 | 无 normal map 的数据可关闭切线生成 |
| `--paging-stats` | 关 | 打印每个文件的下载/解码耗时（也可用 `VERSE_PAGING_STATS=1`） |
| `--shared-textures` | 关 | 启用 SharedStateManager 共享 GL 纹理；会保留 CPU 图像（内存换显存） |
| `--photogrammetry` | 关 | 倾斜摄影预设：8 个读取线程、共享纹理、`--lod-scale 2.5`、关闭阴影 |

```bash
# 倾斜摄影推荐组合（等价于 --pager-threads 8 --shared-textures --lod-scale 2.5 --no-shadows）
./osgVerse_Viewer mongodb://127.0.0.1:27017/osgverse/Tile_root.osgb.verse \
    --photogrammetry --paging-stats
```

纹理仍会按瓦片重复解码，跨瓦片缓存/共享与重新切块见 `TODO_cn.md` 中的
P1.2 / P2.3 项。

大模型实测（15M 三角形、4×4 顶层网格，切分参数见 2.7）：`--photogrammetry` 下全景
238~240 fps、中景 92~157 fps、街区 96~131 fps；同一数据集用默认管线（3 级阴影）全景只有
15~18 fps、中景 17~28 fps，`--no-shadows` 回到 145~190 fps。全景的瓶颈是阴影级联
（正交相机把 `PIXEL_SIZE_ON_SCREEN` 退化成"包围球半径"，详见 2.7），不是瓦片划分；
所以大场地/倾斜摄影直接用 `--photogrammetry`，需要实时阴影时按街区尺度观看。

---

## 5. MongoDB 插件（osgdb_verse_mongodb）

### 5.1 存储模型

- 每个文件是一个 **GridFS 文件**，按 255 KB 分块存入 `<db>.fs.chunks`；
  元数据在 `<db>.fs.files`。这样绕开 BSON 16 MB 文档限制。
- 写入前先按 `filename` 删除同名的旧文件，实现“覆盖写”。
- 索引（首次使用自动创建）：
  - `{filename: 1}`，名称 `verse_filename`：按文件名 O(log n) 查找。
  - `{metadata.center: "2d"}`，名称 `verse_spatial`：瓦片中心点的 2D 空间索引。
    瓦片中心是**局部米坐标**而不是经纬度，因此索引的 `min/max` 被放宽到
    `±1e9`；外部工具可以用它做矩形/邻近查询。
- 文件 `metadata` 还保存 `contentType`、`key`、`bounds`
  （`[minX,minY,minZ,maxX,maxY,maxZ]`），便于外部系统直接检索。

```javascript
// 在 mongosh 中检查
use osgverse
db.fs.files.countDocuments()
db.fs.files.getIndexes()
db.fs.files.find({filename: /Tile_root/})
db.fs.files.find({"metadata.center": {$near: [0, 0], $maxDistance: 500}})
```

### 5.2 URL 形式

```text
mongodb://host[:port]/<database>/<key>
mongodb://database/<key>            # 短形式：本机 127.0.0.1:27017
```

- `mongodb://127.0.0.1:27017/osgverse/Tile_root.osgb`
- `mongodb://osgverse/Tile_root.osgb`（等价于 127.0.0.1:27017）
- `mongodb://user:pass@host:27017/osgverse/...`（认证交给 C 驱动）
- Archive 形式：`mongodb://127.0.0.1:27017/osgverse/`

OSG 自带的 `getServerAddress()` 以第一个 `/` 分割，无法表达 `host/database`，
因此插件内部自行解析 URL，并对 `./`、`../` 做归一化（贴图相对引用）。

### 5.3 插件选项

通过 `-O "Key=Value"` 或 `osgDB::Options::setPluginStringData` 传入：

| 选项 | 默认 | 说明 |
|---|---|---|
| `Database=<name>` | osgverse | URL 未携带数据库名时使用 |
| `Bucket=<name>` | fs | GridFS bucket 名 |
| `ChunkSize=<n>` | 261120 | GridFS 分块大小（字节） |
| `Uri=<uri>` | 127.0.0.1:27017 | 短形式 URL 使用的服务器 URI |
| `SpatialIndex=0` | 1 | 不创建 2D 空间索引 |
| `SpatialMetadata=0` | 1 | 写文件时不计算/保存 bbox 元数据 |
| `PagingStats=1` | 0 | 打印每个文件的 download/decode 耗时；也可用 `VERSE_PAGING_STATS=1` |
| `ImageCache=0` | 1 | 关闭跨瓦片已解码图像缓存；也可用 `VERSE_IMAGE_CACHE=0` |

### 5.4 构建依赖

插件依赖 MongoDB C 驱动（`libmongoc` + `libbson`）：

```bash
# Debian/Ubuntu
sudo apt install libmongoc-dev libbson-dev

# 配置时直接查找头文件与库（兼容 include/mongoc-2.x、include/libmongoc-1.0 等
# 版本化目录、Windows vcpkg 与 THIRDPARTY_ROOT）；也可手工指定：
#   -DMONGOC_INCLUDE_DIR=... -DMONGOC_LIBRARY=... -DBSON_INCLUDE_DIR=... -DBSON_LIBRARY=...
./Setup.sh DEFAULT
cmake --build build/verse_def --target osgdb_verse_mongodb -j8
```

找不到驱动时 CMake 会打印一行提示并跳过该插件，不影响其他插件构建。
构建后需要把 `osgdb_verse_mongodb.so` 安装到插件目录（`make install` 或拷贝到
`osgPlugins-*`），`osgdb_verse` 与 `globalInitialize()` 会自动预加载它。
运行时需保证 `libmongoc2` / `libbson2`（以及间接依赖 `libmongocrypt`、
`libutf8proc`）在系统库路径中。

### 5.5 与 LevelDB / ODBC 的差异

| 能力 | MongoDB | LevelDB | ODBC/SQLite |
|---|---|---|---|
| 大文件 | GridFS 分块 | 单 value | BLOB |
| 空间索引 | `metadata.center` 2D 索引 | 无 | 无 |
| 多进程/远程 | 支持 | 本地单进程 | 取决于后端 |
| 覆盖写 | 先删同名再写 | `Put` 覆盖 | `REPLACE/ON CONFLICT` |

三种插件的读取方式一致：`<scheme>://<db>/<relative path>`，配合
`.verse_<scheme>` 伪扩展或 `.verse` 自动预加载。

---

## 6. 常见问题

1. **`Could not find plugin to read ...`**
   数据库插件未加载或未安装。用 `.verse_mongodb` / `.verse_leveldb` /
   `.verse_odbc` 伪扩展，或确认插件 `.so` 在 `osgPlugins-*` 目录中。

2. **`libmongoc2.so.2: cannot open shared object file`**
   运行时找不到驱动库，检查 `LD_LIBRARY_PATH` 或安装 `libmongoc2-2`。

3. **导入后纹理缺失**
   - 默认模式会把纹理内嵌，源目录中的 `textures/` 不需要导入；
   - `--external-textures` 必须把 `textures/` 一起导入（`import` 会遍历整个
     目录树，请确保它不是符号链接目录）。
   - osgVerse 的 KTX 引用带 `.verse_ktx` 伪后缀（真实文件是 `.ktx`），
     导入/读取都要保留这个后缀。

4. **`point not in interval of [-180, 180]`**
   MongoDB 的 `2d` 索引默认只接受经纬度。插件已把索引范围改为
   `min=-1e9 / max=1e9`；如果数据库里已经存在旧的默认索引，先删除：
   `db.fs.files.dropIndex("metadata.center_2d")` 再重新导入。

5. **`verify` 报 lost 顶点**
   先加 `--no-border-check` 判断是否对象吸附造成的假阳性；真实裂缝通常来自
   顶层网格共享顶点或叶子包围盒面顶点未锁定，见 `tiling-and-lod.md`。
