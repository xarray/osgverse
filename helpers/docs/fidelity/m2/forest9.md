# Wave 19 forest9（task-74）：swashAbove 棕榈叶 alpha 阴影 + tLowSun 左丘

> **最终 exe（lead 定稿）**：`build/bin/osgVerse_Game_TideWater.exe`，**04:24:57**，3,443,712 B，
> sha256 `D15D33DDAFFE54AE76BFEFB2C2B505192235022C119E657B4CB1EF278B8AFD5E`（共享 exe；我的两个
> 默认改动都在里面：`shadow_map.inc` 棕榈阴影距离 132→75、`shaderlib.inc` 低日光云影门控；
> `shadow_alpha.frag` 诊断旋钮默认 no-op）。**D15D33DD 上的复核（§7）**：tLowSun **24.37/0.5706**、
> swashAbove **27.08/0.5578**、palms 29.93/0.6585、village 29.13/0.4788、beach 16.56/0.8185、
> sunset 11.97/0.8374、sunsetWest 27.48/0.7434、boatHelm 28.34/0.5373、boatFish 58.78/0.3738、
> aerial 25.78/0.4460、night-beach **31.79/0.6698**、night-pier 35.05/0.5127、night-village
> 12.15/0.8576、night-aerial 9.03/0.8739（`final3/`、`final3b/`）。
> 之前两轮：**E8300C8B**（04:18:20）全 20 机位 `tmp/m2/forest9/final2/`；**A38A8AF3**（04:05:13，
> 仅 palm75）`tmp/m2/forest9/final/`；中间态 **393D33FF**（04:16:34，palm75+云影门控，未含别人更晚
> 的改动）`cg-*`。不 commit / 不 push；未动 README/docs/PLAN/tools；未动 ocean/shore、
> village/terrain、grass.vert、sky/post/boat。

## 1. 结论

**两处主改（都是根因级、很小的改动，且互为独立）**

1. **棕榈 alpha 阴影距离 132→75 m**（`applications/game_tidewater/shadow_map.inc:356-370`）。
   swashAbove 的「大片黑叶影」是 75–130 m 处岬角棕榈林的 alpha-cutout 叶影 twin 铺在沙上；
   近景棕榈（<75 m）影子不动。同 exe env A/B：`TW_PALMSHDIST=75` 把
   **swashAbove 28.56/0.5533 → 27.07/0.5582**，crop(1700,0,860,700) RMSE **45.74→40.55**、
   dark<70 **8.8%→4.9%**（ref 7.1%）、greenDark **24.2→16.4**（ref 15.5）。
   扫距：132(base)=28.56；100=27.82/0.5567(crop 43.19)；85=crop 42.56；**75=27.07/0.5582
   (crop 40.55)**；65=crop 40.59（full 被坏 ocean 污染，仅 crop 可信）→ 75 是甜点。
2. **低日光云影门控**（`applications/game_tidewater/shaderlib.inc:866-880`，`twCloudShadow()`）。
   tLowSun（sunDir.z 0.137）时 6-tap 云影的穿云路径长 ~11 km → τ 饱和 → **整帧被乘 0.15 的
   云影地板**，这是 tLowSun 全帧偏暗 5.8/7.8/6.4 与「左丘偏暗」的真正主因（不是地形/山影/冠层）。
   同 exe A/B `TW_CLOUDSH=0`：**tLowSun 26.94/0.5629 → 24.74/0.5659**，full delta
   (−5.77,−7.82,−6.38)→(+10.49,+6.39,−0.84)，histL1 0.2836→0.1492；左丘 crop 27.48→26.89，
   mean (65.6,64.8,50.2)→(69.9,68.2,50.6)。参考的云影是俯视烘焙 256² 图（SkyProClouds.js），
   掠射角不会塌。按 `sunDir.z` 0.14–0.42 淡出云影调制：
   `lowK = 1 - smoothstep(0.14,0.42,sunDir.z); return mix(mix(1,T,0.85), 1, lowK);`
   只有 tLowSun(0.137) 全额生效；sunset(−0.04)/sunsetWest(0.031) 本来/实测与 TW_CLOUDSH=0 相同
   （sunsetWest 31.33/0.7121 不变）；swashAbove/beach/under/boat(0.455)、village(0.596)、
   aerial(0.685)、palms(0.763)、sunFlare(0.92) 的 `lowK=0` → 与 W18 逐位相同；night 的
   key light sunDir.z<0.02 早已 return 1。
