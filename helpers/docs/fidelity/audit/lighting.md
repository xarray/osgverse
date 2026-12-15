# Tidewater 参考 vs C++/OSG 移植：光照 / 阴影 / 局部灯 / 材质光照响应审计

范围：光传输、级联阴影、局部灯与夜景、地面反弹/环境光/AO、水下光照、材质光照响应。
只读审计；未改源码、未重建、未提交。证据截图在 `tmp/audit/lighting/`，本文中的行号均已对照参考源码与移植源码复核（旧注释里的 REPORT/round 号不作为依据）。

---

## 0. 结论（给计划制定者）

1. **总曝光/环境量级基本是对齐的，不要再把“平/冷”当成曝光总量问题去调。**
   同机位同时间（15.5 h，DebugViews `village`）参考/移植整帧均值 136.5/136.0/114.8 vs 131.6/131.5/113.5；地面中位数 216.8 vs 210.0。16.2 h `beach` 地面中位数 200.4 vs 199.5。真正的差距在**局部光传输**（环境探针、地面反弹、云影、AO 的作用对象、树冠/棕榈阴影）和**材质 BRDF**，不是总量。
2. **P0：夜间模式基本不可用。** TOD=22 的移植渲染接近全黑（`night.png`、`port_night_from_parity.png`）。参考在夜间有月亮主光、星空、夜间环境光、村庄/码头/栈道/船/摊位的局部灯、发光玻璃和 L 键手电（`App.js:447-474`、`LocalLights.js`、`Sky.js:20-124`、`VillageMaterials.js:483-515`）；移植这六类**全部没有**（全工程 grep `localLights|flashlight|emissive|starIntensity|moonDir` 命中 0）。
3. **P1：阴影系统的“形状/距离保真”有系统性缺陷。**(a) shadow pass 的 override program 没有 alpha test，棕榈叶/蕨类卡片投出实心矩形影；(b) 树/灌木的阴影代理 `buildShadowProxy()` 写了但**从没挂进场景**，12 745 棵树 + 5 596 丛灌木完全不投影；(c) 棕榈被 `shadowDisable=1` 禁止接收任何阴影；(d) 远级联用 0.5–3.8 m / 1.6–12.2 m 的深度 bias，远景影子“脚底离地”；(e) 没有 PCSS/接触硬化，也没有参考的 heightfield 山影。
4. **P1：云影与地面反弹的应用面不一致。** 参考的云影/山影通过 `hookDirectModulation` 作用于**所有非水材质**（`UnderwaterLighting.js:259-267`），移植的地面/木头/道具/船/鲸鱼**只把云影乘在 bounce 项**，而植被却乘在直射项（`terrain.frag:198-214`、`wood.frag:71-74` 的注释与参考相反）。地面反弹只有 `max(0,-N.z)`，竖直面（墙/树干/船壳/栈桥立柱）**恒为 0**，且没有高度衰减/自遮蔽/海面反弹色。
5. **P1：材质几乎全是 Lambert。** 参考所有场景材质走 GGX + IBL（`Environment.js` 的 SH9 + prefiltered cube）+ clearcoat/sheen/translucency；移植只有鲸鱼（GGX 太阳光）、船（Blinn-Phong、`metalness` 硬编码 0）、湿沙（手写天空镜面）有镜面项。树叶透光没有乘被阴影遮挡的 `lightColor`，会在阴影里甚至夜里发光。
6. **P2：水下光照公式移植得不错，但“焦散/阴影投影”弱。** 参考水下珊瑚/沙底有强焦散网（`ref_underwater_1300.png`），移植同机位几乎没有（`port_under_1300.png`），且整体偏亮偏蓝（均值 16/59/75 vs 6/27/28）；礁石直射被固定乘 `reefSun=0.25` 替代真实阴影/焦散。
7. **#1 建议：先做参考的 Environment 探针（sky+cloud 的 SH9 + prefiltered cube）+ 正确的 ground bounce + AO 只乘 ambient。** 这三项是同一套“间接光地基”，一次性改善所有机位的填充、暖色、湿地反射和阴影观感；做完再按参考 `bias=2e-5 / normalBias` 重新标定阴影（移植上一轮正是因为基础光更暗才保留了 P18 的保守 bias，顺序反了会二次返工）。

---

## 1. 方法与证据

- **参考**：`reference/src` 全源码；同机位参考静帧来自 `tmp/refstills/`（参考 harness 按 `reference/src/core/DebugViews.js` 的相机/时间渲染，2560×1267；本审计只读使用并拷贝到本目录）。关键参考视图：`ref_beach_1620`、`ref_village_1550`、`ref_pier_1550`、`ref_palms_0950`、`ref_sunsetWest_1805`、`ref_sunset_1835`、`ref_underwater_1300`。
- **移植**：`osgverse/applications/tidewater_demo/*` + `osgverse/assets/shaders/tidewater/*`；同机位移植静帧一部分来自 parity harness（`tmp/parity/port_*.png`，与上面同相机/同时间），一部分是本次自己的受控截图（demo 共运行 3 次，且每次都与其它审计的 demo 串行）：
  - `night.png`：`TW_TOD=22`、默认首帧相机、1280×720、138 帧（与 parity 的 `port_night_from_parity.png` 互相印证）。
  - `sunsetwest.png`：`TW_TOD=18.05`、参考 `sunsetWest` 相机（`p=[20,2.5,-50]`, yaw=2.02, pitch=0.03，局部映射后 eye=(-20,-50,2.5) target=(106.2,10.5,6.7)）、`TW_SHADOWS=1`。
  - `sunsetwest_noshadow.png`：同机位同帧 `TW_SHADOWS=0`，用于隔离阴影项。
- **量化**：用 PIL 统计整帧/天空（上 40%）/地面（下 40%）均值、地面亮度分位数、饱和度、R/B。原始统计脚本见第 6 节命令。
- **不采信**：源码里 `P18/P19/REPORT29/REPORT30` 等历史注释（对应文件不存在）。发现多条注释与参考源码相反，已在第 2 节标出。

---

## 2. 差距总表

优先级按用户观感：P0=整块功能缺失/不可用；P1=默认视角即可见的光照/阴影错误；P2=局部或次要项。

### 2.1 阴影系统

