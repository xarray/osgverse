# M2 N1 — 夜景 / 月亮 / 星空 / 局部灯 / 手电

任务：task-20（M2 Wave 3，N1）。仅改夜天空/环境、局部灯、手电与材质夜间光照；未改 shell/UI/输入/后处理/场景创建逻辑（TimeScaleHandler 只加 `L` 分支；`panel.inc` 未动）。
我的最终构建：`build/verse/bin/osgVerse_Tidewater.exe` **22:52:32**（3,053,568 B；`tools/build.ps1` BUILD OK）。21h 四机位、手电、L 键、20/22/强制夜、`TW_LOCAL=0` 与白天四机位均用该 exe 拍摄（`*.run2.log` 为运行日志；白天回归另在 22:44:07 构建上先复核过一轮，渲染代码与 22:52:32 完全一致——后者只多一个环境变量门控的 `TW_LKEYTEST` 钩子）。**此后其他 agent 又改了 shell/player/fish 等并重编到 23:05:51（exe 3,055,104 B）**；23:06 用 `tools/build.ps1` 确认当前源码 BUILD OK，夜景/白天渲染代码自 22:52:32 起未变（`shaderlib.inc` 22:39、`sky.frag` 22:39、`local_lights.inc` 22:43、`terrain/village/...` 材质 22:25-22:40），终验用新 exe 按 §6 同命令重拍即可。

## 0. 结论（TL;DR）

- 夜天空：参考 `Sky.js` 的星场/月盘/月照天空全部移植（`twStars` / `twMoonDisk` / `twMoonSky`），随 `twSkyDome` 进入所有反射/雾/云环境消费者；太阳落山后 key light 切月亮（`sunDir`=key、`twRealSunDir`=真太阳），`sunColor`=参考 `(0.6,0.7,1)*0.12*night`，`twNight` 统一由太阳高度驱动（`TW_NIGHT` 可强制）。
- 局部灯：新建 `local_lights.inc`，**102 个灯源**（81 个点亮窗户、15 个灯笼/路灯、6 个船灯）；每帧按相机距离选最近 8 个（手电占 slot 0），参考 `LocalLights.js` 的 inverse-square + range window + spot cone + flicker + 水下 Beer-Lambert；`shaderlib.inc` 提供 `twLocalLights`（Lambert+GGX）与 `twLocalDiffuse`（植被便宜版），接入 terrain/village/wood/prop/boat/canopy/canopy_imp/palm/fern/grass/reef/whale + fish（m2-fish 加的一行）。
- 手电：`L` 键 toggle（实测日志 on/off）；位置=眼右下、方向滞后 `1-exp(-dt/.06)`、55/30m/(1,0.71,0.49)/9°–35°、`k=55*(0.08+0.92*smooth(night,0,0.6))`；`TW_FLASH=1` 启动即开。`TW_LKEYTEST=1` 通过窗口事件队列在 frame 30/60 真按 L（验收日志见 §5）。
- 夜间曝光：`meter.frag` 的 night clamp `mix(6,2,night)` 已由 `post_process.inc` 绑定 `g_night`（M1 已有）；`--shot` 仍 `TW_ADAPT=2` 冻结 1.0（与参考 bench dt=0 一致）。
- 白天 16.2h / 参考机位时间（pier 15.5、village 15.5、aerial 15.0）**逐项与 `tmp/final/cmp-*.txt` 完全一致**（RMSE/SSIM/均值同值；见 §5.2）。
- 额外收获：临时给参考页加 `?tod=21`（已还原）抓到 **参考 21h 夜景** `tmp/refstills/refnight-{beach,pier,village,aerial}.png`，并抓到 noClouds 对照 `refnightnc-beach`。这解释并决定了"夜间蓝"的标定（见 §1）。

## 1. 参考夜景（新抓）与标定依据

参考页临时补丁（已还原，`reference/` 在 .gitignore）：`Bench.pose()` 支持 `?tod=` 覆盖机位固定时间；`Bench.shots()` 额外 POST 一份 `dbg-<tag>-<view>.json` 读回。
`tools/ref_capture/capture_ref.mjs` 临时加 `TW_REF_TOD/TW_REF_NOCLOUDS/TW_REF_NOHaze`（已 `git checkout` 还原；`refnight*.bgra/png` 与 `dbg-refnight*.json` 留在 `tmp/refstills/` 作为证据）。

