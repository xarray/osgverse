# osgVerseProcedural 开发计划（TODO）

> 状态：规划稿 / 待评审  
> 目标库名：`osgVerseProcedural`（CMake target：`osgVerseProcedural`）  
> 依赖定位：`osgVerseDependency` + `osgVerseModeling`，可选依赖 `osgVersePipeline`
> 产出内容需同时适配：
> 1. **PBR + Deferred 管线**（`osgVerse::Pipeline` 标准 deferred/GBuffer 路径）；
> 2. **默认/前向管线**（不启用 deferred Pipeline 的普通 OSG 前向渲染，或 Pipeline 的 forward pass）。

---

## 0. 目标、边界与参考仓库

### 0.1 目标

建立一套独立、可离线/可实时流送的**程序化世界生成库**，负责把地理/矢量/规则/种子数据转换为：

- 地形、地表材质、地表覆盖；
- 建筑（含外立面、屋顶、LOD，可选室内）；
- 道路、铁路、桥梁、隧道、机场、电力线、风机等基础设施；
- 植被、草地、岩石、地标、城市家具；
- 可选：车辆/列车/船舶/航空生活等实例化内容；
- 可选：云、降水、海洋、粒子、程序化纹理；
- 可选：3DWorld 风格的体素/星球/宇宙程序化生成；
- 输出：`osg::Node`、可缓存瓦片、可导出的 glTF/OSGB（由上层工具完成）、碰撞/高度/地表查询数据、统计与元数据。

### 0.2 边界

库**不负责**：

- 完整游戏玩法/飞行模型/AI/网络同步；
- 专用渲染器（阴影、光追、GI、云渲染的 RTT 管线仍在 `osgVersePipeline`）；
- 具体编辑器 UI（预览器可使用 `osgVerseUI` 的 ImGui）；
- 强制绑定某一种外部数据源。数据源应通过接口注入，离线 bundle、在线 OSM/DEM/影像、3D Tiles 都只是 adapter。

### 0.3 参考仓库与使用边界

