# M1 Wave 7：terrain 逐像素 seabed（seagrass / rubble）+ 去掉 OCEAN_BEDCOVER 替身 + waterAbsorption 对齐

日期 2026-12-15；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；基线 HEAD `016ea10c`（Wave6：renderScale 0.8 + TAA + FFT/3 + OMP passive + vsync off；exe 02:08:23 / 3,271,680 B）。
**最终验收状态**：最终 2560 六机位截图用 exe **02:38:42 / 3,310,080 B**（含 m2-taa2 的 post/taa 收尾 + m1-polish 的 props/rocks/whale；`TW_TAAU` 默认已由 m2-taa2 改回 0 = Wave6 输出分辨率 TAA 链）。收尾时并行 agent 又重建了 exe **02:51:48**（同尺寸；terrain/ocean shader 未变）——已用 current exe 复测 aerial/pier/waterline：**逐项与 02:38:42 一致**（aerial 28.86/0.4154 vs 0.4155，其余逐位相同，见 `v2-*`），数字稳定。shader `terrain.frag` 02:42:24 SHA256 前 16 位 `EED7A0165305E802`（build 同步同 hash）、`ocean.frag` 02:17:10 `0DB7990032C8272F`（build 同 hash）；`tidewater_main.cpp` / `tunables.inc` 02:29:12–17。**未 commit**；全部产物在 `tmp/m2/seabed/`。

改动文件（只这 5 个，未新增 shader 文件）：
`osgverse/assets/shaders/tidewater/terrain.frag`、`osgverse/assets/shaders/tidewater/ocean.frag`（仅 OCEAN_BEDCOVER + cover 段）、`osgverse/applications/tidewater_demo/tidewater_main.cpp`（仅 createTerrain / mask 段）、`osgverse/applications/tidewater_demo/tunables.inc`（`TW_SEABED` + lead 授权的 waterAbsorption 一行）、`terrain_data.inc` **未改**（`g_mask` 早已在）、`shaderlib.inc` **未改**。

## 0. 结果速览（2560×1267 默认链，exe 02:38:42；RMSE / SSIM / ΔRGB=port−ref）

| 视图 | before（exe 02:08:23） | **final（exe 02:38:42）** | 目标 | 判定 |
|---|---|---|---|---|
| **aerial** | 30.85 / 0.4116 / −4.2/−15.8/−9.2 | **28.86 / 0.4155 / −8.7/−11.9/−4.4** | RMSE<31 ✓、SSIM>0.42 ✗（0.4155）、ΔG>−12 ✓（−11.9） | RMSE ✓、ΔG ✓（贴线）、SSIM 差 0.0045 |
| **pier** | 30.85 / 0.5041 / +16.7/−1.5/+3.0 | **29.64 / 0.5050 / +9.4/+0.8/+7.4** | RMSE≤31 ✓、SSIM≥0.50 ✓、ΔR≤+17 ✓ | **三项全过** |
| **waterline** | 44.50 / 0.6150 / +22.9/+12.1/+4.7 | **48.12 / 0.6125 / +9.0/+14.6/+10.5** | SSIM≥0.61 ✓（0.6125） | SSIM ✓（RMSE 变差，见 §5） |
| **tLowSun** | 34.78 / 0.5008 / −20.5/−25.8/−21.4 | **34.71 / 0.5058 / −22.2/−25.2/−20.5** | ΔG 从 −26 回到约 >−18 ✗（−25.2） | 未达；整帧低太阳偏暗，见 §5 |
| **beach** | 22.51 / 0.8085 / +3.7/+1.6/−0.4 | 22.59 / 0.8055 / +2.7/+1.2/−0.4 | 不回归 | SSIM −0.003（**非 seabed**：`TW_SEABED=0` 同 exe 为 22.56/0.8058；来自吸收/并行改动） |
| **swashAbove** | 37.14 / 0.5317 / −7.4/−12.4/−12.5 | 36.70 / 0.5296 / −13.7/−13.9/−12.0 | 不回归 | RMSE −0.44；SSIM −0.0021（非 seabed：`TW_SEABED=0` 为 36.34/0.5298） |

