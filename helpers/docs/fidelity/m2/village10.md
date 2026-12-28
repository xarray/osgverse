# Wave20 村落（village10，task-80）

> **结论**：**night-village 12.1483/0.85757 → 12.0482/0.85891**（RMSE −0.100，达成 ≤12.05；SSIM +0.00134，距 0.8595 差 0.00059）；**village 白天 29.1318/0.47883 → 29.1316/0.47884**（本轮不改白天，目标 ≤29.0 / ≥0.4795 未达）；**night-pier 35.0450/0.51273 不变**（目标 ≤34.8 未达，残差在天空/水面，非本行 scope）；其余 9 个回归机位**逐值不变**。
> **只改 1 个 shader**：`assets/shaders/tidewater/wood.frag`（+29/−1 行；全部夜间门控 + 摊位世界盒门控）。**0 新资产 / 0 几何 / 0 灯 / 0 碰撞体 / 未改 C++ / 未动他人 shader / 未 commit/push**。
> 沙盒在 W20 基线 exe `0DAEFE57` + 基线 shader 上隔离复测；合并树（共享 exe `DD443505` @02:13:40 + 其它 agent 的 beauty/canopy/ocean WIP）复测的三个机位**与沙盒逐值相同**（§5）。

---

## 0. 验收对象 / exe / 沙盒

| 项 | 值 |
|---|---|
| 基线 | `tmp/final20/`：exe `0DAEFE57D87C…` @01:48:46，3,447,808 B；shaders-base（85 files，缺 wood.frag sha `B32BB9E9…`） |
| 基线复测（沙盒） | village 29.1318/0.47883；night-village 12.1483/0.85757；night-pier 35.0450/0.51273（与 baseline.md 逐值一致） |
| 私有 A/B 沙盒 | `tmp/m2/village10/run/`：`bin/`（exe=0DAEFE57 + dll/plugins/gen_cache）、`shaders/tidewater/`（base shader 树，仅 wood.frag 换本轮版本）；`TW_BUILD_DIR=tmp/m2/village10/run`。所有 base/v*/reg 都在同一 exe+shader 树上，不受其它 agent 共享构建漂移影响 |
| 复测脚本 | `tmp/m2/village10/run.ps1`（-Tag/-Views/-Res）、`runshared.ps1`（共用 exe）、`ana2.py`（128px tile SSIM/RMSE 分解）、`boxes.py`、`matstat2.py`（材质 ID 掩膜分解；用 `dbg2/` 的材质 ID 调试渲染）、`mkcrops10.py` |
| 改动文件（仅 1） | `assets/shaders/tidewater/wood.frag`（并同步 `build/shaders/tidewater/wood.frag`）；最终 sha `E98E2D32…` |
| patch 存档 | `tmp/m2/village10/village10.patch`；最终文件 `tmp/m2/village10/wood-final.frag` |
| 未改 | village.frag / village.vert / props* / prop.frag / local_lights.inc / gen village / tidewater_main.cpp / tunables.inc / terrain.frag / sky / ocean / canopy / shadow / beauty / grass.vert / 所有 C++ |

## 1. 最终 2560×1267 指标（隔离沙盒 = 共享树复测一致）

| 机位 | W20 基线 | **village10 final** | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| **night-village** | 12.1483 / 0.85757 | **12.0482 / 0.85891** | **−0.1001 / +0.00134** | ≤12.05 / ≥0.8595 | RMSE ✅；SSIM 差 0.00059 |
| **village** | 29.1318 / 0.47883 | **29.1316 / 0.47884** | −0.0002 / +0.00001（噪声） | ≤29.0 / ≥0.4795 | ❌ 白天未动 |
| **night-pier** | 35.0450 / 0.51273 | 35.0450 / 0.51273 | 0 | ≤34.8 | ❌ 未动（非本 scope） |
| night-beach | 31.7861 / 0.66980 | 31.7861 / 0.66980 | 0 | ±0.2/0.004 | ✅ 逐值不变 |
| beach | 17.0255 / 0.81575 | 17.0255 / 0.81575 | 0 | 同上 | ✅ |
| pier | 25.8461 / 0.51965 | 25.8461 / 0.51965 | 0 | 同上 | ✅ |
| boatHelm | 28.3396 / 0.53731 | 28.3396 / 0.53731 | 0 | 同上 | ✅ |
| boatFish | 58.7791 / 0.37379 | 58.7791 / 0.37379 | 0 | 同上 | ✅ |
| aerial | 25.7790 / 0.44605 | 25.7790 / 0.44605 | 0 | 同上 | ✅ |
| palms | 29.9328 / 0.65847 | 29.9328 / 0.65847 | 0 | 同上 | ✅ |
| tLowSun | 24.3703 / 0.57060 | 24.3703 / 0.57060 | 0 | 同上 | ✅ |

