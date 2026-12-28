# Tidewater 复刻差距评估与下一阶段计划（审阅稿）

> **Wave 20（2026-12-28）**：同步上游 `ff162591`（PR #38 已合并 + post-merge 修复；根 run_tidewater.ps1 上游删除 → 迁到 tools/run_tidewater.ps1）；coast10 6×3 小 LUT + e=0.80 → beach 16.90/0.8191（shot beach 89.1、ifs 105.0 未回落）；misc10 → under 25.14/0.5514、aerial 25.66、boatFish 58.52；village10 → night-village 12.05/0.8589；forest10 高度带门控 + 冠层低日光 → tLowSun 23.26/0.5748；最终 exe **02:31:35 / 3,448,832 B / `C5902D85…`**，shader 树 `FC25CB27…`；QA §26：0 回归 / 2 改善 / 18 容差内；960×540 `63911EFC…`。
>
> **Wave 19（2026-12-22）**：云量 0.49→0.40（夜回 0.49）→ sunFlare 41.48/0.8691；beauty 深度门控 → under 29.50/0.5186、waterline 43.37/0.6478；低日光云影门控 → tLowSun 24.37/0.5706；棕榈 alpha 影 twin 距离 132→75m → swashAbove 27.08/0.5578；村落夜间 terrain ambient + Joe/栈道白天 → night-village 12.15/0.8576、village 29.13/0.4788；title overlay 警告清零。beach-only 屏幕空间 LUT 曾 16.56 但 beach fps 22–24 → 已回退 ocean.frag（beach 17.03/0.8158，fps 恢复）。最终 exe **04:24:57 / 3,443,712 B / `D15D33DD…`**，shader 树 `A9AF4164…`；QA §25：0 回归 / 10 改善 / 10 容差内；960×540 `391FAC91…`。
>
> **Wave 18（2026-12-22）**：海岸浪带屏幕空间标定（beach 17.43/0.8068）+ 夜间低仰角云层填充（night-beach 31.82/0.6674、night-pier 35.00/0.5142）+ 低日光阴影 bias/灌木 40% + boat 例外（tLowSun 26.94/0.5629、swashAbove 28.56/0.5533）+ 村落 day/night（village 29.66/0.4772、Joe 冰台 27→23）+ nhf 提前退出 fps 修复（night-aerial shot 63.03/67.01，交互 EMA 70.67）；最终 exe **00:22:10 / 3,441,664 B / `D4C7A53F…`**，shader 树 `291DA868…`；QA §24：0 回归 / 5 改善 / 15 容差内；960×540 `EE7B1558…`；`-View village` 960 抖动根因=grass 亚像素 GPU 光栅+TAA（未修）。
>
> **Wave 17（2026-12-21）**：同步上游最新 master `7dec046a`；仓库改为上游根布局（`applications/game_tidewater/`、`assets/shaders/tidewater/`、`build/`，去掉 `osgverse/` 包装）；`shaderlib.inc` 合并上游 `std::string` 分段 + 保留 `twFog` 修复；重建 exe **17:28:35 / 3,437,568 B / `865237AB…`**，960×540 `3E36507A…`，20 机位复测 18/20 完全相同（night-beach 33.61/0.6566、night-pier 36.47/0.5072 容差内）。
>
> **Wave 16（2026-12-20）**：已同步上游 `f524d9a0` 后继续收残余：海岸白带/左水带（安全视角门控）、夜间云采样倾角、山坡高日光地毯/冠层暗部、Joe 灯侧墙/冰台/C 远窗、Esc 退出根因/设置夹取/面板截图；最终 exe **15:35:35 / 3,435,008 B / sha256 `1CA9F6FB…90A4F64B`** + shader 树 `2CB33B34…`；QA §21：**0 回归 / 3 改善（aerial 25.74、night-beach 33.58、night-village 12.40）/ 17 容差内**；960×540 `3E36507A…`。
>
> **Wave 15（2026-12-17）**：已同步王锐最新上游 master `f524d9a0`（PR #36 已合并；app 移到 `applications/game_tidewater/`，自动资产下载，Linux/GLES/reef 修复）；最终 exe **17:47:31 / 3,430,400 B / sha256 `0A4714CF…12496B`** + shader 树 `2C74FE76…`；QA §20：**0 回归**；night-village **13.03/0.8481**、night-aerial **9.03/0.8738**、aerial **25.66/0.4459**、beach **17.43/0.8068**；960×540 hash `D0E9D947…`（960×480 `29347F2C…`）；新 PR #37。

> 本文件只做审计与规划，**没有修改演示源码**。本轮新增的内容全部在 `tmp/`（参考截图、对比图、脚本、8 份审计报告）；`reference/src/engine/index.js` 已从被改过的 shim 恢复为上游原版（详见 §2.1）。
>
> 结论先行：现在的问题不是“再修几个像素”，而是三类问题叠在一起——**外部资产缺失、多个渲染系统只是近似/半实现、验收与排查流程本身不可靠**。如果继续按截图单点修补，会反复返工；建议先做一轮“可信基线”，再按视觉优先级逐系统复刻。

### 决策记录（2026-12-14）

- **范围**：用户已确认 **不做 M3 游戏层**（钓鱼循环/交易/存档/HUD 完整版等），**M0–M2 全部做**。M2 的 App 外壳（loader/start/FPS/控制说明）、玩家交互（碰撞、上船/掌舵）、音频、夜景/局部灯均在范围内。
- **天空基线（默认决策，可回退）**：以**参考代码默认 `SkyProClouds`**（即实际运行参考应用时看到的云）为验收基线；旧 `Clouds.js`（README/`docs/screenshot*.jpg` 的外观）作为可选兼容项，待 M1 云重建稳定后再评估是否追加 `oldClouds` 开关。这样可以用 `tmp/refstills/` 的当前参考静帧直接验收。
- **资产策略**：从上游 `reference/public`（MIT/CC0）拉取并转换到 `assets/`，用 `tools/assets/` 脚本可重复生成；保留 `CREDITS.md`；转换后的资产不提交 git（与现有 MANIFEST 约定一致），仓库只提交脚本、清单与小型参考静帧。
- **音频技术路线**：不新增第三方库/独立 target；先用 Win32 自带 API/MCI 恢复 3 层环境声并加事件音；完整位置音频在 M2 用 Win32 软件混音实现（如遇必须新增依赖再单独请示）。
- **验收**：固定机位/固定 T0/固定 dt；以参考静帧的视觉+统计指标 + 资产日志断言为准，不要求 WebGPU→GL 的 bit-exact。
- **面板**：保留中文面板（当前是参考控件的超集），修正布局/截断/默认值，并补齐参考里缺失的控件；不缩回 47 控件。

### 执行状态（滚动更新）

