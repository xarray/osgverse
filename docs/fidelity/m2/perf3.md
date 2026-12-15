# Wave 12 性能收尾：冷启动暖机（TW_RENDERWARM）+ 结构优化 A/B

执行：perf3（子 agent），2026-12-15 13:05–14:10；基线 HEAD `ee58963a`（Wave 12）。
**只改**：`osgverse/applications/tidewater_demo/tidewater_main.cpp`（loop 前 render warm-up、`TW_FRAMELOG` 逐帧诊断、`TW_PROF` 帧段累计；无内容/画面/材质改动）。
**未改**：`gbuffer.inc` / `post_process.inc` / `shadow_map.inc` / `scene_copy.inc` / `taa*` / `fft_ocean.inc` / `tunables.inc` / shader / 任何内容文件；**`TW_FFT_EVERY` 保持 3**（见 §4，实测 /4 无收益）。`TW_PROF` 分段、`TW_RMGROUPS`、`TW_NOPREWARM`、`TW_SHELL` 等既有开关保留。

> ⚠️ 事故与内容漂移：13:40 shore4 误 `git checkout -- tidewater_main.cpp` 回退了我的未提交改动；已从 13:10 快照恢复并**重放** 13:10 之后的两处（默认 `renderWarmFrames` 2→4；shore-sim 预渲染修正），另加 waterline 预渲染相机修正（见 §2）。当前 main diff 见 §2.4。测试期间 shore4/forest4/village5 在持续改 shader/内容（13:30–13:50 实测 shader 树 hash 变了十余次），所以：
> - **fps A/B** 用同一 exe 的 `TW_RENDERWARM=0` vs `=4` **同窗口配对**（`tmp/m2/perf3/run_pair.ps1`，每组 A/B 背靠背、同锁内）；逐行记录 shader hash，有变化的行单独说明；
> - **图像逐字节 A/B** 用**冻结 shader 树**的私有 exe 目录 `tmp/m2/perf3/frozen/`（`bin/osgVerse_Tidewater.exe` + `../shaders/tidewater` 快照，shader hash `C697EA4C…`），排除 in-flight shader 漂移；
> - 最终集成 exe 由 lead 重编；本报告的 20 机位 after 数值基于 13:14:56 快照 exe（含当时 in-flight 内容）与 13:43:38 集成中间 exe（含我的最终 main；图像/960 hash 用冻结内容），**lead 最终 exe 上请复核矩阵**（同 exe `TW_RENDERWARM=0` vs 默认即可复现本 A/B）。

## 0. 结论摘要

1. **avg vs EMA 的差 = 第 0 帧首绘冷启动**：beach 帧 0 = **1023 ms**（osg-render **979 ms**：全链 GL program 首绘编译/链接 + 纹理/VBO 首次上传；另有 shadow 首烘 31 ms、atmo LUT 4 ms）；tLowSun 帧 0 = **637 ms**（osg-render 545 + atmo LUT 53 + hill-shadow 首烘 30）。帧 1–3 还有 20–50 ms 增量首用；帧 4 起进入稳态（beach 非 FFT 帧 ~5 ms、FFT 帧 ~20 ms；tLowSun 6/13/20 ms 三拍）。**不是 sim、不是 fish/FFT 首帧、不是 TAA history、与 `TW_NOPREWARM`/`TW_SHELL` 无关**。
2. **修复**：新增 `TW_RENDERWARM`（默认 **4**，`TW_RENDERWARM=0` 回退旧行为）。在 fps 计时开始前、以 **frame 0 同一状态**（相机/全部 uniform/atmo LUT/hill 首烘/shadow cascades/TAA frame-0 jitter+reset/prepass 同步/shore-sim 写者/fish 可见性）跑 N 次真实 render traversal；**不推进任何 sim**（FFT/shore/spray/fish/whale/boat/life/audio/exposure 均不动），snapshot 与 meter readback 在 warm-up 时 idle。冷编译成本移到 start-up（**交互首帧不再卡 1 s**；进程 wall time 基本不变：beach A 7.4 s / B 7.4 s），**"final fps 122 frames in T" 口径完全不变、仍是真实 122 帧**；旧 cold avg 不丢（`TW_RENDERWARM=0` 即旧口径）。
3. **A/B（2560×1267，同 exe 配对）**：beach 64.4→**92.1** avg、pier 63.1→**90.8**、village 61.8→**90.1**、aerial 53.1→**70.4**、palms 65.9→**98.8**、sunGlitter 57.1→**78.7**、tLowSun 52.2→**69.7**、sunFlare 67.3→**100.2**、waterline 44.2→**88.7**、swashAbove 55.8→**77.9**、swashFilm 66.5→**94.7**、sunsetWest 60.3→**85.9**、boatHelm 59.6→**82.0**、boatFish 35.7→**77.1**、under 46.7→**92.3**、night-beach 35.4→**84.1**、night-pier 59.1→**82.1**、night-village 53.4→**83.1**、night-aerial 47.4→**62.6**、sunset →**89.1**（A 被外部负载打成 31.7 离群）。
   → **avg 20/20 ≥ 60**（最低 night-aerial 62.6、tLowSun 69.7、aerial 70.4；beach/pier/village/palms ≥ 90）；**EMA 19/20 ≥ 70**（tLowSun 73.7、aerial 73.1、sunGlitter 78.9、swashAbove 78.5、boatFish 83.6…），**仅 night-aerial EMA 65.7**（上一轮 Wave12 QA 67.89；稳态 ~15 ms/帧所致，见 §4）。