> 判定口径：目标"不回归"的最强证据是同 exe 的 `TW_SEABED=0/1` A/B（§3.2）；beach/swashAbove 的 SSIM 小回退在 **seabed 关闭时同样存在**，来自 waterAbsorption 对齐 + 并行 agent 的 rocks/debris/whale/post 改动（before 02:08:23 → final 跨了 3 个 exe）。
> aerial fg（底部 38%，深水/中湾）before 31.96/0.4295 → final **26.55/0.4351**，ΔG −25.8 → −15.8，是本轮最大改善区。

## 1. 改动（file:line）

| 文件:行 | 内容 |
|---|---|
| `terrain.frag:19-26` | 新 uniform：`sampler2D twBedMask`（R=seagrass, G=rubble）、`vec4 twBedMaskMap`（xy=origin/size, z=1/size）、`float twSeabed`（TW_SEABED） |
| `terrain.frag:239-341` | **P20 逐像素 seabed**（参考 `Terrain.js:219-266` / `:385-421`）：uv 映射 `vec2(-xz.x, xz.y)*map.z - map.xy`；bed sand 深度渐变 `S(0.84,0.78,0.64)→S(0.72,0.70,0.58)`；megaripple 场（0.75 m，swell 方向）；seagrass（三层噪声 clump 边缘 + 沿涌的 blade 条纹 + 内部分层/稀薄斑）；rubble（藻类/粉红珊瑚 crust）；reef flat；参考的 `wetK` 湿沙（`wetDarken 0.58 / sat 1.15 / (0.97,0.98,1.0)`）。整体只在 `underW>0 && twSeabed>0` 时执行（陆地/TW_SEABED=0 零成本、零影响） |
| `terrain.frag:276-283` | 保留 P11 浅滩（<2 m）校准：把参考亮沙向 `(0.400,0.378,0.332)` 压（比值 0.61/0.67/0.92），1.5–4 m 交回参考亮沙 |
| `terrain.frag:354-356` | `base = mix(base, bedC, bedK)`，`bedK = underW·clamp(twSeabed,0,1)`（参考 `sand = mix(sand, under, underW)`）；水下的旧 `underWet ×0.80` 对 per-pixel bed 让位（`terrain.frag:382` 加 `*(1-bedK)`），TW_SEABED=0 时原样保留 |
| `terrain.frag:448-461` | 水上折射路径的 `waterTint` 双重计数修正：海面以下（相机在水上）时 `tint` 从 1 降到 15%（1.8→4.2 m 过渡），中间 0–1.8 m 保留全 tint（waterline/pier 掠射前景的 port 侧补偿）；仅 `twSeabed` 开时生效 |
| `terrain.frag:560-563` | 新 debug 通道：`TW_TERRAIN_DEBUG=13` 覆盖权重（seaW,rubW,reefW）、`14` 原始掩膜 R/G + bedK、`15` bedC albedo |
| `tidewater_main.cpp:853-854` | `GL_RG8` 兼容宏 |
| `tidewater_main.cpp:1096-1127` | `createTerrain`：把 cache 里的 `twTerrain::g_mask[MASK_SEAGRASS/RUBBLE]`（2048²，与 `twTerrain::mask` 同布局）打包成一张 **RG8** 纹理（8 MB），LINEAR/CLAMP_TO_EDGE。映射用 `twTerrain::ORIGIN/SIZE` 常数 → 与 `twTerrain::mask()` 的双线性 texel centre 完全一致（`local x = -ref x` 在 shader 里 `-xz.x`） |
| `tidewater_main.cpp:1149-1164` | terrain StateSet 绑 unit **28**（该 SS 上 9/10/15/25/27/26/30/2-4/17/21/22 已占，28 空闲）、`twBedMaskMap`、`twSeabed` |
| `ocean.frag:101-107` | `OCEAN_BEDCOVER` 0.4 → **0.0**（保留常量；回 Wave5/6 替身：改回 0.4 + `TW_SEABED=0` + `-SyncOnly`） |
| `ocean.frag:780` | cover 统计替身整段包进 `if (OCEAN_BEDCOVER > 0.0)`（0 时死代码消除；`TW_WATER_DEBUG=60` 恒 0） |
| `tunables.inc:174-178,320,436,1281` | `TW_SEABED`（默认 1）/ `u_seabed` uniform 每帧写入 |
| `tunables.inc:1309-1317` | **lead 授权**：`waterAbsorption` 覆盖恢复参考值 `(0.42,0.075,0.035)`（`Frame.js:50`；`main:616` 建 uniform 时就是它），保留 `*(0.6+0.4/clarity)`；散射未动 |

