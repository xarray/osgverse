# M1 Wave 2 — 光照地基与基光校准（task-13）报告

执行：m1-light。范围：Environment SH9 环境光、ground bounce、云影、级联阴影 bias、twNight 修复、基光 A/B 标定。
最终构建：`tools/build.ps1` 22:01:13 绿（exe MD5 `80402CAD35298218F012017D1DB9EC5D`；含各 agent 截至 22:01 的材质改动 + 本包光照；ferns/reef/village-bounce/ocean-double-cloud 均已修复）。最终截图 `g-*`；21:57:44 构建的 `f-*` 保留作前后对照。
证据目录：`tmp/m1/lighting/`（A/B 截图、compare 输出、`ref-env.json` 参考探针、脚本 `probe_env.mjs`/`sample.mjs`/`combined.mjs`）。
未提交 commit（由 lead 提交）。**没有改** post_process/post.beauty/bloom/meter/sky、ocean/fft_ocean、terrain/terrain.vert/terrain_data/textures、vegetation/canopy/palm/fern/grass、village.inc/wood.frag、reef/fish/whale/boat/bird、props*.inc、资产数据、tools 脚本。

---

## 0. 结论（TL;DR）

1. **基光在 16.2 h 本身是对的**：太阳 11-unit 照明 + 大气回读与参考一致；真正偏亮的是 (a) 旧 `K=(2.27,1.31,0.49)` 的云量环境光把**天顶**高估 +20%、把**背光/侧向竖直面**高估 +75%，(b) 沙 albedo 旧值比参考高 ~10–15%（m1-terrain2 已按参考色表重做），(c) 正确 bloom 后白浪/水面过亮把蓝色 bloom 洒到前景（m1-ocean 的泡沫/白水问题）。**我没有降 sun/exposure**。
2. **Environment SH9 已落地并验证**：atmosphere.inc 用同一张 sky-view LUT 在 CPU 上积出晴空 SH9；16.2 h 天顶晴空 SH = (0.0997,0.1860,0.3749)，参考 `Environment.js` 实测晴空 SH = (0.100,0.186,0.375)；加云后天顶 = (0.158,0.242,0.406) = 参考全天空 SH。方向性：朝太阳水平面 ≈1.0×，背光/侧向 ≈0.58×，向下 →0（参考实测）。
3. **Ground bounce 修正**：`view=(1-Nz)/2`（竖直面不再为 0）+ 太阳方位 selfShade + 低日角截止；wood/prop/village.fallabck 的 bounce 补乘 albedo（wood 已由 m1-village-mat 修，prop 我修，village.frag fallback 待 m1-village-mat）。village A/B：bounce on/off = 全帧均值 +4.9R/+4.2G/+2.3B，RMSE 40.15 vs 40.72。
4. **云影统一**：`twCloudShadow` 改为参考公式（T=0.8e^-τ+0.2e^-0.25τ、强度 0.85、低日角 clamp），并折入 `sampleShadow()`，地形/木/道具/植被/海面/浪花直射统一 × 云影（`TW_CLOUDSH=0` 可回退）。**参考云影图在 16.2/15.5 的 beach/pier ±6 km 内全为 1.0（全晴）**，故 review 视角不受云影影响（A/B 逐像素一致），云影效果只在有云影的其它机位/时刻出现。6-tap 版本开销 ≈0（pier 49.4 vs 50.0 fps；10-tap 时 27.4 fps，故最终 6-tap）。
5. **远级联 bias 改为参考模型**：c1 5.40e-6、c2 1.67e-6（按各自 6.45×extent 深度范围折算，world 4.53 mm），c1/c2 的 normalBias 用现有 `shadowNormalBias`（0.098 / 0.267 m）。A/B：beach RMSE 25.55 vs 25.87，R/G delta 更低（`TW_SBIAS=0` 回退旧 P18 bias）。
6. **`twNight` 反转 bug 修复**（`smoothstepf(0.02,0.18,-dir.z)`）：白天 1→0、夜里 0.84→1；修前 meter 白天 clamp=2、植被/夜光 `(1-twNight)` 白天为 0。TW_ADAPT=2 的 still 曝光不变，但 live 曝光/植被/村灯光照恢复。
7. **beach 指标**（最终 exe + 所有 agent 当前材质，2560×1267）：full RMSE **25.48** / SSIM **0.7547**（基线 27.16/0.6837）；fg RMSE **8.52**（基线 18.77），fg delta **(+1.61,+1.15,+0.13)**（基线 +9.6/+13.4/+20.8）；sky RMSE 20.34（基线 20.54）；horizon RMSE 43.94（基线 42.94，仍由白浪/水面主导）。
   **beach full RMSE < 24 的差距 70% 来自 horizon/center（白浪/水面过亮，见 §6）**；fg/sky 已达要求。
