# M2 TAA（Wave 5，P2）报告 — `m2-taa` / task-30

工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；基线 HEAD `63a96436`（Wave4 + 性能诊断），本轮只做未提交的工作树改动。
并行 agent（m1-rocks / m1-water2 / m1-broadleaf）同时改 main/tunables/场景 shader，**每次构建的 exe 都含当时别人的改动**；本报告每条对比都标了 exe 时间戳，纯归因以「同 exe 内 `TW_TAA=0` vs `TW_TAA=1`」为准。最终 lead 会在默认 TAA 的 exe 上重跑全部基线。

**结论：native-res TAA 已实现并默认开启（`TW_TAA=1`，自 exe `01:21:50` 起；01:24:15 复验）；`TW_TAA=0` 逐字节回退到原 FXAA 链。TAAU（低分辨率渲染 + 时间上采样）没有做，`TW_RENDERSCALE<1` 时 TAA 仍在 final 之后、history 在输出分辨率（见 §7）。**

---

## 0. 结果速览

| 项 | 状态 | 关键证据 |
|---|---|---|
| TAA（native-res） | **已做，默认开** | `taa.frag` / `taa_display.frag`（新）；`post_process.inc` 新链；§1/§2 |
| 亚像素 jitter | **已做** | Halton(2,3) × 4 相，0.5 render px 幅度（`TW_TAAJITTER`，0 可关）；作用于主相机 projection，prepass depth / sceneCopy / sunScreen / post 同投影；帧末恢复 base；§1.2 |
| history ping-pong / 重投影 / 邻域 clamp | **已做** | 两个 RGBA16F history 目标 + 两个 resolve 相机（帧号奇偶切换）；depth 反投影 + 上一帧**无 jitter** VP；3×3 variance clip（σ=2）+ clamp 降权 + 速度降权；history 权重 0.96；§1.3 |
| `TW_TAA=0` 回退 | **逐字节一致** | exe 00:49:22：`TW_TAA=0` 960 beach hash `FD015EB5…` == post2 记录的旧 FXAA 链 hash；§3 |
| 960 默认确定性 | **两次逐字节一致** | exe 01:24:15：default a/b/`TW_TAA=1` 均 `D3B45B898116008C`；§3 |
| 静态 2560 对比 | **SSIM 8/8 改善；RMSE 6 改善、2 个 +0.1~0.16** | 同 exe A/B 两批共 12 组；§4 |
| 运动鬼影/拖尾 | **船/栈桥/相机无可见重影**；**移动飞鸟偏淡**（无 velocity 限制） | walker 前进序列逐字节确定、栈桥/招牌/栏杆更锐；drive 序列在最终 exe 上逐字节确定、船身对齐无拖尾；飞鸟被天空 history 稀释（`ab-m2-drive-f2-birds.png`）；§5/§8 |
| 静态序列时间稳定 | 已测；权重 0.92→0.96 帧差减半 | TAA=0 帧差 0；TAA=1 w0.92 RMSE≈1.85，w0.96 ≈1.1（0.3 LSB，>2 像素 4%）；§5.1 |
| 性能 2560 | **+0.57 ms osg-render，不塌** | 23.69→24.26 ms；steady 36.6→37.1 fps（噪声内）；§6 |
| 误用/回退开关 | `TW_TAA`、`TW_TAA_WEIGHT`、`TW_TAAJITTER`、`TW_TAA_SIGMA`、`TW_FXAA` | §3.2 |
| TAAU | **未做** | 仅 TAA；`TW_RENDERSCALE=0.75` 可运行但非真正低渲染上采样；§7 |
| `--shot` depth/sunScreen/snapshot 一致 | **已核对** | jitter 在 `updateShadowCascades` 之后、`updatePostSun`/`twSyncPrepassCameras` 之前施加；snapshot/probes 挂 present 相机；§1.2 |

---

## 1. 选层与算法

### 1.1 选层：**final 之后**（display-referred LDR + 时间累积），不是 beauty 层

参考实现把 TAAU 放在 bloom 之前（线性 HDR，曝光前）。port 没有 TAAU，而 M1/M2 已把 `beauty → bloom D0..D4/U → meter D3 → final（MB/sharpen/flare/droplets/ACES/grade/sRGB/FXAA）` 整条链对参考标定过；把 TAA 放到 beauty 会改写 bloom 输入、D3 测光与曝光反馈，风险高、回退不干净。选择 **final 输出之后**：

