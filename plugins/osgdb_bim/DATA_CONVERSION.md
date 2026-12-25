# BIM 数据转换与属性查询

本文档说明 osgVerse 的 `osgdb_bim` 插件（基于 `helpers/bim_reader` 子模块）如何把
IFC / NWC / NWD / NWF / RVT / RFA / DWG / DXF / SVF / SketchUp SKP 等数据读成可渲染的 OSG 场景，如何通过
`UserData` 完整保留并查询 BIM 属性，以及如何把场景写回 DXF / GLB / IFC4 / DWG（R12 / R2000 / R2004）/
SKP（VFF）/ Fragments（`.frag`）。插件还支持读取 RVT/NWD/NWC 等 3D 模型时自动转换为 `.frag` 缓存并
通过 Fragments 读取器加载（`FragmentsAutoConvert=1`）。

相关源码：

- 插件：[ReaderWriterBIM.cpp](ReaderWriterBIM.cpp)
- 场景/属性结构：[BimScene.h](../../helpers/bim_reader/include/bim/BimScene.h)
- 读取选项：[BimReader.h](../../helpers/bim_reader/include/bim/BimReader.h)
- 写出选项：[BimWriter.h](../../helpers/bim_reader/include/bim/BimWriter.h)
- 解析器 / Writer 实现说明：`helpers/bim_reader/AGENTS.md`

## 1. 能力概览

| 方向 | 格式 | 说明 |
|---|---|---|
| 读（`readNode`） | IFC / ifczip / NWC / NWD / NWF / RVT / RFA / DWG / DXF / DGN / SVF / SolidWorks / CATIA / STEP / IGES / Tekla（db1,db2,dg）/ Archicad（pla,pln,bimx）/ Fragments（frag）/ SketchUp（skp，VFF 2021+） | 返回 `osg::Node`，几何以米为单位，BIM 语义全部挂在 `UserData` |
| 读（`readObject`） | DWG / DXF（平面图） | 返回 `osgVerse::FeatureCollection`，每个元素一条 `GL_LINES` 要素 |
| 写（`writeNode` / `writeObject`） | DXF（ASCII）/ GLB（glTF 2.0）/ IFC4 STEP / DWG（R12 AC1009 默认，`DwgVersion=R2000` AC1015 / `R2004` AC1018）/ SKP（SketchUp VFF 2021+）/ Fragments（`.frag`，v3 FlatBuffers） | 几何级写回：世界坐标三角面/线段 + 元素身份（+ 属性 / 文字，取决于目标格式）；`.frag` 保留去重原型、实例变换、材质、GUID、类别、属性与空间树 |
| 写（`FeatureCollection`） | DXF / DWG（R12 / R2000 / R2004） | 2D 平面要素写回，多边形自动三角化 |

所有长度对外一律是**米**：读取时按 `ModelInfo::unitToMeter` 换算，写出时按同一个值还原
目标格式的单位（DXF `$INSUNITS`、IFC 长度单位）。

## 2. 构建与运行

### 在 osgVerse 中构建插件

```bash
./Setup.sh DEFAULT        # 或 CORE / GLES3 等，每种模式独立 build 树
cmake --build build/verse_def --target osgdb_verse_bim -j8
cmake --build build/verse_def --target install -j8   # 安装到 build/sdk
```

`bim_reader` 子模块不存在时插件会被跳过（CMake 会打印 notice），需要
`git submodule update --init --recursive helpers/bim_reader`。

### 单独构建 bim_reader 工具（可选）

`bim_info` / `bim_convert` / `bim_view` / `bim_shot` / `bim_tests` 属于
`helpers/bim_reader` 自身，osgVerse 的插件只编译它的 core 库：

```bash
cd helpers/bim_reader
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DOSG_ROOT=$HOME/Public/osgverse/build/sdk
cmake --build build -j8
./build/bim_info  model.ifc --elements 20
./build/bim_convert model.rvt out.glb
./build/bim_view  model.nwc
```

## 3. 读取（渲染路径）

### 3.1 注册方式

`osgVerse::globalInitialize(argc, argv)` 会把 `ifc/nwc/nwd/...` 注册为 `verse_bim`
扩展别名（见 `pipeline/Utilities.cpp`），之后可以直接：

