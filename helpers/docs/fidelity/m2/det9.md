# Wave19 det9 (task-75): grass 确定性 A/B（`-View village` 960×540）+ title overlay missing 清理

日期：2026-12-22 03:27 – 04:1x（≈65 min）。**任务 A：按建议实现了 `TW_GRASSLODQ` / `TW_GRASSOWNCUT`（默认关、同 exe 可 A/B），但两者（及字面 `d` 量化 1/8）都不能让 village 960×540 确定 → 未采纳、默认保持 off、如实回退。额外定位：抖动在 creeper/flower（`kind≥2.5`）与 tier-2 草叶的亚像素覆盖刀口；仅“隐藏 creeper/flower”或“tier-2 不收缩”能稳（×3），但画面改动 3.85%/5.92% px，超“微小”门槛。任务 B：`title overlay missing` 警告已清除，start 画面逐字节不变。** 未 commit/push；未改 README/docs/PLAN/tools/shot.ps1；未改其它 shader。

## 0. 结论摘要（先看这里）

1. **任务 A 未采纳（默认保持关）**。冻结基线（exe `D4C7A53F…` + `tmp/final19/shaders-base`，`tmp/m2/det9/frozen`）`-View village` 960×540：
   | 试验 | 改法 | 次数 | 结果 | 结论 |
   |---|---|---|---|---|
   | Q（旧 TW_GRASSLODQ 语义） | LOD eye 吸 1/64 m 网格（review 机位 eyePos.xz=(−62,7) 已整数 → **no-op**） | 5 | `12895D32×2 / BB3938C6×3` → 2 hash | 无效 |
   | C = TW_GRASSOWNCUT | `own<0.02 → 0` | 5 | `12895D32×2 / BB3938C6×2 / E2992CBB` → 3 hash | 无效 |
   | QC（旧语义） | 两者 | 5 | `12895D32×3 / BB3938C6×2` → 2 hash | 无效 |
   | **D = 新 TW_GRASSLODQ 语义** | 字面 `d = floor(d*8+0.5)*0.125` | 冻结 ×3 | `B3882D37` ×3（看着稳） | 假阳性 → 见下 |
   | **D 在 `BDA140F5` 隔离 exe** | 同上，env `TW_GRASSLODQ=1` | **5** | `B3882D37` / `7275A318` / `18C347A2` / `308EB35B×2` → **4 hash** | **无效，不要翻默认** |
   | E | eye 写死 `vec2(-62,-62)`（det8 expI） | 3 | `107A31DE` ×3 | 稳但画面 22.7% px 变（改了 fade 分布）→ 拒 |
   | J | creeper/flower `own=1` | 3 | 2 hash | 不稳 |
   | J2 | tier-2 草叶 `own=1`（不收缩） | 3 | `36CF1622` ×3 | 稳但 5.92% px / meanAbsRGB 0.176 变 → 拒 |
   | KC | creeper/flower `own=0`（隐藏） | 3 | `3AE1F78D` ×3 | 稳但 3.85% px / meanAbsRGB 0.108 变 → 拒 |
   - 因此最终**没有默认开任何开关**：源码保留 `TW_GRASSLODQ`（新语义=字面 `d` 量化 1/8）与 `TW_GRASSOWNCUT`（`own<0.02→0`），默认 0，作为 A/B 诊断。`TW_GRASSLODQ=1` 下 beach 960 仍是 `EE7B1558…`（×3 同，=基线，量化对 beach 无影响）。
   - 因候选在 ×5 已失败，**未再跑 20 机位 / key14 的 ON/OFF**（lead 也确认候选失败后不需要）；省下 shots/lock。已做的 960 视觉差：`D` 对基线 3,679 px（0.71%）、meanAbsRGB 0.00729、max 58（是 J2/KC 的 1/25）；J2 30,686 px（5.92%）/0.176；KC 19,974 px（3.85%）/0.108。