| # | 参考 (file:line) | 移植 (file:line) | 差距 / 可见后果 | 修复 | 优先级/工作量 |
|---|---|---|---|---|---|
| S1 | `Shadows.js:24` 配置 `size 2048, splits [10,60,400], lightMargin 200, normalBias [0.015,0.06,0.3], bias 2e-5`；`Shadows.js:149-171` 三张级联都用 `depthBias 2 / depthBiasSlopeScale 1.5` | `shadow_map.inc:157-165` extents 45/130/420 + follow 16/62/210 + 4096/2048/2048；`shaderlib.inc:663` `legacyBias=0.0006..0.0045` 用于级联 1/2；`shadow_map.inc:241-245` splits 48/138 | 级联 1/2 的 bias 按 window-depth 折算成世界深度：27° 太阳时约 **3.0 m / 9.5 m**，低日角上限 **3.8 m / 12.2 m**；影子沿地面外移数米 → 远景影子脱离物体、长影“脚断”。级联 0 用参考模型（`shaderlib:669` refBias=1.56e-5、`shadow_map.inc:250-264` normalBias≈2.55 cm）基本正确 | 基础光修好后，把级联 1/2 也换成参考的 `normalBias [0.06,0.3]` + 参考 NDC bias（按各自深度范围折算）；或直接改回 `[10,60,400]` 切片。验证：`village` 15.5 / `tLowSun` 17.6 同机位 shadow on/off 与参考差分 | P1 / S–M |
| S2 | `lighting.js:130-193`：级联 0 用 PCSS（8 tap blocker search + 12 tap PCF，penumbra = 遮挡物-接收面距离 × 0.53° 太阳角），远级联 5 tap Vogel PCF；`lighting.js:137-138` 由 TAA 解噪声 | `shaderlib.inc:617-644` 固定 12 tap 向日葵，半径按级联常数 1.15–3.8 texel；`shaderlib.inc:646-658` 注释把“随距离变软”当作接触硬化的廉价替代；全工程无 PCSS/blocker 搜索 | 参考近处接触影极锐（0.26 m 高桌沿 penumbra≈2 mm），10 m 高棕榈冠 penumbra≈9 cm；移植同一张图里软硬不随遮挡距离变化，棕榈/屋檐投影过硬、远级联又过糊；阴影边缘是静态 12 级灰度，参考是时域收敛的连续梯度 | 无 TAA 时先别硬上 PCSS（会噪）：短期把 cascade 0 改回 10 m 窗口 + 2048（参考约 1.3 cm/texel，移植现在 45 m/4096≈2.2 cm），并把 12 tap 改 Vogel 16 tap；中期接入 TAA 后按参考实现 PCSS | P1 / M（PCSS 需 TAA；仅改相机切片为 S） |
| S3 | `Shadows.js:57-65` seam 混合带 `max(0.25e²,0.25e)*400`（10 m 缝 2.5 m、60 m 缝 15 m、最后 100 m 淡出）；`lighting.js:208-234` 按 view distance 在重叠带内混合 | `shaderlib.inc:658-696` 只在 48 m/138 m 用 `ramp` 混合；最后一级联没有淡出，地图外直接 `return 1.0` | 约 630 m 处阴影硬截断（参考 300–400 m 渐隐）；参考的宽混合带让级联接缝不可见，移植在 ramp 带内仍可能看到分辨率跳变 | 加最后一级联 100 m 淡出；混合带按参考公式（cascade far 的一定比例）加宽 | P2 / S |
| S4 | `Shadows.js:149-171` 深度写 depth attachment（depth32float），用硬件 `textureSampleCompareLevel`；参考 depth 在光照里做比较 | `shadow_map.inc:83-105` 用 R32F 颜色写 `gl_FragCoord.z`，`LINEAR` 过滤；`shaderlib:641` `texture(map,...).r` 先双线性插值深度再比较 | 双线性插值深度再比较不是严格 PCF，会改变 penumbra 形状；R32F 多占带宽。视觉差异小于 S1/S2，但属同类问题的根 | 改用 depth texture + sampler2DShadow（或至少 NEAREST + 手动 bilinear 比较） | P2 / S |
| S5 | 阴影 pass 按材质自己的 mask/shadow 节点做 alpha test：`Vegetation.js:157-201` 棕榈/香蕉/龟背竹/阔叶/树冠 `castShadow:true`，understory/草 false；`Vegetation.js` + `Kit.js` 用 alpha mask 进阴影 | `shadow_map.inc:49-81` 深度 pass 用 override 程序：只有顶点位置，**没有 discard**；`vegetation.inc:381-399` 把 44 548 株蕨类 + 棕榈/阔叶卡片全放进 casters；`vegetation.inc:322-368` 树冠阴影代理 `buildShadowProxy()` 定义了但**从未被调用**；`tidewater_main.cpp:1784-1786` 棕榈 `shadowDisable=1` | ① 蕨类/棕榈叶/阔叶卡片在阴影贴图里是**实心四边形** → 地面出现方形/块状暗斑（而不是羽状叶影）；② 12 745 棵树 + 5 596 丛灌木**完全不投影** → 山坡/林地缺少参考的树冠大影；③ 棕榈不收任何阴影（也收不到云影），会被其它树/建筑照亮，但参考里它在别人阴影里会暗下来。这是“阴影不对劲”的最大单点 | 给 shadow pass 加 alpha-test 深度材质（把 albedo 纹理 + alpha cutoff 传进 depth pass；OSG 可用 `osg::StateSet` 的 texture + 自定义 shadow shader）；把 `buildShadowProxy()` 挂进 casters（低模冠层已按参考 scatter 生成，直接可用）；蕨类/草从 casters 移出（参考 understory/grass 不投影）；去掉棕榈 `shadowDisable`，改用叶影 alpha mask。验证：棕榈带近景 shadow on/off、对比 `ref_palms_0950` 的羽状影 | P1 / M |
| S6 | 参考有 heightfield 太阳阴影（长山影）：`TerrainGPU.js:39-43` 512²、24 步、覆盖约 3 km，存“最低可见高度 + 遮挡距离”；`TerrainGPU.js:128-194` 太阳移动时重烘；`TerrainGPU.js:285-297` 软 penumbra 随遮挡距离变宽；`Terrain.js:109-143` 地形/岩石的 `materialSunModulation` 用它，`UnderwaterLighting.js:262-266` 让其它材质也乘它 | 全工程 grep `terrainSunShadow|SunShadowAt` 只命中 `terrain.frag:199` 的一句**错误注释**；无 heightfield 阴影、无 `materialSunModulation`、无草甸自阴影 | 低日角时参考的整条山脊/山丘长影会落到海滩和海面上（`tLowSun` 17.6、`sunsetWest` 18.05 的参考静帧），移植只能靠 CSM：级联 2 41 cm/texel、bias 数米，远山影既粗又脱节，630 m 外干脆没有 → 日落/晨昏的海滩“光斑分布”完全不同 | 用移植已有的 `islandHeight()` 在太阳移动时烘 512² 阴影图（CPU 24 步或 GPU 一遍），存 `(vis, occluderDist)`；shaderlib 加 `twTerrainSunShadow(P)`，所有材质直射项乘它；地形另乘草甸权重 `mix(1, smoothstep(-0.05,0.45,sunDir.z)*0.35+0.62, meadow)`（`Terrain.js:140-143`）。验证：`TW_TOD=17.6` 的 `tLowSun`/beach 同机位 | P1 / M |
| S7 | 参考云影是每帧/太阳移动时烘的 256²、12 km 阴影图，`shadowStrength 0.85`（`SkyProClouds.js:507-552`），并在 `hookDirectModulation` 里作用于所有非水材质（`UnderwaterLighting.js:259-267`） | `shaderlib.inc:552-568` 每片元 6 步 3D march，透射率 `clamp(1-0.60*(1-exp(-tau)), 0.5, 1)`（最大只压暗 50%）；应用面：`terrain.frag:214`/`wood.frag:74`/`prop.frag:64`/`buoy.frag:19` 只乘在 bounce 项，`canopy/palm/fern/grass` 乘在直射项；船/鲸鱼/鱼/礁石/雪/蟹/鸥完全不用 | ① 云影在沙滩/木板/道具/船体上**不存在**，却在棕榈/草上存在 → 一片云飘过时只有树变暗、沙地不变，物理上不可能；② 最大压暗 50% 弱于参考 85%；③ 每片元 march 比参考的 256² 查表贵，反而不一致。源码注释（`terrain.frag:198-203`、`wood.frag:71-72`、`shaderlib.inc:550-551`）声称“参考只给 bounce/水面用”，与 `UnderwaterLighting.js:259-267` 相反 | 烘 256² 云影图（用现有的 `twCloudDensityProbe` 从太阳方向积分到云壳，CPU/GPU 皆可），shaderlib 提供 `twCloudShadowAt(P)`；所有不透明材质直射项统一乘 `twCloudShadowAt * twTerrainSunShadow`（山影）；强度按参考 0.85 标定。验证：`TW_CC=1` 阴天 + 同机位云影移动/静态帧 | P1 / M |
| S8 | 参考阴影 caster 名单：地形、棕榈/香蕉/龟背竹/阔叶/树冠、村木构件、船（玻璃除外）、近景岩石、鲸鱼、鸟（仅近级联）、鱼道具、近处大珊瑚 proxy（`Rocks.js:69`、`BoatModel.js:69`、`Whale.js:95-96`、`BirdBatch.js:87`、`Reef.js:1180/1294`） | 移植：casters 含地形/棕榈组/道具/栈道/村落/船；**鲸鱼只在 opaque 不进 casters**（`tidewater_main.cpp:2588-2598`）；礁石不进 casters（`2489-2492`）；gull/shorebird/crab 不进 casters，也没有 contact blob；grass 不投影（与参考一致）；树冠代理未挂（S5） | 鲸鱼浮空（无自身/落水影）；鸟类/蟹类贴地物体在沙上“悬空”；参考的 `ShadowBlobs.js` 给蟹/三趾鹬画软接触影 + 沿太阳拉长的落影；近处大珊瑚参考有 shadow proxy（水下）。补充：参考**没有**屏幕空间 raymarch 的 contact-shadow pass（PostFX 只有 GTAO），小动物的贴地影是实例化 blob 几何，不是后处理；移植既没有 blob，也没有小动物 caster | 鲸鱼加入 casters（或至少近级联）；鸟加入近级联 caster；蟹/鸟加实例化 contact blob（参考 `ShadowBlobs.js:15-77` 的公式）；近处大珊瑚按参考 proxy 规则加入下一阶段 | P2 / S–M |
| S9 | `Shadows.js:127` 太阳低于 -0.05 时阴影关闭 | 移植 `twShadowOn` 只受面板控制，夜间仍渲染三张阴影图（太阳在地下） | 夜间浪费；月亮主光接入后必须同时把“阴影方向”切到月亮，否则夜间阴影方向/强度无意义 | 加太阳/月亮切换与阈值，夜间用月亮方向重拟合级联；与 N1 一起做 | P2 / S |