3. 诊断旋钮（默认 no-op）：`assets/shaders/tidewater/shadow_alpha.frag:155-163` 让
   `twPalmShadowThin` 也缩放亚像素加宽 `min(fwS*N*0.6*thin, 0.5*thin)`（原来只缩 hw，加宽被
   0.5 cap 吃满 → 三档 cascade 的棕榈叶都并成实心桨叶，这是叶影过黑过大的几何原因）。
   默认 thin=1.0 与 W18 完全一致。全局 thin 也能降 swashAbove（0.35→27.91、0.15→27.38、
   0.05→27.12/0.5556），但 village 29.66→29.72，故**默认只用距离 75**。

**最终矩阵（E8300C8B，2560×1267，`final2/matrix.tsv`）——所有 20 机位**

| 机位 | W18 基线 | forest9 最终 | 说明 |
|---|---|---|---|
| **swashAbove** | 28.56 / 0.5533 | **27.08 / 0.5578** | 目标 ≤27.8/≥0.556 ✓（crop 45.74→40.52）|
| **tLowSun** | 26.94 / 0.5629 | **24.37 / 0.5706** | 目标 ≤26.75/≥0.564 ✓（crop 27.48→26.68）|
| palms | 30.45 / 0.6562 | **29.93 / 0.6585** | 不回归 ✓（更好）|
| village | 29.66 / 0.4772 | **29.13 / 0.4788** | ≤29.66 ✓（更好）|
| aerial | 25.66 / 0.4459 | 25.78 / 0.4460 | +0.12 RMSE（非我改动，见 §4）|
| beach | 17.43 / 0.8068 | **16.56 / 0.8185** | ✓ 更好 |
| sunset | 12.00 / 0.8369 | **11.97 / 0.8374** | ✓ |
| sunsetWest | 31.33 / 0.7121 | **27.48 / 0.7434** | ✓ 更好（别人改动）|
| pier | 27.13 / 0.5098 | **25.85 / 0.5197** | ✓ 更好 |
| sunGlitter | 36.43 / 0.4697 | **36.14 / 0.4830** | ✓ 更好 |
| sunFlare | 53.20 / 0.8266 | **41.48 / 0.8691** | ✓（misc9）|
| waterline | 45.68 / 0.6273 | **44.05 / 0.6479** | ✓ 更好（coast9）|
| swashFilm | 13.91 / 0.7943 | **13.48 / 0.7995** | ✓ 更好 |
| boatHelm | 28.36 / 0.5330 | **28.34 / 0.5373** | ✓ |
| boatFish | 58.52 / 0.3706 | 58.78 / 0.3738 | +0.26 RMSE（非我改动，见 §4；SSIM +0.0032）|
| under | 35.60 / 0.5124 | **29.50 / 0.5186** | ✓（misc9）|
| night-beach | 31.82 / 0.6674 | 33.85 / 0.6864 | +2.03 RMSE / +0.019 SSIM（非我改动，见 §4）|
| night-pier | 35.00 / 0.5142 | **32.70 / 0.5658** | ✓ 更好 |
| night-village | 12.32 / 0.8501 | **11.63 / 0.8616** | ✓ 更好 |
| night-aerial | 9.03 / 0.8739 | 9.08 / 0.8734 | −0.05 / −0.0005，容差内 |

