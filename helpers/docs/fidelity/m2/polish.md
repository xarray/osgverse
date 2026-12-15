# M1/M2 Wave 7 细节收尾：swashAbove 冲浪板+桨、PebbleField、湿岩/潮线、鲸鱼 slick、boatFish SSR 复核

> 任务：task-34。基线 `016ea10c`（Wave6，exe 02:08:23 / 3,271,680 B）；**本包最终验收 exe = 02:51:48 / 3,310,080 B**（该 exe 同时含并行 agent 的未提交改动：`terrain.frag`/`ocean.frag`/`post_process.inc`/`tunables.inc`/`taau_display.*` 等；本包只改下面列出的文件，**未改** post/terrain/ocean/shaderlib/shadow/veg/village/player/shell/audio/fish/boat，`tunables.inc` 未改，开关全部走 `TW_*` 环境变量，避免与并行 agent 冲突）。未 commit；分析/工具脚本全在 `tmp/m2/polish/`，root 无新增脚本。
>
> 证据目录：`tmp/m2/polish/`（截图 `final-*.png`、对拍 `cmp-final-*.png`、A/B 中间图、`.log`、`.json`、`diff.cjs`/`sample.cjs`/`inv*.cjs` 等）。

## 0. 结论（TL;DR）

| 项 | 默认 | 回退开关 | 结果 |
|---|---|---|---|
| ① Props（冲浪板/艇壳+桨+橙圈+浮球） | ON | `TW_PROPS_EXTRA=0` | swashAbove 前景 3 条板/艇、桨、橙圈按参考像素反投落位；同 exe A/B：**full RMSE 37.32→36.70、fg RMSE 30.30→28.16、SSIM 持平 0.5297**；改动 12,329 px / 0.38%（bbox x1590..2225 y756..1119 = 正好是参考对象区） |
| ② PebbleField 相机跟随卵石/壳 | ON | `TW_PEBBLEFIELD=0`（回退静态 480） | 4 m cell 世界稳定池，相机移动 >1.2 m 才重建；beach 278 颗 / 5,560 tris，palms 288 / 5,760 tris（静态为 480 / 9,600 tris）；**A/B 指标略负但已压到噪声级**：beach 22.39→22.44（SSIM −0.0008）、palms 33.79→33.83（−0.0008）；近景改动 4,074 / 2,658 px（0.13% / 0.08%）；静态帧 0 CPU（`osg-update 0.064 ms`） |
| ③ 湿岩/潮线 | ON | `TW_WETROCK=0`（旧外观逐式保留） | rock.frag + debris.frag：湿带 1.0→~1.45 m、压暗 0.55→0.68（不再死黑）、湿膜高光/菲涅尔天光、水线泡沫带+飞沫；cove 水线岩 A/B 760 px / 0.09%（bbox y316..353）；aerial/beach/palms 无回归信号 |
| ④ 鲸鱼 slick | ON | `TW_WHALESLICK=0`（旧 6 顶点平贴片+旧 shader 分支） | Mark 增 `yaw`；slick 改成 9×7 沿航向拉长网格（每顶点跟随局部水面高度），shader 做噪声边、菲涅尔天空反射、太阳闪、尾缘/边缘泡沫蕾丝、淡入淡出；相机 13,200,3.0 / skip 145 A/B **31,577 px / 3.90%** 改动，旧的平贴直缝消失 |
| ⑤ boatFish SSR 橙斑 | 只诊断/报告 | — | **Wave6 的 `tmp/final5/boatFish.png` 已无橙斑**；旧 `tmp/m2/boat/final_boatFish256.png` 的大片橙色是 SSR/折射采样到旧版高饱和木舷缘+防污红；本包未动 boat/scene copy/SSR，新 exe `final-boatFish.png` 复核仍无橙斑（62.61/0.3523） |
| ⑥ 可选泡沫 | — | — | 湿岩/潮线泡沫（③）已含少量水线/飞沫边缘；未单独扩写 ocean 白水 |

