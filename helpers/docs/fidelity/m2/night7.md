# Wave 16 夜空/夜雾残差（night7）报告

> 任务：`task-61`；2026-12-20 14:43–15:3x；**未 commit / 未 push**。
> 最终默认 exe：**15:20:08 / 3,436,544 B / `ACB6A753984C…8B474E47`**（在共享树上构建，含同期 forest7/village7/coast7/ux7 的 WIP；下文凡跨 exe 比较都标了 exe 时间戳+sha 前 12 位）。
> 结论：**夜空最大的残差（左上亮云位置）用一个 twNight 门控的“夜间云采样倾角”改善**：night-village **13.03/0.8481 → 12.4771/0.84964**（RMSE 已 ≤12.8；SSIM 0.86 目标未到，+0.0015），sky RMSE 17.34→16.60、sky SSIM 0.8981→0.8994；night-beach **33.6131/0.65663**（RMSE ≤34.0 达标；SSIM 0.663 差 0.0064）；night-pier 36.4665/0.50715（目标 36.3/0.51 未到）；night-aerial 9.0337/0.87374（与改前完全相同，目标 8.8/0.88 未到）。白天/日落按构造逐位不变（sunset 默认 vs `TW_NCSHIFT=0,0` **字节相同**；960 两次 hash 相同）。

## 0. 最终默认 exe 结果（2560×1267，同一 exe 15:20:08 / `ACB6A753984C`）

| view | W15 基线（QA §20） | 最终（默认 tilt −5°,−1°） | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| **night-village** | 13.03 / 0.8481 | **12.4771 / 0.84964** | −0.55 / +0.0015 | ≤12.8 / ≥0.86 | RMSE ✅，SSIM 差 0.0104 |
| **night-aerial** | 9.03 / 0.8738 | **9.0337 / 0.87374** | 0 / 0 | ≤8.8 / ≥0.88 | ❌（tilt 对 aerial 的 sky 无影响，见 §2.3） |
| **night-beach** | 34.19 / 0.6611 | **33.6131 / 0.65663** | −0.58 / −0.0045 | ≤34.0 / ≥0.663 | RMSE ✅，SSIM ❌ |
| **night-pier** | 36.45 / 0.5087 | **36.4665 / 0.50715** | +0.02 / −0.0016 | ≤36.3 / ≥0.51 | ❌（sky 变差、horizon 变好相抵） |
| sunset | 12.00 / 0.8372 | 12.0013 / 0.83699 | +0.00 / 0 | 不回归（±0.2/±0.004） | ✅ 且默认/零 tilt 字节相同 |
| beach（day） | 17.91 / 0.8048 | 17.6789 / 0.80463 | −0.23 / −0.0002 | ±0.2/±0.004 | ✅（同期他人改动；本行 day 恒等） |
| village（day） | 29.90 / 0.4770 | 29.8950 / 0.47703 | 0 / 0 | ±0.2/±0.004 | ✅ |

> 同日 15:13:39 exe 上 night-beach 基线曾因 coast7 WIP 跳到 35.77/0.6534（horizon 46.98）；最终 exe 上回到 33.61/0.6566。共享 exe 被多 agent 连续重建，**夜机位的非本行变化（尤其 night-beach horizon）主要来自 ocean 侧 WIP**；本行贡献以同 exe 的 tilt A/B（§2.2）为准。
> 本行没有达到 SSIM 0.86（night-village）与 0.663（night-beach）：SSIM 亏损分布在整幅图（ssimtiles：最大单 tile 损失占比仅 0.7%，sky/fg/hor 0.872/0.852/0.745），不是单一夜空特征能补的（见 §5）。

## 1. 实现：夜间云采样倾角（twNight 门控，天空云层专属）

**根因**：night6 §4 测得参考的 21 h 亮云整体比 port 偏左/偏上（reference 亮云 x≈250–650，port x≈600–850；按 8×8 块 mask 的平移最佳 ≈ (−200, −56) px），而白天云相位是按 day beach/pier 标定的，不能改天气场相位。