### 2.2 局部灯与夜间

| # | 参考 (file:line) | 移植 (file:line) | 差距 / 可见后果 | 修复 | 优先级/工作量 |
|---|---|---|---|---|---|
| N1 | 夜间主光=月亮：`App.js:447-456`（`moon` 方向，`G.sunDir=moon`）；颜色 `App.js:470` `(0.6,0.7,1)*0.12*night`；夜间环境 `App.js:472-474` `+0.012*night`；星空 `Sky.js:20-30,98-124`、`App.js:449` `starIntensity=night`；月亮盘 `Sky.js` | `tidewater_main.cpp:620-629` 只有“太阳在地下时把 sunColor 换成 0.7 蓝灰×0.12×night”，`sunDir` 仍是地下太阳；`sky.frag:172-272` 无星星/月亮；`sky.frag:264-265` 地平线下用 `fogColor`（夜间 atmosphere horizon=0）填黑；无 `+0.012*night` 环境；`night` 用线性 `(-z-0.02)/0.16`（参考是 smoothstep） | TOD=22 移植整帧接近全黑：无月亮直射、无星空、无夜间天空散射、无环境底光；参考同时刻有月光、星点、月盘、微亮夜空。夜间还保留“太阳在地平线下”的阴影拟合，无意义 | 接月亮方向/颜色为主光；`sky.frag` 加星场（参考 cube-cell PSF）与月盘/月晕；`skyIrradiance/horizonColor` 夜间加 `0.012*night` 底光；night 改 smoothstep；阴影在太阳/月亮切换时重拟合（S9）。验证：TOD=22 同机位与参考对比 | P0 / S–M |
| N2 | 局部灯系统：`LocalLights.js:23` 最近 8 盏打包；`LocalLights.js:58-104` 点/聚光循环（物理 BRDF、`(1-(d/r)^4)^2` 窗、Spot profile、水下 Beer-Lambert、`LOCAL_LIGHTS_CHEAP` Lambert）；`LocalLights.js:193-229` CPU 近邻选择/淡出/flicker；`App.js:232-243` 村庄+船+地形/岩石/植被 cheap、村/码头/船 full；`App.js:350` 两个摊位灯；`Game.js:79-99` 甲板 floodlights | **全工程没有任何 local light 实现**（grep 0 命中）：无 uniform、无循环、无 CPU 打包、无灯位来源 | 夜间/黄昏整个“有人生活”的层次缺失：村庄壁灯/窗户、码头灯与挂灯、栈道路灯、摊位灯、船导航/舱灯/甲板作业灯、L 手电，一个都没有；参考夜间是暖色光池 + 水面倒影，移植是纯黑。即使白天，黄昏后（night>0.15）参考开始亮灯，移植没有过渡 | 按参考做一套：uniform 数组（pos/range²、col·intensity/cosInner、dir/cosOuter、count）；shaderlib 一个 `twLocalLights(P,N,V)` 循环，插到所有非水材质直射累加（植被用 cheap 版）；CPU 每帧从村庄/码头/栈道/摊位/船取最近 8 盏并淡出；手电（L 键，`App.js:611-614`）按相机右/下 0.2/0.22 m、spot 9°/35°。灯位可用移植 procedural village/props 的构建函数顺手记录（参考正是这么做的）。验证：TOD=22 村庄/码头/船同机位；`TW_EYE` 到灯下近景 | P0 / L |
| N3 | 发光玻璃与自发光：`VillageMaterials.js:326-333,483-515`（窗户/灯笼玻璃 emissive、flicker、`nightOn`）；`BoatMaterials.js:488-570`（导航灯红/绿/桅灯、仪表、舱灯、甲板 flood emissive）；`Game.js` | 移植 grep `emissive` 0 命中；灯笼/窗户玻璃只是普通带色 Lambert 材质（`props_detail.inc:307-339` 只有几何与颜色） | 夜间即使加了点光源，灯具本身不亮；窗户是黑玻璃。参考“灯笼本体/窗格”是画面里最直接的夜灯可读性来源；船导航灯白天也应可见 | 给玻璃/灯具材质单独 material id（移植的 props/village 顶点色已有 material/pattern 通道，可分出 glass/lantern/nav），直射后 `emissive += color*nightOn*(flicker)`；船 nav/flood 按参考 pattern 输出。与 N2 同批 | P0 / M |
| N4 | 参考 `App.js:673` 每帧 `localLights.update(camera,dt)`；`App.js:656` 水下光照每帧更新；`App.js:676` 曝光设置 | 移植 `tidewater_main.cpp:3231-3245` 每帧只更新阴影/曝光；无灯更新 | 即便补了灯，也需要每帧按相机/船移动打包，否则烟囱/船灯位置错 | 放进主循环 `updateShadowCascades` 旁边；船灯按船体世界矩阵更新 | P1（随 N2）/ S |