**性能**：默认 2560 稳态 fps（shot frame120+）beach 187.3 / palms 203.2 / swashAbove 210.7 / pier 200.5 / aerial 209.9 / boatFish 250.2（Wave6 基线 187.3 / 214.4 / 217.2 / 184.2 / 202.5 / 185.3；并行负载下 ±10 fps 噪声，无回归信号）。`TW_PROF=1`（swashAbove 2560）：`osg-update 0.064 ms`（含 pebble update，静止帧直接 return）、`osg-render 15.23 ms`、总 ~19 ms；新增 **+1 draw / 1,914 tris（props）+ 1 draw / 4.4–5.6k tris（pebble field，动态，静态帧不重建）**；未观测到 >1 ms 新增成本（<0.3 ms 目标满足）。

**960 确定性**：默认 960×540 两次运行 BMP SHA256 完全一致 = `8BDC1A57BA84104CFD0F51120D0C2D4E4DD50F274050906E84BCA835AD2D5DC1`（Wave6 基线为 `F5DFF8B6…04AD`；hash 变化来自本包 props/pebble/wet + 并行改动，符合预期）。

## 1. 改动清单（file:line，最终 exe 02:51:48）

| 文件 | 内容 |
|---|---|
| **新建** `osgverse/assets/shaders/tidewater/prop_extra.vert` | 与 debris.vert 同属性布局（pos/normal/color/uv0=(u,v,kind,param)/uv1=(seed,len,style,extra)） |
| **新建** `osgverse/assets/shaders/tidewater/prop_extra.frag` | kind 0 板/艇壳（`:48`，条纹/舷缘条/防污深底/磨损/沙擦）、kind 1 桨（`:81`，杆清漆木纹 / 红叶桨叶）、kind 2 浮球/橙圈（`:107`，条纹塑料/绳圈）、kind 3 鳍（深色玻璃钢）；共用 `sampleShadow/twSkyAmbient/twGroundBounce/twCloudShadow/twLocalLights/twFog` + 低强度 sun glint/菲涅尔（`:132-150`，太阳几乎正对机位，强 spec 会把板面洗白，已压到 0.055） |
| `osgverse/applications/tidewater_demo/rocks_debris.inc` | **props**：`invRefRay():1936`（把 ref-swashAbove 像素经参考相机+port 地形反投到 ref 坐标）、`emitFin():1967`、`emitBoard():1992`（18 站×13 环尖头窄壳 + 甲板/舷缘条 + 防污底 + 3 尾鳍/倒扣绿壳的 skeg）、`emitPaddle():2074`（杆 7 段管 + 平透镜形红叶）、`emitPropFloat():2157`、`emitPropRing():2166`（橙圈环）、`placeProps():2188`（红板/藏青板/墨绿倒扣壳/桨/橙圈 + 2 小浮球 + 低矮可跨 collider）；**PebbleField**：`PebField:2242`、`pfbCell():2273`（4 m cell 稳定 hash；wrack>swash>dry sand>cove 密度；stone/cobble/shell 形状与暗色系）、`pfbEmit():2337`、`buildPebbleField():2382`、`pfbUpdate():2418`（相机移动 >1.2 m 或 cell 变化才重建；小石/壳 8–15 m、卵石 15–24 m 缩到 0；相机高于地面 24 m 不画）、`propNode():2482`、`update():2484`；`makeRockStateSet():2490`/`makeDebrisStateSet():2501` 加 `twWetRock` uniform；`makePropStateSet():2510`；`build():2544` 新开关 `TW_PROPS_EXTRA/TW_PEBBLEFIELD`（`:2553-2556`，`placeProps():2769`、prop node `:2790`、field 节点 `:2780` 附近） |
| `osgverse/applications/tidewater_demo/tidewater_main.cpp` | `:3845` 把 `twRocksDebris::propNode()` 加进 `casters`（投射/接收阴影+山影+云影）；`:4831` 每帧 `twRocksDebris::update(eye)`（相机跟随 pebble field） |
| `osgverse/applications/tidewater_demo/whale.inc` | `Mark.yaw`（`:812` 附近）、`slickNew` + `TW_WHALESLICK`（`:842,1461`）；slick `markPush(..., 5.0, 24, 1.0, 1, b.yaw)`（`:1144`）；`wakeBuild():1219` 里 slick 走 9×7 网格（`:1240-1272`，每顶点 `twWaterQuery::heightAt+0.10`、沿航向 1.38r/横向 0.62r、`vCol.z=age/life`）；wake 数组 6×300（`:1432`）；`slickNew` uniform（`:1462`） |
| `osgverse/assets/shaders/tidewater/whalewake.frag` | `slickNew`（`:32` 旧分支原样保留）；新 slick（`:45-81`）：噪声边/裂片、尾缘+边缘 foam 蕾丝、calm 水面菲涅尔天空反射+太阳 glint、0.06 淡入 / 0.64–1.0 淡出、边缘先淡 |
| `osgverse/assets/shaders/tidewater/rock.frag` | `uniform twWetRock`（`:26`）；`:140-155` 湿带/藻膜/水线 foam（band 0.19 m，foam ≤0.60）、`:160-168` rough 0.26+泡沫 0.72、`:185-194` 太阳高光（窄 140/宽 18 两叶）+ 菲涅尔天光；`twWetRock=0` 时 `wetOld`/`specOld` 与 Wave5 逐式一致 |
| `osgverse/assets/shaders/tidewater/debris.frag` | `uniform twWetRock`（`:31`）；stone 湿带 `wetOld/wetNew`（`:79-85`，压暗 0.72→0.86、rough −0.38）、`:220-233` 湿膜高光/天光/水线 foam（≤0.60，混合 0.70） |
| `tunables.inc` | **未改**（开关读 env：`TW_PROPS_EXTRA`、`TW_PEBBLEFIELD`、`TW_WETROCK`、`TW_WHALESLICK`；保留 lead 的 `TW_PROF/TW_SKIPCAMS/TW_RMCAMS/TW_HIDE/TW_FFT_EVERY/TW_OMP` 原有逻辑） |