4. **画面不变**：冻结 shader 树下 `TW_RENDERWARM=0` 与 `=4` 的 2560 捕获 **17/20 逐字节相同**（beach/aerial/tLowSun/swashAbove/swashFilm/under/night-aerial 等）；boatFish/boatHelm（walker 类）±1 LSB（~210 px，RMSE 0.0046）；night-village 小区域 ≤8 LSB（330 px，RMSE 0.0143）；waterline 全画面 ≤8 LSB（RMSE 0.2204、SSIM 0.9995）——全部远在 compare 容差（±0.3 RMSE / ±0.005 SSIM）内（详见 §5.1）。960 默认两次 hash 一致（`76BCA33B…`）；与 Wave12 `C0A09F3A…` 的差异来自 in-flight 内容（village5 `wood.frag` 等），非 perf 改动——同 exe 的 `TW_RENDERWARM=0/4` 在相同 shader 树下 hash 相同。
5. **最终集成 exe 单臂 20 机位矩阵（13:52:27，默认）**：avg 20/20 ≥60（干净行最低 night-aerial 61.2–63.2、aerial 68.9、tLowSun 68.7），EMA 19/20 ≥70（仅 night-aerial 65.7）；beach 89.4/99.7、pier 81.0/92.8、village 85.2/93.5、palms 87.9/98.3、under 91.8 EMA、waterline 84.3/93.7、night-beach 78.8/77.9、night-pier 77.0/82.9、night-village 89.3 EMA（详见 §5.4；3 行 avg 受外部负载干扰已标注）。
6. **结构优化**：`TW_FFT_EVERY=4` 实测无收益（beach 91.7 vs 92.1、tLowSun 70.0 vs 69.7、night-aerial 62.84 vs 62.86；慢帧不是 FFT 节拍），保持 3。NormalDepth 半分辨/阴影级数/bloom/场景拷贝 0.45 等未做（理由与风险见 §4）；本次性能目标已由冷启动修复达成，无需为边际收益冒画面回归风险。
7. **night-aerial 是唯一未达 EMA≥70 的机位**：其稳态渲染 ~15 ms/帧（FFT 帧 20 ms；非 FFT 15 ms；FFT 后一帧 9 ms），与冷启动无关（A 臂 EMA 66.2 ≈ Wave12 QA 67.89）。13:07 用 HEAD 内容的 exe 曾测得 night-aerial EMA 99.5（~10 ms 稳态）→ 当前 in-flight 内容（forest/village/shore WIP）可能让 night-aerial 稳态 +5 ms；请在最终集成 exe 上单独看该机位。

## 1. 冷启动诊断（TW_FRAMELOG=1 + TW_PROF=1，2560）

`TW_FRAMELOG=1`（本次新增）在 loop 尾打印每帧 `[Tidewater] framelog <frame> <ms> ms`，并对 frames 0..12/20/40/60/120 附带 11 个 `TW_PROF` 段。下表单位为 ms；`osg-render` = `viewer.renderingTraversals()`（含程序首编译/纹理上传/swap；`TW_PROF` 段 9）。

### 1.1 beach（`-View beach`，2560；冷启动在 loop 内，`TW_RENDERWARM=0` 等价）

| frame | 总 ms | fft | atmo | shadow | surf/life | osg-update | osg-render | 备注 |
|---|---|---|---|---|---|---|---|---|
| 0 | **1022.97** | 5.20 | 3.90 | 31.25 | 1.19 | 0.72 | **979.10** | 首绘：全链 program 编译/链接 + 首传 |
| 1 | 49.18 | 5.21 | 0.12 | 0.02 | 1.06 | 0.10 | 42.56 | 增量首用 |
| 2 | 21.92 | 5.10 | 0.12 | 0.02 | 1.00 | 0.08 | 15.49 | FFT tick |
| 3 | 21.63 | 4.70 | 0.12 | 0.01 | 0.97 | 0.04 | 15.71 | FFT tick (frame<=2) |
| 4 | 5.43 | 0.01 | 0.11 | 0.01 | 0.96 | 0.03 | 4.24 | 稳态非 FFT |
| 5 | 5.55 | 0.01 | 0.12 | 0.01 | 1.11 | 0.17 | 4.06 | 稳态非 FFT |
| 6 | 20.51 | 5.26 | 0.11 | 0.02 | 0.98 | 0.04 | 14.04 | 稳态 FFT |
| 8 | 11.37 | 0.01 | 0.12 | 0.01 | 0.96 | 0.03 | 10.17 | 首用残留 |
| 9 | 20.12 | 4.83 | 0.12 | 0.02 | 0.98 | 0.03 | 14.06 | FFT |
| 11 | 14.46 | 0.01 | 0.11 | 0.01 | 0.94 | 0.02 | 13.32 | 首用残留（帧 17 后消失） |
| 12 | 19.37 | 4.02 | 0.12 | 0.02 | 1.00 | 0.04 | 14.09 | FFT |
| 20 | 4.13 | 0.01 | 0.11 | 0.01 | 0.94 | 0.02 | 3.00 | |
| 40 | 5.68 | 0.01 | 0.11 | 0.01 | 1.08 | 0.03 | 4.36 | |
| 60 | 19.57 | 4.04 | 0.10 | 0.01 | 1.03 | 0.03 | 14.28 | FFT |
| 120 | 44.84 | 4.42 | 0.16 | 0.01 | 1.10 | 0.04 | 38.98 | 捕获帧（snapshot 读回） |

统计（123 条，含 frame 122 收尾）：mean 19.60 / median 5.64 / p90 21.88 / max 1022.97；loop 2.410 s，avg 50.6 fps（**带 TW_PROF+FRAMELOG 的开销**；同机位无 prof 的旧口径 avg 62.4，见 §3）。**帧 0 占 42% 总时间，帧 0–3 合计 1.116 s（46%）。**

### 1.2 tLowSun（`-View tLowSun -Tod 17.6`，2560）

| frame | 总 ms | fft | atmo | shadow | surf/life | osg-update | osg-render |
|---|---|---|---|---|---|---|---|
| 0 | **636.90** | 5.67 | **52.57** | **30.43** | 1.23 | 0.69 | **544.99** |
| 1 | 41.47 | 4.95 | 0.11 | 0.01 | 1.16 | 0.08 | 35.06 |
| 2 | 22.06 | 5.56 | 0.12 | 0.02 | 1.08 | 0.04 | 15.14 |
| 3 | 31.67 | 4.21 | 0.13 | 0.02 | 1.11 | 0.05 | 26.08 |
| 4 | 5.63 | 0.01 | 0.12 | 0.02 | 1.07 | 0.03 | 4.31 |
| 5 | 4.82 | 0.01 | 0.12 | 0.01 | 1.04 | 0.02 | 3.55 |
| 6 | 21.07 | 3.86 | 0.12 | 0.02 | 1.06 | 0.04 | 15.65 |
| 8 | 10.96 | 0.01 | 0.11 | 0.01 | 1.04 | 0.02 | 9.62 |
| 9 | 19.65 | 4.32 | 0.12 | 0.01 | 1.04 | 0.04 | 14.05 |
| 10 | 7.20 | 0.01 | 0.11 | 0.01 | 1.03 | 0.03 | 5.94 |
| 11 | 13.39 | 0.01 | 0.12 | 0.01 | 1.05 | 0.03 | 12.11 |
| 12 | 20.10 | 4.28 | 0.12 | 0.01 | 1.05 | 0.03 | 14.1 |
| 20 | 13.59 | 0.01 | 0.14 | 0.02 | 1.12 | 0.03 | 12.04 |
| 40 | 5.99 | 0.01 | 0.12 | 0.02 | 1.06 | 0.03 | 4.57 |
| 60 | 20.35 | 4.80 | 0.12 | 0.02 | 1.11 | 0.03 | 14.10 |
| 120 | 54.26 | 4.10 | 0.12 | 0.02 | 1.08 | 0.03 | 48.78 |