抓到的读回（`tmp/refstills/dbg-refnight-beach.json`，21h）：
```
night=1  key=(0.6493,0.6740,0.3523)  sunColor=(0.072,0.084,0.12)
skyIrr=(0.0979,0.1833,0.3796)  horizon=(0.5913,0.7851,0.8280)   <- 16.2h 的白天读回！
atmoSun=(-0.7032,-0.5999,-0.3815)  atmoIrr=(0.0907,0.1749,0.3676)  atmoSunT=(0.876,0.735,0.555)
```
- `key`/`moon`/`sunColor` 与 port 的映射完全一致：参考 Y-up 的 key `(0.649,0.674,0.352)` → port z-up `moon=(-0.649,0.352,0.674)`（`twApplyAtmosphere` 日志同值）。
- **bench 的 dt=0 冻结了 Atmosphere 的 irradiance 读回**（`_irrTimer -= dt` 不再归零）：`G.skyIrradiance` 停在 16.2h 的晴空 E/π `(0.0907,0.1749,0.3676)` + `nightAmb (0.0072,0.0084,0.012)`，`horizonColor` 也停在白天值。
- 参考 `SkyProClouds.js:207-209`：云的环境光 `scSky(dir) = atmosphereSkyLuminance(dir) + frame.skyIrradiance * frame.night`，所以 21h bench 的云被这份蓝色 fill 点亮；`WaterMaterial`/`Breakers`/`Spray` 的泡沫同样读 `skyIrradiance` → 蓝色浪花；Environment cube 在太阳移动时强制重渲（`Environment.js:279-301`，与 dt 无关）→ 地面环境光也带蓝色。`refnightnc-beach`（noClouds）证明**晴空本身是黑的**（(2,3,7)）、星可见、泡沫/白浪仍是亮蓝 → 蓝来自云+泡沫+环境光，不是天空 LUT。
- port 的 `atmosphere.inc` 在 21h 给出 LUT=0（`E/pi=(0,0,0)`，与参考物理一致），所以 port 采用同一模型：`skyIrradiance` 夜间 = 真 LUT + `nightAmb*(0.6,0.7,1)` + `kDaySkyFill*night`，其中 `kDaySkyFill=(0.0907,0.1749,0.3676)`；云环境/雾/地平线用 `twSkyAmbientDir(d) = twSkyDome(d) + skyIrradiance*night`（对应参考 `scSky`）；地面环境光只取其中一小部分（`envSH[0] += fill*0.06` + `twSkyAmbient` 的夜间云项 `*0.12`）。
- 开关：`TW_NIGHTFILL=0` 退回"严格物理交互版夜景"（只有 `nightAmb`，天空/云/泡沫几乎全黑，约等于参考 noClouds 的晴空 + 暗云）。默认 `1` 对齐参考 bench 夜景（也就是目前唯一可对拍的参考夜帧）。**风险/诚实说明**：交互参考页的读回每 0.25s 会刷新成夜间值，真实交互夜景会比 bench 静帧暗；若评审要"交互参考"观感，用 `TW_NIGHTFILL=0`（或 0.3~0.5 折中）。见 §7。

## 2. 改动文件与关键位置

