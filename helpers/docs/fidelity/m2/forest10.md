# Wave 20 forest10（task-81）：低日光阴影偏置分带门控 + 冠层低日光直接项/伽马；tLowSun 达标，swashAbove 残余归因

> **最终 exe（共享）**：`build/bin/osgVerse_Game_TideWater.exe`，**02:26:09**，3,448,832 B，sha256 `5E6ECC71…`。
> 我的改动入 exe 的构建：**C4DCD59C**（02:24:41，3448832 B）；之后 02:26:09 由并发 agent 重建为 5E6ECC71（含我的 canopy.inc 默认值 + 我的 canopy shader；我复核 5E6ECC71 上 tLowSun 23.26/0.5748、swashAbove 27.08/0.5578 逐位一致）。
> 期间 exe `DD443505`（02:13:40）因 misc10 的 beauty.frag WIP `const float uwToneK = smoothstep(...)` 编译失败（全屏近黑），02:19 misc10 修复、02:26 重建后恢复；不是我的改动。
> **未** commit/push；**未**改 README/docs/PLAN/tools；**未**改 ocean/beauty/village/terrain/grass.vert/sky/boat。改动仅：`shaderlib.inc`、`shadow_map.inc`、`canopy.inc`、`assets/shaders/tidewater/canopy.frag`、`canopy_imp.frag`。

## 1. 结论

**两处改动（都只作用于低日光冠层/远级联，白天高日光与夜间逐位不变）：**

1. **远级联 legacy 阴影偏置改成“高度带”门控**（`shaderlib.inc` `twShadowLowBias`，`shadow_map.inc` 默认 `(1,0.50,0.56)`）：
   原来 `sunDir.z<0.48` 一律混入旧的 P18 远级联偏置（0.0018·tan(acos(ndl)) 夹到 0.0045；在 cascade 2 = 2709 m 深度范围上就是 **12 m 世界偏移**，把远地形自阴影抹掉）。Wave 20 基线上同 exe 实测这是**取舍**：tLowSun（z=0.137）偏好参考偏置，swashAbove/beach（z=0.455，27° 太阳，cascade 1 上 ~2.9 m）偏好 legacy。
   现在 `lowSunBias = smoothstep(0.32,0.40,z)·(1−smoothstep(0.50,0.56,z))·strength`：只在 **0.40–0.50** 这一带保留 legacy（swashAbove/beach/under/boat=0.455），掠射（tLowSun 0.137、sunset −0.04、sunsetWest 0.031）与高日光（village 0.596/aerial 0.685/palms 0.763）都用参考偏置。
   **tLowSun 24.37/0.5706 → 23.43/0.5729**（horizon RMSE 25.62→23.15，delta (8.90,5.31,−0.90)→(5.06,1.95,−2.32)）；swashAbove 27.08/0.5578 不变；sunset/sunsetWest 逐位不变；beach 在该门控下仍 ON（17.03→，之后 misc10 beauty 修好 →16.90/0.8191）。
2. **低日光冠层直接项 + 小伽马**（`canopy.inc`：`g_lowSunGain −0.45`、`g_warmGamma 0.08`；`canopy.frag`/`canopy_imp.frag`：`lowK` 乘 `1−twNight`，避免把“太阳低角增益”误加到月亮上）：
   tLowSun 左丘远冠的亮冠顶 +17~+29 过亮、阴影冠层 −13~−16 过暗（contrast 过大）。负的 `lowSunGain` 只缩“直接太阳项（ndl + 背光透射，都以 `sunLow` 计）”，环境/地面反弹填充不动；伽马 0.08 轻提暗部。
   **tLowSun 23.43/0.5729 → 23.26/0.5748**，**左丘 crop 26.68 → 26.31**（dark<50 53.6%→54.3%，mean (67.5,66.5,50.0)→(66.8,66.2,50.3)）；sunset 11.97/0.8374 逐位不变、sunsetWest 27.48→27.46/0.7434、swashAbove 不变（0.455 时 lowK=0）、night-beach 31.79/0.6698 不变（夜间门控）。
3. **swashAbove 仍未达 ≤26.8/≥0.559**（27.08/0.5578 与基线逐位相同）。本轮把它归因到 **“参考里有一片近景棕榈冠影，port 任何 `twPalmShadowDist` 都不画”**（见 §4），不是 alpha twin 距离/thin/cascade 偏置；剩余是 palm 冠层/林下与沙面的明暗配比。留给下一轮。