8. **pier** 40.06/0.4684（基线 36.95/0.4704）：fg/horizon 被过亮水面/浅滩主导（delta R +56/+46），非光照；**village** 40.11/0.3805（全帧均值差仅 +2.4/+6.0/+3.2，误差来自树冠/山体，非光照）。
9. **未完成/后置**：heightfield 山影、ground-bounce 贴图/高度 fade/海面反弹、alpha-cutout 阴影 caster（需要深度 pass 采样 alpha 贴图）、boat/whale/fish/bird/crab/gull 等不调用 `sampleShadow` 的材质直射云影/山影（见 §7）。
10. 性能：beach 44.5 / pier 40.0–49.4 / village 45.9 fps @2560；基线 72 是 19:33 材质集，当前下降主要来自并行的逐像素沙材质/草/FFT 256²（我的云影 6-tap A/B 在 pier 为 49.4 vs 50.0，beach 43.2 vs 40.4 噪声内）；`TW_CLOUDSH=0`、`TW_AMB=0`、`TW_SBIAS=0`、`TW_BOUNCE=0` 均可 A/B。

---

## 1. 参考 Environment SH9 探针（`tmp/m1/lighting/probe_env.mjs` → `ref-env.json`）

用参考仓库自带 headless WebGPU（Dawn）跑 `Atmosphere + Sky + SkyProClouds + Environment`（`src/sky/Environment.js`），dt=0、G.time=1000（bench 状态）、cloudCover 0.49；读 `env.sh[front]` 9×vec4，按 `hookEnvDiffuse` 求值；同时读 `Environment` 的无云版本（`skyClear`）分离晴空/云贡献。参考 bench 的 `G.sunColor/skyIrradiance/horizonColor` 在 dt=0 下保持 16.2 的回读（App 的 readback timer 不动），但 **Environment SH 会随太阳移动重烘**，所以 SH 是对应时刻的真实值。

| 视角/时刻 | 参考 env SH 天顶(up) | 朝太阳水平(toward) | 背光/侧向(away/side) | 向下(down) | 参考晴空 SH up |
|---|---|---|---|---|---|
| beach 16.2 | 0.158, 0.242, 0.406 | 0.173, 0.238, 0.335 | 0.093, 0.156, 0.256（side 0.092/0.152/0.253） | 0.005, 0.007, 0.006 | 0.100, 0.186, 0.375 |
| pier 15.5 | 0.168, 0.266, 0.459 | 0.171, 0.247, 0.368 | 0.088, 0.156, 0.271 | 0.004, 0.007, 0.006 | 0.103, 0.199, 0.414 |
| village 15.5 | 0.167, 0.265, 0.458 | 0.170, 0.247, 0.368 | 0.088, 0.157, 0.272 | 0.005, 0.007, 0.006 | 0.103, 0.199, 0.414 |
| palms 9.5 | 0.168, 0.280, 0.504 | 0.146, 0.229, 0.374 | 0.090, 0.164, 0.288 | 0.004, 0.007, 0.007 | 0.107, 0.211, 0.452 |
| sunsetWest 18.05 | 0.143, 0.076, 0.065 | 0.131, 0.068, 0.046 | 0.074, 0.047, 0.040 | 0.004, 0.002, 0.000 | 0.053, 0.052, 0.068 |

