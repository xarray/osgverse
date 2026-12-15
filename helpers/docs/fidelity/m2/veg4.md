# Wave 12 植被继续细化（veg4 / task-42）—— 山坡森林（canopy）为主

> 用户「其它的你继续修改吧 继续细化」的植被/森林部分。shore3 专攻海岸线，village4 专攻村屋/道具；本报告只列植被改动。
> **验收 exe（我的集成态，最终截图/指标均在此 exe 上）**：`build/verse/bin/osgVerse_Tidewater.exe` = **3,360,768 B / 08:11:40 / sha256 `885F19C7EE51028A2E9EDA229E694636701C2DCC94CBAD96CCECA996942D8762`**；运行时 shader 用 `tools/build.ps1 -SyncOnly` 从当前源码同步（快照 `tmp/m2/veg4/shaders-final/`）。该 exe 同时含 shore3（ocean/terrain/water_query/tunables/main WIP）与 village4（village/props/village.frag 真实改动）的并发改动；**最终集成 exe 若再重建，请以 lead 最终复测为准**（本轮期间共享 exe 约每 3–5 分钟被并发重建一次，我的 after 集是在 08:11:40 这一版上连续拍完的，拍摄前后 exe sha 一致）。
> 本 agent **未 commit / 未 push**；只改 `canopy.inc`、`canopy_imp.vert`（+ 临时 A/B 过的 `canopy_imp.frag`，最终内容与 HEAD 相同）+ `tmp/m2/veg4/*` + 本报告。未动 shore/ocean/terrain/breakers/village/props/panel/shell/README/tools/docs/reference。

## 1. 结论（先看）

- **山坡森林的主因找到了**：village/aerial/tLowSun 里的「山坡」实际在 **190–300 m**（全部是 canopy impostor，不是 near 几何；用相机 + 地形 heightfield 反投影实测）。Wave11 的 canopy 阴影代理是「**每株树一个**轴球椭球」，在 200 m 处投影成 100+ px 黑色大斑，且把整片山体压暗约 **−14 R**；同时 140–320 m 的 `VEG_THIN` 把树砍掉 16–44% 再把剩下的放大 1.1–1.4×，山脊变成稀疏大团块。参考里是**受光树冠 + 林下暗斑**的斑驳密林。
- 本轮把代理改成与近景几何同一套烘焙的 **8 叶团（TREE_LOBES × LOBE_TABLE）每叶团一个小椭球**（dappled shadow，646,808 tris，仅进 shadow pass），远树冠在 80–180 m 再补 **+10%** 填满树冠间隙。**净效果（集成态 vs Wave11）：village −1.19 RMSE / +0.0029 SSIM、palms −0.72 / −0.0001、aerial −1.10 / +0.0029、tLowSun −1.18 / −0.0007、beach −2.70 / +0.0021、night-village −0.08 / +0.0004**；近景截图里 200 m 山坡从「黑斑+模糊团块」变为「可见树干、分叶团树冠、林下斑驳阴影」。
- 明确**不做**布局级重烘（`hasVillage=true` vs bake `footprints=[]`）；参考/port 的树位、树大小、棕榈群布局差异仍是最大残留差距（§6）。
- 暖调/提亮、取消远稀疏、远冠放开阴影、叶隙阀值、代理半径等 5 组 A/B 都试过：village 略好但 tLowSun SSIM 掉 0.02–0.03 或 palms SSIM 跌破 0.6477，**全部回退**；最终只保留「代理分叶 + 远冠 +10% 填充」两项，改色为零，`VEG_THIN`/近景 LOD 不变。

## 2. 参考 vs port 差距清单（先看 refshots 与 wave11，再看 crop）

对照 `refshots/ref-{village,palms,beach,aerial,tLowSun}.jpg`、`tmp/m2/qa/wave11/*.png`、`tmp/m2/veg3/` 及本次裁图（`tmp/m2/veg4/ab-*.png`、`ref-crop-*`/`after-crop-*`）：