```cpp
#include <pipeline/Global.h>
#include <osgDB/ReadFile>

osgVerse::globalInitialize(argc, argv);
osg::ref_ptr<osg::Node> node = osgDB::readNodeFile("model.ifc");
```

没有调用 `globalInitialize` 时，用**伪扩展**直接路由到本插件：

```cpp
osg::ref_ptr<osg::Node> node = osgDB::readNodeFile("model.ifc.verse_bim");
```

### 3.2 读取选项

选项既可以通过 `osgDB::Options` 的字符串（OSG 会解析成 plugin string data），也可以
显式 `setPluginStringData`：

```cpp
// 等价写法
osg::ref_ptr<osgDB::Options> opt = new osgDB::Options("NoProperties=1 MaxElements=200000 Units=mm");
opt->setPluginStringData("NoProperties", "1");
osg::ref_ptr<osg::Node> node = osgDB::readNodeFile("model.dwg.verse_bim", opt.get());
```

| 选项 | 含义 |
|---|---|
| `NoGeometry=1` | 不读取几何（只要层级/属性） |
| `NoProperties=1` | 不读取属性集（写出时也不写属性） |
| `NoSpaces=1` | 不输出 IFC Space |
| `NoGrids=1` | 不输出 IFC Grid |
| `NoProxy=1` | 不输出 Proxy / 无几何支撑元素 |
| `CurveDeflection=x` | 曲线离散弦高（米），默认 0.02 |
| `MaxElements=n` | 最多读取 n 个元素（0 = 不限；SVF 超大包建议设置） |
| `Units=mm\|cm\|m\|in\|ft\|<数值>` | 覆盖文件声明的长度单位（DWG/DXF 最常用） |
| `UnitToMetre=x` | 同上，直接给“米/图纸单位”（如毫米写 `0.001`） |
| `ShowHiddenLayers=1` | DWG/DXF：输出隐藏/冻结图层上的实体（默认 0） |
| `IncludePaperSpace=1` | DWG/DXF：包含图纸空间（布局）块（默认 0） |
| `CompanionGeometry=1` | CATIA/SolidWorks：使用同名 STEP/IGES 或 cadmpeg 生成几何（默认 0） |
| `HealShapes=1` | OCCT：网格化前运行 `ShapeFix_Shape`（默认 0） |
| `MeshAngularDeflection=x` | OCCT：B-rep 网格化角偏差（弧度，默认 0.5） |
| `MeshInParallel=0` | OCCT：关闭并行网格化（默认开启） |
| `FragmentsCellSize=x` | Fragments：cell 分组尺寸（米）；`0` 自动（约 1024 元素/cell），负数禁用分组（默认 0） |
| `FragmentsCellDistance=x` | Fragments：通过 `osg::LOD` 超过该距离隐藏 cell；`<=0` 始终可见（默认 0） |
| `FragmentsInstancing=1` | Fragments：把重复原型/材质/同 cell 的 part 合并为带 per-instance TRS 属性的 `osg::Geometry` 实例化批次（默认 0）；需先在启动阶段调用 `osgVerse::InstancingData::instance()->setFlag(osgVerse::Instancing_Pipeline)` 并在 `StandardPipelineParameters::enableInstancing` 启用，否则自动回退 A 方案；合并后的语义 part 节点 `NodeMask=0`，写回仍走语义树 |
| `FragmentsGpuDriven=1` | Fragments：构建 GPU 驱动渲染层（默认 0）：原型合并 VBO/IBO + 每批 20B 间接命令 + 每实例 TRS/包围球 SSBO；compute shader 做视锥/距离裁剪并将可见实例按批紧凑化，写 `DrawElementsIndirectCommand`，每个材质状态组一次 `glMultiDrawElementsIndirect`。**仅前向渲染路径**（自带 raw GL shader，不参与 osgVerse 延迟/阴影管线），需桌面 GL 4.6（`gl_BaseInstance`）；GL 初始化失败时自动恢复被隐藏的 part 节点回退标准场景。距离裁剪读取 `FragmentsCellDistance`（<=0 关闭） |
| `FragmentsGpuCulling=0` | `FragmentsGpuDriven=1` 时关闭 compute 视锥裁剪（默认 1，仍做距离裁剪与紧凑化；调试/对比用） |
| `FragmentsAutoConvert=1` | 读入非 Fragments 的 3D 模型（RVT / NWD / NWC / NWF / IFC 等，要求场景含三角面且非 2D 平面图）后，先写出 zlib 压缩的 `.frag` 缓存（保留原型/实例/材质/属性/空间树），再通过 Fragments 读取器重建场景；因此 `FragmentsCellSize` / `FragmentsCellDistance` / `FragmentsInstancing` 会对转换后的场景生效。缓存按源文件绝对路径 + 大小 + 修改时间 + 读选项哈希命名；命中缓存时直接读 `.frag`。无三角面的纯属性文件或 2D 图纸保持原直读路径；含几何元素比例低于 10% 的源场景（如 RVT 仅解码出极少量几何）也会跳过自动转换，避免生成巨大的纯语义缓存。转换或回读失败时自动回退直读场景。`ModelInfo::extra` 写入 `fragments.autoConvert`、`fragments.autoConvert.sourceFormat`、`fragments.autoConvert.sourceFile`、`fragments.autoConvert.cache`（`written` / `hit` / `memory`）与 `fragments.autoConvert.cachePath` |
| `FragmentsCacheDir=dir` | `FragmentsAutoConvert` 的缓存目录；默认 `<系统临时目录>/osgverse_frag_cache` |
| `MetadataJson=0` | 不给元素附加 `MetadataJSON` 用户值（默认 1） |
| `STREAM_FILENAME=name.ext` | 流式读取时提供文件名提示（格式识别 / NWF 兄弟模型解析） |