2. **为什么量化没用**：`grass.vert` 的 `d=length(root.xz - eyePos.xz)` 在本 z-up 移植里实际是 `(rootX−eyeX, groundZ−eyeZ)`（见 §1.3），11–17 m 淡出带上的**贴地 thin creeper/flower ribbon/fan 与 shrink 后的 tier-2 草叶**处于亚像素覆盖刀口；把 `d` 量化 1/8 / 隐藏 `own<.02` 只是把刀口挪到别的叶片（D 在冻结 exe ×3 同 hash 是运气；换 exe/多跑即散）。把整个 creeper/flower 层去掉或 tier-2 完全不收缩才稳，但改变了草/花本身外观。
3. **beach 960 默认 hash 不变**：`BDA140F5` exe + 基线 shader（`tmp/m2/det9/built`，开关关）`EE7B1558…` ×2 = Wave18 基线。**village 960 残余仍在**（默认 ×2：`3BED295F`（新）/ `8A102258`，同两簇 + 小簇）。
4. **任务 B（已修，保留）**：`title_2400x1350.raw` 是已退役资产，但 `tidewater_main.cpp` 仍无条件 `twLoadTitleOverlay(...)` → 每轮 `OSG_WARN title overlay missing`。改为**仅 `TW_TITLE_OVERLAY=1` 时**才加载；无纹理时 `post_process.inc` 早已 `titleAmount=0`。验证：默认/`shell-start` 日志 **0 条 `title overlay missing`**；`shell-start` GL still `EE7B1558…`、合成 `.shell.png` sha `BBBDB173EA587AE63D9D24B8A0B1FF5FB15101F071F5082B52AFDB08BADE2A50` = Wave18 逐字节相同。
5. **waterline/palms 回归与 exe/det9 无关（已隔离）**：`BDA140F5` exe + **基线 shader**（+新 grass.vert，开关关）→ waterline **45.68 / 0.6273**（=基线）、palms **30.45 / 0.6562**（=基线）；同一 exe + 当时 `build/shaders`（含其它 agent WIP ocean/beauty/terrain/canopy_imp/wood/shadow_alpha）→ waterline **48.59 / 0.6191**（复现 coast9 回归）。证据 `tmp/m2/det9/wlcheck.log`、`tmp/m2/det9/wl/`。
6. **exe**：`build/bin/osgVerse_Game_TideWater.exe` = `BDA140F576276896EA922CD09EEF9937D39B9EEB77F59169E248B9BEE0B0BE75`（3,442,688 B @ 03:51:11）。构建后仅又改过注释与 `grass.vert` 的 TW_GRASSLODQ 分支语义（运行时 shader 文件；C++ 语义未变，无需重编；`build/shaders/tidewater/grass.vert` 与 `tmp/m2/det9/built/shaders/tidewater/grass.vert` 已同步成新语义）。

## 1. 任务 A（grass 确定性）

### 1.1 实现（默认关，env 可 A/B）

| 文件 | 改动 |
|---|---|
| `applications/game_tidewater/tunables.inc` | `Values` 增 `grassLodQ`(`TW_GRASSLODQ`) / `grassOwnCut`(`TW_GRASSOWNCUT`)，默认 **0**；`readEnv()` 浮点表注册（不上面板、不进设置文件）。 |
| `applications/game_tidewater/tidewater_main.cpp` `createProgram()` | 仅对 `grass.vert`：`grassLodQ>0.5` → `#define TW_GRASSLODQ 1`；`grassOwnCut>0.5` → `#define TW_GRASSOWNCUT 1`；经 `injectCommonGLSL(..., vsDefs)` 在 `#version` 之后注入。默认 0 → 着色器与旧版逐条等价。 |
| `applications/game_tidewater/shaderlib.inc` | `injectCommonGLSL()` 增可选 `extraDefs` 参数（默认空，其它 shader 不受影响）。 |
| `assets/shaders/tidewater/grass.vert` | `#ifdef TW_GRASSLODQ`: `float d = length(root.xz - eyePos.xz); d = floor(d * 8.0 + 0.5) * 0.125;`（字面 d 量化 1/8）；`#ifdef TW_GRASSOWNCUT`: `if (own < 0.02) own = 0.0;`。`#else` 为原 `float d = length(root.xz - eyePos.xz);`。 |