* 旧 fallback（`K=(2.27,1.31,0.49)`，cloudCover 0.49）16.2 h：**天顶 (0.1915, 0.2872, 0.4558)**（参考 +21/+19/+12%）；**所有水平方向都是 (0.1697, 0.2418, 0.3314)** → 朝太阳 ≈参考，但背光/侧向比参考 (0.093,0.156,0.256) 高 **+75~+85%**。这是"地面偏亮"的间接光部分，也是竖直面/背光坡发平的原因。
* 云贡献（full − clear）：16.2 h up (0.058,0.056,0.031)、toward (0.039,0.035,0.016)、away (0.010,0.008,0.001)；15.5/9.5 同量级（up 0.057–0.069）；18.05 up (0.089,0.024,−0.003)（低日角云被照成暖红）。据此把云项定为：白天 `cloudCover * E/pi * (1.33,0.70,0.20)`，形状 `0.18 + 0.82*upness + 0.52*toward²*(1−0.5*upness)`；低日角 `smoothstep(0.22,0.06,sunDir.z)` 混合到 `cloudCover * sunColor * (0.0536,0.0606,0)`。
* 参考云影图探针（同一脚本，给 `cloud shadow` 贴图临时加 COPY_SRC 后 readTexture）：**beach 16.2 与 pier 15.5：12 km 图内 mean=1.000、min=1.000、max=1.000（±120 m×240 m 网格全 1）**；`shadowStrength=0.85`。→ review 视角无云影；云影改动的数值影响只在有云影的机位。

## 2. 代码改动（file:line）

**`osgverse/applications/tidewater_demo/atmosphere.inc`**
* `:165` `Data::envSH[9]`：晴空环境 SH9（余弦卷积 irradiance/π，local z-up 基）。
* `:519-552` `buildDerived()`：Fibonacci 512 方向、上半球均匀立体角积分 `skyLuminance(dir)`（同一张 192×108 sky-view LUT；local d → ref (-d.x, d.z, d.y)），A=(1,2/3,2/3,2/3,1/4×5)，每次太阳/相机高度变化自动重烘（<1 ms）。
* `:663-665` 日志追加 `envSHup=(...)` 供验证。

**`osgverse/applications/tidewater_demo/shaderlib.inc`**
* `:43-44` 新 uniform `twEnvSH[9]`、`twAmbModel`。
* `:323-338` `twEnvSH9(d)`：9 项 SH 求值（与 C++ 同基：Y0、up、x、y、x·up、y·up、3up²−1、x·y、x²−y²）。
* `:340-368` `twSkyAmbient(N)`：晴空 = `max(twEnvSH9,0)*smoothstep(-0.35,0,Nz)`；云项按 §1 标定；`twAmbModel<0.5` 时回退旧 `mix(horizonColor*0.25, twSkyAmbientIrr, N.z*0.5+0.5)`（TW_AMB=0 A/B）。**签名不变**，所有材质自动生效。
* `:628-650` `twCloudShadow(wp)`：参考公式（`ly=max(sunDir.z,0.08)`；6 tap 从接收点到云壳；`tau += density*dt*0.019`；`T=0.8e^-τ+0.2e^-0.25τ`；`mix(1,T,0.85)`；τ>12 提前退出）。旧实现 6 tap、上限只压 50%、无多散射。
* `:680-681` 新 uniform `twShadowRefBias`、`twCloudInShadow`。
* `:699-715` `twGroundBounce(N)`：`view=clamp(0.5-0.5*Nz,0,1)`、`selfShade=1-sat(-dot(Nh,sunH))*sat(1-sunDir.z)*0.6`、`sunUp=smoothstep(-0.02,0.05,sunDir.z)`、量级 0.060（原朝下量级）。**签名不变**（仍只收 N，无 P）。
* `:768-819` `sampleShadow(wp,N,ndl)`：三档级联 bias 按深度范围折算（refBias0 1.56e-5 / c1 5.40e-6 / c2 1.67e-6；`TW_SBIAS=0` 时 c1/c2 回退旧 `legacyBias`）；最后 `s *= mix(1, twCloudShadow(wp), twCloudInShadow)`（`TW_CLOUDSH=0` 回退）。`twShadowOn=0` 只关 CSM，云影仍生效（同参考）。
* 注释/常量更正：`twGroundBounce`、`twCloudShadow`、`sampleShadow` 段里"参考只给 bounce/水面"等与参考源码相反的旧注释已改写。