### 2.3 环境光 / 地面反弹 / AO

| # | 参考 (file:line) | 移植 (file:line) | 差距 / 可见后果 | 修复 | 优先级/工作量 |
|---|---|---|---|---|---|
| A1 | 参考环境探针：`Environment.js:52-80` 把“sky+clouds 无日盘”渲进 128² cube，`Environment.js:108-248` 做 GGX prefilter（6 mip）+ SH9 辐照度，装成 `hookEnvSpecular/hookEnvDiffuse`；所有材质 `lighting.js:441-461` 用 env diffuse + prefiltered env specular，`envMapIntensity` 可调 | `shaderlib.inc:265-273` `twSkyAmbient(N)=mix(horizon*0.25, twSkyAmbientIrr, N.z*0.5+0.5)`，只实现参考的“fallback”公式；没有 env specular（除湿沙手写 `twSkyDome` 反射、水面）；云的方位性辐射完全没有 | 环境光是均匀双色：云在太阳方向带来的暖/亮、背光方向的冷，都没有；湿沙/湿木/船壳/鱼/鲸/珊瑚没有天空/云反射。`sunsetWest` 18.05 实测：移植天空均值 (78,61,55) vs 参考 (100,75,63)；移植地面 B 通道比参考低 19%（(58.8,36.5,23.0) vs (58.9,37.0,28.4)）→ 反射天空的蓝/暖层次缺失，**“冷/平”的主要来源之一** | 在移植已有的 CPU sky LUT + 云 march 之上烘 SH9（9 系数）和小 cube（128²、6 mip、GGX prefilter 可先做 4 mip）；shaderlib 加 `twEnvDiffuse(N)` / `twEnvSpecular(R,rough)`，替换所有材质的 `twSkyAmbient`，并给每个材质输出 `envIntensity`（默认 1）；`Environment.js:233-248` 是直接可照抄的 hook 代码。先朝一个方向（不用每帧，太阳/云相位变化时重烘） | P1 / M–L |
| A2 | 地面反弹：`GroundBounce.js:28-38` 512²/4 m 图；`GroundBounce.js:67-106` 烘 albedo（沙/草/林/岩/透水海底）×cos(sun,ground)×heightfield 阴影−环境地球底；`GroundBounce.js:108-123` 5×5 blur；`GroundBounce.js:158-188` hook：`view=(1-N.y)/2`、高度 fade、`selfShade`、`cloudsShadow`、`SURROUND 0.6`，`E*sunColor/PI` | `shaderlib.inc:598-608` 只有 `down=max(0,-N.z)`，`sunColor*down*0.060*twBounce`；没有图/高度/自遮蔽/sea bounce；应用面：地形/木/道具/植被/蟹/鸥/浮标（部分乘云影），**船/鲸鱼/礁石/鱼没有** | `view` 因子错：参考竖直面拿到 50%，移植是 **0** → 所有墙、树干、船壳、栈桥立柱、屋檐侧壁失去暖色沙地/海面反弹；参考里这个量在 27° 太阳下红通道约 0.26（≈直射的 19%，按 `GroundBounce.js:84-102` 的沙 albedo×cos×vis 估算），很显眼。向下表面则是全局常数：不随高度/附近地面是否被遮/云影变化，水下/夜间也照给 | 用现有 islandHeight/mask 烘 512² bounce 图（可和 A1/S6 共用一次 bake：albedo×cos×hillShade，blur），shaderlib 一个 `twGroundBounce(P,N)`：`view=(1-N.z)*0.5`、height fade、selfShade、`cloudShadow`；所有材质间接项 `+= bounce*diffuse`，船/鲸/礁/鱼也接；respect AO/underwater（参考 `lighting.js:461-475`）。验证：竖墙/船壳/栈桥底面近景 on/off，`TW_BOUNCE=0/1` | P1 / M |
| A3 | AO 只去环境光：`PostFX.js:258-294` GTAO 半分辨率 + 时域 + 模糊，深度感知上采样；“只去掉 ambient”：`ambientOnly=1-smoothstep(0.12,0.9,lum(c))`，`k=aoStrength*mix(0.35,1.0,ambientOnly)`，多散射近似 `aMB`，且天空/被水覆盖像素不乘 | `post.frag:250-258` 自写 horizon AO；`post.frag:378` `c *= mix(1.0, ao, twPost.x)`（乘**全部辐射**，包括直射）；无 ambientOnly、无多散射、无水面排除 | 直射/受光面被 AO 一起压暗：接触处过黑、阴影更硬；参考 AO 在受光面只保留 35% 效果。量化：16.2 `beach` 地面亮度 p5 **178.6 vs 参考 191.5**（-6.7%），15.5 `village` 地面 p5 **69.9 vs 83.3**（-16%）、p25 199.5 vs 210.6；这是“阴影发黑/画面发平”的直接证据 | 先按参考近似修 post：`k = strength*mix(0.35,1,1-smoothstep(0.12,0.9,lum(c)))` + `aMB` 曲线 + 排除天空/水面；中期做“ambient/direct 分离”（材质里把 ambient 单独写到一个通道/或在 gbuffer 里存 direct 比例），把 AO 真正乘到 indirect。验证：同机位 AO on/off 亮度 p5/p25、阴影近景 | P1 / S（近似）→ M（分离） |
| A4 | 材质自烘 AO：地形 horizon+cavity+植被冠层/海草（`Terrain.js:610-625`）、植被 crown AO（`VegMaterials.js` 内 `ao`）、礁石 colony AO（`reef.inc` 烘焙已含） | 移植地形 frag 无 `s.ao`（`terrain.frag:188-214` 只有直射/天空/反弹），冠层用自己的 `aoIn`，但没有和参考同一套 horizon/cavity | 沙丘/沟壑/草甸/林下的细节明暗层次少一层；与 A3 叠加后阴影更平 | 移植 terrain 生成时已算 height/mask/normal，可在 CPU 烘一张 1024² horizon AO（或复刻参考 TerrainShading 的洞穴/AO 通道），地形 frag 间接项乘它。优先级低于 A3 | P2 / M |
| A5 | 参考 `lighting.js:383-385` diffuse/spec 分离 + multiscatter 能量补偿（`lighting.js:345-355`、`453-461`） | 移植 Lambert `albedo*sun*ndl/π + albedo*skyIrr`，无 multiscatter 补偿、无 `1-metal` 区分（船 `metal=0`） | 高粗糙度/亮色材质的间接能量略低，与 A1 一起造成“环境光不足” | 放到材质 PBR 阶段统一做（B 组） | P2 / M |