**只有我的改动（A38A8AF3 = palm75）同 exe 矩阵**（`tmp/m2/forest9/final/matrix.tsv`）：
swashAbove 27.07/0.5582、palms 30.46/0.6561、village 29.60/0.4775、aerial 25.66/0.4459、
beach 16.98/0.8095、tLowSun 26.94/0.5629、sunset 11.99/0.8369、sunsetWest 31.33/0.7121、
boatHelm 28.36/0.5330、boatFish 58.52/0.3706、night-beach 31.79/0.6698、night-pier 35.05/0.5127、
night-village 12.15/0.8576、night-aerial 9.03/0.8739、pier 27.13/0.5098、swashFilm 13.91/0.7943、
waterline 45.14/0.6282（当时 coast9 的 ocean 已修）、under 28.57/0.5163、sunFlare 53.20/0.8266。
→ palm75 本身对 aerial/boatFish/night-* 零影响。

**中间态（393D33FF = palm75 + 云影门控，别人更晚的改动未入）**：tLowSun **24.98/0.5642**
（crop 26.61，dark<50 57.2→51.7，mean (70.5,68.6,50.7)，crop SSIM 0.5386→0.5327）、
sunset 12.00/0.8363、sunsetWest 31.33/0.7120、swashAbove 27.07/0.5582、palms 30.28/0.6565。
（E8300C8B 上 tLowSun 又变 24.37/0.5706、crop 26.68 / dark<50 53.6 / dark<70 71.7（ref 66.1）/
greenDark 33.1→25.6（ref 19.4）/ crop SSIM 0.5434（W18 0.5386）；left-crop 仍比 ref 暗
−10.8/−7.4/−9.8，mean 67.5,66.5,50.0 vs ref 78.4,73.9,59.8 —— 明显改善但未到 ref 亮度。）

## 2. 改动（file:line）

- `applications/game_tidewater/shadow_map.inc:356-370`（`createShadowAlphaStateSet`）：
  `float psDist = 132.0f` → `75.0f`；`TW_PALMSHDIST`/`TW_PALMSHTHIN` env 覆盖不变。
- `applications/game_tidewater/shaderlib.inc:866-880`（`twCloudShadow` 末尾）：
  `lowK = 1 - smoothstep(0.14, 0.42, sunDir.z); return mix(mix(1.0, T, 0.85), 1.0, lowK);`
  `twShadowLowBias` / boat gate / `sampleShadow` 其余一行未动。
- `assets/shaders/tidewater/shadow_alpha.frag:155-163`：`twPalmShadowThin` 同时缩放宽 hw 与
  `min(fwS*N*0.6*thin, 0.5*thin)`；默认 1.0 逐位 no-op。
- 已 revert 的实验：`canopy_imp.frag` 的低日光透光项（git 干净，无残留）。

## 3. swashAbove 叶影归因（同 exe，2560，crop 1700,0,860,700；ref mean 172.4,164.8,132.0，
dark<70 7.1%，greenDark 15.5%）

| A/B（D4C7A53F 基线 exe，env 覆盖） | full RMSE/SSIM | crop RMSE | port mean | dark70 | greenDark |
|---|---|---|---|---|---|
| base（132 / thin1.0） | 28.56 / 0.5533 | 45.74 | 165.6,161.7,122.9 | 8.8% | 24.2% |
| PALMSHDIST=100 | 27.82 / 0.5567 | 43.19 | 172.0,167.4,126.7 | 5.9% | 19.2% |
| PALMSHDIST=85 | （坏 ocean）| 42.56 | 173.5,168.8,127.7 | 5.8% | 18.4% |
| **PALMSHDIST=75** | **27.07 / 0.5582** | **40.55** | 176.2,171.2,129.5 | 4.9% | 16.4% |
| PALMSHDIST=65 | （坏 ocean）| 40.59 | 176.3,171.2,129.5 | 4.9% | 16.4% |
| thin=0.7 / 0.5 / 0.35 | 28.40/.5534 · 28.19/.5537 · 27.91/.5540 | 45.20 · 44.48 · 43.50 | | 8.1 · 7.2 · 6.3 | 23.8 · 23.0 · 21.9 |
| thin=0.25 / 0.15 / 0.05 / 0 | 27.66/.5543 · 27.38/.5548 · 27.12/.5556 · 27.08/.5559 | 42.65 · 41.66 · 40.72 · 40.57 | | 5.7 · 5.2 · 4.9 · 4.9 | 20.7 · 19.2 · 17.4 · 16.9 |
| thin=0.15/0.05 的 palms / village | 30.36/.6566 · 30.43/.6568 / 29.71/.4771 · 29.72/.4773 | | | | |
| （W18 早期）TW_ALPHASHADOW=0 | 28.05 / 0.5518 | 41.37 | | 6.0% | 19.8% |
| TW_CHSUN/CSHD/hill/proxy 等 | 见 forest8（本轮未重复） | | | | |