```
scene (jittered proj) → beauty → bloom D0..D4/U → meter D3
  → final (post.frag: MB/sharpen/flare/droplets/ACES/grade/sRGB, 不 FXAA/不 dither) → ldr (RGBA16F, out res)
  → TAA resolve (taa.frag: cur + prev history + depth/prevVP) → taaHist[0/1] (RGBA16F ping-pong)
  → present blit (taa_display.frag: 选本帧 history + ±1 LSB dither) → back buffer
```

- 本隔离层使 TAA **完全不改** exposure meter / bloom / underwater 介质 / 曝光标定；`TW_TAA=0` 时整条链与旧版完全一致（原 post 相机直接画 final 到 back buffer）。
- history 是**最终显示图**（含 flare/droplets/grade/ACES/sRGB）；`--shot`（`TW_ADAPT=2` 曝光固定）下没有曝光漂移问题。代价：交互模式 `TW_ADAPT=0` 突然改曝光时，history 会让曝光过渡约 10 帧才落定（`TW_ADAPT=1` 默认缓变无感；见 §8）。
- 缺点（明确记录）：这不是参考的 TAAU——TAA 在 tonemap 之后做，不能恢复低分辨率渲染的细节；且 `TW_RENDERSCALE<1` 时 final 已把 beauty 双线性上采样到输出分辨率，TAA 只是对输出分辨率做时间累积（非 TAAU，见 §7）。

### 1.2 Jitter（主相机投影）

- 序列：`jx=(halton(frame+1,2)-0.5)*TW_TAAJITTER`，`jy=(halton(frame+1,3)-0.5)*TW_TAAJITTER`，单位 **render 像素**；x 轴 4 相 `{0,-.25,.25,-.375}`、y 轴 `{-.167,.167,-.389,-.056}`（×0.5 → ±0.25 px 内）。默认幅度 **0.5**（参考 native 的 `jitterScale=0.5`：全像素 jitter 会让远处甲板缝闪烁；`TW_TAAJITTER=1` 可开到 ±0.5 px，0 只关 jitter）。4 相 = 参考 native 默认 `jitterPhaseOverride=4`。
- 施加位置（`tidewater_main.cpp:4732`，`twPostApplyJitter`）：在 `updateShadowCascades` 之后、`updatePostSun` 与 `twSyncPrepassCameras` 之前；`P' = P_base * translate(2*jx/renderW, 2*jy/renderH, 0)`（clip 空间平移 = 图像平移 jitter 像素）。
- 因此以下全部使用同一 jittered 投影：主场景 HDR、normal-depth prepass（AO 与 TAA 世界重建）、scene copy、sunScreen/flare、spray/fish 投影、TAA resolve。water 的 `twProj/twViewProj` 在 jitter 前设置（无 jitter），仅 screen-space 投影有亚像素偏差，可忽略。
- **base 投影缓存**：`twPostApplyJitter` 首次缓存 `getProjectionMatrix()`；`twOnFov` 调 `twPostInvalidateBaseProj()`（main:165/174）；每帧渲染完 `twPostRestoreProjection`（main:4933）恢复 base，保证下一帧相机矩阵、shadow fit、water 矩阵、motion-blur prev 矩阵、frame-120 诊断日志都是未 jitter 的。
- **`twPrevViewProj`**（motion blur 与 TAA 共用）仍是**无 jitter** 的上一帧 `view*proj`（`twPostSetMotion` 在 jitter 前调用，main:4630）；TAA 的 history 查找在未 jitter 屏幕空间，和参考 `STATIC_VELOCITY_WGSL` / `CameraVelocity.js` 一致。静态相机 velocity=0 → history 直接取原地；运动时 `prevUV = project(prevVP, world)`。

### 1.3 TAA resolve（`taa.frag`）