写出（`writeNode` / `writeObject` / `writeObject(FeatureCollection)`）时另支持：

| 选项 | 含义 |
|---|---|
| `NoProperties=1` | 不写属性集（IFC）；DXF/SKP 等按各自能力 |
| `WriteMaterials=0` | DXF/SKP：不写材质/颜色记录（默认 1） |
| `IncludeGeometrylessProxies=1` | IFC：保留无几何的 Proxy 元素（默认跳过） |
| `Schema=IFC4` | IFC：写出 schema 名（当前仅支持 IFC4） |
| `DwgVersion=R12\|R2000\|R2004` | DWG 输出版本：`R12`（AC1009，默认）、`R2000`（AC1015，图层/句柄/ACI 颜色/文字对齐）或 `R2004`（AC1018，页容器/真彩色） |
| `FragmentsCompress=0` | 写出 `.frag` 时不做 zlib 压缩，输出裸 FlatBuffers（默认 1，压缩后以 `78 9c` 开头） |

说明：

- `NoXxx` 选项的值是“是否跳过”：`1/true` 跳过，`0/false/off` 不跳过，缺省不跳过。
- `NoProperties` 对 IFC/NWC/RVT/SVF 会减少属性集；DWG/DXF 没有独立的属性解码开关，
  文字元素上的 `Text` 属性集属于几何内容，仍会保留。
- `Units` / `UnitToMetre` 目前作用于 DWG 与 DXF 读取器；IFC/RVT/NWC 使用文件自身单位。

### 3.3 流式读取

`readNode(std::istream&)` 与 `readObject(std::istream&)` 走 `bim::readStream`。
由于流本身没有文件名，请用 `STREAM_FILENAME` 提供扩展名提示：

```cpp
osg::ref_ptr<osgDB::Options> opt = new osgDB::Options;
opt->setPluginStringData("STREAM_FILENAME", "plan.dxf");
osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(stream, opt.get());
```

SVF 是多文件包（`.svf` + 同级 `.pf`/`.pack`），只能用路径读取。

### 3.4 平面图 → `FeatureCollection`

对 2D 平面数据（DWG/DXF，`bim::Scene::is2D()` 判定：局部 z 厚度不超过 XY 对角线的 1%），
`readObject` 返回 `osgVerse::FeatureCollection`：

```cpp
osg::ref_ptr<osg::Object> obj = osgDB::readObjectFile("plan.dwg.verse_bim");
osgVerse::FeatureCollection* fc = dynamic_cast<osgVerse::FeatureCollection*>(obj.get());
```

