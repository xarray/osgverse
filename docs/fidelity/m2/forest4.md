# Wave 12 植被/山坡布局级重烘（forest4 / task-46）—— 参考真实 scatter（hasVillage=true）+ C++ 回退对齐

> 用户「下一步吧…其它全都要（NPC 除外）」的植被/山坡布局级部分。**只改** `osgverse/applications/tidewater_demo/gen/tw_gen_veg.h`（C++ 回退生成器：参考 Village 的 footprints / boardwalk / pad flatten）与 `veg_data.inc`（仅注释）；运行时数据 `gen_cache/s7/vegetation/veg_2048.raw` 替换为新 scatter。**未动**其他 veg 文件/着色器（`vegetation.inc`、`broadleaf.inc`、`canopy.inc`、`impostor.inc`、`palm.*`、`fern.*`、`grass.*`、`canopy_*`）、`tidewater_main.cpp`、`tunables.inc`；未动 shore/ocean/terrain/village/props/panel/shell/README/tools/docs/reference。**未 commit / 未 push**。新脚本全部在 `tmp/m2/forest4/`。

> **exe 说明（并发环境）**：本轮的干净 A/B 绑定 **13:06:42 exe（sha `74884102B359…`，= Wave12 基线，before 实测复现 32.81/31.58/27.68/27.88/19.61）**；其后共享 exe 被并发重建（13:14:56 我的 WIP → 13:20:27 `ADDF6D17…` → 13:34:28 `2182BD0D…` → 13:43:38 `56770DA7…` → 13:52:27 `C1DA8E1B…`）。13:14:56 那版全 20 机位集被当时工作树里他人的 WIP（props/village/local_lights/main/wood）污染，**已弃用不复述**；最终指标以 §4.3 的逐机位配对 A/B（每对 old→new 相邻、同一 exe sha，脚本自动校验并在 exe 变化时重拍）为准，最终集成仍以 lead 的集成 exe 复测为准。**我全程未改 `tidewater_main.cpp`**（13:40 shore4 误回退 main 事故不影响我的改动：全部在 `gen/tw_gen_veg.h` + `veg_data.inc` + 缓存 raw）。

## 1. 结论（先看）

1. **导出参考真实 scatter 可行且已做到**：不需要 Chrome/WebGPU 渲染。在 Node 里复刻 `reference/src/App.js` 的真实调用链（`TerrainData(7)` → `Village`（先把 14 个屋基 + 广场 15 次 pad flatten 写进 heightmap/rock）→ `Vegetation`），3 秒出 **65,383 株**；用参考**真实 `Vegetation` 类 + 真实 `Village`** 做 oracle 对照：**65,383 条逐字段 0 差异**、`villagePalms=10`（`oracle_vegetation.mjs`）。旧 bake 用的是 `footprints=[]` + `terrain.paths` 的「无村庄对象」分支（65,382 株），与 demo 的真实分支不同。
2. **新 scatter 已采纳，关键机位全面改善；全 20 机位配对 A/B 无实质回归**：palms **32.81→31.85 / SSIM 0.6476→0.6535**、village **31.58→31.16 / 0.4484→0.4692**（13:06 干净 A/B；当前集成 exe 上 31.46→31.03 / 0.4482→0.4689）、aerial **27.68→26.93 / 0.4196→0.4300**、tLowSun **27.88→27.71 / 0.5508→0.5539**、beach **19.61→19.12 / 0.8066→0.8084**。全 20 机位逐机位配对（§4.3）：**15 个 RMSE 下降、3 个不变、2 个微升**（swashAbove +0.62/−0.0010 SSIM、sunset +0.12/+0.0056 SSIM）；SSIM 14 升/3 平/3 微降（≤0.0026）。目标：palms ≤32.3 ✅（31.86/31.84）、village ≤31.2 ✅（31.03）、aerial ≤27.2 ✅（13:06 26.93；当前 exe 27.42/27.36 含并发海面改动，配对 Δ−0.74 仍改善）、tLowSun ≤27.4 ❌（27.90/27.71，Δ−0.16 改善但未到目标）。
3. **C++ 回退生成器已对齐**：`gen/tw_gen_veg.h` 内置导出的 32 footprints + 70 boardwalk 段 + 15 pad flatten；`TW_GEN=1 --bake-assets` 产出 **65,383 株 + 1024² mask 与 JS 参考 bake 逐字节一致**（仅 header `blocks` 字段 1 vs 0，loader 语义等价；`load()` 只在 `blocks>=2` 时读 land）。干净 checkout（无 gen_cache）自动生成的就是新 scatter。
4. **canopy 代理随株数自动联动**：`Canopy: 18343 plants`、`Canopy shadow proxy: 18343 plants in 784 tiles, 647040 tris`（旧 18331/788/646808，+12 株/+232 tris），近景 tile 数不变（796）；无失效/无需手调。
5. **③ 林下/花/附生/impostor 本轮不新增**（理由见 §6）：布局对齐后各林下科属株数与参考**逐一相同**（banana 188、heliconia 70、strelitzia 16、elephant 24、monstera 1693、fern 44548、young 268），几何/材质已是参考同源移植，impostor 参数也与参考一致（128 px/帧、6×6、3 帧混合）；再加参考外植株会偏离参考布局。剩余差距是参考/移植的细叶与光照质感，非布局问题。

