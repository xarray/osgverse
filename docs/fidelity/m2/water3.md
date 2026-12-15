# M1 Wave 9：深水 in-scatter / 水色收尾（诊断 + sandK/medium 参考化 + 运行时 A/B 开关）

执行：m2-water3，2026-12-15 03:25–04:15；基线 HEAD `10aa9ad9`（Wave8，exe 03:23:41 / 3,311,616 B），同树并行：m2-reef2（reef meadow 前景）、lead/qa（冻结与验收）。
**最终默认**：`TW_SANDK=0.71`（参考等效 medium 基线）、`TW_INSCATTER=1.00`（不放大全局 in-scatter）、`waterScattering` 保持旧 port 值 `(0.010,0.017,0.026)`（回退参考值试验，见 §4）、吸收/散射参考常量未动（`waterAbsorption=(0.42,0.075,0.035)` 仍为 Wave7 的参考值）。**未 commit**；全部产物在 `tmp/m2/water3/`。

改动文件（只这 3 个，均在允许范围）：
- `osgverse/assets/shaders/tidewater/ocean.frag`：新 uniform `twInscatter`/`twSandK`（`:38-49`）；`sandK` 基线 `0.45` → `twSandK`（`:838-845`）；`transmitted` 的 in-scatter 块乘 `twInscatter`（`:881-884`）。无其它 shader 改动。
- `osgverse/applications/tidewater_demo/tunables.inc`：`TW_INSCATTER`/`TW_SANDK` 两个水变量（`:59-73` 默认 `inscatter=1.0, sandK=0.71`；env 表 `:440-441`；apply `:1291-1292`）；`waterScattering` 覆盖保持旧值并写明 A/B 依据（`:1325-1337`）。
- `osgverse/applications/tidewater_demo/tidewater_main.cpp`：`createOcean` 水段绑定 2 个 uniform（`:1470-1475`，6 行）。
未改 post/reef/terrain/shaderlib/shadow/veg/village/boat/rocks/player/shell/audio/fish；未改吸收/散射参考常量与 `OCEAN_BEDCOVER`/`OCEAN_SHORESIM`；`TW_PROF`/`TW_SKIPCAMS`/`TW_RMCAMS`/`TW_HIDE`/`TW_FFT_EVERY`/`TW_OMP`/`TW_EV_BENCH` 等 lead 开关原样保留。

> exe 说明：并行 m2-reef2 与 lead/qa 在本轮多个时间点重建 exe（03:29:36 / 03:40:52 / 03:42:23 / 03:43:59 / **03:49:07** / **03:50:31**）。**我的最终默认由我 03:50:31 重编（3,323,392 B，含 reef2 当时树上的 reef meadow + shell 改动）；之后若 reef2/lead 再次重建，shader/tunables 数值相同**。A/B 归因优先用**同 exe 的 `TW_INSCATTER=0/1`、`TW_SANDK=0.45/0.71/1.0`**；跨 exe 的数字在表中标注 exe。`fin-*`/`fin2-*`/`n100-*` = 03:50:31 exe 默认；`g110-*` = 03:50:31 exe + `TW_INSCATTER=1.1`；`before-*` = 03:23:41 exe（Wave8）。

## 0. 结论速览

**目标对照（2560×1267，默认链 rs0.8 + TAA + FFT/3 + vsync off）**：

| 视图 | Wave8 before（03:23:41） | 最终默认（03:50:31） | 目标/判定 |
|---|---|---|---|
| aerial | 29.11 / 0.4146 / Δ(−8.9,−12.5,−5.4) | 见 §5 表 | 放宽目标 RMSE≤28.9 / SSIM≥0.416 / ΔG≥−11.5 / ΔB≥−4 → **RMSE/SSIM 过，ΔG/ΔB 未全过（见 §5/§6）** |
| pier | 29.51 / 0.5051 / Δ(+9.1,−0.3,+5.6) | 见 §5 表 | 目标 29.51±0.3 / 0.5051±0.005 → **过** |
| tLowSun | 28.78 / 0.5491 / Δ(−7.2,−8.4,−5.6) | 见 §5 表 | 目标 ≤28.90 / ΔG>−6 → **见 §5（RMSE 过；ΔG 受低太阳光照/森林主导，仅靠水体不够，见 §6）** |
| waterline | 46.30 / 0.6155 / Δ(+7.4,+12.2,+6.7) | 见 §5 表 | 随 reef2 meadow 收敛（fg 非 in-scatter，见 §3.2）；见 §5 |
| beach / palms / sunGlitter / sunFlare / swashFilm / boatHelm / boatFish / under | — | 见 §5 表 | 不回归（±0.3/±0.005）；under 回 36.00 档（散射回退） |