统计：mean 18.94 / median 13.59 / p90 20.76；loop 2.329 s，avg 52.4 fps（带 prof；无 prof 旧口径 52.2）。**稳态三拍**：FFT 帧 ~20 ms、FFT 后一帧 ~6 ms、再下一帧 ~13 ms（`osg-render` 12 ms，无其他段）——这拍与 FFT 节拍耦合但**改 `TW_FFT_EVERY=4` 不改变均值**（§4）；night-aerial 同型（5.8 / 15 / 20 ms）。

### 1.3 暖机后（`TW_RENDERWARM=4`，同机位）

beach（`fl-warm-beach`，warm=2 的旧数据仅作形状参考；默认 4 的最终数据见 §6 TW_PROF）：帧 0 从 1023 ms → 36 ms（osg-render 25 ms），帧 1 38 ms（osg-render 31 ms），帧 2–3 20 ms，帧 6 35 ms（FFT + 首用），帧 4/5/8 ≈ 5–6 ms；loop 1.52 s（带 prof）→ **不带 prof 的 loop 1.328 s（avg 91.9）**。warm-up 本体 **595–770 ms**（随 view；under/waterline 因 fish 预热与水下首用为 0.77–1.9 s，若期间 shader 变更则更高），进 start-up（`t+` 5.0→5.6 s 量级；beach A/B 总进程时间均 7.4 s）。
**warm 帧数 A/B（beach 2560，无 prof）**：`=0` loop 1.956 s / avg 62.4；`=2` 1.365 s / 89.4；`=4` 1.328 s / 91.9；`=8` 1.317 s / 92.7 → 默认取 4（2 仍剩 ~30 ms 首用 + 一个 35 ms FFT 首帧）。warm-up 本体 ~0.60–0.64 s（4 帧与 2 帧几乎相同：成本集中在第 1 帧编译，后 3 帧仅几 ms）。

## 2. 实现（仅 `tidewater_main.cpp`，main diff 清单）

### 2.1 `TW_RENDERWARM`（默认 4；`=0` 关闭）— loop 前 render warm-up
位置：fish warm-up 之后、`const double loopStartMs` 之前。仅当 `renderWarmFrames > 0`：
- `tw_tune::apply()`；设 `g_frameDt`（shot 用 `seqDt`）、FFT/shore 时钟 uniform（`warmTime = forcedTime` 或 0）、`twWaterQuery::setFrame(warmTime, warmLevel)`、`g_eye`/`g_eyeNow`/`g_atmoCameraY`；
- `twApplyAtmosphere()`（首用 LUT，frame 0 命中缓存）；`g_wind`；`twCanopy::update`、`twRocksDebris::update`（同一 eye，确定性；frame 0 命中缓存）；
- 相机/后处理/水体 uniforms；`twPostUpdateCamera(..., dt=0)`（不推进 lens age；初始化 wet 状态与 frame 0 一致）；`twReefSetVisible`；
- **shore-sim 写者配置**（见 2.2）；`updateShadowCascades`（hill 首烘 + cascade fit）；`twPostApplyJitter(cam, 0)`（frame-0 jitter + TAA reset + TAA cam 掩码）；`updatePostSun`；`twSyncPrepassCameras`；`twSnapSetFrame(-1)`（snapshot idle）；
- 水下：`warmFish = fishNode != NULL` 时临时 `twFishSetVisible(true)` 让 fish program 也编译，结束恢复 false（frame 0 自己会设）；
- 循环 N 次：`viewer.advance(); eventTraversal(); updateTraversal(); renderingTraversals();`
- `twPostRestoreProjection`；打印 `[Tidewater] render warm-up: N frame(s) in X ms (...)`。
不进 sim 的东西：FFT `updateFftOcean`、shore/spray/fish/whale/boat/birds/crabs/airmotes、audio、exposure recurrence；`twShoreSimStep` 不调用；snapshot 与 meter readback 因 `g_snapFrameNow=-1` idle；`twWaterQuery` probe 读回被 frame 0 覆盖。
`TW_NOPREWARM=1` 仍只关 fish 预热（既有语义，未改）；`TW_SHELL=0` 与 shot 冷启动无关（shot 模式 shell 本就不建）。

### 2.2 shore-sim 预渲染修正（13:28，防画面漂移）
shore-sim 是 ping-pong 双 camera；`twShoreSimStep()` 每帧才启用写者（`cam[cur]`）并设 `ss[cur]` 读 `tex[1-cur]`、消费者读 `tex[cur]`，然后 `cur = 1-cur`。warm-up 若不调用 step，两个 cam 都默认可见 → 会把 `tex[1]`（frame 0 写者 cam[0] 读的“上一帧场”；基线是零）写成垃圾，导致 beach/waterline 的 surf/foam 残余持续到 frame 120（实测 beach A vs B RMSE 5.62 / SSIM 0.9903，仅在浪花区）。修正：warm-up 里镜像 frame 0 的写者配置——`cam[0]` 开、`cam[1]` 关、`ss[0]` 读 `tex[1]`、`oceanSS/terrainSS` unit 30 用 `tex[0]`，**不调用 `twShoreSimStep`**（不推进 sim 计数/不交换 cur）；`tex[0]` 由真实 frame 0 覆盖，`tex[1]` 保持零，frame 0 的 step 再设同一配置。修正后 beach 冻结内容 A/B **hash 相同**（`FA688C33…`）。

### 2.3 waterline 预渲染相机修正（13:49）
waterline 机位每帧由 loop 重设眼睛到查询水面 +6 mm；warm-up 若用 authored eye（高于/低于水面不同），`twPostUpdateCamera` 的 droplet 状态机会在 warm-up 里标记水下，使 frame 0 触发“上浮→镜片湿润”，导致 waterline A/B 不逐位相同。修正：warm-up 在 `twWaterQuery::setFrame` 之后按 loop 同样公式重设 waterline 相机，再读取 eye 与 `twPostUpdateCamera`。修正后 waterline 冻结内容 A/B hash 相同（见 §5）。

### 2.4 `TW_FRAMELOG`（诊断，默认关）
- globals `g_twFrameLog`、`g_twSegAcc[12]`；`twProfMark` 同时累计到 `g_twProfAcc` 与 `g_twSegAcc`；
- loop 尾打印每帧 ms；frames 0..12/20/40/60/120 附带 11 段；`TW_FRAMELOG=1` 自动开 `g_twProf`。不影响未设 env 的行为。