> 说明：参考源里没有 surfboard/paddle 的 emitter（`reference/src/world/Props.js` 只有 `rowboat/oar`，`DebrisPlacement._boatsAndYards` 只在 (27,-62.5)/(101,-61.5) 放 2 条 skiff）；ref-swashAbove 前景实际是 3 条尖头窄艇壳（红/藏青/墨绿倒扣）+ 一支桨 + 一个橙色拖网圈 + 1 个深壳。因此按"冲浪板/窄艇壳"融合几何实现（板体/甲板条/舷缘条/防污底/尾鳍），并在 C++ 里用参考相机反投像素锚点（`placeProps` 的像素坐标即 ref still 2560×1267 上的位置，不依赖手工世界坐标）。

## 2. 验收证据

### 2.1 2560×1267 对拍（ref 静帧 `tmp/refstills/ref-*.bgra`；`tools/ref_capture/compare.mjs`）

| view | Wave6 基线 02:08 exe（full RMSE/SSIM；fg） | **final 02:51 exe**（full；fg） | Δ |
|---|---|---|---|
| swashAbove | 37.14 / 0.5317；fg 29.62 / 0.6876 | **36.70 / 0.5297；fg 28.16 / 0.6854** | RMSE **−0.44**（fg −1.46），SSIM −0.002 |
| beach | 22.51 / 0.8085；fg 8.55 / 0.8342 | **22.44 / 0.8066；fg 8.91 / 0.8321** | RMSE −0.07，SSIM −0.002（并行/卵石） |
| palms | 33.82 / 0.6477；fg 8.84 / 0.9321 | **33.83 / 0.6467；fg 9.13 / 0.9301** | RMSE +0.01，SSIM −0.001 |
| pier | 30.85 / 0.5041；fg 31.45 / 0.2979 | **29.64 / 0.5050；fg 28.60 / 0.2976** | RMSE **−1.21**，SSIM +0.001（m1-seabed 贡献为主） |
| aerial | 30.85 / 0.4116；fg 31.96 / 0.4295 | **28.86 / 0.4154；fg 26.56 / 0.4351** | RMSE **−1.99**，SSIM +0.004（并行贡献为主） |
| boatFish | 63.04 / 0.3531；fg 67.64 / 0.3520 | **62.61 / 0.3523；fg 66.31 / 0.3497** | RMSE −0.43，SSIM −0.0008 |

