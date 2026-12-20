# Game_HumanSculpt — 角色参数化与捏脸开发计划

## 0. 现状与基线（M0，已完成）

- 基础资产：Meta **Momentum Human Rig (MHR) v1.2.2 LOD0**（Apache-2.0）。
- 仓库内的紧凑资产：`assets/models/Characters/mhr/mhr_base_v1.mhrc`
  （7,649,678 bytes / 7.30 MiB，低于单文件 10 MB 限制）。
  包含：
  - 127 根骨骼（名称、父子关系、局部 rest 偏移与预旋转）；
  - LOD0 网格（73,639 唯一顶点 / 75,666 渲染顶点，147,274 三角形）与 UV；
  - 每顶点 top-4 归一化蒙皮（MHR 原始最多 7 个影响）；
  - 全部 117 个 shape vector（45 identity + 72 facial expression），12-bit 量化。
- 不包含：3000 个 pose correctives（原始 2.5 GB）、其它 LOD、FBX、贴图。
- 源数据尺寸实测（v1.2.2 release）：
  - `assets.zip`：198,943,157 bytes；
  - `rig.npz`：4,517,218 bytes（zip 241,332 bytes）；
  - `lod0.npz`：解包 2,764,132,222 bytes（zip 105,456,872 bytes）；
  - `lod1.npz`：解包 692,136,722 bytes（zip 24,270,756 bytes）；
  - `lod0.npz` 中 `shape_vectors` 98.6 MB，`corrective_blendshapes` 约 2.5 GB。
- 运行链路：`MhrAsset` 读取 `.mhrc` → 构建 `PlayerAnimation::JointBinding /
  MeshBinding`（按三角形质心 X 中位数拆成两个 16 位索引子网格，规避 OZZ
  65,535 顶点限制）→ `PlayerAnimation` OZZ skinning 渲染静止姿态。
  已用 `--agent` 截图验证人体网格、材质、HUD 与地面网格正常。
- 注意：MHR 原始权重最多 7 个影响，当前压缩为 top-4；需在形变/动作阶段
  验证关节变形误差，必要时扩展 PlayerAnimation 或保留额外权重通道。

## 1. 总体架构与约束

- 遵循 `AGENTS.md`：不新建 library/CMake target；M0 以 application 形式存在，
  可复用算法/代码逐步放入既有 `osgVerseAnimation` / `osgVerseModeling`
  （例如 morph 求值、形变回调），避免创建独立模块。
- 渲染入口：角色网格始终通过 `PlayerAnimation` 输出（Skeleton + skinned mesh），
  形变层在 skinning 之前修改顶点位置/法线；后续动画、导出、捏脸共用同一套骨架。
- 数据分层：
  1. **基础资产**（可分发、小尺寸）：`mhr_base_v1.mhrc`；
  2. **工程状态**（小、可编辑、可回放）：JSON / 二进制项目文件，保存高层滑块、
     identity/expression 系数、区域变换、雕刻笔触/精度点、预设与混合层；
  3. **重数据包**（可选，单文件预计 >10 MB）：pose correctives、额外 LOD、
     贴图/毛发/服装等；按 Tidewater/Valdrada 模式在首次需要时由下载器放到
     用户目录，不进 Git。
- 坐标/单位：MHR 内部厘米、Y-up；进入 OSG 时转米、保持 Y-up，相机 up=Y；
  后续导出 glTF 时仍是 Y-up，导出 OSGB/Z-up 场景时统一加根旋转。

## 2. 里程碑

### M1 — 形变基础与验证（已完成）

目标：证明 `.mhrc` 中的 45+72 shape vector 与 MHR 参考一致，建立安全的 CPU 形变层。