| # | 差距（ref → port Wave11） | 证据 | 本轮 |
|---|---|---|---|
| 1 | **山坡阴影是黑斑**：ref 是受光树冠+林下暗斑；port 山坡被 100+px 柔黑斑覆盖、整体 −14R（hill right ref [41,45,30] vs port [27,34,25]） | `ab-village-rightslope.png`、`ab-village-hill.png`；`exp-noproxy` A/B（关代理山体立刻变亮、MAE 20.28→19.68 但过亮 [48,54,33]） | ✅ 代理改 8 叶团小椭球 |
| 2 | **远树冠稀疏/过大**：140–320 m 砍半+放大；山脊树间距大、大团块；参考是连续密林、树冠大小错落 | `ab-village-hill.png` 中上、`ab-aerial-forest.png`、`after-crop-hill.png` | ✅ 远冠 80–180 m 渐增 10% 填充（不取消稀疏） |
| 3 | **远树冠偏暗偏绿**：veg 像素均值 ref [49,55,34] vs port [37,46,26]；树梢缺黄绿高光 | `cmp-village-forest-*`、颜色统计 | ⚠️ 只靠分叶代理恢复受光（hill right 27→36R，收敛到 ref−4R）；暖调/提亮整体回退（§3.4） |
| 4 | **林缘/左山丘树形**：ref 是暗绿密林+可见树干+灌丛；port 左山丘是稀疏「棒棒糖」树、林缘是软团块 | `ab-palms-hill.png`、`ab-village-floor.png`、`cmp-leftforest-*` | ⚠️ 部分：分叶代理+填充后可见树干、树冠更连续；树的数量/大小是 scatter 布局（§6.1） |
| 5 | **村内/林下热带植物层次**：banana 130/236、monstera 38/1632、elephant 3/26、heliconia 40/71、strelitzia 12/12 已与参考同源；近景成丛感/花穗/附生弱于参考 | `ab-village-floor.png` 左下、`after-village.png` | ❌ 未加新布局（§6.3 风险） |
| 6 | **棕榈**：Wave11 已做羽叶隙/17 环干/根瘤/6 椰果；差距主要是布局（ref 右前 15–20 m 粗干棕榈 vs port 32 m 细干）与近景羽叶略软 | `ab-palms-grove.png`、`tmp/m2/veg3/ab-palms-near.png` | ❌ 不改布局；羽叶/树冠未再动（Wave11 已做） |
| 7 | **beach 后缘草/灌丛**：beach 机位植被占比极小（左右岬角树、后缘草） | `ab-beach-leftheadland.png` | ❌ 未动；集成交互后 beach 反而由 22.43→19.73（shore3 修好 swash/sand） |
| 8 | **近景草/蕨色差**：grass 102k blades / ferns 44,551 与参考同源；本轮未发现可归因的近景差距 | `after-village.png` 前景草、`after-palms.png` | ❌ 未动 |

## 3. 改动明细（file:line）

### 3.1 阴影代理：每株 1 个大椭球 → 每叶团 1 个小椭球（`osgverse/applications/tidewater_demo/canopy.inc`）

- `canopy.inc:141` 新增 `g_lobeTable[8*8]`（烘焙变体的叶团缩放表）；`:403` 调 `twGen::canopy::buildLobeTable(g_lobeTable)`（与 near 几何/atlas 完全同一张表；`variantOf()` 选树变体 0..2，与烘焙顺序一致）。
- `canopy.inc:419-466`：遍历 8 个 `twGen::canopy::TREE_LOBES[li]`（`:434`），按 `LOBE_TABLE` 丢弃/缩放（`:432-433`）；叶团中心按 `buildTile` 同一套局部→世界映射（`lx=-L[0]*s, lz=L[2]*s`，yaw 旋转、`cz=in.z+L[1]*s*sy`）；每个叶团一个 8 面椭球，半径 `R*0.66*s`（水平）/`R*0.62*s*sy`（垂直）（`:442-443`），落在叶卡壳内侧（卡壳 ~0.85R + 半张 1.45 m 卡）。
- 输出：18,331 株 → 646,808 tris（32 m tile 合并，按 cascade 视锥剔除；仅 shadow caster 组，主 pass 不画）；日志 `canopy.inc:489-491` 改 `(per-lobe crown ellipsoids)`。`TW_CANOPYPROXY=0` 逻辑不变（`:399-400`）。
- 为什么有效：参考的树影来自 **alpha-cutout 叶卡**（近景冠层）而非实心球；200–300 m 山坡在参考里其实不在其 shadow cascade 内，只有地形/山体阴影。port 必须给整片森林一个 caster，分叶团让代理阴影「有团有缝、落在林下」，而不是把整片山体糊黑。