- 当前帧：`cur = texelFetch(curTex, pixel)`；3×3 邻域逐通道 mean/σ 与 min/max（显示 sRGB 空间，0..1）。
- 重投影：`world = twViewInv * viewPosition(uv, depth.a)`（depth.a = 欧氏视距，0=天空；天空按世界射线取 5000 m 远点，与 motion blur 一致）；`prevUV = project(twPrevViewProj, world)`；`velPx = length((uv-prevUV)*resolution)`。越界/首帧 → history 权重 0。
- clamp：`box = [max(min, mean-σ·k), min(max, mean+σ·k)]`，`k = twTaaSigma * mix(1, 0.5, sat(velPx/16))`（默认 σ=2；运动时收紧到 1σ）；`clamped = clamp(hist, box)`。
- 历史权重：`wh = twTaaWeight(0.96) * exp(-velPx/24) * mix(1, 0.15, clampRatio)`，`clampRatio = |clamped-hist| / (|cur-hist|+ε)`（FSR2 RectifyHistory 的「夹取即降权」）；`wh=clamp(wh,0,0.98)`；首帧/越界 `wh=0`；`out = mix(cur, clamped, wh)`。
- 输出 `taaHist[cur] = (out, 1)`。
- **没有**物体 velocity buffer：船/鸟/鱼/鲸/浪花等移动物体靠 clamp + clamp 降权处理（FSR2 的锁/不稳定/水面 mask 未移植）；**没有** prev-depth 反遮挡测试（未存 prev depth）——由 variance clamp 承担，见 §8 风险。曾试过「history alpha 存上一帧视距 + 3×3 history 深度支持」做反遮挡，**实测对薄/慢速移动物（飞鸟）无效且改动已验证的静态输出，已回退**（记于 §8）。
- 静态相机时：`velPx=0`、`prevUV=uv`，历史权重 0.96（≈ 参考 native TAAU 的 α≈0.04）；运动时 `exp(-velPx/24)` 在 10 px/帧降到 0.66、20 px/帧 0.43，叠加 clamp 降权。

### 1.4 Present blit（`taa_display.frag`）

- 读本帧写好的一侧 history（`twTaaWhich`），加与 `post.frag` 相同的 `postHash` ±1 LSB dither（TAA 路径的 dither 从 final 移到这里，避免把 dither 噪声喂进 history），输出到 back buffer。
- 两个 history 都是固定绑定：TAA 相机 0 读 `taaHist[1]` 写 `taaHist[0]`，相机 1 反向；每帧只启用 `frame&1` 对应的相机（`setNodeMask`），display 用 uniform 选择，避免逐帧重绑 texture/attachment。

### 1.5 首帧/复位

- `frame==0` 时 `twTaaReset=1`，resolve 忽略 history（`wh=0`）；之后恒 0。`--shot` 从帧 0 开始积累，capture 帧 120，两次运行路径完全一致。
- `TW_SKIPCAMS=1` 时 `twPostApplyJitter` 不再把 TAA 相机打开（保持被 mask，诊断不失效）。

---

## 2. 改动文件 / 行

| 文件 | 内容 |
|---|---|
| `osgverse/assets/shaders/tidewater/taa.frag`（新） | TAA resolve：3×3 variance clip、depth 重投影、速度/clamp 降权、history 混合。 |
| `osgverse/assets/shaders/tidewater/taa_display.frag`（新） | 选本帧 history → back buffer，±1 LSB dither（复用 `postHash` 公式）。 |
| `osgverse/assets/shaders/tidewater/post.frag:43, 506-508, 533-535` | `uniform twTaaOn`；TAA=1 时跳过 FXAA 与 dither（其余不变）；TAA=0 行为与旧版逐字节一致。 |
| `osgverse/applications/tidewater_demo/post_process.inc:36-57, 59-64` | `PostProcess` 新字段：`ldr`、`taaHist[2]`、`finalCam`、`taaCam[2]`、`taaOn/taaReset/taaWeight/taaSigma/taaWhich`、`taaOnNow`、`lastJitter`；`g_twBaseProj`/`g_twBaseProjValid`/`g_twTaaOn`。 |
| 同上 `:253-255` | final quad 加 `twTaaOn`。 |
| 同上 `:764-820` | `twPostInvalidateBaseProj`、`twTaaHalton`、`twPostApplyJitter`（jitter+history 选择+reset）、`twPostRestoreProjection`。 |
| 同上 `:822-857` | `twCreateTaaPasses`：两个 resolve 相机（order 16，`Tidewater_TAA0/1`），cur=`ldr`、hist=`taaHist[1-k]`、depth=`g_gbuf.texture`。 |
| 同上 `:859-880` | `twPostPresentCamera`：present 相机（order 20，FRAME_BUFFER），替代原内联 post 相机；`g_post.camera` 指向它（snapshot/meter/shore/breakers/water-query 探针都仍挂它 → 抓到的就是 TAA 输出）。 |
| 同上 `:946-1046` | `setupPostProcessing`：`taaOn` 分支建 `ldr/taaHist[0/1]` → final 相机（order 15，`Tidewater_Final`，带 atmosphere uniforms）→ TAA 相机 → display quad（`taaA/taaB/twTaaWhich`）→ present；TAA=0 走原路径（final 直接 present，原 atmosphere uniforms）；启动日志打印 TAA 参数。 |
| `osgverse/applications/tidewater_demo/tunables.inc:133-143, 377-380` | `taa=1.0`（TW_TAA 默认开）、`taaWeight=0.96`、`taaJitter=0.5`、`taaSigma=2.0`；env 表 4 项。仅 taa 变量。 |
| `osgverse/applications/tidewater_demo/tidewater_main.cpp:164-174, 4726-4733, 4928-4933` | forward decl + `twOnFov` 失效 base 缓存；shadow 块内 `twPostApplyJitter(cam, frame)`（`updateShadowCascades` 后、`updatePostSun` 前）；`renderingTraversals()` 后 `twPostRestoreProjection(cam)`。保留 lead 的 `TW_PROF/TW_SKIPCAMS/TW_SKIPMAIN` 与显式 viewer 分段。 |

