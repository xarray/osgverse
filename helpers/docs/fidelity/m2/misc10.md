# Wave20 misc10（task-79）— 云量相机门控 + under 介质色调

**最终 exe：`5E6ECC7128E2F1B40B03940B48D2BFF9BC22788CF6D90249F527A7C14532E3C3`**（3,448,832 B @ 2026-12-28 02:26:09；快照 `tmp/m2/misc10/exe-misc10.bin`）。
中间 exe `DD4435050A3680D7D4447D044BDF9914E655E37C74BBF77C897EB74EEACA850C`（02:13:40）的船门控是 mode 2|3；最终 exe 收紧为 deck mode 2（boatHelm 回 0.40）。
W20 基线：`0DAEFE57D87CD2DD75E0BE518EBC226EC478E041FDF8F65B907AAC9E19D55EF3`（3,447,808 B @ 01:48:46，`tmp/final20/`）。

> 共享 exe 提醒：02:13:40/02:26:09 两次构建时工作树里已有其它 agent 的 WIP —— `shadow_map.inc`/`shaderlib.inc`（02:11:52 forest10）、`canopy.inc`（02:23:06 forest10）、运行期 `canopy*.frag`/`wood.frag`（forest10/coast10）。所以“after”绝对数是“我的改动 + 这些 WIP”；**归因用同 exe A/B**（§3），且 under 的变体扫描全程在基线 exe 0DAEFE57 上（§3.2）。

## 1. 最终数值（2560×1267，`tools/shot.ps1` + `compare.mjs`/`m.mjs`）

| view | W20 基线 | **after（最终 exe）** | Δ | 目标 | 结果 |
|---|---|---|---|---|---|
| **under**（ref-underwater） | 29.50 / 0.5186 | **25.14 / 0.5514** | **−4.36 / +0.0328** | ≤29.6 且 SSIM≥0.520 | ✅ 大幅超额 |
| **aerial** | 25.78 / 0.4460 | **25.66 / 0.4459** | −0.12 / −0.0001 | ≤25.7 | ✅ RMSE；SSIM 基本持平（−0.0001，同 exe 关/开 A/B 实测 0.4459/0.4460） |
| **boatFish** | 58.78 / 0.3738 | **58.52 / 0.3706** | −0.26 / −0.0032 | ≤57.6 且 ≥0.376 | ❌ RMSE 回 W18 58.52；SSIM −0.0032（见 §4） |
| tLowSun | 24.37 / 0.5706 | **23.26 / 0.5748** | −1.11 / +0.0042 | 不回退 | ✅ 反而改善（门控保持 0.40；改善来自森林/树冠等同伴 WIP，不是本任务；0.49 会让它 24.98/0.5642） |
| sunFlare | 41.48 / 0.8691 | **41.48 / 0.8691** | 0 | 不回退 | ✅ 逐位相同 |
| waterline | 43.37 / 0.6478 | **43.37 / 0.6478** | 0 | 0 回归 | ✅ 逐位相同（zc 门控） |
| beach | 17.03 / 0.8158 | 16.90 / 0.8191 | −0.13 / +0.0033 | 不回归 | ✅ 略好；本任务对 beach 是恒等（gate=0、介质不进），差异来自同伴 canopy/shadow/wood WIP |
| boatHelm | 28.34 / 0.5373 | **28.34 / 0.5373** | 0 | 不回归 | ✅ 逐位相同（门控只到 deck mode 2） |
| sunGlitter | 36.14 / 0.4830 | **36.14 / 0.4830** | 0 | 不回归 | ✅ |
| sunsetWest | 27.48 / 0.7434 | **27.46 / 0.7434** | −0.02 / 0 | 不回归 | ✅ |
| night-beach（TOD 21） | 31.79 / 0.6698 | **31.79 / 0.6698** | 0 | 不回归 | ✅ 夜间 0.49 回 0.49 逻辑未动 |

exe 归属：under/aerial/boatFish/boatHelm/tLowSun/sunFlare/waterline/beach/sunGlitter/sunsetWest/night-beach 已在最终 exe `5E6ECC71` 上复测（`f2-*`/`f3-*`）；`f-*`（DD443505）仅作对照，两者只差 boat helm 门控这一行，非船机位逐位一致。

## 2. 改动（3 个文件）

### 2.1 云量相机门控 — `applications/game_tidewater/tidewater_main.cpp` + `tunables.inc`
- `twApplyAtmosphere()` 的 `u_cloudCover` 段（原 Wave19 夜间门 `nk` 之后）：
  - `boatK = g_cloudBoatCam ? 1 : 0`：`g_cloudBoatCam` 在帧循环里紧跟 `twShadowSetBoatView()` 写入，**只等于 `twPlayer::g_s.mode == 2`**（deck；包含 benchFish 与玩家甲板视角）。
  - `aerialK = smoothstepf(45,70,g_atmoCameraY) * smoothstepf(0.25,0.40,dir.z())`：眼高 >~60 m **且** 真太阳高度角 >~15°（dir 是 LUT 用的真太阳，不是 moon key）。
  - `ccK = max(nk, gate)`；`u_cloudCover = g_v.cloudCover + (0.49 - g_v.cloudCover) * ccK`。