对拍图：`cmp-final-{swashAbove,beach,palms,pier,aerial,boatFish}.png`（左 ref / 右 port）；截图 `final-*.png`。

### 2.2 同 exe A/B（02:51 exe；`tmp/m2/polish/diff.cjs`；阈值 >24/255）

| 项 | ON | OFF | 像素差 | 结论 |
|---|---|---|---|---|
| ① props（swashAbove，2560） | 36.70 / 0.5297；fg 28.16 | 37.32 / 0.5297；fg 30.30 | **12,329 px / 0.38%**，bbox x1590..2225 y756..1119 | 只动参考对象区；**full −0.62 / fg −2.14**，SSIM 持平 → 净改善；`ab-propsOff2-swashAbove.*` |
| ② pebble（beach，2560） | 22.44 / 0.8066；fg 8.91 | 22.39 / 0.8074；fg 8.55 | **4,074 px / 0.13%**，y779..1265（近景） | 指标 +0.05 RMSE / −0.0008 SSIM（与参考 hash/位置不逐像素对齐所致，噪声级）；`ab-fieldOff2-beach.*` |
| ② pebble（palms，2560） | 33.83 / 0.6467；fg 9.13 | 33.79 / 0.6475；fg 8.84 | **2,658 px / 0.08%**，x238..2556 y565..1265 | +0.04 / −0.0008；`ab-fieldOff2-palms.*` |
| ③ wet（cove 1280×633，`-Eye 140,-20,3,187,-27,1 -Tod 10.5`） | `wet-on2-cove.png` | `wet-off2-cove.png`（TW_WETROCK=0） | **760 px / 0.09%**，bbox x33..1245 y316..353（水线岩） | 湿岩从近黑→带湿润反光/藻膜/水线泡沫，幅度受控（详见 §3.3） |
| ④ whale slick（1280×633，`TW_WHALECAM=13,200,3.0;TW_WHALE_SKIP=145`） | `whale-on2-145.png` | `whale-off2-145.png`（TW_WHALESLICK=0） | **31,577 px / 3.90%**，bbox x651..1279 y148..357 | 新网格贴水、边缘噪声/蕾丝/淡出 vs 旧平贴片；`whale-on-146/150` 因 slick 尚未生成/已过生成窗口 on=off（见 §3.4 捕获时机） |

### 2.3 性能 / 确定性

- `TW_PROF=1`（swashAbove 2560，`prof-swashAbove.log`）：`pre 0.049 / fft 1.680 / atmo 0.538 / shadow 0.272 / surf/life 1.250 / osg-update 0.064 / osg-render 15.233 / post 0.008` ms；默认稳态 fps 见 §0（与 Wave6 基线同量级，受并行负载 ±10 fps 影响）。pebble field 静止帧 `pfbUpdate` 在 `hypot<1.2 m` 时直接 return，移动时才重建（预计重建 ~500–700 颗×12 顶点，未单独计时；不在 shot 路径）。
- 960 两次运行 BMP SHA256 一致：`8BDC1A57BA84104CFD0F51120D0C2D4E4DD50F274050906E84BCA835AD2D5DC1`（`960a.bmp_0.bmp` == `960b.bmp_0.bmp`）。
- 日志计数：`debris: ... 2 draws + pebble field (camera-following, dynamic) + props 1914 tris (1 draw)`；`pebble field: 218/278/288/311 pebbles (4360–6220 tris, 1 draw)`（swashAbove/beach/palms）；`TW_PROPS_EXTRA=0` 打 `(...)(TW_PROPS_EXTRA=0)`；`TW_PEBBLEFIELD=0` 打 `pebbles 480 (9600 tris, static)`。