- 语义：`TW_GRASSLODQ` 最终 = 任务建议的**字面 `d` 量化 1/8**（先前试验过的 “eye 吸 1/64 m 网格” 版本已弃用：review 机位 `eyePos.xz=(eye.x, eye.z)=(-62,7)` 已是整数 → no-op，不能复现/修复任何东西）。
- `TW_GRASSOWNCUT` 的 2% 阈值是任务建议值；测下来不够（§1.2）。

### 1.2 筛选矩阵（`-View village` 960×540，默认 TAA / renderScale 0.8，`tools/shot.ps1`；冻结基线 `tmp/m2/det9/frozen` = exe `D4C7A53F…` + 85 个基线 shader）

| tag（`tmp/m2/det9/shots/<tag>-*`） | 改法（冻结 shader，硬编码） | 次数 | hash 前缀 | 唯一 | 对基线 `q-1`(12895D32) 的像素差（960） |
|---|---|---|---|---|---|
| 基线 | 无 | Wave18 5 | `8A102258` / `BB3938C6×2` / `12895D32×2` | 3 | — |
| `q` = 旧 TW_GRASSLODQ | eye 吸 1/64 m（no-op） | 5 | `12895D32×2 / BB3938C6×3` | 2 | 与基线同集合 |
| `c` = TW_GRASSOWNCUT | `own<0.02→0` | 5 | `12895D32×2 / BB3938C6×2 / E2992CBB` | 3 | 见下注 |
| `qc` | 旧 Q + C | 5 | `12895D32×3 / BB3938C6×2` | 2 | — |
| **`d`** | **`d=floor(d*8+.5)*.125`** | 冻结 3 | `B3882D37` ×3 | 1（假阳性） | **3,679 px（0.71%）, meanAbsRGB 0.00729, max 58** |
| `e` | eye 写死 `vec2(-62,-62)` | 3 | `107A31DE` ×3 | 1 | 117,532 px（22.67%）, meanAbsRGB 1.270, max 173 → 拒 |
| `j` | creeper/flower `own=1` | 3 | `7A25F71F` / `056CFEF2×2` | 2 | 8,580 px（1.66%）, meanAbsRGB 0.0315, max 162 → 不稳 |
| `j2` | tier-2 草叶 `own=1` | 3 | `36CF1622` ×3 | 1 | 30,686 px（5.92%）, meanAbsRGB 0.176, max 173 → 视觉差大，拒 |
| `kc` | creeper/flower `own=0` | 3 | `3AE1F78D` ×3 | 1 | 19,974 px（3.85%）, meanAbsRGB 0.108, max 150 → 视觉差大，拒 |