## 2. 参考对照

| 参考 | port 对应 | 说明 |
|---|---|---|
| `Terrain.js:219-266`（seabedPath 分支）、`:385-421`（else 分支里 `underW>0` 的同一 seabed block） | `terrain.frag:239-341` | 逐行移植：`sandW/clumps/blades/meadow/rubble/reefW/wetK` 的公式与阈值不变；参考 `if(seabedPath)` 用 `h<-0.8 && slope<0.18` 硬分支，port 用 `underW=smoothstep(0.12,-0.6,h)` 软过渡 + 同公式（与参考 else 分支一致） |
| `Terrain.js:227` `S(0.84,0.78,0.64)`、`:227` `S(0.72,0.70,0.58)` | `(0.672,0.572,0.369)`、`(0.480,0.450,0.300)` | sRGB→linear |
| `Terrain.js:240` meadow `S(0.12,0.16,0.07)..S(0.27,0.29,0.15)`、`:241` `S(0.24,0.20,0.11)` | `(0.0134,0.0220,0.0060)..(0.0592,0.0684,0.0196)`、`(0.0469,0.0331,0.0116)` | 同上 |
| `Terrain.js:248-250` rubble `S(0.20,0.19,0.15)..S(0.36,0.33,0.26)`、`S(0.20,0.24,0.10)`、`S(0.58,0.38,0.44)` | `(0.0331,0.0296,0.0196)..(0.1066,0.0891,0.0550)`、`(0.0331,0.0469,0.0100)`、`(0.2958,0.1193,0.1626)` | 同上 |
| `Terrain.js:253` reef flat `S(0.56,0.50,0.44)..S(0.60,0.43,0.46)` | `(0.274,0.214,0.163)..(0.319,0.155,0.179)`，`reefW=1-smoothstep(29,66.7,reefD+(mcr-0.5)*30)` | `WORLD.reef.center(-78,58)/radius 58`（`WorldLayout.js:28`）→ 本地 `(78,58)`（local x=-ref x） |
| `Terrain.js:206` swell `WORLD.swellDir(-0.12,-1)` | `const vec2 kSwell=(0.1191,-0.9929)` | local x=-ref x 的镜像；`WorldLayout.js:35` |
| `Terrain.js:255-259` damp/wet sand（`wetDarken 0.58`, sat 1.15, tint） | `bedWetK` + `wetBed`，`terrain.frag:333-337` | `sandW` 用 port 的 `sandSplat`（参考的 sp.x） |
| `TerrainData.js:696-764` `_seabed()` / `TerrainBake.js:118-122` splat 打包 | `gen/tw_gen_terrain.h:506-573`（`seabed()`，与参考逐行一致）、`:836-837` `mask[4]/[5]` | **掩膜本身是参考的**：seagrass `smoothstep(1.7,2.8,dj)·(1-smoothstep(8.5,12.5,dj))·smoothstep(1.2,1.6,depth)`、rubble `smoothstep(1.8,3.0,depth)·(1-smoothstep(11,14,depth))`、礁核/pier 航道排除；`twTerrain::mask()` 双线性 → shader 线性采样同 uv |
| `Terrain.js:181` `sp = terrainSplat(xz)` | 新 `twBedMask` 纹理 | 只取 R(sand，已有 vMask)/B(seagrass)/A(rubble)；gully/rock/path 仍用原 vMask |
| `Reef.js` bay-foreground（seagrass meadow patches / patch heads，0.5–2 m 浅滩） | `reef.inc` 的 BAKE_BAY 层 | **不在本次范围**；见 §5 的重要发现 |

