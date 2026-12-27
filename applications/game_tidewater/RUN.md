# Tidewater 程序化生成移植 — 进度与操作手册

> **2026-12-14 M0（当前）**：以下 M0 段是当前状态；再往下从「历史记录」开始是 2026-12-13 及更早轮次的记录，
> **与 M0 冲突处以 M0 为准**。完整审计/M0 报告见 [`docs/fidelity/`](docs/fidelity/README.md)，
> 计划与 M1/M2 任务见 [`TIDEWATER_FIDELITY_PLAN.md`](TIDEWATER_FIDELITY_PLAN.md)。

## 2026-12-14 M0（当前）

### 范围决策

- 用户已批准 **M0–M2**；**M3 游戏层不做**（钓鱼循环、交易/商店、存档、完整 HUD/背包、小地图、角色等不移植）。
- M2 仍包含：App 外壳（loader/start/FPS/控制说明）、玩家交互（碰撞、上船/掌舵）、完整音频、夜景/局部灯、TAAU 等后处理。
- 验收基线：参考代码默认 **`SkyProClouds`** 云（`?oldClouds` 只作旧云对照，不验收）；资产从 `reference/public` 转换、不入库；
  固定机位/固定 `T0`/固定 `dt` 的统计对拍，不要求 WebGPU→GL 的 bit-exact。

### 6 个工作包（M0 提交 `80ef8e9f`）

| 工作包 | 结果 | 报告 |
|---|---|---|
| baseline（B1/B7/B8 机位） | `--shot` 固定 `dt=1/60`、`T0=0.26`、warmup/capture=120；`TW_DBGVIEW` 28/28 机位（lookSun 3 个）；云反射纹理单元 21/22→scene copy 27/28；`TW_WAVEAMP`（port-only）；默认海况 Breezy（wind 7.0/chop 0.90）；`T` 键暂停；云增益 1/1；post 的 `sunDir` 改 live uniform | [`docs/fidelity/m0/baseline.md`](docs/fidelity/m0/baseline.md) |
| fish（B2/B3/B4） | 真 ColorManagement 重烘焙；颜色线性 sRGB；群表 30 列（新增 `model`）→ **62 群 / 1996 尾**；C++ bake 与参考逐字节一致（0/717,093 float 差）；`fish_check` PASS；oracle 在 `tools/oracle/tools_gen_fish.mjs` | [`docs/fidelity/m0/fish.md`](docs/fidelity/m0/fish.md) |
| whale（B6） | 4 件资产（7.31 MiB）；`wrand` xor-shift 修复（5 次喷气 / 26 keys）；模型/喷气/尾鳍可见；`TW_WHALECAM="dist,azDeg,height"` 必须三值；breach 不腾空留 M2 | [`docs/fidelity/m0/whale.md`](docs/fidelity/m0/whale.md) |
| props（W2） | 14 OBJ+MTL、2048² atlas、signs、catalog 重生（31 文件 29.11 MiB）；`twScan::DIR` 改 `TW_ASSET_DIR`；`prop.frag` 精确 sRGB→linear；扫描实例左右镜像/刀帽摆放修正；`scanned props loaded: 14` | [`docs/fidelity/m0/props.md`](docs/fidelity/m0/props.md) |
| audio（N6 的 M0 部分） | 43 ogg + 3 wav = 49 文件 25.11 MiB；本机 MCI 不支持 `setaudio`/`repeat` → Win32 **`waveOut` 3 路混音线程**（无新库）；`tw_audio::setMuted/setMasterVolume/toggleMute` 接口；`TW_NOAUDIO`；`3/3 layers started`；`M` 键留 M2 | [`docs/fidelity/m0/audio.md`](docs/fidelity/m0/audio.md) |
| harness（B8） | `tools/ref_capture/` + `refshots/` 26 JPEG（19.83 MiB）；参考 23 机位 + oldClouds 3 机位；安静基线 **beach RMSE 27.63 / SSIM 0.5997**、**pier 35.11 / SSIM 0.4471**；参考噪声地板 ~0.7 RMSE | [`docs/fidelity/m0/harness.md`](docs/fidelity/m0/harness.md) |

> 另：B9 文档/清单同步（本次）：`docs/fidelity/` 入库、`README.md`/`assets/MANIFEST.md`/`RUN.md`/`tools/README.md` 更新、
`CMakeLists.txt` 注释 MCI→waveOut。

### 验收数字（同一个 exe：`build/verse/bin/osgVerse_Game_TideWater.exe`，2026-12-14 19:01:00，2,748,416 B，SHA256 `7caa43bd…`）

- **确定性**：beach 960×540 的 `*.bmp_0.bmp` 两次/三次运行 SHA256 相同 **`6FA357B8…F15630`**（跨 18:57 与 19:01 两版 exe）；
  `TW_SEQ=3` 两次运行逐帧 hash 相同且帧间不同。命令：`tools/shot.ps1 -Out tmp/m0/det-beach-c -Res 960x540 -View beach`，再 `Get-FileHash … -Algorithm SHA256`。