### 2.4 材质光照响应（与参考 BRDF/材质参数的差异）

| # | 参考 (file:line) | 移植 (file:line) | 差距 / 可见后果 | 修复 | 优先级/工作量 |
|---|---|---|---|---|---|
| M1 | 通用：所有 `SceneMaterial` 走 `lighting.js:380-492`：GGX 直射 + IBL 漫反射 SH + IBL 镜面 prefiltered cube + clearcoat/sheen + `translucency`；湿表面 `roughness` 降到 0.16–0.42（`Terrain.js:581-590`） | 各材质独立 frag：地形/棕榈/冠层/蕨/草/木/道具/鱼/蟹/鸥/雪/礁石基本是 Lambert；只有鲸鱼 GGX（`whale.frag:46-121`）、船 Blinn-Phong（`boat.frag:40-51`）、湿沙手写 GGX/天空镜（`terrain.frag:244-258`） | 干沙/木板/油漆/珊瑚/鱼在掠射角没有 4% Fresnel 以上的高光与天空反射；湿木/船壳/鱼皮/鲸背没有 env specular；金属件（船五金、灯杆、铰链）没有金属反射。参考 `ref_palms/ref_beach` 里沙面/湿沙的高光与天空反射是“真实感”的主要来源之一 | 在 shaderlib 增加一个通用 `twShadeMicroPBR(albedo, rough, metal, N,V,P,shadow,cloud)`（GGX+envSpec+envDiffuse+AO），各材质先接 `rough/metal`（参考参数可见：地形 .9/.88–.93 湿 .16–.42；植被 .62–.92、specInt .15–.42；船 hull clearcoat/rough .2–.75；鱼 .4；鲸 .62），保留各自特殊项（湿沙、水下） | P1 / L |
| M2 | 船：`BoatMaterials.js:115` hull `physical(roughness .25, clearcoat 1, clearcoatRoughness .1)`；`BoatMaterials.js:157-159` 船壳 rough/clearcoat 随水下/盐/划痕变化；`BoatMaterials.js:488-570` 五金/导航灯/仪表/舱灯 emissive | `boat.frag:26-52`：`metal=0` 硬编码、Blinn-Phong 太阳高光、无 clearcoat、无 env、无地面反弹、无云影（船没有 `twCloudShadow`）、无阴影接收（casters 里有船，但船材质没调 `sampleShadow`） | 船壳/甲板/五金没有天空反射和 clearcoat，太阳高光形状也不对（Phong vs GGX）；船在云影下不暗；船不接收其它物体的阴影 | 至少：metal 从顶点/aux 取（参考有）、加 env specular + `twCloudShadow` + `sampleShadow`；clearcoat 可在 M1 之后单独给 hull material 加 | P1 / M |
| M3 | 树叶透光：`VegNodes.js:160-174` `vegTranslucency` 返回 `albedo*tint*back*forward*strength*(1-night)`；`lighting.js:428-429` 再乘**被阴影/云/山影调制后的 lightColor** | `canopy.frag:99-105`：`tint*(back*fwd*0.5)*(aoIn*0.6+0.4)` —— **没有乘 sunColor、没有乘阴影/云/夜**；`palm.frag:105-107` 乘了 `sunColor` 但没乘 shadow/cloud；`fern.frag:80-81`、`grass.frag:46-48` 各自不同 | ① 冠层在阴影里甚至夜间仍在“发光”（常数项）；② 逆光叶片的透光强度与参考不一致（参考高光时刻很亮，`ref_palms` 逆光冠层有黄绿透光）；③ 各植物表现不统一。这是“树叶发假/发暗”的一个独立原因 | 统一 `twVegTranslucency(albedo,N,V,P)`：`tint*back*forward*strength * sunColor * shadow * cloud * hill * (1-night)`，所有植被材质在直射累加后调用；冠层 AO 只作用于透光的一部分（参考乘以 `ao*0.6+0.4`） | P1 / S–M |
| M4 | 鲸鱼：`Whale.js:95-96` castShadow+receiveShadow；`Whale.js:427` roughness .62；`Whale.js:513-525` specularIntensity .45–1、水下 roughness .3、水面以上 env spec | `whale.frag:95-123`：GGX+Smith 有，但只有太阳光；无 `sampleShadow`、无 env spec、无 `twCloudShadow`；鲸鱼只在 opaque，不是 caster（`tidewater_main.cpp:2588-2598`） | 鲸背在水面以上应有天空反光/高光带，移植偏干；鲸鱼不投影、不接收阴影 | 鲸鱼加 caster + `sampleShadow`；env spec 接 M1；roughness 随水下/水膜按参考 | P2 / S |
| M5 | 鱼/珊瑚/礁石：`FishMaterial.js:690-701` GGX/金属/specInt/translucency/CLEARCOAT；`ReefMaterials.js:521-525` roughness/specularIntensity/translucency（扇珊瑚背面透光），`:586-589` 扇珊瑚 spec .2 + translucency | `fish.frag:30-38`：Lambert + 一层 sheen；无 env/clearcoat/translucency；`reef.frag:239-246`：`reefSun=0.25`/`reefAmb=0.80` 固定系数，无 spec/translucency；礁石不进 casters | 水下鱼群没有银色湿鳞高光，珊瑚没有参考的 rim/透光，礁石直射被固定压到 25%（参考是真实阴影+焦散）→ 水下画面偏平、偏蓝 | 鱼接 M1（rough .4、metal/spec 按参考）+ clearcoat；礁石接 M1 spec/translucency；把 `reefSun/reefAmb` 校准系数换成真实阴影/焦散（见 U2） | P2 / M |
| M6 | 地形：`Terrain.js:59-68` roughness .9；`:581-590` 湿沙 .42–.16、路径 .9、岩石 rough；`:610-625` AO；`:140-143` 草甸自阴影；`:138-142`+`TerrainGPU` 山影 | `terrain.frag:188-214`：Lambert+天空+反弹，无水外 PBR、无山影、无草甸自阴影、无材质 AO；湿沙镜面是手写近似（`:238-258`） | 干沙在掠射角缺少参考的微弱 sheen（不是大问题）；湿沙的天空反射只有 atmosphere 无云（A1 解决）；草甸/山谷缺少参考的明暗层次（S6/A4） | 湿沙部分保留；干沙接 M1（rough .9 的 GGX/env 很弱但存在）；山影/草甸按 S6；AO 按 A4 | P1（与 S6/A4 合并） |
| M7 | 道具/村落/木：`VillageMaterials.js`、`GameMaterials.js` 的 rough/metal 逐 pattern、湿木、金属件、玻璃；参考所有非水材质都有 env spec（`lighting.js:441-461`） | `wood.frag:66-76`、`prop.frag:58-65`：Lambert+天空+反弹；无 spec/env/湿 roughness；无阴影接收？wood/prop 调了 sampleShadow（是）；但 `wood` 网子刻意不接收阴影（`:15-25`） | 湿木板、油漆、金属道具没有反射/高光；参考码头/村落里“湿木的镜面高光”是很有辨识度的细节 | 接 M1，给木/漆/金属 pattern 一个 rough/metal 表（可从参考 pattern 表抄）；网子保留例外 | P1 / M |

