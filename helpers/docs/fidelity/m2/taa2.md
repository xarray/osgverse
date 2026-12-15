# M2 Wave 7 真 TAAU + 60fps 余量报告 — `m2-taa2` / task-33

工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；基线 HEAD `016ea10c`（Wave 6，默认 60fps 路径）。
冻结态最终 exe **02:51:48 / 3,310,080 B**（m1-polish 最后一次 rebuild；含并行 agent 的未提交场景改动：m1-seabed 的 terrain/seabed/water absorption、m1-polish 的 rocks/debris/props/whale 等；我的 post/taa/tunables/预热代码自 02:29:49 起行为未变，之后仅注释改动）。
本轮只改：`post_process.inc`、`taa.frag`（仅注释）、新 `taau_display.frag`、`tunables.inc`（taa/taau/bloom 变量）、`tidewater_main.cpp` 的启动预热段（`post.frag`、`taa_display.frag` 未改）。

**exe / shader 数据快照时间线**（并行 agent 持续 rebuild/sync，故每张表注明状态）：

| 时间 | exe | 数据 |
|---|---|---|
| 02:25:04 | 3,310,080 B | L2 核 + TAAU（默认仍 1）→ `l2-*` 5 机位 A/B |
| 02:29:49 | 3,309,056 B | TAAU 默认改 0 + 预热修复 + `TW_NOPREWARM` → `fin-*` 10 机位 A/B、首轮 960 hash |
| 02:38:42 | 3,310,080 B | 并行 rebuild（`terrain 02:36:05`）→ `bl3-*` bloom 指标（beach/pier 用 terrain 02:36:05；其余用 02:42:24）、`f-*` 性能块（02:46–02:48，terrain 02:42:24） |
| 02:42:24 / 02:49:05–08 | — | `terrain.frag` 冻结；`rock.frag`/`debris.frag` 微调（02:51:48 同步） |
| **02:51:48** | **3,310,080 B** | **冻结态**：`rock 02:49:05`、`debris 02:49:08`、`terrain 02:42:24`、`ocean 02:17:10`、`prop_extra 02:36:31`、`taa 02:31:11`、`taau_display 02:25:24` → `fin2-*` 10 机位 A/B、`h2-*`/`p2-*`/`b2-*` 最终验证 |

> **归因口径**：并行场景改动使跨 exe / 跨时间的 2560 指标与帧时间持续漂移（例：pier RMSE 从 Wave6 `30.85` → 冻结态 `29.64`；waterline RMSE `44.5` → `48.1`；同一 beach 默认 render 在不同时刻测得 12.7–14.3 ms）。本报告所有 TAAU / bloom 归因都用**同 exe、同 shader 状态、逐机位交错**的 A/B（记下 `build/verse/shaders` mtime 核对；中途 `rock.frag`/`terrain.frag` 等多次同步，已弃用受污染的首轮 `ab-*` 与含噪声的 `p9-*`；结论用 `fin2-*`/`l2-*`/`bl3-*`/`b2-*`/`f-*`/`h2-*`/`p2-*`）。跨 exe 的 Wave6 数字只作参考；默认基线以冻结态 exe（02:51:48）为准。

---

## 0. 结论速览

| 项 | 结果 | 关键证据 |
|---|---|---|
| 真 TAAU（P0） | **已实现**：`TW_TAAU=1` = final/TAA resolve/history 全部在渲染分辨率 2048×1014，Lanczos-2（4×4 + dering）重建到 2560×1267；`TW_TAAU=0` = Wave 6 输出分辨率 TAA 链。**默认 0**：10 机位 A/B 未达「整体更好或持平」（RMSE 7 好 3 差、SSIM 3 好 7 差；village 双差） | §1/§2 |
| 上采样核 | **Lanczos-2 4×4（16 texel 权重）+ 4×4 dering clamp**（选它：SSIM 损失比 Lanczos-3 6×6 约减半、取样 16 vs 36、接近参考 `TemporalUpscale.js` 的 Lanczos-2） | §1.3/§2.2 |
| 运动/鬼影 | walker TAAU=1 两次运行 6 帧逐字节一致；walker（栈桥/招牌/栏杆）与 drive（船/栈桥/飞鸟）**无重影/拖尾**；飞鸟在 TAAU=1 下仍略淡（Wave 6 已知的薄物体历史稀释，TAAU 未恶化） | §4、`tmp/m2/taa2/ab-walk-sign.png`、`ab-drive-boat.png`、`ab-drive-birds.png` |
| 960 默认确定性 | 冻结态（exe 02:51:48）：默认（TAAU=0）两次逐字节一致 **`78D5A156759FB5C0…`**；`TW_TAAU=1` 两次一致 `C8C5CC4F100C17C9…`；`TW_TAA=0`（FXAA 回退）`61EFDCEDEDF94A4F…`；`TW_BLOOMLEVELS=7` `52E48DDE05ABF2DF…` | §3 |
| TAAU 性能 | **≈ 中性**（clean 连续块 `f-*`：beach +0.35 ms、village −0.05、aerial −0.25 ms；122 帧 avg 59.2 vs 60.8）；早先 `p9-*` 的 +2.3 ms 是并行负载噪声。默认 0 不受影响 | §5.1 |
| 默认性能 | 冻结态默认链（TAAU=0、bloom 9、预热）：beach **60.75 avg / 90.0 EMA / render 13.19 ms**（Wave6 60.5 / 89.2 / 12.8）；pier 59.34 / 86.1；palms 59.71 / 90.1；village 54.29 / 75.9；aerial 47.91 / 65.1；under **57.75** / 95.2（Wave6 34.9）；waterline **54.52** / 84.9（Wave6 33.7） | §5.2 |
| Bloom 裁剪（P1） | 9→7 在 clean 连续块里只省 **~0.22 ms**（beach render 13.19→12.97；village −0.02）——低于 0.5 ms 阈值；且指标超出容差（beach RMSE +0.27、village +0.58、aerial +1.20、sunGlitter +1.68；SSIM 全降）。→ **默认保持 9**，`TW_BLOOMLEVELS=7/5` 作为可选开关保留 | §6 |
| waterline/under 预热（P2） | **根因是 fish bake 延迟生成（~1.37–1.42 s CPU）而非首帧 shader 编译**；启动前隐藏构建 fish（`TW_NOPREWARM=1` 可关）→ 冻结态 960 avg：under 37.56→68.61、waterline 38.07→64.05；2560 avg：under 34.9→57.75、waterline 33.7→54.52；**输出逐字节不变**（under/waterline hash 相同） | §7 |
| 默认链不回归 | 默认 = TAAU 0 + TAA 1 + bloom 9，与 Wave 6 链一致；本轮对默认链的改动只有启动预热（水下起点）与 `TW_BLOOMLEVELS` 通用化（9 级接线/顺序/相机名与旧版相同） | §8/§9 |
| Shader 错误 | 无 `glLinkProgram/glCompileShader FAILED`；`taau_display.frag` 的 GLSL 330 `const` 初始化问题在 02:20 修复（见 §8） | 各 `.log` |