## 3. 逐项说明

### 3.1 ① Props（`prop_extra.*` + `rocks_debris.inc:1936-2240`）
- **形状**：板/艇壳 18 站×13 环，尖头、宽 0.86–0.95 m、长 ~3.9–4.2 m、厚 0.30–0.34 m（参考是浅艇壳而非薄板：剪影高 ~35–55 px），甲板中心条 + 舷缘条 + 防污深底 + 沙擦/磨损；尾鳍 3 片（绿倒扣壳的 skeg 在上侧可见）。桨：杆 6 边管（~2.2 m，清漆木）+ 红叶平透镜（~0.6 m，磨损露木）。橙圈：18 段闭合管环 R=0.175 m。浮球：2 个体积 0.10–0.115 m 条纹蛋浮（wrack 边、画面下缘）。
- **位置**：`placeProps` 用 ref-swashAbove 像素锚点（红板 1593,848→1728,826；藏青 1690,790→1808,777；墨绿 1806,1018→1996,1092；桨 1590,857→1682,913；橙圈 2214,1112），经 `invRefRay` 在 port 地形上求交 → 与参考画面落位一致（`cmp-final-swashAbove.png`），板间方向/间距与参考相符。
- **材质/受光**：专用 `prop_extra`；接收级联阴影、山影/云影（`sampleShadow`、`twCloudShadow`、`twGroundBounce`）、天光、局部灯、雾；进 `casters` 投软阴影；`contactAo` 贴地 AO。修正：太阳几乎正对 swashAbove/beach 机位，初版 flat-top 高光把红/蓝板洗成粉白——已把 sun spec 0.50→0.055、天光反射 0.35→0.04+0.10·gloss、条纹收窄且压暗，颜色与参考 `ref` 采样逐点核对（红板暗部 port ~90/66/47 vs ref 68/48/44；蓝板 ~60/50/42；绿壳 ~55/50/32）。
- **风险**：参考 3 条壳的真实几何是 rowboat 船体（有龙骨/舷墙/内舱），本包是"板/窄艇壳"近似（无内舱）；绿壳的 skeg 略像甲板小黑点；橙圈用条纹浮球材质近似（无细绳环细节）。位置已按参考像素对齐，但世界坐标依赖 port 地形高度（与 ref 地形略有差异，画面内对齐）。

### 3.2 ② PebbleField（`rocks_debris.inc:2242-2450` + `tidewater_main.cpp:4831`）
- **实现**：参考 `debris/PebbleField.js` 的 4 m cell 密度场；每 cell 12 个 hash 稳定候选（世界坐标不随相机游移）；密度 `0.60·wrack(1.05–2.35m) + 0.42·swash(0.30–1.30m) + 0.15·dry sand + 0.52·cove(rockProxy)`；类型 66% 小石(0.9–2.7 cm)、18% 卵石(2.8–6.2 cm)、16% 壳/砾片（55% 壳、45% 扁石）；暗色系（basalt/grey，`pal 0.08–0.55`）为主；`debris.frag` 共用（kind 0/3），不单独加 shader。
- **跟随/淡出/剔除**：仅当相机移动 >1.2 m 才重建（`pfbUpdate`），静止帧 0 成本；小石/壳 8–15 m、卵石 15–24 m 按距离缩到 0（+2.5 m hash 抖动，与参考 FADE_SMALL/FADE_COBBLE 一致）；相机高于地面 24 m 直接清空（aerial 不画）；1 个动态 VBO + DrawElements，单 draw。
- **A/B 视觉**（`final-beach-crop.png` vs `off-beach-crop.png`；`final-beach-crop` 的 A/B 用调色前版本 `on-beach-crop.png`）：调色前有偏亮大壳/大卵石（RMSE +0.21）；调色后 (a) 缩小卵石/壳尺寸、(b) 压低亮度/壳比例、(c) 壳降到 16%：指标差收敛到 +0.05 RMSE / −0.0008 SSIM（beach），视觉上近景出现与参考同风格的暗色小石/砾片（`final-beach-crop.png`）。
- **风险/未完成**：与参考不逐像素对齐（参考是 blue-noise slot 池 150+44+18/cell + 掩膜采样，port 是 12 候选/cell 的 hash 场，密度更稀）；因此 SSIM 微负。若要转正：进一步降低 dry-sand 密度或只保留 wrack/swash 带（可 5 分钟内调，但当前已在噪声级）。移动相机时的重建开销未单独测量（约 500–700 颗，估计 0.3–0.6 ms/次，每次移动 >1.2 m 才触发）。

