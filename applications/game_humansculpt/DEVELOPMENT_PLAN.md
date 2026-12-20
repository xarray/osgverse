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

### M3 — 脸部语义参数与捏脸（2–4 周）

目标：实现 Humanoit 级别的“标志点拖动 + 区域比例 + 平滑”捏脸 MVP。

- 脸部拓扑与地标：
  - MHR LOD0 头部区域从统一网格中按坐标/骨骼权重（`c_head`、`c_jaw`、
    `c_eye` 等）和连通性划分；
  - 在网格上作者定义 30–60 个脸部 landmarks（眼内外角、眉、鼻梁/鼻翼/鼻尖、
    上下唇/嘴角、颧骨、下颌角、下巴、耳等）及镜像关系，存为元数据文件；
  - 后续可加牙齿/眼球/舌的独立子网格和材质分区（当前 MHR 网格需检查
    UV/连通岛是否已包含这些部分）。
- 语义滑块：
  - 参考 Humanoit `src/head/catalog.js` 定义 faceWidth、forehead、temples、
    skullDepth、browHeight/Arch/Depth、eyeSize/Space/Height/Depth/Tilt/Open、
    noseWidth/Length/Depth/Tip、cheekbone/Volume、mouthWidth/Height/Depth、
    upper/lowerLip、jawWidth/Height、chinLength/Depth/Width、earSize/Height 等；
  - 每个滑块映射到：头部 region 的局部变换（平移/旋转/缩放）+ 局部顶点
    位移函数（受脸部 mask 限制）；先用手工系数表，后续可用回归拟合到 45 维
    identity 基或局部 residual。
- 捏脸求解器（优先移植 Humanoit 小模块，数学独立于 MetaHuman 拓扑）：
  - **标志点拖动**：`(A^T W A + λI)x = A^T W d`（`head/sculpt.js`），其中
    A 为局部 morph/区域基，支持 pins、对称、阈值限制、稳定化；
  - **精确点编辑**：紧支撑核 `(1-d)^4(4d+1)` + 多 handle 联立求解
    （`head/precision.js`）；
  - **区域变换**：带软边界、对称联动的平移/旋转/缩放（`head/regions.js`）；
  - **平滑**：局部切空间二次 MLS（`head/smoothing.js`）和笔刷
    （`head/relax.js`），带三角形翻转保护；
  - **笔触/持久化**：每个笔触记录解析后的系数增量，重放不累积误差
    （`head/strokes.js`）；Undo/redo 与 sealed layer 结构参考 `operations.js`。
- 预设混合：
  - 最多 3 个 face/body preset 按权重混合 identity 系数、局部变换和残差；
  - 支持身体/脸分别混合，参数改变时更新求解结果。
- 表情预览：
  - 72 个 facial expression shape vector 驱动表情滑块/预设
    （neutral/smile/laugh/surprise/blink/jawOpen 等）；
  - 表情不写入身份雕刻结果，独立开关。
- 验收：拖动 landmark 实时变形且邻居平滑、对称一致；可锁定/清除 landmark；
  保存项目后重开网格与编辑前一致；脸部在 rest / expression 下无穿插。

### M4 — 骨骼动画、导出与资产管线（2–3 周）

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

## 3. 关键风险与待决策

| 风险/问题 | 影响 | 应对 |
| --- | --- | --- |
| MHR 原始 7 个骨骼影响压到 top-4 | 极端姿势/肩颈可能失真 | M1 对比误差；必要时扩展 MeshBinding/PlayerAnimation 权重通道 |
| 45 identity / 72 expression 仅为线性基 | 高层滑块映射需要人工/学习拟合 | M2 先做映射表 + 局部解剖修正；预留回归拟合脚本 |
| 无现成脸部 landmarks / 22 patch | 捏脸需要一次拓扑标注 | M3 先用手工坐标/区域 mask + 少量 landmark，逐步扩充 |
| pose correctives / 完整 FBX 数据 >10 MB | 不能进 Git | 采用 Tidewater/Valdrada 首次运行下载；精简渲染/捏脸基座常驻 Git |
| 面部/手指/眼球材质分离 | 导出/贴图/表情质量 | M1/M3 检查 MHR 网格连通岛与 UV，决定拆 mesh 方案 |
| 坐标系与 rest pose 差异 | Mixamo 重定向与导出朝向错误 | 固定 Y-up 米制，建立 rest pose 对照；参考 Humanoit `rig/game.js` |

## 4. 建议的下一步顺序

1. M1 批量 morph 解码 + 与 MHR 参考对比（先确认 12-bit shape 数据正确）。
2. M2 身体滑块 + 预设 + 项目 JSON（先做 HUD/键盘，尽快有“程序化生成”体验）。
3. M3 landmarks + 拖动求解 + 精确点 + 平滑（先用 body/face 基，不依赖额外数据）。
4. M4 重定向 Mixamo 动画 + 导出；之后再做 pose correctives 下载包和材质升级。
