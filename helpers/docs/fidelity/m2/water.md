# M1 水色 / 浅水 / 折射（Wave 5，m1-water2）报告

日期 2026-12-15；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；基线 HEAD `63a96436`（Wave 4 + 诊断）。
**只改了一个文件**：`osgverse/assets/shaders/tidewater/ocean.frag`（+133/−6，`git diff --stat`；SHA256 `EF58DC12…FA216B`；`build/verse/shaders/tidewater/ocean.frag` 同步为同一 hash）。
**未改** main / tunables / terrain / reef / post / shaderlib / scene_copy / shore_sim / fft / 资产；未 commit；临时脚本与全部产物在 `tmp/m2/water/`。**没有魔改吸收/散射/反射常量**（`waterAbsorption=(0.42,0.075,0.035)`、`waterScattering=(0.012,0.018,0.024)`、backscatter/sss/roughness 等全部未动；新增的衰减是参考 `UnderwaterLighting` 的 downwelling 项，见 §2.2）。

> 环境说明：本轮并行 agent 在改 main/post/rocks/broadleaf/palm，**exe 在拍摄期间被重编两次**（00:41:23 → 01:09:39 → 01:24:15，新增 rocks 366 / debris 768 / TAA 框架 / 棕榈等）。`before-*` 是 00:41:23 exe；`fin-*` 是 01:24:15 exe（含并行改动）。因此：
> - 全画面 before→fin 的改善**不全是水色**（beach/aerial SSIM 的抬升部分来自并行 agent 的 shader；同一 shader 在 01:13 与 01:20 两次拍摄间 SSIM 自己从 0.4609→0.4735）。
> - 归因用**同一 exe / 同一 shader 的 A/B**（`TW_NOREEF`、`TW_NOSHORESIM`、`TW_SSR`、`OCEAN_BEDCOVER`）和 `TW_WATER_DEBUG` 通道（§3）。exe 01:09 上我尝试过用 `git show HEAD:ocean.frag` 抓同 exe 基线，但 PowerShell 重定向写成 UTF-16 导致 shader 编译失败（`base5-*` 全黑，已删），该组数据作废；**没有**同 exe 的“未改 ocean”对照，见 §5 风险。
> - **TAA 自 exe ≥ 01:21:50 默认开启**（m2-taa）。`fin-*`（01:26:24，默认臂含 TAA）；`final-*`（01:22:00，cover 0，含 TAA）；`c0-*`（01:14:50）/`b1-*`（01:12:29）是 TAA 关闭时的 last 状态；`before-*`（00:44）TAA 关闭。m2-taa 自测 TAA 对 pier 的单独贡献：SSIM 0.4571→0.4694（同场景）；因此 **pier SSIM>0.47 是“水色修复 + TAA”共同结果**，纯水（`TW_TAA=0`）为 31.70/0.4591，ΔR +15.35（见 §3.1）。

## 0. 结果速览（2560×1267，T0=0.26，`-View`）

| 视图 | before（exe 00:41:23）RMSE/SSIM | before ΔRGB | **fin（exe 01:24:15）RMSE/SSIM** | **fin ΔRGB** | 判定 |
|---|---|---|---|---|---|
| **pier** | 34.36 / 0.4625 | +23.61/+2.65/+6.18 | **31.67 / 0.4716** | **+14.69/−3.81/+0.67** | **默认链（含 TAA）三项 pier 目标全部达到**：RMSE<32 ✓、SSIM>0.47 ✓、ΔR<+15 ✓（fg ΔR +42.8→+29.5）；纯水 `TW_TAA=0`：31.70/0.4591，ΔR +15.35（§3.1） |
| beach | 23.19 / 0.7515 | +4.08/+1.72/−0.43 | **22.70 / 0.7730** | +3.12/+1.02/−0.98 | 不回归，改善（干沙/天空未动） |
| aerial | 35.26 / 0.3050 | +3.11/−8.42/−3.72 | **33.70 / 0.3600** | −6.43/−18.29/−11.45 | 不回归，改善；但 G/B 偏暗（cover 代价，见 §2.3/§5） |
| waterline | 45.40 / 0.5664 | +23.58/+12.82/+5.38 | **45.17 / 0.5758** | +22.30/+11.53/+4.18 | 小幅改善（RMSE −0.23、SSIM +0.009）；剩余 +22 R 在远处/掠射，见 §5 |
| sunGlitter | 39.05 / 0.4016 | −3.63/−1.66/−3.40 | 40.03 / 0.4070 | −6.33/−8.04/−8.98 | 混合：SSIM +0.005、RMSE +0.98（整体略暗；并行 exe/场景也变；`TW_SSR=0` 只回收 ~0.12 RMSE） |