- 每个元素一条 `GL_LINES` 要素；要素 user value：`guid` / `kind` / `category` /
  `level` / `sourceClass` / `color`。
- 3D 模型会被拒绝并提示改用 `readNodeFile`。
- 文字标注不会进入 FeatureCollection（仍是节点路径里的 `osgText::Text` + `TextObject`）。

## 4. 渲染接入

### 4.1 普通 osgViewer

```cpp
osgViewer::Viewer viewer;
viewer.setSceneData(node.get());
viewer.run();
```

### 4.2 osgVerse StandardPipeline

标准管线通过节点上的 `PipelineMask` 用户值决定一个子树进入哪个 pass；**没有设置该值的
节点默认按 forward 处理**（见 `Pipeline::passable`）。因此 3D BIM 模型需要显式标记：

```cpp
#include <pipeline/Pipeline.h>
osgVerse::Pipeline::setPipelineMask(*node, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);
```

- 2D 平面图（大量 `GL_LINES`）与文字标注是**不受光**内容，建议走 forward：

  ```cpp
  osgVerse::Pipeline::setPipelineMask(*node, FORWARD_SCENE_MASK);
  ```

- 文字字体：默认按顺序尝试 Noto CJK / 文泉驿 / DejaVu；可用环境变量
  `BIM_TEXT_FONT=/path/to/font.ttf` 指定（中文图纸需要 CJK 字体）。

### 4.3 大模型

- 读取阶段用 `MaxElements` 限制规模；
- 插件不会自动优化节点。需要时对返回的根节点自行运行
  `osgUtil::Optimizer`（建议 `INDEX_MESH | SPATIALIZE_GROUPS`，不要 `FLATTEN_STATIC_TRANSFORMS`，
  否则元素节点会被合并、UserData 查询路径失效），或直接使用 `bim_reader` API 的
  `bim::Scene::optimize()` / `bim_view --optimize`（两者都保留元素节点与 UserData）。

## 5. UserData 结构与属性查询

`readNode` 返回的节点树是自包含的，BIM 语义全部通过 OSG `UserDataContainer` 挂载：

| 节点 | UserData 类型 | 内容 |
|---|---|---|
| 根节点 `BIM` | `bim::ModelInfoObject` | `ModelInfo`：format/file/application/schema/project/site/building/unit/bbox/trueNorth/`extra`（解析计数、码页、XREF、单位说明等） |
| 空间组（Project/Site/Building/Storey/Model/Group/Layer） | `bim::SpatialInfoObject` | kind/name/guid/elevation |
| 元素组（每个构件/实体） | `bim::ElementInfoObject` | kind/guid/name/typeName/category/levelName/hostGuid/materialName/sourceClass/nativeTypeId/sourceId |
| 元素组 | `bim::PropertySetObject` | `PropertyTable`：全部属性集与类型属性集（类型集重名时以 `" (Type)"` 结尾） |
| 元素组（文字元素） | `bim::TextObject` | `bim::Text` 列表：value(UTF-8)/position/height/rotation/widthFactor/maximumWidth/horizontal/vertical/color |
| 元素几何 | `osg::MatrixTransform("part")` → `osg::Geode("geometry")` | 网格（BIM 三角面或 CAD 线框） |
| 元素文字 | `osg::Geode("text")` | `osgText::Text` 可绘制对象 |

查询辅助函数（`bim/BimScene.h`）：

```cpp
const bim::ModelInfoObject*  bim::findModelInfo(const osg::Node*);
const bim::SpatialInfoObject* bim::findSpatialInfo(const osg::Node*);
const bim::ElementInfoObject* bim::findElementInfo(const osg::Node*);
const bim::PropertySetObject* bim::findPropertySet(const osg::Node*);
const bim::TextObject*       bim::findTexts(const osg::Node*);
```

### 5.1 遍历 / 统计

```cpp
struct BimCollector : osg::NodeVisitor
{
    BimCollector() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}

    void apply(osg::Node& node) override
    {
        if (const auto* e = bim::findElementInfo(&node))
        {
            if (e->info.kind == bim::ElementKind::Wall) ++walls;
        }
        if (const auto* p = bim::findPropertySet(&node))
        {
            // 精确查询：PropertyTable 按集合名 + 属性名索引
            if (const bim::PropertyValue* v =
                    p->table.findValue("Pset_WallCommon", "FireRating"))
                fireRatings.push_back(v->asString());
        }
        traverse(node);
    }
    size_t walls = 0;
    std::vector<std::string> fireRatings;
};
```

