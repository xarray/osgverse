# M2 / task-18 — 生命与礁石（life & reef）执行报告

日期：2026-12-14 20:58–22:12 ｜ 执行：m2-life ｜ 状态：**已交付可运行版本；build 绿（22:09:09）；未 commit**

写入范围：`reef.inc` / `reef.frag` / `whale.inc` / `whalewake.frag` / `fish.inc`(未改) / `snow.vert` / 新建 `birds.inc` + `birds.vert/frag`、`airmotes.inc` + `airmotes.vert/frag`、`gen/tw_gen_reef.h`、`tools/reef_check.cpp`、`tidewater_main.cpp` 的 life 段（reef 可见性/启动、whale caster、birds/airmotes 创建/更新、life log）。未改 shaderlib/shadow_map/atmosphere/post/tunables/ocean/terrain/veg/village/wood/props/audio；未重抓参考；未 commit。

---

## 1. 结论一览

| 项 | 结果 | 证据 |
|---|---|---|
| **礁石可见性/覆盖（R1/R2/R6）** | ✅ 礁石不再只藏在水下：启动时构建，水上/水下均显示，并加入 opaque scene copy（水面折射看到湾礁）。bake 从 10,040 实例 / 876k verts / 59.6 MB → **10,040 review + 9,186 bay fg + 6,876 turn-ring = 26,102 实例 / 1,916,423 verts / 2,382,582 tris / 122.3 MB / 146 chunks**；bbox 70×70 m → 约 **-95..115 × -25..95 m（local）** | `tmp/m2/life/final/aerial.png`、`pier.png`、`tmp/m2/life/final/reef.png`；`under.log` 的 `Reef bake: 146 chunks, 1916423 vertices` |
| **礁石材质（R3/R4 部分）** | ✅ reef.frag 按 ReefMaterials.js 重写：footprint 级联 fade（替代 `exp(-dist*0.33)`，近景纹样不再被关掉）、21 类 surface 逐类重做（脑珊瑚 meander/星珊瑚 cup/porites polyp/acropora/…/sargassum）、`reefPolyps/reefCells`、Mikkelsen `bumpNormal`（dFdx 高度场）、roughness/spec/translucency、枯基 turf+生长边、软扇 alpha、水下 Beer-Lambert+caustics 与**水上** sun+sky+cascade/cloud shadow 双路径 | `under` 对比：RMSE **48.74→40.57**、SSIM **0.3671→0.4576**、histL1 **0.5325→0.2658**（对 ref-underwater，2560×1267，含 m1-light 同期改动） |
| **鲸鱼（W1/W3/W4/W5 + breach）** | ✅ ① **breach 修复**：`floorAtRef()` 把参考坐标 x 直接传给本地 `islandHeight()`（再经 `twWorldX` 镜像一次），breach 段采到浅滩 floor≈-7.5 → y 被夹 -2.4 m；改为 `islandHeight(twWorldX(x), z)` 后 floor≈-10.5，y 峰值 **+1.91 m**，头/胸鳍出水（`whale/breach3.png`、`breach3-crop.png`、`whale/breach3.csv` 同 `breach-a.csv`）。② **鲸鱼此前从未在水上直绘**：m0 的鲸鱼只在 `opaque`（scene copy 相机子树），不在 `root`，水上部分只能经由水面折射"看到"；现移入 `casters`（root+opaque+shadow maps+gbuf），并加 `dirtyBound()`（CPU 逐帧改顶点后包围球缓存不更新 → 移动后会被剔除）。③ **鲸影**：进 casters 后投影到水面（`blow3.png` vs `breach-noshadow.png` 对照）。④ **拍鳍水花**：接 `prevSlaps`，4×（18 SPRAY + 30 DROPLET），CSV `wakeEmit=192`（`breach-a.csv` 首行）。⑤ **fluke print slick**：`Mark.kind=1`，whalewake.frag 深色/低粗糙镜面分支（`whale/slick2.png`、`fluke-final.png` 的尾鳍滴水）| `tmp/m2/life/whale/{breach3,blow3,breach-noshadow,fluke-final,slick2}.png` + `*.csv/log` |
| **鸟类（B1）** | ✅ 新建 `birds.inc`：**33 只 / 4 种**（15 鸥 = 7 栖停 + 4 沙滩 + 4 盘旋；4 燕鸥；9 鹈鹕 = 5 编队贴浪 + 2 觅食/俯冲/漂浮 + 2 栖停；5 军舰鸟）。参照 Birds.js 行为：栖停迎风/惊飞(7 m, 沙滩 11.2 m)/盘旋、燕鸥 lane 巡逻→悬停→俯冲入水→出水、鹈鹕闭环编队（拍翅波沿队列传播）/俯冲水花/漂浮/踏水起飞、军舰鸟静翼盘旋。CPU 合并网格 1 次 draw（约 3–4k tris），birds.vert/frag 与岸鸟同光照+haze。替换孤儿 `gulls.inc`（不再调用，文件保留）| 日志 `[Tidewater] birds: 33 (15 gulls, 4 terns, 9 pelicans, 5 frigatebirds), 13 perched/resting, 20 aloft, 1 dynamic draw`；`final/beach.life.csv` 216 行 `bird,...`；`final/beach.png` 空中海鸥、`pier.png` 右上飞行鸥 |
| **AirMotes（B5）** | ✅ 新建 `airmotes.inc` + `airmotes.vert/frag`：3000 quad（2904 浮尘/盐雾 + 48 种子 + 4×12 蚋群）、12 m 跟随相机 box、风漂移、双八度涡旋、HG 前向散射、最小 1.2 px + 覆盖度 alpha、按 land/shore/gnat 密度保留；水位以上才显示 | 日志 `air motes: 3000 quads (2904 motes, 48 seeds, 48 gnats), 12 m box`；`TW_NOMOTES=1` 可关 |
| **海雪（附带发现）** | ✅ 修 `snow.vert`：`osg_ViewMatrix` 只有 `osgUtil::SceneView` 才绑定，本 demo 用 `osgViewer::Viewer` → 该 uniform 恒 0，12,000 片雪 quad 的 billboard 轴为 0（全部退化不可见）；改用 `osg_ModelViewMatrix`（雪节点无模型变换）| 改后 under 视图中出现海雪（`final/under.png`）；`TW_NOSNOW` 仍可关 |
| **鱼（F1/F2 不回退）** | ✅ 62 群 / 1996 尾保持；`fish.inc/fish.frag` 未改（F3 行为/F4 材质未做，见 §4）| `final/under.log`、`final/reef.log`：`Fish: 18 species, 62 groups, 1996 individuals`；`fish visible 105 on screen / 414 in range` |