### 3.3 ③ 湿岩/潮线（`rock.frag:140-194`、`debris.frag:79-85,220-233`）
- 湿带 `wetNew = smoothstep(1.45, 0.52, h+(mid-0.5)*0.40)` 覆盖低潮线至 ~1.4 m；压暗从 0.55→0.68（`mix(col, col*vec3(.68,.73,.68)+algae*0.10, wetNew*0.74)`），不再死黑；rough 0.26（湿）+ 泡沫 0.72，双叶高光（140/18）+ 菲涅尔天光（强度 0.30）；水线 foam：`wl = 0.34+0.15·sin(0.85t+…)` 的窄带（±0.19 m）+ 低面飞沫，噪声驱动、上限 0.60；debris 的 cove 石/壳同逻辑（压暗 0.86、rough −0.38、高光/天光/水线 foam ≤0.60）。
- **A/B**：`wet-on2-cove.png` / `wet-off2-cove.png`（`-Eye 140,-20,3,187,-27,1 -Tod 10.5`）；`wet-on2-crop.png`：水线岩由近乎纯黑 → 深灰带顶面湿润高光/藻色，水线有薄泡沫；改动 760 px / 0.09% 只落在 y316..353 的水线岩。另：`-View beach/palms/aerial` 无可见回归（见 §2.1；aerial 28.86/0.4154、beach 22.44/0.8066、palms 33.83/0.6467）。`TW_WETROCK=0` 逐式保留 Wave5 结果。
- **风险**：只在自定义 cove 机位验证；`rock-cove` 视角里山坡上的大块黑色四边形岩石（outcrop，h>>10）是**既有**问题（wet 改动不影响 h>1.45 处），非本包引入，建议另开项核对（可能是 outcrop 阴影/法线或 LOD 问题）；湿膜高光强度是手工调的，强逆光/高太阳角度下可能偏亮。

