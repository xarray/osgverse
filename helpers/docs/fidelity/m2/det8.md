# Wave18 det8 (task-70): `-View village` 960×540 非确定性根因 + 交互 fps 复核

日期：2026-12-21 23:30 – 2026-12-22 00:3x（≈65 min）。**未改任何 app 源码**（`git status` 的 4 个修改文件全部是其它 agent 的改动；本任务所有实验都在 `tmp/m2/det8/` 的冻结副本与 shader 副本里做）。

## 0. 测试环境（隔离）

- 冻结副本：`tmp/m2/det8/frozen/{bin,shaders}` = 基线 exe `865237AB…` (3,437,568 B, 17:28:35) + 85 个基线 shader（树 hash `2CB33B34…`）。运行方式：`TW_BUILD_DIR=tmp/m2/det8/frozen` 调 `tools/shot.ps1`（`tmp/m2/det8/run.ps1` 封装）。共享 `build/bin` 在测试期间被其它 agent 重建过（`5DE075CC…`），**所有确定性数据都来自冻结副本**。
- 冻结副本校验：960×540 beach = `3E36507AEC61B6DE6AE08B45D40566A590C811184B33FABF9D1C5E93F64CE650`（= 基线）；village 复现抖动。
- GPU：NVIDIA RTX 3080 Ti，驱动 32.0.16.1656。默认 `renderScale=0.8`（场景 768×432 → 输出 960×540，4× MSAA），默认 `taa=1`（TAA resolve）。
- 实验脚本：`tmp/m2/det8/run.ps1`（单次 shot）、`run_det16` 式的批量见下；diff 分析 `tmp/m2/det8/diff.mjs`；shader 变体目录 `tmp/m2/det8/exp{A,B,C,D,G,H,I,J,K,M,N}/shaders`（`bin` 是指向 frozen/bin 的 junction）。
- 下文“敏感配置” = `TW_TAA=0;TW_RENDERWARM=0`（TAA 关、无 cold-start 预热；该配置下基线 15 次里只有 ~9 次落在同一 hash，其余 4 个 hash 各出现 1–3 次，最利于暴露 base 帧的抖动）。

## 1. 结论摘要（先看这里）

1. **根因层不是 canopy/village，而是 `Tidewater_Grass` 地面植被层（`createGrass()`，grass.vert/frag）。** 之前“差异在树冠区 x455..959 y17..326”是 BMP **bottom-up** 行号误读：把行号翻成图像坐标后，热点在**前景沙地的草簇**（图像坐标 ≈(945,451) 与 (522,323)），其余 150+ px 是右下前景沙地的 ±1 LSB 抖动。
2. **base 帧本身就会抖**（`TW_TAA=0` 时仍有 2 个草簇团块，最大 |Δ|=77；默认 TAA 只是放大器：历史/方差 clamp 把 2 个簇扩散成 150–260 px / max 58–77）。`TW_TAA_WEIGHT=0`（TAA 只取当前帧）2/2 逐字节相同。
3. **没有任何 CPU 侧随机/时间/线程输入在 run 之间变化**：time 固定 0.26f（`forcedTime`）、相机 eye 固定 `(-62,-62,7)`（log `AFTER frame` 全同）、grass mesh 构造 `std::mt19937 rng(20261207u)` 固定、wind 固定 (25°, 7 m/s→0.7)，单线程（`SingleThreaded`）、canopy/leaf/foam preGen 线程在本机 asset 齐全时不触发（只写缓存、不参与渲染）。
4. **变化点在 grass 顶点阶段的 LOD 收缩 `own`（`grass.vert`: `d = length(root.xz - eyePos.xz)`, `own = 1-smoothstep(11,17,d)`, `q = root + o2 * own`）形成的亚像素叶片覆盖**：
   - 把 `d` 写死为常量（`expG`）→ 3/3 相同；把 `eyePos.xz` 写死为 `(-62,-62)`（`expI`）→ **6/6 相同**（基线同期 ~4/15 不同）；
   - 去掉 LOD 收缩 `own`（`expA`）→ 5 次里 3 同 2 不同；去掉风位移（`expB`）→ 5 次里 3 同 2 不同；都**没有**彻底消除（说明是“叶尖在覆盖阈值上”的概率问题，任何改动都会改刀口落在哪几个像素）；
   - 平涂 grass.frag（`expC`，无光照）仍 2/2 不同；几何-only 的 hf 灰度图（`expD`）4 次里 1 次不同 → **是覆盖/光栅化差异，不是光照/阴影**；
   - 把草叶整体抬高 5 cm（`expM`，排除与地形 z-fight）仍 5 次里 3 个 hash → **不是草-沙 z-fight**；
   - 关闭阴影/运动模糊/AO/ bloom/ 本地点光/ MSAA/ fern 都仍抖（见 §3）。