---

## 1. 真 TAAU 实现（P0）

### 1.1 层级：TAA resolve 移到渲染分辨率，显示 pass 做 Lanczos 上采样

```
Wave 6（TW_TAAU=0，默认，未变）:
  scene 2048x1014 (jittered proj) -> beauty/bloom/meter @2048
    -> final @2560x1267 (bilinear 上采样 beauty, ACES/grade/flare/sharpen, 无 FXAA/dither) -> ldr 2560
    -> TAA resolve @2560 (3x3 clamp/重投影/历史 2560) -> taaHist[2] 2560
    -> taa_display (1:1 + dither) -> back buffer 2560

Wave 7 真 TAAU（TW_TAAU=1，opt-in）:
  scene 2048x1014 (jittered proj) -> beauty/bloom/meter @2048
    -> final @2048x1014 (beauty 1:1; ACES/grade/flare/sharpen; grain 按 2048 网格) -> ldr 2048
    -> TAA resolve @2048 (jitter 在渲染像素; 3x3 clamp @2048; depth 重投影; 历史 2048) -> taaHist[2] 2048
    -> taau_display: Lanczos-2 4x4 + dering -> 2560x1267 + ±1 LSB dither -> back buffer 2560
```

- 两种模式的差别只在 `setupPostProcessing` 的 `finalW/finalH`、`ldr`/`taaHist` 尺寸、final/TAA 相机 viewport、以及 display quad 的 shader：`taa.frag` 的算法完全复用（`resolution` uniform = 2048×1014、`sceneNormalDepth` 是渲染分辨率、`curTex` 是 2048 的 final 输出；jitter 本来就是渲染像素、`twPrevViewProj` 本来就是上一帧无 jitter VP，所以 3×3 clamp、速度、重投影、reset、history 权重都直接生效）。
- **jitter**：沿用 `twPostApplyJitter`（Halton(2,3) × 4 相，`taaJitter=0.5` = ±0.25 渲染像素；作用于主相机投影；帧末 `twPostRestoreProjection`）。TAAU 模式下 3×3 邻域与速度都在 2048 网格，与参考「jitter 在输入像素」一致。
- **snapshot / probes**：`g_post.camera` 仍是 outW×outH 的 present 相机（`twPostPresentCamera`，order 20，`taau_display.frag` 的 quad），`TwSnapshotCallback`/meter readback/breaker/water-query/shore-sim probes 都还挂它 → 抓到的就是最终显示图；`twPostApplyJitter` 仍只切换 `taaCam[0/1]` 的 node mask（`TW_SKIPCAMS` 保留）。
- **首帧/reset**：`frame==0` → `twTaaReset=1`，TAAU=0/1 相同；`--shot` 从帧 0 积累、帧 120 抓图，两次运行路径一致。
- 显存：`ldr + 2×history` 从 3×2560×1267×8B ≈ 78 MB 降到 3×2048×1014×8B ≈ 50 MB（−28 MB）。
- `TW_RENDERSCALE=1` 时 2048→2560 映射落回 texel 中心（L(±1)=L(±2)=0），`taau_display` 为恒等变换，TAAU=1 退化成 TAA。

### 1.2 上采样核（`taau_display.frag`，新）

- 输出像素中心映射到渲染 texel 中心坐标：`p = vUV * srcSize - 0.5`，`base=floor(p)`，`f=p-base`；对 `base-1..base+2` 的 4×4 渲染 texel 用可分离 Lanczos-2：`L2(x)=sinc(x)*sinc(x/2)`，`|x|<2`，权重 `wy*L2(k-f.y)*L2(k-f.x)`。
- **deringing**：重建值 clamp 到该 4×4 邻域的 min/max（参考 `TemporalUpscale.js` 的 aabb clamp），再按权重和归一化（边缘 clamp 重复 tap 时保持常数）；最后加与 `post.frag`/`taa_display.frag` 相同的 `postHash` ±1 LSB dither（dither 从 final 移到上采样之后，避免噪声进入 history）。
- 4×4 = 16 次 `texelFetch`（vs Lanczos-3 6×6 = 36 次）；先测了 L3，再改 L2（见 §2.2）。
- 参考位置：`reference/src/post/TemporalUpscale.js:235-557` 在输出像素用 Lanczos-2 重建当前帧 + 输出分辨率 history + 锁/不稳定/luma history；port 受「final 之后、显示空间」限制，采用「渲染分辨率 history + Lanczos-2 重建」的等价简化（无 velocity/锁/prev-depth），与原 `taa.md §7` 建议的层一致。

### 1.3 开关 / 参数

| 变量 | 默认 | 说明 |
|---|---|---|
| `TW_TAAU` | **0** | 1 = 真 TAAU（渲染分辨率 history + Lanczos-2）；0 = Wave 6 链。仅在 `TW_TAA=1` 时有效。启动时读取（restart） |
| `TW_TAA` | 1 | 0 = 回退 FXAA/raw 链（不受 TAAU 影响） |
| `TW_TAA_WEIGHT` / `TW_TAAJITTER` / `TW_TAA_SIGMA` | 0.96 / 0.5 / 2.0 | 沿用；TAAU=1 时同样生效（在 2048 网格） |
| `TW_NOPREWARM` | 0 | 1 = 关闭 fish 启动预热（§7 的 A/B 诊断） |
| `TW_BLOOMLEVELS` | 9 | 9 / 7 / 5（§6） |