| 里程碑 | 状态 | 备注 |
|---|---|---|
| M0 可信基线与资产恢复 | **完成**（2026-12-14，commit `80ef8e9f`） | 6 个工作包全部落地：鲸鱼/音频/props/signs/鱼/确定性/TW_DBGVIEW/对拍套件。验收：两次 beach 960×540 输出 SHA256 相同 `6FA357B8…`；`fish 62 groups / 1996`；`whale model: 3469416 B`；`scanned props loaded: 14`；`audio: 3/3 layers started`；仅剩 `title overlay missing`（退役项）。对拍基线（2560×1267，exe 19:01:00）：**beach RMSE 27.63 / SSIM 0.5997**（sky delta −22.1/−22.3/−20.5，horizon 38.81/0.4802，fg 13.36/0.4381）；**pier RMSE 35.11 / SSIM 0.4471**（horizon 37.71/0.2763，fg 32.83/0.2588）。参考侧噪声地板约 0.7 RMSE。 |
| M1 主视觉 | **Wave 20 完成 + QA 验收通过（§26）**（2026-12-28 02:31，exe 3,448,832 B / `C5902D85…`；Wave 19 04:24 exe 3,443,712 B / `D15D33DD…`；Wave 18 00:22 exe 3,441,664 B / `D4C7A53F…`；Wave 17 17:28 exe 3,437,568 B；Wave 16 15:35 exe 3,435,008 B / `1CA9F6FB…`；Wave 15 17:47，exe 3,443,712 B / `D15D33DD…`；Wave 18 00:22 exe 3,441,664 B / `D4C7A53F…`；Wave 17 17:28 exe 3,437,568 B；Wave 16 15:35 exe 3,435,008 B / `1CA9F6FB…`；Wave 15 17:47，exe 3,441,664 B / `D4C7A53F…`；Wave 17 17:28 exe 3,437,568 B；Wave 16 15:35 exe 3,435,008 B / `1CA9F6FB…`；Wave 15 17:47 exe 3,430,400 B / `0A4714CF…`；已同步上游 f524d9a0；Wave 14 16:17 exe 3,392,512 B / `8915CAA5…`；Wave 13 14:18、Wave 12 08:38、Wave 11 07:02、Wave 10 `514dbf83`；Wave 9 `cd794554`、Wave 8 `82600130`；Wave 6 `0e9efe53`、Wave 5 `e325e923`、Wave 4 `17a85e07`、Wave 2 `c7ca8d2e`/`109b2189`） | 已完成：**后处理**（AO、bloom 9、meter、final、AirHaze、LensDroplets、LensFlare.js、MotionBlur 0.5、FXAA；**TAA 默认开 + renderScale 0.8（TAAU-like）**；真 TAAU 实现但默认 0 `TW_TAAU=1`）；**光照/阴影**（SH9、ground bounce、云影、夜间、alpha-cutout palm/broadleaf、canopy proxy、512² 山影）；**地形**（沙面/detail/wrack/风纹/swash/湿沙；rock-plane 打包与 mask x 镜像修复；**Wave7 逐像素参考 seabed（bed sand/seagrass/rubble/reef flat/湿沙；RG8 掩膜纹理）**；`OCEAN_BEDCOVER 0.4→0`；**waterAbsorption 恢复参考 0.42/0.075/0.035**）；**植被**（canopy、蕨、草、palm/young、参考 broadleaf、palm far LOD、风、树皮法线）；**村落**（14 PBR maps、vdata、7 材质）；**海面/水体**（白板、FFT、SeaDetail、保守 ShoreSim、WakeSim、船 PBR；`sceneViewZ` 修复 → 折射/SSR/Snell 复活 + sink 衰减；吸收修复）；**岩石/杂物**（366 岩石 + 768 浮木/贝壳/椰壳/海藻/杂物 + 480 卵石 + Wave7 Props/冲浪板+桨/拖网圈/浮球 + 4m cell 相机跟随 PebbleField + 湿岩/潮线）。**最终 2560（exe 15:35:35 + 新 shader，QA Wave16 §21 验收（已同步上游 f524d9a0）；默认 rs0.8+TAA+半分辨 scene copy+TW_RENDERWARM=4；Wave8 bench EV + Wave9 reef/sandK + Wave11 palm/village/panel + Wave12 shore/canopy/plaza + Wave13 scatter/海岸倒影/夜灯/性能 + Wave14 山坡 carpet/白带/夜灯/面板/全屏/帧率 + Wave15 夜雾修复/远冠暖调/白带 tone/村落细节/walker OOM/设置持久化）**：beach **17.43/0.8068**、pier **27.11/0.5098**、village **29.66/0.4772**、aerial **25.66/0.4459**、palms **30.45/0.6562**、sunGlitter 36.97/0.4674、tLowSun 27.56/0.5591、sunFlare **53.20/0.8266**、waterline 45.69/0.6273、swashAbove **28.56/0.5533**、swashFilm 14.26/0.7931、sunset 12.00/0.8372、sunsetWest 31.30/0.7120、boatHelm **28.36/0.5329**、boatFish 58.52/0.3703；`-Shot under` **35.60/0.5124**；night-beach **31.82/0.6674**、night-pier **35.00/0.5142**、night-village **12.32/0.8501**、night-aerial **9.03/0.8737**；960×540 默认 hash `EE7B1558…2E532679`（×3+RW0+PERF0 一致；960×480 `A3B92045…`；`TW_RENDERWARM=0`/`TW_PERF=0` 同 hash；QA Wave18：0 回归/5 改善/15 容差内、37/37 断言、fish_check、board+drive、面板 167/F1 全中文/全屏/设置/ Esc 修复/walker OOM=0、可交付；village 960 既有抖动见 §21.2）。报告 `docs/fidelity/m2/{seabed,polish,taa2,perf,taa,water,rocks,broadleaf,post2,shadow}.md`。**未完成**：aerial 深水 G/B；真 TAAU 默认 0；海岸——白带右段 1500–2100 仍 +12–23R、右侧卷唇/绿 tube 未做、左水带 x0–900 +22–32R（leftBay 回退，保 pier）、底缘 foam 仍稀、湿膜 40m 投影；tLowSun 左山丘仍偏暗（容差内 +0.24）；night-beach RMSE −0.21 / night-pier −0.22 未达旧目标；sunset +0.24 / sunsetWest +0.12 容差内；Joe 灯侧墙仍 56 vs 88、冰/台面 41 vs 22；C 远窗暗墙；canopy 远冠/impostor 偏软；交互 prepass 1 帧滞后；非默认船手感仅 A/B 记录；合成 PostMessage 发过 Esc 后按键失效待真键盘复核；TAAU 默认 0；NPC/M3 不做；Windows-only。 **60fps（Wave 15，QA 无并发负载）**：shot 2560×1267 avg≥60 20/20（min 62.62）、EMA≥70 19/20（night-aerial 65.75）；交互全屏 2560×1440 avg≥60 20/20（min 66.93）、EMA≥70 19/20（night-aerial 67.99，W15 20/20 未保持；热/环境漂移见 §21.3）。 |
| M2 系统与氛围 | **Wave 20 完成 + QA 验收通过**（2026-12-28 02:31，exe 3,448,832 B；Wave 19 04:24 exe 3,443,712 B；Wave 18 00:22 exe 3,441,664 B；Wave 17 17:28 exe 3,437,568 B；Wave 16 15:35 exe 3,435,008 B；Wave 15 17:47，exe 3,443,712 B；Wave 18 00:22 exe 3,441,664 B；Wave 17 17:28 exe 3,437,568 B；Wave 16 15:35 exe 3,435,008 B；Wave 15 17:47，exe 3,441,664 B；Wave 17 17:28 exe 3,437,568 B；Wave 16 15:35 exe 3,435,008 B；Wave 15 17:47 exe 3,430,400 B；已同步上游 f524d9a0；Wave 14 16:17 exe 3,392,512 B；Wave 13 14:18；Wave 12 08:38；Wave 11 07:02；Wave 10 `514dbf83` + `0e9efe53` + `e325e923` + `63a96436`；Wave 4 `17a85e07`、Wave 3 `fc7b41c9`/`430d58f7`） | 已完成：**life/礁石**（26,102 实例/1.92M verts；reef；鲸 breach/slick（Wave7 9×7 网格+撕边/Fresnel/泡沫）/casters；鸟 33、AirMotes 3000、ShadowBlobs、鸟返航落栖、鲸 escort/remora 验收）；**App 外壳**（keyart/loader/HUD+E 提示/F1/P 拍照/9-tab+声音/页脚；默认 shot 隐藏）；**夜景/局部灯/手电**（星/月/102 源/nearest 8/船灯/手电；夜 33.58/0.6569、36.54/0.5076、12.40/0.8501、9.03/0.8737）；**玩家**（120 boxes/74 cyl + 71 岩石柱；walk/swim/deck/boat；E/V/WASD）；**音频**（35/35、16+9、脚步/水花/引擎/鲸歌/鸟虫/浪/水下 LP）；**鱼**（18 mode、615 行、LOD、prepass 修复、62/1996、**Wave7 启动预热**消除首帧 1.4s）；**尾迹/船**（WakeSim 并入 ocean、船 PBR/玻璃/灯；boatHelm 28.38/0.5328、boatFish 58.49/0.3703）；**TAA**（默认开；真 TAAU 实现 `TW_TAAU=1` 默认 0；bloom 9 默认 `TW_BLOOMLEVELS`；walk/drive 无重影）；**性能**：OMP passive、FFT/3、renderScale 0.8、vsync off、fish 预热、`TW_PROF/TW_SKIPCAMS/TW_RMCAMS/TW_HIDE/TW_FFT_FREEZE/TW_TAAU/TW_BLOOMLEVELS/TW_NOPREWARM` 诊断；2560 shot **beach 94.4/99.0 avg/EMA**、pier 93.4/101.9、village 92.0/100.7、palms 102.1/111.7、boatHelm 90.7/101.0、under 98.2/111.3、waterline 92.3/101.3、aerial 73.1/77.2、tLowSun 71.9/76.4、night-aerial 64.6/68.8；**交互全屏 2560×1440 avg/EMA 20/20（min 69.97/70.91）**；`TW_RENDERWARM=4` + 交互半频 prepass + 树影代理关；`TW_VSYNC=1` 本机 avg 46。**未完成**：TAAU 默认（village SSIM 差）、24 aux camera 裁剪（bloom 裁剪收益仅 0.22ms）、面板 6 tab/47、鲸 slick 仍贴片、boatFish SSR 橙斑（Wave6 已消失）、`TW_EYE` 鲸鱼近距离崩溃（未复现）、aerial/tLowSun 余量、默认 vsync off 撕裂取舍。报告 `docs/fidelity/m2/`。 |
| M3 游戏层 | **不做**（用户确认） | 钓鱼循环/交易/存档/完整 HUD/角色不在范围。 |