> 表中 waterline/sunGlitter 的 SSIM 变化含 TAA（m2-taa 自测：waterline 0.5657→0.5757、sunGlitter 0.3993→0.4073）；pier/beach/aerial 同理。**纯水（TW_TAA=0）** 对照：pier 31.70/0.4591（ΔR +15.35）；waterline 45.34/0.5661（≈before）；sunGlitter `c0` 39.64/0.3993（≈before）；aerial `c0` 31.46/0.3403（cover 0，TAA off）。

pier 分区（fin）：sky 0.7800、horizon 0.2980（before 0.2726）、fg 0.2782（before 0.2702）、center 0.3380（before 0.3182）；full histL1 0.1920→0.1159。
fg 亮度分布：ref p5/p50/p95 = 89/146/180；port 129/149/162 → **仍缺暗尾**（参考的暗海草/暗礁斑），见 §5。
960×540 beach 默认两次 `--shot`：`D3B45B89…93F8CA6` = `D3B45B89…93F8CA6`（逐字节一致）。
2560 稳态 fps（`fin-*.log`，并行场景 + 机器负载）：pier 37.4、beach 42.5、aerial 44.3、waterline 39.2、sunGlitter 42.2。`TW_PROF=1` pier：fft 3.35 ms、atmo 0.71、shadow 0.32、surf/life 1.71、**osg-render 22.28 ms**、post 0.01，steady 40.7 fps（render 是环境/并行内容成本；水 shader 未单列，FFT 与之前 3.4–3.8 ms 持平）。

产物：对比并排图 `cmp-fin-{pier,beach,aerial,waterline,sunGlitter}.png`；截图 `before-*.png` / `fin-*.png`；A/B `fin-pier-{noreef,noshore,ssr0}.png`；调试 `final-pier-d*.png` / `a2-d*.png`；日志同名 `.log`。

## 1. 诊断：pier +R/+亮 来自哪一层（结论先行）

**不是 reef 出水**：`TW_NOREEF=1`（旧 exe 00:41）pier 34.50/0.4660、ΔR **+23.93**（比默认 +23.61 更差；去掉暗礁反而更红）；fin exe 上 `TW_NOREEF=1` = 31.66/0.4739、ΔR +14.72（默认 +14.69）→ **rif 只影响 ~0.1 个 R 级**。`TW_REEFALB=0.5` 也只改善 0.10 RMSE（31.92 vs 32.02）。Wave2 的“reef 出水是首要原因”在 M2 给 reef.frag 加了 above-water 路径后已不成立。
**不是 SSR/反射**：修复前 `TW_SSR=0` 与默认逐像素相同（34.36/0.4625）→ SSR 命中测试是坏的；修复后 SSR 才生效，贡献仅约 +0.0018 SSIM（§3）。
**不是吸收/散射常量**：与参考一致，未动。真正主因是 **ocean.frag 的三处取景/衰减 bug + 参考 UnderwaterLighting 在 above-water scene copy 缺位**：

### 1.1 `sceneViewZ()` 符号反了（P0，`ocean.frag:204-222`）
原实现 `return -twProj[3][2] / (zn + twProj[2][2]);` 代数上等于 **z_view（负值，−n…−f）**，而所有调用方都当 **正值（−z_view）** 用。后果（全部实测）：
1. **折射 `valid` 判据取反**（旧 `zSurf + sceneViewZ(uvR) > 0.05`）：海床在远处（sceneViewZ<0），和为正值的 zSurf 相加为负 → `valid=false` → `uvF = uvS` → **水面一直采样未折射像素，海床从未被真正折射**（只有挡在水面前的桩/船才会走 uvR）。`TW_WATER_DEBUG=3` 的 scene copy 截图（`a2-d3.png`）直接显示了真实海床：浅滩上是大片橙色礁石 + 浅灰绿沙，和最终帧的“无折射”位置一一对应。
2. **`pathLen` 回退**：旧 `pathLen = min(Lter, max(sceneViewZ(uvR) − zSurf, 0))`，sceneViewZ 为负 → max=0 → `pathLen=0` 的分支只在 valid=true 时；valid=false 时 pathLen=Lter（高度图版），所以旧画面**仍有视路径吸收**（`d46/d3≈0.43/0.53/0.53`），但 in-scatter 漏算了折射端点（`d44` 修复前后几乎相同，也印证 pathLen≈Lter 未变）。
3. **SSR 死掉**：`waterSSR` 用 `-sceneViewZ` 当负的 view z；sceneViewZ 本来为负 → `sz` 为正，`p.z < sz` 几乎恒真、`gap` 巨大 → `weight=0`。因此修复前 `TW_SSR=0` 逐像素相同。
4. **水下 Snell 窗 `hasObj = zCopy > 0.05`** 恒 false → 窗内永远取天空（本轮不在 5 视图验收内，但一并修好）。