## 2. 导出方法（可复现）

**参考真实调用链**（`reference/src/App.js:137-149`、`reference/src/world/Vegetation.js:36-55`、`Village.js:197-236`）：
- `new TerrainData(7)`；
- `new Village({scene, terrain, colliders})`：`_flattenPads()` 对 14 个非 stilt 屋基 + 市场广场调用 `terrain.flatten(x, z, radius, height, falloff)`（`heights[k] = lerp(..., t)`、`rock[k] *= 1-t`，共 **15 次**）；
- `new Vegetation({scene, terrain, village})` → `villageObstacles(village)`：`footprints = village.getFootprints()`（**32** 个圆：屋基/棚/船屋/摊位/广场/prop），`paths = [village.path, ...village.sidePaths]` 每 5 个 sample 取一点 + 末点（**3 条折线 → 70 段**，宽 1.8/1.1/1.1）；
- `new VegSite(terrain, {seed:1234, footprints, paths})`（`hasVillage=true`）→ `scatterVegetation(site, 99)` → `buildGrassMask(site)`。

**为什么旧 bake 不同**：`reference/tools_gen_veg.mjs` 是「无村庄对象」分支（`footprints: []`、`paths: terrain.paths`）。`Scatter.js` 的 `rand()` 只在通过概率门后按需消费，`allowed()`/`occ.free()` 拒绝时不消费；`hasVillage=true` 改了村内棕榈 10 株的 `between/beach` 权重、footprints 障碍（树/灌木/香蕉/花避开屋基）与 boardwalk 路径，从而改变拒绝模式 → **整条 65k 序列与旧 bake 不同**。另外 pad flatten 改变屋周 `heightAt`/`rock`，也改变 `allowed` 与 `cover` 的判定（实测：只换 footprints/paths 但**不 flatten** 为 65,376 株、strelitzia 21；带 flatten 为 65,383、strelitzia 16）→ C++ 回退必须两者都带。

**脚本**（`tmp/m2/forest4/`，纯 Node + 参考 `reference/node_modules` 的 headless Dawn；Dawn 只用于 `Village` 构造里扫描鱼道具的 StorageBuffer 上传，scatter 本身纯 CPU；无需 Chrome、无需渲染）：
- `bake_veg_village.mjs`：按上述调用链导出 → `ref_village_veg.raw`（TWVEG01 同格式，7,071,188 B；`village_obstacles.json`、`village_flatten.json`、`veg_records.json`）；约 3 s。
- `probe_flatten.mjs`：用导出的 15 个 pads 在 JS 里重放 `TerrainData.flatten` 与真实 Village 结果对比：**height/rock 0 差异**。
- `oracle_vegetation.mjs`：用参考**真实 `Vegetation` 类 + 真实 `Village`** 构造，与 bake 逐条对比：10 类共 **65,383 条，0 差异**（`palms 233, trees 12745, bananas 188, shrubs 5598, young 268, ferns 44548, monsteras 1693, elephantEars 24, heliconias 70, strelitzias 16`，`villagePalms 10`；records hash `3248a450f19d3b3e`）。
- `gen_veg_obstacles_inc.mjs` → `veg_village_data.inc`（嵌入 `tw_gen_veg.h` 的 C++ 数组，17 位有效数字）。

**记录数对照（旧 bake → 新 = 参考 demo）**：