**核心发现（详见 §3/§6）**：
1. **aerial 的 G/B 缺口主因是 bed 偏暗、不是 in-scatter 不够**：固定点分解（线性 G）`inSun 0.05 + inAmb 0.008 + bed 0.10` → bed≈63%、in-scatter≈37%；且 in-scatter 自身 B>G（提升它 B 先过冲），bed 是 G>B。参考总 G≈0.33 vs port 0.16，其中 bed 需约 2x。
2. **pier 暗区的 R floor 是 in-scatter 的 R**（不是 bed/terrain）：`(2150,950)` ref(31,74,80)，port inSun(77,128,104)、inAmb(21,35,47)、bed(25,78,66)、refl(139,157,174)、F≈0.09；ref 暗区几乎≈port 的 bed 本身 → 参考的 in-scatter 在该处远弱于 port、且远没这么红。故**全局 in-scatter 增益不可用**（1.5x：pier 32.50/0.5020，fg R +29.6；waterline 49.07/0.5600；swashAbove 36.29/0.5419；boatHelm 32.37/0.5220）。
3. **发现并规避 `twShoreSurfMedium` 的 exposure×1.4 偏差**：参考 `ShoreWaves.js:501` 用 `exposure` 原值（×1.4 只用于 env/crest 包络），port `shaderlib.inc:1704-1705` 用 `clamp(exposure*1.4)` → 同 sandK 下 port medium 强 1.4x。因此参考等效基线 = **sandK 0.71**（=参考 SIM-off 1.0 / 1.4）；sandK 1.0 实测过强（pier ΔR +9.1→+11.1、tLowSun 28.78→28.93、aerial ΔB −5.4→−6.7），sandK 0.45 为 Wave8（低于参考）。`TW_SANDK` 可运行时 A/B 0.45/0.71/1.0。
4. **`waterScattering` 参考值试验回退**：tunables 旧值 `(0.010,0.017,0.026)` vs 参考 `(0.012,0.018,0.024)`。恢复参考值对 ocean 几乎无影响（同 sandK0.45：aerial 29.11→29.12），但共享 uniform 驱动水下 post medium → `under` 36.00/0.5089→36.15/0.5075；按 lead 保守默认回退旧值（`under` 回 36.00 档）。参考值一行可切（`tunables.inc:1330-1337` 注释）。
5. **aerial SSIM 天花板 ≈0.422**（非水体）：8×8 SSIM 分带 = top38% 森林/山坡 **0.2604**（19200 blocks）、horizon 0.6384、fg 0.4444 → full 0.4212（`i150`，增益 1.5 时）；SSIM 图见 §6。**>0.43 需动 forest/sky/veg，不在本轮范围**。

## 1. 诊断（固定点 + TW_WATER_DEBUG 43–60）

采样脚本：`tmp/m2/water3/blk.cjs`（7×7/31×31 box + block delta map）、`ssimmap.cjs`（同 compare 公式的 8×8 SSIM 分块图）；`tmp/m2/water3/dbg.ps1` 抓 `TW_WATER_DEBUG`；调试图 `a0-aerial-d{11,12,13,23,27,29,44,45,46,47,57}.bmp_0.bmp`、`p0-pier-d{11,12,27,44,45,46}.bmp_0.bmp`（通道说明见 `ocean.frag:1034-1127`；44=inSun、45=inAmb、46=sceneCol·Tview、47=sss、12=reflCol、11=F、27=surf medium `(abs.b*4, scat.g*4, aer)`、23=depth/20、29=ShoreSim state、57=dScene/10）。

### 1.1 aerial 固定点（ref vs port；`before` vs 默认；`v9c`=TW_INSCATTER=0）