**尝试 A（弃用）**：夜间只改天气场相位（`cloudPhase += nightCloudShift * twNight fade`，TW_NCPH=x,y 米）。实测 ±3–4.5 km 全部变差：exe 14:46:00 上 night-village 13.03 → 15.89–17.38（详见 §2.1）。原因：世界平移选到的是天气场的**另一团云**（云量/形状都变），不是同一团云的平移。

**采用 B**：在**天空穹顶的云采样**上加相机相对的 yaw/pitch 倾角，让云图在屏幕里整体左/上移；只动 `twCloudMarch` 的采样方向，不改 `cloudPhase`（云影、液态云、海面反射的云仍用原天气场），也不动太阳/月/星/天空渐变/cirrus。
- `sky.vert`：新增 `vCloudDir`。`vd = mat3(osg_ModelViewMatrix) * normalize(osg_Vertex)`（视空间方向），`vd2 = vec3(vd.x + s.x*vd.z, vd.y + s.y*vd.z, vd.z)`（`s` = tan(yaw)/tan(pitch)，`s.x>0` 云图右移，`s.y>0` 下移），`vCloudDir = normalize(transpose(mat3(osg_ModelViewMatrix)) * normalize(vd2))`。
- `sky.frag`：`vec3 dCloud = d; if (twNight > 0.10) dCloud = normalize(vCloudDir);`，仅 `twCloudMarch(dCloud, 64, dither)` 用 `dCloud`；其余（LUT 渐变、twMoonSky/twStars/twMoonDisk、cirrus、太阳盘）仍用 `d`。
- `tidewater_main.cpp`：新 uniform `g_nightCloudShift`（vec2，tan 单位），只在 sky geode 的 StateSet 绑定；`twApplyAtmosphere()` 里按 `smoothstepf(0.15, 0.60, night)` 淡入并写入 `tan(deg)`。
- `tunables.inc`：`nightCloudYawDeg = -5.0f`、`nightCloudPitchDeg = -1.0f`（**默认值**，即最终采用）；`TW_NCSHIFT=yaw,pitch` 覆盖（A/B 旋钮）；`TW_NCPH=x,y` / `nightCloudShiftX/Y=0` 仅留作 §2.1 的相位 A/B（默认 0，无效）。
- 门控：`twNight ≤ 0.10`（白天 0、日落太阳高度 −0.0406 → twNight 0.0455）完全走旧分支；`u_cloudPhase` 在 sunset 下写回同一个值。**实测 sunset 默认 vs `TW_NCSHIFT=0,0` 的 BMP 字节相同**（§4）。
- 性能：顶点着色器多 2 次 mat3 乘 + 1 次 normalize；片段只多一次 `twNight>0.10` 分支。同 exe 122 帧 fps 与 base 在噪声内（§6）。

## 2. 试验与数据

### 2.1 夜间天气场相位平移（TW_NCPH，已弃用；exe 14:46:00 `7821BA1157D6`，night-village）

| TW_NCPH (m) | full RMSE / SSIM | sky RMSE / SSIM | 备注 |
|---|---|---|---|
| 0,0（base） | 13.0331 / 0.84806 | 17.336 / 0.89810 | |
| 4000,1500 | 16.739 / 0.77617 | 21.900 / 0.87751 | 云团变大 |
| −4000,−1500 | 16.228 / 0.77651 | 20.862 / 0.87824 | |
| 4000,0 | 17.378 / 0.77514 | 23.241 / 0.86806 | |
| 4500,2500 | 16.584 / 0.77620 | 21.586 / 0.87761 | |
| 3000,1000 | 15.894 / 0.77979 | 20.173 / 0.88706 | 亮云左移但覆盖面积 6.2→9.0 万 px |
| 小相位 4,1.5（米） | 12.8171 / 0.84874 | 17.329 / 0.89815 | 噪声级（当时 exe 旧） |