| 类型 | palm | tree | banana | shrub | young | fern | monstera | elephant | heliconia | strelitzia | 合计 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 旧 bake（no-village） | 231 | 12,733 | 236 | 5,598 | 292 | 44,551 | 1,632 | 26 | 71 | 12 | 65,382 |
| **新 bake（真实分支）** | **233** | **12,745** | **188** | **5,598** | **268** | **44,548** | **1,693** | **24** | **70** | **16** | **65,383** |

**布局证据（palms 机位）**：相机 `(-30, 3.2, -58)`，yaw 0.42π。旧 scatter 右前 3–45 m 内最近棕榈在 **35.1 m**（H 9.3 m、s 1.11）；新 scatter 在右前 **24.1 m**（`x=-41.8, z=-79, H=14.3 m, s=1.13`，画面右缘粗干）与 29.0 m（H 10.2 m）——即参考右前景粗干棕榈/村口棕榈群；见 `crops/palms-rightfore-ab.png`。

**产物落盘**：新 raw 写入 `build/verse/bin/gen_cache/s7/vegetation/veg_2048.raw`（shot.ps1 的工作目录缓存）与根 `gen_cache/s7/vegetation/veg_2048.raw`；旧 raw 备份 `tmp/m2/forest4/veg_old_scatter.raw`（sha256 `9AE4EA95…`）。`TWVEG01` 格式/`veg_data.inc` 的 `load()`/`save()` 未改。

## 3. 改动明细

### 3.1 `gen/tw_gen_veg.h`（C++ 回退生成器）
- 新增 `twGen::vegVillage` 数据块：`kFootprints[32]`、`kSegments[70]`、`kPads[15]`（来自 `village_obstacles.json` / `village_flatten.json` 原值）与 `applyPad()`（`TerrainData.flatten` 的 heights lerp + rock 衰减，`std::hypot`/`smoothstep`/`lerp` 与 JS 同式）。
- `VegSite` 构造：不再用 `terrain.paths`；改用 `kFootprints` + `kSegments`，`hasVillage = true`；`obstacleDist()` 加入 footprints 循环；bounds 先由 footprints 再由 segments 扩（**修了一个我初版引入的 bug：bounds 在 grow footprints 之后被重置，导致 footprint 早退失效、多出 159 株/树的序列提前分叉**）。
- `generateVegetation()`：`TerrainGenerator gen` 生成后先按 `kPads` 顺序 flatten `gen.heights`/`gen.rock`，再建 `VegSite`。
- 校验：`TW_GEN=1` + `--bake-assets` → `65,383 plants`；`cppbake/vegetation/veg_2048.raw` 与 JS 参考 bake：**记录区 + mask 全部逐字节一致**，仅 header byte 28 `blocks` 为 1（`twVegData::save` 原逻辑）vs JS 0；`twVegData::load` 仅当 `blocks>=2` 才读 land，两者语义相同。哈希：C++ raw `1468C2FB…`（7,071,188 B），JS raw `EB4CE52A…`。
- 顶部注释更新为真实分支说明。

### 3.2 `veg_data.inc`
- 仅注释：说明 bake 来自 demo 真实分支（Village footprints/boardwalks + pad flatten）与脚本位置；回退生成 65,383 株、与参考 bake 逐记录一致。无逻辑改动。

### 3.3 运行时缓存 / 自动联动
- `build/verse/bin/gen_cache/s7/vegetation/veg_2048.raw` 与根 `gen_cache/s7/...` 均替换为 C++ 生成的正确 raw（与 JS 参考 bake 记录/mask 一致）；旧 raw 在 `tmp/m2/forest4/veg_old_scatter.raw`（回退只需拷回）。
- 启动日志（当前 exe，加载缓存）：`veg palm: 233 / veg tree: 12745 / veg shrub: 5598 / vegetation bake: 65383 plants, ground flora 1024x1024 @ 2 m`、`crown coverage: 14.5061%`（旧 14.4733%）、`Canopy: 18343 plants, 796 near tiles`、`Canopy shadow proxy: 18343 plants in 784 tiles, 647040 tris (per-lobe crown ellipsoids)`。
- **未改**：`canopy.inc`（代理自动按 `twVegData::recs[TREE/SHRUB]` 重建，tiles 784、tris +232）、`broadleaf.inc`、`impostor.inc`、`vegetation.inc`、`palm.*`、`fern.*`、`grass.*`、`tunables.inc`、`tidewater_main.cpp`。`TW_NOFERNS=1` 等开关未触碰；未新增 `TW_*` 变量。

