# osgVerse TODO 历史（更新说明与已完成条目）

本文件是从根目录 `TODO_cn.md` 拆出的历史部分：按时间记录的更新说明，以及已完成的 TODO 条目
（含完成证据与剩余备注）。当前待办表仍在 `TODO_cn.md`；条目完成后从待办表移入本文件，不要在两处重复登记。

- 字段含义（模块 / 所属库 / 类型 / 完成情况 / 优先级）见 `TODO_cn.md` 顶部说明。
- 「历史完成项」不代表做过运行时回归，需要回归时按条目备注中的验证方式重跑。

## 更新说明

#### 更新说明（2026-12-12，mbtiles 行序回归修复）
- **问题**：`939538e8` 让 mbtiles 默认把路径里的行号当作 XYZ、翻转成 TMS 再查库（`TileRowOrder` 默认翻转），但 osgVerse 瓦片金字塔在 `OriginBottomLeft=1` 时的 `{y}` 本身就是自下而上，和 MBTiles 存储一致，于是被多翻了一次。`osgVerse_Test_Earth --sky --ocean` 的影像/高程/海洋掩膜因此整幅上下镜像。放大因素：`TileCallback::updateLayerData()` 读图层用的是全局 `TileManager::getTileLoadingOptions()`（此前一直是 NULL），TMS 的选项根本传不到 mbtiles 插件，用户无法用 `-O` 自救。
- **修复**：`ReaderWriterMBTiles` 把 `TileRowOrder` 改成描述“路径里的行号顺序”，默认按原值取行（`pathRowIsXyz()` 只在值为 `XYZ` 时翻转），写回与 `PrintTileList` 同步；`ReaderWriterTMS::readNode` 按 `OriginBottomLeft` 把 `TileRowOrder=TMS|XYZ` 写进全局 tile loading options，图层读取端因此总能拿到正确约定（`OriginBottomLeft=0` 的普通 `--ortho` 场景读标准 MBTiles 也顺带修好了）。
- **验证**：数据级比对 `assets/models/Earth/DOM_lv4.mbtiles`：默认读 `2-2-0.jpg` 得到存储第 0 行（与数据库逐像素一致），加 `TileRowOrder=XYZ` 才得到第 3 行；探针程序检查 TMS 读入后全局选项分别为 `TMS`/`XYZ`（`OriginBottomLeft=1/0`）；`ctest -L smoke` 13/13 通过。文档同步 `AGENTS.md` 与两个插件 CMakeLists 的用法注释。

#### 更新说明（2026-12-12，KTX2 BasisU 前置校验与回归测试）
- **问题**：issue `ICVZGJ` 指出 `LoadTextureKTX.cpp` 未检查 KTX2 超级压缩/格式前提。当前确认仍存在：`saveImageToKtx()` 只判断 `useBASISU && !compressed`，没有校验 `supercompressionScheme`、`isCompressed`、component 大小和 `vkFormat` 白名单；压缩失败只打印通用日志，之后仍继续写出未压缩 KTX2。
- **修复**：新增 `validateKtx2BasisEncoding()`，要求 `KTX_SS_NONE`、非块压缩、8-bit component、合法 component 数且 `vkFormat` 为 `R8/RG8/RGB8/RGBA8` 的 UNORM/SRGB；压缩前失败返回 `NULL`，压缩失败也销毁并返回失败，不再静默写未压缩文件。1D 纹理按 KTX 编码器惯例提升为 2D。读取端 `ktxTexture2_TranscodeBasis` 失败时打印 `ktxErrorString`、supercompression scheme 和 VkFormat，并返回 `NULL`。
- **测试**：新增 `tests/misc/ktx_test.cpp` 与 `osgVerse_Test_KTX`（ctest smoke;io）：RGBA8 + BasisU 保存/转码往返、RGBA16 + BasisU 明确拒绝、RGBA8_SNORM 拒绝、RGBA16 关闭 BasisU 仍可写未压缩 KTX2。`ctest -C RelWithDebInfo -R osgVerse_Test_KTX` 通过。

#### 更新说明（2026-12-12，Valdrada 地标高保真 LOD 与量化 GLB）
- **量化 GLB**：`LoaderGLTF` 补齐 `KHR_mesh_quantization`，POSITION/NORMAL/TANGENT/TEXCOORD 支持 normalized int8/uint8/int16/uint16（以及 float），并与 `EXT_meshopt_compression` 解码 buffer 配合。`liberty_statue_l3.glb` 的转换结果从 636B 空壳变为 199KB 完整场景，不再出现 unsupported attribute 警告。
- **自由女神像**：`valdrada_landmarks.cpp` 按 `0/650/2400/7000m` 建立四级 `osg::LOD`，保留程序化基座并把 GLB 雕像放到基座顶；缺失级别由邻近级别覆盖，GLB 全部缺失时回退程序化雕像。日志为 `liberty statue LOD: 4 levels` 与 `libertyLod=on`。
- **L6 健壮性**：`L6Cache` 记录 pos/col/idx 数量，`buildFromL6()` 校验负 `i0`、索引范围和越界三角形；顶点色由 sRGB 转为 linear；L6 为空或无有效几何时回退程序化体量。
- **验证**：`osgVerseReaderWriter` 与 `osgVerse_Valdrada` 的 RelWithDebInfo 构建通过；`osgconv` 成功转换量化 GLB。`work/liberty_statue_view2_0000.png` 目检雕像直立、基座正常，`work/liberty_city_final_0000.png` 默认城市正常，运行日志 0 GL/VAO/shader 错误。`lod16/landmarks_l6.bin` 当前缺失，L6 边界保护尚未用真实数据回归。
- **剩余**：桥梁截面精确 spec、其他地标的高保真 LOD，以及环境时钟/夜景/天气。

#### 更新说明（2026-12-12，AgentUtilities 补强与测试基线第一期）
- **评估结论**：原 `pipeline/UtilitiesAgent.cpp` 只能"跑 N 帧、截图、退出"，对 AI/CI 是黑盒——`flush()` 不回报成功与否、宿主进程没有结果/退出码、无法区分"超时"与"截图失败"、一次进程只能截一张图（跨进程 A/B 会被缓存/窗口状态干扰）。
- **AgentUtilities 补强**（`pipeline/Utilities.h`、`UtilitiesAgent.cpp`）：①`AgentOptions` + `parseAgentOptions()`/`applyAgentOptions()` 拆分解析与接管 viewer，`configureViewerForAgent()` 保持原语义作为组合入口；②`AgentRunState`/`getAgentRunState()`/`getAgentExitCode()`（0 正常、1 截图失败、2 超时）；③`writeAgentReport()` 输出 JSON（exitReason/framesRendered/failedSnapshots/seconds/snapshots）；④`--agent-shots "60:c;120:e"` 单进程多截图 A/B；⑤`--agent-timeout SEC`；⑥`--agent-report FILE`；⑦`flush()` 记录写入文件与失败数（`getWrittenFiles()`/`getFailedCount()`）。viewer/valdrada/Game_Tetris3D/sdl_es_viewer/cloud_rendering_test 改为 `return getAgentExitCode()`。
- **测试基线（第一期）**：新增 `readerwriter/Utilities.h`（`--out`/`--data`/`check()`/`RESULT` 行/skip=77）；`ADD_VERSE_TEST` 增加 `SKIP_RETURN_CODE 77` 与 `VERSE_TEST_DATA_DIR=<source>/assets`、`VERSE_TEST_OUT_DIR=<build>/Testing/artifacts/<name>`；`assets/tests/` 首次入库（README 规则表）与首个夹具 `WorldCities.geojson`（现位于 `assets/models/VectorData/`）；新增 `osgVerse_Test_IO_roundtrip`（osgb/osgt/osg 往返 78 断言 + geojson 夹具走通 reader 管线，标签 `smoke;io`）与 `osgVerse_Test_Agent_Utilities`（选项解析/接管/退出码映射/JSON 报告，42 断言，标签 `smoke`）。
- **格式差异（用例中已注明）**：`.osg` 经典 ASCII 不保存 user value，且纹理只写 `file <name>`、不内嵌图像，因此该格式只比较场景图本身；`.osgb`/`.osgt` 断言全部保留。
- **顺手修掉的两个实际缺陷**（跑真实 agent 流程时暴露）：①`--agent-size` 原来在 realize() 前设置 viewport，被流水线各 stage 相机覆盖，截图仍是桌面分辨率（2560x1600）而画面缩在角落——现改为首帧真正 resize 窗口（自动找主相机或最后一个带窗口的 slave），实测得到 320x240；②`ScreenSnapshotCallback` 改为按相机 viewport 回读（原来按窗口 traits），截图尺寸与实际渲染区域一致。
- **验证**：compat_x64 构建 `osgVersePipeline`、`osgVerse_Viewer`、`osgVerse_Test_Cloud_Rendering` 与两个新用例；`ctest -C Release -L smoke` 12/12 通过、`-L io` 1/1 通过；真实 agent 运行（cloud_rendering_test）验证单张、`--agent-shots "10:c;25"` 双 shot（4 张图）、`--agent-timeout 2`（exit=2 + JSON timedOut）与 `--agent-report`。
- **剩余**：io 用例矩阵扩充（点云/bim/pmtiles/tiff/kml/mvt）、CI 编译器×平台矩阵、gpu 标签 + 离屏截图回归。