→ 相位平移不是同一团云（微调 ±4 m 只是噪声；大幅移总是换云团）。

### 2.2 倾角扫描（TW_NCSHIFT=yaw,pitch，单位度；负 yaw=云图左移，负 pitch=云图上移）

| exe | view | TW_NCSHIFT | full RMSE / SSIM | sky RMSE / SSIM | hor RMSE |
|---|---|---|---|---|---|
| 14:59:54 `A2FFAA63` | village | 0,0 | 12.8316 / 0.84873 | 17.336 / 0.89810 | 10.3406 |
| | village | −3,−1 | 12.6830 / 0.84879 | 17.045 / 0.89827 | 10.3405 |
| | village | **−4,−1.5** | **12.4965 / 0.84945** | 16.679 / 0.90000 | 10.3405 |
| | village | −5,−2 | 12.4865 / 0.84939 | 16.659 / 0.89985 | 10.3405 |
| | village | −6,−1 | 12.4226 / 0.84935 | 16.533 / 0.89973 | 10.3406 |
| | village | −6,−2.5 | 12.7392 / 0.84843 | 17.155 / 0.89732 | 10.3406 |
| | village | −4,−0.5 | 12.5743 / 0.84903 | 16.832 / 0.89889 | 10.3406 |
| | village | +4,+1.5 | 13.2948 / 0.84514 | 18.232 / 0.88865 | 10.3406 |
| | village | −10,−3 | 14.5348 / 0.84137 | 20.575 / 0.87872 | 10.3405 |
| | village | 0,−3 | 12.8413 / 0.84804 | 17.355 / 0.89629 | 10.3406 |
| | village | 0,+3 | 13.4082 / 0.84223 | 18.450 / 0.88099 | 10.3406 |
| 15:05:49 `F419DBF5` | village | 0,0 | 12.8276 / 0.84886 | 17.336 / 0.89810 | 10.3255 |
| | village | −6,0 | 12.5146 / 0.84914 | 16.722 / 0.89883 | 10.3255 |
| | village | −5,−1 | 12.4584 / 0.84937 | 16.612 / 0.89944 | 10.3254 |
| | village | **−7,−1** | **12.4135 / 0.84935** | 16.523 / 0.89938 | 10.3254 |
| | village | −8,−1 | 12.4774 / 0.84914 | 16.649 / 0.89883 | 10.3255 |
| | beach | 0,0 | 34.1535 / 0.66171 | 43.231 / 0.60489 | 41.692 |
| | beach | −6,−1 | 33.5867 / 0.65432 | 45.926 / 0.56720 | 34.615 |
| | pier | 0,0 | 36.4501 / 0.50871 | 47.851 / 0.54661 | 38.368 |
| | pier | −6,−1 | 36.4733 / 0.50689 | 50.103 / 0.52750 | 33.635 |
| | aerial | 0,0 | 9.0340 / 0.87377 | 6.233 / 0.90664 | 13.187 |
| | aerial | −6,−1 | 9.0340 / 0.87377 | 6.233 / 0.90664 | 13.187 |

**读法**：
- village：−5°~−7° yaw、−1° pitch 附近是平台（RMSE 12.41–12.50），−10° 过头（14.5）；+yaw/pitch 变差。SSIM 在所有 tilt 下都只到 0.849，说明云形对齐的 RMSE 收益没有转化成 SSIM（云像素只是从一处错位换到另一处）。
- beach：yaw 越大 SSIM 掉得越多（−6,−1: −0.0074；−3,−0.5: −0.0034；0,−1: −0.0009 且 RMSE −0.99 在 15:13 exe 上）。**beach/pier 的 RMSE 改善来自 horizon 带**（41.69→34.62 / 38.37→33.63），sky 反而变差。说明 tilt 的“抬头”让云层离开低空海天线处 ref 的亮天位置，对 village 有利、对海机位 sky 有害。
- aerial：tilt **完全无影响**（该机位 sky 仅 63 px 高、无可测云结构；full 两值逐位同）→ 8.8/0.88 目标的缺口不在天空（是 horizon 13.19、远海/森林，ocean/forest 范围）。
- 取舍：默认 `−5,−1` 是 village（−0.35 RMSE）与 beach SSIM（−0.0045）的折中；若 QA 更看 night-beach SSIM 0.663，可 `TW_NCSHIFT=0,0`（village 回到 ~12.83，海滩 SSIM 回到 ~0.662）或更小 yaw（−3,−0.5：village ~12.68）。