- 已完成：
  - `MhrAsset` 加载时一次性解包 12-bit shape 数据为 `shapeValues`；`getShapeDelta`
    与 `MhrMorphDeformer` 按 `shapeScales * 12-bit / 2047` 转米累加（45 identity +
    72 expression），展开到渲染顶点并重算面积加权平滑法线（UV seam 共享）；
  - `MhrMorphDeformer` 实现：延迟重算 + 代际跟踪（无变化帧不改写 OZZ 缓冲），
    AVX2 累加（含标量回退）、扁平化的唯一顶点三角形索引；
  - `PlayerAnimation` 增加 `MeshModifierFunc` / `setMeshModifier()` 钩子，
    在 `applyMeshes()` skinning 之前修改每个 OZZ mesh part 的 positions/normals；
    `MhrMorphDeformer` 在应用层驱动该钩子（后续可整体移入 `osgVerseAnimation`）；
  - HUD/键盘切换：0 中性、1 identity 预设、2 expression 预设、3 混合、
    4/5/6 随机 identity/expression/混合（seed 可复现），显示系数计数、
    更新耗时、包围盒与身高；命令行提供 `--morph*` 与 `--verify-morph`；
  - 校验结果：12-bit 量化理论上界 0.0086 mm（限值 0.05 mm）；中性姿态与
    basePositions 误差为 0、法线单位误差 1.8e-7；identity/expression/mix 均
    无 NaN/Inf、包围盒合理（Y 范围约 0.001–1.726 m），`--agent` 截图确认
    网格完整、无撕裂/翻面；稀疏 2 向量交互重算约 0.7–0.9 ms（能效核约
    1.5 ms），全 117 向量压力测试约 4 ms（能效核约 8 ms；仅参数变化时
    触发，无变化帧由代际跟踪跳过）。
  - 待后续：top-4 与原始 top-7 权重在极端动作下的差异，需结合 M4 动作验证。

### M2 — 身体参数化与预设（已完成）

目标：把 MHR 45 维 identity 系数抽象为可用的高层雕刻参数。

- 已完成：
  - `BodyParameters`：29 个高层滑块（Height、Frame、Fullness、Muscle、
    Shoulders、Chest、Bust、Waist、Hips、Seat、Torso depth/length、
    Leg/Thigh length、Thighs/Knees/Calves/Ankles/Foot length/foot width/arch、
    Arm length、Upper arms/Forearms/Wrists/Hand size、Neck length/width、
    Head size）按 Humanoit `parameters.js` 映射到 identity 系数；另加 26 个
    detail 滑块直接覆盖剩余 identity 维度，`--verify-body` 实测 45/45 维可达。
  - 区域 mask + 局部解剖雕刻：从 top-4 蒙皮权重重建 arms/legs/neck mask，
    移植 Humanoit `shape.js`/`regions.js` 的躯干/胸腰臀/四肢/脚部/颈部修正；
    保留 MIT 归属说明 `HUMANOIT_NOTICE.md`。
  - 骨架比例：torso/neck/shoulder/upper-arm/forearm/thigh/shin/foot 长度、
    head size（c_head 缩放）、hand size（wrist 缩放）写入 rest 骨架；通过
    `MhrMorphDeformer` 计算 rest-skeleton delta 对唯一顶点做 LBS，再调用新增的
    `PlayerAnimation::updateBindPose()` 更新 OZZ 骨架与 inverse bind poses，
    保持绑定自洽（验证 bind deviation ~3e-16）。
  - 身高/落地：Height 滑块把最终网格拟合到 145–210 cm 并把最低点对齐 Y=0。
  - 预设与程序化生成：`neutral/slim/athletic/curvy/heavy/anime`（可由
    `assets/models/Characters/mhr/mhr_body_params.json` 覆盖），
    `--body-preset random --body-seed N` / `N` 键可复现随机体型。
  - 交互与持久化：HUD 显示预设、当前滑块/数值/刻度、变形耗时/身高/包围盒/
    项目路径；Up/Down 选滑块、Left/Right 调整（Shift x5）、0 重置、1–6 预设、
    N 随机、Ctrl+Z/Y 撤销重做；`--project` JSON 保存/加载，交互模式默认保存到
    `<exe>/../humansculpt/project.json`，重启自动恢复；agent 模式不写默认项目。
  - 验证结果（`--verify-body`）：所有预设 PASS；55 个滑块 84 个极值用例全部
    finite/单位法线/有可见效果/bind 误差 <1e-3；典型编辑重算平均约 3.6 ms
    （本机 P-core，E-core 约 2 倍）；`--agent` 截图确认 neutral/slim/athletic/
    curvy/heavy/anime 与极端骨架缩放网格完整、关节对齐、无撕裂。
  - 说明：当前比例修改只改变 rest 骨架/绑定，不包含 MHR 204 参数
    `parameter_transform`/pose correctives；后续 M4 可接入完整关节参数。

### M3 — 脸部语义参数与捏脸（MVP 已完成）

目标：实现 Humanoit 级别的“标志点拖动 + 区域比例 + 平滑”捏脸 MVP。

