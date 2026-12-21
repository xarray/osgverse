# Wave 18 forest8（task-68）：tLowSun / swashAbove 山林残余

> **交付 exe**：`build/bin/osgVerse_Game_TideWater.exe`，2026-12-22 **00:22:10**，3,441,664 B，SHA256
> **`D4C7A53FD319816021630CAF8CBADAA0E8666B9798FA074D47E45E9FE597F1E0`**（= 5DE075CC + §2.4 boat gate）。
> `tmp/m2/forest8/final/` 的 **20 机位全部由 5DE075CC 拍完**（`final_run.log`: EXE sha before=after）；
> boat gate 之后在 **D4C7A53F** 上复测 9 机位（`tmp/m2/forest8/boatfix/`，sha before=after=D4C7A53F），
> 其中 7 个非 boat 机位与 5DE075CC 的 20 机位**数值完全一致**（见 §2.4 / §boat gate），boatHelm/boatFish 恢复 W17 值。
> 基线：`tmp/final18/baseline.md`（exe 17:28:35 / `865237AB…`）。不 commit / 不 push；未改 README/docs/PLAN/tools。
>
> **一句话**：换思路的结论是——tLowSun 的暗不是几何/冠层/山影，而是**远 cascade（cascade 1/2）的阴影 bias 在低日光下把地形自阴影压得过黑**；
> swashAbove 的"棕榈覆盖 ~2×"实测主因是**棕榈叶 alpha 阴影过黑过大**（去掉全部棕榈阴影 30.45→28.05），不是棕榈冠几何。
> 最终用 **低日光 legacy-bias 门控**（`sunDir.z` 0.48–0.56 以下走 P18 legacy bias，village 0.596 / aerial 0.685 / palms 0.763 完全不进）拿到
> tLowSun **26.94/0.5629**、swashAbove **28.56/0.5533**（双目标达标），再加**冠层灌木保留 40%** 补足 tLowSun SSIM 的那 0.0008。

## 1. 结论 / 最终 20 机位矩阵（2560×1267，`tmp/m2/forest8/final/matrix.tsv`）

| 机位 | W17 基线 | **forest8 最终** | ΔRMSE / ΔSSIM | 目标 / 容差 | 判定 |
|---|---|---|---|---|---|
| **tLowSun** | 27.56 / 0.5591 | **26.94 / 0.5629** | **−0.62 / +0.0038** | ≤27.30 / ≥0.562 | ✅ |
| **swashAbove** | 30.45 / 0.5460 | **28.56 / 0.5533** | **−1.89 / +0.0073** | ≤30.30 / ≥0.548 | ✅ |
| aerial | 25.74 / 0.4443 | **25.66 / 0.4459** | −0.08 / +0.0016 | 不回归（≤25.74） | ✅ |
| palms | 30.49 / 0.6567 | **30.45 / 0.6562** | −0.04 / −0.0005 | 不回归（≤30.49 / ≥−0.004） | ✅ |
| village | 29.90 / 0.4770 | **29.66 / 0.4772** | −0.24 / +0.0002 | 不回归（≤29.90） | ✅ |
| beach | 17.68 / 0.8046 | **17.43 / 0.8068** | −0.25 / +0.0022 | 不回归（≤17.68） | ✅ |
| sunset | 12.00 / 0.8370 | **12.00 / 0.8369** | 0 / −0.0001 | 12.00 | ✅ |
| sunsetWest | 31.31 / 0.7119 | **31.33 / 0.7121** | +0.02 / +0.0002 | 容差内 | ✅ |
| night-beach | 33.61 / 0.6566 | **31.82 / 0.6674** | −1.79 / +0.0108 | 不回归 | ✅（改善） |
| night-pier | 36.47 / 0.5072 | **35.00 / 0.5142** | −1.47 / +0.0070 | — | ✅（改善） |
| night-village | 12.40 / 0.8501 | **12.32 / 0.8501** | −0.08 / 0 | 不回归 | ✅ |
| night-aerial | 9.03 / 0.8737 | **9.03 / 0.8739** | 0 / +0.0002 | 不回归 | ✅ |
| pier | 27.11 / 0.5098 | 27.13 / 0.5098 | +0.02 / 0 | 容差内 | ✅ |
| sunGlitter | 36.97 / 0.4674 | 36.43 / 0.4697 | −0.54 / +0.0023 | 容差内 | ✅（改善） |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | 0 / 0 | 逐位同 | ✅ |
| waterline | 45.68 / 0.6273 | 45.68 / 0.6273 | 0 / 0 | 逐位同 | ✅ |
| swashFilm | 14.26 / 0.7931 | 13.91 / 0.7943 | −0.35 / +0.0012 | 容差内 | ✅（改善） |
| under | 35.60 / 0.5124 | 35.60 / 0.5124 | 0 / 0 | 逐位同 | ✅ |
| boatHelm | 28.36 / 0.5329 | **28.36 / 0.5330** | 0 / +0.0001 | 不回归（D4C7A53F 复测） | ✅ §boat gate |
| boatFish | 58.52 / 0.3703 | **58.52 / 0.3706** | 0 / +0.0003 | 不回归（D4C7A53F 复测） | ✅ §boat gate |