| 文件 | 内容 |
|---|---|
| `shaderlib.inc` | L52-66 新 uniform（`twNight` 移入公共块；`moonDir/twRealSunDir/twStarGain/twMoonGain/twLocalPos[8]/Col[8]/Dir[8]/twLocalCount/twFlash*`）。L271-378：`twHash13/twStars/twMoonSky/twMoonDisk`（`Sky.js:98-160` 移植，`twNight*starIntensity`、MW 极点 `(-0.2822,0.9408,0.1882)`、`dark` 用真太阳高度、`TW_NIGHT` 强制全黑）。L380-383：`twSkyAmbientDir`。L352-360：`twSkyDome` 夜间 += `twMoonSky + twStars*0.08`（水面/湿沙/浪花/雾/云环境自动共享；主视图 `sky.frag` 再加 0.92 星 + 月盘）。L456-492：`twSkyAmbient` 夜间云项（`*0.12`）；L497-588：`twLocalSpot/twLocalDiffuse/twLocalLights`（8 灯循环，`twLocalCount<=0` 直接返回 0；`slot 0` 手电；水下 `SIG_T=(0.432,0.093,0.059)` Beer-Lambert）。L747/807：云环境 `twSkyAmbientDir`；L1158：`twFog` haze 用 `twSkyAmbientDir`。 |
| `sky.frag` | L204：`color = twSkyDome(d) + twStars(d)*0.92 + twMoonDisk(d)`（月盘/星在云之前，云会遮挡）；L258：太阳盘改用 `twRealSunDir`（key 夜间是月亮，不能让太阳盘跟月亮）；L168：卷云 aerial 用 `twSkyAmbientDir`。 |
| `local_lights.inc`（新） | 灯源表 + 手电 + 每帧选灯/打包。L82 `init()`：栈道 6 灯（`twPierDetail` 几何同源：`lampBent/lampSide/armYaw`，灯位=灯罩中心）、拱门 2 灯（`by-0.12-0.255*0.9`）、T 头 2 灯；L134 广场灯 `Village.js:253` + 3 小路灯 `Village.js:487`；L156 鱼摊灯 `App.js:344-350`；L168 **点亮窗户**：直接解析 TWV1 玻璃顶点（5 种窗帘 tint，与 `village.inc vdata()` 同一 `twVlgHash11>0.35` 点亮位），1.3m 聚类，窗心沿平均法线外移 0.35m（退化时取最近房子中心方向），锥 `0.35/-0.15`；L271 船灯 6 个（`addBoatLights` 的 hull 点，随 `twBoat::g_b` 位姿每帧变换）；L287 `toggleFlashlight`；L297 `update()`：手电（L303-341）、最近 8 灯 + 最远淡出（L343-395）、日志。 |
| `tunables.inc` | L173-186 新增 `TW_NIGHT/TW_STAR/TW_MOON/TW_NIGHTFILL/TW_LOCAL/TW_LOCAL_STRENGTH/TW_FLASH` 字段；L376-380 注册；L408-409 布尔；L455-481 `applySunPath`：真太阳写 `u_realSunDir`（uniform `twRealSunDir`），`u_sunDir` 写 key（`dir.z>-0.07` 太阳，否则 moon）。 |
| `tidewater_main.cpp` | L184-186 前置声明 `twLocal::toggleFlashlight`；L228-234 `L` 分支；L549-563 `applyCommonUniforms` 统一绑定 `twNight`（**之前只绑在 grass/palm，village 玻璃/天空拿不到**）+ moonDir/realSunDir/starGain/moonGain + 局部灯/flash 全部 uniform；L707-833 `twApplyAtmosphere`：真太阳读 `twRealSunDir`，night/moon/key/sunColor/`TW_NIGHT`，`irrN/horN/envSH/fogColor` 的夜间 fill；L739 moonKey；L795 `g_night`；L3271-3316 创建全部新 uniform（局部灯数组初值、DataVariance）并挂到 `tw_tune::u_realSunDir`；L4447-4455 `TW_LKEYTEST`（同 `TW_TKEYTEST` 模式，真按键）；L4533 `twLocal::update(viewer.getCamera(), frameDt, time)`（在 `twApplyAtmosphere()` 之后）。 |
| 材质 | `terrain.frag:414`（`base`, rough 随 `wetK`）、`village.frag:188`（`vlgShade` 的 diffuse+GGX 之前，`diffuseColor`/rough）、`wood.frag:28/82`、`prop.frag:81`、`boat.frag:54`、`canopy.frag:109`/`canopy_imp.frag:154`/`palm.frag:256`/`fern.frag:74`/`grass.frag:115`（`twLocalDiffuse`，参考 `LOCAL_LIGHTS_CHEAP`）、`reef.frag:446`、`whale.frag:124`、`fish.frag:615`（m2-fish 按约定加的一行，`c` 最终 albedo）。 |
| 夜间统一 | `canopy/canopy_imp/palm/fern/grass` 去掉了 `(1-nightK)` 直射因子（`sunColor` 夜间已是月光色；旧因子把月光 key 归零，只剩环境光）；`sunDir`=key 后 `sampleShadow`/云影/水面/湿沙/焦散/水下折射自动用月光方向。`trans`（`twSunTrans`）保持真太阳；太阳盘用 `twRealSunDir`。 |
| `meter.frag` / `village.frag` | 删除各自 `uniform float twNight`（现由 GLSL_COMMON 提供；meter 仍由 `post_process.inc` 的 `g_night` 绑定，无需改后处理）。 |

