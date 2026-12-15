# Tidewater demo — runtime asset manifest（2026-12-14，M0 当前）

本文档描述**当前真实需要**的运行时资产。旧的 “77 个文件 / 226.7 MiB / 全部必须存在” 清单已作废：
绝大多数几何与纹理现在由 C++ 生成器（`gen/tw_gen_*.h`）在运行时生成并缓存到 `gen_cache/`，
`assets/` 只保留**无法程序化生成**的 4 类外部资产。

| 类别 | 位置 | 文件数 | 体积 | 入库 |
|---|---|---:|---:|---|
| 云（64³ 形状体积） | `assets/clouds/` | 1（+README） | 1.00 MiB | 否（`assets/.gitignore`） |
| 鲸鱼 | `assets/whale/` | 4 | 7.31 MiB | 否 |
| 音频 | `assets/audio/` | 49 | 25.11 MiB | 否 |
| 道具/招牌 | `assets/props/` | 31 | 29.11 MiB | 否 |
| **非生成资产合计** | `assets/` | **85 数据文件**（+README/MANIFEST） | **约 62.5 MiB**（65,573,572 B，含 clouds/README） | 否 |
| **运行时生成（缓存）** | `build/verse/bin/gen_cache/` | 20 | 163.3 MiB（171,253,658 B） | 否（`build/` 被忽略） |

`assets/.gitignore` 忽略目录下全部内容（只保留 `.gitignore` 与本文档）；仓库只提交脚本、清单与
`refshots/` 参考 JPEG。`assets/` 下不再有 `terrain/`、`vegetation/`、`reef/`、`boat/`、`village/`、
`ocean/`、`overlays/` 等目录——这些现在全部运行时生成（`overlays/` 退役，见下）。

## 路径约定

- 运行时通过环境变量 **`TW_ASSET_DIR`** 指向 `osgverse/applications/tidewater_demo/assets/`
  （`tools/shot.ps1`、`run_tidewater.ps1` 已设置）。源码仍保留**旧开发机的绝对路径 fallback 常量**（未改），
  所以**直接跑 exe 时请设 `TW_ASSET_DIR`**。
- `props_scene.inc` 的 `twScan::DIR` 已改为跟随 `g_assetDir`；鲸鱼/音频/云等也都从 `TW_ASSET_DIR`
  （`ASSET_DIR`/`g_assetDir`）读取，不再有写死的本机资产路径。
- 缺失文件的降级：资产缺失时启动日志会打 `missing ...` / `unavailable` / `missing texture` 等并降级
  （例如缺鱼/礁石会自动从代码生成到 `gen_cache/`；缺音频 `0/3 layers started`）；不会崩溃，也不会静默
  假装完整。当前全资产位只应剩一条预期中的 `title overlay missing`（见下）。

## 1. `clouds/` — 1 文件，1.00 MiB

| 文件 | 大小 | 读取方 | 说明 |
|---|---:|---|---|
| `cloudshape64.raw` | 1,048,576 B | `textures.inc`（`twLoadCloudShape`） | 64³ RGBA8。上游 `reference/public/clouds/baseShape64.bin` 的 mip0（`NZZ1` 帧 + 16B 头 + RGBA8 mip 链），即参考实际采样的 Perlin-Worley 基底形状。MIT（© DRG Software Solutions LLC）。详 `clouds/README.md` |
| `README.md` | 613 B | — | 来源与格式说明 |

- `cloudmap_2048.raw` / `weather_1024.raw` 不在 assets 里：由 `gen/tw_gen_cloud.h` 运行时生成到
  `gen_cache/s<seed>/clouds/`。其中 live sky 只采样 `twCloudWeather`（天气场）与 `twCloudShape`；
  `cloudmap_2048.raw` 仅保留给已不再绘制的 2-D fallback（旧的 `Clouds.js` 平面云路径是死代码）。
- `cloudshape64.raw` 缺失时生成器会产出三通道梯度噪声替身（结构接近、数据不同），日志会提示；
  正常资产位应使用本文件。

## 2. `whale/` — 4 文件，7.31 MiB