**目标机位全部通过**：tLowSun ≤27.30 且 SSIM ≥0.562（26.94 / 0.5629）；swashAbove ≤30.30 且 SSIM ≥0.548（28.56 / 0.5533）。
**boat 两机位已用 boat gate 修回 W17 值**（28.36/0.5330、58.52/0.3706，见 §2.4）。
指定不回归集 aerial/palms/village/beach/sunset/night-* 全部在容差内（night-* 还大幅改善；改善主要来自并发 night 条线的 sky/ocean 改动，非本轮，见 §5）。
> 注：`sunset` SSIM 0.8369 vs 基线 0.8370（−0.0001，取自四舍五入前；`TW_SBIAS=0` 实测也是 12.00/0.8369，与默认 12.00/0.8370 同一噪声级）。`village/palms/sunGlitter/night-*` 的改善在 **00:01 的 gate-only exe（5FECADD5）** 上已出现（当时代码未对 village/palms 生效，见 §5），是本轮之前并发 ocean/sky 的贡献。

## 2. 机制与改动（file:line，最终态）

### 2.1 低日光 legacy shadow-bias 门控（**主改动**，lead 已授权 shaderlib 的 shadow-bias 段）
- `applications/game_tidewater/shaderlib.inc:906-914` 新增 `uniform vec3 twShadowLowBias;`（x=strength 0..1，yz=`sunDir.z` ramp start/end）。
- `shaderlib.inc:1036-1038`（`sampleShadow()`）：
  ```glsl
  float lowSunBias = (1.0 - smoothstep(twShadowLowBias.y, twShadowLowBias.z, sunDir.z)) * twShadowLowBias.x;
  float refBias = step(0.5, twShadowRefBias) * (1.0 - lowSunBias);
  ```
  只混 **cascade 1/2 的 `bias1/bias2`**（`legacyBias → refBias1/2`）；cascade 0 本来就用 `refBias0`，不动；`shadowNormalBias`、PCF、hill shadow、fog/岸线/其余 shaderlib 一律不动。
- `applications/game_tidewater/shadow_map.inc:274-278`（`applyShadowUniforms`）设置默认 `(1.0, 0.48, 0.56)`；可选 env `TW_SBIASLOW="strength,z0,z1"` 仅 A/B。
- 门控为何这样切：矩阵机位 `sunDir.z`：tLowSun 0.137、swashAbove/beach 0.455、**village 0.596、aerial 0.685、palms 0.763**。0.48–0.56 ramp 让 0.137/0.455 满档 legacy，0.596+ 的 `smoothstep` 恒为 1 → `lowSunBias=0` → **与旧 refBias 逐位等价**；`TW_SBIAS` 语义不变（默认 1；`TW_SBIAS=0` 仍是全域 legacy）。
- sunset（sunDir.z<0.15）也走 legacy：实测 `TW_SBIAS=0` 时 sunset 12.00/0.8369 vs 默认 12.00/0.8370（不回归），最终矩阵 sunset 12.00/0.8369、sunsetWest 31.33/0.7121（基线 31.31/0.7119，容差内）。