掩膜覆盖（运行时 cache `build/verse/bin/gen_cache/s7/terrain_terrain_2048.raw`，参考坐标）：

| 区域 | seagrass | rubble | 平均水深 |
|---|---|---|---|
| 全 2048² 域 | 1.5%（水下 1.9%） | 1.2%（水下 1.4%） | 28.3 m |
| 中湾 (−30..30, −20..40) | **35.6%** | 0.8% | 2.6 m |
| aerial 主区 (−120..80, 0..120) | 23.4% | 2.5% | 5.6 m |
| pier 前景区 (40..110, −20..40) | **5.7%** | 0.7% | 2.5 m |
| reef flat 附近 (−110..−46, 26..90) | 1.2% | 0% | 2.9 m |

→ **seagrass 是绝对主项**（中湾 35.6%、aerial 区 23.4%）；rubble 仅 aerial 区 2.5% / 中湾 0.8%（2–4 m 稀疏礁石）；reef flat 只出现在本地 (78,58) 半径 ~67 m 内、且被 `reefW·0.7·smoothstep(0.4,0.6,dN.x)` 再乘 ~0.3，覆盖极小；wet sand 是 <2 m 的过渡（`bedWetK` 0.22–0.5 × 0.58 压暗）。**未做逐层开关 A/B**（时间；seagrass 关掉后 rubble/reef 贡献按面积 <5%，可用 `TW_TERRAIN_DEBUG=13` 权重图核对，见 `ae-d13.png`）。

## 3. A/B 与归因

### 3.1 waterAbsorption A/B（lead 授权；`tunables.inc:1309-1317`）

发现：`tunables.inc` 每帧把 `waterAbsorption` 覆盖成 `(0.22,0.062,0.038)`，而 `main:616` 建 uniform 是参考 `(0.42,0.075,0.035)`；`water.md` 写"吸收未改"只看了 main。实际 `sigA_R≈0.23 vs 参考 0.43`（R 吸收只有一半）→ 水面偏灰不饱和、远处 +R。

- 证据（pier 同点，ref / before(旧吸收) / sf(新吸收, TW_SEABED=0)）：暗斑 `(1050,869)` ref(88,168,157) / before(124,166,163) / **sf(93,159,162)**；亮沙 `(606,768)` ref(122,187,180) / before(129,158,158) / sf(108,152,156)。R 降 21–31，G/B 基本保持。
- 2560 全帧（before 02:08:23 含 cover 0.4 → c0 02:18:38 cover 0 → sf 02:38:42 吸收 0.42 + 并行改动；**非纯吸收 A/B**，跨 exe，含 m2-taa2/m1-polish 改动）：

| 视图 | before（旧吸收+cover0.4+旧 bed） | c0（旧吸收+cover0，exe 02:18:38） | sf（新吸收，TW_SEABED=0，exe 02:38:42） | final（新吸收+seabed） |
|---|---|---|---|---|
| pier | 30.85/0.5041 +16.7 | 31.25/0.5046 +18.3 | **29.21/0.5038 +6.4** | 29.64/0.5050 +9.4 |
| aerial | 30.85/0.4116 −4.2/−15.8/−9.2 | 29.95/0.4151 −3.2/−14.4/−7.9 | 31.54/0.4120 −13.3/−17.0/−7.4 | 28.86/0.4155 −8.7/−11.9/−4.4 |
| waterline | 44.50/0.6150 +22.9 | — | **42.42/0.6203 +2.3** | 48.12/0.6125 +9.0 |
| tLowSun | 34.78/0.5008 −20.5/−25.8 | — | 35.05/0.4978 −22.2/−25.8 | 34.71/0.5058 −22.2/−25.2 |