## 4. A/B 结果（2560×1267，默认 rs0.8+TAA+FFT/3；compare vs `tmp/refstills/ref-*.bgra`）

### 4.1 干净同 exe A/B（exe 13:06:42 / sha `74884102B359…` = Wave12 基线；old raw vs new raw 连续拍）

| 机位 | before RMSE / SSIM | after RMSE / SSIM | ΔRMSE / ΔSSIM | 目标 | 判定 |
|---|---|---|---|---|---|
| palms | 32.81 / 0.6476 | **31.85 / 0.6535** | **−0.96 / +0.0059** | ≤32.3 | ✅ |
| village | 31.58 / 0.4484 | **31.16 / 0.4692** | **−0.42 / +0.0208** | ≤31.2 | ✅ |
| aerial | 27.68 / 0.4196 | **26.93 / 0.4300** | **−0.75 / +0.0104** | ≤27.2 | ✅ |
| tLowSun | 27.88 / 0.5508 | **27.71 / 0.5539** | −0.17 / +0.0031 | ≤27.4 | ⚠️ 改善未达标 |
| beach | 19.61 / 0.8066 | **19.12 / 0.8084** | −0.49 / +0.0018 | 不回归 | ✅ |

before 与任务给的 Wave12 基线一致（tLowSun 27.88 vs 27.87 为噪声级），归因干净。产物：`tmp/m2/forest4/{before,after}/`（含 png/log/json/bmp）与 `crops/`（ref | before | after 三联，见 §7）。

### 4.2 当前 exe 复测（old raw vs new raw，连续拍）

13:20:27 exe（`ADDF6D17…`）：

| 机位 | old RMSE / SSIM | new RMSE / SSIM | Δ |
|---|---|---|---|
| village | 31.54 / 0.4476 | **31.11 / 0.4684** | −0.43 / +0.0208 |
| palms | — | **31.85 / 0.6535** | — |
| aerial | 27.68 / 0.4197 | **26.92 / 0.4300** | −0.76 / +0.0103 |
| tLowSun | — | **27.71 / 0.5539** | — |
| beach | — | **19.14 / 0.8083** | — |

13:52:27 exe（`C1DA8E1B…`，最新集成态，仅 new raw）：

| 机位 | new RMSE / SSIM |
|---|---|
| palms | **31.84 / 0.6529** |
| village | **31.03 / 0.4689** |
| aerial | **27.36 / 0.4290** |
| tLowSun | **27.92 / 0.5534** |
| beach | **19.05 / 0.8032** |

> 说明：village5 在 13:20 观察到的 31.53/0.4476 是**旧 raw**：我当时正在跑全 20 机位 before 矩阵，把缓存临时换回了旧 scatter；其构建/拍摄正好落在这段时间。已恢复新 raw，同 exe 复测即 31.11/0.4684；不是 canopy/veg 代码回归。

### 4.3 全 20 机位逐机位配对 A/B（old→new 相邻拍；每行同一 exe；exe 变化自动重拍）

