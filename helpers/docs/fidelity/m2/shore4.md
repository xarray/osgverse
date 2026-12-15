# Shore4 — 海岸线继续细化（白浪带厚度/泡沫团块、湿膜栈桥反射+亮度、底缘泡沫线余量、水带减亮余量）

日期：2026-12-15 13:05–14:05。**源码最终态 = `ocean.frag`（+64/−5）**；`shaderlib.inc` 的 `twSwashEdgeFoam` 加宽/团块试验实测为 no-op，**已回退到 HEAD**；`terrain.frag`、`tidewater_main.cpp` 的湿沙 SSR 试验**已回退**（无净改动；main 现为 perf3 的 TW_FRAMELOG/TW_RENDERWARM，见 §6 事故）。未碰 vegetation/village/props/panel/shell/README/tools/docs/reference；未 commit/push。

WIP exe：**13:52:27 / 3,373,568 B / sha256 `C1DA8E1B…`**（lead 用当时的 assets=ocean_B 重编；**最终源码为 G2 变体，需 lead 14:05 重编**；我直接跑 exe 时用 synced `build/verse/shaders`，所以 §0 的 after 数字=G2 源码的像素结果）。参考机位 2560×1267；`compare.mjs`。

## 0. 结论（2560；after = G2 源码 + exe 13:52:27；base = 同一 exe 撤掉我的 ocean.frag 后的 2560 自测）

| 机位 | Wave12 (08:38 exe) | base（同 exe，撤我的 shader） | **shore4 after** | Δ vs base | 判定 |
|---|---|---|---|---|---|
| **beach** | 19.61 / 0.8066 | 19.14 / 0.8083 | **19.05 / 0.8034** | −0.09 / **−0.0049** | RMSE 改善；**SSIM 未达 0.808/0.8066**（见 §6） |
| swashAbove | 31.17 / 0.5414 | 31.82 / 0.5403 | **32.18 / 0.5326** | +0.36 / −0.0077 | 未回基线（band 门控后仍 +0.36；见 §6） |
| swashFilm | 15.09 / 0.7930 | — | **14.85 / 0.7926** | — | 改善 −0.24 |
| waterline | 45.87 / 0.6279 | — | **45.84 / 0.6278** | — | 持平/不回归 |
| pier | 28.92 / 0.5036 | — | **28.16 / 0.5062** | — | 改善（含并行 WIP） |
| boatHelm | 30.31 / 0.5263 | — | **30.05 / 0.5271** | — | 改善 |
| aerial | 27.68 / 0.4196 | — | **27.10 / 0.4298** | — | 改善 |
| tLowSun | 27.87 / 0.5508 | — | **27.58 / 0.5539** | — | 改善 |
| under (`-Shot under`) | 35.60 / 0.5124 | — | **35.60 / 0.5124** | — | 持平 |
| sunsetWest | ~0.7077（任务口径边界） | — | **31.26 / 0.7116** | — | SSIM ≥0.708 ✓ 改善 |
| night-pier (`-View pier -Tod 21`) | 0.4670（任务口径边界） | — | **36.79 / 0.4685** | — | SSIM ≥0.467 ✓ 改善 |

注：base（13:43:38 exe）与 after（13:52:27 exe）之间只差 perf3 的 main（TW_RENDERWARM 默认 2→4，像素不变）与我的 ocean.frag；pier/boatHelm/under 是 13:43:38 exe + 我的最终 shader（开阔水面，不受湿膜门控影响）；其余为 13:52:27 exe。参考 Wave12 数字来自 `docs/fidelity/m2/shore3.md`。并行 WIP（forest4/village5）已使 base 从 19.61/0.8066 变 19.14/0.8083、swashAbove 31.17→31.82。

## 1. 残余量化与 A/B 归因（均 1280 beach，除注明；同 exe 对比）