### 2.5 水下光照

| # | 参考 (file:line) | 移植 (file:line) | 差距 / 可见后果 | 修复 | 优先级/工作量 |
|---|---|---|---|---|---|
| U1 | `UnderwaterLighting.js:215-268` direct：折射太阳路径 Beer-Lambert + 焦散（含色散、波面坡度、泡沫遮挡）+ 云影 + 山影；`:273-294` ambient：1.2×depth 衰减 + 蓝绿内散射；`:301-328` shadowPosition：把阴影采样点沿折射光路抬到水面入口，并按深度抖动模糊 | 移植地形/鱼/礁石/鲸/船有 direct+ambient 公式（`terrain.frag:223-235`、`fish.frag:33-38`、`reef.frag:244-246`、`whale.frag:101-121`）；但**没有 shadowPosition hook**，阴影按 P 采样；terrain 的焦散乘在 albedo（`:174-185`），影响 ambient/bounce 而不只是直射；`reefSun=0.25` 替代真实直射；`underwater` 开关按“眼睛是否在水下”而不是参考的“点是否在水面以下” | 水下直射/环境量级基本对；但焦散只“亮在反照率里”，阴影入口错位（码头/船投在水底的影位置不对），礁石直射被固定压暗、无焦散 → `port_under_1300` 看不到参考珊瑚/沙底上的焦散网 | 加 `twShadowPosition`：按 `refract(-sunDir, up, 1/1.333)` 回溯到水面 + 深度抖动；焦散改成只乘直射（ambient 不乘）；水下判断改成 `P.z < meanSeaLevel`（参考 `hookDirectModulation` 的 `d>0`），不再依赖 eye 水下；礁石接真实 shadow/焦散，逐步删 `reefSun/reefAmb` 校准。验证：`TW_SHOT=under` 13.0 同参考 | P2 / M |
| U2 | 参考焦散：`ocean/Caustics.js` 由 FFT 波面 compute 烘 512² 色散图（R/G/B 不同折射率）、gust/slick、泡沫遮挡；`CausticsSampleBaked` 按波面斜率/像素足迹过滤 | `shaderlib.inc:698-764` 三层 Worley 程序化焦散（mono），LOD 混合；`terrain.frag:174-175` 分水上/水下；`reef/fish/whale` 用 `twCausticsUnderwater` | 移植焦散是黑白程序网，参考是随波面移动、带色散和泡沫遮挡的物理焦散；水下近景（参考 `ref_underwater`）差异明显 | 中期按参考烘波面焦散图（移植已有 FFT 状态，能算斜率/泡沫）；短期把程序焦散只乘直射并加强，接受近似 | P2 / M |
| U3 | 参考水下 ambient 与水面 Snell 窗/光柱（`Underwater.js`、`Sky.js` 水下分支）；参考 `ref_underwater` 整体均值 (6,27,28) | 移植同机位均值 (16,59,75)，整体亮 2–3 倍且更蓝；水面 Snell 窗有（`sky.frag:176-192`）但偏亮 | 水下“深、绿、对比强”的参考感变成“亮蓝/灰”；一部分是水体/后处理（ocean/post 审计），一部分是材质 ambient 与焦散/曝光 | 与 ocean/post 审计合并标定；材质侧先按 U1 把焦散/直射改对，再看是否需要调 `waterAbsorption/Scattering`、水下曝光 | P2 / M（跨审计） |