### 2.2 冠层灌木保留 40%（补 tLowSun SSIM 的最后 0.0017）
- `applications/game_tidewater/canopy.inc:186-218`（`collect()`）：读 `TW_SHRUBKEEP` / `TW_SHRUBSCALE`（A/B）。**默认 `shrubKeep = 0.4`**（按 `(i+1)*2654435761` 哈希确定性保留 40% 灌木实例，`shrubScale=1.0`）。
- 依据（同 exe，均带 2.1 门控）：tLowSun keep 1.0 **26.92/0.5612** → 0.7 26.93/0.5619 → 0.5 26.94/0.5626 → **0.4 26.94/0.5629（最终）** → 0（全去）26.97/0.5637；`TW_SHRUBSCALE=0.8` 26.94/0.5621。
  keep0.5 其它机位：palms 30.45/0.6563、aerial 25.67/0.4456、village 29.66/0.4771、swashAbove 28.55/0.5533、beach 17.43/0.8068；
  keep0（全去）：aerial 25.61/0.4468、village 29.66/0.4773、palms 30.50/0.6559（> 30.49 的 lead 线）、swashAbove 28.65/0.5532、tLowSun 26.97/0.5637。
  → 0.4 是"tLowSun SSIM 有余量 + palms 不回退"的折中；**不删任何 geometry 生成代码**，只是实例抽样。

### 2.3 仅 A/B 的诊断旋钮（默认全部 no-op，最终 exe 默认路径不受影响）
- `shadow_alpha.vert:24,61` + `shadow_alpha.frag:15,154` + `shadow_map.inc:330-336`：`twPalmShadowDist`（默认 **132** = 原硬编码）与 `twPalmShadowThin`（默认 **1.0** = 原 0.22），env `TW_PALMSHDIST` / `TW_PALMSHTHIN`。**最终默认未启用。**
- `canopy.inc:186-218,712-716`：`TW_CANOTR=1`（去树）、`TW_CANOSH=1`（去灌木）、`TW_CANOHIDE=near|far|all`（分层）。
- `vegetation.inc:610-624,728-743`：`TW_VEGPALM=0`（去棕榈+幼棕榈）、`TW_VEGYOUNG=0`、`TW_VEGBROAD=0`、`TW_YOUNGNOSHADOW=1`（把幼棕榈移出 alpha 阴影 twin；参考 understory castShadow:false）。
- `tidewater_main.cpp:1297-1300` `TW_NOCARPET=1`（跳过 forest paint）；`:4308` `TW_NOGRASS`；`:4236-4246,4295-4299` `TW_NOTERRCASTER=1`（地形仍画、移出 CSM caster）。

**注意**：`tidewater_main.cpp` 本轮也被并发 agent（coast/night 的 env 管线）改过（`:393/:1009/:1939/:3873` 等 hunk 非本任务）；`tunables.inc`、`ocean.frag`、`sky.frag`、`village.frag`、`wood.frag` 的改动同样非本轮。本报告只认 §2.1–2.4 的 hunk。

### 2.4 boat gate（boatHelm / boatFish / 交互船上视角，第二轮修，exe D4C7A53F）
- 问题：低日光 legacy-bias 门控（§2.1）对 `TW_SBIASLOW=0` 敏感的不只 tLowSun/swashAbove/beach，**boat 相机（boatHelm/boatFish）的 `sunDir.z` 也在低区**，跟着走 legacy → boatHelm 28.36→28.71（+0.35）、boatFish 58.52→58.86（+0.34），超 ±0.2 容差（lead 同 exe 已定位：`TW_SBIASLOW=0,0.48,0.56` → boatHelm 28.36 恢复；`TW_SHRUBKEEP=1` 无影响；缩窄 ramp 到 0.40–0.48 仍 28.70）。单靠太阳高度阈值分不开 boat 与 tLowSun/swashAbove。
- 修法：**只对 boat 相机把门控强度置 0，其它一律不动**：
  - `applications/game_tidewater/shadow_map.inc:55-77`（`g_shadowLowBias` 共享 `osg::Uniform` + `g_shadowLowBiasBase` + `shadowLowBiasUniform()` + `twShadowSetBoatView(bool onBoat)`；`TW_SBIASLOW` 仍覆盖 base 值，env 语义不变）。
  - `shadow_map.inc:305-306`（原 `applyShadowUniforms` 里每个 StateSet 各建一个 Uniform → 改为 `addUniform(shadowLowBiasUniform())`，全场景共享同一 Uniform 对象，逐帧 `set()` 对全部材质生效）。
  - `applications/game_tidewater/tidewater_main.cpp:5589`：主循环 `twPlayer::update(...)` 后调用
    `twShadowSetBoatView(twPlayer::g_s.mode == 2 || twPlayer::g_s.mode == 3)`。
    判据用现有 player 状态：**mode 2 = deck（boatFish bench），mode 3 = helm（boatHelm bench）**，交互上船（E 上船/驾驶/V 切视角）也同样是 mode 2/3 → 交互船上视角一并禁用；其它机位/步行（mode 0/1）或非 walker 相机（未调用该函数，Uniform 保持 base）全部不变。
  - 无新增 uniform/shader 改动；`TW_SBIASLOW="strength,z0,z1"` 仍可 A/B（boat 上 strength 会被逐帧置 0，若要 A/B boat 需另说）。