- 已完成：
  - 地标元数据：`assets/models/Characters/mhr/mhr_face_landmarks.json`
    （59 个 landmark：中线/成对，含 unique vertex、mirror landmark index、
    半径与 base cm 坐标；生成脚本 `tools/build_face_landmarks.py`）。
  - 脸部语义参数：36 个滑块（`mhr_face_params.json`：faceWidth、forehead、
    temples、skullDepth、browHeight/Arch/Depth、eyeSize/Space/Height/Depth/
    Tilt/Open/Width、bridge/noseWidth/Length/Depth/tipAngle、cheekbone/
    Height/Volume、mouthWidth/Height/Depth/upperLip/lowerLip/cornerLift、
    jawWidth/Height、chinLength/Depth/Width、earSize/Height/Angle），映射为
    局部椭球软 mask 的平移/旋转/缩放残差；6 个 face preset 可各自独立混合
    最多 3 个（`applyBlend`，CLI `--face-blend`）；body 也新增最多 3 个
    preset 的独立 blend（`--body-blend`）。
  - 捏脸求解器（`FaceSculptEngine`）：
    - landmark 拖动：紧支撑核 `(1-d)^4(4d+1)` 基，正规方程
      `(A^T W A + λI)x = A^T W d`，支持 pins（高权重锚定）、镜像对称、
      多笔触偏移可复现存储；
    - 精确点编辑：同一紧支撑核的局部点位移列表（`PrecisionEdit`，CLI
      `--face-point`、项目持久化）；
    - 平滑：对 landmark/precision 位移场做可选 Laplacian 场平滑
      （`--face-smooth` / 项目保存），带宏观三角形翻转检查；
    - 交互：鼠标直接拖动发光 landmark 标记（屏幕投影拾取 + 相机平面求交 +
      head rest 变换逆映射到 base 空间）；键盘选点/微调/锁定/对称/清除；
      HUD 显示当前滑块、landmark 偏移与工具状态。
  - 表情预览：72 个官方 MHR FACS shape name 与 9 个表情预设
    （neutral/smile/laugh/surprise/blink/jawOpen/showTeeth/frown/browFurrow）；
    `V` 键切换，独立于 identity 雕刻（`--verify-face` 验证 identity 不变）。
  - 项目 JSON v2：body/face 滑块与 blend、landmark 偏移、pins、precision
    编辑、smoothing、expression preset 全量保存/加载；M2 文件向后兼容；
    Undo/Redo 为组合状态快照。
  - 验证结果（`--verify-face`）：元数据 36/59/9；kernel 边界；
    6 个 face preset + blend 全部 PASS；72 个 face 滑块极值用例全部
    finite/单位法线/bind-safe/有可见效果/无宏观翻转（面积 >10 mm² 三角）；
    landmark 拖动目标误差 0.066 mm、镜像误差 0.066 mm、pin 误差 0.000 mm；
    smoothing 与 precision 点编辑 PASS；9 个表情预设全部 PASS 且 identity
    系数不变。P-core 上典型 face/landmark 编辑重算约 3.4–4.5 ms（在部分
    环境/能效核调度下会升高）。
  - 说明/后续增强：当前语义滑块为手工区域变换映射，未接入 Humanoit 的
    patch/DMT/dental/ocular/tissue 等完整头部求解器；precision 为可叠加
    核位移而非多 handle 耦合求解；平滑为 Laplacian 场平滑而非局部切空间
    MLS；牙齿/眼球/舌头未拆分独立材质；高密度 MHR 网格眼部/口腔存在固有
    微三角（<10 mm²）在极端表情下翻转，宏观面片检查通过。

### M4 — 骨骼动画、导出与资产管线（核心已完成，可选项待后续）

- **PlayerAnimation 动画输出**：
  - 支持 rest pose 之外的动作播放（`setPlaying(true,false)`）；
  - 将现有 Mixamo 动画（`Climbing/Dying/...`）重定向到 MHR 骨架：
    MHR joint 命名 → Mixamo 命名的映射表（参考 Humanoit `src/rig/game.js`：
    `root` 层除外，`r_uparm`/`l_uparm` 等映射，注意左右与 T/A-pose 差异）；
  - 必要时补充 MHR `parameter_transform` 到 `.mhrc`（321 参数稀疏变换，
    预计压缩后 <0.5 MB），以便直接驱动关节参数或生成 pose；
  - pose correctives 作为可选重包下载，不默认加载；下载器参考
    `applications/game_tidewater/download_assets.py` 与
    `applications/valdrada/download_valdrada_assets.py`：
    script 复制到可执行文件旁，首次运行校验/下载到 `<exe>/../humansculpt/`，
    带 SHA-256 与超时/错误提示，环境变量可覆盖路径（`HUMANSCULPT_MODEL` /
    `HUMANSCULPT_PACK_DIR`）。