### 1.4 改动文件 / 行（当前行号）

| 文件 | 内容 |
|---|---|
| `osgverse/assets/shaders/tidewater/taau_display.frag`（新） | Lanczos-2 4×4 + dering 上采样 + dither；`taaA/taaB/twTaaWhich/resolution/srcSize` |
| `taa.frag` | 仅注释（两种链说明、`curTex` 尺寸说明）；resolve 算法一行未改 |
| `post_process.inc:65-69` | `g_twTaaU` 状态 |
| `post_process.inc:373-378` | `twBloomLevels()`（9/7/5） |
| `post_process.inc:381-404` | `twCreateBeautyBloomTargets`：按 level 数建 D0..D(down-1)/U0..U(up-1) |
| `post_process.inc:528-556` | `createBloomPasses`：通用 down/up 接线（9 级与旧版同相机名/同 order 1..9） |
| `post_process.inc:638-650` | meter 读「最深的 down 级」：9/7 级 = D3(1/16)，5 级 = D2(1/8) |
| `post_process.inc:855-882` | `twCreateTaaPasses(resW,resH)`：TAAU 传 2048×1014 |
| `post_process.inc:985-1055` | `setupPostProcessing`：`taaUOn`、`finalW/finalH`、`ldr/taaHist` 尺寸、final/TAA viewport、display quad 选择 `taau_display.frag` + `srcSize` |
| `post_process.inc:1085-1094` | 启动日志：`TAA 2048x1014 [true TAAU: render-res history + Lanczos-2 -> 2560x1267]` |
| `tunables.inc:144-157` | `taaU=0`、`bloomLevels=9` 及注释（A/B 结论） |
| `tunables.inc:406,472` | `TW_TAAU` 环境表、`TW_BLOOMLEVELS` 解析 |
| `tidewater_main.cpp:4631-4662` | fish 启动预热（§7）；其余 post/taa/jitter 段未动 |

未改：`post.frag`、`taa_display.frag`、`beauty.frag`、`shaderlib.inc`、`shadow/terrain/veg/boat/ocean/rocks/player/shell/audio/fish`（fish 只被 main 的预热调用，未改 fish.inc）。

---

## 2. 静态 2560×1267 A/B（TAAU=1 vs 0，同 exe）

**冻结态 exe `02:51:48` / 3,310,080 B**；A/B 期间 shader 快照：`rock.frag 02:49:05`、`debris.frag 02:49:08`、`terrain.frag 02:42:24`、`ocean.frag 02:17:10`、`prop_extra.frag 02:36:31`、`whalewake.frag 02:22:52`、`taa.frag 02:31:11`（仅注释）、`taau_display.frag 02:25:24`；m1-polish/m1-seabed 已确认冻结（03:00 前无新 rebuild/sync）。采集：`fin2-*`（`run_pair.ps1`，逐机位 `TW_TAAU=1` 后 `TW_TAAU=0` 背靠背，02:51:53–02:57:25）。参考 = `tmp/refstills/ref-*.bgra`（night = `refnight-beach.bgra`，`-Tod 21`），`compare.mjs --resize` full 区 RMSE / SSIM。更早一轮 `fin-*`（exe 02:29:49，terrain 02:18:28）给出同样的 Δ（±0.01），说明结论不依赖并行场景版本。

### 2.1 10 机位表（`fin-*`；Δ = TAAU=1 − TAAU=0，负 RMSE / 正 SSIM = TAAU 更好）

| view | TAAU=0（默认链）RMSE / SSIM | **TAAU=1** RMSE / SSIM | ΔRMSE（=0−1） | ΔSSIM（=0−1） |
|---|---|---|---|---|
| beach | 22.44 / 0.8066 | **22.36 / 0.8044** | +0.08（TAAU 好） | +0.0022（TAAU 差） |
| pier | 29.64 / 0.5050 | **29.41 / 0.5023** | +0.23（好） | +0.0027（差） |
| village | 33.53 / 0.4426 | **34.27 / 0.4344** | **−0.74（差）** | **+0.0082（差）** |
| aerial | 28.86 / 0.4154 | **28.84 / 0.4162** | +0.03（好） | −0.0008（好） |
| palms | 33.83 / 0.6467 | **33.68 / 0.6445** | +0.15（好） | +0.0021（差） |
| sunGlitter | 37.43 / 0.4551 | **37.48 / 0.4516** | −0.05（差） | +0.0035（差） |
| sunFlare | 53.20 / 0.8266 | **53.05 / 0.8279** | +0.15（好） | −0.0013（好） |
| waterline | 48.12 / 0.6125 | **48.06 / 0.6105** | +0.06（好） | +0.0021（差） |
| tLowSun | 34.71 / 0.5058 | **34.76 / 0.5062** | −0.05（差） | −0.0004（好） |
| night-beach | 36.85 / 0.6460 | **36.83 / 0.6458** | +0.02（好） | +0.0002（差） |

统计：**RMSE TAAU 更好 7 / 更差 3；SSIM TAAU 更好 3（aerial/sunFlare/tLowSun，幅度 ≤0.0013）/ 更差 7**；village 两项都明显更差（RMSE +0.74、SSIM −0.0082），是全机位唯一「双差」；sunGlitter 也双差（−0.05 / −0.0035）。逐区域看（fin 轮的 beach/pier）：TAAU 主要在 horizon 的 RMSE 更好（beach 37.60→37.35、pier 36.62→36.43）而 SSIM 在 horizon/center 略降（pier center 0.3908→0.3710），即**更锐、更干净，但比参考的柔化版本更「硬」**；village 的密集植被/岩石高频最吃亏。

### 2.2 上采样核：Lanczos-3 6×6（首轮）→ Lanczos-2 4×4（采用）

