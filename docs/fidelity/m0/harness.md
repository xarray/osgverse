# M0 对拍套件与参考基线 — 执行报告（task-6 / B8）

- 执行：`m0-harness`（agent），2026-12-14 18:47–19:10（+08:00）
- 范围：只写 `tools/ref_capture/*`、`refshots/*`、`tmp/m0/*`、`tmp/refstills/*`；**未改 demo 源码、未 git commit**。
- 结论：**B8 完成**。参考 23 机位 + oldClouds 3 机位已抓（安静环境重抓为最终基线）；`refshots/` 26 张 JPEG
  （19.83 MiB）；`compare.mjs` 对 `beach`/`pier` 输出完整数值与并排图；移植端 `TW_DBGVIEW`（最终 exe 19:01:00,
  SHA256 `7caa43bd…`）验证通过（beach/pier/sunFlare）；`TW_EYE` fallback 也验证并保留对照。
- 两个值得知道的事实：① 参考默认云路径存在**很小的环境/时序敏感项**（GPU 繁忙时抓的 23 张与安静重抓整帧均匀差
  ~+0.42/255：RMSE 0.66、SSIM 0.9982；oldClouds 不受影响）；基线=`安静重抓`，与 17:51 旧抓取逐像素一致。
  ② `TW_DBGVIEW` 不覆盖 `boatFish/boatHelm`（Bench 船载机位，不在 28 DebugViews 内），port 船载对拍仍缺机制。

---

## 1. 交付物

| 路径 | 内容 |
|---|---|
| `tools/ref_capture/ref_server.mjs` | 静态服务 :5191 + 收集器 :5190；参考路径/输出/端口可配；端口占用报错；favicon 204；`/health`。 |
| `tools/ref_capture/capture_ref.mjs` | 驱动 headless Chrome：自动起停 server、抓取、单视图重试、进程树清理。`--tag/--views/--timeout/--old-clouds/--png/--no-server/--fresh-profile/...`。 |
| `tools/ref_capture/bgra2png.cjs` | `.bgra`→PNG（纯 Node）；`--all --tag <t>` 批量。 |
| `tools/ref_capture/compare.mjs` | `.bgra` vs BMP（8/24/32-bit）指标 + 分区 + SSIM + 直方图 + 并排 PNG + JSON/gate；`--port` 也接受 `.bgra`。 |
| `tools/ref_capture/make_refshots.mjs` | `tmp/refstills/*.bgra` → `refshots/*.jpg`（ffmpeg；`--tag/--width/--q/--views`）。 |
| `tools/ref_capture/viewmap.mjs` | TW_EYE fallback 映射（读 `reference/src/core/DebugViews.js`，28 机位；`--shot` 输出 `-Eye/-Tod`）。 |
| `tools/ref_capture/README.md` | 用法、指标定义、机位表、默认云 vs oldClouds、故障排查、许可、参考噪声地板说明。 |
| `refshots/` | 23 张 `ref-*.jpg`（2560×1267, `-q:v 2`）+ 3 张 `refold-*.jpg`（1280×634, `-q:v 3`）+ `README.md`。 |
| `tmp/refstills/`（不入库） | 26 个 `.bgra`（23 ref + 3 refold，各 12,974,088 B）+ 26 个 `.png`；约 322 MiB（bgra）。 |
| `tmp/m0/`（不入库） | 本报告、抓取/拍照日志、`port-*.bmp_0.bmp/.png/.log`、`cmp-*.png`、`compare-*.txt/.json`、`ref-manifest.txt`、`ref-manifest-modeB.txt`、`determinism.txt`、`ref-mode-diff.txt`、`probe/`、fallback 对照。 |

验证过的小项：`compare.mjs` 解析 8-bit 调色板 / 24-bit / 32-bit BMP（ffmpeg 生成测试；24/32-bit 结果一致）、
`.bgra` 作为 port 输入、`--resize` 面积重采样、`--json`/`--json-out`、`--fail-rmse` 退出码 3；`--out` 的 ffmpeg
路径与纯 JS fallback（0.7 s，8.6 MiB）都可用；2560×1267 一次比较约 0.21 s。`--png` 与 favicon 204 也已验证
（`tmp/m0/favtest/`；无 404/页面错误）。错误路径实测：`--views beach,bogusView` → 批量只缺该机位、单视图重试
1 次后 `exit=2`、beach 保留（`tmp/m0/skip-test.log`）；5191 被占 → 清晰报错 `exit=1`、不启动 Chrome
（`tmp/m0/conflict-test.log`）。