（沙盒 `base/` 复测 night-beach 31.7861/0.66980、night-pier 35.0450/0.51273 与 baseline.md 一致；day 机位取 baseline.md QA 值。）

## 2. 改动清单（`wood.frag`，file:line，全部夜间/摊位门控）

前置发现：**`twStall` 会泄漏**——只有摊位 geode 设了 `twStall=1`，其它 wood 组没设 0，OSG uniform 状态按绘制顺序残留，所以摊位之后绘制的 beach/boardwalk 也读到 1（v1 的 `twStall>0.5` 内景补光把近景木栅栏/绳全部点亮，`fence` 区 d 变暖 +5.8 R）。因此本轮所有新加逻辑**改用摊位世界盒**（`twStall::matrix` 的逆：`sLx=(x+49.9)*0.1205+(y+74.6)*0.9927`、`sLy=-(x+49.9)*0.9927+(y+74.6)*0.1205`，|sLx|<1.3..1.45、|sLy|<0.8..0.95）门控，不再新增泄漏面。

| 位置 | 改动 | 依据 / 效果 |
|---|---|---|
| L78（mat 7 冰/台面） | 夜间冰 albedo `1.25 → 1.80`（暗木台面 0.015 不变） | 21h 冰台 ref 45,36,27；port 34,28,20 → 均值回到 (+10,+10,+6)；`countertop` RMSE 45.27→42.25，share 0.80→0.71% |
| L195–202（new） | 夜间、**摊外**上表面 mat 0 的 `localL ×0.72`（灯笼照亮的板道/近场） | `bwpawn` ref 83.9,63.3,41.7 vs port 90.5,68.3,43.9 → 现 d (+1.4,+1.2,0.0)，RMSE 24.55→24.01；`bwnear` 9.53→8.42；sandfg 7.19→6.88 |
| L228–232（new） | `nkS`/摊位世界盒 `sBox` 定义（供下面三条共用） | 修 twStall 泄漏 |
| L233–236（new） | mat 2 摊顶夜间**加性**补光 `vec3(0.028,0.030,0.033)` | 21h ref 摊顶 ~18,17,16，port 2..4（落在 sRGB 趾部）；`roof` RMSE 27.26→24.03，d 从 (−9.1,−9.3,−9.5) → (+0.6,+0.9,+1.5) |
| L237–241（new） | 摊内背板（mat 0、sLy<−0.55、z<4.4）夜间暖加性 `vec3(0.120,0.095,0.065)` | ref 摊内（含未建模的鱼贩人形）50,38,27 / 后壁 30..50；port 2..6。`interior` RMSE 57.86→42.05，d (−44.7,−34.1,−24.4)→(−3.0,0.0,−0.6)，share 1.75→0.94% |
| L242–244（new） | mat 8 柜台前板夜间冷降 `vec3(0.48,0.62,1.15)` | ref 7,5,4 vs port 12.5,7.3,3.0 → d (+5.5,+2.2,−0.8)→(+3.5,+1.5,−0.5)，RMSE 13.85→13.30 |
| 白天 | **不改**（所有新项乘 `smoothstep(0.15,0.75,twNight)`；`village` 白天 29.1316 与基线 29.1318 同噪声级） | 见 §6 白天线索 |

（白天色值/板道 tint/接缝均保持 W18/W19 已调值：day 板道 tint 仍为 `0.740,0.735,0.730`、接缝 `0.28/0.055`、`row = vWorld.y/0.252`。）

## 3. 过程 A/B（全部同一沙盒 exe `0DAEFE57` + 基线 shader 树）