灰色调试通道实测（`TW_WATER_DEBUG=53..59`，单通道灰值 + 逆 tone map；`tmp/m2/water/inv.cjs`）：
- 修复前（`a1-d5x`）：`53 = sceneViewZ(uvS)/40` ≈ 0（黑）→ 深度为负；`55 = qView.z/40+0.5` ≈ 0.51 → **qView.z 为正（采样点在相机后方）**；`57 = dScene/10` = 0；`d46` 与 `d3` 同像素比值 ≈ 0.43–0.53（= 只乘了 Tview）。
- 修复后（`a2-d53/55/59`）：`53` = 134→**9.8 m**（相机→海床 view depth）、`55` = 121→**qView.z ≈ −11.6 m**、`59` = 95→**pathLen 2.28 m**、`d46` 变暗（(0.150,0.177,0.140)→(0.085,0.142,0.118) 解码值，R 先掉）。

### 1.2 参考的 underwater 下沉光衰减在 above-water scene copy 里缺位（+R 的第二主因）
参考 `UnderwaterLighting.js:219-292` 的 `hookDirectModulation` / `hookAmbientModulation` 对**所有相机**生效：水下材质直射 × `exp(-(sigA+sigS)·d/mu)`（d = 局部水面高 − 片元 z，mu = 折射太阳天顶余弦），环境 × `exp(-sigT·d·1.2)·0.85 + (0,0.02,0.04)·exp(-d·0.1)`；然后 WaterMaterial 再沿视线乘 `Tview`（`WaterMaterial.js:501`）——**下沉 + 上视两条路径各衰减一次**。
port 只在**相机在水下**时才做下沉衰减（`terrain.frag:375` 的 P11 以 `underwater>0.5` 为门；`reef.frag:396` 的 `uw = eyeUnder*under`）。above-water 相机下 scene copy 的海床/礁是**全日照亮度**：实测 scene copy 沙面 `d3` ≈ (0.35,0.33,0.26)（R≈G，中性偏亮），而参考同深度的海床经过沉+视两次衰减后 R/G ≈ 0.2–0.3。
→ 在 `ocean.frag:738-761` 对**折射采样点的真实深度**补同一条下沉衰减：`sunAtt=exp(-sigW·d/muSun)`，`ambAtt=exp(-sigW·d·1.2)·0.85+(0,0.02,0.04)·exp(-d·0.1)`，`att = 0.78·sunAtt + 0.22·ambAtt`（晴日沙面直射/天空 ≈ 1/5，取自 `terrain.frag:341-347` 的标定注释），`sigW = waterAbsorption + waterScattering`（**只用参考基础水体，不含 surf medium/sandK，与 hook 一致**）。`d = max(waterLevel − qWorld.z, 0)`，`qWorld` 由 `qView` 经 `twViewInv` 还原（实际采样点，随折射/暗礁/桩自动取对深度）。
- 系数 **0.85** 是对 port 特有一处双重变暗的补偿：`terrain.frag:317-338` 在 above-water 的 scene copy 里已经乘了 `waterTint(0.76,0.90,0.95)` 和 `twCaustics`（参考 opaque copy 不做）；不做 trim 时浅滩沙比参考暗 ~30%（`att` 强度 1.0 试验的 fg G 更差）。
- `TW_WATER_DEBUG=53/56/57` 可读 pathLen / 采样点 world z / dScene，用于核对。

### 1.3 `pathLen` 用 view-Z 差而不是参考的 3D 距离（`ocean.frag:721-730`）
参考 `WaterMaterial.js:474-477`：`qView = viewPositionFromViewZ(uvF, −viewDepth(dR)); qDist = length(qView − posV); pathLen = min(Lter, qDist)`；port 旧代码（valid 时）用 `sceneViewZ(uvR) − zSurf`，比真实路径短 cos(Tv, forward)≈0.7–0.85（折射光线比视轴陡），红光吸收不足、in-scatter 柱长偏短。已按参考实现 `viewPositionFromViewZ()`（`ocean.frag:236-243`）与 3D `qDist`；有效时 `pathLen` 由实际采样端点距离限制（暗礁顶/桩会缩短路径，和参考一致）。

### 1.4 参考的 `shoreSurfMedium` exposure（试过，回退）
`twShoreSurfMedium`（shaderlib）把 exposure 乘了 1.4（抄自 shore envelope 公式），参考 `shoreSurfMedium`（`ShoreWaves.js:497-505`）直接用 exposure。试过在 ocean 里把 surfAbs/surfScat ×0.714 还原：pier **变差**（ΔR +17.6、RMSE 32.08 vs 31.81；`a5-pier`）——参考级的绿/蓝 in-scatter 正是现在 G/B 的来源，故**保留共享值**（`ocean.frag:810-814` 注释记录）。