`PropertyTable` 还提供 `sets()` / `findSet()` / `find()` / `findString()`，
`PropertyValue` 支持 `asBool/asInt/asDouble/asString/asVector` 与 `toString()`。

### 5.2 拾取（射线命中 Drawable）

`ElementInfoObject` 挂在元素组上，而射线命中的是更下层的 `osg::Geometry`。向上找最近的
元素节点即可：

```cpp
const bim::ElementInfoObject* findPickedElement(const osg::Node* node)
{
    for (const osg::Node* n = node; n != nullptr;
         n = n->getNumParents() ? n->getParent(0) : nullptr)
        if (const auto* info = bim::findElementInfo(n)) return info;
    return nullptr;
}
```

### 5.3 完整性说明

- 全部属性集原样保留：IFC 的 `Pset_*`/`Qto_*`、RVT 的 `Parameters`（含内置参数名）、
  DWG/DXF 文字的 `Text` 集等；值类型（bool/int/double/string/vector）与单位一并保留。
- 元素身份除统一字段外，还保留原生类名（`sourceClass`，如 `IfcWall`、`OST_Walls`、
  `TCH_*`）与原生 id（`sourceId` / `nativeTypeId`）。
- 模型级统计与解析告警计数在 `ModelInfo::extra`（例如 DWG 的 `codePage`、
  `objectsMalformed`、`xrefPaths`），可在运行时直接查询。
- 序列化：这些 `bim::*Object` 的 `ObjectWrapper` 已在插件构造时注册
  （`bim::registerObjectSerializers()`，实现位于
  `helpers/bim_reader/src/core/Serializers.cpp`），因此 `.osgt/.osgb` 可完整保留
  UserData（含 `PropertyTable` 全部属性、`ModelInfo::extra`、中文/符号文字）。
  另外还有一个 `osgdb_serializers_bim` 小库：osgDB 读到未知的 `bim::*` 类时会按
  `osgdb_serializers_<命名空间>` 规则自动加载它，所以**新进程直接打开**保存好的
  `.osgt/.osgb`（即使不经过本插件）也能恢复这些对象，无需额外调用。
  静态构建（无动态插件）下没有自动加载机制，若先读 `.osgt` 需要在读之前手动调用一次
  `bim::registerObjectSerializers()`。
- 该注册还会修补 OSG 自带 `osgText::TextBase` wrapper 的读取缺陷（非 ASCII 文本被写成
  `UIntArray` 对象而旧读取路径只支持遗留数组编码，会导致整个流错位），因此含中文标注的
  场景图也能正确回读。

## 6. 写出与数据转换

### 6.1 从 OSG 节点写出

```cpp
// 推荐使用 ".verse_bim" 伪扩展，保证路由到本插件
osgDB::writeNodeFile(*node, "out.dxf.verse_bim");   // DXF（文本 UTF-8 / AC1021）
osgDB::writeNodeFile(*node, "out.glb.verse_bim");   // GLB
osgDB::writeNodeFile(*node, "out.ifc.verse_bim");   // IFC4 STEP
osgDB::writeNodeFile(*node, "out.dwg.verse_bim");   // DWG（默认 R12 AC1009 扁平输出；可用 DwgVersion 选 R2000/R2004）
osgDB::writeNodeFile(*node, "out.skp.verse_bim");   // SketchUp VFF 2021+
osgDB::writeNodeFile(*node, "out.frag.verse_bim");  // That Open Fragments（zlib 压缩；FragmentsCompress=0 可关）
```

写出时会优先复用根节点上的 `ModelInfoObject`（单位、项目/站点/楼层名、格式相关
`extra`），因此“读取 → 写出”不会退化成默认米制。

### 6.2 各目标格式保留的内容