| 仓库/资源 | 许可 | 可参考内容 | 使用约束 |
|---|---|---|---|
| [FableFlight](file:///home/wangrui/Public/Misc/Games/FableFlight) | MIT | 真实数据驱动的程序化世界生成：地形瓦片/材质、OSM 建筑与道路、机场、植被/草地、电力线/风机/灯塔、交通、天气/海洋参考实现 | 可参考算法、规则、命名与数据结构；移植代码时保留 MIT 署名 |
| [3DWorld](file:///home/wangrui/Public/Misc/Games/3DWorld) | GPL-3.0 | 地形高度图/侵蚀、城市与室内建筑生成、树木/草/岩石、体素/Marching Cubes、程序化纹理/材质、行星/宇宙生成思想 | **只做概念/算法/名词参考，禁止复制代码**；保持 clean-room 实现 |
| [osgVerse](file:///home/wangrui/Public/osgverse) | MIT | 渲染管线、ShaderLibrary、PBR/Deferred、地球/气象/瓦片/模型工具、3D Tiles/MVT/OSM/GeoRaster 插件 | 直接复用现有库与约定 |
| OSM / OpenFreeMap | ODbL | 建筑 footprint、道路/铁路、水系、landuse、POI | 分发时保留 ODbL 署名与声明 |
| OurAirports | Public Domain | 机场/跑道数据库 | 可直接使用 |
| Natural Earth | Public Domain | 海岸线、河流、湖泊、国界等底图矢量 | 可直接使用 |
| NASA Black Marble | Public Domain | 夜景灯光 | 可直接使用 |
| OpenTopography / SRTM / Copernicus DEM | 各自许可 | DEM 高程样本 | 按数据源许可使用 |
| CC0 纹理 / 程序化噪声 | CC0 / 自研 | 备用细节纹理 | 优先程序化，不强制捆绑大图 |

**注意**：FableFlight 中的车型/风机/电塔/灯塔/气泡等部分模型来自 Blender 导出，且其 assets 包含多种第三方许可；新库不要整体复制其 assets，只保留最小模板并逐项确认许可。3DWorld 的模型/纹理同样不可直接带入 MIT 库。

---

## 1. 模块布局与构建

建议新增顶层模块 `procedural/`（对齐 `pipeline/`、`modeling/` 的目录风格）：

```
procedural/
  ProceduralTypes.h              // Id、seed、LOD、质量、渲染路径、统计
  ProceduralContext.h            // 生成上下文/服务/预算/缓存/数据源
  ProceduralObject.h             // ★ 所有生成内容的基类
  ProceduralGenerator.h          // ★ 所有生成器的基类
  ProceduralRegistry.h           // 生成器注册表/工厂
  ProceduralWorld.h              // 世界/瓦片调度入口
  ProceduralTile.h               // 瓦片基类
  ProceduralMesh.h / .cpp        // CPU 网格构建器/顶点布局/合并/简化
  ProceduralMaterial.h / .cpp    // 材质描述、程序化纹理绑定、StateSet 生成
  ProceduralLOD.h / .cpp         // LOD/impostor 描述与构建
  ProceduralCollision.h / .cpp   // 碰撞/高度/地表查询数据
  ProceduralCache.h / .cpp       // 内容寻址缓存、烘焙/流式缓存
  ProceduralShaderFactory.h/.cpp // ShaderLibrary 拼接、forward/deferred 两套输出
  geo/                           // GeoReference、TileId、坐标系、TileTopGrid 适配
  terrain/                       // HeightField/TerrainTile/Erosion/Biome/Material
  urban/                         // City/Road/Building/Airport/Utility
  vegetation/                    // Tree/Undergrowth/Grass/Impostor
  nature/                        // Rock/Water/Coast/Snow/Scenery
  weather/                       // Cloud/Precip/Lightning/Contrails/Smoke
  voxel/                         // Voxel/SDF/Marching Cubes
  universe/                      // Galaxy/Star/Planet/Asteroid（3DWorld 方向）
  texture/                       // ProceduralTexture/Noise/Tileable/Atlas/Livery
  templates/                     // 外部模板资产接口/加载器/占位几何回退
```

CMake：

- 新增 `SET(LIB_NAME osgVerseProcedural)`；风格保持 `NEW_LIBRARY(${LIB_NAME} STATIC)`、`INSTALL(FILES ... DESTINATION ${INSTALL_INCDIR}/osgVerse/procedural ...)`。
- 核心库只依赖 `osgVerseDependency`、`osgVerseModeling`；`osgVersePipeline` 作为可选/条件依赖：
  - 若 `VERSE_PROCEDURAL_WITH_PIPELINE`（默认 ON 如果有 Pipeline）则链接 `osgVersePipeline`，启用 `ProceduralShaderFactory` 的 `ShaderLibrary` / `Pipeline` 适配和 deferred mask 支持；
  - 否则仅生成默认 OSG 前向材质和 `osg::Program` 回退（不丢失基本功能）。
- 避免循环依赖：不要反过来让 `osgVersePipeline` 依赖 `osgVerseProcedural`；`osgVerseReaderWriter` 如需调用本库，应只依赖公共头，或把纯地理工具下沉到 `procedural/geo` 由 ReaderWriter 引用。

---

## 2. 核心架构与开发模式

### 2.1 基本类关系

```
ProceduralWorld
  └── ProceduralTile（分页/瓦片，继承 ProceduralObject）
        ├── HeightFieldTerrainObject / TerrainTileObject
        ├── ProceduralBuilding / RoadSegmentObject / ...
        ├── Tree / Rock / Prop / InstanceGroup ...
        └── ProceduralMetadata + Collision + Stats

ProceduralGenerator（按类型注册）
  └── 读取 ProceduralContext + ProceduralFeatureSource
        └── 创建/填充 ProceduralObject（经 ProceduralOutput）
              └── ProceduralMeshBuilder / ProceduralMaterial / ProceduralLOD
                    └── ProceduralShaderFactory → osg::StateSet / osg::Node
```

### 2.2 所有生成内容的基类：`ProceduralObject`

`ProceduralObject` 是所有“生成出来的东西”（地形、建筑、道路、树、岩石、地标、瓦片、实例组等）的基类，继承 `osg::Referenced`，不强制继承 `osg::Node`，以便离线烘焙、序列化和非 OSG 导出（glTF/OSGB）复用。

```cpp
namespace osgVerse { namespace procedural {

class ProceduralObject : public osg::Referenced
{
public:
    virtual ~ProceduralObject() {}

    // ---- 身份与元数据 ----
    virtual const char* getTypeName() const = 0;              // 必须派生
    virtual ProceduralObjectId getId() const;                 // 稳定 id
    virtual uint64_t computeContentHash() const = 0;          // 必须派生：决定缓存键
    virtual osg::BoundingBoxd getBounds() const = 0;          // 必须派生

    // ---- 核心生成入口 ----
    // 默认实现：调用 buildLOD(0)/buildMaterial/buildCollision/buildMetadata 并组装 ProceduralOutput
    virtual void build(ProceduralContext& ctx, ProceduralOutput& out) = 0;

    // ---- 可选派生钩子 ----
    virtual void buildLOD(ProceduralContext& ctx, int lodLevel, ProceduralMesh& mesh) {}
    virtual void buildInstances(ProceduralContext& ctx, ProceduralInstanceList& insts) {}
    virtual void buildMaterial(ProceduralContext& ctx, ProceduralMaterial& mat) {}
    virtual void buildCollision(ProceduralContext& ctx, ProceduralCollision& col) {}
    virtual void buildMetadata(ProceduralContext& ctx, ProceduralMetadata& meta) {}
    virtual void buildDecals(ProceduralContext& ctx, ProceduralDecalList& decals) {}

    // ---- 渲染输出 ----
    virtual osg::ref_ptr<osg::Node> createNode(ProceduralContext& ctx); // 默认实现
    virtual void applyRenderPath(ProceduralContext& ctx, osg::StateSet& ss);

    // ---- 缓存/序列化 ----
    virtual bool serialize(ProceduralBuffer& out) const;
    virtual bool deserialize(ProceduralBuffer& in);
protected:
    ProceduralObjectId _id;
    osg::Matrixd _transform;
    ProceduralLODDesc _lod;
    ProceduralMetadata _meta;
};

}}
```

约定：

- **必须派生**：`getTypeName()`、`computeContentHash()`、`getBounds()`、`build()`；
- **按需派生**：`buildLOD`（有 LOD 的内容）、`buildInstances`（草/树/车/路灯等大量实例）、`buildMaterial`、`buildCollision`、`buildMetadata`、`buildDecals`、`serialize/deserialize`；
- `createNode()` 默认由 `ProceduralMeshBuilder` + `ProceduralMaterial` + `ProceduralShaderFactory` 完成，避免每个生成器重复写 OSG 组装代码；特殊内容可覆盖；
- 任何生成器输出都必须可被打包成 `ProceduralObject` 列表，便于离线烘焙/缓存/流式替换。

### 2.3 所有生成器的基类：`ProceduralGenerator`

```cpp
class ProceduralGenerator : public osg::Referenced
{
public:
    virtual ~ProceduralGenerator() {}

    virtual const char* getTypeName() const = 0;              // 必须派生
    virtual bool validate(const ProceduralContext& ctx) const = 0; // 必须派生
    virtual void generate(ProceduralContext& ctx, ProceduralOutput& out) = 0; // 必须派生

    // 可选钩子
    virtual std::vector<std::string> getRequiredFeatureTypes() const { return {}; }
    virtual std::vector<std::string> getRequiredAssets() const { return {}; }
    virtual std::vector<std::string> getShaderModules() const { return {}; }
    virtual float estimateCost(const ProceduralContext& ctx) const { return 1.0f; }
    virtual int getPriority() const { return 0; }              // 调度优先级
    virtual void validateInput(ProceduralContext& ctx, ProceduralInput& in) {}
};
```

注册方式（配置驱动）：

```cpp
// 在模块初始化或注册表初始化时注册
ProceduralRegistry::instance().registerGenerator<TreeGenerator>("tree");
ProceduralRegistry::instance().registerGenerator<BuildingGenerator>("building");
```

通过 `ProceduralWorld` / `ProceduralTile` 的配置文件（JSON）按名称实例化：

```json
{
  "tile": { "size": 1024, "maxLod": 4 },
  "generators": [
    { "type": "terrain", "mods": ["dem", "imagery", "landcover"] },
    { "type": "building", "styleSet": "earth_default", "lod": 4 },
    { "type": "road", "styleSet": "earth_default" },
    { "type": "tree", "density": 0.7, "impostor": true }
  ]
}
```

### 2.4 开发模式 `GenerationMode`

| 模式 | 用途 | 行为 |
|---|---|---|
| `BAKE` | 离线烘焙/缓存/发布 | 最高采样质量，允许长时间/AO/光照/Impostor 烘焙；输出 `.osgb`/`.glb` + 元数据；可单线程或离线任务 |
| `RUNTIME` | 运行时流送 | 围绕相机按瓦片/四叉树调度；严格三角面/显存预算；异步工作线程；Coarse-first，近景细化；可取消 |
| `PREVIEW` | 开发/调试 | 单瓦片/单 seed/参数调节；输出统计、包围盒、LOD 切换、材质/Shader 调试；支持 ImGui 面板 |
| `EDITOR` | 交互编辑 | 局部重建、替换对象、保存覆盖参数/手工修改；缓存失效与增量更新 |

### 2.5 渲染路径 `RenderPath`

| 路径 | 说明 |
|---|---|
| `FORWARD_OSG` | 不启用 `osgVerse::Pipeline` 的普通 OSG 前向渲染；使用库内生成的最简前向 shader 或 `osg::Material` 回退 |
| `FORWARD_PBR` | 使用 `Pipeline` 的 forward 路径（可用 `Pipeline::createForwardStateSet`），支持 IBL/灯光/阴影但走前向 |
| `DEFERRED_PBR` | 标准 PBR + Deferred 管线：对象进入 `DEFERRED_SCENE_MASK`，材质遵循 `std_gbuffer` 的 MRT 约定，由 deferred lighting 统一着色 |

`ProceduralContext` 持有当前 `RenderPath`、GL/GLSL 版本、是否已有 `Pipeline`、是否允许 GPU instancing / meshlet，供生成器和材质工厂分支。

### 2.6 `ProceduralContext`（关键服务）

```cpp
class ProceduralContext : public osg::Referenced
{
public:
    ProceduralSeed _seed;                 // 全局 seed + derive(salt)
    ProceduralTileId _tileId;
    GeoReference _geoRef;
    GenerationMode _mode;
    RenderPath _renderPath;
    int _lodLevel; QualityLevel _quality;
    double _budgetTriangles, _budgetBytes;
    bool _allowAsync, _cancelled;

    ProceduralFeatureSource* getFeatureSource(const std::string& type); // DEM/OSM/3D Tiles...
    ProceduralAssetLibrary* getAssets();   // 模板/字体/纹理/占位几何
    ProceduralTerrainQuery* getTerrain();  // 高度/法线/地表材质查询
    ProceduralRandom getRandom(const std::string& stream); // 按 stream 确定性随机
    ProceduralCache* getCache();
    void addStat(const std::string& key, double value);
    bool isCancelled() const; void cancel();
};
```

**必须遵守的确定性规则**：

- 禁止使用全局 `rand()`/`std::random_device`/时间种子；
- 任何随机都通过 `ctx.getRandom(streamName)`，stream 名由“对象路径+类型+稳定索引”派生；
- 同一坐标、seed、输入数据、质量级别必须生成完全一致的结果（用于缓存、多人一致性与回归测试）。

---

## 3. 需要实现的程序化内容与类名

> 下表同时覆盖 FableFlight 的真实数据驱动方向与 3DWorld 的合成/体素/宇宙方向。  
> 优先级：P0=基础先做，P1=核心世界内容，P2=扩展/动态/宇宙。

### 3.1 基础/地理/瓦片

| 内容名词 | 类名 | 优先级 | 说明 |
|---|---|---|---|
| 程序化世界入口 | `ProceduralWorld` | P0 | 世界配置、seed、数据源、调度器 |
| 瓦片/分页单元 | `ProceduralTile` | P0 | 继承 `ProceduralObject`；包含地形+对象+元数据 |
| 瓦片 ID/四叉树索引 | `ProceduralTileId`, `ProceduralTileGrid` | P0 | 与 `TileTopGrid` 兼容；z/x/y 或经纬度格 |
| 地理参考/坐标变换 | `ProceduralGeoReference` | P0 | 复用 `modeling/GeoReference.h`、`Math.h::Coordinate` |
| 数据源接口 | `ProceduralFeatureSource` | P0 | DEM/影像/OSM MVT/3D Tiles/离线 bundle 适配 |
| 高程/影像源适配 | `DemRasterSource`, `ImageryRasterSource` | P0 | 读取 GeoTIFF/HGT/Terrarium/PNG 等 |
| 矢量源适配 | `OsmMvtSource`, `OsmPbfSource`, `GeoJsonSource` | P1 | 可用现有 `osgdb_mvt`/`osgdb_osm` 或独立解析 |
| 3D Tiles 源适配 | `Tiles3dSource` | P2 | 可调用 osgVerse 3D Tiles 插件 |
| 资产/模板库 | `ProceduralAssetLibrary` | P0 | 模板 mesh、字体、占位几何、程序化纹理 |
| 内容缓存 | `ProceduralCache`, `ProceduralBakeCache` | P0 | 内容 hash → 文件/内存缓存 |
| 生成器注册表 | `ProceduralRegistry` | P0 | 名称→Generator 工厂 |
| 世界调度/流送 | `ProceduralTileScheduler`, `ProceduralTilePager` | P1 | 基于相机距离/LOD 的异步调度 |

### 3.2 地形与地表

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 高度场地形 | `HeightFieldTerrainGenerator`, `TerrainTileObject` | P0 | 高度图/四叉树/分块 LOD；FableFlight terrain |
| 地形侵蚀 | `HydraulicErosionGenerator` | P1 | 水滴侵蚀/热侵蚀；参考 3DWorld `erosion.cpp` 思路 |
| 生物群系/气候 | `BiomeGenerator`, `ClimateField` | P1 | 纬度/海拔/湿度/温度；输出 landcover |
| 地表材质分层 | `TerrainMaterialLayerGenerator`, `TerrainSplatMap` | P0 | 多材质混合/三平面映射/hex tiling |
| 地形细节纹理 | `TerrainDetailTextureGenerator` | P0 | 程序化噪声生成，不依赖大图 |
| 悬崖/坡面 | `CliffGenerator` | P1 | 坡度/岩性/高度触发 |
| 河流/湖泊 | `RiverNetworkGenerator` | P1 | 3DWorld 风格高度图流向/侵蚀；或 DEM 流向 |
| 海岸线/浅水 | `CoastlineGenerator`, `ShorelineObject` | P1 | 参考 FableFlight shore/coast；水位/滩涂 |
| 雪线与积雪 | `SnowCoverGenerator` | P1 | 纬度/季节/海拔/坡度/坡向；参考 FableFlight snow |
| 夜景灯光 | `NightLightsGenerator` | P2 | 数据或由 landuse/道路密度程序化生成 |
| 地形变体/阈值 | `TerrainLODGenerator` | P0 | 屏幕误差/距离阈值/Geomorph |
| 地形 collider | `TerrainColliderGenerator` | P1 | 高度/法线/材质查询 |

### 3.3 城市与建筑

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 城市总控 | `CityGenerator`, `CityBlockGenerator` | P1 | 规则/真实 footprint 混合；FableFlight + 3DWorld |
| 道路网络 | `RoadNetworkGenerator`, `RoadSegmentObject` | P1 | 折线/ribbon/车道/路口/信号；FableFlight roads |
| 道路标线与地图 | `RoadMarkingGenerator`, `RoadDecalObject` | P1 | 可输出 `DecalModule` 描述 |
| 建筑 | `BuildingGenerator`, `ProceduralBuilding` | P1 | footprint → 体量 → 立面/屋顶/LOD |
| 建筑轮廓/地块 | `BuildingFootprint`, `ParcelGenerator` | P1 | OSM 或程序化切分 |
| 屋顶 | `RoofGenerator`, `RoofObject` | P1 | Flat/Gable/Hip/Shed/Mansard/Multi |
| 屋顶设备 | `RoofClutterGenerator` | P2 | 空调/HVAC/水箱/楼梯间/天线/太阳能板/警示灯 |
| 立面/窗户 | `FacadeGenerator`, `WindowGenerator` | P1 | 程序化窗格/阳台/遮阳/店面；参考 FableFlight 风格 |
| 建筑 LOD | `BuildingLODGenerator`, `BuildingImpostorGenerator` | P1 | 主级/细级/远替身/合并体 |
| 建筑室内 | `BuildingInteriorGenerator`, `FloorPlanGenerator` | P2 | 参考 3DWorld 的楼层/房间/走廊/楼梯 |
| 房间布局 | `RoomGenerator`, `RoomLayout` | P2 | 规则/模板/图生成 |
| 室内家具与物件 | `FurniturePlacer`, `ShelfGenerator`, `MachineGenerator` | P2 | 3DWorld interior 风格 |
| 管线/竖井 | `PipeRouter`, `LadderGenerator`, `CatwalkGenerator`, `ElevatorGenerator` | P2 | 3DWorld pipes/basement 风格 |
| 门窗/楼梯 | `DoorGenerator`, `StairGenerator`, `WindowObject` | P1 | 与室内外共享 |
| 停车场 | `ParkingLotGenerator`, `ParkedCarGenerator` | P2 | FableFlight parked cars |
| 桥梁/隧道 | `BridgeGenerator`, `TunnelGenerator` | P2 | 跨水/跨路自动桥；FableFlight |
| 围栏/挡墙/护坡 | `FenceGenerator`, `RetainingWallGenerator` | P2 | 地块/道路附属 |
| 招牌/广告牌 | `SignGenerator`, `BillboardGenerator` | P2 | 程序化文字需字体 |

### 3.4 基础设施与地标

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 机场 | `AirportGenerator`, `AirfieldObject` | P1 | OurAirports + OSM；FableFlight |
| 跑道/滑行道/机坪 | `RunwayGenerator`, `TaxiwayGenerator`, `ApronGenerator` | P1 | 铺装/标线/灯光/停机位 |
| 航空灯光 | `AirportLightingGenerator` | P2 | PAPI/泛光/跑道灯/障碍灯 |
| 输电线路 | `PowerLineGenerator`, `TransmissionLineObject` | P1 | 悬链线/相导线/地线；FableFlight power |
| 电塔/电杆 | `PylonGenerator`, `UtilityPoleGenerator` | P1 | 4 种支撑类型；模板或程序化 lattice |
| 风机 | `WindTurbineGenerator`, `WindTurbineObject` | P1 | 塔筒/机舱/叶片/海上过渡段；旋转动画参数 |
| 灯塔/航标 | `LighthouseGenerator`, `LighthouseObject` | P2 | 塔身/灯室/礁石基座/灯质节奏 |
| 烟囱/冷却塔/烟源 | `ChimneyGenerator`, `CoolingTowerGenerator`, `SmokeSourceGenerator` | P2 | 接入 weather/smoke 渲染模块 |
| 太阳能阵列 | `SolarPanelArrayGenerator` | P2 | 屋顶/地面阵列 |
| 铁路 | `RailwayGenerator`, `RailSwitchGenerator`, `TrainYardGenerator` | P2 | 轨距/道岔/站台/车辆段 |
| 港口/码头 | `HarborGenerator`, `PierGenerator` | P2 | 泊位/栈桥/系泊小船 |
| 桥梁栏杆/路灯 | `StreetLightGenerator`, `TrafficSignalGenerator` | P2 | 道路附属 |

### 3.5 植被与自然景物

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 树木 | `TreeGenerator`, `ProceduralTree` | P1 | 树种参数/分形/L-system/空间殖民；参考 FableFlight trees + 3DWorld tree_builder |
| 枝条骨架 | `BranchSkeletonGenerator` | P1 | 主枝/小枝/叶片附着点 |
| 叶片卡片 | `LeafCardGenerator` | P1 | 近景叶片/叶簇；程序化 alpha 或极简模板 |
| 树木 LOD | `TreeLODGenerator`, `TreeImpostorBaker` | P1 | 5 级实体 LOD + 卡片 + impostor |
| 林下植被 | `UndergrowthGenerator`, `PlantGenerator`, `MushroomGenerator` | P2 | 灌木/蕨/幼苗/蘑菇 |
| 草地 | `GrassFieldGenerator`, `GrassPatchObject` | P1 | 密度图/风场/近远 LOD；参考 FableFlight grass + 3DWorld grass |
| 花卉 | `FlowerFieldGenerator` | P2 | 花期/颜色/分布 |
| 森林/植被分布 | `ForestPlacer`, `VegetationScatter` | P1 | 基于 landcover/坡度/绿度/种子 |
| 农田/农作物 | `CropFieldGenerator` | P2 | 条带/季节/收割状态 |
| 岩石 | `RockGenerator`, `RockClusterObject` | P1 | 程序化 displacement/噪声；3DWorld rock/3DWorld 程序化岩石 |
| 巨石/碎石 | `BoulderGenerator`, `ScreeGenerator` | P2 | Poisson disk + 尺度分布 |
| 珊瑚/海藻/礁石 | `ReefGenerator`, `CoralGenerator`, `SeaweedGenerator` | P2 | 可选海洋生态 |
| 洞穴/地表裂隙 | `CaveGenerator` | P2 | 可选；3DWorld 风格 SDF/洞穴 |

### 3.6 动态生活/交通（可选，建议先输出实例与路径数据）

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 车辆模型/实例 | `CarInstanceGenerator`, `VehicleTemplateLibrary` | P2 | 8 类车型；道路网络行驶/停车 |
| 列车编组 | `TrainConsistGenerator`, `RailTrainObject` | P2 | 9 类列车/车厢/涂装；轨道网络 |
| 船舶 | `ShipGenerator`, `BoatInstanceGenerator` | P2 | 8 类船型；航线/锚泊/游艇 |
| 航空活动 | `AirlifeGenerator`, `CircuitTrafficGenerator` | P2 | 起落航线/滑翔/跳伞/农用；FableFlight airlife |
| 热气球 | `BalloonGenerator` | P2 | 外观/时刻表/风漂移参数 |
| 鸟群 | `BirdFlockGenerator` | P2 | 5 类鸟/群飞；实例+简单行为 |
| 行人/人群 | `PedestrianGenerator`, `CrowdGenerator` | P2 | 3DWorld 风格；路径/导航数据 |
| 动物 | `AnimalGenerator` | P2 | 3DWorld animals 参考 |

### 3.7 天气/海洋/粒子（与渲染衔接）

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 云层 | `CloudLayerGenerator`, `CloudFormGenerator` | P1 | 复用 `Pipeline/VolumetricCloud` + `CloudFormBaker` |
| 降水 | `PrecipitationGenerator` | P2 | 雨/雪参数与实例/粒子数据 |
| 闪电 | `LightningGenerator` | P2 | 雷暴单体/放电段数据 |
| 尾迹/烟 | `ContrailGenerator`, `SmokePlumeGenerator` | P2 | 粒子/带状 mesh 数据 |
| 海面 | `OceanSurfaceObject`, `WaveSpectrumGenerator` | P2 | 复用 `EarthAtmosphereOcean`/FFT 海面思路 |
| 水深/浅滩 | `BathymetryGenerator`, `ShorelineObject` | P2 | 地形水深/岸线/浪花 |
| 热浪/雾体积 | `HeatHazeVolume`, `FogVolumeGenerator` | P2 | 可选后处理/体积数据 |

### 3.8 体素、行星与宇宙（3DWorld 概念参考）

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 体素地形 | `VoxelTerrainGenerator`, `VoxelTerrainObject` | P2 | 3D noise/voxel grid/实时编辑接口 |
| 体素模型 | `VoxelModelGenerator`, `VoxelRockObject` | P2 | 体素/SDF → mesh |
| Marching Cubes 网格化 | `MarchingCubesMesher`, `DualContouringMesher` | P2 | SDF/密度场转三角网 |
| SDF 生成器 | `ProceduralSDFGenerator` | P2 | 球/盒/胶囊/CSG/噪声位移（可复用 `modeling/Utilities.h` SDFGridCreator 思路） |
| 星系 | `GalaxyGenerator`, `GalaxyObject` | P2 | 3DWorld universe 概念 |
| 恒星系 | `StarSystemGenerator`, `StarObject` | P2 | 轨道/距离/恒星类型 |
| 行星 | `PlanetGenerator`, `PlanetSurfaceGenerator`, `MoonGenerator` | P2 | 球面地形/海洋/大气/环 |
| 小行星带 | `AsteroidFieldGenerator`, `AsteroidBeltGenerator` | P2 | 实例化小行星/轨道数据 |
| 星云/星空 | `NebulaGenerator`, `StarFieldGenerator` | P2 | 体积/点精灵 |
| 宇宙命名 | `UniverseNameGenerator` | P2 | 程序化名称（3DWorld `Universe_name.cpp` 思路） |
| 飞船 | `ShipGenerator` | P2 | 3DWorld ship 组合/参数化概念 |

### 3.9 程序化纹理/材质/辅助

| 内容名词 | 类名 | 优先级 | 技术/参考 |
|---|---|---|---|
| 噪声纹理 | `NoiseTextureGenerator` | P0 | value/perlin/simplex/worley/fBm/域扭曲 |
| 可平铺纹理 | `TileableTextureGenerator` | P1 | 周期噪声/合成/接缝处理 |
| 程序化材质 | `ProceduralMaterialGenerator` | P1 | 基础色/法线/粗糙度/金属/自发光/透射 |
| 三平面/六角平铺 | `TriplanarMaterialGenerator` | P1 | 无 UV 或 megascan 替换；参考 FableFlight hex tiling |
| 图集打包 | `AtlasBuilder` | P1 | 复用/扩展 `modeling/Utilities.h TexturePacker` |
| 涂装/贴花 | `LiveryGenerator`, `DecalGenerator` | P2 | 程序化色带/文字/标志占位 |
| 路标/标线纹理 | `RoadMarkingTextureGenerator` | P2 | 标线/箭头/编号 |
| 窗户灯光 | `WindowLightGenerator` | P2 | 夜景随机亮灯/材质 emissive |
| 地形 detail 纹理 | `DetailTextureGenerator` | P1 | 程序化草/土/岩/沙/沥青等 |
| Impostor 图集 | `ImpostorAtlasBaker` | P1 | 多角度/多 LOD 烘焙（可离屏渲染或 CPU） |
| 文字/标牌 | `SignTextGenerator` | P2 | 需要最小字体资产 |

---

## 4. 技术方案

### 4.1 瓦片、LOD 与流送

- 瓦片金字塔：世界坐标 → 经纬度/局部 ENU → 四叉树 `ProceduralTileId`；支持 `TileTopGrid` 多根金字塔（与现有 `readerwriter/TileTopGrid.h` 对齐）。
- 每瓦片有明确预算：
  - 三角面上限、顶点内存上限、纹理显存上限、对象数量上限；
  - `QualityLevel` 控制细分、采样密度、LOD 距离、是否生成 impostor/室内；
  - 超预算时按优先级裁剪（建筑/大物体/主干道/可见区优先）。
- 运行时：
  - 背景工作线程生成 CPU 数据；
  - GL 线程只做节点挂接/纹理上传/实例缓冲更新；
  - 使用 `osgDB::DatabasePager` 或自定义 `ProceduralTilePager`；
  - 支持取消、结果缓存、跨瓦片边界缝合（道路/河流/建筑 footrpint 裁剪与复制）。
- 双精度/浮点原点：
  - 地理坐标和 CPU 几何用 `double`（`osg::Vec3d`/`Matrixd`）；
  - 输出到 OSG 时转换为相机/瓦片局部坐标，避免大坐标精度抖动；
  - `ProceduralContext` 提供 `getWorldOrigin()` 与 `toLocal()`/`toWorld()` 转换。
- LOD：
  - 几何简化 + 距离/屏幕误差切换；
  - 植被/岩石/小物体使用 impostor/billboard；
  - 用 dither/fade 做 LOD 过渡，避免 pop；
  - 可选与 `MeshletDrawable`/`NaniteRenderer` 对接（见 §6）。

### 4.2 几何构建（`ProceduralMeshBuilder`）

- 统一顶点布局（可按需启用）：
  - `position` (float3/double3)、`normal` (snorm8/float3)、`tangent` (snorm8/float4)、`uv0/uv1`、`color`、`materialID`、`seed`；
  - 支持紧凑打包（参考 FableFlight 的 `BVertex` 32 字节布局、3DWorld 的顶点压缩思路）。
- 基础图元与操作：
  - quad/box/prism/cylinder/lathe/loft/extrusion/ribbon/tube/ribbon 沿路径、球/椭球/测地球；
  - 可复用 `modeling/Utilities.h` 的 `createPrism/createLatheGeometry/createExtrusionGeometry/createLoftGeometry/createGeodesicSphere` 等（见 §6）；
  - 2D 多边形三角化（earcut/poly2tri/CDT）、偏移、inset、简化、桥接；
  - 合并/焊接/法线重算/切线生成/顶点去重；
  - 可调用 `modeling/GeometryMerger`、`GeometryMapper`、`MeshInternalOptimizer` 等已有工具。
- 输出：
  - CPU 侧 `ProceduralMesh` 可序列化；
  - 转 `osg::Geometry` 时自动设置 attributes、binding、primitive sets；
  - 需要实例化时输出 `ProceduralInstanceList`（矩阵/颜色/种子/自定义数据），不展开顶点。

### 4.3 建筑/城市生成方案

- 输入：OSM footprint + tags（height/levels/building/landuse/roof:shape/colour）+ 影像 RGB/绿度 + 邻域统计 + 文化区域/风格配置。
- 规则层（配置化、可替换）：
  - 建筑类别（如 Shed/House/Row/MidRise/Tower/Industrial/Retail/Part）；
  - 屋顶（Flat/Gable/Hip/Shed/Mansard/Multi）；
  - 立面（窗格密度/阳台/店面/工业百叶/玻璃幕墙）；
  - 屋顶设备、烟囱、庭院、维护度（wealth/upkeep）；
  - 文化区域调色板（参考 FableFlight 的 10 个 Region）。
- 合成模式（无 OSM 时）：
  - 路网图生成（主干道/次干道/支路/环路/格网/有机曲线）；
  - 地块切分（Voronoi/递归切分/沿路退线）；
  - 按地块生成建筑（朝向/退界/高度分布）；
  - 公共设施/绿地/停车场。
- 室内（P2，参考 3DWorld 概念）：
  - 楼层轮廓 → 走廊/房间划分 → 门窗/楼梯/电梯；
  - 按建筑类型放置家具/货架/机器/管线；
  - 可只生成 LOD0/近景，或离线烘焙。

### 4.4 植被与草地

- 树木：
  - 参数化树种（10 类树 + 5 类林下可先覆盖；参考 FableFlight 与 3DWorld）；
  - 生成骨架（L-system / 空间殖民 / 递归分枝）；蒙皮/枝条/叶片分件；
  - 每树种 4 个个体变体、多级实体 LOD（如 5 级）+ 近景叶片卡片 + 远景 impostor；
  - 叶片材质用程序化 alpha/颜色/风动 shader，不依赖大量贴图。
- 分布：
  - landcover/地形坡度/海拔/水分/绿度/与道路/建筑距离；
  - 确定性 Poisson disk / 网格抖动；
  - 避免与道路/建筑/机场冲突（occupancy mask）。
- 草地：
  - 密度图由 landcover/影像绿度/城市/道路 mask 生成；
  - 近景 blade / 远景 tuft / 更远消失或 impostor；
  - 支持风场/载具扰动（可选，来自 FableFlight grass）。
- 图集/impostor：
  - `ImpostorAtlasBaker` 烘焙每树种的 8/16 角度图或 Octahedral Impostor；
  - 与 `ProceduralLOD` 和材质模块配合。

### 4.5 道路、机场、电力线与地标

- 道路：
  - 折线采样/平滑 → 车道 ribbon（含路肩/人行道/停车带）→ 标线/路灯/信号灯 → 路口拼接/桥隧自动处理；
  - 与地形高度贴合，必要时生成挡墙/桥；
  - 输出 `RoadNet` 供车辆/路径查询（仅数据，行驶模拟交给上层）。
- 机场：
  - 数据库跑道/滑行道/机坪 + OSM 轮廓；
  - 跑道/滑行道铺装网格、标线贴花、灯光点/光束数据、停机位/滑行路径；
  - 支持手工 scenery pack 模板覆盖（参考 FableFlight scenery）。
- 电力线：
  - OSM 线路 → 支撑点间隔采样 → 铁塔/电杆模板实例 → 悬链线导线/地线 mesh；
  - 支持地形高度/跨越物避让。
- 风机/灯塔/烟囱：
  - 参数化旋转体或模板 mesh；塔高/叶轮/灯质/涂装由数据决定；
  - 夜间灯光/旋转/雾灯等仅输出参数，动画由应用或轻量回调驱动。

### 4.6 体素、程序化纹理与材质

- 体素/ SDF：
  - 3D 噪声/密度场 + Marching Cubes/Dual Contouring；
  - 实时编辑接口（刷子/加减/平滑）可参考 3DWorld voxels 思路；
  - 适合程序化岩石、洞穴、小行星。
- 纹理生成：
  - CPU 生成 `osg::Image`（可多线程/分块）或 GPU compute（可选）；
  - 噪声函数统一在 shader 模块与 CPU 之间有对应实现（避免外观不一致时做容差说明）；
  - 生成结果进入 `ProceduralCache`，按 seed/参数/分辨率/格式缓存；
  - 常用输出：albedo、normal、roughness/metallic/AO、height、mask、emissive、alpha；
  - sRGB/线性空间需在 `ProceduralTextureDesc` 中明确标记；
  - 支持 `Texture2DArray` 图层（材质层、叶片层、路标层）。
- 材质描述 `ProceduralMaterial`：
  - 统一映射到 osgVerse 标准材质槽：`DiffuseMap`、`NormalMap`、`SpecularMap`、`ShininessMap`（ORM）、`EmissiveMap`、`AmbientMap`；
  - 支持参数化基础色/粗糙度/金属度/自发光/透明/双面/alpha test；
  - 有纹理时绑定 `osg::Texture2D`，无纹理时生成 1x1/小尺寸程序化默认纹理（避免每次新建大图）。

### 4.7 着色器生成方案（ShaderLibrary 拼接）

**原则**：

- `assets/shaders/procedural/` 只放**必要函数/宏的 module 文件**（`.module.glsl`），不存放完整 vert/frag；
- 完整 shader 由 C++ `ProceduralShaderFactory` 按材质/渲染路径拼装：
  - 使用 `osgVerse::ShaderLibrary::createShaderDefinitions()` 注入 `osg_*`/`VERSE_*` 宏与平台版本；
  - 使用 `osgVerse::ShaderLibrary::instance()->updateProgram(*program, pipeline, moduleFlags, ...)`（当与 Pipeline 一起使用时）；
  - 需要脚本段/条件组合时用 `osgVerse::ScriptableProgram::addDefinitions()` / `addSegment()` 或库内模块拼接器；
  - 模块文件只含函数/宏定义，不直接含 `main()`；`main()` 由工厂生成，避免文件爆炸。
- 建议模块清单：

```
assets/shaders/procedural/
  procedural_common.module.glsl        // 宏、hash、sRGB/线性、通用工具
  procedural_noise.module.glsl         // 2D/3D value/perlin/simplex/worley/fBm
  procedural_triplanar.module.glsl     // 三平面映射/混合
  procedural_hex_tiling.module.glsl    // 六角平铺（可选）
  procedural_material.module.glsl      // 程序化 albedo/normal/roughness/metal
  procedural_biome.module.glsl         // 地表分层/雪/湿度/landcover
  procedural_wind.module.glsl          // 植被/草摆动（世界坐标/时间）
  procedural_impostor.module.glsl      // billboard/impostor UV/alpha/fade
  procedural_lod_fade.module.glsl      // LOD 过渡 dither/fade
  procedural_deferred.module.glsl      // G-buffer 输出辅助（按 std_gbuffer 约定）
  procedural_forward.module.glsl       // 默认前向光照回退
```

**两种渲染路径的约定**：

1. **PBR + Deferred**（`DEFERRED_PBR`）：
   - 节点调用 `Pipeline::setPipelineMask(*node, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK)`；
   - 材质 StateSet 提供标准 uniform/纹理槽：`DiffuseMap`、`NormalMap`、`SpecularMap`、`ShininessMap`、`EmissiveMap`、`AmbientMap`、`ReflectionMap`，与 `assets/shaders/deferred/std_gbuffer.frag.glsl` 的 G-buffer 布局一致；
   - 标准不透明内容直接走 `std_gbuffer` 输入阶段，**无需每个物体自带完整 gbuffer shader**；特殊程序化材质可提供自定义 input stage，但输出必须遵循：
     - `fragData0`：法线八面体编码 + AO；
     - `fragData1`：albedo + metallic；
     - `fragData2`：specular + roughness；
     - `fragData3`：emissive；
     - 若存在 velocity buffer，遵循 pipeline 的 MRT 索引。
   - 透明/玻璃/草/粒子等不适合 G-buffer 的内容走 `FORWARD_SCENE_MASK`，在 forward pass 中渲染，注意深度写入与排序。

2. **默认/前向管线**（`FORWARD_OSG` / `FORWARD_PBR`）：
   - 不依赖 deferred 的 MRT；`ProceduralShaderFactory` 生成 forward `osg::Program`：
     - 若已有 `Pipeline`，优先调用 `Pipeline::createForwardStateSet(vs, fs)` 并复用其 IBL/灯光/阴影 uniform；
     - 若没有 `Pipeline`，使用 `ShaderLibrary` 注定义的 `VERSE_PROCEDURAL_FORWARD` 路径，绑定 `osg::Light`/简单 sun 方向/环境光 uniform，`VERSE_FS_FINAL` 输出到屏幕；
     - 极低能力设备可退回 `osg::Material` + 程序化基础纹理，保证“能看到东西”；
   - 同一材质描述在两条路径下都必须可用：`ProceduralMaterial` 本身就是跨管线描述，不输出 wgpu/OSG 绑定细节。

3. **实例化/阴影/双面**：
   - 阴影：按 pipeline 要求设置 `SHADOW_CASTER_MASK`；alpha-test 内容使用 shadow shader 的 alpha clip；
   - 实例化：优先用 OSG 实例化 attributes / `Pipeline::getInstancingAttributeSlot`；无实例化支持时回退为合并几何或 `MatrixTransform`；
   - 双面/透明：在 StateSet 设置 `CullFace`、`BlendFunc`、`Depth`、渲染顺序；
   - 所有 shader 宏开关集中在 `ProceduralShaderFactory::getDefinitions()`，不要在模块文件中硬编码 `#version`。

---

## 5. 最小外部 assets 清单

**原则**：纹理优先程序化生成；不复制 FableFlight / 3DWorld 的整套 assets；只保留参考实现/真实数据所需的极小子集。现有 osgVerse 的 `assets/misc/LXGWFasmartGothic.ttf`、`assets/shaders`、`assets/skyboxes`、`assets/models/Earth`、`assets/models/VectorData` 可直接复用，不重复打包。

| 资产 | 建议路径（示例） | 必须/可选 | 用途 | 缺失回退 |
|---|---|---|---|---|
| 样例 DEM 高程瓦片 | `assets/procedural/geo/sample_dem.tif` 或 `.hgt` | **必须**（真实模式） | 验证地形瓦片/高度/坡度/材质混合 | 程序化 Perlin/侵蚀生成高度场 |
| 样例 OSM MVT/GeoJSON | `assets/procedural/geo/sample_osm.mvt` 或 `.geojson` | **必须**（真实模式） | 验证建筑 footprint、道路、landuse、水系 | 程序化合成城市/道路图 |
| OurAirports 机场小表 | `assets/procedural/geo/airports_sample.csv` | 可选（机场功能必选） | 机场/跑道/灯光 | 手工/程序化单机场 |
| Natural Earth 海岸线/河流 | `assets/procedural/geo/ne_coastline.geojson` | 可选 | 大范围底图/海岸线 | 低精度程序化海岸 |
| 夜景灯光样本 | `assets/procedural/geo/night_lights_sample.png` | 可选 | 夜间城市灯光 | 由 landuse/道路密度程序化生成 |
| 3D Tiles 样例 | `assets/procedural/geo/sample_3dtiles/tileset.json` | 可选 | 验证 `Tiles3dSource` | 跳过/程序化建筑 |
| 字体 | 复用 `assets/misc/LXGWFasmartGothic.ttf` 或自带一个小 TTF | **必须**（有文字标牌时） | 路牌/店招/文字标线 | 点阵/无文字占位 |
| 模板网格（可选） | `assets/procedural/templates/*.glb` | 可选 | 风机、电塔、灯塔、汽车、列车、船等参考外形 | 库内程序化 lathe/box/prism 低模回退 |
| 叶片/树皮/地表细节贴图 | `assets/procedural/textures/` | 可选（≤5 张） | 提升近景真实感 | 全部程序化噪声/叶片 alpha shader |
| IBL 环境 | 复用 `assets/skyboxes/*.ibl.rseq` | 可选（PBR 示例） | PBR 材质预览/环境光 | 纯色环境光 |

最小可运行集合（不含模板模型、不含可选贴图）只需要：

1. 一个 DEM 样本（或程序化地形生成器）；
2. 一个 OSM/GeoJSON 样本（或程序化城市生成器）；
3. 一个字体（仅在有文字时）；
4. 现有 osgVerse 的 skybox/IBL（仅 PBR 预览）。
其余所有纹理、噪声、建筑几何、植被、道路标线、岩石、标牌、模型低模均可由库程序化生成。

---

## 6. 现有 osgVerse `modeling` / `pipeline` 功能归属建议

| 现有功能/类 | 当前位置 | 建议 |
|---|---|---|
| `createPrism`/`createEllipsoid`/`createLatheGeometry`/`createExtrusionGeometry`/`createLoftGeometry`/`createGeodesicSphere`/`createSuperEllipsoid`/`createPyramid` | `modeling/Utilities.h` | **保留为通用 modeling 函数，但暴露为 `ProceduralMeshBuilder` 的图元后端**；重复的图元构造不要在两处实现 |
| `GeometryMerger` / `GeometryMapper` / `DynamicGeometry` | `modeling/` | 保持 modeling 通用工具；Procedural 的 `ProceduralMeshBuilder`/LOD/实例合并复用它们，不搬走通用能力 |
| `TextureMapping`、`TexturePacker` | `modeling/` | `TexturePacker` 并入/复用到 `ProceduralTextureAtlas`/`AtlasBuilder`；通用编辑能力保留 |
| `Octree.h` | `modeling/` | 复用于植被/实例 scatter、空间查询与瓦片裁剪；可加 `ProceduralSpatialIndex` 适配 |
| `GeoReference.h`、`Math.h::Coordinate`（WGS84/UTM/ENU）、`GeometryAlgorithm` | `modeling/` | **直接复用到 `procedural/geo`**，不要另写坐标转换；`ProceduralGeoReference` 只做包装与瓦片换算 |
| `SDFGridCreator`、`NaniteGeometry`、`MeshTopology` | `modeling/` | SDF/体素生成逻辑应与 `ProceduralSDFGenerator`/`VoxelTerrainGenerator` 共用；`NaniteGeometry` 保持通用网格处理，作为 LOD/meshlet 适配层 |
| `CloudFormDesc`、`CloudFormBaker` | `pipeline/` | 数据/烘焙接口可上移到 `procedural/weather/ProceduralCloudGenerator`（或提供别名），**RTT 云渲染器 `VolumetricCloud` 留在 pipeline**；不重复写云渲染 |
| `DecalModule` | `pipeline/` | 渲染模块保留在 pipeline；Procedural 只输出 `ProceduralDecalList`/`RoadMarkingObject` 等 decal 数据供其使用 |
| `GpuDriven`、`NaniteRenderer`、`MeshletDrawable` | `pipeline/` | 保留为渲染/GPU-driven 优化层；Procedural 输出 `ProceduralMesh`/LOD/实例数据，提供 `ProceduralMeshletAdapter` 可选转换，不复制 LOD 渲染器 |
| `Rasterizer.h`、`OcclusionAnalyzer`、`ShadowModule`、`LightModule`、`LightCluster`、`SkyBox`、`EarthAtmosphereOcean` | `pipeline/` | 保留在 pipeline；Procedural 只生成标准材质/灯光描述/云参数，渲染由 pipeline 接管 |
| `TileTopGrid`、`GeoRasterInfo` | `readerwriter/` | **纯网格/地理数学部分建议下沉到 `procedural/geo`**（或至少由 Procedural 与 ReaderWriter 共享），避免两套 tile ID/网格；`GeoRasterInfo` 文件读取保留在 readerwriter，作为 `DemRasterSource` 的 adapter |
| `VectorTileCreator` | `readerwriter/` | 保留为“要素集合 → PagedLOD/3D Tiles 写出器”；Procedural 输出 `FeatureCollection`/`ProceduralTile` 后可调用它；不要重复实现切块写出 |
| `DatabasePager` / `TileCallback` | `readerwriter/` | 复用标准 OSG 分页；Procedural 的 `ProceduralTilePager` 只做生成调度/缓存，不重造 OSG 分页器 |
| shader 模块 | `assets/shaders/` | 保留现有 `common_*`/`lighting`/`shadowing`/`nature` 模块；只新增 `assets/shaders/procedural/*.module.glsl`；完整 shader 由 C++ 生成 |

---

## 7. 里程碑与 TODO Checklist

### M0：骨架与规范（P0）

- [ ] 定义 `ProceduralTypes.h`、`ProceduralContext`、`ProceduralObject`、`ProceduralGenerator`、`ProceduralRegistry`。
- [ ] 定义 `ProceduralMesh` 顶点布局、`ProceduralMeshBuilder` 基础图元（box/prism/lathe/ribbon/extrusion）。
- [ ] 定义 `ProceduralMaterial` 与 `ProceduralShaderFactory`，先打通 `FORWARD_OSG` 与 `DEFERRED_PBR` 两条最小路径。
- [ ] 建立 `assets/shaders/procedural/` 模块规范和 `ShaderLibrary` 拼接示例。
- [ ] 定义确定性 RNG（seed/stream）与内容 hash、缓存接口。
- [ ] 创建 `osgVerse_Test_Procedural` 预览程序：单瓦片、可切换 forward/deferred、显示统计。

### M1：地理/地形/瓦片（P0–P1）

- [ ] `ProceduralGeoReference` + `ProceduralTileId` + `ProceduralTileGrid`（复用 `GeoReference`/`TileTopGrid`）。
- [ ] `DemRasterSource`、`ImageryRasterSource`、`OsmMvtSource`/`GeoJsonSource`；离线样本加载与缺省回退。
- [ ] `HeightFieldTerrainGenerator` + `TerrainTileObject` + `TerrainMaterialLayerGenerator` + 地形 LOD。
- [ ] 程序化纹理/噪声 + 地表 detail 材质 + 单瓦片预览（含 `FORWARD_OSG`/`DEFERRED_PBR` 截图回归）。
- [ ] `HydraulicErosionGenerator`、`BiomeGenerator`、`SnowCoverGenerator`、`CoastlineGenerator`（按优先级逐步）。

### M2：城市与建筑（P1）

- [ ] `BuildingFootprint` + `BuildingGenerator` + 规则风格配置 + 屋顶/立面/屋顶设备。
- [ ] `RoadNetworkGenerator`/`RoadSegmentObject`、路口、标线、桥隧基础。
- [ ] `AirportGenerator`/`RunwayGenerator`/`TaxiwayGenerator`/`ApronGenerator`。
- [ ] `PowerLineGenerator`/`PylonGenerator`/`WindTurbineGenerator`/`LighthouseGenerator`。
- [ ] 建筑多级 LOD/远替身；单瓦片城市 Demo（真实 OSM + 程序化默认模式各一套）。

### M3：植被与自然景物（P1）

- [ ] `TreeGenerator`/`BranchSkeletonGenerator`/`LeafCardGenerator`/`TreeLODGenerator`/`TreeImpostorBaker`。
- [ ] 草丛/林下/花卉与风动 shader；`VegetationScatter`（landcover/坡度/道路/建筑避让）。
- [ ] `RockGenerator`/`RockClusterObject`/`ScreeGenerator`；`SceneryPackLoader`（可选模板）。
- [ ] 程序化树皮/叶片/地表纹理生成（尽量不新增外部大图）。

### M4：高级/可选内容（P2）

- [ ] 建筑室内 `BuildingInteriorGenerator`/`FloorPlanGenerator`/`RoomGenerator`/`FurniturePlacer`/`PipeRouter`（参考 3DWorld 概念）。
- [ ] 体素/SDF：`VoxelTerrainGenerator`、`MarchingCubesMesher`、`ProceduralSDFGenerator`。
- [ ] 天气/海洋：`CloudLayerGenerator`（接 `VolumetricCloud`）、`PrecipitationGenerator`、`OceanSurfaceObject`、`Wake`。
- [ ] 交通/生活：`CarInstanceGenerator`、`TrainConsistGenerator`、`ShipGenerator`、`AirlifeGenerator`、`BirdFlockGenerator`。
- [ ] 宇宙：`GalaxyGenerator`、`StarSystemGenerator`、`PlanetGenerator`、`AsteroidFieldGenerator`、`UniverseNameGenerator`。
- [ ] 离线烘焙管线：`.osgb`/`.glb` + metadata + `ProceduralBakeCache`。

### M5：性能、管线与文档（P1）

- [ ] GPU instancing/meshlet 适配；大实例数量（草/树/路灯/交通）基准测试。
- [ ] `FORWARD_OSG` / `FORWARD_PBR` / `DEFERRED_PBR` 三路径截图/回归测试。
- [ ] 三角面/显存/加载时间预算与统计 HUD；缺失数据降级验证。
- [ ] 最小外置资产包与许可清单；所有外部数据/字体/模板的 attribution。
- [ ] 编写正式 API 文档、示例（Earth tile、城市、森林、海洋/云、体素/星球）。

---

## 8. 验收标准（Definition of Done）

1. **架构**：所有生成内容继承 `ProceduralObject`；所有生成器继承 `ProceduralGenerator` 并可通过 `ProceduralRegistry` 注册/配置化实例化；新增一个内容类型只需新增一个类 + 配置 + 可选 shader module，不需要修改核心流程。
2. **确定性**：相同 `(seed, tile, source, quality)` 生成的几何/实例/元数据 hash 一致；并行调度不影响结果。
3. **管线兼容**：同一份场景在 `FORWARD_OSG`、`FORWARD_PBR`、`DEFERRED_PBR` 下均可正常显示；PBR+Deferred 下不出现错误的 G-buffer/材质槽；默认前向下不依赖 Pipeline 也能运行。
4. **资产管理**：纹理默认程序化生成；最小外置资产仅包含 DEM/OSM 样本、字体及必要地理数据（可选模板）；不复制 GPL 的 3DWorld 代码或资产。
5. **性能与流送**：单瓦片生成可取消/可缓存；有三角面/内存预算；草地/树木等大规模实例使用 instancing/impostor；预览器显示统计。
6. **文档**：每个生成器有参数说明、开销估计、LOD 策略、所需数据源、对应类名与示例配置。