| 机位 | old RMSE / SSIM | new RMSE / SSIM | ΔRMSE / ΔSSIM | exe |
|---|---|---|---|---|
| beach | 19.79 / 0.7979 | **19.37 / 0.7975** | −0.42 / −0.0004 | 2182BD0D@13:34:28 |
| pier | 28.81 / 0.5034 | **28.10 / 0.5064** | −0.71 / +0.0030 | 2182BD0D@13:34:28 |
| village | 31.46 / 0.4482 | **31.03 / 0.4689** | −0.43 / +0.0207 | 2182BD0D@13:34:28 |
| aerial | 28.16 / 0.4184 | **27.42 / 0.4287** | −0.74 / +0.0103 | 2182BD0D@13:34:28 |
| palms | 32.81 / 0.6469 | **31.86 / 0.6527** | −0.95 / +0.0058 | 2182BD0D@13:34:28 |
| sunGlitter | 37.45 / 0.4564 | **37.13 / 0.4613** | −0.32 / +0.0049 | 2182BD0D@13:34:28 |
| tLowSun | 28.06 / 0.5505 | **27.90 / 0.5536** | −0.16 / +0.0031 | 2182BD0D@13:34:28 |
| sunFlare | 53.20 / 0.8266 | 53.20 / 0.8266 | 0.00 / 0.0000 | 2182BD0D@13:34:28 |
| waterline | 45.84 / 0.6279 | 45.84 / 0.6279 | 0.00 / 0.0000 | 2182BD0D@13:34:28 |
| swashAbove | 32.82 / 0.5349 | 33.44 / 0.5339 | **+0.62 / −0.0010** | 2182BD0D@13:34:28 |
| swashFilm | 14.09 / 0.7949 | **14.02 / 0.7957** | −0.07 / +0.0008 | 2182BD0D@13:34:28 |
| sunset | 11.90 / 0.8322 | 12.02 / **0.8378** | +0.12 / +0.0056 | 2182BD0D@13:34:28 |
| sunsetWest | 31.49 / 0.7085 | **31.28 / 0.7108** | −0.21 / +0.0023 | 2182BD0D@13:34:28 |
| boatHelm | 30.31 / 0.5263 | **30.05 / 0.5271** | −0.26 / +0.0008 | 2182BD0D@13:34:28 |
| boatFish | 60.24 / 0.3642 | **60.08 / 0.3649** | −0.16 / +0.0007 | 2182BD0D@13:34:28 |
| under | 35.60 / 0.5124 | 35.60 / 0.5124 | 0.00 / 0.0000 | 2182BD0D@13:34:28 |
| night-beach | 34.80 / 0.6476 | **34.69 / 0.6478** | −0.11 / +0.0002 | 56770DA7@13:43:38 |
| night-pier | 36.88 / 0.4677 | **36.78 / 0.4690** | −0.10 / +0.0013 | 56770DA7@13:43:38 |
| night-village | 14.60 / 0.6530 | 14.59 / **0.6504** | −0.01 / −0.0026 | 56770DA7@13:43:38 |
| night-aerial | 14.11 / 0.5448 | **14.07 / 0.5449** | −0.04 / +0.0001 | 56770DA7@13:43:38 |

**汇总**：20 机位中 **15 个 RMSE 下降、3 个完全不变（sunFlare/waterline/under，无植被或不可见）、2 个 RMSE 微升**（swashAbove +0.62、sunset +0.12）；SSIM **14 升、3 平、3 微降**（beach −0.0004、swashAbove −0.0010、night-village −0.0026，均 ≤0.003 噪声级）。
- **唯一较明显的轻微回归：swashAbove +0.62 RMSE / −0.0010 SSIM**（33 的 RMSE 约 +1.9%）：该机位是俯拍后滨/海滩，画面里只有沙滩后缘与两侧岬角树；新 scatter 改变了后滨树缘/岬角树位（与参考同源），对 swash 视图是小幅权衡。**权衡结论：接受**——village/palms/aerial/pier 的收益（−0.43~−0.95 RMSE、village +0.021 SSIM）远大于该 +0.62，且 SSIM 仅 −0.0010。若 lead 认为 swashAbove 必须不回归，可只在 swashAbove 覆盖区做地形/树位微调，但会偏离参考 scatter，不建议。
- **sunset +0.12 RMSE 但 SSIM +0.0056**：低日角海滩，RMSE 与 SSIM 反向，SSIM 改善；不视为回归。
- **night-village −0.01 RMSE / −0.0026 SSIM**：夜景下植被几乎不可见（canopy 更暗）；RMSE 持平、SSIM 噪声级波动（13:20 exe 上 night-village 为 16.40→15.59 的改善主要来自并发 village5 灯位/木纹改动，非本项）。
- **night 行 exe 不同**（13:43:38）：night 视图在 13:43:38 的新 exe 上拍（白天 16 机位在 13:34:28 上），每行仍同 exe 配对；绝对值随并发改动漂移（如 beach 19.37→19.05、village 31.03 稳定、aerial 27.42→27.36）。
- 时间轴：`pair/` 40 张 + `pair.json`；每对 exe 校验（`pair.ps1` 在 old/new 之间 exe sha 变化则重拍，最多 3 次），本次 20 对全部一次通过。

## 5. 性能 / 确定性 / 开关

**几何/代理增量（新 vs 旧 scatter）**：palm 231→233；tree 12,733→12,745（+12）；shrub 5,598 不变；canopy near 18,331→**18,343**（+12）；canopy shadow proxy 18,331 株/788 tiles/646,808 tris → **18,343 株/784 tiles/647,040 tris**（+12 株、+232 tris，+0.04%）；near tiles 796 不变；draw call 数不变（palm near/far、canopy near/impostor 各一组）；monstera +61、banana −48、fern −3、young −24、heliconia −1、elephant −2、strelitzia +4。**新增几何可忽略**（+12 株近景树 + 232 个代理三角）。