#### 更新说明（2026-12-12，OGC 网络服务插件）
- 新增 `plugins/osgdb_ogc`（目标 `osgdb_verse_ogc`，伪扩展名 `verse_ogc`）：先解析服务元数据再逐瓦片生成请求，覆盖 WMS 1.1.1/1.3.0、WMTS 1.0.0（KVP + RESTful 模板）、OGC API Tiles/Maps/Features。金字塔按服务声明的 TileMatrix 驱动（GIBS `EPSG4326` 那种 2x1/3x2/5x3 的非 2^z 网格也能对齐），几何仍由 `TileCallback` 生成，未引入新第三方库（rapidxml + picojson + libhv）。
- 新增 `tests/ogc_service_example.cpp`（`osgVerse_Test_OGC`）：能力文档 → 建瓦片 → 统计带纹理的 drawable，支持 `--dump-only / --view / --snapshot / --caps（离线容量文档）/ --options`。实测通过：demo.mapserver.org（WMS 1.1.1/1.3.0）、gibs.earthdata.nasa.gov（WMTS 3857 与 4326）、demo.pygeoapi.io（OGC API Tiles→MVT 栅格化、Features→GeoJSON）。
- `readerwriter/MimeTypes.cpp` 增加 `application/vnd.mapbox-vector-tile → mvt` 映射：web 插件之前按 Content-Type 找不到矢量瓦片插件（pmtiles 的 MVT 路径也受此影响）。
- 未实现部分（WFS/GML、WCS/GeoTIFF、自有瓦片对象、服务端、OGC API 其余部分）已按优先级拆到 `TODO_cn.md` 待办表的新增行；WFS/WCS 目前由测试程序明确提示"计划中"，不会伪装成功。
- 排障要点见 AGENTS.md "OGC 网络地图服务（osgdb_ogc）" 一节（OSG_NOTICE 必须 `std::endl`、rapidxml 用破坏性解析、WMS 1.3.0 BBOX 轴序、GIBS 粗层矩阵外溢等）。

#### 更新说明（2026-12-12，ctest 骨架、TODO 复核与 NodeSelector 遮挡修复）
- **P0.2 自动化回归（40%）**：顶层 `CMakeLists.txt` 加 `ENABLE_TESTING()`，`tests/CMakeLists.txt` 新增
  `ADD_VERSE_TEST(<用例名> <目标> <标签> [参数...])`，自动设置 `LABELS`/`TIMEOUT`/`WORKING_DIRECTORY`
  并用 `ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:..."` 注入 OSG SDK 与三方 DLL 目录
  （Windows 下缺这条会 0xc0000135）。已注册并实测通过 8 例：`osgVerse_Test_OSM_Parser`、
  `osgVerse_Test_Compressing --advisor`、`osgVerse_Test_Node_Selector`、`osgVerse_Test_Plugins --ext
  {verse_ogc,verse_tms,verse_geojson,verse_pmtiles}`（smoke）与 `osgVerse_Test_OGC --service wms
  --dump-only`（net）。用法 `ctest -C Release -L smoke`；VS 多配置生成器不带 `-C` 时用例退化为
  NOT_AVAILABLE 且 `-L` 匹配不到（踩过一次）。CI 矩阵（编译器×平台）仍未接。
- **P1.0 NodeSelector 遮挡**：辅助根补 `Depth(ALWAYS, writeMask=false)` + 晚 render bin，见该行备注；
  新增 `tests/misc/node_selector_test.cpp` 锁定状态，`osgVerse_Viewer`/`osgVerse_SceneEditor` 已重新链接
  （`osgVersePipeline` 是静态库，改它必须重链所有引用它的可执行程序）。
- **TODO 复核**：三条已完成的条目从待办表移入「历史完成项」——MicroStation DGN（2026-12-03 已接通，
  `supportsExtension("dgn")` + `acceptsExtension` 分派 + `dgn → verse_bim` 别名）、EVSM/PCSS（PCSS 的
  blocker search 在 `shadowing.module.glsl`）、Forward 输出接入后处理（`Pipeline.cpp:1290-1292` 绑定
  `ExposureBuffer` + `ForwardExposureEnabled`，shader 侧 ACES）。前两条与代码不符的原因是 TODO 未跟进。
- 上游 `git fetch` 无新提交（本地领先 origin/master 1 个提交），无需 merge。

#### 更新说明（2026-12-12，GeoPackage 插件）
- 新增 `plugins/osgdb_gpkg`（`osgdb_verse_gpkg`）：sqlite3 只读打开 → `gpkg_contents` /
  `gpkg_geometry_columns` 定位要素表与几何列 → 解析 "GP" 头 + WKB（含 Z/M、EWKB SRID、包络）→
  拼 GeoJSON → 交给 `verse_geojson` 出图；EPSG:4326/CRS84 直通，EPSG:3857 转经纬度。
  `pipeline/Utilities.cpp` 注册 `gpkg → verse_gpkg` 别名，等宽于 shp/geojson 等矢量格式。
- 验证：`work/verify_gpkg.py` 用 Python stdlib 造夹具（cities/roads/areas/mercator_points 四表）
  并跑 7 个用例，全部通过；`osgVerse_Test_GPKG` 提供 `--expect-vertices/--expect-geodes/
  --expect-bounds` 断言，设置 `VERSE_GPKG_TEST_FILE` 后自动进 ctest（gpkg 标签）。
- 修过的真 bug：GeoJSON 的 geometry 字符串被初始化成 `"null"` 后又 append WKB 结果，生成
  `"geometry":null{...}` 的非法 JSON —— `verse_geojson` 静默丢弃整个集合，现象是"要素解码成功但
  场景为空"。顺带加了 `DumpJson=` 选项用于此类排障。

#### 更新说明（2026-12-12，PBR 贴图顺序与点云查询修复）
- **P2.0 osgdb_pbrlayout**：`applyToImageORM()` 用 GL_RGB32F 分配却按字节写入、且源/目标 stride 混用，
  ORM 贴图实际是垃圾数据；改为 8 位 RGB 目标 + 按各自 stride 拷贝全部 `range[1]` 个分量，未提供源的
  通道置 1.0。`parse()` 对奇数长度参数串加了边界判断。新增 `tests/misc/pbr_layout_test.cpp`（写入→按布局
  伪扩展名读回→断言 R/G/B 通道与全像素一致），覆盖"打包源 O1R1M1"与"分离源 O1,R1,M1"两种布局。
- **P3.1 modeling**：新增 `tests/misc/modeling_helpers_test.cpp`，覆盖 MathExpression 与 PointCloudQuery。
  顺带修了 PointCloudQuery 三个真实缺陷：KdTree `findNearest` 忽略 `knnSearch()` 返回值（按 maxResults
  遍历未初始化索引，越界）且返回平方距离；RTree `findNearest` 返回分支矩形平方距离、`NNSearch` 不剪枝
  使 maxDistance 失效、结果未排序；KdTree `radiusSearch` 未把半径平方化。两模式现已统一为"真实距离、
  按距离排序、遵守 maxDistance/maxResults"。
- ctest 用例增至 11 个（10 smoke + 1 net），另有一例按 `VERSE_GPKG_TEST_FILE` 条件注册。
- 随本次提交一并纳入工作区中已有的 `pipeline/Pipeline.h` 改动（`g_disableTextureBuffer` 的说明与声明）。