- 首轮 `ab-*`（exe 02:18:38，Lanczos-3 6×6 = 36 tap）：10 机位 TAAU=1 vs 0：RMSE 好 5 / 差 5，SSIM 仅 sunFlare 好（+0.0001）、其余 9 个机位 −0.0011…−0.0099。**但该轮中途并行 agent 同步了 `rock.frag`（02:22:07）/`debris.frag`（02:22:18）/`whalewake.frag`（02:22:52），arm1（02:21–02:22:40）与 arm0（02:22:40–02:24:45）shader 状态不同 → 只作趋势参考，不用于结论。**
- 改 Lanczos-2 4×4 + dering 后，在 5 个机位做交错 A/B（`l2-*`，exe 02:25:04，shader 状态一致）：
  beach ΔRMSE −0.07 / ΔSSIM −0.0022；pier −0.24 / −0.0028；village +0.75 / −0.0083；sunGlitter +0.07 / −0.0035；sunFlare −0.15 / **+0.0013**。同场景可比处 SSIM 损失约为 L3 的 1/2（beach −0.0022 vs −0.0033；pier −0.0028 vs −0.0046），且取样少 20 次；最终 `fin-*`（L2）复现同样结果。
- 结论：**L2 保留为 TAAU 的核**（更接近参考的 Lanczos-2、成本低、SSIM 损失小）。

### 2.3 结论：默认保持 `TW_TAAU=0`

按验收口径「整体更好或持平才保留默认 1」：TAAU 在 SSIM 上 7/10 更差（village −0.0082、sunGlitter −0.0035、pier −0.0027、beach −0.0022、palms/waterline −0.0021），RMSE 也只是 7/10 小幅改善（最大 −0.23）且 village +0.74；同时 TAAU=1 在性能上没有收益（beach +0.35 ms，§5.1）。→ **`TW_TAAU` 默认 0；TAAU 实现与开关保留**（`TW_TAAU=1`），供后续在 reference-style TAAU（输出分辨率重建 + 锁/velocity）方向继续。默认链即 Wave 6 链，指标/哈希不受 TAAU 影响。

### 2.4 默认链（TAAU=0）vs Wave 6（2560；验收用默认全机位 compare）

冻结态 `fin2-*-0` 默认 vs Wave 6（exe 02:08:23，`docs/fidelity/m2/perf.md §4`）：

| view | Wave6 RMSE / SSIM | 冻结态默认 RMSE / SSIM | ΔRMSE / ΔSSIM |
|---|---|---|---|
| beach | 22.51 / 0.8085 | 22.44 / 0.8066 | −0.07 / −0.0019 |
| pier | 30.85 / 0.5041 | 29.64 / 0.5050 | −1.21 / +0.0009 |
| village | 33.49 / 0.4434 | 33.53 / 0.4426 | +0.04 / −0.0008 |
| aerial | 30.85 / 0.4116 | 28.86 / 0.4154 | −1.99 / +0.0038 |
| palms | 33.82 / 0.6477 | 33.83 / 0.6467 | +0.01 / −0.0010 |
| sunGlitter | 37.63 / 0.4553 | 37.43 / 0.4551 | −0.20 / −0.0002 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | 0.00 / 0.0000 |
| waterline | 44.50 / 0.6150 | 48.12 / 0.6125 | **+3.62 / −0.0025** |
| tLowSun | 34.78 / 0.5008 | 34.71 / 0.5058 | −0.07 / +0.0050 |
| night beach | 36.82 / 0.6462 | 36.85 / 0.6460 | +0.03 / −0.0002 |

说明：默认链本轮**没有改**（TAAU=0、TAA=1、bloom 9；接线/顺序/相机与 Wave 6 相同）；差异来自并行场景改动（m1-seabed 的 seabed/water absorption、m1-polish 的 rock/debris/props 等）。SSIM 全部在 ±0.005 内（tLowSun +0.0050 恰在边界）；pier/aerial RMSE 明显改善；**waterline RMSE +3.62（44.50→48.12）是并行水上/rock 改动的结果，与 TAAU/bloom/预热无关**（同 exe 下 TAAU=1 为 48.06；m1-seabed 负责 water absorption/rock 的归因）。最终基线以 lead 在冻结态 exe（02:51:48）上重录为准；上表即该 exe 的默认数（`fin2-*-0`）。

评审可用证据：`tmp/m2/taa2/fin2-*.png`、`fin2-*.json`、`fin-*.png/json`（前一 exe，Δ 一致）、`ab-walk-sign.png`、`ab-drive-boat.png`、`ab-drive-birds.png`、`ab-pier-trees.png`、`ab-pier-boat.png`。

---

## 3. 960×540 确定性与回退（冻结态 exe `02:51:48`；shader：rock 02:49:05 / debris 02:49:08 / terrain 02:42:24 / prop_extra 02:36:31）

`tools/shot.ps1 -Res 960x540 -View beach`，SHA256 前 16 位（`run_final.ps1`，02:57:44–02:58:22）：

| 运行 | hash | 说明 |
|---|---|---|
| 默认 ×2 | **`78D5A156759FB5C0`** ×2 | 两次逐字节一致；默认 = TAAU 0 + TAA 1 + bloom 9 |
| `TW_TAAU=1` ×2 | `C8C5CC4F100C17C9` ×2 | TAAU 链两次逐字节一致（与默认不同 → TAAU 确实生效） |
| `TW_TAA=0` | `61EFDCEDEDF94A4F` | FXAA 回退链仍可用（≠ 默认 → 默认确为 TAA 链） |
| `TW_BLOOMLEVELS=7` | `52E48DDE05ABF2DF` | 7 级 bloom 生效（≠ 默认 9） |

- 与 Wave 6 的 `F5DFF8B6…04AD` 不同：冻结 exe 含并行 agent 的场景/shaders 改动（terrain/seabed/rock/debris/props/whale 等）+ 预热代码；纯链归因见 `TW_TAAU`/`TW_TAA` 对照。lead 重录最终默认 hash 用上表 **`78D5A156759FB5C0…`**（exe 02:51:48 / 3,310,080 B）。
- 同一冻结点上 `TW_TAAU=1` 与 `TW_BLOOMLEVELS=7` 均与默认不同 → 两个 opt-in 开关都确实接入了链。exe 02:29:49（`AF2BC619…`）→ 02:38:42（`80FD2417…`）→ 02:51:48（`78D5A156…`）的 hash 变化来自并行场景 shader 同步，不是 post/taa 链变化。
- `under`/`waterline` 的预热中性验证见 §7（`TW_NOPREWARM=1` 与预热默认逐字节一致：under `9F78BEEAA1201BAA…`、waterline `5A1AE3CC5F46CD8F…`，960，冻结态）。