归因：吸收对齐让 **pier ΔR −10.3**（+16.7→+6.4）、waterline +0.005 SSIM；代价是 aerial R −10/G −2.6（浅滩沙的 R 被强烈吸收、水体更蓝）→ 由 per-pixel seabed 再补回来（见 3.2）。`TW_SEABED=0` 时（sf）pier 已达 29.21/0.5038/+6.4，waterline 42.42/0.6203。

### 3.2 TW_SEABED A/B（**同 exe 02:38:42、同 shader**，`sf-*` vs `final-*`）

| 视图 | TW_SEABED=0（旧 vertex bed） | TW_SEABED=1（per-pixel） | 变化 |
|---|---|---|---|
| **aerial** | 31.54/0.4120 −13.3/−17.0/−7.4 | **28.86/0.4155 −8.7/−11.9/−4.4** | RMSE **−2.68**、SSIM **+0.0035**、ΔG **+5.1**、ΔR +4.6 |
| **pier** | 29.21/0.5038 +6.4/−2.2/+4.9 | 29.64/0.5050 +9.4/+0.8/+7.4 | RMSE +0.43、SSIM +0.0012、ΔR +3.0（仍 ≤+17） |
| **waterline** | 42.42/0.6203 +2.3/+9.5/+5.1 | 48.12/0.6125 +9.0/+14.6/+10.5 | RMSE +5.7、SSIM −0.0078（前景过亮，见 §5；仍 ≥0.61） |
| **tLowSun** | 35.05/0.4978 −22.2/−25.8/−21.0 | 34.71/0.5058 −22.2/−25.2/−20.5 | RMSE −0.34、SSIM **+0.0080**、ΔG +0.6 |

结论：per-pixel seabed 对 aerial（+5.1 G）和 tLowSun（+0.008 SSIM）是明确正贡献；pier SSIM 小升但 RMSE 略涨；waterline 前景因参考 bed 比 P11 校准亮而变亮（`TW_SEABED=0` 的 0.6203 更高，但最终 0.6125 仍过 ≥0.61 线）。

### 3.3 其它 A/B（`TW_TERRAIN_DEBUG` 诊断图）
- `ae-d14.png` / `wl-d14.png`：原始掩膜（R seagrass, G rubble, B bedK）。**aerial 的 seagrass 暗斑位置/形状与参考暗斑对齐**（对照 `cmp-final-aerial.png`）。
- `ae-d13.png`：覆盖权重；`wl-d13` 未拍（14 已足够）。
- `OCEAN_BEDCOVER=0` 的 `TW_WATER_DEBUG=60` 现在恒 0；如回退：`ocean.frag:107` 改 0.4（或 0.7）+ `TW_SEABED=0` + `-SyncOnly`，pnpm 无需重编。

## 4. 960 确定性 / 2560 性能

- **960×540 beach 默认链两次**：SHA256 `80FD24172FA7FA90DB8AB26EA9AFD4F048615BD2C9FA1E62D86D42C098D7CDFD`（两次逐字节一致；`det-a.bmp_0.bmp` = `det-b.bmp_0.bmp`）。与 m2-taa2 02:42 后的记录一致。`TW_SEABED=0` 960 hash：`32B2E32F23B79E4941C407CCA33EFF4AB34561082671D7C86BEB11E09E1614BB`（不同，符合预期）。
- **2560 fps（默认链，`prof-pier.log`，exe 02:38:42）**：`pre=0.040 fft=1.72 atmo=0.53 shadow=0.27 surf/life=1.24 osg-render=13.03 post=0.008 ms`；final fps 87.9（122 帧 2.05 s，含 warm-up 59.5），steady 200.1。对照 Wave5/6 `osg-render≈12.8 ms` → 新 fragment 采样（1 次 RG8 mask + 1 次 detail blades，仅水下）约 **+0.2 ms**，对 60 fps 余量影响很小。默认链未改 TAA/renderScale（m2-taa2 已把 `TW_TAAU` 默认设回 0）。