| 轮 | 内容 | night-village | village(day) | 判定 |
|---|---|---|---|---|
| base | W20 基线 | 12.1483 / 0.85757 | 29.1318 / 0.47883 | — |
| v1 | 摊顶 ×2.05、冰 1.7/0.03、柜台冷降、内景 `twStall` 加性 0.10、板道 `twStall<0.5` localL ×0.86、白天板道 tint (0.74,0.78,0.84) | 12.1938 / 0.85545 | 29.1369 / 0.47885 | ❌ **twStall 泄漏**点亮 fence/板道；白天 tint 变差 |
| v2 | 全部改摊位世界盒；摊顶加性 0.0058；内景加性 0.011；冰 1.70；柜台冷降；**去掉**板道 localL、白天 tint 还原为 0.74/0.735/0.73 | 12.1405 / 0.85801 | 29.1316 / 0.47883 | ✅ 泄漏修复（fence 不变）；白天=基线 |
| v3 | 摊顶 0.014；内景 0.045；冰 1.95；板道 localL ×0.82 | 12.0827 / 0.85870 | — | ✅ 持续 |
| v4 | 摊顶 0.028；内景 0.12；柜台 tint (0.48,0.62,1.15)；板道 localL ×0.72 | 12.0527 / 0.85895 | 29.1316 / 0.47884 | ✅ 最佳 SSIM |
| v5（试） | 白天板道接缝 0.15/0.080 + tint (0.72,0.75,0.79) | — | 29.1808 / 0.47812 | ❌ 弃 |
| **v5b** | v4 + 内景门 sLy<−0.55、内景加性改 (0.120,0.095,0.065)、冰 1.80 | **12.0482 / 0.85891** | 29.1318 / 0.47883 | ✅ **最终**：RMSE 达 ≤12.05 |
| s1（试） | v4 + 板道板宽 `row = vWorld.y/0.200` | 12.0462 / 0.85929 | 29.1127 / 0.47828 | 线索：夜 SSIM 最好但白天 SSIM −0.00056；未采用（§6） |
| r1（试） | v4 + 金属屋面 albedo ×1.35（`village.frag` vlgRoofMetal） | 12.0546 / 0.85859 | 29.1185 / 0.47851 | ❌ 白天 SSIM −0.0003、夜略差；未采用（§6） |
| r2（试） | 仅喷漆屋面（galv=0）×1.80 | 12.0495 / 0.85839 | 29.1317 / 0.47858 | ❌ 弃 |

`diff --stat`：`wood.frag | 30 +++++-` → 1 file changed, 29 insertions(+), 1 deletion(-)。

## 4. 回归（沙盒 `reg/`，v4 同代码路径；v5b 只再改摊位盒内 ice/内景，摊外机位不可能受影响）

night-pier 35.0450/0.51273、night-beach 31.7861/0.66980、beach 17.0255/0.81575、pier 25.8461/0.51965、boatHelm 28.3396/0.53731、boatFish 58.7791/0.37379、aerial 25.7790/0.44605、palms 29.9328/0.65847、tLowSun 24.3703/0.57060 —— **全部与基线逐值一致**（8 位有效数字内），0 回归。

## 5. 合并树状态（供 lead 复测）

- 共享 exe 在 02:13:40 被其它 agent 重建：`DD443505…`，3,448,832 B；共享 `build/shaders` 相对基线有 `beauty.frag / canopy.frag / canopy_imp.frag / ocean.frag`（其它 agent WIP）+ 本行 `wood.frag`。
- 本行 `assets/wood.frag == build/shaders/wood.frag`（sha `E98E2D32…`），`assets` 与 `build` 全树一致。
- 02:15 一次合并采样出现 night-village 53.17 / night-beach 44.8（当时 exe 刚 02:13:40 重建、shader 树正被同步，属瞬时中间态）；02:28 复测 **village 29.1316/0.47884、night-village 12.0482/0.85891、night-pier 35.0450/0.51273**，与沙盒逐值相同 → 目前其它 agent 的 WIP 对这三机位无影响，本行改动在所有现有树上都成立。

## 6. 未达成 / 交接线索

1. **village 白天 ≤29.0 / SSIM ≥0.4795 未达**（29.1316/0.47884）。白天残差主体不在本行 scope：`forest-top` 33.7% MSE、`sand-fg` 13.6%、`field-mid` 13.2%（草/地形/森林；见 `boxes.py`）；`village` 材质（village.frag+wood.frag 所有像素）掩膜后只占 **13.7%** 总 MSE（`matstat2.py`：red(0) 9.73%、blue(2) 1.93%、yellow(3) 1.11%、magenta 0.24%、orange 0.36%）。
   - **最大可吃项（白天）**：**金属屋面（mat 2）整体太暗**——`blue(2)` 掩膜 day d=(−19.4,−14.5,−6.9)、RMSE 37.66（1.93% MSE）；其中 **青色屋的珊瑚色屋顶（x 500–900, y 380–660）** 单独占 **0.88% 总 MSE / RMSE 60.6**，ref 187,142,114 vs port 140,102,90（d −47,−40,−24）；右排屋面 d ≈ (−18,−9,−2)。r1（×1.35 全局）把它拉到 d −37,−35,−21、全天 RMSE −0.013 但 SSIM −0.00033；r2（喷漆屋面 ×1.8）白天 RMSE 不变、SSIM −0.00025 → 单纯提亮不对，**更像该屋顶的 rust/漆色/金属度配比问题（`vlgRoofMetal` 的 rust 混合/`galv`/`aTint`），或参考里该屋面的 tint 不同**。建议下一轮从 `vlgRoofMetal` 的 rust 与 paintCol 入手（或核对青色屋 roof 的顶点色），白天/夜晚同修（夜态高屋屋面也偏暗）。