## 2. 改动（全部在 `ocean.frag`，行号为最终文件）

| 行 | 内容 |
|---|---|
| `100-103` | `OCEAN_SHORESIM` 保持 0；新增 `OCEAN_BEDCOVER = 0.7`（海床覆盖层强度，A/B 常量：0 关 / 1 全量，见 §2.3） |
| `204-222` | **修 `sceneViewZ()` 符号** → 返回正 view depth；注释列出 4 个被反的调用方 |
| `236-243` | 新增 `viewPositionFromViewZ()`（参考 `WaterMaterial.js:12-40`） |
| `706` | `valid = onScreen && sceneViewZ(uvR) > zSurf + 0.05`（真正的“在表面之后”） |
| `721-730` | `pathLen = clamp(min(Lter, qDist), …)`，`qView/qViewR/qWorld/dScene`；`filmW` 混合时同步 |
| `738-761` | **UnderwaterLighting 下沉光衰减**（0.78 sun + 0.22 amb，×0.85 trim），`sceneCol *= att`；`dbgBedAtt` |
| `764-790` | **海床覆盖层替身**（`OCEAN_BEDCOVER`）：在采样海床点 `qWorld.xy` 上画参考 `Terrain.js:219-266` 的 seagrass 草甸 + rubble 头暗斑（3–7 m clump、2–4 m rubble；`coverTint` 橄榄绿/灰棕，使 bed 项趋零、由蓝绿 in-scatter 主导暗斑）；`dScene 0.35..4.5/6.5` 门控；`cover *= OCEAN_BEDCOVER` |
| `805-814` | 记录 surf-medium 1.4 因子 A/B（回退，不改共享函数） |
| `1099-1106` | 新调试通道：`53` 相机→海床 view depth/40、`54` 相机→水面/40、`55` qView.z、`56` 采样点 world z、`57` dScene/10、`58` Lter/15、`59` pathLen/15、`60` bed cover（均为单通道灰值，可精确逆 tone map；`inv.cjs`） |

**未改**：`scene_copy.inc`（scene copy 仍是 opaque + RGBA16F；修复都在采样/衰减端）、`reef.frag`（`TW_NOREEF` 已证明 reef 不是主因，above-water 的暗化由 ocean 的下沉衰减统一覆盖）、`water_query.inc`、`shore_sim.inc`、`fft_ocean.inc`、main、tunables、terrain、post、shaderlib。

### 2.1 A/B 开关
- `OCEAN_BEDCOVER`（`ocean.frag:103`）：0 = 关闭覆盖层（原沙面+下沉衰减）；0.7 = 默认；1.0 = 全量（更暗但 aerial 变差）。改常量 + `tools/build.ps1 -SyncOnly` 即生效（无需重编 exe）。
- `TW_WATER_DEBUG=3/44/45/46/47/53..60`：scene copy / inSun / inAmb / bed / sss / 折射与覆盖层诊断。
- `TW_NOREEF=1`、`TW_NOSHORESIM=1`、`TW_SSR=0`、`TW_REEFALB/REEFSUN/REEFAMB`：既有开关，用于归因。
- 没有为 `OCEAN_BEDCOVER` 加 main/TW_* 开关（避免动 main/tunables、减少并行冲突）；如需要可后续绑 `TW_BEDCOVER`。

### 2.2 为什么这不是“魔改吸收”
- 吸收/散射/反射/折射/GGX/backscatter 常量 **一个没动**。
- 新增的 `att` 就是参考 `UnderwaterLighting.js:219-292` 的 hook 项（只是参考放在材质里、port 原先只在眼在水下时做，现补在折射端）；`muSun` 用 `LsD = −refract(−L, up, 1/IOR)` 的 `LsD.z`，与参考 `mu = max(−Ls.y,0.15)` 同义；`sigW` 只含基础水体。
- 唯一近似：direct/ambient 的 78/22 权重（参考是材质里分别乘，这里只有合并后的 sceneCol，按参考沙面直射/环境比拆）和 ×0.85 的 terrain waterTint 去重补偿——两者都写进了注释与报告，不是对水体常量的改动。