- **`d` 的假阳性**：冻结 exe ×3 全同 `B3882D37`，但同 shader 换 `BDA140F5` 隔离 exe（基线 shader + 新 grass.vert，`TW_GRASSLODQ=1`）`village ×5` → **4 hash**：`B3882D37` / `7275A318` / `18C347A2` / `308EB35B×2`（`lq-*.bmp_0.bmp`）。互差 7 px（±1）/153 px/226 px，仍是同一两簇（`(935..959,448..467)` max 47–58；`(736..797,354..380)` max 23）。→ 量化 1/8 只挪了刀口，没消根因。
- **交叉核对（TW_GRASSLODQ / OWNCUT 注入生效）**：`BDA140F5` 隔离 exe，`TW_GRASSLODQ=1` 的 `lq-1` hash 与冻结 `d` 变体 `B3882D37` 相同；`TW_GRASSOWNCUT=1`（`built_shots/vv-owncut`，`BB3938C6…`）与冻结 C 的 outcome `c-3` **逐字节相同**、也与基线常见 outcome `q-2` **逐字节相同**（`bmpdiff` 0 px；C 的 `E2992CBB` 只比它多 6 px ±1）→ owncut 后的主导画面就是基线的常见画面，说明抖动不是 `own<0.02` 那几根叶片造成的。
- 基线两 outcome 的差（`q-1` vs `q-2`）：152 px，max 58，meanAbsRGB 0.00048；簇 `(935..959,448..467)` 50 px max 58、`(519..528,320..342)` 14 px max 11；差异像素是**一条亚像素草叶尖的覆盖**（(946,453) `223,212,184` ↔ `188,183,126`）。放大 `tmp/m2/det9/z1-q1.png` / `z1-q2.png`。
- 未跑/已备好的变体：`Q8/Q16/QR`、`C05/C10/C15`、`LIFT/LIFT03`（creeper 抬高 3/5 cm，验证 z-fight 假设，见 §1.4）、`P/PE`（eye 探针）。受共享 build/shot 锁竞争（coast9/village9/forest9 的 2560/960 截图 + 多次 build）限制，时间盒内没轮到。
- 脚本/日志：`tmp/m2/det9/mkshader.ps1`、`run.ps1`、`runN.ps1`、`mkprobe.ps1`、`bmpdiff.mjs`、`clump.mjs`；日志 `.../{q,c,qc,e,j,kc,j2}-village-3x.log`、`lq-village-5x.log`、`lq-beach-3x.log`。

### 1.3 关键发现：`root.xz`/`eyePos.xz` 坐标系 + 根因收敛

- 本移植世界坐标 **z-up**：`root = osg_Color.xyz = (rootX, rootY, groundZ)`，`g_eye` 是相机世界坐标 `(eye.x, eye.y, eye.z)`。`grass.vert` 的 `d = length(root.xz - eyePos.xz)` = `length((rootX−eyeX, groundZ−eyeZ))`：主要是 |rootX−eyeX| + 高度项，**不是**水平径向距离（`root.xy`/`eyePos.xy`）。
  - 所以把 eye 写死 `(-62,-62)`（det8 `expI`）能稳，是把 `d` 换成另一分布（fade 带变成 |rootX−eyeX|、高度项变 (groundZ+62)）→ 画面 22.67% px 变，不是合法修复。
  - 也解释了旧 `TW_GRASSLODQ`（量化 eye）在 review 机位是 no-op：`eyePos.xz=(−62, 7)` 已整数。
- 抖动层：**creeper/flower（`kind≥2.5`，`else own=f2`）与 tier-2 草叶**。隐藏 creeper/flower（KC）或 tier-2 不收缩（J2）都能 ×3 稳；只把 creeper/flower `own=1`（J）仍 2 hash。总结：是这两类**亚像素/贴地 thin 三角形**在 11–17 m fade 区的 GPU 覆盖刀口（det8：非 CPU 随机/线程；TAA 放大；base 帧已抖），任何微小 d 扰动都会换一批刀口叶片。
- 未验证的机理（下一步）：creeper 的 ribbon 顶点在 `groundZ+0.01 = h−0.02`（解析地形 h 以下 2 cm），fan 贴地 lift 0.015 → 贴地 sliver + 地形网格插值，极易处于深度/覆盖刀口。`LIFT`（`kind>2.5` 顶点抬高 5 cm）已备好：若 3× 稳且 `bmpdiff` 小，则是比“整层隐藏”更合理的修法。

### 1.4 若继续（时间盒外建议）

1. 跑 `LIFT` / `LIFT03`（3× + `bmpdiff`）验证 z-fight；`C10/C15`（`own<0.10/0.15→0`，视觉差应小于 J2）；`D` 的 1/16、1/4 网格扫一遍（都是“挪刀口”，成功不可靠，不优先）。
2. 系统性方案（改动大、另一任务）：给 creeper/flower 做屏幕空间最小覆盖/Alpha 版 fade（而非几何 shrink），或把 LOD 距离改成真水平 `root.xy/eye.xy`（会改画面，须重标定）。
3. 20 机位 ON/OFF 矩阵（`tmp/m2/det9/key14.ps1` / `matrix20.ps1` / `ab20.mjs` 已备好，阈值 ΔRMSE≤+0.1、ΔSSIM≥−0.002）：本轮因无候选通过 ×5 而未跑。