---

## 2. 参考基线抓取

### 2.1 标准集（23 机位 → `tag=ref`）

```powershell
node tools/ref_capture/capture_ref.mjs --tag ref --timeout 900
```

最终基线 = **19:07–19:08 安静环境重抓**：**23/23，28.0 s**，全部 `2560x1267`、`12,974,088 B`。机位：

- bench 8 + boatHelm：`beach, pier, sunGlitter, village, underwater, aerial, palms, boatFish, boatHelm`
- 额外 DebugViews：`sunset, sunsetWest, waterline, swashFilm, swashAbove, shallowSeabed, pierShallows, surf, surfSide, swash, deepBlue, sunFlare, tLowSun, tCove`
- 未纳入标准集的 7 个 DebugViews：`pierShallowsE, swashFilmE, tHeadW, tValley, tSummit, tStacks, tMorning`（需要时 `--views` 补抓）
- `boatFish/boatHelm` 是 Bench 的船载机位，不在 `window.__views` 的 28 个 DebugViews 内。

清单/哈希：`tmp/m0/ref-manifest.txt`（26 行：文件 | 字节 | 尺寸 | SHA256）。

**参考侧重复性 / 噪声地板**（`tmp/m0/determinism.txt`、`tmp/m0/ref-mode-diff.txt`）：

- 安静环境：`tmp/refstills/ref-beach.bgra`、两次单独重抓 `probe1`/`probe2`、以及 `favtest` 的 beach **SHA256
  完全相同**（`7b6f6ae8…2cff4`），互比 `RMSE=0.00, SSIM=1.0000`；`favtest` 与 `refstills/ref-beach.bgra` 逐像素一致。
- 但 18:51–18:55（其它 agent 同时大量跑 port 渲染/构建、GPU 繁忙）抓的 23 张是另一个**极小变体**：与安静基线比
  beach `delta=(+0.42,+0.43,+0.44)`、`RMSE=0.66`、`SSIM=0.9982`、`histL1=0.0171`；分区 delta 都在 +0.3~+0.5，
  luma 分位变化 ≤1 —— 是**整帧均匀 ~+0.42/255 的亮度偏移**，不是构图/内容差异。23 张 `ref-*` 全部如此；
  **oldClouds 3 张不受影响**（`refold-beach.bgra` 在繁忙时 18:53 与安静时 19:08 的 SHA256 相同：`19239a1d…`）。
  推测与默认 `SkyProClouds` 的时域/曝光耦合对帧时序敏感有关（未深究）；结论：参考存在 **~0.7 RMSE 的噪声地板**，
  远小于 port 与参考的 27–35 RMSE。
- 基线采用**安静重抓**（= 17:51 旧抓取的模式：旧 `ref-beach.bgra` SHA256 正是 `7b6f6ae8…`，与本次安静重抓相同；
  旧 16 张其余机位未逐字节核对，但同一旧会话一致性可推定）。繁忙变体快照保留在 `tmp/m0/ref-manifest-modeB.txt` 与
  `tmp/m0/det/ref-beach.bgra`（+`ref-mode-diff.txt`），**不作为基线**。因此 `refstills` 现有 23 张（安静）与 17:51
  旧图一致；`refshots/` JPEG 已按安静基线重新生成。

参考页面加载时只有 `/favicon.ico` 的 404，已在 `ref_server.mjs` 回 204 静默（`favtest.log` 无 404/页面错误）。

### 2.2 oldClouds 基线（`tag=refold`）

```powershell
node tools/ref_capture/capture_ref.mjs --tag refold --old-clouds --views beach,pier,sunGlitter
```

结果：**3/3，15.5 s**（安静重抓；与 18:53 抓的 hash 相同）。参考 `src/App.js:119-120`：默认 `SkyProClouds`；
`?oldClouds` 用旧 `Clouds.js`。两者差异（同机位，old − default，`.bgra` 直比，quiet 基线）：