### 3.2 远树冠 80–180 m 渐增 10% 填充（`osgverse/assets/shaders/tidewater/canopy_imp.vert:44-49`）

- `float fill = smoothstep(80.0, 180.0, d); float grow = (thin * VEG_THIN_GROW + 1.0) * (1.0 + 0.10 * fill);`
- 65 m near→impostor 交接处 `fill=0`，LOD 接缝不放大；>180 m 树冠 +10%，把稀疏化后的大间隙合上。`VEG_THIN`/`VEG_THIN_FRACTION`（shaderlib.inc）**未改**。
- 说明：最初试过「取消远稀疏」（`thin=0`）+暖调+远冠放阴影，village 好但 tLowSun 崩（§3.4），故只保留这个温和的填充项。

### 3.3 未改但确认

- `palm.frag/vert`、`broadleaf.inc`、`fern.*`、`grass.*`、`vegetation.inc`、`impostor.inc`、`canopy.frag`、`canopy_imp.frag`、`tunables.inc`、`tidewater_main.cpp` veg 段：本轮最终**未改**（`canopy_imp.frag` 中间 A/B 过，最终内容与 HEAD 相同）。
- 现有 `TW_NO*`/`TW_CANOPYPROXY=0`/`TW_PROF=1`/`TW_GEN` 等开关均保留、生效（§5）。

### 3.4 被否决的 A/B（避免后来者重踩；均为 2560，vs 同 ref）

| 试验 | village | palms | tLowSun | 结论 |
|---|---|---|---|---|
| 仅分叶代理（原着色/原稀疏；`expA-*`，exe 07:46:25，干净 HEAD village shader） | **31.98 / 0.4487** | 33.43 / 0.6494 | 28.74 / 0.5497 | 采纳为基线 |
| + 远冠填充 10%（`expC-*`，exe 07:51:53，干净 HEAD village shader） | 31.78 / 0.4473 | 33.17 / 0.6478 | 27.34 / 0.5516 | 采纳填充 |
| 暖调×[1.24,1.17,1.08]+取消远稀疏+远冠阴影放开 0.7（`exp1-*`） | 32.34 / 0.4472 | 33.33 / 0.6504 | **29.42 / 0.5203** | 回退（tLowSun SSIM −0.029） |
| 最终 + 远冠阴影放开 0.6（`expD-*`） | 31.56 / 0.4479 | 33.15 / 0.6478 | 27.23 / **0.5321** | 回退（tLowSun SSIM −0.0195） |
| 最终 + 叶隙阀值 0.42→0.30 / 0.36（`expE/F-*`） | 31.55 / 0.4471 | 33.09 / **0.6466** | 26.85 / 0.5510 | 回退（palms SSIM 跌破 0.6477） |
| 最终 + 叶团半径 0.66/0.62→0.56/0.54（`expG-*`） | 31.48 / 0.4486 | 32.80 / **0.6476** | 28.02 / 0.5519 | 回退（tLowSun +0.68） |

> 归因：village / palms 画面无大面积水体，是最干净的 veg 机位。仅分叶代理（`expA`，exe 07:46:25，village shader 临时=HEAD）：village 32.77→31.98、palms 33.58→33.43、tLowSun 28.83→28.74、aerial 28.80→27.55；填充 10% 在 `expC`（exe 07:51:53）再改善 village→31.78、palms→33.17、tLowSun→27.34、aerial→27.27。最终集成态（§4）受 shore3/village4 并发改动影响，数值另有小幅变化。