由 `tools/assets/make_whale_assets.mjs` 从 `reference/public/models/whale/` 生成（输入为
`humpback.bin` / `humpback.json` / `humpback_albedo.png` / `humpback_height.png`）。

| 文件 | 大小 | 说明 |
|---|---:|---|
| `humpback.bin` | 3,469,416 B | 上游几何原样拷贝；3 个 LOD（79,870 / 11,602 / 1,734 tris） |
| `twwhale_rig.txt` | 3,571 B | 40 帧脊线 rig 展平（snoutZ/notchZ/blowhole/pecL/pecR/centerline），`whale.inc` 解析 |
| `whale_albedo_1024x512.raw` | 2,097,152 B | 1024×512 RGBA8 sRGB albedo（4096×2048 源 4× box downsample） |
| `whale_normal_1024x512.raw` | 2,097,152 B | 1024×512 RGBA8：RGB=切空间法线、A=height/AO（由 height 推导的近似，非参考 3-tap bump；M2） |

校验：`node tools/assets/make_whale_assets.mjs --check`（同时核对 `whale.inc` 的 LOD 表与 `humpback.json`）。
运行日志基线：`whale model: 3469416 B, LOD tris 79870 / 11602 / 1734`、`whale rig: ...`、
两个 raw `loaded: 1024x512`、`whale surfacing: 5 breaths, 26 keys`。

## 3. `audio/` — 49 文件，25.11 MiB

由 `tools/assets/convert_audio.mjs` 从 `reference/public/audio/` 生成（需要 ffmpeg）。

| 内容 | 数量 | 体积 | 说明 |
|---|---:|---:|---|
| 参考 ogg 原样复制 | 43 | 5.15 MiB（5,401,350 B） | 上游 43 个录音（`reference/CREDITS.md` 文字写 42 段，实际目录 43 个）；当前只播放其中 3 个，其余 40 个留给 M2 事件音/位置音频 |
| 3 层 PCM WAV | 3 | 19.95 MiB | `surf.wav` ← `surf_far.ogg`（52.00 s，0.78）；`wind.wav` ← `wind.ogg`（60.00 s，0.30）；`gulls.wav` ← `gull.ogg`（6.57 s，0.15）。PCM s16le / 44.1 kHz / stereo；`+bitexact` 可重复 |
| `CREDITS.md` | 1 | 10,394 B | 上游 Freesound/CC0 署名清单，原样复制 |
| `README.md` | 1 | 5,050 B | 脚本生成的映射/转码/播放说明 |
| `conversion-manifest.json` | 1 | 11,615 B | 源→目标、时长、字节、sha256、基准增益、ffmpeg 命令、44 个复制件校验 |

当前播放实现：`audio.inc` 的 Win32 `waveOut` 3 路混音线程（`surf`/`wind`/`gulls`，无新库）；
**MCI 已不再使用**。`TW_NOAUDIO=1` 可禁用音频。校验：`node tools/assets/convert_audio.mjs --check`；
运行日志基线：`audio: 3/3 layers started (surf, wind, gulls)`。
M 键静音/音量 UI 与完整 SoundScape（事件音/HRTF/低通/limiter）属 M2，详见 `docs/fidelity/m0/audio.md`。

## 4. `props/` — 31 文件，29.11 MiB

由 `tools/assets/repack_props.mjs` 从 `reference/public/models/props/` 生成（PNG/JPEG 解码需要
ffmpeg；PNG 用纯 JS zlib）。

| 文件 | 数量 / 大小 | 说明 |
|---|---|---|
| `props_atlas_a.raw` | 1 / 16,777,216 B | 2048² RGBA8，4×4×512² cells；cell 0–14 = 15 个 layer，cell 15 中性灰。源像素保持 sRGB 字节 |
| `signs_2048x1024.raw` | 1 / 8,388,608 B | 2048×1024 RGBA8 = `signs.png` 解码（alpha 保留），逐字节一致 |
| `props_catalog.txt` | 1 / 2,407 B | 14 行 `name cell vc ic` + `#` 注释（layer↔cell、bbox）；`twScan::load` 只读前 4 列 |
| `meshes/<name>.obj` | 14 / 5,349,908 B | `v/vn/vt/f`，UV 已映射到 atlas（half-texel 内缩、cell 内 clamp）；源绕序已归一化（67 个三角翻转） |
| `meshes/<name>.mtl` | 14 / 4,410 B | 占位白材质（`Kd 1 1 1`），避免 OBJ loader 缺 mtllib 警告；运行时用 `prop.frag` + atlas |