- **资产**：`scanned props loaded: 14 meshes, atlas 2048^2`；`whale model: 3469416 B, LOD tris 79870 / 11602 / 1734`；
  `audio: 3/3 layers started (surf, wind, gulls)`；`Fish: 18 species, 62 groups, 1996 individuals`；`fish_check` PASS。
  全资产位只剩预期中的 `title overlay missing`（M2 用 keyart 替代）。
- **对拍**：`tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach` + `node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/port-beach.bmp_0.bmp` → beach 27.63 / 0.5997；pier 35.11 / 0.4471；sunFlare 51.82 / 0.7401（仅确认 lookSun 指向，不作阈值）。
  参考基线用 `node tools/ref_capture/capture_ref.mjs --tag ref --timeout 900` 重抓；安静环境重复抓取逐像素一致，GPU 繁忙时会得到 ~0.66 RMSE 的均匀小变体（约 0.7 的噪声地板）。
- **鱼**：`node tools/oracle/tools_gen_fish.mjs` → `build/ref/twfish.bin`（3,870,004 B）；`applications/game_tidewater/tools/fish_check.exe build/ref/twfish.bin build/ref/twfish_groups.txt tmp/m0/fish_cpp_bake` → `BYTE IDENTICAL`、`PASS`。
- **音频**：`node tools/assets/convert_audio.mjs --check` → PASS；`TW_NOAUDIO=1` 负向验证 `0/3 layers started`、exit 0。
- **鲸鱼**：`node tools/assets/make_whale_assets.mjs --check` → CHECK OK；`TW_WHALECAM=20,200,3.0;TW_WHALE_SKIP=22.8` 抓喷气、`TW_WHALE_SKIP=143.6` 抓尾鳍。
- **道具**：`node tools/assets/repack_props.mjs`（结果确定）；日志无 `props_catalog.txt missing` / `missing texture` / OBJ `reversed`。

### 资产现状

- **非生成资产约 62.5 MiB**（`assets/` 仍 `.gitignore`，不入库）：whale 4 文件 7.31 MiB、audio 49 文件 25.11 MiB、
  props 31 文件 29.11 MiB（2048² atlas 16 MiB、signs 8 MiB、14 OBJ+MTL、catalog）、clouds `cloudshape64.raw` 1 MiB。
- **生成类 20 文件 163.3 MiB**（`build/verse/bin/gen_cache/`，首次运行自动生成，`--bake-assets <dir>` 可导出）：
  地形/植被/叶簇/冠层/云/泡沫/礁石/鱼群(含 30 字段群表)/村落/船。`assets/terrain/`、`vegetation/`、`reef/`、`boat/`、`village/`、`ocean/` 已不再需要。
- **旧的 226.7 MiB / 77 文件资产包已作废**；`title overlay`（旧 12.4 MiB 静态叠图）**退役**，代码仍打印 `title overlay missing` 但默认 `titleAmount=0`，M2 用 `reference/public/ui/keyart*.jpg` 做 loader/start UI。
- Bootstrap 脚本：`tools/assets/convert_audio.mjs`、`make_whale_assets.mjs`、`repack_props.mjs`（cloud shape 取上游 `baseShape64.bin` 的 mip0 或 `tools_gen_clouds`；keyart 待 M2）。详见 [`assets/MANIFEST.md`](applications/game_tidewater/assets/MANIFEST.md) 与 [`tools/README.md`](tools/README.md)。

### 对旧结论的更正（以 M0 为准）

1. **§24 礁石 surface-id 偏差是工具端误诊**：参考侧答案工具 `tools_gen_reef.mjs` 用 type 名去查 surface 名（`boulder/lobes/starlet/...` 全落到 `rock`），
   移植版 `gen/tw_gen_reef.h` 的 typeTable **与 `Reef.js` 的 TYPES 一致**。**不要按 §24 去改移植版 typeTable**；应修工具并重跑 `reef_check`（见 `docs/fidelity/audit/life.md` R5）。
2. **`g_5 / g_12 / g_26` 不是正常画面**：它们是 `TW_WATER_DEBUG` 的调试通道（5=泡沫场、12=反射项、26=coverage/foam/whitecap；`TW_WATER_DEBUG=n` 见 `ocean.frag` 末尾）。旧轮次把通道图当正常画面判断“海面失效”，结论作废。
3. **颜色空间 / 物理色**：参考 `src/engine/index.js` 保持上游真 ColorManagement，不再用禁用 ColorManagement 的 shim；鱼按线性 sRGB 重烘焙（首顶点 0.565/0.591/0.503）；
   道具 raw 保留 sRGB 字节、`prop.frag` 精确解码；植被/村落等仍存在 sRGB 当线性/压暗问题，归 M1。
4. **云目标**：参考默认 = `SkyProClouds`（`ref-*` 验收）；`?oldClouds`（`refold-*`）仅旧云对照。移植端 live 路径 = `SkyProClouds` 缩减版（64 步 3D march）+ 自制卷云；
   旧 2D `Clouds.js` 平面路径在移植端是**死代码**（`twSkyCloudField` 未调用、`cloudmap_2048.raw` 仅保留未采样的 2-D fallback）。