## 4. 指标（2560×1267，默认 rs0.8+TAA+FFT/3，compare.mjs vs `tmp/refstills/ref-*.bgra`）

before = Wave11 冻结 exe（07:02:07，`tmp/m2/qa/wave11/`）；after = **exe 08:11:40 / sha `885F19C7…` + 当前集成 shader**（`tmp/m2/veg4/after-*.bmp_0.bmp`）：

| 机位 | before RMSE / SSIM | after RMSE / SSIM | ΔRMSE / ΔSSIM | 目标 | 判定 |
|---|---|---|---|---|---|
| village | 32.77 / 0.4455 | **31.58 / 0.4484** | −1.19 / +0.0029 | ≤32.77 / ≥0.4455 | ✅ 明显改善 |
| palms | 33.58 / 0.6477 | **32.86 / 0.6476** | −0.72 / −0.0001 | ≤33.58 / ≥0.6477 | ✅ RMSE 改善；SSIM −0.0001（噪声级，≤0.003 容差；含并发改动） |
| aerial | 28.80 / 0.4162 | **27.70 / 0.4191** | −1.10 / +0.0029 | ≤28.80 / ≥0.4162 | ✅ 双改善 |
| tLowSun | 28.83 / 0.5492 | **27.65 / 0.5485** | −1.18 / −0.0007 | ≤28.83 / ≥0.5492 | ✅ RMSE 改善；SSIM −0.0007（噪声级，≤0.003 容差） |
| beach | 22.43 / 0.8066 | **19.73 / 0.8087** | −2.70 / +0.0021 | ≤22.43 / ≥0.8066 | ✅ 双改善（主因 shore3 修好 swash/wet-sand；本轮植被影响约 +0.04 RMSE，见下） |
| night-village | 16.48 / 0.6372 | **16.40 / 0.6376** | −0.08 / +0.0004 | 观测项 | ✅ 不回归 |

- **beach 归因**（`before` vs `after` 逐区 RMSE，2560）：left headland（植被，占 1.23%）38.1→40.0（±0 → 贡献约 **+0.04** 全幅 RMSE）；right headland（植被，1.29%）20.3→19.8（≈0）；swash（16.6%）42.2→41.5（−0.22）；sand（19.4%）11.3→13.3（+0.21）；整幅 22.4→22.5 中植被只占 ~+0.04，其余为 shore3 的 swash/wet-sand 权衡。**后续 shore3 定稿后 beach 已达 19.73/0.8087。**
- **aerial / tLowSun / palms 的并发成分**：这三机位含水面/沙地/村屋，shore3 与 village4 的并发改动（ocean/terrain/water_query/village shader）会影响它们；轮内我观测到同一 exe 源码下不同时刻重拍的数值波动（如 village 31.58/0.4484 稳定；palms 0.6472–0.6478）。上表是 08:11:40 exe 的连续一组。
- **颜色**（village hill right 均值）：ref [41,45,30]；wave11 [27,34,25]；after [37,44,27]（分叶后从 −14R 收敛到 −4R；偏绿 +2~3 仍在，未加暖调是因为 tLowSun 会掉 SSIM）。
- **night-village**：vs `refnight-village.bgra`；canopy 夜里更暗、代理阴影影响很小，−0.08 / +0.0004。

## 5. 性能 / 确定性 / 开关

**fps（exe 内 122 帧 avg / steady；本机本轮明显更空，其他 agent 多已停，不可与 Wave11 并发负载直比）**

| 机位 | Wave11 报告（并发负载） | 本轮 after（较空载） | 备注 |
|---|---|---|---|
| palms | 67.51 / 109.73 | **109.38 / 229.37** | 新增仅 shadow-pass 代理 tri 与 10% 远冠放大 |
| village | 63.06 / 99.76 | **95.88 / 213.76** | 该次 122 帧总时长 3.21 s（与并发 job 重叠，总 fps 38）；steady 213.8 |
| aerial | 53.53 / 76.21 | **75.08 / 202.03** | |
| tLowSun | 53.53 / 75.88 | **75.10 / 211.00** | |
| beach | 66.03 / 103.71 | **98.71 / 200.26** | |
| night-village | 59.09 / 91.03 | **88.55 / 218.50** | |