- **导出**：
  - 导出当前角色：OSGB/OSGT、OBJ/GLB；带骨骼/权重/UV/形变目标
    （可选 sparse morph targets）；导出项目时保留参数状态；
  - 若使用 GLB，注意 4 权重（16-bit/8-bit joint）与 morph target 命名约定。
- **资产升级**：
  - 增加 LOD1/2 等紧凑子网格（按需，单文件仍遵守 10 MB 限制）；
  - 可选择添加皮肤/眼睛/牙齿材质 shader 和 UV 贴图（后续内容包）。

- 本阶段已完成（2026-12-20）：
  - `LoadSceneFBX` 新增导出接口 `loadFbxAnimationRetargeted()`：以世界空间旋转
    增量重定向 FBX 动画（源坐标系 Z-up/-Y-front → MHR Y-up/+Z-front），30 Hz
    重采样、四元数符号连续、根位移按骨架高度比例缩放；`alignmentChains`
    可选参考姿态校正（源骨骼局部 +Y aim 方向对齐目标肢体链），解决 Mixamo
    T-pose 套到 MHR A-pose 时手臂过度内收的问题。
  - `MhrAnimation`：57 个 MHR 关节 → Mixamo 骨骼映射表（root、脊柱、颈/头、
    锁骨/上臂/前臂/手、腿/脚/趾、十指），自动查找 `models/Characters/mixamo/`
    资源；默认 in-place（去除水平根位移、保留骨盆垂直运动），`--animation-root-motion`
    或 `T` 键保留水平根位移；`--animation <clip>`、`--animation-paused`、
    `--animation-time <s>`、`--animation-speed <f>`；`Space` 播放/暂停、
    `G` 切换片段；HUD 显示片段/状态/时间/速度/root-motion 模式；身体参数变化时
    按新 bind pose 重建当前活动片段。
  - 导出：`CharacterExport` 提供 `glb/obj/osgb/osgt/project`；GLB 含当前形变
    姿态、127 关节骨架/逆绑定矩阵、4 权重 16-bit 关节索引、UV 与 PBR 材质；
    OBJ+MTL/OSGB/OSGT 为当前姿态静态网格；项目 JSON v2 保留参数状态。
  - 验证：`--verify-animation` 覆盖 5 个片段（57 映射关节、无未解析映射、
    有限矩阵、明显关节运动、in-place 水平漂移 0、root-motion 位移 0.798 m）；
    `climbing/dying/kneeling/taunt/walk` 固定时间截图确认姿态自然、无撕裂；
    M1/M2/M3 三项原有验证继续 PASS；导出文件经 GLB 二进制结构/访问器检查、
    osgconv 回读与 OBJ/项目 JSON 计数检查通过。
  - 仍待后续（可选）：`parameter_transform` 稀疏参数写入 `.mhrc`、GLB
    sparse morph targets / 动画轨道导出、LOD1/2 与独立眼球/牙齿几何。

### M5 — 外观、UI 完善与质量（持续）

- 材质/渲染：
  - 当前固定管线 + headlight 仅用于基础验证；升级到 `StandardPipelineViewer`
    或自定义 skin/clay PBR shader，支持线框/纯色/材质预览切换；
  - 为眼睛/牙齿/舌头（如网格中存在）分配独立材质。
- UI：
  - 从 HUD/键盘扩展为参数面板（滑块、预设下拉、混合轮盘、撤销/重做、
    保存/加载、导出对话框）；
  - 可考虑直接复用 `osgVerseUI` / ImGui / Drawer2D，避免引入 Web 技术栈。
- 自动化测试：
  - 无窗口单测：MHRC 解析、shape 12-bit 解码、权重和=1、bind pose 恒等、
    morph 后无 NaN/包围盒合理；
  - 截图回归：固定 identity/expression/相机，与基线图差异阈值；
  - 性能计数：加载时间、单帧 morph+skinning 毫秒数、内存峰值。
- 许可合规：所有从 MHR 派生的文件保留 Apache-2.0 `LICENSE.txt` 与
  `NOTICE.md`；不引入 MetaHuman/EULA 私有数据；新增第三方资产逐项审计。