---

## 4. 运动 / 鬼影（1280×720；TAAU=1 vs 0；运行于 exe 02:29:49、shader terrain 02:36:05/rock 02:22:07，TAAU 代码与冻结态相同）

- **walker**：`TW_KEYS=w:0-240;TW_SEQ=6;TW_SEQ_EVERY=15;TW_SEQ_START=120`（帧 120–195，沙滩上向栈桥前进）。
  - 确定性：TAAU=1 跑两次，6 帧 SHA256 全部逐字节一致（`96A646D0…`, `2CB67DFE…`, `BBCAD18F…`, `D59E336C…`, `C390FBDB…`, `E1A4303B…`）。
  - 同 exe A/B（帧 2）：RMSE 2.46 / MAE 0.93 / changed>2 12.5%（差异来自 AA/锐度/水面时间平均）。
  - 目视（`ab-walk-sign.png`，左 TAAU=0 / 右 TAAU=1）：招牌、立柱、栏杆对齐、无重影/拖尾；TAAU=1 边缘更利落。
- **drive**：`TW_DRIVE_TEST=1;TW_SEQ=6;TW_SEQ_EVERY=15;TW_SEQ_START=145`（帧 145–220；chase → helm）。
  - A/B 帧 2（chase）：RMSE 2.61 / MAE 1.23 / >2 20.8%；帧 4（helm）：RMSE 3.39 / MAE 1.32 / >2 17.1%。
  - 目视（`ab-drive-boat.png`、`ab-drive-birds.png`）：船体/栏杆/浮标/栈桥对齐，无拖尾；TAAU=1 船体更干净。飞鸟：左（TAAU=0）亮白、右（TAAU=1）略淡/略小 —— 与 `taa.md §8.1` 的「无 velocity 薄移动物被历史稀释」一致，**不是 TAAU 新问题**，未有双影。
- 风险不变：无 velocity buffer / 无 prev-depth 反遮挡；快速移动物/镜头切换仍依赖 clamp 降权；若以后加运行时切镜，需在切镜帧置 `twTaaReset=1`。TAAU=1 的 `twTaaReset` 逻辑与 TAAU=0 相同（`frame==0`）。

---

## 5. 性能（2560×1267，`TW_PROF=1`，默认 vsync off）

> 归因块 = `run_perf2.ps1`（`f-*`，02:46:24–02:48:25 连续 14 次；exe 02:38:42，块内 shader 稳定：`terrain 02:42:24`、`prop_extra 02:36:31`、`rock 02:22:07`、`debris 02:22:18`、`whalewake 02:22:52`、`taa 02:31:11`、`taau_display 02:25:24`；块内 `build/verse/shaders` 无变化。冻结态 02:51:48 只把 rock/debris 的湿岩/卵石配色微调（02:49:05/08），不影响渲染成本；默认 fps 与冻结态一致）。早先 `p9-*`/`b7-*`/`b5-*` 一轮有 shader 同步穿插 + 并行负载（如 `p9-beach` 16.6 ms vs clean 13.5 ms），数值不作结论。

### 5.1 TAAU / bloom 的增量（同块背靠背）

| view | 默认（TAAU=0, bloom 9）render / avg / EMA | TAAU=1 | bloom 7 | bloom 5 |
|---|---|---|---|---|
| beach | 13.19 ms / 60.75 / 90.0 | 13.54 / 59.21 / 89.9（**+0.35 ms**） | 12.97 / 60.89 / 89.7（−0.22） | 12.96 / 61.69 / 89.3（−0.23） |
| village | 14.76 / 54.29 / 75.9 | 14.71 / 54.33 / 76.3（−0.05） | 14.74 / 54.12 / 76.7（−0.02） | 15.04 / 53.33 / 76.9（+0.28） |
| aerial | 17.21 / 47.91 / 65.1 | 16.96 / 48.64 / 64.7（−0.25） | — | — |

→ **TAAU=1 与默认性能基本中性**（−0.25…+0.35 ms：2048 final/TAA 省下的与 2560 的 16-tap Lanczos 显示 pass 基本抵消）；**bloom 9→7 只省 ~0.2 ms**（beach −0.22 / village −0.02），5 级没有额外收益（village +0.28 噪声内）→ 均不构成「>0.5 ms 余量」。

### 5.2 默认配置 fps（2560；TAAU=0、bloom 9、预热默认开；122 帧 avg / 末尾 EMA）

| 机位 | avg fps | EMA | render ms | Wave6 avg / EMA | 备注 |
|---|---|---|---|---|---|
| beach | **60.75** | 90.0 | 13.19 | 60.5 / 89.2 | 持平 |
| pier | 59.34 | 86.1 | 13.15 | 59.5 / 86.1 | 持平 |
| palms | 59.71 | 90.1 | 13.08 | 62.1 / 91.4 | 略低（并行场景改动） |
| village | 54.29 | 75.9 | 14.76 | 55.3 / 79.7 | 略低 |
| aerial | 47.91 | 65.1 | 17.21 | 48.9 / 65.4 | 持平 |
| under | **57.75** | 95.2 | 13.11 | 34.9 / 97.1 | **预热**：fish warm-up 1416 ms（loop 外） |
| waterline | **54.52** | 84.9 | 14.07 | 33.7 / 85.1 | **预热**：fish warm-up 1385 ms（loop 外） |

beach 默认 prof（`f-beach-t0`）：`pre 0.04 + fft 1.62 + atmo 0.13 + canopy 0.01 + shadow 0.27 + exposure 0.004 + surf/life 1.24 + osg-update 0.06 + osg-render 13.19 + post 0.008` ≈ 16.6 ms CPU/帧。默认链相对 Wave6 无新增逐帧工作（TAAU 默认关、bloom 9 与原接线同、预热只在水下起点且移出计时窗口）；beach/pier/palms/village/aerial 的 ±1–3 fps 差来自并行场景改动与测量噪声，steady EMA 与 Wave6 同档（beach 90.0 vs 89.2）。