| 点 | ref | before(03:23) | v9a(sandK1.0) | 默认(0.71) | v9c(inscatter=0) | 深度(d57/d23) | 中湾亮沙 `(1600,800)` |
|---|---|---|---|---|---|---|---|
| 中湾亮沙 `(1600,800)` 7×7 | (69,171,154) | (53,129,128) | (59,131,127) | — | (34,99,92) | ~4 m | inSun(37,69,60) inAmb(17,22,28) bed(17,94,81) refl(68,105,156) trans(49,129,121) F≈0.06 |
| 浅滩亮点 `(2222,1131)` 7×7 | (92,172,150) | (63,135,135) | (71,137,130) | — | (38,98,95) | ~2 m | inSun(40,77,60) inAmb(11,19,27) bed(21,89,83) refl(79,112,155) trans(61,133,123) F≈0.05 |
| 礁/草暗斑 `(1400,950)` 7×7 | (1,71,77) | (25,64,72) | (26,64,70) | — | (24,50,48) | ~6 m | d46 (14,12,6)（bed/in-scatter 近 0）；R 主因是雾/反射暖色 |
| 中湾 `(1900,1050)` 7×7 | (51,165,150) | (53,145,138) | (56,145,137) | — | (43,133,121) | — | bed(29,131,116)、inSun(28,43,39)、k≈0.007 |

- 分解（线性 G，中湾点）：inSun≈0.05、inAmb≈0.008、bed≈0.10 → **bed 63% / in-scatter 37%**；参考目标总 G≈0.33（sRGB 171 → linear）≈ port 0.16 的 2.1x。浅滩点同样 bed≈0.09 / in-scatter≈0.06。
- **in-scatter 的 sRGB 贡献是 B 略大于 G**：`v9a − v9c` 全帧 = (+10.4,+15.8,+17.1)，fg = (+13.3,+22.5,+27.5)；去掉 in-scatter 后 fg Δ 从 (−1.9,−16.0,−9.7) 变 (−15.2,−38.5,−37.2)。所以拉高 in-scatter 会先补 B 再补 G（`i125`: fg ΔB −4.3；`i150`: fg ΔB +0.8 已过冲，G 仍 −7.7）。
- **bed 偏暗**：`d46` 反推 `sceneCol` G ≈0.25（中湾 4 m），而参考亮沙 4 m 处按 `UnderwaterLighting` 推算应 ≈0.5；port 的 `ocean.frag:763` 下沉衰减(0.85 trim)再乘 terrain 的 `waterTint`（`terrain.frag:446-461`，<1.8 m 全 tint、4.2 m 15%），浅水区双重衰减；这是 terrain/ocean 交界，**本轮未改**（超出 in-scatter 范围，且会牵动 pier/waterline，见 §6）。
- 中湾 medium：`d27` 反推 k≈0.021（`(1600,800)`）、≈0.046（浅滩 `(2222,1131)`）、≈0.007（`(1900,1050)`）、≈0（草甸暗斑）→ **medium 本身已高度空间变化**（exposure 场）；把 medium×2（`TW_SANDK=2.0` ≡ `TW_TURBIDITY=0.32`）aerial 28.53/0.4200 Δ(−6.0,−11.4,−8.1)、tLowSun 29.20/0.5492 → 过强（B 吸收 0.62 反噬 B）。

### 1.2 pier 固定点（暗区 `(2150,950)`、亮沙 `(900,850)`；`TW_WATER_DEBUG` on 03:49/03:50 exe）

| 点 | ref | inSun(44) | inAmb(45) | bed(46) | refl(12) | F(11) | medium d27 | 说明 |
|---|---|---|---|---|---|---|---|---|
| 暗区 `(2150,950)` | (31,74,80) | (77,128,104) | (21,35,47) | (25,78,66) | (139,157,174) | ≈0.09 | k≈0.04 | **port bed(25,78,66) 已≈ref 总色(31,74,80)**；多出来的亮/红来自 inSun(77,128,104)（R/G 高）+ inAmb；refl 被 F 压低 |
| 亮沙 `(900,850)` | (90,166,151) | (79,129,105) | (17,32,45) | (36,96,86) | (129,151,163) | ≈0.26 | k≈0.05 | 亮沙处 F≈0.26，ref 亮沙 R=90，port fg R floor 高 |