5. **音频 MCI → waveOut**：本机 MCI `waveaudio` 不支持 `setaudio ... volume`（MCI 261）与 `play ... repeat`（MCI 259）；`audio.inc` 已改 Win32 `waveOut` 3 路混音线程（同属 winmm，无新库），`CMakeLists.txt` 注释同步。
6. **其他过时说法**：`assets/` 不再是 “226.7 MB 必须存在”；面板是 8 tab/130 控件（不是 125），参考为 6 tab/47；`TW_SHOREAMP`（Wave height）只驱动 shore/breakers，
   port-only 的 FFT 幅度是 `TW_WAVEAMP`；`TW_DBGVIEW` 已映射 28 机位（`boatFish`/`boatHelm` 仍是缺口）；默认时钟**暂停**（`T` 或面板 Advance time 才走时间，Time speed 0.05 h/s；`+`/`-`/`0` 与 `TW_TS` 是动画/模拟时间倍率“Animation speed”，不改变时间流逝速度），不再是“默认自动走”。

### 下一步

- **M1**：bloom/曝光/AO、云 trace 重建、海面泡沫/折射/尾迹、沙面材质、植被、村落/道具 PBR、间接光/阴影/云影；任务表见 `TIDEWATER_FIDELITY_PLAN.md` §4.2。
- **M2**：夜景/月亮/局部灯/手电、礁石覆盖、鱼行为/材质、鸟、浮尘、完整音频、App 外壳/控制说明/HUD、碰撞/上船/掌舵、尾迹并入水面；见 §4.3。
- **M3**：不做（§4.4 仅存档，若以后要做需另立里程碑）。
- 工具/对拍/资产 bootstrap 见 `tools/README.md`、`tools/ref_capture/README.md`、`docs/fidelity/`；后续改动的回归请用同一机位/同一 exe 记录 A/B。

---

## 历史记录（2026-12-13 及更早）

> 以下为历史轮次记录；与上方 M0 冲突处以 M0 为准（例如：资产体积/内容、面板控件数、云路径、音频 MCI、礁石 surface-id、`g_*` 通道图、时钟默认行为）。

工作目录：仓库根（本机为 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；以下命令均在仓库根或按文中说明的目录执行）

## 历史状态（2026-12-13；已被上方 M0 取代）

**能跑、能看、地形已经是运行时算出来的。** 1600×900 实测 52.4 fps，画面里的岛、沙滩、海水、栈道、码头都是程序化产物；226.7 MB 资产里最大的一块（地形 36 MB）已经不再需要。

![hero](build/hero.png)

## 1. 已修复的两个黑屏缺陷（原移植代码里的真 bug）

这两个都不是环境问题，是代码问题，任何严格按 GL 规范的驱动上都会黑屏：

| # | 位置 | 症状 | 根因 |
|---|---|---|---|
| 1 | `tidewater_main.cpp` 的 `g_waterU.viewProj/view/viewInv/proj`、`spray.inc` 的 `g_uProj` | 全黑，无 draw 报错 | 用的是 `osg::Matrixd`，OSG 走 `glUniformMatrix4dv`；shader 里是 float `mat4`，驱动报 `GL_INVALID_OPERATION: Uniform must be a matrix type`，矩阵变成全零 → 所有顶点塌到裁剪空间原点。作者的注释里已经为后处理修过同样的问题（`post_process.inc:154`），水面和浪花漏了 |
| 2 | `post_process.inc` 的 `titleAmount` | 场景其实画出来了，但最终合成全黑 | 标题叠图 `overlays/title_2400x1350.raw` 缺失时 `titleAmount` 仍默认 1.0，最终 pass 用未绑定纹理（采样为黑）混合整帧 → 全黑。改成"叠图不存在时默认 0" |

定位手段：给 demo 加了 `TW_GLDBG=1`（KHR_debug），驱动会直接点名出错的 GL 调用；否则日志里只有一句 `invalid operation at after RenderBin::draw`，看不出是哪个状态。

## 2. 地形：已经从"读文件"变成"算出来"

- 移植源：参考项目 `src/world/TerrainData.js` + `terrain/TerrainNoise.js` + `terrain/IslandShape.js` + `util/Noise.js`
- 产出：`applications/game_tidewater/gen/tw_gen_math.h`（484 行）、`gen/tw_gen_terrain.h`（839 行），header-only、无外部依赖、C++17
- 入口：`twTerrain::generate(seed)`，填的还是原来的 `g_height` / `g_mask[7]`，**渲染/物理/水查询代码一行没改**
- 自动回退：资产文件不存在时自动生成；也可 `TW_GEN=1` 强制生成，`TW_SEED=n` 换岛
- 数值验收（`tools/gen_check.cpp`）：

| 指标 | 结果 |
|---|---|
| 高度 max/mean 绝对差（4 194 304 texel） | **0 cm / 0.00000 cm** |
| 7 张 mask max 差 / 不一致比例 | **0 / 0.000000%** |
| 生成耗时（单线程） | **0.88–0.94 s**（冷启动 1.23 s） |
| C++ 生成的 .raw 与参考 bake 的 SHA256 | **完全一致** |

## 3. 新增的开关与工具