| view | full delta RGB | RMSE | SSIM | histL1 |
|---|---|---|---|---|
| beach | (+0.49, −1.08, −1.21) | 15.57 | 0.9177 | 0.0760 |
| pier | (+0.07, −0.99, −0.69) | 13.99 | 0.9116 | 0.0712 |
| sunGlitter | (−3.44, −2.39, −0.21) | 12.46 | 0.9070 | 0.0497 |

结论：**验收用默认 `ref`**；`refold` 只作旧云基线（差异 RMSE 12–16 ≫ 噪声地板 0.7）。`refshots/refold-*.jpg` 是
1280×634 低清留存（控制入库体积），原始 2560×1267 在 `tmp/refstills/refold-*.bgra`（不入库；命令可重抓）。

---

## 3. 移植端机位与对比结果

### 3.1 `TW_DBGVIEW`（baseline M0 交付）已就绪

`tools/shot.ps1 -View <name>` → `TW_DBGVIEW=<name>`（baseline 实现，28 个 DebugViews + 3 个 lookSun 视图）。
最终 exe：**`build/verse/bin/osgVerse_Tidewater.exe` mtime `2026-12-14 19:01:00`、2,748,416 B、SHA256
`7caa43bdfb298250cf1c1e592bb0c7e9601d995f42a0c17e9126a945f8d38511`**（baseline 确认这是最终构建，
19:01 相对 18:57 仅修了日志宏、画面逐像素不变；之后不再改图像相关代码）。日志证据：

```
[Tidewater] TW_DBGVIEW beach eye = -15 -58 3 target = -15 81.5522 -8.18806 yaw = 3.14159 pitch = -0.08 timeOfDay = 16.2
[Tidewater] TW_DBGVIEW pier  eye = -75 -10 4 target = -138.241 114.118 -9.97668 yaw = 3.61283 pitch = -0.1 timeOfDay = 15.5
[Tidewater] TW_DBGVIEW sunFlare eye = -15 -58 3 target = -65.7614 -17.4733 127.02 yaw = -2.24455 pitch = 1.08833 timeOfDay = 11 (lookSun)
[Tidewater] shot: fixed dt = 0.0166667 s, T0 = 0.26 s, capture frame = 120, warmup frames = 120, sequence = 1 x every 60
```

- `beach` 与参考 `DebugViews.beach` 完全一致（`-15,-58,3`、yaw π、pitch −0.08、16.2 h）；`pier` 与 `viewmap.mjs`
  映射值一致到 0.01 m；`sunFlare` 走 lookSun 分支（11 h，朝太阳方向 + (0.18, −0.08) 偏移），已出图。
- baseline 确认：28/28 名字可用（逐个 `-View` 跑过）；lookSun 三视图 `sunFlare/swashFilm/swashFilmE` 已实现；
  优先级 `TW_DBGVIEW` > hero/`TW_SHOT`/`TW_CAM`，`TW_EYE`/`TW_VIEW` 后应用可覆盖，`TW_TOD` 覆盖 `view.time`；
  未知名字 warn 并回退 hero；默认 `T0=0.26`（`TW_T0` 覆盖）、固定 `dt=1/60`（`TW_SEQ_DT` 覆盖）、frame 120、
  warmup 120。baseline 独立验证：beach 960×540 在 18:57 与 19:01 两版 exe 上 hash 均 `6FA357B8…5630`
  （画面逐像素不变）；port 侧两次 `--shot`/`TW_SEQ` 逐帧一致 —— port 确定性证据见 `tmp/m0/baseline.md`（19:10 落盘）：
  beach 960×540 三次运行（含 18:57 与 19:01 两版 exe）SHA256 均 `6FA357B8…F15630`；`TW_SEQ` 两次运行逐帧一致。
- 日志显示其它 M0 资产包已生效：`audio: 3/3 layers started (surf, wind, gulls)`、`scanned props loaded: 14 meshes`、
  `props: 5 drawables, 92514 vertices, 60835 triangles`、`whale model: 3469416 B`；仍有
  `title overlay missing: .../assets/overlays/title_2400x1350.raw`（M2 的 keyart/title，非对拍阻塞，见风险）。

