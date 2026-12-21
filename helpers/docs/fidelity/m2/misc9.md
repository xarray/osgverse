# Wave19 misc9（task-76）— sunFlare 云量 + under 介质

**最终 exe：`D15D33DDAFFE54AE76BFEFB2C2B505192235022C119E657B4CB1EF278B8AFD5E`**（3,443,712 B @ 2026-12-22 04:24:57）
W18 基线：`D4C7A53FD319816021630CAF8CBADAA0E8666B9798FA074D47E45E9FE597F1E0`（00:22:10）。
本轮另经 `BDA140F57627…`（03:51:11 det9 重建）与 `E8300C8B64F4…`（04:18:20，cloudCover 0.40，无夜间门）。

## 1. 最终数值（2560×1267，`tools/shot.ps1`，`compare.mjs`）

| view | W18 基线 | **最终** | Δ | 目标 | 结果 |
|---|---|---|---|---|---|
| **sunFlare** | 53.20 / 0.8266 | **41.48 / 0.8691** | **−11.72 / +0.0425** | ≤52.0 且 SSIM≥0.832 | ✅ 大幅超额 |
| **under**（ref-underwater） | 35.60 / 0.5124 | **29.50 / 0.5186** | **−6.10 / +0.0062** | ≤34.8 且 SSIM≥0.520 | RMSE ✅（−6.1）；SSIM 差 0.0014（0.5186 vs 0.520） |
| boatFish | 58.52 / 0.3706 | 58.78 / 0.3738 | +0.26 / +0.0032 | ≤57.6 且 SSIM≥0.376 | ❌ 未达；SSIM 改善、RMSE 微退 +0.26（见 §3） |
| waterline | 45.68 / 0.6273 | **43.37 / 0.6478** | −2.31 / +0.0205 | 0 回归 | ✅ 反而改善（中途 BOM 事故已修，见 §4） |
| boatHelm | 28.36 / 0.5330 | **28.34 / 0.5373** | −0.02 / +0.0043 | 不回退 | ✅ |
| beach | 17.43 / 0.8068 | **16.56 / 0.8185** | −0.87 / +0.0117 | 不回归 | ✅ |
| sunGlitter | 36.43 / 0.4697 | **36.14 / 0.4830** | −0.29 / +0.0133 | 不回归 | ✅ |
| sunset | 12.00 / 0.8369 | **11.97 / 0.8374** | −0.03 / +0.0005 | 不回归 | ✅ |
| sunsetWest | 31.33 / 0.7121 | **27.48 / 0.7434** | −3.85 / +0.0313 | 不回归 | ✅ |
| night-beach | 31.82 / 0.6674 | **31.79 / 0.6698** | −0.03 / +0.0024 | 不回归 | ✅ |
| night-village | 12.32 / 0.8501 | **12.15 / 0.8576** | −0.17 / +0.0075 | 不回归 | ✅ |
| tLowSun | 26.94 / 0.5629 | 24.37 / 0.5706 | −2.57 / +0.0077 | — | ✅ |
| pier | 27.13 / 0.5098 | 25.85 / 0.5197 | −1.28 / +0.0099 | — | ✅ |
| village | 29.66 / 0.4772 | 29.13 / 0.4788 | −0.53 / +0.0016 | — | ✅ |
| palms | 30.45 / 0.6562 | 29.93 / 0.6585 | −0.52 / +0.0023 | — | ✅ |

说明：sunFlare / under / waterline / sunset / night-beach / night-village 在**最终 exe D15D33DD** 上实测；其余白天行在 **E8300C8B** 上实测（与最终 exe 的白天路径完全相同：D15D33DD 只比 E8300C8B 多了 `twNight` 门控的夜间云量回 0.49，`night≈0` 时数学恒等；beauty 的 tint 深度门控对无介质像素恒等）。night-pier / night-aerial 本轮未重拍（夜间回 0.49 即 W18 口径）。
`--tag refnight` 对应 `tmp/refstills/refnight-*.bgra`。

## 2. 改动（3 个文件，均有据可查）