| 开关 / 工具 | 作用 |
|---|---|
| `TW_GEN=1` | 强制用生成器（不读资产文件） |
| `TW_SEED=n` | 换一座岛（默认 7） |
| `--bake-assets <dir>` | 把生成结果按原格式写回磁盘并退出（回归/出包用） |
| `TW_GLDBG=1` | KHR_debug：驱动点名出错的 GL 调用 |
| `TW_SNAPMAIN=1` | `--shot` 改抓主相机的 HDR 缓冲（区分"没画"和"合成错"） |
| `TW_MSAA=0` | 关多重采样（诊断用） |
| `tools/gen_check.exe` | 生成 vs 参考 bake 的逐像素比对（超差返回非 0） |
| `tools/run_tidewater.ps1` | 一键启动 |

## 4. 复现

```powershell
# 构建（OSG 3.6.5 + osgVerse，已在本机验证）
cmake -S osgverse -B build/verse -G "Visual Studio 18 2026" -A x64 `
      -DCMAKE_INSTALL_PREFIX=$PWD/build/verse/sdk -DOSG_ROOT=$PWD/build/sdk `
      -DVERSE_BUILD_WITH_QT=OFF -DVERSE_BUILD_WITH_CUDA=OFF
cmake --build build/verse --config Release --target osgVerse_Game_TideWater

# 跑（不需要地形资产，会自动生成）
.\tools/run_tidewater.ps1 -Res 1600x900 --shot D:\tmp\frame.bmp

# 生成结果与标准答案比对
.\osgverse\applications\tidewater_demo\tools\gen_check.exe
```

## 5. 下一步（按收益排序）

1. **植被 scatter**（`Scatter.js`）→ 去掉 `vegetation/veg_2048.raw` 10.7 MB，岛上有树。
2. **程序化贴图**：泡沫图集 4 MB、云覆盖图 16 MB、64³ 噪声 → 海面和云是"有纹理"的而不是黑块。
3. **运行时冠层/叶簇烘焙**（复用 `impostor.inc` 已有的烘焙管线）→ 去掉 26.6 MB 图集。
4. **鱼群 / 礁石 / 村落**（`FishGeometry.js`、`Reef.js`+`ReefGeometry.js`、`Buildings.js`）→ 再去掉 ~60 MB，工作量最大，礁石按 chunk 惰性生成。

全部做完后：资产从 226.7 MB → 约 52 MB（鲸鱼模型 + 道具 OBJ + 录音，这些没有生成器）。
## 6. 第一轮产出：四类资产已经不需要了

| 资产组 | 原体积 | 现在 | 生成耗时 |
|---|---|---|---|
| 地形 terrain_2048.raw | 36.0 MB | 运行时生成（gen/tw_gen_terrain.h，1323 行） | 0.9 s |
| 植被 veg_2048.raw | 10.7 MB | 运行时生成（gen/tw_gen_veg.h，65 382 株 + 1024^2 花草 mask） | 1.3 s |
| 云 cloudmap/weather/shape | 18.9 MB | 运行时生成（gen/tw_gen_cloud.h） | 2.4 s |
| 海面泡沫 foam_1024.raw | 4.0 MB | 运行时生成（gen/tw_gen_tex.h） | 0.3 s |
| **合计** | **69.6 MB（31%）** | | **约 4.9 s 一次性** |

验证：

- 地形：与参考 bake 逐像素 0 差异（4 194 304 texel），SHA256 完全一致
- 植被：65 382 条记录逐字段 0 差异，grass mask 0 不一致，SHA256 一致
- 云：C++ 与 Node 两套独立实现逐字节 0 差异（注：cloudshape64 在参考里本身是预烘焙资产，我们的实现是按 loader 契约重建的三通道梯度噪声，通道语义有偏差）
- 泡沫：WGSL compute kernel 逐条复算；参考是 GPU 生成，不存在可比的文件

端到端：把 TW_ASSET_DIR 指向一个空目录，demo 仍能生成上述四类资产并跑到 52.2 fps（build/empty.log）。

## 7. 这一轮踩到的坑（后续同类移植参考）

1. windows.h -> rpcndr.h 定义 #define small char，会打断任何用 small 当变量名的代码（云生成器中招）。已在 tidewater_main.cpp 里 #undef small / #undef hyper。
2. 参考的 Scatter.js 用 terrain.paths，但条目是 {w, pts}，而 VegSite 读 p.points/p.width —— 不映射会崩。已在 tools_gen_veg.mjs 注释里记为“本移植定义”。
3. TerrainData 的 heights/rock 是 Float32，而 TerrainResult 只存 int16/uint8；植被散布需要 Float32 精度，所以植被生成内部按同一种子重跑一次地形（+0.9 s）。
4. cloudWeather 的 loader 实际读 512^2（不是 MANIFEST 写的 1024^2），集成时按 512 生成。
5. 生成的 weather 图分布（mean 0.259 / max 0.573）低于 shader 里 CLOUD_BASE_STRENGTH=0.69 的基底门槛，默认云量下天空偏晴；TW_CC=1.0 是均匀阴天而非离散积云。云量映射需要重新标定（下一轮）。
## 8. 第二轮：叶簇图集 + 云量标定