## 5. 未完成 / 风险 / 给 lead 的关键发现

1. **pier/waterline 前景暗斑不是 terrain 掩膜能补的（重要，建议转交 reef/BAKE_BAY owner）**：参考 `TerrainData._seabed()` 的 seagrass/rubble 深度窗口是 ~1.7–12.5 m；pier 相机（ref (75,4,−10) 朝 −z）与 waterline 相机（ref (5,0.02,−10) 朝 −z）的前景都是 **0.3–1.5 m 浅滩**（cache 实测 z=−45..−15 全部 `sg=0`），pier 前景区掩膜只有 5.7%。参考这两个机位前景的大片暗斑/暗尾来自 **`Reef.js` 的 back-reef / seagrass meadow patches / patch heads 3D 几何**（`Reef.js:175,415,951,975`；0.5–2 m 浅滩）。port 的 `reef.inc` BAKE_BAY 层在 waterline/pier 前景渲染出来的是**大块绿色礁石**（见 `cmp-final-waterline.png` 前景），没有参考那种贴地 seagrass 草甸。→ 这是 pier fg luma p5 仍 129（ref 89）、waterline fg 暗斑缺失、以及 per-pixel seabed 在 waterline/pier 前景只能把整片浅滩提亮（waterline fg ΔG +29.6）的根因。**建议下一轮**：重烘 BAKE_BAY 的 seagrass/patch-head 层（或加浅水 seagrass 覆盖），而不是继续调 terrain mask（该处 mask 按参考就是 0）。
2. **深水/中湾 in-scatter 偏暗（aerial/tLowSun 的 G 残余）**：aerial 中湾亮沙点 `(1600,800)` ref(72,175,157) vs final(55,125,122)，深水 `(2222,1131)` ref(89,171,148) vs (74,146,147)；tLowSun 整帧（连陆地）Δ −22/−25/−20（fg ref(49,72,64) vs port(20,33,32)）。terrain 的 per-pixel seabed + tint 修正把 aerial fg G 从 −25.8 抬到 −15.8，但深水主要受 **ocean in-scatter / waterDeep / surf medium (sandK)** 控制（`ocean.frag:829-866`；port `OCEAN_SHORESIM=0 → sandK=0.45`，参考的 suspended-sand medium 更强）→ 不在本轮允许改的 ocean 段内。**tLowSun ΔG > −18 仅靠 seabed 达不到**；aerial SSIM 0.4155 距 0.42 的残差也主要由此贡献（RMSE/ΔG 已达标）。建议 water/ocean owner 下一轮查 `sandK`/in-scatter 与低太阳曝光。
3. **waterline RMSE 变差**（44.50→48.12，SSIM 0.6150→0.6125）：`TW_SEABED=0` 时是 42.42/0.6203，即 per-pixel 浅滩沙把前景抬亮（fg ΔG +29.6）；受 §5.1 的浅滩暗斑缺失影响，参考前景更暗。当前靠 P11 浅滩 tint + 深度 tint 把 waterline 压在 0.6125（≥0.61）。若后续 BAKE_BAY 补上草甸，可把 P11 浅滩压暗放松、waterline 会更好。
4. **beach/swashAbove SSIM 小回退（−0.003 / −0.002）不是 seabed**：同 exe `TW_SEABED=0` 为 22.56/0.8058、36.34/0.5298，与 final 基本一致；来自 waterAbsorption 对齐（beach 水面/湿沙 R −1）与并行 agent 的 rocks/debris/whale/post 改动。RMSE 均不回归（beach +0.08，swashAbove −0.44）。
5. **A/B 归因受并行改动影响**：before（02:08:23）→ final（02:38:42）跨 3 次 exe 重建（含 m2-taa2 TAAU 试验/回退、m1-polish rocks/debris/whale/prop_extra、我的吸收+seabed）。纯归因以 **同 exe `TW_SEABED=0/1`**（§3.2）与 **`sf`/`c0`/`before` 对照**（§3.1）为准；`water.md` 的"吸收未改"结论需更正。
6. **未做**：逐层开关 A/B（seagrass-only / rubble-only / reef-only / wet-sand-off）——seagrass 占面积 35.6%/23.4%，rubble 0.8%/2.5%，reef flat 仅礁区且权重×~0.3，wet sand 为 <2 m 过渡；如需可再加 `TW_SEABED_LAYERS`。`-Shot under` 水下机位未重拍（P11 衰减路径未动；`underwater>0.5` 保留全 tint + P11）。shallowSeabed/tCove/tStacks 等其它机位未逐一验收。海草色/权重对齐参考公式，但参考还有 3D 草甸/礁体贡献，纯 terrain 的暗斑纹理比参考略平。
7. **保留的诊断**：`TW_PROF`、`TW_SKIPCAMS`、`TW_RMCAMS`、`TW_HIDE`、`TW_FFT_EVERY`、`TW_OMP`、`TW_TERRAIN_DEBUG`（1–15）均未动；新增 `TW_SEABED`。`OCEAN_BEDCOVER` 仍是编译期常量（0.0）。
8. **设计取舍记录**：P11 浅滩校准（<2 m 压向 `(0.4,0.378,0.332)`）保留在 per-pixel `under` 上；水上 `waterTint` 改为 0–1.8 m 全 tint、4.2 m 降到 15%（仅 TW_SEABED=1 时），以消除与 `ocean.frag:749-761` `att` 的双重水柱衰减；P11 深水 `underWet×0.80` 对 per-pixel bed 让位给参考 `wetK`。