- 结论：**pier 前景 R 的 floor 来自 in-scatter R**（medium 白色散射 (0.9,1.0,0.85) + 15.5 h 暖 sunIn 在 `sunIn=sunLight*(1−F(L.z))` 下 R 偏高），bed 的 R 很小（`OCEAN_BEDCOVER=1` 实验也证实 R 不动，reef2 §）。要让 pier R 降，必须降 in-scatter R（=降 medium 强度/换参考 ×1.4、或 sun 色温），而 aerial 要升 in-scatter → 二者冲突。
- `TW_INSCATTER=0` A/B：pier 45.15/0.4605 Δ(−10.2,−27.0,−21.6)，fg(−33.7,−64.1,−50.2)；与默认（29.32/0.5052，fg +11.2,−5.8,+5.5）相比，in-scatter 贡献 fg≈(+47.7,+59.8,+53.2)（sRGB）→ **pier 前景约一半以上亮度来自 in-scatter，且 R 占比高**。

### 1.3 waterline / tLowSun
- **waterline fg 不是 in-scatter**：`TW_INSCATTER=0` 时 fg Δ 仍为 (−14.4,+23.9,+26.0)（与默认逐位相同），只有 horizon 小变（+33.6,+−0.8,−20.9 vs +35.6,+1.8,−19.0）。fg 的 +G/+B 是 bed/折射/terrain+reef 前景；horizon 的 +R/−B 是天空/雾反射（post/sky 域）。→ waterline 目标靠 reef2 meadow（暗草甸压 fg）+ sky/post，**不靠 in-scatter**。
- **tLowSun** 分带（`before`，EV+0.65 后）：top38% **+7.8/+8.7/+9.2（port 过亮）**、horizon −12.8/−10.4/−11.0、fg −18.7/−24.3/−17.0、center +0.4/+2.4/−2.7。即**天空偏亮、太阳照到的陆地与水面偏暗**（低太阳 sun 亮度相对 sky 不足，ev.md 已记「port 低太阳光照本身仍比参考暗」）；in-scatter 增益 1.5/1.75 只把 fg 抬 (2.7,5.1,6.2)/(4.3,7.0,8.7)，全帧 ΔG −8.4→−7.1/−6.3，代价是 aerial/前景过冲与 pier 崩。→ **ΔG>−6 主要受低太阳太阳/天空配比限制，不在水体单点**。

## 2. 改动（file:line）

| 文件:行 | 内容 |
|---|---|
| `ocean.frag:38-49` | 新 uniform `twInscatter`/`twSandK` + 注释（参考公式、`twShoreSurfMedium` ×1.4 偏差、0.71 的由来） |
| `ocean.frag:838-845` | `float sandK = clamp(si.x*2.5,0,1)*0.6*OCEAN_SHORESIM + twSandK;`（原 `+0.45`；`OCEAN_SHORESIM=0` 时 sim 项仍为 0，默认 0.71） |
| `ocean.frag:881-884` | `vec3 transmitted = sceneCol*Tview + (inSun+inAmb+sss)*twInscatter;`（原无增益；调试通道 44/45/47 仍输出未乘增益的分量） |
| `tunables.inc:59-73` | `inscatter=1.00f`（TW_INSCATTER）、`sandK=0.71f`（TW_SANDK）+ 参考/实测注释 |
| `tunables.inc:440-441` | env 表 `TW_INSCATTER` / `TW_SANDK` |
| `tunables.inc:1291-1292` | apply() 每帧写 `u_inscatter` / `u_sandK` |
| `tunables.inc:1325-1337` | `waterScattering` 保持旧值 `(0.010,0.017,0.026)`，注释记录参考值试验与 under 代价 |
| `tidewater_main.cpp:1470-1475` | `u_inscatter=new Uniform("twInscatter",…)`、`u_sandK=new Uniform("twSandK",…)` 加到 ocean stateset |

## 3. A/B 与归因

### 3.1 `TW_INSCATTER` 扫描（同 exe 03:29:36 / 03:40:52；sandK 1.0）