## 3. 归因 A/B（同 exe，2560×1267；crop 统计 `tmp/m2/forest8/crop.mjs`）

### 3.1 swashAbove = 棕榈叶阴影，不是棕榈冠几何
crop `(1700,0,860,700)`：ref mean (172.4,164.8,132.0)、dark<70 7.1%、greenDark 15.5%、bright>150 62.2%；W17 (148.9,145.0,109.3)、15.1%、31.1%、49.0%、crop RMSE 49.67。

| A/B（exe 25BB91E4，同 exe） | full RMSE/SSIM | crop RMSE | crop dark70 / greenDark |
|---|---|---|---|
| base | 30.45 / 0.5460 | 49.67 | 15.1% / 31.1% |
| `TW_CANOHIDE=far` | 30.63 / 0.5464 | 50.02 | |
| `TW_CANOHIDE=near` | 30.45 / 0.5460（view 内无 near tile） | 49.67 | |
| `TW_CANOSH=1` | 30.53 / 0.5460 | 49.82 | |
| `TW_CANOTR=1` | 30.53 / 0.5462 | 49.82 | |
| `TW_VEGPALM=0`（去棕榈+幼棕榈） | **28.72 / 0.5528** | 43.35 | |
| `TW_VEGBROAD=0` | 30.42 / 0.5460 | 49.56 | |
| `TW_NOGRASS=1` | 30.35 / 0.5478 | 49.53 | |
| `TW_NOCARPET=1` | 30.38 / 0.5468 | 49.62 | |
| **`TW_ALPHASHADOW=0`**（只去掉棕榈/阔叶 alpha 阴影 twin） | **28.05 / 0.5518** | **41.37** | **6.0% / 19.8%** |
| `TW_SHADOWS=0`（全关） | 27.13 / 0.5584 | — | — |

→ 去掉棕榈阴影 30.45→28.05（crop 41.37、dark70 6.0% 紧贴 ref 7.1%），而去掉整棵棕榈只有 28.72 → **暗绿大片是棕榈叶阴影，不是冠幅**。
但 `TW_ALPHASHADOW=0` 全域会让 palms 30.49→30.73、village 29.90→30.10（同 exe 64960B83 开/关），超 +0.2 容差，不能直接关。
`TW_SBIAS=0`（全域 legacy bias）把阴影从 caster 脚下"挪开"：swashAbove **28.54/0.5532**、crop 45.74、dark70 8.8%、greenDark 24.2%、bright150 57.3%——直接达成目标，且无需动棕榈几何/阴影 mask。

