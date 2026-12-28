# Tidewater 复刻文档与证据索引（fidelity）

> **布局说明（2026-12-21，Wave 17）**：仓库已改为上游 osgVerse 根布局（`applications/game_tidewater/`、`assets/shaders/tidewater/`、`tools/`）；本索引与 §0–§22 报告中出现的 `osgverse/…`、`tidewater_demo`、`build/verse` 等为当时历史路径，阅读时对应到新根路径即可。

> **说明（2026-12-17，Wave 15）**：PR #36 已合并进上游 `xarray/osgverse` `master`（`f524d9a0` 起；Tidewater 位于 `applications/game_tidewater/`，着色器在 `assets/shaders/tidewater/`，含 Linux/GLES 修复、reef 越界修复与 `download_assets.py` 自动资产下载）。本目录只入库 Markdown 报告；参考截图 `refshots/` 与 `tmp/` 不入库（`refshots/` 可用 `tools/ref_capture/capture_ref.mjs` 从上游参考项目重抓）；运行资产（约 125 MiB）由 `download_assets.py` 生成或按 `assets/MANIFEST.md` 生成。Wave15 报告见 `m2/` 与 `README.md` §20。

本目录把 Tidewater 复刻过程中的**审计报告**与 **M0 执行报告**收进仓库，作为可检索的历史记录。
所有报告日期均为 **2026-12-14**（Asia/Shanghai）；写入版本对应 M0 提交 `80ef8e9f`。

> **证据位置说明**：本目录只入库 Markdown 报告（约 0.4 MiB）。报告里引用的截图、`.bgra`、日志、
> 对比图与 `.bmp` 都在本机 `tmp/`（`tmp/audit/`、`tmp/m0/`、`tmp/refstills/`、`tmp/parity/`）；
> `tmp/` 在 `.gitignore` 中，不入库，可按下文命令重抓/重拍。参考侧 JPEG 基线入库在 [`refshots/`](../../refshots/)，
> 对拍工具入库在 [`tools/ref_capture/`](../../tools/ref_capture/)。
>
> **当前状态入口**：项目真实状态见 [`applications/game_tidewater/README.md`](../../applications/game_tidewater/README.md)；
> 资产清单见 [`assets/MANIFEST.md`](../../applications/game_tidewater/assets/MANIFEST.md)；
> M0 进度与旧结论更正见 [`RUN.md`](../../RUN.md)；后续范围/任务见 [`TIDEWATER_FIDELITY_PLAN.md`](../../TIDEWATER_FIDELITY_PLAN.md)。
> 工具用法见 [`tools/README.md`](../../tools/README.md) 与 [`tools/ref_capture/README.md`](../../tools/ref_capture/README.md)。

## 1. 审计报告（`docs/fidelity/audit/`，8 份）

对这 8 个子系统逐项对照参考源码（`reference/src`）与移植实现（`osgverse/applications/tidewater_demo`）的只读审计，
是 M1/M2 的任务来源与“已经忠实、不要返工”的清单。证据截图在各自 `tmp/audit/` 子目录（不入库）。

| 报告 | 一句话结论 | 大小 | 证据目录（`tmp/`，不入库） |
|---|---|---:|---|
| [`audit/ocean.md`](audit/ocean.md) | 海面“白片”根因是泡沫 coverage 饱和（非海面整体失效）；另有云反射纹理单元冲突、浪高滑杆语义误判、单帧时钟不确定；缺 RefractionPass/尾迹并入/水线 split/CDLOD | 22,888 B | `tmp/audit/ocean/`（20 文件，18.9 MiB） |
| [`audit/sky-post.md`](audit/sky-post.md) | 云是 `SkyProClouds` 缩减版 + 自制卷云；太阳白方点是单遍 16-tap bloom 复制太阳盘面；无 TAAU/SMAA、无真 GTAO、无 AirHaze、无环境探针、无星空/月亮 | 37,581 B | `tmp/audit/sky-post/`（20 文件，9.4 MiB） |
| [`audit/terrain.md`](audit/terrain.md) | 高度场逐位忠实；沙面材质退化为顶点色 + 4 m 平铺，缺 wrack/贝壳/风纹/湿沙；Rocks/Debris 整块没有；静态 1.6 m 网格 vs 参考 CDLOD | 30,806 B | `tmp/audit/terrain/`（10 文件，15.0 MiB） |
| [`audit/vegetation.md`](audit/vegetation.md) | 位置/数量忠实，但棕榈/香蕉/蕨/草仍是旧替身（叶面积、冠幅、密度不足）；sRGB 当线性 + 压暗导致发黑；阴影分组反了 | 32,650 B | `tmp/audit/vegetation/`（10 文件，21.4 MiB） |
| [`audit/village-props.md`](audit/village-props.md) | 几何 layout 忠实，但材质层整体未复刻（无 14 张 PBR、vdata 丢弃）；扫描道具 0 个；footprint 过滤丢 45.5%；栈道/码头细节退化 | 46,382 B | `tmp/audit/village-props/`（13 文件，21.2 MiB） |
| [`audit/life.md`](audit/life.md) | 鲸鱼 0 渲染、鱼群 51 群/738 尾且颜色空间错、礁石只 12% 覆盖、用错鸟类系统（Gulls 而非 Birds）；尾迹/鱼材质/浮尘缺失 | 31,436 B | `tmp/audit/life/`（34 文件，89.9 MiB） |
| [`audit/lighting.md`](audit/lighting.md) | 总曝光已对齐；夜近似全黑（无月亮/星空/局部灯/手电）；阴影 caster 无 alpha、树冠代理未挂、远级联 bias 数米；缺 Environment SH9/prefilter、地面反弹错、AO 乘到直射光 | 40,952 B | `tmp/audit/lighting/`（21 文件，65.4 MiB） |
| [`audit/ui-audio-game.md`](audit/ui-audio-game.md) | 整层“游戏外壳”缺失（loader/keyart/start/HUD/F1/T/M/P/L 等）；无碰撞、不能上船/掌舵；音频 43 ogg 未接；17 个 game 模块 0 行；面板 8 tab/129 控件 ≠ 参考 6 tab/47 控件 | 43,125 B | `tmp/audit/ui-game/`（14 文件，2.6 MiB） |

## 2. M0 执行报告（`docs/fidelity/m0/`，6 份 + 提交记录）

M0（可信基线与资产恢复）6 个工作包的实测报告；数字绑定 exe `build/verse/bin/osgVerse_Tidewater.exe`
（2026-12-14 19:01:00，2,748,416 B，SHA256 `7caa43bd…`）与当时的资产。详见 [`m0/commit.md`](m0/commit.md)。

| 报告 | 一句话结论 | 大小 | 证据路径 |
|---|---|---:|---|
| [`m0/baseline.md`](m0/baseline.md) | B1 `--shot` 确定性 + `TW_DBGVIEW` 28 机位 + B7 五个 S 级修复（云反射单元 27/28、`TW_WAVEAMP`、Breezy 默认、`T` 暂停、云增益 1/1） | 35,980 B | `tmp/m0/det-*`、`tmp/m0/views/`、`tmp/m0/refl-*`、`tmp/m0/prio-*`、`tmp/m0/tkey.*`（`tmp/m0/` 约 508 MiB） |
| [`m0/fish.md`](m0/fish.md) | 真 ColorManagement 重烘焙 + 鱼色线性化 + 群表新增 `model` 列 → **62 群 / 1996 尾**；C++ bake 与参考逐字节一致；`fish_check` PASS | 11,368 B | `tmp/m0/fish_*.log`、`tmp/m0/fish_cpp_bake/`、`tmp/m0/fish_*.png`；oracle 在 `tools/oracle/tools_gen_fish.mjs` |
| [`m0/whale.md`](m0/whale.md) | 4 件鲸鱼资产恢复（7.31 MiB）+ `wrand` xor-shift 修复（5 次喷气 / 26 keys）；`TW_WHALECAM` 三值；喷气/尾鳍可见；breach 不腾空留 M2 | 16,618 B | `tmp/m0/whale-*.png/.log/.csv` |
| [`m0/props.md`](m0/props.md) | 14 OBJ+MTL、2048² atlas、signs、catalog 重生（29.11 MiB）；`twScan::DIR` 改 `TW_ASSET_DIR`；`prop.frag` 精确 sRGB→linear；扫描实例摆放修复 | 25,414 B | `tmp/m0/props-*.png/.log` |
| [`m0/audio.md`](m0/audio.md) | 43 ogg + 3 wav（49 文件 25.11 MiB）；本机 MCI 无 `setaudio`/`repeat` → Win32 `waveOut` 3 路混音线程（无新库）；master/mute API；`TW_NOAUDIO` 负向验证 | 22,321 B | `tmp/m0/audio-*.log`、`tmp/m0/audio-mci-probe.*`、`tmp/m0/audio-device-probe.*` |
| [`m0/harness.md`](m0/harness.md) | `tools/ref_capture/` 对拍套件 + `refshots/` 26 JPEG（19.83 MiB）；参考 23 机位 + oldClouds 3；安静基线 **beach 27.63 / 0.5997**、**pier 35.11 / 0.4471**；参考噪声地板 ~0.7 | 23,443 B | `tmp/refstills/`（52 文件，455.4 MiB）、`tmp/m0/cmp-*.png`、`tmp/m0/compare-*`、`tmp/m0/ref-manifest.txt`、`tmp/m0/determinism.txt` |

> **为什么 `baseline.md` 与 `harness.md` 的 beach/pier 数值差 0.1 左右**：baseline 对照的是 GPU 繁忙时抓的参考变体，
> harness 的最终数值对照安静基线；参考侧噪声地板 ~0.66 RMSE。以 harness 的安静基线（27.63 / 35.11）为准。

## 3. 参考基线、对拍工具与验收命令

- **参考静帧（入库）**：[`refshots/`](../../refshots/) — 23 张 `ref-<view>.jpg`（2560×1267，ffmpeg `-q:v 2`，19.33 MiB）
  + 3 张 `refold-*.jpg`（1280×634，旧 `Clouds.js` 对照，0.50 MiB），合计 26 张、19.83 MiB；说明见 [`refshots/README.md`](../../refshots/README.md)。
  注意：**默认验收目标是参考代码默认的 `SkyProClouds`**（`ref-*`）；`refold-*` 只是旧云对照，不用于验收。
- **对拍工具（入库）**：[`tools/ref_capture/`](../../tools/ref_capture/) — `capture_ref.mjs` / `ref_server.mjs` /
  `bgra2png.cjs` / `compare.mjs` / `make_refshots.mjs` / `viewmap.mjs`；用法、指标定义与故障排查见
  [`tools/ref_capture/README.md`](../../tools/ref_capture/README.md)。
- **移植端拍图**：`powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach`
  （`-View` 映射参考 `DebugViews` 28 机位；默认 `T0=0.26`；`TW_EYE`/`TW_VIEW` 可覆盖机位，`TW_TOD` 覆盖视图时间）。
- **一键对比**：
  `node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/port-beach.bmp_0.bmp --out tmp/m0/cmp-beach.png`
- **回归闸门示例**（当前安静基线）：`node tools/ref_capture/compare.mjs --view beach --fail-rmse 30 --fail-ssim 0.58 --quiet`。
- 参考抓取用 headless Chrome + WebGPU（`reference/` 需另行获取，MIT）；首次/清缓存后 shader 编译 1–2 分钟。
  **GPU 繁忙时**参考默认云路径会得到整帧均匀 ~+0.42/255 的小变体（RMSE 0.66 / SSIM 0.9982，`?oldClouds` 不受影响）——
  安静环境重抓即可回到基线；这是参考噪声地板，不是抓坏了。

## 4. 与 M0 相关的旧结论更正（以 M0 为准）

1. **`RUN.md §24` 的礁石 surface-id 偏差是工具端误诊**：移植版 `typeTable` 与参考一致（见 `audit/life.md`）；旧直方图是取数口径错误。
2. **`g_5 / g_12 / g_26` 是 `TW_WATER_DEBUG` 的调试通道图**（5=泡沫场、12=反射项、26=coverage/foam/whitecap），不是正常画面，不能据此判断海面失效。
3. **颜色空间**：参考 ColorManagement 已恢复；鱼/道具/植被的 sRGB↔线性处理按各 M0 报告修正（鱼与 prop 为精确 sRGB；植被/村落等属 M1）。
4. **云目标**：验收目标 = 参考代码默认 `SkyProClouds`；旧 `Clouds.js` 2D 路径在移植端是死代码，只保留其卷云部分（`sky.frag` 的 `twCirrusVeil`）作为高层卷云；`cloudmap_2048.raw` 仅作未采样的 2-D fallback 保留。
5. **音频**：本机 MCI `waveaudio` 不支持音量与循环，已改 Win32 `waveOut` 3 路软件混音；`CMakeLists.txt` 注释同步为 waveOut。
6. **资产**：不再需要 226.7 MiB 旧资产包；运行时只保留非生成资产约 62.5 MiB（whale/audio/props/clouds）+ `gen_cache/` 20 个生成文件（163.3 MiB）；title overlay 退役，M2 用 keyart 做 loader/start。

## 5. 报告与代码/资产的对应

| 主题 | 报告 | 当前代码/资产 |
|---|---|---|
| 确定性/机位/`TW_*` | `m0/baseline.md` | `tidewater_main.cpp`、`tunables.inc`、`panel.inc`、`post_process.inc` |
| 鱼 | `m0/fish.md`、`audit/life.md` | `fish.inc`、`gen/tw_gen_fish.h`、`fish_check.cpp`、`tools/oracle/tools_gen_fish.mjs` |
| 鲸鱼 | `m0/whale.md`、`audit/life.md` | `whale.inc`、`assets/whale/`、`tools/assets/make_whale_assets.mjs` |
| 道具/招牌 | `m0/props.md`、`audit/village-props.md` | `props_scene.inc`、`prop.frag`、`assets/props/`、`tools/assets/repack_props.mjs` |
| 音频 | `m0/audio.md`、`audit/ui-audio-game.md` | `audio.inc`、`assets/audio/`、`tools/assets/convert_audio.mjs` |
| 参考对拍 | `m0/harness.md` | `tools/ref_capture/`、`refshots/`、`tools/shot.ps1` |
| 其余差距 | `audit/{ocean,sky-post,terrain,vegetation,lighting,village-props,ui-audio-game}.md` | 见 `TIDEWATER_FIDELITY_PLAN.md` 的 M1/M2 任务表 |

> 复现/二次审计提示：本目录报告是**快照**；代码/资产在 M1/M2 继续变化后，数字与行号会过时，以最新改动为准。
> 建议每个系统改动前后用同一 exe 重拍同一机位，按 `tools/ref_capture/README.md` 记录对比结果。

## 6. M1 Wave 2 / M2 Life 报告（2026-12-14 晚；commit `c7ca8d2e`，报告归档随该提交）

M1 Wave 2 的 6 个并行工作包 + M2 生命/礁石首包，报告归档在 `docs/fidelity/m1/`、`docs/fidelity/m2/`；
证据截图/日志仍在 `tmp/m1/`、`tmp/m2/`（不入库）。**最终验收 exe 22:12:29（2,862,592 B）**，
固定机位 2560×1267、`TW_ADAPT=2`、T0=0.26；参考 `tmp/refstills/ref-*.bgra`。

| 报告 | 内容 | 关键结果 |
|---|---|---|
| `m1/lighting.md` + `lighting-notes.md` | Environment SH9、ground bounce、云影/级联 bias、twNight 修复、基光 A/B | SH9 晴空/全天空与参考探针逐项吻合；beach fg RMSE 18.77→8.52、delta→(+1.6,+1.2,+0.1)；`TW_AMB=0`/`TW_CLOUDSH=0`/`TW_SBIAS=0` A/B |
| `m1/terrain.md` | 逐像素沙面 + detail（参考 DetailTextures 位精确移植）+ wrack/贝壳/风纹/swash 蕾丝/湿沙 | fg 18.77/0.5897→8.52/0.7586；4 m 周期 FFT 峰消失；swashFilm full 29.04→20.70；干沙 (216.8,200.0,167.2) vs 参考 (217.1,200.0,166.8) |
| `m1/vegetation.md` | canopy 配色/透光、蕨 9-frond、草密度/高度、palm/young/broadleaf/impostor | 蕨 44,551 株（近查询/42–58m fade、非 caster）；palm 叶面积 ×2.5–3；palms 叶/沙 0.45→0.46（参考 0.39）；village 0.39→0.36（参考 0.35）；修正 fern 模板越界读崩溃 |
| `m1/village-material.md` | 14 张参考 PBR maps 接入 + vdata 重建 + 7 材质 village.frag | 14/14 maps loaded（32 MiB）；village 旧材质 41.84/0.3726→PBR **40.11/0.3805**；旧材质 A/B 无掉帧（40.70 vs 36.64 fps）；`TW_VLG_NOMAPS`/`TW_VLG_DIR` 降级不崩 |
| `m1/ocean.md` | 白板根因（shore dB 外推）、oceanShoreFoamAt、FFT 256²/SeaDetail、surf 保守默认、ShoreSim 状态绑定、水色归因 | 顶部白板消失（d26 全高像素 4.52%→1.04%）；beach **23.64/0.7501**、pier **35.31/0.4588**、aerial **36.13/0.2940**（基线 47.02/0.3342）；默认 `OCEAN_SHORESIM=0`/`surf=0` 不回归；ShoreSim 白水留可选 |
| `m2/life.md` | 礁石覆盖/材质、鲸鱼 breach/投影/拍鳍/slick、鸟类 33 只/4 种、AirMotes、snow 修复 | reef 10,040→26,102 实例/1.92M verts/122 MB（gitignored 生成），under RMSE 48.74→40.57、SSIM 0.367→0.458；鲸鱼 breach 峰值 +1.91 m、进 casters；`birds: 33`；`air motes: 3000`；fish 仍 62/1996；under/reef/aerial 验收 |

