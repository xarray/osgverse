# tools/ — 构建、截图、资产 bootstrap、oracle 与参考对拍

本目录是 Tidewater 复刻（`applications/game_tidewater`）的开发/验收工具集合。
所有命令都在**仓库根**执行（`powershell -NoProfile -ExecutionPolicy Bypass -File tools/…` 或 `node tools/…`）。
当前状态、资产与验收数字见 [`applications/game_tidewater/README.md`](../applications/game_tidewater/README.md)
与 [`helpers/docs/fidelity/`](../helpers/docs/fidelity/README.md)；参考对拍细节的完整文档在 [`tools/ref_capture/README.md`](ref_capture/README.md)。

## 目录

| 路径 | 作用 |
|---|---|
| `build.ps1` | 串行锁构建 `osgVerse_Game_TideWater` 并同步 shader 树到 `build/shaders/tidewater/` |
| `shot.ps1` | 用当前构建拍一张确定性的 review 静帧（`TW_DBGVIEW`/`TW_EYE`/`TW_TOD`/`TW_SHOT` 等），输出 BMP/PNG/日志 |
| `assets/convert_audio.mjs` | `reference/public/audio` → `assets/audio`（43 ogg + 3 层 PCM WAV + CREDITS/README/manifest） |
| `assets/make_whale_assets.mjs` | `reference/public/models/whale` → `assets/whale`（4 件） |
| `assets/repack_props.mjs` | `reference/public/models/props` → `assets/props`（atlas/signs/catalog/14 OBJ+MTL） |
| `oracle/tools_gen_fish.mjs` | 参考侧鱼 bake 的可追踪 oracle 副本（读 `reference/src`，写 `build/ref/`） |
| `opensource/package.ps1` | 把复刻部分（app 源码/着色器/tools/docs/README/媒体，不含 `reference/`、运行资产、引擎、二进制）打包到 `dist/tidewater-osg`，用于 GitHub 开源仓库 |
| `ref_capture/` | 参考静帧抓取（headless Chrome + WebGPU）与 ref/port 对比工具；见其 [README](ref_capture/README.md) |
| `promo/` | 宣传片后期管线（Python 3 + Pillow + numpy + ffmpeg）：`timeline.py` 时间线/字幕、`make_overlays.py` 叠加层、`make_audio.py` 环境音混音、`build_promo.py` 调色/推拉/xfade/混流；成片与原始素材在 [`docs/fidelity/media/promo/`](../docs/fidelity/media/promo/README.md) |
| `../run_tidewater.ps1` | 旧的交互启动脚本（仍在，可能被执行策略挡；见下） |

`applications/game_tidewater/tools/` 下另有 8 个 `*_check.cpp`（`gen/veg/cloud/reef/fish/canopy/boat/village` 的生成器回归工具），
**没有 CMake target**，由手工 `cl` 编译（见下「生成器自检」）。

## 依赖

| 依赖 | 版本/位置 | 用在哪 |
|---|---|---|
| Node.js | ≥ 22（实测 v24.15.0）；无 npm 依赖，脚本直接用 `node` 跑 | 所有 `.mjs`/`.cjs` |
| ffmpeg / ffprobe | 6.1.1（实测 `gyan.dev essentials`）；默认探测 `C:\Program Files\nodejs\ffmpeg.exe`，可用 `FFMPEG` 环境变量或 `--ffmpeg` 覆盖 | 音频转码、props 的 JPEG 解码、`make_refshots`、`compare --out` 并排图 |
| Chrome / Edge（WebGPU） | 实测 Chrome 158 headless（`--headless=new` + `--enable-unsafe-webgpu`）；`--chrome` 或 `CHROME_PATH` 覆盖 | 参考静帧抓取 |
| GPU | 参考抓帧与移植渲染都需要真 GPU；远程桌面/无 GPU 环境会失败 | 参考抓取、截图、对拍 |
| `reference/` | 上游 Tidewater 源码快照（MIT；`git clone` 上游放到仓库根，或 `--root`/`TW_REF_ROOT`）；需要 `reference/src/main.js` | 参考抓取、三个资产 bootstrap、oracle |
| 移植端构建 | `build/bin/osgVerse_Game_TideWater.exe`（`tools/build.ps1`）；OSG 3.6.5 在 `build/sdk`（插件 `osgPlugins-3.6.5`）；VS 18 / MSVC 14.51（旧验证用 MinGW-w64 UCRT + Ninja 也可） | port 截图/对拍 |
| `bmp2png.cjs`（仓库根） | 本地工具、**未入库**（根 `.gitignore` 忽略）；`shot.ps1` 的 PNG 转换用它。缺失时 `.bmp` 仍在，只是不再生成 `.png`；`compare.mjs` 直接读 BMP | `shot.ps1` 的 `.png` 输出 |

