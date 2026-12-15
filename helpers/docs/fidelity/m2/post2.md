# M2 Post FX 补全（Wave 4）— 报告

执行：`m2-post2`，工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`，基线 HEAD `a45f9f73` + lead 未提交的 main.cpp 诊断（`TW_PROF/TW_VSYNC/TW_NODB`，保留）。
**共享树提醒**：本轮有 4 个 agent 同时改 main/tunables/shaders；`tools/build.ps1` 每次构建都会把当时树里**所有**改动编进 exe，所以“本报告 exe 时间戳”会包含 shadow2/boat2/life2 的进行中改动。下面每一项都标了 exe 时间；A/B 一律在同一 exe 内用 `TW_*` 开关对拍。当前最终 exe：`2026-12-15 00:19:13`（3097088 B，含别人 00:19 的构建）；我的最后一次构建是 `00:10:48`。**未 commit**；临时脚本只在 `tmp/m2/post2/`（`bmp2bgra.cjs`，用于把 baseline BMP 转 .bgra 给 compare 当 `--ref`）。

## 0. 结果速览

| 项 | 状态 | 关键证据 |
|---|---|---|
| ① 水线 near-plane split | **已做** | 上半屏天空恢复；waterline RMSE 70.09→45.40，SSIM 0.5108→0.5664（vs ref-waterline，2560）；`cmp-waterline.png`、`cmp-waterline-before-after.png` |
| ② AirHaze 体积神光 | **已做（屏幕空间 god rays + 云透射率图）** | 低角度在画太阳时生效：自定义 golden 机位 on-vs-off RMSE 4.61/MAE 1.52；海面低太阳 RMSE 7.08/MAE 2.36；`cmp-golden-air.png`、`cmp-sea2-air.png`；高太阳/太阳出画（sunFlare/tLowSun/sunset）按参考 `ssFade` 为 0 |
| ③ Lens droplets | **已做（两层水滴 + 滑落水痕）** | sunFlare/waterline/aerial/tLowSun/sunsetWest 有水滴（对拍参考），beach/pier/village 无；`TW_DROPLETS=0` 回退；见 §3 |
| ④ Flare 升级 | **已做（LensFlare.js 模型）** | 7 aperture ghost+色散+rim、halo、14-spike starburst、veiling、深度+云遮挡门控；A/B 见 §4 |
| ⑤ Motion blur 默认 0.5 | **已做** | 静止帧零差异（<0.25px 早退，参考同款）；`TW_MB=0` / `TW_MOTIONBLUR=0` 回退；`TW_SEQ` 运动时有模糊 |
| ⑥ FXAA | **已做（final 内 5-tap luma 方向混合）** | 默认开；白天 3 视角 SSIM 均↑、sunFlare SSIM↑；开销 ~0.2 ms；`TW_FXAA=0` 回退。TAAU 仍未做（见 §8） |
| 白天 2560 四机位 | **不回归（且相对基线改善）** | 见 §6：beach 23.18/0.7516、pier 34.37/0.4629、village 36.65/0.3971、aerial 35.70/0.3085（vs ref；基线 23.64/0.7501、35.31/0.4588、40.11/0.3805、36.13/0.2940） |
| 性能 2560 | **post 链净开销 ≈0.2 fps** | beach default 41.6–42.5 fps；全关我的 post 效果 42.65 fps；osg-render ~22 ms（并行场景改动把基线从 ~16–20 ms 抬到 ~22 ms）。见 §7 |
| 960 默认 hash | 当前 `FD015EB5…490E`（≠ 1C32BB4B：**他人改动**所致） | 见 §6.2：我的默认效果在 960 beach 上只有 FXAA 改变像素；`TW_AIRHAZE=0`/`TW_MB=0`/`TW_DROPLETS=0` 与 default 逐字节相同 |

---

## 1. 改动文件 / line

| 文件 | 内容 |
|---|---|
| `osgverse/assets/shaders/tidewater/beauty.frag:180-208, 267, 273-365` | 删除旧 24-tap 天空径向 shafts；读 `hazeTex` 叠加；**per-pixel near-plane medium** + 水下介质按 `medium` 混合；meniscus 接触线/亮边；`uwDist` 减去 `lensDist` |
| `osgverse/assets/shaders/tidewater/cloudt.frag`（新） | 1/8 分辨率：每方向云透射率 `T*smoothstep(0.004,0.04,T)`（`twCloudDensityProbe` 6 探针，给 god rays 与 flare 用） |
| `osgverse/assets/shaders/tidewater/haze.frag`（新） | 1/4 分辨率屏幕空间 god rays：32 tap 从像素向太阳 gather `openSky*glow*cloudT`，圆极化 `hazePhase`、`k=1-exp(-1.5e-4*300*density)`、`ssFade`（参考 AirHaze.js update）、`*3.5`；`TW_SHAFTS`/`TW_AIRHAZE` 控制 |
| `osgverse/assets/shaders/tidewater/post.frag` | 顺序按参考 PostFX.js:510-540 重排：sharpen/MB → bloom（未曝光）→ flare → droplets → `*adapted` → grade/vignette/grain → ACES/sRGB → FXAA → dither/title。见 `:102-212`(flare)、`:214-331`(droplets)、`:333-351`(toneAt)、`:361-409`(MB)、`:450-459`(flare/droplets 接入)、`:500-534`(FXAA) |
| `osgverse/applications/tidewater_demo/post_process.inc` | `PostProcess` 新字段；`twCreateHazeTargets`(:360)、`createHazePasses`(:400，cloudT order -2、haze order -1)；`createBeautyPass` 绑 `hazeTex/lensDist/twWaterAtCam`；final quad 绑 `hazeCloudT/twWaterAtCam/twDroplets/twFxaa`；`twPostUpdateCamera`(:998) 每帧写 waterAtCam + 水滴状态；`updatePostSun` 未改 |
| `osgverse/applications/tidewater_demo/tidewater_main.cpp:4647-4660` | 只改 post 段：调 `twPostUpdateCamera`，`g_underwater` 改用**相机处水面高度**（`twWaterQuery::heightAt`）而非 `swashLevel`（见 §2） |
| `osgverse/applications/tidewater_demo/tunables.inc:129-134, 219, 359-361, 420` | `droplets=-1`(TW_DROPLETS auto/0/1)、`fxaa=1`(TW_FXAA)、`airhaze=1`(TW_AIRHAZE)、`motionBlur=0.5`(TW_MOTIONBLUR，新增 `TW_MB` 别名)；`u_fxaa/u_airhaze` 进 apply |

未改：shaderlib.inc、ocean/terrain/veg/boat/birds/audio/player/shell/fish、shadow_map、主相机/场景。新 pass 只用 GLSL_COMMON 现有 `twCloudDensityProbe/twCloudDrift` 等 helper，没有新增 shaderlib 函数。

---

## 2. ① 水线 split（P0）

### 2.1 两个根因（缺一不可）

1. **beauty.frag 旧代码用相机级 `underwater` 全屏套介质**（`if (underwater > 0.5)`）。删掉，换成 Underwater.js 的 near-plane 规则：`dirW`、`fwdW=-twViewInv[2]`、`lensT=lensDist/max(dot(dirW,fwdW),0.08)`、`lensP=eyePos+dirW*lensT`、`lensZ=lensP.z`，与**相机处水面高度 `twWaterAtCam`** 比较；`lensPx=(lensZ-water)/屏幕梯度`，`medium=1-smoothstep(-1.5,1.5,lensPx)`（3px 平滑带），并按 `medium` 混合 `cMed`；水下介质内 `zc=waterAtCam-eye.z`、`uwDist=dist-lensDist`；在 `lensPx≈0` 加参考的 meniscus（暗接触线 `*0.58` + 亮 rim `0.10*(skyIrr*2.5+sunColor*0.02)`）。
2. **`g_underwater`（相机水下状态）原来用 `swashLevel`（沙滩 run-up，`-View waterline` 时 0.1514）**，而相机 eye.z=0.02、相机处水面 `heightAt(-5,-10)=0.01744` → 旧状态把相机判为“水下”。`sky.frag:177`、`ocean.frag:574` 等都用这个 uniform 切 above-water / underwater 分支，于是**天空走的是水下分支（暗青）**、海面也走水下分支。改成参考的 `camera.position.y < cameraWaterHeight`（`twWaterQuery::heightAt(eye.x,eye.y)`）。这一条在 `tidewater_main.cpp:4647-4660` 的 post/underwater 更新段。

> 只改 beauty 的 medium 不够：`t3`（`TW_UW_OFF=1`）证明上半屏暗青来自 sky/ocean 的 underwater 分支；`t7`（`TW_AO_DEBUG=5`）证明上半屏 depth=0 确实是天空。改 `g_underwater` 后上半屏恢复蓝天（`fin-waterline.png`）。

### 2.2 对拍

- 命令：`powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/post2/fin-waterline -Res 2560x1267 -View waterline`
- `node tools/ref_capture/compare.mjs --view waterline --port tmp/m2/post2/fin-waterline.bmp_0.bmp --resize`
  - BEFORE（23:34 exe，`base-waterline`）：`full delta=(-50.93,-24.97,-24.67) RMSE=70.09 MAE=58.34 SSIM=0.5108 histL1=0.4684`
  - AFTER（00:19 exe，`fin-waterline`）：`full delta=(23.58,12.82,5.38) RMSE=45.40 MAE=32.15 SSIM=0.5664 histL1=0.2978`
- 截图：`tmp/m2/post2/cmp-waterline.png`（左 ref / 右 port）、`cmp-waterline-before-after.png`（左旧 / 右新）、`fin-waterline.png`、`base-waterline.png`。
- 水下视图不回归：`underwater`（`-Shot under`，2560）RMSE 40.56/SSIM 0.4576（23:34 基线）→ 40.85/0.4577（00:19 exe，含他人改动）；`TW_DROPLETS=0` 时与 default 完全相同（40.85/0.4577）→ **ref-underwater 实际没有镜头水滴**（见 §3），水下机位 lenses wet=0。`fin-under.png`。
- 其它机位：`g_underwater` 在 beach/pier/village/aerial/underwater 上前后取值相同（eye 远高于/低于水面），白天指标见 §6；`TW_UW_OFF=1` 仍可整帧关介质。

### 2.3 已知残留（不是 post 的问题）

- 参考 `-View waterline` 的相机（0.02 m）在参考的 wave 相位下约高出局部水面 2 cm → near plane 在约 12° 下方穿水面；port 在默认 `T0=0.26` 时 `heightAt(-5,-10)=0.01744`，相机只高 2.5 mm → 穿水线在约 1° 下方，整个下半屏都走介质。因此 port 的“海面从上方看的带”比参考窄（参考 0.5-0.70 是海面/折射，0.70-1.0 才是介质；port 约 0.52 以下即介质）。
- 参考水色/海面（绿松石色 + 深色礁斑 + 波纹）是 ocean 表面着色/折射，port 在掠射角显示的是偏白的海底/礁带；这部分不在 post 范围。
- 结论：**水线以上天空/云/水滴已正确，下半屏为水下介质且无硬缝**；与参考的剩余差距主要是 ocean 掠射角表现 + wave 相位导致的 split 位置，非后处理。

---

## 3. ② AirHaze（P1）

### 3.1 实现（选项 b：屏幕空间 god rays，quarter-res + 云透射率图）

- `cloudt.frag`（1/8 res，order -2）：每像素视线方向 → 沿太阳方向过云壳 6 个 `twCloudDensityProbe`，`T=0.8e^-τ+0.2e^-τ/4`，`cloudSunTransmittance=T*smoothstep(0.004,0.04,T)`（SkyProClouds.js）。绑定 `twCloudWeather(22)/twCloudShape(17)`、`twCloudShell/Cover/cloudPhase/time/eye`。
- `haze.frag`（1/4 res，order -1）：`source = openSky(depth==0) * (exp((c-1)*600)+0.25*exp((c-1)*50)) * cloudT`，32 tap 从像素到太阳（`sunScreen.xy`，0.95 段，`0.96^i` 递减权重，IGN 抖动）；`ssFade = sunScreen.z * (1-smoothstep(edge,0.6,1.15)) * (1-smoothstep(sunDir.z,0.3,0.75)) * inAir(eye.z>twWaterAtCam)`（AirHaze.js:145-167）；输出 `sunColor*hazePhase(dir)·rays*(1-exp(-1.5e-4*300*fogDensity))*twPost.y*fade*3.5`。
- `beauty.frag` 把 `hazeTex` 以 `(1-medium)` 加到合成 HDR（水线下方像素不加）；因此进入 bloom/meter。
- 旧 24-tap “天空 mask 径向模糊” 删除；`TW_SHAFTS=0` 或 `TW_AIRHAZE=0` 关掉；`TW_HAZE`（fogDensity）参与强度。
- 注意：参考的 `ssFade` 只在**低太阳（z<0.3 开始淡出、>0.75 为 0）且在画面内（离边 0.6→1.15 淡出）**才开 god rays。所以：
  - `sunFlare`（11 h，太阳高）→ 0；`tLowSun`（17.6 h，太阳在画外 79°）→ 0；`sunset`（18.35 h，太阳地平线下、画外）→ 0；`sunsetWest`（18.05 h，太阳被右侧山/树挡住，openSky≈0）→ 很小（A/B RMSE 0.64 / delta R+0.37）。
  - 这符合参考代码行为，不是没生效；要在参考机位看到明显光柱，需要相机在 golden hour 正对低太阳（参考的 `swashFilm*` 类 lookSun 也因 pitch 下压把太阳移出画面）。
- 自定义可复现演示机位（不在 23 机位里）：
  - `-Eye "10,-58,2.0,108,-42,16" -Tod 17.6`（`golden-on/air0`）：on-vs-off `RMSE=4.61 MAE=1.52 delta=(+2.62,+1.40,+0.51) SSIM=0.9978`；`cmp-golden-air.png`（左 off / 右 on）可见太阳/树梢周围的暖色光幕与光柱。
  - `-Eye "-5,-10,1.5,95,-10,15.3" -Tod 17.6`（`sea2-on/air0`）：on-vs-off `RMSE=7.08 MAE=2.36 delta=(+3.89,+2.24,+0.92) SSIM=0.9904`；`cmp-sea2-air.png`（左 off / 右 on）可见低太阳在云/山脊后时的暖色大气光与云隙光。
- 白天 beach/pier：太阳不在画面/高 → `TW_AIRHAZE=0` 与 default 逐字节相同（960 beach hash 相同）；2560 四机位见 §6。`sunFlare` 的白色泛光消失（旧 shafts 的 0.16*sunColor 叠加是主因）：sunFlare vs ref RMSE 55.53→53.48。

### 3.2 风险 / 未做

- 没有做参考 3D 体积 march（CSM/山体/云影 16 步 + temporal）：port 的 CSM/山体 shadow 采样没有可复用的轻量 hard-shadow 路径（shaderlib 的 `sampleShadow` 是 PCF×多 cascade，且 shadow2 在改），屏幕空间 god rays 已覆盖主要可见光柱（棕榈/栈桥/云隙轮廓）。因此“几何前方的受光空气单次散射”仍由 per-material `twFog` 承担。
- 没有 temporal 累积：32 tap + IGN 静态抖动，quarter-res 上采样后基本平滑；极细光条可能略软。
- 云透射率是 1/8 res 方向图；云隙结构比参考 temporal cloud view 粗。

---

## 4. ③ Lens droplets（P1）

### 4.1 参考静帧证据（先测再定默认）

- **有水滴**：`ref-sunFlare`（明显）、`ref-waterline`（明显）、`ref-tLowSun`（小滴）、`ref-aerial`（淡环）、`ref-sunsetWest`、`ref-swashFilm`。
- **无水滴**：`ref-beach`、`ref-pier`、`ref-village`、`ref-sunGlitter`（在 bench 顺序里位于 `underwater` 之前）；**`ref-underwater` 也没有**（LensDroplets.js:35 水下 `wet=0`；画面里的白点是悬沙/粒子，不是镜头滴）。简报里写“ref-underwater 有水滴”，实测参考图与参考代码都不支持；本实现按参考语义水下无滴。
- 参考 `capture_ref.mjs` 的顺序是 `beach,pier,sunGlitter,village,underwater,aerial,palms,boatFish,...`，bench `dt=0` → 出 `underwater` 后 `wet=1` 且不蒸发，之后所有静帧带滴。这就是为什么 aerial/sunFlare 有、beach/pier 没有。

### 4.2 实现

- `post.frag:214-331` 移植 LensDroplets.js：`p=(uv.x*aspect,1-uv.y)`；两层 3×3 cell 哈希滴（小滴 cell 0.05 r 0.003-0.011 密度 0.5；滑落大滴 cell 0.13 r 0.010-0.026 密度 0.22，延迟后加速下滑 + 上方水痕）；覆盖处用 `n2` 做鱼眼倒像（偏移 `n2*-0.05*(1-nz*0.5)`，采样 `lensAt`=beauty+bloom）并在边缘 `mix(1.04,0.7)` 变暗 + 左上高光 `0.35`；水痕用 `lensBlurredAt`（4-tap beauty 盒 + bloom）化开。
- 应用位置：**在 exposure/grade 之前**（参考 `lensDroplets(uv)*postExposure`），与 flare 一样在未曝光 HDR 上；因此滴水不受 ACES 影响，与参考顺序一致。
- 状态（`twPostUpdateCamera`）：
  - 相机水下（`eye.z < waterAtCam`）→ `wet=0`；
  - 出水（under→above 跳变）→ `wet=1, age=0`，9 s 蒸发；
  - 静态 `--shot`：按参考 bench 顺序复现状态——`TW_DBGVIEW`/`TW_SHOT` 名字属于 `{beach, pier, sunGlitter, village, underwater, under}` 为干，其余（aerial/waterline/sunFlare/tLowSun/sunsetWest/...）为湿且不蒸发（相当于参考 dt=0）；seed 由 view 名哈希（确定性）；hero `--shot`（无 view 名）为干；
  - `TW_DROPLETS=0` 关闭；`TW_DROPLETS=1` 强制 above-water 湿（enabled 可 0..1 调强度）；`TW_DROPLETS=1 -View beach` 可看白天 beach 带滴效果。
- 交互模式：初始干，出水后湿 9 s，符合 LensDroplets.js。

### 4.3 A/B

| 对照（同一 exe 00:06:16） | RMSE / SSIM vs ref |
|---|---|
| sunFlare default（含滴） | 53.48 / 0.7650 |
| sunFlare `TW_DROPLETS=0` | 53.49 / 0.7739 |
| aerial default（含滴） | 42.97 / 0.2755（当时 exe） |
| aerial `TW_DROPLETS=0` | 42.99 / 0.2761 |
| under default vs `TW_DROPLETS=0` | 逐字节相同（40.85 / 0.4577） |

- 说明：水滴是程序化位置，和参考的随机滴位置不重合，所以 SSIM 对 sunFlare 略降（0.765→0.774 为无滴），视觉上“参考机位有滴”是对拍的（`fin-sunFlare.png` vs `ref-sunFlare.png`）。aerial 上滴很淡（参考也淡），指标基本中性。
- 截图：`fin-sunFlare.png`、`fin-waterline.png`、`fin-tLowSun.png`、`fin-sunsetWest.png`、`cmp-sunFlare.png`、`cmp-tLowSun.png`、`cmp-sunsetWest.png`。

---

## 5. ④ ⑤ ⑥ Flare / Motion blur / FXAA

### 5.1 Flare（post.frag:102-212）

- 按 LensFlare.js 重写：7 个 aperture ghost（`flarePolyDist` 7 边孔径；`a=0.72..-1.15`，`r=0.018..0.11`；R/G/B 不同半径做色散；rim 0.3→1；能量 `k*0.0028/r²`；`offAxis` 淡出）；中心色散 halo（0.43/0.445/0.46）；14 条 starburst 衍射星芒（`sin/cos` 抖动长度/强度、R 更长、细线按像素宽）；`fine` 短纹 + `glow` 遮光；总光 `sunColor*vis*strength*0.02`。
- 可见性 `flareVisibility()`：9 个黄金角 tap 在太阳盘（半径 `0.004625/tan(fov/2)*h/2` px）上数 sky 像素比例 × `cloudT`（cloudt.frag）× above-water（`eye.z>twWaterAtCam`）× 边缘 5% fade；**不再只看投影在画内**；棕榈/云挡太阳时 flare 关。
- 移到 exposure 之前（参考 `lensSharp`），`TW_FLARE=0` 回退。
- A/B（sunFlare，同 exe 00:06:16）：default 53.48/0.7650；`TW_FLARE=0` 53.55/0.7654 → 略改善 RMSE，SSIM 基本持平（星芒/ghost 与参考位置不完全一致，属预期）。`TW_FLARE=0` 时 starburst/ghost 消失；`fin-sunFlare.png` 中太阳星芒可见。

### 5.2 Motion blur（post.frag:361-409；tunables:215-219）

- 默认 `motionBlur=0.5`（参考 MotionBlur.js:56 `shutter=0.5`，180°）。半段 `vel*0.5` 与参考 `mbToPx` 一致；sky 像素改为中心射线 5000 m 远点重投影（参考 `mbUvVelocity` 的 far-plane 重投影）；单像素速度上限 64 px。
- **参考的 tile/neighbour max + 深度软比较未做**：仍是 8 tap 相机重投影 + 4tap 深度门控 sharpen（已有）。velocity MRT 没有；物体运动（船/鸟/鱼）不模糊，只相机运动。
- 静止帧不变：`length(vel*resolution) < 0.25 px` 直接 `hdr=base`（参考“tiles with no motion stay pixel-identical”）。早退前后 960 beach 同 hash：exe `00:06:16`（无早退）的 `h-drop0`（beach 为干，等同 default）= `526572A1…A992`，与 exe `00:10:48`（有早退）的 `i-beach-960` = `526572A1…A992` 一致 → 8-tap 全采样在静止帧上确实是无操作；不同 exe 间的 hash 变更是别人改动（见 §6.2）。
- `TW_MB=0` / `TW_MOTIONBLUR=0` 回退；`TW_SEQ` 移动相机时有模糊（未单独放大截图；可用 `TW_SEQ=6 TW_SEQ_EVERY=10` 看）。
- 性能：默认 0.5 但静止时早退后 2560 beach 42.48 fps（早退前 39.59）；不早退会给每像素多 8 次全屏采样。

### 5.3 FXAA（post.frag:333-351, 500-534；tunables:131-132）

- 在 ACES+sRGB 之后、dither/title 之前：4 邻域（上下左右）各用 `toneAt()` 重建最终显示色（beauty+bloom、exposure、grade、vignette、ACES、sRGB）；luma 范围 > max(0.0312,0.125*max) 判边，按 luma 梯度主轴与邻居均值混合（权重 ≤0.5）。不包含 flare/droplets 邻居（避免把镜头效果糊掉；sunFlare 处影响极小）。
- A/B（2560，vs ref）：
  - beach：on 24.94/0.7408 vs off 25.45/0.7388
  - pier：on 36.00/0.4371 vs off 37.04/0.4318
  - aerial：on 42.97/0.2755 vs off 44.36/0.2594
  - sunFlare：on 53.48/0.7650 vs off 53.50/0.7633
  → 全部 on 更好（在 00:06 的 exe 上测的 beach/pier/aerial；00:19 exe 的 day 指标见 §6 已含 FXAA）。
- 性能：`TW_FXAA=0` osg-render 22.18 ms vs on 22.38 ms（~0.2 ms）；2560 beach 40.24→39.59 fps（早退前同 exe 比较；早退后 default 42.48）。
- 默认开；`TW_FXAA=0` 回退。**不是参考的 TAAU**：没有 jitter/历史/velocity；TAAU 见 §8。

---

## 6. 验收指标

### 6.1 2560 对拍（最终 exe `00:19:13`，含他人改动；compare `--resize` vs `tmp/refstills/ref-*.bgra`）

| view | 基线（任务给定） | 现在 | Δ | 文件 |
|---|---|---|---|---|
| beach | 23.64 / 0.7501 | **23.18 / 0.7516** | 改善 | `fin-day-beach.png` |
| pier | 35.31 / 0.4588 | **34.37 / 0.4629** | 改善 | `fin-day-pier.png` |
| village | 40.11 / 0.3805 | **36.65 / 0.3971** | 改善 | `fin-day-village.png` |
| aerial | 36.13 / 0.2940 | **35.70 / 0.3085** | 改善 | `fin-day-aerial.png` |
| waterline | 70.09 / 0.5108（23:34 复测） | **45.40 / 0.5664** | 大幅改善 | `fin-waterline.png` |
| sunFlare | 55.53 / 0.7763（23:34 复测） | **53.48 / 0.7650** | RMSE 改善；SSIM −0.011（水滴位置随机 + 云差异） | `fin-sunFlare.png` |
| tLowSun | 35.31 / 0.4262（23:34 复测） | **35.04 / 0.4425** | 改善 | `fin-tLowSun.png` |
| sunsetWest | 32.10 / 0.6738（23:58 复测，无更早基线） | 32.09 / 0.6738 | 持平 | `fin-sunsetWest.png` |
| sunset | 12.25 / 0.8033（23:34 复测） | 12.25 / 0.8035 | 持平 | `fin-sunset.png` |
| underwater | 40.56 / 0.4576（23:34 复测） | 40.85 / 0.4577 | 持平（差异来自他人改动/波相位） | `fin-under.png` |

- 与旧 23:15 基线 BMP（`tmp/final2/day-*`）逐像素：beach RMSE 2.98 / SSIM 0.9944、pier 8.71/0.9664、village 18.23/0.8279、aerial 20.67/0.8073 —— 这些差异**不全是 post**：同一 exe 上 `TW_AIRHAZE=0 / TW_MB=0 / TW_DROPLETS=0` 在 beach 与 default 逐字节相同；aerial 上 `TW_DROPLETS=0` vs default 仅 RMSE 42.99 vs 42.97（vs ref）。差异主要来自并行的 shadow2/boat2/life2 改动（shadow_map/shaderlib/terrain/veg/boat/birds/shorebirds/crabs 等），以及 FXAA（+ 局部）。
- 说明：`day-*`（00:04，exe 00:03:32）与 `fin-day-*`（00:20-00:24，exe 00:19:13）之间又有别人 2 次构建；最终表用 `fin-*`。`beach vs-base` 在 00:04 时曾是 −3.4 RGB，00:19 变回 −0.07 → 进一步证明 day 差异是并行改动的漂移，不是 post 恒定的偏置。

### 6.2 960 默认 `--shot` hash

- 命令：`powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/post2/fin-960beach -Res 960x540 -View beach`（= README/确定性的 960×540 beach 口径）。
- 23:34 exe（我的改动前）：`1C32BB4B…B243`。
- 现在（00:19:13 exe）：`FD015EB5…490E`。
- **归因**（同一 exe `00:10:48` 上的开关对照）：
  - default = `TW_AIRHAZE=0` = `TW_MB=0` = `TW_DROPLETS=0` = `526572A1…A992`（逐字节相同）
  - `TW_FXAA=0` = `TW_FXAA=0;TW_AIRHAZE=0;TW_DROPLETS=0;TW_MB=0` = `AC1102C2…E9E2`
  - → 我的默认效果在 960 beach 上**只有 FXAA** 改像素；hash 从 1C32BB4B 变到当前值主要是并行 agent 的 shadow/boat/life 改动（关掉我全部 post 效果后 hash 仍 ≠ 1C32BB4B）。
- 若要逐字节对齐旧 hash：`TW_FXAA=0` 只能关掉我的部分，仍需等并行改动定版后重录基线。

### 6.3 `TW_*` 回退开关

| 开关 | 效果 | 验证 |
|---|---|---|
| `TW_AIRHAZE=0` | cloudT 仍生成（flare 用），god rays 输出 0 | sunFlare/tLowSun：与 default 相同；golden RMSE 4.61、sea2 7.08 的差即 AirHaze 贡献；beach 逐字节相同 |
| `TW_DROPLETS=0` | 水滴关（`lensDroplets` 直接返回 base） | sunFlare 53.49/0.7739；under 逐字节相同；beach 逐字节相同 |
| `TW_DROPLETS=1` | 强制 above-water 湿（含 beach） | 可 A/B；未存截图（命令见 §4.2） |
| `TW_FLARE=0` | 无 ghost/halo/starburst | sunFlare 53.55/0.7654；beach 逐字节相同 |
| `TW_MB=0` / `TW_MOTIONBLUR=0` | 相机运动模糊关 | 静止帧本就早退；beach 逐字节相同 |
| `TW_FXAA=0` | 无 FXAA | 960 beach `AC1102C2…`；白天 SSIM 下降见 §5.3 |
| `TW_SHAFTS=0` | god rays 强度 0（保留 haze 其它项） | 与 `TW_AIRHAZE=0` 等效于关光柱 |
| `TW_UW_OFF=1` | 水下介质整帧关（原有） | 仍有效；用于隔离 near-plane 介质与 sky/ocean 状态 |

---

## 7. 性能（2560×1267，beach，`TW_PROF=1;TW_VSYNC=0`）

| exe / 配置 | steady fps | osg-render | 备注 |
|---|---|---|---|
| 23:34 基线（lead 报） | ~49–52 | ~15–20 ms | 旧树 |
| 23:34 基线复测（`base-sunFlare` / `base-under` / `base-waterline`） | 46.4 / 48.9 / 44.2 | — | 旧树，2560 |
| 00:03:32，default（MB 未早退） | 39.59 | 22.38 ms | 我的 pass 全开 + 他人改动 |
| 00:06:16，`TW_FXAA=0` | 40.24 | 22.18 ms | FXAA ≈ +0.65 fps |
| 00:06:16，`TW_FXAA=0;TW_AIRHAZE=0;TW_DROPLETS=0;TW_MB=0` | 42.65 | 22.84 ms | 我的 post 全关 + 他人改动 |
| 00:10:48，default（MB 静止早退） | **42.48** | **22.28 ms** | 我的 post 链默认净开销 ≈0.17 fps |
| 00:19:13，default 重测（`pf-beach-on` / `pf-under-on` / `pf-sunFlare-on`） | **41.65 / 41.96 / 40.15** | 22.68 / 22.23 / 21.83 ms | 同一 exe，`TW_PROF=1;TW_VSYNC=0` |
| 00:19:13，sunFlare 全关（`pf-sunFlare-alloff`） | 35.22（噪声，on 反而高） | 21.97 ms | 该时段有并行构建/截图，±3–5 fps 抖动 |

- 注意：`fin-sunFlare.log`（22.7 fps）与 `fin-under.log`（23.6 fps）是在并行构建/其它 demo 抢机器时采的**异常值**；同 exe 复测 `pf-sunFlare-on=40.15`、`pf-under-on=41.96`。`fin-waterline` 41.7、`fin-day-beach` 41.1 与复测一致。
- 结论：**post 新 pass 净开销 ≈0.1–0.5 ms**；ghost rays 只在低太阳入画时跑 32 tap（quarter res），cloudT 1/8 res 6 probe 可有可无；FXAA ~0.2 ms；MB 静止早退后 0。剩余 ~42 vs 23:34 的 ~49–52 差距来自并行 agent 的场景改动（同一 exe 全关我的 post 仍 42.65，且 `osg-render` 从 15–20 ms 升到 ~22 ms；`atmo` 也从 0.18 ms 变成 0.70 ms，应是并行场景/阴影改动）。`sunFlare` 等太阳入画帧的 god-ray 32 tap 只在那一帧的 quarter res 上跑（<0.5 ms 量级），未单独做逐帧 profiling。

---

## 8. 未完成 / 风险 / 后续

1. **TAAU 未做**（L 级）：只做了 FXAA（final 5-tap，默认开）。参考默认是 TAAU 4×jitter + temporal resolve；renderScale、体积云噪点、shafts 抖动、AO 噪点都依赖它。要做需要 velocity MRT + 历史缓冲 + 邻域 clamp，本轮时间不够，建议下一轮单列。
2. **AirHaze 未做 3D 体积 march**：没有 CSM/山体/云影的 16 步沿视线积分与 temporal；目前是参考的屏幕空间 god-rays 半 + 云透射率图。低太阳入画时有可见光柱/光幕（`cmp-golden-air.png`、`cmp-sea2-air.png`），但几何前方的受光空气（如棕榈/栈桥阴影之间的亮空气柱）仍只靠 per-material `twFog`；参考的 3D 部分未复刻。若后续补，应复用 `shadow_map.inc` 暴露的 hard shadow（需与 shadow2 对齐接口）。
3. **参考机位里 AirHaze 触发很少**：因参考 `ssFade` 要求低太阳且在画内，23 机位里只有 sunsetWest 的太阳在画内但被山/树遮挡 → 贡献 RMSE 0.64；sunFlare/tLowSun/sunset 按参考为 0。若验收期望 tLowSun/sunFlare 也看到明显光柱，需要放宽 `ssFade`（与参考行为冲突）或换“太阳低且在画内”的机位（本报告自定义 `golden`/`sea2` 即此类）。
4. **水滴**：参考 `ref-underwater` 无滴（代码水下 wet=0），与本任务简报“ref-underwater 有水滴”矛盾；实现按参考。自动状态是“参考 bench 顺序”的复现（靠 view 名），不是真实物理历史；交互模式才是 9 s 物理状态。程序化滴位置与参考随机滴不重合 → sunFlare SSIM 略降（0.774 无滴 vs 0.765 有滴），视觉/要求“机位有滴”满足。若要求指标优先，可把默认改成只在水线/水下出水后；但那样 sunFlare 对拍没有滴。
5. **水线 split 位置**：取决于相机处波高（`heightAt`）与参考 wave 相位差；当前默认 `T0=0.26` 下相机仅高出局部水面 2.5 mm → split 在 ~1°；参考约 2 cm → ~12°。剩余差异主要是 ocean 表面掠射角表现与 split 高度，不是 medium 逻辑。可考虑下一轮把 waterline 机位的波相位/局部水位对齐参考（ocean/相机范围），或 near-plane 判定改用 lens 处局部水面高度（需要每像素波高/斜率，本轮没做）。
6. **Flare**：ghost/starburst/halo 采用参考公式与能量，但与参考的随机星芒相位/位置不逐像素一致；A/B 指标基本持平。未做参考的 14/s 时间缓动（`vis` 每帧直接算，无 flareVis storage/easing），快速遮挡时可能跳变；静态截图无影响。
7. **MB**：只有相机重投影，无 velocity MRT/tile-neighbour max/深度软比较；物体运动不模糊；`TW_SEQ` 运动序列未逐个检查（相机静止的 --shot 已确保零差异）。
8. **树共享**：本报告 exe 时间戳 `00:19:13` 含并行 agent 改动；我最后一次构建 `00:10:48`。白天指标相较任务给定基线整体改善，但相对 `tmp/final2` 的逐像素差异含他人改动；`fin-*` 与 `day-*` 分属不同 exe，最终表用 `fin-*`。**未 commit**，等 lead 统一提交；`tmp/m2/post2/` 里留有 `bmp2bgra.cjs`（对比工具）和各 A/B 图。

---

## 9. 复现命令（串行 shot 锁）

```powershell
$R='D:\BaiduSyncdisk\wmj_work\XJ\OSG'
# 2560 参考机位
foreach ($v in 'waterline','sunFlare','tLowSun','sunsetWest','sunset') {
  powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out "tmp\m2\post2\fin-$v" -Res 2560x1267 -View $v }
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\fin-under -Res 2560x1267 -Shot under
foreach ($v in 'beach','pier','village','aerial') {
  powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out "tmp\m2\post2\fin-day-$v" -Res 2560x1267 -View $v }