#### 本次审视说明（2026-11-17）
- 范围：原 93 条 TODO、当前工作区与最近提交、关键源码与测试目录、README/AGENTS/HELP 文档；以代码证据为主，未做全平台运行时回归。
- 排序：有缺漏/未修复条目按优先级 P0→P3 排列；复核后未见明显问题的历史完成项统一放到表格末尾。P0=阻断构建或主流程，P1=核心功能/稳定性缺失，P2=重要完善，P3=覆盖度与体验，"-"=保留项。
- 重要变更：合并原第 23/32 行重复条目；多条原标 100% 但代码证据不支持的条目已明确降级并在备注注明"原100%"；新增 vksplat/3DGS 训练、MLT、Earth AI、Terrarium、EXR/Lottie、PerfProfiler 等文档漏记项。
- 当前未提交改动：本次文档更新，以及 `pipeline/Utilities.cpp`（CORE 下禁用 lightmapper 的开关）；其余修复均已进历史提交。

#### 更新说明（2026-11-22）
- many_lights_test 新增 1-6 渲染模式切换（HUD 提示按键）：forward/deferred × 无灯/多灯 × 无GI/GI 六种组合运行时可切（也可 `--mode N` 无头指定）；模式 1/2 验证中发现 **forward 输出不经过色调映射**的架构缺口，已列为 P1 计划项。
- 光照计划重排（见 AGENTS.md "Screen-Space Lighting Effects"）：① velocity buffer + 时域重投影 → ② forward 输出接入后处理 → ③ SSGI 半分辨率 → ④ 二次弹射/弯曲法线 → ⑤ 点光源接触阴影 → ⑥ 探针 GI → ⑦ JSON 内嵌 shader 再生成。

#### 更新说明（2026-11-23）
- **SSAO/SSGI 时域累积实验已实现后回退**（每帧旋转采样 + std_temporal_accumulate + 半分辨率链）：用户实测闪烁不可接受且无可见质量收益。保留两件产物：GBuffer `VelocityBuffer` MRT + `PrevWorldToClip` 投递（TAA 重投影依赖）、SSGI tracer 萤火虫钳制（绝对亮度上限 4.0 + 8×滑动均值——无它则 16-tap 打到亮光池的尖峰经 bloom 变成亮色方块）。教训：时间滤波要不可见，历史权重须每帧每像素 ≥0.9 且无系统性拒绝。
- **TAA 投影 jitter 禁用**（它使 gbuffer/光照链交替帧整帧失效，深层根因未定位）；TAA 无 jitter 运行（静止 delta 0.000）。修复 velocity/PrevWorldToClip 投递后 TAA 历史重投影首次真正生效。
- **阴影边缘运动爬行**：新增 `--shadow-blur 世界单位`（Poisson PCF 盘按级联纹素换算 + 逐像素 IGN 旋转）。
- 阴影参考点采集修复（原从主相机子节点采集恒为空，改 setSceneDataNode(场景根)）；曝光亮度计剔除 GI（防曝光呼吸）；many_lights GI 运行时开关适配回退后的链。
- 光照计划更新（2026-11-24 完成度）：① ~~TAA jitter~~ **已根因定位**（washout = PreviousWorldToClip 投递缺失；修复后 jitter 稳定运行，但因 3×3 clamp 在 1 纹素细节上产生静态 shimmer，默认关，`--taa-jitter` 可开；彻底解法 = variance-clip 式滤波）→ ② ~~forward 输出接入后处理~~ **完成**（forward shader 采样曝光缓冲 + ACES；`ExposureController::setForwardExposureEnabled` 运行时开关，前向模式下自动关）→ ③ ~~模式切换历史重置~~ **完成**（`resetTAAHistory` + forward 曝光联动）→ ④ PCSS 自适应软阴影 **完成**（`--shadow-blur W` = 光源世界尺寸；blocker search + 距离自适应半影；遮挡测试须用固定小偏置而非平面斜率偏置，否则掠射面上找不到 blocker）→ ⑤ SSGI 增强（半分辨率+联合双边上采样可重评；二次弹射/弯曲法线；时间累积仅在满足硬约束时重试）→ ⑥ 点光源接触阴影 → ⑦ 探针 GI（DDGI）→ ⑧ JSON 内嵌 shader 再生成。
- TAA 历史管线修复（2026-11-24）：HistoryBufferCallback 每帧重绑乒乓纹理（原只在创建时绑定→固定读同一纹理、奇偶链失步）；默认 history size=1 是合法的单缓冲历史，勿改成 2 缓冲除非同时预创建两张纹理。

#### 更新说明（2026-11-24，valdrada 数字孪生）
- 新增 valdrada（NYC 城市级数字孪生，源码在 TODO/valdrada）渲染端移植计划，共 10 行，见 TODO列表新增块。架构调研结论：模拟核心是 JavaScript（Node 无头核心或 Electron 页面内），Python 只是 CARLA 风格 TCP 客户端；渲染引擎通过文档化协议 `valdrada.render/0`（docs/specs/render-protocol.md）接入，osgVerse 的角色 = 实现该协议的渲染器客户端（同 UE5 插件角色），模拟框架零改动。
- 第三方库评估：TCP 用已有 libhv；JSON 用已有 picojson；KTX2/basisu 纹理解码已有（LoadSceneGLTF 支持 KHR_texture_basisu）；蒙皮动画用已有 ozz。真正缺的代码能力：EXT_meshopt_compression 解码（meshoptimizer 库已有，未接入 GLTFReader）、EXT_mesh_gpu_instancing、CTL1 瓦片解析器、感知通道（semantic/instance/depth/labels）。USD 离线 take 读取选型 TinyUSDZ（无依赖、MIT，读 usda/usdc 足够），P3 可选。

#### 本次审视说明（2026-11-20）
- 范围：光照/屏幕空间效果（前向光照簇、SSAO 应用位置、法线编码、SSGI 初版）、shader 目录重组、AGENTS.md 测试经验补充；以 RTX 4080 桌面 GL2 兼容模式运行验证为主（1280×720 截图逐像素 A/B）。
- 已完成并验证：Forward 光照簇、SSAO 间接光遮蔽、八面体法线、SSGI 初版（回退链第一级）、shaders 目录 deferred//forward/ 重组。
- 光照系统后续计划按 AGENTS.md "Screen-Space Lighting Effects" 一节推进：velocity buffer + 时域重投影 → SSGI 半分辨率/多弹射 → 探针 GI 回退级 → 点光源接触阴影。

#### 更新说明（2026-12-07，分页数据库性能分析）
- 实测：GridFS 读取 10.5MB 瓦片 27ms；同一瓦片本地磁盘读 1.95s、MongoDB 读 1.63-1.90s → 瓶颈不在数据库，而在 osgb 反序列化 + KTX2(BasisU) 逐张 CPU 转码。
- 典型瓦片：13.4 万三角形、134 个 drawable、249 个唯一纹理文件（约 51MB KTX2）；单张 1024² 转码 5-50ms。OSG 默认仅 2 个数据库线程，一次视角变化排队数十个请求，末尾瓦片被计入 5 位数 ms。
- 本表新增 P1.0-P3.0 分页性能任务；原始 v4 数据与 MongoDB 测试库保留用于 A/B。

#### 更新说明（2026-12-07，点云插件首批）
- 新增 `plugins/osgdb_points`（用户批准的新插件）：从 `TODO/PclIO`（MIT）移植首批格式为 C++14，LAS/LAZ 复用 `3rdparty/laszip`；读取 LAS/LAZ、XYZ、PTS、PLY（ASCII/大小端二进制）、PCD（ASCII/binary/binary_compressed LZF），写出 LAS、LAZ、XYZ、PTS、JSON，后续第一批补写又加入 PLY/PCD/EdgeWise/SBF/PinPoint；统一用伪扩展名 `verse_points`。`pipeline/Utilities.cpp` 增加 las/laz/xyz/asc/txt/csv/pts/pcd → `verse_points` 别名；`osgdb_ept` 移除 las/laz 注册，其内部 `.eptile` 数据仍走 LASzip。
- 验证：compat 编译通过，`osgdb_verse_ept`/`osgVersePipeline` 回归编译通过；`work/verify_points.ps1` 6 种读样本 + 5 种写格式 + LAS/LAZ 回读（3 点/颜色一致）全通过。laszip 两个坑：零初始化 header 交给 `laszip_set_header` 会在 `laszip_open_writer` 崩溃（改用内部 header 指针）；`laszip_update_inventory` 会把头部点数覆写为 1（已移除）。
- 剩余 PclIO 格式（E57/ReCap/Leica/FARO/PinPoint/EdgeWise/SBF/CC BIN/PTG/3D Tiles）转为新 TODO 行；`osgdb_ept`/`osgdb_potree` 保持原样，不再重复注册 EPT/Potree 格式。