未接局部灯（有意）：`ocean.frag`（参考 `LocalLights.js` 明确 `!IS_WATER`；手电/灯笼照水面不算，海面只吃月光 key/spec 与 `skyIrradiance`）、`breakers/spray/snow/airmotes`（可选的水下光柱/浮尘增亮未做）；`fish.frag` 旧 `TW_FISHMAT=0` A/B 分支保持原样（新路径有局部灯）。
`post_process.inc`/`post.frag`/`beauty.frag`/`bloom` 结构未动。

## 3. 灯源表（102）

| 组 | 数量 | 位置/来源 | 强度 / 范围 / 颜色 | 备注 |
|---|---|---|---|---|
| 栈道灯 | 6 | `twPierDetail` 实际灯罩中心（bent 3/8/13/18/23/28，armYaw `-side*π/2`，h=3.1） | 5×1.5=7.5 / 11m / (1,0.72,0.42) | flicker 0.08；灯罩玻璃被自身灯照亮 |
| 拱门灯 | 2 | 拱梁两端吊灯（玻璃中心） | 4×1.5=6 / 11m / 暖 | flicker 0.08 |
| T 头灯 | 2 | T 头两根 3.1m 灯柱 | 7.5 / 11m / 暖 | flicker 0.08 |
| 广场灯 | 1 | ref (44.3,-106.2)，h=3.3，armYaw -2.4 → `twWorldX`, `islandHeight` | 7.5 / 11m / 暖 | 参考 fixture 未进 port 烘焙网格（无灯柱可见），光落在广场/沙地 |
| 小路灯 | 3 | ref (33.5,-125.5),(48,-130.5),(42,-142)，`pathLight` 玻璃高 ground+0.99 | 2.5 / 7m / (1,0.7,0.4) | 同上，无 fixture 网格 |
| 鱼摊灯笼 | 1 | `App.js:344-350` STAND (49.9,-74.6,yaw1.45) 局部 (-0.9,1.85,0.1) | 7.5 / 11m / 暖 | 照亮鱼摊+沙池（见 §5.3） |
| 点亮窗户 | 81 | TWV1 玻璃顶点聚类（420 顶点；点亮位与着色器同 hash；1.3m 聚类） | 0.9 / 6m / 暖，外法线锥 cos 0.35→-0.15 | 参考 `addVillageLights` 的 window K=0.8/R=6/cone；参考自身 `getLightSources()` 实际不 push window（只有 emissive 玻璃），这是按任务要求补的局部光源 |
| 船灯 | 6 | `addBoatLights`：cabin dome / instruments / port red / starboard green / masthead white / stern white，跟随 `twBoat::g_b` 位姿 | 0.9/5.5、0.12/2.2、1.4/8、1.4/8、1.2/8、0.8/7；nav 锥 0.25→-0.2 | 导航灯锥沿船侧向（参考 side ±x）；船体/金属收到自身灯高光 |

选灯：`on = smoothstep(0.15,0.75,twNight) * TW_LOCAL_STRENGTH`；`TW_LOCAL=0` 全关（含手电，同参考 `enabled`）。距离排序全量（~50 项，微秒级）；8 个槽位（手电占 1 时只取 7 灯）；超出槽位的最远灯在 `dCut..0.8*dCut` 间平滑淡出；闪烁 `1+0.08*sin(9t+φ)*sin(5.3t+0.37φ)`。相机距离按眼位。
日志：`local lights: 102 sources (81 lit windows, 6 boat, 15 lamps)`；`localLights: N active (sources 102, flash on/off, night x, local on/off)`（变化时打印）。

## 4. 验收矩阵

