# osgVerse TODO
- 模块: 编译，系统，渲染，模型，动画，编辑器，插件，例程，脚本，其它
- 所属库：osgVerse的库/例程目录名，或者留空
- 任务类型：新增，优化，除虫
- 完成情况：百分比，已完成( 100% )，已废止( :x: )，或者留空
- 已完成的"新增"任务如果需要修改/除虫，则新建TODO列表行
- 已完成的"优化/除虫"任务如果需要再次优化/除虫，则在原列表行直接改动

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

#### TODO列表
| 模块      | 所属库        | 类型     | 完成情况   | 具体内容描述  | 备注 |
|-----------|-------------|----------|---------|-------------|------|
| 系统      |              | 新增     |         | 自动化回归测试与持续集成 | P0；`tests/CMakeLists.txt` 的 NEW_TEST/NEW_EXAMPLE 只生成手工程序，无 `enable_testing()/add_test()`，仓库无 GitHub Actions/其他 CI 配置；多平台提交无法自动验收 |
| 系统      |              | 新增     |         | 编译器与平台矩阵自动构建 | P1；近期连续修 VS2015/VS2017/Windows lottie/MLT 问题，说明矩阵缺少 CI 闸门；至少覆盖 MSVC 2015/2017/最新版、MinGW、GCC/Clang、WASM、Android |
| 渲染      | pipeline     | 除虫     | 85%     | 多 Slave（Across Screen）与 CompositeViewer 支持 | P1；原两行 75% 已合并；`applyStagesToView(View*)` 和 `applications/viewer_composite` 已可用，resize 处理 slave 投影偏移；遗留 `Pipeline.cpp:1146` FIXME：前向天空盒/前向场景被禁用；TAA 场景也需移除天空盒 |
| 渲染      | pipeline     | 除虫     |         | Viewer 的 DrawThreadPerContext / ThreadPerCamera 多线程绘制 | P1；实际未支持，`viewer_composite/viewer_main.cpp:204`、`viewer_main.cpp:280`、`pipeline_test.cpp:331` 均强制 SingleThreaded，原因是共享阴影/RTT 纹理未同步 |
| 渲染      | pipeline     | 优化     | 90%     | 后处理抗锯齿 FXAA/TAA | P1；原 50% 已过时；TAA 已实现抖动投影、历史缓冲、重投影、邻域 clamp、camera-cut 重置与低性能回退 FXAA；无速度缓冲，运动物体拖影；与天空盒同时启用有限制 |
| 渲染      | pipeline     | 新增     |         | ShadowModule 支持 PSM/LispSM/TSM 提升阴影质量 | P1；原 100% 降级为 0%：`ShadowModule.h:26-30` 技术枚举仅 Default/BandPCF/PoissonPCF/VSM/ESM/EVSM，全仓无 PSM/LispSM/TSM |
| 渲染      | pipeline     | 优化     | 50%     | ShadowModule 支持 EVSM/PCSS 软阴影 | P1；原 100% 降级；EVSM 与 blur 链已实现，PCSS 全仓未实现 |
| 渲染      | pipeline     | 新增     | 40%     | ShadowModule 支持多光源阴影（点光源和平行光） | P1；当前级联/阴影图主要围绕单一方向光组织，点光源立方体阴影图链路未见；已有 `many_lights_test.cpp` 但只验证多光源前向渲染压力 |
| 渲染      | pipeline     | 除虫     | 40%     | NodeSelector 会被物体遮挡 | P1；原 100% 降级；`NodeSelector.cpp:133` 的 `Depth(ALWAYS)` 关键代码被注释，仅 ColorMask 处理不足以穿墙 |
| 渲染      | pipeline     | 除虫     | 60%     | 非 MRT 流水线且 GBuffer 支持 PBR 透明体/前向光照 | P1；原 100% 降级；`PipelineStandard.cpp:821`、`:882` 在 MRT 不可用时直接 fatal，前向路径可渲染透明物但未见完整非 MRT GBuffer 落地 |
| 渲染      | pipeline     | 除虫     | 65%     | SkyBox 大坐标显示/裁切与 tex2d 接缝 | P1；原 100% 降级；eye 平移+far 缩放与 CLAMP_TO_EDGE 已有，但 equirect 采样 atan 跳变仍可能出缝，未见边界混合；`COMPLEX_SKYBOX` 未定义 |
| 渲染      | pipeline     | 新增     | 60%     | OpenXR 标准 VR 设备渲染 | P1；原 100% 降级；RenderCallbackXR 主体和示例存在，但 Emscripten 禁用、Android/EGL-GLES session 未实现、XCB/Wayland 仍 TODO |
| 插件      | osgdb_mediastream | 除虫 | 50%   | 流媒体推流/拉流与 WebRTC 云渲染 | P1；原 100% 降级；ZLMediaKit 有 SDP/WebSocket 示例，但 `ReaderWriterZLMedia.cpp:177-187` 写接口 `NOT_IMPLEMENTED`，README 仍标 TBD |
| 系统      |              | 新增     |         | GPU/显存预算、资源回收与生命周期治理 | P1；`PerfAnalyzer` 能报 VRAM_PRESSURE、`releaseGLObjects` 零散存在，但无显存预算、LRU/eviction、资源池、卸载回收策略；大模型/大场景仿真必备 |
| 系统      |              | 新增     |         | 并发规范与竞态验证（TSAN/锁审计） | P1；仅 `IncrementalCompiler` 等局部锁与 QuickThread，结合上条多线程绘制不可用，缺乏系统性并发约束 |
| 系统      |              | 新增     |         | 结构化日志、指标、追踪与崩溃上报 | P1；现有 OSG_NOTICE/WARN、ConsoleHandler、GL debug 回调与 backward-cpp 是零散能力，缺统一级别/标签、指标导出、追踪与远程告警 |
| 渲染      | pipeline     | 除虫     | 75%     | GLSL 1.2 / Core Profile / WebGL 的 shader 兼容层 | P2；原 100% 降级；ShaderLibrary 的 VERSE_* 宏覆盖主体，poi_symbols 两个 shader 已于 2026-11-17 改用 VERSE_TEX2D 与 VERSE_INSTANCE_ID 适配（含 GLSL120 的 gl_InstanceIDARB 回退）；`particles.vert.glsl:33` 仍裸用 gl_InstanceID，同类低端卡/WebGL1 风险待处理 |
| 编译      |              | 新增     | 80%     | backward-cpp 自动打印崩溃堆栈 | P2；原 100% 降级；头文件已引入且部分测试启用，但 viewer/editor 等主程序未见统一接入，不是"自动全局" |
| 数据读写  | readerwriter | 优化     | 60%     | 自动检查输入几何体正确性并优化 | P2；原 100% 降级；有 `MeshInternalOptimizer` 与固定功能优化，但无统一自动入口，Web 插件中相关调用被注释 |
| 辅助工具  | helpers      | 优化     | 80%     | Unity 导出插件第一版 | P2；原 100% 降级；几何/PBR 已实现，但 `SceneExporter.cs:113` 坐标手性 FIXME，camera/collider 仍 TODO |
| 插件      | osgdb_pbrlayout | 除虫   | 80%     | 伪插件自动替换 PBR 贴图顺序 | P2；原 100% 降级；ORM 分量只取其一有 FIXME（ReaderWriterPBRLayout.cpp:169），奇数参数串可能越界读 p[j+1]（:194） |
| 渲染      | pipeline     | 除虫     |         | HBAO 法线花斑、小物件 AO 噪声、简单几何光照异常边界线 | P2；三条均未见修复代码，当前 AO 是 SSAO（`std_ssao.frag.glsl`），Bloom 也仍沿用旧模糊方案 |
| 渲染      | pipeline     | 新增     |         | 支持后处理 Atmospheric Scattering 天空盒 | P2；未见实现，可与 SkyBox 接缝/大坐标问题合并推进 |
| 渲染      | pipeline     | 优化     |         | 大坐标模型阴影 bias 按坡度动态调整 PolygonOffset | P2；未见 slope-scale depth bias/PolygonOffset 联动 |
| 渲染      | pipeline     | 除虫     |         | clearStagesFromView() 后移动视角再恢复，阴影错误 | P2；`Pipeline.cpp:1079-1113` 有清理逻辑，但未见回归测试，状态仍按未验证处理 |
| 渲染      | pipeline     | 新增     |         | 集群渲染、多机帧同步、网格与融合带调整 | P2；尚未开始，大型仿真/CAVE 必备能力 |
| 渲染      | pipeline     | 新增     | 80%     | 支持自定义扩展 Pipeline::Stage | P2；`tests/pipeline_test.cpp:218-308` 已演示 GBuffer/中间 Stage/显示 Stage/VR 扩展及 HistoryBufferCallback，可提升进度 |
| 渲染/例程 | pipeline     | 新增     | 30%     | MultiEffectNode 独立测试案例 | P2；类与序列化包装齐全，但测试中只 include 未实例化 |
| 渲染      | pipeline     | 新增     |         | NV HBAO 自定义 Stage 演示 | P2；全仓无 HBAO 实现，先补 AO 算法本体再谈演示 |
| 模型/动画 | animation    | 优化     | 70%     | 粒子系统（基于计算着色器） | P2；原 80% 更正；已有 CPU LUT/CPU 顶点属性/GPU 几何着色器三条路径，无 compute 路径；compute 只用于 NIS/3DGS 等其他模块 |
| 模型/动画 | animation    | 新增     |         | PhysX 刚体、步行漫游与驾驶 | P2；当前是 Bullet 路线，未见 PhysX 接入 |
| 脚本      | script       | 新增     | 85%     | 使用 Serialization 映射 OSG 与 osgVerse 核心函数 | P2；原 80% 可上调；wrappers 数量充足，scripting_test 有反射/脚本示例；继续补 osgVerse 新库（MLT/AI/3DGS）映射 |
| 脚本      | script       | 新增     |         | SWIG 接入 C# 和 Python | P2；明确未开始；无 .i 文件与构建集成，`swig_interface_test.cpp` 实为 wrapper 序列化测试，命名易误导 |
| 数据读写  | readerwriter | 优化     | 85%     | FBX/GLTF 导入角色与动画并显示 | P2；原 80% 可上调；GLTF 骨骼/蒙皮/动画与 FBX 单层动画已通并有 player_animation_test；FBX 多层动画、blend-shape 动画未实现且无独立 FBX 播放测试 |
| 数据读写  | readerwriter | 新增     |         | MeshSync 流传输修改模型，Blender 与编辑器动态切换编辑 | P2；未开始 |
| 数据读写  | readerwriter | 新增     |         | 倾斜摄影数据自动修改处理框架 | P2；已有顶层/相邻层合并，自动处理框架未落地 |
| 辅助工具  | helpers      | 新增     |         | Blender 导出插件第一版 | P2；未开始 |
| 辅助工具  | helpers      | 新增     |         | 3dsmax 导出插件第一版 | P2；未开始 |
| 编译      |              | 新增     | 50%     | UWP 编译流程 | P2；可编译通过，缺测试例子 |
| 编译      |              | 新增     | 50%     | Android 编译流程与 Android Studio 集成 | P2；库可编译，缺测试例子 |
| 编译      |              | 新增     |         | macOS 与 iOS 编译流程 | P1；成熟引擎必需的多端交付缺口，原表为空 |
| 系统      |              | 新增     |         | 统一错误码、异常策略与失败恢复 | P2；仅少量 catch，SaveSceneGLTF 等处仍以警告代替错误，缺统一错误模型与失败注入测试 |
| 数据读写  |              | 新增     |         | 数据 schema 版本、迁移与向后兼容测试 | P2；wrappers 有 OSG 编译期版本适配，但场景/配置格式无版本治理 |
| 系统      |              | 新增     |         | 自动化性能基线与帧时间回归门禁 | P2；PerfProfiler/PerfAnalyzer 与 perf_profile_test 已提供采集手段，但无基线数据与门禁 |
| 系统      |              | 新增     |         | 发布流程、CHANGELOG、SBOM 与许可证门禁 | P2；有 LICENSE/THIRDPARTY_LICENSES，无 CHANGELOG、发布脚本、SBOM 与自动合规检查 |
| 系统      |              | 新增     |         | 网络状态同步与多人仿真（replication/authority/rollback） | P2；传输层有 WebRTC/WebSocket，但没有仿真状态同步机制，限制多人仿真场景 |
| 渲染      | pipeline     | 新增     | 40%     | OpenXR 手柄绑定、手势与触觉交互 | P2；已有 ActionSet/姿态输入，但缺 hand tracker 调用、haptic 与一致性测试 |
| 编译      |              | 新增     |         | Docker 自动编译依赖库、OSG 与 osgVerse 多版本程序包 | P2；未开始 |
| 编译      |              | 新增     |         | 手机浏览器支持测试（微信/Chrome/Opera） | P3；未开始 |
| 编译      |              | 新增     | 90%     | 支持 GL3 Core Profile | P3；原 100% 保留主体能力，但 Windows 下 lightmapper 裸 GL 符号问题见首行，暂不标满 |
| 编译/渲染 |              | 新增     | 95%     | GLES2 / GLES3 与 GLSL 1.2 兼容运行 | P3；原 100% 微调，poi_symbols 兼容问题已修复（见 shader 兼容层行） |
| 渲染      | pipeline     | 优化     | 60%     | 通过脚本管理标准与自定义 Pipeline | P3；原 100% 降级；C++ 侧已接线（`PipelineStandard.cpp:1686`、`viewer_main.cpp:335`、`qt_viewer/viewer_main.cpp:78` 调 `Pipeline::load`），脚本层暴露程度仍需确认 |
| 例程      | ai           | 新增     | 20%     | TrellisPipeline 测试程序 | P3；`ggml_related_test.cpp` 只 include，未调用 generate |
| 例程      | ai           | 新增     |         | ObjectTracker 多目标跟踪测试 | P3；实现存在但无测试 |
| 例程      | animation    | 新增     |         | VectorSmoother 与 TimeOut 数据滤波/时间控制测试 | P3；实现存在但无测试 |
| 例程      | modeling     | 新增     |         | FFDModeler 与 BSplineVolume 自由变形测试 | P3；实现存在但无测试 |
| 例程      | modeling     | 新增     |         | MeshDeformer 网格变形/蒙皮测试 | P3；实现存在但无测试 |
| 例程      | modeling     | 新增     |         | MathExpression 数学表达式解析求值测试 | P3；实现存在但无测试 |
| 例程      | modeling     | 新增     |         | PointCloudQuery 点云查询测试 | P3；实现存在但无测试 |
| 例程      | modeling     | 新增     | 10%     | DynamicPointLine/Polyline/Polygon 动态线面绘制测试 | P3；mesh_process_test 只 include 未使用 |
| 例程      | modeling     | 新增     | 50%     | 重写 TextureMapping 和 ConvexHull 测试程序 | P3；texture_reprojection_test 已覆盖贴图重投影，ConvexHull 仍只在 deprecated 测试 |
| 例程      | pipeline     | 新增     |         | TsfFramework Windows TSF 输入法测试 | P3；实现存在但无测试 |
| 例程      | readerwriter | 新增     |         | GraphicsWindowWin32NV 窗口实现测试 | P3；实现存在但无测试 |
| 例程      | readerwriter | 新增     | 40%     | FeatureDefinition 与 EncodedFrameObject 测试 | P3；FeatureDefinition 在 poi_cluster_test 中有使用，EncodedFrameObject 全仓无使用 |
| 例程      | ui           | 新增     | 40%     | SpiderEditor 节点图编辑器测试 | P3；控件存在，但 uniform_serializer.cpp 的 createSpiderNode 仍返回 -1 |
| 例程      | ui           | 新增     | 50%     | Timeline 时间轴控件测试 | P3；scene_editor 菜单已接入，无独立测试 |
| 例程      | ui           | 新增     | 40%     | VirtualKeyboard 与 FileDialog 测试 | P3；实现存在，compressing_test 中 FileDialog 调用被注释 |
| 例程      | ui           | 新增     | 60%     | 常用 UI 组件（Label/Button/CheckBox/ComboBox/InputField/Slider/ListView）演示 | P3；imgui_test 仅覆盖 Button/Checkbox 等部分 |
| 模型/动画 | animation    | 新增     | 80%     | TweenAnimation 路径/纤程动画验证 | P3；原备注"待测试"；已有手工交互测试且 CMake 仍标 FIXME，缺自动断言 |
| 渲染/例程 | pipeline     | 新增     | 70%     | 多光源测试案例 | P3；`tests/many_lights_test.cpp` 已存在，可上调进度，待补压力基线断言 |
| 系统      |              | 新增     |         | 统一的输入设备抽象与手柄映射配置 | P3；现有窗口/UI 输入分散，XR 输入亦缺绑定配置 |
| 渲染      | pipeline     | 优化     | 100%     | Forward 渲染路径接入光照簇（与 deferred 共享 LightCluster） | P1；`std_forward_render.frag.glsl` 新增 `VERSE_LIGHT_CLUSTER` 分支与 `getClusterIndex()`，`LightModule::applyToStateSet()` 返回下一可用纹理单元；many_lights/forward_pbr A/B 验证与基线差异仅 HUD 文本与容差噪声 |
| 渲染      | pipeline     | 优化     | 100%     | SSAO 应用位置审查：只遮蔽间接光 | P1；漫反射 `min(materialAO, SSAO)`、镜面 GTSO（Jimenez 2016）；A/B 与 HEAD 基线几乎逐像素一致（5/1,024,000 像素），负向对照 116,576 像素证明测试敏感 |
| 渲染      | pipeline     | 优化     | 100%     | GBuffer 法线八面体编码 | P1；新增 `normal_encoding.module.glsl` 共享模块，GBuffer/lighting/shadow combine/forward 全链路同步 |
| 渲染      | pipeline     | 新增     | 100%     | SSGI 单弹射初版（间接光回退链第一级） | P1；`std_ssgi(+_blur).frag.glsl`：SSDO 风格 16 采样，输出 rgb=辐亮度×覆盖率（预乘）、a=覆盖率；lighting ambient 拆 3 MRT（Color/IblAmbient/IblSpecular）；tonemapping 合成 `ssgi.rgb + (1-覆盖率)×IBL 漫反射`；曝光计量同步纳入；`GIRadius<=0` 默认屏幕空间半径（40px）适配任意场景尺度； GLES2 与 debugShadowCombination 跳过；质量优化见下 |
| 渲染      | pipeline     | 优化     | 100%     | assets/shaders 目录整理：deferred/ 与 forward/ 子目录 | P2；27 个延迟阶段 shader 入 deferred/、3 个 forward shader 入 forward/，共享模块（common_quad/IBL 预计算/skybox）留根；子目录 include 改 `../` 相对路径（OSG glsl 插件按包含文件所在目录解析，裸文件名会找不到）；全部 C++ 加载点同步后五个测试程序验证通过 |
| 渲染      | pipeline     | 新增     | 100%     | many_lights_test 六模式交互切换（HUD 提示按 1-6） | P1；1=forward+无灯+无GI，2=forward+多灯+无GI，3=deferred+无灯+无GI，4=deferred+多灯+无GI，5=deferred+无灯+GI，6=deferred+多灯+GI；灯光瞬时开关=置零 LightDrawable 颜色（nodeMask 摘除会被 LightGlobalManager 的 cull 回调/prune 延迟数帧，不可用）、GI=stage 相机 nodeMask + 消费端重绑零纹理、forward=FORWARD_SCENE_MASK + createForwardStateSet；六模式截图 + 按键注入验证（key3 ≈ mode3，avg 1.149）均符合预期；支持 `--mode N` 无头驱动 |
| 渲染      | pipeline     | 新增     |         | Forward 输出接入后处理链（色调映射/曝光） | P1；模式 1/2 验证发现：forward 相机在 display 阶段之后直接画后备缓冲，输出未做色调映射与曝光（高光溢出、与 deferred 亮度不可比）；方案：forward 场景画进后处理链读取的缓冲，或在 forward pass 后追加 tonemap 阶段 |
| 渲染      | pipeline     | 新增     | 90%     | Velocity buffer + 屏幕空间效果时域重投影 | P1；已完成（桌面，GLES 除外）：GBuffer 新增 VelocityBuffer MRT（同世界点当前/上一帧裁剪位置之差，PreviousViewProj 由 TAA 矩阵回调逐帧更新）、SSAO/SSGI 各插入 std_temporal_accumulate 时域累积阶段（速度重投影 + 3×3 AABB 截断 + 法线相似度衰减，历史经 HistoryBufferCallback 双缓冲，相机切换经 ResetHistory 重置）；关键点：tracer 采样图案须逐帧旋转（TemporalOffset，否则随机纹理按 gl_FragCoord 索引导致噪声帧间全相关、时域平均无效）；实测收敛后帧间噪声降 3.7 倍、GI 幅度不变；剩余：TAA 仍未读 velocity（动态物体仍 2.5D 重投影）、运动场景正确性需手动测试（agent 相机固定） |
| 渲染      | pipeline     | 优化     | 60%     | SSGI 质量与性能优化 | P1；已完成：GI 链（Ssgi+SsgiBlur1/2）半分辨率化，新增全分辨率 SsgiUpsample 联合双边上采样阶段（深度+法线引导，新 shader `std_ssgi_upsample.frag.glsl`；blur 需 `BlurTexelScale=2`，消费端改绑 `SsgiUpsampledBuffer` 而 shader 端 sampler 名不变；模式 6 vs 4 GI 效应 avg 26.7 与全分辨率版 27.4 基本一致，按键切换路径同步验证）；剩余：第二次弹射（读 SsgiBlurredBuffer 可直接叠加）、弯曲法线输出、GI 强度随场景亮度自动调参；真正的采样噪声消除依赖时域累积（velocity buffer 项） |
| 渲染      | pipeline     | 新增     |         | 间接光回退链第二级：探针 GI（DDGI 风格） | P2；回退链插槽已在 tonemapping 落地（screen-space → IBL），探针用于覆盖率低的像素替代/增强 IBL 漫反射回退 |
| 渲染      | pipeline     | 新增     |         | 点光源延迟接触阴影（screen-space raymarch） | P2；在 lighting 阶段对深度缓冲光线步进，叠加在现有 cluster lighting 之上，低成本补足点光源阴影缺口（另见多光源阴影行） |
| 渲染      | pipeline     | 除虫     |         | standard_pipeline*.json 内嵌 shader 与 .glsl 源漂移 | P2；JSON 仍是旧版（2-MRT ambient、RGB 法线、无 GI、旧目录名），每次 shader 改动漂移加大；从 .glsl 再生成或取消内嵌 |
| —— | —— | —— | —— | **valdrada 数字孪生渲染端移植计划**（源码 TODO/valdrada，架构调研见 2026-11-24 更新说明） | —— |
| 数据读写 | osgdb_terrain | 新增 | 95% | CTL1 城市瓦片解析插件（复用 `verse_terrain` 伪扩展名）：magic '1LTC' + JSON header + 4 字节对齐段 → osg 几何；含 512m 近景瓦片与 2048m far 宏观瓦片两种 header schema | P1；已完成首版（2026-11-30）：`plugins/osgdb_terrain/Ctl1Tile.{h,cpp}` 解析容器+header（自带 mini JSON parser）并构建 Geode = 近景 terrain (res+1)² 网格 + 20 类地面材质段三角形汤 + 建筑按 bldg 44B 记录挤出（耳切法顶面/环墙烘焙明暗）；**P0 宏观瓦片 + 多瓦片组装（2026-11-30）**：所有 `.bin` 的 magic 其实都是 `1LTC`（"CTL1" 字节反转），far_*.bin 与 t_*.bin 共用容器，靠 header 里的 `mx/mz/scale` 分派；远城市 = pos Int16×3（米 = raw×scale，xz×0.996、y-0.6 仿客户端 uScale 防穿）+ col Uint8×4 的无索引三角形汤，远地面 = terr Float32 33×33 relief 网格。顶点用 Z-up `X=ox+x, Y=-(oz+z), Z=elev`。已在 `applications/valdrada` 新建 `osgVerse_Valdrada`（用户批准的独立工程）：按 --data/--tile/--near-r/--macro-r 从瓦片目录枚举拼装（绝对平面坐标，Group 直拼），standard pipeline + 自动 home 相机 + --agent-* 自动截图。**客观验证**：compat/core 双平台 49 瓦片（近景 512m + far 2048m）加载 0 失败、agent 截图成功（work/valdrada_shot_*_0000.png 全景、valdrada_near_0000.png 近景街区）。**修过的真 bug**：部分地面段（如 t_5_10 的 rtopA）长度不是 3 的倍数（166 顶点），法线循环 `i<n; i+=3` 会越界访问 va[i+2] → 0xC0000374 堆破坏；已改为 `i+2<n`，far 城市汤同型修复。**P1 部分完成（2026-11-30）**：① far/near 重叠丢弃——`valdrada_main.cpp` 组装后按已加载近景 512m 矩形，删除远城市三角形（任一顶点落入即丢）与远地面网格单元（质心落入即丢），CPU 侧等价客户端 NM24 掩码（日志：`Far/near overlap filtered on 28 macro tiles using 21 near rects`）；② terrain TL26 对齐——按 `assemble.js:2908-2948` 把 terrain 网格压低 0.12m，并按地面段三角形最低点最多再压到样本下 1.62m（rail/apron 段按客户端规则排除），消除与地面段共面 z-fight；③ 修黑天空——`SkyBox::setEnvironmentMap` 3 参重载是 6 面 cubemap（posx.&lt;ext&gt;…），改用 `StandardPipelineParameters` 载入的 `skyboxMap` 纹理，HDR 天空已显示。**条纹诊断结论**：近景截图中大块细条纹不是 z-fighting，而是合法的密集 rail 几何（`t_6_7` 单瓦片 rsteel 15168 三角形，rtop 946 个）在无 AA 下的摩尔纹；逐 section 排除实验证实 `norail` 条纹消失、`rtop` 单段即产生最高条纹能量，属渲染质量项（后续 MSAA/材质），非几何 bug。**客观验证**：compat/core 双平台 49 瓦片（21 近景 + 28 far）0 失败、天空盒 HDR 正常、全景与近景截图（work/valdrada_shot_final_*_0000.png、valdrada_final_near_0000.png）通过。**P1 色彩/材质校准（2026-11-30）**：客户端 `std_gbuffer` 以 `diffuse = texture * osg_Color` 把顶点色当 linear 反照率，而 CTL1 数据的字节色/纹理色均为 sRGB，此前直接当 linear 用导致整体发灰发亮。已在 `Ctl1Tile.cpp` 加 `srgbToLinear()`（IEC 61966-2-1 精确传递函数），覆盖近景建筑 bldg 的 r/g/b、远城市 col Uint8×4、全部地面材质段、近景 terrain 与远地面；`GROUND_STYLES` 色表按客户端自身 `client/public/textures/<name>_col.jpg` 的**平均色**重定标（asphalt #2B2B28、sidewalk #4B4036、curb #787368、brick #B59274、plaza #565754、gravel #A49370 等），paint/rail 族按 Street View 观感定 sRGB 参考值，使用点统一转 linear。**客观验证**：`osgconv` 导出 t_5_10 检查 ColorArray 得 asphalt=(0.0243,0.0243,0.0213)、sidewalk=(0.0703,0.0509,0.0366)（对应 sRGB 0.169/0.294 经 2.4 次幂转换）；近景截图前后平均饱和度 0.193→0.208、亮度分布 p10 0.239→0.303、p90 0.614→0.563（对比度更合理、砖红/蓝玻璃/沥青分层出现）；compat/core 双平台 49 瓦片 0 失败、全景与近景截图（valdrada_shot_color_*_0000.png、valdrada_color_near_0000.png）通过。**P1 osg::PagedLOD 分页调度（2026-12-01）**：`valdrada_main.cpp` 默认改为**扁平式**分页——全城 3532 个近景 + 261 个宏观瓦片各建一个 `osg::PagedLOD` stub（`USER_DEFINED_CENTER` 包围球、`DISTANCE_FROM_EYE_POINT` range、`t_*.bin.verse_terrain` 伪扩展名文件名），DatabasePager 按视点距离异步加载/过期，不再一次性 load 全城；`--eager` 保留旧的同步全载 + CPU NM24 过滤路径供 A/B。**方案权衡**：层级式（macro PagedLOD→child1=16 近景子 GROUP）切换时整块 2048m 远景消失而近景 `near-r` 圆盘只覆盖约 2km²，未覆盖角落会露天洞，故采用扁平式；远/近重叠沿用客户端 `xz×0.996 / y−0.6 / terr−0.5` 缓解（无 per-fragment NM24）。**三个真 bug 及修复**：①pager 加载的子节点默认 `PipelineMask=0xffffffff` 被画进所有渲染阶段导致整体发暗 → stub 上设 `setPipelineMask(DEFERRED|SHADOW_CASTER, ON|OVERRIDE)` 让所有 pager 子节点继承；②`DISTANCE_FROM_EYE_POINT` 是 3D 距离，900m 高视点会把近景有效半径从 1024m 压到约 1km → `TileRangeHandler`（FRAME 事件，scene update callback 在 standard pipeline 下不保证执行）每帧把 range 扩为 `sqrt(base²+eyeZ²)`，等价客户端 `streamer.js:129` 的 `hypot(cx-px,cz-pz)` 纯 XZ 语义；③分页模式 home 相机改用请求中心 + `macro-r*0.75` 距离（stub bound 覆盖全城会让 home 飞到几十 km 外、超出流式半径）。`setTargetMaximumNumberOfPageLOD(600)` 限驻留。**客观验证**：高空俯瞰（4500m）双平台各只加载 11 个宏观瓦片、0 近景；贴地视角（120m）加载 9 近景 + 6 宏观，集合与高空完全不同；`--agent-orbit 3` 绕圈动态加载 21 近景 + 9 宏观（静态仅 9 近景）→ 按视点距离动态加载/过期确认；compat/core 全景与贴地截图均正确出图。**P1 程序化地面材质（2026-12-03，自研，用户未找到合适的程序式库）**：直接在 `plugins/osgdb_terrain/Ctl1Tile.cpp` 内实现，不引新库、不改共享 shader。客户端地面是纯 fragment 程序化（`materials.js` 的 GND_GLSL / GT13 / GM28 / GP31），全套（KTX2 扫描集 + ray-march relief + Voronoi 裂缝网）过重，移植其视觉内容的两层：①**GT13 mill-and-pave lot lottery**：80m 街区面（Manhattan 网格轴 MG_A/MG_B = (0.8744,0.4853)/(-0.4853,0.8744)），hash 出 log-uniform 明度系数 [1/1.38, 1.38]、相邻最多 1.9× 且均值保持，按三角形质心 flat 调制顶点色；asphalt/远地毯 amp=1.38、sidewalk/plaza/grass/terrain mild=1.10~1.12，paint/rail 系关闭。②**GM28 均值保持 grain**：CPU 一次生成 4 张 512² tileable 程序纹理（asphalt 集料 chips+风化 fbm、concrete 扫纹+每 4m 控制缝、lawn clump+blade streak+干斑 tint、soil clod），每通道归一到均值 1.0；世界坐标 planar UV（`worldXZ / repeat`，跨瓦片无缝）绑 gbuffer 既有 `DiffuseMap(unit0)` 与 `ShininessMap(unit3)`（roughness 图 256²，均值 0.52/0.62），mip 链负责按像素足迹淡出、远处保持校准色调。`GroundStyle` 新增 `texKind/repeat/lotAmp` 三字段分发；GLES2/WASM 兼容（不用 sized GL_RGB8）。**验证**：osgconv 导出确认 Texture2D×2 + BIND_PER_VERTEX UV/ColorArray；asphalt ColorArray R∈[0.01758,0.03289] ratio=1.871≈设计的 1.9×、terrain ratio=1.234≈1.12²、curb/paint 单值；贴地视角高频能量 2.308→2.637(+14%)、俯瞰 4.013→4.450(+11%)，整体均值 119.9→119.1 几乎不变（色调保持）；新旧全景差分：天空区域 0.00（云斑是原 HDR 天空，非 mip 假象）、城市地面仅 3.6~3.8 的局部变化；compat/core 双平台 0 GL 错误。**P1 街道家具 furn（2026-12-03）**：`Ctl1Tile.cpp` 解析 furn 20B 定长记录（u8 kind+p0/p1/p2, f32 x/y/z/rot，共 40 瓦片 21125 条；TREE 52%、STOOP 14%、LAMP 10%、signPole 6%、AWNING 5%、HYDRANT 4%，top10 覆盖 98%），按客户端 FURN kind 表建 16 类低模原型（树=三层圆润截锥+树干按 p0 品种/p1 胸径/p2 选高度、路灯/信号灯/消防栓/长椅/门廊/消防梯/路牌/立柱等），按 rot 绕 Z 旋转、平移到世界坐标，所有实例烘焙进一个合并 Geometry（零 Pipeline instancing 开关/零 shader 改动）。导出 osgconv 确认 `Name "furniture"`；贴地街景截图行道树/路灯沿街排列清晰；compat/core 双平台 0 GL 错误。**P1 庭院洞 bholes（2026-12-03）**：`Ctl1Tile.cpp` 解析 12B 记录 `{parentBldg:u32, start:u32, len:u16, flags:u8, area:u8}`，洞环顶点从 `bldgXZ[start..start+len)` 取（全城大量瓦片含洞，t_7_8 有 2 个、t_7_26 有 11 个，环 4~13 点、面积 48~468m²）。屋顶三角化改为 `emitRoofTri()`：洞 AABB 附近的三角形递归四分（depth=3，~2m 边界精度），质心落入洞环则剔除；补 CW 洞环朝内的墙（法线 `(e.y,-e.x)` 数值验证指向庭院内）与 `baseY+0.15` 的庭院地板（环反向后 CCW 三角化）。**坑**：header 的 `length` 对 Float32Array 是元素数（bldgXZ 3900 float=1950 顶点）、对 Uint8Array 是字节数，早期按字节/4 误判 start 越界。osgt 的 VBO 数组解析不便，改用一次性 `[Ctl1] courtyard holes generated` NOTICE 确认代码路径执行，验证后已删除。compat/core 双平台贴地+斜俯视截图正常、0 GL 错误（日志里 GL_KHR_no_error 与 shader 注释的 error 是误匹配）。**P1 shader 层阶段 0+1（2026-12-03）**：按用户建议把 shader 相关代码独立成 `readerwriter/Ctl1Shader.{h,cpp}`（编进现有 osgVerseReaderWriter，不新建 target；插件与 valdrada 已链接该库所以零链接改动）。阶段 0=基础设施：`Ctl1ShaderManager` 单例在 setupStandardPipeline 后注册 GBuffer program，按材质名 clone 出 `ScriptableProgram` 变体（DEEP_COPY），用 addDefinitions(VERTEX/FRAGMENT) 注入 `vCtlWorldPos` varying（CTL1 顶点即世界坐标，不用 osg_ViewMatrixInverse，避开 RTT slave 相机不一致），addSegment(VERTEX 0) 赋值；osgconv/无 pipeline 场景自动 no-op。**冒烟验证**：`--ctl-shader-smoke` 走 FRAGMENT 1 注入 `diffuse.rgb=vec3(1,0,0)`，贴地截图人行道条带明显变红，证明注入生效。阶段 1=GM28 地面细节：`addSegment(FRAGMENT 0)` 在采样后/discard 前注入 hash12/value-noise/fbm/ridge/streak 辅助函数与四类细节（沿 MG_A/MG_B 街道轴的抛光轮迹 + 油污滴线、0.4-2m 油/湿斑、26×9m 单元内的双胎刹车痕、domain-warp ridged noise 的封缝/发丝裂缝），按 `fwidth` 世界足迹做近/中距淡出，仅 `asphalt` 段挂变体。valdrada 加 `--ctl-shader-smoke` / `--no-ctl-shader` 两个 A/B 开关。**验证**：compat/core 双平台构建通过；compat 冒烟图条带变红、detail 图正常；core 跑 detail 无新增 GL/shader 错误（4 个 invalid enumerant 在 `--no-ctl-shader` 对照下同样存在，是既有问题）；core A/B 截图 2560×1600 逐点比较 12.20% 像素变化、平均 Δ=1.411、最大 Δ=34。**坑**：PATH 里 osg-build 的旧 `osgdb_verse_terrain.dll` 会抢先加载导致新挂接代码不生效，须同步所有插件副本并让 verse-build 排在 PATH 最前。**P1 shader 层阶段 2：POM / 法线 relief（2026-12-03）**：roughness 纹理（GM28 `ShininessMap`，unit3）从 GL_RGB 改 GL_RGBA，alpha 通道打包 tileable 高度场（asphalt 细集料、concrete 扫纹+控制缝、grass 草簇、soil 土块；均由现有 procNoise/procFbm 派生），**GBuffer 只采样 .rgb 所以零新增纹理单元**。Ctl1Shader vertex 注入 `vCtlEyePos=(VERSE_MATRIX_MV*vertex).xyz`，fragment 用 `eyeTangent/eyeBinormal/eyeNormal` 把 `-vCtlEyePos` 投到切线空间得视线，`ctlParallaxOcclusion()` 固定 14 步循环（GLSL1.20/GLES2 兼容）跑视差遮蔽 + 前后层插值，命中后用偏移 UV 重采样 DiffuseMap/NormalMap/ShininessMap。POM 强度 uniform `ctlPomScale` 默认 0.012（UV 单位），valdrada 加 `--ctl-pom N`（0=关闭）便于 A/B 调参；`pomFade=1-smoothstep(0.15,0.80,fwidth(worldPos))` 做距离淡出。**关键排查经验**：最初用贴地视角 `3328,-4310,3` 验证，强档 0.30 与关闭态差异仅基线噪声（视角内无 asphalt 段），改回阶段 1 已验证含材质段的视角 `3358,-4382,30 → 3328,-4352,2` 后剂量响应清晰——compat 0→0.012→0.30 = 0%→8.50%→47.81% 像素变化，core 0→0.012 = 24.36%，两平台零新增 GL/shader 错误（core 固有 4 个 invalid enumerant 在关闭时同样存在）。**P1 shader 层阶段 3：窗户/屋顶样式纹理（2026-12-03）**：建筑几何（makeBuildings）现在为每个顶点写两套 vec4 texCoord：uv0=(沿墙米数/屋顶局部U, 世界Y/局部V, style或membId, faceKind)，uv1=(winW, floorH, wallLen, seed)；faceKind 0=墙 1=屋顶 2=庭院地板 3=庭院墙。屋顶局部坐标系取最长边（匹配客户端 roofFrame），roofKind 位包解码 membId（绿顶=5/石板hip=6/膜=1..4）。`Ctl1Shader` 新增 `DETAIL_BUILDING=16` 变体：`ctlBWin()` 按 style 给开口盒（glass/loft/siding/condo 不同比例）+ 窗格占用/百叶 hash，`ctlBRoof()` 按 membId 给银/tar/gravel/paver/sedum/slate 图案（0.914m 卷缝、0.6m paver、0.34m 瓦楞）+ fwidth 淡出（客户端 RS30）。单 geometry + faceKind 分支，零额外 draw call。**验证**：compat/core 双平台构建通过；可见建筑群视角 A/B 6.57% 变化、立面带 9.24% 变化、零 GL 错误。临时诊断（roof 分支强制红）确认屋顶 program 挂接链路正常但**屋顶在 deferred lighting 下仍全黑**——这是既有问题（关闭 shader 时同样黑），基色已从 0.5x 提到 0.82x 也无变化，疑为朝上面的 lighting 计算或 macro 建筑盒问题，留待后续排查。**未完成**：分页模式下的 per-fragment NM24 重叠丢弃（当前靠客户端高度缓解，bignear 截图已验证近景地面正确盖住远地面）、rail 细线抗锯齿、roads/roadVerts 链几何、furn 实例（需 enableInstancing）、屋顶样式/窗户纹理 |
| 数据读写 | readerwriter | 优化 | 100% | LoadSceneGLTF 支持 EXT_meshopt_compression（cell.glb 必选项），读写双向 | P1；已完成（2026-11-26）：读侧 LoaderGLTF::decodeMeshoptBufferView 解析 bufferView.extensions（buffer/byteOffset/byteLength/count/byteStride/mode/filter），ATTRIBUTES→decodeVertexBuffer、TRIANGLES→decodeIndexBuffer、INDICES→decodeIndexSequence，含 OCT/QUAT/EXP/COLOR filter；写侧 GltfSceneWriter::compressMeshoptView 裸 meshopt 编码（无长度前缀）+ extensionsUsed 声明，options key `MeshOptCompression=1` 开启；GLB 往返验证通过（work/test_gltf_meshopt.cpp）。处理器层与 MeshOptGeometry wrapper 见 2026-11-24 说明 |
| 数据读写 | readerwriter | 新增 | 100% | LoadSceneGLTF 支持 EXT_mesh_gpu_instancing（cell 原型库实例化） | P1；已完成（2026-11-26/27）：applyMeshInstancing 读 TRANSLATION/ROTATION/SCALE accessor → vertex attrib 槽位 4/5/7（BIND_PER_VERTEX）+ VertexAttribDivisor(1) + setNumInstances + StateSet::setDefine("VERSE_INSTANCING")，并按实例变换 setInitialBound 扩张包围盒（否则两侧实例被视锥裁切）；属性命名遵循 osg_ 前缀：osg_InstanceTranslation(=4)/osg_InstanceRotation(=5)/osg_InstanceScale(=7)，在 Pipeline::applyDefaultStageData 创建 ScriptableProgram 处与 ShaderLibrary::updateProgram 处均 addBindAttribLocation；gbuffer/shadow_cast/forward 三个 vertex shader 加 #ifdef VERSE_INSTANCING 的四元数旋转+缩放+平移（法线同步旋转）。GLCore 下 Pipeline 开启 aliasing 后调用 resetVertexAttributeAlias(false) 改非紧凑布局，避免 osg_MultiTexCoord1/2/4 抢占槽位 4/5/7；addBindAttribLocation 需覆盖全部 4 处自建 Program（Pipeline::applyDefaultStageData、Pipeline::createForwardStateSet、ShadowModule::createShadowCasters、ShaderLibrary::updateProgram）。GLCore 下 divisor 属 VAO 状态，VertexAttribDivisor StateAttribute 在 VAO 绑定前 apply 会报 Invalid VAO bound 且失效，改用 InstanceDivisorCallback（osg::Drawable::DrawCallback，在 VAO 绑定后 set/reset divisor）。构建坑：MSBuild 增量链接会静默不更新 DLL，须删目标产物强制完全链接；且 LoadSceneGLTF.cpp 编进 osgVerseReaderWriter.dll（不是 osgdb_verse_gltf.dll），sdk 安装时两者都要复制。compat 与 core 双平台截图验证均能看到 3 个按实例变换的 quad；日志坑：Found GLTF extensions 与 EXT_mesh_gpu_instancing 均为 OSG_INFO，需 OSG_NOTIFY_LEVEL=INFO |
| 渲染 | pipeline | 新增 | | valdrada.render/0 协议客户端：libhv TCP（[u32 BE 长度][u8 kind] 帧，JSON+blob），render.hello 握手 → render.load/render.state 事件 → render.capture 请求；ATRK v1 二进制块解析（车 52B/行人 44B/信号 1B/车厢 72B） | P1；协议 docs/specs/render-protocol.md + docs/specs/actor-tracks.md；UE 参考实现 ue_client/ValdradaUE/Plugins/ValdradaRender/；模拟核心需 Node.js ≥22 运行时（tools/core/serve.mjs 无头核心） |
| 渲染 | pipeline | 新增 | | 负载集流式管理器：核心下发 cells/chunks/landmarks/tiles 键，128m cell L0 网格 + LOD chunk 屏幕误差细化 + 淡入淡出 + 字节预算驱逐，应答 render.loaded/pending | P1；规则 docs/specs/load-set.md；可借鉴 earth TileManager |
| 渲染 | pipeline | 新增 | | 程序化城市材质与环境系统：地面 20+ 材质段着色、立面着装、ENV 时钟驱动水面/喷泉闭式函数、夜因子（灯光/车灯/窗户）、cityao 天空遮挡采样、天气（雨雪实例化 quad/水洼/浸湿/积雪/树摆） | P2；参照 client/src/world/{materials,weather,sky}.js 移植为 osgVerse shader |
| 模型/动画 | animation | 新增 | | Actor 状态驱动：车辆位姿/轮转/转向/车灯、行人步态相位蒙皮动画（ozz，Rocketbox peds24 与 procedural）、信号头与列车编组 | P2；ATRK 每帧应用，禁止外推（协议要求 draws the state exactly） |
| 渲染 | pipeline | 新增 | | 感知通道：semantic 37 类 id-color pass、instance id buffer、metric depth、labels（3D 盒/遮挡比）、amodal 盒测量（GPU 回读 + CPU 遮挡计算）；逐传感器组 capture（每相机独立 cull 切换 + RGB 相机 TAA 历史槽交换） | P2；类别表由 render.hello 下发（client/src/perception/segRender.js CLASS_ROWS）；结果按 rgba8/class_u8/depth blob 顺序回传 |
| 例程 | tests | 新增 | | valdrada_test：连无头核心跑通 hello→load→state→capture 回环，PythonAPI 示例脚本对照 three.js 输出验证位姿/类别一致 | P1（依赖协议客户端完成）；验证素材：PythonAPI/examples/tutorials/ |
| 数据读写 | readerwriter | 新增 | | USD take 读取插件（TinyUSDZ）：解析 tools/ar34/export 导出的 <shot>.usda（含 dyn_<shot>_f<frame>.json 动态 draw set 与相机轨迹），离线回放验证外观后再接实时协议 | P3；可选路径（实时协议不需要 USD）；TinyUSDZ 无外部依赖、MIT，读 usda 足够，注意验证 sublayer/reference 支持度 |
| —— | —— | —— | —— | **数据连接器能力补齐（2026-12-02 评估）** | —— |
| 插件      | osgdb_gpkg   | 新增 | | GeoPackage 要素读取 | P1；复用内置 sqlite3，解析 `gpkg_contents`/`geometry_columns` 与 GPKG geometry BLOB（WKB），先支持 EPSG:4326/3857；无新依赖，测试数据 `Beijing.osm.geopackage.zip` |
| 插件      | osgdb_ept    | 除虫 | | LAS/LAZ 直接扩展名读取 | P1；当前仅 `xxx.las.verse_ept` 伪扩展名会进入 `readNodeFromLaz`，直接 `.las/.laz` 返回 FILE_NOT_HANDLED；补扩展名分支即可，laszip 已内置 |
| 插件      | osgdb_bim    | 除虫 | | 打通 MicroStation DGN 读取 | P1；`bim_reader` 已有 `DgnReader.cpp`，但 `ReaderWriterBIM::acceptsExtension` 未含 `dgn`；补注册与格式分派即可，无新依赖 |
| 插件      | osgdb_tiff   | 优化 | | GeoTIFF 地理参考 | P2；libtiff 已内置，补 `ModelPixelScale`/`ModelTiepoint`/`GeoKeyDirectory` 解析，输出 GeoTransform 与 CRS；先支持 EPSG:4326/3857，不引入 PROJ |
| 插件      | osgdb_bil    | 新增 | | BIL 栅格读取 | P2；自写 mini 解析器读 `.hdr` + band-sequential 数据并生成 `osg::Image`，无新依赖 |
| 插件      | osgdb_mif    | 新增 | | MapInfo MIF 文本读取 | P2；MIF 是文本交换格式，可解析为 FeatureCollection；无新依赖 |
| 插件      | osgdb_mapinfo | 新增 | | MapInfo TAB/MAP 二进制读取 | P3；MAP 二进制需参考 MITAB/逆向，工作量大；建议先交付 MIF 文本格式 |
| 插件      | osgdb_gml    | 新增 | | GML 要素读取 | P2；复用 rapidxml/现有 XML 扫描，先覆盖 Point/LineString/Polygon 与 srsName，输出 FeatureCollection；不引入 GDAL，CityGML 语义另议 |
| 插件      | osgdb_wms    | 新增 | | WMS 客户端 | P2；GetCapabilities 用 rapidxml，GetMap 按 bbox 取图并复用 libhv/loadFileData；无新依赖，可与 WMTS 合并为 `osgdb_ogc` |
| 插件      | osgdb_wmts   | 新增 | | WMTS 标准客户端 | P2；解析 KVP/REST Capabilities，复用 tms 的瓦片调度与 URL 模板；无新依赖 |
| 插件      | osgdb_odbc   | 优化 | | 空间数据库连接器（PostGIS/Oracle Spatial/DB2/SAP HANA/SQL Server） | P2；扩展现有 ODBC 插件，通过各库 `ST_AsBinary`/`SDO_UTIL.TO_WKBGEOMETRY` 等取 WKB/EWKB 并转 FeatureCollection，运行时用各家 ODBC 驱动；不引入各数据库 SDK，PostGIS 可选 libpq（小） |
| 插件      | osgdb_e57    | 新增 | | E57 点云读取 | P2；写 mini_e57：XML 头 + CompressedVector 位流，先支持 XYZ/强度/颜色，不做全景图；避免 libE57Format（依赖 Xerces-C 等较重组件） |
| 插件      | osgdb_tms    | 优化 | | BingMaps 连接器 | P3；tms 增加 quadkey 模式与元数据请求（picojson 解析），复用 libhv；无新依赖 |
| 插件      | osgdb_grib   | 新增 | | GRIB V1/V2 气象数据读取 | P3；先做 GRIB1/2 simple packing 的 mini 解码；JPEG2000 打包需 openjpeg（较大），PNG 打包可用已有 libpng，暂列外部可选 |
| 插件      | osgdb_ecw    | 新增 | | ECW 影像读取 | P3；ECW 需商业 ERDAS ECW SDK，无法自研；只能作为可选外部依赖或走 GDAL ECW 插件 |
| 插件      | osgdb_kml    | 优化 | | KML 剩余能力补齐 | P3；FeatureCollection/Feature 已接入 `readObject`/`readImage`（不是仅 OSG 原生节点）；剩余 Model 外链加载、gx:Track、NetworkLink 未做 |
| —— | —— | —— | —— | **以下为复核后未见明显缺漏的历史完成项（未做运行时回归）** | —— |
| 编译      |              | 新增     | 100%     | 支持 Static 编译流程 | 优先级：-；选项联动与静态插件注册机制齐全 |
| 编译      |              | 新增     | 100%     | 支持 MinGW 编译流程 | 优先级：-；CMake 与 Setup.sh 分支齐备 |
| 编译      |              | 新增     | 100%     | 解决 ept 插件和 laszip 的 Ubuntu 编译问题 | 优先级：- |
| 编译      |              | 新增     | 100%     | 支持摩尔线程、景嘉微、Quadro、树莓派、RISC-V 编译和测试运行 | 优先级：- |
| 编译      |              | 新增     | 100%     | 支持 Emscripten / WebAssembly 编译流程并输出浏览器端 | 优先级：-；仅 earth_demo 子目录未启用，不影响主流程 |
| 编译      |              | 新增     | 100%     | 通过 Emscripten 支持 WebGL1/2 接口 | 优先级：- |
| 编译      |              | 除虫     | 100%     | VS2017 下 MLT 三处编译错误：Layer 移动构造、std::tuple 缺失、is_signed_v 默认实参 ICE | 优先级：-；已在 aa8ebcd4 修复并经 cl.exe 全翻译单元验证 |
| 编译      |              | 除虫     | 100%     | VS2015 / Windows lottie 插件 / headless SDL 等近期构建修复 | 优先级：-；见 c934e3a7、2b3b5dee、389b040e |
| 编译      | 3rdparty/thorvg | 除虫   | 100%     | VS2017 构建 verse_core 时 tvgStr.cpp:99 的 NAN 表达式报 C2143 | 优先级：-；已用 `std::numeric_limits<float>::quiet_NaN()/infinity()` 替换 C 宏，`osgVerseDependency` 与 `osgVersePipeline` 均构建通过 |
| 编译/渲染 |              | 新增     | 100%     | 支持 Angel 并通过自定义方式切换不同底层（DX/Vulkan） | 优先级：- |
| 渲染      | pipeline     | 优化     | 100%     | 不用 NodeMask 管理 Deferred 场景 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | 低帧率下 Deferred 比 Forward 慢一拍 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | 加入自定义管线后全屏/窗口切换阴影与场景显示错误 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | OSG 3.1.1 Texture2DArray 渲染报错 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | OSG 3.1.1 缩放窗口后多层阴影 resize 问题 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | 摩尔 S50/S80 上延迟与非延迟场景深度融合错误 | 优先级：- |
| 渲染      | pipeline     | 优化     | 100%     | 后处理 Bloom 模糊方法锯齿问题 | 优先级：-；新发现的小物件 Bloom 噪声另立行跟踪 |
| 渲染      | pipeline     | 新增     | 100%     | PBR 透明体前向光照通路 | 优先级：-；完整非 MRT GBuffer 另立行跟踪 |
| 渲染      | pipeline     | 优化     | 100%     | PBR Lighting 通过 LightManager 光源数据表计算多种光照 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | Sponza 法线贴图共享与 metallic 闪烁 | 优先级：- |
| 渲染      | pipeline     | 除虫     | 100%     | 全屏/窗口切换或缩放后多层阴影显示不正确 | 优先级：- |
| 渲染      | pipeline     | 优化     | 100%     | 明确 metallic/roughness 表达与导出方式 | 优先级：- |
| 插件      | plugins      | 新增     | 100%     | libhv 支持多种网络协议替代 curl | 优先级：-；http/https/ftp/ftps 与 POST 均已接线 |
| 插件      | plugins      | 新增     | 100%     | leveldb 数据库读写与 osgb 存储 | 优先级：- |
| 数据读写  | readerwriter | 新增     | 100%     | KTX 纹理读取/写入与纹理压缩 | 优先级：- |
| 数据读写  | readerwriter | 新增     | 100%     | 默认常见图片格式读取（WASM 等场合免插件） | 优先级：- |
| 数据读写  | readerwriter | 新增     | 100%     | 倾斜摄影相邻层/顶层合并与 3dtiles 读取 | 优先级：- |
| 模型/动画 | animation    | 优化     | 100%     | PlayerAnimation 支持直接输入骨骼和动画数据 | 优先级：- |
| 模型/动画 | animation    | 优化     | 100%     | PlayerAnimation 支持外部数据驱动 | 优先级：- |
| 插件      | osgdb_mlt    | 新增     | 100%     | MapLibre Tile（MLT）与 pmtiles 数据读取插件 | 优先级：-；README.md 已列，VS2017 编译问题已修；原 TODO 漏记 |
| 渲染/模型 | plugins/3dgs | 新增     | 100%     | 3D Gaussian Splatting 读取、渲染、简化，以及 vksplat/GaussianTrainer 训练 | 优先级：-；原 TODO 漏记，见 README.md、tests/gaussian_* 与提交 54ad54a7 |
| 系统      | earth_explorer | 新增   | 100%     | Earth Explorer 多供应商 AI 助手与工具调用 | 优先级：-；原 TODO 漏记，见 HELP.zh-CN.md |
| 数据读写  | osgdb_terrain | 新增    | 100%     | Terrarium 高程数据与 OSG 插件体系集成 | 优先级：-；原 TODO 漏记，见 HELP.zh-CN.md |
| 插件      | osgdb_exr/osgdb_lottie | 新增 | 100% | EXR 与 Lottie 动画插件 | 优先级：-；原 TODO 漏记，Windows lottie 构建已修 |
| 系统      | pipeline     | 新增     | 100%     | PerfProfiler / PerfAnalyzer 相机与节点统计 | 优先级：-；性能基线与门禁另立行 |
| 编译/例程 |              | 新增     | 100%     | headless SDL 渲染支持 | 优先级：-；见 389b040e |
| 例程      | modeling     | 新增     | 100%     | AnnotationCluster 标注聚类测试 | 优先级：-；poi_cluster_test 已实例化 |
| 例程      | pipeline     | 新增     | 100%     | NISUpscaler NVIDIA 图像上采样测试 | 优先级：-；forward_pbr_test 已调用 |
| 例程      | ui           | 新增     | 100%     | ImGuiManager 的 3D/RTT 模式（addToTexture）测试 | 优先级：-；imgui_test 已覆盖 |