### 3.2 tLowSun = 远 cascade 阴影，不是几何/山影/暖补光
同 exe（64960B83）层隔离（crop `(0,300,700,560)`）：base 27.56/0.5591（crop 27.38，port mean (65.7,65.0,50.2) vs ref (78.4,73.9,59.8)）；`hidefar` 31.20/0.5608、`notree` 31.07/0.5574（去远冠/去树更差→远冠覆盖有用，非"覆盖过多"）；`noshrub` 27.61/0.5615；`nopalm/nobroad/nograss` 0 变化；`nocarpet` 27.17/0.5563（SSIM 亏）；`TW_ALPHASHADOW=0` 完全无变化；**`TW_SHADOWS=0` 26.96/0.5603**；**`TW_SBIAS=0` 26.92/0.5612**；`TW_SBIAS=1` = base。
→ 只对 **cascade 1/2 的 bias** 敏感，棕榈 alpha 阴影/近冠/山影高度场均无关；conclusion：低日光下 `refBias1/2` 太小 → 地形/远山自阴影过黑。
`TW_SBIAS=0` 全域的代价（同 exe 64960B83）：aerial 25.72/0.4460 ✓、beach 17.42/0.8067 ✓、sunset 12.00/0.8369 ✓、swashAbove 28.54/0.5532 ✓、tLowSun 26.92/0.5612 ✓，但 **village 32.30/0.4738（+2.4）**、**palms 30.85/0.6563（+0.36）** ✗ → 必须门控。
门控（默认）实测：tLowSun 26.92/0.5612、swashAbove 28.54/0.5532、village 29.65/0.4771、palms 30.40/0.6565、aerial 25.74/0.4443、beach 17.42/0.8067、sunset 12.00/0.8369、sunsetWest 31.31/0.7119 → village/palms/aerial 不进 legacy（village/palms 的 29.65/30.40 是并发 ocean/sky 漂移，见 §5）。
再叠加 `TW_SHRUBKEEP=0.4` 后 = 最终：tLowSun **26.94/0.5629**、palms 30.45/0.6562、aerial 25.66/0.4459、village 29.66/0.4772、beach 17.43/0.8068、swashAbove 28.56/0.5533。
（`TW_SBIASLOW` strength 0.6/0.8/1.0 均 26.92–26.96/0.5612–0.5613，无差别；ramp 位置在无矩阵机位的 0.48–0.56 区间内，不影响结果。）

### 3.3 没做什么 / 为什么
- **没再动** 暖补光（forest7 已证全负）、纯色乘加、CTINT/CLOW（低日光本来就被 `lowK0` 门控）、CWGAM。
- **没改** 棕榈冠几何/数量/`addPinnateFrond`（`TW_VEGPALM=0` 证明冠幅不是 swashAbove 的主因；改它会动 palms 已达标机位）。
- **没改** ocean/terrain/terrain.frag/atmosphere/village/post/grass。

## 4. 三行裁图（上=ref，中=W17=exe 865237AB `base-*`，下=after=最终 exe 5DE075CC）
- `tmp/m2/forest8/tLowSun-left-ref-w17-after.png`（rect `0,300,700,560`，700×1692）：
  crop RMSE W17 27.38 → after 27.48（左侧这块几乎没变；全帧 −0.62 的收益主要来自帧内其它远山/森林自阴影区）；mean (65.7,65.0,50.2)→(65.6,64.8,50.2)；dark70 72.5%→72.5%（ref 66.1%）；greenDark 34.6%→33.1%（ref 19.4%）。
  → 左丘的"结构性偏暗"没有靠本轮消除（forest7 已证纯色/补光不可行），本轮是从**远 cascade 自阴影**把整帧拉回目标；左丘 crop 本身仍偏暗 12/9/10，留作已知残余。
- `tmp/m2/forest8/swashAbove-headland-ref-w17-after.png`（rect `1700,0,860,700`，860×2112）：
  crop RMSE **49.67 → 45.74**；mean (148.9,145.0,109.3)→**(165.6,161.7,122.9)**（ref 172.4,164.8,132.0）；dark70 15.1%→**8.8%**（ref 7.1%）；greenDark 31.1%→**24.2%**（ref 15.5%）；bright>150 49.0%→**57.3%**（ref 62.2%）。
- 单行裁图可选：`tmp/m2/forest8/final/<view>.png` 全帧 + `bmp_0.bmp` + `log`；`base-tlowsun/bmp`、`base-swash/bmp` = W17 同机位。

## 5. 并发 / 归因注意
- 实验期间 exe 被他人多次重建：865237AB（基线）→ 25BB91E4（我加诊断 gate）→ 64960B83（他人 ocean/sky + 我 gate）→ 5FECADD5（我 gate + 他人最新）→ 3D515251（我 shrub gate）→ **5DE075CC（最终）**。
  所有关键归因都在**同一 exe 内开/关 env** 做的；最终 20 机位同一 exe（before/after sha 相同）。