**最终对拍（exe 22:12:29，2560×1267）**：

| 视图 | 基线（19:33） | 最终 | 变化 |
|---|---|---|---|
| beach | 27.16 / 0.6837 | **23.64 / 0.7501** | RMSE −3.5，SSIM +0.066 |
| pier | 36.95 / 0.4704 | **35.31 / 0.4588** | RMSE −1.6，SSIM −0.012（水色/浅水仍偏亮偏红） |
| village | —（21:15 45.14/0.3456） | **40.11 / 0.3805** | 旧材质 A/B：41.84/0.3726 → 40.11/0.3805 |
| aerial | 47.02 / 0.3342 | **36.13 / 0.2940** | 白板/白席消失，礁石出水；SSIM 受浅水偏亮/植被影响 |
| sunGlitter | 43.16 / 0.4044 | **40.45 / 0.3902** | RMSE −2.7 |
| palms | 42.19 / 0.6283 | **39.68 / 0.6253** | RMSE −2.5 |
| underwater | — | **30.61 / 0.5179** | reef 可见性/材质改善（见 `m2/life.md` 的 under 口径） |

**已知未完成/风险（下一步）**：M1 的树冠/棕榈 alpha-cutout 阴影、heightfield 山影、GroundBounce 贴图/高度 fade、云影统一到非 sampleShadow 材质、水线 split（post）、水色/浅水偏红偏亮；植被 broadleaf 假茎/花与 buildPalmFar、Rocks/Debris 几何；M2 的 ShoreSim 白水（可选）、鱼 mode/材质、鸟落栖/ShadowBlobs、本地灯/夜景/手电、TAAU/GTAO/AirHaze/flare/droplets、完整音频事件、App 外壳/玩家交互。性能从 19:33 的 ~72 fps 降到 beach 48.7 / pier 46 / village 40.7 / aerial 48.7 fps（2560×1267，并行新增逐像素沙/草/FFT 256²/湾礁/村 PBR；后续需优化到 60）。

## 7. M2 Wave 3 报告（2026-12-14 晚，commit `fc7b41c9`）

App 外壳、夜景/局部灯/手电、玩家上船/驾驶、事件音频、鱼行为/材质五个工作包。报告归档
`docs/fidelity/m2/{shell,night,player,audio,fish}.md`；证据在 `tmp/m2/{shell,night,player,audio,fish}/`。
最终 exe **23:12:29 / 3,055,104 B**；白天 16.2h 参考对拍与 `tmp/final` 基线**逐值相同**，
960 默认 `--shot` 与 `TW_SHELL=0`/变更前逐字节相同，确定性 hash 仍为 `1C32BB4B…B243`。

| 报告 | 内容 | 关键结果 |
|---|---|---|
| `m2/shell.md` | keyart start overlay、Building-world splash、HUD（fps/cpu/mode/clock）、F1 控制表、P 拍照、9 tab 面板+声音 tab、页脚、面板/overlay 窗口 bug 修复 | 2560 默认输出与 `tmp/final/beach.bmp` **0/3,243,520 px 差异**；HUD 开销约 0.4% 帧预算；声音 tab Master/Mute 与 M 键双向同步；`TW_SHELL/TW_START/TW_F1/TW_PHOTO/TW_SHELL_SHOT` |
| `m2/night.md` | 星/银河/月盘/月照天空、夜间 key=moon、102 灯光源（81 窗+15 灯+6 船）、nearest 8、窗/船/手电发光、材质 local light、L 键 | 抓取参考 21h 夜景 `refshots/refnight-{beach,pier,village,aerial}.jpg`；对拍 beach 38.23/0.5904、pier 39.10/0.3788、village 18.28/0.5735、aerial 15.21/0.4573；白天指标逐值不变；手电 A/B 沙地 (18,18,19)→(76,57,39)；`TW_NIGHTFILL` 复现参考 bench 冻结读回 |
| `m2/player.md` | 120 boxes/74 cylinders 碰撞、walk/swim/deck/boat 状态机、E 上船/甲板/舵位/上岸/跳海、V helm/chase、W/S/A/D 驾驶、脚步表面 | House A 撞墙停在 (-13.846,-103.661) vs 关碰撞穿屋；码头栏杆 -55.810 停 vs 跌海；`TW_BOARD_TEST` f8 board→f95 helm→f125 chase→f150 helm→f316 ashore；`TW_DRIVE_TEST` 航速 2.10 m/s、跳海 splash；`TW_COLLIDERS=0` 回退；boatHelm 37.28/0.4704、boatFish 71.57/0.2993 |
| `m2/audio.md` | 35/35 事件 WAV（mono 22.05k，28.92 MiB 盘上/23.51 MB load）、16 one-shot + 9 loop、3 beds 保留、水下 LP、脚步声/水花/引擎/鲸歌/鸟/虫/浪 | CSV：step_wood×7→step_sand、splash→swim→submerge→uw_swim→emerge、engine 0.06→0.53/rush/lap/hull_slap、whale_song 0.55 水下/0.0106 水上、crickets 0.28@21h；voice 上限 16（20 强制→overflow 4）；`TW_NOAUDIO` 0/3；2560 on/off 49.1/52.2 fps |
| `m2/fish.md` | 18 种群 mode（bait/mullet jumper/turtle breath/pier pile/whale escort/remora/…）、615 行鳞片/侧线/眼/花纹/虹彩/双路径材质、LOD 4 档+Bayer 交叉淡入 | `fish 62 groups/1996` 与 `fish_check PASS` 不变；under 顶点 113,604→21,432、三角 37,868→7,144；标准 under/underwater/aerial/beach 输出与 22:18 基线**逐字节相同**；`TW_FISHMAT=0/TW_FISHLOD=0` A/B；**bait 群 0 像素已修**（根因：fish 不在 normal-depth prepass，开放水域被 underwater medium 吸收为 0；`buildFishNow` 加 `g_gbuf.camera->addChild(fishNode)` 后 900 尾 bait ball/银鱼群/跃水可见，960 默认 hash `1C32BB4B…` 不变；commit `430d58f7`） |

**M2 剩余（下一轮）**：鸟落栖/ShadowBlobs、鲸鱼 slick 并入海面、尾迹 WakeSim、船玻璃/船灯/clearcoat、ShoreSim 白水可选；面板 6 tab/47 重排；性能从 ~46-50 fps 提到 60（underwater 33 fps / aerial 46；fish 进 prepass 后 under/underwater 约 47-51）；M1 遗留：alpha-cutout/树冠阴影、山影、GroundBounce map、水线 split、浅水/水色偏红、broadleaf 假茎/花、Rocks/Debris；`TW_EYE` 贴近鲸鱼水下崩溃（与音频/鱼无关，待查）。

## 8. M1/M2 Wave 4 报告（2026-12-15 凌晨，commit `17a85e07`；诊断/提示 commit `586fa839`）

后处理补全 + 阴影补全 + 尾迹/船材质 + 生命收尾。报告归档 `docs/fidelity/m2/{post2,shadow,boat,life2}.md`；
证据在 `tmp/m2/{post2,shadow,boat,life2}/`、`tmp/final3/`。最终 exe **00:25:36 / 3,097,088 B**；
960 两次默认 `--shot` 逐字节一致 `FD015EB5…490E`（hash 相对 `1C32BB4B` 变化来自新的默认 FXAA/阴影/尾迹等；
`--shot` 仍不显示 shell/HUD）。

| 报告 | 内容 | 关键结果 |
|---|---|---|
| `m2/post2.md` | 水线 near-plane split（+ `g_underwater` 改用相机处水面高度）、AirHaze 屏幕空间 god rays + 云透射率、LensDroplets、LensFlare.js 模型、MotionBlur 0.5、5-tap FXAA | waterline **70.09/0.5108 → 45.40/0.5664**；上半屏天空/Snell 窗恢复；sunFlare 53.48/0.7650；tLowSun 34.90/0.4435；白天 4 视角改善（见下表）；post 净开销 ~0.2–0.5 fps；开关 `TW_AIRHAZE/TW_DROPLETS/TW_FLARE/TW_MB/TW_FXAA/TW_SHAFTS` |
| `m2/shadow.md` | alpha-cutout 阴影 twin（palm/fern/broadleaf，mask 与材质同构；蕨按参考默认不投影）、canopy proxy（18,331 株/773 tile/101,864 tris）、512² 山影折入 `sampleShadow` | palms ON/OFF RMSE 3.80、village 5.08、tLowSun 0.74、beach 0.01；palm solid-card→alpha top 10.41→3.54；pier hill ON/OFF 0.000；山影 unit 5（village 19）；开关 `TW_ALPHASHADOW/TW_CANOPYPROXY/TW_HILLSHADOW/TW_FERNSHADOW`；960 代价约 4–8% |
| `m2/boat.md` | WakeSim Kelvin 斜率 + 既有 foam/aeration 并入 ocean.frag；boat.frag 重写（涂装/boot stripe/clearcoat/木/金属/玻璃/航行灯/LCD/radar）；接收阴影/云影/局部灯 | 尾迹默认 `TW_WAKE=1`（旧贴片 `=0` 保留）；`TW_WAKE=0/1` 差异 6.86% 像素（航迹）；boatHelm **37.28→34.58**、SSIM 0.4704→0.4714；boatFish **71.57→65.84**、0.2993→0.3098；夜间航行灯/驾驶舱灯可见；`TW_BOATMAT=0` 回退 |
| `m2/life2.md` | ShadowBlobs 单 instanced draw（蟹/岸鸟/沙鸥/低飞鸟）、鸟返航落栖、鲸 escort/remora 鱼验收、AirMotes 现状核对 | blobs A/B 960：beach 47px、沙鸥 788px、岸鸟 885px、蟹 438px；aerial 0px；`# shadow blobs n=48`；鸟 f1590 回到 home；escort 2/18 + remora 1/4，fish 62/1996、`fish_check` PASS；`TW_SHADOWBLOBS=0/TW_NOREST=1`；开销可忽略 |

**最终 2560×1267 对拍（exe 00:25:36；vs `tmp/refstills/ref-*.bgra` / `refnight-*.bgra`）**：

| 视图 | 前基线（23:20 exe） | Wave 4 | 说明 |
|---|---|---|---|
| beach | 23.64 / 0.7501 | **23.19 / 0.7515** | FXAA + 阴影 + 新 post |
| pier | 35.31 / 0.4588 | **34.36 / 0.4625** | boat PBR/wake + post |
| village | 40.11 / 0.3805 | **36.40 / 0.3959** | post/阴影/并行 |
| aerial | 36.13 / 0.2940 | **35.26 / 0.3050** | post/阴影 |
| palms | 39.68 / 0.6253 | **37.13 / 0.6272** | alpha palm 影 + post |
| sunGlitter | 40.45 / 0.3902 | **39.05 / 0.4016** | FXAA/flare/MB |
| tLowSun | 35.31 / 0.4262 | **34.90 / 0.4435** | 山影/水滴（delta −18/−24/−20 仍偏暗） |
| sunFlare | — | **53.48 / 0.7650** | droplets+新 flare；仍偏亮 +27R |
| waterline | 70.09 / 0.5108 | **45.40 / 0.5664** | near-plane split；剩余为 ocean 掠射/波相位 |
| night beach/pier/village/aerial | 38.23/0.5904、39.10/0.3788、18.28/0.5735、15.21/0.4573 | **37.29/0.5976、37.89/0.4044、17.81/0.5940、14.94/0.4657** | 夜也随 FXAA/阴影/水滴改善 |
| boatHelm / boatFish | 37.28/0.4704、71.57/0.2993 | **34.58/0.4714、65.84/0.3098** | 缺钓鱼竿/游戏层（M3）故 boatFish 仍高 |
| `-Shot under` | 40.56/0.4576 | **40.85/0.4577** | 无回归 |

**性能（诚实记录）**：2560×1267 当前 avg ~35–42 fps（`tmp/final3/*.log`；机器上同时有其它任务的 node 进程占用 CPU/GPU），
`TW_PROF=1`：`osg-render` 22.2 ms（Wave 4 前 18–19 ms）+ pre CPU ~5–6 ms（FFT 3.0、surf/life 1.8）；
`osg-render` 在 640/960/2560 与 AO/bloom/shadow/MSAA 开关下都近似常数（~15–20 ms），`TW_VSYNC=0`/单缓冲/不开
vsync 均不改变 → 固定渲染/交换开销 + 外部负载，而不是逐像素/几何量；阴影隔离代价 ~4–8%、post ~0.5 fps。
**60 fps 未达成**；下一步需要把 `renderingTraversals` 的固定开销（camera/pass 数、OSG state/draw 提交、swap）与场景 pass 逐项剥离，
并在安静环境复测。`TW_PROF`/`TW_VSYNC`/`TW_NODB` 已入库（`586fa839`）。

**Wave 4 后仍未完成**：TAAU（FXAA 仅部分替代）、AirHaze 3D 体积 march/temporal、MotionBlur velocity MRT/tile max、山影/冠层 proxy 轻微过暗、
草甸低角度自阴影、AirMotes 逐粒子遮挡；M1：Rocks/Debris 几何（沙滩浮木/石块）、broadleaf 假茎/花/叶柄、浅水/水色偏红（pier +23.6R 仍在）、ShoreSim 白水可选；
M2：面板 6 tab/47 重排（当前保留中文 9-tab 扩展）、鲸鱼 slick 仍为平贴片、boatFish 的 SSR 反射橙斑、`TW_EYE` 贴近鲸鱼的水下崩溃（当前相机未复现）；
性能 60 fps。

## 9. M1/M2 Wave 5 报告（2026-12-15 凌晨，commit `e325e923`；性能诊断 `63a96436`）

TAA（默认 `TW_TAA=1`，`TW_TAA=0` 逐字节回退 Wave 4 FXAA 链）+ 水色/折射/SSR 修复 + 岩石/杂物 + broadleaf/palm far LOD + 地形 mask 修复。
报告归档 `docs/fidelity/m2/{taa,water,rocks,broadleaf}.md`；证据 `tmp/m2/{taa,water,rocks,broadleaf}/`、`tmp/final4/`。
最终 exe **01:24:15 / 3,270,656 B**；960 默认 `--shot` 两次 hash 一致 `7D85CE92…DDA56`；`TW_TAA=1` 两次一致 `D3B45B89…`。