执行工具：`tools/build.ps1`（串行锁构建 + shader 同步）、`tools/shot.ps1`（截图/机位）、`tools/ref_capture/`（参考采集 + 对比）、`tools/assets/`（资产生成）。M0 报告归档 `docs/fidelity/m0/`，M1 Wave 2 / M2 报告归档 `docs/fidelity/m1/`、`docs/fidelity/m2/`，审计报告在 `docs/fidelity/audit/`。

---

## 0. 一页结论

1. **当前构建不是“资产完整版”**。`assets/` 里只剩 `clouds/cloudshape64.raw`，日志明确缺：props 图集/招牌图集/`props_catalog`/14 个扫描道具、鲸鱼 4 件资产、全部音频、标题叠图。于是：扫描道具 0 个、鲸鱼从未渲染、游戏全程静音、Joe 摊招牌变灰、标题卡默认关闭（`build/live10.log`）。这解释了用户看到的大量“细节没复刻”。
2. **参考源码之前被改过。** 上游 `reference/src/engine/index.js` 被换成了禁用 ColorManagement 的兼容 shim，鱼等 bake 用它生成（礁石用 `pow(c,2.2)`、叶簇基本不受影响，但鱼确认受污染）。恢复上游后重跑鱼 bake，颜色字节差异 **575,125 / 3,870,004**（首顶点 0.7765→0.5647）。鱼当前把 sRGB 当线性 albedo 用，颜色偏亮/去饱和。这不是“参考如此”，是真 bug。
3. **多处旧结论需要修正**：`g_5/g_12/g_26/wd_*` 是 `TW_WATER_DEBUG` 的调试通道图，不是正常画面，不能用来判断海面失效；`RUN.md §24` 的礁石 surface-id 偏差是**工具端**误诊（移植版 typeTable 与参考一致）；参考默认云系统是 `SkyProClouds`（App.js:120），而 README/`docs/screenshot*.jpg` 展示的是旧 `Clouds.js`（`?oldClouds`）——**参考截图和参考代码默认不是同一个云系统**。
4. **已经有一套可复现的参考对拍管线。** 本轮在 headless Chrome + WebGPU 上跑通了参考应用，已抓 16 个 `DebugViews` 机位的 2560×1267 参考静帧（`tmp/refstills/`），并用同一机位渲染了移植版（`tmp/parity/`）。这比继续凭印象调参可靠得多。
5. **建议范围**：先把“场景视觉”复刻到可验收（M0–M1），再补系统/夜晚/音频/App 外壳/交互（M2），**完整游戏层单独立项**（M3，参考 17 个 game 模块，约 55–85 人日，不含已完成的渲染/资产）。如果用户的目标是“可玩的完整游戏”，应在 M1 结束前明确，否则 game 层会吞掉全部预算。
6. **最值得先做的 10 件事**（详见 §5）：可信基线（确定性截图/资产恢复/对拍机位）→ 鲸鱼+鱼群修复 → bloom 太阳方点 → 海面泡沫饱和 → 云目标裁决与重建 → 光照间接光地基（环境探针/地面反弹/AO）→ 沙面逐像素材质 → 植被配色/蕨类/沙丘草 → 村落/道具材质 → 夜景与局部灯。