- 新 tunable `float cloudCoverGate = 1.0f`（`TW_CCGATE` 环境覆盖）：`0` = 关闭门控做同 exe A/B（day 0.40 / night 0.49，完全回到旧公式）。
- **为什么不能只看眼高**：`aerial` 与 `tLowSun` 共用同一个机位 (60,95,140)、眼高都是 95 m，只差时间（15.0 h vs 17.6 h，太阳高度 0.685 vs 0.137）。同 exe A/B：tLowSun 在 0.40 是 24.37/0.5706，在 0.49 是 24.98/0.5642（SSIM −0.0064）→ 纯眼高门控会回退 tLowSun；用太阳高度坡道区分。
- **为什么 boatHelm 回 0.40**：同 exe A/B：boatHelm 0.40 = 28.34/0.5373（=基线），0.49 = 28.36/0.5330（SSIM −0.0043）→ 门控只给 deck mode 2（boatFish 0.49 受益），helm/chase 保持 0.40。

### 2.2 under 介质色调 — `assets/shaders/tidewater/beauty.frag`
在 `cMed = c * T + (inSun + inAmb + uwShaftsV);` 与 `TW_UW_DEBUG` 诊断块**之后**、meniscus 之前插入（诊断输出保持原始项）：
```glsl
{
    float uwToneK = smoothstep(0.35, 1.6, zc);
    cMed = mix(cMed, 0.80 * 0.18 * pow(max(cMed, vec3(0.0)) / 0.18, vec3(0.80)), uwToneK);
}
```
- 诊断：port 的 under 顶带（Snell 窗/in-scatter）过亮、对比过高（顶带 luma 62 vs ref 41，std ratio 1.44），岩石下带过暗（r6 std ratio 0.64）；中灰 0.18 的 gamma 0.80 压高光/提暗部，0.80 增益把整体均值拉回参考（port mean 26.1→25.6，ref 22.8，std ratio 1.31→1.05）。
- 与 in-scatter 增益**同一个 zc 深度门**：waterline zc≈0.12 m → gate 0 → `mix(x,y,0)` 逐位不变（实测 43.37/0.6478 与基线逐位相同）；水上机位不进 `medium>0.0005` 分支，恒等；吸收/散射 uniform（waterAbsorption/waterScattering）未动。
- 文件 20,566 B，UTF-8 **无 BOM**（首字节 `23 76 65`），CRLF 保持；assets/build 两份一致，SHA256 `BBAFA2309709337670C2308775331143AC90D86D68DB9B4530E0F6AA39F9D58A`。

## 3. A/B 证据

### 3.1 云量门控（同 exe）
| view | `TW_CCGATE=0`（0.40） | 门控开（0.49） | 结论 |
|---|---|---|---|
| aerial | 25.78 / 0.4460 | **25.66 / 0.4459** | 开（DD443505 与 5E6ECC71 均实测） |
| boatFish | 58.78 / 0.3738 | **58.52 / 0.3706** | 开 |
| boatHelm | **28.34 / 0.5373** | 28.36 / 0.5330 | 关（只 deck 开） |
| tLowSun | 24.37 / 0.5706 | 24.98 / 0.5642 | 关（坡道=0） |
| sunFlare / waterline / beach | 同 after | 同 after | 门控在这些机位=0，恒等 |

（`f-*`/`f2-*`/`f3-*` = 门控开；`g0-aerial`/`g0-boatFish`/`g0-boatHelm` = TW_CCGATE=0。）

### 3.2 under 介质（同 exe + 同其余 shader，只换 beauty.frag）
- 基线 beauty（`tmp/m2/misc10/beauty.base`，19475 B）→ **29.50 / 0.5186**（=W20 基线，逐位复现）；after → **25.14 / 0.5514**。同状态 A/B，归因干净。
- 变体扫描（**基线 exe 0DAEFE57**，2560，`tmp/m2/misc10/variant.mjs`；无 `const` 版本，扫描时已能编译）：
  - 只减 in-scatter：`insun*0.70` 28.50/0.5180、`*0.50` 27.93/0.5167、`*0.30` 27.46/0.5139（RMSE 降、SSIM 降）
  - 透射：`T*0.90` 29.77/0.5184、`*0.85` 29.91/0.5183（无益）
  - 纯 gamma（0.18 中灰）：g0.90 28.66/0.5351、g0.85 28.37/0.5375
  - gamma+增益：g0.85×0.92 27.13/0.5424、×0.88 26.57/0.5439、×0.85 26.17/0.5446、×0.82 25.79/0.5449、×0.80 25.56/0.5448；g0.825×0.80 25.34/0.5486、×0.78 25.10/0.5488；g0.80×0.80 **25.14/0.5514**；g0.83×0.80 25.38/0.5480；g0.81×0.80 25.21/0.5504
  - 组合：g0.85×0.88+inSun0.85 26.19/0.5444、+tint(0.86,1,1.20) 26.60/0.5441、+T×1.05 26.46/0.5441；纯 tint (0.84,1,1.22) 29.58/0.5191
  - 选 **g0.80 × 0.80**（25.14/0.5514）。