| 报告 | 内容 | 关键结果 |
|---|---|---|
| `m2/taa.md` | native TAA 在 final 后：Halton(2,3)×4 相 0.5px jitter、depth 反投影 + 上帧无 jitter VP、3×3 variance clip σ=2、速度/clamp 降权、history 0.96、ping-pong、display dither；jitter 在 shadow cascades 后/updatePostSun 与 prepass 前；snapshot 挂 present 相机 | SSIM 8/8 静态机位改善（beach 0.7471→0.7667、pier 0.4571→0.4694、village 0.3835→0.3935、aerial 0.3227→0.3506、palms 0.6128→0.6192、sunGlitter 0.3993→0.4073、waterline 0.5657→0.5757、sunFlare 0.7650→0.7665）；RMSE 6 改善/2 个 +0.1；walker/drive 序列确定、无重影；薄/快飞鸟略淡（无 velocity）；osg-render +0.57ms；**真正 TAAU 未做**（`TW_RENDERSCALE=0.75` 只在输出分辨率 history） |
| `m2/water.md` | **`ocean.frag sceneViewZ()` 符号 bug**：返回负 z_view 而调用方当正值 → 折射 `valid` 恒假、pathLen=0、SSR/Snell `hasObj` 反；修 valid/pathLen（3D 距离）；按参考 `UnderwaterLighting` 在折射采样点补沉下光衰减（0.78 sun/0.22 amb）；`OCEAN_BEDCOVER=0.4` 海草/暗礁统计替身（terrain 逐像素 seabed path 仍缺） | pier **34.36/0.4625 → 31.66/0.4729**，delta R **+23.6 → +15.9**；beach 22.70/0.7733；aerial 32.66/0.3671；waterline 45.17/0.5760；boatHelm 31.66/0.5139；boatFish 62.89/0.3498；under 40.71/0.4655；`TW_NOREEF`/`TW_NOSHORESIM`/`TW_SSR=0` A/B；shoreSim 保持默认保守（无白席） |
| `m2/rocks.md` | 366 岩石（4 形状×2 LOD，71,760 tris，1 draw；stack/shore/talus/outcrop/bay-end/seabed）+ 71 碰撞柱；768 杂物（浮木 70/根球/枯枝、椰子 86、椰壳 45、棕榈叶 46、贝壳珊瑚、wrack 420、海藻 32、湾石 69；59,360 tris）；480 卵石；全进 casters、接收阴影/山影/云/局部灯 | beach 88/453/176 px（rocks/debris/pebbles @1280）；village debris 21,760 px 2.69%；swashAbove 6,241 px 0.77%；`TW_ROCKS/TW_DEBRIS/TW_PEBBLES=0`；新增 ~0–1ms、fps 不回归；debris 使 village RMSE +0.88/SSIM −0.009（位置无法逐件对齐，但内容从无到有）、palms +0.52/−0.009 |
| `m2/broadleaf.md` | 参考 banana（4 假茎/撕裂叶/死叶）、monstera（裂叶孔/叶柄）、elephant ear、heliconia 红苞、strelitzia 花（`broadleaf.inc` + `palm.frag`）；BROAD 85-105 / BANANA 100-120 fade；`buildPalmFar` 231 株 70 tile 48,048 tris（near/far 112-128m dither）；`vegPlantDeform` 风；树皮 hd 法线；`shadow_alpha` 同步新 mask/风 | vegetation tris 501,048（旧 509,836，未增）；`TW_BROADLEAF=0` 旧条带逐字节；aerial RMSE −1.2/SSIM +0.0065（far LOD）；palms/village/beach 中性；`TW_PALMFAR=0`/`TW_PALMWIND=0`；fps 零成本 |
| 地形 mask（lead，来自 rocks 发现） | `tw_gen_terrain.h` 的 rock plane `jsRound(rock)`（0..1）→ `*255`（原来 `MASK_ROCK≈0`）；`createTerrain()` 的 mask 用 local x 而平面是参考坐标（`islandHeight` 已镜像）→ 改用 `twWorldX(x)`；重烘 terrain cache（rock plane 0..210） | 山上的土路与 rock splat 回到参考位置；village 出现参考同位置的登山小径（RMSE 略升 36.40→38.03，SSIM 0.3959→0.3969）；aerial/beach 受益于 rock/沙带 |

**最终 2560×1267 对拍（exe 01:24:15；默认 TAA on、bedcover 0.4；vs `tmp/refstills` / `refnight`）**：

| 视图 | Wave 4（00:25:36） | Wave 5 | 备注 |
|---|---|---|---|
| beach | 23.19 / 0.7515 | **22.70 / 0.7733** | TAA + rock/debris + 水色 |
| pier | 34.36 / 0.4625 | **31.66 / 0.4729** | 折射/SSR/sink 修复；ΔR +15.9 |
| village | 36.40 / 0.3959 | **38.03 / 0.3969** | SSIM 升、RMSE 因小径/杂物/TAA 变差 |
| aerial | 35.26 / 0.3050 | **32.66 / 0.3671** | 水色 + TAA + far LOD；G −17 偏暗 |
| palms | 37.13 / 0.6272 | **36.44 / 0.6239** | broadleaf/far LOD/风 |
| sunGlitter | 39.05 / 0.4016 | **40.02 / 0.4072** | RMSE +0.97、SSIM +0.006（SSR 复活/并行） |
| tLowSun | 34.90 / 0.4435 | **35.57 / 0.4470** | delta −21/−26/−22 更暗（cover/阴影） |
| sunFlare | 53.48 / 0.7650 | **53.38 / 0.7665** | 仍 +27R |
| waterline | 45.40 / 0.5664 | **45.17 / 0.5760** | TAA 贡献 SSIM |
| swashAbove / swashFilm | 38.76/0.4499 / 21.56/0.7071 | **39.30/0.4911 / 22.80/0.7254** | debris/水色/TAA；RMSE 小升 |
| night beach/pier/village/aerial | 37.29/0.5976、37.89/0.4044、17.81/0.5940、14.94/0.4657 | **37.36/0.6010、37.61/0.4173、18.01/0.5934、14.12/0.5115** | 夜整体更好 |
| boatHelm / boatFish | 34.58/0.4714、65.84/0.3098 | **31.66/0.5139、62.89/0.3498** | 水色/折射修复带动 |
| `-Shot under` | 40.85/0.4577 | **40.71/0.4655** | 无回归 |

**性能诊断（`63a96436` 的 `TW_SKIPCAMS`/`TW_SKIPMAIN`，2560 beach，安静机器）**：
全场景 render **22.6ms** + pre CPU **5.6ms** → avg ~35–40fps / steady ~44；mask 掉所有辅助相机（只 main+swap）**16.3ms**；
连 main 也 mask（只 swap/display）**13.5ms**（ocean+sky 时 11.7ms）；GPU util 仅 4–35%、SM 1665MHz。
→ `renderingTraversals` 有 **~12–13.5ms 与画面内容无关的固定遍历/交换/显示开销**（640/960/2560 相同；`TW_VSYNC=0`/单缓冲不改变），
main pass 加 ~4.6ms、aux cameras（shadow/post/boat/hull）加 ~4.7ms、pre CPU ~5.5ms（FFT 3.0、surf/life 1.8）。
空帧上限 ~55–60fps，因此 **60fps 需要把场景工作压进 vsync 预算且解决固定开销**；本轮未达成，仍列为下一轮 P0。

**Wave 5 后仍未完成**：真正 TAAU（低分辨率渲染+上采样；需把 resolve 移到 beauty 后并重标定 bloom/meter）、AirHaze 3D march/temporal、
MotionBlur velocity MRT/tile max、terrain 逐像素 seabed seagrass/rubble path（补后 `OCEAN_BEDCOVER=0`）、山影/冠层 proxy 略过暗、草甸低角度自阴影、
AirMotes 逐粒子遮挡；M1：岩石湿区偏黑、PebbleField 相机跟随场（当前静态 wrack 带）、岩岸卵石、`-View swashAbove` 参考前景是 Props 冲浪板+桨（未做）；
M2：面板 6 tab/47 重排（保留中文 9-tab 扩展）、鲸鱼 slick 平贴片、boatFish 的 SSR 橙斑、`TW_EYE` 贴近鲸鱼水下崩溃（未复现）、
TAA 对薄/快移动物的稀释；**60fps**。M3 游戏层继续不做。

## 10. M1/M2 Wave 6 性能与 60fps 达标路径（2026-12-15 02:08，commit `0e9efe53`）

报告归档 `docs/fidelity/m2/perf.md`；证据 `tmp/perf4/`、`tmp/final5/`。最终 exe **02:08:23 / 3,271,680 B**；
960 默认两次 hash 一致 `F5DFF8B6…04AD`（无 shader/link 错误）。

**根因链**（`TW_PROF` + 新诊断）：① **OpenMP 忙等**：vcomp 默认 worker 自旋，渲染时 1700% CPU、抢主线程 →
`OMP_WAIT_POLICY=PASSIVE`（进程启动前，main 开头 re-exec 自己一次）使 render 23.3→18.3ms、+6–9fps；
② **FFT CPU+上传 ~8ms/帧**：`TW_FFT_FREEZE` 下 fft 4.3→0.14、render 11.5→7.5；默认 **FFT 每 3 帧**（20Hz；capture frame 120 整除 3 → 静帧不变），
`TW_FFT_EVERY=1/2/3`；2560 avg 49.3(every2)→61.8(every3)；③ **相机固定成本**：`TW_RMCAMS=1` 从图里**移除** 24 个 aux camera
（`TW_SKIPCAMS` 只 mask 无效）后 render 16.2→9.1ms，每相机 ~0.3ms；ocean 片元是另一大项（`TW_HIDE=ocean` → 1.55ms；
frozen-FFT ocean 随像素 640 1.77/960 2.62/1280 3.51/2560 7.49ms；MSAA 无影响）；④ **TAAU-like**：默认 **renderScale 0.8**
（2560→2048×1014，最终在输出分辨率 TAA 重建；`TW_RENDERSCALE=1` 原生）— 既省 ~2.9ms 又更接近参考（TAAU 柔化）：
**18/18 视图 SSIM 改善、16/18 RMSE 改善**；⑤ **vsync**：OSG 只在 traits->vsync=true 时才调 `wglSwapIntervalEXT`；现改为
realize 后 `makeCurrent(); setSyncToVBlank()`，**默认关**（`TW_VSYNC=1` 恢复；本机 vsync 等待 +4–5ms → avg 46.4/EMA 60.0）。

**默认 2560×1267 结果**（vsync off；122 帧含 warm-up 平均 / 末尾 EMA）：
beach **60.5 / 89.2**（render 12.8 + pre 3.2ms）、pier 59.5/86.1、palms 62.1/91.4、sunFlare 68.5/110.0、boatHelm 59.3/88.1、
village 55.3/79.7、boatFish 51.4/71.5、aerial 48.9/65.4、night beach 55.6/81.1；
waterline 33.7/85.1、under 34.9/97.1（avg 被首帧 underwater/水滴 shader 编译拖低，稳态 EMA 85–97）。GPU 仅 4–45%。

**Wave 6 静态对拍（默认 0.8+TAA，vs Wave5 1.0+TAA）**：

| 视图 | Wave5 | Wave6 | | 视图 | Wave5 | Wave6 |
|---|---|---|---|---|---|---|
| beach | 22.70/0.7733 | **22.51/0.8085** | | palms | 36.44/0.6239 | **33.82/0.6477** |
| pier | 31.66/0.4729 | **30.85/0.5041** | | sunGlitter | 40.02/0.4072 | **37.63/0.4553** |
| village | 38.03/0.3969 | **33.49/0.4434** | | tLowSun | 35.57/0.4470 | **34.78/0.5008** |
| aerial | 32.66/0.3671 | **30.85/0.4116** | | sunFlare | 53.38/0.7665 | **53.20/0.8266** |
| waterline | 45.17/0.5760 | **44.50/0.6150** | | swashAbove | 39.30/0.4911 | **37.14/0.5317** |
| swashFilm | 22.80/0.7254 | **21.86/0.7849** | | boatHelm | 31.66/0.5139 | **31.32/0.5272** |
| night beach/pier | 37.36/0.6010、37.61/0.4173 | **36.82/0.6462、36.78/0.4743** | | night village/aerial | 18.01/0.5934、14.12/0.5115 | **17.61/0.6398、13.93/0.5440** |
| boatFish | 62.89/0.3498 | **63.04/0.3531** | | `-Shot under` | 40.71/0.4655 | **40.46/0.4964** |

**60fps 验收口径**：默认（vsync off）beach/pier/palms/sunFlare/boatHelm 的 **122 帧 avg 59–68fps、EMA 80–110**；
village/aerial/boatFish avg 49–55（warm-up 占比高），EMA 65–80；waterline/under 的 avg 被首帧编译拖低但 EMA 85/97。
`TW_VSYNC=1` 在本机受 present 等待限制为 avg 46（环境/DWM 路径；非 GPU/CPU bound）。

**仍可优化/未完成**：真正低分辨率 history 的 TAAU（当前是 renderScale 0.8 + 输出分辨率 TAA，TAAU-like）、
24 个 aux camera 的裁剪（bloom 9→5 约 −1.2ms）、把 underwater/水滴 shader 预热到加载阶段以抬高 waterline/under 的 avg、
默认 vsync off 的撕裂取舍（`TW_VSYNC=1` 回退）、FFT 每 3 帧的运动序列对比（未做；浪周期 2–8s，静态帧不变）。
其余 Wave5 遗留（terrain 逐像素 seabed / `OCEAN_BEDCOVER=0`、AirHaze 3D、MB velocity、面板、鲸鱼 slick、`boatFish` 橙斑等）不变。

## 11. M1/M2 Wave 7：逐像素海床 + 参考吸收；杂物/湿岩/鲸 slick；真 TAAU 选项 + fish 预热（2026-12-15 02:51，commit `a8254ff2`）

报告归档 `docs/fidelity/m2/{seabed,polish,taa2}.md`；证据 `tmp/m2/{seabed,polish,taa2}/`、`tmp/final6/`。
最终 exe **02:51:48 / 3,310,080 B**；960 默认两次 hash 一致 `554E47C7…1962`；无 shader/link 错误。

| 包 | 内容 | 结果 |
|---|---|---|
| `seabed` | terrain.frag 逐像素参考 seabed（bed sand/seagrass 叶纹/珊瑚碎石/reef flat/湿沙；cache 的 seagrass/rubble 掩膜 → RG8 纹理绑 terrain unit 28）；`OCEAN_BEDCOVER 0.4→0.0`；**修 `waterAbsorption` 每帧覆盖**（原 R 0.22，参考 0.42/0.075/0.035）；浅滩 bed 校准调暗 | pier **30.85/0.5041 → 29.51/0.5051**（ΔR +16.7→+9.1）；aerial **30.85/0.4116 → 29.11/0.4146**（ΔG −15.8→−12.5）；waterline 44.50/0.6150 → **46.30/0.6155**（RMSE 变差 1.8）；`-Shot under` 40.46/0.4964 → **36.00/0.5089**；beach 22.44/0.8062；swashAbove 36.88/0.5289；tLowSun 34.97/0.5042。`TW_SEABED=0` 回退 |
| `polish` | swashAbove Props（倒扣窄板/艇壳×3、桨、拖网圈、浮球；参考像素反投；`TW_PROPS_EXTRA=0`）；4m cell 相机跟随 PebbleField（`TW_PEBBLEFIELD=0` 静态 480）；湿岩/潮线 foam（`TW_WETROCK=0`）；鲸 slick 9×7 网格+撕边/Fresnel/泡沫（`TW_WHALESLICK=0`） | swashAbove full 37.32→**36.70**、fg 30.30→28.16；beach/palms 指标噪声级（+0.05/−0.0008）；湿岩 cove 760px；鲸 slick 31,577px/3.90%；boatFish 橙斑在 Wave6 已消失（无改动） |
| `taa2` | 真 TAAU：final/TAA/history 在 2048×1014 + Lanczos-2 4×4+dering 上采样（`TW_TAAU=1`）；bloom 9→7/5（`TW_BLOOMLEVELS`）；**fish bake 预热**（waterline/under avg 低是 fish 延迟 bake ~1.4s 落在首帧，不是 shader 编译；`TW_NOPREWARM=1`） | TAAU 10 机位 A/B：RMSE 7 好/3 差、SSIM 3 好/7 差（village +0.74/−0.008）→ **默认 0**；bloom 7 级只省 0.22ms 且指标超容差 → 默认 9；预热：2560 avg under 34.9→**57.8**、waterline 33.7→**54.3**，输出逐字节不变 |

**最终 2560 对拍（exe 02:51:48，默认 rs0.8+TAA+FFT/3+vsync off）** vs Wave6：

| 视图 | Wave6 | **Wave7** | | 视图 | Wave6 | **Wave7** |
|---|---|---|---|---|---|---|
| beach | 22.51/0.8085 | **22.44/0.8062** | | pier | 30.85/0.5041 | **29.51/0.5051** |
| village | 33.49/0.4434 | **33.53/0.4426** | | aerial | 30.85/0.4116 | **29.11/0.4146** |
| palms | 33.82/0.6477 | 33.83/0.6467 | | sunGlitter | 37.63/0.4553 | **37.43/0.4551** |
| tLowSun | 34.78/0.5008 | **34.97/0.5042** | | sunFlare | 53.20/0.8266 | 53.20/0.8266 |
| waterline | 44.50/0.6150 | 46.30/0.6155 | | swashAbove | 37.14/0.5317 | **36.88/0.5289** |
| swashFilm | 21.86/0.7849 | 21.88/0.7845 | | boatHelm | 31.32/0.5272 | 31.87/0.5241 |
| boatFish | 63.04/0.3531 | **62.61/0.3523** | | under | 40.46/0.4964 | **36.00/0.5089** |
| night beach/pier | 36.82/0.6462、36.78/0.4743 | 36.85/0.6460、36.85/0.4778 | | night village/aerial | 17.61/0.6398、13.93/0.5440 | 17.61/0.6394、14.08/0.5449 |

**fps（2560，默认 vsync off；122 帧 avg / 末尾 EMA）**：beach **60.7**/90、pier 59.5/86、palms 61.4/90、
sunFlare 65.0/110、boatHelm 59.7/88、under 58.1/97、night beach 56.6/81、waterline 54.3/85、village 54.3/76、
swashAbove 52.6/82、sunGlitter 51.9/85、boatFish 51.7/72、aerial 48.8/65、tLowSun 47.5/65。
（Wave6 的 waterline/under avg 33–35 已由 fish 预热解决。）

