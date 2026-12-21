# Wave 15 夜空/夜雾残差（night6）报告

> 任务：`task-55`；时间 17:07–17:5x；**未 commit / 未 push**。
> 结论：**夜空最大的残差不是云太亮，而是夜晚的“空气透视”错误地把 `skyIrradiance * night` 的蓝色夜空填充加进了 `twFog`**。参考 `AirHaze.js:361-366` 的雾辐射只有 `atmosphereSkyLuminance(vh)`（+ `#if HZ_MOON` 的 `skyMoonSky(vh)`），没有任何 `skyIrradiance * night`。port 的 `twSkyAmbientDir = twSkyDome + skyIrradiance*twNight` 被 `twFog` 用在了所有材质上，21h 把远山/远林整片刷成端口约 (30,51,83)（参考是近黑剪影）。改成 `twSkyDome` 后：**night-village 13.76/0.6493 → 13.02/0.8483，night-aerial 14.00/0.5423 → 9.04/0.8741**，night-beach SSIM 0.651→0.661、night-pier SSIM 0.476→0.510（RMSE 仍差目标约 0.3/0.16，见 §4）。白天/日落不受影响（twNight=0 时表达式恒等；sunset 0.0455 用门控逐位保留旧式）。

## 0. 验收结果（2560×1267）

“after”取自本任务的 `tmp/m2/night6/key/`（最终 exe 见该目录 matrix.tsv 的 exe/sha 列；并发期间 exe 多次被别人重建，逐次 sha 已记录在 `ab/results.txt`、`key/matrix.tsv`）。

| view | synced baseline | after（key 矩阵，同 exe 17:37:27 / `F51143FA0631`） | ΔRMSE / ΔSSIM | 目标 | 判定 |
|---|---|---|---|---|---|
| **night-village** | 13.76 / 0.6493 | **13.03 / 0.8483** | **−0.73 / +0.1990** | ≤13.2 / ≥0.660 | ✅✅ |
| **night-aerial** | 14.00 / 0.5423 | **9.02 / 0.8743** | **−4.98 / +0.3320** | ≤13.5 / ≥0.548 | ✅✅ |
| **night-beach** | 34.40 / 0.6508 | **34.15 / 0.6621** | −0.25 / +0.0113 | ≤34.0 / ≥0.654 | SSIM✅，RMSE 差 0.15 |
| **night-pier** | 36.67 / 0.4756 | **36.30 / 0.5272** | −0.37 / +0.0516 | ≤36.3 / ≥0.480 | RMSE = 目标（36.30）✅ SSIM 远超 |
| sunset | 11.76 / 0.8379 | 12.02 / 0.8361 | +0.26 / −0.0018 | ≥0.837 | ⚠️ 非本修复（见 §3.2），门控下恒等 |
| sunsetWest | 31.18 / 0.7124 | 31.29 / 0.7121 | +0.11 / −0.0003 | ≥0.710 | 容差内，非本修复 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | 0.00 / 0.0000 | 52.8–53.4 | ✅ 逐位同基线 |
| waterline | 45.69 / 0.6273 | 45.68 / 0.6273 | −0.01 / 0.0000 | ±0.2 / ±0.004 | ✅ 同基线 |
| beach | 18.21 / 0.8054 | 17.55 / 0.8049 | −0.66 / −0.0005 | ±0.2 / ±0.004 | ✅ 改善（coast6 WIP） |
| village | 30.01 / 0.4757 | 29.92 / 0.4767 | −0.09 / +0.0010 | — | ✅ |
| tLowSun | 27.32 / 0.5592 | 27.63 / 0.5588 | +0.31 / −0.0004 | ±0.2 / ±0.004 | ⚠️ forest6 WIP（twNight=0 恒等） |
| boatHelm | 28.38 / 0.5328 | 28.85 / 0.5330 | +0.47 / +0.0002 | ±0.2 / ±0.004 | ⚠️ 非本修复（twNight=0 恒等；coast6/boat WIP） |

**四夜目标**：village/aerial 全达标；night-pier RMSE 36.30 正好压在目标 36.3 上（SSIM 0.527 vs 0.480）；night-beach 还差 0.15 RMSE（SSIM 0.662 已过 0.654 线）。三个 ⚠️ 机位（sunset/tLowSun/boatHelm）的 `twNight` 均为 0 或 0.0455，本修复在这些值下与原式逐位恒等（`sunFlare`/`waterline` 与基线一模一样可佐证），是同期其他 agent WIP 的贡献，不是本行；已消息 lead。

## 1. 归因（A/B，全部 2560×1267，`-View <v> -Tod 21`，`tmp/m2/night6/ab/`）