| 项 | 原体积 | 现在 | 说明 |
|---|---|---|---|
| 叶簇图集 leaf_atlas_1024.raw | 4.0 MB | **运行时生成**（gen/tw_gen_leaf.h） | 移植 LeafTextures.js 的 rosette SDF（2x2 超采样、4 个 512^2 tile：树宽叶/树窄叶/灌木圆叶/灌木窄叶） |
| 云量图 remap | — | 集成时标定 | 参考里 weather 图是给新版 Nubis 云 kernel 用的（带 0.26 偏置），本端口的旧云路径直接拿它跟 CLOUD_BASE_STRENGTH=0.69 比，所以生成图要重映射到 mean~0.5 才能出云 |

累计已去掉：地形 36.0 + 植被 10.7 + 云 18.9 + 泡沫 4.0 + 叶簇 4.0 = **73.6 MB（32.5%）**。

视觉变化：树从黑色卡片变成绿色树冠（叶簇 alpha 生效），天空出现积云带。

## 9. 进行中

- 礁石（50.3 MB，Reef.js + ReefGeometry.js）已交给 reef-porter 子代理，目标 `gen/tw_gen_reef.h` + `--bake-assets` 产出 TWREEF01。
- 剩余待办：冠层 impostor 图集 22.6 MB、道具 33.7 MB（模型不可生成，仅图集可缩）、村落 6.2 MB（Buildings.js）、鱼群 3.7 MB（FishGeometry.js）、船 3.1 MB（HullBuilder.js）。
## 10. 第三轮：礁石（最大一块）

| 项 | 原体积 | 现在 | 说明 |
|---|---|---|---|
| 礁石 twreef.bin | 50.3 MB | **运行时生成**（gen/tw_gen_reef.h，约 3480 行） | 移植 Reef.js 的完整放置逻辑（framework + 5 层 dart-throwing + bay + meadows）与 ReefGeometry.js 的 **40/40 个珊瑚生成器** |

实测：30 chunk、880 749 顶点、1 178 250 三角形、57.2 MB、**生成 1.6 s**、峰值内存 268 MB。

对拍（reef_check）：chunk 数完全一致，实例数 +0.99%、三角形 +0.57%（在 ±10% 验收线内），未达逐字段 1e-4。
根因已查清且不是逻辑错误：前 2348 个实例逐位一致，之后高度场 Float32Array 的 1 ULP 差异翻转了个别 occupied/place 判定，RNG 流错位后统计上表现为各类 ±1% 漂移。要字节级一致只能复刻 V8 的超越函数，不现实。

视觉验证：TW_SHOT=under 水下相机 1280x720，52 fps，珊瑚巨石/沙底/焦散/水面 Snell 窗都在（build/under.png）。

注意（保真度）：参考的礁石资产本身就是“某个相机下的剔除结果”，所以运行时可生成的范围同样以 underwater review 相机为中心（视锥 45 m + 24 m 转身球）；水面以上相机看不到礁石，这与原移植的水下门控一致。

## 11. 资产账本（最新）

| 类别 | 体积 | 状态 |
|---|---|---|
| 地形 | 36.0 | 生成 ✔ |
| 植被 | 10.7 | 生成 ✔ |
| 云 | 18.9 | 生成 ✔ |
| 泡沫 | 4.0 | 生成 ✔ |
| 叶簇 | 4.0 | 生成 ✔ |
| 礁石 | 50.3 | 生成 ✔ |
| **已去除小计** | **123.9 MB（54.7%）** | |
| 冠层 impostor | 22.6 | 待做（渲染烘焙） |
| 道具 | 33.7 | 部分可缩（图集→源 PNG） |
| 标题叠图 | 12.4 | 可程序化重绘 |
| 鲸鱼 | 7.3 | 模型，不可生成 |
| 音频 | 6.5 | 录音，不可生成 |
| 村落 | 6.2 | 待做（Buildings.js） |
| 鱼群 | 3.7 | 待做（FishGeometry.js） |
| 船 | 3.1 | 待做（HullBuilder.js） |
## 12. 第四轮：鱼群 + 惰性生成

| 项 | 原体积 | 现在 | 说明 |
|---|---|---|---|
| 鱼群 twfish.bin | 3.7 MB | **运行时生成**（gen/tw_gen_fish.h，2102 行） | 18 物种 × 4 LOD、62 群 / 1 996 个体；与参考 **逐字节一致**（0/717 093 float 差异，索引 0 差异） |
| 鱼群地板 twreef_hf.bin | 0.3 MB | 随礁石生成 | TWHF01，640×640×0.25 m，41.5% 格子有礁体框架 |

顺带把大件改成**首次下潜才生成**：礁石 1.6 s / 269 MB、鱼 1.5 s，只在水下相机第一帧付一次；纯水面会话完全不付。

累计已去掉：地形 36.0 + 植被 10.7 + 云 18.9 + 泡沫 4.0 + 叶簇 4.0 + 礁石 50.3 + 鱼 3.7 = **127.6 MB（56.3%）**。

## 13. 剩余

| 项 | 体积 | 计划 |
|---|---|---|
| 冠层 impostor | 22.6 | canopy-porter 进行中 |
| 道具 | 33.7 | 图集退回源 PNG（约 5 MB）；模型不可生成 |
| 标题叠图 | 12.4 | 程序化重绘或默认关闭 |
| 鲸鱼 | 7.3 | 模型，不可生成 |
| 音频 | 6.5 | 录音，不可生成 |
| 村落 | 6.2 | Buildings.js 可移植 |
| 船 | 3.1 | HullBuilder.js 可移植 |
## 14. 第五轮：树冠 / 灌木（22.6 MB）