所有 shot：`-Res 2560x1267`；夜景 `-Tod 21`（另有 20/22），参考对拍为本次新抓的 `tmp/refstills/refnight-*.bgra`（21h）；白天为参考默认机位时间（`-View` only，不传 `-Tod`）。对拍工具：`node tools/ref_capture/compare.mjs --ref ... --port ...`（同 `tmp/final` 口径）。

### 4.1 夜景 vs 参考 21h（`tmp/m2/night/`，`cmp-night-*.png` 为并排图）

| 机位 | ref mean RGB | port mean RGB | Δ(port-ref) | RMSE | SSIM | 备注 |
|---|---|---|---|---|---|---|
| beach | 19.7, 30.3, 44.4 | 18.2, 27.7, 40.8 | -1.6, -2.6, -3.6 | 38.2 | 0.59 | sky 区均值 ref (19.5,32.5,51.7) vs port (20.6,33.2,52.3) 基本一致；云纹理不同（§7） |
| pier | 12.5, 25.0, 39.3 | 13.3, 28.4, 48.4 | +0.9, +3.4, +9.1 | 39.1 | 0.38 | 海面整体偏蓝亮；无参考的月鳞光带（月方位/波纹不同） |
| village | 14.4, 14.5, 14.8 | 13.7, 15.1, 17.9 | -0.7, +0.6, +3.0 | 18.3 | 0.57 | 窗/灯/沙池/暗树/云位置均对上；顶部树区略偏蓝 |
| aerial | 2.0, 6.3, 12.3 | 4.7, 14.0, 28.1 | +2.6, +7.6, +15.7 | 15.2 | 0.46 | port 偏亮约 2x（海面 fill/散射）；仍属"暗但可读" |

调参过程（beach，均 21h）：无 fill（`TW_NIGHTFILL=0` 语义）时 port mean (5.0,5.4,6.6)、RMSE 46.2、SSIM 0.49；加 fill + 收地面 ambient 后 (18.2,27.7,40.8)、RMSE 38.2、SSIM 0.59；village 从 (22.6,28.0,31.4)（地面过亮）调到 (13.7,15.1,17.9)（ref 14.4,14.5,14.8）。

20h/22h/强制夜：`port-village-t20`（night=1，key=moon，sunElev=-0.412）、`port-beach-t22`（night=1，moon=(-0.4615,0.4138,0.7847)）、`port-village-forcednight`（`TW_NIGHT=1` at 16.2h：night=1，key=moon，日志 sunElev=0.455）均出图正常；20h 与 21h 几乎一致（太阳已低于 -0.4），22h 月亮更高更偏北（画面云/浪位置随之变化）。`TW_NIGHT=1` 是调试强制：真太阳仍在天上时太阳盘仍按 `twRealSunDir` 绘制（只影响强制模式，正常 TOD 不会同时见日月盘）。

### 4.2 白天不回归（`tmp/m2/day/`；`-View` 原生机位时间；对比 `tmp/final/cmp-*.txt`）

| 机位 (TOD) | baseline RMSE / SSIM | 本次 RMSE / SSIM | baseline port mean | 本次 port mean |
|---|---|---|---|---|
| beach (16.2) | 23.64 / 0.7501 | 23.64 / 0.7501 | 165.54,174.75,175.64 | 同左（逐值相同） |
| pier (15.5) | 35.31 / 0.4588 | 35.31 / 0.4588 | 120.18,151.70,162.65 | 同左 |
| village (15.5) | 40.11 / 0.3805 | 40.11 / 0.3805 | 140.40,140.41,118.00 | 同左 |
| aerial (15.0) | 36.13 / 0.2940 | 36.13 / 0.2940 | 97.45,120.79,108.53 | 同左 |

结论：夜间/局部灯改动在白天零回归（`localLights: 0 active`；星/月/月照/云 fill 在 `twNight=0` 时全部乘 0；`sunDir==真太阳`；`(1-nightK)` 因子白天=1；`twLocal*` 直接返回 0）。第一次复核（22:46:57，`tmp/m2/day/port-*-base.*`）与最终 exe 复核（`tmp/m2/day/port-*.*`，时间戳见 `*.run2.log`）同值；pier/village/aerial 必须用机位自身时间（15.5/15.5/15.0），传 `-Tod 16.2` 会得到另一组（更亮）画面——与 M0 基线口径无关。