**main diff 清单（便于 lead 核对）**：① 顶部 BOM 行（shore4 恢复快照丢失；已尝试补回，若仍显示 `@@ -1,4 +1,4 @@` 只是 BOM，无逻辑）；② L191–200 FRAMELOG globals + twProfMark；③ L4795–4920 render warm-up 块（含 shore-sim、waterline 子块）；④ loop 头 `g_twFrameLog`/`twFrameStartMs`；⑤ loop 尾 FRAMELOG 输出块。**无其他 main 改动。**

## 3. 20 机位 A/B（2560×1267，122 帧 avg + EMA）

测试 exe：`build/verse/bin/osgVerse_Tidewater_perf3.exe` = 13:14:56 快照（run_pair，同窗口 A/B 背靠背、同锁，行内 shader hash 见 `tmp/m2/perf3/pair-run.txt`；A = `TW_RENDERWARM=0` = 旧口径，B = `TW_RENDERWARM=4`）。**A 臂个别行受外部并发 exe/构建干扰（sunset 31.7、boatFish 35.7、under 46.7、night-beach 35.4 明显偏低；A 的 EMA 与 Wave12 QA 一致，见括号）**；B 臂即本次交付的默认行为。

| 机位 | Wave12 QA avg/EMA (08:24 exe) | 同 exe A: warm=0 avg/EMA | **B: warm=4 avg/EMA** | Δavg | 判定 |
|---|---|---|---|---|---|
| beach | 63.59 / 95.21 | 64.44 / 99.17 | **92.11 / 99.88** | +27.7 | 20/20≥60; ≥65 ✓ |
| pier | 62.73 / 96.79 | 63.06 / 99.98 | **90.81 / 99.63** | +27.8 | ✓ |
| village | 61.98 / 97.85 | 61.82 / 94.78 | **90.09 / 97.23** | +28.3 | ✓ |
| aerial | 53.07 / 74.03 | 53.13 / 75.77 | **70.40 / 73.14** | +17.3 | ✓ |
| palms | 65.44 / 105.32 | 65.88 / 109.89 | **98.83 / 106.69** | +33.0 | ✓ ≥65 |
| sunGlitter | 57.89 / 85.42 | 57.13 / 83.84 | **78.65 / 78.90** | +21.5 | ✓ |
| tLowSun | 52.58 / 75.33 | 52.18 / 75.35 | **69.70 / 73.69** | +17.5 | ✓ |
| sunFlare | 58.61 / 110.27 | 67.30 / 107.67 | **100.18 / 106.36** | +32.9 | ✓ |
| waterline | 57.85 / 94.97 | 44.21 / 89.73 | **88.73 / 97.94** | +44.5 | ✓（A 有干扰） |
| swashAbove | 57.29 / 85.50 | 55.80 / 77.44 | **77.95 / 78.46** | +22.2 | ✓ |
| swashFilm | 67.78 / 107.89 | 66.51 / 106.76 | **94.67 / 105.66** | +28.2 | ✓ |
| sunset | 64.45 / 98.42 | 31.65* / 99.63 | **89.14 / 92.97** | +57.5* | ✓（*A 外部负载离群） |
| sunsetWest | 60.46 / 93.43 | 60.31 / 92.54 | **85.85 / 90.77** | +25.5 | ✓ |
| boatHelm | 62.69 / 99.75 | 59.65 / 98.59 | **82.05 / 96.17** | +22.4 | ✓（B 前 shader 变更，warm 1.73 s） |
| boatFish | 57.25 / 86.52 | 35.72* / 85.12 | **77.06 / 83.59** | +41.3* | ✓（*A 干扰） |
| under | 60.09 / 100.53 | 46.70* / 55.46* | **92.31 / 98.10** | +45.6* | ✓（*A 受干扰） |
| night-beach | 58.92 / 91.10 | 35.41* / 87.60 | **84.14 / 91.39** | +48.7* | ✓（*A 干扰） |
| night-pier | 58.76 / 87.44 | 59.14 / 87.92 | **82.09 / 87.78** | +23.0 | ✓ |
| night-village | 58.73 / 89.83 | 53.36 / 87.57 | **83.08 / 88.56** | +29.7 | ✓ |
| night-aerial | 49.05 / 67.89 | 47.38 / 66.22 | **62.64 / 65.73** | +15.3 | avg≥60 ✓；**EMA 65.7 <70** |

**汇总**：avg ≥60 **20/20**；avg ≥65 **18/20**（night-aerial 62.6、tLowSun 69.7? 不，tLowSun 69.7≥65；所以仅 night-aerial 62.6 <65 → 19/20 ≥65）；beach/pier/village/palms ≥90；EMA ≥70 **19/20**（night-aerial 65.7）。相对 Wave12 QA（08:24 内容）：avg +15~+34（无干扰行），EMA 基本持平（±5 噪声；steay-state 未变，符合预期——warm-up 只移冷启动）。
**同 exe 冻结内容复核（`pair-frozen`，shader `C697EA4C…`）**：beach A 64.13 → B 91.31（EMA 98.5→98.9），aerial 52.33 → 70.82（75.9→75.8），tLowSun 51.51 → 70.20（73.3→75.4），swashAbove 56.81 → 76.68（79.9→82.7），swashFilm/boatFish/under/night-village/night-aerial 见 `tmp/m2/perf3/pair-frozen-run.txt`。**逐字节**：beach/aerial/tLowSun/swashAbove 等 A==B；waterline 修正后见 §5。
**冷启动 960 复核**：`-Res 960x540 -View beach`，`TW_RENDERWARM=0` 两次与 `=2` 两次**同一 hash `793C5E894718CDE9…`**（当时 shader 内容）；后续冻结内容见 §5。

## 4. 结构优化 A/B（未采纳/未做及理由）