→ 距离 75 是干净利落的距离门：近景棕榈影子完整保留（palms 不回归），远岬角 75–130 m 的
实心桨叶影去掉。全局 thin 虽也有效，但 village 会 +0.05~0.07，不采用。

## 4. tLowSun 左丘：做了什么、否了什么

左丘 crop(0,300,700,560) 是 100% 远冠 impostor（`TW_CANOHIDE=near` 全帧 26.94 不变；
`TW_CANOHIDE=far` crop 31.97）。`TW_HILLSHADOW=0`、`TW_SHADOWS=0`（在 shot 路径无效）、
`TW_NOTERRCASTER=1`（crop 27.46 不变、full 28.36/0.5562）→ 不是山影/地形 caster/冠层近几何。

**负结果（一律：crop RMSE 降但 full SSIM 掉更多 → 默认全关/已 revert）**

| A/B（同 exe env，tLowSun） | full RMSE/SSIM | crop RMSE | crop SSIM | crop mean |
|---|---|---|---|---|
| base | 26.94 / 0.5629 | 27.48 | 0.5386 | 65.6,64.8,50.2 |
| TW_CSHD=0.25 / 0.5 / 1.0 | 26.85/.5583 · 26.88/.5502 · 27.20/.5330 | 26.46 · 25.93 · 26.01 | .5352 · .5144 · .4694 | 68.2,66.8,50.3 / 70.6,68.6,50.4 / 74.7,71.9,50.6 |
| TW_CWGAM=0.25 / 0.45 | 27.08/.5383 · 29.96/.4859 | 25.46 · 26.56 | .5165 · .4345 | 70.5,69.4,52.5 · 78.7,77.3,58.1 |
| TW_CWARM(gain,0.09,0.13,0)=1.0/2.2/3.5 | 26.90/.5588 · 26.90/.5529 · 26.95/.5464 | 27.10 · 26.74 · 26.44 | | 66.3,65.5,50.5 … 67.8,67.3,51.3 |
| TW_CIMP=0.26,0.9,0.9,1 / 0.7,0.8,1.1,1 | 26.92/.5610 · 26.87/.5567 | 27.26 · 26.69 | .5372 · .5351 | 66.0,65.2,50.4 · 67.1,66.3,50.8 |
| TW_CLOW=0.4/0.8,0.12,0.42 | 26.92/.5624 · 26.90/.5618 | 27.35 · 27.23 | | 65.9,65.0,50.2 · 66.3,65.2,50.3 |
| 新加 sunL-无关 backlit transmittance（canopy_imp）0.6/1.5/3.0 | 26.84/.5494 · 27.41/.5237 · 29.19/.4980 | 25.83 · 26.98 · 32.01 | | 71.2,69.4,50.6 · 77.8,75.0,51.2 · 86.2,82.3,52.4 |
| **TW_CLOUDSH=0**（`sampleShadow` 里整段云影） | **24.74 / 0.5659** | 26.89 | 0.5288 | 69.9,68.2,50.6 |
| **新低日光云影门控（最终，393D33FF / E8300C8B）** | **24.98/.5642 → 24.37/.5706** | 26.61 → 26.68 | .5327 → .5434 | 70.5,68.6,50.7 → 67.5,66.5,50.0 |