14 个 prop：`wooden_crate_01`、`wooden_crate_02`、`wooden_bucket_01`、`wooden_table`（= `WoodenTable_03`）、
`wooden_lantern_01`、`wooden_cutting_board`、`wooden_display_shelves_01`、`fish_knife`、`lifebuoy`、
`life_jacket`、`fishermans_hat`、`metal_toolbox`、`metal_jerrycan_green`、`plastic_jerrycan`。
合计 40,587 v / 131,850 i（43,950 tris）。

- 颜色：raw 保持源 sRGB 字节；`prop.frag` 用精确 sRGB EOTF 解码 atlas 与 signs（对应参考的
  `rgba8unorm-srgb`）。不要只改一边（硬件 sRGB 与 shader 解码二选一）。
- 场景摆放：`props_scene.inc` 只实例化 Joe 摊的 9 个（8 种模型：crate_01×2、crate_02、bucket、
  cutting_board、knife、lifebuoy、lantern、hat；+26,983 tris）。其余 6 个（table、shelves、toolbox、
  jerrycan×2、life_jacket）供 M2 的 Chandlery 用，当前场景不出现。
- 当前只有 albedo：无 normal/ARM atlas、无金属/粗糙度高光、无灯笼夜间 emissive（M1/M2）。
- 校验：`node tools/assets/repack_props.mjs --preview tmp/m0` 可另写预览 PNG（不参与运行时）；
  运行日志基线：`scanned props loaded: 14 meshes, atlas 2048^2`、
  `props: 5 drawables, 92514 vertices, 60835 triangles`；无 `props_catalog.txt missing` / `missing texture` / OBJ `reversed`。

## 5. 运行时生成资产（20 文件，163.3 MiB，`gen_cache/`）

这些**不需要**放进 `assets/`：首次运行（或 `TW_GEN=1`）由 `gen/tw_gen_*.h` 生成并缓存到
`build/verse/bin/gen_cache/`（按 seed 分目录 `gen_cache/s<seed>/...`；boat/reef/fish 为共享目录）。
`TW_SEED=<n>` 换岛会落到新目录重算。`--bake-assets <dir>` 可把全部生成物导出到磁盘（回归/出包）。