## 2. 任务 B（title overlay missing 清理）

- **根因**：`title_2400x1350.raw` 是旧 12.4 MiB 静态标题叠图，已**退役**（`assets/overlays/` 不存在；M2 开始页用 keyart）。`post_process.inc` 在无 `g_tex.titleOverlay` 时 `titleAmount` 已默认 0；但 `tidewater_main.cpp:4140` 仍无条件 `twLoadTitleOverlay(ASSET_DIR + "overlays/title_2400x1350.raw")` → `textures.inc:568` `OSG_WARN` 每轮必现。不是路径/命名错，也不适合补生成（静态标题卡会盖住 start/keyart）。
- **最小修**（`tidewater_main.cpp`，仅此一处功能改动）：
  `if (const char* to = std::getenv("TW_TITLE_OVERLAY")) if (to[0] == '1') twLoadTitleOverlay(ASSET_DIR + "overlays/title_2400x1350.raw");`
  默认不再尝试 → 不再 WARN；显式 `TW_TITLE_OVERLAY=1` 仍可走旧行为（有资产时同旧 title 叠图，`TW_TITLE=0` 可关）。`textures.inc` / `post_process.inc` / shell/start 未改。
- **验证**（`tmp/m2/det9/built_shots/`）：
  - 默认 beach 960×540 ×2：`EE7B1558…`（=Wave18 基线）；
  - `shell-start`（`TW_SHELL_SHOT=1;TW_START=1;TW_SHELL_LOG=1`）日志：`title overlay missing` **0 条**、`start overlay visible`=1、`shell: composite saved`=1；GL still `EE7B1558…`；`.shell.png` sha `BBBDB173EA587AE63D9D24B8A0B1FF5FB15101F071F5082B52AFDB08BADE2A50`（609,561 B）= Wave18 基线**逐字节相同** → start 画面未变。
  - 旧 docs 里 “`title overlay missing` 为预期噪声” 的描述未改（scope 外）；可随后更新为“已清，`TW_TITLE_OVERLAY=1` 才尝试”。

## 3. 同 exe（`BDA140F5…`）验证（隔离冻结 `tmp/m2/det9/built` = 新 exe + 基线 shader + 新 grass.vert）

| 运行（`tmp/m2/det9/built_shots/`、`shots/lq-*`） | 配置 | 结果 | 说明 |
|---|---|---|---|
| `vb-beach-a/b` | 默认 beach 960 ×2 | `EE7B1558…` ×2 | = Wave18 基线；开关关零变化 |
| `vv-a` | 默认 village 960 | `3BED295F…`（新） | 与基线 `q-1` 差 178 px（同两簇+小簇）；残余仍在 |
| `vv-b` | 默认 village 960 | `8A102258…` | Wave18 已知 hash → 默认仍不确定 |
| `vshell-start` | shell-start beach | GL `EE7B1558…`, shell png `BBBDB173…`, titleMissing=0 | 任务 B 通过 |
| `vv-owncut` | `TW_GRASSOWNCUT=1` village | `BB3938C6…` | **逐字节 = 冻结 C `c-3` = 基线 `q-2`** → 注入生效；owncut 主导画面=基线常见画面 |
| `lq-1..5` | `TW_GRASSLODQ=1` village | `B3882D37` / `7275A318` / `18C347A2` / `308EB35B`×2 | **4 hash → 无效（不翻默认）** |
| `lqb-1..3` | `TW_GRASSLODQ=1` beach | `EE7B1558…` ×3 | 量化对 beach 无影响，=基线 |
| `wl-iso` | 隔离 exe+基线 shader, waterline 2560 | **45.68 / 0.6273**（hash `1061DF01…`） | =基线 → exe 无回归 |
| `wl-shared` | 同 exe + 当时 build/shaders (WIP) | **48.59 / 0.6191**（`688126C7…`） | 复现 coast9 回归 → 罪在 WIP shader |
| `palm-iso` | 隔离 exe+基线 shader, palms 2560 | **30.45 / 0.6562**（`73C2B624…`） | =基线 |
| `palm-shared` | 同 exe + 当时 build/shaders | 75.83 / 0.6542（`F942B8D5…`，当时 WIP 正在被改，仅参考） | 共享树不稳定 |