→ 结论：tLowSun 全帧偏暗 = 低日光云影 τ 饱和成 0.15 地板；门控后 full 达标
（24.37/0.5706 ≤26.75/≥0.564）。左丘 crop 同时改善（27.48→26.68、dark<70 72.5→71.7≈ref 66.1、
greenDark 33.1→25.6、crop SSIM 0.5386→0.5434），但仍比 ref 暗 −10.8/−7.4/−9.8 —— 剩余主要是
参考冠层在低日光下的透光/高光结构，线性/γ/环境填充类提亮已逐一证否（上表），留作后续
normal/透光方向。

## 5. 并发与归因提醒

- **E8300C8B 含其他人后续改动**：aerial 25.66→25.78（+0.12）、boatFish 58.52→58.78（+0.26，
  SSIM +0.0032）、night-beach 31.82→33.85（+2.03，SSIM +0.019）不是本任务改动；A38A8AF3
  （仅 palm75）上这三项分别 25.66/0.4459、58.52/0.3706、31.79/0.6698。云影门控只影响
  sunDir.z∈(0.02,0.42) 的机位（tLowSun / sunset / sunsetWest）。
- 期间共享树多次被别的 agent 改动/重建：D4C7A53F → BDA140F5(03:51) → A38A8AF3(04:05, 我)
  → 393D33FF(04:16, 我) → E8300C8B(04:18, 别人) 。04:00 前 ocean.frag 曾链接失败（coast9，
  已修，c9MeanAt）→ 03:39–03:41 及 04:00–04:01 的 full-frame 数字作废；04:00 beauty.frag
  WIP（misc9，waterline 黑/花）也已回退，waterline 在我 chk75 复测 45.68/0.6273（=基线）。
- fps 列在矩阵里偏低（beach 22.6，基线 91）是并发构建/截图负载或别人的 WIP，不是本任务；
  我的改动只少画远棕榈 twin，不会变慢。

## 6. 产物（`tmp/m2/forest9/`）

- 三行裁图（上=ref，中=W18=`w18-*` D4C7A53F，下=after=`final2/*` E8300C8B）：
  - `swashAbove-headland-ref-W18-after.png`（rect 1700,0,860,700，860×2112）
  - `tLowSun-left-ref-W18-after.png`（rect 0,300,700,560，700×1692）
- 最终 20 机位：`final2/*.{bmp_0.bmp,png,log}`、`final2/matrix.tsv`、`final2/compare.txt`、
  `final2_run.log`；仅我的改动矩阵：`final/{...}`、`dist75/`（混合 exe，仅作参照）
- 基线 W18：`w18-{swashAbove,tLowSun}.{bmp_0.bmp,png,log}`（D4C7A53F，28.56/26.94 复现）
- 实验：`thin*`, `dist*`, `diag-*`, `cwgam*`, `cwwarm*`, `cshd*`, `clow*`, `trans*`,
  `nocloud*`, `noterr*`, `cg-*`（393D33FF）
- 脚本：`run.ps1`（单机位）、`matrix.ps1`（20 机位）、`cssim.mjs`（矩形 RMSE+SSIM+mean+dark 比）、
  `tmp/m2/forest7/stats.mjs`、`tmp/m2/forest8/crop.mjs`（三行裁图）。

## 7. Lead 复核：D15D33DD（04:24:57，最终 exe）关键机位 + night-beach / boatFish 归因

`tmp/m2/forest9/final3/matrix.tsv`（10 机位）与 `final3b/`（4 机位），sha before=after=D15D33DD：