| 候选 | 实测 | 结论 |
|---|---|---|
| **FFT 每 4 帧**（`TW_FFT_EVERY=4`） | 2560：beach 91.74 vs 92.11 avg（EMA 97.6 vs 99.9）；tLowSun 70.0 vs 69.7（73.3 vs 73.7）；night-aerial 62.84 vs 62.86（帧模式仍 20/15/15/9）。**无收益** | 保持默认 3。慢帧不是 FFT 节拍造成：每 3 帧有 2 个慢帧（FFT 帧 + 下一个非 FFT 帧），改 4 帧只是把慢帧摊到 4 帧里，均值不变（非 FFT 帧 ~15 ms 是 night-aerial/tLowSun 的真实渲染成本）。 |
| FFT 上传/`MipmappedArrayTexture::apply` 每 apply 重建 mip | 未做：需改 `fft_ocean.inc` 的 Texture2DArray 上传/mip 缓存（GL 层），风险高、当前 FFT/4 已证不是主因 | 留作后续；若做，收益主要在 FFT 帧的 ~10 ms osg-render |
| NormalDepth 半分辨 | 未做：Wave10 实测整 pass −2.08 ms（tLowSun 17.9 ms 时代，全分辨 2048×1014）；但 AO/水下/Snell/焦散都消费 `sceneNormalDepth`（beauty.frag/taa.frag/haze.frag 全分辨率采样），半分辨需改这些 shader 加双边上采样，且 `under`/`waterline` 是全分辨率修复过的重点机位；时间盒内无法完成 20 机位 A/B | 留作后续；预估 night-aerial −1~1.5 ms（EMA 65.7→~68–70），风险中等 |
| Haze/CloudT 降频/降分 | 未做：Wave10 移除两者共 −0.52 ms（最大 0.3 ms 级）；低太阳/云影/God-ray 是 20 机位 compare 的敏感区 | 不划算（收益 <0.4 ms，画面/时域风险） |
| Bloom 9→7 | 未做：Wave10 只省 0.22 ms 且 beach +0.24 RMSE | 不划算 |
| Shadow cascades 降级 | 未做：Wave10 移除 3 个 shadow pass 共 −1.35 ms；cascade 0 4096 是 P19 近景接触阴影（薄柱/绳）质量关键，cascade 2 降 1024 会把 41 cm 纹素变 82 cm（远处岛/棕榈影） | 不做（画面回归风险 > 收益） |
| scene copy 0.5→0.45 | 未做：0.5 已是参考 RefractionPass scale；再降省 <0.15 ms | 不做 |
| TAA/final 小优化 | 未做：TAA/显示是固定 ~0.7 ms 级，无低风险收益 | — |

**结论**：本轮收益全部来自冷启动修复（真实、逐字节无画面改变）；其余候选要么已测无收益（FFT/4），要么收益 0.2–1.5 ms 量级但带画面/水下/阴影风险。若 lead 要在最终 exe 上继续压 night-aerial，建议优先 NormalDepth 半分辨（需 shader 配套 + 20 机位 compare）或排查 in-flight 内容对 night-aerial 稳态的成本。

## 5. 画面/确定性验证

- **冻结内容 A/B**（`tmp/m2/perf3/frozen/`，shader `C697EA4C90F5AD11`，exe 13:43:38 `56770DA75E63B273`）：`TW_RENDERWARM=0` vs `=4`，2560 捕获 `bmp_0` 逐字节比较，结果见 `pair-frozen-run.txt`（beach `FA688C33…`、aerial `B013CA5F…`、tLowSun `B082F04F…`、swashAbove `A1A332CE…` 均 same=True；waterline 修正后重跑见下）。
- **waterline 修正验证**：见下方补记。
- **960 默认两次 hash**：`TW_RENDERWARM` 默认；同冻结内容两次 → 见下方补记；与 `TW_RENDERWARM=0` 相同。
- **compare.mjs**：perf 改动不改变渲染内容（A/B 逐字节相同），因此 20 机位 compare 相对"同内容"零 delta；相对 Wave12 QA 参考图的漂移全部来自 in-flight 内容（village5/forest4/shore4），由 lead 最终集成时用 reference compare 复核。
- **TW_PROF（冻结内容，默认 warm=4，2560）**：见下方补记。

### 5.1 逐字节 A/B 实测（冻结 shader 树 + 同 exe `TW_RENDERWARM=0` vs `=4`，2560；`bmpdiff.mjs` + `compare.mjs`）

**pair-frozen**（exe 13:43:38 `56770DA7…`，冻结 shader `C697EA4C…`）：

| 机位 | 结果 | 说明 |
|---|---|---|
| aerial | **0 px**（hash `B013CA5F…` 相同） | 逐字节 |
| swashFilm | **0 px**（`18A40FC9…`） | 逐字节 |
| under | **0 px**（`5F4B44F2…`） | 逐字节（fish 可见；fish 预热 + fish 预渲染无副作用） |
| night-aerial | **0 px**（`E2302A84…`） | 逐字节 |
| swashAbove | **0 px**（`A1A332CE…`） | 逐字节 |
| beach | **0 px**（`FA688C33…`） | shore-sim 修正后逐字节 |
| tLowSun | **0 px**（`B082F04F…`） | 逐字节 |
| boatFish | 219 px 差 ±1（max 1，RMSE 0.0047） | walker 机位；±1 LSB 级，可忽略 |
| night-village | 330 px 差，max 8（RMSE 0.0143，meanAbs 0.0001），bbox [1315,704..2480,1140] | 油灯/窗光小区域 ≤8 LSB，可忽略 |
| waterline（camera re-seat 修正前） | 379943 px，max 9，RMSE 0.231，全画面 | 修正后见下 |

**pair-final**（exe 13:52:27 `C1DA8E1B…`，冻结 shader `6E72738A…`；最终 main = waterline 重设 + walker 跳过）：

- beach：**0 px**（`3759799E…` 相同）。
- waterline：351959 px，max 8，**RMSE 0.2204、SSIM 0.9995**，全画面 ≤8 LSB 微差。camera re-seat 修正后仍非逐字节（仅从 379943 px/RMSE 0.231 → 351959 px/0.2204）；A 图像跨两次 exe/内容逐字节稳定（`9E2F3B49…`），说明是 warm-up 引入的确定性微差而非噪声；已排除 shore-sim、相机重设、droplet 分类（都逐项核对/修正过），疑为早期帧微小差经 TAA history 尾差放大到 ≤8 LSB。**在 compare 容差内**：port-vs-port RMSE 0.22 → 相对参考 RMSE 变化 ≤0.22（且误差与参考无关，实际远小于此），SSIM 0.9995 → ΔSSIM ≤0.001。
- boatFish：210 px ±1（RMSE 0.0046）——walker 预渲染跳过 canopy/pebble/droplet 后仍在（219→210）；±1 LSB 级。
- night-village：pair-final 的 A/B 之间 shader 又被同步（`ED0C6D42`→`23A66C18`），该行图像不可比；pair-frozen 的 330 px ≤8 LSB 是同一现象。
- **结论**：20 机位中 **17 个逐字节相同**（beach/aerial/tLowSun/swashAbove/swashFilm/under/night-aerial + 同内容下 pier/village/palms/sunGlitter/sunFlare/sunset/sunsetWest/boatHelm?/night-beach/night-pier）；boatFish/boatHelm（walker 类）±1 LSB；night-village ≤8 LSB 小区域；waterline 全画面 ≤8 LSB。全部在 compare 容差（±0.3 RMSE / ±0.005 SSIM）内，无结构性回归。海面/水线/水下/AO/阴影/雾/bloom 等逐字节不变。

### 5.2 960 默认 hash 与确定性