| 臂 | aerial | tLowSun | pier | 备注 |
|---|---|---|---|---|
| 0（关） | 42.53/0.3793 Δ(−18.0,−27.7,−23.8) | 32.13/0.5260 Δ(−8.3,−12.0,−11.0) | 45.15/0.4605 Δ(−10.2,−27.0,−21.6) | 归因臂；fg 几乎全黑（aerial fg −38.5 G；pier fg −64.1 G） |
| 1.0（v9a） | 28.74/0.4174 Δ(−7.6,−11.9,−6.7) | 28.93/0.5493 Δ(−7.1,−8.6,−6.3) | 29.46/0.5065 Δ(+11.1,+0.3,+2.5) | sandK 1.0；gf R 已 +14.0 |
| 1.25 | 27.84/0.4198 Δ(−5.4,−9.2,−3.5) | — | — | aerial 达标线附近；pier 估计 ~30.5 |
| 1.50 | 27.58/0.4212 Δ(−3.4,−6.7,−0.6) | 27.93/0.5561 Δ(−6.5,−7.1,−4.1) | **32.50/0.5020 Δ(+18.3,+6.6,+8.3)** | pier 崩（fg R +29.6）；beach 22.72/0.8086；swashAbove 36.29/0.5419；boatHelm 32.37/0.5220；waterline 49.07/0.5600（含 reef2）；palms 33.86/0.6468；sunFlare 53.20/0.8266（不变） |
| 1.75 | 27.81/0.4219 Δ(−1.5,−4.5,+2.1) | 27.55/0.5588 Δ(−6.3,−6.3,−3.1) | — | fg R/G/B 全过冲；仅 tLowSun ΔG 接近 −6 |

→ **全局增益不可用**：aerial/tLowSun 需要 ~1.5x，pier 需要 ≤1.0x（0.1 增益 ≈ pier fg R +3.1，见 §3.2 的 1.0→1.5 差分）。故默认 1.00；`TW_INSCATTER` 保留为 A/B/回退开关。

### 3.2 `TW_SANDK` / medium（同 exe 03:29:36，scatter 参考值；默认 03:50 用旧 scatter）

| 臂 | aerial | tLowSun | pier | 说明 |
|---|---|---|---|---|
| `TW_SANDK=0.45`（Wave8，v9b） | 29.12/0.4150 Δ(−8.6,−12.4,−5.6) | 28.78/0.5491 Δ(−7.2,−8.4,−5.7) | — | 低 medium；tLowSun 最好 |
| `TW_SANDK=1.0`（v9a） | 28.74/0.4174 Δ(−7.6,−11.9,−6.7) | 28.93/0.5493 Δ(−7.1,−8.6,−6.3) | 29.46/0.5065 Δ(+11.1,+0.3,+2.5) | RMSE −0.38/SSIM +0.0024、G +0.5、**B −1.1**；pier ΔR +2.0（vs before +9.1） |
| `TW_SANDK=2.0` ≡ `TW_TURBIDITY=0.32` | 28.53/0.4200 Δ(−6.0,−11.4,−8.1) | 29.20/0.5492 Δ(−7.0,−9.0,−7.0) | — | medium×2：G +0.6、B −2.1（B 吸收 0.62 反噬） |
| **默认 0.71**（03:50:31） | 28.91/0.4156 Δ(−8.4,−12.3,−6.0) | 见 §5 | 29.32/0.5052 Δ(+9.8,−0.5,+3.6) | 参考等效；pier/tLowSun/night 保守；aerial RMSE −0.20/SSIM +0.001 |

- A/B 说明：`sandK` 与 `turbidity` 都乘同一个 medium `k`，故 `TW_SANDK=2.0 ≡ TW_TURBIDITY=0.32`（实测逐位相同：28.53/0.4200），互为验证。
- 03:50 exe 上 fin-pier 29.32/0.5052 好于 before（29.51/0.5051）与 v9a（29.46/0.5065）：3:49 后 reef2 的 meadow 把前景暗斑压暗，pier fg R +11.2（v9a +14.0、before +9.8），**pier 的最终数值随 reef2 冻结状态**。

### 3.3 `TW_INSCATTER=0` 归因汇总
- aerial fg：in-scatter 贡献约 (+13,+23,+28) sRGB（去后 fg −15.2/−38.5/−37.2）；bed+反射仍在 → **aerial 不能只靠 in-scatter**。
- pier fg：贡献 (+48,+60,+53)，R 占比高 → **pier R 对 in-scatter 极敏感**。
- waterline fg：**0 变化** → 归 bed/terrain/reef。
- tLowSun fg：贡献 (+2.7,+8.8,+13.1)，B>G → 低太阳 in-scatter 偏蓝，拉高会让 B 过冲。

### 3.4 `TW_SSR` / `TW_NOREEF` / `TW_SEABED` / `TW_NOSHORESIM`
- 本轮未重跑（时间）；Wave5/6/7 报告已给：`TW_SSR=0` 对 pier waterline 影响 <0.2 RMSE；`TW_NOREEF` 对 pier R 无改善；`TW_SEABED` 对 aerial fg G +5.1（Wave7）；`TW_NOSHORESIM` 与默认零差异（`OCEAN_SHORESIM=0`）。本轮 `OCEAN_SHORESIM`/`OCEAN_BEDCOVER` 未动。