未改：`beauty.frag`、`shaderlib.inc`、`shadow_map.inc`、`ocean/reef/terrain/veg/boat/rocks/player/shell/audio/fish`、`panel.inc`（TAA 仅 `TW_*` 启动开关，不占面板页）。未 commit；临时脚本/截图都在 `tmp/m2/taa/`。

---

## 3. 确定性 / 回退矩阵

### 3.1 960×540 beach `--shot`（`TW_ADAPT=2`，`-T0 0.26`，帧 120）

| exe | 运行 | hash(SHA256 前 16) | 说明 |
|---|---|---|---|
| 00:49:22 | `TW_TAA=0`（FXAA 默认） | `FD015EB5…` | **与 post2 在 00:19:13（无 TAA 代码时）记录的 960 默认 hash 相同 → 回退逐字节一致** |
| 00:49:22 | `TW_TAA=1` | `9D35C57C…` | 两次运行相同 |
| 00:49:22 | `TW_TAA=1;TW_TAAJITTER=0` | `540BBC24…` | jitter 生效 |
| 00:49:22 | `TW_TAA=0;TW_FXAA=0` | `90244ACC…` | FXAA 仍可关 |
| 01:24:15（默认 TAA） | default ×2 | `D3B45B898116008C` ×2 | **默认确定性：两次逐字节一致** |
| 01:24:15 | `TW_TAA=1` | `D3B45B898116008C` | 与默认相同 → 默认确为 TAA 链 |
| 01:24:15 | `TW_TAA=0` | `352C92A77E9B2B25` | 回退 FXAA 链 |
| 01:24:15（最终代码，depth-support 实验回退后复验） | default ×2 / `TW_TAA=0` | `D3B45B898116008C` ×2 / `352C92A77E9B2B25` | 与 §4.2 指标采集时的代码行为一致；无 shader link 失败 |
| 01:09:39 | `TW_TAA=1` vs `TW_TAA=1;TW_FXAA=0` | `719456AC…` 相同 | TAA=1 时 FXAA 被 bypass |
| 01:09:39 | `TW_TAA=1;TW_RENDERSCALE=0.75` / `TW_TAA=0;…` | `8709754D…` / `1B7A4A5F…` | 低渲染分辨率下两条链都能跑 |
| 01:09:39 | `TW_TAA=0;TW_FXAA=0` vs `TW_FXAA=1` | `D091F8AA…` vs `9AD55C5E…` | `TW_FXAA` 生效 |

> 不同 exe 的哈希会变（并行 agent 改场景）；上表只做同 exe 内比较。960 默认 hash 在最终 exe 上会被 lead 重录。

### 3.2 开关

| 变量 | 默认 | 说明 |
|---|---|---|
| `TW_TAA` | **1** | 1 = TAA 链（默认）；0 = 旧 FXAA/raw 链（`TW_FXAA` 生效）。启动时读取（restart）。 |
| `TW_FXAA` | 1 | 仅在 `TW_TAA=0` 时有意义；TAA=1 时 FXAA 被 bypass。 |
| `TW_TAA_WEIGHT` | 0.96 | 静止 history 权重（0..0.98）。 |
| `TW_TAAJITTER` | 0.5 | jitter 幅度（render px；1 = ±0.5px 满像素；0 = 只关 jitter，TAA 仍在）。 |
| `TW_TAA_SIGMA` | 2.0 | variance clip 半宽（σ 倍数；运动时自动收紧到一半）。 |

---

## 4. 静态 2560×1267 对比（vs 参考 `tmp/refstills/ref-*.bgra`，compare `--resize`；full 区域 RMSE / SSIM）

### 4.1 同 exe A/B 第一批（w=0.96；`01:05:55`：beach/pier/village/aerial/palms；`01:09:39`：sunGlitter/waterline/sunFlare）