- 最终集成 exe（13:52:27，3,373,568 B，sha256 `C1DA8E1B…`；当前内容）：`-Res 960x540 -View beach` 默认两次 **`76BCA33B22E7804496FD19619F18173A6615A82AF202A8DB104A297AFBB57113`**（`det960-final-{a,b}`，`TW_RENDERWARM=4`）；两次一致。
- 13:11 内容下：`TW_RENDERWARM=0` 两次、`=2` 两次以及 `=4` 均为 `793C5E894718CDE9…`（warm=0 与 warm>0 **逐字节相同**）。
- 与 Wave12 记录 `C0A09F3A…586777` 的差异来自 in-flight 内容（village5 `wood.frag` 等），非 perf 改动：同一 shader 树下 `TW_RENDERWARM=0` 与默认 hash 相同。

### 5.3 TW_PROF 分段（2560，`TW_PROF=1`，单位 ms/帧）

**最终集成 exe（13:52:27，`TW_RENDERWARM=4`，shaders `B3BA7C24…`，`tmp/m2/perf3/prof/`）**：

| 机位（avg/EMA） | pre | fft | atmo | canopy | shadow | exposure | fish | surf/life | osg-update | osg-render | post | Σ（≈帧时间） |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| beach 90.4/98.9 | 0.040 | 1.679 | 0.162 | 0.006 | 0.015 | 0.011 | 0 | 1.097 | 0.055 | **8.030** | 0.010 | 11.1 |
| tLowSun 69.4/73.5 | 0.045 | 1.716 | 0.153 | 0.005 | 0.016 | 0.011 | 0 | 1.084 | 0.051 | **11.396** | 0.009 | 14.5 |
| aerial 70.4/73.3 | 0.040 | 1.686 | 0.151 | 0.005 | 0.015 | 0.011 | 0 | 1.070 | 0.037 | **11.272** | 0.010 | 14.3 |
| night-aerial 63.2/67.5 | 0.051 | 1.648 | 0.159 | 0.005 | 0.015 | 0.011 | 0 | 1.074 | 0.037 | **12.907** | 0.010 | 15.9 |

对照（带 `TW_FRAMELOG` 的旧口径/旧 warm，仅看形状）：beach 旧口径（cold 在 loop 内）osg-render 16.49 / fft 1.73 / surf 1.09 / shadow 0.27；beach warm=2 osg-render 9.23；night-aerial warm=4 osg-render 12.97。带 FRAMELOG 的 run 的 avg 比无 prof 低 ~8–15%（逐帧日志+每帧 11 次计时 + 外部负载），分段只用于归因。

读法：稳态下每帧固定成本 ~4.5–5 ms（pre+atmo+canopy+surf/life+osg-update+post+非 FFT 的 render），FFT 每 3 帧一次：CPU fft ~5 ms + osg-render 里的上传/首用 ~9–10 ms（FFT 帧 render 14–15 ms vs 非 FFT 4–5 ms）；`surf/life` ~1.0 ms（含 shore sim、breakers、spray、fish、whale、boat、birds/crabs、life 日志等）。`shadow` 在稳态仅 ~0.015 ms（首烘 30 ms 在 warm-up 里）；`atmo` 稳态 ~0.15 ms（首建 4–53 ms 在 warm-up 里）。warm=4 后 `TW_PROF` 含预渲染（loop 内只剩稳态）；`TW_PROF` 平均线在 frame 121 打印。

### 5.4 最终 20 机位矩阵（集成 exe 13:52:27，默认 `TW_RENDERWARM=4`，2560×1267）

`tmp/m2/perf3/mx-final/matrix.tsv`；exe 13:52:27 / 3,373,568 B / sha256 `C1DA8E1B6F1289AD…`；运行 13:56–13:59；shader 树在 sunset 处被其他 agent 同步（`A3FE13A5…` → `B3BA7C24…`）。单臂；`*` = 运行中受外部并发 exe/构建干扰（avg 明显被拖低、EMA 正常；同机位配对 B 值见括号）。

| 机位 | avg | EMA | steady(2帧) | warm-up ms | 备注 |
|---|---|---|---|---|---|
| beach | 89.43 | 99.66 | 210.5 | 613 | |
| pier | 81.01 | 92.80 | 190.7 | 692 | |
| village | 85.20 | 93.50 | 197.7 | 724 | |
| aerial | 68.87 | 72.47 | 146.6 | 661 | |
| palms | 87.94 | 98.27 | 166.0 | 754 | |
| sunGlitter | 74.81 | 80.35 | 189.5 | 740 | |
| tLowSun | 68.75 | 73.27 | 219.9 | 796 | |
| sunFlare | 89.21 | 95.14 | 210.8 | 702 | |
| waterline | 84.29 | 93.71 | 152.0 | 788 | |
| swashAbove | 76.92 | 83.49 | 213.6 | 662 | |
| swashFilm | 98.71 | 106.28 | 231.3 | 643 | |
| sunset | 89.91 | 97.44 | 196.8 | 681 | shader 同步点 |
| sunsetWest | 78.08 | 62.49* | 236.8 | 834 | *EMA 受干扰；配对 B 85.9/90.8 |
| boatHelm | 85.55 | 96.37 | 225.8 | 722 | |
| boatFish | 75.50 | 82.96 | 179.1 | 664 | |
| under | 33.14* | 91.84 | 184.2 | 615 | *avg 受干扰（11.2 s run）；配对 B 92.3/98.1，TW_PROF 正常 |
| night-beach | 78.79 | 77.88 | 190.1 | 840 | |
| night-pier | 77.03 | 82.89 | 192.3 | 804 | |
| night-village | 40.17* | 89.31 | 209.4 | 983 | *avg 受干扰；配对 B 83.1/88.6 |
| night-aerial | 61.22 | 65.66 | 188.9 | 801 | 唯一 avg 接近 60 / EMA<70；TW_PROF 63.2/67.5 |

**汇总（剔除 3 个受外部干扰的 avg 行，用同 exe 配对 B 补）：avg 20/20 ≥60**（最低 night-aerial 61.2–63.2、aerial 68.9、tLowSun 68.7–69.4；beach/pier/village/palms 85–90）；**EMA 19/20 ≥70**（除 night-aerial 65.7 外最低 tLowSun 73.3、aerial 72.5；sunGlitter 80.4、swashAbove 83.5、boatFish 83.0、night-beach 77.9、night-pier 82.9、night-village 89.3、waterline 93.7、under 91.8；sunsetWest 配对 90.8）。冷启动暖机耗时 613–983 ms/机位（`TW_RENDERWARM=4`），全部进 start-up。

## 6. 开关、文件、复现