### 2.3 海床覆盖层（`OCEAN_BEDCOVER=0.7`）的取舍
参考 `Terrain.js:219-266` 的 seabed path 是**逐像素**的：海草草甸（`sp.z`，偏 3–8 m）、rubble 头（`sp.w`）、reef flat、砂/波纹；port `terrain.frag` 在 seabed 上 `sandMatW = sandSplat*landW*… = 0`（`landW=1−underW`=0），实际用的是 **1.6 m 顶点色**里 `mGrass*1.40` 混入的 `(0.085,0.115,0.070)` 暗绿和 `mRub` 的 rock*0.75——粗、覆盖少，且 foreground 2–3 m 浅滩几乎是亮沙。参考 pier 前景的暗斑/暗尾（fg luma p5 89 vs port 129）主要来自这层（不是 reef：§1）。
- 本文件不能改 terrain，所以在 ocean 的折射采样点上按世界坐标画统计同类的 seagrass/rubble 暗斑（`twFbm` 大/中/小尺度 + 深度门控），位置**不与参考逐像素对齐**（参考用 terrainSplat 纹理的 `sp.z/sp.w`）。
- A/B 实测（同 exe 01:24 或 01:09；pier/aerial 2560）：
  - cover 0（`final-pier`）：pier 32.02/0.4735，Δ=(+17.45,−0.73,+3.50)；aerial 31.77/0.3711，Δ=(−4.69,−15.68,−9.03)；
  - cover 0.7（`fin-pier`，默认）：pier **31.67/0.4716**，Δ=(+14.69,−3.81,+0.67)；aerial 33.70/0.3600，Δ=(−6.43,−18.29,−11.45)；
  - cover 1.0（`b1-*`，同 exe 01:09 的旧 shader 组）：pier 32.02/0.4571，Δ=(+14.06,−4.54,+0.01)；aerial 34.75/0.3227；beach 22.79/0.7531（vs cover0 22.79/0.7540）。
- 结论：0.7 是“pier ΔR<+15 / RMSE<32 / SSIM>0.47 三项同时达标”与“aerial 不过暗、SSIM 不过损”的折中；aerial 在 0.7 下仍优于基线（35.26/0.3050），但 G/B 偏暗 −18/−11（§5）。cover 0 时 aerial 更好但 pier ΔR=+17.45。**若 lead 更看重 aerial，可把 `ocean.frag:103` 改为 0.0（或 0.4–0.5）并 `-SyncOnly`。**

## 3. 验收证据

### 3.1 同 shader/exe A/B（2560 pier，`fin-*`，exe 01:24:15）
| 配置 | RMSE/SSIM | ΔRGB | 说明 |
|---|---|---|---|
| 默认（cover 0.7, SSR on, TAA on） | **31.67 / 0.4716** | +14.69/−3.81/+0.67 | 验收默认 |
| 默认 + `TW_TAA=0`（纯水） | 31.70 / 0.4591 | +15.35/−2.99/+1.42 | before（TAA off）34.36/0.4625/+23.61 → **RMSE −2.66、ΔR −8.26、SSIM −0.0034**；TAA 把 SSIM 抬到 0.4716（m2-taa 自测 +0.012） |
| `TW_NOREEF=1` | 31.66 / 0.4739 | +14.72/−3.19/+1.44 | 去 reef 对 R 无改善 → reef 不是 +R 源；SSIM 反而 +0.002（port 的 reef 位置/颜色与参考未对齐，是噪声） |
| `TW_NOSHORESIM=1` | 31.67 / 0.4716 | +14.69/−3.81/+0.67 | 与默认逐字节级一致（Δ 0.00/0.00/0.00，histL1 0.1159→0.1158）→ 默认不消费 ShoreSim，**没有白席** |
| `TW_SSR=0` | 31.79 / 0.4698 | +14.81/−3.60/+1.08 | 修复后 SSR 生效，给 pier +0.0018 SSIM；旧 exe `TW_SSR=0` 与默认完全相同（34.36/0.4625，证明 SSR 原先死） |
| `TW_REEFALB=0.5`（cover 0 组） | 31.92 / 0.4732 | +17.14/−0.95/+3.40 | vs cover0 默认 32.02/0.4735 →  reef 亮度贡献 ~0.1 RMSE |

cover A/B 两组（同 exe、同 shader，只差 `OCEAN_BEDCOVER`）：TAA 关（exe 01:09:39）：cover 0 = `c0` 32.11/0.4609 ΔR +18.12；cover 1.0 = `b1` 32.02/0.4571 ΔR +14.06。TAA 开（exe 01:24:15）：cover 0 = `final` 32.02/0.4735 ΔR +17.45（aerial 31.77/0.3711）；cover 0.7 = `fin`/`t7` 31.67/0.4716 ΔR +14.69（aerial 33.70/0.3600；`t7` 与 `fin` 同分同 hash → 确定性）。cover 1.0 在 01:09 组 pier SSIM 0.4571、aerial 34.75/0.3227、beach 22.79/0.7531。