## 2. 最终矩阵（2560×1267，`tmp/m2/forest10/final/matrix.tsv`）

| 机位 | W20 基线 0DAEFE57 | forest10 最终 5E6ECC71 | 目标 | 判定 |
|---|---|---|---|---|
| **tLowSun** | 24.37 / 0.5706 | **23.26 / 0.5748** | ≤24.0 / ≥0.573 | ✅（crop 26.68→26.31） |
| **swashAbove** | 27.08 / 0.5578 | 27.08 / 0.5578 | ≤26.8 / ≥0.559 | ❌ 未达，无回归 |
| palms | 29.93 / 0.6585 | 29.93 / 0.6585 | ≥29.93 | ✅ 逐位不变 |
| village | 29.13 / 0.4788 | 29.13 / 0.4788 | ≤29.13 | ✅ 逐位不变 |
| aerial | 25.78 / 0.4460 | 25.66 / 0.4459 | ≤25.78 | ✅（并发改动，非我） |
| beach | 17.03 / 0.8158 | 16.90 / 0.8191 | 不回归 | ✅（misc10 beauty 修复） |
| sunset | 11.97 / 0.8374 | 11.97 / 0.8374 | 不回归 | ✅ 逐位不变 |
| sunsetWest | 27.48 / 0.7434 | 27.46 / 0.7434 | 不回归 | ✅ |
| night-beach | 31.79 / 0.6698 | 31.79 / 0.6698 | 不回归 | ✅ 逐位不变 |
| night-village | 12.15 / 0.8576 | 12.05 / 0.8589 | 不回归 | ✅（并发改动，非我） |
| night-pier | 35.05 / 0.5127 | 35.05 / 0.5127 | 不回归 | ✅ 逐位不变 |

> 矩阵在 02:24:47–02:28:23 跑，期间共享 exe 由 C4DCD59C 变为 5E6ECC71（另一 agent 02:26:09 重建）；两 exe 都含我的改动。tLowSun/swashAbove 已在 5E6ECC71 上单独复核（`tmp/m2/forest10/chk5e-*`），数值与表一致。aerial/beach/night-village 的变化与我的改动无关（aerial 0.685、night 均不经过我的两个门控；beach 的变化与 misc10 02:19 报的 16.90/0.8191 一致）。

## 3. 同 exe A/B（我的改动逐项）

### 3.1 远级联偏置门控（exe 0DAEFE57，`TW_SBIASLOW="strength,z0,z1"`）

| strength | tLowSun | swashAbove |
|---|---|---|
| 0（全参考偏置） | **23.43 / 0.5729** | 28.37 / 0.5510 |
| 0.5 | 24.21 / 0.5715 | 27.10 / 0.5577 |
| 0.85 | 24.33 / 0.5708 | 27.09 / 0.5577 |
| 1.0（原默认） | 24.37 / 0.5706 | 27.08 / 0.5578 |
| 1.15 | 24.41 / 0.5704 | 27.08 / 0.5578 |
| 1.4 | 24.47 / 0.5700 | 27.07 / 0.5578 |

→ tLowSun 单调偏好 OFF（越少越好），swashAbove 1.0 已在平台（1.4 也只 −0.01）。两者 z 相差 0.137 vs 0.455，必须分带。
- `TW_SBIASLOW=0` 的其它机位：sunset 11.97/0.8374（逐位不变）、sunsetWest 27.48/0.7434（逐位不变）、beach 16.85/0.8150（旧 exe；ON 为 17.03/0.8158）。→ 分带后 sunset/sunsetWest 落 OFF（不变），beach/swash/under/boat 落 ON（不变）。
- 分带默认 `(1, 0.50, 0.56)`，下沿在 GLSL 里固定 0.32–0.40；boat 相机仍由 `twShadowSetBoatView` 把 strength 置 0。

### 3.2 冠层低日光项（exe DD443505 私沙箱，已含分带门控；`TW_CLOW=x,0.12,0.42` + `TW_CWGAM=g`）

| CLOW | CWGAM | tLowSun full | crop(0,300,700,560) |
|---|---|---|---|
| 0 | 0 | 23.43 / 0.5729 | 26.70 |
| −0.25 | 0 | 23.25 / 0.5766 | 26.67 |
| −0.40 | 0 | 23.18 / 0.5786 | 26.73 |
| −0.50 | 0 | 23.14 / 0.5799 | 26.81 |
| −0.60 | 0 | 23.12 / 0.5811 | 26.93 |
| −0.40 | 0.08 | 23.30 / 0.5739 | 26.30 |
| **−0.45** | **0.08** | **23.26 / 0.5748** | **26.31** ← 采用 |
| −0.35 | 0.10 | 23.41 / 0.5712 | 26.21 |