## 6. 复现

```powershell
# 构建（改了 main/tunables 后；只改 shader 用 -SyncOnly）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -SyncOnly
# 2560 验收（exe 02:38:42 + terrain EED7A016 / ocean 0DB79900）
foreach ($v in 'aerial','pier','waterline','tLowSun','beach','swashAbove') {
  powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "tmp/m2/seabed/final-$v" -Res 2560x1267 -View $v
  node tools/ref_capture/compare.mjs --view $v --port "tmp/m2/seabed/final-$v.bmp_0.bmp" --json --json-out "tmp/m2/seabed/final-$v.json" --out "tmp/m2/seabed/cmp-final-$v.png"
}
# TW_SEABED A/B（同 exe）：-ExtraEnv "TW_SEABED=0" → sf-*
# 回退 Wave5/6 替身：ocean.frag:107 OCEAN_BEDCOVER=0.4 (+ TW_SEABED=0) 后 -SyncOnly
# 960 确定性：-Res 960x540 -View beach 两次比对 SHA256；prof: -View pier -ExtraEnv "TW_PROF=1"
```

## 7. 产物索引（`tmp/m2/seabed/`）

- 截图/对比：`final-{aerial,pier,waterline,tLowSun,beach,swashAbove}.{bmp_0.bmp,png,log}`、`cmp-final-*.png`；before：`before-*`、`cmp-before-*`；`v2-{aerial,pier,waterline}`（exe 02:51:48 复测，与 final 一致）。
- A/B：`sf-{aerial,pier,waterline,tLowSun}`（TW_SEABED=0 同 exe）、`s0-*`（旧 shader 的 TW_SEABED=0，含吸收修复）、`c0-*`（cover 0、旧吸收）、`b1/b2/b3/b4-*`（迭代）；`s0-beach`、`s0-swashAbove`。
- 960：`det-a/ det-b`（默认，hash 一致）、`s0-960`（TW_SEABED=0）。
- 诊断：`ae-d14.png`、`wl-d14.png`、`ae-d13.png`、`wl-d13.png`、`wl-uw0.png`（waterline TW_UW_OFF 对照）；`prof-pier.log`。
- 脚本：`maskcheck*.cjs`（cache 掩膜/深度）、`maskstats.cjs`（覆盖统计）。