#### 更新说明（2026-12-09，点云插件第二批）
- 在 `plugins/osgdb_points` 完成 ReCap（`.rcs`/`.rcp`）、Leica（老式 `.lgs`/`.lgsx`/`.ptg`）、FARO（`.fls` OLE2 与工程目录、gzip/delta 半平面）、PinPoint（`.srf`/`.smf` 清单 + packed/table 通道 + Snappy）、EdgeWise（`.c3db`/`.c3ptx`）、SBF、CC BIN；新增 `PclSupport` 统一 SafePath、ZIP/DEFLATE/gzip、zstd、Snappy 辅助，`pipeline/Utilities.cpp` 注册第二批扩展名别名。E57 与 3D Tiles 按用户要求留到下一步。
- 验证：compat 下 `osgdb_verse_points`/`osgVersePipeline`/`osgVerseReaderWriter` 编译通过；`work/verify_points_batch2.py` 12/12 合成用例读回通过（含 RCS/RCP 变换、PTG 矩阵、老式 LGS 体素中心、LGSx 平面与 v22 解码路径、SBF 全局变换、CC BIN 八面体法线、FARO OLE2 与目录布局、PinPoint Snappy 通道）；第一批 `work/verify_points.ps1` 回归通过。

#### 更新说明（2026-12-09，点云插件第一批写出补完）
- 在 `plugins/osgdb_points` 完成 PLY（`PlyFormat=ascii|binary_little_endian|binary_big_endian`）、PCD（`PcdFormat=ascii|binary`）、EdgeWise（`.c3ptx` 分簇二进制与 `.c3db` 文本索引）、SBF（`.sbf` 伴随头 + `.sbf.data` 大端二进制）、PinPoint（`.srf`/`.smf` 清单 + 旧式命名通道表）写出。EdgeWise 按空间簇写入但保持首个点出现的簇顺序与原有点序；SBF 按字段需要自动写出 Intensity/RGB/Normal 标量通道。
- 修复第二批遗留的 SBF 端序 bug：`SbfHeader::bigEndian` 被直接传给签名为 `littleEndian` 的 `readF32`，使大端文件按小端解码；读侧改为传 `!bigEndian`。此前 `verify_points_batch2.py` 只检查点数，未发现坐标/颜色错误。
- 验证：`work/verify_points.ps1` 扩展为 12 种写出格式，PLY/PCD/EdgeWise/SBF/PinPoint 回读均 3 点且坐标顺序与源样本一致；`work/verify_points_batch2.py` 仍 12/12。compat 下 `osgdb_verse_points` 编译通过，DLL 已部署到 `verse-build`/`osg-build` 两处插件目录。

#### 更新说明（2026-12-09，E57 与全景读取）
- 在 `plugins/osgdb_points` 完成 ASTM E57 读取（`PclReadE57.cpp`）：48 字节头、1024 字节分页与 CRC-32C、受限 XML（禁 DTD/ENTITY）、Data3D 的 Cartesian/Spherical 位包流、8/16/32 位颜色/强度与有效性标志；不引入 `libE57Format`，不新建 `mini_e57` 目录。`pipeline/Utilities.cpp` 注册 `e57` → `verse_points` 别名，插件同时注册真实 `e57` 扩展名。
- FARO FLS 的 `Color0` 平面现在与 E57 `images2D` 的 JPEG/PNG blob 一起转成内朝球面：图像贴到 `Texture2D`，位姿用 `MatrixTransform`，并在几何体 `StateSet` 写入 `VersePanoramaId/Projection/ImageType/Position/Quaternion` 五个 user value；球半径可用 `PanoramaRadius=<v>` 调整（默认 1）。`buildScene` 根节点因此改为 `osg::Group`，支持"仅全景、无点"的文件。
- 验证：compat 下 `osgdb_verse_points`/`osgVersePipeline` 编译通过，DLL 已部署到两处插件目录；`work/verify_points_batch2.py` 扩展为 13/13 合成用例，新增 E57 三点 + PNG 全景读回及 FARO `Color0` 全景元数据断言；第一批 `work/verify_points.ps1` 写出/回读回归仍全部通过。

#### 更新说明（2026-12-12，真实样本补测）
- 从 Autodesk ReCap 教程、Leica Cyclone 3DR 和 EdgeWise 样例补齐真实数据：RCS 91742 点、RCP 20475691 点、EdgeWise c3DB 958600 点/c3ptx 23960 点均读通；清单见 `work/point_files/manifest.json`（35 个样本，32 通过）。
- libe57 的 13 个 E57 样本全部通过：bunnyFloat/bunnyInt19、pumpACartesian、pumpASpherical、RowColumnIndex（含 NoInvalidPoints/3ReturnIndex）、GroupByLine、Extensions；`pumpAVisualReferenceImage` 155186 点并成功生成 1 个 3072×2304 JPEG 全景，`VersePanoramaId` 使用 E57 guid。新增 E57 位包 ScaledInteger（19/21/24-bit）与 bit-packed 有效性标志解码。
- 失败但已定位：新版 FARO FLS（117MB，`Scans/1/Dist0` + `.hls`、无 `Params`）gzip 流超出当前 inflate 限制；LGSx（86MB `CloneLGSx` 与 1.5GB `Iglesia` 2024.1）报点块属性长度不匹配。PTG/SBF/SRF/SMF 未找到可下载公共样本，继续用合成夹具。
- 修复 PLY 头部 `ply ` 尾随空格检测（`PclRead.cpp`/`PclReadPly.cpp`），`simple_text.ply` 回读 3 点；`verify_points_batch2.py` 13/13、`verify_points.ps1` 全部写出回读通过。

#### 更新说明（2026-12-08，Valdrada 近平面与斑马线）
- **近距离地面裁切**：根因不是单次相机投影，而是管线的全局 near/far 每帧重算并覆盖 stage 投影；旧 near/far ratio 在低机位把近平面推到十几米，前景地面被直线切掉。修复在 `setupStandardPipeline()` 之前给主相机装 `MinimumNearClamp`，由 `DeferredRenderCallback` 在每帧全局计算里保留最小 near；默认 0.05 m，`--near-plane N` 可调，`--near-plane 0` 复现旧行为。A/B 机位公园低视角（eye z=8）：新行为地面连续到底，旧行为画面下部出现笔直切断线并露出底面。
- **路口白色网格**：数据集本身已把斑马线烘焙进地面 soup；`makeGroundProps()` 又按道路边界生成一套程序化斑马线，多节点/多方向叠加后与烘焙线组成白色网格。修复默认不再生成程序化斑马线，仅保留树池；旧层移入显式 A/B 开关 `--synthetic-crosswalks`。街口对照：默认只显示原有平行斑马线，开关打开可复现叠加网格。
- **工程规则**：Git commit message 必须使用英文，禁止中文。历史中文提交信息已在本地历史中改写为英文；远端若仍为旧信息，需要用户授权后 force push。规则同步写入 `AGENTS.md`。