**60fps 余量参考（均未改默认）**：默认链 `TW_RENDERSCALE=0.75 / 0.70`（冻结态 `rs75-beach` / `rs70-beach`）：render 12.29 / 11.75 ms，avg **64.07 / 66.30**，EMA 95.4 / 103.3；代价是更软/指标变化（Wave6 已评估 0.8 柔化更贴参考）。bloom 7（~0.2 ms）与 TAAU（≈0）都不是有效余量来源。

---

## 6. Bloom 裁剪（P1）：9 → 7 / 5

实现：`TW_BLOOMLEVELS`（`tunables.inc:157,472`；`post_process.inc:373-378,381-404,528-556,638-650`）。9 = 5 down(D0..D4)+4 up(U3..U0)（参考/旧默认）；7 = D0..D3+U2..U0；5 = D0..D2+U1..U0。9 级时相机名/order/目标全与旧版一致；7/5 少建对应 target 与 POST_RENDER 相机；meter 在 5 级时改读 D2（1/8，仍是 composed beauty）。`TW_BLOOM=0` 等原有开关不受影响。

### 6.1 性能（`f-*` 连续块；TW_PROF；2560）

| view | 9 级（默认）render / avg | 7 级 render / avg | Δrender | 5 级 render / avg | Δrender |
|---|---|---|---|---|---|
| beach | 13.19 ms / 60.75 fps | 12.97 / 60.89 | **−0.22 ms** | 12.96 / 61.69 | −0.23 ms |
| village | 14.76 / 54.29 | 14.74 / 54.12 | **−0.02** | 15.04 / 53.33 | +0.28（噪声） |

（同一 `f-*` 连续块，02:46–02:48；122 帧含 warm-up。7 级只省 **0.22 ms**（beach）/ 0.02 ms（village）；5 级没有额外收益。早先 `p9/b7/b5` 一轮看似省 1.4 ms 是不同 shader 状态 + 负载噪声，已由 clean 块纠正。）

### 6.2 指标 A/B（2560；`bl3-*`，exe 02:38:42；每机位 9/7/5 背靠背；02:38:53–02:44:26）

> shader 快照：`rock 02:22:07`/`debris 02:22:18`（02:51:48 之前的版本）；`terrain` 在 02:42:24 同步：beach/pier 用 02:36:05，aerial/sunGlitter/sunFlare/waterline 用 02:42:24；**village 的 L9（02:42:22）与 L7/5（02:42:31+）跨了 terrain 同步 → village 的 9→7 差值含场景改动**（7→5 同状态，+0.76 有效）。冻结态复验（`b2-beach-*`，exe 02:51:48，rock 02:49:05）：**9 = 22.44/0.8066；7 = 22.68/0.8036（+0.24/−0.0030）；5 = 23.28/0.8001（+0.84/−0.0065）**，与下表 beach 行一致。

| view | 9 级（默认）RMSE / SSIM | 7 级 RMSE / SSIM | Δ7 | 5 级 RMSE / SSIM | Δ5 |
|---|---|---|---|---|---|
| beach | 22.59 / 0.8055 | 22.86 / 0.8025 | **+0.27 / −0.0030** | 23.49 / 0.7990 | +0.90 / −0.0065 |
| pier | 29.71 / 0.5049 | 29.37 / 0.5023 | −0.34 / −0.0026 | 29.33 / 0.4994 | −0.38 / −0.0055 |
| village | 33.56 / 0.4421 | 34.14 / 0.4380 | **+0.58 / −0.0041** | 34.90 / 0.4335 | +1.34 / −0.0086 |
| aerial | 28.79 / 0.4155 | 29.99 / 0.4104 | **+1.20 / −0.0051** | 31.31 / 0.4050 | +2.52 / −0.0105 |
| sunGlitter | 37.46 / 0.4550 | 39.14 / 0.4477 | **+1.68 / −0.0073** | 40.78 / 0.4409 | +3.32 / −0.0141 |
| sunFlare | 53.20 / 0.8266 | 52.91 / 0.8228 | −0.29 / −0.0038 | 52.62 / 0.8192 | −0.58 / −0.0074 |
| waterline | 48.26 / 0.6121 | 47.98 / 0.6087 | −0.28 / −0.0034 | 47.75 / 0.6051 | −0.51 / −0.0070 |

（Δ = arm − 9 级；负 RMSE = 更好。7 级相对 9 级：RMSE 3 好 4 差，SSIM 7/7 全部下降；**beach +0.27、village +0.58、aerial +1.20、sunGlitter +1.68 均超出 ±0.15 RMSE 容差**。观感：9 vs 7 全图 MAE 2.77/2.78/2.87（beach/sunGlitter/sunFlare），>2 像素比例 93%/73%/77%，max 22–38 —— 去掉 1/32、1/16 宽光晕后天空/水面的整体泛光略收，不是只影响太阳周围的小改动；`bloom-beach-9v7-sky.png` 可见右侧天空更蓝、云边光晕略收。）

### 6.3 结论

**不改默认（保持 9 级），只保留 `TW_BLOOMLEVELS=7/5` 与报告。** 两条理由都成立：① 收益 <0.5 ms（clean 块 beach −0.22 ms、village −0.02 ms；`f-*`），② 指标/观感回归：7 级在 beach（+0.27，冻结态复验 +0.24）、village（+0.58）、aerial（+1.20）超 ±0.15 RMSE，sunGlitter +1.68 更明显；SSIM 全机位下降（−0.0026…−0.0073）；9 vs 7 全图 MAE 2.8–3.3、>2 像素 73–93%，是全局泛光变化而非局部细节；5 级更差（beach +0.90、aerial +2.52、sunGlitter +3.32、village +1.34）。`sunFlare` 是唯一 7 级 RMSE 变好（−0.29）的机位，但 SSIM 仍 −0.0038。→ 9 级保留；`TW_BLOOMLEVELS=7/5` 留给需要时 A/B（接线/开关已就绪，改默认需重录基线）。