---

## 1. 本轮取证（可复现）

### 1.1 参考源码补全与修正

- 从上游 `dgreenheck/tidewater@main` 补全了 `reference/src`（211 个条目）、`reference/public`（52.3 MB，含音频/鲸鱼/道具/角色/杂物）、`reference/docs`、`reference/tools`。
- 校验脚本：`tmp/check_ref_sync.mjs`。当前 `src/` 与上游 git blob 哈希 **0 处不一致**。
- `reference/src/engine/index.js` 原本是旧 shim（禁用 ColorManagement），现已恢复上游；旧 shim 备份在 `tmp/ref_engine_index_shim.js`。**Node bake 工具若重新运行，将看到真实颜色管理后的结果**（这正是鱼 bake 需要重做的原因）。

### 1.2 参考静帧与对比

- 参考静态服务器 + 截图收集器：`tmp/refharness.mjs`；Chrome 驱动：`tmp/refcap.cjs`；BGRA→PNG：`tmp/bgra2png.cjs`。
- 已抓参考机位（2560×1267，`Bench.shots` 的 dt=0 冻结语义）：`beach / pier / sunGlitter / village / underwater / aerial / palms / boatFish / boatHelm / sunset / sunsetWest / waterline / swashFilm / swashAbove / shallowSeabed / pierShallows`，在 `tmp/refstills/`。
- 移植同机位渲染（由参考 `DebugViews` 换算 `TW_EYE`/`TW_TOD`）：`tmp/parity/port-*.png`；并生成了并排对比图 `tmp/parity/cmp_*.png`。
- 关键对比（左参考、右移植）：

![beach 对比](tmp/parity/cmp_beach.png)

![village 对比](tmp/parity/cmp_village.png)

### 1.3 8 路源码审计

| 领域 | 报告 | 关键结论（摘要） |
|---|---|---|
| 海面/水体 | `tmp/audit/ocean.md` | 白片=泡沫 coverage 饱和成白板（`ocean.frag:339-380`），不是碎浪/生物节点；另有云反射纹理单元冲突、浪高滑杆无效、单帧截图时钟不确定；缺 RefractionPass、WakeSim 并入水面、水线 split、CDLOD |
| 天空/云/后处理 | `tmp/audit/sky-post.md` | 云是“SkyProClouds 缩减版 + 自制卷云”的混合体；64 步 vs 参考 256 步/lattice；太阳白方点=单遍 16-tap bloom 复制太阳盘面；无 TAAU/SMAA、无真 GTAO、无 AirHaze、无 Environment 探针、无星空/月亮 |
| 地形/沙面/岩石/杂物 | `tmp/audit/terrain.md` | 高度场逐位忠实；沙面材质退化为顶点色+4 m 平铺，缺 wrack/贝壳/风纹/swash 蕾丝/参考湿沙；Rocks/Debris 整块没有；静态 1.6 m 网格 vs 参考 CDLOD 0.2 m 近景 |
| 植被 | `tmp/audit/vegetation.md` | 位置/数量忠实，但棕榈/香蕉/蕨/草仍是旧自研替身；棕榈叶面积约参考 1/3，蕨冠幅 0.5 m vs 2 m，沙丘草密度约 1/4；sRGB 当线性 + 压暗增益导致发黑；阴影分组反了 |
| 村落/道具/结构 | `tmp/audit/village-props.md` | 几何 layout 忠实，但材质层整体未复刻（无 TextureBaker 14 张 PBR；vdata 丢弃）；扫描道具 0 个；footprint 过滤丢 45.5% 几何；S1 精确几何被手搓版替代；栈道/码头细节退化 |
| 生命/载具 | `tmp/audit/life.md` | 鲸鱼 0 渲染（缺资产）；鱼群表名/模型列错→51 群/738 尾（参考 62/1996）；鱼颜色空间错；礁石静态 bake 只 12% 覆盖；用错鸟类系统（孤儿 `Gulls.js`，非 `Birds.js`）；尾迹/鱼材质/浮尘缺失 |
| 光照/阴影/局部灯 | `tmp/audit/lighting.md` | 总曝光已对齐；夜近似全黑（无月亮/星空/局部灯/手电）；阴影 caster 无 alpha（蕨/棕榈投方块影）、树冠代理未挂、远级联 bias 数米；缺 Environment SH9/prefilter、地面反弹错、AO 乘到直射光 |
| UI/音频/游戏 | `tmp/audit/ui-audio-game.md` | 整层“游戏外壳”缺失：loader/keyart/start/HUD/F1/T/M/P/L 等；无碰撞、不能上船/掌舵；音频 43 ogg 未接；17 个 game 模块 0 行；设置面板 8 tab/129 控件与参考 6 tab/47 控件不一致，且默认海况值错（Breezy 应为 wind 7/chop .90） |

---

## 2. 现状差距总览

### 2.1 为什么之前“修不完”

| 问题 | 证据 | 影响 |
|---|---|---|
| 单帧截图不确定 | `tidewater_main.cpp:3094-3108`：单帧模式仍用墙钟 dt，只有 `TW_SEQ` 才固定 dt；注释声称的固定 1/60 只对序列成立 | 同机位两次 A/B 的浪/泡沫/粒子相位不同，结论互相矛盾（旧 `g_*` 排查即如此） |
| 调试通道被当成正常画面 | `TW_WATER_DEBUG` 输出通道图：`g_5`=泡沫场、`g_12`=反射项、`g_26`=coverage/foam/ww；文件名数字对应调试分档（5/12/13/26） | 把“白片”误判为海面整体失效；实际正常画面是青绿海水（`tmp/audit/ocean/t012.png`） |
| 参考源码被 shim 改过 | 旧 `reference/src/engine/index.js` 4912 B vs 上游 456 B | 鱼/礁/叶簇 bake 的颜色空间不可信；鱼已确认受污染 |
| 资产不在位 | `build/live10.log` 的 7 类 missing | 扫描道具/鲸鱼/音频/招牌/标题从未加载，无从复刻 |
| 云目标混合 | port 存活路径=SkyProClouds 缩减版 + 自制卷云；截图目标=旧 Clouds.js | 无论按哪个目标都不合格，且“该不该有卷云”无法验收 |
| 没有统一对拍体系 | 此前只有零散 `TW_EYE`/截图，没有参考静帧和固定机位 | 修改无法回归；旧 `REPORTxx` 文件也不在仓库里 |