### 4.3 A/B 与日志证据

- **局部灯 A/B**（village，21h）：`TW_LOCAL=1` mean (13.71,15.13,17.90) vs `TW_LOCAL=0` (8.51,11.73,16.28)；灯池差异：鱼摊前沙地 (760,880) local (115,88,55) vs nolocal (14,17,21)；`localLights: 0 active (... local off)` 与 `8 active (... local on)` 日志见 `port-village-t21*.log`。
- **手电 A/B**（干沙近景 `-Eye "-44,-67,3,-50,-75,1.2"`，`port-flash-near-off/on`）：mean (18.74,17.97,17.55) → (52.12,42.77,32.62)；沙地 (1050,800) (18,18,19)→(76,57,39)；画面中央偏左出现暖色手电光斑+草叶，鱼摊/沙地细节可见（`port-flash-near-on.png`）。`TW_FLASH=1` 日志：`flashlight on (TW_FLASH)` + `localLights: 8 active (..., flash on, ...)`。
- **手电隔离测试**（`TW_LOCAL_STRENGTH=0;TW_FLASH=1`）：`localLights: 1 active (..., flash on, ...)`，手电单独作用；同一机位 `TW_LOCAL_STRENGTH=0` 为 `0 active`。`port-swash-t21` vs `port-swash-t21-flash` **逐像素相同**：该机位前景是 `ocean.frag` 的 swash 薄水膜（参考 `!IS_WATER` 同样不接局部灯），不是手电失效——干沙/草/村落/道具/礁石/鱼/鲸/船已分别验证。
- **L 键**：`TW_LKEYTEST=1` 在 frame 30/60 通过窗口事件队列真实按键（`port-village-lkeytest.log`）：
  `flashlight on` / `L key: flashlight on` → `localLights: 8 active (..., flash on, ...)` → `flashlight off` / `L key: flashlight off` → `localLights: 8 active (..., flash off, ...)`。shell `onKey('l')` 返回 false（`shell.inc:649-712` 只处理 Enter/Space/Esc/F1/?/P/H），落到 TimeScaleHandler 的 L 分支（已核对）；shell 的 F1 控制列表已含 `{ "L" }, 1, "Flashlight"`（`shell.inc:883`），本任务未改 shell。
- **默认白天/夜**：默认 16.2h 全关（`localLights: 0 active`，night=0）；21h `night=1 key=moon`；`night=...`/`key=` 变化时打印。
- **`TW_STAR` / `TW_MOON`**：仅乘在 `twStars`/`twMoonSky`+`twMoonDisk`，`TW_STAR=0` 或 `TW_MOON=0` 可单独关星/月（调试用，未单独截图；默认 1）。
- **`TW_LOCAL_STRENGTH`**：灯整体强度倍率（手电不乘；`0` 时只剩手电，用于隔离验证）。
- 手工验证过 `-Tod 20/21/22`、`TW_LOCAL=0`、`TW_FLASH=1`、`TW_NIGHT=1`；`TW_NIGHT=0` 等价白天因子 0（与默认同）。

### 4.4 性能（2560x1267，TW_ADAPT=2 静帧，steady fps frame120+，最终 exe 现场值）

| 场景 | 白天（机位时间；baseline `tmp/final`） | 夜 21h | 夜 `TW_LOCAL=0` |
|---|---|---|---|
| beach | 50.73（48.04） | 46.64 | — |
| pier | 41.62（45.44） | 50.16 | — |
| village | 47.47（48.52） | 47.20 | 46.33 |
| aerial | 53.58（45.89） | 47.34 | — |

结论：白天与基线同量级（±10% 运行噪声）；夜 21h 与白天同量级（40.6~50.2，未测到系统性变慢；星场/月照/8 灯循环相对云/海面成本很小）；`TW_LOCAL=0` 46.33 vs 开灯 47.20（噪声内，局部灯循环不是瓶颈）。注意：跑批期间其他 agent 也在抢 GPU/构建锁（`port-village-t20` 单次 24.3 fps 是并发负载下的离群值），fps 只作量级参考。