- **20 机位 ON/OFF / key14 未跑**：候选在 ×5 已失败，按 lead 指示取消（脚本 `tmp/m2/det9/key14.ps1`、`matrix20.ps1`、`ab20.mjs` 仍可用于后续候选）；默认 OFF 时与基线等价（waterline/palms/beach 已验）。
- 注：03:51 的 `build.ps1` 把当时工作树里其它 agent WIP shader 同步进了 `build/shaders`（ocean.frag 03:49 +1198 行、beauty.frag、terrain.frag、canopy_imp.frag、wood.frag、shadow_alpha.frag）；上表 “隔离/iso” 全部用 `tmp/m2/det9/built` 的**基线 shader 树**。共享 `build/shaders` 的 WIP 由 lead/coast9 继续跟进（隔离证据见 `tmp/m2/det9/wlcheck.log`）。

## 4. 交付物 / 文件

- 报告：`tmp/m2/det9.md`（本文件）。
- 证据：`tmp/m2/det9/`
  - `frozen/`（基线 exe `D4C7A53F…` + 基线 shaders）、`built/`（新 exe `BDA140F5…` + 基线 shaders + 新 grass.vert）、`exp/`（Q/Q8/QR/Q16/C/C05/C10/C15/D/E/J/J2/KC/QC/LIFT/LIFT03/P/PE）；
  - `shots/`（960 筛选：q/c/qc/e/j/kc/j2/d/lq/lqb …）、`built_shots/`（同 exe 验证）、`wl/`（waterline/palms 隔离）；`z1-q1.png`/`z1-q2.png`（8× 放大）；
  - 脚本：`run.ps1`、`runN.ps1`、`mkshader.ps1`、`mkprobe.ps1`、`verify.ps1`、`verify2.ps1`、`wlcheck.ps1`、`matrix20.ps1`、`key14.ps1`、`ab20.mjs`、`bmpdiff.mjs`、`clump.mjs`；
  - 日志：`*-village-3x.log`、`lq-*.log`、`verify*.log`、`wlcheck.log`、`build1.log`。
- 源码改动（未 commit）：`applications/game_tidewater/tunables.inc`、`shaderlib.inc`、`tidewater_main.cpp`、`assets/shaders/tidewater/grass.vert`（+ 已同步 `build/shaders/tidewater/grass.vert`、`tmp/m2/det9/built/shaders/tidewater/grass.vert`）。
- 未改：`tools/shot.ps1`、README/docs/PLAN、其它 shader；未 commit/push。

## 5. 风险 / 未做

- **village 960×540 残余不确定性仍在**（默认开关关）：Wave18 的 3 hash + 本次新 exe 又见 `3BED295F…`；本轮无可接受修复。
- `TW_GRASSLODQ`（字面 `d` 量化 1/8）在冻结 exe ×3 同 hash 是假阳性：换 exe/多跑 → 4 hash；**不要默认开**。`TW_GRASSOWNCUT`（2%）无效。两者保留为默认关的诊断开关。
- 20 机位 ON/OFF / key14 未跑（无候选通过 ×5）；稳定候选 J2/KC 的 20 机位 ΔRMSE/ΔSSIM 未测（仅 960 village 视觉差已量 5.92%/3.85% px）。
- 任务 B 的旧文档“预期噪声”描述未同步（scope 外）。
- `BDA140F5…` exe = 03:51 共享树构建（当时 C++ 只有 det9 的 3 个文件改动；其它 agent 的改动全是 shader，不进 exe）；构建后只回填了注释 + 改了运行时 grass.vert 的 `#ifdef TW_GRASSLODQ` 分支语义，C++ 语义未变。