- 本阶段已完成（2026-12-20）：
  - **pose correctives（无需下载）**：原始 `corrective_blendshapes_lod0.npz`
    2.65 GB 中 96.9% 为零，3000 个 hidden 仅 2184 个非零、仅 91 种重复顶点
    支撑集；`tools/pack_mhr_correctives.py` 以稀疏第一层激活 + 支撑集去重 +
    X/Y/Z 平面 7-bit 量化 + xz 压缩生成 `mhr_correctives_v1.mhrp`
    （7,532,316 bytes / 7.18 MiB，量化最大误差 0.0695 mm，低于 10 MB
    单文件限制，直接随仓库分发）。`MhrPoseCorrectives` 由 125 关节 6D
    旋转特征评估偏移（平均约 3.4 ms），`MhrMorphDeformer` 在基础形变后按
    身高缩放加入 cm 偏移并重新法线；仅在局部关节旋转变化时刷新，静息态
    保持中性。默认启用，提供 `--correctives`、`--pose-correctives <on|off>`、
    `--verify-correctives`。
  - **ImGui / osgVerseUI 界面**：`SculptUI`（`osgVerse::ImGuiContentHandler`）
    在左上绘制 `Game_HumanSculpt` 面板：Body（预设/随机、55 个分组滑块）、
    Face（预设/Expression、landmark、对称/平滑、36 个滑块）、Animation
    （片段/播放暂停/拖动时间/速度/root motion/pose correctives 开关与统计）、
    Appearance（clay/textured/wireframe 与贴图列表）、Export（前缀/格式/
    导出/保存项目）；与撤销重做、`--project`、`--export` 共用应用回调。
    `--no-imgui` 保留旧 HUD+键盘流程，`--hud` 与面板并存，`--ui-font` 指定字体。
  - **压缩材质贴图**：MHR v1.2.2 不含贴图，`tools/generate_mhr_textures.py`
    程序化生成 5 张 WebP（`skin_albedo/normal/orm` 1024²、`eye_albedo`
    512x256、`teeth_albedo` 512²），合计 372,826 bytes / 0.36 MiB，经
    `osgdb_verse_webp` 解码；`MhrMaterialLibrary` 提供内联皮肤 PBR shader
    （albedo、屏幕空间切线法线、ORM、wrap 光照）。MHR LOD0 为单一皮肤网格，
    眼部/牙齿贴图已加载备用但暂无独立几何可分配。支持
    `--render-mode <clay|textured|wireframe>`、`--texture-dir`、
    `--verify-materials`。
  - 验证：`--verify-correctives` PASS（archive 头、neutral 0、Euler/四元数与
    模型矩阵特征一致、测试位姿 54,821 顶点移动、max 1.65 cm、golden 最大
    差 0.00000 cm）；`--verify-materials` PASS（5 张 WebP、0.36 MB、内联
    shader）；`--verify-morph/body/face/animation` 全部继续 PASS；GLB/OBJ/
    OSGB/OSGT/project 五格式导出正常；UI 默认/Clay/Wireframe/动画截图确认
    静息与动作姿态正常、无着色器错误。
  - 仍待后续（可选）：LOD1/2 子网格（当前不考虑）、独立眼球/牙齿/舌头几何、
    GLB 内嵌贴图/稀疏 morph targets/动画轨道导出、`parameter_transform`
    稀疏参数。

## 3. 关键风险与待决策

| 风险/问题 | 影响 | 应对 |
| --- | --- | --- |
| MHR 原始 7 个骨骼影响压到 top-4 | 极端姿势/肩颈可能失真 | M1 对比误差；必要时扩展 MeshBinding/PlayerAnimation 权重通道 |
| 45 identity / 72 expression 仅为线性基 | 高层滑块映射需要人工/学习拟合 | M2 先做映射表 + 局部解剖修正；预留回归拟合脚本 |
| 无现成脸部 landmarks / 22 patch | 捏脸需要一次拓扑标注 | M3 先用手工坐标/区域 mask + 少量 landmark，逐步扩充 |
| pose correctives / 完整 FBX 数据 >10 MB | 不能进 Git | pose correctives 已稀疏化+量化压缩到 7.18 MiB 常驻 Git；完整 FBX/LOD1/2 后续仍走 Tidewater/Valdrada 首次运行下载 |
| 面部/手指/眼球材质分离 | 导出/贴图/表情质量 | M1/M3 检查 MHR 网格连通岛与 UV，决定拆 mesh 方案 |
| 坐标系与 rest pose 差异 | Mixamo 重定向与导出朝向错误 | 固定 Y-up 米制，建立 rest pose 对照；参考 Humanoit `rig/game.js` |

## 4. 建议的下一步顺序

1. M1 批量 morph 解码 + 与 MHR 参考对比（先确认 12-bit shape 数据正确）。
2. M2 身体滑块 + 预设 + 项目 JSON（先做 HUD/键盘，尽快有“程序化生成”体验）。
3. M3 landmarks + 拖动求解 + 精确点 + 平滑（先用 body/face 基，不依赖额外数据）。
4. M4 重定向 Mixamo 动画 + 导出；之后再做 pose correctives 下载包和材质升级。