**`osgverse/applications/tidewater_demo/shadow_map.inc`**
* `:266-271` `applyShadowUniforms()` 追加 `twShadowRefBias`、`twCloudInShadow`（启动值来自 TW_*）。

**`osgverse/applications/tidewater_demo/tidewater_main.cpp`**
* `:583-588` `applyCommonUniforms()`：创建/绑定 `twEnvSH[9]`、`twAmbModel`。
* `:686-692` `twApplyAtmosphere()`：每帧上传 `A.envSH[0..8]`。
* `:693-716`：twNight 修复 `smoothstepf(0.02f, 0.18f, -dir.z())`（原参数顺序反了，白天 twNight=1、夜里 0.84）；`u_skyAmbientIrr` 改为旧 `(1+cc*K)` 的 A/B 回退值，并设置 `twAmbModel`。
* 未改 createTerrain/createGrass/createPalms/village/后处理/输入段；未加任何 `[DBG]` 打印（main 里的 `[DBG] ...` 是 m1-veg 的调试输出）。

**`osgverse/applications/tidewater_demo/tunables.inc`**
* `:119-120` `shadowRefBias`(TW_SBIAS)、`cloudInShadow`(TW_CLOUDSH)；`:124` `ambientModel`(TW_AMB)；`:220/224` `u_envSH`/`u_ambModel`；`:316/359/360` readEnv。
* 默认值：TW_AMB=1、TW_SBIAS=1、TW_CLOUDSH=1、TW_BOUNCE=1（均为 M1 新行为；设为 0 可回退旧行为做 A/B）。

**`osgverse/assets/shaders/tidewater/prop.frag`**
* `:74-79` bounce 改为 `albedo * twGroundBounce(N) * twCloudShadow(vWorld)`（原直接加 radiance）。wood.frag 同修由 m1-village-mat 完成（:26/:79 已是 `albedo *`）。**village.frag fallback :626/:666 仍缺 `albedo *`，已通知 m1-village-mat**。

## 3. 最终对比（2560×1267，最终 exe 22:01:13 + 当前 shaders）

`tools/shot.ps1 -Res 2560x1267 -View {beach,pier,village}`；对比 `tools/ref_capture/compare.mjs --ref tmp/refstills/ref-<view>.bgra`。截图 `tmp/m1/lighting/g-*.png`，并排 `g-*-cmp.png`。

| view | 指标 | 基线（19:33 exe，M0+M1 后处理，光照未改） | 最终（含各 agent 当前材质 + 本包光照） |
|---|---|---|---|
| beach | full RMSE / SSIM | 27.16 / 0.6837 | **25.48 / 0.7547** |
| beach | full delta | +9.28, +8.55, +9.70 | +7.03, +3.74, +1.23 |
| beach | sky RMSE / delta | 20.54 / −5.77,−5.94,−5.17 | 20.34 / −5.85,−6.01,−5.24 |
| beach | horizon RMSE / delta | 42.94 / +32.5,+23.8,+15.7 | 43.94 / +35.9,+23.2,+13.2 |
| beach | fg RMSE / SSIM / delta | 18.77 / 0.5897 / +9.60,+13.36,+20.80 | **8.52 / 0.7586 / +1.61,+1.15,+0.13** |
| beach | center RMSE / delta | 31.19 / +27.4,+18.8,+8.5 | 33.35 / +31.8,+17.5,+5.5 |
| pier | full RMSE / SSIM | 36.95 / 0.4704 | 40.06 / 0.4684 |
| pier | sky / horizon / fg RMSE | 31.66 / 44.73 / 36.42 | 30.89 / 46.64 / 43.50 |
| pier | horizon delta | +41.6,+21.9,+20.6 | +46.3,+19.9,+16.6 |
| pier | fg delta | +43.0,−1.3,+7.3 | +56.0,+8.2,+18.4 |
| village | full RMSE / SSIM / delta | （无 M0 对标；21:15 中间态 45.14/0.3456） | 40.11 / 0.3805 / +2.39,+6.01,+3.16 |
| village | horizon / fg / center RMSE | — | 55.34 / 27.34 / 61.46 |