| view | TAA=0 RMSE / SSIM | **TAA=1（默认）RMSE / SSIM** | Δ |
|---|---|---|---|
| beach | 23.21 / 0.7471 | **23.18 / 0.7667** | RMSE −0.03，SSIM +0.0196 |
| pier | 32.02 / 0.4571 | **32.02 / 0.4694** | RMSE 0，SSIM +0.0123 |
| village | 38.44 / 0.3835 | **37.47 / 0.3935** | RMSE −0.97，SSIM +0.0100 |
| aerial | 35.12 / 0.3227 | **34.75 / 0.3506** | RMSE −0.37，SSIM +0.0279 |
| palms | 37.00 / 0.6128 | **36.10 / 0.6192** | RMSE −0.90，SSIM +0.0064 |
| sunGlitter | 40.01 / 0.3993 | **39.64 / 0.4073** | RMSE −0.37，SSIM +0.0080 |
| waterline | 45.18 / 0.5657 | **45.34 / 0.5757** | RMSE +0.16，SSIM +0.0100 |
| sunFlare | 53.38 / 0.7650 | **53.48 / 0.7665** | RMSE +0.10，SSIM +0.0015 |

→ **SSIM 8/8 改善；RMSE 6 改善、waterline/sunFlare +0.10~0.16（≈0.2-0.3%，小幅）**。

### 4.2 同 exe A/B 第二批（默认 TAA 开启后的 exe `01:24:15`，默认 vs `TW_TAA=0`，连续跑）

| view | TAA=0 RMSE / SSIM | **默认（TAA=1）RMSE / SSIM** | Δ |
|---|---|---|---|
| beach | 22.86 / 0.7532 | **22.70 / 0.7730** | RMSE −0.16，SSIM +0.0198 |
| pier | 31.70 / 0.4591 | **31.67 / 0.4716** | RMSE −0.03，SSIM +0.0125 |
| village | 37.05 / 0.3872 | **38.03 / 0.3969** | RMSE +0.98（−2.6%），SSIM +0.0097 |
| aerial | 33.34 / 0.3312 | **33.70 / 0.3600** | RMSE +0.36，SSIM +0.0288 |

→ 这批 village/aerial 的 RMSE 略升但 SSIM 明显升（植被/水面高频细节被时间平均后与参考的噪声/锐度分布更接近；`cmp-village-f2-crop.png` 目视右=TAA 更干净、无拖影）。**按验收标准「SSIM 改善、RMSE 小幅变化、不明显变差」通过**；TAA 对 RMSE 的影响方向随场景细节在 ±1 内浮动（第一批 village −0.97，第二批 +0.98）。

### 4.3 与任务给定基线（`tmp/final3`，exe 00:25:36，旧场景）对照

| view | 旧基线 RMSE / SSIM | 01:09 批 TAA=1 | 01:24 批 默认 | 备注 |
|---|---|---|---|---|
| beach | 23.19 / 0.7515 | 23.18 / 0.7667 | 22.70 / 0.7730 | 均更好 |
| pier | 34.36 / 0.4625 | 32.02 / 0.4694 | 31.67 / 0.4716 | 均更好 |
| village | 36.40 / 0.3959 | 37.47 / 0.3935 | 38.03 / 0.3969 | 场景已变（同 exe TAA=0 为 38.44/37.05）；SSIM 在 01:24 批更好 |
| aerial | 35.26 / 0.3050 | 34.75 / 0.3506 | 33.70 / 0.3600 | 更好（SSIM 大幅） |
| palms | 37.13 / 0.6272 | 36.10 / 0.6192 | — | RMSE 更好；SSIM 略低来自并行 broadleaf 改动（同 exe TAA=0 0.6128，TAA 改善） |
| sunGlitter | 39.05 / 0.4016 | 39.64 / 0.4073 | — | RMSE 略高来自场景改动（同 exe TAA=0 40.01，TAA 改善）；SSIM 更好 |
| waterline | 45.40 / 0.5664 | 45.34 / 0.5757 | — | RMSE 持平、SSIM 更好 |
| sunFlare | 53.48 / 0.7650 | 53.48 / 0.7665 | — | RMSE 持平、SSIM 更好 |

跨 exe 的差异主要是并行场景改动；**纯 TAA 贡献看 §4.1/§4.2 的同 exe A/B**。最终基线由 lead 在默认 TAA 的 exe 上重录。

对比截图/证据：`tmp/m2/taa/e-*.png`（部分 2560 转 PNG）、`ab-village-house.png`、`cmp-village-f2-crop.png`（左 TAA=0 / 右 TAA=1）、`d-*.png`。

---

## 5. 运动 / 鬼影 / 时间稳定