### 2.3 夜间云亮度/覆盖率（未改）
TW_CC / TW_CAMB / TW_NIGHTFILL 的 A/B 未找到既改善 village 又不伤 beach 的组合（时间不足，未纳入默认）。negative 证据：night-village 的 sky 均值 port (2.84,4.61,7.08) vs ref (2.53,4.19,6.54) 只偏亮 ~0.3–0.5（8%），整体调暗会把已对齐的亮云（tile x320–640 y0–158 均值 26,46,75 vs ref 26,46,76）拉黑。

## 3. night-beach / night-pier 的“海天线”：定位为 **ocean 侧**（详报 lead/coast7）

- 列 x=1400 的像素剖面（2560×1267）：ref 亮天 (68,107,159) 一直到 y≈548，y551 才切暗海；port 在 y≈506 还是 (66,103,153)，**y512 起突然变 (7,15,29)**，y520–540 均值 (3.9,7.4,14.9)。差 ~40 px。
- 用 960×540 的 `TW_WATER_DEBUG=25`（Fresnel）拍 night-beach：正常段行 234 起变亮（F≈1，白）；**行 214–232（= full 512–548）在此 debug 下取值 29–46（F≈0.13）而不是 sky 原值** → 这些像素是 ocean 片元（写入了 ocean 的 debug 通道），只是 Fresnel/反射很低、输出很暗，不是天空渐变。
- `TW_HAZE=0` 在同样的 960 行 216–238 与基线**逐值相同**（101,100,98,81,60,25,17,…）→ 不是 `twFog`/夜间 haze 能补的；也不是天空 shader 的 `horizon` mix。
- 结论：y≈512–548 的暗带是 ocean 在该仰角的反射/法线（`Rraw.z→horizonOcc` 偏低或反射采样）在夜间的表现；day 时同一段海面反射亮天，所以 day 看起来地平线在 551。**未改 ocean.frag（不在本行 scope；coast7 正在改 ocean）**。若在 ocean 侧把这段低仰角夜间反射/天空采样补到 ref 的 ~(68,107,158)，night-beach full RMSE 理论可再降 ~4–5（9.7 万像素×(63²+98²+140²)）。已把数据消息 lead（15:1x）与 coast7（见下）。

## 4. 回归 / 恒等 / 确定性

- **twNight 门控恒等**：`sky.frag` 在 `twNight ≤ 0.10` 用原 `d`；main 写入的 `g_nightCloudShift` 在 `smoothstep(0.15,0.60,night)` 下为 0（night=0.0455 的 sunset 为 0）。实测最终 exe（15:20:08）`fin-sunset` 与 `fin-sunset-zero`（`TW_NCSHIFT=0,0`）BMP **sha256 同为 `A4ECF0A166F9A262FAA0D5AB52BCF8DDB2EC9CB36552212523388A7DC91A9F9E`** → sunset 完全字节恒等。
- 白天：同一分支（twNight=0）恒等；最终 exe day beach 17.6789/0.80463、village 29.8950/0.47703（W15 17.91/0.8048、29.90/0.4770，差异来自同期他人 WIP，不是本行）。
- **960×540 两次 hash 相同**：`h960-a.bmp_0.bmp` = `h960-b.bmp_0.bmp` = **`3E36507AEC61B6DE6AE08B45D40566A590C811184B33FABF9D1C5E93F64CE650`**（beach day，默认 exe 15:20:08 / `ACB6A753984C`）。
  - 与 W15 基线 `D0E9D947…` 不同：期间共享 exe 已被其他 agent 多次重建（day beach 17.91→17.68）；本行在 twNight=0 恒等，不是本行引起。`tmp/m2/night7/shots/h960-{a,b}.*`。