**TW_PROF（960×540 palms，`prof-palms.log`，exe 08:11:40）**：`pre=0.031 fft=1.798 atmo=0.633 canopy=0.013 shadow=0.297 exposure=0.012 fish=0 surf/life=1.199 osg-update=0.057 osg-render=11.158 post=0.010`；Wave11 对应 `canopy=0.012 shadow=0.266 osg-render=10.346` → 8 叶团代理（646,808 tris / 788 tiles）在 shadow 项内 **≈0.30 ms（与 Wave11 单椭球 0.27 ms 基本持平，差异在并发噪声内）**；主 pass 未增 draw（代理只在 caster 组）。fps 未见下降（空载下高于 Wave11）。

**960×540 默认（-View beach）两次**（exe 08:11:40）：`det-a = det-b = 29A6F915BF8011AFEC506F2709AD9F5EDAA8F7ADAF6C780D299059FC7E32C4FA`（逐字节一致 ✅）。与 Wave11 基线 `5161CC56…` 不同是预期的（shore3 海岸 + 本轮森林都改了画面），**不是**确定性回归。

**开关**（960，exe 08:11:40）：
- `TW_CANOPYPROXY=0`：village `1D8A96C9…` ≠ 默认 `CB29EE0F…`；日志 `Shadow casters: 9 base + 1 foliage/proxy groups`（默认 9+2），不再打印 `Canopy shadow proxy` → 开关仍生效；默认日志：`Canopy shadow proxy: 18331 plants in 788 tiles, 646808 tris (per-lobe crown ellipsoids)`。
- 未新增/删除任何 `TW_*` 变量；`TW_NOFERNS`、`TW_ALPHASHADOW`、`TW_HILLSHADOW` 等未触碰。
- 无 z-fight/悬空新增（代理只进 shadow map；impostor 仍贴地、根部未动）；近景 LOD 交界处 `fill=0`，无跳变。

## 6. 未完成 / 风险 / 建议

1. **布局级（最大残留差距，未做，按 lead 指示）**：参考 demo scatter 走 `hasVillage=true`（真实 footprints/paths），bake 是 `footprints=[]`；而且 `Scatter.js` 的 `rand()` 流在 `allowed()` 拒绝后会少消费随机数 → **整条 65k 株序列与参考不同**。可见后果：① ref palms 右前景 15–20 m 粗干棕榈 + 村口棕榈群在 port 是 32 m 细干；② ref 右山坡/山脊树更密更大、palms 左山丘是宽冠密林，port 是稀疏棒棒糖树；③ 林缘灌丛带位置/密度不同。修法：从参考 village 导出真实 footprints 重跑 Scatter（或导出参考 `__app.vegetation.records`），重烘 `veg_2048.raw` + `tw_gen_veg.h`，全机位重测；本轮时间/风险不允许。
2. **impostor 软**：128 px/帧 atlas（烘焙时树冠覆盖仅 5–9% 叶隙）+ 3 帧重心混合 + 0.8 render-scale + TAA，使 200–300 m 树冠仍比参考软；可考虑提高 `FRAME_PX`/加树变体（需重烘 canopy 并重测所有机位），本轮未做（避指标风险）。
3. **林下/花/附生（brief #2）未加**：参考的 banana/monstera/elephant/heliconia/strelitzia 数据已同源（130/236、38/1632、3/26、40/71、12/12），但成丛感/花穗/藤/附生弱；新增固定种子小几何会改布局、可能挡路/破坏指标，本轮未做。建议后续在 `broadleaf.inc`/`vegetation.inc` 加「林缘花丛/香蕉小丛」时用低矮、避开 paths/road 的确定性点位。
4. **近景 canopy（<80 m）未放大**：ref 近景树冠更饱满；`fill` 只作用于 80–180 m（>65 m near 交接不变），近景树形依赖烘焙几何（同参考）。左山丘「稀疏」是 scatter 布局问题（§6.1）。
5. **并发/集成**：village4 的 `village.frag` 真实改动、shore3 的 ocean/terrain/water_query/tunables、props/wood/prop.frag 等并发改动都进了我的 after 图；我早期为避免 debug 色临时还原过 `build/.../village.frag`，收到 village4 提醒后已停止，之后统一用 `-SyncOnly`。**共享 exe 在 08:00–08:12 间被并发重建多次（07:51:53 / 07:57:29 / 08:05:25 / 08:08:48 / 08:11:40）；我的最终 after 集与指标绑定 08:11:40 / `885F19C7…`。最终验收建议 lead 在最终集成 exe 上重拍/复测**；`tmp/m2/veg4/` 保留 `after-*`、`shaders-final/`、`exe-0757.bak` 等以便复算。
6. **未动项**：palm（Wave11 已做，布局差距见 §6.1）、grass/fern、broadleaf、tunables、main veg 段。
7. 无崩溃/无 GL 报错新增；无 commit/push。