| 项 | 原体积 | 现在 | 说明 |
|---|---|---|---|
| canopy_near.bin + canopy_imp_a/b.raw | 22.6 MB | **运行时生成**（gen/tw_gen_canopy.h，1021 行） | 5 个变体（3 tree + 2 shrub）、4586 顶点；八面体图集 5 变体 x 6 帧 x 128 px = 3840x768 RGBA8，与 CPU 参考实现**逐字节一致** |

实测：生成 1.5 s、峰值 58.7 MB；场景里 18 331 株植物的冠层，796 个 32 m 近景 tile；1280x720 52.6 fps。

累计已去掉：36.0 + 10.7 + 18.9 + 4.0 + 4.0 + 50.3 + 3.7 + 22.6 = **150.2 MB（66.3%）**。剩余 76.5 MB。

## 15. 进行中

- village-porter：村落（6.2 MB，Buildings.js 的 13 栋镇屋 + 海滩小屋 + 棚屋 + 船库）
- boat-porter：龙虾船（3.1 MB，HullBuilder + Wheelhouse）

## 16. 收尾计划

- 标题叠图 12.4 MB：缺失时 titleAmount 已默认 0（画面不受影响），可从资产包里去掉
- 道具 33.7 MB：模型/贴图不可生成，只能把 2048^2 的 .raw 图集退回源 PNG（约 5 MB）；需要原资产才能验证
- 鲸鱼 7.3 MB + 音频 6.5 MB：真实模型与录音，保留
## 17. 完成：全部生成器落地（目标达成）

### 运行时生成清单（`--bake-assets` 实测，20 个文件 / 163.3 MB）

| 模块 | 头文件 | 生成物 | 验收 |
|---|---|---|---|
| 地形 | gen/tw_gen_terrain.h | terrain_2048.raw 36.0 MB | 4 194 304 texel **0 差异**，SHA256 一致 |
| 植被散布 | gen/tw_gen_veg.h | veg_2048.raw 7.07 MB | 65 382 条记录**逐字段 0 差异** |
| 叶簇图集 | gen/tw_gen_leaf.h | leaf_atlas_1024.raw 4.19 MB | 与 LeafTextures.js 公式逐条等价 |
| 云 | gen/tw_gen_cloud.h | cloudmap/weather/shape 18.9 MB | C++/Node 双实现**逐字节 0 差异** |
| 泡沫 | gen/tw_gen_tex.h | foam_1024.raw 4.19 MB | WGSL kernel 逐条复算 |
| 礁石 | gen/tw_gen_reef.h | twreef.bin 57.2 MB | 30 chunk 一致、三角形 +0.57% |
| 礁石地板 | 同上 | twreef_hf.bin 1.56 MB | TWHF01，41.5% 格子有框架 |
| 鱼群 | gen/tw_gen_fish.h | twfish.bin 3.87 MB + groups | **逐字节 0 差异**（717 093 float） |
| 冠层 | gen/tw_gen_canopy.h | 3 文件 23.9 MB | 与 CPU 参考**逐字节 0 差异** |
| 船 | gen/tw_gen_boat.h | 5 文件 3.27 MB | 顶点 6.28e-16、4 个 txt MD5 相同 |
| 村落 | gen/tw_gen_village.h | twvillage.bin 6.50 MB | 7 chunk、索引 0 差异、顶点 2.9e-05 |

### 确定性

两次独立 `--bake-assets` 到不同目录，14 个文件（当时尚未加入云/鱼）**全部 SHA256 相同，0 处不一致**；换 `TW_SEED` 得到不同岛屿（seed 42 主峰 303.12 m vs seed 7 的 305.77 m）。

### 资产账本（终态）

| | 体积 |
|---|---|
| 原始资产包 | 226.7 MB |
| **运行时生成（不再需要）** | **163.3 MB（72%）** |
| 仍需随包 | 约 63 MB |
| 其中死重（旧版 veg bake 10.8 + 标题叠图 12.4 + 源 PNG 副本 5.0 等） | 约 16 MB |
| **实际必需** | **约 47 MB**（参考项目自己的 public/ 是 51.8 MB） |

仍然必需且不可生成的：道具模型与图集（约 30 MB）、鲸鱼模型 7.3 MB、音频约 5 MB。
若把 2048^2 道具图集从 .raw 换回源 PNG（约 5 MB），可再降到约 28 MB——需要原资产才能验证。

### 端到端

空资产目录 + `TW_ASSET_DIR` 指向它，一次启动内生成 11 类资产并出图：1600x900 / 48.6 fps（build/final.png）。
命令：".\tools/run_tidewater.ps1 -Res 1600x900 --shot out.bmp"（脚本内已设好 PATH / OSG_LIBRARY_PATH / shaders）。
## 18. 第六轮：启动性能（6.06 s → 2.33 s）

加了三件事：