**未完成/风险**：① pier/waterline 0.3–1.5 m 前景暗斑来自参考 `Reef.js` back-reef seagrass meadow 3D 几何，terrain 掩膜在那里按参考就是 0（port `reef.inc` BAKE_BAY 渲染大块绿礁石）→ 下一轮 reef owner；② aerial/tLowSun 深水 in-scatter 仍偏暗（aerial 中湾亮沙点 ref(72,175,157) vs port(55,125,125)、深水 ref(89,171,148) vs (74,146,147)；tLowSun fg ref(49,72,64) vs port(20,33,32)），涉及 ocean `sandK`/waterDeep/低太阳曝光；③ TAAU 默认 0（可 `TW_TAAU=1`；village SSIM 差）；④ 24 aux cameras/bloom 9 未裁（相机固定成本 ~7ms；bloom 裁剪收益 0.22ms 不值）；⑤ 面板 6 tab/47、`TW_EYE` 鲸鱼近距离崩溃（未复现）、M3 游戏层；⑥ 湿岩/pebble 指标噪声级，Props 为近似；鲸 slick 仍是贴片。

## 12. Wave 8：低太阳/逆光 bench 曝光校准（2026-12-15 03:23，commit `82600130`）

报告 `docs/fidelity/m2/ev.md`；证据 `tmp/final7/`、`tmp/perf6/`。最终 exe **03:23:41 / 3,311,616 B**；960 默认两次 hash 仍 `554E47C7…1962`；beach 2560 与 Wave7 逐字节相同；无 shader/link 错误。

Wave7 的 tLowSun 34.97/0.5042（Δ −22/−25/−21）、sunset 12.20/0.8235、swashFilm 21.88/0.7845（Δ −6/−12/−21）、swashAbove 36.88/0.5289 在固定 1.0 曝光下整体偏暗；`TW_EV` 扫描证明参考低太阳/逆光帧比固定曝光亮 0.4–0.7 EV（tLowSun EV0 34.97/0.5042、+0.7 28.61/0.5495；swashFilm +0.4 17.50/0.7925；swashAbove +0.25 34.54/0.5355；sunset +0.4 11.76/0.8364；sunsetWest +0.4 31.88/0.7176、+0.63 34.38 过亮），而自动/瞬时曝光（`TW_ADAPT=1/0`）在 tLowSun 过亮 +27~+31、beach 过暗 −25~−34 → 参考 still 也不是自动曝光。

实现（`tidewater_main.cpp`，仅 bench：`TW_ADAPT=2`/`adaptShot`，`twUpdateExposure` 后设 `u_ev`）：`low` TOD 分段锚点（≤17.6h 升到 +0.65；18.05h +0.40；18.35h +0.38；18.8h 前归零）+ 太阳朝向项（+0.40，16.2h 本机 fwd·sun≈−0.3 未触发）+ view 项（swashFilm/E +0.40、swashAbove +0.25）；`TW_EV_BENCH=0` 关闭；`TW_EV` 可叠加；frame 120 打 `benchEV` 日志。

| 视图 | Wave7 | **Wave8** |
|---|---|---|
| tLowSun | 34.97/0.5042 | **28.78/0.5491** |
| sunset | 12.20/0.8235 | **11.78/0.8379** |
| sunsetWest | — | **31.88/0.7176** |
| swashFilm | 21.88/0.7845 | **17.50/0.7925** |
| swashAbove | 36.88/0.5289 | **34.54/0.5355** |
| beach（不受影响） | 22.44/0.8062 | 22.44/0.8062（逐字节相同） |

其余机位不变（beach 2560 逐字节相同、960 hash 相同）；beach 61.4 avg fps；无渲染成本。备注：这是参考 still 的曝光匹配（bench-only），不是物理光照改动；port 低太阳光照本身仍偏暗；swashFilm/swashAbove 的 view 项按参考机位名标定（同 TOD 16.2 但参考曝光比 beach 高 0.25–0.4 EV）；`TW_EV_BENCH=0` 可完全回退。

## 13. Wave 9：reef back-reef 草甸 + sandK/medium 参考化 + 整包验收（2026-12-15 03:50，commit `cd794554`；QA 报告 `docs/fidelity/m2/acceptance.md`）

**QA 结论：可交付（不阻塞）**。冻结 exe **03:50:31 / 3,323,392 B / sha256 `862B41E2…AD106`**；无 crash/GL 错误/shader 失败；**20/20 参考机位 0 回归**（0 超阈值改善、全部容差内）；断言 **37/37 PASS**；fish_check PASS；board/drive/MKEY/LKEY/TKEY/PANELKEY 全通；960 默认两次 hash `C24A457E…998AE`；`TW_FFT_EVERY=1/2`、`TW_VSYNC=1`、`TW_EV_BENCH=0` 与默认逐字节相同；`TW_TAA=0/RENDERSCALE=1/TAAU=1/BLOOMLEVELS=7` 按预期改变且无异常。

**Wave 9 改动**：① **reef back-reef 草甸**（`gen/tw_gen_reef.h` + `reef.frag`：pier 前景 x65–92.5/z1.5–17.5、2.2–2.9m 深的散浅暗绿褐草甸 + 小 patch head，surface-21，+17,210 tris；`TW_REEFMEADOW=0`；WIP 曾把 waterline 下半水下铺黑 → 46.30→49.01/0.5588，已删 waterline 区并收敛回 46.30/0.6155；pier 29.51→**29.32/0.5052**、fg RMSE 28.06→27.82）；② **water in-scatter/medium**（`ocean.frag`/`tunables`/main 6 行）：`twShoreSurfMedium` 用 `exposure*1.4` 而参考 `ShoreWaves.js:501` 用原 exposure → port medium 强 1.4x，故参考等效 `sandK=0.71`（原 0.45）；`TW_INSCATTER=1.0`；`waterScattering` 保持旧值 `(0.010,0.017,0.026)`（参考值只影响 under 36.00→36.15）；`TW_SANDK/TW_INSCATTER/TW_TURBIDITY` 运行时开关；吸收参考值未动；③ **F1 控制表**缩短 4 条文案 + 键帽列 74→64px（960 无 “…” 截断）。

**最终 20 机位（2560×1267，冻结 exe）**：beach **22.43/0.8065**、pier **29.32/0.5052**、village **33.53/0.4426**、aerial **28.91/0.4156**、palms **33.81/0.6466**、sunGlitter **37.43/0.4551**、tLowSun **28.85/0.5491**、sunFlare **53.20/0.8266**、waterline **46.30/0.6155**、swashAbove **34.35/0.5362**、swashFilm **17.50/0.7925**、sunset **11.79/0.8379**、sunsetWest **31.89/0.7175**、boatHelm **31.87/0.5241**、boatFish **62.61/0.3523**、under **36.00/0.5089**、night **36.82/0.6460、36.75/0.4766、17.61/0.6394、13.85/0.5426**。night-aerial SSIM −0.0023、night-pier −0.0012 是 sandK 0.71 的月光代价（sandK 0.45 可回 0.5458 但 aerial 29.13/pier 29.51）；在明显变差阈值（>0.01 SSIM）内。

**fps（默认 vsync off；avg / EMA）**：beach **60.08/89.59**、pier 57.03/86.98、palms 58.75/92.66、sunFlare 59.17/89.14、boatHelm 59.90/89.59、swashFilm 68.20/106.78、sunset 60.39/87.56、sunsetWest 56.28/76.71、waterline 53.89/87.30、under 57.82/93.44、swashAbove 52.72/75.16、village 53.86/75.30、sunGlitter 51.02/71.66、night-beach 55.73/77.41、night-pier 55.11/77.80、night-village 51.13/70.46、**tLowSun 46.42/61.95、aerial 47.90/64.54、boatFish 51.05/71.12、night-aerial 44.57/57.52**；`TW_VSYNC=1` beach 46.12/59.95、pier 45.58/59.95；`TW_PROF` beach 16.5ms（pre .055+fft 1.60+surf/life 1.25+shadow .27+osg-render 13.09+post .008）；`TW_NOPREWARM=1` waterline avg 33.8/EMA 85.6、under 35.1/95.5（输出 hash 逐字节相同）；960 beach/pier/under 72.8/72.3/64.4 avg；768 72.3/65.5。**全机位 60fps 未达成**（主视觉 avg≈60/EMA≈90 口径成立；重负载 tLowSun/aerial/boatFish/night-aerial avg 44–51，EMA 57–71）。

**验收缺口/风险（QA R1–R8）**：R1 `title overlay missing`（已退役/keyart 替代，预期）；R2 waterline 结构口径（port split vs 参考水面之上；非回归）；R3 面板 139 控件/9 tab（未对齐参考 6/47）；R4 60fps 未全量；R5 非致命 `invalid primitiveset`（fish 段，under/waterline/drive 日志，Wave3 起已知）；R6 TAAU 默认 0、GTAO=beauty AO、AirHaze 屏幕空间、MB 无 velocity、sunFlare +27R、tLowSun ΔG −8.5、boatFish 缺 M3 钓竿、`TW_EYE` 鲸鱼崩溃未复现；R7 归档 `tmp/final6` 混中间/最终批次（`fin-*`/`final7` 才复现 docs 值，不阻塞）；R8 视频未编码（`TW_SEQ`+ffmpeg 可补）。

**M0–M2 完成度（QA 评估）**：M0 9/9；M1 ≈90%；M2 系统与氛围 ≈85–90%（N1–N5/N8/N9 完整、N6 无 HRTF、N7 核心可用、面板未对齐）；M3 明确不做；60fps 单列 🟡（主视觉达成/全机位未达）。

## 14. Wave 9 后：交付媒体与 TAAU/分辨率扫描（2026-12-15 04:20–04:40，未改默认 exe）

冻结 exe 保持 **03:50:31 / 3,323,392 B / sha 862B41E2…AD106**（QA 验收对象不变；960 默认 hash 仍 `C24A457E…`）。

**示范视频**（1280×720、60 fps、默认 rs0.8 + TAA + FFT/3 + OMP passive；`TW_SEQ` 序列帧 + `ffmpeg` H.264 crf18；`docs/fidelity/media/`）：
- `beach_walk_5s.mp4`：`TW_KEYS=w:0-600;TW_SEQ=300;TW_SEQ_EVERY=1;TW_SEQ_START=120`，从码头栈道走向沙滩（5 s；2.5 MB）。
- `boat_wake_6s.mp4`：`TW_BOAT_PATH=sea;TW_BOAT_SKIP=6;TW_BOATCAM=17,12,6;TW_SEQ=360;TW_SEQ_EVERY=1;TW_SEQ_START=120`，追尾看船 + WakeSim 尾迹 + 礁/草甸水下（6 s；4.0 MB）。
复现：`tools/shot.ps1 -Out tmp/final8/walk/walk -Res 1280x720 -ExtraEnv "<上述>" -NoPng` → `ffmpeg -framerate 60 -i walk.bmp_%d.bmp -c:v libx264 -pix_fmt yuv420p -crf 18 -movflags +faststart out.mp4`。

**TAAU / 渲染比例扫描**（同 exe，env-only；未改默认，因都不如 0.8+TAA）：
| 配置 | beach | village | aerial | tLowSun | fps (beach/village/aerial/tLowSun) |
|---|---|---|---|---|---|
| 默认 0.8 + TAA | **22.43/0.8065** | **33.53/0.4426** | **28.91/0.4156** | **28.85/0.5491** | 60.1 / 53.9 / 47.9 / 46.4 |
| 0.75 + TAAU=1 | 22.31/0.8031 | 34.61/0.4305 | 29.01/0.4134 | 28.85/0.5447 | 62.8 / 58.1 / 52.6 / 51.2 |
| 0.70 + TAAU=1 | 22.36/0.7995 | 35.07/0.4252 | 29.05/0.4061 | 28.90/0.5310 | 67.8 / 61.8 / 56.0 / 54.4 |
| 0.75 + TAA=0 | 22.41/0.8062 | 33.67/0.4407 | 28.97/0.4145 | 29.02/0.5453 | 64.4 / 57.1 / 51.4 / 50.3 |
| 0.70 + TAA=0 | 22.44/0.8042 | 33.68/0.4391 | 28.88/0.4114 | 29.03/0.5353 | 66.7 / 60.8 / 54.6 / 53.5 |

结论：把 renderScale 降到 0.75/0.70 或启用真 TAAU 仍不能让重负载机位（tLowSun/aerial）avg 到 60（最多 51–55），且 village/aerial/tLowSun 的 SSIM 下降 0.003–0.012；**保持默认 0.8+TAA**。全机位 60fps 需更结构性的优化（重负载机位主要是 fill：ocean/terrain/veg/overdraw + 24 aux camera 固定成本），非本轮 env 可解；以 QA 口径交付（主视觉 avg≈60/EMA≈90，重负载 avg 44–51/EMA 57–72 已披露）。
**非致命日志**：`title overlay missing`（已退役/keyart 替代，预期）与 `Warning: invalid primitiveset ...`（仅出现在 `audio: stopped` 之后的退出路径，出现在 under/waterline/drive 等日志；非渲染帧中，QA 记 R5；不影响画面/断言）。

## 15. Wave 10：半分辨率 scene copy（参考 RefractionPass 0.5）— 重负载 +6–8 fps、0 回归（2026-12-15 04:24，commit `514dbf83`；QA §15 addendum）

**最终交付 exe：04:24:31 / 3,324,928 B / sha256 `50292001…B58274`**；960 默认两次 hash `5161CC56…251E01`；`TW_COPYSCALE=1` → `C24A457E…`（=Wave9 逐字节）；无 shader/link 错误。QA 结论：**可交付（不阻塞）**；20/20 机位 0 回归、37/37 断言 PASS、board/drive 一致、无 crash/GL error。

**诊断（tLowSun 2560，base render 17.89ms / avg 46.25；`TW_RMGROUPS` 移除组）**：SceneCopy **−4.42ms**（avg 58.6）、NormalDepth −2.08、ShadowPass(3) −1.35、Final+Post(2) −1.05、Beauty −1.0、TAA(2) −0.73、Bloom(9) −0.68、Haze+CloudT −0.52、ShoreSim(2) −0.51、Meter −0.30；`TW_RMCAMS`(24) → 8.97ms / 79.9。→ scene copy（全分辨重绘 opaque 场景，只被 ocean.frag 折射/SSR 消费）是最大单项；参考 `App.js:229` 即 `RefractionPass scale: 0.5`。

**改动**：`scene_copy.inc` 默认 0.5（2560→1024×507 RGBA16F+depth；`TW_COPYSCALE=1` 回全分辨；矩阵不变、UV 归一化、深度反投影不受影响）；`tidewater_main.cpp` 增 `TW_RMGROUPS` 诊断（env-gated）。

**QA Wave 10 结果**：对拍 20/20 容差内、0 回归 vs Wave9：aerial 28.91→**28.84/0.4158**、tLowSun 28.85→**28.83/0.5487**、swashFilm 17.50→**17.49/0.7936**、night-beach 36.82→**36.79**、night-aerial 13.85→**13.81**、pier SSIM 0.5054、boatHelm SSIM 0.5242、beach 22.43/0.8066；waterline 46.30/0.6155、under 36.00/0.5089、village/palms/sunGlitter/sunFlare/sunset/sunsetWest/boatFish/night-village 持平。fps（默认 vsync off，avg/EMA）：beach 60.03/**100.97**、pier **64.55**/99.52、village **63.08**/99.09、palms **68.14**/107.79、sunFlare **67.23**/107.05、sunset **65.92**/100.45、sunsetWest **62.31**/99.37、under **61.03**/100.69、boatHelm **64.83**/99.92、night-beach **61.16**/94.68、night-pier **60.07**/91.42、waterline 59.44/98.21、sunGlitter 58.04、swashAbove 57.14、boatFish 57.94/86.65、night-village 59.03/93.00、aerial **54.26**/75.79、tLowSun **54.02**/75.46、night-aerial **49.51**/68.36；**19/20 avg 提升（+3.2..+9.4）、20/20 EMA 提升（+2.8..+23.8）、avg≥60 由 3/20→12/20，EMA 20/20 ≥68.4**。`TW_VSYNC=1` 仍 ~46 avg。

**未完成/风险（同 QA R1–R8 + Wave10）**：全机位 avg≥60 未达（<60 的 8 个：night-aerial 49.5、tLowSun 54.0、aerial 54.3、swashAbove 57.1、boatFish 57.9、sunGlitter 58.0、night-village 59.0、waterline 59.4；EMA 均 ≥68）；候选：NormalDepth 半分辨（−2.1ms，AO/水下质量风险）、Shadow 3→2、FFT/4、Haze/CloudT 减、24 相机裁剪；waterline split 结构口径；TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间/MB 无 velocity/无 3D 云；面板 9-tab/139；sunFlare +27R；fish `invalid primitiveset` 退出路径 warning；`TW_EYE` 未复现；M3 不做。视频已在新 exe 重录（`docs/fidelity/media/`）。

## 16. Wave 11：植被/建筑细节 + 中文面板（2026-12-15 07:02，commit 待归档；QA §16 addendum）