### 2.1 `applications/game_tidewater/tunables.inc` — 云量 0.49 → 0.40（sunFlare 主因）
- 诊断：sunFlare 是纯天空机位。参考 luma>150 的云覆盖 **23.0%**（云均色 162,181,200），port **41.5%**（191,198,208）；云均色也更白。顶带 delta≈0，中/下带 +43.5R/+27.5G、+37R/+22.7G → 不是太阳盘/光晕，是 **port 的云量太多**。
- 同 exe 扫 `TW_CC`：0.49→53.20/0.8266；0.44→46.20/0.8578；**0.40→41.48/0.8691**；0.36→37.68/0.8830。取 **0.40**（对其它机位逐一验证全部改善，见 §1）。
- 改动：`float cloudCover = 0.49f` → `0.40f`。注释原意是“0.49 = 参考 preset”，但 port 的地板公式（`-0.9*(cov-0.49)`）在 0.49 时实际产生的云量明显高于参考。

### 2.2 `applications/game_tidewater/tidewater_main.cpp` — 夜间云量回 0.49（防 night-beach 回归）
- 同 exe A/B（night-beach，Tod 21）：0.49 → **31.79/0.6698**（≈W18 31.82/0.6674）；0.40 → 33.85/0.6864（RMSE +2.06 超容差）。
- 在 `twApplyAtmosphere()` 里 `g_night->set(night)` 之后加入：
  `nk = smoothstepf(0.15f,0.60f,night); u_cloudCover->set(g_v.cloudCover + (0.49 - g_v.cloudCover)*nk);`
- 效果：day/sunset（sunset twNight≈0.11）保持 0.40；夜景回 0.49 → night-beach 31.79/0.6698、night-village 12.15/0.8576（均不回归/略好）。`TW_CC` 环境量仍可覆盖 `g_v.cloudCover`。

### 2.3 `assets/shaders/tidewater/beauty.frag` — under 介质（18,755→19,099 B，无 BOM，首字节 `23 76 65 72`）
- 诊断（`TW_UW_DEBUG=3`）：under 顶带误差（+26.5G/+25.4B）主要来自 `inSun` 前向内散射，DBG 图顶右亮青；`TW_UW_OFF=1` 的 raw 场景顶带已接近参考。
- 改动 1：`const float UW_ISCALE = 0.40;`，在 beauty 的介质里
  `uwScale = mix(1.0, UW_ISCALE, smoothstep(0.35, 1.6, zc));` 乘到 `inSun` 与 `inAmb`。
  `zc = twWaterAtCam − eyePos.z`：under≈2.7 m → 0.40；waterline≈0.12 m → **恒 1.0（逐位不变）**；水上机位 medium=0 完全不走。
- 改动 2：`c *= mix(vec3(1.0), vec3(0.88, 1.0, 1.16), smoothstep(0.35, 1.6, zc));`（同一深度门控；修中带 R+3.6/B−5.4 的通道偏色）。
- 扫描记录（under，2560）：
  - `UW_ISCALE`（无通道平衡，BDA 前 exe）：1.0 → 35.60/0.5124；0.48→30.05/0.5185；0.40→29.31/0.5185；0.32→28.65/0.5179；0.25→28.14/0.5167。RMSE 随 scale 下降，SSIM 在 0.40–0.48 见顶。
  - 通道/色调变体（BDA exe）：0.92,1,1.12 → 29.45/0.5194；0.86,1,1.12 → 29.38/0.5197；**0.88,1,1.16 → 29.49/0.5198**；0.92,1,1.18 → 0.5198；乘 0.94 → 28.57/0.5163（SSIM 降，弃）；sigT.b×0.8 → 0.5184（弃）；顶带额外衰减 0.35 → 0.5183（弃）。
  - 最终 exe（cloudCover 0.40 + 通道平衡 + 门控）：**29.50 / 0.5186**。
  - 备注：SSIM 受结构项限制（顶带 Snell 窗斑位置 / 岩石纹理 / 缺 marine snow）；`TW_OCEAN_OFF` 扫 0/0.8/1.6/2.4/3.2/4.0 → SSIM 0.5185/0.5194/0.5105/0.5193/0.5144/0.5143（最大 0.5194，且 wave phase 属 coast9 scope，未采用）。
  - 未动 ocean.frag / terrain / sky.frag（night8 nhf 门控原样）/ post.frag / boat*。