2. **白天板道**：`red(0)` 板道 3.17% MSE、RMSE 32.61、d (+4.3,+0.8,−5.3)（偏暖）。参考板宽实测约 **0.20 m**（x=620 列 ref 接缝 1125/1146/1171/1196/1224，port 1120/1147/1176/1209/1242 → 当前 0.252 过粗）；s1 改 0.20 后 day RMSE −0.019、夜 SSIM +0.00034，但 day SSIM −0.00056（相位/接缝宽度没对齐）。建议白天考虑 `vUv.y`（沿板道米数）方向排板并把接缝加宽到 2–3 px（夜态 data 的 x=940 列接缝接不上，说明世界 y 排板在弯道处相位漂移）。
3. **night-pier 35.0450 → ≤34.8 未动**：本行只动 `wood.frag`，而 night-pier 读数**逐值不变**（说明码头甲板 mat 0 的上表面在此 shader 路径里受灯笼直射很弱/被其它项主导）；night-pier 残差大头在天空/海面（y0–384 约 33% loss，tile @(640,0) ssim 0.071）以及 y640–768 带（ssim 0.179，RMSE 31.9），非村落 scope，请 coast/sky 侧或下一轮 night 线处理。
4. **night-village SSIM 0.85891 vs 0.8595（差 0.00059）**：剩余 loss 主要仍是非本行范围——tile @(0,128) 2.31%、@(256,0) 2.11%、@(640,0) 1.88%（云形/山脊/远树线，sky/veg）；本行 scope 内摊区两 tile 已从 0.32/0.41 提到 ~0.41/0.43（总 loss 4.5%→4.2%），继续提升受几何/贴图差异限制（鱼贩人形、招牌、冰台鱼形、屋面形状未建模）。
5. **C 远窗暗墙 (1600..1620,495..505) 未改**：仍 15,18,21 vs ref 13,17,22（R/G +2、B −1，RMSE 3.6，20×10 px，<0.001 RMSE）。village9 已说明单一常数顾此失彼，本行亦未找到不联动 C 屋/中排的世界盒定位；留作 cosmetic。
6. **中排高屋夜态**：夜 tile @(1228,400) 仍 −16 R（0.88% MSE 级）：该处 ref 是屋面/山墙+前树，port 被 canopy 遮挡（veg 遮挡，forest 侧）且屋面本身偏暗；与 §6.1 的屋面问题同源，若屋面提亮/着色修正，该处也会受益。
7. 未 commit/push；未改 README/docs/PLAN/tools/shot.ps1；未动他人 shader/C++；`tmp/m2/village10/run` 私有沙盒保留，可复跑。

## 7. 三行裁图（`tmp/m2/village10/crops/`，上=ref / 中=W20 基线 / 下=after v5b）

- `cmp-night-full.png`（整幅）
- `cmp-night-joe.png`（600,590–1080,970 ×2）：摊顶提亮、内景暖补光、冰台提亮、柜台前板冷降
- `cmp-night-bw.png`（840,860–1080,1110 ×3）：板道+灯笼桩（localL ×0.72）
- `cmp-night-tall.png`（1150,340–1420,580 ×3）：中排高屋（未改，作对照）
- `cmp-night-field.png`（1000,480–2400,1000）：中段沙池/田（未改，对照）
- `cmp-day-full.png`（整幅）、`cmp-day-joe.png`（480,600–900,940 ×2）：白天与基线逐像素一致（对照）

## 8. 证据文件

- `tmp/m2/village10/base/`：沙盒 W20 基线 village/night-village/night-pier（.bmp_0.bmp/.png/.json/.log）+ 分析图（`day-ssimmap*`、`night-ssimmap*`、`grid.png`、`cmp-*`）
- `tmp/m2/village10/{v1,v2,v3,v4,v5,v5b,s1,r1,r2,reg,merged}/`：各轮 2560×1267 截图 + json
- `tmp/m2/village10/dbg2/`：材质 ID 调试渲染（wood/village 各材质纯色），`matstat2.py` 据此做掩膜分解
- `tmp/m2/village10/{wood-base,wood-v2..v5b,wood-final,village-base,village-r1,village-r2,terrain-base,prop-base}.frag`、`village10.patch`、`gen1..gen3.cjs`、`mkdebug.cjs`、`run.ps1`、`runshared.ps1`、`ana2.py`、`boxes.py`、`matstat2.py`、`mkcrops10.py`
- sha：base wood `B32BB9E9…`；final wood `E98E2D32…`（assets & build 一致）；patch `A7A80F97…`