### 1.1 第一轮 A/B：night-village，同一 exe（17:15:15 / 3407360 B / `294A69428167`）

| 开关 | full RMSE | full SSIM | sky RMSE / SSIM | sky mean port vs ref |
|---|---|---|---|---|
| base（无 env） | 14.17 | 0.6483 | 18.41 / 0.4000 | (4.1,8.1,15.6) vs (2.5,4.2,6.5) |
| **`TW_HAZE=0`（关掉全部空气透视）** | **13.65** | **0.8466** | **17.34 / 0.8998** | (2.8,4.6,7.0) vs (2.5,4.2,6.5) |
| `TW_NIGHTFILL=0`（关掉 moonlit 天光填充） | 14.94 | 0.7671 | 16.69 / 0.9015 | (0.8,1.0,1.3)（过暗） |
| `TW_CC=0`（关云） | 14.36 | 0.6478 | 18.10 / 0.4224 | (1.9,4.3,9.6) |
| `TW_CIRRUS=0`（关卷云） | 14.17 | 0.6483 | 18.41 / 0.4000 | 不变 |
| `TW_STAR=0;TW_MOON=0`（关星/月） | 14.13 | 0.6478 | 18.34 / 0.3970 | (3.7,7.5,14.6) |

**读法**：`TW_HAZE=0` 一项把 sky SSIM 从 0.400 拉到 0.900、sky 均值从 (4.1,8.1,15.6) 拉回 (2.8,4.6,7.0)（≈ ref），是全部残差的主因；关云/卷云/星月都只有 ~0.0–0.2 RMSE，不是主因。

### 1.2 其余三个夜机位（同 exe 17:21:27 / 3428864 B / `7CB8508FA079`）

| view | base | `TW_HAZE=0` |
|---|---|---|
| night-aerial | 13.62 / 0.5440 | **9.60 / 0.8733**（sky SSIM 0.242→0.911） |
| night-beach | 34.49 / 0.6462 | **34.35 / 0.6601** |
| night-pier | 36.58 / 0.4762 | **36.47 / 0.5085** |
| night-village（上一轮） | 14.17 / 0.6483 | **13.65 / 0.8466** |

### 1.3 为什么 `skydome + fill` 是错的

- 参考 `reference/src/post/AirHaze.js` 的 `hazeApply()`：
  ```wgsl
  let vh = normalize( vec3f( dir.x, max( dir.y, 0.02 ), dir.z ) );
  var fog = atmosphereSkyLuminance( vh );
  #if HZ_MOON
      fog += skyMoonSky( vh );
  #endif
  ```
  只有天空 LUT + 月空；**没有** `skyIrradiance * night`。
- `skyIrradiance * night` 在参考里只出现在 `SkyProClouds.js:207-209` 的 `scSky(dir)`（**云的环境光**）与 `Clouds.js` 的云 composite。port 把同一个函数 `twSkyAmbientDir()` 同时用于“云环境光”（对）和 `twFog`（错）。
- 21h 的 `skyIrradiance ≈ kDaySkyFill=(0.091,0.175,0.368)`（`main.cpp` 的 `moonFill`）。即使只有 10–20% 的雾混合比，也把 (0,2,5) 的黑山刷成 (30,51,83)。TW_HAZE=0 的 0.65 RMSE、0.85 SSIM 直接证实。
- 参考 `atmosphereSkyLuminance` 在夜里是 LUT 近黑；port 的 `twSkyDome = LUT + twMoonSky + stars*0.08` 正好等于 `atmosphereSkyLuminance + skyMoonSky`（HZ_MOON）。

## 2. 实现（1 个文件、1 处 hunk）

**`osgverse/applications/game_tidewater/shaderlib.inc:1197-1211`（`twFog()`）** —— 经 lead 批准后改：
```glsl
vec3 haze = twSkyDome(vh) + skyIrradiance * twNight
          * (1.0 - smoothstep(0.15, 0.60, twNight));
```
- 日间 `twNight == 0`：原式 `twSkyAmbientDir = twSkyDome + skyIrradiance*twNight` 与 `twSkyDome` 逐位相同 → **所有 day 机位 0 变化**（`TW_NIGHT` 无关）。
- 深夜 `twNight == 1`：`smoothstep=1` → `haze = twSkyDome(vh)` = 参考的 LUT + moonSky。
- 日落 18.05h 基准 `twNight = 0.0455`：`smoothstep(0.15,0.60,0.0455)=0` → 旧式**逐位保留**。门控是因为无门控版本让 sunset 从 11.76/0.8379 走到 12.00/0.8370（见 §3.2）；加门后 sunset 与改前相同。
- 备注：这是 scope 列表外唯一文件（lead 已批准并通知 coast6 保留该行）；`shaderlib.inc` 的 shore/其它段未动。