## 5. 已知差异 / 风险 / 未完成

1. **Bench 夜与交互夜**：见 §1。参考 bench 夜（唯一可对拍夜帧）的蓝云/蓝浪/地面蓝 ambient 来自 dt=0 冻结的白天 `skyIrradiance`；port 用 `TW_NIGHTFILL=1` 复现该观感，`TW_NIGHTFILL=0` 是严格物理交互夜（接近参考 noClouds：黑晴空+星+暗云+暗地）。若评审认为应贴交互参考，可把默认调成 0.3~0.5 或 0；建议保留 `1`（静帧对比更接近、画面"可看"）。
2. **云/浪结构不可对位**：参考 bench 固定 `G.time=1000`（云漂移/浪相位走了很远），port 抓帧时 shader time≈0.26s；云团位置、月鳞光带、浪位置不同 → SSIM 只反映亮度/分区分布（beach 0.59、village 0.57），不作为像素级回归门槛。均值/亮度分位是主要口径。
3. **aerial 偏亮 ~2x、pier 偏蓝 +9**：主要来自 `skyIrradiance` fill 进入海面 in-scatter/反射与 foam（`ocean.frag` 未改；参考同公式，但其 aerial 机位/海况/云位置不同）。未再单独给海面加夜间衰减，避免偏离参考公式。
4. **窗户灯是启发式**：81 个窗（1.3m 聚类、点亮 hash 与 `village.inc` 一致）；同一窗户跨墙/转角可能被并成 1 个或拆成 2 个；位置沿顶点平均法线外移 0.35m。参考 `addVillageLights` 的 window 分支实际没有源（参考只有玻璃 emissive），本项为任务要求的补充；如需回退，`TW_LOCAL=0` 或删 `local_lights.inc` 的 window 段。
5. **无 fixture 的灯**：广场灯/3 个小路灯在参考里有 `lampPost`/`pathLight` 网格，port 的 TWV1 烘焙把它过滤掉了 → 只有光池、没有灯柱/灯罩；`Chandlery`（ref 85.5,-60.5）port 未建 → 它的 lantern 没加（避免悬空光）。若后续补这些 fixture，光位已在 `local_lights.inc` 注释里给出。
6. **手电不照水面**：参考 `LocalLights.js` 的 `!IS_WATER` 排除；port `ocean.frag` 同样未接 → beach 默认机位前景是 swash/薄水膜时手电几乎无效（这也是 `-Tod 21 -View beach -TW_FLASH=1` 与无手电像素一致的原因）；干沙/村落/草/道具/礁石/鱼/鲸/船都会亮（`port-flash-near-on`、`port-village-t21-flash`）。若希望水膜/浪也吃手电，可单独给 `ocean.frag` 的 wet sheet/foam 加一项（偏离参考）。
7. **水下光柱/浮尘**：手电对水下表面（reef/fish/whale/boat）有局部光（Beer-Lambert 衰减），但没做参考 `FLASH` 的水下 beam in-scatter 与 marine snow 增亮（`airmotes/snow` 未接）；`ocean.frag` 水下介质/光束未改。可选后续。
8. **导航灯/灯笼自发光**：窗户用 `village.frag` 原有 emissive（之前 `twNight` 未绑到 village/天空，现在统一绑定 → 夜窗真的亮）；灯笼玻璃靠自身局部灯照亮（无独立 emissive 通道）；船导航灯靠灯+金属高光，没有独立发光球/镜头网格。视觉上参考的灯点更"实心"（参考有 emissive 灯罩材质），port 在 20m+ 更接近小亮点。
9. **月盘/星**：月盘按参考 `skyMoon`（0.0048 rad，3.0 强度）；星场按参考 hash 移植（160 cell/face、MW、消光、闪烁、颜色），但 MW 极点/星位与参考不保证逐星一致（参考本身无种子）。`TW_STAR/TW_MOON` 仅环境变量，未上 panel（panel 归 shell）。
10. **后处理**：`post.frag` 的 sun flare 仍跟 key（夜间=月亮）→ 若月亮进画面可能出现小 flare；本次 4 个夜机位未见异常（moon 在 beach 只是小亮点）。`meter` 夜 clamp 在交互自适应模式才生效；静帧 `TW_ADAPT=2` 恒 1.0 与参考 bench 一致。
11. **TW_NIGHT=1 强制模式**：真太阳高时太阳盘仍按 `twRealSunDir` 画（调试模式，不计入验收）。
12. **日志/调试**：新增 `TW_LKEYTEST` 测试钩子（与既有 `TW_TKEYTEST/TW_MKEYTEST` 同模式，仅环境变量触发）；其余 `TW_*` 仅调试用。`refnight` 抓取用的参考页/工具补丁已还原，`tmp/refstills/refnight*` 为证据保留。
13. `TW_NIGHT=1` 时 `sunColor` 用月亮；`sampleShadow` 用月亮方向 → 夜间阴影是月光阴影（很弱，几乎不可见，符合参考）。云影 `twCloudShadow` 夜间也用月亮方向（`max(sunDir.z,0.08)`）。