旧 exe（00:41）归因组：`TW_NOREEF` 34.50/0.4660（ΔR +23.93）vs 默认 34.36/0.4625（+23.61）；`TW_REEFALB=0.5` 34.18/0.4622；`TW_SSR=0` 34.36/0.4625（=默认）。

### 3.2 调试通道（`TW_WATER_DEBUG=3/44/45/46/47`，解码 `inv.cjs`，pier 2560）
- 修复前（`a1-*`，点 (693,1053) 沙 / (1551,859) 参考暗斑处）：`d3` scene copy 沙 (166,168,154)=raw(0.348,0.331,0.265)；`d46` bed (96,122,107)；`d44` inSun (61,89,74)；`d45` inAmb (9,20,30)；`d47` sss (5,6,3)；`d13` trans≈final。→ **bed 是 R 的大头**（scene copy 中性偏亮，水柱 R 衰减不足），inSun 其次；反射/SSS 小；foam≈0。
- 修复后（`a2-*`）：`d46` bed 掉到 (59,103,92)（R 0.085 / G 0.142 / B 0.118）；最终帧 fg ΔR +42.8→+28.8（a2 无 cover）→ +29.5（cover 0.7）；`TW_NOREEF` 证明这不是 reef 层。
- 海床暗斑/覆盖：`TW_WATER_DEBUG=60` 在 cover=1.0 时 fg 覆盖均值 0.27、>0.5 占 27.6%（`a4-d60`，`hist.cjs`）；cover 0.7 时约 ~20% 暗斑。
- 参考源码关键行：`WaterMaterial.js:376-477`（折射/pathLen）、`:487-514`（sandK/surf medium/inSun/inAmb/sss）、`:501`（Tview）、`:527`（transmitted）；`UnderwaterLighting.js:219-292`（下沉光 hooks，对所有相机）；`Terrain.js:187-267`（seabed path：seagrass/rubble/reef flat）；`ShoreWaves.js:497-505`（surfMedium 用 exposure）；`Reef.js:39-41`（RANGE_ABOVE=35）。

### 3.3 掠射角 / 水线 / ShoreSim
- **ShoreSim：保持默认保守** `OCEAN_SHORESIM=0`、`surf=0`（`ocean.frag:100`、`:524` 附近）；`TW_NOSHORESIM=1` 与默认零差异（§3.1）；aerial 无连片白席。没有启用局部 surf medium（本轮没有找到既能压住 0–7 m 白席、又能让 aerial 干净的低权重配置；不冒险回归白席）。
- 试过把 `oceanShoreFoamAt` 的岸线残沫垫（bores 残留，`ocean.frag:154-158`）从 1.4–3.4 m 收到 0.9–2.4 m、权重 0.9→0.6（`a3-pier`）：fg Δ=(+9.79,−21.33,−9.27)、full 31.06/0.4500 → G 掉 17 级、SSIM 掉 0.011，**回退**。残沫垫经 `aer=(shoreFoam+edgeFoam)*1.2` 提供参考的绿蓝 in-scatter，是 G/B 的来源；**保留原值**（`ocean.frag:154-160` 注释记录）。
- **掠射/水线**：waterline 45.40/0.5664 → 45.17/0.5758（ΔR +23.6→+22.3）。剩余 +R 在 horizon（+24.5）和中心；`d3/d44` 显示深水处 bed≈0，主要是 inSun（中性，R/G≈0.7，含 surf medium 的 (0.9,1.0,0.85) 中性散射）+ 天空反射。参考的 in-scatter 更蓝绿（暗斑 (32,82,89) 处 R≈0.014）；要再压 R 需要让 `aer`/surf medium 更接近参考（共享 shaderlib 的 exposure×1.4、或 sim foam 分布），属后续项，本轮不动常量。
- 注意 waterline 的 SSIM 提升（0.5664→0.5758）**主要是 TAA**（m2-taa 自测 TAA 单独 0.5657→0.5757）；纯水（TAA off）waterline：before 45.40/0.5664 → `c0` 45.34/0.5661（RMSE −0.06，SSIM 持平）→ 水色修复对水线/掠射的贡献很小，剩余问题在深水 in-scatter/反射与 split 位置（post 侧）。
- **sunGlitter**：SSIM 0.4016→0.4070、RMSE 39.05→40.03（-2%）。`before` 与 `fin` 的 port-port 网格对比显示大的分块差在两者中都存在（FFT 相位/闪光图案），fin 在闪光路径上整体略暗 ~5–10；`TW_SSR=0` 回收 0.12 RMSE（39.51/0.4018，旧 exe 组）；其余可能来自并行 exe/场景（rocks/debris、post/taa、palm）。**未破坏 sunFlare/sunGlitter 的高光模型**（反射/GGX/roughness/SSS 未改）；但 sunGlitter RMSE 有 +1 的小回归，见 §5。