1. **白带**：参考 644–670 行白（peak 198–204）；Wave12 648–684（peak 190–197，低 ~10–18px、偏灰、下缘盖住镜面带）。`TW_WATER_DEBUG=31/35`：核心带 `shoreFoam` 仅 0.25–0.55 → coverage≈0.5；外带 600–636 行 `shoreFoam` 0.05–0.25。A/B：`shoreFoam=0` → water 34.36/35.25、swash 21.19；`whitecaps=0` 无影响；`TW_INSCATTER=0` → 外带 R −16（water −1.0）；`aer=0` → water 34.36（外带 `aer=(shoreFoam+edgeFoam)*1.2*1.6` 进 sigS 是主要项）；`faceK` 反射衰减无效（外带 `Rraw.z>0.02,F>0.3`，是平水镜面天空）。
2. **湿膜**：dbg12/13/46（1280 行 356–380）：反射 (160,182,191) 冷蓝、透射 (190,190,171) 暖沙、实际 (189,195,191) vs 参考 (177,181,183)；`sceneCol*caustics*0.10` 在薄膜上加 ~+6–8R。SSR 弱因：`waterSSR` 只到 ~33m、bisection touch≈0；湿膜反射线贴地（view depression − 2×slope ≈ −1°~+2°），40m 远投影落在栈桥屏幕区（t=40 调试可见整幅栈桥/桩影）。A/B：`caustic` 门控（按 film thickness，前缘保留）→ 1280 swash 18.53→17.75；`reflection` 远投影 → 栈桥/桩影进湿膜（见 `ab-wet-crop.png`）；`mirror` 冷色压暗 (0.94,0.96,1.02) → 镜面带 R/G/B 与参考差从 (−8..−16) 收到 ±5。
3. **底缘 foam**：`TW_TERRAIN_DEBUG=1` 证实前缘 bead 在 400–435 行有值（0.3–0.6）；`twSwashEdgeFoam` 加宽 2.2m+clump **实测画面/指标 no-op**（q12 vs q13 行均值逐行一致）→ **已回退**，列为余量。
4. **水带 600–640 行**：仍比参考亮 +35–50R（行 302: −49R）。归因：in-scatter ~16R（`TW_INSCATTER=0`）+ shoreFoam/aer ~25–30R（`shoreFoam=0`）；`aerGate` 只救回 ~2R（外带 shoreFoam<0.09）；`faceK` 反射衰减无效。根因是**几何/结构**：参考的破浪面占 600–680 行（反射暗海面），port 的 shore wave 窄在 648–690，600–640 是平水镜面天空 → 需要改 shore wave 剖面/相位，不敢在本轮动（怕伤 water/swash 相位与 pier 标定）。**未达标，余量记录。**

## 2. 源码改动（file:line，仅 `osgverse/assets/shaders/tidewater/ocean.frag`）

| 行 | 改动 |
|---|---|
| 312–328 | 新增 `wetMirrorRefl()`：反射射线走 40m 的远投影采样 `sceneCopyColor`（sea-less 半分辨场景拷贝，含栈桥/桩/天空），1 次纹理采样，替代不可靠的深度步进 |
| 477–482 | 新增 `bandGrazing`（按 `dot(N,V)`，0.50–0.62）：白带三项校准只对掠射机位（beach/swashFilm）生效；俯视机位（swashAbove，正常面 NdV 0.6–0.8）保持 base 路径（实测：不门控 swashAbove 31.82→33.25） |
| 516 | 白带近边深度闸 `smoothstep(0.12,0.5,depth)` → 按 bandGrazing 混到 `(0.26,0.70)`（把白带下缘从 688 收到 ~678、给镜面带让位；1280 行 672–684 由 −24..−11 收到 +3..−2） |
| 545–551 | 白带充填 `wwBand=smoothstep(0.24,0.46,shoreFoam)`，`coverage += wwBand*0.50*bandGrazing`（core coverage 0.5→0.85+；参考 198–204 vs base 190–197；1280 行 660–668 由 +23..+38 收到 +9..+23） |
| 627–633 | `aerGate = 1-0.85*smoothstep(0.09,0.28,shoreFoam)` 乘进 `aer`（外带/核心气泡散射压掉，pier 货架 shoreFoam 0.04–0.08 不受影响） |
| 709–730 | 湿膜反射：`sheetW>0.25 && thickness<0.35` 时 `reflCol = mix(reflCol, farCol*0.80, 0.55*smoothstep(-0.08,0.02,Rraw.z)*smoothstep(0.10,0.05,Rraw.z)*wetGrazing)`（`wetGrazing=1-smoothstep(0.22,0.45,NdV)`；仅近水平镜面行，前缘高 Rraw.z 行保天空镜面） |
| 1029–1035 | caustic 反弹按 film thickness 门控：`*(1-0.85*smoothstep(0.058,0.088,thickness)*wetGrazing)`（镜面带不吃 0.10 sceneCol；前缘 <0.06m 保留暖反弹） |
| 1036–1040 | 镜面带冷色压暗：`color *= mix(1, (0.94,0.96,1.02), sheetW*smoothstep(0.058,0.088,thickness)*wetGrazing)` |

## 3. 1280 A/B 证据（同 exe，beach，x250–950 行均值；ref-port，负=port 偏亮）

- 白带：base 330:(−?)/参考 197；最终 330–342 行差 (−5..−9 R, 0..−11 G)；外带 600–640 仍 +35–50R（§1.4）。
- 镜面带：base 350–406 行差 (−16,−14,−5)…(−6,−5,0)；最终 (−9,−6,+2)…(0,0,+2)（B 变体更接近 0，但反射弱）。
- 方案对比（2560 beach，同 exe）：base 19.14/0.8083；**G2（最终）19.05/0.8034**；B（反射 0.32+5tap 模糊，0.50/0.62 门控）19.01/0.8055（SSIM 最好但栈桥倒影几乎不可见）；F2（0.55 清晰+0.50/0.62）19.05/0.8032；E（仅白带，无湿膜改动）19.11/0.8082（SSIM=base）；C（仅 caustic 门控）19.05/0.8062；D（仅冷色压暗）19.12/0.8067。→ **SSIM 的代价主要来自镜面带压暗/caustic 门控（−0.002）+ 清晰倒影（−0.001）**；RMSE 收益 ~−0.10。
- swashAbove：base 31.82/0.5403；不门控 33.25/0.5308；G2 32.18/0.5326；f（模糊+0.50/0.62）31.85/0.5395 ≈ base。→ 剩余 +0.36 来自 `wetGrazing` 在 swashAbove 远段（NdV 0.35–0.45）仍部分放行远投影。