1. **里程碑计时**：`[Tidewater] t+X s  <phase>` 打印四个阶段耗时，改动任何生成器都能在日志里看到代价。
2. **并行预生成**：云（2.4 s）、冠层（1.5 s）、叶簇（0.5 s）、泡沫（0.3 s）互不依赖，改成 `std::thread` 后台跑，主线程同时算地形+植被；`/openmp` 也补上了（之前 `#pragma omp` 全是空转）。
3. **按种子分目录的资产缓存**：`gen_cache/s<seed>/...`。首次运行全量生成，之后直接读缓存；换 `TW_SEED` 自动落到新目录重新生成，`TW_GEN=1` 强制重算。

| 场景 | 启动 | 说明 |
|---|---|---|
| 冷启动（首次，空缓存） | **6.18 s** | 生成 11 类资产 |
| 热启动（缓存命中） | **2.33 s** | 只剩 mesh 构建 + impostor 烘焙 |
| 改动前（每次都重算） | 6.06 s | |

热启动剩余 2.33 s 的构成：场景 mesh 构建 0.72 s、`realise + 冠层 + palm impostor 烘焙` 1.65 s。后者是下一个可优化点。
帧率与画面没有变化（52.8 fps，冷/热两次截图 mean RGB 差 < 0.1）。
## 19. 第七轮：云层保真修复（对着参考源码逐条核）

这一轮把云从「能看」修成「和参考同一套参数」。三处都是移植时的偏差：

| # | 问题 | 参考源码 | 修正 |
|---|---|---|---|
| 1 | 云底 floor 用了 0.69 | `SkyProClouds.js:117` 用的是 `shape.baseWeatherStrength = 0.54`；0.69 是 `baseStrength`（只用于顶盖膨胀） | 新增 `CLOUD_BASE_WEATHER = 0.54`，`required` 改用它 |
| 2 | 云量默认 0.30 | PRESET `shape.coverage = 0.49`；shader 的滑杆映射是 `-0.9*(cover-0.49)`，0.30 会把 floor 推到 0.71（高于 weather 上限 0.571） | 默认改回 0.49 |
| 3 | weather 被我上一轮线性重映射 | 参考 kernel 的输出本来就是 [0, 0.571]（0.26 的 coverage 偏置已烘进图里） | 删掉重映射；另把 `weatherScale` 从 13000 改回参考的 29000 |

同时把**形状体积换成参考自己的资产**：`public/clouds/baseShape64.bin` 是 gzip 包装的 `NZZ1` 帧（16 字节头 + RGBA8 mip 链），mip0 就是我们缺的 64³ Perlin-Worley。解出来后与我们的生成版对比：**mean |Δ| = 38/255**（这也解释了之前云的形状不对）。现在它作为 `assets/clouds/cloudshape64.raw`（1 MB，MIT）随包，生成器保留为缺失时的兜底。

验证手段：用 JS 独立把 `SkyProClouds.js` 的 `scHash33/scPerlin/scFbm` 逐行实现了一遍，输出与我们的 C++ 生成器**统计完全一致**（min 0.000 / max 0.571 / mean 0.259，>0.44 占 4.2%），说明生成器没问题，错的是 shader 常量。

结果：天空从「无云」变成参考 preset 描述的 scattered fair-weather cumulus（散积云），1280x720 53.5 fps。

## 20. 尚未解决的保真缺陷

**天空 LUT 出现放射状条纹**（低太阳时最明显，沿方位角方向从太阳附近散开）：
- 已排除：后处理（AO/Bloom/Shaft/Sharpen/Flare/Bounce 全关仍在）、体积云（TW_CC=0 仍在）、卷云（TW_CIRRUS=0 仍在）、阴影（TW_SHADOWS=0 仍在）
- 已确认与太阳位置相关（`TW_TOD=10` 高太阳时完全消失）
- 指向 `twSkyDome()` 的 192x108 sky-view LUT：`u = sqrt(0.5-0.5cos)` 的方位角 warp 在低太阳下把可见天空压进很少几列，线性插值产生马赫带
- 下一步：提高 LUT 方位分辨率 / 在天空着色里加 dither / 复刻参考的 LUT 尺寸与 warp
## 21. 天空放射条纹：根因是卷云的走样（已修）

排查过程（每一步都留了证据）：

| 试验 | 结果 | 结论 |
|---|---|---|
| 关 AO/Bloom/Shaft/Sharpen/Flare/Bounce | 条纹仍在 | 不是后处理 |
| `TW_CC=0`（关积云） | 条纹仍在 | 不是体积云 |
| `TW_SHADOWS=0` | 条纹仍在 | 不是阴影 |
| LUT 采样加半像素 dither | 条纹不变 | 不是 LUT 抖动 |
| dump sky-view LUT（新增 TW_DUMPLUT） | LUT 本身平滑无带状 | 不是 LUT 数据 |
| 天空颜色改平色 | 条纹仍在 | 是叠加层，不是天空底色 |
| TW_CIRRUS=0 | 条纹消失 | 是卷云层 |
| TW_TOD=10（高太阳） | 消失 | 与太阳相位相关 |