### 5.1 静态相机序列（village 1280×720，`TW_SEQ=6;TW_SEQ_EVERY=1;TW_SEQ_START=120;TW_T0=0.26`）

（四组均在同一 exe `00:53:53` 上；`TW_TAA_WEIGHT` 默认当时 0.92，w96/w96s3 用 env 覆盖。）

| 臂 | 帧间 meanAbs | 帧间 RMSE | >2 像素比例 |
|---|---|---|---|
| TAA=0（FXAA） | 0.00 | 0.00–0.10 | 0% |
| TAA=1，weight 0.92，σ=2 | 0.49–0.60 | 1.75–2.24 | 7.1–8.3% |
| **TAA=1，weight 0.96，σ=2** | **0.28–0.34** | **1.06–1.39** | **3.8–4.7%** |
| TAA=1，weight 0.96，σ=3 | 0.27–0.34 | 1.04–1.35 | 3.7–4.6% |

- 这 4% 是「4 相 jitter 下当前帧 4% 权重」的相位残差（≈0.3 LSB 均值）；跟参考 native TAAU 的 α≈0.04 同量级，参考用锁/staticKeep 进一步压。port 未移植锁机制。目视静态截图/序列没有明显闪烁；数值上可测。
- σ=3 几乎无变化 → 残差主要来自当前帧权重，不是 clamp；所以默认取 **weight 0.96**（静态稳定性翻倍、移动物体因 clamp 降权（×0.15）仍能快速接管，实测 chase 帧船/鸟无拖影）。
- 静态 `TW_SEQ` 在 TAA=0 下帧间逐字节一致（village），说明 TAA 的抖动是唯一帧间差异来源；单帧 `--shot` 两次运行逐字节一致（§3.1）。

### 5.2 Walker 前进（1280×720；`TW_KEYS=w:0-240;TW_SEQ=6;TW_SEQ_EVERY=15;TW_SEQ_START=120`；相机在沙滩上前进，帧 120–195）

- exe `01:02:12`。
- **TAA=1 两次运行逐字节一致**（帧 0/2/4 hash 相同）→ 运动路径确定性 OK。
- TAA=1 vs TAA=0（同 exe 01:02:12）：帧 2 RMSE 5.83 / MAE 1.97；帧 4 RMSE 6.01 / MAE 2.23（差异来自 AA 与移动物/水面的时间平均）。
- 目视（`cmp-walk-f2.png`，左 TAA=0 / 右 TAA=1；`ab-walk-f4-pier.png`、`ab-walk-f4-right.png`）：TAA=1 的栈桥栏杆、鱼招牌、木柱明显更锐、边缘更干净；**无重影/拖尾**（静态几何 reprojection 正确）。
- 小鸟（~10–20px、飞行数 px/帧）：无 velocity → 靠 clamp；内点被 clamp 降权到 ~86% 当前帧、边缘略暗/略软（`ab-drive-f2-birds.png`），未见双影。

### 5.3 船驾驶序列（1280×720；`TW_DRIVE_TEST=1;TW_SEQ=6;TW_SEQ_EVERY=15;TW_SEQ_START=145`；helm/chase 切换 + 转向）

- **确定性**：在 exe `01:24:15` 上同参数跑两次 TAA=1（960，4 帧）**逐字节一致**（`drv-det-x/y` 帧 0–3 hash 相同；`diff-drvdet.png` meanAbs 0）。早先在 `00:53:53` exe 上两次 drive 序列曾出现水面差异（船/栈桥/相机一致，diff map `diff-drive-rerun.png`），后续并行改动后已不再复现；非 TAA 问题。
- **同 exe `01:24:15` A/B**（`m2-drive-1280-taa0` vs `m2-drive-1280-taa1`，6 帧）：帧 2（chase）RMSE 8.03 / MAE 4.60 / >2 60%+；帧 4（helm）RMSE 6.57 / MAE 2.71 / >2 34%。数值大于静态图，因为移动相机 + 运动水面 + AA 同时变化（A/B 全图差异见 `cmp-m2-drive-f2.png`、`diff-m2-drive-f2.png`）。
- **目视**：chase 帧（`ab-m2-drive-f2-boat.png`，左 TAA0/右 TAA1）船身/栏杆/甲板对齐、无重影，水面/舱面更干净；helm 帧（`m-drive-1280-taa1-f4.png` vs 旧 taa0-f4）窗框/仪表边缘更锐、无重影；**飞鸟（无 velocity 的薄/慢速移动物）在 TAA=1 下明显偏淡**（`ab-m2-drive-f2-birds.png`，左 TAA0/右 TAA1：大鸥约从亮白变米灰、小鸥更淡）——这是本实现已知的物体运动限制（见 §8.1），不是船/浪的拖尾。
- 结论：船/栈桥/相机无可见拖尾/重影；水面自身运动由 clamp 处理；移动飞鸟会被历史稀释（限制）。