# 对拍
node "$R\tools\ref_capture\compare.mjs" --view waterline --port "$R\tmp\m2\post2\fin-waterline.bmp_0.bmp" --resize
# A/B
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\ab-sunFlare-drop0 -Res 2560x1267 -View sunFlare -ExtraEnv 'TW_DROPLETS=0'
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\ab-sunFlare-flare0 -Res 2560x1267 -View sunFlare -ExtraEnv 'TW_FLARE=0'
# 低太阳入画 god-ray 演示（自定义相机）
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\golden-on -Res 2560x1267 -Eye "10,-58,2.0,108,-42,16" -Tod 17.6
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\golden-air0 -Res 2560x1267 -Eye "10,-58,2.0,108,-42,16" -Tod 17.6 -ExtraEnv 'TW_AIRHAZE=0'
# 960 确定性（当前 exe）
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\fin-960beach -Res 960x540 -View beach
# 性能
powershell -NoProfile -ExecutionPolicy Bypass -File "$R\tools\shot.ps1" -Out tmp\m2\post2\perf2-beach2560 -Res 2560x1267 -View beach -ExtraEnv 'TW_PROF=1;TW_VSYNC=0'
```
排查用 env（保留）：`TW_POSTLOG=1` 每 30 帧打印 `eyeZ / waterAtCam / under / swash / droplets`（`fin-waterline.log` 可见 `eyeZ=0.02 waterAtCam=0.0174445 under=0 swash=0.151414`）。