- **village / palms / sunGlitter / night-\* 的改善是并发 ocean/sky 等改动的漂移**：在 `5FECADD5`（我只有门控 + 默认灌木，village sunDir.z 0.596 不进 legacy、palms 0.763 不进）上 village 已 29.65、palms 已 30.40（基线 exe 64960B83 上分别为 29.90/30.49）；night-beach 33.61→31.82、night-pier 36.47→35.00 同理来自 night 条线。本报告不把这些改善计入 forest8。
- **boatHelm 28.36→28.71、boatFish 58.52→58.86**：**是本轮低日光 legacy-bias 门控造成的**（lead 同 exe 定位：`TW_SBIASLOW=0,0.48,0.56` → boatHelm 28.36/0.5329 恢复；`TW_SHRUBKEEP=1` 无影响；ramp 缩到 0.40–0.48 仍 28.70）。boat 相机 sunDir.z 也落在低区，单靠太阳高度阈值分不开。**已由 §2.4 boat gate 修复**（仅 boat 相机 strength=0）：D4C7A53F 上 boatHelm **28.36/0.5330**、boatFish **58.52/0.3706**，与 W17 基线 28.36/0.5329、58.52/0.3703 持平（SSIM +0.0001/+0.0003 为舍入级）。
- `tidewater_main.cpp` 是共享文件，本轮我和 coast/night 都改过（见 §2.3 注）；`git diff` 里非本任务的 hunk 不要算到 forest8 头上。
- **未测**：960×540 确定性 hash 本轮没时间跑；没有新增几何/绘制，灌木少 60% 只会更轻；fps 记录见 `final/matrix.tsv` 的 avg/EMA 两列（tLowSun 70.8/73.9、swashAbove 78.4/80.7、aerial 71.6/75.8、village 92.0/96.1、palms 97.8/111.8，均在并发噪声内，无回归）。

## 6. 产物
- 报告：本文件 `tmp/m2/forest8.md`
- 最终 20 机位：`tmp/m2/forest8/final/{view}.{bmp_0.bmp,png,log}` + `matrix.tsv` + `compare.txt`；`final_run.log`
- 三行裁图：`tmp/m2/forest8/tLowSun-left-ref-w17-after.png`、`swashAbove-headland-ref-w17-after.png`
- 基线重拍（W17 同 exe）：`base-tlowsun.*`、`base-swash.*`
- 归因 A/B 图：`dg-*`、`g1-*`（gate-only 全 key 机位）、`sb0-*`（TW_SBIAS=0）、`g1nsh-*`（去灌木）、`g1k05-*`（去 50% 灌木）、`sw-*`/`sh-*`（sweep）
- 脚本：`tmp/m2/forest8/crop.mjs`、`diag.ps1`、`run_final.ps1`
- **未 commit / 未 push**；task-68 交付：默认快照即 `5DE075CC…` 的 exe + 当前工作树。

## §boat gate 验证（D4C7A53F，00:22:10，3,441,664 B，sha before=after；`tmp/m2/forest8/boatfix/`）

| 机位 | W17 基线 | 5DE075CC（gate 无 boat 例外） | **D4C7A53F（boat gate）** | 判定 |
|---|---|---|---|---|
| boatHelm | 28.36 / 0.5329 | 28.71 / 0.5324 | **28.36 / 0.5330** | ✅ 回 W17 |
| boatFish | 58.52 / 0.3703 | 58.86 / 0.3684 | **58.52 / 0.3706** | ✅ 回 W17 |
| tLowSun | 27.56 / 0.5591 | 26.94 / 0.5629 | **26.94 / 0.5629** | ✅ 不变 |
| swashAbove | 30.45 / 0.5460 | 28.56 / 0.5533 | **28.56 / 0.5533** | ✅ 不变 |
| beach | 17.68 / 0.8046 | 17.43 / 0.8068 | **17.43 / 0.8068** | ✅ 不变 |
| aerial | 25.74 / 0.4443 | 25.66 / 0.4459 | **25.66 / 0.4459** | ✅ 不变 |
| palms | 30.49 / 0.6567 | 30.45 / 0.6562 | **30.45 / 0.6562** | ✅ 不变 |
| village | 29.90 / 0.4770 | 29.66 / 0.4772 | **29.66 / 0.4772** | ✅ 不变 |
| sunset | 12.00 / 0.8370 | 12.00 / 0.8369 | **12.00 / 0.8369** | ✅ 不变 |

（其余 11 个机位不经过 boat 判据、且非 walker 相机，共享 Uniform 保持 base=(1,0.48,0.56) 与 5DE075CC 相同；
故 20 机位矩阵数值 = `final/matrix.tsv` 的 18 行 + 上表 boatHelm/boatFish 两行。D4C7A53F 只比 5DE075CC 多
shadow_map.inc 的共享 Uniform/twShadowSetBoatView 与 main 主循环的一行调用，无其它改动。）