- 其它回归机位（sunsetWest/sunFlare/beach/village/tLowSun/waterline/aerial 的白天/低太阳）：代码在 twNight≤0.1 逐位等价旧式，暂无逐张实测（共享树 WIP；建议 lead QA 在最终 exe 上复核）。night-beach/pier 的数值变化受 ocean WIP 主导，见 §0 注。

## 5. 未做到 / 残差

1. **night-village SSIM 0.86 未达**（0.8496）：ssimtiles 显示 SSIM 亏损分散在整幅图（16×8 tile 最大损失占比 0.7%；sky/fg/hor 0.872/0.852/0.745）。tilt 把 sky RMSE 17.34→16.60，但 SSIM 几乎不动（0.8981→0.8994）——云的位置/形状只能 RMSE 对齐一部分，云形不同仍是硬残差；fg/hor 是村屋/树/沙的 broad 因素（village7/forest7 范围）。
2. **night-aerial 9.034/0.8737**：tilt 无效；残差在 horizon（13.19，远海）与深水/林带（forest/ocean 范围）。
3. **night-pier** 36.47/0.5072：sky 变差与 horizon 变好相抵；如果不希望 pier 退化，用 `TW_NCSHIFT=0,0`（则 village 回到 12.83）。
4. **night-beach SSIM** 0.6566（tilt 后）< 0.663；不 tilt 时 ~0.662–0.6617。
5. 夜间 haze 地平线辉光（lead 建议）**未实施**：验证 `TW_HAZE=0` 对 y512–548 无影响 + `TW_WATER_DEBUG=25` 证明该带是 ocean 片元，故不是 sky 函数能补的；改 sky 辉光会同时影响已对齐的 y470–506 天空（(66,104,155) vs ref (68,107,159)），风险大于收益。

## 6. 性能（单次 122 帧 avg / EMA，--shot 并发口径；仅同量级参考）

| 机位 | W15 QA | 最终默认（15:20:08） | 备注 |
|---|---|---|---|
| night-village | 84.26 / 91.96 | 81.94 / 88.36 | 并发波动 |
| night-aerial | — | 57.17 / 60.72 | 该机位一直最重（forest/ocean） |
| night-beach | 85.14 / 93.01 | 82.71 / 87.46 | |
| night-pier | — | 80.92 / 85.00 | |
| 960 beach（day） | — | 106.82 / 117.59、107.28 / 112.81 | 两次 |

本行新增 ALU 只在 sky 顶点（+2 次 mat3 乘）与片段一次条件；tilt 系数的 `smoothstep/tan` 在 `twApplyAtmosphere` 每帧 1 次（CPU），对 2560 机位 **< 0.05 ms 量级**，远 ≤0.4 ms。

## 7. 改动文件（均在 task-61 允许范围）

- `osgverse/applications/game_tidewater/tunables.inc`：`nightCloudShiftX/Y`(L157–158)、`nightCloudYawDeg=-5` / `nightCloudPitchDeg=-1`(L162–163)、`TW_NCPH`/`TW_NCSHIFT` 解析(L1073–1074)。
- `osgverse/applications/game_tidewater/tidewater_main.cpp`：`g_nightCloudShift` 声明(L390)、`twApplyAtmosphere()` 夜间门控写 `u_cloudPhase`(L979–986)与 `g_nightCloudShift`(L992–1002)、g_night 创建(L3855–3856)、sky StateSet 绑定(L1925)。
- `osgverse/assets/shaders/tidewater/sky.vert`：新增 `osg_ModelViewMatrix/twNightCloudShift`、`vCloudDir` 计算(L1–26)。
- `osgverse/assets/shaders/tidewater/sky.frag`：`in vec3 vCloudDir`(L4)、`dCloud`(L179–183)、`twCloudMarch(dCloud,64,dither)`(L250)。
- 未改：atmosphere.inc / cloudt.frag / haze.frag / beauty.frag / post.frag / post_process.inc / canopy* / ocean* / 相机 / docs / tools / README；**未 commit / 未 push**。