标准命令（README 同款）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/port-beach.bmp_0.bmp --out tmp/m0/cmp-beach.png
```

### 3.2 最终结果（TW_DBGVIEW，exe 19:01:00，对比安静基线）

`port-beach/pier/sunFlare` 于 19:02–19:03 用最终 exe 拍摄；`compare-*.txt/.json`、`cmp-*.png` 已按安静基线重算：

| view | 全帧 delta RGB (port−ref) | RMSE | MAE | SSIM | histL1 | 产物 |
|---|---|---|---|---|---|---|
| **beach** | (−4.60, −6.13, −6.15) | **27.63** | 19.82 | **0.5997** | 0.1956 | `compare-beach.txt/.json`、`cmp-beach.png`（左 ref 右 port） |
| **pier** | (+9.48, −12.19, −9.12) | **35.11** | 27.24 | **0.4471** | 0.2241 | `compare-pier.txt/.json`、`cmp-pier.png` |
| sunFlare（额外验证 lookSun） | (+26.87, +10.61, −4.09) | 51.82 | 39.51 | 0.7401 | 0.4568 | `compare-sunFlare.txt/.json`、`cmp-sunFlare.png` |

> 交叉核对：baseline 独立拍的 `port-beach/pier`（`tmp/m0/view-*-2560.bmp_0.bmp`，对比当时的繁忙变体基线）得
> beach 27.54/0.5997、pier 35.06/0.4472，与我在 18:57:53/19:01:00 上对同一基线（负荷变体）的结果一致；
> 上面表格是相对安静基线，差 0.1 左右属于参考 0.66 噪声地板，**两组数值都正确**，只是基线变体不同。
> 18:57:53 与 19:01:00 两版 exe 上我各拍一轮，指标一致（beach/pier/sunFlare 的 RMSE/SSIM 打印值相同）。

分区（固定分带，非语义分割；完整表见 `tmp/m0/compare-*.txt`，以下为相对安静基线）：

| view | 区域 | delta RGB | RMSE | SSIM | 读法 |
|---|---|---|---|---|---|
| beach | sky | (−22.10, −22.33, −20.49) | 29.61 | 0.8370 | 天空整体偏暗 + 云/渐变差异（M1 S3–S5） |
| beach | horizon | (+17.17, +9.30, +0.71) | 38.81 | 0.4802 | 浪/水线/白沫相位与形态差异最大（M1 O1/O2） |
| beach | fg | (−0.91, +0.28, +3.83) | 13.36 | 0.4381 | 沙面均值接近；纹理/浪花边缘拉低 SSIM |
| beach | center | (+11.76, +4.12, −6.58) | 27.14 | 0.5395 | 水线/近岸水色 |
| pier | sky | (−14.03, −15.49, −15.39) | 35.60 | 0.7436 | 天空偏暗、云不同 |
| pier | horizon | (+23.33, +4.72, +3.97) | 37.71 | 0.2763 | 海面/浅滩水色与海床可见度差异 |
| pier | fg | (+24.21, −19.62, −11.16) | 32.83 | 0.2588 | 近处浅水偏灰绿、缺参考的通透海床/礁石对比 |
| pier | center | (+28.14, +2.35, +0.77) | 33.39 | 0.3249 | 同上 |

目视（`cmp-*.png`）：**机位/构图对齐**——beach 的栈桥、岬角、水线位置，pier 的岛/栈桥/船位置均与参考同构图；
主要差异是（a）beach 近岸白沫/破浪过强、岸线冲流形态不同；（b）pier 浅水偏灰、海床/礁石与焦散几乎不可见、
水色缺参考的青绿通透；（c）两机位天空均比参考暗约 15–22（R/G/B 同步），云形/云量不同；（d）sunFlare 的太阳
bloom 光晕过大、太阳盘/云遮挡/镜头水珠与参考差异大（因此 sunFlare RMSE 高，仅用于确认 lookSun 指向正确，
不作验收阈值）。这些都是 M1 的已知方向（S1 bloom、S3/S4 云、O1/O2 水/浪、T1 沙面），M0 不修。

### 3.3 `TW_EYE` fallback 对照（baseline 未就绪时跑的一版，保留作证据）

exe 18:54:29（baseline 早期构建，已含其它 M0 资产包）时用 `viewmap.mjs` 的 `-Eye/-Tod` 拍；下列为**安静基线**重算值：

| view | 全帧 delta RGB | RMSE | SSIM | histL1 | 产物 |
|---|---|---|---|---|---|
| beach（fallback） | (−2.83, −4.22, −4.29) | 27.96 | 0.5970 | 0.1957 | `port-beach-eye.*`、`compare-beach-eye.txt`、`cmp-beach-eye.png`、`beach-eye.json` |
| pier（fallback） | (+16.89, −5.21, −2.32) | 37.08 | 0.4486 | 0.1308 | `port-pier-eye.*`、`compare-pier-eye.txt`、`cmp-pier-eye.png`、`pier-eye.json` |

fallback 与 TW_DBGVIEW 的相机数值一致（beach 完全相同；pier target 差 <0.01 m）；两次数值差主要来自 exe 构建变化
（18:54:29 → 18:57:53/19:01:00 之间 baseline 的 B7 修复：云增益 1/1、默认海况 Breezy、云反射、waveAmp 等），
不是机位差异。`viewmap.mjs` fallback 限制：`lookSun` 视图只能近似；`boatFish/boatHelm` 不在 DebugViews，无法映射。

### 3.4 未覆盖 / 已知缺口

- **`boatFish` / `boatHelm` 的 port 侧**：`TW_DBGVIEW` 只映射 28 个 DebugViews，船载机位不在其中（`-View boatFish`
  会走 unknown view 并保留 authored camera）；参考基线与 `refshots/ref-boatFish.jpg|ref-boatHelm.jpg` 已有，port 端
  需 `TW_BOATCAM`/`TW_BOATCAM_MODE` 或后续 M1/M2 的船载相机对齐后再对拍。**本次未验证 port 船载机位。**
- `lookSun`：`sunFlare` 已验证指向（11 h；目标点朝太阳），`swashFilm`/`swashFilmE` 未逐一拍 port；`sunFlare`
  的 RMSE 主要受 bloom/太阳盘/水珠影响，不能当 lookSun 精度指标。
- 其余 20 个机位的 port 端未逐一拍照（本次验收只要求 beach/pier）；命令已统一，可直接批量跑。

---

## 4. `refshots/` JPEG 基线

- 23 张 `ref-<view>.jpg`：**2560×1267**、ffmpeg `-q:v 2`（≈ JPEG q90–95），**19.33 MiB**；**保持 2560 宽**
  （与对拍同尺寸，无需降采样）。原计划 10–15 MB，2560 q90 实际约 19.3 MiB，仍在 ~20 MB 预算内。
- 3 张 `refold-<view>.jpg`：1280×634、`-q:v 3`，0.50 MiB（纯对照，控制体积）。
- 合计 **26 张、19.83 MiB**；`refshots/README.md` 有来源/日期/分辨率/许可/机位表/默认云 vs oldClouds/再生命令。
  已于 19:08 按安静基线重新生成（与 18:53 版仅差参考噪声级 0.66）。
- 许可：Tidewater MIT（© 2026 DRG Software Solutions LLC）；截图来自参考页面，仅作回归基线，不是项目自有资产；
  第三方资产许可见 `reference/CREDITS.md`（CC0 / Rocketbox MIT / OFL 等）。
- 指标**不使用 JPEG**（有损），`compare.mjs` 只读 `.bgra`；`refshots` 供人眼/审阅/并排 PNG 参考。

---

## 5. 复现命令清单

```powershell
# 参考基线（23 机位 + oldClouds 3 机位）；安静环境重抓 = 当前基线
node tools/ref_capture/capture_ref.mjs --tag ref --timeout 900 --png
node tools/ref_capture/capture_ref.mjs --tag refold --old-clouds --views beach,pier,sunGlitter