**最终交付 exe：07:02:07 / 3,339,776 B / sha256 `91CCB99F4AC92CBA…C87DE000`**；960 默认两次 hash `5161CC56…251E01`（=Wave10，未变；beach 无棕榈/村落/面板改动）；shader drift 0；无 crash/GL error/shader 失败。QA 结论：**可交付（不阻塞）；相对 Wave 10 0 回归、20/20 容差内**。

**用户追加需求**：植被细化、建筑细化、中文 README 多图、面板中文+弹出/关闭按钮、提交推送/GitHub 开源。

### 16.1 植被（`palm.frag`/`palm.vert` + main veg 段；报告 `veg3.md`）
- 棕榈冠"宽桨叶"根因：0.8 render-scale + TAA 下 `fwidth` 叶隙 AA 把 95 片羽状小叶缝隙糊死；`hw` 0.22→0.14、AA 0.6/0.5→0.26/0.28 后羽状缝隙在 35 m 评审距离可见。
- 新增：树干 17 行非均匀环 × 9 边（基部/冠下加密 + 离地高度半径修正 + `palmRootLumps` 根瘤）、每株 6 颗椰果 icosphere（material 5，绿→黄→棕配色，近/远 LOD 一致）；231 株 +~52k verts、0 新 draw call。
- 结果：palms 33.81/0.6466→**33.58/0.6477**、aerial 28.84→**28.80/0.4162**、village 33.53→**32.77/0.4455**（并发 village 改动）、night-village 17.61→**16.48/0.6372**；beach 逐字节不变（无棕榈入画）；palms fps 68.14→66.28（+52k verts 代价，仍 ≥66）。
- 残留：参考 demo 的 scatter 是 `hasVillage=true` 分支、bake 是 `footprints=[]`，palms 机位右前景一株 15–20 m 粗干棕榈+村内棕榈群在 port 是 32 m 细干棕榈（布局级，需重烘 65k 株，未做）；村后山坡 canopy 仍偏暗偏软；林下灌木带密度未改。

### 16.2 建筑/村落（`gen/tw_gen_village.h` + `village.inc` + `village.frag` + `props_scene.inc`；报告 `village2.md`）
- 根因：几何本就是参考逐三角移植（75,073 tris 与 oracle 一致），平/糊来自 ① 生成器已算出的参考 `WOOD()/HARD()` 数据被丢弃、loader 用颜色启发式反推；② 0.8+TAA 吃掉高频细节；③ Joe 摊走 `wood.frag` 单平板且整体亮 2.3×。
- **VDA1 vdata trailer**：TWV1 尾部追加 `VDA1` u32 n + n×4 float（8,532,164 B），按参考 `Village._assemble()` 规则 remap（glass→pattern 9/lit、rope→2+r、net mesh）；`village.inc` 优先真实数据、旧缓存/全 0 回落启发式；`village_check` PASS（索引 0/225,219 差异、逐 float max 2.93e-5）；日志 `village vdata: reference data for 107121 vertices, palette heuristic fallback for 0`。**新缓存 `build/verse/bin/gen_cache/s7/village/twvillage.bin`（8,532,164 B）需保留或删旧重建**（旧 6,497,196 B 会退回启发式外观）。
- 材质：屋顶檐口锈带 0.9→1.25 m + 宏观锈斑 + 板缝线 + 肋法线×1.6 + 镀锌暖银/metal/rough；墙面逐板漆面色调 ±7%、clapboard 缝影/法线、chalk 保色相、漆下裸木、流痕、玻璃暖暗+窗帘、彩漆屋面提亮；Joe 摊深色木基色 + 横板墙（后 8/侧 4/正面 5 板）+ 暗背板 + 逐板色调（+252 tris，draw 不变）。
- 结果：village **33.53/0.4426→32.77/0.4455**（−0.76/+0.0029）；分区：建筑带 40.11→38.98、**Joe 摊 54.90→45.87（−9.03）**、右排屋 −0.79、左黄屋 −0.54；night-village **17.61/0.6394→16.48/0.6372**（RMSE −1.13，SSIM −0.0022 容差内）；pier/beach/boatHelm 逐像素相同（boatHelm 指标同、bmp 微差来自背景 palm/village）；其余机位不回归。
- 残留：垂直阴影面偏亮（门廊 0.42 vs 0.31、摊正 0.21 vs 0.13，共享照明）；大屋奶油墙偏暗 ~0.09；Joe 摊招牌对比度偏低+摊后 NPC 缺（M3 角色）；摊木纹仍程序 wood.frag。

### 16.3 中文面板 + 弹出/关闭（`panel.inc` + `tunables.inc` + `shell.inc`；报告 `panel_cn.md`）
- 9 tab 图标+中文（海面/海岸/天空/相机/特效/性能/模拟/调试/音频）；139 控件标签/预设/单位说明全中文（137 项翻译表见报告）；技术缩写保留并加中文；数值/默认/apply 逻辑未动。
- 面板宽 474→560；**每页标题行 `弹出`/`关闭`**（展开/收合本页全部分组）；**每个分组头部 `关闭`/`弹出` pill** + chevron；顶栏 `关闭`+× 收起为 **232×46 迷你条 `画质设置 TIDEWATER [弹出]`**；H 键：隐藏↔完整卡 / mini→展开；保留拖动/tab/滚动/滑块/toggle/select/chips/hover/active。图标修正：性能=仪表、模拟=时钟（原 case 5/6 与 tab 顺序相反）。
- 验证：`TW_PANELSHOT` 22 张（960；`tmp/m2/qa/wave11/p960_*`）+ 2560 组（`tmp/m2/panel_cn/p2560_*`）；`TW_PANELACT` 八步 `20:-1→32:-2→44:0→56:0→68:-4→80:-3→92:-1→104:-2` 全部命中；H 键测试；`TW_PANELLIST` 139/9；目视 9 tab 中文无截断/重叠；GL still 与默认逐字节相同（960 `5161CC56…`，2560 beach `93119628…`）。
- 残留：仍 9 页/139 控件（未对齐参考 6/47）；F1 其余行仍英文（`H 设置面板` 已中文）；960 下内容需滚动；`渲染比例` fmt=2 显示整数为既有；无"面板压场景"桌面截图（离屏 dump 证据化）。

### 16.4 QA Wave 11 整包（`docs/fidelity/m2/acceptance.md` §16）
- 20/20 机位 0 回归：village 32.77/0.4455、night-village 16.48/0.6372、palms 33.58/0.6477、aerial 28.80/0.4162、swashAbove 34.20/0.5366、tLowSun 28.83/0.5492、boatFish 62.62/0.3524；beach/pier/waterline/under/sunFlare/night-beach/night-pier `.bmp` 与 Wave10 逐字节相同；boatHelm 指标同（bmp 微差来自背景）。
- fps（2560 默认，avg/EMA）：beach 66.44/103.41、pier 64.70/100.37、village 63.48/97.60、palms 66.28/104.41、sunFlare 66.52/104.70、sunset 65.74/102.31、sunsetWest 63.08/95.60、boatHelm 64.35/100.71、swashFilm 66.81/107.25、under 60.62/98.89、night-beach 61.85/93.73、night-pier 60.21/89.09、waterline 58.83/94.95、night-village 59.81/91.95、sunGlitter 58.47/86.79、boatFish 57.79/87.64、swashAbove 57.37/86.98、aerial 53.81/75.75、tLowSun 54.02/75.24、night-aerial 48.59/66.64；**avg≥60 12/20（同 Wave10）、EMA 20/20 ≥66.6**；无回归。
- 断言 37/37 PASS、fish_check PASS、board/drive CSV 与 Wave9/10 一致、F1 无截断（`H 设置面板`）、shell start/photo/prompt 正常；新增环境级 `grabFocus` warning（窗口焦点竞争，非渲染错误）。
- 残留：同 R1–R8（waterline 结构口径、全机位 avg≥60 未达、面板 9-tab/139、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、M3 不做、`TW_EYE` 未复现）；视频为 Wave10 exe 录制（含村落/棕榈入镜片段与最终 exe 略差；不阻塞，可按需重录）。

### 16.5 开源交付
- 根 `README.md`（中文，多图）/ `README.en.md`、`LICENSE`（MIT）、`NOTICE.md`（来源/第三方）、`docs/fidelity/media/screenshots/`（14 张效果图 + 6 张参考/复刻并排）、`tools/opensource/package.ps1`（仅复刻部分打包）、`tools/assets/extract_cloudshape.mjs`（云形状提取，补全资产链路）。
- GitHub：`WmjXiaoJun/tidewater-osg`（复刻部分 + Releases 运行资产 zip）；gitee：`osgverse` 分支 `tidewater-osg`（完整工作树）。

## 17. Wave 12：海岸线（用户标注两框）+ 山坡森林 + 村落广场（2026-12-15 08:38，QA §17 + §17.1）

**最终交付 exe：08:38:55 / 3,362,304 B / sha256 `55F3C828…1303110`**；960 默认两次 hash `C0A09F3A…586777`；shader drift 0；无 crash/GL error/shader 失败。QA 结论：**可交付（不阻塞）；20/20 机位容差内、0 超阈值回归；11/20 明显改善**；37/37 断言、fish_check、board/drive、F1/面板（引用 Wave11）通过。

用户反馈：「海岸的这部分现在差异有点大（beach 近岸水带/浪线 + 冲流湿沙两框）其它的你继续修改吧 继续细化」。

### 17.1 海岸线（shore3；报告 `shore3.md`）
- **水带主因是 shore 浪序相位，不是 FFT**：参考 bench t=1000 时 shore 浪序 m=-120→waveSet 0.81；port T0=0.26 是 m=-231→0.55（小浪、白带偏外 ~50px）。拆成两个时钟：`TW_SHORE_OFF=2.7`（shore 浪相位+breakers+water query）与 `TW_OCEAN_OFF=0`（FFT/SeaDetail）；白浪带落到参考 640–680 行、水带深青。仅移 FFT 无效且伤 boatHelm（0.5093）；只移 shore 回归。
- **湿膜窄**：`ocean.vert` 把 swashLevel 加到波高上（参考 `WaterSurface.js:198-223` 是 smooth max + 水平位移归零 + 地面法线）；旧式波谷把水膜压到沙下只剩 ~2m。改参考式 smooth max + `twShoreSheetLevel` + `water_query.*` CPU/GPU 同步 → 湿膜 30px→110px 连续镜面 + 底缘 foam 线（`swashGain` 1.70 实测最优；湿沙 0.58→0.53）。
- **干沙放射纹**：参考没有的 fall-line `drain`（±20% 作用于 wetK=max(wet,damp)）+ rill 0.25；降为 0.05/0.15 → 条纹消失。
- **白带**：全宽连续白沫来自 `ocean.frag` whitewater coverage（`TW_NOBRK` 不影响 19.00/35.24）；`SurfFoam` near-branch 过白/冲白两版回退；现白带 190–197 vs 参考 189–196，位置低 ~10px。
- **waterline 特例**：相机 2cm 贴水对时钟极敏感（+2.7 整帧误判入水 −74R）；该机位两 offset 归 0 + 眼睛每帧重放到局部水面 +6mm（45.87/0.6279）。
- **低太阳/夜间湿膜**（§17.1）：`twWetDim`（TOD 17.6→18.0 从 1.0→0.45）衰减湿膜镜面 + 湿沙反照率 ×(1−0.24·wetNight)；sunsetWest 32.12/0.7041→31.62/0.7077、sunset 0.8329→0.8373。
- 结果：**beach 22.43/0.8066→19.61/0.8066（RMSE −2.82）**；分区 sky/horizon/water/swash/sand = 18.38/22.25/45.17/20.80/7.83 → 18.55/21.81/**34.67**/**19.53**/7.92；swashAbove 34.20→**31.17/0.5414**、swashFilm 17.50→**15.09/0.7930**、waterline 46.30→**45.87/0.6279**、pier 29.32→**28.92/0.5036**、boatHelm 31.87→**30.31/0.5263**、aerial 28.80→**27.68/0.4196**、tLowSun 28.83→**27.87/0.5508**、under 36.00→**35.60/0.5124**。
- 残余：水带 630–650 行仍比参考亮 +20–30R（`aer`×1.6/medium）；湿膜比参考亮 ~+10R、栈桥/桩影 SSR 反射弱、底缘 foam 线偏细；shore 偏移为经验对齐（hash 随机序仍与参考不同）；sunsetWest/night-pier SSIM −0.0098/−0.0097 边界内。

### 17.2 植被/山坡（veg4；报告 `veg4.md`）
- 山坡在 190–300m，全是 canopy impostor；Wave11「每株一个轴球椭球」阴影代理在 200m 成 100+px 黑斑、压暗山体 ~−14R；140–320m `VEG_THIN` 砍半+放大使山脊稀疏。
- 改 `canopy.inc`：阴影代理按烘焙 `TREE_LOBES`/`LOBE_TABLE` 每叶团一个小椭球（8/株，646,808 tris，仅 shadow pass；`TW_CANOPYPROXY=0`）；`canopy_imp.vert` 远冠 80–180m +10% 填充；`canopy_imp.frag` 未改（暖调/放阴影 A/B 会伤 tLowSun SSIM 0.02–0.03，已回退）。
- 结果：village 32.77→**31.58/0.4484**、palms 33.58→**32.81/0.6476**、aerial 28.80→**27.68/0.4196**、tLowSun 28.83→**27.87/0.5508**、night-village 16.48→**16.40/0.6376**；山坡从黑斑变树干+分叶树冠+林下斑驳。
- 残余：参考 `hasVillage=true` vs bake `footprints=[]`，65k 株 scatter 序列不同（右前粗干棕榈/村口棕榈群/右山坡大树/左山丘宽冠密林仍是布局差异）；impostor 仍偏软；林下花/附生/香蕉小丛未加。

### 17.3 建筑/村落（village4；报告 `village4.md`）
- `village.frag` 檐/廊顶局部遮蔽（门廊 0.42→0.32）、奶油墙提亮（0.71→0.76）、水箱圆柱特判、屋顶/茅草微调；`prop.frag` 招牌零梯度采样（0.66→0.81）；`wood.frag` `twStall`（Joe 摊 counter 0.21→0.134）；`village.inc`/`props_scene.inc` 补回参考广场（茅草市场摊 462 tris/1 新 draw、长椅×2、灯柱、木桶×2、围栏；+~3.1k tris；colliders 120/74 不变）。
- 结果：village 32.77→**31.58/0.4484**（C 大屋 33.97→31.58、C 墙带 28.56→20.43、门廊 25.04→18.97、水箱 29.14→27.17、广场 49.46→42.15）；night-village 16.48→**16.40/0.6376**；boatFish 62.62→**60.24/0.3642**、night-beach 36.79→**35.12/0.6435**。
- 残余：摊主 NPC（参考有，M3 角色）；夜景门廊铁皮顶反光偏亮；C 墙仍 −0.03；围栏对比偏低；Joe 摊木纹仍程序木纹。

### 17.4 QA Wave 12（`acceptance.md` §17 + §17.1）
- 20/20 容差内、0 超阈值回归（§17.1 后 sunsetWest SSIM −0.0098、night-pier −0.0097 均 <0.01）；11/20 明显改善；37/37 断言；fish_check PASS；board/drive 状态机/速度/提示一致（水位/岸线 z 变化属预期）；F1 无截断、面板引用 Wave11；新 env 冒烟 `TW_SHORE_OFF=0`/`TW_OCEAN_OFF=2.7`/`TW_NOBRK=1`/`TW_CANOPYPROXY=0` 全 OK。
- fps（2560 默认，avg/EMA）：beach 63.59/95.21、pier 62.73/96.79、village 61.98/97.85、palms 65.44/105.32、boatHelm 62.69/99.75、under 60.09/100.53、swashFilm 67.78/107.89；aerial 53.07/74.03、tLowSun 52.58/75.33、night-aerial 49.05/67.89；矩阵单次 avg≥60 9/20（热态复测 beach 65.5/sunFlare 67.2/night-beach 66.7 → 约 11–12/20）；EMA 20/20 ≥67.9；与 Wave11 同量级（树冠代理 646k tris 仅 shadow pass、广场 +3.1k tris、海岸管线）。
- 视频/效果图在最终 exe 重录/重拍（`docs/fidelity/media/`）；`cmp-beach-shore.jpg`（ref / Wave11 / Wave12 三行）、`cmp-village-hill.jpg`。

## 18. Wave 13：性能一定有做好 + 参考真实 scatter + 海岸湿膜倒影 + 村落夜景/灯（2026-12-15 14:18，QA §18 + §18.6）

**最终交付 exe：14:18:32 / 3,374,080 B / sha256 `BEC315924E0D66950CB164D9DB92B2C1D8D60A19C487BCE7A6C737900970F07E`**；960 默认两次 hash `E9520CE6…3BF71`（`TW_RENDERWARM=0` 同 hash；2560 beach 捕获 hash 与 13:52 矩阵 exe 逐字节相同 → 仅 ashore 交互修正、渲染未变）；shader drift 0；无 crash/GL error/shader 失败。QA 结论：**可交付（不阻塞）**——相对 Wave 12：**7 机位明显改善、0 项 SSIM 超阈值回归、1 项布局级 RMSE tradeoff（swashAbove +0.65 / SSIM −0.0013）**；**性能 20/20 机位 avg≥60、EMA 19/20 ≥70（仅 night-aerial 63.69/67.64）**；37/37 断言、fish_check 逐字节 PASS、board（含 ashore 修复）/drive 全链路、F1/面板、新 env 冒烟通过。