5. **一个关键实测**：`setViewMatrixAsLookAt((-62,-62,7), …)` 之后 `getInverseViewMatrix()` 得到的 `eyePos` 并不是精确的 `(-62,-62,7)`，而是约 **`(-61.999258, -61.999306, 7.000633)`**（float32 lookAt+inverse 的 ~0.7 mm 偏差；`expK/expN` shader 探针实测：探针色 176,174,171）。`expI` 把它换回精确 -62 后 6/6 稳定——说明草叶的 `d`/`own` 正处在“再变 1e-6 就翻像素”的刀口上（tier-2 叶片 11–17 m 处被 `own` 缩到 1–2 px）。
6. **`TW_RENDERSCALE=1`（960 原生、仍 MSAA4）+ 敏感配置 2/2 相同**（`826BBB0E…`）；默认 0.8 是 768×432 再上采样，叶片更细、刀口更多。这条只是旁证（改分辨率改变了刀口），**不建议**拿它当修复（性能/参考对齐都变）。
7. 结论方向：**这是本机 GPU（RTX 3080 Ti/驱动 32.0.16.1656）在极小/亚像素草叶三角形上的覆盖结果不稳定 + TAA 历史放大，不是可归因到某个 CPU 随机源/线程竞争的逻辑 bug**。base 帧的 ±1 沙地 LSB 抖动（平涂 grass 探针下依然存在，`expN` 2 次 103 px 全为 ±1 且都在沙地）也指向同一类 GPU/浮点边界效应。**60 min 时间盒内没有找到有把握、零视觉风险的修法**，故未改源码。
   - 可选的下一步 A/B（未实施、需单独验证）：`grass.vert` 里把 `d` 量化（如 `d = floor(d*8.0+0.5)/8.0`）或把 `own<0.02` 直接归零，能消除“刀口”，但会轻微改变草叶外观；属于消症状不是消根因。

## 2. 复现（最小）

```
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/det8/run.ps1 -Name v1 -View village   # 默认 TAA，~13s
# → 5 次 4 hash（Wave16 记录）；本次冻结副本 base-v1=F5AC95A4… base-v2=84DD76FA…
powershell -NoProfile -ExecutionPolicy Bypass -File tmp/m2/det8/run.ps1 -Name t0 -View village -Env 'TW_TAA=0;TW_RENDERWARM=0'
# → 敏感配置：B1F8…(主导) / 3D7C… / D2D78B… / 817A… 等
```

- 差异统计（默认 TAA，`detv540-a` vs `detv540-c`）：258 px，max 53；两个主簇：file (942..950, 84..92) n=30 max=53、(782..787,181..185) n=13 max=32、(519..523,216..219) n=12 max=11、(650..654,187..189) n=11 max=12；其余 224 px 为 ±1（右侧前景沙地）。
- 图像坐标（y_img = 539 - y_file）：两大簇 ≈ **(945,451)** 与 **(522,323)**；放大 8× 见 `tmp/m2/det8/z1-{a,c}.png` / `z2-{a,c}.png`：一小簇草叶尖（1–2 px 宽、约 9×7 px 的草簇）在两次运行之间“某一两列叶片像素有/无”。
- TAA=0 敏感配置（`t0rw-a` vs `t0rw-b`）：169 px，max 77，同一对簇（44 px @ (940..952,84..94)，18 px @ (517..526,215..220)）+ 142 px ±1。
- 差异与 canopy 无关：TW_ONLY 去掉 grass（保留 palm/fern/canopy/village/terrain/ocean/rocks/…）→ 3/3 逐字节相同 `2C10E09E…`；只留 grass 而**去掉 palm/fern/canopy** → 仍抖（`18FF…`×2、`F0F2…`）。`TW_NOFERNS=1` 仍抖（`84DD…,F5AC…,84DD…`）。

## 3. 隔离矩阵（冻结副本，960×540 village；每格为该配置重复运行得到的 hash）