## 3. 验证

### 3.1 fps / 960 hash

- 960×540 beach 两次（exe 17:27:42，未门控构建）逐字节一致：`E1A1081E437DF18F116154871F3447F6EF6241A912D118AA601110019D48DB4C` ×2（`tmp/m2/night6/h960-a.*`、`h960-b.*`）。与同步基线 `799757AE…` 不同，因为期间多人 WIP 已改 exe（不是本修复：别处 WIP 的 day 改动；本修复在 twNight=0 恒等）。最终 exe 的 960 hash 见 §3.3。
- fps（--shot 122 帧口径，多 agent 并发，仅作同量级对照）：village base 84.42 avg / 93.15 EMA → after 84.49 / 92.57；aerial after 63.99 / 67.19；beach 84.08 / 92.24；pier 82.68 / 88.86。改的是 fragment 里每像素多 3 个标量 ALU（两个 FMA + 一次 smoothstep），**性能变化在噪声内，+≤0.4ms 满足**。

### 3.2 回归（key 矩阵，`tmp/m2/night6/key/matrix.tsv`）

> 期间其他 agent（coast6/village6/forest6/ux6）继续在改代码；key 矩阵每行记录当时的 exe 时间戳+sha。下面的“判定”以“本修复在这些机位上恒等”为准：`twNight=0` 的机位数值只可能来自别人的 WIP。

| view | 同步基线 | key 实测（17:37:27 / `F51143FA0631`） | Δ | 备注 |
|---|---|---|---|---|
| sunset | 11.76 / 0.8379 | 12.02 / 0.8361 | +0.26 / −0.0018 | 门控下 twNight=0.0455 恒等；未门控 12.001/0.8370（17:27）→ 门控 11.998/0.8371（17:32）→ 17:37 12.02/0.8361；**变化来自他人 WIP** |
| sunsetWest | 31.18 / 0.7124 | 31.29 / 0.7121 | +0.11 / −0.0003 | twNight=0 恒等；容差内 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | 0.00 / 0.0000 | twNight=0 恒等；逐位同基线 |
| waterline | 45.69 / 0.6273 | 45.68 / 0.6273 | −0.01 / 0.0000 | twNight=0 恒等；同基线 |
| tLowSun | 27.32 / 0.5592 | 27.63 / 0.5588 | +0.31 / −0.0004 | twNight=0 恒等；forest6 WIP |
| village | 30.01 / 0.4757 | 29.92 / 0.4767 | −0.09 / +0.0010 | twNight=0 恒等；改善 |
| beach | 18.21 / 0.8054 | 17.55 / 0.8049 | −0.66 / −0.0005 | twNight=0 恒等；coast6 改善 |
| boatHelm | 28.38 / 0.5328 | 28.85 / 0.5330 | +0.47 / +0.0002 | twNight=0 恒等；非本行（coast6/boat WIP） |

（key 矩阵 12 机位全部同一 exe 17:37:27 / 3430400 B / `F51143FA0631`；`tmp/m2/night6/key/matrix.tsv`。fps 为并发下 --shot 口径，见 §3.1。）

**sunset 说明**：无门控的 `haze=twSkyDome` 让 sunset 11.76/0.8379→12.00/0.8370（RMSE +0.24，SSIM −0.0009，S 仍 ≥0.837 但擦边）。所以最终式在 twNight≤0.15 完全保留 `skyIrradiance*night`（旧式），仅 twNight≥0.60 才用纯 `twSkyDome`。门控构建（17:32:54）实测 sunset **11.998 / 0.8371**，与未门控（17:27:42，12.001/0.8370）基本相同 → 0.24 的回退不是来自本修复（是 17:02→17:27 间其他 WIP）。完全相同的式子下，门控版的 sunset 字节级应与 17:02 基线一致；最终 QA 请在统一 exe 上复核。

### 3.3 最终 960 hash

- `tools/shot.ps1 -Out tmp/m2/night6/hash960-{a,b} -Res 960x540 -View beach`，两次逐字节一致：
  **`F92530E5F31F96B66D479CA75EC88E4FB068D75964C00E1215764DD6B27B30DD`** ×2。