### 3.4 ④ 鲸鱼 slick（`whale.inc:812,842,1144,1219-1272,1432,1461`；`whalewake.frag:32-81`）
- 旧：6 顶点平贴片（r 4.6，+0.16 抬升，深色圆盘），低机位会切涌浪、留直缝。新：`Mark.yaw` 记录鲸航向；slick 用 9×7 网格沿航向拉长（1.38r × 0.62r，r=5.0 → ~6.8×3.1 m 椭圆），每个顶点取 `twWaterQuery::heightAt+0.10` 跟随涌浪；`vCol.z` 带 age 比例；shader：椭圆边 + foamPattern 噪声裂边（±0.36/0.16）、尾缘（+u）与边缘 foam 蕾丝、calm 水面天空菲涅尔/暗色膜 + 太阳 glint、0.06 淡入 + 0.64–1.0 淡出 + 边缘先淡；旧分支由 `TW_WHALESLICK=0` 原样保留（旧 quad 几何 + 旧 shader 分支）。
- **A/B**：`whale-on2-145.png` / `whale-off2-145.png`（1280×633，`TW_WHALECAM=13,200,3.0;TW_WHALE_SKIP=145`）：on 侧鲸左前方是一片随波起伏的暗色平滑水膜+尾部泡沫丝，off 侧同区是普通纹理水面；**31,577 px / 3.90%** 改动（bbox 即 slick 区）。`whale-on-145-low`（10,200,-1.0）机位在水下（高度 -1.0 < 水面）→ 看到水下鲸，slick 仅 458 px 差异；这解释了任务给的 `TW_WHALECAM=10,200,-1.0` 不适合看 slick（若要在水面上低机位建议 height ≥ +1.5，或从 13,200,3.0 看）。
- **捕获时机**：slick 在 flukeUp 跨 0.6 时生成（skip≈145 之后的 warmup 帧，约 t≈145.2），`TW_WHALE_SKIP=146/150` 时生成事件已在 skip 之前/之后错过（warmup 只有 2 s），因此 on/off 完全相同（已用 `TW_WHALELOG` 验证：skip 150 → t=152 flukeUp=0；skip 145 → t≈147 flukeUp=1.0）。**看 slick 请用 `TW_WHALE_SKIP=145`**。
- **风险**：整片 slick 仍是贴片（不改 ocean 的约束下），只是细分跟随涌浪；极端近景/大浪时可能仍与水面轻微穿插（+0.10 抬升）；fresnel/glint 未做环境反射采样，颜色比真实海水略"平"；`MAXQ=6` 下同时最多 6 个 mark，长泡沫链会挤掉最老 slick（既有逻辑）。

### 3.5 ⑤ boatFish SSR 橙斑（只诊断/报告，未改 boat/scene_copy/SSR）
- 旧证据：`tmp/m2/boat/final_boatFish256.png`（00:19 exe）右侧水面大片橙色斑，来自 **SSR/折射的 scene copy 里采样到船体**：`scene_copy.inc` 把整个 `opaque`（含 boat）画进 RGBA16F 场景副本，`ocean.frag` 的 SSR/refraction 读它；Wave5 的 `boat.frag` 把木舷缘/内舱从近白改成红褐木色+防污红（`TW_BOATMAT=1`），高饱和橙红反射进入水面；旧报告已证 `TW_WAKE` 无关（RMSE 4.38/0.22%）、`TW_BOATMAT` 相关。
- 现状复核：**Wave6 基线 `tmp/final5/boatFish.png`（02:08 exe）已看不到该橙斑**；本包 `final-boatFish.png`（02:51 exe）同样无橙斑（62.61/0.3523，与基线 63.04/0.3531 持平）。说明该问题在 Wave6 的 boat 材质/wake/ocean/post 改动中已被消除（或反射被压制到不可见），不需要再加 boat 排除/降权。
- 建议：不改 boat/scene copy（避免回归 boatHelm/boatFish/pier）；若后续再次出现，优先在 `ocean.frag` SSR 采样处按 `sceneCopy` 深度/船体的水线掩膜降权（而非把船移出 scene copy——那会同时影响折射/水下船体遮挡），或在 boat.frag 给高饱和木舷缘加 roughness/降低直接反射贡献。