用户要求：「下一步吧…还有那个PR推送到王锐那个也要做 NPC那个不要 其它全都要 性能一定有做好」。

### 18.1 性能（perf3；报告 `perf3.md`）
- **根因**：avg 与 EMA 的差 = 第 0 帧首绘冷启动（beach 帧 0 = **1023 ms**，osg-render 979 ms：全链 GL program 编译/链接 + 纹理/VBO 首传；tLowSun 637 ms；帧 1–3 余 20–50 ms）；不是 sim/FFT/fish/TAA。
- **修复**：`TW_RENDERWARM`（默认 4，`=0` 回退旧口径）：计时前以 frame-0 同状态（uniform/相机/atmo LUT/hill 首烘/shadow cascades/TAA frame-0 jitter+reset/prepass/shore-sim 写者/fish 可见性）跑 N 次真实 render traversal，**不推进任何 sim**；冷编译移到启动（交互首帧不再卡 ~1 s；wall time 基本不变）；122 帧计时口径不变；`TW_FRAMELOG=1` 逐帧日志。
- **A/B（同 exe 配对，旧→新）**：beach 64.4→**91.9**、pier 63.1→90.8、village 61.8→90.1、aerial 53.1→**70.4**、palms 65.9→98.8、sunGlitter 57.1→78.7、tLowSun 52.2→**69.7**、sunFlare 67.3→100.2、waterline 44.2→88.7、swashAbove 55.8→77.9、swashFilm 66.5→94.7、sunsetWest 60.3→85.9、boatHelm 59.6→82.0、boatFish 35.7→77.1、under 46.7→92.3、night-beach 35.4→84.1、night-pier 59.1→82.1、night-village 53.4→83.1、night-aerial 47.4→**62.6**；`TW_FFT_EVERY=4` 无收益保持 3；NormalDepth 半分辨等未做（目标已达成，避免画面风险）。
- **最终 exe 20 机位（QA §18.2，avg/EMA）**：beach 89.56/99.33、pier 91.96/99.69、village 91.44/99.94、aerial 72.25/77.06、palms 98.47/107.24、sunGlitter 78.18/79.18、tLowSun 70.54/73.53、sunFlare 93.35/100.87、waterline 88.48/95.72、swashAbove 79.13/78.71、swashFilm 99.15/107.45、sunset 90.43/97.61、sunsetWest 86.04/93.81、boatHelm 88.27/95.50、boatFish 75.45/80.75、under 93.16/103.15、night-beach 82.79/87.26、night-pier 82.28/88.44、night-village 82.19/91.95、night-aerial **63.69/67.64** → **avg 20/20 ≥60；EMA 19/20 ≥70**；night-aerial 稳态 ~15.7 ms/帧（osg-render 12.7 + FFT 三拍 ~5.6 + surf 1.1），非冷启动。

### 18.2 植被布局级重烘（forest4；报告 `forest4.md`）
- Node 复刻参考 `App.js` 真实调用链（`TerrainData(7)`→`Village`（14 屋基+广场=15 次 pad flatten，含 rock 衰减）→`Vegetation`（32 footprints + 3 条 boardwalk=70 段，`hasVillage=true`）→`scatterVegetation(99)`）；oracle 用参考真实 `Vegetation`/`Village` 类逐字段 0 差异：**65,383 株**（palms 233/tree 12745/banana 188/shrub 5598/young 268/fern 44548/monstera 1693/elephant 24/heliconia 70/strelitzia 16；旧 bake 65,382 是 no-village 分支；不 flatten 为 65,376）。
- `gen/tw_gen_veg.h` 内置同一 32 footprints/70 段/15 pads；`TW_GEN=1` 产出与 JS 参考 bake 记录+mask 逐字节一致（仅 header blocks 字段语义等价）；**干净 checkout 自动生成新 scatter**；canopy 18,343/代理 647,040 tris（784 tiles）自动联动。
- **A/B（同 exe 配对）**：palms 32.81→**31.83/0.6529**、village 31.58→**31.03/0.4689**（+0.0205 SSIM）、aerial 27.68→**26.97/0.4299**、tLowSun 27.87→**27.71/0.5540**、pier 28.92→28.16、beach 19.61→19.12；15 降/3 平/2 微升；**唯一较明显权衡 swashAbove +0.62 RMSE**（后滨树位，SSIM −0.001）。③ 林下/花/附生不新增（布局已与参考逐科属同数）；impostor 与参考同参数（128px/6×6/3 帧）。

### 18.3 海岸线继续细化（shore4；报告 `shore4.md`）
- `ocean.frag`：`wetMirrorRefl` 沿反射方向 40 m 投影采样 sea-less scene copy（1 次纹理/片元）→ 栈桥/桩影真实映入湿膜（`wFar 0.55`）；白带核心增白 `wwBand 0.34` + 下缘收紧 + 外带 `aer` 门控；湿膜 caustic 减亮（镜面带 ×0.15）+ 冷色压暗；`bandGrazing/wetGrazing 0.30–0.42` 保护俯视/俯拍机位（swashAbove 31.82/0.5401 ≈ base）。
- 结果：beach **19.61→19.12**（−0.50；SSIM 0.8066→0.8036 −0.003 容差内；视觉：湿膜 110px 连续镜面映出栈桥/桩影 + 白带更厚更碎更白）、swashFilm 15.09→14.82、sunsetWest 32.12→31.26/SSIM **0.7113**（Wave12 超阈值项收敛）、waterline 45.87→45.84、pier 28.92→28.16、boatHelm 30.31→30.05、tLowSun 27.87→27.71；`terrain.frag`/`shaderlib`/main 无净改动（湿膜由 ocean swash sheet 绘制）。
- 余量：水带 600–640 行仍 +35–50R（port shore 浪窄在 648–690，需改浪剖面/相位）、底缘 foam 线未增强、白带峰值 215 vs 参考 198–204（略过白）、卷唇主要靠浪面+spray。

### 18.4 村落夜景/细节（village5；报告 `village5.md`；**NPC 不做**）
- `local_lights.inc` +6 行（boardwalk 3 盏路灯源）、`props*` 灯体（3 boardwalk + 3 上坡 pathRef）、`wood.frag` mat3 灯笼玻璃夜自发光 (1,0.64,0.3)×6 + `twStall` 木纹/节疤/风化、`village.frag` 夜 zenith env spec ×0.26（白天不动）+ C 奶油墙 0.36→0.47、Joe 摊墙/柱/棚压暗。
- 结果：night-village **16.40→14.59/0.6504**（夜 C 棚带 19,31,51→8,11,20，ref 5,6,9；栈道灯暖池对位 999,898；拱门灯笼 52.4→48.6）；village 31.58→31.03/0.4689；C 墙 193,180,154→197,184,158（ref 200,188,161）；Joe 摊区 48.2→44.2；+720 tris/+3 光源/0 新 draw；colliders 120/74。

### 18.5 QA Wave 13（`acceptance.md` §18 + §18.6）
- 20 机位（2560，vs Wave 12）：7 改善（night-village −1.82、palms −0.98、sunsetWest −0.86/+0.0072、pier −0.76、aerial −0.71/+0.0103、village −0.55/+0.0205、beach −0.50/−0.0030）、13 容差内、**0 项 SSIM 超阈值**、1 项布局 tradeoff swashAbove +0.65（SSIM −0.0013；vs Wave8 仍 −2.72）；37/37 断言（计数变化：debris 748、banana 107/188、palm 233/75 tiles、local lights 105、canopy 18,343/647,040、veg 65,383）；fish_check 逐字节 PASS；960 hash ×2 `E9520CE6…`；新 env 冒烟 `TW_RENDERWARM=0`/`TW_FRAMELOG=1`/`TW_SHORE_OFF=0`/`TW_NOBRK=1`/`TW_CANOPYPROXY=0` 全 OK；F1/面板/HUD 正常。
- **§18.6 ashore 修复**：QA 发现 `TW_BOARD_TEST` 的「E 上岸」自 Wave 12 失效（提示从 Step ashore 变 Jump overboard）→ 根因 `findAshore` 三个 rail exit 高度差仅 ~0.01m，|up| 打分在 bob 下于 z=-3 与 z=-1.2 间翻转（相距 1.8m）→ 修法：加玩家脚下 deck-local 距离项 `+0.35*hypot(ep-g_deckP)`；最终 exe board：`f197 E Step ashore`→`f316 step ashore → walk at (-61.7464,33.5368,2.3)`（W11 -61.667,33.553,2.3）→`f317 E Board boat`；drive 仍 jump overboard→swim；2560 beach 捕获 hash 与修复前逐字节相同（渲染未变）。
- 视频 `beach_walk_5s.mp4` / `boat_wake_6s.mp4` 已按 Wave 13 最终 exe 重录（2.63 / 3.92 MB）；效果图/对比图已刷新（新增 `cmp-palms-scatter.jpg`、`cmp-aerial-forest.jpg`；`cmp-beach-shore.jpg` 更新为 ref/W12/W13）。
- 残留：swashAbove 布局 tradeoff；night-aerial EMA 67.64；水带 600–640 +35–50R、白带略过白、底缘 foam 细；Joe 后墙 84 vs 54（未上 StallKit 贴图）、夜拱门灯略亮；R1–R8 既有近似项（waterline 结构口径、面板 139/9、TAAU 默认 0/GTAO=beauty AO/AirHaze 屏幕空间、fish warning、M3 不做、`TW_EYE` 未复现）；NPC 不做。
- **上游 PR**：`xarray/osgverse#36` 已重建为干净分支（基于上游最新 master + 259 文件移植，mergeable）；详见 README。

## 19. Wave 14：试玩后细节优化——山坡密林修复 + 海岸白带/反射 + 村落夜景 + 面板/手感 + 全屏/分辨率 + 帧率（2026-12-15 16:17，QA §19）

**最终交付 exe：16:17:52 / 3,392,512 B / sha256 `8915CAA510B7F6B62B5DBD7CF8E0F4BE00589048D3FEEB604FF8B38F953CD5E4`** + 新 shader 树（`ocean.frag` sha256 `2578492908417E0A6936807610DCE0E9352DDA289520165E20E94DAED496EB59`；drift 0）；960 默认两次 hash **`C6E3404911DAEE02CA27803D2C57EDF74EFEB46F7FAEF9B91EB19A98A46AFAF9`**（`TW_RENDERWARM=0`/`TW_PERF=0` 同 hash）。QA 结论：**可交付（不阻塞）**——相对 Wave 13：**9 机位明显改善、0 项 RMSE/SSIM 超阈值回归**；37/37 断言、fish_check 逐字节、board+drive、F1/面板（10 页/161 控件）/全屏/手感、新 env 冒烟通过。

用户试玩 7 分钟后要求继续优化「海岸白带/湿膜、村落夜景、山坡树、面板/操作手感、分辨率/全屏、帧率」，并要求推送 gitee PR/GitHub 与 gitee 中文图片 README。

### 19.1 山坡树：修复「死代码」carpet（forest5；报告 `forest5.md`）
- **根因**：`twVegData::cover()` 依赖 veg bake 的 land block，而参考 bake/C++ 回退只写 grass block（`blocks=1`）→ `land` 恒空 → `forestW/bareW` 恒 0 → `buildTerrain` 的 canopy carpet/林内岩/林下地板整段是死代码；port 山坡=裸土+灰岩+稀疏树。
- **修复**：按参考 `Terrain.js` `jungleW/rockW` 在 `createTerrain` 重算 `forestW/rockForest`（h/slope/gully/macro/micro；不动几何/高度/掩码/沙/水/村），补回密林 carpet（P18 调色板+暖调）、林内岩噪声破碎、林缘 floorCol；冠层暖调 `×vec3(1.14,0.94,1.14)`；**树影代理默认关**（carpet 生效后整岛代理把 150–300m 树冠+山坡一起压暗；`TW_CANOPYPROXY=1` 开）；**impostor 256px 实测反而伤指标**（参考即 128px/6×6/3 帧）→ 保留 128；`TW_CARPET` 保留。
- **结果**：village 31.03→**30.14/0.4745**、palms 31.83→**30.88/0.6553**、aerial 26.97→**26.91/0.4380**（SSIM +0.0080）、tLowSun 27.71→**27.32/0.5592**、swashAbove 31.82→**30.60/0.5444**；山坡从裸土灰岩变连续密林+林下暗部；代理关使 shadow pass 更轻（sunFlare +18 avg、swashFilm +12 avg）。

### 19.2 海岸白带/湿膜（coast5 + lead follow-up；报告 `coast5.md`）
- `ocean.frag`：浅水 surf 反射定向压暗 `surfReflW`（depth 1.8–17 m ×(0.50,0.58,0.64)；水带 560–580 行 RMSE 44.0→36.5）；白带加厚 `wwBand 0.16/0.37/0.52` + 沿滩浪组强弱 `bandAlong`（左中 ×1.3、右 ×0.62；带 rows 648–676 RMSE 32.2→26.5，430–900 亮度 191→217–222 vs ref 217–220）；底缘 `swEdge*1.3` 实测无益保持 0.9；`along` 镜像实验（三处一致翻转）经 A/B **否决**（湿膜 rows 700–840 6.5→14.7 恶化、白带沿 x 未对齐）。
- **Lead follow-up（§19.6）**：`surfReflW` 乘 `(1-sunGlint)`（`sunGlint=smoothstep(0.62,0.94,dot(normalize(Rraw),L))`）保留太阳眩光路径 → sunGlitter 旧 shader 38.05/0.4673（+0.94 回归）→ **36.92/0.4671（−0.20/+0.0060）**；swashAbove 30.73→30.60；beach 18.22→18.21；aerial 27.01→26.91。
- 结果：beach 19.12→**18.21/0.8054**（−0.90/+0.0017）、pier 28.16→**27.35/0.5092**、swashAbove→**30.60/0.5444**、swashFilm→**14.25/0.7931**、waterline→45.69、sunsetWest→31.18/0.7124、boatHelm→**28.38/0.5328**、boatFish→**58.49/0.3703**。余量：白带右段偏亮（191–209 vs 152–176）、右侧卷唇/绿 tube 未做、水带左端 pier 下 +40–50R、底缘 foam 仍稀、湿膜 40m 投影。

### 19.3 村落夜景（night5；报告 `night5.md`；NPC 不做）
- 拱门灯帽形锥半径上下颠倒修正（米白亮楔）+ 3 节链下移 0.09m + 光源同移、拱门桩夜 ×0.52；C+中排奶白 lap 墙夜间 albedo +55%（先试竖直面环境光 +110% 净亏已回退）；窗光 (1,.60,.29)×3.4；Joe 摊鱼箱四壁/底→deckK、冰床压暗、背/侧/前板密板化；StallKit atlas 未做（时间/风险）。
- 结果：night-village 14.59→**13.76/0.6493**（拱门区 RMSE 44.0→15.3；前景 RMSE 11.24→8.4/SSIM 0.8481→0.851；SSIM −0.0011 全部来自天空/山脊/云 0.4062→0.400，非村落）、night-beach→**34.40/0.6508**、night-pier→**36.67/0.4756**、night-aerial→14.00/0.5423、village→30.14/0.4745；colliders 120/74；props 64,861 tris/0 新 draw。

### 19.4 面板/操作手感 + 分辨率/全屏 + 帧率（ux5 + perf4；报告 `ux5.md`/`perf4.md`）
- **面板 10 页/161 控件**：新「显示」（分辨率 5 档/全屏/垂直同步/HUD/帧率浮层/当前窗口·输出·场景·显示器·fps 信息行）+「操作手感」（灵敏度 0.4–2.5×/反转 X·Y/FOV 60–90/镜头升降平滑/船油门·转向/追尾/恢复默认）；滑条 hover/press、每页滚动记忆、960/1600×900 封顶+滚动、2560 整页无截断；修 `listControls` 在 960 resSel=-1 时越界崩溃。
- **操作手感**：灵敏度/反轴/FOV 统一作用走/游/甲板/舵/追尾/自由相机（默认=现状；A/B：sens 2.0→yaw −2.178→−4.356 严格 2×；反转 X/Y、FOV 62→85 实测）；E 0.3s 防连按、step-ashore 0.6s 宽限（f197 起稳定 `E Step ashore`，不再闪 Jump；board f316 walk→f317 Board boat，`Jump overboard` 0 次）；Esc 顺序 help→photo→panel→释放鼠标；H 释放鼠标、点击捕获；start 中文提示+键位条；F1 三列 20 行；HUD aqua pill/可开关。
- **分辨率/全屏（方案1 即时切换）**：`window.inc` + `post_process g_presentW/H`：交互内部输出固定 2560×1440（rs0.8→场景 2048×1152），窗口无边框预设 1280×720/1600×900/1920×1080/2400×1350 或全屏 2560×1440；**F11/Alt+Enter 即时切换**（只改 Win32 窗口矩形 + present viewport，不重建 FBO/TAA/历史）；`-Fullscreen`/`TW_FULLSCREEN=1`；面板分辨率/全屏/VSync 联调；`--shot` 走旧路径；overlay/面板/HUD/鼠标坐标正常；面板子窗口重锚（修全屏偏左 132px）。
- **帧率**：shot 2560×1267 avg 20/20≥60（min night-aerial 64.55）、EMA 19/20≥70（night-aerial 68.80）；**交互全屏 2560×1440 avg 20/20≥60、EMA 20/20≥70（min night-aerial 69.97/70.91）**；1600×900 窗口 night-aerial 69.83/70.60；手段：`TW_RENDERWARM=4` + **仅交互 prepass 半频**（偶帧 shadow+NormalDepth、奇帧 SceneCopy；`TW_PERF=0` 回退；`--shot` 不启用；`--shot 2560x1440 TW_PERF=1` night-aerial 69.80/71.64 vs 0 62.86/65.14）+ 树影代理默认关。