| 内容 | DXF | GLB | IFC4 |
|---|---|---|---|
| 三角面 / 线框 | `3DFACE` / `LINE`（世界坐标） | `POSITION` + `mode 4/1` primitive | `IfcTriangulatedFaceSet` |
| 元素身份 | XDATA `BIM_READER`：guid/name/category/class | node `extras`：guid/category/sourceClass/kind/sourceId | `GlobalId` + `Tag` + 产品名称 |
| 属性集 | 不写 | 不写 | `IfcPropertySet` + `IfcPropertySingleValue`（跳过读取器生成的 `IFC` 集） |
| 文字标注 | `TEXT` / `MTEXT`（多行用 `\P`） | 跳过并 warning（glTF 无文字图元） | 跳过并 warning（IFC4 文字表示未实现） |
| 空间树 | 按元素图层/分组扁平化 | 扁平节点 | Project/Site/Building/Storey 层级 |
| 单位 | 按 `unitToMeter` 反算 `$INSUNITS` | 顶点固定为米 | 长度单位按 `unitToMeter` 映射 |

注意：DXF 写出是“几何级”的——一个元素如果包含多条线/多个三角面，会展开成多个实体，
重新读入时元素数会变化（三角形/线段总数与包围盒不变）。

补充说明：

- **DWG 写出**：默认输出 pre-R13（AC1009 / R12）扁平容器（3DFACE / LINE / POINT / TEXT +
  LAYER/LTYPE/STYLE 表）。通过插件选项 `DwgVersion=R2000`（AC1015）可获得完整 AC15 容器
  （句柄、图层表、ACI 近似颜色、文字对齐/宽度因子、`$INSUNITS=6`），`DwgVersion=R2004`
  （AC1018）进一步支持页式容器、LZ77 压缩与 ENC 真彩色；两版仍为几何级扁平写回（无块/GUID），
  需要完整属性集请优先用 DXF。
- **SKP 写出**：VFF 2021+ 容器，每个 Scene 元素写成组件定义 + 根实例，面/边/文本、材质 XML、
  图层、`BIM_READER` 身份字典与各 PropertySet 属性字典；当前按三角形逐面写出（未合并共面），
  不支持纹理/UV、场景页、尺寸/曲线；`NoProperties` 对 SKP 写出不生效（若要裁剪属性请在调用前
  自行清理 Scene 节点上的 PropertySetObject）。
- **SKP 读取**：支持 SketchUp 2021+ VFF 容器（版本 21+）；经典 pre-2021（SketchUp 3–2020，
  MFC CArchive）容器会以 `skp.legacy` 诊断明确拒绝。
- **Fragments（`.frag`）写出**：通过共享边的共面三角形连通分量重组为 Shell 平面内外轮廓与孔洞，边界非流形
  （分叉/自交）时自动退化为逐三角形 profile（读取器对 3 点 profile 走三角形快速路径）；相同网格原型去重为共享
  Representation；刚体（旋转 + 平移）变换写入 `local_transforms`；含缩放/错切/镜像的变换只把 3×3 线性部分烘焙进
  独立原型，平移保留在 double 精度的 Transform 位置中（大坐标/地理参考模型不丢精度）；材质按 RGBA + 双面去重；
  GUID、类别、属性（含类型与单位）、关系与空间树（含 kind/name/guid/elevation 与 `ContainedInStructure` 归属）
  均可往返。无三角几何的元素会作为 semantic-only item 保留（`__BIM::kind` 标记），属性/父级空间节点不丢失；
  Fragments 只有三角壳，线/点图元与文字标注仍会被跳过并产生告警诊断；大型网格超过 65535 点时自动使用
  `big_profiles` / `big_holes`。

### 6.3 `FeatureCollection` → DXF / DWG

```cpp
osg::ref_ptr<osg::Object> obj = osgDB::readObjectFile("plan.dwg.verse_bim");
osgDB::writeObjectFile(*obj, "plan_out.dxf.verse_bim");
osgDB::writeObjectFile(*obj, "plan_out.dwg.verse_bim");   // 默认 R12 AC1009；可用 DwgVersion 选 R2000/R2004
```

写回时每个 Feature 变成一个元素，多边形经 `osgVerse::addFeatureToGeometry()` 三角化；
点要素会被跳过（DXF/DWG writer 均不支持点）。

### 6.4 命令行转换（独立构建）