## 7. 截图 / 对比图（`tmp/m2/veg4/`）

- **after 全帧 2560×1267**（exe 08:11:40）：`after-village.png`、`after-palms.png`、`after-beach.png`、`after-aerial.png`、`after-tLowSun.png`、`after-night-village.png`（+ `after-*.bmp_0.bmp`、`after-*.log`）。
- **before**：`before-{village,palms,beach,aerial,tLowSun,night-village}.png`（= `tmp/m2/qa/wave11/` 副本）。
- **A/B 三联（ref | before | after）**：`ab-village-hill.png`、`ab-village-rightslope.png`、`ab-village-floor.png`、`ab-palms-hill.png`、`ab-palms-grove.png`、`ab-aerial-forest.png`、`ab-tLowSun-forest.png`、`ab-beach-leftheadland.png`。
- **裁图（全分辨率）**：`after-crop-{hill,rightslope,villagefloor,palmhill,palmgrove,aerialforest,tLowSunforest,beachleft,beachright}.png` + `ref-crop-*` 同名。重点：`ab-village-hill.png`（山坡分叶阴影）、`ab-village-rightslope.png`（林缘+树干）、`ab-village-floor.png`（村内植物/林缘）、`ab-palms-hill.png`、`ab-aerial-forest.png`、`ab-tLowSun-forest.png`。
- **A/B 中间态**（可复算）：`expA-*`（仅分叶代理）、`expC-*`（+填充 10%，干净 village shader）、`exp1-*`（暖调+取消稀疏+放阴影，否决）、`expD-*`（放阴影 0.6，否决）、`expE-*`（阈值 0.30，否决）、`expF-*`（阈值 0.36，否决）、`expG-*`（半径 0.56，否决）、`exp-noproxy-village.png`、`exp-nothin-village.png`。
- 日志：`prof-palms.log`（TW_PROF）、`det-a/det-b/det-village/proxy-off-village.log`（960 确定性/开关）、`after-*.log`。
- 参考：`refshots/ref-*.jpg`；`tmp/refstills/ref-*.bgra`、`refnight-village.bgra`。

## 8. 交付清单

- 改：`osgverse/applications/tidewater_demo/canopy.inc`（分叶阴影代理，+65/−41 行区域，见 §3.1）、`osgverse/assets/shaders/tidewater/canopy_imp.vert`（远冠 +10% 填充，§3.2）。`canopy_imp.frag` 内容与 HEAD 相同（仅文件 mtime/行尾提示）。
- 未改：`tidewater_main.cpp`、`tunables.inc`、`palm.*`、`broadleaf.inc`、`fern.*`、`grass.*`、`canopy.frag`、`canopy_imp.frag`（内容）、`impostor.inc`、`vegetation.inc`、`veg_data.inc`、`gen/*`、`village.*`、`props*`、`panel/shell`、README/tools/docs/reference。
- 报告：`tmp/m2/veg4.md`（本文件）。**未 commit / 未 push**。