### 2.2 子系统完成度（粗估，按“参考画面/行为”的可见覆盖）

| 子系统 | 数据/几何 | 渲染/材质 | 系统/行为 | 说明 |
|---|---|---|---|---|
| 地形 | 95% | 35% | 60% | 高度/mask 忠实；沙面材质/岩石/杂物/CDLOD 缺 |
| 植被 | 95% | 35% | 50% | scatter/canopy 忠实；palm/fern/grass 替身、阴影/配色问题 |
| 村落/道具 | 65% | 15% | 40% | layout 忠实；PBR 材质/扫描道具/S1/广场缺 |
| 天空/云 | 70% | 45% | 40% | 大气 LUT 忠实；云 trace/卷云/夜景/环境探针缺 |
| 海面 | 70% | 45% | 45% | 谱/光学公式忠实；泡沫饱和/折射/尾迹/水线/CDLOD 缺 |
| 光照/阴影 | 40% | 30% | 20% | 曝光对齐；间接光/山影/云影/局部灯/夜间缺 |
| 生命/载具 | 50% | 35% | 30% | 船/鱼/礁几何强；鲸鱼 0、鱼群表/颜色、鸟、尾迹、鱼材质缺 |
| App 外壳/UI | 30% | 40% | 10% | 只有面板；loader/start/HUD/交互/控制表缺 |
| 音频 | 0% | 0% | 0% | 43 段录音未接、3 层 wav 不存在 |
| 游戏层 | 0% | 0% | 0% | 17 个 game 模块未移植 |

> 百分比是主观的“观感覆盖”粗估，只用于排优先级，不作为验收指标。真正的验收见 §6。

---

## 3. 总体路线图

原则：**先可信基线，后视觉系统；先间接光地基，后材质/调色；先资产，后调参；先可复用系统，后一次性细节。**

| 阶段 | 目标 | 内容 | 预计（单人 / 并行 agent） |
|---|---|---|---|
| **M0 可信基线与资产恢复** | 让“测得的差异”可信，让缺失的东西回来 | 确定性截图、参考静帧/机位套件、资产 bootstrapping、鲸鱼/鱼群修复、S 级确定性 bug、文档清理 | 约 1 周 / 2–4 轮 |
| **M1 主视觉复刻** | 默认/常见机位“像参考” | bloom/曝光/AO、云、间接光地基、海面、沙面+海滩杂物、植被、村落/道具材质、材质 PBR | 约 6–9 周 / 5 路并行约 2–4 周 |
| **M2 系统与氛围** | 水下/夜晚/交通/声音/交互完整 | 夜景+局部灯/手电、TAAU/GTAO/AirHaze/flare/droplets、礁石覆盖、鱼行为/材质、鸟类、尾迹、音频、App 外壳与玩家交互 | 约 4–6 周 / 并行约 2–3 周 |
| **M3 游戏层（可选）** | 变成可玩的钓鱼游戏 | 钓鱼循环、HUD/cooler/log、Joe/Marta、商店、指南、小地图、存档、角色 | 55–85 人日（另立里程碑） |

> 同一阶段内很多任务可以并行，但**有依赖顺序**；§4 的任务表标注了依赖。

---

## 4. 任务清单

### 4.1 M0：可信基线与资产恢复（P0）

| ID | 任务 | 依据 / 现状 | 修复要点 | 工作量 | 依赖 |
|---|---|---|---|---|---|
| B1 | 单帧截图确定性 | `tidewater_main.cpp:3094-3108`；旧 A/B 互相矛盾 | `--shot` 默认固定 dt（1/60）、固定帧数、固定 `T0`；所有模拟（FFT/泡沫/岸线/粒子/云漂移/鲸鱼）在同一时间冻结；输出日志写入实际时间/帧 | S | — |
| B2 | 参考源码基线 | `engine/index.js` 被 shim 替换；`RUN.md §24` 误诊 | 保留上游 `engine/index.js`；`tmp/check_ref_sync.mjs` 纳入工具；注释/README 中过时的 `REPORTxx` 全部标注或删除；礁石 surface 结论按 `tmp/audit/life.md` 修正 | S | — |
| B3 | 鱼 bake 重做 | 鱼 sRGB/线性错；575,125/3,870,004 B 差异（`tmp/twfish_real.bin`） | 用恢复后的真引擎重跑 `reference/tools_gen_fish.mjs`，重生成 `gen/tw_gen_fish.h`；检查 C++ `twGen::generateFish` 的 `hexToRgb` 改精确 `SRGBToLinear`；用 `fish_check` 验收 | S | B2 |
| B4 | 鱼群表修复 | `fish.inc:164-185`；生成器写 `sp.name` 无 model；实际 51 群/738 尾 | 群表增加 model 列（或行为→模型映射）；验收 `62 groups / 1996 individuals` | S | B3 |
| B5 | 资产 bootstrapping | `assets/` 只剩 1 MB；日志 7 类 missing | 一键脚本：从 `reference/public` 取源 → 生成 port 格式（鲸鱼 rig/albedo/normal、props repack+S1、signs、音频 3 层 wav、keyart）；`props_scene.inc:490` 的 `D:/OSG` 路径改 `TW_ASSET_DIR`；缺资产时日志升级为“功能降级”而不是静默 | M | — |
| B6 | 鲸鱼恢复 | `whale.inc` 缺 4 件资产；日志 187 次 rig missing、0 次 model | 用 `tmp/audit/life/make_whale_assets.mjs`（已端到端验证）生成 rig/albedo/normal；`humpback.bin` 用上游原件；验收：`whale model: 3469416 B`、`TW_WHALECAM` 可见喷气/尾鳍 | S | B5 |
| B7 | 确定性 S 级 bug | ocean 审计 | ① 云反射纹理单元 21/22 被 scene copy 覆盖（`tidewater_main.cpp:1153-1154`、`post_process.inc:466-467`）；② `waveAmp` uniform 建了但 shader 没用（浪高滑杆无效）；③ 面板默认海况 wind=9/chop=.92（参考 Breezy 7/.90）；④ footer 宣传 T 但 T 未实现；⑤ 云增益 `CSUN=0.30/CAMB=3.20` 回参考 1/1 | S×5 | — |
| B8 | 对拍套件 | 只有零散 `TW_EYE` | 把 `tmp/refharness.mjs`/`refcap.cjs`/`bgra2png.cjs` 提升为 `tools/ref_capture/`；增加移植端 `TW_VIEW=<DebugViews 名>` 映射；固定 16（或 28）个机位、2560×1267、固定 T0；生成基准 JPEG（约 10–15 MB）或按需生成 | M | B1 |
| B9 | 文档/清单同步 | README/MANIFEST/RUN 多处过时 | 更新资产清单、控件数、云系统说明、已知限制；把“缺资产时的行为”写清楚；把本轮 8 份审计报告链接进仓库（可放 `docs/fidelity/`） | S | — |