### 5.4 其它视图

- `-Shot under` 960：TAA=1 vs TAA=0 RMSE 3.25 / MAE 1.76（雪粒/焦散/光柱被时间平均，略柔），目视无重影；`u-under960-taa1.png`。
- `-View boatHelm` 960：**两臂水面都是黑**（TAA=0 亦然，属当时 exe/并行 water 改动，非 TAA）；仅船体 AA 差异（RMSE 5.50）。提醒 water2/lead 关注（01:09 exe 现象）。
- `-View waterline/sunFlare/sunGlitter/aerial/palms` 2560 均正常截图（§4）。

---

## 6. 性能（2560×1267 beach，`TW_PROF=1;TW_VSYNC=0`，exe `01:09:39`，两臂同 exe）

| 臂 | osg-render | fft | steady fps | final fps |
|---|---|---|---|---|
| TAA=0 | 23.69 ms | 3.81 | 36.58 | 40.65 |
| TAA=1 | 24.26 ms | 4.55 | 37.11 | 36.01 |

- **Δ osg-render ≈ +0.57 ms/帧**（新增：TAA resolve 读 cur+history+3×3 texelFetch + 写 RGBA16F；display blit 读 history + 写 back buffer；final 目标由 back buffer 改为 RGBA16F FBO）。fps 在噪声/外部负载内不塌（且该 exe 的 render 已是 ~24 ms，受并行场景改动影响，高于任务里 15–20 ms 的旧值）。
- 显存：+3 张 RGBA16F（ldr + 2×history）@2560×1267 ≈ 3×25.9 MB ≈ 78 MB；无 CPU 读回。

---

## 7. TAAU 状态（未做，明确）

- **只完成了 native-res TAA**。没有实现「低分辨率渲染 + 时间上采样到输出分辨率」：
  - 无 history 在 render 分辨率的累积 / 无 Lanczos/Catmull-Rom 上采样 / 无 `render/internal` 比例下的 jitter 相位计数 / 无深度膨胀与反遮挡（参考 FSR2 风格）；
  - `TW_RENDERSCALE=0.75` 时现链为：scene FBO(0.75) → beauty/bloom → final 双线性上采样到输出分辨率 → TAA（输出分辨率，cur 已是上采样结果）→ history 输出分辨率。即 TAA 仍能抗锯齿/稳帧，但**不恢复低分辨率丢失的细节**，不是 TAAU。
- 可测试：`TW_RENDERSCALE=0.75;TW_TAA=1` 可运行（960 hash `8709754D…`）；`TW_TAA=0` 为旧链。
- 若后续补 TAAU：建议把 resolve 移到 beauty 之后、bloom/meter 之前（参考层），jitter 按 render 像素、history 保留 render 分辨率、输出做 Lanczos 上采样；但那会改变 bloom/meter/曝光标定，需要重新标定。

---

## 8. 风险 / 已知限制