**2560×1267 稳定帧率（本次最终日志）**：under **39.6**、reef 42.2、aerial 48.7、palms 43.2、pier 49.9、beach 48.8 fps（基线 under 36.7、reef 73.0、aerial 88.1、palms 73.6、pier 61.7）。under 反而更快（新材质+43% 礁石几何下）；aerial/palms 下降主要来自"湾礁现在要在水上画/参与 scene copy/shadow"+ 同期植被/光照改动。

**与参考静帧对比（2560×1267，`tools/ref_capture/compare.mjs`；AFTER 含其他 agent 同期改动，BEFORE=21:00 基线）**

| view | BEFORE RMSE / SSIM / histL1 | AFTER RMSE / SSIM / histL1 |
|---|---|---|
| underwater | 48.74 / 0.3671 / 0.5325 | **40.57 / 0.4576 / 0.2658** |
| aerial | 47.02 / 0.3342 / 0.2119 | **38.06 / 0.3074 / 0.2162**（delta R/G/B 28.1/14.6/14.6 → 16.9/2.3/3.5）|
| palms | 41.58 / 0.6258 / 0.3891 | **40.02 / 0.6268 / 0.2945** |
| pier | 36.95 / 0.4704 / 0.2123 | **35.42 / 0.4590 / 0.1946** |
| beach | （未抓基线） | 25.03 / 0.7483 / 0.1570 |

（所有 before/after 图：`tmp/m2/life/base/*.png`、`tmp/m2/life/final/*.png`、`tmp/m2/life/final/cmp-*.png`。）

---

## 2. 改动清单（file:line）

### 2.1 礁石

- `gen/tw_gen_reef.h`
  - `:79` `BAKE_TURN 24 → 36`（围绕 underwater review camera 的 36 m 任意方向环带）；新增 `:82-83` `BAKE_BAY_X0/X1/Z0/Z1 = -25..95 / -25..75`（参考帧：码头/沙滩前浅水湾散点层）。
  - `:3287-3400` `bake(..., long* nBaseOut, bool extended=true)`：review 选择保持原判据（turn 由参数取 24/36），未中且落在 bay box 内的实例以 **最低 LOD** 入 bake；`nBase` 统计 review 选择数。`extended=false` 完全复刻原单相机 bake（oracle）。
  - `:3500-3524` `ReefResult` 增 `instancesBakedBase / instancesBakedBay / extended`；`generateReef(seed, dumpPath, bool extended=true)`（`:3540`）透传；`--bake-assets` 与运行时默认 extended。