**M0 验收**：

- 两次 `--shot` 输出逐像素一致（固定机位/T0）。
- 全资产位：日志无 `missing texture/audio/whale/props`；`scanned props loaded: 14`、`whale model:`、`audio: ... started`、`signs`/`props_atlas` 正常。
- 鱼：`62 groups, 1996 individuals`，鱼颜色首顶点≈0.565；`fish_check` 通过。
- 参考/移植 16 机位静帧可一键重抓；并排对比图更新。

### 4.2 M1：主视觉复刻（P0/P1）

#### M1-A 天空/云/后处理（先消刺眼缺陷，再决定云目标）

| ID | 任务 | 现状 → 目标 | 工作量 | 依赖 |
|---|---|---|---|---|
| S1 | bloom 重做 | 单遍 16-tap 复制太阳盘面 → 参考 5 级 13-tap Karis down + tent up；输入取 AO/haze/underwater 合成后的 beauty；太阳/云透过率 clamp | M | B1 |
| S2 | 曝光/AO 校正 | meter 改读合成 beauty 的 1/16；AO 只乘间接光（`ambientOnly`/`aMB`），排除天空/水面；夜间 clamp | M | S1 |
| S3 | 云目标裁决 | 目标 A=参考代码默认 SkyProClouds（无卷云，当前线上页面）；目标 B=README/截图旧 Clouds.js（低空积云+卷云）。port 现在是混合体 | 决策 | 用户 |
| S4 | 云 trace/光照重建 | 按裁决目标：256 步 coarse/fine+空区跳跃、侵蚀密度光探针、地平线球壳、云影图、panorama、pixelCone 按视口；若走旧 Clouds 则整体移植 Nubis/SDF+纤维卷云 | M–L | S3 |
| S5 | 天空/环境细节 | 云增益回 1/1、太阳被云遮挡、星空/月亮/夜间天空、Environment SH9/GGX（与 L1 合并） | M | S3/S4 |
| S6 | 后处理系统 | TAAU+velocity MRT（或先 FXAA 止血）、真 GTAO、AirHaze 体积光、lens flare 遮挡/starburst、lens droplets、motion blur、RCAS、vignette/grain 公式 | L（可拆） | S1/S2 |

#### M1-B 海面/水体

| ID | 任务 | 现状 → 目标 | 工作量 | 依赖 |
|---|---|---|---|---|
| O1 | 泡沫饱和修复 | coverage→0.97 时阈值变负；多处 `max` 叠加 → 白板；参考是加权和 + `foamSharpness` | S–M | B1 |
| O2 | 波面细节/白浪 | FFT 128² → 256²；补 SeaDetail（阵风/油膜/风窗）；白浪阈值/谱能量标定；补云影/岛影到水面直射 | M | O1 |
| O3 | 折射/水线 | 参考 RefractionPass（仅水下+guard band）→ 移植直接采 scene copy；补 split underwater view + 镜头水滴 | M–L | O1 |
| O4 | 尾迹并入水面 | WakeSim 512² 谱模拟 → 现为独立泡沫面片；至少把尾迹高度/法线/泡沫喂给水面材质 | M–L | O2 |
| O5 | 水面 LOD/网格 | 参考 CDLOD+morph → 固定极坐标网格；近景拓扑/法线一致性 | M | O2 |

#### M1-C 地形/沙面/海滩

| ID | 任务 | 现状 → 目标 | 工作量 | 依赖 |
|---|---|---|---|---|
| T1 | 沙面逐像素材质 | 参考 `Terrain.js:169-626`（~460 行，17 次 detail 采样）→ 移植顶点色+4 m tile；补 DetailTextures 512² RGBA + TerrainBake normal/AO/splat | M | B5 |
| T2 | 海滩故事层 | 补 wrack 带/贝壳/砾石、按高程/踩踏的风成波纹、swash 细砂线+泡沫蕾丝；参考湿沙 `wetDarken 0.58`/饱和 1.15 | M | T1 |
| T3 | 岩石/杂物 | 参考 Rocks.js + Debris.js + PebbleField + 照片扫描漂木/海螺/划艇；移植只 4 条划艇+2 漂木；上游 `reference/public/models/debris` 8.4 MB 已就位 | M | T1 |
| T4 | 岩石材质/海床 | triplanar 三尺度 + 层理/地衣/苔藓/浪溅/藤壶 + bump；路径/陡坎/海床 | M | T3 |
| T5 | 地形 LOD/山影 | 静态 1.6 m 网格 994k tris → 参考 CDLOD（近 0.2 m）；补 heightfield 长山影/草甸自阴影/云影（与 L2/L3 合并） | M | T4 |

#### M1-D 植被

| ID | 任务 | 现状 → 目标 | 工作量 | 依赖 |
|---|---|---|---|---|
| V1 | 颜色/光照/阴影 | `hexColor()` sRGB 当线性 + 各材质压暗常数；蕨在 casters 投方块影；canopy shadow proxy 未挂；palm `shadowDisable` | S–M | L1 |
| V2 | 蕨类/林下 | 44 551 株蕨用树冠卡片（冠幅 0.5 m）→ 参考 9 条羽状 frond、2 m 冠幅、42–58 m fade | M | V1 |
| V3 | 沙丘草/地被 | 2.5–3.1 叶/m²、0.23–0.71 m → 参考约 11–13 叶/m²、0.7–1.3 m，补 sea-oats 穗/beach creeper/花/tier fade | M | V1 |
| V4 | 棕榈/香蕉/龟背竹/阔叶 | 2 500 株仍走旧“单条带 frond+程序纹理”路径；统一到参考 PlantGeometry/Broadleaf 路径 + VegMaterials | L | V2/V3 |
| V5 | LOD/impostor | palm impostor 是死代码；补参考 42–58/85–105/100–120/120–140 m fade、canopy 2 600–2 800 m 远 fade；canopy near tile 已有 | M | V4 |

#### M1-E 村落/道具/材质

| ID | 任务 | 现状 → 目标 | 工作量 | 依赖 |
|---|---|---|---|---|
| W1 | 材质层 | 14 张 GPU-bake PBR（`TextureBaker.js`）+ 7 个 VillageMaterials shader + vdata；现为 per-vertex tint + 78 行 wood.frag | L | B5 |
| W2 | 扫描道具/招牌 | `props.bin`+`props.json` → 14 OBJ + atlas + `props_catalog`；`signs.png` 正确接入；`twScan::DIR` 修正 | M | B5 |
| W3 | 几何找回 | footprint 过滤丢 45.5%；S1 精确几何被手搓版替代；广场市场摊/长椅/路灯/villageProps/Chandlery/wreck 缺 | M | W2 |
| W4 | 栈道/码头细节 | 连续 ribbon → 215 块钉板+stringer+kickboard+每 14 m pathLight；码头桩间 X 斜撑；Joe 摊逐板/柜台/net alpha | M | W1 |
| W5 | 材质 PBR | 通用 `twShadeMicroPBR`（GGX+envSpec+envDiffuse+AO）接木/漆/金属/湿木/玻璃；船 clearcoat/玻璃/船灯（与 L1/M2 合并） | L | L1 |