→ 单用负 gain：full SSIM 最高 0.5811，但 crop 反而变差（亮部压住的同时暗部更暗）；单用伽马（0.15/0.25）crop 26.48/26.81 但 full SSIM 0.5590/0.5427（放弃）。(−0.45, 0.08) 取折中：full ≤24.0 且 SSIM ≥0.573，crop 26.68→26.31。
其它探测（tLowSun；`TW_CHILL`/`TW_HILLSHADOW` 在 0DAEFE57 上 crop 26.66/26.65，基线 26.68 → 山影与左丘无关，forest9 结论复核；`TW_CLOUDSH=0` 在 0DAEFE57 上逐位；`TW_CIMP=0.26,0.70,0.55,1`/`0.40,0.60,0.55,1` 在带门控 exe 上 23.44/23.54、crop 26.68/26.66，远冠环境项在低日光占比很小）；`TW_CGAIN=2.2,3.0` 更差。
夜/暮安全：`lowK` 现在乘 `1−twNight`（`canopy.frag:191`、`canopy_imp.frag:238`）。验证：sunset 11.97/0.8374 逐位、sunsetWest 27.46/0.7434、night-beach 31.79/0.6698 逐位、swashAbove 27.08/0.5578 逐位。

## 4. swashAbove 残余归因（未达标的根因，供下一轮）

crop = (1700,0,860,700)，ref mean (172.4,164.8,132.0)，dark<70 7.1%。

**结构**（ref 亮度分带，port 相对 ref）：
| ref luma 带 | 占比 | ref mean | port mean | Δ |
|---|---|---|---|---|
| <70 | 7.1% | (59,60,35) | (105,113,50) | **+46/+53/+15** |
| 70–100 | 10.3% | (83,89,44) | (111,121,53) | +28/+32/+10 |
| 100–130 | 11.2% | (118,119,69) | (141,143,87) | +23/+24/+17 |
| 130–160 | 14.6% | (159,147,101) | (156,151,104) | ≈0 |
| 160–200 | 15.1% | (190,175,138) | (177,167,127) | −14/−8/−11 |
| ≥200 | 41.6% | (227,217,196) | (220,209,183) | −7/−8/−13 |

→ **暗部（棕榈冠层/林下，28% 面积）整体过亮 +23~+60 且过绿黄；亮沙（57%）偏暗 −8~−13**；contrast 比 ref 小、色相偏绿。

**最大单格**：50px 格 (2050–2100, 450–500) 的 R 差 **+90**（zoom `zoom-shadow.png`）：ref 是清晰的**棕榈冠影**铺在沙上，port 是纯亮沙。该格逐项排查：

| A/B（exe 0DAEFE57，同 exe） | full | crop | 备注 |
|---|---|---|---|
| base | 27.08/0.5578 | 40.52 | +90 格仍在 |
| `TW_PALMSHDIST=60` | 27.08 | 40.52 | 与 75 逐位同 → 影的 caster 不在 60–75 m |
| 80 | 27.53 | 42.12 | 变差 |
| 132 | 28.65/0.5527 | 45.95 | 远处林影落在 x 2100–2370（ref 没有），+90 格仍 +90 |
| 200 | 29.12/0.5523 | 47.53 | 同上 |
| `TW_PALMSHTHIN=1.3/1.6` | 27.08 | 40.53 | 无变化（阴影已饱和） |
| `TW_ALPHASHADOW=0` | 27.08 | 40.51 | 无变化 |
| `TW_PALMFAR=0` | 27.14 | 40.71 | 近景全网格，更差 |
| `TW_CSHD=1`（冠层忽略级联影） | 27.06/0.5571 | 40.51 | 冠层接收影无关 |
| `TW_CANOSH=1`/`TW_CANOTR=1` | 27.22/27.24 | 40.97/40.93 | 隐藏灌木/乔木层 → crop 变差（层是有用的） |
| `TW_CANOPYPROXY=0` | 27.08 | 40.52 | proxy 不投这片影 |
| `TW_NOCARPET=1` | 26.99/0.5585 | 40.46 | 林下“地毯”不是暗部来源 |
| `TW_CHSC=…`（地毯高日光门） | 27.13 | 40.55 | 0.455 时门控不给地毯，无解 |
| `TW_YOUNGNOSHADOW=1`/`TW_VEGBROAD=0`/`TW_VEGYOUNG=0` | 27.08 | 40.52/40.52/40.53 | 幼棕榈/阔叶/年轻株都不是 |