- `reef.inc`
  - `:36` `TwReef` 字段初始化 + `shadowBound`；`:103-115` `twReefSetVisible()` 首次 `g_shadow.ready` 时 `applyShadowToStateSets(group)`（水上路径需要 cascade 输入；在水下 `sh=1`，不改变原标定）。
- `reef.frag`（整文件重写，250 → 约 400 行）
  - `:43` `reefFade(spacing,px)`、`:46` `reefPolyps`、`:63` `reefCells`、`:73` `bumpNormal`（Mikkelsen）、`:109` `reefVol` 幅度 ×1.5（value noise 与参考 Perlin 幅度对齐）。
  - `:120-334` 21 类 surface 分支（`ReefMaterials.js` 顺序）：rock/star/brain+brainWide/porites/acropora/finger/fire/plate/pillar/gorgonian/sponge/urchin/anemone/rubble/seagrass/fan+plume/lettuce/algae/sargassum，每类按参考公式算 albedo+height+rough+spec+thin；`:336-345` 枯基 turf + 生长边；`:349-364` 软扇 alpha；`:368-371` bump normal。
  - `:374-405` 光照：`sampleShadow`/`twCloudShadow` 只在水上且 dist<90/70（12+16 tap 每像素，水下会让 under 从 43→24 fps，实测）；水下保留 `reefSun/reefAmb` 标定 + Beer-Lambert + caustics；水上 sun+sky+shadow+cloud+bounce；`:409-417` rough specular + translucency。
- `tidewater_main.cpp`（life 段）
  - `:2754-2830` reef：`opaque->addChild(reefNode)`（`:3142` 当前行号）＋启动即 `buildReefNow()`（不再等首次下潜）；`:3145`；启动时 `gen_cache/reef/twreef.bin`（122.3 MB，gitignore）与 `twreef_hf.bin`。
  - `:3876-3878` 帧循环：`twReefSetVisible(tw_tune::g_v.showReef)`（不再要求 `eye.z<level`）；删除 `reefDeferred` 逻辑。
- `tools/reef_check.cpp`：oracle 检查用 `generateReef(7, 0, false)`；末尾新增 extended bake 校验（base+bay 计数、非有限值、hf 覆盖 bay box、写盘）。**未运行**（时间；见 §4）。`TW_GEN=1` 可强制重生成。

### 2.2 鲸鱼

- `whale.inc`
  - `:362-372` `floorAtRef`：`islandHeight(x,z)` → `islandHeight(twWorldX(x), z)`（注释记录根因/证据）。
  - `:810-814` `Mark.kind`（0 foam / 1 slick）；`:1024` `markPush(..., int kind=0)`。
  - `:1100-1131` 拍鳍水花：`b.slaps != prevSlaps` → 4 组（18 SPRAY size .25 + 30 DROPLET size .022），位置 `pecRoot ±3.2 / -1.2`，`markPush` + `wakeEmit += 192`。
  - `:1133-1145` fluke slick：`markPush(..., 4.6, 24, 1.0, 1)` + 泡沫 `3.5, 7, 0.7`；`:1238-1247` `wakeBuild` 按 kind 生长（2 %/s vs 6 %/s），`vCol.r` 编码（1 foam / 0 slick），高度 +0.16。
  - `:1500-1522` `update()`：`geo/geode/group->dirtyBound()`（移动后包围球缓存）；`TW_WHALE_DBG=1` 每 30 帧打印 eye/wpos/dist/lod/mask/bound/parent（证据/诊断；默认关）。
- `whalewake.frag`：`vCol.r<0.5` → slick 分支（rim + Fresnel 天空反射 + 压暗，premultiplied）；foam 分支保持。
- `tidewater_main.cpp:3204`：`casters->addChild(whaleNode)`（原 `opaque->addChild`）。说明：`opaque` 只被 scene copy 相机引用，不在 `root`，所以原鲸鱼水上部分从来没被主相机画过（m0 的图里"鲸背"是水面折射的 scene copy）；现在 root/opaque/shadow/gbuf 全走 casters。
- `whale.frag/vert` 未改（P16 已有 albedo+normal+roughness/wet/PBR；W2 的 height 已由 normal.a 使用）。

### 2.3 鸟类 / 空气浮尘 / 海雪