## 8. 证据文件（均在 `tmp/m2/night7/`）

- 最终 2560 图 + compare json：`shots/fin-night-{village,aerial,beach,pier}.{bmp_0.bmp,png,json,log}`、`shots/fin-sunset*`、`shots/fin-beach*`、`shots/fin-village*`、`shots/h960-{a,b}.*`。
- 三行裁图（rows = ref / W15 / after），`crops/`：
  - `nv-top-left-3row.png`（夜村左上亮云；x0–0.40, y0–0.34，563×711）
  - `nv-sky-3row.png`（夜空云带；x0.06–0.42, y0–0.30，553×684）
  - `nv-ridge-3row.png`（山脊/树剪影；x0–0.50, y0.12–0.46，640×645）
  - `night-aerial-3row.png`、`night-beach-3row.png`、`night-pier-3row.png`（全帧 0.36×，922×1368）
  - `night-beach-horizon-3row.png`、`night-pier-horizon-3row.png`（y0.35–0.47 条带，1280×228；海天线暗带对比）
- 扫描/分析脚本：`shot.ps1`、`sweep.ps1`、`final.ps1`、`analyze.mjs`（rows/cent/tiles/shift）、`ssimtiles.mjs`、`shiftpred.mjs`、`crops.mjs`、`preview.mjs`、`rowstd.mjs`、`col.mjs`、`rowm*.mjs`。
- 所有扫描行汇总：`shots/results.txt`（每行带 exe 时间/大小/sha 前 12 + 环境变量）。
- 关键诊断：`shots/dbg-f.{bmp_0.bmp,png,log}`（TW_WATER_DEBUG=25，960 night-beach）、`shots/dbg-nohaze.*`、`shots/dbg-base960.*`。

## 9. 建议给 lead / 后续

1. **默认采用 `nightCloudYawDeg=-5 / nightCloudPitchDeg=-1`**（或 QA 若更重 beach SSIM 可 `TW_NCSHIFT=0,0`；或 `-3,-0.5` 小折中）。变量在 `tunables.inc` 可直接改。
2. night-beach/pier 的海天线暗带交 coast7：把 night-beach 的 y≈512–548（960 的 214–232 行）在 `TW_WATER_DEBUG=25` 下是 ocean（F≈0.13）而非 sky；`TW_HAZE=0` 无影响。不是 haze/天空能修的。
3. night-aerial 8.8/0.88 的缺口是 horizon/ocean/forest，不在 night sky。
4. 共享树上其他 agent 的 WIP 会继续改变 night-beach 基线；最终验收请在统一 exe 上重拍/重算。

---

## 10. 追加（15:35–15:42，回应 coast7 的新证据；task-61 已完成后的补测）