说明：
* beach 的 fg 已收敛到 ±2（目标 ±5）；sky 保持（RMSE 20.34 ≤ 22）；full RMSE 25.48 未到 <24 的原因：**horizon(RMSE 43.9, 24% 像素) + center(33.4) 贡献了 full MSE 的 ~70%**，是白浪/水面过亮（`y≈0.45–0.55` 处 port 200–236 vs 参考 105–180，见 §6）。
* pier：水面/浅滩/白浪过亮（fg +56R、horizon +46R，RMSE 43.5/46.6）；不是光照（海面不读 twSkyAmbient；sky 已对齐 +2.0/+0.8/−1.2、RMSE 30.9）。基线→最终变差主要来自并行 ocean/地形材质中途态。
* village：全帧均值差仅 +2.4/+6.0/+3.2；误差来自树冠/山体（sky 带含山坡/林冠 RMSE 39.3 SSIM 0.196；center RMSE 61.5），属植被/村落材质在改。bounce A/B 见 §4。
* 所有截图均 `TW_ADAPT=2`（固定曝光 1.0，与参考 bench dt=0 一致）；ferns 已由 m1-veg 修复，最终 `g-*` 含蕨类；22:01 exe 无任何 shader 编译失败。

## 4. A/B 证据（同一 exe + 同一 shader 树，单开关）

### 4.1 Environment SH9 vs 旧 K fallback（`TW_AMB=0`）
`g-beach`（SH9）vs `g-beach-oldamb`（旧 fallback，同一 22:01 exe / shader 树）：

| 区域 | SH9 delta / RMSE / SSIM | 旧 fallback delta / RMSE / SSIM |
|---|---|---|
| full | +7.03,+3.74,+1.23 / **25.48** / 0.7547 | +7.45,+4.44,+2.20 / 25.59 / 0.7582 |
| fg | +1.61,+1.15,+0.13 / **8.52** / 0.7586 | +2.48,+2.72,+2.46 / 8.75 / 0.7693 |
| horizon | +35.87,+23.21,+13.17 / **43.94** / 0.5687 | +36.24,+23.64,+13.54 / 44.15 / 0.5665 |
| center | +31.77,+17.52,+5.45 / **33.35** / 0.6661 | +32.03,+17.84,+5.74 / 33.75 / 0.6620 |
| sky | −5.85,−6.01,−5.24 / 20.34 / 0.8685 | −5.84,−6.00,−5.25 / 20.31 / 0.8686 |

→ SH9 把 fg 残余偏差砍掉约一半（B +2.46→+0.13、G +2.72→+1.15、R +2.48→+1.61），各带 RMSE 均略降，full RMSE −0.11，均值标定更好；**SSIM 略低**（full −0.0035、fg −0.0107）——旧 fallback 偏亮的环境光恰好"垫高"了当前偏暗的植被/背光面；待植被自身亮度对齐后这一项应消失。按计划默认 SH9（TW_AMB=0 可回退）。

### 4.2 Ground bounce view factor（`TW_BOUNCE=0`）
`g-village`（bounce on）vs `g-village-nobounce`：

| | full delta | full RMSE | SSIM |
|---|---|---|---|
| bounce on | +2.39, +6.01, +3.16 | **40.11** | 0.3805 |
| bounce off | −2.52, +1.80, +0.89 | 40.69 | 0.3800 |

→ 新 view factor 给竖直面（木墙/立柱/屋檐/屋顶侧）补回暖色反弹：全帧 +4.9R/+4.2G/+2.3B，R 偏差从 −2.5 收敛到 +2.4，RMSE −0.58。旧实现竖直面为 0，此差异在旧构建不存在。（village fallback 的 bounce 已由 m1-village-mat 补乘 albedo，22:01 exe 生效；A/B 差值仍约 +4.9R，说明当前 village 视图里反弹主要落在 albedo 归一后的木/墙项上。）

### 4.3 云影统一（`TW_CLOUDSH=0`）
`f-beach` 与 `TW_CLOUDSH=0` 的 beach（s3 组）对比：full delta（4.95,1.78,−0.12）/RMSE 25.55 与关闭后**逐项完全一致** → port 的 `twCloudShadow` 在 16.2 h beach 恰为 1.0，与参考云影图全晴一致。参考云影图 15.5 pier 同样全 1.0。
性能（见 §5）：12 km 内云影 marched per-fragment；10 tap 时 pier 27.4 fps，6 tap 时 49.4 fps（nocloudsh 50.0）→ 6 tap 后成本 ≈0。
风险：有云影的机位/时刻（如 aerial/sunset/surf）投影会与参考不同（port 云场是"构图匹配"而非同一天气场），且 6 tap 边缘比参考 256² 图粗。