#### 更新说明（2026-12-09，Valdrada 静态场景整体审计）
- 审计结论：静态几何与材质主体已完整落地（22 类地面材质、地形/建筑/家具/树池/道路中心线、AO/铺装/草土斑块/沥青配方/微起伏/积水、水面、30 座桥、51 条高架轨道、59 条地标、中央公园、近景 3532 + 远景 261 瓦片分页）。剩余主要是分页近/远重叠、桥梁/高架/地标精确 spec 与高保真 LOD、道路语义查漏、夜景/天气/环境时钟和仿真协议/感知通道。
- 顺手修复：①路网图节点 `out` 曾混入瓦片内局部 edge id，合并时又追加全局 id，导致每条边出链翻倍；已改为只由全局管理器在 id 重映射后填充，验证 372 边 → 744 out-links（2/边）；②单瓦片加载失败、无瓦片加载/无 stub 三处补 `printValdradaDataHint()`；③下载指引补 PowerShell `Move-Item`；④新增 `--pager-max-lod N`（默认 600）；⑤修 `ctlBWin()` 中 `s>14.5` 不可达分支、`far_` 宏观瓦片日志前缀、AGENT 注释漏 `--agent`、JSON `true/false/null` 字面量越界读保护。compat_x64 三目标构建通过，运行时日志 0 GL/VAO/shader 错误。
- 计划原则：先修数据正确性与分页/LOD，再补道路语义和环境系统，最后做协议/动态 Actor/感知；所有静态场景改动继续保留 A/B 开关与截图验证。
- 优先级重排：`P<优先级>.<工作量>` 的第二位按 0≈10 行、1≈50-100 行、2≈200-400 行、3≈500-800 行、4≈1000 行、5≈1000 行以上填写；此前把第二位当顺序递增的写法已纠正（协议客户端/负载集/CTL1 主插件保持 P1.4/P1.4/P1.5，因为确属千行级）；顺带把四条越界工作量编号的点云行按实际规模归一为 `P2.1/P2.2/P2.3/P2.5`。

#### 更新说明（2026-12-10，Valdrada 默认视角与 NM24 遮罩）
- **默认视角与视锥**：`valdrada_main.cpp` 默认瓦片从 `(6,8)` 改为 `(1,5)`，默认眼位为瓦片中心上方 80m、朝北看 500m，直接写主相机视矩阵避免首帧 identity；初始视锥 FOV 66、near 0.4、far 22000，并使用 `setNearFarRatio()`。曾加入 `ValdradaFrustumClamp` 按眼高动态抬 near，但 2026-12-11 已确认它是黑屏根因并移除，后续由 OSG 每帧重算 near/far；A/B 仅保留 `--old-home` / `--fov` / `--near-plane` / `--far-plane` / `--home-altitude` / `--home-distance`。最终日志为 `[Valdrada] initial frustum: fov = 66, near = 0.4, far = 22000`。
- **分页近/远重叠**：新增 128×128 near-tile 占用图（512m/texel，覆盖 x/y [-32768,32768]），`TileRangeHandler` 每帧按已加载 near stub 标记/清空并上传；`Ctl1ShaderManager` 的 `DETAIL_FAR_MASK` 变体给 `far_city`/`far_ground` 注入世界坐标片元丢弃，做到分页卸载后 far 几何自动恢复。`--no-far-mask` 关闭；`--eager` 仍走原 CPU `filterFarGeode()`。单轮同机位 A/B 中开遮罩纹理完整、关遮罩出现黑色远景遮挡，证明遮罩机制生效。
- **诊断开关与后续结论**：`--no-near-tiles` / `--no-macro-tiles` 曾用于分离两层瓦片；黑带在任一层单独渲染时仍可出现，且关阴影、关 SSAO、关曝光、关电影调色、关 CTL1 自定义 shader、全局/远城市法线翻转、far-city 白贴图均未消除，这些临时开关和无效改动已全部撤回。该现象最终定位为自定义 near/far 投影回调与 deferred 矩阵记录不一致，而非 pager 加载时序或瓦片覆盖边界；根因、修复与验证见 2026-12-11 更新。
- 验证：compat_x64 的 `osgdb_verse_terrain`、`osgVerseReaderWriter`、`osgVerse_Valdrada` 编译通过；DLL 部署到 `verse-build`/`osg-build` 两套 SDK 目录；多轮 agent 运行 exit=0，无 GL/VAO/shader 编译错误。运行时需把 `Dependencies/x64/msvc18/bin` 放进 PATH，否则新版 ReaderWriter 因 `SDL3.dll`/`draco.dll` 启动失败。

#### 更新说明（2026-12-11，Valdrada 黑屏根因与最终修复）
- **根因**：`ValdradaFrustumClamp` 自定义投影回调在每帧 near/far 重算中与管线记录的 GBuffer/deferred 矩阵不一致：临时打点显示计算 near/far 为 `5 / 65365.4`，而记录的 GBuffer 矩阵仍是 `0.4 / 22000`；GBuffer 的 albedo/normal 正常，光照重建与深度不一致，前景出现大面积黑色剪影/条带。遮罩开/关、近/远瓦片单独渲染都能复现，故不是瓦片几何、阴影、SSAO、曝光或调色问题。
- **最终修复**：从 `valdrada_main.cpp` 移除 `ValdradaFrustumClamp`，保留初始 FOV 66、near 0.4、far 22000 与 `setNearFarRatio()`，把每帧 near/far 交回 OSG 管理；日志改为 `[Valdrada] initial frustum: fov = 66, near = 0.4, far = 22000`。`--no-frustum-clamp`、GBuffer 矩阵/near-far 打点与 shader 诊断输出均已撤回，不保留临时开关。
- **分页重叠**：`DETAIL_FAR_MASK` 与 128×128 near-tile 占用图保留，`--no-far-mask` 作为 A/B，`--eager` 仍走原 CPU `filterFarGeode()`。关遮罩截图中建筑立面/屋顶出现暗色重面，说明遮罩对近/远瓦片重叠仍然必要，不能删除。
- **验证**：compat_x64 三目标构建与 `git -c core.whitespace=cr-at-eol --no-pager diff --check` 通过；`work/final_default1_0000.png`、`work/final_default2_0000.png`、`work/final_default3_0000.png`、`work/final_far_0000.png`、`work/final_street_0000.png` 均显示完整城市/建筑/地面纹理且无大面积黑前景或黑带；`work/final_nomask_0000.png` 保留暗色重叠对照。对应表格中的分页重叠项收敛为 100%。

#### 更新说明（2026-12-12，Valdrada 道路语义查漏与中心线去重）
- **烘焙覆盖审计**：对照 `client/tools/pipeline/compile.mjs` 和真实 CTL1 段确认，编译器已在所有可通行 `rclass <= 2` 支路烘焙斑马线，非信号路口同样有覆盖；非信号 local/local 路口约 40% 使用两条横线，其余使用连续条纹。停止线只属于信号进口和 T 形路口主干，车道箭头、`BUS ONLY`、停车线、自行车道/绿漆、`warn`/`warnIron` 板均已烘焙。扫描 2468 块含非信号节点的瓦片，全部存在 `paintW`；样本 `t_2_5` 预期 15/15 支路覆盖，`t_1_6` 为 8/8。`t_3_4`、`t_4_3` 等候选缺失均为编译器主动跳过的双节点短连接、边界支路或近邻路口区，不是数据缺口。
- **默认中心线去重**：`Ctl1Tile.cpp` 的 `makeRoads()` 是旧的近似中心线层，忽略单行道、`mouthA/B`、停止线和烘焙车道线，默认会在单行道上画黄线并使黄线穿过路口、覆盖白色标线。现在 `Ctl1ShaderManager::_roadsEnabled` 默认关闭，烘焙语义层作为唯一默认来源；`--synthetic-centrelines` 显式恢复旧层用于 A/B，`--no-roads` 仍可强制关闭，日志为 `[Valdrada] synthetic centre-lines = on/off`。
- **验证**：compat_x64 的 `osgdb_verse_terrain`、`osgVerseReaderWriter`、`osgVerse_Valdrada` 构建通过并部署。Main St 非信号 T 形路口 45m 俯视 A/B：新默认对旧 `--no-roads` 平均像素差 `0.226`，新 `--synthetic-centrelines` 对旧默认 `0.257`（均为重复运行噪声量级），默认对合成层 `0.429`。`work/road_sem_final_default_0000.png`、`work/road_sem_final_synthetic_0000.png`、`work/road_sem_city_default_0000.png` 目检正常，日志 0 GL/VAO/shader 错误，默认城市启动纹理完整。