**更正 §3 的归因**：y≈512–548 的暗带**是 ocean 片元，但 alphaOut≈0.15**，叠在暗夜空上（屏幕 = 0.15·ocean + 0.85·sky）：
- 960×540 逐行对照（`shots/dbg-f` vs `shots/dbg-base960`，同 `cmprows.mjs`）：行 214–232 在 `TW_WATER_DEBUG=25` 下确实**不同**于 base（base 100→98→81→60→25→17→18；dbgF 90→41→29→29→30→32→36→46）→ 这些像素是 ocean 片元（我早前“逐值相同”是比错列了，coast7 正确）。
- 数值自洽：`base ≈ 0.15×ocean + 0.85×sky`；coast7 的 nightWdebg≈0.15、Fdbg 显示 29–46（≈0.13）都只是**15% 权重**后的结果，不是干净的 ocean 参数。行 234+ 才是 alpha≈1 的 normal ocean（dbgF 150–200）。
- 我加了一个默认关闭的 sky 低仰角 glow（`tunables.inc nightHorizonGlow=0`、`TW_NHGLOW=0..1`；`sky.frag` 末段用 `twSkyDome(elev 0.062)` 的 hcol 以 band `1−smoothstep(0.016,0.033,d.z)` 混合）。`TW_NHGLOW=1` 的 960 夜间 beach **确实改到了行 214–232**（行 220 98→78、222 81→50、224 60→25、228 17→13）→ 进一步证明该带是 alpha<1 叠加：sky 影响以 ~0.85 权重透出。但 `twSkyDome(0.062)` 本身比该处带云的亮天暗（hcol≈9），所以混合后**更暗**（night-beach 会变差）→ **默认保持 0，未采用**；代码/开关保留供后查（最后构建 15:35:35 / 1CA9F6FB74A7，默认 0 时 night 行为与 §0 的 15:20:08 构建一致）。
- **给 ocean 侧的定位**：`alphaOut = smoothstep(0.0, aThresh, thickness) * mix(0.96,0.99,sheetW)`，`aThresh = mix(0.45,0.035,sheetW)`；alpha≈0.15 ⇒ `thickness≈0.1 m`（或 sheetW 大）。即远带 `thickness`（`vWorld.z − seaFloor`，heightmap 在远带的采样/inside 判定？）很小 → 水片几乎透明地盖在暗天空上。先查远带 `thickness`/`seaFloor`（或加 `thickness = max(thickness, 1.0)` 的远带门控）让 alpha→1，再看该处 ocean 自身色（F 低，可能仍需夜反射）；或把该带 sky glow 提到带云亮天亮度（需要 ~+90 display 量级，不能只采样 dome）。
- 当前最新共享 exe（coast7 报 862DE7CE / 33.60/0.6568，随后 15:35:35 我构建的 1CA9F6FB74A7）night-beach 已回到 ~33.6/0.657；本行默认 tilt 仍为 −5°,−1°。
- 追加证据：`tmp/m2/night7/shots/glow1-960.*`、`cmprows.mjs`。

### 10.1 coast7 的 3 版 night-only 尝试（均 no-op，已回退）——15:38 记录
同 exe `1CA9F6FB` 的 2560 night-beach / night-pier 基线 33.61/0.6567、36.47/0.5072：
1) belt=nightW·F门·V.z门 → color 混 `twSkyDome(Rflat)` + alphaOut→1（F门 .16–.45 / .35–.75 两档）：33.58/0.6570、pier 36.45/0.5074；
2) 改 depth 1.5–3 / V.z<.22：33.58/0.6569；
3) 只抬 alpha（depth 1.5–3 · V.z .10–.22 · alphaOut<.25–.7）：33.61/0.6566 = 基线。
→ 说明“该带 alpha≈0.15”的推断虽能解释混合值，但按 depth/V.z/F 门去选带没打中（该带真实 depth/V.z/thickness/alphaOut 未知；Fdbg 29–46 在 alpha .15 下也可能只是 F≈0.8–1 乘 .15 + 暗底）。**未定案**：要先把 `alphaOut`（或 depth/V.z/thickness/F）在 1280×634 的 264–272 行直接读出干净值，再决定在哪个分支补天光/抬 alpha。coast7 已回退 ocean.frag 到 DCB76A1A（night 代码全无，day beach 17.68/0.8046），其记录在 `tmp/m2/coast7.md §3b`。
- night7 侧不再动 ocean；task-61 保持 completed。若 lead 继续追 night-beach/pier 海天线，建议派 coast7 一条“night alpha 调试/修复”小任务（先加 debug 读干净参数）。
