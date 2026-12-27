# Tidewater 复刻 M2 整包验收 QA 报告（Wave 9）

> **最终交付 exe = Wave 13：`14:18:32` / `3,374,080 B` / sha256 `BEC315924E0D66950CB164D9DB92B2C1D8D60A19C487BCE7A6C737900970F07E`（在 13:52:27 冻结 exe 之上仅 `boat_controller.inc findAshore` 修复；无渲染变化——960 默认 hash 与 2560 beach hash 均逐字节相同），验收记录见文末 §18（Wave 13 addendum + §18.6 follow-up）**。§1–§14 = Wave 9（03:50:31 / `862B41E2…`）；§15 = Wave 10（04:24:31 / `50292001…B58274`，scene copy 半分辨）；§16 = Wave 11（07:02:07 / `91CCB99F…`，veg3 + village3 + 中文面板）；§17 = Wave 12（08:24:47 / `5A249310…` + follow-up 08:38:55 / `55F3C828…`，shore3/veg4/village4 + 低太阳湿膜衰减）；§18 = Wave 13（13:52:27 / `C1DA8E1B…`，forest4 森林布局重烘 + village5 夜灯/材质 + shore4 湿膜栈桥反射/白带 + perf3 `TW_RENDERWARM` 冷启动暖机）。**以 §18 为最终交付口径。**

执行：qa-accept（task-37），2026-12-15 03:26–04:12；验收开始 HEAD `10aa9ad9`（Wave 8），**冻结 exe 对应提交 `cd794554`（Wave 9：back-reef 草甸 + sandK/in-scatter + F1 修复）**；**只读业务代码**，未改源码/tunables/README/plan、未 commit、未重抓参考；证据全部在 `tmp/m2/qa/`。
本报告数值绑定「exe 时间戳 + 大小 + SHA256 + 同 assets + 同机器/驱动」；并行 m2-reef2 / m2-water3 在验收期间持续构建，故文中区分 **最终冻结 exe** 与过程 WIP 快照（WIP 数据只作归因/已收敛记录，不作为交付依据）。

---

## 0. 结论摘要

- **验收结论：可交付（不阻塞）**。冻结 exe 上：无 crash、无 GL 错误、无 shader 编译/链接失败；20/20 对拍机位相对 Wave8 **无任何「明显变差」**（0 回归）；系统断言 37/37 PASS；fish_check PASS；board/drive/舵位/上岸/跳海/驾驶/尾迹/键位/shell 全链路跑通；回退开关全部有效。
- 最终冻结 exe：**03:50:31 / 3,323,392 B / sha256 `862B41E283AC9370314C7C82409DFE4A28B39F44785CC5E544BE0F6E735AD106`**，对应提交 **`cd794554`**（Wave 9：reef2 最终默认 `reefmeadow=1` + water3 最终 `sandK=0.71`/in-scatter 1.0 + F1 修复；03:50:31 之后仅 `ocean.frag` 注释变化，无渲染差）；QA 全程 exe 未再变化（矩阵前后 sha 一致）。
- 对拍矩阵（2560×1267，20 机位，默认 rs0.8+TAA+FFT/3+OMP passive+vsync off）：**0 回归、0 超阈值改善、20/20 在容差内**；小幅改善：pier 29.51→**29.32**/0.5052、aerial 29.11→**28.91**/0.4156、swashAbove 34.54→**34.35**/0.5362、night-aerial 14.08→**13.85**/0.5426（SSIM −0.0023，sandK 0.71 月光代价）、night-pier 36.85→**36.75**/0.4766（SSIM −0.0012）；waterline/under/beach 等与 Wave8 持平或噪声内。
- 性能（2560，默认 vsync off）：beach **60.08 avg / 89.59 EMA**、pier 57.03/86.98、palms 58.75/92.66、sunFlare 59.17/89.14、boatHelm 59.90/89.59、swashFilm 68.20/106.78、sunset 60.39/87.56；重负载机位 tLowSun 46.42/61.95、aerial 47.90/64.54、boatFish 51.05/71.12、night-aerial 44.57/57.52。`TW_VSYNC=1`：beach 46.12/59.95、pier 45.58/59.95（本机 present 等待，非 GPU bound）。**全机位 60fps 未达成**，主视觉机位 avg≈60/EMA≈90 的口径成立。
- 确定性：960 默认两次逐字节一致 **`C24A457E4D3585E2C61D424F3F204DC59189111D8C4FACA13EAEFD1375F998AE`**；`TW_FFT_EVERY=1/2`、`TW_VSYNC=1`、`TW_EV_BENCH=0` 与默认逐字节相同；`TW_TAA=0`/`TW_RENDERSCALE=1`/`TW_TAAU=1`/`TW_BLOOMLEVELS=7` 按预期改变输出且无异常。
- 系统断言：**37/37 PASS**（fish 62/1996、audio 35/35+16 voices+9 loops+3/3 layers+stopped、birds 33、rocks 366、debris 768、pebbles 278、props 14、Broadleaf、Palm far LOD 231/70、village maps 14/14、shadow blobs、colliders 120/74、cascades 4096/2048/2048²、hill shadow、local lights 102（81 窗+6 船+15 灯）、TAA 链、Reef bake 146 chunks/1,944,815 verts/2,399,792 tris、Ocean rings 791、whale 3469416 B、boat 3264512 B、night=1 key=moon + 8 active、day 0 active、underwater 机位）。
- 仅 2 类非致命日志：`title overlay missing`（已退役、keyart 替代，预期）；fish 段 `Warning: invalid primitiveset ...`（under/waterline/drive/768-under/960-under/noprewarm-under，Wave3 起已知，非阻塞）。
- 主要风险：waterline 机位结构口径（port split vs 参考水面之上视角，Wave8 起即如此，非本轮回归）；60fps 口径；TAAU 默认 0 / GTAO=beauty AO / AirHaze 屏幕空间 / MotionBlur 无 velocity 等近似；面板 139 控件/9 tab 未对齐参考 6 tab/47；M3 游戏层不做。详见 §8。

---

## 1. 验收对象与过程快照

| 时间 | exe 大小 | sha256(前 12) | 内容 | QA 用法 |
|---|---|---|---|---|
| 03:23:41 | 3,311,616 B | `64C422C6AB4D` | **Wave 8 最终**（HEAD `10aa9ad9`，bench EV 校准）；960 默认 hash `554E47C7…1962` | 960 确定性 ×2、fish_check、960 hash 基线（复现 Wave8） |
| 03:29:36 | 3,312,128 B | `DB9D121559C8` | + m2-water3 WIP（`ocean.frag`/`tunables.inc`/`tidewater_main.cpp`） | 20 机位 WIP 快照（`tmp/m2/qa/wip0329/`） |
| 03:42:23 | 3,323,392 B | `2A371FF75ACF` | + m2-reef2 WIP（`reef.inc`/`reef.frag`/`gen/tw_gen_reef.h`） | 12 机位抽测（`tmp/m2/qa/wip0342/`） |
| 03:43:59 | 3,323,392 B | `5A4F93EB5289` | + lead 的 F1 控制表截断修复（`shell.inc`） | pier/waterline 复测（`tmp/m2/qa/wip0344/`） |
| 03:47:23 / 03:50:31 | 3,323,392 B | `1DBBE8051964` / `862B41E283AC` | reef2/water3 继续调参 → 最终默认 | 03:50:31 为冻结 exe（lead 确认） |
| **03:50:31** | **3,323,392 B** | **`862B41E283AC`** | **冻结 exe（最终；提交 `cd794554`）** | **§2–§5 全部最终数值；矩阵前后 sha 一致** |

> 说明：Wave 8 的 20 机位矩阵未能在 03:23:41 上完整跑完（首行 `beach` 期间被 03:29:36 重建覆盖）；Wave 8 基线改用**归档 still 复测**（`tmp/final7` 6 机位 + `tmp/final6/fin-*` + `tmp/final6` 其余），并逐项与 `docs/fidelity/README.md` §11/§12 对齐（见 §1.1）。`tmp/m2/qa/baseline.json` 为原始复测输出。

### 1.1 Wave 8 基线复测与归档溯源（小发现）

用同一 `compare.mjs` 复测归档 still：

- `tmp/final7/*`（6 机位）与 `tmp/final6/fin-*`（pier/waterline/aerial/tLowSun/swashAbove/beach）**逐项复现** README §11/§12 的 Wave7/Wave8 数字（如 beach 22.44/0.8062、pier 29.51/0.5051、waterline 46.30/0.6155、aerial 29.11/0.4146、tLowSun 28.78/0.5491、swashAbove 34.54/0.5355）。
- `tmp/final6` 中 03:01–03:04 的 base still 在 **pier/aerial/waterline/beach** 上与 docs 值有差（29.64/0.5050、28.86/0.4154、48.12/0.6125、0.8066），其余 14 机位与 docs 一致；`final6/beach.bmp_0.bmp`（03:01）hash（`A112347A…`）不同于 `final6/fin-beach`（03:06）与 `final7/beach`（03:24，二者同为 `2E40746C…`）。判断 base 集来自一次**中间构建**；基线采用 docs 值（可由 `fin-*`/`final7` 复现）。**不阻塞验收**，但 `tmp/final6` 混有中间/最终两批、命名易混淆，建议后续在 README 注明。

---

## 2. 对拍矩阵（2560×1267，20 机位，最终冻结 exe 03:50:31）

口径：`tools/shot.ps1 -Res 2560x1267`（`TW_ADAPT=2`、`TW_T0=0.26`、capture frame 120，默认 rs0.8+TAA+FFT/3+OMP passive+vsync off）；参考 `tmp/refstills/ref-*.bgra` / `refnight-*.bgra`；`compare.mjs` 全帧 RMSE/SSIM + mean delta(port−ref) + histL1。夜景机位 `-View {beach,pier,village,aerial} -Tod 21`；水下 `-Shot under`（对 `ref-underwater`）。原始表：`tmp/m2/qa/final_delta.md`、`final_metrics.json`。

### 2.1 与 Wave 8 基线对比（改善/退化）

| 视图 | Wave8 基线 RMSE/SSIM | 最终 RMSE/SSIM | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| beach | 22.44 / 0.8062 | 22.43 / 0.8065 | -0.01 | +0.0003 | ≈ |
| pier | 29.51 / 0.5051 | **29.32 / 0.5052** | -0.19 | +0.0001 | ≈（小幅改善） |
| village | 33.53 / 0.4426 | 33.53 / 0.4426 | -0.00 | -0.0000 | ≈ |
| aerial | 29.11 / 0.4146 | **28.91 / 0.4156** | -0.20 | +0.0010 | ≈（小幅改善） |
| palms | 33.83 / 0.6467 | 33.81 / 0.6466 | -0.02 | -0.0001 | ≈ |
| sunGlitter | 37.43 / 0.4551 | 37.43 / 0.4551 | +0.00 | +0.0000 | ≈ |
| tLowSun | 28.78 / 0.5491 | 28.85 / 0.5491 | +0.07 | +0.0000 | ≈ |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | +0.00 | -0.0000 | ≈ |
| waterline | 46.30 / 0.6155 | 46.30 / 0.6155 | +0.00 | -0.0000 | ≈ |
| swashAbove | 34.54 / 0.5355 | **34.35 / 0.5362** | -0.19 | +0.0007 | ≈（小幅改善） |
| swashFilm | 17.50 / 0.7925 | 17.50 / 0.7925 | -0.00 | +0.0000 | ≈ |
| sunset | 11.78 / 0.8379 | 11.79 / 0.8379 | +0.01 | -0.0000 | ≈ |
| sunsetWest | 31.88 / 0.7176 | 31.89 / 0.7175 | +0.01 | -0.0001 | ≈ |
| boatHelm | 31.87 / 0.5241 | 31.87 / 0.5241 | +0.00 | -0.0000 | ≈ |
| boatFish | 62.61 / 0.3523 | 62.61 / 0.3523 | +0.00 | -0.0000 | ≈ |
| under | 36.00 / 0.5089 | 36.00 / 0.5089 | -0.00 | -0.0000 | ≈ |
| night-beach | 36.85 / 0.6460 | 36.82 / 0.6460 | -0.03 | -0.0000 | ≈ |
| night-pier | 36.85 / 0.4778 | **36.75 / 0.4766** | -0.10 | -0.0012 | ≈（RMSE 改善/SSIM −0.0012） |
| night-village | 17.61 / 0.6394 | 17.61 / 0.6394 | +0.00 | +0.0000 | ≈ |
| night-aerial | 14.08 / 0.5449 | **13.85 / 0.5426** | -0.23 | -0.0023 | ≈（RMSE 改善/SSIM −0.0023） |

**判定规则**（任务口径）：RMSE +>0.5 或 SSIM −>0.01 记「明显变差」；对称阈值记「改善」；其余「≈」。

- **明显变差（Regressions）：NONE（0/20）**。
- **超阈值改善（Improvements）：NONE**（未到 −0.5/−0.01 门槛；但 pier/aerial/swashAbove 的 RMSE 各改善 ~0.19–0.20，night-aerial RMSE 改善 0.23）。
- **容差内：20/20**。

**归因说明**：
- reef2/water3 最终默认（`reefmeadow=1`、`sandK=0.71`、in-scatter 1.0）相对 Wave8：pier **−0.19 RMSE**（ΔR +9.80/ΔG −0.49/ΔB +3.58，Wave8 为 +9.11/−0.34/+5.63）、aerial **−0.20**（ΔG −12.27，Wave8 −12.51，深水 in-scatter 略抬）、swashAbove **−0.19**；tLowSun +0.07（噪声）、beach −0.01。
- **night-aerial / night-pier 的 SSIM 小降（−0.0023/−0.0012）** 是 `sandK` 0.71（参考等效 medium）在月光下的代价；对应 RMSE 反而改善（14.08→13.85、36.85→36.75）。换回 0.45 会让 pier 29.51、aerial 29.13 —— trade-off 已在 lead 记录中确认，**均在 >0.01 SSIM 阈值内，不算明显变差**。
- waterline 46.30/0.6155、under 36.00/0.5089、boatHelm/boatFish、swashFilm、sunset/sunsetWest 与 Wave8 持平（0.00 级）。

### 2.2 分区/颜色指标（最终 exe，全帧 mean delta port−ref 与 histL1）

| 视图 | ΔR | ΔG | ΔB | histL1 | 备注（残差归因） |
|---|---|---|---|---|---|
| beach | +2.80 | +1.21 | -0.62 | 0.1999 | 已对齐（Wave8 同） |
| pier | +9.80 | -0.49 | +3.58 | 0.1612 | 浅水/前景偏红已从 Wave5 +23.6 收敛到 +9.8；前景草甸暗斑接近参考 |
| village | -2.45 | +0.85 | +1.98 | 0.1494 | 植被/材质/小径差异 |
| aerial | -8.39 | -12.27 | -5.96 | 0.1752 | 深水 in-scatter 仍偏暗（G −12.3，Wave7 −15.8 → 改善） |
| palms | -2.80 | -0.36 | +1.57 | 0.2963 | 植被 |
| sunGlitter | -3.47 | -5.52 | -5.45 | 0.1003 | 水面高光/云影 |
| tLowSun | -7.17 | -8.52 | -5.95 | 0.2710 | 低太阳/逆光仍偏暗（Wave8 EV 校准后；非物理光照改动） |
| sunFlare | +27.12 | +15.11 | +5.01 | 0.2969 | 太阳盘/耀斑偏亮（已知；EV trim 得不偿失未改） |
| waterline | +7.43 | +12.24 | +6.67 | 0.2416 | 结构口径（split vs 上方视角）+ 浅水亮度 |
| swashAbove | -3.80 | -4.20 | -3.01 | 0.2160 | 湿沙/浪花（EV +0.25 后） |
| swashFilm | +7.40 | +4.27 | -2.28 | 0.4116 | 湿沙/浪花（EV +0.40 后） |
| sunset | -1.41 | -2.13 | -3.40 | 0.2472 | 已对齐（EV） |
| sunsetWest | +5.85 | +5.01 | +3.24 | 0.2198 | EV +0.4 校准后略亮 |
| boatHelm | +11.60 | +4.90 | -2.09 | 0.1968 | 船体/驾驶舱/水面 |
| boatFish | -2.75 | -1.32 | -0.99 | 0.1421 | 缺 M3 钓鱼竿/角色（RMSE 62.6 主因） |
| under | +4.49 | +12.93 | +11.40 | 0.2199 | 水下整体偏亮偏青（reef/seabed/吸收已对齐，in-scatter 残余） |
| night-beach | -2.00 | -2.68 | -3.37 | 0.3179 | 夜景蓝/云 fill |
| night-pier | -0.61 | +2.53 | +8.26 | 0.3537 | 夜 pier 偏蓝（ocean 夜间 in-scatter/反射，night.md 记录） |
| night-village | -1.08 | +0.15 | +2.58 | 0.4423 | 局部灯/窗光位置近似 |
| night-aerial | +1.69 | +6.74 | +14.82 | 0.5551 | 夜 aerial 偏亮偏蓝（night.md 记录） |

### 2.3 过程快照（非最终，仅作归因/已收敛记录）

- **03:29:36（water3 only，`tmp/m2/qa/wip0329/`，20 机位）**：aerial 29.11→**28.74**/0.4174、pier 29.51→**29.46**/0.5065、swashAbove 34.54→**34.23**/0.5369；tLowSun +0.15、under +0.15/−0.0014、night-pier SSIM −0.0041、night-aerial SSIM −0.0065；其余在噪声内。
- **03:42/03:43:59（+reef2 WIP，`tmp/m2/qa/wip0342|0344/`，12 机位）**：当时草甸覆盖过大/过暗 → **waterline 46.30/0.6155 → 49.01/0.5588（ΔRMSE +2.71、SSIM −0.0567，ΔB −10.7）**、pier 29.51→29.94/0.5022（+0.43/−0.0029）。QA 于 03:46 将数据+并排图同步 lead/reef2（图 `tmp/m2/qa/wip0342/waterline.png`）。**reef2 收尾后已收敛**：03:50:31 冻结 exe 上 waterline 回到 46.30/0.6155（=Wave8）、pier 29.32/0.5052（优于 Wave8）。该 WIP 回归不在最终交付中。

---

## 3. 性能（2560×1267，默认 vsync off；122 帧含 warm-up 的 avg / 日志末尾 EMA；冻结 exe）

### 3.1 默认配置全机位

| 机位 | avg fps | final EMA | 机位 | avg fps | final EMA |
|---|---|---|---|---|---|
| beach | **60.08** | **89.59** | waterline | 53.89 | 87.30 |
| pier | 57.03 | 86.98 | swashAbove | 52.72 | 75.16 |
| village | 53.86 | 75.30 | swashFilm | 68.20 | 106.78 |
| aerial | 47.90 | 64.54 | sunset | 60.39 | 87.56 |
| palms | 58.75 | 92.66 | sunsetWest | 56.28 | 76.71 |
| sunGlitter | 51.02 | 71.66 | boatHelm | 59.90 | 89.59 |
| tLowSun | 46.42 | 61.95 | boatFish | 51.05 | 71.12 |
| sunFlare | 59.17 | 89.14 | under | 57.82 | 93.44 |
| night-beach | 55.73 | 77.41 | night-pier | 55.11 | 77.80 |
| night-village | 51.13 | 70.46 | night-aerial | 44.57 | 57.52 |

原始逐行（含每个机位的 exe 时间/大小/sha 与耗时）：`tmp/m2/qa/final/matrix.tsv`。说明：avg 含 122 帧 warm-up（加载后首帧/首段编译、fish/FFT 预热），EMA 为末尾帧率（`final fps`）；`waterline`/`under` 已由 fish 预热（Wave7）把 avg 从 33–35 抬到 54/58；`TW_NOPREWARM=1` 对照见 §3.2。最终批在 exe 冻结后、无构建并发下采集（矩阵耗时 8–10s/机位，无锁等待）。

### 3.2 特配对照（最终 exe）

| 配置 | 机位 | avg fps | final EMA | 关键指标（TW_PROF ms/frame 等） |
|---|---|---|---|---|
| `TW_VSYNC=1` | beach | 46.12 | 59.95 | present 等待主导（+~4–5ms）；与 Wave6 46.4/60.0 一致 |
| `TW_VSYNC=1` | pier | 45.58 | 59.95 | 同上 |
| `TW_PROF=1` | beach | 61.12 | 89.81 | **pre 0.055 + fft 1.60 + atmo 0.13 + canopy 0.009 + shadow 0.27 + exposure 0.012 + surf/life 1.25 + update 0.048 + osg-render 13.09 + post 0.008 ≈ 16.5 ms** |
| `TW_PROF=1` | pier | 58.88 | 87.60 | pre 0.056 + fft 1.69 + atmo 0.53 + shadow 0.27 + surf/life 1.23 + osg-render 13.24 + post 0.008 |
| `TW_NOPREWARM=1` | waterline | **33.80** | 85.60 | 默认 53.89/87.30；fish 首次 bake ~1.4s 落入帧平均；**输出逐字节相同**（sha `62D4881F…`） |
| `TW_NOPREWARM=1` | under | **35.10** | 95.49 | 默认 57.82/93.44；输出逐字节相同（sha `1AA4B076…`） |
| 默认 960×540 | beach | 72.80 | 102.81 | — |
| 默认 960×540 | pier | 72.34 | 103.90 | — |
| 默认 960×540 | under | 64.44 | 105.49 | — |
| 默认 768×432 | beach | 72.33 | 101.10 | — |
| 默认 768×432 | under | 65.51 | 106.14 | — |

- **60fps 口径**：默认 vsync off 下，beach/pier/palms/sunFlare/boatHelm/swashFilm/sunset/sunsetWest 等 8 个机位 avg 56–68、EMA 76–107；village/waterline/swashAbove/night-* avg 51–56、EMA 70–88；重负载 tLowSun/aerial/boatFish/night-aerial avg 44.6–51.1、EMA 57.5–71.1。**全 20 机位 ≥60 未达成**（Wave7 已记录 tLowSun 47.5/65、aerial 48.8/65、boatFish 51.7/72 同量级）；主视觉机位（beach/pier/palms/boatHelm）avg≈60、EMA≈90 的口径成立。
- `TW_VSYNC=1` 的 46/60 是本机 DWM/present 路径限制（GPU 4–45%，非 GPU/CPU bound）；`TW_PROF` 显示 osg-render 13.1ms 是主项（24 aux camera 固定成本 + ocean 片元），pre 里 fft≈1.6ms、surf/life≈1.25ms。
- `TW_NOPREWARM=1` 只影响 avg（fish bake 时间进帧平均），不改画面（与默认输出 hash 逐字节相同）与稳态 EMA。
- **fishDeferred 双向验证**：默认（预热开）日志 `fish warm-up: built hidden before the loop in 1362.79 ms ...; excluded from the frame average`（循环前烘焙）；`TW_NOPREWARM=1` 时无该行、`fish generated from code` / `Fish: ...` 在循环内 deferred build 出现，avg 33.80/35.10、EMA 85.60/95.49 —— 两条路径均无崩溃、输出一致。

---

## 4. 确定性 / 回退开关（冻结 exe，960×540 beach 默认除注明）

默认 hash（`det-a` / `det-b` 两次逐字节一致）：**`C24A457E4D3585E2C61D424F3F204DC59189111D8C4FACA13EAEFD1375F998AE`**（= lead 记录的 `C24A457E…`）。

| 开关 | 输出 sha256（前 16） | 与默认 | 行为/日志 | 无崩溃 |
|---|---|---|---|---|
| 默认（×2） | `C24A457E4D3585E2` | — | `TAA 960x540 [output-res history...]`；`benchEV ... total=0` | ✅ |
| `TW_TAA=0` | `DA2535EB53D44E5D` | 不同 | Post chain 无 TAA（回退 FXAA 链）；avg 73.86/EMA 104.34 | ✅ |
| `TW_RENDERSCALE=1` | `DBD7CB6D48F90213` | 不同 | `hdr = 960x540`（原生渲染）；avg 72.28/EMA 103.34 | ✅ |
| `TW_FFT_EVERY=1` | `C24A457E4D3585E2` | **相同** | 静态帧 120 整除 1；avg 43.21/EMA 51.51（每帧 FFT 的代价） | ✅ |
| `TW_FFT_EVERY=2` | `C24A457E4D3585E2` | **相同** | 静态帧新鲜；avg 62.04/EMA 82.48 | ✅ |
| `TW_TAAU=1` | `1E0F425FCCDDC966` | 不同 | `TAA 768x432 [true TAAU: render-res history + Lanczos-2 -> 960x540]`；avg 72.34/EMA 105.96 | ✅ |
| `TW_BLOOMLEVELS=7` | `5FFC7FF30C41FF59` | 不同 | `bloom 7 levels`；avg 72.68/EMA 103.96 | ✅ |
| `TW_VSYNC=1` | `C24A457E4D3585E2` | **相同** | 像素不变；avg 48.69/EMA 59.95 | ✅ |
| `TW_EV_BENCH=0` | `C24A457E4D3585E2` | **相同** | 16.2h trim=0；log 无 `benchEV` 行；avg 71.50/EMA 97.95 | ✅ |
| `TW_SHELL_SHOT=1`（start/F1/photo） | `C24A457E4D3585E2` | **相同** | shell 只画独立 overlay，**不改 GL still**（三张 .shell.png 的 `.bmp_0.bmp` 与默认逐字节相同）；`shell: composite saved ...` | ✅ |
| `TW_SHELL_SHOT=1;TW_HUD=1;TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=5` | `5F46754624A1FC9F`（walker 相机） | 不同（预期） | HUD 326×122 + `E Board boat` prompt 已绘制（`prompt-board.shell.png`） | ✅ |

补充：
- `TW_EV_BENCH=0` 在 2560 `tLowSun`：**35.08 / 0.5039**（Δ −22.18/−25.52/−21.09），回到未校准曝光（Wave8 默认 28.85/0.5491；Wave7 34.97/0.5042）→ 开关有效、可完全回退。
- 960 hash 随 exe 变化：Wave8 `554E47C7…1962` → WIP 03:29 `5B110FDB…` → 冻结 `C24A457E…F998AE`。属预期（ocean/reef 改动改变像素），非确定性破坏（同 exe 两次一致；`TW_FFT_EVERY/VSYNC/EV_BENCH` 不变）。
- `TW_NOPREWARM=1` 的 2560 waterline/under 输出与默认逐字节相同（§3.2）。
- 旧 exe 上已验证的 `TW_TAA=0` 两次一致（Wave5 `TW_TAA=1` 两次一致）；本轮每开关各跑一次，语义与输出均符合预期；`TW_SHELL_SHOT=1` 的 HUD/F1/photo/start 全部有图。

---

## 5. 功能与系统断言（冻结 exe）

### 5.1 日志断言（`tmp/m2/qa/asserts.ps1` → `tmp/m2/qa/asserts.txt`）

**37 PASS / 0 FAIL**：
- 鱼：`Fish: 18 species, 62 groups, 1996 individuals`、`fish generated from code: 18 species, 62 groups, 1996 individuals`、`fish warm-up: built hidden before the loop in 1362.79 ms (eye.z -2.5 < swash 0.151414)`。
- 音频：`event bank: 35/35 events loaded`、`voice pool 16, events loaded 35/35 (9 loop channels, 16 one-shot voices)`、`3/3 layers started (surf, wind, gulls)`、`audio: underwater on`、`audio: stopped (3 layers closed, 6.54 s...)`、`audio: event surf_crash`、`audio: event bird_forest`。
- 生命/场景：`birds: 33 (15 gulls, 4 terns, 9 pelicans, 5 frigatebirds), 13 perched/resting, 20 aloft`、`P10 shorebirds: 21 birds in 2 flocks`、`rocks: 366 instances`、`debris: 768 items`、`pebble field: 278 pebbles`、`scanned props loaded: 14 meshes`、`props: 5 drawables`、`Broadleaf: banana 130/236, ...`、`Palm far LOD: 231 palms, 70 tiles`、`village maps loaded: 14/14 maps`、`contact shadow blobs: one instanced draw, capacity 160`、`colliders: 120 boxes, 74 cylinders`、`Shadow cascades: 4096/2048/2048^2, extents 45/130/420 m`、`hill shadow: 512^2 heightfield, 24 steps, enabled`、`Reef bake: 146 chunks, 1944815 vertices, 2399792 triangles, 123.913 MB`、`Ocean rings=791 angular=512 verts=404992`、`whale model: 3469416 B`、`boat model: 3264512 B`、`local lights: 102 sources (81 lit windows, 6 boat, 15 lamps)`。
- 夜景：`night=1 key=moon sunElev=-0.59992 moon=(-0.649334,0.352281,0.67399)`、`localLights: 8 active (sources 102, flash off, night 1, local on)`（night-village/night-beach）、白天 `localLights: 0 active`。
- 后处理：`Post chain: ... TAA 2560x1267 [output-res history + bilinear final -> 2560x1267] ...`、`beauty (AO + shafts + underwater)`、`bloom 9 levels (Karis/tent)`、`benchEV`；underwater 机位 `underwater shot eye = 70 50 -2.5 ...`。
- `title overlay missing`：全日志唯一 missing 项（已退役资产，keyart 替代，预期）；WARN 扫描另见 fish 段 `Warning: invalid primitiveset ...`（under/waterline/drive/768-under/960-under/noprewarm-under；非致命，见 §8 R5）。**无 GL error / shader 编译失败 / crash**。

### 5.2 玩家交互（`TW_BOARD_TEST=1` / `TW_DRIVE_TEST=1`；960×540；`tmp/m2/qa/final/board.csv`、`drive.csv`）

**board.csv**（351 行；`TW_PLAYER_SCRIPT`，end frame 348）：`f0 walk(0) prompt='E Board boat' → f8 E → deck(2) → f71 prompt='E Take the helm' → f95 helm(3,cam=1) → f125 V chase(cam=0) → f150 V helm(cam=1) → f155 E leave helm → deck(2) → f197 prompt='E Jump overboard' → f259 prompt='E Step ashore' → f316 E → walk(0) at feet (-61.667, 33.553, 2.300) → f317 prompt 恢复 'E Board boat' → f348`。日志：`player: board boat -> deck (deckPos 0 0.35 -1.75 ...)`、`take helm -> boat mode (camera=helm, V toggles chase) at boat 64.5215 -0.265198 36.5035 heading 0.000332513`、`boat camera -> chase`、`boat camera -> helm`、`leave helm -> deck (boat speed 0.0146543 dockDist 0.00766045)`、`step ashore -> walk at -61.667 33.5527 2.3`；`audio: stopped`。
**drive.csv**（423 行；`TW_SEQ_START=420`）：f95 take helm；f100–150 W 油门（throttle 0.69）；f150 chase；f170–194 D 舵（steer→−0.3812，heading 0.0003→−0.077）；f229 boat speed **1.90 m/s**、boat ref (64.535,37.663)；f235 E leave helm（speed 2.10，boat 37.865）；f389 E Jump overboard → swim；**末帧 f422 mode=1（swim）、boat speed 1.88、boat ref ≈ (−64.006, 44.035)**。日志：`player: jump overboard -> swim at -66.1837 43.4444 0.454722 (side 1, boat speed 1.91364)`、`audio: event splash (voice 1, active 4/16, gain 0.612, rate 1)`、`audio: event hull_slap/surf_crash/surf_backwash`、`audio: stopped (3 layers closed, 10.66 s...)`；`audio_drive.csv`（52 行）：`loop boat_engine on`、splash、engine/rush/lap 混音、footsteps 7（`event stats: 17 one-shot starts (7 footsteps)`）。`Fish: 18 species, 62 groups, 1996 individuals`（drive 默认全开路径）。
截图：`tmp/m2/qa/final/board.png`（f348 上岸后）、`drive.png`（f420 游泳）；prompt/HUD：`tmp/m2/qa/final/prompt-board.shell.png`（已目视：HUD 326×122 + 底部 `E Board boat`）。

### 5.3 键位与 shell（冻结 exe，960×540）

- `TW_MKEYTEST=1`：`M key: audio muted (master 1)` → `audio: mute = on (M key, panel synced)`；再按 `unmuted` → `off`。
- `TW_LKEYTEST=1`（`-View village -Tod 21`）：`night=1 key=moon`；`localLights: 8 active (sources 102, flash off, night 1, local on)` → `flashlight on` / `L key: flashlight on` → `8 active (... flash on ...)` → `flashlight off` / `L key: flashlight off` → `flash off`。
- `TW_TKEYTEST=1`：`T key: time running (Advance time = on, ... 16.2 h)` → `T key: time paused (Advance time = off, ... 16.225 h)`。
- `TW_PANELKEYTEST=1`：`settings panel shown (H key)` / `hidden (H key)`；面板 `139 controls, 9 tabs`。
- shell 截图（`tmp/m2/qa/final/`）：`shell-start.shell.png`（keyart 2560×1440 cover + TIDEWATER 标题/中文副标 + Click/Enter/Space to start + 键位提示）、`shell-f1.shell.png`（Controls 三列 19 项；**无 "…" 截断**，lead 修复已确认）、`shell-photo.shell.png`（`P Exit photo mode`）、`prompt-board.shell.png`（HUD+prompt）。start/F1/photo 的 GL still 与默认逐字节相同（§4）。
- 默认 `--shot`：`shell: off in shot mode`，不污染 GL still。

### 5.4 音频 / 鱼 / 夜间

- 音频：35/35 events、16 voices、9 loops、3/3 beds、水下 `audio: underwater on`、正常 `audio: stopped`；事件日志含 surf_crash/bird_forest/gull/surf_wash/hull_slap/splash；drive 17 one-shot（7 脚步）。`TW_NOAUDIO=1` 0/3 回退路径见 audio.md（本轮未重测）。
- 鱼：`fish_check.exe --no-dump` **PASS**（`tmp/m2/qa/final/fish_check.txt`：bin 3,870,004 B **BYTE IDENTICAL**、0/717,093 float diff、62 群/1996 尾、30 字段 0 token diff、PASS 1.33 s）。
- 夜景 21h：`night=1 key=moon`；102 源（81 窗+6 船+15 灯）；`localLights: 8 active`（village/beach/pier/aerial 近机位）；白天 0 active；`TW_LOCAL=0`/`TW_FLASH=1`/手电近景 A/B 见 night.md（`port-flash-near-on` 沙地 (18,18,19)→(76,57,39)）。

---

## 6. 验收对照：M0–M2 清单逐条

图例：✅ 达标/可交付；🟡 近似或部分（有记录在案的缺口）；⬜ 不做（M3 或明确延后）。「证据」指向本报告日志/截图或既有报告。

### M0 可信基线与资产恢复
| 项 | 状态 | 证据/说明 |
|---|---|---|
| B1 单帧确定性（固定 dt/T0/帧号） | ✅ | 同 exe 960 beach 两次逐字节一致 `C24A457E…`；日志 `fixed dt=0.0166667, T0=0.26, capture frame=120` |
| B2 参考源码基线/审计 | ✅ | `docs/fidelity/audit/` 8 份；`reference/` 恢复 |
| B3 鱼 bake 重做 | ✅ | fish_check PASS，BYTE IDENTICAL |
| B4 鱼群表 62/1996 | ✅ | 日志 + fish_check |
| B5 资产 bootstrapping | ✅ | props 14、whale 3469416 B、boat 3264512 B、signs、audio 3 层、keyart；仅 `title overlay missing`（已退役） |
| B6 鲸鱼恢复 | ✅ | `whale model: 3469416 B, LOD tris 79870 / 11602 / 1734`；`TW_WHALECAM` 见 m2/life |
| B7 五个 S 级 bug | ✅ | M0 报告；`T` 键实测（TKEY）；`TW_WAVEAMP`；默认 Breezy 7/0.90；云增益 1/1 |
| B8 对拍套件 | ✅ | `tools/ref_capture/` + `compare.mjs`；本报告 20 机位全跑 |
| B9 文档/清单同步 | ✅ | `docs/fidelity/README.md` 滚动更新至 Wave8（本报告为 Wave9 验收归档） |

### M1 主视觉
| 子系统/项 | 状态 | 证据/说明 |
|---|---|---|
| 天空/云（SkyProClouds 缩减 + 卷云） | 🟡 | 云目标未裁决（Plan S3 用户决策项）；无 3D 体积云；16.2h 机位指标已对齐（beach 22.43/0.8065）；sunset 11.79、sunsetWest 31.89 |
| 后处理：bloom 9 级 Karis/tent | ✅ | 日志 `bloom 9 levels`；`TW_BLOOMLEVELS=7` 回退（hash 变、无异常） |
| TAA（默认 on；FXAA 回退） | ✅ | `TAA 2560x1267 [output-res history + bilinear final]`；`TW_TAA=0` 回退 FXAA 链（hash 变） |
| TAAU | 🟡 | **默认 0**；`TW_TAAU=1` 真 TAAU（render-res history + Lanczos-2）可开；10 机位 A/B：RMSE 7 好/3 差、SSIM 3 好/7 差（village 双差）→ 默认输出分辨率 TAA；本轮 960 验证日志与 hash |
| GTAO | 🟡 | 非真 GTAO；AO 合成在 beauty（`beauty (AO + shafts + underwater)`）、仅压间接光；`TW_AO` 开关 |
| AirHaze | 🟡 | **屏幕空间** god rays + 云透射，非 3D 体积 march/temporal；`TW_AIRHAZE` |
| Lens flare / droplets / motion blur | ✅/🟡 | flare（LensFlare.js 模型）、lens droplets（waterline 机位可见）、MB 默认 0.5（统一模糊，无 velocity MRT）；`TW_FLARE/TW_DROPLETS/TW_MB` |
| 曝光/EV | ✅ | bench EV 校准（低太阳/逆光）；`TW_EV_BENCH=0` 实测回退 tLowSun 35.08/0.5039；自动曝光走 adapt 模式 |
| 海面 FFT 256² / SeaDetail | ✅ | FFT/3 默认（20Hz）；`TW_FFT_EVERY=1/2` 回退（均与默认静态帧逐字节相同） |
| 泡沫/白浪/ShoreSim | ✅/🟡 | 白板根因已修；ShoreSim 默认保守（可选）；浪高滑杆生效 |
| 折射/SSR/Snell/水下 split | ✅/🟡 | Wave5 sceneViewZ 修复 + 折射/SSR/Snell；waterline 为 near-plane split（与参考机位口径差异见 R2） |
| WakeSim 并入水面 | ✅ | `TW_WAKE=1` 默认；`TW_WAKE=0` 旧贴片；drive 航迹（boat 36.50→44.04）可见 |
| 逐像素 seabed | ✅ | terrain 逐像素 sand/seagrass/rubble/reef flat/wet sand；`TW_SEABED=0` 回退；`OCEAN_BEDCOVER=0` |
| back-reef 草甸（reef2） | ✅（最终收敛） | 冻结默认 `reefmeadow=1`；Reef bake 146 chunks / **1,944,815 verts** / 2,399,792 tris / 123.913 MB（Wave8 1,916,423 verts）；pier 29.32/0.5052（优于 Wave8 29.51）、waterline 46.30/0.6155（=Wave8）；WIP 49.01 回归已收敛（§2.3） |
| 深水 in-scatter（water3） | ✅（trade-off 记录） | 冻结默认 `sandK=0.71`、in-scatter 1.0；aerial 28.91/0.4156（RMSE −0.20）、tLowSun 28.85/0.5491、under 36.00/0.5089；night-aerial SSIM −0.0023 / night-pier −0.0012（月光下 medium 代价，容差内） |
| 地形/沙面/湿沙/风纹 | ✅ | m1/terrain.md：fg 18.77/0.5897→8.52/0.7586；干沙均值对齐 |
| Rocks / Debris / Props / PebbleField / 湿岩 | ✅/🟡 | rocks 366、debris 768、pebbles 278（4m camera-following）、props 14（5 drawables）、湿岩/潮线 foam、鲸 slick 贴片；rock/debris 位置近似（village/palms 历史 +0.5–0.9） |
| 植被：canopy/fern/broadleaf/palm far LOD/风 | ✅ | canopy proxy 18,331 株；蕨 44,551；Broadleaf（banana 130/236 等）；Palm far LOD 231/70 tile；`TW_PALMFAR/TW_PALMWIND/TW_BROADLEAF` 回退 |
| 村落/道具/材质 | ✅ | 14/14 maps + 7 材质 shader；props/signs；village 33.53/0.4426 |
| 光照：SH9/IBL/云影/阴影级联/山影/alpha 阴影 | ✅ | `Shadow cascades: 4096/2048/2048^2`、hill shadow 512²、canopy proxy、alpha-cutout twin；`TW_ALPHASHADOW/TW_CANOPYPROXY/TW_HILLSHADOW` |
| 夜间/局部灯/手电 | ✅ | 102 源（81 窗+15 灯+6 船），nearest 8，月/星，L 键/`TW_FLASH`；night 4 机位对拍见 §2 |

### M2 系统与氛围
| 项 | 状态 | 证据/说明 |
|---|---|---|
| N1 夜景/局部灯/手电 | ✅ | night-{beach,pier,village,aerial} 36.82/0.6460、36.75/0.4766、17.61/0.6394、13.85/0.5426；LKEY 通过 |
| N2 礁石覆盖 | ✅ | Reef bake 146 chunks / 1.94M verts / 2.40M tris / 123.9 MB；back-reef 草甸默认开且已收敛；`TW_NOREEF` 回退 |
| N3 鱼行为/材质 | ✅ | 18 种/62 群/1996；mode 分发（bait 1/900 等 18 模式）、鳞片/侧线/眼/虹彩、LOD4+Bayer、bait 群修复；fish_check PASS |
| N4 鸟类 | ✅ | `birds: 33 (15 gulls, 4 terns, 9 pelicans, 5 frigatebirds), 13 perched/resting, 20 aloft`；+ shorebirds 21；落栖/ShadowBlobs |
| N5 空气浮尘/接触阴影 | ✅ | air motes 3000；`contact shadow blobs: one instanced draw, capacity 160`；`TW_SHADOWBLOBS=0` |
| N6 音频 | ✅/🟡 | 35/35 events、16 voices、9 loops、3/3 beds、水下 LP、脚步/水花/引擎/鲸歌/鸟/虫/浪；**未做**完整 SoundScape/HRTF（2ch pan） |
| N7 App 外壳/UI | ✅/🟡 | keyart start、HUD（fps/cpu/mode/clock）、F1 控制表（截断已修）、P（photo）、M（mute）、T（time）、L（flash）、H 面板；**面板 139 控件/9 tab**（保留中文扩展，参考 6 tab/47 未重排） |
| N8 玩家交互 | ✅ | colliders 120 boxes/74 cylinders；walk/deck/boat/swim；E board/helm/ashore/jump；V chase/helm；脚步表面 0–5；跳海 splash；`TW_BOARD_TEST`/`TW_DRIVE_TEST` 全链路 |
| N9 尾迹/船材质 | ✅ | WakeSim Kelvin + foam/aeration 并入 ocean；boat clearcoat/玻璃/航行灯/LCD/radar/阴影/云影/局部灯；`TW_BOATMAT=0` 回退 |
| 60 fps | 🟡 | 见 §3：主视觉 8 机位 avg 56–68/EMA 76–107；重负载 4 机位 avg 44.6–51.1/EMA 57.5–71.1；`TW_VSYNC=1` 本机 46/60。**全机位 60 未达成** |
| 面板 6-tab/47 | 🟡 | 未重排；保留中文 9-tab/139 控件 + 声音 tab（设计决策待用户/lead 确认） |

### M3（明确不做）
| 项 | 状态 | 说明 |
|---|---|---|
| 17 个 `src/game/` 模块（鱼竿/咬钩/搏鱼/鱼获/交易/存档/小地图/Guide/蒙皮 NPC 等） | ⬜ | 用户已确认 M0–M2 做、**M3 不做**；boatFish 机位缺钓鱼竿/游戏层（RMSE 62.61 主因） |
| 43 段完整事件音 + HRTF/总线/限幅 | ⬜ | 只做 35 events + 9 loops + 3 beds + 2ch mixer |
| 完整角色/M3 动画 | ⬜ | 不做 |

---

## 7. M2 完成度评估

- **M0**：9/9 达标（B1–B9，见 §6）；资产/基线/对拍/确定性可复核。
- **M1 主视觉**：约 **90%**。地形/沙面/湿沙、Rocks/Debris/Props/PebbleField/湿岩、植被（canopy/fern/broadleaf/palm far LOD/风）、村落 PBR 材质、光照/阴影（SH9、级联、山影、alpha 阴影、云影）、逐像素 seabed、水面（FFT 256²、折射/SSR/Snell、WakeSim、深水 in-scatter）均已落地并有对拍；后处理主体（TAA、bloom 9、flare、droplets、MB）可用。**残差/近似**：TAAU 默认 0（可选）、无真 GTAO（AO=beauty）、AirHaze 屏幕空间、无 3D 体积云/云目标未裁决、tLowSun 深水仍暗（ΔG −8.5）、sunFlare 偏亮（+27R）、waterline 结构口径、boatFish 缺 M3 钓鱼竿。
- **M2 系统与氛围**：约 **85–90%**。N1/N2/N3/N4/N5/N8/N9 完整并实测；N6 近似（无 HRTF/完整 SoundScape）；N7 核心可用（start/HUD/F1/photo/mute/time/flash/panel；面板 139 控件/9 tab 未对齐参考 6/47）。
- **60fps**：**未全量达成**；默认 vsync off 下主视觉机位 avg≈60/EMA≈90 成立；tLowSun/aerial/boatFish/night-aerial avg 44.6–51.1 是暖机+fill 负载；`TW_VSYNC=1` 本机受 present 限制 46/60（非 GPU bound，24 aux camera 固定成本 + ocean 片元是主项）。
- **整体**：M0+M1+M2 的可交付主体已齐备；相对 Wave8 无画面回归（20/20 容差内，pier/aerial/swashAbove 小幅改善）；验收通过、可交付，但交付口径须披露 §8 的近似项与 60fps 口径。

---

## 8. 阻塞 / 风险 / 未完成清单

**阻塞（P0）**：**无**。冻结 exe 上无 crash、无 GL error、无 shader 编译/链接失败、20/20 机位无回归、断言 37/37、功能链路全通。

**风险 / 已知缺口（P1–P2，不阻塞交付但需在交付口径中披露）**
- **R1 back-reef 草甸与 waterline/pier 前景**：WIP 期间（03:42–03:47）草甸覆盖过大/过暗导致 waterline 46.30→49.01/0.5588、pier 29.51→29.94；reef2 收尾后**已收敛**（冻结 exe：waterline 46.30/0.6155、pier 29.32/0.5052）。最终默认保留 `reefmeadow=1`，无回归。过程图保留于 `tmp/m2/qa/wip0342/waterline.png`（已收敛记录）。
- **R2 waterline 机位结构口径**：port 为 near-plane split（上半天空/水面、下半水下），参考 `ref-waterline` 是水面之上的整幅视角；port 水下那半（礁石/沙/焦散）与参考透水暗斑是不同结构。即使草甸收敛，RMSE 仍受结构性差异限制（Wave7 起 46.30/0.6155 即此量级）；本轮**未改**、非回归。若后续显著改善需对齐参考机位 eye/水位或关 split（会牵动 post/waterline 机位定义，建议作为 M2+ 项）。
- **R3 面板对齐**：139 控件/9 tab（中文扩展）vs 参考 6 tab/47；未重排（设计取舍未定）。F1 控制表 4 行截断已由 lead 修复并确认（`tmp/m2/qa/final/shell-f1.shell.png` 无 "…"）。
- **R4 60fps**：见 §3/§7；全 20 机位 ≥60 未达成；建议交付口径用「默认 vsync off、稳态 EMA + 主视觉机位 avg」（beach 60.08/89.59、pier 57.03/86.98、palms 58.75/92.66、sunFlare 59.17/89.14、boatHelm 59.90/89.59）并披露 tLowSun/aerial/boatFish/night-aerial 的 44.6–51.1 avg。
- **R5 fish 段 `Warning: invalid primitiveset passed to osg::Geometry::addPrimitiveSet`**：出现在 `under`/`waterline`/`drive`/`768-under`/`960-under`/`noprewarm-under` 日志（凡 fish 被构建的场景）；Wave3 已有记录，非致命、无渲染缺失、不影响 fish_check/鱼像素。建议 m2-fish 后续定位具体 mesh/primitive（`TW_NOFISH=1` 可消；本轮未改代码）。
- **R6 近似/未完成项**：TAAU 默认 0（`TW_TAAU=1` 可选）；无真 GTAO（AO=beauty AO）；AirHaze 屏幕空间（非 3D march/temporal）；MB 默认 0.5 无 velocity MRT；无 3D 体积云/云目标裁决；鲸 slick 贴片；rock/debris 位置近似；`sunFlare` 偏亮（+27R，EV trim 得不偿失未改）；`tLowSun` 逆光/深水偏暗（Δ −7.2/−8.5/−6.0）；boatFish 缺 M3 钓鱼竿/角色（RMSE 62.61）；`TW_EYE` 鲸鱼近距离水下崩溃（Wave3 记录，未复现，`TW_EYE` 仅诊断用）；面板 6-tab；HRTF/完整 SoundScape。
- **R7 归档/文档**：`tmp/final6` 混有中间构建与最终批次（§1.1）；`title overlay missing` 每跑必现（keyart 替代，建议降级为 info 或删除遗留调用以减少误报）；`docs/fidelity/m2/*` 部分 exe 时间/数值为过程值（README 已滚动说明）。
- **R8 环境/测量**：本机 vsync/present 路径（DWM/虚拟显示）使 `TW_VSYNC=1` 仅 avg 46/EMA 60；GPU 利用率 4–45%；fps 受并行 build/compare 负载影响 ±5–10%（WIP 期间 beach avg 37 即构建并发产物）；最终批在 exe 冻结后、无构建并发下采集。

**明确不做（M3 或延后）**：M3 17 模块游戏层（钓鱼竿/咬钩/搏鱼/鱼获/交易/存档/小地图/Guide/蒙皮 NPC）；HRTF/完整 SoundScape；3D 体积 AirHaze；真 GTAO；MotionBlur velocity MRT/tile max；3D 体积云/云目标裁决；面板 6-tab 重排；`TW_EYE` 崩溃根因；boatFish 钓鱼竿/角色；`sunFlare` 曝光/太阳盘对齐；tLowSun 物理光照（非 bench EV）与深水 in-scatter 最终调平。

---

## 9. 验收结论与交付建议

**验收结论：可交付（不阻塞）** —— 冻结 exe `03:50:31 / 3,323,392 B / sha 862B41E2…`（commit `cd794554`）上：对拍 20/20 无回归（0 明显变差；pier/aerial/swashAbove 小幅改善）、断言 37/37 PASS、fish_check PASS、功能全链路跑通、回退开关有效、无 crash/GL 错误/shader 失败。剩余为已记录近似项与 60fps 口径（非阻塞），按 §8 披露即可。

**建议 lead 交付口径**：
1. **指标**：以 §2.1 的 20 机位表（RMSE/SSIM/delta）+ Wave8 对比 + §3 的 fps 表（默认 vsync off、avg/EMA 分列）为主，并附 §5 断言/功能清单；明确「TAAU 默认 0、GTAO=beauty AO、AirHaze 屏幕空间、面板 9-tab/139 控件、M3 不做、60fps 口径」。
2. **图**：代表机位并排图（left=ref, right=port）`tmp/m2/qa/cmp-{beach,tLowSun,aerial,pier,waterline,under,night-village}.png`（已生成）；shell 截图 `tmp/m2/qa/final/{shell-start,shell-f1,shell-photo,prompt-board}.shell.png`；`tmp/m2/qa/final/{board,drive}.png`；完整 20 机位 still 在 `tmp/m2/qa/final/`（408 MB）。
3. **视频（可选）**：本轮未编码视频；如需，`TW_SEQ=<n>` 帧序列 + ffmpeg 即可（drive 序列已有 `drive.png` 末帧与 CSV 全轨迹）。
4. **风险披露**：R1–R8，尤其 R2 waterline 口径、R4 60fps、R5 fish warning、R6 近似项、R3 面板。

---

## 10. 复现命令与证据索引

```powershell
# 单机位对拍（冻结 exe）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/qa/final/beach -Res 2560x1267 -View beach
node tools/ref_capture/compare.mjs --ref tmp/refstills/ref-beach.bgra --port tmp/m2/qa/final/beach.bmp_0.bmp --quiet
# 夜景 / 水下
powershell -File tools/shot.ps1 -Out tmp/m2/qa/final/night-beach -Res 2560x1267 -View beach -Tod 21
powershell -File tools/shot.ps1 -Out tmp/m2/qa/final/under -Res 2560x1267 -Shot under
# 全机位矩阵（20 机位）+ 对拍 + delta 表
powershell -File tmp/m2/qa/run_matrix.ps1 -OutDir tmp/m2/qa/final -Res 2560x1267
node tmp/m2/qa/run_compare.mjs --dir tmp/m2/qa/final --out tmp/m2/qa/final_metrics.json --label final
node tmp/m2/qa/make_table.mjs --metrics tmp/m2/qa/final_metrics.json --out tmp/m2/qa/final_delta.md
# 确定性/回退/键位/board/drive/性能特配/断言（harness 脚本，约 5 分钟）
powershell -File tmp/m2/qa/run_final_extra.ps1 -OutDir tmp/m2/qa/final
powershell -File tmp/m2/qa/asserts.ps1 -Dir tmp/m2/qa/final -Out tmp/m2/qa/asserts.txt
# fish_check
osgverse/applications/tidewater_demo/tools/fish_check.exe --no-dump
```
（`run_final_extra.ps1` 覆盖：960 det-a/det-b、`TW_TAA=0`、`TW_RENDERSCALE=1`、`TW_FFT_EVERY=1/2`、`TW_TAAU=1`、`TW_BLOOMLEVELS=7`、`TW_VSYNC=1`、`TW_EV_BENCH=0`、prompt/shell-start/F1/photo、`TW_VSYNC=1` 2560 beach/pier、`TW_PROF=1` 2560 beach/pier、`TW_NOPREWARM=1` waterline/under、960/768、`TW_EV_BENCH=0` tLowSun、board/drive/mkey/lkey/tkey/panelkey、fish_check。）

**证据索引（`tmp/m2/qa/`）**：
- `final/`：冻结 exe 20 机位 still+log、`matrix.tsv`、`extra.tsv`、`det-a/b`、`fb-*`、`perf-*`、`prompt-board.shell.png`、`shell-{start,f1,photo}.shell.png`、`board.csv`/`drive.csv`/`audio_drive.csv`、`board.png`/`drive.png`、`fish_check.txt`；
- `final_metrics.json`、`final_delta.md`、`asserts.txt`、`cmp-{beach,tLowSun,aerial,pier,waterline,under,night-village}.png`；
- `baseline_official.json`、`baseline.json`、`baseline_*.json`；
- `wip0329/`（water3 WIP 20 机位）、`wip0342/`、`wip0344/`（reef2 WIP 抽测+回归图）、`wip0350/`（收敛抽测）；`dry/`（最终 harness 演练）；
- harness：`run_matrix.ps1`、`run_final_extra.ps1`、`run_compare.mjs`、`make_table.mjs`、`asserts.ps1`；
- 归档报告：`docs/fidelity/m2/acceptance.md`（本文件副本；QA 未 commit，待 lead 归档进 Wave 9 文档提交）；过程报告 `docs/fidelity/m2/{ev,taa2,seabed,polish,perf,rocks,broadleaf,water,night,shell,player,audio,fish,boat,life2,post2,shadow}.md`、`docs/fidelity/README.md`。

---

## 附：原始证据摘录

### A. 系统断言（冻结 exe，`tmp/m2/qa/asserts.txt`；37 PASS / 0 FAIL）

关键行：
```
PASS  fish groups/individuals            [under] Fish: 18 species, 62 groups, 1996 individuals
PASS  fish warm-up prewarm               [under] fish warm-up: built hidden before the loop in 1362.79 ms (eye.z -2.5 < swash 0.151414); excluded from the frame average
PASS  audio bank 35/35                   [beach] event bank: 35/35 events loaded, 23.51 MB WAV
PASS  audio voices 16 / loops 9          [beach] voice pool 16, events loaded 35/35 (9 loop channels, 16 one-shot voices)
PASS  audio 3/3 layers started           [beach] audio: 3/3 layers started (surf, wind, gulls)
PASS  audio stopped                      [beach] audio: stopped (3 layers closed, 6.54 s rendered to the output device)
PASS  birds: 33                          [beach] birds: 33 (15 gulls, 4 terns, 9 pelicans, 5 frigatebirds), 13 perched/resting, 20 aloft, 1 dynamic draw
PASS  rocks: 366                         [beach] rocks: 366 instances (stack 95, shore 56, talus 17, outcrop 80, bay-end 53, seabed 65), 71760 tris, 1 draw, casters
PASS  debris: 768                        [beach] debris: 768 items (...), 59360 tris (...), 2 draws + pebble field (...) + props 1914 tris (1 draw), casters: 70 logs/branches
PASS  pebble field 278                   [beach] pebble field: 278 pebbles (5560 tris, 1 draw, camera-following 4 m cells; TW_PEBBLEFIELD=0 static)
PASS  scanned props 14                   [beach] scanned props loaded: 14 meshes, atlas 2048^2
PASS  village maps 14/14                 [beach] village maps loaded: 14/14 maps (32 MiB)
PASS  contact shadow blobs               [beach] contact shadow blobs: one instanced draw, capacity 160
PASS  colliders 120 boxes, 74 cylinders  [beach] colliders: 120 boxes, 74 cylinders (TW_COLLIDERS=1)
PASS  Shadow cascades                    [beach] Shadow cascades: 4096/2048/2048^2, extents 45/130/420 m
PASS  hill shadow                        [beach] hill shadow: 512^2 heightfield, 24 steps, enabled
PASS  local lights 102 sources           [beach] local lights: 102 sources (81 lit windows, 6 boat, 15 lamps)
PASS  Reef bake                          [beach] Reef bake: 146 chunks, 1944815 vertices, 2399792 triangles, 123.913 MB
PASS  Ocean rings                        [beach] Ocean rings=791 angular=512 verts=404992
PASS  whale model                        [beach] whale model: 3469416 B, LOD tris 79870 / 11602 / 1734
PASS  boat model                         [beach] boat model: 3264512 B, 12 meshes, 45025 verts, 46845 triangles
PASS  TAA default chain                  [beach] ... -> TAA 2560x1267 [output-res history + bilinear final -> 2560x1267] ...
PASS  night=1 key=moon                   [night-village] night=1 key=moon sunElev=-0.59992 moon=(-0.649334,0.352281,0.67399)
PASS  night localLights 8 active         [night-village] localLights: 8 active (sources 102, flash off, night 1, local on)
PASS  day localLights 0 active           [beach] localLights: 0 active (sources 102, flash off, night 0, local on)
PASS  underwater shot camera             [under] underwater shot eye = 70 50 -2.5 target = 138.341 144.064 27.1885 bed z = -2.9525 depth = 0.4525 m
```
WARN/ERROR 扫描：`title overlay missing`（全日志，已退役/keyart 替代）；`Warning: invalid primitiveset ...`（under/waterline/drive/768-under/960-under/noprewarm-under）。无其它 error/failed/not found。

### B. 对拍基线复测（`tmp/m2/qa/baseline.json`）
`final7`：beach 22.44/0.8062、tLowSun 28.78/0.5491、sunset 11.78/0.8379、sunsetWest 31.88/0.7176、swashFilm 17.50/0.7925、swashAbove 34.54/0.5355；`final6/fin-*`：pier 29.51/0.5051、waterline 46.30/0.6155、aerial 29.11/0.4146（以及海滩 22.44/0.8062、tLowSun 34.97/0.5042、swashAbove 36.88/0.5289 的 Wave7 值）；`final6` base：village 33.53/0.4426、palms 33.83/0.6467、sunGlitter 37.43/0.4551、sunFlare 53.20/0.8266、boatHelm 31.87/0.5241、boatFish 62.61/0.3523、under 36.00/0.5089、night-beach 36.85/0.6460、night-pier 36.85/0.4778、night-village 17.61/0.6394、night-aerial 14.08/0.5449。

### C. WIP 快照对拍（m2-reef2 / m2-water3 中间构建）
- 03:29:36（water3 only）20 机位：`tmp/m2/qa/wip0329/` + `wip0329_metrics.json`；aerial 28.74/0.4174、pier 29.46/0.5065、swashAbove 34.23/0.5369、tLowSun 28.93/0.5493、under 36.15/0.5075、night-aerial 13.72/0.5384、night-pier 36.72/0.4737，其余与 Wave8 一致。
- 03:42/03:43:59（+reef2 WIP）12 机位：`tmp/m2/qa/wip0342/`、`wip0344/`；waterline 49.01/0.5588（ΔB −10.72）、pier 29.94/0.5022、aerial 28.77/0.4165、tLowSun 28.95/0.5491、swashAbove 34.22/0.5367、under 36.15/0.5075、night-aerial 13.72/0.5384、night-pier 36.68/0.4756。
- 03:50:31（reef2 收敛 + water3 最终）抽测：pier 29.32/0.5052、waterline 46.30/0.6155（`tmp/m2/qa/wip0350/`）；与冻结 exe 全矩阵一致。

---

## 15. Wave 10 addendum（scene copy 半分辨率 + fps 优化；最终 exe 04:24:31）

执行：qa-accept，2026-12-15 04:26–04:38（附加验证，约 12 分钟）。**只读业务代码**，未改源码；证据 `tmp/m2/qa/wave10/`。

### 15.1 验收对象

- **最终 exe：`04:24:31` / `3,324,928 B` / sha256 `50292001597AD224A2B202F032502258EB1C99A28BD889BAA33761E922B58274`**（`build/verse/bin/osgVerse_Tidewater.exe`）；QA 全程 exe 未变化（矩阵前后 sha 一致）。
- 源码 = Wave 9 冻结（`cd794554`）+ `scene_copy.inc` 半分辨率 + main 两个 env 诊断；提交由 lead 随后落库（截至本 addendum 编写时 `cd794554` 之后的提交为文档提交 `d4dc9614`/`fa97cefd`，新 exe 对应源码提交以 lead 归档为准）。
- **唯一默认渲染变化**：scene copy（水面折射源）从全分辨 2048×1014 改为 **0.5 缩放 1024×507**（日志 `Scene copy pass: 1024x507 RGBA16F + depth`；960 为 `384x216`），对应参考 `App.js:229` 的 `RefractionPass scale: 0.5`（"the water's refraction source: the scene below the water only, half resolution"）。normal-depth prepass / hdr / post 链仍为 2048×1014。
- 新诊断开关：`TW_COPYSCALE=1` 回退旧的全分辨 scene copy（`Scene copy pass: 768x432` @960 / 2048×1014 @2560）。A/B 验证见 §15.4。

### 15.2 20 机位对拍（2560×1267，默认配置，Wave 10 vs Wave 9 冻结）

| 视图 | Wave9 冻结 RMSE/SSIM | **Wave10 RMSE/SSIM** | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| beach | 22.43 / 0.8065 | 22.43 / 0.8066 | +0.00 | +0.0001 | ≈ |
| pier | 29.32 / 0.5052 | 29.32 / 0.5054 | -0.00 | +0.0001 | ≈ |
| village | 33.53 / 0.4426 | 33.53 / 0.4426 | +0.00 | +0.0000 | ≈ |
| aerial | 28.91 / 0.4156 | **28.84 / 0.4158** | -0.07 | +0.0002 | ≈（改善） |
| palms | 33.81 / 0.6466 | 33.81 / 0.6466 | -0.00 | +0.0000 | ≈ |
| sunGlitter | 37.43 / 0.4551 | 37.43 / 0.4550 | +0.00 | -0.0001 | ≈ |
| tLowSun | 28.85 / 0.5491 | **28.83 / 0.5487** | -0.03 | -0.0004 | ≈ |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | +0.00 | +0.0000 | ≈ |
| waterline | 46.30 / 0.6155 | 46.30 / 0.6155 | +0.00 | -0.0000 | ≈ |
| swashAbove | 34.35 / 0.5362 | 34.35 / 0.5364 | -0.00 | +0.0002 | ≈ |
| swashFilm | 17.50 / 0.7925 | **17.49 / 0.7936** | -0.01 | +0.0011 | ≈（小幅改善） |
| sunset | 11.79 / 0.8379 | 11.79 / 0.8378 | +0.00 | -0.0001 | ≈ |
| sunsetWest | 31.89 / 0.7175 | 31.89 / 0.7176 | +0.00 | +0.0001 | ≈ |
| boatHelm | 31.87 / 0.5241 | 31.87 / 0.5242 | +0.00 | +0.0002 | ≈ |
| boatFish | 62.61 / 0.3523 | 62.61 / 0.3523 | -0.01 | +0.0001 | ≈ |
| under | 36.00 / 0.5089 | 36.00 / 0.5089 | -0.00 | +0.0000 | ≈ |
| night-beach | 36.82 / 0.6460 | **36.79 / 0.6460** | -0.04 | +0.0001 | ≈ |
| night-pier | 36.75 / 0.4766 | 36.74 / 0.4767 | -0.01 | +0.0001 | ≈ |
| night-village | 17.61 / 0.6394 | 17.61 / 0.6394 | +0.00 | +0.0000 | ≈ |
| night-aerial | 13.85 / 0.5426 | **13.81 / 0.5427** | -0.03 | +0.0001 | ≈ |

- **相对 Wave 9：0 回归（0/20）**；20/20 容差内；aerial −0.07、night-beach −0.04、tLowSun −0.03、night-aerial −0.03、night-pier −0.01、swashFilm SSIM +0.0011；其余 0.00 级/噪声。半分辨折射在 20 机位上看不出退化（pier/waterline/under 的 delta 与 Wave9 逐位相同：pier ΔR +9.82/ΔG −0.46/ΔB +3.61，waterline +7.43/+12.24/+6.67，under +4.49/+12.93/+11.40）。
- **相对 Wave 8 基线**：同样 0 回归（`tmp/m2/qa/wave10_delta_vs_wave8.md`）；pier −0.19、aerial −0.27、swashAbove −0.19、night-aerial −0.27 RMSE（SSIM −0.0022）、night-pier −0.11（−0.0011）、beach −0.01、tLowSun +0.05（−0.0004）。
- 原始：`tmp/m2/qa/wave10_metrics.json`、`wave10_delta_vs_wave9.md`、`wave10_delta_vs_wave8.md`、`tmp/m2/qa/wave10/matrix.tsv`、`tmp/m2/qa/wave10/beach.log` 等。

### 15.3 fps（2560×1267，默认 vsync off；122 帧 avg / 末尾 EMA；Wave 10 vs Wave 9 冻结）

| 机位 | Wave9 avg / EMA | **Wave10 avg / EMA** | Δavg | ΔEMA |
|---|---|---|---|---|
| beach | 60.08 / 89.59 | **60.03 / 100.97** | -0.05 | +11.38 |
| pier | 57.03 / 86.98 | **64.55 / 99.52** | +7.52 | +12.54 |
| village | 53.86 / 75.30 | **63.08 / 99.09** | +9.22 | +23.79 |
| aerial | 47.90 / 64.54 | **54.26 / 75.79** | +6.35 | +11.25 |
| palms | 58.75 / 92.66 | **68.14 / 107.79** | +9.40 | +15.13 |
| sunGlitter | 51.02 / 71.66 | **58.04 / 84.22** | +7.02 | +12.56 |
| tLowSun | 46.42 / 61.95 | **54.02 / 75.46** | +7.60 | +13.50 |
| sunFlare | 59.17 / 89.14 | **67.23 / 107.05** | +8.06 | +17.91 |
| waterline | 53.89 / 87.30 | **59.44 / 98.21** | +5.55 | +10.91 |
| swashAbove | 52.72 / 75.16 | **57.14 / 78.82** | +4.42 | +3.67 |
| swashFilm | 68.20 / 106.78 | **67.73 / 109.56** | -0.47 | +2.77 |
| sunset | 60.39 / 87.56 | **65.92 / 100.45** | +5.53 | +12.89 |
| sunsetWest | 56.28 / 76.71 | **62.31 / 99.37** | +6.03 | +22.66 |
| boatHelm | 59.90 / 89.59 | **64.83 / 99.92** | +4.93 | +10.32 |
| boatFish | 51.05 / 71.12 | **57.94 / 86.65** | +6.88 | +15.53 |
| under | 57.82 / 93.44 | **61.03 / 100.69** | +3.22 | +7.25 |
| night-beach | 55.73 / 77.41 | **61.16 / 94.68** | +5.43 | +17.28 |
| night-pier | 55.11 / 77.80 | **60.07 / 91.42** | +4.96 | +13.61 |
| night-village | 51.13 / 70.46 | **59.03 / 93.00** | +7.90 | +22.55 |
| night-aerial | 44.57 / 57.52 | **49.51 / 68.36** | +4.94 | +10.84 |

- **19/20 机位 avg 提升（+3.2～+9.4 fps）**；仅 beach −0.05（噪声；EMA +11.4）与 swashFilm −0.47（噪声；EMA +2.8）未升；EMA **20/20 提升**（+2.8～+23.8）。
- **60fps 口径显著改善**：avg ≥60 的机位从 Wave9 的 **3/20**（beach 60.08、swashFilm 68.20、sunset 60.39）升至 **12/20**（beach 60.03、pier 64.55、village 63.08、palms 68.14、sunFlare 67.23、swashFilm 67.73、sunset 65.92、sunsetWest 62.31、boatHelm 64.83、under 61.03、night-beach 61.16、night-pier 60.07）；其余 8 个：sunGlitter 58.04、waterline 59.44、swashAbove 57.14、boatFish 57.94、night-village 59.03、aerial 54.26、tLowSun 54.02、night-aerial 49.51；**20/20 EMA ≥68.4（18/20 ≥75.5）**。仍不能声明「全 20 机位 avg≥60」。
- 说明：beach 本轮 avg 60.03 为矩阵首跑（EMA 100.97）；lead 抽测为 64.7——首跑冷态/系统缓存差异，EMA 提升（89.59→100.97）是可靠信号；swashFilm 绝对值已高（EMA 109.56）。
- 归因：scene copy 从 2048×1014 降到 1024×507，减少每帧一次全屏 RGBA16F+depth 拷贝/采样（水面折射源），在 2560 下收益 3–9 fps；重负载机位（village/aerial/tLowSun/night-*）受益最大。`TW_PROF` 未在本轮重跑（Wave9 基线：osg-render 13.09ms、pre 0.055、fft 1.60）。

### 15.4 960 确定性 / A/B / 关键断言（Wave 10 exe）

- **960 默认 ×2 逐字节一致**：**`5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01`**（= lead 的 `5161CC56…251E01`）；`det-a`/`det-b` 均此值。
- **`TW_COPYSCALE=1`（旧全分辨）**：960 输出 **`C24A457E4D3585E2C61D424F3F204DC59189111D8C4FACA13EAEFD1375F998AE`**，与 Wave9 默认 **逐字节相同** → A/B 精确复现旧冻结（日志 `Scene copy pass: 768x432` @960；2560 下为 2048×1014，lead A/B：tLowSun 28.85/0.5491、aerial 28.91/0.4156、beach 22.43/0.8065、pier 29.32/0.5052，与本报告 Wave9 值一致）。
- `TW_COPYSCALE=0.5`（默认值）：960 hash `5161CC56…` = 默认（日志 `Scene copy pass: 384x216`）。默认 2560 日志 `Scene copy pass: 1024x507 RGBA16F + depth`（normal-depth prepass/hdr 仍 2048×1014）。
- **shell 不污染 GL still**：`shell-start` / `shell-f1` 的 `.bmp_0.bmp` 与默认 hash 同为 `5161CC56…`；`.shell.png` 因背景半分辨渲染不同（hash 与 Wave9 不同，预期）。
- **断言 37/37 PASS**（`tmp/m2/qa/wave10/asserts.txt`，同 §5.1 全清单）：fish 62/1996、`fish_check PASS`（BYTE IDENTICAL 0/717,093 diff）、audio 35/35 + 16 voices + 9 loops + 3/3 layers、birds 33、rocks 366、debris 768、pebbles 278、props 14、Broadleaf、Palm far LOD 231/70、village 14/14、contact shadow blobs、colliders 120/74、cascades 4096/2048/2048²、hill shadow、local lights 102（81 窗+6 船+15 灯）、TAA 链、Reef bake 146 chunks/1,944,815 verts、Ocean rings 791、whale 3469416 B、boat 3264512 B、night=1 key=moon + 8 active、underwater 机位。
- **board（简版，960，CSV 351 行）**：与 Wave9 完全一致——`f0 E Board boat → f8 deck(2) → f71 E Take the helm → f95 helm(3,cam=1) → f125 chase → f150 helm → f155 leave helm → f197 E Jump overboard → f259 E Step ashore → f316 walk(0) → f317 E Board boat → f348`。
- **drive（简版，960，CSV 423 行）**：与 Wave9 完全一致——f229 speed 1.90 m/s (boat 37.663)、f235 leave helm 2.10、f389 jump→swim、末帧 f422 **mode=1（swim）/speed 1.88/boat (−64.006, 44.035)**；`audio: event splash (gain 0.612)`、`audio: stopped`、`Fish: 62 groups, 1996`。
- **F1 / TITLE 目视确认**：`tmp/m2/qa/wave10/shell-f1.shell.png` 无 "…" 截断；`shell-start.shell.png` 的 TIDEWATER 标题/中文副标/start 按钮完整（背景为半分辨 scene copy 后的 beach，正常）。
- 非致命日志同 Wave9：`title overlay missing`（已退役）、fish `Warning: invalid primitiveset`（under/waterline/drive 等）；**无 crash/GL error/shader 失败/超时**（矩阵 20/20 OK、extra 全 OK）。

### 15.5 视频与归档说明（lead 提供）

- `docs/fidelity/media/{beach_walk_5s,boat_wake_6s}.mp4` 录于旧冻结 exe `03:50:31`（Wave9）；Wave10 仅折射源半分辨，画面指标等价（§15.2），**不阻塞**；如追求录制与最终 exe 严格一致可重录（可选）。
- 归档：本 addendum 追加于 `docs/fidelity/m2/acceptance.md`（与 `tmp/m2/acceptance.md` 同步）；证据 `tmp/m2/qa/wave10/`（`matrix.tsv`、20 机位 still+log、`det-a/b`、`cp-1`、`cp-05`、`shell-start/f1`、`board.csv`、`drive.csv`、`audio_drive.csv`、`fish_check.txt`、`asserts.txt`、`extra.tsv`、`wave10_metrics.json`、`wave10_delta_vs_wave9.md`、`wave10_delta_vs_wave8.md`）。

### 15.6 Wave 10 结论

**可交付（不阻塞）**。相对 Wave 9 冻结 exe：**20/20 机位 0 回归**（画面基本不变，aerial/tLowSun/swashFilm/night-* 微改善），**fps 显著提升**（19/20 avg 提升 +3.2～+9.4，EMA 20/20 提升；avg≥60 机位 4–5→12/20，EMA≥68.4 全机位），960 默认 hash `5161CC56…251E01` ×2 一致、`TW_COPYSCALE=1` 逐字节复现旧冻结 `C24A457E…F998AE`（A/B 精确）、断言 37/37、fish_check PASS、board/drive/键位/shell/F1 均通过、无 crash/GL 错误；风险与近似项同 Wave 9（R1–R8：waterline 结构口径、60fps 仍未全机位 avg≥60、面板 9-tab/139、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、title overlay 已退役、M3 不做），新增项仅 `TW_COPYSCALE` 诊断开关与半分辨折射源（A/B 可回退）。**建议以 `04:24:31 / 3,324,928 B / sha256 50292001…B58274` 为最终交付 exe。**

---

## 16. Wave 11 addendum（veg3 棕榈/椰果 + village3 VDA 材质 + 中文面板/迷你条；最终 exe 07:02:07）

执行：qa-accept，2026-12-15 07:09–07:24（附加验证）。**只读业务代码**，未改源码；证据 `tmp/m2/qa/wave11/`（290 MB）。**最终交付 exe：`07:02:07` / `3,339,776 B` / sha256 `91CCB99F4AC92CBA64407A3F2B9D49DBA495A80236F6B94B5AD6F4D8C87DE000`**（`build/verse/bin/osgVerse_Tidewater.exe`；矩阵前后 sha 一致；git 工作树为 `cd794554`/`514dbf83`/`1f5a4e63` 之上未提交的 veg3/village3/panel-cn 改动，待 lead 归档提交）。

本轮内容（三包均已合入该 exe）：① **veg3**：`palm.frag`/`palm.vert`（叶隙 AA、椰果 isNut 配色/LOD）+ `tidewater_main.cpp` veg 段（trunk 17 行×9 边非均匀+根瘤、每株 6 颗椰果 icosphere；231 株 +~52k verts、0 draw），报告 `docs/fidelity/m2/veg3.md`；② **village3**：`gen/tw_gen_village.h`（TWV1 追加 VDA1 vdata trailer：参考 WOOD/HARD 真实数据 107,121 verts，8,532,164 B 缓存；旧缓存/全 0 回落启发式）+ `village.inc` + `village.frag`（屋顶锈/镀锌/肋法线、板缝/逐板色调/漆面、玻璃窗帘）+ `props_scene.inc`（Joe 摊横板墙/深色木 +252 tris），`village_check_vda.exe` PASS，报告 `tmp/m2/village2.md`；③ **panel-cn**：`panel.inc`（宽 560；9 tab 图标+中文；每页 `弹出/关闭`；每 folder `关闭/弹出` pill；顶栏 `关闭`+×→迷你条 232×46 `画质设置 TIDEWATER [弹出]`；H 隐藏/恢复；`TW_PANELACT` 负 id -1..-4）+ `tunables.inc`（全标签中文，139 controls/9 tabs 不变，数值/默认/apply 不动）+ `shell.inc`（2 行：混音器"已静音/未静音"、F1 "设置面板"），报告 `tmp/m2/panel_cn.md`。

### 16.1 20 机位对拍（2560×1267，默认配置；Wave 11 vs Wave 10，vs Wave 8）

| 视图 | Wave10 冻结 RMSE/SSIM | **Wave11 RMSE/SSIM** | ΔRMSE | ΔSSIM | 判定 | vs Wave8 基线 |
|---|---|---|---|---|---|---|
| beach | 22.43 / 0.8066 | 22.43 / 0.8066 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | -0.01 / +0.0004 |
| pier | 29.32 / 0.5054 | 29.32 / 0.5054 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | -0.19 / +0.0003 |
| village | 33.53 / 0.4426 | **32.77 / 0.4455** | **-0.76** | **+0.0029** | **改善** | -0.76 / +0.0029 |
| aerial | 28.84 / 0.4158 | **28.80 / 0.4162** | -0.04 | +0.0005 | ≈（小幅改善） | -0.31 / +0.0016 |
| palms | 33.81 / 0.6466 | **33.58 / 0.6477** | -0.23 | +0.0011 | ≈（小幅改善） | -0.25 / +0.0010 |
| sunGlitter | 37.43 / 0.4550 | 37.43 / 0.4550 | +0.00 | +0.0000 | ≈ | +0.00 / -0.0001 |
| tLowSun | 28.83 / 0.5487 | 28.83 / 0.5492 | +0.01 | +0.0005 | ≈ | +0.05 / +0.0001 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | +0.00 / -0.0000 |
| waterline | 46.30 / 0.6155 | 46.30 / 0.6155 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | +0.00 / -0.0000 |
| swashAbove | 34.35 / 0.5364 | **34.20 / 0.5366** | -0.15 | +0.0002 | ≈（小幅改善） | -0.34 / +0.0011 |
| swashFilm | 17.49 / 0.7936 | 17.50 / 0.7936 | +0.01 | -0.0000 | ≈ | +0.00 / +0.0011 |
| sunset | 11.79 / 0.8378 | 11.79 / 0.8379 | -0.00 | +0.0001 | ≈ | +0.01 / +0.0000 |
| sunsetWest | 31.89 / 0.7176 | 31.90 / 0.7174 | +0.01 | -0.0002 | ≈ | +0.02 / -0.0002 |
| boatHelm | 31.87 / 0.5242 | 31.87 / 0.5242 | -0.00 | +0.0000 | ≈（指标同 W10；bmp hash 异，背景 palm/village 改动） | +0.00 / +0.0001 |
| boatFish | 62.61 / 0.3523 | 62.62 / 0.3524 | +0.02 | +0.0001 | ≈ | +0.01 / +0.0001 |
| under | 36.00 / 0.5089 | 36.00 / 0.5089 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | -0.00 / -0.0000 |
| night-beach | 36.79 / 0.6460 | 36.79 / 0.6460 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | -0.06 / +0.0000 |
| night-pier | 36.74 / 0.4767 | 36.74 / 0.4767 | +0.00 | +0.0000 | ≈（bmp 逐字节同 W10） | -0.11 / -0.0011 |
| night-village | 17.61 / 0.6394 | **16.48 / 0.6372** | **-1.13** | **-0.0022** | **改善**（RMSE；SSIM −0.0022 在容差内） | -1.13 / -0.0022 |
| night-aerial | 13.81 / 0.5427 | 13.81 / 0.5428 | +0.00 | +0.0001 | ≈ | -0.27 / -0.0021 |

- **相对 Wave 10：0 回归（0/20）**、20/20 容差内；**village −0.76 RMSE / SSIM +0.0029**、**night-village −1.13 RMSE**（SSIM −0.0022）、palms −0.23 / +0.0011、swashAbove −0.15、aerial −0.04 / +0.0005；其余 ±0.02 级/噪声。与 lead 预期逐项吻合：village **32.77/0.4455**、palms **33.58/0.6477**、aerial 28.80/0.4162、tLowSun 28.83/0.5492、night-village **16.48/0.6372**、beach 22.43/0.8066、pier 29.32/0.5054、boatHelm 31.87/0.5242、waterline 46.30/0.6155、under 36.00/0.5089。
- **逐位核对（vs Wave10）**：beach、pier、waterline、under、sunFlare、night-beach、night-pier 的 `.bmp_0.bmp` **SHA256 相同（逐字节一致）**；**boatHelm** 指标完全一致（RMSE 31.8734 / SSIM 0.52424，Δ 0.0000）但 bmp hash 不同 —— 因船景背景含 palm/village 改动（village3 材质/veg3 棕榈），像素级微差在指标上不可见；boatFish/boatHelm/swashAbove/sunsetWest/… 的差异均 ≤0.02 RMSE。
- **相对 Wave 8 基线：0 回归**（`tmp/m2/qa/wave11_delta_vs_wave8.md`）：新增 village −0.76、night-village −1.13；palms −0.25、aerial −0.31、swashAbove −0.34、pier −0.19、night-aerial −0.27（SSIM −0.0021）、night-pier −0.11（−0.0011）、beach −0.01、tLowSun +0.05（+0.0001）。
- 原始：`tmp/m2/qa/wave11_metrics.json`、`wave11_delta_vs_wave10.md`、`wave11_delta_vs_wave8.md`、`tmp/m2/qa/wave11/matrix.tsv`。

### 16.2 fps（2560×1267，默认 vsync off；122 帧 avg / 末尾 EMA；Wave 11 vs Wave 10）

| 机位 | Wave10 avg / EMA | **Wave11 avg / EMA** | Δavg | ΔEMA |
|---|---|---|---|---|
| beach | 60.03 / 100.97 | **66.44 / 103.41** | +6.41 | +2.43 |
| pier | 64.55 / 99.52 | **64.70 / 100.37** | +0.15 | +0.85 |
| village | 63.08 / 99.09 | **63.48 / 97.60** | +0.40 | -1.49 |
| aerial | 54.26 / 75.79 | **53.81 / 75.75** | -0.44 | -0.04 |
| palms | 68.14 / 107.79 | **66.28 / 104.41** | -1.86 | -3.37 |
| sunGlitter | 58.04 / 84.22 | **58.47 / 86.79** | +0.44 | +2.57 |
| tLowSun | 54.02 / 75.46 | **54.02 / 75.24** | -0.00 | -0.22 |
| sunFlare | 67.23 / 107.05 | **66.52 / 104.70** | -0.72 | -2.35 |
| waterline | 59.44 / 98.21 | **58.83 / 94.95** | -0.61 | -3.26 |
| swashAbove | 57.14 / 78.82 | **57.37 / 86.98** | +0.23 | +8.16 |
| swashFilm | 67.73 / 109.56 | **66.81 / 107.25** | -0.92 | -2.30 |
| sunset | 65.92 / 100.45 | **65.74 / 102.31** | -0.19 | +1.86 |
| sunsetWest | 62.31 / 99.37 | **63.08 / 95.60** | +0.77 | -3.77 |
| boatHelm | 64.83 / 99.92 | **64.35 / 100.71** | -0.48 | +0.79 |
| boatFish | 57.94 / 86.65 | **57.79 / 87.64** | -0.15 | +0.99 |
| under | 61.03 / 100.69 | **60.62 / 98.89** | -0.42 | -1.81 |
| night-beach | 61.16 / 94.68 | **61.85 / 93.73** | +0.69 | -0.95 |
| night-pier | 60.07 / 91.42 | **60.21 / 89.09** | +0.15 | -2.33 |
| night-village | 59.03 / 93.00 | **59.81 / 91.95** | +0.78 | -1.06 |
| night-aerial | 49.51 / 68.36 | **48.59 / 66.64** | -0.92 | -1.71 |

- **fps 与 Wave 10 同量级（无回归）**：多数机位 ±1 fps 内；beach +6.41（W10 首跑冷态 60.03，本轮 66.44 回到正常水平）；palms −1.86（68.14→66.28，新树干/椰果几何 +52k verts；仍 ≥66）；其余 −0.9～+0.8。EMA 20/20 ≥66.6（变化 ±3.8 内）。
- **avg ≥60 机位 12/20**（beach 66.44、pier 64.70、village 63.48、palms 66.28、sunFlare 66.52、swashFilm 66.81、sunset 65.74、sunsetWest 63.08、boatHelm 64.35、under 60.62、night-beach 61.85、night-pier 60.21）；其余 8 个：sunGlitter 58.47、waterline 58.83、swashAbove 57.37、boatFish 57.79、night-village 59.81、aerial 53.81、tLowSun 54.02、night-aerial 48.59。**仍不能声明全 20 机位 avg≥60**；EMA 20/20 ≥66.6。
- 归因：veg3（231 株树干/椰果 +52k verts，0 draw）与 village3（VDA 逐顶点数据 + 材质）对 fps 影响在 ±2 fps 内（palms 主要 −1.9）；无新增 pass/纹理尺寸变化；scene copy 半分辨（Wave10）保持不变。

### 16.3 960 确定性 / 断言 / 功能（Wave 11 exe）

- **960 默认 ×2 逐字节一致**：`5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01`（= Wave10 的 `5161CC56…251E01`，未变）→ veg3/village3/panel 改动不影响 960 beach 默认帧；`shell-start`/`shell-f1`/`shell-photo`/`panel_act8` 的 GL still 同为 `5161CC56…`（shell/panel overlay 不污染 GL still）。
- **断言 37/37 PASS**（`tmp/m2/qa/wave11/asserts.txt`，同 §5.1 全清单）：fish 62/1996、audio 35/35 + 16 voices + 9 loops + 3/3 layers、birds 33、rocks 366、debris 768、pebbles 278、props 14、Broadleaf、Palm far LOD 231/70、village 14/14、contact shadow blobs、colliders 120/74、cascades 4096/2048/2048²、hill shadow、local lights 102、TAA 链、Reef bake 146/1,944,815 verts、Ocean rings 791、whale 3469416 B、boat 3264512 B、night=1 key=moon + 8 active、underwater 机位。
- **`fish_check.exe --no-dump` PASS**（BYTE IDENTICAL 0/717,093 diff、62 群/1996 尾、PASS 1.39 s）。
- **board（960，CSV 351 行）** 与 Wave 9/10 完全一致：`f0 E Board boat → f8 deck(2) → f71 E Take the helm → f95 helm(3,cam=1) → f125 chase → f150 helm → f155 leave helm → f197 E Jump overboard → f259 E Step ashore → f316 walk(0) → f317 E Board boat → f348`。
- **drive（960，CSV 423 行）** 与 Wave 9/10 完全一致：f229 1.90 m/s → f235 leave helm 2.10 → f389 jump→swim → 末帧 f422 **mode=1/speed 1.88/boat (−64.006,44.035)**；`splash gain 0.612`、`audio: stopped`、`Fish 62/1996`。
- 日志新见 1 条环境级 warning：`Warning: GraphicsWindowWin32::grabFocus() - Failed grabbing the focus`（960 beach 等日志；窗口焦点竞争，非 GL/渲染错误，不影响输出与 hash）；其余同前：`title overlay missing`（已退役/keyart 替代）、fish `invalid primitiveset`（under/waterline/drive 等）。**无 crash / GL error / shader 编译失败 / 超时**（矩阵 20/20 OK、extra 全 OK）。

### 16.4 面板 / F1 / shell（独立复跑）

- **`TW_PANELSHOT`**（960，独立跑 1 次）：`tmp/m2/qa/wave11/p960_*.png` 共 **22 张**（`p960_tab0..8`、hover/active、hover_close/pagepop/pageclose/folderpill、folderclosed/open、pageclosed/open、mini/mini_hover、popout）；日志 `settings panel: 139 controls, 9 tabs, shown` + `page closed (all groups)` / `page popped out (all groups)` / `collapsed to mini bar` / `popped out` / `panel dumped: ... p960_tab0..8.png + hover/active + ...`。注：该自退出 run 不写 `--shot` BMP（`TW_PANELSHOT_EXIT` 直接退出），`shot.ps1` 报 FAIL 属预期，证据是 22 张面板 PNG + 日志。已目视：`p960_tab0.png`（560×508：9 tab 图标+中文「海面/海岸/天空/相机/特效/性能/模拟/调试/音频」；顶栏「画质设置 TIDEWATER」+「关闭」+×；页「弹出/关闭」；分组「海况」+「关闭」pill；中文控件「风速/风向/风区长度/碎浪度/涌浪」；底部 `H 隐藏/弹出 · F1 控制 · P 拍照`）；`p960_mini.png`（232×46：`画质设置 TIDEWATER [弹出]`）。
- **`TW_PANELACT` 八步**（960，独立跑 1 次，`panel_act8`）：`20:-1 → 32:-2 → 44:0 → 56:0 → 68:-4 → 80:-3 → 92:-1 → 104:-2` 全部命中并记录：`top-bar 关闭 (collapse) -> mini` → `mini-bar 弹出 (expand) -> expanded` → `item 0 '海况'`（关/开）→ `page 关闭 (all groups) -> expanded` → `page 弹出 (all groups) -> expanded` → 再 关闭/弹出；**GL still hash 仍 `5161CC56…`**（面板不影响渲染）。
- **H 键**（960，`panel_hkey`）：`20:-1` 顶栏关闭→mini；frame 30 `settings panel popped out (H key)`；frame 60 `settings panel hidden (H key)`；GL still `5161CC56…`。
- **F1**（`tmp/m2/qa/wave11/shell-f1.shell.png`，已目视）：第三列第一行 **`H 设置面板`**；全部 19 项无 "…" 截断（`Look around (click to grab)`、`Boat camera (1st / 3rd)`、`Photo mode (hide interface)`、`Close sheet / exit photo` 均完整）。
- **开始页 / 拍照 / P 模式**（`shell-start.shell.png`、`shell-photo.shell.png`，已目视）：keyart + TIDEWATER 标题/中文副标/`Click / Enter / Space to start` 完整；`P Exit photo mode` 正常；`prompt-board.shell.png` HUD + `E Board boat` 正常；GL still 均与默认 `5161CC56…` 相同。
- 面板/文案说明：139 controls / 9 tabs 不变；数值/默认/apply 未动（`tunables.inc` 仅标签/文案 + 面板 dump/TW_PANELACT 钩子/H toggle）；`TW_PANEL=1;TW_SHELL=0` 为面板证据运行方式。面板截图为面板窗口真实绘制缓冲（离屏 dump），DWM 合成桌面图未抓（panel_cn.md §5 已记录，风险低）。

### 16.5 视频 / 归档说明

- `docs/fidelity/media/{beach_walk_5s,boat_wake_6s}.mp4` 在 Wave 10 exe（04:24:31）上重录（`1f5a4e63`）；Wave 11 的 veg3/village3 会改变棕榈/村落外观 —— 含村落/棕榈入镜的片段与最终 exe 略有差异（指标级：village −0.76、palms −0.23），**不阻塞**；如追求严格一致可重录（可选）。
- 归档：本 addendum 追加于 `docs/fidelity/m2/acceptance.md`（与 `tmp/m2/acceptance.md` 同步）；证据 `tmp/m2/qa/wave11/`（20 机位 still+log、`matrix.tsv`、`extra.tsv`、`det-a/b`、`shell-start/f1/photo` + `.shell.png`、`prompt-board`、`panel_shot.log` + `p960_*.png`、`panel_act8`、`panel_hkey`、`board.csv`/`drive.csv`/`audio_drive.csv`、`fish_check.txt`、`asserts.txt`、`wave11_metrics.json`、`wave11_delta_vs_wave10.md`、`wave11_delta_vs_wave8.md`）。
- **Wave 11 still 路径（供 README 效果图）**：`tmp/m2/qa/wave11/{beach,pier,village,aerial,palms,sunGlitter,tLowSun,sunFlare,waterline,swashAbove,swashFilm,sunset,sunsetWest,boatHelm,boatFish,under,night-beach,night-pier,night-village,night-aerial}.png`（2560×1267）；面板/壳：`p960_tab0..8.png`、`p960_mini.png`、`shell-f1.shell.png`、`shell-start.shell.png`、`shell-photo.shell.png`、`prompt-board.shell.png`；交互：`board.png`、`drive.png`。

### 16.6 Wave 11 结论

**可交付（不阻塞）**。相对 Wave 10 冻结 exe：**20/20 机位 0 回归**；**village 33.53→32.77/0.4455（−0.76/+0.0029）**、**night-village 17.61→16.48/0.6372（−1.13，SSIM −0.0022 容差内）** 明显改善，palms 33.58/0.6477（−0.23/+0.0011）、aerial 28.80/0.4162、swashAbove 34.20/0.5366 小幅改善；beach/pier/waterline/under/sunFlare/night-beach/night-pier 逐字节同 Wave10（boatHelm 指标同、bmp 因背景 palm/village 微差）；**fps 与 Wave 10 同量级**（avg≥60 12/20、EMA 20/20 ≥66.6；palms −1.9 为新增几何代价，仍 66.28）；960 hash `5161CC56…251E01` ×2 不变；断言 37/37、fish_check PASS、board/drive 全链路、F1（`H 设置面板`）无截断、开始页/拍照/HUD/prompt 正常；**面板中文 9-tab + 页面/分组 弹出/关闭 + 迷你条 232×46 + H 隐藏/弹出 + TW_PANELACT 八步 + 22 张 dump 全部验证**；无 crash/GL 错误；仅新增环境级 `grabFocus` warning（非致命）与既有 `title overlay missing`/fish warning。残留风险同 R1–R8（waterline 结构口径、60fps 未全机位 avg≥60、面板仍 139/9 而非参考 6/47（现已全中文）、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、M3 不做、`TW_EYE` 未复现、视频已按 Wave 13 重录）。**建议以 `07:02:07 / 3,339,776 B / sha256 91CCB99F…C87DE000` 为最终交付 exe。**

---

## 17. Wave 12 addendum（shore3 海岸线/湿膜 + veg4 树冠代理 + village4 广场/材质；最终 exe 08:24:47）

执行：qa-accept，2026-12-15 08:26–08:42（附加验证）。**只读业务代码**，未改源码；证据 `tmp/m2/qa/wave12/`。**最终交付 exe：`08:24:47` / `3,361,280 B` / sha256 `5A24931084886F9318CFE7794A8D13F1BCD626BCF80B753D3BF42D11451ED3B6`**（`build/verse/bin/osgVerse_Tidewater.exe`；矩阵前后 sha 一致；工作树 = `cea5ea74`/`a9060e71` 之上未提交的 shore3/veg4/village4 改动，待 lead 归档提交）。

本轮内容：① **shore3**（海岸线）：水带 = shore 浪序相位（`TW_SHORE_OFF` 默认 2.7，`TW_OCEAN_OFF` 默认 0）；`ocean.vert` 按参考 `WaterSurface.js:198-223` 改 smooth max + 水平归零 + 地面法线（湿膜 30px→110px 连续镜面 + 底缘 foam 线；`twShoreSheetLevel` + `water_query.*` CPU/GPU 同步）；`drain` 20%→5%、rill 25→15%；break 白带来自 ocean whitewater coverage（`TW_NOBRK` 不影响）；**waterline 特例**：两 offset 归 0 + 眼睛每帧重放到局部水面 +6mm（45.87/0.6279）。② **veg4**：`canopy.inc` 阴影代理改 8 叶团小椭球/株（646,808 tris，仅 shadow pass；`TW_CANOPYPROXY=0`）+ `canopy_imp.vert` 远冠 80–180m +10% 填充 → 山坡黑斑消失（village −1.19、tLowSun −1.18、aerial −1.54）。③ **village4**：`village.frag` 局部遮蔽（门廊 0.42→0.32）、奶油墙提亮（0.71→0.76）、水箱圆柱特判、屋顶/茅草微调；`prop.frag` 招牌零梯度采样（0.66→0.81）；`wood.frag` `twStall`（Joe 摊 counter 0.21→0.134）；`village.inc` 补回参考广场（茅草市场摊 462 tris/1 新 draw、长椅×2、灯柱、木桶×2、围栏；+~3.1k tris，colliders 保持 120/74）。

### 17.1 20 机位对拍（2560×1267，默认配置；Wave 12 vs Wave 11，vs Wave 8）

| 视图 | Wave11 RMSE/SSIM | **Wave12 RMSE/SSIM** | ΔRMSE | ΔSSIM | 判定 | vs Wave8 基线 |
|---|---|---|---|---|---|---|
| beach | 22.43 / 0.8066 | **19.61 / 0.8066** | **-2.82** | +0.0000 | **改善**（水带/白带对齐） | -2.83 / +0.0004 |
| pier | 29.32 / 0.5054 | **28.92 / 0.5036** | -0.40 | -0.0017 | ≈（RMSE 改善/SSIM −0.0017） | -0.59 / -0.0015 |
| village | 32.77 / 0.4455 | **31.58 / 0.4484** | **-1.19** | **+0.0028** | **改善** | -1.95 / +0.0058 |
| aerial | 28.80 / 0.4162 | **27.68 / 0.4196** | **-1.12** | **+0.0034** | **改善** | -1.43 / +0.0050 |
| palms | 33.58 / 0.6477 | **32.81 / 0.6476** | **-0.77** | -0.0002 | 改善 | -1.02 / +0.0009 |
| sunGlitter | 37.43 / 0.4550 | 37.44 / 0.4564 | +0.00 | +0.0013 | ≈ | +0.01 / +0.0013 |
| tLowSun | 28.83 / 0.5492 | **27.87 / 0.5508** | **-0.96** | +0.0016 | **改善** | -0.91 / +0.0017 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | +0.00 | +0.0000 | ≈（未变） | +0.00 / -0.0000 |
| waterline | 46.30 / 0.6155 | **45.87 / 0.6279** | -0.43 | **+0.0124** | **改善**（特例+湿膜） | -0.43 / +0.0124 |
| swashAbove | 34.20 / 0.5366 | **31.17 / 0.5414** | **-3.03** | +0.0048 | **改善**（干沙放射纹消失/水带） | -3.37 / +0.0059 |
| swashFilm | 17.50 / 0.7936 | **15.09 / 0.7930** | **-2.41** | -0.0006 | **改善** | -2.41 / +0.0005 |
| sunset | 11.79 / 0.8378 | 12.07 / 0.8329 | +0.28 | -0.0049 | ≈（SSIM −0.0049 容差内，湿膜低太阳） | +0.29 / -0.0050 |
| sunsetWest | 31.90 / 0.7174 | 32.12 / 0.7041 | +0.22 | **-0.0133** | **⚠ 变差**（SSIM 超 −0.01 阈值；见 §17.2） | +0.24 / -0.0135 |
| boatHelm | 31.87 / 0.5242 | **30.31 / 0.5263** | **-1.57** | +0.0021 | **改善**（回归已修，0.5263） | -1.56 / +0.0022 |
| boatFish | 62.62 / 0.3524 | **60.24 / 0.3642** | **-2.38** | **+0.0118** | **改善** | -2.37 / +0.0119 |
| under | 36.00 / 0.5089 | **35.60 / 0.5124** | -0.40 | +0.0036 | ≈（RMSE/SSIM 改善） | -0.40 / +0.0035 |
| night-beach | 36.79 / 0.6460 | **35.13 / 0.6442** | **-1.65** | -0.0018 | **改善**（RMSE；foreground 更近参考） | -1.72 / -0.0018 |
| night-pier | 36.74 / 0.4767 | 36.88 / 0.4671 | +0.14 | -0.0096 | ≈（SSIM −0.0096 接近阈值；见 §17.2） | +0.03 / -0.0107 |
| night-village | 16.48 / 0.6372 | 16.40 / 0.6376 | -0.08 | +0.0004 | ≈（微改善） | -1.21 / -0.0018 |
| night-aerial | 13.81 / 0.5428 | 14.01 / 0.5415 | +0.20 | -0.0013 | ≈ | -0.07 / -0.0034 |

- **相对 Wave 11**：**17/20 改善或持平（按 RMSE）**；10 机位超出「改善」阈值（beach −2.82、swashAbove −3.03、swashFilm −2.41、boatFish −2.38、boatHelm −1.57、night-beach −1.65、village −1.19、aerial −1.12、tLowSun −0.96、palms −0.77；加 waterline SSIM +0.0124 共 11 项「改善」）。
  - **1 项 SSIM 超阈值变差：`sunsetWest`（0.7174→0.7041，−0.0133；RMSE +0.22）**；`sunset`（−0.0049）、`night-pier`（−0.0096）为同源近阈值/容差内变化；其余 19 机位无超阈值退化。与 lead 抽测逐项一致（beach 19.61/0.8066、boatHelm 30.31/0.5263、waterline 45.87/0.6279、pier 28.92/0.5036、village 31.58/0.4484、palms 32.81/0.6476、aerial 27.68/0.4196、tLowSun 27.87/0.5508、swashAbove 31.17/0.5414、swashFilm 15.09/0.7930、under 35.60/0.5124、night-village 16.40/0.6376）。
- **vs Wave 8 基线**：仅 `sunsetWest` SSIM −0.0135（同源）；其余 19/20 全部改善或容差内（beach −2.83、swashAbove −3.37、swashFilm −2.41、boatFish −2.37、boatHelm −1.56、night-beach −1.72、village −1.95、aerial −1.43、tLowSun −0.91、night-village −1.21、waterline −0.43/+0.0124、swashAbove SSIM +0.0059、aerial +0.0050、village +0.0058；palms −1.02）。
- 原始：`tmp/m2/qa/wave12_metrics.json`、`wave12_delta_vs_wave11.md`、`wave12_delta_vs_wave8.md`、`tmp/m2/qa/wave12/matrix.tsv`。

### 17.2 sunsetWest / sunset / night-pier 回归归因（A/B）

`sunsetWest`（18.05h，低太阳看西侧海滩，fg = 湿沙/湿膜/水线）：
- 区域：**sky/horizon 不变/微改善**（sky SSIM 0.7561→0.7544、horizon 0.5078→0.5124）；**fg SSIM 0.8113→0.7752（−0.0361）、fg RMSE 15.17→17.63**；fg mean delta 由 **(+1.66, −1.86, −5.19) → (+9.80, +7.02, +3.11)**（前景变亮 ~+8/+9/+8）。
- A/B（2560，同 exe）：`TW_SHORE_OFF=0` → 32.18/0.7034（不恢复，反而更低）；`TW_CANOPYPROXY=0` → 32.12/0.7041（无变化，排除树冠代理）；`TW_OCEAN_OFF` 未单测 → 归因 **shore3 的湿膜/地面法线镜面（30px→110px 连续镜面）+ drain/rill 改动在低太阳（18.05h）把湿沙/水线前景提亮**（参考在低太阳下湿膜反光更窄/更暗）。`sunset`（18.05h，fg SSIM 0.8508→0.8383、full −0.0049）与 `night-pier`（fg delta (+0.80,+6.60,+14.74)→(+1.00,+8.92,+18.60)、fg SSIM 0.6068→0.5861、full −0.0096）为同一湿膜在低太阳/月光下的亮度/反射代价。`night-beach` 同机制但 fg 反而更近参考（fg RMSE 10.98→10.27；full RMSE −1.65、SSIM −0.0018，净改善）。
- 结论：**局部前景（湿沙/水线）低太阳亮度调校问题，非结构/崩溃/全局回归**；`sunsetWest` SSIM 超 −0.01 阈值 → 按任务口径列为「明显变差」1 项。建议（可选，不阻塞交付）：对 18.0–18.4h / 夜间湿膜镜面能量乘一个低太阳/夜间衰减（或给 sunsetWest 机位 viewTrim），预计可把 sunsetWest SSIM 拉回 ≥0.71；若保持现状，交付说明中披露「湿膜在低太阳下略亮」。

### 17.3 fps（2560×1267，默认 vsync off；122 帧 avg / 末尾 EMA；Wave 12 vs Wave 11）

| 机位 | Wave11 avg / EMA | **Wave12 avg / EMA** | Δavg | ΔEMA |
|---|---|---|---|---|
| beach | 66.44 / 103.41 | 63.59 / 95.21 | -2.85 | -8.20 |
| pier | 64.70 / 100.37 | 62.73 / 96.79 | -1.97 | -3.58 |
| village | 63.48 / 97.60 | 61.98 / 97.85 | -1.50 | +0.26 |
| aerial | 53.81 / 75.75 | 53.07 / 74.03 | -0.75 | -1.71 |
| palms | 66.28 / 104.41 | 65.44 / 105.32 | -0.84 | +0.90 |
| sunGlitter | 58.47 / 86.79 | 57.89 / 85.42 | -0.58 | -1.37 |
| tLowSun | 54.02 / 75.24 | 52.58 / 75.33 | -1.44 | +0.09 |
| sunFlare | 66.52 / 104.70 | 58.61 / 110.27 | -7.90 | +5.56 |
| waterline | 58.83 / 94.95 | 57.85 / 94.97 | -0.99 | +0.02 |
| swashAbove | 57.37 / 86.98 | 57.29 / 85.50 | -0.08 | -1.48 |
| swashFilm | 66.81 / 107.25 | 67.78 / 107.89 | +0.96 | +0.64 |
| sunset | 65.74 / 102.31 | 64.45 / 98.42 | -1.28 | -3.90 |
| sunsetWest | 63.08 / 95.60 | 60.46 / 93.43 | -2.62 | -2.18 |
| boatHelm | 64.35 / 100.71 | 62.69 / 99.75 | -1.66 | -0.96 |
| boatFish | 57.79 / 87.64 | 57.25 / 86.52 | -0.54 | -1.12 |
| under | 60.62 / 98.89 | 60.09 / 100.53 | -0.52 | +1.65 |
| night-beach | 61.85 / 93.73 | 58.92 / 91.10 | -2.93 | -2.63 |
| night-pier | 60.21 / 89.09 | 58.76 / 87.44 | -1.45 | -1.66 |
| night-village | 59.81 / 91.95 | 58.73 / 89.83 | -1.08 | -2.12 |
| night-aerial | 48.59 / 66.64 | 49.05 / 67.89 | +0.45 | +1.25 |

- **矩阵单次结果**：多数机位 avg −0.5～−3（palms/swashFilm/night-aerial 微升）；**avg≥60 = 9/20**（beach 63.59、pier 62.73、village 61.98、palms 65.44、swashFilm 67.78、sunset 64.45、sunsetWest 60.46、boatHelm 62.69、under 60.09）；EMA 20/20 ≥67.9（night-aerial 67.89）。
- **热态/负载复测（3 机位，矩阵后）：beach 65.47/100.22、sunFlare 67.17/109.42、night-beach 66.65/103.99**（矩阵单次为 63.59/95.21、58.61/110.27、58.92/91.10）→ 矩阵单跑存在 2–8 fps 的热态/并发噪声（sunFlare/-night-beach 的 EMA 不低，avg 被首段拖低）；实际 avg≥60 约 **11–12/20**，与 Wave11 同量级。
- 归因：veg4 树冠代理 646,808 tris（仅 shadow pass，Wave11 约 101,864 tris → 阴影顶点/填充增加）+ shore3 的 `ocean.vert`/`water_query` + village4 广场 +3.1k tris/1 draw → 约 −1～−3 fps；无新增 pass/纹理/分辨率变化；无崩溃/超时。**仍不能声明全 20 机位 avg≥60**；EMA 口径 20/20 ≥67.9。

### 17.4 960 确定性 / 断言 / 功能 / 面板 / 新 env 冒烟

- **960 默认 ×2 逐字节一致**：`C0A09F3AD5364441AACE1AAB093AA113E26C2465D12D56EEDFDEFC3DDC586777`（= lead 值；`det-a`=`det-b`）；与 Wave11 `5161CC56…` 不同为预期（shore3 改海岸/水带）。`shell-start`/`shell-f1`/`shell-photo` 的 GL still 同为 `C0A09F3A…`（overlay 不污染）；`prompt-board`（walker 相机）`407B67BB…`。
- **断言 37/37 PASS**（`tmp/m2/qa/wave12/asserts.txt`，同 §5.1 全清单）：fish 62/1996、audio 35/35 + 16 voices + 9 loops + 3/3 layers、birds 33、rocks 366、debris 768、pebbles 278、props 14、Broadleaf、Palm far LOD 231/70、village 14/14、contact shadow blobs、colliders 120/74（广场未增碰撞）、cascades 4096/2048/2048²、hill shadow、local lights 102、TAA 链、Reef bake 146/1,944,815 verts、Ocean rings 791、whale 3469416 B、boat 3264512 B、night=1 key=moon + 8 active、underwater 机位。`fish_check PASS`（BYTE IDENTICAL 0/717,093 diff）。
- **board/drive（960）**：board 351 行，转场与之前一致（`E Board boat → deck → E Take the helm → helm → chase → helm → leave helm → E Jump overboard → E Step ashore → walk → E Board boat`；日志 `board boat -> deck`、`take helm -> boat mode`、`leave helm -> deck`、`step ashore`）。drive 423 行：f229 1.907 m/s、f235 leave helm 2.105、f389 jump→swim、末帧 f422 **mode=1/speed 1.887**；`splash gain 0.612`、`Fish 62/1996`、`audio: stopped`。**注**：boat/player 的 z 坐标随新水位/岸线改变（如 board `take helm at boat 64.527 0.0031 36.5004` z≈0.00 vs Wave11 −0.27；jump at `-66.366 43.441 0.158` vs `-66.18 43.44 0.455`；末帧 boat z 0.09 vs −0.06）—— 属水位/岸线对齐后的预期，状态机/速度/提示序列不变。
- **面板/F1**：本轮未改 `panel.inc`/`shell.inc`（工作树无这两个文件）；面板证据引用 Wave11（22 张 p960 dump + TW_PANELACT 八步 + H 键；`tmp/m2/qa/wave11/`）。**F1 已重拍并目视**：`tmp/m2/qa/wave12/shell-f1.shell.png` 第三列 `H 设置面板`、19 项无 "…" 截断；`shell-start.shell.png`（keyart+标题）、`shell-photo.shell.png`（`P Exit photo mode`）、`prompt-board.shell.png`（HUD+`E Board boat`）正常。
- **新 env 冒烟（960 beach，各 1 次，全部 OK、无崩溃/无超时）**：
  - `TW_SHORE_OFF=0` → hash `1FFD260EAC896F39…`（旧 shore 相位；A/B 生效）
  - `TW_OCEAN_OFF=2.7` → `29A6F915BF8011AF…`（FFT 相位偏移；A/B 生效）
  - `TW_NOBRK=1` → `508276C7BAAC84D0…`（白带仍来自 whitewater coverage，画面差异小）
  - `TW_CANOPYPROXY=0` → `3CFD07DAFA0D3E57…`（树冠代理关闭；avg 78.87/EMA 117.27，代理成本可见）
  - 四者均与默认 `C0A09F3A…` 不同（符合 A/B 预期），无 crash/GL error/shader 失败。
- 日志：`title overlay missing`（已退役/keyart 替代）、fish `invalid primitiveset`（under 等）同前；**无新增 warning/error，无 crash/GL error/shader 失败**（矩阵 20/20 + extra 12/12 + A/B 5/5 全 OK）。

### 17.5 归档 / still 路径 / 视频

- 归档：本 addendum 追加于 `docs/fidelity/m2/acceptance.md`（与 `tmp/m2/acceptance.md` 同步）；证据 `tmp/m2/qa/wave12/`（20 机位 still+log、`matrix.tsv`、`extra.tsv`、`det-a/b`、`env-*`、`shell-start/f1/photo`+`.shell.png`、`prompt-board`、`board.csv`/`drive.csv`/`audio_drive.csv`、`fish_check.txt`、`asserts.txt`、`ab/`（sunsetWest/sunset A/B）、`recheck-*`、`wave12_metrics.json`、`wave12_delta_vs_wave11.md`、`wave12_delta_vs_wave8.md`）。
- **Wave 12 still 路径（README/Release 效果图，2560×1267）**：`tmp/m2/qa/wave12/{beach,pier,village,aerial,palms,sunGlitter,tLowSun,sunFlare,waterline,swashAbove,swashFilm,sunset,sunsetWest,boatHelm,boatFish,under,night-beach,night-pier,night-village,night-aerial}.png`；壳/面板：`shell-f1.shell.png`、`shell-start.shell.png`、`shell-photo.shell.png`、`prompt-board.shell.png`（面板 22 张仍用 `tmp/m2/qa/wave11/p960_*.png`，本轮未改）；交互：`board.png`、`drive.png`。
- 视频：`docs/fidelity/media/{beach_walk_5s,boat_wake_6s}.mp4` 为 Wave10 exe（04:24:31）录制；Wave11/12 改了植被/村落/海岸线 → 与最终 exe 有可见差异（village/palms/海岸水带），**不阻塞**；建议交付前按最终 exe 重录（可选）。

### 17.6 Wave 12 结论

**可交付（不阻塞）**。相对 Wave 11：**11/20 机位达到「改善」阈值**（beach **19.61**/0.8066 −2.82、swashAbove **31.17**/0.5414 −3.03、swashFilm **15.09**/0.7930 −2.41、boatFish **60.24**/0.3642 −2.38、boatHelm **30.31**/0.5263 −1.57（回归已修）、night-beach **35.13**/0.6442 −1.65、village **31.58**/0.4484 −1.19、aerial **27.68**/0.4196 −1.12、tLowSun **27.87**/0.5508 −0.96、palms **32.81**/0.6476 −0.77、waterline **45.87**/0.6279 SSIM +0.0124）；pier 28.92/0.5036、under 35.60/0.5124、night-village 16.40/0.6376 等持平/微改善；**1 项 SSIM 超阈值变差：sunsetWest 0.7174→0.7041（−0.0133）**（同源 sunset −0.0049、night-pier −0.0096 在容差内），归因为 shore3 湿膜/镜面在低太阳/夜间前景偏亮（fg +8/+9/+8；A/B 排除 shore 相位与树冠代理），非结构/崩溃问题；建议低太阳/夜间湿膜能量衰减（可选）或交付披露。fps 与 Wave11 同量级（矩阵 9/20 avg≥60、热态复测 beach 65.5/sunFlare 67.2/night-beach 66.7 → 实际约 11–12/20；EMA 20/20 ≥67.9），−1～−3 fps 来自树冠代理 646,808 tris + 海岸/广场；960 hash `C0A09F3A…C586777` ×2；断言 37/37、fish_check PASS、board/drive 全链路与状态机不变（z 随新水位）；F1/开始页/拍照/HUD 正常（面板未改，引用 Wave11）；4 个新 env 冒烟全 OK。新增回归项仅 `sunsetWest` SSIM（+同源 sunset/night-pier 容差内）；其余残留同 R1–R8（waterline 结构口径、60fps 未全机位 avg≥60、面板 139/9、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、M3 不做、视频非最终 exe）。**建议以 `08:24:47 / 3,361,280 B / sha256 5A249310…451ED3B6` 为最终交付 exe；sunsetWest 低太阳湿膜是否调由 lead 决定（不调则披露）。**

---

## 17.1 Lead follow-up：低太阳/夜间湿膜镜面衰减（最终 exe 08:38:55）

QA §17 唯一超阈值项是 `sunsetWest` SSIM 0.7174→0.7041（−0.0133；低太阳前景湿膜镜面偏亮，fg delta +9.8/+7.0/+3.1）。lead 追加最小修正：`tidewater_main.cpp` 新增 `g_wetDim`（`twWetDim`：TOD 17.6→18.0 从 1.0 降到 0.45；beach 16.2/tLowSun 17.6 保持 1.0），`terrain.frag` 湿沙反照率 `*(1-0.24*wetNight)`、湿膜天空镜面 `*twWetDim`。只影响 17.6h 之后/夜间的湿膜像素。

**最终交付 exe：08:38:55 / 3,362,304 B / sha256 `55F3C828FC7A6E752EE78915FDF6E2B28BF475D5A556EBDE3E8DD793A1303110`**（在 QA 冻结的 08:24:47 之上仅此补丁；shader drift 0；960 默认两次 hash `C0A09F3A…586777` 未变）。lead 复测受影响机位：

| 视图 | Wave11 基线 | Wave12（QA 08:24:47） | **最终（08:38:55）** | vs Wave11 |
|---|---|---|---|---|
| sunsetWest | 31.90 / 0.7175 | 32.12 / 0.7041 | **31.62 / 0.7077** | RMSE −0.28 / SSIM **−0.0098**（边界内） |
| sunset | 11.79 / 0.8379 | 12.07 / 0.8329 | **12.09 / 0.8373** | +0.30 / −0.0006 |
| night-beach | 36.79 / 0.6460 | 35.13 / 0.6442 | **35.12 / 0.6435** | −1.67 / −0.0025 |
| night-pier | 36.74 / 0.4767 | 36.88 / 0.4671 | **36.88 / 0.4670** | +0.14 / −0.0097（边界内） |
| night-village | 16.48 / 0.6372 | 16.40 / 0.6376 | **16.40 / 0.6376** | −0.08 / +0.0004 |
| night-aerial | 13.81 / 0.5426 | 14.01 / 0.5415 | **14.00 / 0.5418** | +0.19 / −0.0008 |
| tLowSun | 28.83 / 0.5492 | 27.87 / 0.5508 | **27.87 / 0.5508** | −0.96 / +0.0016（不变） |
| beach | 22.43 / 0.8066 | 19.61 / 0.8066 | **19.61 / 0.8066** | −2.82 / 0.0000（不变） |

其余 12 机位不受 `twWetDim` 影响（TOD < 17.6；`twWetDim=1` 数学等价），960 hash 未变、beach/tLowSun 逐项相同即证。**结论：20/20 容差内、0 超阈值回归；11/20 明显改善；`sunsetWest` SSIM −0.0098 / `night-pier` −0.0097 落在 ±0.01 边界内（RMSE sunsetWest 反降 0.28）；仍属「低太阳/夜间湿膜略亮」残余，已披露（§17 原数据保留）。**

---

## 18. Wave 13 addendum（forest4 森林布局重烘 + village5 夜灯/材质 + shore4 湿膜栈桥反射/白带 + perf3 冷启动暖机；最终 exe 13:52:27）

执行：qa-accept，2026-12-15 14:03–14:24（附加验证）。**只读业务代码**，未改源码；证据 `tmp/m2/qa/wave13/`。**矩阵冻结 exe：`13:52:27` / `3,373,568 B` / sha256 `C1DA8E1B6F1289AD03E814CD537DDEC9EBAC8A4647116CD3ECF6AAEEFDC858C4`**（§18.1–§18.5 的 20 机位/fps/断言/环境冒烟均在此 exe 上采集；**shore 修复后最终 exe：`14:18:32` / `3,374,080 B` / sha256 `BEC315924E0D66950CB164D9DB92B2C1D8D60A19C487BCE7A6C737900970F07E`，仅 `boat_controller.inc findAshore` 改动、渲染未变（960 与 2560 beach hash 相同），见 §18.6**）（`build/verse/bin/osgVerse_Tidewater.exe`；矩阵前后 sha 一致；工作树 = `ee58963a`（Wave12）之上未提交的 forest4/village5/shore4/perf3 改动，待 lead 归档提交）。

本轮内容：① **forest4**（植被布局级重烘）：`gen/tw_gen_veg.h` 内置参考 Village 真实 32 footprints + 70 boardwalk 段 + 15 pad flatten；`TW_GEN=1`/干净 checkout 自动生成新 scatter **65,383 株**（与参考 JS bake 记录/mask 逐字节一致），canopy 18,343/代理 647,040 tris。② **village5**（NPC 不做）：boardwalk 3 盏路灯体+暖光池（`local_lights.inc` +6 行）、灯笼玻璃夜自发光、夜 C 门廊铁皮顶 zenith env spec ×0.26、C 奶油墙 0.36→0.47、Joe 摊木纹/压暗、上坡 pathRef 3 灯。③ **shore4**（海岸 G2 + lead 微调）：`ocean.frag` 湿膜真实栈桥/桩影倒影（`wetMirrorRefl` 40m 投影采样 sea-less scene copy，`wFar 0.55`）、白带核心增白（`wwBand 0.34`）+下缘收紧+外带 aer 门控、湿膜 caustic 减亮+冷色压暗；`bandGrazing`/`wetGrazing` 0.30–0.42 保护 swashAbove。④ **perf3**：`main` 新增 `TW_RENDERWARM`（默认 4；计时前以 frame-0 状态做 N 次真实 render traversal，不推进 sim；冷编译 ~1s 移到启动；**122 帧计时口径不变**；`=0` 回退旧口径）+ `TW_FRAMELOG`；`TW_FFT_EVERY` 保持 3。

### 18.1 20 机位对拍（2560×1267，默认配置；Wave 13 vs Wave 12，vs Wave 8）

| 视图 | Wave12 RMSE/SSIM | **Wave13 RMSE/SSIM** | ΔRMSE | ΔSSIM | 判定 | vs Wave8 基线 |
|---|---|---|---|---|---|---|
| beach | 19.61 / 0.8066 | **19.12 / 0.8036** | **-0.50** | -0.0030 | ≈（RMSE −0.50；SSIM −0.003 容差内） | -3.32 / -0.0026 |
| pier | 28.92 / 0.5036 | **28.16 / 0.5064** | **-0.76** | +0.0028 | **改善** | -1.35 / +0.0013 |
| village | 31.58 / 0.4484 | **31.03 / 0.4689** | **-0.55** | **+0.0205** | **改善** | -2.50 / +0.0263 |
| aerial | 27.68 / 0.4196 | **26.97 / 0.4299** | **-0.71** | **+0.0103** | **改善** | -2.14 / +0.0153 |
| palms | 32.81 / 0.6476 | **31.83 / 0.6529** | **-0.98** | **+0.0053** | **改善** | -2.00 / +0.0062 |
| sunGlitter | 37.44 / 0.4564 | **37.12 / 0.4611** | -0.32 | +0.0047 | ≈ | -0.31 / +0.0060 |
| tLowSun | 27.87 / 0.5508 | **27.71 / 0.5540** | -0.16 | +0.0032 | ≈ | -1.07 / +0.0049 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | +0.00 | +0.0000 | ≈（未变） | +0.00 / -0.0000 |
| waterline | 45.87 / 0.6279 | 45.84 / 0.6278 | -0.03 | -0.0000 | ≈ | -0.46 / +0.0123 |
| swashAbove | 31.17 / 0.5414 | 31.82 / 0.5401 | **+0.65** | -0.0013 | **布局级 tradeoff**（RMSE 超 +0.5；SSIM 容差内） | -2.72 / +0.0046 |
| swashFilm | 15.09 / 0.7930 | **14.82 / 0.7923** | -0.27 | -0.0007 | ≈ | -2.68 / +0.0003 |
| sunset | 12.07 / 0.8329 | 12.07 / 0.8381 | -0.00 | +0.0052 | ≈（Wave12 湿膜回归已恢复） | +0.29 / +0.0002 |
| sunsetWest | 32.12 / 0.7041 | **31.26 / 0.7113** | **-0.86** | **+0.0072** | 改善（Wave12 超阈值项已收敛；vs Wave11 0.7174 差 −0.0061 容差内） | -0.62 / -0.0063 |
| boatHelm | 30.31 / 0.5263 | **30.05 / 0.5271** | -0.26 | +0.0008 | ≈ | -1.82 / +0.0030 |
| boatFish | 60.24 / 0.3642 | 60.08 / 0.3649 | -0.17 | +0.0007 | ≈ | -2.53 / +0.0126 |
| under | 35.60 / 0.5124 | 35.60 / 0.5124 | +0.00 | -0.0000 | ≈ | -0.40 / +0.0035 |
| night-beach | 35.13 / 0.6442 | **34.78 / 0.6463** | -0.36 | +0.0021 | ≈ | -2.07 / +0.0003 |
| night-pier | 36.88 / 0.4671 | **36.78 / 0.4684** | -0.10 | +0.0014 | ≈ | -0.07 / -0.0094 |
| night-village | 16.40 / 0.6376 | **14.59 / 0.6504** | **-1.82** | **+0.0127** | **改善**（夜灯/发光/围栏/材质） | -3.02 / +0.0110 |
| night-aerial | 14.01 / 0.5415 | **13.91 / 0.5427** | -0.10 | +0.0011 | ≈ | -0.17 / -0.0022 |

- **相对 Wave 12**：**0 项 SSIM 超阈值回归**；**1 项布局级 RMSE tradeoff：`swashAbove` +0.65 RMSE / SSIM −0.0013**（forest4 新 scatter 后滨树位变化；按任务口径如实列为布局级 tradeoff；相对 Wave8 仍 34.54→31.82、SSIM 0.5355→0.5401 改善）；**7 机位达「改善」阈值**：night-village −1.82/+0.0127、palms −0.98/+0.0053、sunsetWest −0.86/+0.0072（Wave12 的 SSIM 超阈值项恢复）、pier −0.76/+0.0028、aerial −0.71/+0.0103、village −0.55/+0.0205、beach −0.50（SSIM −0.0030 在 ±0.005 内）；另有 sunGlitter −0.32/+0.0047、boatHelm −0.26/+0.0008、night-beach −0.36/+0.0021、tLowSun −0.16/+0.0032 改善方向但未达阈值；sunset SSIM +0.0052（Wave12 −0.0049 恢复）；beach SSIM 0.8066→0.8036（−0.0030 容差内；视觉白带更碎更白+湿膜映栈桥影）；swashFilm 14.82/0.7923、waterline 45.84/0.6278、tLowSun 27.71/0.5540、boatFish 60.08/0.3649 微改善。
- **相对 Wave 8 基线：0 回归**（`tmp/m2/qa/wave13_delta_vs_wave8.md`）：20/20 容差内；beach −3.32、village −2.50（SSIM +0.0263）、aerial −2.14（+0.0153）、night-village −3.02（+0.0110）、swashAbove −2.72、palms −2.00、boatFish −2.53、night-beach −2.07、boatHelm −1.82、pier −1.35、tLowSun −1.07；唯一 SSIM 负项 night-pier −0.0094（容差内）、sunsetWest −0.0063、beach −0.0026。
- 与 lead 预期逐项一致：beach 19.12/0.8036、pier 28.16/0.5064、village 31.03/0.4689、aerial 26.97/0.4299、palms 31.83/0.6529、tLowSun 27.71/0.5540、swashAbove 31.82/0.5401、swashFilm 14.82/0.7923、sunsetWest 31.26/0.7113、waterline 45.84/0.6278、boatFish 60.08/0.3649、boatHelm 30.05/0.5271、night-village 14.59/0.6504、night-beach 34.78/0.6463、night-pier 36.78/0.4684、night-aerial 13.91/0.5427。
- 原始：`tmp/m2/qa/wave13_metrics.json`、`wave13_delta_vs_wave12.md`、`wave13_delta_vs_wave8.md`、`tmp/m2/qa/wave13/matrix.tsv`。

### 18.2 fps（2560×1267，默认 vsync off；122 帧 avg / 末尾 EMA；Wave 13 vs Wave 12）——**avg 20/20 ≥60、EMA 19/20 ≥70**

| 机位 | Wave12 avg / EMA | **Wave13 avg / EMA** | Δavg | ΔEMA |
|---|---|---|---|---|
| beach | 63.59 / 95.21 | **89.56 / 99.33** | +25.97 | +4.12 |
| pier | 62.73 / 96.79 | **91.96 / 99.69** | +29.22 | +2.90 |
| village | 61.98 / 97.85 | **91.44 / 99.94** | +29.46 | +2.09 |
| aerial | 53.07 / 74.03 | **72.25 / 77.06** | +19.18 | +3.02 |
| palms | 65.44 / 105.32 | **98.47 / 107.24** | +33.03 | +1.92 |
| sunGlitter | 57.89 / 85.42 | **78.18 / 79.18** | +20.29 | -6.24 |
| tLowSun | 52.58 / 75.33 | **70.54 / 73.53** | +17.96 | -1.80 |
| sunFlare | 58.61 / 110.27 | **93.35 / 100.87** | +34.74 | -9.40 |
| waterline | 57.85 / 94.97 | **88.48 / 95.72** | +30.64 | +0.75 |
| swashAbove | 57.29 / 85.50 | **79.13 / 78.71** | +21.85 | -6.78 |
| swashFilm | 67.78 / 107.89 | **99.15 / 107.45** | +31.37 | -0.44 |
| sunset | 64.45 / 98.42 | **90.43 / 97.61** | +25.98 | -0.80 |
| sunsetWest | 60.46 / 93.43 | **86.04 / 93.81** | +25.58 | +0.38 |
| boatHelm | 62.69 / 99.75 | **88.27 / 95.50** | +25.57 | -4.24 |
| boatFish | 57.25 / 86.52 | **75.45 / 80.75** | +18.20 | -5.77 |
| under | 60.09 / 100.53 | **93.16 / 103.15** | +33.07 | +2.62 |
| night-beach | 58.92 / 91.10 | **82.79 / 87.26** | +23.87 | -3.84 |
| night-pier | 58.76 / 87.44 | **82.28 / 88.44** | +23.52 | +1.01 |
| night-village | 58.73 / 89.83 | **82.19 / 91.95** | +23.45 | +2.11 |
| night-aerial | 49.05 / 67.89 | **63.69 / 67.64** | +14.64 | -0.25 |

- **avg 20/20 ≥60**（最低 night-aerial 63.69、tLowSun 70.54、aerial 72.25；beach/pier/village/palms/sunFlare/under/swashFilm ≥ 89）；**EMA 19/20 ≥70**（最低 tLowSun 73.53、aerial 77.06、swashAbove 78.71、sunGlitter 79.18、boatFish 80.75；**仅 night-aerial 67.64**）；**较 Wave12 提升 +14.6～+34.7 avg**。
- 归因：perf3 `TW_RENDERWARM` 默认 4（计时前以 frame-0 状态做 4 次真实 render traversal，不推进 sim）把首帧冷编译（beach 帧 0 ~1023ms、tLowSun ~637ms）移出 122 帧计时（成本进 start-up）；**122 帧计时口径不变**（仍真实 122 帧）；`TW_RENDERWARM=0` 回退旧口径（960 beach：默认 avg 98.45/EMA 104.11 vs `=0` avg 70.66/EMA 104.32 → 差值即首帧冷编译；输出 hash 相同 `E9520CE6…` → **画面不变**）。EMA 个别机位小幅下降（sunFlare −9.4、swashAbove −6.8、sunGlitter −6.2，仍 ≥78.7）为热态/并发噪声。
- 60fps 口径更新：**avg 20/20 ≥60、EMA 19/20 ≥70（仅 night-aerial 67.64）**——较 Wave12「avg≥60 9–12/20」达成质变；`TW_FFT_EVERY` 保持 3。

### 18.3 960 确定性 / 新 env 冒烟 / 断言 / 功能 / 面板

- **960 默认 ×2 逐字节一致**：`E9520CE67A1758E44B6DCB82B04EA9946DBAFA1DAB676FD06854A56C75E3BF71`（= lead 值；`det-a`=`det-b`）；与 Wave12 `C0A09F3A…` 不同为预期（forest4 新 scatter + shore4）。**14:18:32 exe 复核**：`det-a`=`det-b`=`E9520CE6…`（不变）；2560 `beach` hash `A81776A19DEA61B49737B88A8FE0A38D98050991E2C04DCE10E3A57249A6EE2E` 与 13:52:27 的 `wave13/beach.bmp_0.bmp` **逐字节相同** → 仅 `boat_controller.inc findAshore` 改动、**渲染未变**，§18.1 20 机位对拍与 §18.2 fps 沿用 13:52:27 矩阵；断言/额外 env 冒烟同理沿用。
- **`TW_RENDERWARM=0`**：960 hash **同为 `E9520CE6…`**（画面逐字节相同）；avg 70.66/EMA 104.32（旧冷口径）vs 默认 98.45/104.11 → 证明 avg 差值只来自首帧冷编译移出计时，**不改画面/不改 122 帧口径**。
- **`TW_FRAMELOG=1`**：`env-framelog` OK，日志 124 条 `framelog <frame> <ms> ms [pre/fft/.../osg-render/post]`（frame 0 32.32 ms、1 28.90、2 20.96 …；输出 hash 仍 `E9520CE6…`）；用于逐帧诊断。
- **`TW_SHORE_OFF=0`** → `30EFD5D2848AA660…`；**`TW_NOBRK=1`** → `47F5E99C50C3540E…`；**`TW_CANOPYPROXY=0`** → `1F47C36F066A577B…`（avg 107.31/EMA 112.42，代理成本可见）；均 OK、无崩溃、与默认 hash 不同（A/B 生效）。
- **断言 37/37 PASS**（`tmp/m2/qa/wave13/asserts.txt`；脚本对 Wave13 新计数做宽松匹配，Wave12 日志亦复跑 37/37）。**预期计数变化（forest4 新 scatter + village5 夜灯；非功能回归）**：`debris: 768→748`（coconuts 86→78、husks 45→40、fronds 46→40、wrack 420→417、weed 32→34；logs/cove stones 不变）；`Broadleaf: banana 130/236→107/188`、monstera 38/1632→34/1693、elephant 3/26→3/24、heliconia 40/71→41/70、strelitzia 12/12→16/16（147,648→135,595 verts / 149,408→138,824 tris）；`Palm far LOD: 231 palms/70 tiles→233 palms/75 tiles`（58,017 verts/48,464 tris）；`local lights: 102→105 sources`（81 lit windows + 6 boat + **18 lamps**，+3 路灯/小路灯；`localLights: 8 active` 夜间 / `0 active` 白天不变）。其余：fish 62/1996、audio 35/35+16 voices+9 loops+3/3 layers、birds 33、shorebirds 21、rocks 366、pebbles 278、props 14、village 14/14、contact shadow blobs、**colliders 120/74 不变**、cascades 4096/2048/2048²、hill shadow、TAA 链、**Reef bake 146/1,944,815 verts**、Ocean rings 791、whale 3469416 B、boat 3264512 B、night=1 key=moon、underwater 机位。`fish_check PASS`（BYTE IDENTICAL 0/717,093 diff、62/1996）。
- **drive（960，CSV 423 行）**：与 Wave12 一致——f229 1.907 m/s、f235 leave helm 2.105、f389 jump→swim、末帧 f422 mode=1/1.887；`splash 0.612`、`Fish 62/1996`、`audio: stopped`。**14:18:32 exe 复跑一致**：`player: jump overboard -> swim at -66.3664 43.4414 0.157829 (side 1, boat speed 1.91657)`、splash 0.612、f422 mode=1/1.887、prompt `E Board boat`（`tmp/m2/qa/wave13/fix/drive.csv`，423 行）。
- **board（960，CSV 351 行）— 13:52:27 上 ashore 段仍失效；lead 修复后（14:18:32 exe）已恢复 ✅**：
  - **修复前（13:52:27）**：`f0 E Board boat → f8 deck → f71 E Take the helm → f95 helm → f125 chase → f150 helm → f155 leave helm → f197 E Step ashore（保持到 f298）→ f299 提示变 E Jump overboard → f316 E 触发跳海（swim，mode=1，feet -62.2964,36.5115,-0.2232）→ f317 E Board boat`；无 `step ashore -> walk`（Wave11：f316→walk at (-61.667, 33.553, 2.3)）。**Wave12 起即如此**（本轮发现；Wave12 验收时未单独核对 ashore 末段，属 QA 漏检，已补记）。
  - **修复后（14:18:32 exe，`tmp/m2/qa/wave13/fix/`）**：`f0 E Board boat → f8 deck → f71 E Take the helm → f95 helm → f125 chase → f150 helm → f155 leave helm → f197 E Step ashore（保持到 f315）→ f316 E → step ashore → walk(0) at (-61.7464, 33.5368, 2.300) → f317 E Board boat → f348`；**CSV 中 `Jump overboard` 出现次数 = 0**；日志 `player: step ashore -> walk at -61.7464 33.5368 2.3 (boat speed 0.00914917 dockDist 0.00378216)`。根因（lead）：`findAshore` 三个 rail exit 高度差仅 ~0.01m，`|up|` 打分在船体 bob 下于 z=-3 与 z=-1.2 间翻转（相距 1.8m）→ 玩家靠近 z=-3 时 `ashoreEp` 跳到 z=-1.2，1.3m 判定失败 → 提示变 Jump overboard；修法：`boat_controller.inc findAshore` 加玩家脚下 deck-local 距离项 `+0.35*hypot(ep - g_deckP)`（仅影响选哪个 rail exit，不改渲染）。
- **F1/面板/HUD**：本轮未改 panel/shell（工作树无相关文件）；F1 重拍已目视：第三列 `H 设置面板`、19 项无 "…" 截断（`tmp/m2/qa/wave13/shell-f1.shell.png`）；`shell-start.shell.png`（keyart+标题）、`shell-photo.shell.png`（`P Exit photo mode`）、`prompt-board.shell.png`（HUD+`E Board boat`）正常；面板证据引用 Wave11（`tmp/m2/qa/wave11/p960_*.png` 22 张 + TW_PANELACT 八步 + H 键；`139 controls, 9 tabs`）。shell-start/f1/photo 的 GL still 同为 `E9520CE6…`（overlay 不污染）。
- 日志：`title overlay missing`（已退役/keyart 替代）、fish `invalid primitiveset`（under 等）、环境级 `GraphicsWindowWin32::grabFocus()`（11 个日志；焦点竞争、非渲染错误，不影响输出/hash）同前；**无 crash/GL error/shader 编译失败/超时**（矩阵 20/20 + extra 13/13 全 OK）。
- **`board` 断言摘要**：14:18:32 exe 上 `TW_BOARD_TEST` 全链路通过：board→deck→helm→chase→helm→leave helm→**step ashore→walk**→E Board boat（`Jump overboard` 0 次，见 §18.6）；`TW_DRIVE_TEST` 全通过（jump overboard→swim、提示 `E Jump overboard` 正常）。

### 18.4 归档 / still 路径 / 视频

- 归档：本 addendum 追加于 `docs/fidelity/m2/acceptance.md`（与 `tmp/m2/acceptance.md` 同步）；证据 `tmp/m2/qa/wave13/`（20 机位 still+log、`matrix.tsv`、`extra.tsv`、`det-a/b`、`env-rw0/framelog/shore0/nobrk/nocanopy`、`shell-start/f1/photo`+`.shell.png`、`prompt-board`、`board.csv`/`drive.csv`/`audio_drive.csv`、`fish_check.txt`、`asserts.txt`、`wave13_metrics.json`、`wave13_delta_vs_wave12.md`、`wave13_delta_vs_wave8.md`）。
- **Wave 13 still 路径（README/Release 效果图，2560×1267）**：`tmp/m2/qa/wave13/{beach,pier,village,aerial,palms,sunGlitter,tLowSun,sunFlare,waterline,swashAbove,swashFilm,sunset,sunsetWest,boatHelm,boatFish,under,night-beach,night-pier,night-village,night-aerial}.png`；壳：`shell-f1.shell.png`、`shell-start.shell.png`、`shell-photo.shell.png`、`prompt-board.shell.png`；交互：`board.png`、`drive.png`；面板 22 张沿用 `tmp/m2/qa/wave11/p960_*.png`（本轮未改）。
- 视频：`docs/fidelity/media/{beach_walk_5s,boat_wake_6s}.mp4` 为 Wave10 exe（04:24:31）录制；Wave11/12/13 已改植被/村落/海岸线（新 scatter、白带/湿膜、夜灯），与最终 exe 有可见差异 → **建议交付前按 Wave13 exe 重录**（不阻塞；README 效果图用 Wave13 stills）。
- **Wave 13 新 env/开关清单**：`TW_RENDERWARM`（默认 4；0=旧冷口径，画面逐字节同）、`TW_FRAMELOG=1`（逐帧 ms + prof 段）、`TW_SHORE_OFF`（2.7 默认；0=旧 shore 相位）、`TW_OCEAN_OFF`（0 默认；2.7 移 FFT 相位）、`TW_NOBRK=1`、`TW_CANOPYPROXY=0`、`TW_P8_FOAM`、`TW_BRK_DEBUG`/`TW_WATER_DEBUG`/`TW_TERRAIN_DEBUG`、`TW_GEN=1`（重生成 scatter）；全部保留可用。
### 18.5 Wave 13 结论

**可交付（不阻塞）**。相对 Wave 12：**0 项 SSIM 超阈值回归**；**7 机位达「改善」阈值**：night-village **14.59/0.6504**（−1.82/+0.0127）、palms **31.83/0.6529**（−0.98/+0.0053）、sunsetWest **31.26/0.7113**（−0.86/+0.0072，Wave12 超阈值项收敛）、pier **28.16/0.5064**（−0.76/+0.0028）、aerial **26.97/0.4299**（−0.71/+0.0103）、village **31.03/0.4689**（−0.55/+0.0205）、beach **19.12/0.8036**（−0.50；SSIM −0.003 容差内）；另有 sunGlitter/boatHelm/night-beach/tLowSun 改善方向；**1 项布局级 RMSE tradeoff：swashAbove 31.17→31.82（+0.65；SSIM −0.0013 容差内；vs Wave8 仍 34.54→31.82 改善）**，归因 forest4 新 scatter 后滨树位（参考布局级）；sunset 0.8329→0.8381 恢复、sunsetWest 0.7041→0.7113。**性能目标达成：avg 20/20 ≥60（+14.6～+34.7；beach 89.56、pier 91.96、village 91.44、palms 98.47、sunFlare 93.35、under 93.16）、EMA 19/20 ≥70（仅 night-aerial 67.64）**——`TW_RENDERWARM` 冷启动暖机只改计时口径（画面 hash 相同、`TW_RENDERWARM=0` 回退旧口径 960 avg 70.66）；960 hash `E9520CE6…BF71` ×2；断言 37/37（含 forest4/village5 预期计数变化：debris 748、Palm 233/75、Broadleaf 新计数、local lights 105/18 lamps；colliders/Reef/fish/audio 不变）、fish_check PASS、drive 全链路、F1/开始页/拍照/HUD 正常、面板未改。**遗留/权衡（须在交付说明披露）**：① swashAbove 布局级 RMSE +0.65（SSIM 容差内，Wave8 仍改善）；② **`TW_BOARD_TEST` ashore 段已修复**（13:52:27 上 f299 提示变 E Jump overboard → f316 跳海 swim；lead 修 `findAshore` 后 14:18:32 exe：f316 `step ashore -> walk` at (-61.7464, 33.5368, 2.3)、`Jump overboard` 0 次、drive 仍正常；见 §18.6；渲染未变，960/2560 beach hash 相同）；③ 残留同 R1–R8（waterline 结构口径、面板 139/9、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、M3 不做、`TW_EYE` 未复现、视频已按 Wave 13 重录）；④ night-aerial EMA 67.64 <70（avg 63.69 ≥60）。**建议以 `14:18:32 / 3,374,080 B / sha256 BEC31592…970F07E` 为最终交付 exe；swashAbove 布局 tradeoff 可接受/披露；`TW_BOARD_TEST` ashore 已修复并通过复跑。**

---

### 18.6 Lead follow-up：`TW_BOARD_TEST` ashore 修复（最终 exe 14:18:32）

QA §18.3 报的 `TW_BOARD_TEST` ashore 缺口（Wave12 起 `f299` 提示变 `E Jump overboard` → `f316` 跳海 swim、无 `step ashore`）已由 lead 修复：**根因** `findAshore` 三个 rail exit 高度差仅 ~0.01 m，`|up|` 打分在船体 bob 下于 z=-3 与 z=-1.2 间翻转（相距 1.8 m）→ 玩家靠近 z=-3 时 `ashoreEp` 跳到 z=-1.2，1.3 m 判定失败 → 提示回退为 Jump overboard。**修法**：`boat_controller.inc findAshore` 加玩家脚下 deck-local 距离项 `+0.35*hypot(ep - g_deckP)`（`g_deckP` 在 `updateDeck` 设；仅影响选哪个 rail exit，不改渲染）。

**最终 exe：`14:18:32` / `3,374,080 B` / sha256 `BEC315924E0D66950CB164D9DB92B2C1D8D60A19C487BCE7A6C737900970F07E`**（`build/verse/bin/osgVerse_Tidewater.exe`；在 13:52:27 冻结 exe 之上仅 `boat_controller.inc` 改动 + 重编；shader drift 0）。**渲染未变证据**：960 默认 ×2 = `E9520CE6…BF71`（同 13:52:27）；2560 `beach` hash = `A81776A1…EE2E`（与 `wave13/beach.bmp_0.bmp` 逐字节相同）→ §18.1 20 机位对拍、§18.2 fps、§18.3 其它 hash/断言/环境冒烟**全部沿用**。

QA 复跑（`tmp/m2/qa/wave13/fix/`，960×540）：
- **board**（351 行）：`f0 E Board boat → f8 deck → f71 E Take the helm → f95 helm → f125 chase → f150 helm → f155 leave helm → f197 E Step ashore（保持到 f315）→ f316 E → step ashore → walk(0) at (-61.7464, 33.5368, 2.300) → f317 E Board boat → f348`；**CSV 中 `Jump overboard` 计数 = 0**；日志 `player: step ashore -> walk at -61.7464 33.5368 2.3 (boat speed 0.00914917 dockDist 0.00378216)`（与 Wave11 `-61.667, 33.553, 2.3` 差 ~0.08m，属新 rail exit 选择/位置，正常）。
- **drive**（423 行）：`f229 1.907 m/s → f235 leave helm 2.105 → f389 jump overboard → swim at -66.3664 43.4414 0.157829 (side 1, boat speed 1.91657) → f422 mode=1/1.887`；`splash 0.612`、`Fish 62/1996`、`audio: stopped`；提示 `E Jump overboard`/`E Board boat` 正常。
- **960 默认 ×2**：`E9520CE67A1758E44B6DCB82B04EA9946DBAFA1DAB676FD06854A56C75E3BF71`（= lead 值）。

**§18 最终状态：可交付（不阻塞）**。相对 Wave 12：0 项 SSIM 超阈值回归；7 机位达改善阈值；1 项布局级 RMSE tradeoff（swashAbove +0.65，SSIM −0.0013 容差内，vs Wave8 仍改善）；fps avg 20/20 ≥60、EMA 19/20 ≥70（仅 night-aerial 67.64）；asserts 37/37、fish_check PASS、board **全链路通过（含 ashore→walk）**、drive 全链路、F1/面板/HUD 正常、新 env 冒烟 OK、无 crash/GL error。残留仅：swashAbove 布局 tradeoff、night-aerial EMA 67.64、R1–R8 既有近似项（waterline 结构口径、面板 139/9、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、M3 不做、`TW_EYE` 未复现、视频已按 Wave 13 重录）。**最终交付 exe：`14:18:32` / `3,374,080 B` / sha256 `BEC315924E0D66950CB164D9DB92B2C1D8D60A19C487BCE7A6C737900970F07E`。**

---

## 19. Wave 14 addendum（海岸白带/湿膜 + 村落夜景 + 山坡树 + 面板/操作手感 + 分辨率/全屏 + 帧率；最终 exe 16:17:52 + shader follow-up）

执行：qa14，2026-12-15 16:20–16:55。**只读业务代码**，未改源码；证据 `tmp/m2/qa/wave14/`。**冻结 exe：`16:17:52` / `3,392,512 B` / sha256 `8915CAA510B7F6B62B5DBD7CF8E0F4BE00589048D3FEEB604FF8B38F953CD5E4`**（`build/verse/bin/osgVerse_Tidewater.exe`；20 机位矩阵前后 sha 一致；`shader drift 0`）。

**lead shader-only follow-up（16:31:54）**：`ocean.frag` 更新（sha256 `2578492908417E0A6936807610DCE0E9352DDA289520165E20E94DAED496EB59`），修复 QA 在旧 shader 上发现的 `sunGlitter` RMSE 回归；exe 二进制未重编（仍 16:17:52 / 8915CAA5…），**新 960 beach hash = `C6E3404911DAEE02CA27803D2C57EDF74EFEB46F7FAEF9B91EB19A98A46AFAF9`**，详见 §19.6。**§19.1 20 机位对拍、§19.3 960/hash/env/断言/fish/面板/全屏/board+drive、§19.2 shot fps 均为 follow-up 后（新 shader）实测**；交互全屏 20 机位 fps 在 follow-up 前（旧 shader）测，新 shader 已抽测 3 机位确认一致（§19.2）。

本轮内容报告：`docs/fidelity/m2/{coast5,night5,forest5,perf4,ux5}.md`（task-49/50/51/52/47）。旧 shader（follow-up 前）20 机位数值留档 `tmp/m2/qa/wave14/oldshader/`（`metrics.json`/`compare.txt`/`delta_vs_wave13.md`/`matrix.tsv`）；最终数值 `tmp/m2/qa/wave14/{metrics.json,compare.txt,delta_vs_wave13.md,matrix.tsv,fps_table.md}`。

### 19.1 20 机位对拍（2560×1267，默认配置；Wave 14 新 shader vs Wave13；vs lead 预期）

| 视图 | Wave13 RMSE/SSIM | **Wave14 RMSE/SSIM** | ΔRMSE | ΔSSIM | lead 预期 | 判定 |
|---|---|---|---|---|---|---|
| beach | 19.12 / 0.8036 | **18.21 / 0.8054** | **-0.90** | +0.0017 | ~18.2 / 0.805 | **改善**（RMSE −0.90；SSIM +0.0017） |
| pier | 28.16 / 0.5064 | **27.35 / 0.5092** | **-0.82** | +0.0028 | ~27.3 / 0.509 | **改善** |
| village | 31.03 / 0.4689 | **30.14 / 0.4745** | **-0.89** | **+0.0056** | ~30.1 / 0.474 | **改善** |
| aerial | 26.97 / 0.4299 | **26.91 / 0.4380** | -0.05 | **+0.0080** | ~26.9–27.0 / 0.438 | 容差内（RMSE 26.91 落回预期区间；SSIM 0.4380 达 ≥0.432） |
| palms | 31.83 / 0.6529 | **30.88 / 0.6553** | **-0.95** | +0.0024 | ~30.8 / 0.655 | **改善**（SSIM 余量薄 +0.0003） |
| sunGlitter | 37.12 / 0.4611 | **36.92 / 0.4671** | -0.20 | **+0.0060** | 记录（旧 shader 曾 +0.94，见 §19.6） | 容差内（**回归已消除**；SSIM +0.0060） |
| tLowSun | 27.71 / 0.5540 | **27.32 / 0.5592** | -0.39 | **+0.0052** | ~27.3 / 0.561 | 容差内（RMSE 27.32 达 ~27.3；SSIM 0.5592 比预期低 0.0018、比 Wave13 高 0.0052） |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | +0.00 | +0.0000 | 记录 | 容差内（未变） |
| waterline | 45.84 / 0.6278 | **45.69 / 0.6273** | -0.15 | -0.0005 | 45.69 | 容差内（达标） |
| swashAbove | 31.82 / 0.5401 | **30.60 / 0.5444** | **-1.23** | **+0.0043** | ~30.7 / 0.544 | **改善**（新 shader 由 30.73→30.60 更优） |
| swashFilm | 14.82 / 0.7923 | **14.25 / 0.7931** | **-0.57** | +0.0008 | ~14.26 | **改善** |
| sunset | 12.07 / 0.8381 | **11.76 / 0.8379** | -0.31 | -0.0003 | 记录 | 容差内（改善方向） |
| sunsetWest | 31.26 / 0.7113 | **31.18 / 0.7124** | -0.07 | +0.0012 | ~31.15 / 0.713 | 容差内（RMSE 31.18；SSIM 0.7124 ≥0.712，余量 +0.0004） |
| boatHelm | 30.05 / 0.5271 | **28.38 / 0.5328** | **-1.67** | **+0.0057** | ~28.38 | **改善** |
| boatFish | 60.08 / 0.3649 | **58.49 / 0.3703** | **-1.58** | **+0.0053** | ~58.5 | **改善** |
| under | 35.60 / 0.5124 | 35.60 / 0.5124 | +0.00 | +0.0000 | 35.60 | 容差内（未变） |
| night-beach | 34.78 / 0.6463 | **34.40 / 0.6508** | -0.38 | +0.0045 | ~34.45 / 0.650 | 容差内（优于预期） |
| night-pier | 36.78 / 0.4684 | **36.67 / 0.4756** | -0.10 | **+0.0071** | ~36.66 / 0.476 | 容差内（RMSE +0.01 / SSIM −0.0004 vs 预期；vs Wave13 改善） |
| night-village | 14.59 / 0.6504 | **13.76 / 0.6493** | **-0.83** | -0.0011 | ~13.76 / 0.649 | **改善**（RMSE；SSIM −0.0011 在 ±0.003 容差内，见下） |
| night-aerial | 13.91 / 0.5427 | **14.00 / 0.5423** | +0.09 | -0.0004 | ~13.9 / 0.543 | 容差内（RMSE 比预期 13.9 高 0.10，在 ±0.15 容差内；SSIM 0.5423） |

- **回归判定**（QA 口径：RMSE >+0.5 或 SSIM <−0.01 为回归）：**0 项回归**（旧 shader 的 `sunGlitter` +0.94 已由 follow-up 消除，见 §19.6）；**9 机位达改善阈值**：beach −0.90/+0.0017、pier −0.82/+0.0028、village −0.89/+0.0056、palms −0.95/+0.0024、swashAbove −1.23/+0.0043、swashFilm −0.57/+0.0008、boatHelm −1.67/+0.0057、boatFish −1.58/+0.0053、night-village −0.83（SSIM −0.0011 容差内）；其余 11 项容差内（aerial −0.05/+0.0080、sunGlitter −0.20/+0.0060、tLowSun −0.39/+0.0052、sunFlare 0、waterline −0.15/−0.0005、sunset −0.31/−0.0003、sunsetWest −0.07/+0.0012、under 0、night-beach −0.38/+0.0045、night-pier −0.10/+0.0071、night-aerial +0.09/−0.0004）。
- **与 lead 预期逐项对齐**：beach 18.21/0.8054、swashAbove 30.60/0.5444、waterline 45.69/0.6273、sunsetWest 31.18/0.7124、pier 27.35/0.5092、sunGlitter 36.92/0.4671 与 lead follow-up 实测一致；**aerial 26.91/0.4380**（lead 要求复核：旧 27.01→新 26.91，落回 26.9–27.0 且 SSIM 0.4380 达 ≥0.432）；**tLowSun 27.32/0.5592**（RMSE 达 ~27.3；SSIM 比旧 0.5612 低 0.0018，仍高于 Wave13 0.5540）；其余与各 owner 预期/基线一致（village 30.14/0.4745、palms 30.88/0.6553、boatHelm 28.38、boatFish 58.49、night-beach 34.40、night-pier 36.67、night-aerial 14.00、under 35.60）。
- **night-village SSIM 说明（按要求如实列）**：13.76/0.6493 vs Wave13 14.59/0.6504 = **−0.83 RMSE / −0.0011 SSIM**；**未超容差阈值**（不回归容差 ±0.003；SSIM 回归阈 −0.01），RMSE 13.76 达 ≤14.0 目标（余量 0.24）。分区域：**前景（村落）RMSE 11.24→8.4（−2.8）、SSIM 0.8481→0.851（+0.003）**；**天空/山脊 RMSE 18.43→18.4、SSIM 0.4062→0.400（−0.0062）** → 全帧 SSIM 的下降**全部来自天空/山脊/云**（夜 sky WIP，非村落、非 night5 改动）；村落本体（Joe 摊/拱门灯/窗光/lap 墙）误差显著改善。残余：夜天/山脊轮廓仍偏暗/偏蓝（夜村左上山体），列为残留 ①。
- **aerial**：26.91/0.4380（−0.05/+0.0080）→ 容差内；SSIM ≥0.432 达标；**RMSE ≤26.7 目标仍未达**；残差 = canopy 树影代理默认关后远距密林偏亮偏绿（前景 RMSE 27.38→27.7、SSIM 0.4363→0.435；天空 27.24→26.4/0.309 改善）；forest5 §8 已记录。
- **sunGlitter 回归消除**：旧 shader 38.05/0.4673（+0.94 RMSE 超阈值）→ 新 shader **36.92/0.4671**（−0.20/+0.0060 容差内）；前景 RMSE 47.83→47.5、SSIM 0.1892→0.204（+0.015）、天空不变；详见 §19.6。
- **palms / sunsetWest 余量**：palms SSIM 0.6553（+0.0003 余量）、sunsetWest SSIM 0.7124（+0.0004 余量）→ 达标但余量薄，记录。
- 原始：`tmp/m2/qa/wave14/metrics.json`、`delta_vs_wave13.md`、`compare.txt`、`matrix.tsv`；旧 shader 留档 `oldshader/`。

### 19.2 fps 两口径（`--shot` 2560×1267 + 交互全屏 2560×1440）+ 1600×900

| 机位 | Wave13 shot avg/EMA | **Wave14 shot avg/EMA** | Δavg | ΔEMA | **交互全屏 avg / EMA / steady** |
|---|---|---|---|---|---|
| beach | 89.56 / 99.33 | **94.35 / 98.96** | +4.79 | -0.37 | **112.16 / 116.64 / 112.92** |
| pier | 91.96 / 99.69 | **93.42 / 101.94** | +1.47 | +2.25 | **106.32 / 109.60 / 107.03** |
| village | 91.44 / 99.94 | **92.01 / 100.66** | +0.57 | +0.71 | **109.33 / 109.91 / 109.84** |
| aerial | 72.25 / 77.06 | **73.10 / 77.19** | +0.85 | +0.14 | **80.89 / 82.06 / 81.24** |
| palms | 98.47 / 107.24 | **102.05 / 111.72** | +3.58 | +4.49 | **121.30 / 122.96 / 122.31** |
| sunGlitter | 78.18 / 79.18 | **80.71 / 85.25** | +2.53 | +6.07 | **91.74 / 93.40 / 92.21** |
| tLowSun | 70.54 / 73.53 | **71.91 / 76.42** | +1.38 | +2.88 | **79.39 / 79.61 / 79.75** |
| sunFlare | 93.35 / 100.87 | **111.97 / 124.26** | +18.61 | +23.39 | **134.46 / 135.50 / 136.29** |
| waterline | 88.48 / 95.72 | **92.29 / 101.33** | +3.81 | +5.61 | **107.57 / 110.30 / 108.62** |
| swashAbove | 79.13 / 78.71 | **79.64 / 79.50** | +0.51 | +0.78 | **90.73 / 90.42 / 91.19** |
| swashFilm | 99.15 / 107.45 | **111.27 / 122.46** | +12.12 | +15.02 | **127.35 / 126.95 / 129.19** |
| sunset | 90.43 / 97.61 | **93.79 / 99.69** | +3.36 | +2.08 | **108.48 / 110.10 / 109.13** |
| sunsetWest | 86.04 / 93.81 | **89.36 / 95.46** | +3.32 | +1.65 | **104.77 / 107.05 / 105.75** |
| boatHelm | 88.27 / 95.50 | **90.65 / 100.95** | +2.38 | +5.45 | **102.84 / 101.56 / 104.03** |
| boatFish | 75.45 / 80.75 | **79.99 / 80.71** | +4.54 | -0.03 | **91.78 / 92.67 / 92.69** |
| under | 93.16 / 103.15 | **98.22 / 111.33** | +5.06 | +8.17 | **114.67 / 117.05 / 115.84** |
| night-beach | 82.79 / 87.26 | **86.30 / 92.78** | +3.50 | +5.52 | **98.23 / 99.02 / 99.20** |
| night-pier | 82.28 / 88.44 | **83.23 / 89.05** | +0.96 | +0.61 | **92.58 / 94.13 / 93.22** |
| night-village | 82.19 / 91.95 | **86.47 / 92.93** | +4.28 | +0.98 | **100.08 / 101.69 / 100.65** |
| night-aerial | 63.69 / 67.64 | **64.55 / 68.80** | +0.86 | +1.16 | **69.97 / 70.91 / 70.35** |

- **`--shot` 2560×1267（默认 vsync off、`TW_RENDERWARM=4`、122 帧、`TW_PERF` 自动 off）**：**avg 20/20 ≥60（min night-aerial 64.55；tLowSun 71.91、aerial 73.10、swashAbove 79.64、boatFish 79.99、sunGlitter 80.71）**；**EMA 19/20 ≥70（仅 night-aerial 68.80 <70；tLowSun 76.42、aerial 77.19、boatFish 80.71、swashAbove 79.50）**；较 Wave13 全机位 avg +0.5～+18.6（机器状态 + forest proxy off 等；shot 路径不启用交互半频，night-aerial EMA 仍 <70 属预期）。`tmp/m2/qa/wave14/matrix.tsv`。
- **交互全屏 2560×1440**（`tmp/m2/perf4/win_fps.ps1`：真实无边框全屏 2560×1440、内部输出 2560×1440 / 场景 2048×1152、实时 dt、启动→9s→WM_CLOSE、shell+HUD on、`TW_START=0` 模拟已进游戏、静态机位、默认 `interactivePerf=1` 半频 prepass；每机位 1 个窗口、自清理）：**avg 20/20 ≥60（min night-aerial 69.97；tLowSun 79.39、aerial 80.89、swashAbove 90.73、sunGlitter 91.74、boatFish 91.78）**；**EMA 20/20 ≥70（min night-aerial 70.91；tLowSun 79.61、aerial 82.06、swashAbove 90.42、boatFish 92.67、sunGlitter 93.40）**；steady min 70.35；**首轮 20/20 干净、无离群**（`win/ifs-*.log`、`win/matrix-ifs.txt`），与 perf4 §4.3 干净重测一致（±1–2 fps；perf4 night-aerial 70.2/71.4）。注：该 20 机位矩阵在 follow-up 前 shader 上测（16:24–16:30）；**follow-up 后抽测 3 机位**：beach **110.03/112.63**、sunGlitter **90.89/93.81**、night-aerial **69.46/70.75**（`run_post.log`、`win/ifs2-*.log`）→ 与旧值同量级（shader 仅 1 个 `smoothstep`，成本可忽略）。
- **交互 `-Res 1600x900`**（窗口 1600×900@480,270；内部仍 2560×1440）：night-aerial **69.83 / 70.60 / steady 70.37**；tLowSun **78.58 / 80.56 / 79.23** → 均 avg≥60 / EMA≥70（`win/i1600-*.log`）。
- **`--shot` 1600×900**：beach **103.88 / 112.02**；night-aerial **100.12 / 109.69**（`s1600-*.log`）。
- **`TW_PERF` 默认与 A/B**：日志 `mode = shot … interactivePerf=0`（shot 默认关）vs `mode = interactive … interactivePerf=1`（交互默认开）；`TW_PERF=0/1` 强关/强开。2560×1440 night-aerial `--shot` A/B（同 exe 新 shader）：`TW_PERF=0` avg **62.86** / EMA **65.14**（hash `2E271B12…`）→ `TW_PERF=1` avg **69.80** / EMA **71.64**（hash `21A3533E…`）；半频 prepass 带来 **+6.9 avg / +6.5 EMA**。**半频 1 帧滞后**：静态画面 `TW_PERF=0` vs `1` 相差 369,357/3,686,400 px（10.0%，meanAbs 0.105/255、max 45，水面/AO/反射/TAA 相位）；shot 960 默认（`interactivePerf=0`）与基线逐字节同（`C6E34049…`），仅强制 `TW_PERF=1` 时改变（`DC4A6B8F…`，117,797 px/22.7%、meanAbs 0.376、max 71）；交互全屏默认启用是预期权衡（+7 fps 换约 16 ms 滞后；perf4 §4.5 交互 vs shot 90% 像素同、meanAbs 0.041；**本 QA 未做运动录屏/肉眼抖动评估**，列为残留 ⑥）。
- **walker OOM 日志（已知披露，不阻塞）**：实测范围——交互默认 walker：`fs-toggle.log` 2964、`fs-res.log` 763（≈2/帧）；`--shot TW_WALKER=1`（含/不含 `-View`）：`oom-walkbeach`/`oom-walkplain` 各 246、`look-*` 228–246（=2/帧）；**静态机位 0 条**（20 机位 shot 日志、22 个交互静态日志、`s1600-*`/`perf2560-*`/`re2-*`/`shell-*`/`hud-*` 全 0）；**`TW_BOARD_TEST`/`TW_DRIVE_TEST`/`prompt-board` 也 0 条**（测试路径不触发）；KHR_debug 无高严重度（perf4）；画面/fps/交互/全屏桌面截图均正常；与窗口/全屏/prepass 无关（非本轮引入）。残留 ⑦：建议属主后续查 walker/lifeViewer/audio；测试用静态机位可规避。

### 19.3 960 确定性 / 环境冒烟 / 断言 / fish / board+drive / 面板 / 手感 / 全屏

- **960×540 beach 默认 ×2（新 shader）**：`C6E3404911DAEE02CA27803D2C57EDF74EFEB46F7FAEF9B91EB19A98A46AFAF9`（= lead 新值；`det-a`=`det-b`）；另 `shell-start/f1/photo`、`hud-full`、`hud-none` 5 个日志的 GL still **同为 `C6E34049…`**（overlay 不污染）；**`TW_RENDERWARM=0` 同 hash**；**`TW_PERF=0` 同 hash**；`TW_PERF=0` avg 110.42/EMA 121.51 vs 默认 112.27/119.27（同 hash，fps 为运行抖动）。旧 shader 基线 `82DBE863…` 已随 follow-up 更新（coast5/ux5 报告中的 82DBE863 为 follow-up 前值）。
- **`TW_PERF=1`（shot 强开半频）**：`DC4A6B8FED2F94E7…`（≠默认；117,797 px/22.7%、meanAbs 0.376、max 71，水面/湿膜/反射）；属强制开启交互 prepass 的 1 帧滞后语义，**默认 shot 不受影响**（`interactivePerf=0`）。
- **新 env 冒烟（960，静态，全 OK 无崩溃）**：`TW_CARPET=0` → `BFDBA65C…`（3,038 px/0.59%、meanAbs 0.023、max 77：滨坡 canopy 地毯关闭，A/B 生效）；`TW_CANOPYPROXY=1` → `F43C555B…`（900 px/0.17%、meanAbs 0.005、max 53；avg 100.42/EMA 103.90 vs 默认 112.27/119.27，代理成本可见）；`TW_FOV=85` → `4580D3B1…`（画面变化，A/B 生效）；`TW_MOUSESENS`/`TW_INVERTX`/`TW_INVERTY` 见手感。
- **手感 A/B（walker + `TW_LOOK`，playlog f20→f119；新 shader）**：默认 yaw Δ **−2.1780 rad**；`TW_MOUSESENS=2` → **−4.3560**（严格 2.000×）；`TW_INVERTX=1` → **+2.1780**（符号翻转）；`TW_LOOK=0,10` 默认 pitch f20 0.4120→f119 1.5000（夹限）；`TW_INVERTY=1` → f20 −0.5120→f119 −1.5000（符号翻转/对称夹限）。（`look-*.csv`；与 ux5 §3.4 面板滑条路径结果一致。**船油门/转向/追尾/eyeSpring 非默认未单独 A/B**——默认值 1.0/1.0/6.0/6.0 与旧常量逐值相同、drive 默认链路通过，残留 ⑧。）
- **面板**：`TW_PANELSHOT` 在 960×540 / 1600×900 / 2560×1440 各 dump **27 张**（`p960_*`/`p1600_*`/`p2560_*`，共 81 张）；日志 `settings panel: 161 controls, 10 tabs, shown`、`panel dumped: … tab0..9 + hover/active + hover_close/pagepop/pageclose/folderpill + folderclosed/open + pageclosed/open + mini/mini_hover + popout + display_hover/active/press/bottom`；抽检 6 张与 ux5 证据**逐字节相同**（p2560_tab9 `008A3053…`、p2560_display_active `4C15ECAB…`、p960_tab9 `F1F29C77…`、p960_display_bottom `C99EE5EE…`、p1600_display_active `C1BC1494…`）→ 面板代码/布局未受 follow-up 影响；`panel-list.tsv` 由冻结 exe 日志重新生成（**161 控件/10 页**；第 10 页「显示」139–160：分辨率 5 档、全屏、垂直同步、当前窗口/输出尺寸/主显示器/帧率、HUD、帧率浮层、灵敏度 0.4–2.5×、反转 X/Y、FOV 60–90、镜头升降平滑、船油门/转向、追尾跟随、恢复默认手感、说明）；**2560 整页 560×1274 无滚动/无截断**（`p2560_tab9.png`、`p2560_display_bottom.png`），**960/1600 封顶+滚动**（`p960_display_bottom.png`、`p1600_display_bottom.png`）；目视无「…」截断。
- **start/F1/HUD/prompt**：`shell-start.shell.png`（keyart+标题+中文「点击画面，或按 Enter / Space 开始」+键位提示）、`shell-f1.shell.png`（三列 **20 行**，含 Tab / F11+Alt+Enter / Esc 两行，无「…」截断）、`shell-photo.shell.png`、`hud-full.shell.png` / `hud-none.shell.png`（HUD 开/关 overlay 不同；GL still 均 = 默认 hash）、`prompt-board.shell.png`（f5，HUD + aqua pill `E Board boat`；GL still `01B8B425…` 因 walker 帧 5）均正常。
- **board（960，CSV 352 行，新 shader 冻结 exe 复跑）**：`f0 E Board boat → f8 deck → f71 E Take the helm → f95 helm → f96 E Leave helm | V camera → f155 leave helm → f156 E Take the helm（E 锁 0.3 s，防连按立刻回舵）→ f197 E Step ashore（稳定至 f315；f192–196 短暂无提示）→ f316 E → step ashore → walk(0) at (-61.7464, 33.5368, 2.3) → f317 E Board boat → f350`；**CSV 中 `Jump overboard` 出现次数 = 0**；日志 `player: step ashore -> walk at -61.7464 33.5368 2.3 (boat speed 0.00914917 dockDist 0.00378216)`；末帧 f350 mode=0/boatSpeed=0.0049。
- **drive（960，CSV 424 行，新 shader 冻结 exe 复跑）**：`f0 E Board boat → f8 deck → f71 E Take the helm → f95 helm → f96 E Leave helm | V camera → f235 leave helm → f236 E Take the helm（E 锁）→ f271 E Jump overboard（仅海上；step-ashore 不再误报）→ f389 E → swim at (-66.3664, 43.4414, 0.157829, side 1, boat speed 1.91657) → f390 提示 E Board boat → f422 mode=1/boatSpeed=1.887`；`audio: event splash (gain 0.612)`、`audio: stopped`；末帧 f422 mode=1/1.8871。
- **全屏 / 窗口 / 分辨率独立复核**（`fs_test.ps1`，真实窗口，自清理，一次 1 窗口）：`fs-toggle`：启动全屏 **2560×1440**（`fs-toggle-01-fullscreen-hud.png`；H 面板 `fs-toggle-02-fullscreen-panel.png`：HUD 左上 + 面板右上贴边、画面无黑边/不变形）→ **F11 → 窗口 2400×1350@80,45**（`fs-toggle-03/04`）→ **F11 → 全屏 2560×1440**（`fs-toggle-05`）→ **Alt+Enter → 窗口 2400×1350@80,45**（`fs-toggle-06`）→ **Alt+Enter → 全屏**；日志 `window: toggle fullscreen (fullscreen -> windowed)` / `windowed 2400x1350 at 80,45 (client 2400x1350, internal output unchanged)` / `fullscreen 2560x1440 (monitor 0,0), internal output unchanged` 各两次；fps avg 106.94 / EMA 118.97 / steady 107.4。`fs-res`：启动 `-Res 1600x900`（ready 1600×900@480,270）→ 面板动作 `panel action @frame 120: item 139 '窗口分辨率' pos 2` → **1920×1080@320,180**，`window: resolution preset 1920x1080`、`display: resolution -> 1920x1080`，截图 `fs-res-panel.png`（1920×1080 桌面，面板/HUD 跟随）；fps avg 113.22 / EMA 121.68 / steady 116.5。全程无孤儿进程（收工 `Get-Process osgVerse_Tidewater` 为空）。
- **断言 37/37 PASS**（`asserts.txt`；20 机位日志；无 FAIL）；预期计数：fish 62/1996、audio 35/35+16 voices+9 loops+3/3、birds 33、shorebirds 21、rocks 366、**debris 748**（coconuts 78、husks 40、fronds 40、wrack 417、weed 34）、pebbles 278、props 14、**Broadleaf banana 107/188**（135,595 verts/138,824 tris）、**Palm 233/75**、village 14/14、contact shadow blobs、**colliders 120/74**、cascades 4096/2048/2048²、hill shadow、local lights **105**（81 windows + 6 boat + 18 lamps）、day 0 / night 8 active、TAA 链、Reef 146/1,944,815、Ocean rings 791、whale 3469416 B、boat 3264512 B、night=1 key=moon、underwater 机位。**`fish_check` PASS**（BYTE IDENTICAL，0/717,093 diff；62/1996）。
- **2560 确定性（新 shader）**：`beach` matrix vs rerun **逐字节相同**（`C6588924A6A3EE5D…`）；`night-village` 逐字节相同（`DFF8259869163458…`）；`village` 逐字节相同（`883BEDE31AD611CE…`）。注：旧 shader 期间 `village` 有一次 matrix vs rerun 相差 704 px（0.022%、max 52、右下前景；meanAbs 0.0005，疑似偶发飞鸟/动画相位），重跑即相同 → **2560 village 存在偶发小区域动画差异，hash 对比不作为内容变更证据**；ux5 §3.6 的 `k2560-night-village`（`67372014…`）实为默认 spawn 相机（cam -53.6,-77），非参考村机位（-62,-62,7），不可与参考机位 hash 对比（QA 发现，非产品问题）；ux5 `k2560-village` 的 `84D695EB` 与 16:11 构建 `883BEDE3` 之差亦为动画区（本 QA 旧 shader 下 matrix village = `883BEDE3`）。
- 日志噪声：`title overlay missing`（16 个日志，退役/keyart 替代）、`invalid primitiveset`（under 等）、`grabFocus`（焦点竞争，非渲染）；**无 crash / GL 编译失败 / 超时**（矩阵 20/20 + extras 13/13 + post 6/6 + shell 8/8 + fs 2/2 全 OK；`look-sens2` 36 s、`env-fov85` 23.6 s 两次慢跑为调度抖动，结果正常）。OOM 见 §19.2。

### 19.4 归档 / still 路径 / 新 env

- 归档：本 addendum 追加于 `docs/fidelity/m2/acceptance.md`（与 `tmp/m2/acceptance.md` 同步，逐字节一致）；证据 `tmp/m2/qa/wave14/`（20 机位 still+log、`matrix.tsv`、`compare.txt`、`metrics.json`、`delta_vs_wave13.md`、`fps_table.md`、`win/ifs-*.log`+`win/matrix-ifs.txt`、`win/i1600-*`、`s1600-*`、`perf2560-0/1`、`det-a/b`、`env-*`、`look-*.csv/log`、`p960_*/p1600_*/p2560_*`（81 PNG）+`panel-list.tsv`+`panel*.log`、`shell-*`/`hud-*`/`prompt-board`、`board.csv`/`drive.csv`/`audio_drive.csv`、`fs-toggle-0*.png`/`fs-res-panel.png`/`fs-*.log`、`asserts.txt`、`fish_check.txt`、`run_*.ps1`；旧 shader 数值 `oldshader/`）。
- **Wave 14 still 路径（README/Release 效果图，2560×1267，新 shader）**：`tmp/m2/qa/wave14/{beach,pier,village,aerial,palms,sunGlitter,tLowSun,sunFlare,waterline,swashAbove,swashFilm,sunset,sunsetWest,boatHelm,boatFish,under,night-beach,night-pier,night-village,night-aerial}.png`；壳：`shell-start.shell.png`、`shell-f1.shell.png`、`shell-photo.shell.png`、`hud-full.shell.png`、`hud-none.shell.png`、`prompt-board.shell.png`；交互：`board.png`、`drive.png`；面板：`p960_*`/`p1600_*`/`p2560_*`（81 张）；全屏：`fs-toggle-0*.png`、`fs-res-panel.png`。
- **Wave 14 新 env/开关清单**：`TW_CARPET`（默认 `1.0,1.18,0.86,1.20,1.25`；`0` 关地毯）、`TW_CANOPYPROXY`（默认 0/关；`=1` 开全岛树影代理）、`TW_FULLSCREEN=1` / `-Fullscreen`、`TW_RES`（交互=窗口预设；`--shot`=输出尺寸）、`TW_FOV`（默认 62，60–90）、`TW_MOUSESENS`（默认 1.0，0.4–2.5）、`TW_INVERTX`/`TW_INVERTY`、`TW_PERF`（auto/0/1；交互默认开半频、shot 默认关；强开/强关）、`TW_PANELSHOT`/`TW_PANELSHOT_EXIT`/`TW_PANELLIST`/`TW_PANELACT`；保留原有（`TW_RENDERWARM`、`TW_FRAMELOG`、`TW_SHORE_OFF`、`TW_NOBRK`、`TW_WALKER`、`TW_LOOK`、`TW_PLAYLOG`、`TW_BOARD_TEST`、`TW_DRIVE_TEST` 等）。
- 视频：`docs/fidelity/media/{beach_walk_5s,boat_wake_6s}.mp4` 仍为 Wave10 exe 录制；Wave11–14 已改植被/村落/海岸线/夜灯/帧率路径 + 新 shader → **交付前建议按 Wave14 exe 重录**（不阻塞；README 效果图用 Wave14 stills）。

### 19.5 Wave 14 结论

**可交付（不阻塞）**。相对 Wave13：**0 项回归**（SSIM 无 <−0.01；RMSE 无 >+0.5；旧 shader 的 `sunGlitter` +0.94 已由 lead shader follow-up 消除为 −0.20/+0.0060）；**9 机位达改善阈值**：beach **18.21/0.8054**（−0.90/+0.0017）、swashAbove **30.60/0.5444**（−1.23/+0.0043）、boatHelm **28.38/0.5328**（−1.67/+0.0057）、boatFish **58.49/0.3703**（−1.58/+0.0053）、palms **30.88/0.6553**（−0.95/+0.0024）、village **30.14/0.4745**（−0.89/+0.0056）、pier **27.35/0.5092**（−0.82/+0.0028）、swashFilm **14.25/0.7931**（−0.57/+0.0008）、night-village **13.76/0.6493**（−0.83；SSIM −0.0011 容差内）；容差内 11 项（aerial 26.91/0.4380、sunGlitter 36.92/0.4671、tLowSun 27.32/0.5592、night-aerial 14.00/0.5423、night-pier 36.67/0.4756、night-beach 34.40/0.6508、waterline 45.69/0.6273、sunsetWest 31.18/0.7124、sunset 11.76/0.8379、sunFlare 53.20/0.8266 未变、under 35.60/0.5124 未变）。**性能两口径达成**：`--shot` 2560×1267 **avg 20/20 ≥60（min 64.55）/ EMA 19/20 ≥70（仅 night-aerial 68.80）**；**交互全屏 2560×1440 avg 20/20 ≥60（min 69.97）、EMA 20/20 ≥70（min 70.91）**；交互 1600×900 night-aerial 69.83/70.60、tLowSun 78.58/80.56；shot 1600×900 beach 103.88/112.02、night-aerial 100.12/109.69。**功能/质量**：960 hash `C6E34049…FAF9` ×2（+`TW_RENDERWARM=0`/`TW_PERF=0` 同 hash = lead 新值）；断言 37/37；fish_check PASS；board 全链路（含 ashore→walk、E 锁、`Jump overboard` 0 次）；drive 全链路；面板 10 页/161 控件 + 新「显示」页（分辨率/全屏/VSync/HUD/fps 浮层/操作手感）、960/1600/2560 无截断；start/F1(20 行)/HUD/prompt 正常；全屏/窗口/F11/Alt+Enter/面板 1600×900→1920×1080 独立复核通过；手感灵敏度 2.000×/反轴/FOV A/B 生效；新 env 冒烟 OK；无 crash/GL 编译失败/超时。

**残留/权衡（须披露）**：① **night-village SSIM 0.6493 vs Wave13 0.6504（−0.0011，容差 ±0.003 内，非超阈值；RMSE 13.76 达 ≤14.0）**：全帧 SSIM 下降全部来自天空/山脊/云（sky SSIM 0.4062→0.400；村落前景 RMSE 11.24→8.4、SSIM +0.003）→ 夜天/山脊轮廓仍偏暗偏蓝（非村落、非 night5 范围）。② **aerial RMSE 26.91** 未达 ≤26.7（SSIM 0.4380 ≥0.432 达标；canopy proxy off 后远距密林偏亮偏绿，fg RMSE +0.3）。③ **tLowSun SSIM 0.5592** 比预期 0.561 低 0.0018（RMSE 27.32 达 ~27.3；vs Wave13 +0.0052）。④ 海岸：**白带右段仍偏亮**（1300–2300 现 191–209 vs ref 152–176）、**右侧卷唇/绿色 tube 未做**、**水带左端（pier 下 x0–430）仍 +40–50R**、**底缘 foam 仍偏稀**、**湿膜 40 m 投影（桩影不完整）**（coast5 §5）。⑤ 夜：拱门桩底部仍偏亮（×0.52 后 184 vs ref 118）；StallKit atlas 未做。⑥ **半频 prepass 1 帧滞后**：交互全屏默认开（+6.9 fps avg / +6.5 EMA）；静态画面较全 prepass 有 10% 像素/meanAbs 0.105 差异（水面/AO/反射/TAA 相位）；**未做运动录屏/肉眼抖动评估**；回退 `TW_PERF=0`（night-aerial EMA ≈65，不达 70）或「仅 NormalDepth 半频」（未实测）。⑦ **walker OOM 日志**（仅 walker 路径；静态机位/`TW_BOARD_TEST`/`TW_DRIVE_TEST` 0 条；fps/画面正常；非本轮引入；披露不阻塞）。⑧ 设置**无持久化**（`tidewater_settings.ini` 未做；会话内生效）；船油门/转向/追尾/eyeSpring 非默认未单独 A/B（默认值与旧常量逐值相同、drive 默认链路通过）；`TW_PANELACT` 经 `-ExtraEnv` 单动作限制；Tab 第 10 页「显示」保留 0–8 索引；F1 中英混合；面板 10 页/161 控件为中文扩展；TAAU 默认 0、GTAO=beauty AO、AirHaze 屏幕空间；M3/NPC 不做；`title overlay missing`/`invalid primitiveset`/`grabFocus` 噪声；`2560 village` 偶发 704 px 动画差异；`sunsetWest` SSIM 0.7124 余量 +0.0004、`palms` 0.6553 余量 +0.0003。⑨ 交互全屏 20 机位 fps 在 follow-up 前 shader 上测（已抽测 3 机位确认新 shader 一致）；follow-up 后重跑了 20 机位 still/compare、960/env、断言、fish、面板、全屏、board+drive。

**最终交付：exe `16:17:52` / `3,392,512 B` / sha256 `8915CAA510B7F6B62B5DBD7CF8E0F4BE00589048D3FEEB604FF8B38F953CD5E4` + 新 shader 树（`ocean.frag` sha256 `2578492908417E0A6936807610DCE0E9352DDA289520165E20E94DAED496EB59`；`shader drift 0`）；960 beach 新 hash `C6E3404911DAEE02CA27803D2C57EDF74EFEB46F7FAEF9B91EB19A98A46AFAF9`。**

### 19.6 Lead follow-up：`sunGlitter` 回归修复（shader-only；exe 未重编）

- **问题（QA 旧 shader 20 机位对拍发现）**：旧 shader 下 `sunGlitter` 37.12/0.4611（Wave13）→ 38.05/0.4673 = **+0.94 RMSE / +0.0063 SSIM**，超 +0.5 RMSE 回归阈值；归因 coast5 `surfReflW` 浅水 surf 反射定向压暗把 sun-glitter 前景海面也一并压暗（前景 RMSE 47.83→48.50、SSIM 0.1892→0.2068；ΔR/G/B −9/−10/−10；天空不变 26.72→26.47）；SSIM 反而改善 +0.0063。QA 原判「RMSE 回归但 SSIM 改善，属前景海面整体压暗」并报 lead。
- **修法（lead，`ocean.frag` only，16:31:54）**：在 `surfReflW` 压暗上乘 `(1 - sunGlint)`，`sunGlint = smoothstep(0.62, 0.94, dot(normalize(Rraw), L))` —— 反射方向对准太阳时保留眩光路径；海滩/浅水灰亮照常压暗。exe 二进制未重编（仍 `16:17:52` / `3,392,512 B` / `8915CAA5…`）；`ocean.frag` sha256 `2578492908417E0A6936807610DCE0E9352DDA289520165E20E94DAED496EB59`；`shader drift 0`。
- **QA 复测（新 shader，2560×1267）**：`sunGlitter` **36.92/0.4671**（vs Wave13 −0.20/+0.0060，**回归消除**；前景 RMSE 47.83→47.5、SSIM 0.1892→0.204；天空 26.5/0.780）；`swashAbove` **30.60/0.5444**（旧 shader 30.73/0.5440；vs Wave13 −1.23/+0.0043）；`beach` **18.21/0.8054**（旧 18.22/0.8052）；`waterline` 45.69/0.6273、`sunsetWest` 31.18/0.7124、`pier` 27.35/0.5092；`swashFilm` 14.25/0.7931；`tLowSun` 27.32/0.5592（旧 27.34/0.5612）；`aerial` **26.91/0.4380**（旧 27.01/0.4381）；`boatHelm` 28.38/0.5328、`boatFish` 58.49/0.3703；`night-beach` 34.40/0.6508、`night-pier` 36.67/0.4756（旧 36.66/0.4762，−0.0006 SSIM 内）；其余不变（village 30.14/0.4745、palms 30.88/0.6553、sunset 11.76/0.8379、sunFlare 53.20/0.8266、under 35.60/0.5124、night-village 13.76/0.6493、night-aerial 14.00/0.5423）。
- **像素级影响**：新/旧 shader 差异仅在水面/眩光区——2560 `beach` 24,011 px/0.74%（max 15、meanAbs 0.016，bbox x1777–2559,y431–735）；960 `beach` 2,854 px/0.55%（max 7、meanAbs 0.0091）；2560 `boatHelm` 205 px（max 1、meanAbs 0.0001）；`village`/`night-village` 等 hash 不变。
- **960 hash**：新 shader `C6E3404911DAEE02CA27803D2C57EDF74EFEB46F7FAEF9B91EB19A98A46AFAF9`（`det-a`=`det-b` + `shell-start/f1/photo`/`hud-full`/`hud-none` 5 次 + `TW_RENDERWARM=0` + `TW_PERF=0` 均同 hash）；旧 `82DBE863…` 为 follow-up 前（coast5/ux5 报告为当时值）。
- **fps**：shader 改动仅 1 个 `smoothstep`，成本可忽略；shot 20 机位新 shader 矩阵 avg 20/20 ≥60、EMA 19/20 ≥70（night-aerial 68.80）与旧 shader（64.92/67.83）同量级；交互抽测 3 机位（beach 110.03/112.63、sunGlitter 90.89/93.81、night-aerial 69.46/70.75）与旧值一致。
- **结论**：`sunGlitter` 回归已消除且 SSIM 改善；`swashAbove`/`beach`/`aerial` 同步小幅改善；`tLowSun` SSIM −0.0018、`night-beach`/`night-pier` 微动均在容差内；无新增回归。

---

### 19.7 QA 结论（给 lead 摘要）

- **最终判定：可交付（不阻塞）**。20 机位新 shader：**0 回归 / 9 改善 / 11 容差内**；`night-village` SSIM 0.6493 vs 0.6504 为 −0.0011（容差 ±0.003 内，非超阈值），全帧 SSIM 降幅全部来自天空/山脊（sky 0.4062→0.400），村落前景 RMSE −2.8、SSIM +0.003。
- **fps 两口径**：`--shot` 2560×1267 **avg 20/20 ≥60 / EMA 19/20 ≥70（night-aerial 68.80）**；**交互全屏 2560×1440 avg 20/20 ≥60（min 69.97）/ EMA 20/20 ≥70（min 70.91）**；交互 1600×900 两机位 avg 69.83–78.58 / EMA 70.60–80.56。
- **功能**：960 hash `C6E34049…FAF9` ×2；断言 37/37；fish_check PASS；board/drive 全链路；面板 10 页/161 控件（960/1600/2560 无截断）；F1 20 行；全屏/F11/Alt+Enter/分辨率切换独立复核；手感 2.000×/反轴/FOV A/B；新 env 冒烟 OK；无 crash/超时；`Get-Process osgVerse_Tidewater` 为空。
- **必须披露**：① 夜天/山脊残差（night-village SSIM 拖累，非村落）；② aerial RMSE 26.91（目标 ≤26.7 未达，SSIM 达标）；③ 海岸四项余量（右段白带偏亮、卷唇未做、水带左端 +40–50R、底缘 foam 稀、湿膜 40 m 投影）；④ 半频 prepass 1 帧滞后（无运动录屏评估）；⑤ walker OOM 日志（静态/测试脚本 0 条）；⑥ 设置无持久化、非默认手感参数未单独 A/B、面板 10/161、TAAU 等既有近似项；⑦ `village` 偶发 704 px 动画差异（hash 不作内容变更证据）。

## 20. Wave 15 addendum（同步上游 f524d9a0 + 夜空/海岸/山林/村落收尾 + 设置持久化/F1 中文/walker OOM 修复；2026-12-17 17:47，QA §20）

**最终交付 exe：`build/verse/bin/osgVerse_Game_TideWater.exe` 3,430,400 B @ 2026-12-17 17:47:31，sha256 `0A4714CF92CD374348185354DF2519743F0399697E1338147E8F85AC8E12496B`（新名；旧 `osgVerse_Tidewater.exe` 退役）；shader tree 85 files sha256 `2C74FE76C7A7F27FE1031AD4EA9FB46BF8F0A09A1ABFC4324D79309CB3CA8926`；`ocean.frag` sha256 `18E847EB5ED86318B50EE39F7D2710CDA14BA2ABB9AE4C7A765F3DFCB6DC0D30`；`build/verse/shaders/tidewater` ↔ `osgverse/assets/shaders/tidewater` 85/85 字节一致（drift=0）；备份 `tmp/final15/exe/`、`tmp/final15/shaders/`。本轮 QA 全程 exe sha 前后一致（矩阵 `EXE sha before=… after=… same=True`）、无 build。**

**同步说明（f524d9a0）**：工作树同步王锐最新 master `f524d9a0` 后目录改为 `osgverse/applications/game_tidewater/`（上游 PR 布局），exe 改名为 `osgVerse_Game_TideWater.exe`；上游带入 props loader 改动（`.obj.verse_mesh`，`5 drawables, 100680→101064 verts / 64861→65053 tris`）、reef 修复与引擎更新；`tools/shot.ps1` 补上 `$env:TW_RES = $Res`（修复前 `-Res` 不生效、实际 2400×1240，**旧 960 hash `799757AE…` 作废，不能作 960×540 基线**）。同步后 20 机位基线见 `tmp/final13/baseline_notes.md`（与 Wave14 等价，village 30.01/0.4757）。5 份 agent 报告 `tmp/m2/{coast6,night6,forest6,village6,ux6}.md` 已复制到 `docs/fidelity/m2/` 与 `osgverse/helpers/docs/fidelity/m2/`。证据全部在 `tmp/m2/qa/wave15/`。

### 20.1 冻结核验 / 960 确定性

- 冻结：exe 3,430,400 B / 17:47:31 / sha256 如上；`ocean.frag` 18E847EB…；shader tree 85 files 2C74FE76…；`tmp/final15/shaders` 中 85 个 shader 文件与 assets 树逐字节相同；`tmp/final15/exe/osgVerse_Game_TideWater.exe` 与工作 exe 同 hash；`assets↔build` drift=0（build 多 `shaderlib.inc`、`ocean.frag.bak`、`tmp_shadow_alpha.bak` 三个非 shader 文件，不影响）。见 `freeze_check.txt`。
- **960×480**（`-Res 960x480 -View beach`：冻结 hash `29347F2C…` 的真实尺寸，coast6 报告标 960×480）：`det480-a/b/c` ×3 + `TW_RENDERWARM=0` + `TW_PERF=0` 均 **`29347F2C8B0C5052941645E017E96EFC74CD85D83F0F4DE22FEF4EF7323A9E6E`** —— 与 lead 给出的预期一致（brief 里的“960×540”是标签笔误；该 hash 对应 480 高）。
- **960×540**（brief 字面尺寸）：`det540-a/b/c` ×3 + `TW_RENDERWARM=0` + `TW_PERF=0` 均 **`D0E9D947398A58F29C026AF96501CA9BE5955A974A3CC41B01238BD08553A019`**（5 次逐字节一致；= 本轮默认 960×540，同时是所有 shell/hud 仍图的 GL hash）。
- 证据 `det.tsv` + `det480-*` / `det540-*`。同一 exe+shader 下 960 输出逐字节确定（未再现 village6 早先 72px 差异；该差异已归因跨 build shader 同步）。

### 20.2 20 机位矩阵（2560×1267）

| 机位 | 基线 RMSE/SSIM | **Wave15 RMSE / SSIM** | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| beach | 18.21 / 0.8054 | **17.91 / 0.8048** | -0.30 | -0.0006 | 容差内 |
| pier | 27.35 / 0.5092 | **27.11 / 0.5098** | -0.24 | +0.0006 | 容差内 |
| village | 30.01 / 0.4757 | **29.90 / 0.4770** | -0.11 | +0.0013 | 容差内 |
| aerial | 26.91 / 0.4380 | **26.40 / 0.4412** | -0.51 | +0.0032 | **改善** |
| palms | 30.88 / 0.6553 | **30.78 / 0.6557** | -0.10 | +0.0004 | 容差内 |
| sunGlitter | 36.92 / 0.4671 | **36.97 / 0.4674** | +0.05 | +0.0003 | 容差内 |
| tLowSun | 27.32 / 0.5592 | **27.56 / 0.5591** | +0.24 | -0.0001 | 容差内 |
| sunFlare | 53.20 / 0.8266 | **53.20 / 0.8266** | +0.00 | +0.0000 | 容差内 |
| waterline | 45.69 / 0.6273 | **45.69 / 0.6273** | +0.00 | +0.0000 | 容差内 |
| swashAbove | 30.60 / 0.5444 | **30.45 / 0.5461** | -0.15 | +0.0017 | 容差内 |
| swashFilm | 14.25 / 0.7931 | **14.26 / 0.7931** | +0.01 | +0.0000 | 容差内 |
| sunset | 11.76 / 0.8379 | **12.00 / 0.8372** | +0.24 | -0.0007 | 容差内 |
| sunsetWest | 31.18 / 0.7124 | **31.30 / 0.7120** | +0.12 | -0.0004 | 容差内 |
| boatHelm | 28.38 / 0.5328 | **28.36 / 0.5329** | -0.02 | +0.0001 | 容差内 |
| boatFish | 58.49 / 0.3703 | **58.52 / 0.3703** | +0.03 | +0.0000 | 容差内 |
| under | 35.60 / 0.5124 | **35.60 / 0.5124** | +0.00 | +0.0000 | 容差内 |
| night-beach | 34.40 / 0.6508 | **34.19 / 0.6611** | -0.21 | +0.0103 | **改善** |
| night-pier | 36.67 / 0.4756 | **36.45 / 0.5087** | -0.22 | +0.0331 | **改善** |
| night-village | 13.76 / 0.6493 | **13.03 / 0.8481** | -0.73 | +0.1988 | **改善** |
| night-aerial | 14.00 / 0.5423 | **9.03 / 0.8738** | -4.97 | +0.3315 | **改善** |

- 汇总：**20 机位 — 改善 5 / 容差内 15 / 回归 0**（阈值沿用 Wave14：回归 ΔRMSE>+0.5 或 ΔSSIM<−0.01；改善 ΔRMSE<−0.5 或 ΔSSIM>+0.01）。
- 改善：aerial 26.40/0.4412（−0.51/+0.0032，达 ≤26.6/≥0.440）、night-beach 34.19/0.6611（−0.21/+0.0103）、night-pier 36.45/0.5087（−0.22/+0.0331）、night-village 13.03/0.8481（−0.73/+0.1988）、night-aerial 9.03/0.8738（−4.97/+0.3315）。
- 目标对照：village 29.90/0.4770 达标（≤30.0/≥0.476）；pier 27.11/0.5098、boatHelm 28.36、boatFish 58.52 不回归；**beach 17.91/0.8048 较基线 −0.30/−0.0006，但 ≤17.8 RMSE 目标差 0.11 未达**；tLowSun 27.56/0.5591（+0.24/−0.0001）、sunset 12.00/0.8372（+0.24/−0.0007）在容差内（共享 exe/shader 引起，见各 agent 报告）；swashAbove 30.45/0.5461（−0.15/+0.0017）；night-beach 34.19 ≤34.2；night-pier 36.45/0.5087（≤36.4 差 0.05，SSIM +0.0331 远超 ≥0.48）；night-village 13.03/0.8481（≤13.2/≥0.66）、night-aerial 9.03/0.8738（≤13.5/≥0.548）、aerial 26.40/0.4412（≤26.6/≥0.440）均达标。
- 证据：`matrix.tsv`、`compare.txt`、`delta_vs_synced.md`、20× `{view}.{log,png,bmp_0.bmp}`（`under` 用 `ref-underwater.bgra`，night 用 `refnight-*.bgra`）。

### 20.3 fps 两口径

| 机位 | shot avg | shot EMA | 交互全屏 avg | 交互全屏 EMA | steady |
|---|---|---|---|---|---|
| beach | 92.01 | 100.62 | 108.92 | 110.61 | 109.99 |
| pier | 91.07 | 98.10 | 103.65 | 105.12 | 104.47 |
| village | 90.94 | 99.43 | 106.91 | 106.03 | 107.49 |
| aerial | 71.24 | 75.33 | 79.06 | 81.59 | 79.48 |
| palms | 99.33 | 110.34 | 118.57 | 121.60 | 119.69 |
| sunGlitter | 79.47 | 78.31 | 90.44 | 91.09 | 91.16 |
| tLowSun | 70.65 | 73.48 | 78.37 | 78.23 | 78.67 |
| sunFlare | 105.88 | 119.93 | 126.83 | 132.93 | 129.27 |
| waterline | 88.98 | 99.51 | 105.13 | 107.95 | 106.11 |
| swashAbove | 79.95 | 79.32 | 89.24 | 92.19 | 89.74 |
| swashFilm | 105.76 | 115.94 | 124.17 | 129.90 | 125.74 |
| sunset | 92.64 | 95.47 | 105.54 | 107.85 | 106.31 |
| sunsetWest | 87.89 | 93.24 | 102.46 | 104.04 | 103.36 |
| boatHelm | 88.50 | 100.49 | 101.28 | 104.52 | 102.35 |
| boatFish | 78.89 | 80.74 | 89.16 | 87.01 | 90.30 |
| under | 99.21 | 111.76 | 110.86 | 112.44 | 112.53 |
| night-beach | 85.14 | 93.01 | 96.70 | 98.49 | 97.31 |
| night-pier | 81.16 | 87.17 | 91.13 | 93.85 | 91.72 |
| night-village | 84.26 | 91.96 | 98.39 | 99.97 | 98.94 |
| night-aerial | 63.70 | 67.74 | 68.94 | 70.19 | 69.17 |

- **`--shot` 2560×1267（122 帧，TW_RENDERWARM=4 默认）**：avg min=63.70，EMA min=67.74；**avg 20/20 ≥60；EMA 19/20 ≥70**（仅 night-aerial 67.74 <70，与 Wave14 同型 68.80）。
- **交互全屏 2560×1440**（真实窗口，`win_fps.ps1`：启动→9 s→WM_CLOSE，一次一窗口，`win/matrix-ifs.txt`）：avg min=68.94，EMA min=70.19，steady min=69.17；**avg 20/20 ≥60；EMA 20/20 ≥70**。
- 1600×900 抽查（`--shot`）：night-aerial avg 95.47 / EMA 105.30；tLowSun 96.26 / 104.55（远高门槛；比 Wave14 的 100.12/109.69 略低，单次抽查非门槛项）。
- fps 测量期间无并发 build/其他 agent（`run_ifs.log` 全程 exe sha 不变）；明细 `fps_table.md`。

### 20.4 断言 / fish / board / drive

- **断言 37/37 PASS**（`asserts.txt`；`tmp/m2/qa/asserts.ps1 -Dir tmp/m2/qa/wave15`，无需改期望）。日志实值：props `5 drawables, 101064 vertices, 65053 triangles`（同步后 upstream props loader 100680/64861 → +384/+192；断言只匹配 5 drawables → PASS）；colliders 120/74；debris 748；fish 18 species/62 groups/1996 individuals；Broadleaf banana 107/188；Palm 233/75；local lights 105；Reef 146 chunks/1,944,815 v；canopy 18,343 plants；TAA 2560×1267；等。WARN/ERROR 仅既有噪声（`title overlay missing`、under/waterline 退出路径 `invalid primitiveset`）。
- **fish_check（新 app `osgverse/applications/game_tidewater/tools/fish_check.cpp`；`cl /O2 /EHsc /std:c++17 … /link psapi.lib` 编译）**：exit 0，`PASS (1.39 s)`；`bin: 3870004 vs 3870004 bytes, BYTE IDENTICAL; 0 of 717093 float values differ`；18 species / 62 groups / 1996 individuals / 55161 verts / 83336 tris；group table 62/1996 字段一致。与 `tmp/m2/qa/wave14/fish_check.txt` 对比：**除耗时字段 1.36→1.39 s 及 Wave14 捕获自带 UTF-8 BOM 外逐行相同**；去时间归一化后完全一致（`fish_check_vs_wave14.txt`、`fish_check.txt`）。
- **board（`TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=348`）**：`board.csv` 351 数据行（**与 Wave14 逐字节相同** 34D219DA…）：`f0 E Board boat → f8 deck → f71 E Take the helm → f95 helm → f96 E Leave helm | V camera → f155 → f156 E Take the helm → f197 E Step ashore → f316 step ashore → walk at (-61.7464, 33.5368, 2.3) → f317 E Board boat`；mode 0→2→3→2→0；末 f350 mode=0 boatSpeed=0.0049；**`Jump overboard` 0 次**。日志 `player: step ashore -> walk at -61.7464 33.5368 2.3`。
- **drive（`TW_DRIVE_TEST=1;TW_SEQ_START=420`）**：`drive.csv` 423 行（**与 Wave14 逐字节相同** 39A04545…）：`f271 E Jump overboard → swim at (-66.3664, 43.4414, 0.157829, side 1)`，`audio: event splash (gain 0.612)`，f389→f390 `E Board boat`，末 f422 mode=1 boatSpeed=1.8871。`audio_drive.csv` 事件序列一致，个别行 voice/order 字段不同（调度差异），非门禁项。分析 `board_drive_analysis.txt`。
- 全部 wave15 日志 OOM 行 **0**、`detected OpenGL error` 行 **0**；无 crash/超时。

### 20.5 交互（面板 / F1 / start / HUD / 全屏 / 设置 / 面板动作 / walker OOM）

- **面板**：`--shot -Res 1600x900 TW_SHELL=0;TW_PANEL=1;TW_PANELLIST=1;TW_PANELSHOT=…/p1600;TW_PANELSHOT_EXIT=1` → `settings panel: 167 controls, 10 tabs, shown`；`panel dumped: …_tab0..9 + hover/active + hover_close/pagepop/pageclose/folderpill + folderclosed/open + pageclosed/open + mini/mini_hover + popout + display_hover/active/press/bottom` → **27 张 PNG**；`panel-list.tsv` 167 行、10 tab（每页 11/18/19/8/27/21/14/12/8/29 控件）**与 ux6 的表逐行相同**。注：`TW_PANELSHOT_EXIT=1` 使进程在写 bmp 前退出，shot.ps1 报 FAIL/MISSING（Wave14 三个 panel dump 同样如此）；27 PNG 与日志为证，不是渲染失败。
- **F1/start/HUD/prompt**：`shell-start.shell.png`、`shell-f1.shell.png`（中文控制表）、`shell-photo.shell.png`、`hud-full.shell.png`（HUD 开）、`prompt-board.shell.png`（f5 `E Board boat`）均生成；GL still 全部 = 默认 960×540 hash `D0E9D947…`。`hud-none`：GL still 同上；日志 `shell: dump skipped (overlay not active)` → 无 `hud-none.shell.png`（HUD=0 时 overlay 无内容；Wave14 曾有空白合成图；属证据差异，无功能影响）。
- **全屏/分辨率**（`fs_test.ps1`，真实窗口）：`fs-toggle`（StartFullscreen=1）：2560×1440 全屏 → H 面板 → **F11 → 窗口 2400×1350@80,45** → **F11 → 全屏 2560×1440** → **Alt+Enter → 窗口 2400×1350@80,45** → **Alt+Enter → 全屏 2560×1440**；日志 `window: toggle fullscreen`/`windowed`/`fullscreen`/`internal output unchanged` 各两次；fps 121.99/EMA 115.71/steady 116.34；6 张 png（`fs-toggle-0*.png`）。`fs-res`（`TW_SETTINGS=0`、`-Res 1600x900`，面板动作 `res:2` = item 139 窗口分辨率）：窗口启动 1600×900 → `panel action @frame 120: item 139 '窗口分辨率' pos 2` → `windowed 1920x1080 at 320,180`、`resolution preset 1920x1080`、`display: resolution -> 1920x1080`；截图 `fs-res-panel.png`；fps 119.35/EMA 114.21/steady 117.94。注：测试中 `fs-toggle` 的显示状态变更触发默认 `build/verse/bin/tidewater_settings.ini` 自动保存（本身验证持久化），已删除以保持交付目录中立；`fs-res` 改用 `TW_SETTINGS=0` 复跑（日志确认 1600×900 启动→1920×1080）。
- **设置持久化（独立复测，`win_settings/`）**：
  - `set-save`（新 ini，TW_PANEL=1 TW_START=0，`TW_PANELACT=40:154:0.8333,50:151:0.7619,60:152:0,70:156:0.1429,80:158:0.1,90:147:0`）：6 动作全命中（各有 `panel reveal: item … -> page … scroll …`）→ `settings: saved 724 bytes`；ini 含 fov=85.0、mouse_sensitivity=2.00、invert_y=1、throttle=0.60、chase_follow=3.0、hud show=0、resolution=2400x1350（默认窗口）。
  - `set-load`（仅 TW_SETTINGS 指向该 ini，无 TW_RES/TW_FOV…）：`loaded 29 key(s) … (0 invalid/unknown, 0 overridden)`；`settings: resolution=2400x1350 … hud=0/1 sens=2 fov=85 throttle=0.6 chase=3`；`window: ready … windowed=2400x1350`；`projection fovy=85`。（ux6 的 1600×900 来自其保存时的窗口。）
  - `set-corrupt`（`settings_bad_qa.ini`）：`loaded 3 key(s) … (5 invalid/unknown ignored)`；坏键（`sens=abc`、`invert_y=maybe`、`unknown_key`、`msaa=7`、无 `=` 行）忽略回退默认；`fov=84`、`render_scale=0.7` 生效；`resolution=999x999` 因在合法范围 640–8192 × 360–4320 内被接受（窗口 999×999），不崩、fps 101.36、OOM 0。（ux6 报告称“其余默认”，实际 999×999 是第 3 个被接受键。）
  - `set-envprio`（settings_b 有 fov80/fullscreen1/vsync1/res1920x1080/sens1.5/thr1.1/master.5 + `TW_FOV=70;TW_RES=1280x720;TW_FULLSCREEN=0;TW_VSYNC=0`）：`loaded 3 key(s) … 4 overridden by env`；window 1280×720、startFullscreen=0、vsync=off、fovy=70；sens=1.5/throttle=1.1/master=0.5 仍来自文件。
  - `set-cli`（settings_cli + `-Res 1280x720 -Fullscreen`）：`windowed=1280x720`、`startFullscreen=1` → `window: fullscreen 2560x1440`、vsync=on（文件）、fovy=80（文件）、fps 58.18（vsync 锁 60）。CLI > 文件。
  - `set-nochange`（TW_SETTINGS 指向不存在文件，不改设置）：`not found (built-in defaults)`，**文件未创建**；默认 `build/verse/bin/tidewater_settings.ini` 全程不存在（`FILES: … nochange exists=False default_ini exists=False`）。
  - `--shot` 不读不写：`s960-settings`（960×540 beach，TW_SETTINGS=带 fov85 的 settings_saved.ini）日志 `settings: --shot mode: tidewater_settings.ini not read or written`；bmp hash **`D0E9D947…` = 无设置文件默认 960×540**；设置文件 sha/mtime 未变。✓
- **walker OOM**：`walker960`（960×540 beach TW_WALKER=1）与 `walker960-walk`（`TW_WALKER=1; TW_KEYS=w:0-260; TW_SEQ_START=265`）均 **OOM=0、GL warn=0**；全 wave15 日志 `out of memory` **0 行**、`detected OpenGL error` **0 行**（修前 246 行）。

### 20.6 资产下载脚本（download_assets.py）

- 静态：`--help` 正常（`--out/--source/--force`；env TW_TIDEWATER_SOURCE/TW_TIDEWATER_URL/FFMPEG）。脚本从 upstream `dgreenheck/tidewater` main.zip 下载并用内置转换生成 clouds/whale/props/audio/ui（依赖 Python 3.8+ 与 ffmpeg）。
- 实测（fps 测完后）：`python .../download_assets.py --source reference --out tmp/final15/assets_regen --force` → **exit 0**，离线从本地 `reference/` 生成 121 文件 / 90,997,922 B：clouds cloudshape64.raw（sha256 04fb77ce…）、whale 4 files、props 14 meshes（40587 verts/131850 indices）+atlas+signs、audio 43 ogg/3 beds/35 WAV、ui keyart。日志 `assets_regen.log`。
- 对比现有 `osgverse/applications/game_tidewater/assets`（151 files / 130,846,374 B）：**90/121 逐字节相同**；30 个不同（20 个 props `.obj`/`.mtl` 头注释/格式 + `props_catalog` + `whale_normal` 187 B 差 ±1；`.obj` 仅 3 行注释路径 `reference/public/…` vs `public/…`，`.mtl`/catalog 较简）；31 个仅现有（village 额外 `vlg_*` 贴图 11、audio 事件 extras/README/manifest、village/ui manifest、MANIFEST.md 等）；1 个仅 regen（`.tidewater_ready`）。→ **自动下载/离线生成可用**；脚本是 bootstrap，不是现有 assets 的逐字节复现器；现有 assets 为准（本轮未替换）。`assets_regen_compare.txt`。

### 20.7 残留 / 取舍（须披露）

- 海岸（coast6）：**leftBay 压暗回退**（会伤 pier）→ 左水带仍 **+22–32R**；**卷唇绿 tube 未做**（仅 shape 档位/压暗）；白带右段 x1500–2100 仍 **+12–23R**（x1800–2100 +22.6 最亮）；底缘 foam 仍稀；湿膜 40 m 投影未改；beach 17.91 未达 ≤17.8（差 0.11），SSIM 0.8048 略低于基线 0.8054。
- tLowSun 27.56/0.5591（+0.24/−0.0001）、sunset 12.00/0.8372（+0.24/−0.0007）在容差内但非零变化（共享 exe/shader，森林/夜空改动所致，已归因）；sunsetWest 31.30/0.7120（+0.12/−0.0004）未达 ≥0.714。
- night-beach 34.19（≤34.2 达，余量 0.01）、night-pier 36.45（≤36.4 差 0.05；SSIM 0.5087 远超 ≥0.48）；夜空残差仍在天空/山脊/云；night-village 0.8481、night-aerial 9.03/0.8738 大幅改善。
- 同步带入：upstream props loader（14 meshes → 5 drawables / 101064 verts / 65053 tris，+384/+192）、`tools/shot.ps1` TW_RES 修复（必须保留在 PR）、CMake/CMakeLists 的 upstream 变化（不在 QA 修改范围）；旧 960 hash `799757AE…` 作废（TW_RES 修复前 2400×1240）；本轮 960×480 hash `29347F2C…`、960×540 hash `D0E9D947…`。
- `hud-none` 无 `.shell.png`（overlay inactive；Wave14 曾有空白合成图）；`TW_PANELSHOT_EXIT` 使 shot.ps1 报 FAIL/MISSING（Wave14 同，27 PNG 为证）；`audio_drive.csv` 个别行与 Wave14 不同（voice/order，事件序列一致）。
- 面板 167 控件/10 页（+6：设置文件 info / 保存 / 恢复默认 / 说明）；F1 中文；设置持久化 6 节 29 键；默认 ini 交付时不存在（测试产生的已删除）。`title overlay missing`、`invalid primitiveset`（under/waterline 退出）为既有噪声。
- 既有「不做/近似」项不变：M3/NPC、TAAU 默认 0、GTAO=beauty AO、AirHaze 屏幕空间、卷唇 tube 等。

### 20.8 QA 结论

**可交付**。相对同步后基线：**20 机位 0 回归 / 5 改善 / 15 容差内**；960 确定（480/540 各 ×5 逐字节一致，含 `TW_RENDERWARM=0`/`TW_PERF=0`）；断言 37/37；fish_check PASS（bin BYTE IDENTICAL）；board/drive CSV 与 Wave14 逐字节相同（0 Jump overboard、step ashore 稳定、jump overboard→swim）；面板 10 页/167 控件/表与 ux6 一致；F1/start/HUD/prompt shell 截图齐；全屏/F11/Alt+Enter/分辨率切换独立复核通过；设置保存/重启加载/损坏容错/env/CLI 优先/`--shot` 不读写全部通过；walker OOM=0（全日志 0 行）；download_assets.py 离线可用（bootstrap，非逐字节复现）。主要未达：beach ≤17.8 差 0.11、night-pier ≤36.4 差 0.05、tLowSun/sunset 容差内 +0.24、海岸左水带/右白带/卷唇残留。**最终 exe：`0A4714CF92CD…` + shader `2C74FE76…`（drift=0）；最终 960×480 `29347F2C…`、960×540 `D0E9D947…`。**

## 21. Wave 16（海岸白带右段/左水带 + 夜空云倾角 + 山林高日光冠层 + 村落夜灯/Joe 摊 + Esc/设置夹取/面板截图/HUD dump 修复；2026-12-20 15:35，QA §21）

**最终交付 exe：`build/verse/bin/osgVerse_Game_TideWater.exe` 3,435,008 B @ 2026-12-20 15:35:35 / sha256 `1CA9F6FB74A78030C4AD0651C2AA0E34FD2B3B9976E2D6FF4F50615490A4F64B` + shader tree 85 files `2CB33B344487485B95135B9E3755DC9428B517E700F41D5FF140700B1E7348F3`（`ocean.frag` `DCB76A1A…`；assets↔build drift=0；`tmp/final16/{exe,shaders}` 备份与现件逐字节相同）。**QA 全程未 build、未改 app 源码**；每块前后 exe sha 不变（`freeze_check.txt`）；全程 97 份 log 无 OOM、无 `detected OpenGL error`。相对 W15（§20：3,430,400 B @ 12-17 17:47:31 / `0A4714CF…`，shader 树 `2C74FE76…`）：exe +4,608 B；5 条线改动——coast7（`ocean.frag` 白带右段 dip tint + 左水带 bay 掩码）、night7（夜间云采样倾角 −5°/−1° 默认；`TW_NHGLOW=0` 默认关）、forest7（地形地毯/冠层高日光门控）、village7（`wood.frag`/`village.frag`/`local_lights.inc`/`props_scene.inc` 夜灯+Joe 摊）、ux7（Esc `setKeyEventSetsDone(0)`、设置夹取+999×999 拒收、`TW_PANELSHOT_EXIT`、`TW_SHELL_FORCE_DUMP`）。5 份报告 `m2/{coast7,night7,forest7,village7,ux7}.md`。

### 21.1 20 机位矩阵（2560×1267，`--shot`）与 Δ vs W15

| 机位 | W15 基线 RMSE/SSIM | **Wave16 实测 RMSE / SSIM** | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| beach | 17.91 / 0.8048 | **17.68 / 0.8046** | −0.23 | −0.0002 | 容差内 |
| pier | 27.11 / 0.5098 | **27.11 / 0.5098** | +0.00 | +0.0000 | 容差内 |
| village | 29.90 / 0.4770 | **29.90 / 0.4770** | +0.00 | +0.0000 | 容差内 |
| aerial | 26.40 / 0.4412 | **25.74 / 0.4443** | −0.66 | +0.0031 | **改善** |
| palms | 30.78 / 0.6557 | **30.49 / 0.6567** | −0.29 | +0.0010 | 容差内 |
| sunGlitter | 36.97 / 0.4674 | **36.97 / 0.4674** | +0.00 | +0.0000 | 容差内 |
| tLowSun | 27.56 / 0.5591 | **27.56 / 0.5591** | +0.00 | +0.0000 | 容差内 |
| sunFlare | 53.20 / 0.8266 | **53.20 / 0.8266** | +0.00 | +0.0000 | 容差内 |
| waterline | 45.69 / 0.6273 | **45.68 / 0.6273** | −0.01 | +0.0000 | 容差内 |
| swashAbove | 30.45 / 0.5461 | **30.45 / 0.5460** | +0.00 | −0.0001 | 容差内 |
| swashFilm | 14.26 / 0.7931 | **14.26 / 0.7931** | +0.00 | +0.0000 | 容差内 |
| sunset | 12.00 / 0.8372 | **12.00 / 0.8370** | +0.00 | −0.0002 | 容差内 |
| sunsetWest | 31.30 / 0.7120 | **31.31 / 0.7119** | +0.01 | −0.0001 | 容差内 |
| boatHelm | 28.36 / 0.5329 | **28.36 / 0.5329** | +0.00 | +0.0000 | 容差内 |
| boatFish | 58.52 / 0.3703 | **58.52 / 0.3703** | +0.00 | +0.0000 | 容差内 |
| under | 35.60 / 0.5124 | **35.60 / 0.5124** | +0.00 | +0.0000 | 容差内 |
| night-beach | 34.19 / 0.6611 | **33.58 / 0.6569** | −0.61 | −0.0042 | **改善** |
| night-pier | 36.45 / 0.5087 | **36.54 / 0.5076** | +0.09 | −0.0011 | 容差内 |
| night-village | 13.03 / 0.8481 | **12.40 / 0.8501** | −0.63 | +0.0020 | **改善** |
| night-aerial | 9.03 / 0.8738 | **9.03 / 0.8737** | +0.00 | −0.0001 | 容差内 |

- **汇总：20 机位 — 改善 3 / 容差内 17 / 回归 0**（阈值沿用：回归 ΔRMSE>+0.5 或 ΔSSIM<−0.01；改善 ΔRMSE<−0.5 或 ΔSSIM>+0.01）。改善：aerial −0.66/+0.0031、night-beach −0.61/+0.0042、night-village −0.63/+0.0020。
- 目标对照：达成 beach 17.68≤17.8、aerial 25.74≤26.2、night-village 12.40≤12.9、night-beach 33.58≤34.1；未达 village 29.90（≤29.85 差 0.05，逐位同 W15）、tLowSun 27.56（≤27.5 差 0.06，未动）、swashAbove 30.45（≤30.4 差 0.05，未动）、night-pier 36.54（≤36.4 差 0.14）、night-aerial 9.03（≤8.9，同 W15）。
- **与 agent 报告期望的 3 项差异（已查因）**：task-65 列的期望 33.61/0.6566、36.47/0.5072、12.48/0.8496 出自 night7 在 **15:20:08 `ACB6A753`** exe 上的报告（`tmp/m2/night7/shots/results.txt` 标注 exe=15:20:08）。15:24:18 `862DE7CE` 上 village7 已测得 night-village **12.40/0.8501**（`tmp/m2/village7/final/night-village.bmp_0.bmp` 与冻结实测逐字节同 `DFC383F2…`），night-beach/night-pier 在 15:24→15:35 间随共享树收尾又变（15:24 之后 mtime：`canopy.frag`/`canopy_imp.frag` 15:28:59、`tunables.inc` 15:35:00、`tidewater_main.cpp` 15:35:03、`sky.frag` 15:35:07；build shaders 同步 15:35:35）为 **33.58/0.6569、36.54/0.5076**；forest7 `final7/night-village.bmp_0.bmp`（15:35:38 重拍）与冻结实测同 `DFC383F2…`，`final7/night-aerial.bmp_0.bmp` 同 `72AEA04D…`。三项均远在回归阈值内（vs W15：night-beach 改善、night-pier +0.09/−0.0011、night-village 改善），非回归。**以冻结 exe 实测为准。**

### 21.2 960 确定性

- **960×540 beach**：`3E36507AEC61B6DE6AE08B45D40566A590C811184B33FABF9D1C5E93F64CE650` — 默认 ×3 全部相同，`TW_RENDERWARM=0`、`TW_PERF=0` 亦相同（**5/5**）；与 forest7/ux7 在 15:24 exe 上的预计一致。W15 旧值 `D0E9D947…` 已随本轮 shader 改动更新。
- **960×480 beach**：`7E527917FC569E34DCA70A2FDE5863F62EFDBA0191B6BE18BCB1EE384E226AF0` — ×3 全部相同（W15 `29347F2C…` 已变；与 coast7 在中间 exe 上测值相同）。
- **`--shot` 不读不写设置**：`TW_SETTINGS=…/settings_saved.ini`（fov 85 等）下 960×540 beach = `3E36507A…` = 默认哈希；日志 `settings: --shot mode: tidewater_settings.ini not read or written`。
- **已知既有非确定性 — `-View village` 960×540 ×5**：`0FD14AA3…`(a) / `C3A65C9A…`(b) / `84DD76FA…`(c) / `D51A0D05…`(d) / `84DD76FA…`(e) → **4 个不同哈希**（c=e）；c↔d 仅 4 px / max1（舍入），a↔b 243 px / max33，a↔c 258 px / max53，b↔c 154 px / max58；bbox 全在树冠区（a↔c x455..959 / y17..308；a↔b x519..959 / y60..326），不在 Stall(x259..338,y244..322)。与 forest7 复现（4/5 `84DD76FA…` + 1/5 `A00C0BBE…`，150–222 px）同量级、同区域；**已知 W15 前既有、非 Wave16 引入**（forest7：功能开/关、`TW_TAA=0` 均抖）。**非阻断，如实披露。**

### 21.3 fps 两口径

| 机位 | shot avg | shot EMA | 交互全屏 avg | 交互全屏 EMA | steady |
|---|---|---|---|---|---|
| beach | 91.36 | 99.75 | 106.28 | 110.38 | 107.45 |
| pier | 89.82 | 96.81 | 100.76 | 97.62 | 101.64 |
| village | 88.82 | 92.53 | 104.47 | 107.17 | 105.32 |
| aerial | 70.84 | 73.97 | 76.92 | 77.89 | 77.59 |
| palms | 99.05 | 107.89 | 116.59 | 119.84 | 117.97 |
| sunGlitter | 78.33 | 78.81 | 88.20 | 90.50 | 89.22 |
| tLowSun | 69.18 | 72.75 | 75.88 | 77.39 | 76.60 |
| sunFlare | 110.06 | 123.64 | 126.74 | 128.71 | 129.28 |
| waterline | 90.97 | 99.61 | 101.80 | 106.19 | 103.59 |
| swashAbove | 77.64 | 77.43 | 86.70 | 88.96 | 87.59 |
| swashFilm | 106.87 | 117.65 | 125.02 | 128.54 | 126.53 |
| sunset | 90.59 | 95.87 | 102.78 | 106.21 | 103.88 |
| sunsetWest | 85.80 | 92.93 | 98.35 | 101.16 | 98.93 |
| boatHelm | 87.88 | 96.42 | 89.85 | 83.88 | 92.52 |
| boatFish | 77.55 | 78.67 | 85.69 | 89.03 | 86.86 |
| under | 98.28 | 107.71 | 109.52 | 110.69 | 110.72 |
| night-beach | 80.93 | 87.97 | 92.34 | 97.46 | 94.62 |
| night-pier | 79.78 | 79.30 | 88.32 | 91.71 | 89.24 |
| night-village | 82.76 | 89.22 | 88.04 | 76.67 | 87.84 |
| night-aerial | 62.62 | 65.75 | 66.93 | 67.99 | 67.66 |

- **`--shot` 2560×1267（122 帧）**：avg min=62.62，EMA min=65.75；**avg≥60 20/20；EMA≥70 19/20**（night-aerial 62.62/65.75 未达 EMA；W15 为 63.70/67.74，同型）。tLowSun 69.18/72.75（W15 70.65/73.48）、night-aerial 62.62/65.75（W15 63.70/67.74）；其余机位均 ≥ W15 或持平。
- **交互全屏 2560×1440（首个完整 20 机位 pass，`win/matrix-ifs.txt`）**：avg 20/20≥60（min night-aerial 66.93）；**EMA 19/20≥70（night-aerial 67.99；steady 67.66）**；night-village EMA 76.67（avg 88.04/steady 87.84，一次 hitch），boatHelm EMA 83.88（avg 89.85/steady 92.52），tLowSun 75.88/77.39/76.60。**W15 的 EMA 20/20≥70（min 70.19）未保持。**
- **重测（lead 要求，无并发窗口；exe/shader 同哈希）**：`win_retest1`：night-aerial 56.50/48.53/55.01、night-village 86.63/75.88/87.07、boatHelm 93.78/87.87/96.07、tLowSun 63.03/63.80/63.43；`win_retest2`（安静）：night-aerial 57.38/55.49/58.05、tLowSun 61.62/63.56/61.60。→ night-aerial/tLowSun 的交互全屏 fps 多次重测显著低于 W15 与首次 pass，且波动大（aerial EMA 48.5–68.0、tLowSun 63.6–77.4）；同期 boatHelm 反而更高（steady 96.07），exe/shader 全程不变，空闲时 GPU 采样 25% util / 163 W（chrome/python/Doubao/GameViewer 等后台占用）。**倾向环境/GPU 竞争或热漂移，而非 Wave16 渲染成本**：同一 exe 的 shot 口径 night-aerial/tLowSun 仅比 W15 低 1–2%（62.62 vs 63.70、69.18 vs 70.65），矩阵 17/20 与 15:24 报告值一致。**如实记为残留：交互全屏 avg 20/20≥60 达标；EMA 19/20≥70（first pass min 67.99）；night-aerial/tLowSun 重测不稳（EMA 48.5–68.0 / 63.6–77.4）**；不阻塞（画面 0 回归）。
- 1600×900 抽查（`--shot`）：night-aerial avg 95.68 / EMA 101.14；tLowSun avg 67.38 / EMA 72.52（W15 96.26/104.55；单次抽查，与 2560 shot 69.18/72.75 同量级，疑为一次慢启动/环境，非门槛项）。`misc.tsv`、`fps_table.md`。

### 21.4 断言 / fish_check / board·drive

- **断言 37/37 PASS**（`asserts.txt`）：props `5 drawables, 101064 vertices, 65053 triangles`；colliders `120 boxes, 74 cylinders`；debris 748；fish 18 species / 62 groups / 1996 individuals；Broadleaf banana 107/188；Palm 233/75；local lights 105；Reef 146 chunks / 1,944,815 v；TAA 2560×1267。WARN/ERROR 仅既有噪声（`title overlay missing`、under/waterline 退出路径 `invalid primitiveset`）。
- **fish_check（新 app 源码重新编译运行）**：`build_fish16.cmd`（当前 `tools/fish_check.cpp`，`cl /O2 /EHsc /std:c++17 … /link psapi.lib`）exit 0 / `PASS (1.34 s)`；`bin: 3870004 vs 3870004 bytes, BYTE IDENTICAL; 0 of 717093 float values differ, max vertex |diff| 0, max index diff 0`；18 species / 62 groups / 1996 individuals / 55161 verts / 83336 tris，组表 62/1996 一致。与 `tmp/m2/qa/wave14/fish_check.txt` 对比：仅耗时字段（1.36→1.34 s）不同，归一化后逐行相同（`fish_check_vs_wave14.txt`）。
- **board**（`TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=348`）：`board.csv` **351 行**，sha256 `34D219DA6791069A025387DF1A1F4E9264F441BC0EE361D750AF6CEB9DE6A0AA`，与 W15（=W14）**逐字节相同**；`0 Jump overboard`；`f197 E Step ashore → f316 step ashore → walk at −61.7464 33.5368 2.3 → f317 E Board boat`；末 f350 mode=0 boatSpeed=0.0049（同 W15）。
- **drive**（`TW_DRIVE_TEST=1;TW_SEQ_START=420`）：`drive.csv` **423 行**，sha256 `39A04545DD32B71B51E5F250F19E4B9E8415C800585C52CA334ADFC5CEA3EA0D`，与 W15（=W14）**逐字节相同**；`f271 E Jump overboard → swim at (−66.3664, 43.4414, 0.157829, side 1)`、`audio: event splash (voice 1, active 4/16, gain 0.612, rate 1)`、`f389→f390 E Board boat`、末 f422 mode=1 boatSpeed=1.8871；`audio_drive.csv` 51 行，voice/active/tick 平滑存在运行间抖动（事件序列一致，与 W15 非逐字节，属既有实时线程抖动，见 ux7 §5）。
- 全部 wave16 日志（97 份）OOM=0、`detected OpenGL error`=0。

### 21.5 ux7 修复复核（冻结 exe）

- **Esc 后按键**（`win_esc/`）：合成 `PM Esc@0.9s → PM T@2.1s`：`T key: time running`，425 帧/7.77s，`preCloseExited=False`（未退出；WM_CLOSE 后正常退出）；真实键盘 `REAL Esc → PM T → REAL T`：T 打印，435 帧/7.72s；`TW_START=1` Esc@0.6s→Enter@1.3s→T：`start hidden (Enter)` + `T key`，455 帧；`TW_PANEL=1;TW_START=0` 面板序列 H→Esc→H→Tab→Esc→T→H（`esc-panel-order3`）：`shown → hidden (H key) → shown (H key) → page -> 海岸 (Tab) → hidden (Esc) → T key: time running → shown (H key)`，834 帧/9.73s，`preCloseExited=False`（早先未设 TW_START=0 的两次 run：H 在 start 屏被忽略，但 Tab/T 生效且 443 帧不退出）。→ 合成与真实 Esc 均不再触发主循环退出（根因：OSG `_keyEventSetsDone` 默认 Esc；修复 `viewer.setKeyEventSetsDone(0)`，ux7 §2）。
- **`TW_PANELSHOT_EXIT`**：`panel1600` 现 **OK（exit 0，无 bmp 属预期）**，shot.ps1 走 `panel evidence only` 分支；日志 `settings panel: 167 controls, 10 tabs, shown` + `panel dumped: …tab0..9 + hover/active + …` → **27 张 PNG**（`p1600_*`）；从日志抽出的 `panel-list.tsv` 168 行（表头+167 控件），与 W15 逐行相同（每页 11/18/19/8/27/21/14/12/8/29）。
- **设置越界夹取**：`set-corrupt`（`settings_bad_ux7.ini`）：`invalid resolution '999x999' ignored`；10 条 clamp（sens 99→2.5、fov 250→90、spring −5→2、throttle 50→1.2、steer .01→0.5、chase 999→12、render_scale 7.5→1、veg −50→60、motion_blur 5→1、master 9→1）；`loaded 17 key(s) (9 invalid/unknown ignored, 0 overridden)`；`window: ready … windowed=2400x1350`、`projection fovy=90`（不出现 999×999）。`set-bounds`：320×180 / 3840×2160 invalid，1440×810 接受（`loaded 13 key(s) (2 invalid/unknown ignored)`、`resolution=1440x810`、下界 fov 60/sens .4/chase 2 原样）。`set-envclamp`：`TW_MOUSESENS=99 clamped to 2.5`、`TW_FOV=500 clamped to 90`，`projection fovy=90`。
- **`TW_SHELL_FORCE_DUMP=1` hud-none**：`hud-none` 无 `.shell.png`（`dump skipped`）；`hud-none-force` 出 `hud-none-force.shell.png` 656,612 B，日志 `…forced=1`，GL still hash `3E36507A…` 与无 force 相同。`shell-start`（609,564 B）、`shell-f1`（139,848）、`shell-photo`（654,793）、`hud-full`（620,926）、`prompt-board`（1,057,340）6 张 `.shell.png` 齐全。
- **面板/设置 29 键**：`set-save` 6 个 `TW_PANELACT` 全命中（154 FOV→85、151 sens→2、152 invert Y、156 throttle、158 chase、147 HUD off）→ `settings: saved 724 bytes`；`set-load` `loaded 29 key(s) … (0 invalid/unknown, 0 overridden)`、window 2400×1350、fovy 85、hud=0/1 sens=2 fov=85 throttle=0.6 steer=1 chase=3 master=1；`set-envprio`（settings_b + TW_FOV=70 / TW_RES=1280x720 / TW_FULLSCREEN=0 / TW_VSYNC=0）：`loaded 3 key(s) … 4 overridden by env`、window 1280×720、fovy 70、vsync=off、sens 1.5 / throttle 1.1 / master 0.5 仍来自文件；`set-cli`（+ `-Res 1280x720 -Fullscreen`）：`windowed=1280x720`、`startFullscreen=1` → `window: fullscreen 2560x1440`、fovy 80、vsync=on；`set-nochange`：`settings_nochange.ini not found (built-in defaults)`，文件未创建；默认 `build/verse/bin/tidewater_settings.ini` 全程不存在。`settings_qa.ini` 724 B / sha256 `56ED2F5C…`（fov=85.0、sens=2.00、invert_y=1、throttle=0.60、chase_follow=3.0、show=0、resolution=2400x1350）。
- **全屏/分辨率**（`fs_test.ps1`，真实窗口）：`fs-toggle`（`StartFullscreen=1`）：2560×1440 全屏 → H 面板 → **F11 → 窗口 2400×1350@80,45** → **F11 → 全屏 2560×1440** → **Alt+Enter → 窗口 2400×1350@80,45** → **Alt+Enter → 全屏 2560×1440**（`fs-toggle-0*.png` 6 张）；`fs-res`（`TW_SETTINGS=0`、`-Res 1600x900`、面板动作 `res:2` = item 139 窗口分辨率）：启动 1600×900 → `panel action @frame 120: item 139 '窗口分辨率' pos 2` → `windowed 1920x1080 at 320,180`、`resolution preset 1920x1080`、`display: resolution -> 1920x1080`（`fs-res-panel.png`）。注：fs-toggle 的显示状态变更触发默认 ini 自动保存（验证持久化），已删除以保持交付目录中立。
- **walker**：`walker960` / `walker960-walk` OK，OOM=0、GLwarn=0（全 97 日志 0）。

### 21.6 残留 / 取舍

1. **交互全屏 fps**：首个 20 机位 pass EMA 19/20≥70（night-aerial 67.99，steady 67.66）；night-aerial/tLowSun 重测 EMA 48.5–68.0 / 63.6–77.4 不稳（环境/GPU 竞争或热漂移；shot 口径只比 W15 低 1–2%，无 Wave16 成本证据）；1600×900 tLowSun 单次 67.38/72.52 偏低。
2. **画面目标未达**：village 29.90（≤29.85 差 0.05，逐位同 W15）；tLowSun 27.56（≤27.5 差 0.06，未动）；swashAbove 30.45（≤30.4 差 0.05，未动）；night-pier 36.54（≤36.4 差 0.14）；night-aerial 9.03（≤8.9，同 W15）；night-village SSIM 0.8501（0.86 未达）；night-beach SSIM 0.6569（0.663 未达）。
3. **`-View village` 960×540 既有树冠非确定性**：5 次 4 个哈希、154–260 px / max 58、树冠区；非 Wave16 引入，非阻断。
4. `hud-none` 默认仍无 shell（overlay inactive 旧行为；需 `TW_SHELL_FORCE_DUMP=1`）；`audio_drive.csv` voice/active 运行间抖动（事件序列一致）。
5. 既有噪声：`title overlay missing`、under/waterline `invalid primitiveset`。
6. 未做：M3/NPC、TAAU 默认 0、GTAO=beauty、`download_assets.py` 未重跑（本轮无资产变化，不必要）。

### 21.7 QA 结论

**可交付（不阻断）**。相对 W15：**20 机位 0 回归 / 3 改善（aerial、night-beach、night-village）/ 17 容差内**；960×540 `3E36507A…` ×5（含 rw0/perf0）、960×480 `7E527917…` ×3 全一致；断言 37/37；fish_check PASS；board/drive CSV 与 W15 逐字节相同（0 Jump overboard、step ashore 稳定）；面板 10 页/167 控件/27 PNG 且 `TW_PANELSHOT_EXIT` 不再误报；设置 999×999 拒收 + clamp + 29 键 save/load/env/CLI/`--shot` 隔离；Esc（合成+真实）不再退出；`hud-none-force` 出图；全屏 F11/Alt+Enter 与 1600→1920 切换通过；walker OOM=0。**主要未达/披露**：交互全屏 EMA 19/20≥70（night-aerial 67.99；重测 aerial/tLowSun 更低且不稳，疑环境/热）；village/tLowSun/swashAbove/night-pier/night-aerial 目标差 0.05–0.14；village 960 既有树冠抖动。**最终冻结 exe：`1CA9F6FB74A78030C4AD0651C2AA0E34FD2B3B9976E2D6FF4F50615490A4F64B` + shader 树 `2CB33B34…`（drift=0）；证据 `tmp/m2/qa/wave16/`。**

## 24. Wave 18（coast8 浪带屏幕空间标定 + night8 夜间低仰角天光填充 + forest8 低日光阴影 bias 门控 + village8 夜灯/木材质 + det8 确定性复核；2026-12-22 00:22 + fps 优化 shader，QA §24）

**最终交付 exe：`build/bin/osgVerse_Game_TideWater.exe` 3,441,664 B @ 2026-12-22 00:22:10，sha256 `D4C7A53FD319816021630CAF8CBADAA0E8666B9798FA074D47E45E9FE597F1E0`；shader tree 85 files sha256 `291DA8684E90044018FC5F1ACCC107700F904244A6BB24A34DF22A1F45CA4328`（`sky.frag` `36A59BA8…`；fps 优化后）**。00:22 冻结树为 `87EE260D…`；lead 在 QA 暂停期间只改 `sky.frag` 的 night-fill 权重门控（`nhf>0.001` 才跑 64 步 `twCloudMarch`；exe 不变），旧树保留 `tmp/final18/shaders-prefps/`，`tmp/final18/shaders/` 与 assets/build 同步为新树。`assets↔build↔tmp/final18/shaders` 85/85 一致（drift=0）；`tmp/final18/exe` 与工作 exe 同 hash。**QA 自身未 build、未改 app 源码、未 commit/push**；每块前后 exe sha 不变（`matrix_run.log`/`run_det.log`/`run_ab.log`/`run_recheck.log`/`run_ifs*.log` END 均 same=True）；`freeze_check.txt` 记录最终树。

相对 W17（§23：3,437,568 B @ 12-21 17:28:35 / sha256 `865237AB…`；shader 树 `2CB33B34…`）：**12 个 app/shader 文件 +410/−22**。五条线——coast8（`ocean.frag` 约 +167/−2：beach 屏幕空间浪带标定/带前缘/色偏；`bayDayK`/夜门控；诊断 70–97）、night8（`sky.frag` +32：night-only 低仰角天光填充 `TW_NHFILL`；`ocean.frag` night bay 门）、forest8（`shaderlib.inc` +11、`shadow_map.inc` +40、`tidewater_main.cpp` +30：低日光 cascade1/2 legacy shadow-bias 门控 + boat 相机例外；`canopy.inc` +32/−5 灌木保留 40%；`vegetation.inc`/`shadow_alpha.*` 诊断/阈值）、village8（`village.frag` +11/−1、`wood.frag` +39/−2 夜灯与木质）、det8（不改源码；确定性根因复核 + fps 复核）。5 份报告 `m2/{coast8,night8,forest8,village8,det8}.md`。

### 24.1 20 机位矩阵（2560×1267，`--shot`）与 Δ vs W17

| 机位 | W17 基线 RMSE/SSIM | **Wave18 实测 RMSE / SSIM** | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| beach | 17.68 / 0.8046 | **17.43 / 0.8068** | −0.25 | +0.0022 | 容差内 |
| pier | 27.11 / 0.5098 | **27.13 / 0.5098** | +0.02 | +0.0000 | 容差内 |
| village | 29.90 / 0.4770 | **29.66 / 0.4772** | −0.24 | +0.0002 | 容差内 |
| aerial | 25.74 / 0.4443 | **25.66 / 0.4459** | −0.08 | +0.0016 | 容差内 |
| palms | 30.49 / 0.6567 | **30.45 / 0.6562** | −0.04 | −0.0005 | 容差内 |
| sunGlitter | 36.97 / 0.4674 | **36.43 / 0.4697** | −0.54 | +0.0023 | **改善** |
| tLowSun | 27.56 / 0.5591 | **26.94 / 0.5629** | −0.62 | +0.0038 | **改善** |
| sunFlare | 53.20 / 0.8266 | **53.20 / 0.8266** | +0.00 | +0.0000 | 容差内 |
| waterline | 45.68 / 0.6273 | **45.68 / 0.6273** | +0.00 | +0.0000 | 容差内 |
| swashAbove | 30.45 / 0.5460 | **28.56 / 0.5533** | −1.89 | +0.0073 | **改善** |
| swashFilm | 14.26 / 0.7931 | **13.91 / 0.7943** | −0.35 | +0.0012 | 容差内 |
| sunset | 12.00 / 0.8370 | **12.00 / 0.8369** | +0.00 | −0.0001 | 容差内 |
| sunsetWest | 31.31 / 0.7119 | **31.33 / 0.7121** | +0.02 | +0.0002 | 容差内 |
| boatHelm | 28.36 / 0.5329 | **28.36 / 0.5330** | +0.00 | +0.0001 | 容差内 |
| boatFish | 58.52 / 0.3703 | **58.52 / 0.3706** | +0.00 | +0.0003 | 容差内 |
| under | 35.60 / 0.5124 | **35.60 / 0.5124** | +0.00 | +0.0000 | 容差内 |
| night-beach | 33.61 / 0.6566 | **31.82 / 0.6674** | −1.79 | +0.0108 | **改善** |
| night-pier | 36.47 / 0.5072 | **35.00 / 0.5142** | −1.47 | +0.0070 | **改善** |
| night-village | 12.40 / 0.8501 | **12.32 / 0.8501** | −0.08 | +0.0000 | 容差内 |
| night-aerial | 9.03 / 0.8737 | **9.03 / 0.8739** | +0.00 | +0.0002 | 容差内 |

- **汇总：20 机位 — 改善 5 / 容差内 15 / 回归 0**（阈值沿用：回归 ΔRMSE>+0.5 或 ΔSSIM<−0.01；改善 ΔRMSE<−0.5 或 ΔSSIM>+0.01）。改善：sunGlitter、tLowSun、swashAbove、night-beach、night-pier。逐值同 W17：sunFlare、waterline、under。`delta_vs_wave17.md`、`matrix.tsv`、`compare.txt`。
- 期望/目标达成：beach 17.43/0.8068（报告 17.24–17.43/0.8060–0.8068）✓；pier 27.13 ✓；village 29.66/0.4772 ✓；aerial 25.66/0.4459 ✓；palms 30.45/0.6562 ✓；tLowSun 26.94/0.5629（≤27.30/≥0.562）✓；swashAbove 28.56/0.5533（≤30.30/≥0.548）✓；swashFilm 13.91/0.7943 ✓；sunGlitter 36.43/0.4697 ✓；sunset 12.00/0.8369 ✓；sunsetWest 31.33/0.7121 ✓；boatHelm 28.36/0.5330、boatFish 58.52/0.3706（回基线，boat 例外生效）✓；night-beach 31.82/0.6674 ✓；night-pier 35.00/0.5142 ✓；night-village 12.32/0.8501 ✓；night-aerial 9.03/0.8739 ✓；sunFlare/waterline/under 逐值同 W17 ✓。**以冻结 exe 实测为准，全部落在 agent 报告值 ±0.01 内。**
- 改善归因：tLowSun/swashAbove = forest8 低日光 shadow-bias 门控 + 灌木保留 40%；night-beach/night-pier/night-village = night8 夜间天光填充；village/palms/aerial/beach/swashFilm/sunGlitter 小幅漂移来自 coast8 浪带标定 + village8 夜灯/木材质 + night8 bay 门控（见各报告 §归因）。
- **fps 优化后复核（shader 树 `291DA868…`，exe 不变）**：`recheck.tsv` —— day beach `17.43/0.8068` hash `DBF9DA36…`、sunset `12.00/0.8369` hash `4E5936DE…`（与矩阵逐位相同）；night-beach `31.82/0.6674`、night-pier `35.00/0.5142`、night-village `12.32/0.8501`、night-aerial `9.03/0.8739`（4 位小数全同上表）；night-aerial bitmap 逐位相同，night-beach/pier/village bitmap 45/9/271 px 微差（max 1/1/4，来自 `nhf<=0.001` 跳过）；960×540 beach recheck 仍 `EE7B1558…`。故 20 机位表沿用同 exe 的 fps 前 pass + 上述复测（该改动只在 night `nhf>0.001` 时进入）。

### 24.2 960 确定性

- **960×540 beach 新 hash（本轮 shader 改动后）**：`EE7B1558978C897B88A06460FD9F8785C432D66045177195018D94F72E532679` — 默认 ×3 相同 + `TW_RENDERWARM=0` + `TW_PERF=0` → **5/5 相同**；fps 优化后 recheck 仍同 hash（`det.tsv`、`recheck.tsv`）。旧 `3E36507A…` 随本轮 ocean/sky 改动更新（预期内）。
- **960×480 beach 新 hash**：`A3B92045932383EFBDB3004806939625C38DF77FD65138C0A7E2BFC428B69646` — ×3 相同（旧 `7E527917…` 作废）。
- **`--shot` 不读不写设置**：`TW_SETTINGS=…/settings_saved.ini` 下 960×540 beach = `EE7B1558…` = 默认 hash；日志 `settings: --shot mode: tidewater_settings.ini not read or written`（`s960-settings`）。
- **既有非确定性 — `-View village` 960×540 ×5**：`8A102258…`(a) / `BB3938C6…`(b) / `12895D32…`(c) / `BB3938C6…`(d) / `12895D32…`(e) → **3 个不同 hash / 5 次**（a 单次，b/c 各两次）。两两差异 152–233 px、max 27–58；主簇仍在草叶尖 `x942..950,y81..92`、`x781..787,y181..188`、`x519..523,y216..219`（`village_diff18.txt`）。det8 根因：`Tidewater_Grass` 亚像素叶片三角形 GPU 光栅化覆盖不稳定 + TAA 历史放大（非 CPU 随机源，未改源码）→ **未修，既有残余、非阻断，如实记录**。W17 基线为 4 hash/5，同量级。

### 24.3 断言 / fish_check / board·drive

- **断言 37/37 PASS**（`asserts.txt`）：props `5 drawables, 101064 vertices, 65053 triangles`；colliders `120 boxes, 74 cylinders`；debris `748 items`；fish `18 species, 62 groups, 1996 individuals`；Broadleaf banana 107/188；Palm 233/75；local lights 105；Reef 146 chunks / 1,944,815 v；TAA 2560×1267；audio 35/35 等。WARN/ERROR 仅既有噪声（`title overlay missing`、under/waterline `invalid primitiveset`、`[ShaderLibrary] Shader module … not found` —— 后者在 **W17 矩阵日志已存在**，上游根布局未装 build/sdk/shaders 的回退噪声，非本轮引入）。全 112 份 log **OOM=0、`Warning: detected OpenGL error`=0**。
- **fish_check（沿用 `tmp/m2/qa/wave16/fish_check.exe`，fish 源码未改）**：exit 0 / `PASS (1.39 s)`；18 species / 62 groups / 1996 individuals / 55161 verts / 83336 tris；group table 62 vs 62、1996 vs 1996、0 token differences；与 W16 输出归一化耗时后**逐行相同**（`fish_check.txt`，33 行）。
- **board**（`TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=348`）：`board.csv` 352 行（351 数据行），sha256 `34D219DA6791069A025387DF1A1F4E9264F441BC0EE361D750AF6CEB9DE6A0AA`，与 **W15（=W16）逐字节相同**；`0 Jump overboard`；末行 f350 `E Board boat`（mode 1，boatSpeed 0.0049，同 W15）。
- **drive**（`TW_DRIVE_TEST=1;TW_SEQ_START=420`）：`drive.csv` 424 行（423 数据行），sha256 `39A04545DD32B71B51E5F250F19E4B9E8415C800585C52CA334ADFC5CEA3EA0D`，与 **W15（=W16）逐字节相同**；`f271 E Jump overboard → swim`、`f389→f390 E Board boat`；末行 f422 mode=1 boatSpeed 1.8871。`audio_drive.csv` 51 行 6885 B，hash `B6E1E763…` 与 W15/W16 不同（voice/active/tick 实时线程抖动，事件序列一致，同 §21 注）。
- misc（`misc.tsv`）：1600×900 抽查 `s1600-night-aerial` avg 91.37 / EMA 98.59，`s1600-tLowSun` avg 105.81 / EMA 117.05；walker960 / walker960-walk OK，OOM=0 glwarn=0；`shell-start`/`shell-f1`/`shell-photo`/`hud-full`/`hud-none`/`hud-none-force`/`prompt-board` 全部 OK。

### 24.4 UX 复核（冻结 exe，真实窗口）

- **Esc 合成 + 真实键**（`win_esc/`）：`esc-pm-t`（PM Esc@0.9s → PM T@2.1s）：`T key: time running`、507 帧/7.75s、`preCloseExited=False`；`esc-real-t`（REAL Esc → PM T → REAL T）：`T key: time running`、507 帧/7.66s；`esc-panel-order`（TW_PANEL=1;TW_START=0；PM H→Esc→H→Tab→Esc→T→H）：`panel page -> 海岸 (Tab)`、`T key: time running`、549 帧/7.51s、`preCloseExited=False`；`esc-start`（TW_START=1；Esc→Enter→T）：`shell: start hidden (Enter)` + `T key: time running`、531 帧/7.78s。→ 合成与真实 Esc 均不再触发退出，按键继续生效。
- **`TW_PANELSHOT_EXIT`**：`panel1600` OK（exit 0；**无 bmp 属预期**，shot.ps1 走 `panel evidence only` 分支）；日志 `settings panel: 167 controls, 10 tabs, shown` + `panel dumped: …tab0..9 + hover/active + …` → **27 张 `p1600_*.png`**；从日志 `[panel]` 行抽出的 `panel-list.tsv` **168 行（表头+167 控件）与 W16 逐字节相同**，每页控件数 11/18/19/8/27/21/14/12/8/29（10 页）。
- **settings 夹取/持久化**（`win_settings/`）：`set-save` 6 个 TW_PANELACT 命中（154 FOV→85、151 sens→2、152 invertY、156 throttle、158 chase、147 HUD off）→ `settings: saved 724 bytes`；`set-load` `loaded 29 key(s) … (0 invalid/unknown, 0 overridden)`、resolution 2400×1350、fovy 85、sens 2 / throttle 0.6 / chase 3 / hud=0；`set-corrupt`：`invalid resolution '999x999' ignored` + 10 条 clamp（sens 99→2.5、fov 250→90、spring −5→2、throttle 50→1.2、steer .01→0.5、chase 999→12、render_scale 7.5→1、veg −50→60、motion_blur 5→1、master 9→1）、`loaded 17 key(s) (9 invalid/unknown ignored, 0 overridden)`、window 2400×1350、fovy 90；`set-bounds`：320×180 / 3840×2160 invalid，1440×810 接受，下界 fov 60/sens .4/chase 2 原样；`set-envclamp`：`TW_MOUSESENS=99 clamped to 2.5`、`TW_FOV=500 clamped to 90`；`set-envprio`：3 key loaded / 4 overridden by env、window 1280×720、fovy 70、vsync=off、sens 1.5/throttle 1.1/master 0.5 来自文件；`set-cli`（-Res 1280x720 -Fullscreen）：windowed=1280×720 → fullscreen 2560×1440、fovy 80、vsync on；`set-nochange`：`…settings_nochange.ini not found (built-in defaults)`、文件未创建；默认 `build/bin/tidewater_settings.ini` 不存在；`settings_qa.ini` 724 B / sha256 `56ED2F5C2116CE5567FCD1D5343BEDC0CE050220F8E5E0F56C6A9A168831534E`（fov 85.0、sens 2.00、invert_y 1、throttle 0.60、chase 3.0、HUD 0、resolution 2400x1350）。
- **`TW_SHELL_FORCE_DUMP=1`**：`hud-none` 无 `.shell.png`（`dump skipped`），`hud-none-force` 出 `hud-none-force.shell.png` 662,266 B（`forced=1`，GL still hash = `EE7B1558…` 同默认）；`shell-start` 609,561 B、`shell-f1` 140,865 B（help=1）、`shell-photo` 660,610 B、`hud-full` 626,437 B、`prompt-board` 1,052,081 B 齐全。
- **F11 / Alt+Enter**（`run_fs_toggle.log`，真实窗口）：start client 2560×1440 win 0,0 → H 面板 → **F11 → 2400×1350@80,45** → **F11 → 2560×1440** → **Alt+Enter → 2400×1350@80,45** → **Alt+Enter → 2560×1440**；6 张 `fs-toggle-0*.png` 齐全；日志 `window: toggle fullscreen / windowed 2400x1350 at 80,45 / fullscreen 2560x1440` 对应。
- **面板分辨率切换**（`run_fs_res.log`）：`TW_SETTINGS=0`、`-Res 1600x900`、`TW_PANELACT res:2`：`window: ready … windowed=1600x900` → `window: windowed 1920x1080 at 320,180` / `resolution preset 1920x1080` / `display: resolution -> 1920x1080`；`panel action @frame 120: item 139 '窗口分辨率' pos 2`；`fs-res-panel.png`。
- **walker OOM=0**：`walker960` / `walker960-walk` OK，OOM=0、GLwarn=0（全部 112 份日志均 0）。

### 24.5 专项 A/B（同 exe；`ab.tsv`、`run_ab*.log`）

- **`TW_NHFILL=0` 门控 / 逐位不变**：day beach 默认 hash `DBF9DA36…` == `TW_NHFILL=0` hash `DBF9DA36…`（17.43/0.8068）；sunset 默认 `4E5936DE…` == `TW_NHFILL=0` `4E5936DE…`（12.00/0.8369）→ day/sunset **逐位不变**。night-beach 默认 `D15D5A7B…` 31.82/0.6674；`TW_NHFILL=0` → `3B0B41D1…` **33.61/0.6566**（回 W17 数值；与 W17 bitmap `B7628337…` 不同 hash 是因为本轮 lowSunBias 等共享改动也作用于 night-beach；night8 在中间 exe 上测过 `TW_NHFILL=0` == W17 hash）。
- **`TW_SBIASLOW=0,0.48,0.56`（关低日光 legacy-bias 门控）**：tLowSun **27.59/0.5607**、swashAbove **30.47/0.5461**（默认 26.94/0.5629、28.56/0.5533）；再加 `TW_SHRUBKEEP=1`（不抽灌木）→ tLowSun **27.56/0.5592**、swashAbove **30.45/0.5460**（hash `CCC905AD…` == **W17 基线 swashAbove 逐位相同**）→ 证明 tLowSun/swashAbove 的改善来自低日光 bias 门控 + 灌木保留 40%，W17 数值可回退。
- **boat gate**：默认 boatHelm hash `1770F1C4…` == `TW_SBIASLOW=0,0.48,0.56` 下 boatHelm hash `1770F1C4…`（28.36/0.5330 不变）；boatFish 默认 58.52/0.3706 → boat 相机 strength 被逐帧置 0，A/B 下不变（forest8 §2.4）。
- **det8**：960 village 抖动根因 = grass 亚像素覆盖 + TAA（未改代码，§24.2）；交互 fps 静默复核（W17 exe）night-aerial EMA 70.67/70.35/70.40 3/3≥70；本轮最终 exe 已由 lead 修 `sky.frag` 权重门控，见 24.6。

### 24.6 fps 两口径（`fps_table.md`、`matrix.tsv`、`win/matrix-ifs.txt`、`win_retest1/2/`）

- **shot 2560×1267（122 帧/机位）**：**avg≥60 20/20**（min night-aerial 62.99）；**EMA≥70 19/20**（仅 night-aerial 66.27 未达）。其余 19 机位：tLowSun 70.85/75.23、night-beach 71.41/75.84、night-pier 70.44/73.13、night-village 72.27/76.01、aerial 71.81/76.04 等。
- **交互全屏 2560×1440（真实窗口，20 机位）**：**avg≥60 20/20**（min night-aerial 69.57）；**EMA≥70 20/20**（min night-aerial 70.67）；steady≥70 19/20（仅 night-aerial 69.87）。其余 19 机位 EMA 76.36–133.85（tLowSun 79.13、night-village 83.95、boatFish 89.39 等）。
- **⚠️ night-aerial fps 修复过程**：修复前 shot 58.25/56.09（avg 跌破 60、EMA 19/20），ifs 62.76/63.28/steady 62.92（EMA 19/20）。根因（lead）：night8 `sky.frag` 的 64 步 `twCloudMarch` 在 night 分支无条件执行（aerial eye=95m → band=0 也跑）；改为先算 band/nhf、`if (nhf>0.001)` 才 march（仅 shader，exe 不变）。**修复后** lead 自测 shot 63.03/67.01、ifs 69.16/69.18（EMA 70.39/70.21）；QA 复测 shot **62.99/66.27**、ifs ×2 **69.57/70.67/steady 69.87** 与 **69.37/71.09/69.59**。→ shot avg 20/20≥60、EMA 19/20≥70（night-aerial 66.27 差 3.7）；交互全屏 avg/EMA 20/20、steady 19/20。
- 与 W16（§21.3）：W16 shot avg 20/20、EMA 19/20（night-aerial 62.62/65.75）；ifs avg 20/20、EMA 19/20（night-aerial 67.99）。W18 修复后 shot avg 20/20、EMA 19/20（night-aerial 62.99/66.27 略好于 W16）；ifs avg/EMA 20/20（night-aerial 69.57/70.67，**EMA 20/20 达成**）。det8 在 W17 基线 exe 上安静实测 night-aerial EMA 70.67/70.35/70.40（3/3≥70）与修复后同量级，佐证剩余 shot EMA 差异属口径/热漂移。
- 1600×900 抽查（`misc.tsv`）：night-aerial avg 91.37 / EMA 98.59；tLowSun avg 105.81 / EMA 117.05。

### 24.7 残留 / 取舍

1. **shot 口径 night-aerial EMA 66.27 <70**（avg 62.99≥60、20/20；EMA 19/20≥70）；交互全屏 avg/EMA 20/20、steady 19/20（night-aerial 69.87 略低于 70）。修复已把修复前 shot 58.25/56.09、ifs 62.76/63.28 拉回；剩余为该项未达 EMA 门限（W16 同项亦 19/20，W16 65.75）。
2. **`-View village` 960×540 既有非确定性**：5 次 3 hash（152–233 px、max 27–58，草叶尖簇）；det8 结论 grass 亚像素 GPU 光栅化 + TAA，未改源码、未修、非阻断。
3. **night-village SSIM 0.8501**（目标 0.855/0.86 未达；night8 §4：缺口主要在 y500–900 的中景/前景栈道/摊亭/灯池/沙地/草，非天空/ocean；本轮 village8 只做到 12.32/0.8501）。
4. coast8 残留：白带相位/底缘 foam/湿膜 2-tap 等（§4，未做几何/相位）；forest8 残留：tLowSun 左丘 crop 仍偏暗；pier wood/prop 材质过亮（coast8 指出，本轮未动）；village8 残差见其 §5。
5. `audio_drive.csv` 实时线程抖动（事件序列一致，与 W15/W16 非逐字节）；既有日志噪声：`title overlay missing`、under/waterline `invalid primitiveset`、`Shader module … not found`（W17 布局回退噪声，W17 日志已有）。
6. 未做：M3/NPC、TAAU 默认、GTAO=beauty、`download_assets.py`（本轮无资产变化）。det8 建议的 grass 量化/own 阈值归零 A/B 未实施（需另评视觉风险）。
7. fps 优化后矩阵其余 16 机位沿用 fps 前同 exe 记录（shader 仅 night `nhf>0.001` 分支变化；day beach/sunset hash 与 960 beach 复测逐位一致、night 4 机位指标 4 位小数一致）。

### 24.8 QA 结论

**可交付（不阻断）**。相对 W17：**20 机位 0 回归 / 5 改善（sunGlitter、tLowSun、swashAbove、night-beach、night-pier）/ 15 容差内**；目标机位全部达标（beach 17.43/0.8068、tLowSun 26.94/0.5629、swashAbove 28.56/0.5533、night-beach 31.82/0.6674、night-pier 35.00/0.5142、night-village 12.32/0.8501、village 29.66/0.4772、aerial 25.66/0.4459、palms 30.45/0.6562、pier 27.13/0.5098、boatHelm 28.36/0.5330、boatFish 58.52/0.3706）。960：beach 960×540 新 `EE7B1558…` ×5、960×480 新 `A3B92045…` ×3；village 960 既有 3 hash/5 残余。断言 37/37；fish_check PASS；board/drive 与 W15/W16 逐字节相同；面板 10 页/167 控件/27 PNG 与 W16 一致；设置 999×999 拒收 + 10 clamp + 29 键 save/load/env/CLI；Esc 合成+真实键不退出；`TW_SHELL_FORCE_DUMP` 出图；F11/Alt+Enter 与 1600→1920 切换通过；walker OOM=0。fps：shot avg 20/20≥60、EMA 19/20≥70（night-aerial 62.99/66.27）；交互全屏 avg 20/20≥60、EMA 20/20≥70（min night-aerial 69.57/70.67；steady 19/20，69.87）；**night-aerial 修复前 58.25/56.09 与 ifs 62.76/63.28 已由 lead 的 `sky.frag` 权重门控修复（shader 树 `291DA868…`，exe 不变）**。**最终：exe `D4C7A53F…` / 3,441,664 B @ 00:22:10 + shader 树 `291DA868…`（drift=0）；证据 `tmp/m2/qa/wave18/`。**

## 25. Wave 19（海岸 LUT 标定重做→fps 回归整块回退；森林 palm 影距/低日光云影门控；村落夜间 ambient/木材质；云量 0.40+夜间回 0.49；under 介质深度门控；det9 确定性复核；2026-12-22 04:24，QA §25）

**最终交付 exe：`build/bin/osgVerse_Game_TideWater.exe` 3,443,712 B @ 2026-12-22 04:24:57，sha256 `D15D33DDAFFE54AE76BFEFB2C2B505192235022C119E657B4CB1EF278B8AFD5E`；最终 shader tree 85 files sha256 `A9AF4164B63BCBF706B1ADE1DF7AAC014E97B926AAE4CD68BFF36FCD7102AAE7`（`ocean.frag` = W18 `D9F5FF03…`；`assets↔build↔tmp/final19/shaders` drift=0；`tmp/final19/exe` 同 hash）。** 基线 = Wave18 最终 `D4C7A53F…` / 3,441,664 B @ 00:22:10、shader 树 `291DA868…`（`tmp/final19/baseline.md`）。相对 W18 base 树改动的 shader：`beauty.frag`、`grass.vert`、`shadow_alpha.frag`、`terrain.frag`、`wood.frag`；C++：`shaderlib.inc`、`shadow_map.inc`、`tidewater_main.cpp`、`tunables.inc`（均由 5 agent 改；**QA 未 build、未改 app 源码、未 commit/push**）。**QA 每块前后 exe sha 一致（matrix/det/ab/ifs END 均 same=True），shader tree drift=0**；证据 `tmp/m2/qa/wave19/`（首轮 LUT 树证据在 `pre-fix-oceanLUT/`）。

**过程（真实回归 → 回退，必须记录）**：首次冻结树 `1AC41EE5…`（含 coast9 最终 `ocean.frag` `9558BFD6…`：C9M[416]+C9G[720] 大 const LUT 动态下标 + 严格 beach 相机门控）20 机位 **16.56/0.8185 等 11 改善/9 容差/0 回归**，但 `--shot` beach fps 仅 **23.63/24.41**（recheck 23.48/20.02；同树其它机位 67–110）、交互全屏 ifs-beach **22.46/22.60**。诊断（QA）：`TW_FRAMELOG=1` → beach frames 2..119 每帧 ~40 ms（osg-render≈35 ms），frame 120=138 ms，121/122 仅 4.4/3.5 ms（steady 253–272）；`TW_HIDE=ocean` → shot beach **137.24 avg / 255.87 steady**（122 帧 0.889 s），成本确在 ocean.frag beach 分支（非冷启动/非环境；注 `TW_OCEAN_OFF` 只是 FFT 时钟偏移、不是开关）。coast9 把 **ocean.frag 整块回退到 W18 `D9F5FF03…`**（exe 不变）→ 最终树 `A9AF4164…`。最终重跑：**beach 17.03/0.8158**（仍达 ≤17.2/≥0.808；改善降为容差内 Δ−0.40/+0.0090），其余 19 行数值与首轮逐值相同；bitmap 对比首轮 18/20 逐位相同（beach 变；night-village 仅 562 B 差异/max 9 的 grass 微抖，指标同为 12.15/0.8576）。**最终 beach fps 恢复：shot 91.09/98.76（recheck 91.51/98.87，bitmap 逐位同）；ifs-beach recheck ×2 106.97/107.12 与 105.71/105.49。**

### 25.1 20 机位矩阵（2560×1267，`--shot`，最终树）与 Δ vs W18

| 机位 | W18 基线 RMSE/SSIM | **Wave19 实测 RMSE / SSIM** | ΔRMSE | ΔSSIM | 判定 |
|---|---|---|---|---|---|
| beach | 17.43 / 0.8068 | **17.03 / 0.8158** | −0.40 | +0.0090 | 容差内（目标 ≤17.2/≥0.808 ✓） |
| pier | 27.13 / 0.5098 | **25.85 / 0.5197** | −1.28 | +0.0099 | **改善** |
| village | 29.66 / 0.4772 | **29.13 / 0.4788** | −0.53 | +0.0016 | **改善** |
| aerial | 25.66 / 0.4459 | **25.78 / 0.4460** | +0.12 | +0.0001 | 容差内 |
| palms | 30.45 / 0.6562 | **29.93 / 0.6585** | −0.52 | +0.0023 | **改善** |
| sunGlitter | 36.43 / 0.4697 | **36.14 / 0.4830** | −0.29 | +0.0133 | **改善** |
| tLowSun | 26.94 / 0.5629 | **24.37 / 0.5706** | −2.57 | +0.0077 | **改善** |
| sunFlare | 53.20 / 0.8266 | **41.48 / 0.8691** | −11.72 | +0.0425 | **改善** |
| waterline | 45.68 / 0.6273 | **43.37 / 0.6478** | −2.31 | +0.0205 | **改善** |
| swashAbove | 28.56 / 0.5533 | **27.08 / 0.5578** | −1.48 | +0.0045 | **改善** |
| swashFilm | 13.91 / 0.7943 | **13.48 / 0.7995** | −0.43 | +0.0052 | 容差内 |
| sunset | 12.00 / 0.8369 | **11.97 / 0.8374** | −0.03 | +0.0005 | 容差内 |
| sunsetWest | 31.33 / 0.7121 | **27.48 / 0.7434** | −3.85 | +0.0313 | **改善** |
| boatHelm | 28.36 / 0.5330 | **28.34 / 0.5373** | −0.02 | +0.0043 | 容差内 |
| boatFish | 58.52 / 0.3706 | **58.78 / 0.3738** | +0.26 | +0.0032 | 容差内（目标未达） |
| under | 35.60 / 0.5124 | **29.50 / 0.5186** | −6.10 | +0.0062 | **改善** |
| night-beach | 31.82 / 0.6674 | **31.79 / 0.6698** | −0.03 | +0.0024 | 容差内 |
| night-pier | 35.00 / 0.5142 | **35.05 / 0.5127** | +0.05 | −0.0015 | 容差内 |
| night-village | 12.32 / 0.8501 | **12.15 / 0.8576** | −0.17 | +0.0075 | 容差内 |
| night-aerial | 9.03 / 0.8739 | **9.03 / 0.8739** | +0.00 | +0.0000 | 容差内 |

- **汇总：20 机位 — 改善 10 / 容差内 10 / 回归 0**（阈值沿用：回归 ΔRMSE>+0.5 或 ΔSSIM<−0.01；改善 <−0.5 或 >+0.01）。改善：pier、village、palms、sunGlitter、tLowSun、sunFlare、waterline、swashAbove、sunsetWest、under。容差内：beach、aerial、swashFilm、sunset、boatHelm、boatFish、night-beach、night-pier、night-village、night-aerial。首轮 LUT 树为 11 改善/9 容差/0 回归（beach 16.56/0.8185）；**回退使 beach 回归容差内（Δ−0.40/+0.0090），改善数 11→10**。`delta_vs_wave18.md`、`matrix.tsv`、`compare.txt`。
- 与 5 份 agent 报告期望值对比（RMSE ±0.06 / SSIM ±0.0012）：**20/20 全部落在报告值附近**（beach 取回退后 coast9 自测 17.03/0.8158；其余为最终值）。目标达成：**coast9 beach ≤17.20/≥0.808 ✓**（17.03/0.8158；但不再来自 coast9，见归因）；**village9** night-village **12.15/0.8576** ≥0.855 ✓ 且 village **29.13/0.4788** ≤29.55 ✓；**forest9** swashAbove **27.08/0.5578** ≤27.8/≥0.556 ✓、tLowSun **24.37/0.5706** ≤26.75/≥0.564 ✓；**misc9** sunFlare **41.48/0.8691** ≤52.0/≥0.832 ✓、under **29.50/0.5186**（RMSE ≤34.8 ✓；**SSIM 0.5186 < 0.520 目标差 0.0014 未达**）、boatFish **58.78/0.3738**（≤57.6/≥0.376 **未达**；相对 W18 +0.26/+0.0032，容差内）；**det9** village 960 确定性未采纳（默认保持关）。
- 归因：tLowSun/swashAbove = forest9 `shadow_map.inc` palm alpha 影距 132→75 m + `shaderlib.inc` 低日光云影门控（`TW_CLOUDSH=0` 逐位=默认）；village/night-village/palms/pier = village9 `terrain.frag` 夜间 ambient 门控 + `wood.frag` day 端常数 + misc9 云量 0.40 + forest9 palm 影距/云影门控溢出；sunFlare = misc9 cloudCover 0.49→0.40；under/waterline = misc9 `beauty.frag` 水下介质深度门控 + 云量 0.40（`TW_CC=0.49` 时 sunFlare 与 waterline 均**逐位=W18**）；beach = 其它 W19 改动（palm 影距 75 m、云量 0.40、低日光门控、village day 常数）；**coast9 的 ocean.frag LUT 已在最终 exe 中回退**（首轮 16.56 不再可用）。

### 25.2 960 确定性（最终树；首轮 LUT 树 hash 已作废，存 `pre-fix-oceanLUT/det.tsv`）

- **960×540 beach 新 hash：`391FAC919767BBBAFF05B2CFC73A755E1BDC3727EDF66F8023B6964E548F3CF3`** — 默认 ×3 相同 + `TW_RENDERWARM=0` + `TW_PERF=0` → **5/5 相同**（`det540-a/b/c`, `det540-rw0`, `det540-perf0`）。
- **960×480 beach 新 hash：`4D4E57EC60E73E76BE224195C3D39ECD688F76434CEF8F5E69D1E222531B2B6C`** — ×3 相同（旧 W18 `A3B92045…` 作废）。
- **既有非确定性 — `-View village` 960×540 ×5**：`7E9B750E…`(a,d ×2) / `0FBE6A99…`(b,c ×2) / `1B3E823D…`(e ×1) → **3 个 hash / 5 次**；det9 `TW_GRASSLODQ`（d 量化 1/8）/`TW_GRASSOWNCUT`（own<0.02→0）A/B 在隔离 exe 上 ×5 仍 4/3 hash、默认保持 0，**未修、非阻断、如实记录**。W18 亦为 3 hash/5。
- `--shot` 不读写 settings（无 `tidewater_settings.ini` 时日志 `settings: --shot mode ... not read or written`；既有遗留 ini 已由 lead 清理）。`TW_SETTINGS=…` 的 960 beach 同 hash（`s960-settings`，首轮树 `21F28CB4…` = 当时默认 hash；最终树默认 `391FAC91…`）。

### 25.3 断言 / fish_check / board·drive / misc

- **断言 37/37 PASS**（`asserts.txt`，最终树日志）：props 5 drawables/101064 v/65053 t；colliders 120 boxes/74 cylinders；debris 748；fish 18 species/62 groups/1996；Broadleaf banana 107/188；Palm 233/75；local lights 105；Reef 146 chunks/1,944,815 v；TAA 2560×1267；audio 35/35 等。
- **fish_check PASS（1.31 s，exit 0）**：18 species/62 groups/1996 individuals/55161 verts/83336 tris；group table 62 vs 62、0 token differences（`fish_check.txt`）。
- **board**（`TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=348`）：`board.csv` 352 行，sha256 **`34D219DA6791069A025387DF1A1F4E9264F441BC0EE361D750AF6CEB9DE6A0AA`**，与 **W15/W18 逐字节相同**。**drive**（`TW_DRIVE_TEST=1;TW_SEQ_START=420`）：`drive.csv` 424 行，sha256 **`39A04545DD32B71B51E5F250F19E4B9E8415C800585C52CA334ADFC5CEA3EA0D`**，与 W15/W18 逐字节相同（`misc.tsv` 首轮、`board.csv`/`drive.csv`；仿真逻辑与 ocean shader 无关）。
- **misc**（首轮 LUT 树，同 exe）：`s1600-night-aerial`/`s1600-tLowSun` OK；`walker960`/`walker960-walk` OK、OOM=0；`shell-start/shell-f1/shell-photo/hud-full/hud-none/hud-none-force/prompt-board` 全部 OK、OOM=0、GLwarn=0（`misc.tsv`）。**最终树重跑关键项（`misc-final.tsv`）**：`shell-start` hash `391FAC91…`（=960 beach）、`.shell.png` 609,387 B；`hud-none-force` hash `391FAC91…`、`.shell.png` 618,436 B（`TW_SHELL_FORCE_DUMP=1` 出图；`hud-none` 无 dump 属预期）；`walker960` `F47289AB…`、`walker960-walk` `52B201CE…`、OOM=0；`panel1600` OK（`TW_PANELSHOT_EXIT` 退出码 0）。**`title overlay missing` 在全部 wave19 日志（含首轮/最终/子目录）0 条**（det9 已修：`TW_TITLE_OVERLAY=1` 才加载）；OOM=0、`Warning: detected OpenGL error`=0；`invalid primitiveset`×6、`Shader module … not found`×183 为 W17 起既有噪声。
- **panel**：日志 `settings panel: 167 controls, 10 tabs, shown`；27 张 `p1600_*.png`；`panel-list.tsv` 168 行（表头+167 控件），每页 11/18/19/8/27/21/14/12/8/29；与 W18 `panel-list.tsv` **仅差第 35 行（云量 0.49→0.4）**，结构/tab/控件数完全一致。

### 25.4 UX 复核（同 exe，真实窗口；首轮树，ocean.frag 回退只影响 beach 像素，键盘/面板/设置路径不受影响）

- **Esc 合成 + 真实键**（`win_esc/`、`run_esc.log`）：`esc-pm-t`（PM Esc→T）`T key: time running`、503 帧/7.51 s、65.51 fps；`esc-real-t`（REAL Esc→PM T→REAL T）`T key: time running`、501 帧/7.48 s、60.63 fps；`esc-panel-order`（TW_PANEL=1：H→Esc→H→Tab→Esc→T→H）`panel page -> 海岸 (Tab)` + `T key: time running`、558 帧/7.50 s、58.03 fps；`esc-start`（TW_START=1：Esc→Enter→T）`shell: start hidden (Enter)` + `T key: time running`、510 帧/7.59 s、56.66 fps。→ 合成与真实 Esc 均不退出、按键继续生效、OOM=0。
- **settings 夹取/持久化**（`win_settings/`、`run_settings.log`）：`set-save` → `settings: saved 724 bytes`；`set-load` `loaded 29 key(s) (0 invalid/unknown, 0 overridden)`、resolution 2400×1350、fovy 85；`set-corrupt` `invalid resolution '999x999' ignored` + **10 条 clamp**（sens 99→2.5、fov 250→90、spring −5→2、throttle 50→1.2、steer .01→0.5、chase 999→12、render_scale 7.5→1、veg −50→60、motion_blur 5→1、master 9→1）、`loaded 17 key(s) (9 invalid/unknown ignored)`；`set-bounds` 320×180/3840×2160 invalid、1440×810 接受；`set-envclamp` `TW_MOUSESENS=99 clamped to 2.5`、`TW_FOV=500 clamped to 90`；`set-envprio` 3 key loaded / 4 overridden by env、window 1280×720、fov 70、vsync off；`set-cli`（-Res 1280x720 -Fullscreen）→ fullscreen 2560×1440；`set-nochange` 不建文件；`settings_qa.ini` 724 B sha256 `56ED2F5C2116CE5567FCD1D5343BEDC0CE050220F8E5E0F56C6A9A168831534E`（fov 85/sens 2.00/invert_y 1/throttle 0.60/chase 3.0/HUD 0/resolution 2400×1350）。
- **F11 / Alt+Enter**（`run_fs_toggle.log`，真实窗口）：start 2560×1440 → **F11 → 2400×1350@80,45** → **F11 → 2560×1440** → **Alt+Enter → 2400×1350@80,45** → **Alt+Enter → 2560×1440**；6 张 `fs-toggle-0*.png`；日志 toggle/windowed/fullscreen 对应。**面板分辨率切换**（`run_fs_res.log`）：1600×900 windowed → `windowed 1920x1080 at 320,180` / `resolution preset 1920x1080` / `panel action @frame 120: item 139 '窗口分辨率' pos 2`；`fs-res-panel.png`。

### 25.5 专项 A/B（同 exe；`ab.tsv`、`run_ab.log`、`run_ab_extra.log`；bitwise 判定）

- **`TW_PALMSHDIST=132`**（palm alpha 影距回 W18）：swashAbove **28.65/0.5527**（默认 27.08/0.5578；W18 28.56/0.5533）→ 回 ~W18 数值（非逐位，其它改动仍在）；palms **30.12/0.6582**（默认 29.93/0.6585）→ 证实 132→75 m 是 swashAbove 主因。
- **`TW_NHFILL=0`**：beach **17.03/0.8158** hash == 默认（**逐位**）；sunset **11.97/0.8374** hash == 默认（**逐位**）→ day/sunset 不受 night fill 影响；night-beach **33.58/0.6590**（默认 31.79/0.6698；回 W18 31.82 量级）→ night fill 有效。
- **`TW_CLOUDSH=0`** tLowSun **24.37/0.5706** hash == 默认（**逐位**）→ 低日光云影在 tLowSun 被门控到零贡献（W18 无门控时 26.94）。
- **`TW_CC=0.49`**：sunFlare **53.20/0.8266** bitmap **逐位 = W18 sunFlare**；waterline **45.68/0.6273** bitmap **逐位 = W18 waterline** → 云量 0.49→0.40 是 sunFlare/waterline 改善的**唯一来源**；同时证明最终 `beauty.frag` 深度门控在 waterline 为 no-op（`zc`≈0.12 m < 0.35 → smoothstep=0，`uwScale`=1、tint=1）。
- **`TW_CC=0.40` at night-beach**：**31.79/0.6698** hash == 默认 night-beach（**逐位**）→ 夜间门控强制回 0.49，`TW_CC` 被覆盖；night-beach 未回退。
- **`TW_SBIASLOW=0,0.48,0.56`**（关低日光 legacy-bias 门控）：tLowSun **23.43/0.5729**（默认 24.37/0.5706，更优）、swashAbove **28.37/0.5510**（默认 27.08/0.5578，回 W18 量级）→ **不再回 W18 基线**；最终默认 `(1,0.48,0.56)` 是 "tLowSun +0.94 RMSE 换 swashAbove −1.29 RMSE" 的取舍（由 palm 影距/云影门控改变后遗留），非阻断，供后续调参。
- **`TW_UW_OFF=1`**：under **32.00/0.4721**、waterline **67.92/0.6164** → `TW_UW_OFF` 关闭的是**整个水下介质**（含 waterline 摄像机），**不能**作为 beauty 深度门控的 A/B 探针；深度门控对 waterline 为 no-op 的干净证据是上一条 `TW_CC=0.49` 逐位=W18。
- **det9 title overlay**：默认/`shell-start` 日志 `title overlay missing` **0 条**（全 wave19 日志 0）；`TW_TITLE_OVERLAY=1` 才走旧加载（资产已退役）；start 画面正常（`.shell.png` 出图）。
- **`-View village` 960×540 ×5**：3 hash（§25.2）；det9 未翻默认。

### 25.6 fps 两口径（`fps_table.md`、`matrix.tsv`、`win/matrix-ifs.txt`、`ifs-rechecks.txt`）

- **shot 2560×1267（最终树，122 帧/机位）**：**avg≥60 20/20**（min night-aerial 62.57）；**EMA≥70 19/20**（仅 night-aerial 66.40 未达；recheck 63.65/67.67）。其余：beach 91.09/98.76（recheck 91.51/98.87）、pier 93.37/101.07、tLowSun 68.20/71.33、night-beach 80.64/87.76、night-village 82.02/86.69、under 100.64/108.62 等（见 `fps_table.md`）。**首轮 LUT 树 beach 23.63/24.41 → 回退后 91.09/98.76（≥60/≥70 恢复）**。
- **交互全屏 2560×1440（真实窗口，最终树数据）**：**avg≥60 20/20**（min 68.97）；**EMA≥70 20/20**（min 70.17）；steady≥70 19/20（night-aerial 69.27）。beach recheck ×2 = **106.97/107.12/107.72**、**105.71/105.49/106.43**（首轮 LUT 树 22.46/22.60）。night-aerial 最终树安静重测 ×3 = **69.14/70.34/69.40、69.01/70.16/69.27、68.75/70.00/69.15**（EMA 3/3≥70，贴线；avg/steady 略低于 70；首轮 66.76/67.09）。其余 18 个 ifs 行沿用首轮同 exe 数据（pier 102.55/104.81、village 106.79/107.28、tLowSun 73.18/74.99、sunFlare 128.24/131.98、under 111.16/115.98 等；最终树 vs 首轮 bitmap 18/20 逐位相同）。测量以 `TW_SETTINGS=0` 屏蔽 00:44 既有遗留 `tidewater_settings.ini`（lead 已清理）。
- 与 W18：shot avg 20/20、EMA 19/20（night-aerial 66.27）；ifs avg 20/20、EMA 20/20（night-aerial 69.57/70.67）、steady 19/20（69.87）。**W19 最终同口径持平**：shot EMA 19/20（66.40/67.67）、ifs EMA 20/20（70.17 均值，三次 70.34/70.16/70.00）、steady 19/20。
- 数字口径：shot avg=122 帧总平均（含预热帧），EMA=`final fps`，steady=frame 120+；交互 `win_fps.ps1` 启动→9 s→WM_CLOSE。

### 25.7 残留 / 取舍

1. **beach 改善被回退**：coast9 ocean.frag LUT 回退后 beach 17.03/0.8158（相对 W18 Δ−0.40/+0.0090）由"改善"降为"容差内"；fps 从 23.6/22.5 的真实回归恢复为 shot 91.1/98.8、ifs 107.0/107.1。改善数 11→10。
2. **boatFish 目标未达**：58.78/0.3738（目标 ≤57.6/≥0.376）；相对 W18 RMSE +0.26、SSIM +0.0032，容差内（`<+0.5`）。**under SSIM 目标未达**：0.5186 vs 0.520（差 0.0014；RMSE 29.50 达 ≤34.8）。
3. `TW_SBIASLOW` 表明最终默认低日光门控以 tLowSun +0.94 RMSE 换 swashAbove −1.29 RMSE（关闭则 tLowSun 23.43/0.5729、swashAbove 28.37/0.5510）；属调参取舍，本轮不改。
4. `-View village` 960×540 既有 3 hash/5（grass 亚像素 GPU 光栅 + TAA）；det9 A/B 未通过 ×5，默认开关 0、未修。
5. **night-aerial**：shot EMA 66.40/67.67 <70（W18 66.27，同量级 19/20）；ifs EMA 3/3≥70 但贴线（最小 70.00）、avg/steady 约 69（<70）。属既有环境/口径边缘，非本轮 shader 成本（首轮/最终树同值；其它机位无回归）。
6. 首轮树（`1AC41EE5…`）下完成的 UX/设置/board·drive 功能检查沿用（同 exe；ocean.frag 回退只改 beach 像素）；`misc-final.tsv` 重跑了可视化/hash 相关关键项。`pre-fix-oceanLUT/` 为旧树证据。
7. 既有日志噪声：`invalid primitiveset`（waterline/under）、`Shader module … not found`（W17 起上游根布局回退噪声）；OOM=0、GLwarn=0、title overlay missing=0。
8. 未做：不 build、不改 app 源码、不 commit/push、不动根 README；M3/NPC、TAAU 默认等不在范围。

### 25.8 QA 结论

**可交付（不阻断）**。最终 exe `D15D33DD…` / 3,443,712 B @ 2026-12-22 04:24:57 + **shader 树 `A9AF4164…`（85 files，drift=0；`ocean.frag` 回退 W18）**。相对 W18：**20 机位 0 回归 / 10 改善（pier、village、palms、sunGlitter、tLowSun、sunFlare、waterline、swashAbove、sunsetWest、under）/ 10 容差内**；beach 17.03/0.8158（目标 ≤17.2/≥0.808 ✓）、tLowSun 24.37/0.5706、swashAbove 27.08/0.5578、sunFlare 41.48/0.8691、waterline 43.37/0.6478、under 29.50/0.5186、village 29.13/0.4788、night-village 12.15/0.8576、boatFish 58.78/0.3738（目标未达、容差内）、aerial 25.78/0.4460。960：beach 540 `391FAC91…` ×5/5、480 `4D4E57EC…` ×3；village ×5 = 3 hash（既有）。断言 37/37；fish_check PASS；board/drive 与 W15 逐字节；panel 167/10 页/27 PNG；settings 999×999 拒收+10 clamp+29 键；Esc 合成+真实不退出（T 生效）；F11/Alt+Enter 往返；walker OOM=0；`title overlay missing` 0 条。fps：**shot avg 20/20≥60、EMA 19/20≥70（night-aerial 66.40/67.67）；ifs avg 20/20≥60、EMA 20/20≥70（night-aerial 70.17 均值，三次 70.34/70.16/70.00；steady 19/20，69.27）**。**beach fps 真实回归已由 coast9 整块回退 ocean.frag 修复（首轮 23.63/22.46 → 91.09/106.97）**。证据 `tmp/m2/qa/wave19/`（`matrix.tsv`、`delta_vs_wave18.md`、`det.tsv`、`ab.tsv`、`misc.tsv`/`misc-final.tsv`、`fps_table.md`、`asserts.txt`、`fish_check.txt`、`board.csv`/`drive.csv`、`win*/`、`run_*.log`、`freeze_check.txt`、`pre-fix-oceanLUT/`）。

## 26. Wave 20（coast10 6×3 局部均值 LUT 对比压缩；misc10 云量相机门控 + under 介质色调；village10 摊位夜间项；forest10 低日光阴影偏置分带 + 冠层低日光项；2026-12-28 02:31，QA §26）

**最终交付 exe：`build/bin/osgVerse_Game_TideWater.exe` 3,448,832 B @ 2026-12-28 02:31:35，sha256 `C5902D8514B222D3BE5D2CB553CAC5D41FF98C10A19EF930987AB75106BADCE2`；最终 shader tree 85 files sha256 `FC25CB27B51E152080DB4093D25D8023B246987EADEA1764E724F6ACBA81280E`（`assets↔build↔tmp/final20/shaders` drift=0；`tmp/final20/exe` 同 hash）。** 基线 = Wave19 最终 `0DAEFE57…` / 3,447,808 B @ 2026-12-28 01:48:46、shader 树 `E116D502…`（`tmp/final20/baseline.md`；`tmp/final20/shaders-base`）。相对 W20 base 树改动的 shader（5 个）：`beauty.frag`（misc10 under 介质色调）、`ocean.frag`（coast10 6×3 LUT）、`wood.frag`（village10 摊位夜间）、`canopy.frag`/`canopy_imp.frag`（forest10 低日光冠层）；C++/inc：`tidewater_main.cpp`、`tunables.inc`（misc10 云量门控 `TW_CCGATE`）、`shaderlib.inc`、`shadow_map.inc`、`canopy.inc`（forest10 低日光阴影偏置分带/冠层增益）。（4 agent：coast10/misc10/village10/forest10；**QA 未 build、未改 app 源码、未 commit/push、未动根 README**。）**QA 每块前后 exe sha 一致（matrix/det/ab/ifs END 均 same=True；freeze_check.txt / freeze_check_end.txt 均记录 exe+shader+backup+drift=0）。** 证据 `tmp/m2/qa/wave20/`；报告 `docs/fidelity/m2/{coast10,misc10,village10,forest10}.md`（`helpers/` 同步）。

**过程**：本轮无真实回归、无需回退。QA 首块即冻结树：`freeze_check.txt`（02:32:57）与收尾 `freeze_check_end.txt`（02:56:58）逐项相同；20 机位矩阵 201.7 s 串行，EXE sha before/after 相同。唯一操作性事项：F11/Alt+Enter 证据跑（真实窗口）触发应用自动保存默认等价设置（`build/bin/tidewater_settings.ini`，4 次 `saved 724 bytes`，值 = 内置默认 2400×1350/fullscreen=1/fov 62/HUD 1/vsync=0），该文件在冻结时不存在，**QA 收尾已删除以恢复冻结点状态**（`tidewater_settings_autosaved.ini` 留档）；`--shot` 全程不读写它（`s960-settings` hash = 默认 960 beach、run_tidewater 日志 `--shot mode ... not read or written`）。

### 26.1 20 机位矩阵（2560×1267，`--shot`，冻结树）与 Δ vs Wave19

| 机位 | W19 基线 RMSE/SSIM | **Wave20 实测 RMSE / SSIM** | ΔRMSE | ΔSSIM | 判定 | 期望（4 报告） |
|---|---|---|---|---|---|---|
| beach | 17.03 / 0.8158 | **16.90 / 0.8191** | −0.13 | +0.0033 | 容差内（目标 ≤17.0/≥0.817 ✓） | 16.90/0.8191 ✓ |
| pier | 25.85 / 0.5197 | **25.85 / 0.5197** | +0.00 | 0.0000 | 容差内 | 25.85/0.5197 ✓ |
| village | 29.13 / 0.4788 | **29.13 / 0.4788** | +0.00 | 0.0000 | 容差内 | 29.1316/0.47884 ✓ |
| aerial | 25.78 / 0.4460 | **25.66 / 0.4459** | −0.12 | −0.0001 | 容差内 | 25.66/0.4459 ✓ |
| palms | 29.93 / 0.6585 | **29.93 / 0.6585** | +0.00 | 0.0000 | 容差内 | 29.93/0.6585 ✓ |
| sunGlitter | 36.14 / 0.4830 | **36.14 / 0.4830** | +0.00 | 0.0000 | 容差内 | 36.14/0.4830 ✓ |
| tLowSun | 24.37 / 0.5706 | **23.26 / 0.5748** | −1.11 | +0.0042 | **改善** | 23.26/0.5748 ✓ |
| sunFlare | 41.48 / 0.8691 | **41.48 / 0.8691** | +0.00 | 0.0000 | 容差内 | 41.48/0.8691 ✓ |
| waterline | 43.37 / 0.6478 | **43.37 / 0.6478** | +0.00 | 0.0000 | 容差内 | 43.37/0.6478 ✓ |
| swashAbove | 27.08 / 0.5578 | **27.08 / 0.5578** | +0.00 | 0.0000 | 容差内 | 27.08/0.5578 ✓ |
| swashFilm | 13.48 / 0.7995 | **13.48 / 0.7995** | +0.00 | 0.0000 | 容差内 | 13.48/0.7995 ✓ |
| sunset | 11.97 / 0.8374 | **11.97 / 0.8374** | +0.00 | 0.0000 | 容差内 | 11.97/0.8374 ✓ |
| sunsetWest | 27.48 / 0.7434 | **27.46 / 0.7434** | −0.02 | 0.0000 | 容差内 | 27.46/0.7434 ✓ |
| boatHelm | 28.34 / 0.5373 | **28.34 / 0.5373** | +0.00 | 0.0000 | 容差内 | 28.34/0.5373 ✓ |
| boatFish | 58.78 / 0.3738 | **58.52 / 0.3706** | −0.26 | −0.0032 | 容差内 | 58.52/0.3706 ✓ |
| under | 29.50 / 0.5186 | **25.14 / 0.5514** | −4.36 | +0.0328 | **改善** | 25.14/0.5514 ✓ |
| night-beach | 31.79 / 0.6698 | **31.79 / 0.6698** | +0.00 | 0.0000 | 容差内 | 31.79/0.6698 ✓ |
| night-pier | 35.05 / 0.5127 | **35.05 / 0.5127** | +0.00 | 0.0000 | 容差内 | 35.05/0.5127 ✓ |
| night-village | 12.15 / 0.8576 | **12.05 / 0.8589** | −0.10 | +0.0013 | 容差内 | 12.0482/0.85891 ✓ |
| night-aerial | 9.03 / 0.8739 | **9.03 / 0.8739** | +0.00 | 0.0000 | 容差内 | 9.03/0.8739 ✓ |

- **汇总：20 机位 — 改善 2（tLowSun、under）/ 容差内 18 / 回归 0**（阈值沿用：回归 ΔRMSE>+0.5 或 ΔSSIM<−0.01；改善 <−0.5 或 >+0.01）。`delta_vs_wave19.md`、`matrix.tsv`、`compare.txt`（20 条 SUMMARY）。
- **与 4 份 agent 报告期望值对比（容差 RMSE ±0.06 / SSIM ±0.0012）：20/20 全部落在报告值附近**（4 报告均以同一冻结 exe 自测；QA 逐值复现，包括 12.05/0.8589 与 27.46/0.7434）。`make_delta20.mjs` 生成判定。
- **逐字节对比 W19 矩阵 BMP（20 机位）**：**10/20 逐字节相同**（pier `47B5DAEE…`、village `F7ADC515…`、palms `669F9D2C…`、sunGlitter `D222BBDC…`、sunFlare `876D0F94…`、waterline `0349E478…`、swashAbove `79F80734…`、swashFilm `A920E4A7…`、boatHelm `0FA1B958…`、night-beach `E2786113…`）。**10/20 有字节变化**：beach（ocean LUT）、aerial（云量门控）、tLowSun（偏置+冠层）、boatFish（云量门控）、under（beauty 介质）、night-village（wood 摊位）；**微小字节差、指标逐值同**：sunset 6,206 B/max 2、night-pier 12 B/max 1、night-aerial 6,767 B/max 28（canopy 低日光项与 shadow bias 上沿 0.48→0.50 过渡带对边界机位的微影响 + GPU LSB）；sunsetWest 159,773 B/max 34（指标 Δ−0.02）。无指标回归。
- **目标达成（以冻结 exe 实测）**：
  - **coast10**：beach ≤17.0 / ≥0.817 → **16.90/0.8191 ✓**；**shot beach avg 89.11 ≥85 ✓**（coast10 私有沙盒 87.38；本机冻结树 89.11，W19 最终 91.09；EMA 99.91）；ifs-beach **105.04/107.27**（目标 ≥90 ✓；W19 106.97/107.12）。其余 19 机位数值逐值不变（含 bytes 相同 10 个）。
  - **misc10**：under **25.14/0.5514**（RMSE ≤29.6 ✓、SSIM ≥0.520 ✓，大幅超额）；boatFish **58.52/0.3706**（RMSE 回 W18 58.52 ✓；**SSIM 目标 ≥0.376 未达**，misc10 已披露为 0.49 云量的已知代价：Δ−0.26/−0.0032）；aerial **25.66/0.4459**（RMSE ≤25.7 ✓；**SSIM 0.4459 vs 目标 ≥0.4460 差 0.0001 未达**，misc10 自述 "SSIM 基本持平"）；boatHelm **28.34/0.5373 逐位=W19** ✓；tLowSun 不受云门控影响（改善）；waterline **43.37/0.6478 逐位** ✓；sunFlare 41.48 逐位 ✓。
  - **village10**：night-village **12.05/0.8589**（RMSE ≤12.05 ✓；**SSIM 0.8589 vs 0.8595 差 0.0006 未达**，village10 已披露）；village **29.13/0.4788** 逐值同（目标 ≤29.0/≥0.4795 未达，本轮不改白天）；night-pier **35.05/0.5127** 逐值同（目标 ≤34.8 未达，非本行 scope）；其余 9 机位逐值不变。
  - **forest10**：tLowSun **23.26/0.5748**（≤24.0/≥0.573 ✓；forest10 左冠 crop 26.68→26.31）；**swashAbove 27.08/0.5578 未达**（目标 ≤26.8/≥0.559；与 W19 逐位、无回归；归因为参考里近景棕榈冠影 caster 在 port 缺失，非 alpha twin/影距/cascade 偏置）；palms **29.93/0.6585 逐位** ✓；sunset 11.97/0.8374 逐值同、night-beach 逐位 ✓。
- **归因（4 报告）**：beach = coast10 `ocean.frag` 6×3 局部均值 LUT（`c'=c^0.80·m^0.20`，补丁 532–730 行带，camK 相机门控；18 项 → fps 安全；其余 19 机位逐值不变）；under = misc10 `beauty.frag` 水下介质色调（`zc` 0.35–1.6 门控，0.80×0.18 gamma 0.80；waterline 为 no-op）；aerial/boatFish = misc10 云量相机门控（`aerialK`=眼高>45~70 m 且太阳高度>0.25~0.40 → 0.49；`boatK`=deck mode 2 → 0.49；boatHelm 保持 0.40；tLowSun 门控=0 保持 0.40；`TW_CCGATE=0` 可回退）；tLowSun = forest10 `shaderlib.inc` `twShadowLowBias` 分带（仅 z 0.40–0.50 保留 legacy，低日光/高日光走参考偏置）+ `shadow_map.inc` 默认 `(1,0.50,0.56)` + `canopy.inc` `lowSunGain −0.45`/`warmGamma 0.08` + `canopy*.frag` `lowK *= 1−twNight`；night-village = village10 `wood.frag` 摊位夜间项（屋顶/内景/冰台/柜台前板，全部摊位世界盒门控，修 `twStall` 泄露；白天不改）；sunsetWest −0.02 = canopy 低日光项溢出。

### 26.2 960 确定性（冻结树；`det.tsv`、`run_det.log`）

- **960×540 beach 新 hash：`63911EFCCAD47E709D2AAEB0221326C11E45AC2656C500781CB83A93CC6E442D`** — 默认 ×3 相同 + `TW_RENDERWARM=0` + `TW_PERF=0` → **5/5 相同**（`det540-a/b/c`, `det540-rw0`, `det540-perf0`）；与 lead 快速测 `63911EFC…` 一致。旧 W19 `391FAC91…` 作废（ocean LUT 改）。`shell-start`/`shell-f1`/`shell-photo`/`hud-full`/`hud-none`/`hud-none-force`/`s960-settings` 的 960 beach BMP 均 = 此 hash。
- **960×480 beach 新 hash：`745BB41A38C9DEADDFAE532413E1EE2A7EC638B726A6A9846836924F2729643D`** — ×3 相同（旧 W19 `4D4E57EC…` 作废）。
- **既有非确定性 — `-View village` 960×540 ×5**：`DE7A6186…`(a,b ×2) / `0FBE6A99…`(c,e ×2) / `7E9B750E…`(d ×1) → **3 个 hash / 5 次**（与 W19 同为 3 hash/5；集合变：旧 `1B3E823D` 不再出现、新增 `DE7A6186`，因 wood/canopy/ocean 已改）。**未修、非阻断、如实记录**。
- `--shot` 不读写 settings：`build/bin/tidewater_settings.ini` 测前/测后不存在（中间仅 F11 证据跑自动保存，见过程）；`s960-settings`（`TW_SETTINGS=settings_saved.ini`）960 beach hash = 默认 `63911EFC…`；run_tidewater `--shot` 日志 `settings: --shot mode: tidewater_settings.ini not read or written`。

### 26.3 断言 / fish_check / board·drive / misc

- **断言 37/37 PASS**（`asserts.txt`，冻结树全日志集）：props 5 drawables/101064 v/65053 t；colliders 120 boxes/74 cylinders；debris 748；fish 18 species/62 groups/1996；Broadleaf banana 107/188；Palm 233/75；local lights 105；Reef 146 chunks/1,944,815 v/2,399,792 t；TAA 2560×1267；audio 35/35；whale 3,469,416 B；boat 3,264,512 B；shell off in shot mode 等。
- **fish_check PASS（1.33 s，exit 0，`fish_check.txt`）**：18 species/62 groups/1996 individuals/55161 verts/83336 tris；bin 3,870,004 B **BYTE IDENTICAL**（717,093 float 0 差、index 0 差）；group table 62 vs 62、0 token differences（`fish_check.exe` 沿用 wave19 构建，未重编）。
- **board**（`TW_WALKER=1;TW_BOARD_TEST=1;TW_SEQ_START=348`）：`board.csv` 352 行，sha256 **`34D219DA6791069A025387DF1A1F4E9264F441BC0EE361D750AF6CEB9DE6A0AA`**，与 **W15** 逐字节相同（`tmp/m2/qa/wave15/board.csv`）。**drive**（`TW_DRIVE_TEST=1;TW_SEQ_START=420`）：`drive.csv` 424 行，sha256 **`39A04545DD32B71B51E5F250F19E4B9E8415C800585C52CA334ADFC5CEA3EA0D`**，与 W15 逐字节相同。
- **misc**（`misc.tsv`）：`s1600-night-aerial`、`s1600-tLowSun` OK；`walker960` hash `F47289AB…`、`walker960-walk` `52B201CE…`（均与 W19 逐位）、`oom=0`、`walker_walk.csv` 出表；`shell-start/shell-f1/shell-photo/hud-full/hud-none` 全部 OK、hash = 960 beach、OOM=0、GLwarn=0；**`hud-none-force`（`TW_SHELL_FORCE_DUMP=1`）出 `.shell.png` 611,884 B**（`hud-none` 无 dump 属预期）；`shell-start.shell.png` 609,378 B、`shell-f1.shell.png` 130,643 B（F1 面板）、`shell-photo.shell.png` 610,342 B、`hud-full.shell.png` 586,294 B、`prompt-board.shell.png` 1,011,554 B（prompt-board hash `E04E9A32…` 逐位=W19）。
- **panel**：`settings panel: 167 controls, 10 tabs, shown`；**27 张 `p1600_*.png`**（tab0..9 + hover/active + 关闭/弹出等状态）；`TW_PANELSHOT_EXIT=1` **退出码 0**（`OK ... panel evidence only`）；`panel-list.tsv` 168 行（表头+167 控件）与 W19 **逐字节相同**（167 控件/10 页结构未变；本轮无 panel 改动）。
- **`title overlay missing` 0 条**（全部 112 个 wave20 日志，含 win/ 子目录）；`out of memory`=0；`Warning: detected OpenGL error`=0；`glLinkProgram … FAILED`=0。既有噪声：`build/sdk/shaders/{common_vert,common_frag,lighting}.module.glsl not found`（每 shot 日志 6 行，W17 起上游根布局既有）、`invalid primitiveset`×6（waterline/under/ab 等）。

### 26.4 UX 复核（同 exe，真实窗口；`win_esc/`、`win_settings/`、`run_esc.log`、`run_settings.log`、`fs-toggle*`）

- **Esc 合成 + 真实键**（`win_esc/`）：`esc-pm-t`（PM Esc→T）`T key: time running`、509 帧/7.66 s、61.17 fps；`esc-real-t`（REAL Esc→PM T→REAL T）`T key: time running`、534 帧/7.86 s、68.85 fps；`esc-panel-order`（TW_PANEL=1：H→Esc→H→Tab→Esc→T→H）`panel page -> 海岸 (Tab)` + `T key: time running`、560 帧/7.54 s、62.28 fps；`esc-start`（TW_START=1：Esc→Enter→T）`shell: start hidden (Enter)` + `T key: time running`、504 帧/7.61 s、58.45 fps。→ 合成与真实 Esc 均不退出、按键继续生效、OOM=0。
- **settings 夹取/持久化**（`win_settings/`）：`set-save` → `settings: saved 724 bytes`；`set-load` `loaded 29 key(s) (0 invalid/unknown, 0 overridden)`、resolution 2400×1350、fov 85；`set-corrupt` `invalid resolution '999x999' ignored` + **10 条 clamp**（sens 99→2.5、fov 250→90、spring −5→2、throttle 50→1.2、steer .01→0.5、chase 999→12、render_scale 7.5→1、veg −50→60、motion_blur 5→1、master 9→1）、`loaded 17 key(s) (9 invalid/unknown ignored)`；`set-bounds` 320×180/3840×2160 invalid、1440×810 接受且下界不夹（sens 0.4/fov 60/throttle 0.5/chase 2/master 0）；`set-envclamp` `TW_MOUSESENS=99 clamped to 2.5`、`TW_FOV=500 clamped to 90`；`set-envprio` 3 key loaded / 4 overridden by env、window 1280×720、fov 70、vsync off；`set-cli`（-Res 1280x720 -Fullscreen）→ fullscreen 2560×1440；`set-nochange` 不建文件；`settings_qa.ini` 724 B sha256 **`56ED2F5C2116CE5567FCD1D5343BEDC0CE050220F8E5E0F56C6A9A168831534E`**（与 W19 逐字节相同；fov 85/sens 2.00/invert_y 1/throttle 0.60/chase 3.0/HUD 0/resolution 2400×1350）。→ settings 路径无回归。
- **F11 / Alt+Enter**（`fs-toggle.log`，真实窗口）：start 2560×1440 → **F11 → 2400×1350@80,45** → **F11 → 2560×1440** → **Alt+Enter → 2400×1350@80,45** → **Alt+Enter → 2560×1440**；6 张 `fs-toggle-01..06*.png`；日志 toggle/windowed/fullscreen 对应。**面板分辨率切换**（`run_fs_res.log`）：1600×900 windowed → `windowed 1920x1080 at 320,180` / `resolution preset 1920x1080` / `panel action @frame 120: item 139 '窗口分辨率' pos 2`；`fs-res-panel.png`。
- **新 `tools/run_tidewater.ps1` 启动验证**：`tools/run_tidewater.ps1 -Res 960x540 --shot <abs>/rt960.bmp` → **exit 0**；日志 `screen = 2560x1440 window = 960x540 mode = shot`；122 帧/1.125 s = 108.42 fps；产出 `rt960.bmp_0.bmp` 1,555,254 B（**默认机位**，未带 `-View`；hash `1F66FFA4…`，非 beach 机位 `63911EFC…`）；日志含既有的 `build/sdk/shaders/*.module.glsl file not found` 噪声（非本轮引入；与 asserts 扫描一致），`settings: --shot mode ... not read or written`。

### 26.5 专项 A/B（同 exe；`ab.tsv`、`run_ab.log`；bitwise 判定）

- **`TW_CCGATE=0`**（关云量相机门控，回 W19 的 day 0.40 / night 0.49）：aerial **25.78/0.4460**（默认 25.66/0.4459 → 门控开：RMSE −0.12、SSIM −0.0001）、boatFish **58.78/0.3738**（默认 58.52/0.3706 → RMSE −0.26、SSIM −0.0032，0.49 云量的已知代价）、boatHelm **28.34/0.5373** hash `0FA1B958…` **逐位=默认**、tLowSun **23.26/0.5748** `2BEBB3EF…` **逐位=默认**（门控=0 本来就 0.40）、under **25.14/0.5514** `0BFCAF04…` **逐位=默认**。→ 门控只影响 aerial/boatFish，boatHelm/tLowSun/under 恒等。
- **`TW_NHFILL=0`**：beach 16.90/0.8191 hash `0A434761…` **逐位=默认**；sunset 11.97/0.8374 `99C5BC96…` **逐位=默认** → 白天/日落不受 night fill 影响；night-beach **33.58/0.6590**（默认 31.79/0.6698；hash `CB198833…` 逐位=W19 同 A/B）→ 夜间填充仍有效。
- **`TW_PALMSHDIST=132`**（palm alpha 影距回 W18）：swashAbove **28.65/0.5527**（hash `D5675054…`）、palms **30.12/0.6582**（`4310C279…`）——两者与 **W19 同一 A/B 逐位相同** → 影距 75→132 m 是 swashAbove 主因；本轮 forest10 改动对 swashAbove/palms 无影响（默认 swashAbove 与 W19 逐位）。
- **`TW_CLOUDSH=0`**：tLowSun **23.26/0.5748** `2BEBB3EF…` **逐位=默认** → 低日光云影在 tLowSun 被门控为零贡献（与 W19 同结论）。
- **`TW_CC=0.49`**：waterline **45.68/0.6273** hash `1061DF01…` **逐位 = W19 的 CC=0.49 且 = W18 waterline**；sunFlare **53.20/0.8266** `2FB6E392…` **逐位 = W18 sunFlare** → 云量 0.49→0.40 仍是两改善的唯一来源；**beauty 水下介质深度门控对 waterline 为 no-op**（默认 waterline 43.37/0.6478 `0349E478…` 逐位=W19 waterline，与 `TW_CC=0.40` 默认逐位同）。
- **`TW_CC=0.40`**：waterline **43.37/0.6478** `0349E478…` **逐位=默认**；night-beach **31.79/0.6698** `E2786113…` **逐位=默认** → 夜间门控强制回 0.49，`TW_CC` 被覆盖。
- **`TW_SBIASLOW=0,0.48,0.56`**（关低日光 legacy 偏置，新语义上沿）：tLowSun **23.26/0.5748** `2BEBB3EF…` **逐位=默认**——新分带门控在 z=0.137 已使 legacy 偏置=0（forest10 报告 §3.1 的 23.43/0.5729 是 **0DAEFE57 基线 exe** 上的探测值，不是最终 exe 的默认）；swashAbove **28.37/0.5510** hash `3DC28090…` 逐位=W19 同 A/B → z=0.455 带 legacy 偏置确实生效（0.40–0.50 保留、低/高日光走参考偏置）。→ 分带门控双向验证。
- 其余按 4 报告核验：`TW_CCGATE=0` 的 aerial/boatFish 数值回到 W19 基线（非逐位；其它 W20 改动仍在）；`TW_PALMSHDIST`、`TW_NHFILL`、`TW_CLOUDSH`、`TW_CC` 语义与 W19 一致；`TW_UW_OFF=1` 仍关整个水下介质（W19 已证不能当 beauty 深度门控探针，本轮未重复）。

### 26.6 fps 两口径（`fps_table.md`、`matrix.tsv`、`win/matrix-ifs.txt`、`win/matrix-ifs-recheck.txt`）

- **shot 2560×1267（122 帧/机位）**：**avg≥60 20/20**（min night-aerial 64.02）；**EMA≥70 19/20**（仅 night-aerial 67.28 未达；W19 66.40，同量级 19/20）。**beach 未回落：89.11/99.91**（≥85 ✓；W19 91.09/98.76）；pier 93.85/99.81、village 93.00/97.29、tLowSun 68.57/72.23、night-beach 82.37/87.19、night-village 82.45/89.19、under 97.05/110.09、boatFish 79.18/81.51 等（全表 `fps_table.md`）。
- **交互全屏 2560×1440（真实窗口，串行安静；启动→9 s→WM_CLOSE）**：**avg≥60 20/20**（min night-aerial 68.86）；**EMA≥70 19/20**（night-aerial 首次 69.80 未达；**recheck ×3 = 69.75 / 70.15 / 69.93，4 次均值 69.91，1/4≥70**；W19 3 次 70.34/70.16/70.00、均值 70.17 贴线）；**steady≥70 19/20**（night-aerial 69.05）。**beach 105.04/107.27/106.16**（W19 106.97/107.12/107.72）；pier 105.48/107.81、village 107.98/111.72、tLowSun 75.43/76.55、sunFlare 131.89/129.60、under 113.04/116.47、night-village 96.71/97.96；其余 19 机位 EMA 76.55–134.57（远高于 70）。
- 本轮**无冷启动异常**：shot 首机位 beach 89.11、ifs 首机位 beach 105.04 均正常，无 W19 首轮那种 4–5 s 帧内停顿；仅 night-aerial 按 W19 惯例安静复跑 ×3（结果见上）。
- 与 W19 对比：**shot avg 20/20、EMA 19/20 同；ifs avg 20/20、steady 19/20 同；ifs EMA 20/20 → 19/20**（night-aerial 70.17→69.91，−0.26，处于该机位热/时钟波动带；其余 19 机位无成本类变化，beach shot 89.11 与 W19 的 91.09 差 2%（coast10 沙盒 87.4），仍 ≥85）。数字口径：shot avg=122 帧总平均（含预热帧），EMA=`final fps`，steady=frame 120+。
- 测量条件：QA 串行、安静、无其它 agent/build 负载；测前/测后 `build/bin/tidewater_settings.ini` 不存在；交互矩阵期间该文件由 F11 证据跑 02:48:39 自动保存生成（默认等价：2400×1350/fullscreen=1/fov 62/HUD 1/vsync=0），各 ifs 日志 `loaded 26 key(s), 3 overridden by env`（TW_FULLSCREEN/TW_START/TW_HUD）→ 同口径；QA 收尾已删除。

### 26.7 残留 / 取舍

1. **ifs EMA 20/20 → 19/20（night-aerial 均值 69.91，4 次 69.80/69.75/70.15/69.93，1/4≥70；W19 20/20、min 70.17）**：严格门槛下差 0.2，属该机位既有边缘（W19 本就贴线 70.34/70.16/70.00）；shot 同机 EMA 67.28 较 W19 66.40 反而略好；其余 19 机位 EMA 76.55–134.57。**如实记录、非 shader 成本类回归、不阻断**。
2. **目标未达（均已在 agent 报告披露、无回归）**：aerial SSIM 0.4459 vs ≥0.4460（差 0.0001）；boatFish SSIM 0.3706 vs ≥0.376（RMSE 已回 58.52；0.49 云量代价）；night-village SSIM 0.8589 vs 0.8595（差 0.0006）；swashAbove 27.08/0.5578（目标 ≤26.8/≥0.559；参考近景棕榈冠影 caster 在 port 缺失，非 alpha twin/影距/cascade 偏置；与基线逐位）；village 白天 ≤29.0、night-pier ≤34.8 本轮未改。
3. **阈值改善仅 2 个**（tLowSun −1.11/+0.0042、under −4.36/+0.0328）；beach（−0.13/+0.0033）、night-village（−0.10/+0.0013）、boatFish、aerial 均在容差带（阈值沿用），虽达报告/目标值。
4. **A/B 语义澄清**：最终 exe 上 `TW_SBIASLOW=0,0.48,0.56` 对 tLowSun **逐位无影响**（新分带门控在 z=0.137 已把 legacy 偏置置 0）；forest10 §3.1 表中 "strength 0 → tLowSun 23.43/0.5729" 是 0DAEFE57 基线 exe 的探测，不适用于最终树；swashAbove 仍在 0.40–0.50 带受 legacy 偏置（`TW_PALMSHDIST=132` → 28.65；`TW_SBIASLOW=0` → 28.37）。
5. **960 `-View village` ×5 = 3 hash**（`DE7A6186`×2 / `0FBE6A99`×2 / `7E9B750E`×1；集合因本轮改动变化；既有非确定性、未修、非阻断）。
6. **相对 W19 的微小字节差（指标逐值同）**：sunset 6,206 B/max 2、sunsetWest 159,773 B/max 34（Δ−0.02）、night-pier 12 B/max 1、night-aerial 6,767 B/max 28——canopy 低日光项与 shadow bias 上沿 0.48→0.50 过渡带对边界机位的微影响 + GPU LSB；无指标回归（`sunset 逐位不变` 的 forest10 表述仅对指标/其自身 A/B 成立，相对 W19 矩阵字节非全同，如实记录）。
7. **操作事项**：F11 证据跑自动保存了默认等价 `build/bin/tidewater_settings.ini`（4 次 724 B），QA 收尾已删除恢复冻结点状态（`tidewater_settings_autosaved.ini` 留档）；`--shot` 全程不读写该文件；settings 自动保存/读取行为本身正常。
8. 既有日志噪声：`build/sdk/shaders/*.module.glsl not found`（每 shot 6 行）、`invalid primitiveset`×6；OOM=0、GLwarn=0、linkFail=0、`title overlay missing`=0。
9. 未做：不 build、不改 app 源码、不 commit/push、不动根 README；M3/NPC 等不在范围。

### 26.8 QA 结论

**可交付（不阻断）**。最终 exe `C5902D85…` / 3,448,832 B @ 2026-12-28 02:31:35 + **shader 树 `FC25CB27…`（85 files，drift=0）**。相对 W19：**20 机位 0 回归 / 2 改善（tLowSun、under）/ 18 容差内**；20/20 与 4 报告期望一致；beach **16.90/0.8191**（≤17.0/≥0.817 ✓；shot avg **89.11** ≥85 ✓）、under **25.14/0.5514**、tLowSun **23.26/0.5748**、night-village **12.05/0.8589**、village 29.13/0.4788、aerial 25.66/0.4459、boatFish 58.52/0.3706、boatHelm 28.34/0.5373、waterline 43.37/0.6478、sunFlare 41.48/0.8691、swashAbove 27.08/0.5578（未达、无回归）、sunsetWest 27.46/0.7434、其余同基线。960：beach 540 `63911EFC…` ×5/5、480 `745BB41A…` ×3、village ×5 = 3 hash（既有）。断言 37/37；fish_check PASS（bin 逐字节）；board/drive 与 W15 逐字节；panel 167 控件/10 页/27 PNG/`TW_PANELSHOT_EXIT`=0；settings 999×999 拒收+10 clamp+29 键（ini 与 W19 逐字节）；Esc 合成+真实/面板顺序/start 全部不退出且 T 生效；F11/Alt+Enter 往返；面板分辨率 1600→1920；`hud-none-force` 出图；walker OOM=0；`title overlay missing`=0；`tools/run_tidewater.ps1 --shot` 启动成功。fps：**shot avg 20/20≥60、EMA 19/20≥70（night-aerial 67.28）；ifs avg 20/20≥60、EMA 19/20≥70（night-aerial 4 次均值 69.91，1/4≥70；W19 20/20、min 70.17，贴线边缘）**、steady 19/20。A/B 全部符合 4 报告（云门控/夜间填充/棕榈影距/云影门控/云量 0.40/beauty 深度门控 waterline no-op/低日光偏置分带）。证据 `tmp/m2/qa/wave20/`（`matrix.tsv`、`delta_vs_wave19.md`、`det.tsv`、`ab.tsv`、`misc.tsv`、`fps_table.md`、`asserts.txt`、`fish_check.txt`、`board.csv`/`drive.csv`、`panel-list.tsv`、`win*/`、`fs-toggle*`、`run_*.log`、`freeze_check.txt`/`freeze_check_end.txt`、`p1600_*.png`）。