---

## 3. 已有/接近忠实的部分（不要重做）

1. **太阳几何与大气回读**：`tunables.inc:332-350` 的 `applySunPath()` 与参考 `Sky.js` 的太阳位置公式一致（16.2 h 的 sunDir 与参考运行值吻合）；`tidewater_main.cpp:604-651` 的 `sunColor = transmittance × 11 × horizonFade`、`skyIrradiance`/`horizonColor` 来自 Hillaire LUT，与参考 `App.js:440-477` 同构（夜间分支只差 N1 的月亮/星/环境项）。
2. **级联阴影的主体框架**：3 级联、texel 对齐防抖、`normalBias` 按参考 texel 比例换算、级联 0 用参考的 `1.56e-5` 比较 bias、caster 斜率偏置 1.5、水面接收阴影（`shadow_map.inc:107-147,208-210,250-264`；`shaderlib:658-696`；`tidewater_main.cpp:2736-2745`）。近景接触阴影是有的（`wet2`/`port_village` 里栏杆、栈道影可见）。
3. **地面反弹钩子的方向与量级**：`twGroundBounce = sunColor*(down*0.060)` 对“朝下表面”的量级与参考 `hookBounce` 的 0.0619 很接近；且用了太阳颜色而不是固定桃色，这一点做对了（错的是 view 因子与作用面，A2）。
4. **云影的密度场**：`shaderlib.inc:552-568` 沿太阳方向 march 的是同一套可见云密度（而不是另画一张假影），方向是对的；需要的是烘 2D 图 + 统一作用面（S7）。
5. **水下直接/环境衰减公式**：`terrain.frag:223-235` 的 `refract`、`mu>=0.15`、`exp(-sigT*d/mu)`、`ambAtt = exp(-sigT*d*1.2)*0.85 + (0,0.02,0.04)*exp(-d*0.1)` 与参考 `UnderwaterLighting.js:239-288` 基本逐项对应；鱼/鲸/礁石也有同构实现。
6. **焦散的 LOD/像素足迹处理**：`shaderlib:698-744` 的近/中/远三层混合、按 footprint/距离淡出，是参考 `CausticsSampleBaked` 的合理近似（只是程序化 mono）。
7. **部分 PBR 与特殊材质**：鲸鱼的 GGX/Smith（`whale.frag:46-121`）、船的 metal/rough+Phong 近似（`boat.frag:40-51`）、湿沙的 Fresnel+GGX+天空镜（`terrain.frag:238-258`）、船的 casters、水面的 shadow 接收。
8. **植被透光的 tint 公式**：`canopy.frag:104` 的 `albedo*(1.25,1.45,0.55)+...` 是从 `VegNodes.js:167-169` 抄来的（缺的是光照调制，M3）。
9. **同机位整体光度**：15.5 `village` 整帧均值 131.6 vs 136.5、地面中位数 210.0 vs 216.8；16.2 `beach` 地面中位数 199.5 vs 200.4。说明全局曝光/大气回读的标定大体正确，**计划中不要把“整体加亮/加暖”当第一手段**。

---

## 4. 建议修复顺序（按 ROI，含验证）

> 顺序理由：阴影 bias 的历史妥协正是因为“基础光比参考暗”（`shadow_map.inc:9-15` 自述）。先修间接光/环境，再按参考 bias 标定阴影，避免二次返工。

**阶段 A（P1，M）间接光地基：A1 env 探针 + A2 ground bounce + A3 AO ambient-only + S7 云影应用面统一**
- 产出：`twEnvDiffuse/twEnvSpecular`（SH9 + 128² 小 cube）、`twGroundBounce(P,N)`（512² bake + view/height/selfShade/cloud）、post AO 的 ambientOnly 权重、所有不透明材质直射项统一 `× cloudShadow × terrainSunShadow`。
- 验证：15.5 `village`、16.2 `beach` 同机位地面 p5/p25 与参考差 <3%；`sunsetWest` 18.05 天空/地面均值接近参考；湿木/船壳近景出现天空反射；`TW_BOUNCE=0/1` 在竖墙/船壳/栈桥底面有可见差异。

**阶段 B（P1，M）阴影正确性：S5 alpha-test caster + 树冠代理 + 棕榈接收阴影；S1 远级联 bias；S6 heightfield 山影；S3 最后级联淡出**
- 验证：棕榈带近景 shadow on/off 对比 `ref_palms_0950` 的羽状影；`TW_TOD=17.6` 海滩/`tLowSun` 出现参考的长山影；远景房屋/树影不脱脚；`TW_SHADOWS=0` A/B 在 16.2 h 有 >10% 局部差异、在 18.05 h 差异 <2%（说明日落由环境光主导，别用日落测阴影）。