**fps（2560×1267，默认 rs0.8+TAA+FFT/3；122 帧 final / steady=frame120+；并发负载下噪声大，权威 fps 以 perf3 为准）**

- 最新 exe 13:52:27（`C1DA8E1B`）new scatter：palms **103.04 / 230.01**、village **94.31 / 188.12**、aerial **75.16 / 222.70**、tLowSun **72.70 / 211.43**、beach **99.48 / 198.01**。
- 配对 old→new steady（同 exe，13:34:28）：beach 206.9→218.2、pier 198.8→206.2、aerial 199.1→201.1、tLowSun 185.2→194.5、sunGlitter 236.8→221.2、swashFilm 207.7→184.7、sunset 199.4→208.2、sunsetWest 192.8→224.2、boatHelm 203.5→217.2、boatFish 178.3→176.4、under 178.0→199.5、night-beach 219.6→209.8、night-pier 132.1→199.6、night-village 213.8→196.2、night-aerial 209.1→190.7；village/palms/aerial 的个别 run 受并发 GPU 负载影响（如 village old 205→new 75.5，随后 final 188.1）→ **steady 在 ±10–20 fps 噪声内，无一致下降**；final fps（含 122 帧）同量级。
- **TW_PROF（960×540，exe 13:43:38 `56770DA7`，`TW_PROF=1`）**：
  - palms：`pre=0.037 fft=1.77 atmo=0.161 canopy=0.0064 shadow=0.0146 exposure=0.011 fish=0 surf/life=1.089 osg-update=0.041 osg-render=7.80 post=0.0089`
  - village：`fft=2.96 canopy=0.0065 shadow=0.0152 surf/life=1.092 osg-render=7.95`（其余同量级）
  - aerial：`fft=1.82 canopy=0.0055 shadow=0.0149 osg-render=7.83`
  - tLowSun：`fft=1.76 canopy=0.0052 shadow=0.0143 osg-render=7.28`
  - 注意：当前 exe 的 shadow cascade 已由 perf3 改为 4096/2048/2048（`prof-palms.log`：`Shadow cascades: 4096/2048/2048^2, extents 45/130/420 m`），TW_PROF 的 `shadow/canopy` 段在 960 下为 0.005–0.015 ms，`osg-render`（7.3–7.9 ms）占主导；代理 +232 tris 在该量级下不可分辨。**具体性能结论交 perf3/lead 的 20 机位 fps 矩阵**。

**960 确定性与开关（exe 13:43:38 `56770DA7`）**
- 默认 `-View beach -Res 960x540` 两次：`det-a = det-b = EBDD83570CD52D2F`（逐字节一致 ✅）。与 Wave12 基线 `29A6F915…` 不同是预期的（并发 shore/village/props 改动改画面），**不是确定性回归**。
- `TW_NOFERNS=1`：village 960 默认 `C7F71EDF…` ≠ noferns `9EA66DCE…` ✅ 开关仍生效（日志 `Ferns: 2 frond plants in 2 tiles` → noferns 无该行）。palms/beach 960 下默认与 noferns 相同是**数据驱动**：新 scatter 在 palms 相机 66 m 内 0 株蕨（旧 scatter 5 株）、beach 2 m 内 0 株（旧 2 株），日志 `Ferns: 0 frond plants ... near query 66 m`；参考布局亦如此。
- 未新增/删除任何 `TW_*` 变量；`TW_CANOPYPROXY`、`TW_NOFERNS` 等未触碰；`TW_GEN=1` 仍走新回退（见 §3.1）。
- 缓存终态：`build/verse/bin/gen_cache/s7/vegetation/veg_2048.raw` 与 `gen_cache/s7/vegetation/veg_2048.raw` 均为 **C++ 生成的新 scatter** `1468C2FB20D02C33…`（7,071,188 B）；加载日志 `veg palm: 233 / tree: 12745 / 65383 plants / Canopy: 18343 / proxy 647040 tris`（`final-cachecheck.log`）。JS 参考 bake `EB4CE52A…` 与旧 scatter `9AE4EA95…` 分别保存在 `tmp/m2/forest4/{ref_village_veg.raw,veg_old_scatter.raw}`；回退只需把旧 raw 拷回缓存。