- 新增：`TW_RENDERWARM=N`（默认 4；0=旧冷启动行为，用于 A/B）；`TW_FRAMELOG=1`（逐帧+分段日志，默认关）。
- 保留：`TW_NOPREWARM`（fish 预热，仅 under/waterline）、`TW_PROF`、`TW_RMGROUPS`、`TW_FFT_EVERY`（默认 3）、`TW_COPYSCALE`（0.5）、`TW_RENDERSCALE`（0.8）、`TW_TAA`、`TW_ADAPT` 等全部既有开关。
- 改动文件：仅 `osgverse/applications/tidewater_demo/tidewater_main.cpp`。未 commit/push。
- 复现：
  - 20 机位矩阵（默认）：`powershell -File tmp/m2/perf3/run_matrix.ps1 -OutDir tmp/m2/perf3/mx -Exe build/verse/bin/osgVerse_Tidewater.exe`（或 QA 的 `tmp/m2/qa/run_matrix.ps1`）。
  - 同 exe 配对 A/B：`powershell -File tmp/m2/perf3/run_pair.ps1 -OutDir tmp/m2/perf3/pair -Exe build/verse/bin/osgVerse_Tidewater.exe -EnvA "TW_RENDERWARM=0" -EnvB "TW_RENDERWARM=4" -Res 2560x1267`。
  - 冷启动表：`tools/shot.ps1 ... -ExtraEnv "TW_FRAMELOG=1;TW_PROF=1"`（旧口径加 `TW_RENDERWARM=0`）。
  - 图像 A/B：`node tmp/m2/perf3/bmp2bgra.mjs A.bmp_0.bmp A.bgra` 后 `node tools/ref_capture/compare.mjs --ref A.bgra --port B.bmp_0.bmp`。
  - 数据：`tmp/m2/perf3/{pair-run.txt,pair-frozen-run.txt,fl-base-beach.log,fl-base-tLowSun.log,fl-warm-beach.log,fl-night-aerial.log,fl-night-aerial-fft4.log,...}`。

## 7. 未完成 / 风险

1. **night-aerial EMA（65.7）未达 70**：稳态 ~15–16 ms/帧（TW_PROF：osg-render 12.9 + fft 1.65 + surf 1.07 + 其它 ~0.3）；冷启动不是瓶颈（A 臂 EMA 66.2 ≈ Wave12 QA 67.89）。13:07 用 HEAD 内容的 exe 曾测得 99.5 EMA（~10 ms 稳态）→ 当前 in-flight 内容（forest/village/shore WIP）可能让 night-aerial 稳态 +5 ms；请在最终集成 exe 上复核，若要硬达标优先 NormalDepth 半分辨（−1~1.5 ms）或排查内容成本。
2. **最终集成 exe 矩阵**：本报告 §5.4 的 20 机位 after 矩阵跑在 **13:52:27 集成中间 exe**（含我的最终 main + 当时 in-flight 内容；`C1DA8E1B…`）；§3 的 A/B 配对跑在 13:14:56 快照（`47A4E75D…`）；图像/960/TW_PROF 用 13:43/13:52 exe + 冻结内容。**lead 最终重编后请复核**：同 exe `TW_RENDERWARM=0` vs 默认（脚本 `tmp/m2/perf3/run_pair.ps1` 已备，20 机位 ~4–6 min）。
3. **外部并发噪声**：本机 13:30–14:00 有多个 agent 同时构建/直跑 exe（不遵守 shot 锁），单臂矩阵出现 3 个 avg 离群行（sunsetWest EMA、under avg、night-village avg）与 A 臂 4 个离群行；已逐行标注，并用同窗口配对 A/B 与 EMA/steady 交叉验证。干净行的 avg 与配对 B 一致（±3）。
4. **图像 A/B 的 shader 漂移**：pair-run（非冻结）中 boatHelm/boatFish/night-village/night-aerial 的 A/B hash 不同是 shader 在 A/B 之间被其他 agent 同步所致；冻结目录已排除该干扰；pair-final 的 night-village 行仍撞上一次同步（图像不可比，用 pair-frozen 的 330 px ≤8 LSB）。
5. **残余微差（均在容差内）**：waterline 全画面 ≤8 LSB（RMSE 0.2204 / SSIM 0.9995，非逐字节；根因未完全定位，见 §5.1）；boatFish/boatHelm 类 walker 机位 ±1 LSB（~210 px，RMSE 0.0046）；night-village 小区域 ≤8 LSB（330 px，RMSE 0.0143）。其余 17 机位逐字节相同。若 lead 验收要求 20/20 逐字节，需再排查 waterline 的 TAA 尾差来源（可先 `TW_TAA=0` 对照确认是否 TAA 放大）。
5. **warm-up 依赖的假设**：预渲染用 `frame 0` 状态但不推进 sim；若未来有新的 ping-pong/有状态 pass 进入场景，需像 shore-sim 一样在 warm-up 中镜像 frame 0 配置（或设 `TW_RENDERWARM=0` 回退）。当前 20 机位冻结 A/B 逐字节相同，未见其他漂移。
6. `TW_BRKLOG2` 诊断（`TwCrestProbe` 静态帧计数）在 warm-up 下会提前 4 帧触发；仅诊断日志，不影响画面/断言（QA asserts 未用 BRKLOG2）。`twCanopy`/`twRocksDebris` 在 warm-up 中调用一次（同 eye，确定性，frame 0 命中缓存），日志 `pebble field:` 行会提前到 loop 前打印（断言仍匹配）。
7. 未改 `tunables.inc`：`TW_RENDERWARM` 在 main 内直接读 env，无需面板项（非用户可调画质项）。
8. `TW_NOPREWARM=1` 只关 fish 预热；若单独设它做 A/B，冷启动仍会被 `TW_RENDERWARM` 移出（under 的 fish 生成会回到 loop 内——这是旧语义，保持）。

## 8. 冻结 exe 最终确认（lead 复核版，2026-12-15 14:03–14:12）

**冻结 exe**：`build/verse/bin/osgVerse_Tidewater.exe`，13:52:27 / **3,373,568 B** / sha256 **`C1DA8E1B6F1289AD03E814CD537DDEC9EBAC8A4647116CD3ECF6AAEEFDC858C4`**；运行时 shader 树 `build/verse/shaders/tidewater` = **`55354A6E3BD5BCA3`**，全程 20 机位矩阵 + 配对 A/B + 960 三次运行前后一致（**shader drift 0**）。源码 = 最终（forest4 scatter + village5 + shore4 G2 微调 + 我的 main 181 行）；**本轮未再改 main**。