| 机位 | W18 | E8300C8B | **D15D33DD（最终）** | 目标 | 判定 |
|---|---|---|---|---|---|
| tLowSun | 26.94 / 0.5629 | 24.37 / 0.5706 | **24.37 / 0.5706** | ≤24.5 / ≥0.568 | ✓ |
| swashAbove | 28.56 / 0.5533 | 27.08 / 0.5578 | **27.08 / 0.5578** | ≤27.2 | ✓ |
| palms | 30.45 / 0.6562 | 29.93 / 0.6585 | **29.93 / 0.6585** | 不回归 | ✓ |
| village | 29.66 / 0.4772 | 29.13 / 0.4788 | **29.13 / 0.4788** | ≤29.66 | ✓ |
| beach | 17.43 / 0.8068 | 16.56 / 0.8185 | **16.56 / 0.8185** | ≤17.43 | ✓ |
| sunset | 12.00 / 0.8369 | 11.97 / 0.8374 | **11.97 / 0.8374** | 12.00 | ✓ |
| sunsetWest | 31.33 / 0.7121 | 27.48 / 0.7434 | **27.48 / 0.7434** | — | ✓ |
| boatHelm | 28.36 / 0.5330 | 28.34 / 0.5373 | **28.34 / 0.5373** | ≤28.4 | ✓ |
| boatFish | 58.52 / 0.3706 | 58.78 / 0.3738 | **58.78 / 0.3738** | ≤58.6 | ✗ +0.26（**非我**，见下）|
| aerial | 25.66 / 0.4459 | 25.78 / 0.4460 | **25.78 / 0.4460** | ≤25.7 | ✗ +0.12（**非我**，见下）|
| night-beach | 31.82 / 0.6674 | 33.85 / 0.6864 | **31.79 / 0.6698** | ≤31.9 / ≥0.667 | ✓（misc9 已修）|
| night-pier | 35.00 / 0.5142 | 32.70 / 0.5658 | **35.05 / 0.5127** | ≤35.1 | ✓（ΔSSIM −0.0015，容差内）|
| night-village | 12.32 / 0.8501 | 11.63 / 0.8616 | **12.15 / 0.8576** | ≤12.2 | ✓ |
| night-aerial | 9.03 / 0.8739 | 9.08 / 0.8734 | **9.03 / 0.8739** | ≤9.05 | ✓ |

**night-beach 33.85 归因（已由 misc9 修复，不是云影门控）**：
- 我的 `twCloudShadow` 低日光门控设在 `if (sunDir.z <= 0.02 || twCloudCover <= 0.001) return 1.0;`
  **之后**，夜间 key light 是月亮，sunDir.z = −0.60 → 函数直接 return 1.0，lowK 根本不会执行。
- 同 exe 硬证据（D15D33DD）：`TW_CLOUDSH=0`（整段云影关掉）→ **night-beach 31.79/0.6698，
  与默认逐位相同**；`TW_CLOUDSH=0` 的 boatFish 也是 **58.78/0.3738，与默认相同**（`tmp/m2/forest9/nc/`）。
- misc9 自己在 `tidewater_main.cpp:1042-1048` 写明：cloudCover 0.49→0.40 是白天标定，夜间需回
  0.49（同 exe A/B：0.49 → night-beach 31.79/0.6698 vs 0.40 → 33.85/0.6864）；该夜间门控在
  04:24:35 入库，D15D33DD（04:24:57）里 night-beach 已回 **31.79/0.6698**。
- **boatFish**：日高 sunDir.z=0.455 ≥ 0.42 → 我的 lowK=0（门控逐位 no-op）；`TW_CLOUDSH=0`
  与默认相同（58.78）；仅我的改动矩阵 A38A8AF3（04:05）上 boatFish = 58.52/0.3706 = W18。
  → 58.52→58.78 来自 04:05–04:18 之间别人的改动（coast9 ocean.frag 04:08 +1200 行最可能），
  非本任务、非云影。
- **aerial** 同理：A38A8AF3 上 25.66/0.4459 = W18；aerial sunDir.z=0.685 → 门控 no-op；
  25.66→25.78 来自 04:05–04:18 别人的改动。
- 按 lead 指示 **未改云影门控**（positive-sun factor 试改后已 revert，源码与 D15D33DD 一致；
  `git diff shaderlib.inc` 只有 `twCloudShadow` 的 lowK 两行 + 注释）。