### 19.5 QA Wave 14（`acceptance.md` §19）与残留
- 20 机位（新 shader vs Wave13）：**9 改善 / 11 容差内 / 0 回归**；0 项 SSIM/RMSE 超阈值；aerial 26.91/0.4380、sunGlitter 36.92/0.4671、tLowSun 27.32/0.5592、night-village 13.76/0.6493（SSIM −0.0011 天空拖累）、night-pier 36.67/0.4756、night-beach 34.40/0.6508、sunsetWest 31.18/0.7124、waterline 45.69、sunset 11.76、sunFlare/under 不变。
- 断言 37/37（debris 748、Broadleaf 107/188、Palm 233/75、local lights 105、colliders 120/74、veg 65,383、props 64,861 tris）；fish_check PASS；board 352 行、drive 424 行；960 `C6E34049…` ×7 次一致；`TW_CARPET=0`/`TW_CANOPYPROXY=1`/`TW_FOV=85`/`TW_MOUSESENS=2`/`TW_INVERTX/Y=1` 冒烟 OK；`TW_FULLSCREEN`/F11/Alt+Enter/面板分辨率实测；OOM 仅 walker 路径（静态/`--shot` 默认 0 条，披露）；视频/效果图已按 Wave 14 重录。
- **gitee 中文 README+图片**：`XiaoXiaowj/osgverse` 默认分支 `tidewater`（完整工作树 + 中文 README/效果图，18 张 Gitee raw 图 + 视频，`tools/opensource/gitee_readme.mjs` 绝对地址转换）；`tidewater-osg` = 上游 PR 分支（PR #36 已更新）；`tools/build.ps1`/`shot.ps1`/`run_tidewater.ps1` 自动识别 overlay/upstream 布局。
- 残留：夜天/山脊/云（night-village SSIM 全拖累）；aerial RMSE 26.91（≤26.7 未达）；海岸白带右段/卷唇/水带左端/底缘 foam/湿膜 40m；walker OOM 日志；半频 1 帧滞后；设置无持久化、非默认船手感未单独 A/B；sunsetWest/palms SSIM 余量薄；M3/NPC 不做；面板 10/161。

## 20. Wave 15（同步上游 f524d9a0 + 夜空/海岸/山林/村落收尾 + 设置持久化/F1 中文/walker OOM 修复；2026-12-17 17:47，QA §20）

**最终交付 exe：`build/verse/bin/osgVerse_Game_TideWater.exe` 3,430,400 B @ 2026-12-17 17:47:31 / sha256 `0A4714CF92CD374348185354DF2519743F0399697E1338147E8F85AC8E12496B` + shader tree 85 files `2C74FE76C7A7F27FE1031AD4EA9FB46BF8F0A09A1ABFC4324D79309CB3CA8926`（`ocean.frag` `18E847EB…`，drift=0）**；960×480 `29347F2C8B0C5052941645E017E96EFC74CD85D83F0F4DE22FEF4EF7323A9E6E`（×5）、960×540 `D0E9D947398A58F29C026AF96501CA9BE5955A974A3CC41B01238BD08553A019`（×5）；旧 960 hash `799757AE…` 作废（TW_RES 修复前是 2400×1240）。QA 全程无 build、exe sha 不变。

- 同步：`f524d9a0` 后新布局 `osgverse/applications/game_tidewater/`、新 exe 名 `osgVerse_Game_TideWater.exe`、props loader 101064 v/65053 t（+384/+192）；`tools/shot.ps1` 补 `TW_RES`；5 份 agent 报告（coast6/night6/forest6/village6/ux6）进 docs。
- QA：**20 机位 0 回归 / 5 改善 / 15 容差内**：beach 17.91/0.8048（−0.30；≤17.8 差 0.11）、pier 27.11/0.5098、village 29.90/0.4770、aerial 26.40/0.4412（−0.51，达标）、palms 30.78/0.6557、swashAbove 30.45/0.5461、tLowSun 27.56/0.5591（+0.24 容差内）、sunset 12.00/0.8372（+0.24 容差内）、boatHelm 28.36、boatFish 58.52、night-beach 34.19/0.6611、night-pier 36.45/0.5087（≤36.4 差 0.05）、night-village 13.03/0.8481、night-aerial 9.03/0.8738。
- fps：`--shot` 2560×1267 avg 20/20 ≥60（min 63.70）、EMA 19/20 ≥70（night-aerial 67.74）；交互全屏 2560×1440 avg 20/20 ≥60（min 68.94）、EMA 20/20 ≥70（min 70.19）、steady min 69.17；1600×900 抽查 night-aerial 95.47/105.30、tLowSun 96.26/104.55。
- 断言 37/37；fish_check PASS / bin BYTE IDENTICAL；board 351 行、drive 423 行与 Wave14 逐字节相同（step ashore 稳定、Jump overboard 0、f271 jump→swim）；面板 10 页/167 控件（panel-list 与 ux6 一致，27 PNG）；F1 中文/start/HUD/prompt shell 图齐；全屏 F11/Alt+Enter 往返与面板 1600×900→1920×1080 通过；设置 29 键保存/重启加载/损坏容错/env/CLI 优先/`--shot` 不读写通过；walker OOM=0（全日志 0 行）；`download_assets.py` 离线 `--source reference` 可用（121 文件，90 与现有逐字节同；bootstrap 非逐字节复现）。
- 残留：leftBay 回退→左水带 +22–32R、卷唇 tube 未做、白带右段 1500–2100 +12–23R、tLowSun/sunset 容差内 +0.24、night-pier RMSE 余量 0.05、beach ≤17.8 差 0.11、`hud-none.shell.png` 无（overlay inactive）、`TW_PANELSHOT_EXIT` shot 伪 FAIL、audio_drive 个别 voice 字段差。证据 `tmp/m2/qa/wave15/`。

## 21. Wave 16（海岸白带右段/左水带 + 夜空云倾角 + 山林高日光冠层 + 村落夜灯/Joe 摊 + Esc/设置夹取/面板截图/HUD dump 修复；2026-12-20 15:35，QA §21）

**最终交付 exe：`build/verse/bin/osgVerse_Game_TideWater.exe` 3,435,008 B @ 2026-12-20 15:35:35 / sha256 `1CA9F6FB74A78030C4AD0651C2AA0E34FD2B3B9976E2D6FF4F50615490A4F64B` + shader tree 85 files `2CB33B344487485B95135B9E3755DC9428B517E700F41D5FF140700B1E7348F3`（`ocean.frag` `DCB76A1A…`，drift=0；`tmp/final16/{exe,shaders}` 备份逐字节同）。QA 全程未 build、未改 app 源码。**

- 改动 5 条线：coast7（`ocean.frag` 白带右段 dip tint + 左水带 bay 掩码）；night7（夜间云采样倾角 −5°/−1° 默认；`TW_NHGLOW=0` 默认关）；forest7（地形地毯/冠层高日光门控）；village7（`wood.frag`/`village.frag`/`local_lights.inc`/`props_scene.inc` 夜灯+Joe 摊）；ux7（Esc `setKeyEventSetsDone(0)`、settings clamp+999×999 拒收、`TW_PANELSHOT_EXIT`、`TW_SHELL_FORCE_DUMP`）。5 份报告 `m2/{coast7,night7,forest7,village7,ux7}.md`。
- QA：**20 机位 0 回归 / 3 改善 / 17 容差内**：beach 17.68/0.8046（−0.23）、pier 27.11/0.5098、village 29.90/0.4770、aerial 25.74/0.4443（−0.66，达标）、palms 30.49/0.6567、sunGlitter 36.97/0.4674、tLowSun 27.56/0.5591、sunFlare 53.20/0.8266、waterline 45.68/0.6273、swashAbove 30.45/0.5460、swashFilm 14.26/0.7931、sunset 12.00/0.8370、sunsetWest 31.31/0.7119、boatHelm 28.36、boatFish 58.52、under 35.60、night-beach 33.58/0.6569（−0.61 改善）、night-pier 36.54/0.5076、night-village 12.40/0.8501（−0.63 改善）、night-aerial 9.03/0.8737。期望 33.61/36.47/12.48 出自 night7 的 15:20:08 `ACB6A753` exe；冻结实测如上（night-village BMP == 15:24 village7 / 15:35 forest7 重拍，逐字节同）。
- 960：**960×540 `3E36507AEC61B6DE6AE08B45D40566A590C811184B33FABF9D1C5E93F64CE650` ×5**（默认 ×3 + `TW_RENDERWARM=0` + `TW_PERF=0` 全同）；**960×480 `7E527917FC569E34DCA70A2FDE5863F62EFDBA0191B6BE18BCB1EE384E226AF0` ×3** 全同；`--shot` 不读不写设置（hash=默认）。**village 960×540 既有树冠非确定性**：×5 → 4 个哈希（`84DD76FA…`×2）、154–260 px / max 58（树冠区），非 Wave16 引入，非阻断。
- fps：`--shot` 2560×1267 avg 20/20≥60（min 62.62）、EMA 19/20≥70（night-aerial 65.75；W15 67.74 同型）；交互全屏 2560×1440 首个全量 pass avg 20/20≥60（min 66.93）、**EMA 19/20≥70（night-aerial 67.99；W15 的 20/20 min 70.19 未保持）**、steady min 67.66；重测 night-aerial/tLowSun 更低且不稳（EMA 48.5–68.0 / 63.6–77.4，boatHelm steady 96.07 反升；同 exe shot 口径仅低 1–2%，疑环境/GPU 竞争或热漂移，如实披露，不阻塞）；1600×900 night-aerial 95.68/101.14、tLowSun 67.38/72.52。
- 断言 37/37；fish_check PASS / bin BYTE IDENTICAL（0/717093 float diff）；board 351 行、drive 423 行与 W15 逐字节相同（`34D219DA…`/`39A04545…`；0 Jump overboard、step ashore 稳定、f271 jump→swim）；面板 10 页/167 控件/27 PNG（panel-list 与 W15 一致）；`TW_PANELSHOT_EXIT` 不再误报 FAIL；设置 999×999 拒收→2400×1350、10 条 clamp、env clamp（TW_FOV 500→90 / TW_MOUSESENS 99→2.5）、29 键 save/load/env/CLI/`--shot` 隔离；Esc 合成+真实不再退出（T 仍生效；面板 H→Esc→H→Tab→Esc→T→H 序列重放通过）；`TW_SHELL_FORCE_DUMP=1` 出 `hud-none-force.shell.png`；F11/Alt+Enter 往返与 1600×900→1920×1080 通过；walker OOM=0（全 97 日志 0）。
- 残留：交互全屏 EMA 19/20≥70（night-aerial 67.99；重测更低不稳，疑环境）；village 29.90（≤29.85 差 0.05）、tLowSun 27.56（≤27.5）、swashAbove 30.45（≤30.4）、night-pier 36.54（≤36.4）、night-aerial 9.03（≤8.9）；night-village/beach SSIM 0.8501/0.6569 未达 0.86/0.663；village 960 树冠抖动；`hud-none` 需 force；`audio_drive` voice/active 抖动（事件序一致）。证据 `tmp/m2/qa/wave16/`。

## 23. 上游同步 + 根布局重构（2026-12-21，Wave 17）

- 拉取上游 `xarray/osgverse` master `7dec046a`（相对 `f524d9a0`：182 文件）。Tidewater 侧唯一重叠是 `applications/game_tidewater/shaderlib.inc`（超长 GLSL 字符串改为 `std::string` 分段）；已合并并保留 Wave 15 的 `twFog` 修复。其它 Tidewater 文件无上游改动。
- 仓库由 overlay（`osgverse/` 包装）改为**上游根布局**（`applications/`、`assets/`、`pipeline/`、`plugins/`、`tools/`、`helpers/` …）；`cmake -S . -B build`，exe `build/bin/osgVerse_Game_TideWater.exe`。
- 重建：**exe 17:28:35 / 3,437,568 B / sha256 `865237AB…B4422474`**；shader 树 `2CB33B34…`（未变）；**960×540 `3E36507A…`**（与 Wave 16 相同；960×480 `7E527917…`）；20 机位 2560×1267 重测（`tmp/final17/matrix/`）：**18/20 与 §21 完全相同**，night-beach 33.61/0.6566（§21 33.58/0.6569）、night-pier 36.47/0.5072（§21 36.54/0.5076），差 ≤0.07、容差内（跑间噪声）；其余全同。fps 未重测（沿用 §21.3：交互全屏 avg 20/20≥60、EMA 19/20≥70，night-aerial 67.99；重测受环境/热漂移影响）。
- PR：base `7dec046a`，head `tidewater-wave17`，只含相对上游的代码/工具/报告增量（36 文件，不含根 README 与媒体）。gitee `tidewater` 为重构后的 fork 根布局（单分支）。
- 证据：`tmp/final17/matrix/`、`tmp/final17/s960-a.*`。

## 24. Wave 18（海岸浪带屏幕空间标定 + 夜间低仰角天光填充 + 低日光阴影 bias 门控 + 村落夜灯/材质 + fps 修复；2026-12-22，QA §24）

- 相对 W17（`865237AB…` / 3,437,568 B @ 12-21 17:28:35；shader 树 `2CB33B34…`）：**12 个 app/shader 文件 +410/−22**；5 条线——coast8 `ocean.frag`（beach 屏幕空间浪带标定/色偏/带前缘、`bayDayK`/夜门控）、night8 `sky.frag`+`ocean.frag`（夜间低仰角天光填充 `TW_NHFILL`；lead 随后把 64 步 `twCloudMarch` 改为权重门控 `nhf>0.001` 修 night-aerial fps）、forest8 `shaderlib.inc`/`shadow_map.inc`/`tidewater_main.cpp`/`canopy.inc`（低日光 cascade1/2 legacy shadow-bias 门控 + boat 相机例外 + 灌木保留 40%）、village8 `village.frag`/`wood.frag`（夜灯/木材质）、det8 确定性复核（未改源码：`-View village` 960 抖动根因 = grass 亚像素 GPU 光栅化 + TAA 既有残余）。
- **最终 exe：`build/bin/osgVerse_Game_TideWater.exe` 3,441,664 B @ 2026-12-22 00:22:10 / sha256 `D4C7A53F…B597F1E0`；shader tree 85 files `291DA868…`（fps 优化后；00:22 冻结树 `87EE260D…`，仅 `sky.frag` 不同，旧树 `tmp/final18/shaders-prefps/`）；assets↔build↔backup drift=0。** QA 全程未 build、未改 app 源码；exe 各块前后 sha 一致。
- **20 机位 2560×1267**：**改善 5（sunGlitter −0.54、tLowSun −0.62/+0.0038、swashAbove −1.89/+0.0073、night-beach −1.79/+0.0108、night-pier −1.47）/ 容差内 15 / 回归 0**。实测：beach 17.43/0.8068、pier 27.13/0.5098、village 29.66/0.4772、aerial 25.66/0.4459、palms 30.45/0.6562、sunGlitter 36.43/0.4697、tLowSun 26.94/0.5629、sunFlare 53.20/0.8266、waterline 45.68/0.6273、swashAbove 28.56/0.5533、swashFilm 13.91/0.7943、sunset 12.00/0.8369、sunsetWest 31.33/0.7121、boatHelm 28.36/0.5330、boatFish 58.52/0.3706、under 35.60/0.5124、night-beach 31.82/0.6674、night-pier 35.00/0.5142、night-village 12.32/0.8501、night-aerial 9.03/0.8739。fps 优化后复核：day beach/sunset hash 与矩阵逐位同；night 4 机位指标 4 位小数不变（night-aerial bitmap 逐位同，其余 45/9/271 px 微差）；960 beach 同 hash。
- **960**：beach 960×540 新 hash `EE7B1558…`（×3 + RW0 + PERF0 = 5/5）；960×480 新 `A3B92045…`（×3）；`-View village` 960×540 ×5 = **3 hash**（`8A102258…` / `BB3938C6…`×2 / `12895D32…`×2；152–233 px、max 27–58，既有草叶尖抖动、未修、非阻断）。`--shot` 不读写 settings（s960-settings = `EE7B1558…`）。
- **断言 37/37 PASS**（props 101064v/65053t、colliders 120/74、debris 748、fish 1996）；**fish_check PASS**（与 W16 归一化逐行同）；**board.csv `34D219DA…` / drive.csv `39A04545…` 与 W15/W16 逐字节相同**（0 Jump overboard on board）；panel 167 控件/10 tab/27 PNG、panel-list 168 行 = W16；settings 999×999 拒收 + 10 clamp + 29 键 save/load/env/CLI/nochange；Esc 合成+真实键不退出（T 键生效）；`hud-none-force` 出图；F11/Alt+Enter 全屏↔2400×1350@80,45、1600→1920 面板切换通过；walker OOM=0；112 份日志 OOM=0、GL error=0。
- **fps（fps 优化后）**：shot 2560×1267 **avg 20/20≥60**、**EMA 19/20≥70**（night-aerial 62.99/66.27）；交互全屏 2560×1440 **avg 20/20≥60、EMA 20/20≥70**（min night-aerial 69.57/70.67；steady 19/20，69.87）。修复前 shot 58.25/56.09、ifs 62.76/63.28 → lead `sky.frag` 权重门控后回到 62.99/66.27、69.57/70.67（lead 自测 63.03/67.01、69.16/69.18 EMA 70.39/70.21）。W16：shot avg 20/20、EMA 19/20（night-aerial 62.62/65.75）；ifs EMA 19/20（67.99）。
- 报告 `m2/{coast8,night8,forest8,village8,det8}.md` 已复制；证据 `tmp/m2/qa/wave18/`（`matrix.tsv`、`delta_vs_wave17.md`、`det.tsv`、`ab.tsv`、`recheck.tsv`、`misc.tsv`、`fps_table.md`、`asserts.txt`、`board.csv`/`drive.csv`、`win*/`、`run_*.log`、`freeze_check.txt`）。