`tools/ref_capture` 的参考抓取只在 Windows 上验证过（`taskkill`、默认路径）；Linux/macOS 需改 `--chrome`/`--ffmpeg` 并自备进程清理。

## `build.ps1` — 构建 + shader 同步

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -SyncOnly      # 只同步 shader
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Target osgVerse_Game_TideWater -Quiet
```

- 参数：`-Target`（默认 `osgVerse_Game_TideWater`）、`-SyncOnly`、`-Quiet`。
- 先同步 `assets/shaders/tidewater/*` → `build/shaders/tidewater/`，再 `cmake --build build --config Release --target …`；
  成功输出 `BUILD OK exe=<bytes> <mtime> <path>`。构建树需先按 app README 配置好（`build` 已存在）。
- **串行锁**：用 `tmp/build.lock` 目录锁让并行 agent 不撞 MSBuild；最多等 900 s（每 5 s 重试），超时抛 `timed out waiting for build lock`。
  锁在 `finally` 释放。**`shot.ps1` 复用同一把锁**（运行 demo 时持有，构建会等 demo 结束；demo 间串行，避免 `LNK1104` 与 FPS 互相干扰）。
  `build.ps1`/`shot.ps1` 获取锁后写 `tmp/build.lock/owner`（`<PID> <tag> <time>`）；等待时若 owner PID 已死，或 owner-less 锁超过 240 s 且无 build/demo 进程，
  会自动清锁重试。手动脚本若直接占用该锁，也建议写 `owner`；确认无进程运行时可手动删除残留 `tmp/build.lock`。
- **增量构建坑**：历史上出现过 exe 时间戳没变 / `.inc` 改动没重编（MSBuild 增量 + 并发、或旧进程占用 exe 导致 `LNK1104`）。
  构建后检查 `BUILD OK` 里的 exe 时间戳；怀疑没生效时先确认没有残留 `osgVerse_Game_TideWater.exe`，删 `build/bin/osgVerse_Game_TideWater.exe` 与对应 `tidewater_main.obj` 再编。
- MSVC 会打印 `D9002: ignoring unknown option '-ffp-contract=off'`（CMake 为 GCC 设的选项，MSVC 忽略；不影响构建）。
- 若改了 C++/`.inc`：`tools/build.ps1`；若只改 GLSL：`-SyncOnly` 即可（但新 shader 需重跑以编译验证）。

## `shot.ps1` — 拍一张 review 静帧

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/shots/beach -Res 2560x1267 -View beach
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/refl -Res 960x540 -View sunGlitter -ExtraEnv "TW_WATER_DEBUG=12;TW_CC=0"
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale -Res 960x540 -ExtraEnv "TW_WHALECAM=20,200,3.0;TW_WHALE_SKIP=22.8"
```

| 参数 | 默认 | 说明 |
|---|---|---|
| `-Out <path>` | 必填 | 输出前缀；产出 `<Out>.bmp_0.bmp`（原生 24-bit BMP）、`<Out>.png`（若 `bmp2png.cjs` 可用）、`<Out>.log`；中间 `.bmp`/`.raw.bmp` 被移动/清理 |
| `-Res <WxH>` | `960x540` | 设 `TW_RES`；对拍参考时用 `2560x1267` |
| `-View <name>` | — | 设 `TW_DBGVIEW=<name>`（参考 `DebugViews` 28 机位；`sunFlare`/`swashFilm`/`swashFilmE` 为 lookSun） |
| `-Eye "ex,ey,ez,tx,ty,tz"` | — | 设 `TW_EYE`（显式机位，覆盖 `TW_DBGVIEW`） |
| `-Tod <h>` | — | 设 `TW_TOD`（同时冻结时钟；覆盖 view 时间） |
| `-T0 <sec>` | `0.26` | 设 `TW_T0`；**脚本固定写 `TW_T0=0.26`** |
| `-NoT0` | 关 | 不设 `TW_T0`（M0 后补的开关，用于 `TW_SEQ` 运动序列让 shader 时间跟 `simTime`；`-T0 ""` 在 PS5.1 不可用） |
| `-Shot <name>` | — | 设 `TW_SHOT`（`surf`/`sky`/`under`/`reef`） |
| `-ExtraEnv "K=V;K2=V2"` | — | 追加环境变量（分号分隔）；可覆盖 `TW_*` |
| `-TimeoutSec <n>` | `240` | 进程超时，超时杀进程并 `exit 124` |
| `-NoPng` | 关 | 不调 `bmp2png.cjs` |

- 脚本每次先清掉 `TW_DBGVIEW/TW_EYE/TW_SHOT/TW_TOD/TW_SEQ/TW_SEQ_DT/TW_BLOOM/TW_WATER_DEBUG`，再设置 `PATH`、
  `OSG_LIBRARY_PATH`、`TW_ASSET_DIR`、`TW_RES`、`TW_ADAPT=2`（固定曝光）、`TW_T0`。`-ExtraEnv` 最后应用，可覆盖它们。
- 输出日志尾部会打印 `missing|whale model|scanned props|groups,|individuals|audio: … started|fish generated|final fps|steady fps|TW_DBGVIEW|fixed dt|shot:` 中最后 8 行；完整日志在 `<Out>.log`。
- **`TW_T0` 注意**：单帧 `--shot` 默认固定 `dt=1/60`、warmup/capture=120、`T0=0.26`；`TW_SEQ` 运动序列在**未设 `TW_T0`** 时用 `T0 = simTime`（帧号×dt）。
  `shot.ps1` 默认设 `TW_T0=0.26`，所以 **TW_SEQ 运动序列要么直接跑 exe（不设 `TW_T0`），要么用 `-NoT0`**（M0 后补；例：`tools/shot.ps1 -NoT0 -Out tmp/m0/seq -Res 960x540 -ExtraEnv "TW_SEQ=3;TW_SEQ_EVERY=30"`）。
- 直接跑 exe 的示例（在 `build/bin` 下，`PATH` 含 `build/bin` 与 `build/sdk/bin`，设 `OSG_LIBRARY_PATH=build/sdk/bin/osgPlugins-3.6.5` 与 `TW_ASSET_DIR`）：
  `osgVerse_Game_TideWater.exe --shot "<abs path>\seq.bmp"`；`TW_SEQ=3;TW_SEQ_EVERY=30;TW_SEQ_START=120`。
- 交互运行：`powershell -NoProfile -ExecutionPolicy Bypass -File run_tidewater.ps1 -Res 1600x900`（旧脚本；设置 `PATH`/`OSG_LIBRARY_PATH`/`TW_ASSET_DIR`/`TW_RES` 后启动 exe，`--shot` 可作额外参数传入）。
  **执行策略**：未加 `-ExecutionPolicy Bypass` 时，受控机器可能拒绝运行 `.ps1`（`run_tidewater.ps1` / `tools/*.ps1` 同理）；用
  `powershell -NoProfile -ExecutionPolicy Bypass -File …` 或 `pwsh -ExecutionPolicy Bypass -File …`，不要修改系统策略。
- `TW_DBGVIEW` 只映射 28 个 `DebugViews`；`boatFish`/`boatHelm` 是 Bench 船载机位，不在表内（`-View boatFish` 会 warn 并保留 authored camera）。

## `assets/` — 资产 bootstrap（3 个脚本）

资产不入库；完整清单/大小/格式/校验值见 [`../applications/game_tidewater/assets/MANIFEST.md`](../applications/game_tidewater/../applications/game_tidewater/assets/MANIFEST.md)。
三个脚本都自包含（仅 Node 内置模块 + 外部 ffmpeg/参考源），幂等、可重复运行，失败非零退出；在仓库根运行。

```powershell
# 1) 音频：43 ogg 原样复制 + 3 层 WAV（surf/wind/gulls）+ CREDITS/README/conversion-manifest.json
node tools/assets/convert_audio.mjs
node tools/assets/convert_audio.mjs --check      # 只校验：复制件哈希、WAV 格式/时长、manifest 一致性；不符 exit 1
node tools/assets/convert_audio.mjs --force      # 强制重新复制/转码

# 2) 鲸鱼：humpback.bin + rig + albedo/normal raw
node tools/assets/make_whale_assets.mjs
node tools/assets/make_whale_assets.mjs --check  # 只读校验 4 文件 + whale.inc LOD 表
node tools/assets/make_whale_assets.mjs --out DIR --in DIR

# 3) 道具：atlas + signs + catalog + 14 OBJ/MTL
node tools/assets/repack_props.mjs
node tools/assets/repack_props.mjs --preview tmp/m0   # 另写 atlas/signs 预览 PNG（不参与运行时）
node tools/assets/repack_props.mjs --src DIR --out DIR --ffmpeg EXE
```

- `convert_audio.mjs`：输入 `reference/public/audio`；需要 ffmpeg/ffprobe；固定映射 `surf_far.ogg→surf.wav`、`wind.ogg→wind.wav`、`gull.ogg→gulls.wav`；
  PCM s16le 44.1 kHz stereo、原时长、`+bitexact`（重复运行字节一致）。43 ogg + 3 wav + CREDITS.md + README.md + conversion-manifest.json = 49 文件 25.11 MiB。
- `make_whale_assets.mjs`：输入 `reference/public/models/whale`（`humpback.bin/json` + albedo/height PNG）；输出 4 文件 7.31 MiB；`--check` 同时核对 `whale.inc` 的 LOD 表与 `humpback.json`。
- `repack_props.mjs`：输入 `reference/public/models/props`（`props.bin/json`、`p_*_a.jpg`、`signs.png`）；PNG 用纯 JS zlib、JPEG 用 ffmpeg 解码；
  输出 `props_atlas_a.raw`、`signs_2048x1024.raw`、`props_catalog.txt`、14 个 `.obj`+`.mtl`（31 文件 29.11 MiB）；自带偏移/越界/layer/绕序/UV 自检。
- 云形状 `assets/clouds/cloudshape64.raw`：取上游 `reference/public/clouds/baseShape64.bin` 的 mip0（提取说明见 `assets/clouds/README.md`；
  或由上游 `reference/tools_gen_clouds.mjs` 重生成 `baseShape64.bin` 后提取）；缺失时 `gen/tw_gen_cloud.h` 生成兜底。
  `cloudmap_2048.raw`/`weather_1024.raw` 由运行时生成，无需 bootstrap。
- 生成类资产（20 文件 163.3 MiB）不需要 bootstrap：首次运行自动生成到 `build/bin/gen_cache/`；`--bake-assets <dir>` 导出。
- keyart/开始界面资产（`reference/public/ui/keyart*.jpg`）属 M2，当前不转换。
- **M1 工作区新增（非 M0）**：`tools/assets/bake_village_maps.mjs`（从参考 `TextureBaker.js` 烘焙村落 14 张 PBR map 到 `assets/village/`，需 `reference/` 里 `npm install` 的 `webgpu`；清单 `village_maps.manifest.json`）。它不属于 M0 三个 bootstrap 脚本，验收随 M1 村落材质任务。
- 恢复后自检：`scanned props loaded: 14 meshes`、`whale model: 3469416 B`、`audio: 3/3 layers started`、`Fish: 18 species, 62 groups, 1996 individuals`；
  仅剩预期中的 `title overlay missing`。详见 `../helpers/docs/fidelity/m0/{props,whale,audio,fish}.md`。

## `oracle/tools_gen_fish.mjs` — 鱼 bake 的可追踪 oracle

`reference/` 被 `.gitignore` 忽略，因此 `reference/tools_gen_fish.mjs` 的修改只存在于工作区；`tools/oracle/tools_gen_fish.mjs` 是它的
**逐字可运行副本**（只改路径常量：`ROOT=../..`、`REF=ROOT/reference`、`OUT_DIR=ROOT/build/ref`，import 来自 `REF/src`）。两者需手动同步。

```powershell
node tools/oracle/tools_gen_fish.mjs
# -> build/ref/twfish.bin (TWFISH01, 3,870,004 B) + build/ref/twfish_groups.txt (62 行 × 30 字段)
```

- 它用 Node 模块 loader 把 GPU-only 模块换成 CPU stub，运行参考的 `FishGeometry.js / FishSpecies.js / CreatureGeometry.js / Fish.js / Reef.js`
  真实代码；因此依赖 `reference/src`（上游真 ColorManagement）。
- 输出已与参考脚本一致：`twfish.bin` sha256 `ae6ae04e…5204`、groups `3bf974e7…a4d6`。不要恢复禁用 ColorManagement 的旧 shim。
- 与 `fish_check.exe` 配合：`applications/game_tidewater/tools/fish_check.exe build/ref/twfish.bin build/ref/twfish_groups.txt tmp/m0/fish_cpp_bake` → `BYTE IDENTICAL` / `PASS`。
- 资产必须成对更新：`fish.inc` 严格要求 30 字段群表；旧 29 字段表会让 62 群全被跳过（`0 groups`）。`assets/reef/` 不存在时运行期会自动生成到
  `gen_cache/reef/`。

## `ref_capture/` — 参考静帧与对拍

完整说明（选项、指标定义、机位表、噪声地板、故障排查、许可）见 [`tools/ref_capture/README.md`](ref_capture/README.md)。最常用：

```powershell
node tools/ref_capture/capture_ref.mjs --tag ref --timeout 900                         # 23 标准机位 -> tmp/refstills/ref-*.bgra
node tools/ref_capture/capture_ref.mjs --tag refold --old-clouds --views beach,pier,sunGlitter
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/port-beach.bmp_0.bmp --out tmp/m0/cmp-beach.png
node tools/ref_capture/make_refshots.mjs                                               # tmp/refstills -> refshots/*.jpg
```

- 当前安静基线（2026-12-14，exe 19:01:00）：**beach RMSE 27.63 / SSIM 0.5997**、**pier 35.11 / SSIM 0.4471**（2560×1267）；sunFlare 51.82 / 0.7401 仅作 lookSun 指向检查。
- `refshots/` 入库 26 张 JPEG（23 张 2560×1267 `ref-*` + 3 张 1280×634 `refold-*`，19.83 MiB）；**指标不用 JPEG**，只读 `.bgra`/BMP。
- 默认验收云 = 参考代码默认 `SkyProClouds`（`ref-*`）；`?oldClouds`（`refold-*`）仅对照，两者 RMSE 12–16。
- `viewmap.mjs` 是 `TW_EYE`/`TW_TOD` fallback 映射（旧构建/排查用；`TW_DBGVIEW` 已可用，优先用 `-View`）。
- 参考噪声地板 ~0.7 RMSE：安静环境重复抓取逐像素一致；GPU 繁忙时默认云路径会有整帧均匀 ~+0.42/255 的小变体（RMSE 0.66 / SSIM 0.9982），`?oldClouds` 不受影响。

## 生成器自检（`applications/game_tidewater/tools/`）

`gen_check.cpp`、`veg_check.cpp`、`cloud_check.cpp`、`reef_check.cpp`、`fish_check.cpp`、`canopy_check.cpp`、`boat_check.cpp`、`village_check.cpp`
用于对比 C++ 生成器与参考 bake；仓库**没有**对应 CMake target，历史上是手工 `cl` 编译（MSVC 14.51）。以 `fish_check` 为例：

```bat
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
cd /d applications\game_tidewater\tools
cl /nologo /std:c++17 /O2 /EHsc /I.. fish_check.cpp /Fe:fish_check.exe
```

`applications/game_tidewater/tools/fish_check.exe` 是 M0 现场编译的二进制（与 `*_check.obj` 同目录，均未入库）。M0 鱼验收输出：
`[fish_check] C++: 18 species, 62 groups, 1996 individuals, 3.691 MB, 55161 verts, 83336 tris`、`bin: 3870004 vs 3870004 bytes, BYTE IDENTICAL; 0 of 717093 float values differ`、`PASS`。
其他生成器（地形/植被/云/礁石/树冠/船/村落）的验收记录见 `RUN.md` 历史段与 `../helpers/docs/fidelity/m0/`。

## 常见故障

| 症状 | 原因 / 处理 |
|---|---|
| `无法加载文件 … 因为在此系统上禁止运行脚本` / `running scripts is disabled` | PowerShell 执行策略。用 `powershell -NoProfile -ExecutionPolicy Bypass -File <script>`（或 `pwsh -ExecutionPolicy Bypass -File`）；不要改系统策略。`run_tidewater.ps1`、`tools/*.ps1` 都适用。 |
| `timed out waiting for build lock` / 构建一直等 | `tmp/build.lock` 被另一个构建占用或上次异常中断残留。等并行构建结束；确认无构建进程后删除 `tmp/build.lock` 再试。不要同时手动跑 `cmake --build` 绕过锁。 |
| `LNK1104 无法打开 osgVerse_Game_TideWater.exe` | 旧的 demo 进程仍占用 exe。等它退出/关闭窗口后重试；确认没有残留 `osgVerse_Game_TideWater.exe`。 |
| 构建显示成功但画面没变 / `.inc` 改动没生效 | MSBuild 增量/并发问题（见 `../helpers/docs/fidelity/m0/props.md` §7）。核对 exe 时间戳；删 `build/bin/osgVerse_Game_TideWater.exe` 与 `tidewater_main.obj` 强制重编；确认 `build/shaders/tidewater/` 已同步。 |
| 参考抓取/对拍端口占用（5190 / 5191 / 9223） | `capture_ref` 会明确报错，不会杀别人的进程。清掉旧 `refharness`/`ref_server` 与 `chrome-ref*` 残留，或 `--debug-port`/`--port`/`--collector` 换端口；详见 `tools/ref_capture/README.md`。 |
| 重抓参考后与 `refshots`/基线差 RMSE≈0.66（SSIM≈0.9982） | GPU 繁忙时参考默认云路径的均匀小变体（~+0.42/255），不是抓坏；安静环境重抓即可。`?oldClouds` 不受影响。噪声地板 ~0.7 RMSE，远小于 port 差异 27–35。 |
| Chrome 起不来 / `navigator.gpu` false / 抓不到 `.bgra` | 需要真 GPU 会话与支持 WebGPU 的 Chrome/Edge；首次/清缓存后 shader 编译 1–2 分钟，调大 `--timeout`；`--headed` 看页面；确认 `reference/src/main.js` 存在。 |
| `reference/src/main.js` 不存在 / 脚本报缺参考 | `reference/` 不入库；从上游 `dgreenheck/tidewater` 拉取到仓库根 `reference/`（或 `--root`/`TW_REF_ROOT`）。 |
| 启动日志 `title overlay missing` | **预期**：title overlay 已退役，M2 用 keyart 替代；`titleAmount=0`，不黑屏。忽略即可。 |
| 启动日志 `missing texture` / `props_catalog.txt missing` / `audio: … unavailable` | 资产未 bootstrap 或 `TW_ASSET_DIR` 指错。按上节运行 `convert_audio`/`make_whale_assets`/`repack_props`，确认 `TW_ASSET_DIR`（`shot.ps1` 已设）。 |
| 音频静音 / `0/3 layers started` | 检查 `TW_NOAUDIO`；`assets/audio/*.wav` 是否存在（`convert_audio.mjs --check`）；无输出设备时日志会报 `waveOut open failed` 并降级，不阻塞启动。 |
| `TW_WHALECAM` 相机贴到鲸鱼 1 m 处 | `TW_WHALECAM=1` 不是开关；必须写三值 `dist,azDeg,height`（如 `20,200,3.0`）。 |
| `TW_SEQ` 抓到的帧全一样/不运动 | `shot.ps1` 默认设 `TW_T0=0.26` 冻结了 shader 时间；运动序列请直接跑 exe 且不设 `TW_T0`，或用 `tools/shot.ps1 -NoT0`。 |
| `compare` 报尺寸不一致 | port 分辨率与参考 2560×1267 不一致；用 `tools/shot.ps1 -Res 2560x1267`。`--resize` 只是应急示意。 |
| `TW_DBGVIEW` 报 unknown view | 名字拼错或用了 `boatFish`/`boatHelm`（Bench 船载机位，不在 28 DebugViews 内）；会 warn 并保留 authored camera。 |
| ffmpeg 找不到 | 设 `FFMPEG` 环境变量或 `--ffmpeg <exe>`；脚本默认探测 `C:\Program Files\nodejs\ffmpeg.exe`。 |
| ffmpeg 并行抓取/构建时 port 帧率低 | GPU 被其它重负载占用；与代码无关。安静环境复测。 |

## 许可

工具脚本为本项目代码（随仓库）。`tools/ref_capture` 抓取的参考静帧来自 Tidewater 参考页面（MIT，© 2026 DRG Software Solutions LLC），
仅作回归基线/审阅用途；参考源码 `reference/` 不入库。第三方资产许可（Freesound CC0、Poly Haven CC0、Rocketbox MIT、字体 OFL/Apache 等）
见 `reference/CREDITS.md`、`reference/public/models/*/CREDITS.md`、`reference/public/clouds/LICENSING.md` 与 `../applications/game_tidewater/assets/MANIFEST.md` §8。