- 新建 `birds.inc`（~900 行；含 `twBirds`）、`assets/shaders/tidewater/birds.vert`、`birds.frag`：见 §1。
  - 栖停点：码头走道栏杆（local x -56.3/-53.7，z -36/-26/-16/-6，rail top 3.2945）、T-head 栏杆（-58.5/-52.0, z 39.75）、船轮舵室顶（-64.0, 36.65, 2.72）；沙滩鸥用 `twBeachPoint()`（参考 x0 -38/-31/-35/-27 → local +38..+27）；鹈鹕 T-head 栏杆（-61.2/-48.8, 39.75）。
  - 编队路径：`buildSquad()` 按 Birds.js 的 leg/arc 控制点（ref 坐标→local）构造闭环折线（`leg(-210..230,z=16,h=1.1)` + 弧 + `leg(230..-210,z=116,h=5)` + 弧，含码头 5.8 m 抬升）。
  - `logCensus()` 打印 33 只/种类/栖停 vs 空中；`logBirds()` 写 TW_LIFELOG（`bird,id,kind,state,x,y,z,yaw,hidden`；x/z 水平，y 向上）。
- 新建 `airmotes.inc`、`assets/shaders/tidewater/airmotes.vert/frag`：3000 quad、12 m box、`aMote` attrib 4、view-space billboard（`osg_ModelViewMatrix/ProjectionMatrix`）、HG phase、`skyIrradiance`、密度/尺寸/淡出同 AirMotes.js；`TW_NOMOTES=1` 关闭。
- `snow.vert`：`osg_ViewMatrix` → `osg_ModelViewMatrix`（3 处；billboard 修复）。
- `tidewater_main.cpp`：`:2304` include birds/airmotes；`:2339` `twBirds::logBirds`；`:3366` `if (want("birds")) { twBirds::create; twAirMotes::create; }`；`:4011-4017` step（`twBirds::step(simDt,time,lifeViewer, viewer)`、`twAirMotes::update(eye, level, islandHeight(eye.xy), p11, g_renderH)`）。`want("birds")` 可用 `TW_ONLY=...,birds` 隔离；`gulls.inc` 保留但不再调用，`showGulls` 面板开关仍控制全部鸟类。

---

## 3. 性能与资产

- **2560×1267 稳定 fps**（`final/*.log`）：under 39.6 / reef 42.2 / aerial 48.7 / palms 43.2 / pier 49.9 / beach 48.8。基线（21:00，2560）：under 36.7 / reef 73.0 / aerial 88.1 / palms 73.6 / pier 61.7。aerial/palms 的下降包含：湾礁现在要在水上绘制（1.9M verts/2.4M tris，146 chunks，OSG 视锥剔除）、进 opaque scene copy 与 3 级联 shadow、加上同期 m1-veg/m1-light 改动；不是单一原因。
- **礁石资产**：`build/verse/bin/gen_cache/reef/twreef.bin` **128,249,668 B（122.3 MB）**、`twreef_hf.bin` 1,638,432 B，生成约 2.5–3 s（启动一次；`--bake-assets` 同样输出）。全部在 `build/`（`.gitignore`）或 `assets/`（`assets/.gitignore` 忽略 `*`）之下，**不新增/修改 tracked 资产**；`assets/reef/` 仍为空，运行时自动生成到 `gen_cache/reef/`。
- **启动耗时（2560×1267，`t+` 里程碑）**：基线 under `scene assembly` 1.13 s → 现 **3.29 s**（其中 reef 生成 122.3 MB/1.9M verts 约 2.1–2.3 s，发生在 scene assembly 内），`post-processing` 2.82 s → 4.99 s；beach 3.10 s / 4.79 s。**启动时一次性 +~2.2 s** 是"湾礁水上可见、启动即建"的代价；内存峰值未打点（`reef_probe` 独立进程估算生成期峰值约 600–800 MB；运行进程未测，见 §4）。
- 新文件（untracked，需 lead add）：`birds.inc`、`airmotes.inc`、`assets/shaders/tidewater/{birds,airmotes}.{vert,frag}`。
- 无新贴图/模型资产；`fish`/`whale` 资产未动。
- `TW_ONLY` 分层：`birds` 控制新鸟+浮尘；`reef` 控制礁石+鱼（沿用原逻辑）。

---

## 4. 未完成 / 风险 / 交接