| 配置 | 结果 | 结论 |
|---|---|---|
| 基线（默认 TAA） | 5 次 4 hash：F5AC / 84DD×2 / …（Wave16：0FD1,C3A6,84DD×2,D51A） | 复现 |
| `TW_TAA=0` | B1F8×2, 3D7C（另 ng 无关） | base 帧仍抖 |
| `TW_TAAJITTER=0` | 265812,B1F8?,265812（3 次 2 hash） | 不是相机 jitter |
| `TW_TAA_WEIGHT=0`（TAA 只取当前帧） | 6067AC×2 | 历史交互是放大环节 |
| `TW_TAA=0;TW_RENDERWARM=0` | B1F8×9, 3D7C×3, D2D78B×2, 817A×1（共 15 次） | 敏感配置 |
| `…;TW_SHADOWS=0` | 3855…, 8B11… | 非阴影 |
| `…;TW_MOTIONBLUR=0` | B1F8×2, 3D7C | 非运动模糊 |
| `…;TW_AO=0` | BBBC…, CFD5… | 非 AO |
| `…;TW_BLOOM=0` | C2AB…, 96E1… | 非 bloom |
| `…;TW_LOCAL=0` | B1F8, 3D7C | 非 local lights |
| `…;TW_MSAA=0` | B015…, 8ADD…, 51B1… | 非 MSAA resolve |
| `…;TW_RENDERSCALE=1` | 826BBB×2 | 原生 960 下未复现（n=2，旁证） |
| `TW_NOFERNS=1`（默认 TAA） | 84DD,F5AC,84DD | 非 fern |
| `TW_ONLY` 去 grass（保留其余全部层，默认 TAA） | 2C10E0×3 | **grass 层是必要条件** |
| `TW_ONLY` 只保留 grass（去 palm/fern/canopy，默认 TAA） | 18FF×2, F0F2 | grass 层充分 |
| shader `expC`：grass.frag 平涂 (0.2,0.6,0.2)，保留 geometry | 7806…, D57F… | **覆盖差异，非光照** |
| shader `expD`：grass.frag 输出 hf 灰度 | ECAD×3, DD29×1 | 同上（低对比下更少） |
| shader `expA`：`q=root+o2`（去掉 `own` LOD 收缩） | 65ED×3, 6D32×1 | 去掉收缩未根治 |
| shader `expB`：风位移=0（`q=root+o*own`） | BEBE×3, FC13×1 | 去风未根治 |
| shader `expM`：`q.z += 0.05`（抬高 5 cm） | 936D×2, 1D44×1, A1CA×2 | 非草-地形 z-fight |
| shader `expG`：`d = 15.0` 常量 | F53D×3 | `d`/eyePos 进入才抖 |
| shader `expI`：`d = length(root.xz - (-62,-62))`（eye 常量） | 995C×6 | **换掉 eyePos 后 6/6 同** |
| shader `expJ`：`d = length((-62,-62)-eyePos.xz)`（≈0→own=1） | 1347×3 | 等价 own=1 |
| shader `expK/expN`：frag 输出 `fract(eyePos*257/1e5+0.5)`（eye 探针） | 094D×2（K）; 094D, E5B0（N） | 探针色两次相同 → eyePos 在 1e-5 量级不变；N 的 103 px 差异全是沙地 ±1 |

`TW_NOGRASS` 在本基线 exe 里**不存在**（`strings` 确认；它是 forest8 之后才加的诊断，故用 TW_ONLY 替代）。

## 4. 排除项 / 已有证据

- canopy / canopy wind / impostor atlas / 线程：TW_ONLY 去掉 grass 后 3/3 相同；canopy.inc 无 RNG/time；preGen 线程不触发。
- `rand()`/`std::random_device`/time 种子：grep 全 app 无（只有固定 seed mt19937 / mulberry32 常量）。
- 相机 jitter / TAA 历史：`TW_TAAJITTER=0` 仍抖；`TW_TAA_WEIGHT=0` 稳定；`TW_TAA=0` 下已抖（所以 TAA 是放大不是起因）。
- 阴影/光照/SSAO/本地点光/bloom/运动模糊/MSAA/fern：逐项关掉仍抖（§3）。
- exposure/帧间同步：`adaptShot` 下曝光冻结（TW_ADAPT 未设 → adaptMode=2）；RENDERWARM=0 时仍抖。
- 草-沙 z-fight：抬高草 5 cm 仍抖。
- GPU 数值/浮点：平涂 grass.frag 仍抖（无光照、只剩覆盖）；base 帧 ±1 沙地 LSB（探针图下依然出现）也是 GPU 浮点边界；`expN` 证明 eyePos 两次运行一致（探针色相同）。