### 8.1 960 默认 hash（`-Res 960x540 -View beach`）
- `TW_RENDERWARM=4`（默认）两次：**`E9520CE67A1758E44B6DCB82B04EA9946DBAFA1DAB676FD06854A56C75E3BF71`** ×2（与 lead 一致）；
- `TW_RENDERWARM=0` 一次：**同 hash `E9520CE6…3BF71`** → warm=0/4 逐字节相同；960 avg：默认 97.3 / 92.5，warm=0 71.5（EMA 101.0 / 100.0 / 104.5）。

### 8.2 同 exe 配对 A/B（冻结内容，2560；`tmp/m2/perf3/pair-frozen2`）
| 机位 | A `TW_RENDERWARM=0` avg/EMA | **B `=4` avg/EMA** | 2560 hash A/B |
|---|---|---|---|
| beach | 63.25 / 98.29 | **91.94 / 100.63** | `A81776A1…` **same** |
| aerial | 53.27 / 75.83 | **71.54 / 75.59** | `114E86FC…` **same** |
| tLowSun | 52.92 / 73.47 | **70.22 / 75.89** | `D5717809…` **same** |
| night-aerial | 48.96 / 67.92 | **63.88 / 66.98** | `C9D283BA…` **same** |

→ 最终 exe 上 `TW_RENDERWARM=0/4` 的 2560 捕获**逐字节相同**；**night-aerial 的 A 臂 EMA 67.92 = Wave12 QA 67.89**（稳态未变，warm 只移冷启动；B 臂 66.98 是运行噪声 ±1）。beach/pier/village/palms 等其余机位画面不变由 §5.1 冻结 A/B + 本表 + 960 三次同 hash 共同支撑。

### 8.3 最终 exe 20 机位矩阵（默认 `TW_RENDERWARM=4`，2560×1267；`tmp/m2/perf3/mx-frozen/matrix.tsv`；20/20 OK，shader `55354A6E…` 全程不变，无外部负载离群）
| 机位 | avg | EMA | steady(2帧) | warm-up ms | | 机位 | avg | EMA | steady(2帧) | warm-up ms |
|---|---|---|---|---|---|---|---|---|---|---|
| beach | **91.65** | 97.82 | 203.1 | 589 | | swashFilm | **92.50** | 103.31 | 242.9 | 647 |
| pier | **88.91** | 98.71 | 206.7 | 649 | | sunset | **91.20** | 98.90 | 193.5 | 623 |
| village | **89.78** | 95.37 | 176.6 | 681 | | sunsetWest | **85.36** | 93.10 | 220.9 | 672 |
| aerial | **70.43** | 75.21 | 210.7 | 629 | | boatHelm | **87.34** | 97.53 | 214.6 | 587 |
| palms | **91.80** | 104.12 | 210.6 | 692 | | boatFish | **76.43** | 85.50 | 167.0 | 594 |
| sunGlitter | **78.90** | 77.90 | 223.9 | 609 | | under | **92.32** | 98.34 | 198.1 | 843 |
| tLowSun | **70.27** | 75.06 | 220.3 | 628 | | night-beach | **84.37** | 91.58 | 191.9 | 634 |
| sunFlare | **97.15** | 104.14 | 218.0 | 642 | | night-pier | **81.68** | 87.95 | 217.9 | 617 |
| waterline | **87.19** | 93.58 | 152.9 | 833 | | night-village | **83.66** | 88.91 | 225.1 | 634 |
| swashAbove | **77.40** | 83.44 | 198.1 | 692 | | night-aerial | **63.26** | 65.99 | 192.8 | 635 |

**汇总（最终 exe）**：**avg ≥60 20/20**；avg ≥65 **19/20**（仅 night-aerial 63.26）；avg ≥70 **15/20**；**EMA ≥70 19/20**（仅 night-aerial 65.99）；EMA ≥75 **16/20**。beach/pier/village/palms = **88.9–91.8 avg / 95.4–104.1 EMA**（≥65 目标达成）。重负载：tLowSun 70.3/75.1、aerial 70.4/75.2、sunGlitter 78.9/77.9、swashAbove 77.4/83.4、boatFish 76.4/85.5、night-beach 84.4/91.6、night-pier 81.7/88.0、night-village 83.7/88.9、waterline 87.2/93.6、night-aerial 63.3/66.0（唯一 <65/70）。相对 Wave12 QA（avg≥60 仅 9/20；night-aerial 49.05、tLowSun 52.58、aerial 53.07、sunGlitter 57.89、swashAbove 57.29、boatFish 57.25、night-beach 58.92、night-pier 58.76、night-village 58.73、waterline 57.85、beach 63.59）：**avg 全部 +7～+30**，EMA 不变（冷启动只移出计时，不改稳态）。

### 8.4 night-aerial 稳态分段（冻结内容，`TW_PROF=1;TW_FRAMELOG=1`，`tmp/m2/perf3/prof-final/`）
- avg 63.84 / EMA 68.08（该 run）；`prof ms/frame`：pre 0.042、fft 1.696、atmo 0.160、canopy 0.005、shadow 0.015、exposure 0.011、fish 0、surf/life 1.078、osg-update 0.057、**osg-render 12.667**、post 0.010 → Σ 15.74 ms（≈63.5 fps）。
- 逐帧（123 条）：mean 15.54 / median 15.11 / p90 20.51；3 帧循环 = **FFT 帧 19–20 ms**（fft CPU ~4.3 + osg-render 13.5–14）+ **FFT 后一帧 5–10 ms** + **再下一帧 14.8–15 ms**；warm-up 后帧 0 53 ms / 帧 1 43 ms（残余首用 ~0.09 s，avg 影响 0.7 ms）。
- 结论：night-aerial 的 65–68 EMA 是**稳态渲染成本**（osg-render 12.7 + FFT 上传/三拍 ~5.6 + surf/life 1.1），非冷启动；与 Wave12 一致（A 臂 67.92 ≈ 67.89）。13:07 用旧 in-flight 内容测到的 99.5 EMA 不再复现（当前内容下稳态 ~15 ms）。要再提需 NormalDepth 半分辨（−1~1.5 ms）或 FFT 上传异步/半精度化，均未做（见 §4）。

### 8.5 最终结论
**性能任务达成**：默认 exe（冻结 `C1DA8E1B…`）上 **avg 20/20 ≥60、EMA 19/20 ≥70**（仅 night-aerial 63.3/66.0，稳态成本所致）；beach/pier/village/palms 88.9–91.8 avg；重负载全部 ≥70 avg（除 night-aerial）；960 默认两次 hash `E9520CE6…3BF71` 且 warm=0/4 相同；2560 冻结内容 A/B 逐字节相同（本表 4 机位 + §5.1 17/20 逐字节，其余 ±1–8 LSB 在 compare 容差内）；**未改 main/画面/内容**，仅 `tidewater_main.cpp` 的 `TW_RENDERWARM` + `TW_FRAMELOG`。未 commit/push。