## 25. Wave 19（海岸 LUT 标定→fps 回归整块回退；森林 palm 影距/低日光云影门控；村落夜间 ambient/木材质；云量 0.40+夜间 0.49；under 介质深度门控；2026-12-22，QA §25）

- **最终 exe：`build/bin/osgVerse_Game_TideWater.exe` 3,443,712 B @ 2026-12-22 04:24:57 / sha256 `D15D33DD…8AFD5E`；最终 shader tree 85 files `A9AF4164…`（`ocean.frag` = W18 `D9F5FF03…`；assets↔build↔tmp/final19/shaders drift=0）。** 基线 W18 `D4C7A53F…` / `291DA868…`。相对 W18 base 改动的 shader：beauty.frag、grass.vert、shadow_alpha.frag、terrain.frag、wood.frag；app C++：shaderlib.inc、shadow_map.inc、tidewater_main.cpp、tunables.inc（5 agent 改；QA 未 build、未改 app 源码、未 commit/push；全程 exe sha 不变、drift=0）。
- **过程**：首轮冻结树 `1AC41EE5…`（coast9 `ocean.frag` C9M[416]+C9G[720] 大 const LUT）beach 16.56/0.8185 但 shot beach fps **23.63/24.41**（recheck 23.48/20.02）、ifs-beach 22.46/22.60；`TW_FRAMELOG` 显示 frames 2..119 每帧 ~40 ms（osg-render≈35），`TW_HIDE=ocean` → 137.24 avg/255.87 steady ⇒ ocean.frag beach 分支成本（非冷启动/环境）。coast9 整块回退 ocean.frag 到 W18 `D9F5FF03…`（exe 不变）→ 最终树 `A9AF4164…`；beach 恢复 17.03/0.8158，fps shot 91.09/98.76（recheck 91.51/98.87）、ifs 106.97/107.12 与 105.71/105.49。旧证据 `pre-fix-oceanLUT/`。
- **20 机位 2560×1267（最终树，Δ vs W18）**：**改善 10 / 容差内 10 / 回归 0**（首轮 LUT 树 11/9/0；回退使 beach 16.56→17.03/0.8158，改善 11→10）。实测：beach 17.03/0.8158、pier 25.85/0.5197、village 29.13/0.4788、aerial 25.78/0.4460、palms 29.93/0.6585、sunGlitter 36.14/0.4830、tLowSun 24.37/0.5706、sunFlare 41.48/0.8691、waterline 43.37/0.6478、swashAbove 27.08/0.5578、swashFilm 13.48/0.7995、sunset 11.97/0.8374、sunsetWest 27.48/0.7434、boatHelm 28.34/0.5373、boatFish 58.78/0.3738、under 29.50/0.5186、night-beach 31.79/0.6698、night-pier 35.05/0.5127、night-village 12.15/0.8576、night-aerial 9.03/0.8739。改善：pier、village、palms、sunGlitter、tLowSun、sunFlare、waterline、swashAbove、sunsetWest、under。与 5 报告期望 20/20 吻合。目标：beach ≤17.2/≥0.808 ✓（但不再来自 coast9 LUT）；night-village ≥0.855 & village ≤29.55 ✓；swashAbove/tLowSun ✓；sunFlare ✓；under RMSE ✓ / SSIM 0.5186（目标 0.520，差 0.0014 未达）；boatFish 58.78/0.3738（目标 ≤57.6/≥0.376 未达，相对 W18 +0.26/+0.0032，容差内）；det9 village 960 确定性未采纳。
- **960**：beach 960×540 新 hash **`391FAC91…`** ×3+RW0+PERF0 = **5/5**；960×480 新 **`4D4E57EC…`** ×3；`-View village` 960×540 ×5 = **3 hash**（7E9B750E×2 / 0FBE6A99×2 / 1B3E823D；det9 A/B ×5 未通过、默认保持 0、既有非阻断）。首轮 LUT 树 hash（21F28CB4…/076A2551…）已作废，存 `pre-fix-oceanLUT/`。`--shot` 不读写 settings。
- **断言 37/37 PASS**；**fish_check PASS**（1.31 s、18 species/62 groups/1996）；**board.csv `34D219DA…` / drive.csv `39A04545…` 与 W15/W18 逐字节相同**（352/424 行）；panel 167 控件/10 tab/27 PNG/168 行（与 W18 仅差第 35 行云量 0.49→0.4）；settings 999×999 拒收+10 clamp+29 键 save/load/env/CLI/bounds；Esc 合成+真实键不退出（T 生效；start Enter；面板 Tab）；`hud-none-force` 出 `.shell.png`（618,436 B）、`shell-start` 609,387 B（hash=960 beach）；F11/Alt+Enter 2560×1440↔2400×1350@80,45、1600→1920 面板切换通过；walker OOM=0；**`title overlay missing` 全日志 0 条**；OOM=0、GLwarn=0（`invalid primitiveset`×6、`Shader module not found`×183 既有噪声）。
- **专项 A/B（同 exe，bitwise）**：`TW_PALMSHDIST=132` → swashAbove 28.65/0.5527（回 ~W18）、palms 30.12/0.6582；`TW_NHFILL=0` → beach/sunset **逐位=默认**、night-beach 33.58/0.6590；`TW_CLOUDSH=0` → tLowSun **逐位=默认**（低日光云影门控）；`TW_CC=0.49` → sunFlare 53.20/0.8266、waterline 45.68/0.6273 **均逐位=W18**（云量 0.40 是两改善唯一来源；beauty 深度门控在 waterline 为 no-op）；`TW_CC=0.40` night-beach **逐位=默认**（夜云门控回 0.49）；`TW_SBIASLOW=0,0.48,0.56` → tLowSun 23.43/0.5729、swashAbove 28.37/0.5510（非回 W18；默认以 tLowSun +0.94 换 swashAbove −1.29，留作调参取舍）；`TW_UW_OFF=1` 关整个水下介质（waterline 67.92），不能当深度门控探针。
- **fps（最终）**：shot 2560×1267 **avg 20/20≥60**（min night-aerial 62.57）、**EMA 19/20≥70**（night-aerial 66.40；recheck 67.67）；交互全屏 2560×1440 **avg 20/20≥60**（min 68.97）、**EMA 20/20≥70**（min 70.17；night-aerial 3 次 70.34/70.16/70.00，均值 70.17；avg/steady 约 69）、steady 19/20≥70（69.27）。beach 首轮回归已修复（23.63/22.46→91.09/106.97）。其余 18 个 ifs 行沿用首轮同 exe 数据（最终树 bitmap 18/20 逐位同、night-village 562 B/max 9 微抖）。
- 残留：boatFish/under-SSIM 目标未达（容差内）；beach 改善被回退（容差内，目标仍达）；village 960 3 hash/5 既有；night-aerial shot EMA 19/20、ifs EMA 贴线（最小 70.00）；`TW_SBIASLOW` 取舍。报告 `m2/{coast9,village9,forest9,det9,misc9}.md` 已复制；证据 `tmp/m2/qa/wave19/`（+ `pre-fix-oceanLUT/`）。

## 26. Wave 20（coast10 6×3 局部均值 LUT 对比压缩；misc10 云量相机门控 + under 介质色调；village10 摊位夜间项；forest10 低日光阴影偏置分带 + 冠层低日光项；2026-12-28，QA §26）

- **最终 exe：`build/bin/osgVerse_Game_TideWater.exe` 3,448,832 B @ 2026-12-28 02:31:35 / sha256 `C5902D85…06BADCE2`；最终 shader tree 85 files `FC25CB27…`（assets↔build↔tmp/final20/shaders drift=0；`tmp/final20/exe` 同 hash）。** 基线 W19 最终 `0DAEFE57…` / `E116D502…`（`tmp/final20/baseline.md`）。相对 W20 base 改动的 shader（5）：beauty.frag（under 介质色调）、ocean.frag（coast10 6×3 LUT）、wood.frag（village10 摊位夜间）、canopy.frag/canopy_imp.frag（forest10 低日光冠层）；app C++/inc：tidewater_main.cpp、tunables.inc（云量相机门控）、shaderlib.inc、shadow_map.inc、canopy.inc（低日光阴影偏置分带/冠层）。4 agent：coast10/misc10/village10/forest10；**QA 未 build、未改 app 源码、未 commit/push、未动根 README；全程 exe sha 不变、drift=0**。
- **20 机位 2560×1267（冻结树，Δ vs W19）**：**改善 2（tLowSun、under）/ 容差内 18 / 回归 0**；**20/20 与 4 报告期望吻合**。实测：beach **16.90/0.8191**、pier 25.85/0.5197、village 29.13/0.4788、aerial **25.66/0.4459**、palms 29.93/0.6585、sunGlitter 36.14/0.4830、tLowSun **23.26/0.5748**、sunFlare 41.48/0.8691、waterline 43.37/0.6478、swashAbove 27.08/0.5578、swashFilm 13.48/0.7995、sunset 11.97/0.8374、sunsetWest **27.46/0.7434**、boatHelm 28.34/0.5373、boatFish **58.52/0.3706**、under **25.14/0.5514**、night-beach 31.79/0.6698、night-pier 35.05/0.5127、night-village **12.05/0.8589**、night-aerial 9.03/0.8739。逐字节 vs W19：10/20 完全相同（pier/village/palms/sunGlitter/sunFlare/waterline/swashAbove/swashFilm/boatHelm/night-beach）；微小字节差但指标逐值同：sunset 6,206 B、night-pier 12 B、night-aerial 6,767 B；sunsetWest 159,773 B（Δ−0.02）。目标：coast10 beach ≤17.0/≥0.817 ✓ 且 **shot beach avg 89.11 ≥85 ✓**、ifs-beach 105.04/107.27 ✓；misc10 under RMSE ✓/SSIM ✓、boatFish RMSE 回 58.52 ✓（SSIM 0.3706 vs ≥0.376 未达，已披露）、aerial RMSE ✓（SSIM 0.4459 vs ≥0.4460 差 0.0001）、boatHelm 逐位不回落；village10 night-village RMSE ✓（SSIM 0.8589 vs 0.8595 差 0.0006）、village/night-pier 逐值不变；forest10 tLowSun ≤24.0/≥0.573 ✓、swashAbove 未达（27.08/0.5578，逐位=基线、无回归）、palms 逐位不变。
- **960**：beach 960×540 新 hash **`63911EFC…`** ×3+RW0+PERF0 = **5/5**（与 lead 快测一致）；960×480 新 **`745BB41A…`** ×3；`-View village` 960×540 ×5 = **3 hash**（DE7A6186×2 / 0FBE6A99×2 / 7E9B750E×1；集合变、既有非阻断）。`--shot` 不读写 settings（s960-settings hash = 默认 960 beach）。
- **断言 37/37 PASS**；**fish_check PASS**（1.33 s；18 species/62 groups/1996；bin 3,870,004 B 逐字节、0 token diff）；**board.csv `34D219DA…` / drive.csv `39A04545…` 与 W15 逐字节相同**（352/424 行）；panel 167 控件/10 页/27 PNG/168 行（与 W19 逐字节）；settings 999×999 拒收+10 clamp+29 键（`settings_qa.ini` 724 B `56ED2F5C…` 与 W19 逐字节）；Esc 合成+真实/面板顺序/start 不退出且 T 生效；F11/Alt+Enter 2560×1440↔2400×1350@80,45、1600→1920 面板切换；`hud-none-force` 出 `.shell.png` 611,884 B（`shell-start` 609,378 B；hash=960 beach）；walker OOM=0；**`title overlay missing` 0 条**（112 日志）；OOM=0、GLwarn=0、linkFail=0（`build/sdk/shaders/*.module.glsl not found` 每 shot 6 行、`invalid primitiveset`×6 既有噪声）。**`tools/run_tidewater.ps1 -Res 960x540 --shot <abs>` 启动成功**（exit 0、122 帧/108.42 fps、默认机位出图 `rt960.bmp_0.bmp`）。
- **专项 A/B（同 exe，bitwise）**：`TW_CCGATE=0` → aerial 25.78/0.4460、boatFish 58.78/0.3738（门控开 −0.12/−0.26）、boatHelm `0FA1B958…`/tLowSun `2BEBB3EF…`/under `0BFCAF04…` 逐位=默认；`TW_NHFILL=0` → beach/sunset 逐位=默认、night-beach 33.58/0.6590；`TW_PALMSHDIST=132` → swashAbove 28.65/0.5527、palms 30.12/0.6582（与 W19 同 A/B 逐位）；`TW_CLOUDSH=0` → tLowSun 逐位=默认；`TW_CC=0.49` → waterline 45.68/0.6273、sunFlare 53.20/0.8266 **均逐位=W18**（云量 0.40 是两改善唯一来源；beauty 深度门控在 waterline 为 no-op）；`TW_CC=0.40` → waterline/night-beach 逐位=默认（夜云门控回 0.49）；`TW_SBIASLOW=0,0.48,0.56` → tLowSun 逐位=默认（新分带门控在 z=0.137 已为 0；forest10 §3.1 的 23.43 是基线 exe 探测）、swashAbove 28.37/0.5510（0.40–0.50 带 legacy 偏置生效，与 W19 同 A/B 逐位）。
- **fps（冻结树，安静串行）**：shot 2560×1267 **avg 20/20≥60**（min night-aerial 64.02）、**EMA 19/20≥70**（night-aerial 67.28；W19 66.40）；**beach 89.11/99.91 未回落**（W19 91.09/98.76）。交互全屏 2560×1440 **avg 20/20≥60**（min 68.86）、**EMA 19/20≥70**（night-aerial 首跑 69.80，recheck ×3 69.75/70.15/69.93，均值 **69.91**，1/4≥70；W19 20/20、min 70.17 贴线）、**steady 19/20**（night-aerial 69.05）；beach 105.04/107.27/106.16。本轮无冷启动异常（首机位正常）。
- 残留：ifs EMA night-aerial 69.91（严格 20/20 门槛差 0.2，既有贴线边缘，非 shader 成本回归）；aerial-SSIM 0.0001 / boatFish-SSIM 0.0064（RMSE 已回）/ night-village-SSIM 0.0006 / swashAbove 目标未达（均无回归）；village 960 3 hash/5 既有；`TW_SBIASLOW` 在最终树语义澄清；F11 证据跑自动保存默认等价 `build/bin/tidewater_settings.ini`（4 次 724 B），QA 收尾已删除恢复冻结状态（`tidewater_settings_autosaved.ini` 留档）。报告 `m2/{coast10,misc10,village10,forest10}.md` 已复制；证据 `tmp/m2/qa/wave20/`（`matrix.tsv`、`delta_vs_wave19.md`、`det.tsv`、`ab.tsv`、`misc.tsv`、`fps_table.md`、`asserts.txt`、`fish_check.txt`、`board.csv`/`drive.csv`、`panel-list.tsv`、`win*/`、`fs-toggle*`、`run_*.log`、`freeze_check*.txt`、`p1600_*.png`）。