#### 更新说明（2026-12-09，静态场景 TODO 三项收尾）
- **路网图卸载生命周期**：`valdrada_main.cpp` 的瓦片 stub 改为 `RoadGraphTileStub`，覆写 `removeExpiredChildren()` 并在瓦片过期时调用 `Ctl1RoadGraphManager::removeSegment(tileId)`；stub 的最小过期时间/帧数设为 0。管理器保存每块瓦片的节点快照，卸载后重建边、节点、出链和 signal，不再留下孤立节点或陈旧节点状态。`--no-roadgraph-unload` 复现旧行为；180 帧 + `--pager-max-lod 10` 的 pager 往返中默认触发 33 次卸载、最终 `edges=137/nodes=194/outLinks=274/signals=36`，旧行为 0 次卸载且为 `edges=366/nodes=544/outLinks=732/signals=106`。
- **CTL1 shader 一致性收尾**：删除从未单独启用的 `DETAIL_WHEEL/RUBBER/OIL/CRACK`，道路历史细节合并为单一 `DETAIL_ALL`；POM 重采样 UV 通过函数级 `ctlUseUV` 传给高度梯度 bump，不再被常量法线覆盖，新增 `--no-pom-normal` A/B；冒烟测试不再注入未声明的材质 uniform；retrofit 白名单改为跳过所有 `valdrada_*` 程序化网格。斜俯瞰 A/B `changed>8=344476 mean=8.172 max=197`，街景 `148745/4.166/107`，目检无花斑/高光异常。
- **高架轨道分块 LOD**：`valdrada_elevated.cpp` 改为按 256m 单元拆分 51 条轨道/637 个桥墩，每块建详细与简化两份几何，用局部 `osg::LOD` 在 640m 切换；125th St 拱架保持独立完整几何。日志为 57 块、`detailTris=88990`、`coarseTris=21228`；`--no-elevated-lod` 恢复单网格旧行为。近景截图差分 `0.000`（切换前一致），远景 `changed>8=54037 mean=1.684 max=613`，目检无断裂/空洞。
- 验证：compat_x64 三个目标构建通过；上述 A/B 共 12 次运行全部 exit=0，日志中 GL/VAO/shader 错误计数为 0。

#### 更新说明（2026-12-17，嵌入 nanousd 与 osgdb_verse_usd 插件）
- **库移植**：将 `omniverse-labs-ovdnext-v0.2.21/projects/nanousd-labs/nanousd` 的 `include/`、`src/` 与 LICENSE/NOTICE 复制到 `3rdparty/nanousd`（约 36.6k 行 C++17，1.7MB，无外部依赖，仅 stdlib + 平台 API；Apache-2.0 与 osgVerse MIT 兼容，内含 MIT 的 `unordered_dense.h`）。在 `3rdparty/CMakeLists.txt` 中按 `VERSE_SUPPORT_CPP17` 条件加入 `osgVerseDependency`，静态嵌入使用 `NANOUSD_STATIC`（导出宏置空）与 `NANOUSD_EMBEDDED_BACKEND`（`nanousdapi.cpp` 直接获取同档案内 `nanousd_create_backend_v1()` 的 vtable，不再依赖 `dlopen`/`LoadLibrary`），Windows 链接 `psapi`。
- **插件**：新增 `plugins/osgdb_usd`（目标 `osgdb_verse_usd`，扩展名 `usd/usda/usdc/usdz` + 伪扩展名 `verse_usd`，`pipeline/Utilities.cpp` 为 `usd/usda/usdc/usdz` 增加 `verse_usd` 别名）。读取参考 `nanousd-opengl-renderer`：flat prim 遍历 + 层级 Xform/MatrixTransform，Mesh（多边扇三角化、faceVarying 法线/UV 去重展开）、隐式几何 Sphere/Cylinder/Capsule/Cube/Cone、Points、BasisCurves、UsdPreviewSurface 材质与 UsdUVTexture 连接（diffuse/normal/emissive/ORM 通道合并、USDZ 内嵌资源解码）、常见 Light；保留可扩展 schema 机制：`USDSchemaRegistry` 先按类型名精确匹配，再按优先级用 `nanousd_isa`/`nanousd_hasapi` 派发，并可通过 `registerBuilder` 与 `registerSchemaJSON`（`nanousd_register_schemas_json`）接入新方案。写出将 OSG 节点树（Xform/Geode/Geometry/StateSet 材质）转换为 nanousd stage 并保存 usda/usdc/usdz（支持 stream 写 usda；.usd 默认 ascii，`Mode=binary` 可写 usdc）；UV 顶点属性与贴图连线因当前 C API 缺少 vec2 数组 setter/连接写接口暂未写出。
- **C++14 兼容策略**：nanousd 的 C++17 特性遍布 34 个源文件（`std::string_view` 159 处、`std::optional` 62 处，另有结构化绑定/if constexpr/std::filesystem/shared_mutex 及随库 bundled `unordered_dense.h`），移植到 C++14 需改 20+ 文件、250+ 调用点，成本与维护风险都高；因此选择在 `VERSE_SUPPORT_CPP17=OFF` 时整体关闭 nanousd 源文件、插件目标、静态插件注册与 `psapi` 链接（`USE_VERSE_USD_PLUGIN()` 为空），与 EnTT 等 C++17 组件一致。
- **测试资源**：新增 `assets/models/USDPBRMaterials.usda`（54KB，5 个 UsdPreviewSurface 金属/电介质球，含内部引用与 PBR 材质参数），README Assets 已注明，可直接用于 `osgdb_verse_usd` 测试。
- **文档**：同步 README.md（插件介绍与选项、Assets）、AGENTS.md（3rdparty 说明、插件目录）、THIRDPARTY_LICENSES.md（nanousd、unordered_dense）、TODO_cn.md（TinyUSDZ 行备注）。
- **验证**：`build/verse_core` Release 构建 `osgdb_verse_usd` 通过；用 `osgconv -e verse_usd` 验证：读取新 `assets/models/USDPBRMaterials.usda`（5 个几何/5 个材质）及 renderer `test_cube.usda`（Y-up 自动转 Z-up、faceVarying 法线展开）、自建混合场景 `mixed.usda`（变换、Mesh、Sphere/Cube/Cylinder/Capsule/Cone、UsdPreviewSurface 材质）、带贴图连接场景（diffuse + roughness/metallic ORM 合并）；写出 `out.usda`/`out.usdc`/`out.usdz` 并二次读回为 OSGT 成功（USDZ 读回 19.7KB，USDC 读回 14.3KB）；`osgVerse_Test_Plugins --ext verse_usd` 可加载插件并返回类名；`assets/models/USDPBRMaterials.usda` 可正常读入 5 个几何与 5 个材质；`VERSE_SUPPORT_CPP17=OFF` 的 CMake 配置确认 `osgdb_verse_usd` 被跳过且 nanousd 源文件不进入 `osgVerseDependency`。未运行全量 ctest / 全平台回归。

## 历史完成项（未做运行时回归）