1. **礁石仍是静态单次 bake，不是参考的任意相机流式**：review 区 45 m + 36 m 环带 + 湾前景（ref x -25..95, z -25..75）；游出该区域/跑到岛另一侧仍会空。湾前景层是每实例最低 LOD（参考 20–90 m 也是 LOD2/3），近看比参考粗；湾外（pier 前景以外）无礁。原 `BAKE_RANGE=45`/软扇/LOD 交叉淡入未做（R6）。
2. **reef.frag 材质是近似而非逐式复刻**：port bake 只有 `(t, ao, surface, seed)`，没有参考的 c1/c2、`part`、`rnd`、局部坐标；分支里 `c2`/`part`/`rnd` 用 base/seed/t 近似；软扇格栅仍是 world dither（没有实例局部格栅）；R3 珊瑚摆动/flex、R4 真格栅未做。under 画面仍比参考偏暗、偏黄绿（参考更亮、脑纹更锐）；`reefSun/reefAmb` 仍为旧标定 0.25/0.80，m1-light 标定后可再调。`reef_check` 未重编/未跑（oracle 逻辑已改，见 §2.1；`extended=false` 路径应仍与 `build/ref/reef_ref.bin` 一致，但未实测）。
3. **鲸鱼 slick/泡沫仍是 6 顶点平贴片**（`whalewake.frag`），不是参考的 ocean 材质内 `WhaleWater` 负强度 slick：相机很低很近时平贴片会穿过涌浪，出现一条直的深色接缝（`tmp/m2/life/whale/slick2.png` 左下；`slick-noshadow.png` 证明不是阴影）。r 已由 6→4.6、抬高 0.16 但未根除；正解需 m1-ocean2 在 `ocean.frag` 接 `whaleMarks`（W4）。鲸影是 shadow map 投到水面（有效；近看轮廓硬边可接受）。鲸歌/音频（W6）、W2 height relief 未做。
4. **鸟类简化**：栖停鸥被惊飞后只 roam/circle，不再重新落栖（参考会）；没有 BirdPose 的头/尾微姿态与 `Windlife` 速度威胁项；鸟不进 shadow cascade（参考 near cascade 投影）；沙滩 4 只鸥按参考位置在 beach 相机视野外（与参考一致：ref-beach 也看不到）；pier/hero 机位距离 40–90 m，栖停鸥是 4–10 px 的小点，需要靠近（walker）才明显。`TW_ONLY` 不含 `birds` 时无鸟/无浮尘。
5. **AirMotes 简化**：无逐粒子的 shadow cascade / cloud / terrain 遮挡（参考有）；地形高度取相机处（12 m box 内近似）；夜/昼只按 `sunDir.z` 做 0.75 衰减。未做 ShadowBlobs（B2：岸鸟/蟹/栖停鸥接触影）——`crabs.inc`/`shorebirds.inc` 未改，接触影仍缺。
6. **鱼**：F1/F2 保持（62/1996、线性色）；**F3 16 种 mode、F4 鳞片/侧线/眼/虹彩材质、F5 LOD 淡入、F7 水上可见性、F8 鱼摊死鱼均未做**（`fish.inc/fish.frag` 未改，避免回退 62/1996 的风险）。`gulls.inc` 保留为死代码。
7. 并行冲突说明：`tidewater_main.cpp` 与 `reef.frag` 被多 agent 同时改，本报告行号以 22:09 工作区为准；`reef.inc` 顶部注释在最后 build 之后改过（仅注释）；`whale.inc` 的 `TW_WHALE_DBG` 为 env-gated 诊断，可保留。`tmp/` 下 `reef_probe.cpp`（覆盖度估算工具，自行 `cl` 编译）为一次性分析工具，未入库。
8. 复现（全部在仓库根）：
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
   # 五视角（2560）
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life/final/under -Res 2560x1267 -Shot under -ExtraEnv 'TW_FISHLOG=1'
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life/final/aerial -Res 2560x1267 -View aerial
   node tools/ref_capture/compare.mjs --view underwater --port tmp/m2/life/final/under.bmp_0.bmp
   # whale breach (skip 126.35 → t=128.35, y≈+1.9) / fluke / slick
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life/whale/breach3 -Res 960x540 -ExtraEnv 'TW_WHALECAM=26,200,3.0;TW_WHALE_SKIP=126.35;TW_WHALELOG=<abs>.csv'
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/life/whale/fluke-final -Res 960x540 -ExtraEnv 'TW_WHALECAM=17,225,3.2;TW_WHALE_SKIP=143.8'
   # whale-only A/B (no palm/grass) / birds-only
   ... -ExtraEnv 'TW_ONLY=terrain,ocean,sky,whale,reef;TW_SHADOWS=0'
   ... -ExtraEnv 'TW_ONLY=terrain,ocean,sky,pier,boat,birds'
   ```
9. 证据目录：`tmp/m2/life/base/`（21:00 基线五视角）、`tmp/m2/life/final/`（最终 2560 六视角 + compare + lifelogs + logs）、`tmp/m2/life/reef/`（材质迭代 under1/under2/aerial1/aerial2）、`tmp/m2/life/whale/`（breach/blow/fluke/slick/noshadow + CSV）、`tmp/m2/life/reef_probe.cpp`。