---

## 7. waterline / under 首帧预热（P2）

### 7.1 根因：fish bake 延迟生成，不是 shader 编译

- 任务描述假设「首帧 underwater/水滴 shader 编译」；实测日志给出不同答案：`waterline`/`under` 的 `--shot` 在循环内打印 `[Tidewater] fish generated from code: 18 species, 62 groups, 1996 individuals`。`buildFishNow()` 的 `mustGen` 判断查的是 `ASSET_DIR + "reef/twfish.bin"`（资产包无此文件，而 `gen_cache/reef/twfish.bin` 才是缓存），所以每次水下起点都会在**第一帧**重新生成 fish bake 并建节点/上传（`fishDeferred` 延迟到首次 `eye.z() < swashLevel`）。`under` 与 `waterline`（eye.z 0.02 < swash 0.151）都触发；其他机位不触发。1.5 s 级 CPU 生成计入 122 帧平均，而 steady EMA 不受影响 → 这就是 Wave 6 的 avg 33–35 / EMA 85–97 的全部来源。
- 同 exe A/B 佐证：`TW_NOPREWARM=1`（把 bake 留在循环里）960 avg under 23.86 / waterline 34.97；预热后 53.01 / 59.42（见 §7.3）。预热只把生成移出计时窗口，不减少总启动时间。

### 7.2 实现（`tidewater_main.cpp:4631-4662`）

- 循环开始前（`loopStartMs` 之前、所有相机/场景已就绪）：若 `fishDeferred && showFish` 且「帧 0 会进入水下」——复刻帧循环的条件：`eye.z < swashLevel(time0)` 或 `TW_FISHABOVE`（`time0` 同帧 0 的 `forcedTime` / `fixed dt·timeScale` / 1/60·timeScale）——则 `buildFishNow()` 后 `fishDeferred=false`、`twFishSetVisible(false)`，不 step 模拟、不渲染、不记帧、不触发快照/日志（除一行 `fish warm-up: built hidden before the loop in … ms; excluded from the frame average`）。
- 帧 0 的循环路径（`if (fishOn)`）与原来完全一致：`twFishSetVisible(true)` + `twFishUpdate`。**输出逐字节不变**（§7.3）。
- 位置：只在启动时执行一次；对默认（beach 等非水下起点）不进分支 → 启动时间/行为不变；水下起点启动时间 +~1.42–1.48 s（`start-up` 5.2 s → 约 6.7 s 总 pre-loop；`TW_NOPREWARM=1` 时生成落到循环内）。
- 诊断开关：`TW_NOPREWARM=1`（`main.cpp:4641`）跳过预热，用于 A/B/回退。
- 修复的坑：最初版本忘了 `fishDeferred=false`，导致预热后又生成一次（124 groups / 3992 individuals 重复节点）；已修（`main.cpp:4654`），此前测试日志已弃用。

### 7.3 验证（960 双 hash + 2560 fps）

| 场景（冻结态 960） | 预热默认 hash | `TW_NOPREWARM=1` hash | 输出 |
|---|---|---|---|
| `-Shot under` 960 | `9F78BEEAA1201BAA` | `9F78BEEAA1201BAA` | **逐字节一致** |
| `-View waterline` 960 | `5A1AE3CC5F46CD8F` | `5A1AE3CC5F46CD8F` | **逐字节一致** |

| 运行（960，冻结态 `p2-*`） | avg fps（122 帧） | 122 帧总时长 | fish 预热/生成 | hash |
|---|---|---|---|---|
| `p2-under`（预热） | **68.61** | 1.778 s | warm-up 1374 ms（loop 外） | `9F78BEEA…` |
| `p2-under-np`（`TW_NOPREWARM=1`） | 37.56 | 3.248 s | 循环内（生成 + 首帧） | `9F78BEEA…`（同） |
| `p2-waterline`（预热） | **64.05** | 1.905 s | warm-up 1392 ms（loop 外） | `5A1AE3CC…` |
| `p2-waterline-np`（`TW_NOPREWARM=1`） | 38.07 | 3.204 s | 循环内（生成 + 首帧） | `5A1AE3CC…`（同） |

2560 冻结态/近冻结态：`f-under` avg **57.75** / EMA 95.2（warm-up 1416 ms，render 13.11 ms）；`f-waterline` avg **54.52** / EMA 84.9（warm-up 1385 ms，render 14.07 ms）。对比 Wave 6 的 34.9 / 33.7：**avg 提升 ~23 / ~21 fps，steady EMA 同档（95.2 vs 97.1；84.9 vs 85.1）** → 提升全部来自把 ~1.4 s 的 bake 移出计时窗口。

（更早 exe 02:29:49 上同样验证过：960 预热/不预热 hash 分别 `9F78BEEA…`/`A1ECCB77…` 逐字节一致；`post-*` 日志保留。冻结态 waterline hash 从 `A1ECCB77…` 变 `5A1AE3CC…` 是 rock/debris 同步所致，与预热无关。）

**未做/风险**：没有把 `gen_cache/reef/twfish.bin` 变成优先加载（那属于 fish 资产路径；只做启动预热即可达标）；交互中从水面下游到水下的首次仍会在当时生成（未预热场景），但启动时已在水下的 review 机位/场景不再吃这一帧。总启动时间对水下起点 +~1.45 s（可接受）；显存/状态不变。

---

## 8. 风险 / 未完成