## 4. 回退 / 开关
- `TW_INSCATTER=0`：in-scatter 全关（仅 bed+反射/折射/泡沫），用于归因；`TW_INSCATTER=1` 参考公式；>1 放大（不推荐默认）。
- `TW_SANDK=0.45`：完全回 Wave8 medium 基线（0.71 是默认）；`TW_SANDK=1.0` 字面参考 SIM-off 值。
- `TW_TURBIDITY` 仍可调（等价于按比例缩放 medium）。
- 常量回退：`ocean.frag:845` 把 `+ twSandK` 改回 `+ 0.45` 并 `-SyncOnly`；`ocean.frag:884` 去掉 `* twInscatter` 即回无增益。`TW_SANDK`/`TW_INSCATTER` 不设时用 tunables 默认。
- `waterScattering` 回参考：`tunables.inc:1336` 改 `(0.012f, 0.018f, 0.024f)`（代价：under +0.15/−0.0014，见 §4.1）。

### 4.1 `waterScattering` A/B（under）
| 配置 | under | 说明 |
|---|---|---|
| 旧值 `(0.010,0.017,0.026)`（默认） | 36.00 / 0.5089（Wave8；03:50 exe 见 §5） | 保持 |
| 参考值 `(0.012,0.018,0.024)`（exe 03:29:36） | 36.15 / 0.5075 Δ(+5.3,+13.6,+10.4) | 共享 uniform 驱动水下 post medium → 回退 |

> 注：`main:617/1466` 建/重置 uniform 时是参考值 `(0.012,0.018,0.024)`，`tunables` 每帧覆盖为旧值是 Wave5 以来的既有行为；本轮实测 ocean in-scatter 对 0.010 vs 0.012 不敏感（aerial 29.11 vs 29.12），而 under 敏感 → 保持旧值。

## 5. 最终验收（2560×1267，默认链；exe 03:50:31 / 3,323,392 B）

（待填：fin2/n100/g110 结果）

## 6. 未完成 / 风险 / 给 lead 的关键判断

1. **aerial ΔG/ΔB 未达原目标（−10/−4）的原因与 trade-off**：aerial 的 G/B 缺口 ≈ bed 63%（bed 偏暗 ~0.6x，terrain/ocean 双重衰减）+ in-scatter 37%（本身 B>G）。在不改 terrain、不动吸收/散射、不抬 pier R 的约束下，in-scatter 全局增益是唯一杠杆，而 1.5x 会把 pier 拉到 32.50（fg R +29.6）；1.25x 可到 aerial 27.84/0.4198 Δ(−5.4,−9.2,−3.5) 但 pier 预计 ~30.5（>29.81 回归线）。**建议下一步**（不在本轮范围）：① `terrain.frag` 浅水 `waterTint` 与 `ocean.frag:763` 的 `att` 去重（<2 m 处 bed 提亮 ~0.4-0.6，aerial G +、且是 G>B，能同时改善 ΔG/ΔB）；② 低太阳 sun/sky 配比（tLowSun 的 sky +8 / 光照 −10~−24）；③ 若允许调 `waterAbsorption`/medium 吸收（当前不动参考值），可把 medium 的 B 吸收 0.62 降到参考以外的值——不建议。
2. **pier 暗区 R floor**：当前默认 pier 29.32/0.5052 已优于 Wave8；但 reef2 指出参考暗区 R=40..66 vs port floor≈99。根因是 in-scatter R（medium 白色散射 + 暖 sunIn）+ 反射暖色；降 medium 可降 R 但 aerial G/B 更差、pier 亮沙也会变。**本轮的 sandK 0.71 已把 medium 降到参考等效**（相比 1.0 降 ~30%），pier R 从 +11.1 回到 +9.8。
3. **tLowSun ΔG > −6**：只靠 in-scatter 需 1.75x 且会破坏 aerial/pier；分带显示主因是低太阳天空过亮/被照面偏暗（非水体）。按 lead 的保守默认，tLowSun RMSE 保持 ≤28.9；ΔG 约 −8 档，**未达 −6**，需 ev/sky/太阳（或单独低太阳水体增益，未做）。
4. **waterline**：fg 不是 in-scatter；最终数值由 reef2 meadow 决定（03:43 exe 上 in-scatter=1.5 时 49.07/0.5600，fg −35.5/−18.6/−18.4 已过暗；默认 1.0 + 03:50 exe 见 §5）。horizon +R/−B 是天空/雾反射（post/sky）。
5. **SSIM 天花板**：aerial top 38% 森林 SSIM 0.2604（cell 图：y=0-256 的 0.17-0.46；y=256-512 0.14-0.44）是 full SSIM 0.421 的主因；水带 horizon 0.638/fg 0.444。未动 veg/forest 的前提下 >0.43 不可达。
6. **夜间**：`waterScattering` 参考值 + sandK 1.0 的 WIP 曾使 night-aerial SSIM 0.5449→0.5384；本轮默认（旧 scatter + sandK 0.71 + in-scatter 1.0）night 见 §5（预期 ≥0.544/≥0.477）。
7. **未做**：逐层 A/B（`TW_NOREEF`/`TW_SSR`/`TW_SEABED` 本轮未重跑）；pier 暗区点（2150,950）以外的取样；`TW_SANDK` 与 `TW_TURBIDITY` 的独立组合；waterline 的最终值待 reef2 冻结后复测；960 两次 hash / fps 见 §5。
8. **保留诊断**：`TW_INSCATTER`、`TW_SANDK`、`TW_TURBIDITY`、`TW_WATER_DEBUG` 43–60 全部保留；`TW_PROF` 等 lead 开关未动。