| 生成物（相对 `gen_cache/`） | 大小 | 生成器（`gen/`） | 说明 / 验收 |
|---|---:|---|---|
| `s7/terrain/terrain_2048.raw` | 37,748,768 B | `tw_gen_terrain.h` | 高度场 + 7 masks；与参考 bake 0 差异、SHA 一致 |
| `s7/vegetation/veg_2048.raw` | 7,071,144 B | `tw_gen_veg.h` | 65,382 条 scatter；逐字段 0 差异 |
| `s7/vegetation/leaf_atlas_1024.raw` | 4,194,304 B | `tw_gen_leaf.h` | 1024² 叶簇图集 |
| `s7/vegetation/canopy_near.bin` | 334,780 B | `tw_gen_canopy.h` | 近景冠层变体 |
| `s7/vegetation/canopy_imp_a.raw` | 11,796,480 B | `tw_gen_canopy.h` | 八面体 impostor 图集 A |
| `s7/vegetation/canopy_imp_b.raw` | 11,796,480 B | `tw_gen_canopy.h` | 八面体 impostor 图集 B |
| `s7/clouds/cloudmap_2048.raw` | 16,777,216 B | `tw_gen_cloud.h` | 旧 2-D 云覆盖场（仅保留 fallback，live sky 不采样） |
| `s7/clouds/weather_1024.raw` | 1,048,576 B | `tw_gen_cloud.h` | 29 km 天气场（`twCloudWeather`，云 trace + 水面云反射） |
| `s7/clouds/cloudshape64.raw` | 1,048,576 B | `tw_gen_cloud.h` | 生成版 64³ 形状**兜底**；正常资产位用 `assets/clouds/cloudshape64.raw`（参考原件） |
| `s7/ocean/foam_1024.raw` | 4,194,304 B | `tw_gen_tex.h` | 1024² 泡沫/噪声图集 |
| `reef/twreef.bin` | 59,938,924 B | `tw_gen_reef.h` | 礁石 bake：30 chunk、约 88 万顶点、117.8 万三角（三角 +0.57% vs 参考）；仅水下 review 范围 |
| `reef/twreef_hf.bin` | 1,638,432 B | `tw_gen_reef.h` | 礁石高度场（TWHF01，640²×0.25 m） |
| `reef/twfish.bin` | 3,870,004 B | `tw_gen_fish.h` | 18 物种 × 4 LOD；与参考逐字节一致（0/717,093 float 差） |
| `reef/twfish_groups.txt` | 12,939 B | `tw_gen_fish.h` | 62 行 × **30** 字段（29 参考字段 + `model`）；name≠model 11 群 / 1,258 尾 |
| `village/twvillage.bin` | 6,497,196 B | `tw_gen_village.h` | 合并村落几何（75,072 tris） |
| `boat/twboat.bin` | 3,264,512 B | `tw_gen_boat.h` | 船几何（45,025 v，5 可动件） |
| `boat/twboat_hull.txt` | 18,845 B | `tw_gen_boat.h` | 船体线型 → 32 浮力采样 |
| `boat/twboat_samples.txt` | 1,216 B | `tw_gen_boat.h` | 浮力采样点 |
| `boat/twboat_hydro.txt` | 280 B | `tw_gen_boat.h` | 水动力常数 |
| `boat/twboat_spray.txt` | 682 B | `tw_gen_boat.h` | 船首浪花接触段 |

注：`cloudshape64.raw` 是唯一一个“既随包（参考原件）又有生成兜底”的条目，因此 20 个缓存文件里含它；
若只算“必须生成”的则是其余 19 个。生成器/工具的一致性回归（`gen_check`、`veg_check`、`cloud_check`、
`reef_check`、`fish_check`、`canopy_check`、`boat_check`、`village_check`）源码在
`osgverse/applications/tidewater_demo/tools/`（仓库不提供 CMake target，`fish_check` 等由手工 `cl` 编译，
见 `docs/fidelity/m0/fish.md`）。

## 6. 已退役 / 待 M2 的资产

- **title overlay 退役**：`assets/overlays/title_2400x1350.raw`（旧 12.4 MiB 静态标题叠图）**不再提供**。
  `post_process.inc` 仍会尝试加载并打印一条预期中的 `title overlay missing: .../assets/overlays/title_2400x1350.raw`；
  文件缺失时 `titleAmount` 自动为 0（不会黑屏），`TW_TITLE=0` 同样关闭。
  M2 用参考 keyart（`reference/public/ui/keyart.jpg` 630,621 B / `keyart-720.jpg` 161,268 B）实现真正的
  loader / "Click to explore" 开始 UI，替代静态叠图（见 `TIDEWATER_FIDELITY_PLAN.md` N7）。
- **旧 226.7 MiB 资产包**：`terrain/`、`vegetation/`、`reef/`、`boat/`、`village/`、`ocean/`、`overlays/`
  等不再随包；旧的 `props_atlas_a.png` / `signs_2048x1024.png` 也不入 assets（预览图可按需生成到 `tmp/`）。
- **尚未 bootstrap 的 M1/M2 素材**（仍在 `reference/public/`，未转换）：`models/debris/`（海滩漂木/贝壳，
  Poly Haven CC0）、`models/characters/`（Rocketbox MIT）、`textures/`（SMAA 等）、`ui/`（keyart）等。
  它们不影响当前 demo 启动；M1/M2 对应任务再接入。

## 7. Bootstrap 顺序（从零恢复 `assets/`）

前置：`reference/` 是上游 Tidewater 源码快照（MIT；`git clone` 上游或从别处拷贝到仓库根 `reference/`，
`reference/` 不入库）；`ffmpeg`/`ffprobe` 6.1.1（PATH 或 `FFMPEG` 环境变量，默认探测
`C:\Program Files\nodejs\ffmpeg.exe`）；Node.js ≥ 22。在仓库根执行：