```bash
./build/bim_convert model.rvt out.glb
./build/bim_convert plan.dwg out.dxf --units mm
./build/bim_convert model.ifc out.ifc --no-properties
```

`bim_convert` 读取后直接把 `bim::Scene` 交给 writer，不经过 OSG 节点，
因此不会丢失任何 `Scene` 层信息（属性 / 文字都按 writer 能力写出）。

### 6.5 往返验证

```bash
# 结构与包围盒对照
./build/bim_info model.dwg --json before.json
./build/bim_convert model.dwg roundtrip.dxf
./build/bim_info roundtrip.dxf --json after.json

# 通过插件读取（需要 globalInitialize 注册别名，或加 .verse_bim）
osgVerse_Viewer model.dwg --agent --agent-frames 30 --agent-output /tmp/shot
```

本次改动已用 `helpers/bim_reader/tests/data/sample.ifc` 与
`~/Public/Misc/ACadSharp/samples/sample_AC1021.dwg` 验证：

- IFC：6 元素 / 9 属性集 / 30 个属性值，`ModelInfoObject`（mm、包围盒、`extra`）可查；
- DWG：185 元素 / 50 属性集 / 216 属性值 / **50 条文字**（首条
  `Hello this is a single line text`），单位 `inches`；
- DWG → DXF → 重新读取：50 条文字与单位 `inches` 均保留，元素数因逐实体展开而变化；
- `Units=mm` 覆盖 DXF 单位生效；`NoProperties=1` 在 IFC 上减少属性集（9→7）。

### 6.6 RVT/NWD 自动转换 `.frag`

```cpp
// 直接通过插件选项开启；首次写出缓存，后续命中缓存直接加载 .frag
osg::ref_ptr<osgDB::Options> opt =
    new osgDB::Options("FragmentsAutoConvert=1 FragmentsCacheDir=/tmp/my_frag_cache");
osg::ref_ptr<osg::Node> node = osgDB::readNodeFile("model.nwd", opt.get());

// 转换后的场景与 .frag 读取路径一致，可叠加 cell 与实例化选项：
osg::ref_ptr<osgDB::Options> opt2 = new osgDB::Options(
    "FragmentsAutoConvert=1 FragmentsCellSize=25 FragmentsInstancing=1");
osg::ref_ptr<osg::Node> instanced = osgDB::readNodeFile("model.rvt", opt2.get());
```

流程：读取源格式得到 `bim::Scene` → `bim::writeFragmentsMemory()` 生成 `.frag`（默认 zlib 压缩）→
原子写入缓存文件（临时文件 + rename）→ `bim::readFragmentsMemory()` 按 `FragmentsCellSize` /
`FragmentsCellDistance` / `FragmentsInstancing` 构建场景。源场景格式/文件路径、应用名、单位等元数据
会与 Fragments 的 `ModelInfo` 合并保留，源格式记录在 `fragments.autoConvert.sourceFormat`。
源场景无三角面（例如仅属性的 RVT 样例、2D DWG/DXF）不会触发转换，仍走原直读路径；流式读取
（`readNode(std::istream&)` + `STREAM_FILENAME`）在内存中完成转换，不写缓存。

### 6.7 实例化渲染测试

Viewer 新增 `--enable-instancing`：在读取场景前调用
`osgVerse::InstancingData::instance()->setFlag(osgVerse::Instancing_Pipeline)`、把
`StandardPipelineParameters::enableInstancing` 置为 true（由该单例同步），并自动为
BIM/Fragments 读取附加 `FragmentsInstancing=1`（可用 `-O FragmentsInstancing=0` 覆盖）。

```bash
# 完整后处理管线 + GPU 实例化批次
osgVerse_Viewer model.frag --enable-instancing --agent --agent-frames 30 --agent-output /tmp/inst

# 无后处理管线的前向渲染对比（A 方案 / B 方案 / GPU 驱动），--frames N 输出平均 FPS
osgVerse_Test_Fragments_Instancing model.frag --frames 60
osgVerse_Test_Fragments_Instancing model.frag --no-instancing --frames 60
osgVerse_Test_Fragments_Instancing model.frag --gpu-driven --frames 60
```