## 4. boatFish（未达 ≤57.6/≥0.376，如实记录）
- 门控后 58.52/0.3706：RMSE 回到 W18 的 58.52（相对 W20 基线 −0.26），但 SSIM 从 0.3738 降到 0.3706（−0.0032）——0.49 的云让 RMSE 变好、云结构让 SSIM 略差，这是任务指定的“回 0.49”的已知代价。
- 分带诊断（`ab.mjs`，W20 基线）：**r7（底部 12.5%）RMSE 104**，占全帧平方误差 ~39%：参考底带是贯穿全宽的木质舷墙 + 白色船体（luma 117±67），port 只有右下角的木栏（luma 59±30，dRGB −96/−50/−23）——是船体/甲板几何或 deck 机位差异（`boat.inc`/`boat_controller.inc`，非 shader，超出本任务 scope）。r3（水面）−27.5B、r6 −4.3G 偏暗。
- 其余差距：岛上树冠过稀/露岩（forest10 scope，`canopy*`）、水色蓝度偏低（coast10 scope，`ocean.frag` 白天）。按分工未动；没有硬凑 boatFish。

## 5. 事故与修复（beauty.frag C1059）
- 02:12 我的 WIP 在块内写了 `const float uwToneK = smoothstep(0.35, 1.6, zc);` → GLSL 不允许非常量初始化 const → `glLinkProgram "post.vert+beauty.frag" FAILED (error C1059)`，02:13:40–02:19 期间所有机位 post 坏（forest10/coast10/lead 报，tLowSun RMSE 65 等）。
- 02:19:05 去掉 `const`（`float uwToneK = ...`；扫描变体本来就没有 const，所以数值可复现），assets+build 同步；`chk-under.log`/`chk-beach.log` 零 `FAILED`，under 25.14/0.5514、beach 16.90/0.8191。exe 本身（C++）一直是好的。
- 教训：局部 `const` 不能由 `smoothstep(varying)` 初始化；改完 shader 必须看日志的 `glLinkProgram ... FAILED`。

## 6. 证据文件（`tmp/m2/misc10/`）
- **三行裁图（上 REF / 中 W20 基线 / 下 after）**：`ab-under.png`、`ab-aerial.png`、`ab-boatFish.png`、`ab-tLowSun.png`
- after：`f2-under/aerial/boatFish/boatHelm/tLowSun.png`、`f3-sunFlare/waterline/beach/sunGlitter/sunsetWest/night-beach.png`
- W20 基线同机位：`base-under/aerial/boatFish/tLowSun.png`；TW_CC=0.49 基线 A/B：`cc49-*`；门控关：`g0-aerial/boatFish/boatHelm`
- 介质扫描：`v-*.png`（每个变体）、`beauty.base`（19475）、`beauty.after`（20566）、`apply_final.mjs`
- 脚本：`m.mjs`（RMSE/SSIM/luma）、`ab.mjs`（分带 SSIM/RMSE/std）、`variant.mjs`、`run_shots.ps1`、`apply_final.mjs`
- 证据 exe：`exe-misc10.bin`（=5E6ECC71）；`sb/` 是未完成的私有沙箱（exe 启动被拒，改用同 exe A/B，已弃用）

## 7. 状态 / scope
- 改：`assets/shaders/tidewater/beauty.frag`、`applications/game_tidewater/tidewater_main.cpp`（atmo/cloud 段 + 帧循环 1 行 + 声明）、`applications/game_tidewater/tunables.inc`（`cloudCoverGate`/`TW_CCGATE`）。
- 未动 ocean 白天 / village/terrain / shadow/canopy、README/docs/PLAN/tools/shot.ps1；未 commit/push。
- 最终 exe `5E6ECC71`（02:26:09，含 coast10/forest10/village10；lead 确认的当前共享 exe）；build/shaders/tidewater/beauty.frag 与 assets 同步（BBAFA230）。
- 02:31 只改了 `g_cloudBoatCam` 上一行注释（deck-only 措辞），**行为不变**，未重新 build（保持 lead 确认的 exe `5E6ECC71`）；下次任何人 rebuild 会得到注释同步、行为相同的新 sha。
- 无 WIP：beauty.frag 合法 GLSL（`float uwToneK = smoothstep(...)`，非 const）、无 BOM、assets==build；报告+三行裁图齐备。