## 6. ③ 林下/细节 / impostor：评估与结论（本轮不新增）

- **布局层面已与参考同源**：新 scatter 下各林下科属株数 = 参考 demo 真实值：banana **188**、monstera **1693**、elephant ear **24**、heliconia **70**、strelitzia **16**、young palm **268**、fern **44548**（旧 236/1632/26/71/12/292/44551）。之前「成丛感/花穗/附生弱」的主因是整条序列不同导致这些植株落位不同；现在村内花园/林缘的 banana 丛、monstera 片、heliconia 花穗位置与参考一致（见 `crops/village-entrance-ab.png`、`crops/village-hillside-ab.png` 右下香蕉丛/红花）。
- **几何/材质已是参考同源移植**：`broadleaf.inc`（elephant ear + heliconia 花穗 + strelitzia）、`vegetation.inc`（banana 吸芽/撕边、monstera、young palm、fern）在 Wave10–11 已按参考 `PlantGeometry.js` 移植，本轮未发现新的可见缺陷证据；参考没有的「额外花/附生/藤」若自行添加会偏离参考布局（且可能挡路/破坏指标），故**不加**。
- **impostor**：参考 `Impostors.js` 本身就是 128 px/帧、6×6 atlas（3 树 + 2 灌木变体）、3 帧重心混合；port 日志 `atlas 6x6 frames of 128 px` 与之一致（同源 bake）。「偏软」是双方共有的 128px + 0.8 render-scale + TAA 结果；提高 atlas/帧数会偏离参考 bake 并需重烘 canopy + 全机位复测，本轮时间/风险不允许，**未改**。
- **结论**：③ 的可见差距现在主要是布局（本轮已解决）+ 参考细叶/光照质感；不新增参考外植株、不改 impostor 是当前最稳选择。若后续要继续：可单独跑「impostor 192px/多帧」A/B（需 `tw_gen_canopy.h` 重烘、`canopy_imp_*.raw` 替换、aerial/tLowSun/village 重点复测），以及 heliconia 花穗近景特写对照（village-entrance crop）。

## 7. 截图与对比图（`tmp/m2/forest4/`）

- **全帧 2560×1267（干净同 exe 13:06:42 A/B）**：`before/{palms,village,aerial,tLowSun,beach}.png`（旧 scatter）、`after/{...}.png`（新 scatter）；对应当前 exe 的 5 机位新图在 `cur-new/`。
- **最新集成 exe（13:52:27 `C1DA8E1B`）5 机位新图**：`final5/{palms,village,aerial,tLowSun,beach}.png` + `.log`（含 fps）。
- **三联裁图（ref | before | after，全分辨率）** `crops/`：
  - `palms-rightfore-ab.png`（1180×760 裁：右前景粗干棕榈 + 村口棕榈群）
  - `palms-hill-ab.png`（950×520：左山丘密林/幼棕榈）
  - `village-hillside-ab.png`（1900×480：村后山坡林冠/右侧大棕榈）
  - `village-entrance-ab.png`（880×720：村口棕榈/香蕉丛/红花）
  - `village-leftgrove-ab.png`（900×560：左侧棕榈林）
  - `aerial-forest-ab.png`（2000×560：山坡森林 + 海滩棕榈带）
  - `tLowSun-forest-ab.png`（1760×580：低日角山坡密林）
  - 单幅：`<name>-{ref,before,after}.png`；当前集成 exe 版本另见 `crops-pair/`（如生成）。
- `crops-pair/`：同一套 7 个裁图三联，使用**当前集成 exe（13:34:28 `2182BD0D`）** 的配对 old/new 图（`pair/old-*`、`pair/new-*`），即 §4.3 的数据源；`crops/` 用 13:06:42 干净 A/B。两套都保留。
- **参考**：`refshots/ref-{palms,village,aerial,tLowSun,beach}.jpg`；原始 `tmp/refstills/ref-*.bgra`。
- 日志：`before/*.log`、`after/*.log`、`pair/*.log`、`cur-new/*.log`、`prof-*.log`、`det-*.log`。

## 8. 未完成 / 风险 / 建议