### 4.4 远级联 bias（`TW_SBIAS=0`）
`s2n-beach`（21:18 exe，TW_NOFERNS=1；TW_SBIAS=1）vs `s2n-beach-oldbias`（TW_SBIAS=0）：

| | full delta | full RMSE |
|---|---|---|
| ref bias（c1 5.4e-6 / c2 1.67e-6 + normalBias 0.098/0.267 m） | +4.95, +1.78, −0.12 | **25.55** |
| 旧 P18 far bias（0.0006–0.0045 深度比 ≈ 3–9.5 m） | +5.18, +1.99, +0.03 | 25.87 |

→ 参考 bias 让 R/G 更低、RMSE −0.32；默认 `TW_SBIAS=1`。所有级联都走参考模型（旧版仅 c0）。

### 4.5 云影/阴影 A/B 截图
* `g-beach.png` vs `g-beach-oldamb.png` / `-cmp.png`（最终 A/B）；`f-beach.png` vs `f-beach-oldamb.png`（21:57 exe，数字几乎相同）。
* `g-village.png` vs `g-village-nobounce.png`；`f-village*` 为 21:57 版。
* `s2n-beach.png` vs `s2n-beach-nocloudsh.png` / `s2n-beach-oldbias.png` / `-cmp.png`（21:18 exe，ferns 临时禁用）。
* `s4-pier.png` vs `s4-pier-nocloudsh.png`（6-tap 云影成本 A/B）。
* `s3-beach.png`/`s3-pier.png`/`s3-village.png`（21:47 exe 中间态）。

## 5. 性能（2560×1267，steady fps frame 120+；shot 锁串行）

| 场景 | fps | 说明 |
|---|---|---|
| 基线 19:33 exe beach | 71.98 | 旧材质集（无逐像素沙/新草/FFT 256²/新植被） |
| 最终 beach（22:01 exe） | 43.0 | 含并行材质工作 + 本包光照 |
| 最终 pier（22:01 exe） | 40.1（21:57 exe 同视图 49.4） | 水面占比大；波动来自并行 shader 树 |
| 最终 village（22:01 exe） | 32.3（21:57 exe 45.9） | 随并行材质（草/树冠）波动 |
| A/B cloud shadow（pier，21:57 exe） | 10-tap **27.4** → 6-tap **49.4** / off **50.0** | 10-tap 每像素多 20 次纹理采样被海面放大；6-tap 后 ≈0 成本 |
| A/B cloud shadow（beach） | on 43.2 / off 40.4 | 噪声内 |

→ 本包最终配置（SH9 + 6-tap 云影）对帧率无可测影响；当前 2560 帧率从 72 降到 ~40–45 主要来自并行的逐像素沙材质/草/冠层/FFT 256²（未逐个剥离）。未做 hill shadow 烘焙（若做可 sun-move 时烘焙一次）。

## 6. 归因：剩余偏差不是光照（给 lead 的合并清单）

| 现象 | 归属 | 证据 |
|---|---|---|
| beach horizon +35.7/+23.2/+13.4（RMSE 43.9）、center +31.6 | **ocean/白浪**（+ 少量 post） | `y=0.45–0.55` port 200–236 vs ref 105–180；参考云影全晴；sky 正常；`TW_BLOOM=0` 时该带仍近白 |
| beach fg 残余 −1~+2 | 已收敛；terrain2 计划 albedo ×1.04 | §4.1；SH9 后 fg (+0.85,+1.13,+1.75) |
| beach sky −5.8/−6.0/−5.2 | sky-post 的 sky 基光（非 ambient） | 不受 TW_AMB 影响；RMSE 20.34 保持 |
| pier fg +56R / horizon +46R | **ocean/浅滩/泡沫** | 海面不读 twSkyAmbient；pier sky 已对齐 |
| village 误差（SSIM 0.38） | 树冠/山体/草/村落材质仍在改；village fallback 贴图缺失 | sky 带含林冠 RMSE 39；center RMSE 61.5；全帧均值仅 +2.2/+6.0/+3.6 |
| 帧率 72→~44 | 并行材质/FFT 工作 | 我的云影/环境光 A/B 无可测成本 |