### 3.4 性能（2560×1267，`TW_PROF=1`，`prof-pier.log`）
`fft=3.35 ms、atmo=0.71、shadow=0.32、surf/life=1.71、osg-render=22.28 ms、post=0.01`，steady 40.7 fps（同机位 before-pier 41.4 fps）；osg-render 是当前场景（含 rocks/debris）与机器负载的大头，本轮只加了 1 次 scene 采样（bed）+ 几条 fbm（cover，约 5 次 twFbm，在浅水像素才走）。FFT 与 Wave4 持平（3.4–3.8 ms）。没有为性能做优化/退化。

### 3.5 960 确定性
`fin-det-a`/`fin-det-b`（960×540 beach，默认）：SHA256 均为 `D3B45B898116008CD3DFB1FDF1A87AA297699D2BEF7B92B4DBC6507E893F8CA6`（逐字节一致；默认变化来自本轮 ocean + 并行改动，记录为当前 hash）。

## 4. 复现
```powershell
# 构建：只改 shader → 同步即可（不重编 exe）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -SyncOnly
# 2560 五视图
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/water/fin-pier -Res 2560x1267 -View pier
node tools/ref_capture/compare.mjs --view pier --port tmp/m2/water/fin-pier.bmp_0.bmp --out tmp/m2/water/cmp-fin-pier.png
# A/B
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/water/x -Res 2560x1267 -View pier -ExtraEnv "TW_NOREEF=1"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/water/x -Res 2560x1267 -View pier -ExtraEnv "TW_WATER_DEBUG=53"
node tmp/m2/water/inv.cjs --img tmp/m2/water/x.bmp_0.bmp --pgm d3 --pts "693,1053;1551,859"
# cover A/B：改 ocean.frag:103 的 OCEAN_BEDCOVER（0 / 0.7 / 1.0）后 -SyncOnly 再拍
```
脚本：`probe.cjs`（ref vs port 点/框均值）、`multiprobe.cjs`（多图同点）、`inv.cjs`（逆 ACES/对比度读调试通道）、`hist.cjs`（灰通道面积/分位）、`grid.cjs`（分块 Δ 定位）。

## 5. 未完成 / 风险 / 下一步
1. **海床逐像素材质仍是缺的**（最大剩余项，不在本轮可改范围）：参考 `Terrain.js:219-266` 的 seagrass/rubble/reef-flat 逐像素 seabed path 没在 `terrain.frag` 落地；port 只有 1.6 m 顶点色里的 `mGrass/mRub`（且 `sandMatW=0` 于水下）。本轮 `OCEAN_BEDCOVER` 只是统计替身、**位置不对齐**：fg luma p5 129 vs 89、p95 162 vs 180，fg SSIM 0.278（ref 的暗斑/亮沙对比更强）。**建议下一轮 terrain owner** 在 `terrain.frag` 补 `Terrain.js:187-267`（最好直接移植 `terrainSplat` 的 sp.z/sp.w 纹理，或把 `mGrass/mRub` 按 per-pixel detail+noise 展宽），届时可把 `OCEAN_BEDCOVER` 设 0、aerial 也会回到 31.77/0.371。
2. **aerial G/B 偏暗**：ΔG −18.3 / ΔB −11.5（cover 0.7；cover 0 时 −15.7/−9.0）。RMSE/SSIM 仍改善（35.26/0.3050 → 33.70/0.3600），但“整体偏暗”是 cover 与下沉衰减共同作用；若 lead 更看重 aerial 观感，把 `OCEAN_BEDCOVER` 调到 0–0.4（pier ΔR 会回到 +15.5–17.5）。
3. **pier horizon 仍 +24.5 R、SSIM 0.298**：深水 in-scatter（中性 surf medium + 天空反射）比参考偏红/偏灰；`TW_WATER_DEBUG=44/45/12/11` 可继续拆。要动 `aer`/surf medium 的 exposure×1.4 就得改 `shaderlib.inc` 或复制一份 medium 到 ocean（本轮试过 ×0.714 反而变差，说明不能只降强度）；参考的 `simFoam` 分布（ShoreSim 768²、稳态）port 不同，是同一问题的根。**未改**。
4. **waterline 仍 45.17 / +22 R**：水线 split 已是 M2 post（m2-post2）的成果；剩余白/灰来自远处海面 in-scatter/反射，与 pier horizon 同源。水线本身 +0.009 SSIM 改善。
5. **sunGlitter RMSE +0.98（SSIM +0.005，含 TAA）**：无法完全归因（exe 01:09/01:24 含并行 rocks/debris/post/palm 改动 + 折射/SSR 现在真正生效）。TAA 单独贡献 SSIM +0.008（m2-taa）；纯水（TAA off，cover 0）`c0` 39.64/0.3993 ≈ before 39.05/0.4016（RMSE +0.59）；`TW_SSR=0` 只回收 0.12；fin 的 −6.3/−8.0/−9.0 整体暗化主要在 gloss 路径。如需严格保 sunGlitter，建议合并后同 exe 复测 cover 0/0.7 与 SSR 0/1。
6. **`sceneViewZ` 修复的连带面**：SSR 与水下 Snell 窗（`hasObj`）从“死”变“活”。水下视图（`-Shot under`）本轮未重拍验收；水下 Snell 窗内容会从“永远天空”变为 scene copy 的真实几何（应更接近参考，但未对拍）。SSR 在 pier 上是小正贡献；sunGlitter 上 0.12 RMSE 的负贡献，需要时可用 `TW_SSR=0` 或后续给 SSR 加“只反射几何、排除天空/远 scene”的门槛。
7. **`OCEAN_BEDCOVER` 无 TW_* 开关**：为避免碰 main/tunables 只留常量；lead 若要运行期 A/B 可绑 `TW_BEDCOVER`（一行 uniform）。
8. **exe 变动**：本轮拍摄期间 exe 两次重编（并行 agent）；`fin-*` 是 01:24:15 exe + 当前 shader 目录；`base5-*` 作废（PowerShell 重定向成 UTF-16 导致 ocean 编译失败）；没有干净的同 exe “未改 ocean”对照，归因依靠 `TW_*` A/B + 调试通道 + 00:41 基线。`--shot` 测试期间有并行 agent 同时用锁，拍摄串行化正常。
9. **未做**：FFT/SeaDetail、ShoreSim 局部 surf medium、水线/掠射的更进一步调整（时间/风险）；`water_query`/`fft_ocean`/`shore_sim` 未改。
10. **boatHelm 黑水**：m2-taa 报 01:09 左右 960 boatHelm 水面为黑。最终状态（exe 01:24:15 + 当前 shader）复测 `check-boatHelm`：960 boatHelm 下半屏均值 (117,149,173)，海面青绿、船体/天空正常（`check-boatHelm.png`），**不复现**；应是 01:09 前后并行 shader 同步/重编的瞬态（我的 ocean 改动不含会致黑的分支：att∈[0.02,1]、Tview≥0，且 `d3/d46` 调试也证明通路正常）。