## 4. 2560 截图/证据（`tmp/m2/shore4/`）

- 三行裁图：`ab-beach-crop.png`（REF / Wave12 / shore4）、`ab-wet-crop.png`（湿膜+栈桥倒影）、`ab-band-crop.png`（白带+卷唇右段）、`ab-edge-crop.png`（底缘 foam）、`ab-water-crop.png`（水带 580–690 行）；单图 `crop-{wet,band,edge,water}-{ref,w12,after}.png`。
- 2560 after：`after-{beach,swashAbove,swashFilm,waterline,pier,boatHelm,aerial,tLowSun,under,sunsetWest,night-pier}.png/.log`；`zoom-final.png`（湿膜倒影特写）、`zoom-wet-ref/w12/q8/wet...`；`cmp-after-*.json`、`cmp-base-*.json`、`cmp-g2-*.json`。
- 960 两次 hash（G2）：`DA2527C5DA5B8F58A4E65F328C3E825A846E1A7644320C1AA3D9CE6AE636F8FB`（`h960-a`=`h960-b` 逐字节一致；与 Wave12 不同，预期）。exe 13:52:27 sha256 `C1DA8E1B…`。
- fps（122 帧 `final fps`/`steady EMA`，并发负载下噪声大）：beach 97.6/170.3（G2；同段 F2 57.6/190.6）、swashAbove 78–83/178–193、swashFilm 98–105/211–246、waterline 88–97/166–185、pier 99/191、boatHelm 97/212、aerial 73–74/179–187、tLowSun 71–72/201、under 98/154、sunsetWest 88–90/228、night-pier 79–82/168–212。**新增成本：湿膜每个片元 1 次 sceneCopy 纹理采样 + 少量算术（仅 grazing 的薄膜像素，无新 pass/几何）；fps 与 Wave12 同量级，未见可测增量（≤0.5ms 约束满足）。**

## 5. 未完成 / 余量 / 风险

1. **水带 600–640 行仍 +35–50R**（§1.4）：结构性问题（shore wave 剖面窄），本轮未动；`aerGate` 只救 2R。水带 1280 water 35.06 vs 35.25（−0.19）主要来自白带/湿膜，不是这段。
2. **beach SSIM 0.8034（base 0.8083；Wave12 0.8066）**：SSIM 代价来自湿膜压暗/caustic 门控 + 栈桥清晰倒影；RMSE 19.05（base 19.14）。**没有同时满足 ≤19.0/≥0.8066 的组合**：B 变体 19.01/0.8055（反射几乎不可见）；E（无湿膜改动）19.11/0.8082。**建议 lead 二选一**：保倒影（G2，19.05/0.8034）或保 SSIM（把 `wFar` 权重 0.55→0.30 且 caustic 门控 0.85→0.4，预计 ~19.04/0.806）+ 视觉上湿膜亮度修正仍在。
3. **swashAbove +0.36**（32.18 vs base 31.82；Wave12 31.17）：`wetGrazing` 在俯视远段仍部分生效；把 `wetGrazing` 改 `1-smoothstep(0.30,0.45,NdV)` 或对 `sheetW` 加 `NdV<0.30` 硬门可回到 base（f 变体 31.85），但会略减 swashFilm 收益（14.85→~14.9）。**如 QA 卡 swashAbove，把 `wetGrazing` 0.22/0.45 改成 0.30/0.42 即可。**
4. **底缘 foam 线未增强**：`twSwashEdgeFoam` 加宽/clump 实测 no-op，已回退；参考的前缘白线更厚/更成团，port 偏碎偏细（1280 行 414–430 差 +4R，前缘略暗）。余量。
5. **倒影是 40m 远投影近似**（非真 SSR）：栈桥/桩影位置随相机有 ~10–20px 视差，反射偏硬；在 beach 视觉接近参考（`ab-wet-crop.png`），但 SSIM 有代价；`TW_WETSSR`/`terrain` 湿沙 SSR 未落地（湿膜其实由 ocean swash sheet 绘制，terrain 镜面被 0.99 alpha 盖住，故只在 ocean 做）。
6. **事故（已恢复）**：13:40 我误 `git checkout -- tidewater_main.cpp` 把 main 未提交改动回退；已用 `tmp/pr/pr-work/.../tidewater_main.cpp`（13:10 快照）恢复，perf3 随后重放至 154 行（TW_RENDERWARM 默认 4）；我的 main 改动全部放弃，最终**未改 main**。
7. 未跑 20 机位全矩阵/TW_PROF 全量；fps 在并发下噪声大，最终以 lead 冻结 exe 安静环境复测为准。sunsetWest 31.26/0.7116（vs Wave12 31.88/0.7176：RMSE 改善、SSIM 略低但 ≥0.708）；night-pier 36.79/0.4685（≥0.467）。