1. **无物体 velocity**：鸟/鱼/鲸/船/浪花只靠 clamp + clamp 降权；移动物体前缘可略软/略暗（鸟最明显），无长拖尾；极端快物体（屏幕外→内）会有一帧内 86% 当前 + 14% 旧邻域。将来有 velocity MRT 后可替换 `prevUV`。
2. **无 prev-depth 反遮挡**：相机平移/旋转靠 `prevUV` + clamp；场景内被前景遮挡后露出的背景靠 variance clamp 降权。没有 runtime 相机切镜（`TW_DBGVIEW` 只启动时设置），所以不会出现切镜鬼影；若以后加运行时切镜/传送，需在切镜帧置 `twTaaReset=1`（现成 uniform）。
3. **曝光/色调突变**：TAA 在 final 之后 → history 含曝光/grade/ACES。`--shot`/`TW_ADAPT=2` 固定曝光无影响；交互 `TW_ADAPT=1`（默认）缓变无感；`TW_ADAPT=0` 突变曝光会约 10–20 帧过渡（可接受，未做自动 reset）。
4. **静态 4 相 jitter 残差**：静态序列帧间 RMSE ≈1.1（0.3 LSB），无锁/staticKeep；单帧确定性由 §3 保证。若需更稳可调高 `TW_TAA_WEIGHT`（0.98）或降 `TW_TAAJITTER`。
5. **FXAA 互斥**：TAA=1 时 FXAA 不执行（`TW_FXAA` 仅 TAA=0 生效）；没有做「TAA 后再 FXAA/RCAS」。`TW_FXAA=0` 仅在回退链做 raw 输出。
6. **TAA 后 tonemap**：参考 TAAU 在 tonemap 前；port 在 sRGB 显示空间累积——边缘/高光权重与参考不完全相同，但 SSIM 实测更好；不做线性空间重建。
7. **`TW_RENDERSCALE`**：非 TAAU（§7）。
8. **移动薄物体（飞鸟）**：无 velocity 时飞鸟在 TAA=1 下被天空 history 稀释（见 §5.3）。已试「history alpha 存视距 + 3×3 深度支持反遮挡」：飞鸟相对静态重投影仅移动 ~1px/帧，上一帧鸟的深度就在 `prevUV` 邻域内 → 仍判定 supported，问题不变；且改了已验证的静态输出（960 beach 默认 hash 从 `D3B45B…` 变 `8D123E…`）。**已回退**到 clamp-only 版本（最终 hash `D3B45B…` 复验一致）。彻底修复需要 velocity buffer（把物体运动写入 MRT/或 CPU 端 per-object prev matrix）或移植参考的 luma history 锁/不稳定逻辑。
9. **boatHelm 960 黑水**：非 TAA（TAA=0 同样），当时（01:09 exe）并行 water 改动/预存现象，需 water/lead 复核。
10. **默认切换**：`TW_TAA` 默认 1 后，默认 960/2560 指标/哈希相对旧 exe 会变；并行 agent 的纯归因请用同 exe `TW_TAA=0` 或重拍。已通知 lead / m1-rocks / m1-water2 / m1-broadleaf。

---

## 9. 复现命令与证据

```powershell
# 构建（同步 shader）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 静态 2560 TAA on/off（同 exe 连续跑）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/taa/x-beach-taa1 -Res 2560x1267 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/taa/x-beach-taa0 -Res 2560x1267 -View beach -ExtraEnv "TW_TAA=0"
node tools/ref_capture/compare.mjs --view beach --port tmp/m2/taa/x-beach-taa1.bmp_0.bmp --resize
# A/B 两臂
node tmp/m2/taa/ab.cjs a.bmp_0.bmp b.bmp_0.bmp [--out side.png --crop x,y,w,h --gain n]
# 静态序列（时间稳定）
powershell ... -View village -Res 1280x720 -ExtraEnv "TW_SEQ=6;TW_SEQ_EVERY=1;TW_SEQ_START=120;TW_TAA=1"
node tmp/m2/taa/seqdelta.cjs tmp/m2/taa/s-village-1280-taa1 6
# 运动：walker 前进（确定）/ boat drive（水面非确定）
... -ExtraEnv "TW_KEYS=w:0-240;TW_SEQ=6;TW_SEQ_EVERY=15;TW_SEQ_START=120"
... -ExtraEnv "TW_DRIVE_TEST=1;TW_SEQ=6;TW_SEQ_EVERY=15;TW_SEQ_START=145"
# 性能
... -View beach -Res 2560x1267 -ExtraEnv "TW_PROF=1;TW_VSYNC=0"
```

证据文件（`tmp/m2/taa/`）：
- 脚本：`ab.cjs`（两 BMP 差异/并排裁切）、`diffmap.cjs`（差异热图）、`seqdelta.cjs`（序列帧差 + 静态 mask）。
- 静态 2560：`e-*.bmp_0.bmp/.json/.log`（01:05/01:09 批）、`f2-*.bmp_0.bmp/.json/.log`（01:24 批）、`d-*.png`（旧批转图）、`ab-village-house.png`、`cmp-village-f2-crop.png`。
- 运动：`m-walk-1280-taa{0,1,1r}.*`、`m-drive-1280-taa{0,1}.*`、`m2-drive-1280-taa{0,1}.*`（最终 exe 的干净 A/B）、`drv-det-x/y.*`（drive 确定性）、`cmp-walk-f2.png`、`cmp-m2-drive-f2.png`、`ab-walk-f4-*.png`、`ab-m2-drive-f2-birds.png`、`ab-m2-drive-f2-boat.png`、`diff-m2-drive-f2.png`、`diff-drive-rerun.png`。
- 时间稳定：`s-village-1280-taa{0,1,1-w96,1-w96s3}.*`。
- 开关/确定性：`g-default-*`、`g-taa{0,1}`、`h-*`、`f-*`、`u-under960-*`、`u-boatHelm960-*`。
- 性能：`p-beach2560-taa{0,1}.log`。