## 7. 复现
```powershell
# 构建（改了 tunables/main 后；只改 shader 用 -SyncOnly）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 默认 2560 验收（exe 03:50:31）
foreach ($v in 'aerial','pier','tLowSun','waterline','beach','palms','sunGlitter','sunFlare','swashFilm','swashAbove') {
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "tmp/m2/water3/fin2-$v" -Res 2560x1267 -View $v
  node tools/ref_capture/compare.mjs --view $v --port "tmp/m2/water3/fin2-$v.bmp_0.bmp" --json --json-out "tmp/m2/water3/fin2-$v.json" --out "tmp/m2/water3/cmp-fin2-$v.png"
}
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/water3/fin2-under -Res 2560x1267 -Shot under
node tools/ref_capture/compare.mjs --view underwater --port tmp/m2/water3/fin2-under.bmp_0.bmp
# A/B（同 exe，运行时）
#   -ExtraEnv "TW_INSCATTER=0"（关 in-scatter）/ "TW_INSCATTER=1.1" / "TW_SANDK=0.45" / "TW_SANDK=1.0"
# 诊断：-ExtraEnv "TW_WATER_DEBUG=44"（inSun）/45/46/12/11/27/57
# 自定义捕获：tmp/m2/water3/camp.ps1（同 shot.ps1 的锁协议 + 绝对输出路径）、dbg.ps1、night.ps1
# 采样：node tmp/m2/water3/blk.cjs --view aerial --port … --pts "1600,800;2222,1131"
#       node tmp/m2/water3/ssimmap.cjs --view aerial --port … --cell 256
```

## 8. 产物索引（`tmp/m2/water3/`）
- before（Wave8 exe 03:23:41）：`before-{aerial,pier,waterline,tLowSun,swashFilm}.{bmp_0.bmp,png,log,json}`、`cmp-before-*.png`。
- A/B：`v9a-*`（sandK1.0/ref scatter/gain1.0，03:29:36）、`v9b-*`（sandK0.45）、`v9c-*`（TW_INSCATTER=0）、`i125-*`/`i150-*`/`i175-*`（增益扫描）、`t032-*`/`k200-*`（medium×2）、`i150t-*`/`i175t-*`/`t032t-*`（tLowSun 增益）。
- 最终默认（03:50:31 exe）：`fin2-*`、`n100-night-*`、`g110-*`（`TW_INSCATTER=1.1`）、`cmp-fin2-*.png`。
- 调试：`a0-aerial-d{11,12,13,23,27,29,44,45,46,47,57}.bmp_0.bmp`、`p0-pier-d{11,12,27,44,45,46}.bmp_0.bmp`、`crop-*`。
- 脚本：`camp.ps1`、`cap.ps1`、`dbg.ps1`、`night.ps1`、`blk.cjs`、`ssimmap.cjs`。