**阶段 C（P1，L）材质光照响应：M1 通用微 PBR（env spec/GGX/metal/rough）+ M2 船 clearcoat + M3 植被透光调制 + M7 木/道具**
- 验证：船壳/湿木/金属件/鱼/鲸背的近景高光与参考；夜间树叶不再自发光（N1 后检查）。

**阶段 D（P0 夜间，L）N1 夜天/月亮/星 + N2 局部灯 + N3 自发光玻璃 + N4 每帧更新**
- 验证：TOD=22 村庄/码头/船/摊位同机位与参考对比（需要参考 harness 补一张 time=22 的参考静帧）；L 手电在水下能照亮珊瑚/鱼；灯光近邻切换不跳变。

**阶段 E（P2，M）水下 U1–U3 + S8 生物/鲸鱼阴影 + S9 夜间阴影切换 + A4 材质 AO + S4 深度纹理**
- 验证：`TW_SHOT=under` 13.0 与 `ref_underwater_1300` 的焦散/珊瑚对比；`ref_waterline`/`pierShallows` 的浅水阴影位置。

工作量标记：S（≤0.5 天）、M（1–2 天）、L（3 天+，视是否要接 TAA/烘焙管线）。

---

## 5. 截图索引（均在 `tmp/audit/lighting/`）

| 文件 | 内容 / 用途 |
|---|---|
| `ref_beach_1620.png` / `port_beach_1620.png` | DebugViews `beach` 16.2 h 参考/移植同机位；地面亮度分位数、天空对比 |
| `ref_village_1550.png` / `port_village_1550.png` | `village` 15.5 h；阴影填充（p5 69.9 vs 83.3）、村落/树冠影对比 |
| `ref_pier_1550.png` / `port_pier_1550.png` | `pier` 15.5 h；船/水面/水下浅滩光照（水色差异主要归 ocean/post） |
| `ref_palms_0950.png` | `palms` 9.5 h；参考的羽状棕榈影、背光叶透光、沙面高光（移植无同机位帧，用于 S5/M3 验收标准） |
| `ref_sunsetWest_1805.png` / `sunsetwest.png` | `sunsetWest` 18.05 h 参考/移植同机位；天空均值 (100,75,63) vs (78,61,55)，地面 B 通道低 19% → env 探针/云反射差距 |
| `ref_sunset_1835.png` / `port_sunset_1835.png` | `sunset` 18.35 h；两边都很暗，参考有月亮/星/微亮浪，移植无月无星、云偏红棕（夜天 N1） |
| `ref_underwater_1300.png` / `port_under_1300.png` | `underwater` 13.0 h；参考焦散网/珊瑚细节 vs 移植偏亮偏蓝、无焦散（U1/U2） |
| `night.png`、`port_night_from_parity.png` | TOD=22 移植夜景（默认相机 / parity 相机）；近黑，无月/星/灯/发光玻璃 |
| `sunsetwest_noshadow.png` | 同机位 `TW_SHADOWS=0`；帧均值只差 (0.9,0.4,0.1)≈1.3%，证明 18.05 h 画面由环境/间接光主导，不是阴影问题 |

像素统计（Python/PIL，整帧均值；地面=下 40%，天空=上 40%）：

| 视图 | 参考 | 移植 |
|---|---|---|
| village 15.5 整帧 | 136.5 / 136.0 / 114.8 | 131.6 / 131.5 / 113.5 |
| village 15.5 地面 p5 / p25 / p50 | 83.3 / 210.6 / 216.8 | 69.9 / 199.5 / 210.0 |
| beach 16.2 整帧 | 163.8 / 171.3 / 175.5 | 159.6 / 167.7 / 172.3 |
| beach 16.2 地面 p5 / p50 | 191.5 / 200.4 | 178.6 / 199.5 |
| sunsetWest 18.05 天空 | 99.5 / 74.7 / 62.7 | 78.1 / 61.0 / 54.8 |
| sunsetWest 18.05 地面 | 58.9 / 37.0 / 28.4 | 58.8 / 36.5 / 23.0 |
| underwater 13.0 整帧 | 6.0 / 27.0 / 27.9 | 16.3 / 58.7 / 75.2 |

统计命令（可复现）：

```bash
python -c "
from PIL import Image; import numpy as np
for p in ['tmp/refstills/ref-village.png','tmp/parity/port-village.png']:
    im=np.asarray(Image.open(p).convert('RGB')).astype(np.float32); h=im.shape[0]
    g=im[int(h*0.6):].reshape(-1,3); lum=0.299*g[:,0]+0.587*g[:,1]+0.114*g[:,2]
    print(p, np.round(g.mean(0),1), np.round(np.percentile(lum,[5,25,50,75,95]),1))
"
```

---

## 6. 本次运行记录（保证串行）

| 次数 | 命令关键 env / 参数 | 输出 |
|---|---|---|
| 1 | `TW_TOD=22`，默认相机，`--shot night.bmp`，1280×720 | `night.png`（近黑） |
| 2 | `TW_TOD=18.05`，`TW_EYE=-20,-50,2.5,106.2,10.5,6.7`，`TW_SHADOWS=1` | `sunsetwest.png` |
| 3 | 同上，`TW_SHADOWS=0` | `sunsetwest_noshadow.png` |

每次运行前都等待其它审计的 `osgVerse_Tidewater` 退出；运行期间没有并发 demo。参考静帧由另一路 harness 产出（`tmp/refstills`），本审计只读。

---

## 7. 与其它审计的边界（避免计划重复）

- **天空/云/后期**：天空 LUT 的放射纹、云的形状/亮度、太阳盘附近白方点（疑似 lens flare/bokeh 元素）、白平衡/ACES/曝光曲线 → sky-post 审计。本文的 A1 只负责“把天空/云变成材质可用的 SH/IBL”，不改天空绘制本身。
- **水面/水下介质**：水体颜色、折射、Snell 窗、泡沫、水下后处理的整体亮度/蓝移 → ocean/post 审计；本文 U1–U3 只负责“材质接到的直射/环境/焦散/阴影入口”。
- **地形 albedo、植被几何/散布、村落/道具几何**：terrain/vegetation/village-props 审计；本文提到它们只为说明光照后果（例如树冠不投影、沙色偏白）。
- **AO/GTAO 算法本身**：post 审计；本文只要求“AO 乘到 ambient 而不是全辐射”（A3）。