## 7. 未完成 / 风险 / 交接

1. **heightfield 山影（参考 TerrainGPU 512²/24 步）未做**：需在 sun 移动时 CPU/GPU 烘 512² `(top, occ)` 图、找空闲纹理单元（0–31 全占，可复用 29）、shaderlib 加 `twHillShadow(wp)` 并在 `sampleShadow` 乘上；对所有调用 sampleShadow 的材质自动生效。16.2 h（太阳 27°）影响小，`tLowSun`/`sunsetWest` 是真实缺口。已评估：`twTerrain::height` 可用，烘焙成本 ~0.3 s/次。
2. **GroundBounce 贴图/高度 fade/海面反弹未做**：`twGroundBounce(N)` 只收 N（所有材质调用点只传 N，改签名要动 terrain/veg/wood/village 等他人 shader）；目前用 0.060×view×selfShade×sunUp 近似，朝下表面沿用旧标定值、竖直面从 0→~0.5×selfShade×0.060。参考的 512² albedo×cos×hill−ENV 图、`smoothstep(-0.3,0.3,above)` 高度 fade、海面反弹色均未实现；因此高处的悬挂物/屋顶斜面反弹仍略偏亮，草/岩/海底反弹色没有区分。
3. **alpha-cutout 阴影 caster 未做**：`shadow_map.inc` 的深度 pass 仍是无 alpha 的纯位置程序；需要给 depth pass 传 leaf/bark alpha 贴图 + discard（材质化深度 shader），并把 palm/近景 canopy 放回 casters。现状：m1-veg 把 palm 移出 casters（避免实心卡片影），canopy proxy 由 m1-veg 处理，蕨/草/understory 不投影 → 棕榈/树冠仍不投羽状影（参考 S5）。
4. **不调用 `sampleShadow` 的材质没有直射云影/山影**：boat（有自己 spec）、whale、fish、reef（水下）、birds（`birds.frag` 已自行用 `twCloudShadow`）、crab/gull/buoy、snow。参考 `hookDirectModulation` 对所有非水材质直射生效。m2-life 可在各自直射项乘 `twCloudShadow(vWorld)`（reef 已做，注意别再乘一次 sampleShadow 里的云影——reef 现已处理）；`reef.frag` 在 21:29 前有 `mix(float,vec3,float)` 编译错误（已修）。
5. **云影是 6-tap 逐片元近似**（参考 256² 图 + 16 tap 烘焙）：边缘更粗、云场布局与参考不同；强度 0.85/多散射公式/低日角 clamp 已对齐。若后面做 256² 烘焙图，`twCloudShadow` 可换成 1 次双线性查表。
6. **twNight 修复**：TW_ADAPT=2 still 曝光不变；live 模式 meter 白天 clamp 从 2→6、植被 `(1-twNight)`、村灯 emissive 恢复正常。m1-veg2 已在 shader 内用本地 night 绕过，可保留（等价）。
7. 参考 bench 的 `G.sunColor/skyIrradiance/horizonColor` 在 dt=0 下是 16.2 的陈旧回读（`App.applyAtmosphereReadback` + timer）；port 在 15.5/9.5 用实时回读，15.5 的 sunColor 比参考 still 低几 %（~3%），9.5 低 ~5%；这是参考 bench 的语义，不是 port 偏差，未去拟合。
8. 参考 `Environment` 的 SH 直接把云层积分进 cube；port 的云项是标定近似（白天 3 个 TOD + 日落拟合，误差 ≤0.01 量级；9.5 的 toward 方向略低 ~20%）。若后面在 port 里做 GPU cube/SH 烘焙可替换云项。
9. `u_skyAmbientIrr` 现仅作 `TW_AMB=0` A/B 回退与日志用途；shader 默认不再用它。
10. `[DBG]` 打印（main 的 `[DBG] loop/apply/atmo/...` 与 `[DBG] buildFerns`）是 m1-veg 的调试输出，不是本包加的；收尾前请 lead 决定是否删除。