```powershell
# 1) 音频：43 ogg + 3 层 WAV + CREDITS/README/manifest（需要 ffmpeg）
node tools/assets/convert_audio.mjs
node tools/assets/convert_audio.mjs --check          # 只校验

# 2) 鲸鱼：4 件资产（需要 reference/public/models/whale）
node tools/assets/make_whale_assets.mjs
node tools/assets/make_whale_assets.mjs --check

# 3) 道具/招牌：atlas + signs + catalog + 14 OBJ/MTL（需要 reference/public/models/props，JPEG 解码用 ffmpeg）
node tools/assets/repack_props.mjs
node tools/assets/repack_props.mjs --preview tmp/m0   # 可选：写 atlas/signs 预览 PNG

# 4) 云形状：reference/public/clouds/baseShape64.bin 的 mip0 -> assets/clouds/cloudshape64.raw
#    上游 `reference/tools_gen_clouds.mjs` 可按参考格式重生成 baseShape64.bin；提取 mip0 的说明见
#    assets/clouds/README.md（或直接复制已生成的 cloudshape64.raw）。缺失时生成器兜底。
#    运行时的 cloudmap/weather 由 gen/tw_gen_cloud.h 自动生成，无需 bootstrap。

# 5) 生成类资产（20 文件）不需要 bootstrap：首次运行自动生成到 gen_cache/；
#    需要导出到磁盘时（在 build\verse\bin 下、带好 PATH，或用 run_tidewater.ps1 传参）：
powershell -NoProfile -ExecutionPolicy Bypass -File run_tidewater.ps1 --bake-assets tmp\gen_export

# 6) keyart / loader：M2 待做（reference/public/ui/keyart*.jpg），当前不生成。
```

`assets/` 恢复后启动应满足：`scanned props loaded: 14`、`whale model: 3469416 B`、
`audio: 3/3 layers started (surf, wind, gulls)`、`Fish: 18 species, 62 groups, 1996 individuals`；
仅 `title overlay missing` 一条预期告警。`--bake-assets`/`gen_cache` 与校验脚本详见
`docs/fidelity/m0/` 与 `tools/README.md`。

## 8. 许可 / 署名

- **代码与参考工程**：Tidewater 以 **MIT License** 发布，Copyright (c) 2026 DRG Software Solutions LLC
  （`reference/LICENSE`）。本移植的 C++/GLSL 代码为 MIT，数据来自上游；对外再分发需保留 MIT 声明。
- **音频**：43 个 ogg 为 Freesound 录音，**CC0 1.0**（无需署名但保留作者/来源清单）：
  `assets/audio/CREDITS.md` 是上游 `public/audio/CREDITS.md` 的原样副本；作者清单见 `reference/CREDITS.md`。
- **道具与招牌**：Poly Haven 模型/贴图，**CC0 1.0**；招牌/黑板/表盘字体为 Permanent Marker（Apache 2.0）、
  Cabin Sketch / Oswald（SIL OFL 1.1）。来源见 `reference/CREDITS.md`、`reference/public/models/props/CREDITS.md`。
- **鲸鱼**：上游原创程序化模型（比例参考公开座头鲸解剖资料，侧影参考 NOAA Fisheries 公有领域插图），
  随上游 MIT 发布。
- **云形状**：`public/clouds/baseShape64.bin`，随上游 MIT（cloud noise/lighting 方案改编自 DRG 的
  *Sky Pro WebGPU*，由版权人按 MIT 发布；见 `reference/public/clouds/LICENSING.md`）。
- **参考静帧 `refshots/`**：参考页面渲染截图，仅作回归基线/审阅用途，不是本项目自有资产；再分发请保留
  上游 MIT 声明与 `CREDITS.md`。
- **尚未接入但已随上游的素材**：海滩杂物（Poly Haven CC0）、角色（Microsoft Rocketbox，MIT）、
  SMAA 查找表（three.js，MIT）等，接入时按其 CREDITS 保留许可。

> 不要把 `assets/` 当自有资产提交：`assets/` 被 `.gitignore` 忽略，只有脚本、清单与小型参考静帧入库。