1. **tLowSun 目标未达**（27.71 @13:06 / 27.90 @13:34 / 27.92 @13:52 vs ≤27.4）：本轮只改善 −0.16~−0.17；tLowSun 主要看低日角山坡林冠的明暗/剪影，布局对齐后剩余是 canopy 远冠（impostor 128px/3 帧）+ 低日光照色；若要继续，建议单独做 impostor 分辨率/帧数 + 远冠色调 A/B（注意 0.8+TAA 与 palms/village SSIM 权衡）。
2. **village SSIM 0.469 仍低于参考 1.0**：参考山坡林冠有细叶/枝干层次与更亮的受光树冠；port 的 200–300 m 山坡仍是 impostor 团块 + 分叶阴影代理。布局已对齐，下一步是 canopy 细节/色调。
3. **并发 exe 污染**：本轮共享 exe 被并发重建多次（13:06:42 → 13:14:56 → 13:20:27 → 13:34:28 → 13:43:38 → 13:52:27）。§4.1/4.2 是 clean 同 exe；§4.3 每对同 exe 并在 exe 变化时重拍，但绝对数值随他人 shore/village/props 改动漂移（如 aerial 27.68→28.16、beach 19.12→19.37→19.05、village 31.16→31.03 等），**最终以 lead 集成 exe 复测为准**。13:40 shore4 误 `git checkout -- tidewater_main.cpp` 事故：**我未改 main，无需重放**；`gen/tw_gen_veg.h`/`veg_data.inc`/缓存均未受影响。**我的 `pair.ps1` 在截图之间会在 old/new raw 间切换缓存**（每对两张，约 10 min），期间若别人取用缓存会偶发旧 scatter——这是 village5 在 13:20 看到 31.53/0.4476 的原因；以后此类 A/B 建议在独立 `TW_SEED`/`gen_cache` 或停拍窗口做。当前缓存已固定为新 raw。
4. **回退生成器依赖导出的参考常量**：`tw_gen_veg.h` 内嵌的 32 footprints/70 segments/15 pads 来自当前参考 `Village` 布局；若参考 Village 布局改动，需重跑 `bake_veg_village.mjs` + `gen_veg_obstacles_inc.mjs` 重生成（脚本在 `tmp/m2/forest4/`，若要长期保留可移入 `tools/assets/`，待 lead 决定）。
5. **缓存/干净 checkout**：`build/`、`gen_cache/` 不进仓库；干净 checkout 走 `twVegData::generate()` → 新 C++ 回退（已验证与参考 bake 逐记录一致）。本机两个 `gen_cache/s7/vegetation/veg_2048.raw` 已同步；若 `TW_GEN=1` 会重新生成同样内容（仅 `blocks` 1 vs 0）。
6. **无崩溃/无新增 GL 报错**；未 commit/push。

## 9. 交付清单

- 改：`osgverse/applications/tidewater_demo/gen/tw_gen_veg.h`（+192/−23 行区域：`vegVillage` 数据 + `applyPad` + `VegSite` 障碍/边界 + `generateVegetation` pad flatten + 注释）、`osgverse/applications/tidewater_demo/veg_data.inc`（仅注释；`git diff --stat`：tw_gen_veg.h 215 行、veg_data.inc 14 行）。
- 未改：其余所有 veg 源/着色器、main、tunables、shore/ocean/terrain/village/props/panel/shell/README/tools/docs/reference。
- 数据：`build/verse/bin/gen_cache/s7/vegetation/veg_2048.raw`、`gen_cache/s7/vegetation/veg_2048.raw`（新 scatter；C++ 生成，与 JS 参考 bake 记录/mask 一致）。
- 新脚本/中间产物（`tmp/m2/forest4/`）：`bake_veg_village.mjs`、`probe_flatten.mjs`、`oracle_vegetation.mjs`、`gen_veg_obstacles_inc.mjs`、`veg_village_data.inc`、`abshoot.ps1`、`matrix.ps1`、`pair.ps1`、`crops.mjs`、`ref_village_veg.raw`、`veg_old_scatter.raw`、`cppbake/`、`before/`、`after/`、`cur-new/`、`cur-old/`、`pair/`、`crops/`、`pair.log`、`*.log`。
- 其余脚本/产物：`misc.ps1`（960 确定性/TW_NOFERNS/TW_PROF）、`det-*`、`prof-*`、`det-palms*`、`det-village*`、`final5/`、`final-cachecheck.log`、`crops-pair/`、`logcheck-village.log`、`matrix.ps1` 的 `before-all/`/`after-all/`（**被并发污染，仅留档勿引用**）。
- 报告：`tmp/m2/forest4.md`（本文件）。**未 commit / 未 push**。