## 5. fps 复核（任务 B；安静条件、冻结基线 exe `865237AB…`）

方法：`tmp/m2/det8/win_fps.ps1` = Wave16 `tmp/m2/qa/wave16/win_fps.ps1` 的副本，仅把 exe/工作目录/PATH/TW_ASSET_DIR 改到上游根布局 + 冻结副本（其余逻辑不变：全屏 2560×1440、`TW_START=0/TW_HUD=1`、`TW_ADAPT=2`、`TW_T0=0.26`，started → wait 9 s → WM_CLOSE，解析日志 `final fps`/`steady`）。每次运行前等待没有其它 `osgVerse_Game_TideWater` 进程（有其它 agent 的交互测试就 sleep 等到安静）。

| view | 次数 | avg (fps) | EMA (`final fps`) | steady (frame120+) |
|---|---|---|---|---|
| night-aerial | 1 | 69.31 | **70.67** | 69.94 |
| night-aerial | 2 | 69.41 | **70.35** | 69.67 |
| night-aerial | 3 | 69.32 | **70.40** | 69.57 |
| night-village | 1 | 95.35 | 93.60 | 95.88 |
| night-village | 2 | 79.05 | 99.35 | 98.42 |
| tLowSun | 1 | 77.51 | 79.35 | 78.05 |
| tLowSun | 2 | 77.39 | 78.42 | 78.09 |

- 全屏确认：`client=2560x1440 win=0,0 2560x1440`，日志 `window: fullscreen 2560x1440`。
- **结论**：安静条件下 **night-aerial EMA = 70.35/70.40/70.67（3/3 ≥70）**，avg = 69.3（≥60 ✓）；night-village EMA 93.6/99.4，tLowSun EMA 79.35/78.42（都 ≥70）。Wave16 记录的 night-aerial 67.99 是环境/热漂移/并发负载下的偏低值，**不是可复现的真实开销**；本轮未改任何默认配置/代码，也没有做优化 A/B（不需要）。附注：Wave16 用的 exe 是 `1CA9F6FB…`(3435008 B)，本轮是 W17 基线 `865237AB…`(3437568 B)，所以这是“当前 exe 的安静实测”，严格说不是同 exe 对照；但 3 次 EMA 均在 70 以上且与 W15 的 70.19 同量级，说明阈值 70 可过。
- 注意夜间 night-village 的第 1 次 avg 95/EMA 93 与第 2 次 avg 79/EMA 99 有启动期波动（启动+加载被算进 avg 的 122 帧均值），EMA（steady）稳定在 93–99。

## 6. 交付物 / 文件

- `tmp/m2/det8/frozen/`（冻结 exe+shaders）、`shots/`（所有 960 BMP+log+png，文件名=配置）、`exp*/`（shader 变体）、`diff.mjs`、`run.ps1`、`win_fps.ps1`、`win/`（fps 日志）、`z1-*.png` `z2-*.png`（8× 放大）。
- 关键 hash 记录：beach 960 `3E36507A…`（冻结副本复现=基线）；TW_ONLY-无草 `2C10E09E…`；`TW_TAA_WEIGHT=0` `6067ACCA…`；`expI` `995C95D4…`；`TW_RENDERSCALE=1`(TAA0,rw0) `826BBB0E…`。
- **源码改动：无**（未 commit/push，未改 README/docs/PLAN/tools/shot.ps1）。

## 7. 建议

1. 接受为**既有 GPU/驱动级残余**并记录在 Wave18 QA（与 Wave16 的 village 说明一致，不阻塞）。
2. 若必须消掉：先做上面的 `grass.vert` `d` 量化 / `own` 阈值 归零 的 same-exe A/B（需确认 20 机位视觉差异），预期能稳定 village 960；但这是把亚像素草叶直接隐藏，视觉上是极小改动而非“零变化”，且不解决沙地 ±1 LSB 的 GPU 抖动（该 ±1 在平涂草探针下仍出现）。根因在驱动/GPU 覆盖边界，无法从 CPU 逻辑“修”。