| 模块 | 所属库 | 类型 | 完成情况 | 优先级 | 具体内容描述 | 备注 |
|---|---|---|---|---|---|---|
| 插件 | osgdb_verse_usd, 3rdparty/nanousd | 新增 | 100% | - | 嵌入 nanousd USD 数据层并新增 osgdb_verse_usd 读写插件（含可扩展 Schema 注册机制） | 已完成（2026-12-17）：见上方更新说明；构建/读写往返/材质贴图/插件加载已实测，UV 写出与贴图连接写出留待扩展 |
| 插件 | osgdb_pbrlayout | 除虫 | 100% | - | 伪插件自动替换 PBR 贴图顺序 | 已完成（2026-12-12）：① `applyToImageORM()` 原来把 GL_RGB32F 图像当字节数组写，且源/目标步长混用（源 RGBA 4 分量、目标 RGB），实际产出垃圾；现改为 8 位 RGB8 目标、按各自 stride 拷贝 `range[1]` 个分量（不再只取 1 个），未提供源的通道留 1.0（glTF 缺省值），非 8 位源跳过并告警；② `parse()` 循环条件改 `j + 1 < p.length()`，奇数长度参数串不再读终止符。新增 `tests/misc/pbr_layout_test.cpp`：写入带纹理的场景 → 经 `xxx.osgb.O1R1M1.pbrlayout` / `O1,R1,M1` 读回，断言 unit-3 ORM 为 8 位 RGB 且 R/G/B = O/R/M，两种布局（打包源与分离源）与全像素一致性均通过 |
| 例程 | modeling | 新增 | 100% | - | MathExpression 数学表达式解析求值测试 | 已完成（2026-12-12）：`tests/misc/modeling_helpers_test.cpp` 覆盖运算优先级、变量代入（按引用绑定的变量改值后生效）、sqrt/sin/cos、非法表达式返回 ok=false |
| 例程 | modeling | 新增 | 100% | - | PointCloudQuery 点云查询测试 | 已完成（2026-12-12）：`tests/misc/modeling_helpers_test.cpp` 覆盖 RTree / KdTree 两模式的 findNearest（排序、maxDistance、maxResults）、findInRadius、findInPolytope。修了两处真 bug：① KdTree 的 findNearest 忽略 `knnSearch()` 返回值、按 maxResults 遍历未初始化索引（越界读），且返回的是平方距离；② RTree 的 findNearest 返回分支矩形间的平方距离、NNSearch 不剪枝导致 maxDistance 形同虚设、结果未排序——现两模式统一返回真实距离、按距离排序并遵守 maxResults；③ KdTree 的 radiusSearch 改传 radius²（nanoflann 用平方距离） |
| 插件 | osgdb_bim | 除虫 | 100% | - | 打通 MicroStation DGN 读取 | 2026-12-12 复核：`ReaderWriterBIM` 已 `supportsExtension("dgn")` 并在 `acceptsExtension` 中分派（V8 复合文件 / 旧 V7 ISFF），`pipeline/Utilities.cpp` 也注册了 `dgn → verse_bim` 别名，原 TODO 描述的缺口不存在 |
| 渲染 | pipeline | 优化 | 100% | - | ShadowModule 支持 EVSM/PCSS 软阴影 | EVSM 与 blur 链早已实现；PCSS 已完成（2026-11-24）：`shadowing.module.glsl` 的 `ShadowPoissonRadius` 分支做 blocker search（8 tap + IGN 旋转）并按 blocker-接收者距离张开采样盘，`--shadow-blur W` 即光源世界尺寸，级联光空间深度为 NDC[-1,1]，距离换算用 |ndc差|*range/2 |
| 渲染 | pipeline | 新增 | 100% | - | Forward 输出接入后处理链（色调映射/曝光） | 已完成（2026-11-24）：`Pipeline.cpp:1290-1292` 给 forward StateSet 绑定 `ExposureBuffer` 并置 `ForwardExposureEnabled=1`，`assets/shaders/forward/std_forward_render.frag.glsl:190-198` 按 log2 曝光 + ACES 输出，与 deferred 亮度可比；`ExposureController::setForwardExposureEnabled` 提供运行时开关 |
| 渲染 | pipeline | 优化 | 100% | - | Forward 渲染路径接入光照簇（与 deferred 共享 LightCluster） | P1；`std_forward_render.frag.glsl` 新增 `VERSE_LIGHT_CLUSTER` 分支与 `getClusterIndex()`，`LightModule::applyToStateSet()` 返回下一可用纹理单元；many_lights/forward_pbr A/B 验证与基线差异仅 HUD 文本与容差噪声 |
| 渲染 | pipeline | 优化 | 100% | - | SSAO 应用位置审查：只遮蔽间接光 | P1；漫反射 `min(materialAO, SSAO)`、镜面 GTSO（Jimenez 2016）；A/B 与 HEAD 基线几乎逐像素一致（5/1,024,000 像素），负向对照 116,576 像素证明测试敏感 |
| 渲染 | pipeline | 优化 | 100% | - | GBuffer 法线八面体编码 | P1；新增 `normal_encoding.module.glsl` 共享模块，GBuffer/lighting/shadow combine/forward 全链路同步 |
| 渲染 | pipeline | 新增 | 100% | - | SSGI 单弹射初版（间接光回退链第一级） | P1；`std_ssgi(+_blur).frag.glsl`：SSDO 风格 16 采样，输出 rgb=辐亮度×覆盖率（预乘）、a=覆盖率；lighting ambient 拆 3 MRT（Color/IblAmbient/IblSpecular）；tonemapping 合成 `ssgi.rgb + (1-覆盖率)×IBL 漫反射`；曝光计量同步纳入；`GIRadius<=0` 默认屏幕空间半径（40px）适配任意场景尺度； GLES2 与 debugShadowCombination 跳过；质量优化见下 |
| 渲染 | pipeline | 优化 | 100% | - | assets/shaders 目录整理：deferred/ 与 forward/ 子目录 | P2；27 个延迟阶段 shader 入 deferred/、3 个 forward shader 入 forward/，共享模块（common_quad/IBL 预计算/skybox）留根；子目录 include 改 `../` 相对路径（OSG glsl 插件按包含文件所在目录解析，裸文件名会找不到）；全部 C++ 加载点同步后五个测试程序验证通过 |
| 渲染 | pipeline | 新增 | 100% | - | many_lights_test 六模式交互切换（HUD 提示按 1-6） | P1；1=forward+无灯+无GI，2=forward+多灯+无GI，3=deferred+无灯+无GI，4=deferred+多灯+无GI，5=deferred+无灯+GI，6=deferred+多灯+GI；灯光瞬时开关=置零 LightDrawable 颜色（nodeMask 摘除会被 LightGlobalManager 的 cull 回调/prune 延迟数帧，不可用）、GI=stage 相机 nodeMask + 消费端重绑零纹理、forward=FORWARD_SCENE_MASK + createForwardStateSet；六模式截图 + 按键注入验证（key3 ≈ mode3，avg 1.149）均符合预期；支持 `--mode N` 无头驱动 |
| 数据读写 | readerwriter | 优化 | 100% | - | LoadSceneGLTF 支持 EXT_meshopt_compression（cell.glb 必选项），读写双向 | P1；已完成（2026-11-26）：读侧 LoaderGLTF::decodeMeshoptBufferView 解析 bufferView.extensions（buffer/byteOffset/byteLength/count/byteStride/mode/filter），ATTRIBUTES→decodeVertexBuffer、TRIANGLES→decodeIndexBuffer、INDICES→decodeIndexSequence，含 OCT/QUAT/EXP/COLOR filter；写侧 GltfSceneWriter::compressMeshoptView 裸 meshopt 编码（无长度前缀）+ extensionsUsed 声明，options key `MeshOptCompression=1` 开启；GLB 往返验证通过（work/test_gltf_meshopt.cpp）。处理器层与 MeshOptGeometry wrapper 见 2026-11-24 说明 |
| 数据读写 | readerwriter | 新增 | 100% | - | LoadSceneGLTF 支持 EXT_mesh_gpu_instancing（cell 原型库实例化） | P1；已完成（2026-11-26/27）：applyMeshInstancing 读 TRANSLATION/ROTATION/SCALE accessor → vertex attrib 槽位 4/5/7（BIND_PER_VERTEX）+ VertexAttribDivisor(1) + setNumInstances + StateSet::setDefine("VERSE_INSTANCING")，并按实例变换 setInitialBound 扩张包围盒（否则两侧实例被视锥裁切）；属性命名遵循 osg_ 前缀：osg_InstanceTranslation(=4)/osg_InstanceRotation(=5)/osg_InstanceScale(=7)，在 Pipeline::applyDefaultStageData 创建 ScriptableProgram 处与 ShaderLibrary::updateProgram 处均 addBindAttribLocation；gbuffer/shadow_cast/forward 三个 vertex shader 加 #ifdef VERSE_INSTANCING 的四元数旋转+缩放+平移（法线同步旋转）。GLCore 下 Pipeline 开启 aliasing 后调用 resetVertexAttributeAlias(false) 改非紧凑布局，避免 osg_MultiTexCoord1/2/4 抢占槽位 4/5/7；addBindAttribLocation 需覆盖全部 4 处自建 Program（Pipeline::applyDefaultStageData、Pipeline::createForwardStateSet、ShadowModule::createShadowCasters、ShaderLibrary::updateProgram）。GLCore 下 divisor 属 VAO 状态，VertexAttribDivisor StateAttribute 在 VAO 绑定前 apply 会报 Invalid VAO bound 且失效，改用 InstanceDivisorCallback（osg::Drawable::DrawCallback，在 VAO 绑定后 set/reset divisor）。构建坑：MSBuild 增量链接会静默不更新 DLL，须删目标产物强制完全链接；且 LoadSceneGLTF.cpp 编进 osgVerseReaderWriter.dll（不是 osgdb_verse_gltf.dll），sdk 安装时两者都要复制。compat 与 core 双平台截图验证均能看到 3 个按实例变换的 quad；日志坑：Found GLTF extensions 与 EXT_mesh_gpu_instancing 均为 OSG_INFO，需 OSG_NOTIFY_LEVEL=INFO |
| 编译 |  | 新增 | 100% | - | 支持 Static 编译流程 | 选项联动与静态插件注册机制齐全 |
| 编译 |  | 新增 | 100% | - | 支持 MinGW 编译流程 | CMake 与 Setup.sh 分支齐备 |
| 编译 |  | 新增 | 100% | - | 解决 ept 插件和 laszip 的 Ubuntu 编译问题 |  |
| 编译 |  | 新增 | 100% | - | 支持摩尔线程、景嘉微、Quadro、树莓派、RISC-V 编译和测试运行 |  |
| 编译 |  | 新增 | 100% | - | 支持 Emscripten / WebAssembly 编译流程并输出浏览器端 | 仅 earth_demo 子目录未启用，不影响主流程 |
| 编译 |  | 新增 | 100% | - | 通过 Emscripten 支持 WebGL1/2 接口 |  |
| 编译 |  | 除虫 | 100% | - | VS2017 下 MLT 三处编译错误：Layer 移动构造、std::tuple 缺失、is_signed_v 默认实参 ICE | 已在 aa8ebcd4 修复并经 cl.exe 全翻译单元验证 |
| 编译 |  | 除虫 | 100% | - | VS2015 / Windows lottie 插件 / headless SDL 等近期构建修复 | 见 c934e3a7、2b3b5dee、389b040e |
| 编译 | 3rdparty/thorvg | 除虫 | 100% | - | VS2017 构建 verse_core 时 tvgStr.cpp:99 的 NAN 表达式报 C2143 | 已用 `std::numeric_limits<float>::quiet_NaN()/infinity()` 替换 C 宏，`osgVerseDependency` 与 `osgVersePipeline` 均构建通过 |
| 编译/渲染 |  | 新增 | 100% | - | 支持 Angel 并通过自定义方式切换不同底层（DX/Vulkan） |  |
| 渲染 | pipeline | 优化 | 100% | - | 不用 NodeMask 管理 Deferred 场景 |  |
| 渲染 | pipeline | 除虫 | 100% | - | 低帧率下 Deferred 比 Forward 慢一拍 |  |
| 渲染 | pipeline | 除虫 | 100% | - | 加入自定义管线后全屏/窗口切换阴影与场景显示错误 |  |
| 渲染 | pipeline | 除虫 | 100% | - | OSG 3.1.1 Texture2DArray 渲染报错 |  |
| 渲染 | pipeline | 除虫 | 100% | - | OSG 3.1.1 缩放窗口后多层阴影 resize 问题 |  |
| 渲染 | pipeline | 除虫 | 100% | - | 摩尔 S50/S80 上延迟与非延迟场景深度融合错误 |  |
| 渲染 | pipeline | 优化 | 100% | - | 后处理 Bloom 模糊方法锯齿问题 | 新发现的小物件 Bloom 噪声另立行跟踪 |
| 渲染 | pipeline | 新增 | 100% | - | PBR 透明体前向光照通路 | 完整非 MRT GBuffer 另立行跟踪 |
| 渲染 | pipeline | 优化 | 100% | - | PBR Lighting 通过 LightManager 光源数据表计算多种光照 |  |
| 渲染 | pipeline | 除虫 | 100% | - | Sponza 法线贴图共享与 metallic 闪烁 |  |
| 渲染 | pipeline | 除虫 | 100% | - | 全屏/窗口切换或缩放后多层阴影显示不正确 |  |
| 渲染 | pipeline | 优化 | 100% | - | 明确 metallic/roughness 表达与导出方式 |  |
| 插件 | plugins | 新增 | 100% | - | libhv 支持多种网络协议替代 curl | http/https/ftp/ftps 与 POST 均已接线 |
| 插件 | plugins | 新增 | 100% | - | leveldb 数据库读写与 osgb 存储 |  |
| 数据读写 | readerwriter | 新增 | 100% | - | KTX 纹理读取/写入与纹理压缩 |  |
| 数据读写 | readerwriter | 新增 | 100% | - | 默认常见图片格式读取（WASM 等场合免插件） |  |
| 数据读写 | readerwriter | 新增 | 100% | - | 倾斜摄影相邻层/顶层合并与 3dtiles 读取 |  |
| 模型/动画 | animation | 优化 | 100% | - | PlayerAnimation 支持直接输入骨骼和动画数据 |  |
| 模型/动画 | animation | 优化 | 100% | - | PlayerAnimation 支持外部数据驱动 |  |
| 插件 | osgdb_mlt | 新增 | 100% | - | MapLibre Tile（MLT）与 pmtiles 数据读取插件 | README.md 已列，VS2017 编译问题已修；原 TODO 漏记 |
| 渲染/模型 | plugins/3dgs | 新增 | 100% | - | 3D Gaussian Splatting 读取、渲染、简化，以及 vksplat/GaussianTrainer 训练 | 原 TODO 漏记，见 README.md、tests/gaussian_* 与提交 54ad54a7 |
| 系统 | earth_explorer | 新增 | 100% | - | Earth Explorer 多供应商 AI 助手与工具调用 | 原 TODO 漏记，见 HELP.zh-CN.md |
| 数据读写 | osgdb_terrain | 新增 | 100% | - | Terrarium 高程数据与 OSG 插件体系集成 | 原 TODO 漏记，见 HELP.zh-CN.md |
| 插件 | osgdb_exr/osgdb_lottie | 新增 | 100% | - | EXR 与 Lottie 动画插件 | 原 TODO 漏记，Windows lottie 构建已修 |
| 系统 | pipeline | 新增 | 100% | - | PerfProfiler / PerfAnalyzer 相机与节点统计 | 性能基线与门禁另立行 |
| 编译/例程 |  | 新增 | 100% | - | headless SDL 渲染支持 | 见 389b040e |
| 例程 | modeling | 新增 | 100% | - | AnnotationCluster 标注聚类测试 | poi_cluster_test 已实例化 |
| 例程 | pipeline | 新增 | 100% | - | NISUpscaler NVIDIA 图像上采样测试 | forward_pbr_test 已调用 |
| 例程 | ui | 新增 | 100% | - | ImGuiManager 的 3D/RTT 模式（addToTexture）测试 | imgui_test 已覆盖 |
| 数据读写 | readerwriter | 优化 | 100% | - | DatabasePager 线程数与 LOD/常驻参数可配（--pager-threads / --lod-scale / --pager-max-lod） | 已完成（2026-12-07）：viewer 增加 --pager-threads（默认 4，另加 1 个 HTTP 线程）与 VERSE_PAGER_THREADS；--lod-scale/--pager-max-lod/--no-shadows 原已存在。实测单瓦片读取 0.5-1.9s，OSG 默认仅 2+1 线程；排队即出现 5 位数 ms 加载时间 |
| 插件 | osgdb_points | 除虫 | 100% | - | LAS/LAZ 直接扩展名读取 | 2026-12-07 完成：改由新插件 `osgdb_points` 统一承接，`pipeline/Utilities.cpp` 注册 las/laz → `verse_points` 别名，`osgdb_ept` 移除 las/laz 扩展名（内部 `.eptile` 仍用 LASzip）；compat 编译 + `work/verify_points.ps1` 写出回读验证通过 |
| 数据读写 | osgdb_mongodb | 优化 | 100% | - | 跨瓦片纹理解码缓存（按数据库+文件 key，弱引用自动释放） | 已完成（2026-12-07）：插件内按 数据库/bucket/key 缓存已解码 osg::Image（弱引用，瓦片释放后自动过期）；同一瓦片二次读取 572ms→58ms（78 次命中），关闭缓存为 561/518ms；`ImageCache=0` / `VERSE_IMAGE_CACHE=0` 可关闭。 |
| 数据读写 | readerwriter | 优化 | 100% | - | 导入阶段 KTX2(BasisU)→DXT 预转码，取消运行时转码 | 已完成（2026-12-07）：`import --external-textures --transcode-textures` 导入时解码 BasisU 为 DXT/KTX1；v4 子集实测纹理 14.0MB→25.2MB（1.8×），关闭 image cache 时冷读 575ms→194ms。 |