1. **TAAU 默认关闭**：按 A/B 结果保留实现、默认 0。若后续希望默认 TAAU，建议：把 resolve 放回参考层（beauty 之后、bloom/meter 之前，线性 HDR，输出分辨率重建）并移植参考的 lock/luma-instability/velocity；或在当前层把 Lanczos 换成「输出分辨率重建 + 低分辨率 history 混合」并重新标定。当前 2048-history + Lanczos-2 已证明 RMSE 略优但 SSIM 略损。
2. **TAAU=1 性能**：clean 块里与默认基本中性（beach +0.35 ms、village −0.05、aerial −0.25）：16-tap Lanczos 显示 pass 的开销与 final/TAA 降分辨率省下的基本抵消。若要再省，可把 4×4 的 16 次 `texelFetch` 合并成 4 次 bilinear `texture`（2×2 配对），默认 0 下无收益，未做。
3. **TAAU 的 aliasing/鬼影**：无 velocity/prev-depth；与 TAA 相同依赖 clamp。walker 前进 + drive 实测无重影；飞鸟略淡（已知）。未做 `--shot under` 的 TAAU A/B（waterline 已在 10 机位内；under 只有默认链预热验证）——TAAU 在 under 上无特殊分支，风险低。
4. **Bloom 7 级**：省 ~0.22 ms（<0.5 ms 阈值）且 beach RMSE +0.24/+0.27、village +0.58、aerial +1.20、sunGlitter +1.68 超容差、SSIM 全降 → 不改默认。若未来为 60fps 余量愿意接受这些回归，可把 `bloomLevels` 默认改 7（接线/开关已就绪），但必须重录全机位基线；5 级不建议（无额外收益、回归更大）。`sunFlare` 7 级 RMSE 反而 −0.29（SSIM −0.0038），是唯一 RMSE 变好的机位。
5. **并行改动漂移**：冻结 exe（02:51:48）含 m1-seabed/m1-polish 的未提交场景改动，跨 exe 指标/fps 与 Wave6 不可直接比（§2.4）；本轮默认链无新增逐帧工作，beach render 13.19 ms / avg 60.75 与 Wave6 12.8 / 60.5 基本持平；waterline RMSE +3.62 属并行 water/rock 改动。最终基线请 lead 用冻结 exe 重录。
6. **`taau_display.frag` GLSL 330 兼容**：初版在循环内用 `const int/float = 非恒定表达式`，驱动报 `C1059 non constant expression in initialization`，导致 02:18:38–02:20 期间默认 TAAU=1 的 post link 失败；已去掉 `const` 并在 02:20 修复+同步（m1-seabed 已通知）；最终版本无 shader/link 错误。
7. **启动预热**：`TW_NOPREWARM=1` 已留作回退；水下起点启动 +~1.4 s；`waterline` 的 `eye.z=0.02 < swash 0.151` 判定依赖 `swashLevel(time0)` 与帧循环一致（`time0` 复刻帧 0 的 `forcedTime`/固定 dt）；若以后改 `swashLevel`/帧 0 时间语义需同步更新预热条件（同一函数，低风险）。预热不改变输出（冻结态 under/waterline hash 与 NOPREWARM 逐字节一致）。
8. **未做**：TAAU 下的 `TW_TAA=0` 组合（TAAU 只在 TAA=1 时生效，TAA=0 直接回退 FXAA）、TAAU 的 under 机位 A/B、TAAU 的 velocity/锁、bloom 的「9 级但合并 pass」等。

---

## 9. 复现命令与证据

```powershell
# 构建（同步 shader；默认 TAAU=0）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 静态 A/B（同 exe、逐机位交错；TAAU=1 后 0）—— 冻结态
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/taa2/run_pair.ps1 -Tag fin2 -Views "beach,pier,village,aerial,palms,sunGlitter,sunFlare,waterline,tLowSun,night-beach"
node tmp/m2/taa2/summary.cjs fin2
# 960 确定性 / 回退 / bloom 7 + 预热中性 + 冻结态 bloom beach 9/7/5
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/taa2/run_final.ps1
# 运动（walker / drive，TAAU=1 vs 0，1280x720）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/taa2/run_motion.ps1
# 性能块（TAAU / bloom / 默认机位 / 预热）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/taa2/run_perf2.ps1
# Bloom 9/7/5 指标（逐机位交错）
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/taa2/run_bloom3.ps1 -Tag bl3 -Views "beach,pier,village,aerial,sunGlitter,sunFlare,waterline"
# 预热 A/B（同 exe；冻结态 hash 见 p2-*，早期 exe 见 post-*）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/taa2/p2-under -Res 960x540 -Shot under
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/taa2/p2-under-np -Res 960x540 -Shot under -ExtraEnv "TW_NOPREWARM=1"
# 单张 2560（任意机位）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/taa2/x-beach -Res 2560x1267 -View beach -ExtraEnv "TW_TAAU=1"
node tools/ref_capture/compare.mjs --view beach --port tmp/m2/taa2/x-beach.bmp_0.bmp --resize
```

证据目录 `tmp/m2/taa2/`：
- 脚本：`run_pair.ps1`、`run_ab.ps1`、`run_bloom3.ps1`、`run_perf.ps1`、`run_perf2.ps1`、`run_motion.ps1`、`run_hash.ps1`、`run_final.ps1`、`summary.cjs`、`bloom_summary.cjs`。
- TAAU 静态 A/B：**`fin2-*`（冻结态，10 机位，主表）**、`fin-*`（exe 02:29:49，Δ 一致）、`l2-*`（L2 5 机位）、`ab-*`（L3 首轮，受 shader 同步污染，仅趋势）、`ab-beach-crop.png`、`ab-pier-trees.png`、`ab-pier-boat.png`。
- 运动：`motion-walk-taau{0,1,1r}.*`、`motion-drive-taau{0,1}.*`、`ab-walk-sign.png`、`ab-drive-boat.png`、`ab-drive-birds.png`。
- 性能：**`f-*.log`（clean 连续块，主表）**、`runperf2.log`；`rs75-beach.log`、`rs70-beach.log`；早先 `p9-*.log`、`b7-*.log`、`b5-*.log`（噪声/不同 shader 状态，仅参考）。
- Bloom：**`bl3-*`**、`b2-beach-*`（冻结态复验）、`bl-*`、`bloom_summary.cjs`、`bloom-beach-9v7-sky.png`、`bloom-beach-9v7-diff.png`。
- 预热：**`p2-under*`、`p2-waterline*`**（冻结态）；`post-under960*`、`post-waterline960*`、`pre-under960*`、`pre-waterline960*`（早期 exe）。
- hash：**`h2-*`**（冻结态，主表）、`runfinal.log`；`h960-*`、`runhash.log`（早期 exe 02:38:42）。