#### M1-F 光照地基（必须先于调色/材质）

| ID | 任务 | 现状 → 目标 | 工作量 | 依赖 |
|---|---|---|---|---|
| L1 | 间接光地基 | 参考 Environment SH9 + prefiltered cube → 现只有双色 fallback；地面反弹 `max(0,-N.z)` 竖直面=0；参考有 height/view/selfShade/cloud/hill/sea bounce | M | — |
| L2 | 阴影系统 | shadow pass 无 alpha（蕨/棕榈投方块影）；树冠代理未挂；远级联 bias 3–9.5 m（peter-pan）；无 PCSS/山影/接触硬化 | M | L1 |
| L3 | 云影统一 | 参考云影全部非水材质直射 ×0.85；port 只有植被直射，地形/木/道具只在 bounce，船/鲸/鱼/礁完全不乘；逐像素 6 步且下限 0.5 | M | L1 |
| L4 | 材质光照响应 | 参考全材质 GGX+IBL+clearcoat/sheen/translucency；port 基本 Lambert；植被透光不乘 shadow/cloud/night | L | L1/L3 |

### 4.3 M2：系统与氛围（P1/P2）

| ID | 任务 | 内容 | 工作量 |
|---|---|---|---|
| N1 | 夜景/局部灯 | 月亮主光/星空/夜间环境光；村庄/码头/栈道/摊位/船/手电；发光玻璃/灯笼/导航灯；夜间曝光 clamp | L |
| N2 | 礁石覆盖 | 静态 bake 只 12%/70×70 m；至少水上可见 + 湾内低模礁盘，理想流式 LOD | M–L |
| N3 | 鱼行为/材质 | mode 分发（bait ball/跃水/海龟/码头群聚/鲸鱼护航）；鳞片/侧线/眼/虹彩；LOD 淡入 | M–L |
| N4 | 鸟类系统 | 参考 `wildlife/Birds.js`：33 只（栖停/沙滩/盘旋鸥+燕鸥+鹈鹕+军舰鸟）；port 用孤儿 `Gulls.js` 18 只盘旋鸥 | M–L |
| N5 | 空气浮尘/影子 | AirMotes 3 000 浮尘/盐雾 + ShadowBlobs 接触阴影；海雪已有 | S–M |
| N6 | 音频 | 43 ogg 转 3 层 wav（S）；master/mute/脚步/水花/引擎/鲸歌（M）；完整 SoundScape/HRTF（L，需用户批准技术路线） | S→L |
| N7 | App 外壳/UI | keyart loader/start overlay/FPS+模式 HUD/F1 控制表/T/M/P/L；面板 6 tab/47 控件对齐（或明确保留中文扩展版） | M |
| N8 | 玩家交互 | Colliders 44 盒 + capsule；E 上船/掌舵/交易；甲板/舵位/船 camera；梯子；脚步表面音；L 手电 | L |
| N9 | 尾迹/船材质 | WakeSim 谱模拟并入水面；船 clearcoat/玻璃/自发光/接收阴影/云影 | L |

### 4.4 M3：游戏层（可选，需用户确认范围）

参考 `src/game/` 17 模块：FishingRod/Bites/CatchMinigame/CatchDisplay/FishTable/FishPortrait/Cooler/Log、Game/GameState/GameHUD、FishStand/Chandlery/Vendor/Guide/Minimap、Gear/GameMaterials。

| 里程碑 | 内容 | 估算 |
|---|---|---|
| G1 核心循环 | 状态/咬钩/搏鱼/鱼竿/鱼获/交易/存档 + 最小 HUD | 25–35 人日 |
| G2 完整外观 | 全屏 catch card/FishPortrait/小地图/Guide/蒙皮 Joe&Marta/Chandlery 摊位/冰鱼 | +25–40 人日 |
| G3 音频完整版 | 43 段事件音 + HRTF/总线/限幅 | +10–15 人日 |
| 合计 | 完整游戏 | 55–85 人日（另加 M2 的角色/交互基础） |

---

## 5. 建议的本轮执行包（若批准）

按“依赖最少、用户可见收益最大”排序。每条都带验收，不靠肉眼。

| # | 任务（对应 §4） | 验收 |
|---|---|---|
| 1 | B1 截图确定性 | 两次运行同机位输出逐像素一致；日志打印固定 dt/T0 |
| 2 | B5 资产 bootstrapping（含 B6 鲸鱼、B8 音频、W2 props/signs、keyart） | 启动日志无 missing；鲸鱼/14 个扫描道具/3 层音频出现 |
| 3 | B2/B3/B4 参考源码+鱼 bake/鱼群 | `fish_check` 通过；`62 groups, 1996`；鱼颜色线性 |
| 4 | B8 对拍套件 + `TW_VIEW` | 16（或 28）机位一键重抓；对比图/指标输出 |
| 5 | B7 五个 S 级确定性 bug | 云反射正确、浪高滑杆生效、默认海况=参考、T 键可用、云增益 1/1 |
| 6 | S1/S2 bloom+曝光+AO | 太阳周围 16 ghost → 0；AO 只压间接光；同机位 A/B |
| 7 | O1 泡沫饱和 | 俯视/水线机位无白板；`TW_WHITECAPS=0` A/B 只影响泡沫区域 |
| 8 | S3/S4 云目标裁决+重建 | 目标机位天空覆盖/积云尺寸/卷云可见性达标；无地平线无云带 |
| 9 | L1/L2/L3 间接光/阴影/云影地基 | 同机位地面 p5/p25、竖面反弹、远影接地、全材质云影 |
| 10 | T1/T2 沙面逐像素 + 海滩故事层 | 参考 `beach` 机位：沙面均值差≤3、4 m 周期峰消失、水线 R/B≈0.97–1.05 |

> 这 10 项完成后再进入 V4/W1（棕榈/村落材质）等 L 级项。**不建议**在这之前继续做局部调色或补丁式截图修复。

---

## 6. 验收体系（建议写进仓库）