根因：参考的卷云用像素足迹各向异性滤波把远处纤维滤成薄纱（Clouds.js:588），移植版直接按固定尺度采样 4 八度 fbm，其中约 190 m 的细节在 9-30 km 距离上严重走样，变成横跨天空的硬直条纹。

修复（按 Clouds.js:585-640 重写）：纤维场按 foot 向自身均值淡出；光学厚度改成参考的 tau 公式与 alpha = 1-exp(-tau/mu)，mu 下限 0.25；覆盖率改成参考的三段 smoothstep，去掉强制 max(cov,0.30)。

结果：条纹完全消失，1280x720 / 53.4 fps。新增调试开关 TW_DUMPLUT=<path.bmp>。
## 22. 水下视角核查

参考的 `DebugViews.js` 水下机位是 `p=(-70,-2.5,50), yaw=0.8pi, pitch=0.25`，移植版完全一致，所以
`TW_SHOT=under` 里贴着珊瑚是参考本来的取景（离海床只有 0.45 m），不是 bug。

新增 `TW_SHOT=reef`：同一机位抬高 2 m、俯角下压，能同时看到珊瑚场、鱼群和水体，用于审阅。

核查结论：
- 礁石顶点色与我们/参考两份烘培逐项吻合（mean 0.452/0.254/0.138 vs 0.409/0.235/0.128，饱和度都 0.72，色相直方图一致），褐色礁石是正确的，不是调色板 bug
- 待查：surface id 通道均值我们是 9.37、参考 5.44。该通道在 `reef.frag` 里选择逐像素纹样类别（脑珊瑚/鹿角/盘状），偏了会让表面纹样套错类别
  > **M0 更正（2026-12-14）**：此项已复核为参考侧工具误诊，详见 §24 的更正说明；移植版 typeTable 正确，不要按旧结论修改。

## 23. 当前程序化覆盖情况

空资产目录下能跑起来的 11 类：地形、植被散布、叶簇图集、冠层（近景+impostor）、村落、船、礁石+礁石地板、鱼群、云（weather/shape/foam）、天空 LUT、道具摆放。

仍然需要外部数据、无法忠实生成的：

| 项 | 大小 | 状态 |
|---|---|---|
| 道具/招牌贴图图集 | ~33.7 MB | 缺原资产，当前用调色板兜底 |
| 鲸鱼（网格+动画） | ~7.3 MB | 无法程序化 |
| 音频 | ~5 MB | 无法程序化 |
| 标题叠图 | ~12.4 MB | 缺原资产（已安全降级为不叠加） |
| 云 64³ 形状体积 | 1 MB | 已换成参考自己的（MIT），比生成版保真 |
## 24. surface id 映射偏差（已更正：工具端误诊，勿按本节修改移植版）

> **M0 更正（2026-12-14）**：`docs/fidelity/audit/life.md` R5 复核结论——**这不是移植 bug**。
> 参考侧答案工具 `tools_gen_reef.mjs` 用 **type 名**去查 **surface 名**字典（`boulder/lobes/starlet/…` 全部落到 `rock`），
> 所以标准答案 `build/ref/reef_ref.bin` 才会出现 54.8% 的 `rock:0` 并缺少 id 1/4/5/10/11/19；移植版
> `gen/tw_gen_reef.h` 的 `typeTable`（surface 列）**与 `Reef.js` 的 `TYPES` 一致**，反而正确。
> 正确修法：修 `tools_gen_reef.mjs` 的 `type→surface` 映射并重跑 `reef_check`；**不要改移植版 typeTable**。
> 下面保留当时（2026-12-13）的原始记录作为历史证据，其中“修法：重新生成这张映射表”的结论已作废。

参考的 `SURFACE` 枚举（`src/world/reef/ReefMaterials.js:45`）：

```
rock:0 star:1 brain:2 brainWide:3 porites:4 acropora:5 finger:6 fire:7 plate:8 pillar:9
gorgonian:10 sponge:11 urchin:12 anemone:13 rubble:14 grass:15 fan:16 plume:17
lettuce:18 algae:19 sargassum:20
```

两份烘焙的 surface id 直方图（按顶点数）：

| id | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 10 | 11 | 12 | 13 | 14 | 16 | 17 | 18 | 19 | 20 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 参考 | 54.8% | - | 3.3 | 0.2 | - | - | 4.5 | 9.4 | 0.2 | - | - | 5.2 | 1.9 | 3.3 | 5.4 | 2.7 | 2.8 | - | 6.4 |
| 我们 | 11.2% | 1.7 | 3.3 | 0.2 | 8.2 | 11.0 | 4.5 | 9.4 | 0.2 | 13.0 | 1.5 | 5.2 | 1.9 | 3.3 | 5.3 | 2.7 | 2.8 | 8.4 | 6.3 |

结论：我们的烘焙会产出参考**从不出现**的 id（1/4/5/10/11/19），而参考有 54.8% 的顶点是 `rock:0`。
也就是说 `typeTable()` 第三列（surface）对若干类型抄错了，导致 `reef.frag` 给这些珊瑚套了错误的逐像素纹样类别（脑珊瑚/鹿角/火珊瑚/海扇…）。

修法：按 `Reef.js:105-200` 每个类型的 `surface: SURFACE.xxx` 重新生成这张映射表，再用同一个直方图验收。