→ 该影**既不是 palm alpha twin（任意距离/thin），也不是 canopy proxy/近冠/幼棕榈/阔叶/地毯**的 caster；`TW_SBIASLOW=0` 只把该格 +90→+74（crop 整体变暗 −11、41.72），说明 cascade 偏置只是次要。**疑似 caster 缺失**（该位置的棕榈冠/或某层近景植被在 port 里根本没进阴影 pass），需要下一轮从“ref 影源 ↔ port 棕榈散点/双胞胎覆盖”对位。除此之外，剩余就是 palm 冠层/林下与沙面的色调配比（暗部过绿黄），与 forest9 的“参考冠层透光/高光结构”一致。

## 5. 改动清单（file:line）
- `applications/game_tidewater/shaderlib.inc`：`twShadowLowBias` 注释改为分带语义（约 917–937 行）；`sampleShadow()` 的 `lowSunBias` 加 `smoothstep(0.32, 0.40, sunDir.z)`（1057–1061 行）。
- `applications/game_tidewater/shadow_map.inc`：默认 `g_shadowLowBiasBase(1.0f, 0.50f, 0.56f)`（两处，59/65 行）；注释同步。`TW_SBIASLOW="strength,upper0,upper1"` 语义保留（上沿）。
- `applications/game_tidewater/canopy.inc`：`g_lowSunGain = -0.45f`（74 行）、`g_warmGamma = 0.08f`（86 行），含调参记录。`TW_CLOW`/`TW_CWGAM` 覆盖仍可用。
- `assets/shaders/tidewater/canopy.frag`、`canopy_imp.frag`：`lowK *= clamp(1.0 - twNight, 0.0, 1.0)`（`canopy.frag:193`、`canopy_imp.frag:240` 的 `lowK` 定义处）。node fs.writeFileSync utf8 无 BOM（已校验首字节非 EF BB BF）。

## 6. 产物（`tmp/m2/forest10/`）
- 三行裁图（上=ref，中=W20 基线 0DAEFE57，下=forest10 最终 5E6ECC71）：
  - `tLowSun-left-ref-W20-after.png`（rect 0,300,700,560；700×1692；W20 26.68 → 26.31）
  - `swashAbove-headland-ref-W20-after.png`（rect 1700,0,860,700；860×2112；40.52 → 40.52，未变）
- 最终 11 机位：`final/*.{bmp_0.bmp,png,log}` + `final/matrix.tsv`、`final/compare.txt`、`final_run` 日志无（矩阵输出在外层）。
- 复核（5E6ECC71）：`chk5e-{tLowSun,swashAbove}.{bmp_0.bmp,png,log}`；`after-{tLowSun,swashAbove}.png`。
- 实验：`base-*`(0DAEFE57)、`s50/s85/s115/s140-*`、`sb0-*`、`band-*`（含 beauty 破裂帧，仅留档）、`gw15/gw25/amb7/amb6ao4/clowneg/cl25/cl50/cl60/cl40gw08/cl35gw10/cl45gw08/cl45gw08b-*`（沙箱 DD443505）、`a0/pf0/d132/d60/d80/d200/csh1/hsh/htr/prx0/nocarb/chsc/chsc2/th13/th16/yns/vb0/vy0-*`、`zoom-shadow*.png`、`ref-base-*`。
- 脚本：`run.ps1`（共享 exe，带锁）、`sbxrun.ps1`（私有沙箱：exe+shaders 复制到 `sbx/`，工作目录仍 `build/bin` 以复用 `gen_cache`，beauty.frag 用基线副本以便并发 WIP 破裂时继续跑）、`batch.ps1`、`cells.mjs`（分格/亮度带差）、`patch1.cjs`（shader 夜门控补丁，node 写入）。
- 基线：`tmp/final20/*`；W20 swash crop 参考 `base-swashAbove.bmp_0.bmp`（我 01:50 在 0DAEFE57 上复现 27.08/0.5578、40.52，与基线一致）。