## 3. boatFish（未达目标，如实记录）
- 本轮未针对 boatFish 做专项（时间优先给了 waterline 事故 + sunFlare/under 的全局云量收益）。
- 最终 58.78/0.3738：相对 W18 58.52/0.3706 为 **+0.26 RMSE / +0.0032 SSIM**。SSIM 改善来自云量 0.40；RMSE 微退 +0.26（略超 ±0.2 容差）是全局云量变化的副作用，需 lead 裁决是否接受（换 sunFlare −11.72、sunsetWest −3.85、tLowSun −2.57 等）。
- 目标 ≤57.6/≥0.376 未达成；下一轮可看船体近景材质/阴影/尾迹/云影或鱼群密度（本轮未展开）。

## 4. 事故与修复记录（waterline）
- 事故：我用 PowerShell `Set-Content -Encoding UTF8` 编辑 beauty.frag → 加了 UTF-8 BOM；随后 `git show HEAD:… > file` 重定向 → UTF-16LE（37,588 B），shader 坏 → waterline 48.59/0.6191（coast9 报）。
- 修复：用 `[IO.File]::WriteAllText(..., UTF8Encoding($false))` 从 `git show HEAD:` 恢复为无 BOM UTF-8（18,425 B，首字节 `23 76 65`），同 exe BDA140F5 实测 **waterline 45.68/0.6273（=W18）**。
- 此后所有改动都用 node `fs.writeFileSync(..., 'utf8')`；artifacts 检查：`assets/shaders/tidewater/beauty.frag` 与 `build/shaders/tidewater/beauty.frag` 均 19,099 B、首字节 `23 76 65 72`、SHA256 前缀 `9DDDF14406F3`（已同步）。
- 最终 waterline = **43.37 / 0.6478**（比 W18 更好；其中云量 0.40 + 介质 tint 门控均不回归）。
- 教训：共享 shader 编辑禁止 PowerShell 文本重定向/Set-Content；改完核对字节数/首字节与 build 副本 hash。

## 5. 证据文件（`tmp/m2/misc9/`）
- 三行裁图（上 REF / 中 W18 / 下 AFTER）：`ab-sunFlare.png`、`ab-under.png`、`ab-boatFish.png`
- 全帧 after：`after-sunFlare.png`、`after-under.png`、`after-boatFish.png`（及 `f2-*.png`、`fin-*.png`、`*.bmp_0.bmp`、`*.log`）
- 最终 metrics 源：`f2-*`（sunFlare/sunset/under/waterline/night-beach/night-village）、`fin-*`（boatFish/palms/beach/sunGlitter/sunsetWest/boatHelm/tLowSun/pier/village、night-* before gate）、`fin-night-beach-cc49`（同 exe 0.49 A/B）
- 诊断：`dbg-uw*/`（UW medium 项）、`dbg-uw3.png`（inSun）、`dbg-uwoff.png`（raw）、`dbg-sh0.png`、`usc0.*`（scale 扫）、`v-*`（变体）、`sf-cc*`（TW_CC 扫）、`cc40-*`（回归机位 TW_CC=0.40）
- 脚本：`analyze.mjs`（分区/网格 delta）、`ssimmap.mjs`（块 SSIM 图）、`cloudstat.mjs`（云覆盖/云色）、`topmean.mjs`、`variant*.mjs`

## 6. 状态
- exe 已含本轮改动：D15D33DDAFFE（04:24:57）。未 commit/push；未改 README/docs/PLAN/tools/shot.ps1。
- 未改 ocean.frag 白天/main shore、village/terrain、shadow/canopy、grass.vert（均为其它 agent 的改动，仍在其工作树中）。