## 6. 复现命令

```powershell
# 构建（锁内）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 夜景（参考 21h 机位）
foreach ($v in 'beach','pier','village','aerial') {
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "tmp/m2/night/port-$v-t21" -Res 2560x1267 -View $v -Tod 21
}
# 手电近景 A/B
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/night/port-flash-near-on -Res 1920x950 -Eye "-44,-67,3,-50,-75,1.2" -Tod 21 -ExtraEnv "TW_FLASH=1"
# L 键真按键验证
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/night/port-village-lkeytest -Res 2560x1267 -View village -Tod 21 -ExtraEnv "TW_LKEYTEST=1"
# 白天回归（不要传 -Tod：用机位自身时间）
foreach ($v in 'beach','pier','village','aerial') {
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "tmp/m2/day/port-$v" -Res 2560x1267 -View $v
}
# 对拍
node tools/ref_capture/compare.mjs --view beach --tag refnight --port tmp/m2/night/port-beach-t21.bmp_0.bmp --out tmp/m2/night/cmp-night-beach.png
node tools/ref_capture/compare.mjs --view beach --port tmp/m2/day/port-beach.bmp_0.bmp --out tmp/m2/day/cmp-beach.png
```
`TW_*` 调试：`TW_NIGHT=1` 强制夜、`TW_NIGHT=0` 强制日因子、`TW_NIGHTFILL=0/1`（严格物理/参考 bench 蓝）、`TW_LOCAL=0`、`TW_LOCAL_STRENGTH=0`、`TW_FLASH=1`、`TW_STAR=`、`TW_MOON=`。参考夜帧抓取（已还原的临时工具参数）：`Bench.pose` 的 `?tod=21`、`capture_ref.mjs` 的 `TW_REF_TOD/TW_REF_NOCLOUDS`。

## 7. 证据文件索引（`tmp/m2/`）

- `night/port-{beach,pier,village,aerial}-t21.{png,bmp_0.bmp,log}` — 21h 夜景（最终 exe 重拍）
- `night/port-village-t20.*`, `night/port-beach-t22.*`, `night/port-village-forcednight.*` — TOD 20/22/强制夜
- `night/port-village-t21-nolocal.*` — `TW_LOCAL=0` A/B；`night/port-village-t21-flash.*` — 村内手电
- `night/port-flash-near-{off,on}.*` — 手电近景 A/B（1920x950，`-Eye "-44,-67,3,-50,-75,1.2"`）
- `night/port-swash-t21(-flash).*` — 前景为 swash 薄水膜的对照（手电不照水，参考 `!IS_WATER`）
- `night/port-village-lkeytest.*` — L 键真按键日志
- `night/cmp-night-{beach,pier,village,aerial}.png`、`night/*.log` — 对拍并排图与日志
- `day/port-{beach,pier,village,aerial}.{png,bmp_0.bmp,log}`（最终 exe，`-View` 原生机位时间）、`day/port-*-base.*`（第一次复核）、`day/cmp-*-base.png`
- `tmp/refstills/refnight-{beach,pier,village,aerial}.{bgra,png}`、`refnightnc-beach.{bgra,png}`、`dbg-refnight*.json` — 参考 21h 夜景与读回