1. **机位集**：以参考 `src/core/DebugViews.js` 的 28 个 named view 为基准，至少固定默认 8 个（`beach/pier/sunGlitter/village/underwater/aerial/palms/sunset`）+ `boatFish/boatHelm`；移植端增加 `TW_VIEW=<name>`，数值与参考同一套 p/yaw/pitch/time。
2. **确定性**：`--shot` 固定 `dt=1/60`、固定帧数、固定 `T0`；两次运行输出 SHA/MD5 相同；日志记录实际时间/帧号/关键 TW_*。
3. **参考静帧**：2560×1267（或说明录制的分辨率），由 `tools/ref_capture/` 生成；对比指标至少包括：整帧/分区 mean RGB、RMSE、SSIM、颜色直方图；关键结构（云覆盖率、水线位置、阴影 p5/p25、雾/色温）单独断言。
4. **资产日志断言**：`missing texture/props/whale/audio` 计数=0；扫描道具 14；鱼 62/1996；鲸鱼 model 1；音频 started。
5. **性能**：固定 1920×1080（或 2560×1267）记录启动时间、平均帧率、GPU 内存/三角数；参考目标是 60fps 档位，若 TAAU/云/lattice 拉低帧率，需在计划里显式降级（render scale/步数）。
6. **回归纪律**：每个系统修改前后跑同一机位 A/B；新增 bake 必须用 `*_check` 与参考/旧版对比；任何“删/改参考资产格式”都写进 MANIFEST。

---

## 7. 已经忠实、不要返工的部分

- **地形高度/7 张 mask** 与参考逐位一致（`gen/tw_gen_terrain.h`；`final.log` 高度 −90..305.77）。
- **植被 scatter** 65 382 条记录逐字段一致；leaf atlas/canopy near/impostor 生成与参考 byte-identical（除 shim 颜色问题已隔离）。
- **鱼几何** 逐字节一致；礁石 placement+40 个生成器（三角形 +0.57%）；船几何 45 025 v/5 可动件、BoatController 物理逐语句。
- **天空大气 LUT/常数/warp**、ACES/sRGB/dither、太阳位置、云密度/侵蚀/天气场公式、两层 haze、水下介质公式。
- **海面**：JONSWAP/TMA 谱、级联/衰减、精确 Fresnel/GGX/Smith/Cox-Munk、Beer-Lambert、crest SSS、泡沫图案、岸线 waves/swash/crest path、碎浪 ribbon、Spray、ShoreSim、WaterQuery、Caustics、水下 Snell/TIR。
- **生物**：鲸脑/骨架/喷气/breach/fluke（资产恢复后即 1:1）、岸鸟 21/蟹 418 洞+60 家/海雪 12 000、鱼 LOD 阈值/SIM_RANGE、礁石 21 类 surface 纹样。
- **环境/结构**：起始机位/boardwalk 高度（2.8254 vs 2.828 m）、fov 62、timeOfDay 16.2、fly 常数、四组海况数值、面板大部分标签/范围/步长。

---

## 8. 需要你拍板的问题

1. **复刻范围**：A) 只要场景视觉（推荐先做，M0–M2）；B) 场景 + App 外壳/交互/音频（M2 全做）；C) 完整可玩游戏（M3）。参考游戏层约 55–85 人日，建议在 M1 之后再决定。
2. **天空基准**：以**参考代码默认 `SkyProClouds`（线上实际运行、无卷云）** 为验收，还是以 **README/`docs/screenshot*.jpg` 的旧 `Clouds.js`（低空小积云+纤维卷云）** 为验收？我建议后者不符合“复刻当前参考”，但更符合用户看到的宣传图；需要你定一个，不能继续混合。
3. **资产策略**：允许从上游 `public/` 拉取并转换（MIT/CC0；保留 `CREDITS.md`）吗？是**每次 bootstrap 自动获取**，还是把转换后的资产固定到仓库（约 30–60 MB）？标题卡建议退役，改用参考 keyart 做真正的 loader/start UI。
4. **验收图**：接受把参考静帧（JPEG）+ capture 脚本放进仓库作为回归基准吗？（约 10–15 MB，或按需重抓）
5. **音频方案**：先只恢复 3 层环境声（Win32 MCI，S）还是要完整 43 段/位置音频（需要新混音路径，按 osgVerse 约束需你批准新增依赖/target）？
6. **性能目标**：60 fps @ 1920×1080 / 2560×1267 / 还是以 1600×900 为准？TAAU、256 步云、CDLOD、4K 材质都受此约束。
7. **面板语言/范围**：保留现在的中文 8 tab/129 控件扩展版，还是回到参考 6 tab/47 控件再做中文化？（面板默认海况值 bug 无论如何要修。）

---

## 9. 风险与注意事项

- **像素级一致不可能**：WebGPU→GL、重写 WGSL→GLSL、不同驱动/GPU，目标应是“固定机位、固定时间、固定分辨率下的视觉/统计接近”，不是 bit-exact。
- **参考代码与参考截图冲突**：云是最典型的一处；必须把验收目标写成单一基线，否则无法收敛。
- **大系统优先级**：TAAU/AirHaze/材质 PBR/村落 TextureBaker 都是 L 级，且互相依赖；不要同时开工后再调色，否则二次返工。
- **资产许可**：音频 CC0、道具/角色/鲸鱼/杂物来自参考 public（MIT/CC0/Rocketbox MIT），必须保留 `CREDITS.md` 与 MIT 声明；不要把资产当自有资产提交。
- **工具/参考同源**：`tools_gen_*.mjs` 必须用上游 `reference/src` 和真 ColorManagement；否则会再现鱼颜色问题。建议在 CI/脚本里加 `check_ref_sync.mjs` + `fish_check`。
- **旧结论不可信**：`RUN.md §24`、旧 `REPORTxx`、`g_*` 调试通道图、未固定时钟的 A/B 都不要再当依据。

---

## 10. 附件与证据路径

- 审计报告：`tmp/audit/{ocean,sky-post,terrain,vegetation,village-props,life,lighting,ui-audio-game}.md`
- 参考静帧：`tmp/refstills/ref-*.png`（16 个机位，2560×1267）
- 移植同机位：`tmp/parity/port-*.png`
- 并排对比：`tmp/parity/cmp_*.png`
- 参考截图采集工具：`tmp/refharness.mjs`、`tmp/refcap.cjs`、`tmp/bgra2png.cjs`
- 参考源码校验：`tmp/check_ref_sync.mjs`
- 鱼颜色修复证据：`tmp/twfish_real.bin`、`tmp/twfish_shim.bin`
- 鲸鱼资产恢复（已端到端验证）：`tmp/audit/life/make_whale_assets.mjs`
- 旧 shim 备份：`tmp/ref_engine_index_shim.js`

> 下一步：如果这份计划的方向 OK，我建议先执行 §5 的 1–5（M0），再按 §5 的 6–10 进入 M1；在 M0 结束时会给出“资产+对拍”验收报告和新的参考/移植对比图，再决定是否进入 L 级材质/云系统工作。