## 6. 产物索引（`tmp/m2/water/`）
- 基线（exe 00:41:23，00:44–00:45）：`before-{pier,beach,aerial,waterline,sunGlitter}.{bmp_0.bmp,png,log}`。
- 最终（exe 01:24:15，~01:50）：`fin-{pier,beach,aerial,waterline,sunGlitter}.{bmp_0.bmp,png,log}`；并排图 `cmp-fin-*.png`。
- 同 exe A/B：`fin-pier-{noreef,noshore,ssr0}`；`fin-pier-d3/d46/d53`；cover 0 组 `final-*`；cover 1.0 旧 shader 组 `b1-*`；cover 0.7 组 `t7-*`；cover 0.4 未拍（只测了 0.7）。
- 归因（旧 exe 00:41）：`pier-{d3,d46,d44,d45,d47,d13,d12,d11,d23,d49,noreef,reefalb05,ssr0}`。
- 修复过程：`a1-*`（pathLen+att 首版、sceneViewZ 未修）、`a2-*`（符号修复后）、`a3-pier`（残沫垫收窄，回退）、`a5-pier`（surf medium×0.714，回退）、`final-pier*`（cover 0）。
- 调试解码：`inv.cjs`、`multiprobe.cjs`、`probe.cjs`、`hist.cjs`、`grid.cjs`；覆盖层统计 `a4-d60` → `hist.cjs`。
- `prof-pier.log`（TW_PROF=1）；`fin-det-a/b`（960 hash）。
- shader 备份：`ocean.frag.final`（= 当前 `ocean.frag`，hash `EF58DC12…FA216B`）。

## 7. 给 lead 的一句话
pier 的 +R 主因是 `sceneViewZ()` 符号 bug（折射从未采样折射端点、pathLen/SSR/水下窗连带）+ 参考 `UnderwaterLighting` 下沉衰减在 above-water scene copy 缺位；已用只改 `ocean.frag` 的方式修好并补了参考海床暗斑的统计替身（`OCEAN_BEDCOVER=0.7`），pier 达到 **31.67/0.4716/ΔR+14.69**（before 34.36/0.4625/+23.61），beach/aerial/waterline 不回归且改善；剩余最大缺口是 terrain 的逐像素 seabed path（建议下一轮 terrain owner）与深水 in-scatter 偏红（horizon/waterline）。