独立示例 `osgVerse_Test_Fragments_Instancing` 只使用标准 `osgViewer::Viewer` + 简单前向 shader
（无 GBuffer/阴影/后处理），会打印读取耗时、drawable/draw call/instance/triangle 数量与平均帧率；
支持 `--cell-size` / `--cell-distance` / `--size W H` / `--frames N` / `--warmup N` /
`--eye X Y Z --center X Y Z [--up X Y Z]`（固定 A/B 对比相机）与 `--agent*` 截图。
`--gpu-driven` 走 `FragmentsGpuDriven=1` 的 GPU 调度路径（`--no-culling` 关闭 compute 视锥裁剪）。

GPU 驱动路径实测（无后处理前向渲染、固定相机、关闭 vsync、Debug 构建）：`synthetic_large_grid.frag`
（41,472 parts / 3 原型）A 8.93 fps → B 107.21 fps → GPU 139.55 fps（draw call 41,472 → 300 → 1）；
`qibao_structure.frag` A 29.0 fps / B 32.1 fps / GPU ≈1531 fps（1 个状态组 MDI）；`qibao_mep.frag`
A 20.0 fps / B 17.9 fps / GPU ≈762 fps；固定相机截图与 A 方案的几何覆盖掩码差异为 0（颜色按材质色而非
测试 shader 的统一灰色）。GPU 路径目前限制：仅前向渲染（延迟/阴影管线集成待做）、需 GL 4.6、
按实例而非 cell 做距离裁剪边界与 `osg::LOD` 略有差异、GPU 可见统计回读未实现。

## 7. 已知限制与注意事项

1. **DWG 读写**：读取支持 pre-R13、R13–R2000 与 R2007+ 容器，R13（AC1012）及更早版本按 pre-R2000 布局解析；写出默认 R12（AC1009），可通过 `DwgVersion=R2000` / `R2004` 选择 AC1015 / AC1018；R2007+ 写回仍不支持。
2. **NWD 单位**：优先使用文件中声明的长度单位；老 `lichunk-007` 文件没有单位声明流时仍按毫米假设（`unitSource` 标记为 `assumed-mm`），可用 `Units`/`UnitToMetre` 校正。
3. **SVF 只能按路径读取**，且元素量极大时请设置 `MaxElements`。
4. **文字**：R2018+ 的多行 ATTRIB/ATTDEF（内嵌 MTEXT）已解码为多行文本；GLB/IFC 不写文字。
5. **属性开关**：DWG/DXF 的文字 `Text` 属性集不受 `NoProperties` 影响。
6. **模型级数据同步**：`ModelInfoObject` 在 `Scene::setInfo()` / `computeStats()` 时同步；
   如果读完后手工修改了 `scene.info()` 再取 `root()`，请重新调用 `computeStats()`。
7. **扩展别名**：不调用 `osgVerse::globalInitialize()` 时，标准扩展名不会路由到本插件，
   请使用 `.xxx.verse_bim` 伪扩展。
8. **平面/文字渲染**：在 StandardPipeline 下建议把 2D 图纸与标注标记为
   `FORWARD_SCENE_MASK`；未设置 `PipelineMask` 的节点会被当作 forward 处理，
   3D BIM 模型务必显式设为 `DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK`。
9. **SketchUp SKP**：仅支持 VFF 2021+ 容器（读/写）；经典 pre-2021 MFC 容器明确报 `skp.legacy`；纹理/UV、场景页、尺寸/曲线、引导线/剖面未完整搬运。
10. **Fragments 写出 / 自动转换**：只写三角壳（线/点/文字跳过并告警），无三角几何的元素以 semantic-only item
    保留语义；含缩放/错切的 part 线性部分烘焙进原型、平移保留 double 精度；缓存文件名包含源文件大小、mtime 与
    源读取选项哈希，源文件或选项变化会自动生成新缓存（旧缓存不自动清理）；传入 `FragmentsAutoConvert=1` 时只有
    含三角面的非 2D 且几何元素占比 ≥10% 的场景才会转换，否则保留直读结果。

## 8. 参考

- `helpers/bim_reader/README.md`：库的 API、支持矩阵
- `helpers/bim_reader/AGENTS.md`：各格式解析细节、验证数据与已知坑
- `helpers/bim_reader/docs/interop-format-support.md`：与 Spatial InterOp 的能力对照