# 参考重复性复核（两次抓同一机位后比对；安静环境应逐像素一致）
node tools/ref_capture/capture_ref.mjs --views beach --tag probe --out tmp/m0/probe
node tools/ref_capture/compare.mjs --ref tmp/refstills/ref-beach.bgra --port tmp/m0/probe/probe-beach.bgra --quiet

# 移植端 TW_DBGVIEW 拍照 + 对拍 + 并排图 + JSON
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-pier  -Res 2560x1267 -View pier
node tools/ref_capture/compare.mjs --view beach --out tmp/m0/cmp-beach.png
node tools/ref_capture/compare.mjs --view pier  --out tmp/m0/cmp-pier.png
node tools/ref_capture/compare.mjs --view beach --json-out tmp/m0/compare-beach.json --quiet

# TW_EYE fallback（旧构建/排查）
node tools/ref_capture/viewmap.mjs --shot beach pier
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -Eye "-15,-58,3,-15,81.55,-8.19" -Tod 16.2

# refshots 重建
node tools/ref_capture/make_refshots.mjs
node tools/ref_capture/make_refshots.mjs --tag refold --width 1280 --q 3

# 回归闸门示例（当前安静基线：beach RMSE 27.63 / SSIM 0.5997）
node tools/ref_capture/compare.mjs --view beach --fail-rmse 30 --fail-ssim 0.58 --quiet
```

---

## 6. 风险 / 限制 / 注意事项

1. **移植端仍在 M0 并行构建**：本报告最终数值绑定 exe `19:01:00`（SHA256 `7caa43bd…`；baseline 确认为最终构建）。
   若之后其它资产包（fish/props/whale/audio）或任何人再改 demo 并重建，请用上面命令重拍 beach/pier 并更新数值；
   回归基线以“同 exe + 同资产”成对记录为准。跨构建比较时注意参考侧 0.66 噪声只会影响小数点后一位。
2. **参考抓取噪声地板 ~0.7 RMSE**：安静环境重复抓取逐像素一致（SHA256 相同）；GPU 繁忙时默认云路径曾给出整帧
   均匀 ~+0.42/255 的变体（beach RMSE 0.66 / SSIM 0.9982；23 张全有、oldClouds 没有）。基线=`安静重抓`（与 17:51
   旧抓取一致）；繁忙变体快照在 `ref-manifest-modeB.txt`/`det/`，不要与基线混用；若重抓时机器忙，可能得到该变体，
   建议安静环境重抓或同会话内比较。对 port 差异（27–35 RMSE）无实质影响。
3. **非 bit-exact**：WebGPU→OpenGL、参考 `dt=0/G.time=1000` vs port 固定 `T0=0.26/dt=1/60/frame 120`；数值只适合作
   同机位前后回归与差距排序，不是像素级合同。换 GPU/驱动/Chrome 版本参考基线可能有小漂移；换机器建议重抓参考。
4. **`refshots` 只覆盖 23 标准机位 + 3 oldClouds**；7 个未纳入 DebugViews 与 `boatFish/boatHelm` 的 port 对比不在本次
   验收内（boat 两个的 port 机位仍是缺口，见 3.4）。
5. **指标解释**：SSIM 是 8×8 不重叠块简化版；区域是固定分带（`sky` 顶部 38% 等），不是语义分割；`sunFlare`/`waterline`
   等视角的“sky/horizon/fg”只能按上/中/下读。`center` 在 pier 主要落在水面，对水色差异很敏感。建议 M1 先看
   `sky/horizon/fg` 的 delta/RMSE 趋势，再决定是否引入语义区域或直方图/云覆盖专项断言。
6. **端口/进程**：`capture_ref` 会拒绝在 5191/5190/9223 被占用时启动并给出排查命令；本次开始前清掉了一个遗留的
   旧 `tmp/refharness.mjs`（PID 34436，占 5190/5191）。现在已确认：无 `chrome-ref*` 残留、5190/5191/9223 无监听；
   `tmp/chrome-ref-headless` profile 保留作 shader 缓存（`--fresh-profile` 可清）。
7. **入库体积**：`refshots/` 19.83 MiB（26 张）接近 20 MiB 预算；若再加机位建议 `--width 1920/1600` 或 `--q 3`，
   或只把 oldClouds 作为可重抓基线不入库。`tmp/refstills` 约 322 MiB `.bgra` + PNG，均不在 git 中。
8. **`title overlay missing`**：port 日志每次都有 `assets/overlays/title_2400x1350.raw` 缺失（M2 的 loader/keyart 资产，
   非 B8/对拍阻塞；本次未处理，也不在 write scope 内）。
9. **Chrome/WebGPU 依赖**：headless 需 `--enable-unsafe-webgpu`；参考页面首次/清缓存后 shader 编译 1–2 分钟，默认
   `--timeout 600`；`navigator.gpu` 在 `about:blank` 为 false、加载页面后为 true（脚本不据此误报）。
10. **对拍命令的默认路径**：`compare --view X` 默认 ref=`tmp/refstills/ref-X.bgra`、port=`tmp/m0/port-X.bmp_0.bmp`；
    显式 `--ref/--port` 更稳妥（尤其换了 `--tag`/`--out` 时）。`--port` 也接受 `.bgra`（旧云/确定性对比）。
11. **未改 demo 源码**；`tools/shot.ps1` 现版本已带 `-View`（baseline/lead 维护），我只读取使用。`tools/assets/*`、
    音频/道具/鲸鱼/鱼包由其它 agent 负责，本报告只引用其日志证据。
12. **`refshots` 的 q90 说明**：ffmpeg mjpeg `-q:v 2` 约对应 JPEG q90–95（不是严格的 IJG q90 标定）；视觉清晰度足够，
    体积 2560 宽下 19.3 MiB。若需要严格 q90 可改 `-q:v 3`（体积更小）。

---

## 7. 本次实际执行时间线（概要）

- 18:47–18:50 读计划/参考源码/旧工具；清掉遗留 `tmp/refharness.mjs`（占 5190/5191）。
- 18:50–18:52 写 `tools/ref_capture/*`；单机位 smoke（beach 13.6 s）；确认重复抓取确定（reftest/reftest2 逐像素一致）。
- 18:52 全量 23 机位（25.6 s）+ oldClouds 3 机位（18.5 s）——**此时 GPU 繁忙，得到的是负荷变体 B**；PNG 转换。
- 18:53–18:57 生成 `refshots/`（23+3 张）；`viewmap.mjs`；BMP 8/24/32 测试；JSON/gate/fallback 测试；README/refshots README。
- 18:54–18:55 旧 exe（18:54:29）TW_EYE fallback 拍 beach/pier。
- 18:57:53 / 19:01:00 exe（baseline TW_DBGVIEW + 固定 dt/T0 + 日志修正）；18:58–18:59、19:02–19:03 两轮 `-View` 拍
  pier/beach/sunFlare；对比显示两版 exe 指标一致。
- 19:06 发现参考负荷变体：`favtest`/`probe1`/`probe2` 与 17:51 旧图逐像素一致（`7b6f6ae8…`），与 18:52 基线（`20cd3929…`）
  差 RMSE 0.66；oldClouds hash 不变。
- 19:07–19:08 安静环境重抓 23 + 3 机位（28.0 s / 15.5 s），成为最终基线；重生成 PNG 与 `refshots`（19.83 MiB）；
  重算 compare（beach 27.63、pier 35.11、sunFlare 51.82）；写 `determinism.txt`/`ref-mode-diff.txt`；更新 manifest。
- 19:09–19:10 更新 README/refshots README/本报告；核对 exe SHA256 `7caa43bd…`、无残留进程/端口。

---

## 8. 给后续（M1）的建议

1. 把 `compare.mjs` 的 `--json-out` 结果按机位入库/存 `tmp/m1/`，每次改动用同一 exe 重拍基线机位，用
   `--fail-rmse/--fail-ssim` 做软闸门（当前安静基线：beach 27.63/0.5997、pier 35.11/0.4471；考虑 ~0.7 参考噪声地板，
   闸门阈值留 ≥1 RMSE 余量；不要一开始设过紧）。
2. 优先攻 `beach.horizon`（RMSE 38.81/SSIM 0.4802）与 `pier.horizon/fg`（水色/海床/浪），这两处是当前最大差距；
   `sky` 的 −14~−22 偏暗与云形差异可先做曝光/云增益 A/B。
3. 增加 port 侧 `boatFish/boatHelm` 对拍机制（参考底图已就绪）；给 `swashFilm` 等 lookSun 视图做 port 验证。
4. 若要更细的验收断言（云覆盖率、水线位置、阴影 p5/p25、雾/色温），可在 `compare.mjs` 的 `REGIONS` 上下再加
   专项指标（当前已有亮度 p5/p25/p50/p75/p95 与 histL1 可作为起点）。