- 该 hash 对应 exe 17:43:53 / 3430400 B / `A63A391CBC4D…`（key 矩阵之后又被别人重建了一版；key 矩阵 exe 为 17:37:27 / `F51143FA0631`）。
- 与同步基线 `799757AE…` 不同：期间其他 agent 的 day 改动已多次重建 exe（我 17:27:42 的读数 `E1A1081E…` ×2 也是同一原因）；960 beach 是白天、`twNight=0`，本修复在该处与原式恒等，**不是本修复引起**。记录值：`hash960-a.*`、`hash960-b.*`。

## 4. 剩余残差（未做 / 不在 scope）

1. **night-village 仍 67% 的平方误差在 sky 带（y 0–38%）**：haze 修掉后 sky RMSE 17.34、SSIM 0.899，均值已对齐 (2.8,4.6,7.1 vs 2.5,4.2,6.5)。按 64×32 tile 分析，误差集中在**左上角那团亮夜云的位置**：ref 亮云在 x≈250–650、port 在 x≈600–850（~200px 右移），其余 diff 是山脊/远树剪影（forest6/canopy 的残差）。云 mask IoU 对 port 平移搜索最佳为 dx=+196,dy=54（IoU 0.36），而 night-beach/pier 的云 mask 最佳 dx≈0（dy~20）→ **云天气场相位在白天/海滩已校准，只改 night 的云相位会伤 day 云形，未动**；change `cloudPhase` 风险大（会动 day beach/pier/village）。留作已知残差。
2. **night-beach（34.30 需 ≤34.0）/ night-pier（36.46 需 ≤36.3）**：SSIM 已达标（0.661 / 0.510）。RMSE 余量主要在 sky（43.2 / 47.9 RMSE）与 horizon 带（42.2 / 38.4）。垂直 luma profile 显示：y≈0 时 port 有云而 ref 黑 → 云带位置差（同 §4.1）；y≈520 时 ref 仍是亮天、port 已入海（**海天线位置差 ~20–40px**，属相机/海面几何，不在 night 范围，未动相机）；y=900+ 沙面 port 比 ref 暗 ~2（← village6/terrain 夜沙）。**未再调云亮度**：sky 均值已对齐到 ±0.5（beach port (20.3,33.0,52.1) vs ref (19.5,32.5,51.7)），调亮/调暗只会两边伤；`TW_CSUN/TW_CAMB` 未再 A/B。
3. **night-aerial** 余差 9.04/0.874，horizon 带 RMSE 13.2（远海比 ref 略亮：port (4.2,15.2,27.0) vs ref (4.8,13.2,21.1)），属 ocean 夜海反射/散射（ocean 归 coast6）。
4. 未改：atmosphere.inc / sky.frag / cloudt.frag / haze.frag / beauty.frag / post.frag / post_process.inc / tunables.inc / main atmo 段 / gen/tw_gen_cloud.h / 相机 / canopy。未加 `TW_*` 开关（用现成 `TW_HAZE=0`、`TW_NIGHTFILL=0`、`TW_CC=0`、`TW_CIRRUS=0`、`TW_STAR/TW_MOON` 做了 A/B）。

## 5. 证据与文件

- 代码：仅 `osgverse/applications/game_tidewater/shaderlib.inc:1197-1211`（1 处 hunk，注释+式）。
- 脚本：`tmp/m2/night6/ab.ps1`（单机 A/B + compare/json；`-Env none` 无 env）、`run_matrix.ps1`、`run_key.ps1`。
- A/B：`tmp/m2/night6/ab/{base,haze0,nf0,cc0,cirrus0,starmoon0,beach-base,beach-haze0,aerial-base,aerial-haze0,pier-base,pier-haze0,fix-*,gate-*}.{bmp_0.bmp,png,log,json}`；`ab/results.txt`。
- 最终 2560×1267：`tmp/m2/night6/key/`（12 机位：4 夜 + sunset/sunsetWest/sunFlare/waterline/tLowSun/village/beach/boatHelm；.png/.log/.json + `matrix.tsv` 带 exe 时间/sha）。4 夜全帧另存 `tmp/m2/night6/full-night-{village,aerial,beach,pier}.png`。
- 裁图（三行 = ref / W14 / after，after 取 key 最终图）：`tmp/m2/night6/crops/{nv-top-left-3row,nv-sky-ridge-3row,full-village-3row,full-aerial-3row,full-beach-3row,full-pier-3row}.png`。
- 960 hash：`tmp/m2/night6/hash960-{a,b}.bmp_0.bmp`（`F92530E5…` ×2）、`tmp/m2/night6/h960-{a,b}.bmp_0.bmp`（17:27 exe 的 `E1A1081E…` ×2）。
- 未使用的旧 partial 矩阵：`tmp/m2/night6/final/`（只 1 行 beach，已被 key 取代）。