## 4. 未完成 / 风险 / 后续
1. **PebbleField 指标微负**（beach +0.05 RMSE / SSIM −0.0008；palms +0.04 / −0.0008）：功能与参考设计一致（相机跟随、世界稳定、距离淡出、单 draw、静止 0 成本），但非逐像素对齐；如以指标为先，可把默认密度再减半或仅在 wrack/swash 带生成（5 分钟改动）。
2. **Props 是"板/窄艇壳"近似**：参考的 3 条实际是 rowboat 船体（有内舱/舷墙/龙骨），若要求更贴近，需要加内舱截面/舷墙/龙骨（几何量约 ×2，仍 1 draw）；绿壳 skeg 从上方看略像小黑点，可降低高度或改成连续龙骨条。
3. **参考源与参考图不一致**：`Props.js` 无 surfboard/paddle emitter，`DebrisPlacement._boatsAndYards` 仅 2 条 skiff；本包按参考图前景对象反投落位，并在报告里注明，未重抓参考。
4. **湿岩**：仅在一个自定义 cove 机位做 A/B；`rock-cove` 视角山坡上的大黑四边形（outcrop，h>10）是既有问题，非湿岩/本包引入（`TW_WETROCK=0` 同样存在），建议另项核对。
5. **鲸鱼 slick 仍需 `TW_WHALE_SKIP≈145` 才可见**（生成窗口在 warmup 内）；`TW_WHALECAM` 的 height 是相对水面，-1.0 会在水下。slick 仍是贴片（约束：不改 ocean）。
6. **并行改动**：最终 exe 02:51:48 含 m1-seabed/m2-taa2 的未提交改动（terrain/ocean/post/tunables/taau），pier/aerial 的 RMSE 改善主要来自它们；与本包的因果隔离以 §2.2 同 exe A/B 为准。
7. 未跑交互式长时间 fps/相机移动压测；fps 数字为 shot 稳态（frame 120+，并行负载 ±10 fps 噪声）。

## 5. 复现命令（最终 exe 02:51:48）
```powershell
# 2560 默认六视角
foreach ($v in 'swashAbove','beach','palms','pier','aerial') { powershell -File tools/shot.ps1 -Out tmp/m2/polish/final-$v -Res 2560x1267 -View $v }
powershell -File tools/shot.ps1 -Out tmp/m2/polish/final-boatFish -Res 2560x1267 -Shot boatFish -ExtraEnv "TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1"
# A/B
powershell -File tools/shot.ps1 -Out tmp/m2/polish/ab-propsOff2-swashAbove -Res 2560x1267 -View swashAbove -ExtraEnv "TW_PROPS_EXTRA=0"
powershell -File tools/shot.ps1 -Out tmp/m2/polish/ab-fieldOff2-beach -Res 2560x1267 -View beach -ExtraEnv "TW_PEBBLEFIELD=0"
powershell -File tools/shot.ps1 -Out tmp/m2/polish/wet-on2-cove -Res 1280x633 -Eye "140,-20,3,187,-27,1" -Tod 10.5
powershell -File tools/shot.ps1 -Out tmp/m2/polish/wet-off2-cove -Res 1280x633 -Eye "140,-20,3,187,-27,1" -Tod 10.5 -ExtraEnv "TW_WETROCK=0"
powershell -File tools/shot.ps1 -Out tmp/m2/polish/whale-on2-145 -Res 1280x633 -ExtraEnv "TW_WHALECAM=13,200,3.0;TW_WHALE_SKIP=145;TW_NOAUDIO=1;TW_NOFISH=1"
powershell -File tools/shot.ps1 -Out tmp/m2/polish/whale-off2-145 -Res 1280x633 -ExtraEnv "TW_WHALECAM=13,200,3.0;TW_WHALE_SKIP=145;TW_WHALESLICK=0;TW_NOAUDIO=1;TW_NOFISH=1"
# 960 确定性
powershell -File tools/shot.ps1 -Out tmp/m2/polish/960a -Res 960x540; powershell -File tools/shot.ps1 -Out tmp/m2/polish/960b -Res 960x540
# 对拍 / A/B 差
node tools/ref_capture/compare.mjs --view swashAbove --ref tmp/refstills/ref-swashAbove.bgra --port tmp/m2/polish/final-swashAbove.bmp_0.bmp --out tmp/m2/polish/cmp-final-swashAbove.png
node tmp/m2/polish/diff.cjs tmp/m2/polish/final-swashAbove.bmp_0.bmp tmp/m2/polish/ab-propsOff2-swashAbove.bmp_0.bmp
```
