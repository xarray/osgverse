# Wave 14 山坡树/植被呈现优化（forest5 / task-50）

> 用户试玩后「山坡树」细节优化。**只改**：`osgverse/applications/tidewater_demo/tidewater_main.cpp`（`createTerrain` 的 canopy carpet / 岩/林下色段，~45 行）、`canopy.inc`（树影代理默认关，注释+1 行逻辑）、`assets/shaders/tidewater/canopy.frag`、`canopy_imp.frag`（冠层暖调，各 3 行）、`gen/tw_gen_canopy.h`（仅注释：记录 256px A/B 及回退；`FRAME_PX` 仍 128）；其余 **未动**：scatter/`veg_2048.raw` 布局与计数、ocean/terrain.frag/shore、village/props、panel/shell/window、README/docs、tools、reference。**未 commit / 未 push**。

> **exe / 并发说明**：本轮共享 exe 被 perf4/ux5/coast5/night5 持续重建（15:25:49 → 15:32:54 → 15:35:55 → 15:38:31 → 15:42:14 → 15:52:13）。每个 A/B 尽量同 exe；t0（15:25:49）复测 5 机位与 wave13 **逐位一致**（village 31.03/0.4689、tLowSun 27.71/0.5540、aerial 26.97/0.4299、swashAbove 31.82/0.5401、palms 31.83/0.6529），说明他人 WIP 对这几机位当时≈0。**最终数值以 lead 集成 exe 为准**；本报告同时列 t8（15:42:14 exe，coast5 x3 海面 WIP 之前）与 final（15:52:13 exe）两组。

## 1. 结论（先看）

1. **山坡主因找到并修复：canopy carpet 一直是死代码。** `twVegData::cover()` 读 veg bake 的可选 land block（`blocks>=2`），而参考 bake 与 C++ 回退都只写 grass block（header byte 28 = 1，文件仅 32+65383×44+1024²×4 B）→ `land` 永远为空 → `forestW`/`bareW` 恒 0 → `tidewater_main.cpp` 的 canopy carpet/林内岩抑制/林下地板/林缘 jungle 过渡**整段从未执行**。port 山坡因此是裸土+大面积灰岩+稀疏树，参考是连续密林。
2. **按参考 `Terrain.js` 的 `jungleW`/`rockW` 重算后（`createTerrain`，不动几何/高度/掩码/沙滩/水/村）**：山坡被深绿 canopy 覆盖，岩石只在高处/陡面/岩石掩码处按噪声破碎露出；林下山体从「灰岩+浅绿草」变成参考的暗绿密林。**收益最大**（carpet on/off 同 exe 前后：village 31.03→30.60、palms 31.83→30.95、aerial 26.97→26.80、tLowSun SSIM 0.5540→0.5576）。
3. **树影代理默认关**（`TW_CANOPYPROXY=1` 可开）：carpet 生效后，整岛 647k-tri 代理把 150–300 m 树冠和山坡一起压暗（参考里 >65 m 的树是 billboard、根本不投影），并让 swashAbove 右岬角在沙上投出一片阴影。同 exe A/B：village 30.59→30.23、tLowSun 27.71→27.40、swashAbove 31.87→30.94、palms 30.95→30.87；aerial 26.80→26.90（RMSE +0.10）但 SSIM 0.4321→0.4370。**净收益大，默认 off**；视觉：林下仍有 carpet 暗绿 + near 冠层明暗，山体不再被代理糊黑（见 `crops/*-ref-w13-after.png`）。
4. **冠层暖调**（`canopy.frag`/`canopy_imp.frag` 同一系数，仅冠层 albedo）：参考山坡林是偏棕橄榄（R/G≈0.9、B/G≈0.65），port 冠层 G 偏高 10–20%。`×vec3(1.14, 0.94, 1.14)`（非全场景调色，不动地毯/水/沙/村）：tLowSun 27.40→27.31、swashAbove 30.94→30.63、village 30.23→30.20、palms 30.87→30.86；aerial 26.90→27.01（SSIM 0.4370→0.4383）。配合地毯暖调（`TW_CARPET` 默认 `1.0, 1.18, 0.86, 1.20, 1.25`）再得 village 30.20→30.14、aerial 27.01→26.95。**采纳**（与 veg4 被否的「整体×暖」不同：这里是冠层+canopy 地毯两处、小幅度、逐块验证）。
5. **impostor 256px：评估后回退 128。** 同 exe（15:25:49）A/B：village 31.03→31.45、aerial 26.97→27.25、palms 31.83→31.91、tLowSun RMSE 27.71→27.39 但 SSIM 0.5540→0.5469。参考就是 128px bake；256 使叶 mip 少 minify → 覆盖率/高频细节超出参考，SSIM/RMSE 全输；显存 2×11.8→2×47.2 MB（+mips ≈ +95 MB），bake 约 4×（~6 s vs ~1.5 s，仅缓存缺失时一次），fps 无一致变化。**「软」不是分辨率问题，是森林色调/覆盖问题**——已由 carpet+色调解决。
6. **目标**（final exe 15:52:13 / `B93834F67E45`；括号内为 t8 15:42:14 exe，海水 WIP 前）：

| 机位 | wave13 基线 | **final** | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| village | 31.03 / 0.4689 | **30.14 / 0.4745** | −0.89 / +0.0056 | ≤30.9 / ≥0.470 | ✅ |
| tLowSun | 27.71 / 0.5540 | **27.42 / 0.5610**（t8 27.30/0.5613） | −0.29 / +0.0070 | ≤27.4 / ≥0.556 | ⚠️ 27.42（t8 27.30 达标；final +0.12 来自 15:52 exe 的海面 WIP，见 §6） |
| aerial | 26.97 / 0.4299 | **27.09 / 0.4383**（t8 26.95/0.4385） | +0.12 / +0.0084 | ≤26.7 / ≥0.432 | ⚠️ SSIM 达标；RMSE 差 0.39（t8 差 0.25；残差含泻湖 G−16，非林） |
| palms | 31.83 / 0.6529 | **30.84 / 0.6554** | −0.99 / +0.0025 | ≤31.6 / ≥0.654 | ✅ |
| swashAbove | 31.82 / 0.5401 | **30.74 / 0.5435**（t8 30.63/0.5435） | −1.08 / +0.0034 | ≤31.6 / ≥0.541 | ✅ |
| beach | 19.12 / 0.8036 | **18.51 / 0.8020** | −0.61 / −0.0016 | 不回归 ±0.15/±0.003 | ✅（SSIM −0.0016 在容差内；含 shore WIP） |
| pier | 28.16 / 0.5064 | **27.28 / 0.5093** | −0.88 / +0.0029 | 不回归 | ✅ |
| boatHelm | 30.05 / 0.5271 | **28.36 / 0.5329** | −1.69 / +0.0058 | 不回归 | ✅ |
| boatFish | 60.08 / 0.3649 | **58.48 / 0.3703** | −1.60 / +0.0054 | 不回归 | ✅ |
| night-village | 14.59 / 0.6504 | **13.76 / 0.6493** | −0.83 / −0.0011 | 不回归 ±0.15/±0.003 | ✅ |
| night-aerial | 13.91 / 0.5427 | **13.93 / 0.5425** | +0.02 / −0.0002 | 不回归 | ✅ |

> beach/pier/boatHelm/boatFish 的改善很多来自并发 shore/boat WIP，不全是本轮；本轮植被对它们的作用是 proxy off + canopy 色调，A/B 见 §4。**5 项主目标 4 项达标（village/palms/swashAbove 明确；tLowSun 在干净 exe 上 27.30 达标、final 27.42 差 0.02）；aerial RMSE 差 0.25–0.39，SSIM 达标。**

## 2. 根因与改动（file:line）

### 2.1 `tidewater_main.cpp` `createTerrain()` —— canopy carpet / 森林分类 / 林内岩 / 林下地板
- `:925-942` 顶部：`g_carpetBright/g_carpetRock/g_carpetWarm` 与 `TW_CARPET="bright,warmR,warmG,warmB,rockK"` 读取（A/B 钩子，默认=落盘值 `1.0,1.18,0.86,1.20,1.25`）。
- `:1025-1036` 新分类（移植参考 `Terrain.js:342,294-312,476-485`）：
  - `gullyH = mGully * smoothstep(-0.5,0.5,h)`；`forestW = clamp(smoothstep(9,24, h+(macro-0.5)*18) + smoothstep(0.18,0.36,slope) + gullyH*0.6)`；
  - `rv = mRock*0.70 + smoothstep(0.30,0.62,slope)*0.50 + (macro-0.5)*0.34 + (micro-0.5)*0.22 - gullyH*0.40 + 0.06`；`rockBranch = max(smoothstep(0.06,0.18,mRock), smoothstep(0.30,0.42,slope))`；`rockForest = smoothstep(0.50,0.68,rv)*rockBranch`；`forestK = smoothstep(0.35,0.80,forestW)`。
  - **输入只用已有量**（h/slope/macro/micro/mRock/mGully）；不动地形几何/高度/掩码/沙/水/村；`mSand`/`mPath`/`mRock` 写出的 splat 通道未变。
- `:1053` 早期裸岩混合：`bare * (1 - 0.90*forestK)`（林内不再先刷一层灰岩；海岸非林区规则不变）。
- `:1100-1134` 原 `twVegData::cover(0/1)`（恒 0 死代码）替换为 `forestW`；沿用 P18 `canoppyTone/jungleTone` 调色板（参考 sRGB ×2.5 线性）+ 新的默认暖调；`if (rockForest>0) c = mix(c, rock, min(1, rockForest*1.25))`（参考 `Terrain.js:510`：岩在 canopy 之后覆盖，按噪声/陡度破碎露出，崖壁 spurs 仍出岩）。
- `:1178` 林下 `floorCol` 暗棕 stamp 乘 `(1 - 0.85*forestK)`：只在林缘/村口空地/草场保留，避免在绿色 canopy 上打棕色斑。
- 未动：`sward`/`sand`/`bed`/`wetSand`/`alpine`/`mPath`/`mGully` 公式与数值，`coverAlpha` 逻辑（`forestW` 仍并入）；`terrain.frag`（beach/shore 段）未改。

### 2.2 `canopy.inc` —— 树影代理默认关
- `:395-410`：`if (!cp || cp[0] != '1') return NULL;`（原 `if (cp && cp[0]=='0') return NULL;`）；`TW_CANOPYPROXY=1` 恢复整岛代理（A/B），`=0` 仍关。代理构建函数/分叶椭球/647,040 tris 逻辑未删。
- 夜间：无新增夜向代码（见 §5：夜空残差非 canopy）。

### 2.3 `canopy.frag` / `canopy_imp.frag` —— 冠层暖调
- `canopy_imp.frag:56`：`twImpColor` 末尾 `c = mix(luma,c,1.25)` 之后 `return max(c * vec3(1.14, 0.94, 1.14), 0)`；
- `canopy.frag:86`：`albedo *= canopyGain;` 之后 `albedo *= vec3(1.14, 0.94, 1.14);`（near/far 同系数，LOD 交接一致）。只影响 broadleaf 冠层（树/灌木），不动 palm/broadleaf/fern/grass/水/沙/村。

### 2.4 `gen/tw_gen_canopy.h`
- `:59-66` 仅注释：记录 256px A/B 及回退；`FRAME_PX = 128` 不变（功能零改动）。

### 2.5 开关
- 新增：`TW_CARPET="bright,warmR,warmG,warmB,rockK"`（默认 `1.0,1.18,0.86,1.20,1.25`；仅 A/B 用，缺省=落盘值）。
- 改动：`TW_CANOPYPROXY`（默认 **off**；`=1` 开、`=0` 关）。
- 未动：`TW_NOFERNS`、`TW_HILLSHADOW`、`TW_GEN`、`TW_LOD` 等。

## 3. 死代码证据（为什么以前没有 carpet）
- 当前 veg raw（build 缓存与根缓存同）：`blocks = 1`、7,071,188 B = 32 + 65383×44 + 1024×1024×4；`veg_data.inc:113-115` 仅 `blocks>=2` 才读 land；`generate()` 也只写 grass。故 `cover()` 三处调用恒 0（`tidewater_main.cpp:962/1004/1035` 旧代码整段不执行）；日志 `crown coverage: 14.5061%` 是 `twGround` 的另一张图，与 `cover()` 无关。
- 参考 `Terrain.js:342,476-485` 的林/岩是**地形着色器自己按 h/slope/gully/noise 算的**（不是 mask block）：`jungleW=clamp(smoothstep(9,24,h+(mcr-0.5)*18)+smoothstep(0.18,0.36,slope)+gully*0.6)`，`rockW=smoothstep(0.5,0.68,rv)*branchK`。本移植复刻同一式；`mcr` 用本工程的 `macro`（fbm 0.045），在林缘过渡带可能与 scatter 的 forest 有 ±数米偏差（风险 §6）。

## 4. A/B 明细（2560×1267，默认 rs0.8+TAA+FFT/3，vs `tmp/refstills/ref-*.bgra`；before 均为同 exe 或同基准）

### 4.1 同 exe 15:25:49（`9F19A7FF`）：128 vs 256 atlas（仅 `FRAME_PX`）

| 机位 | 128（=wave13） | 256 | Δ |
|---|---|---|---|
| village | 31.03 / 0.4689 | 31.45 / 0.4630 | +0.42 / −0.0059 |
| tLowSun | 27.71 / 0.5540 | 27.39 / 0.5469 | −0.32 / −0.0071 |
| aerial | 26.97 / 0.4299 | 27.25 / 0.4221 | +0.28 / −0.0078 |
| swashAbove | 31.82 / 0.5401 | 31.77 / 0.5400 | −0.05 / −0.0001 |
| palms | 31.83 / 0.6529 | 31.91 / 0.6504 | +0.08 / −0.0025 |

→ **回退 128**。成本：atlas 2×11.8 MB → 2×47.2 MB（+mips ≈ +95 MB 显存）；bake ~1.5 s → ~6 s（缓存缺失时一次；`needCanopy` 逻辑不变）；fps 无一致变化（village steady 200→222、palms 226→226、aerial 194→215，噪声内）。

### 4.2 carpet on/off（同 128 atlas；t0 15:25:49 vs t2 15:32:54 `38AB25DD`，只差 main 的 carpet 段）

| 机位 | 无 carpet（t0） | carpet（t2） | Δ |
|---|---|---|---|
| village | 31.03 / 0.4689 | 30.60 / 0.4720 | −0.43 / +0.0031 |
| tLowSun | 27.71 / 0.5540 | 27.71 / 0.5576 | ±0 / +0.0036 |
| aerial | 26.97 / 0.4299 | 26.80 / 0.4321 | −0.17 / +0.0022 |
| palms | 31.83 / 0.6529 | 30.95 / 0.6547 | −0.88 / +0.0018 |
| swashAbove | 31.82 / 0.5401 | 31.87 / 0.5397 | +0.05 / −0.0004 |

### 4.3 树影代理 on vs off（carpet on；t5 15:42:14 `7B0127CA` vs t4 15:38:31 `DD229C12`；t5 与 t2 数值一致，二者视觉同基准）

| 机位 | proxy on | proxy off | Δ |
|---|---|---|---|
| village | 30.59 / 0.4720 | **30.23 / 0.4745** | −0.36 / +0.0025 |
| tLowSun | 27.71 / 0.5576 | **27.40 / 0.5597** | −0.31 / +0.0021 |
| aerial | **26.80 / 0.4321** | 26.90 / 0.4370 | +0.10 / +0.0049 |
| palms | 30.95 / 0.6547 | **30.87 / 0.6552** | −0.08 / +0.0005 |
| swashAbove | 31.87 / 0.5397（t2） | **30.94 / 0.5410**（t6） | −0.93 / +0.0013 |

- 视觉（`crops/village-hillside-ref-w13-after.png`、`crops/swashAbove-headland-ref-w13-after.png`）：on 时 150–300 m 林冠与林下被自投影压成暗片、swashAbove 右岬角在沙上投出整片阴影；off 后山坡回到「受光树冠+暗绿林下」的参考层次，林下暗部由 carpet 承担，不靠代理。近景棕榈/村屋/木栈道/道具阴影不受影响（palm 走 alpha card，不进代理）。**夜景**：代理只影响 shadow map，night 下几乎不可见（night 区域均值见 §5）；night-village 在 off 下 13.76（wave13+on 14.59），未回归。
- 代价：近景（<65 m）broadleaf 树对地面的投影也一并消失（参考近景树是真投影）；当前 carpet+村屋/palm 阴影下不显眼，若要补，后续可只让 `<130 m` 的树进代理（本机时间未做）。

### 4.4 冠层暖调（proxy off；t4 无暖调 vs t7 暖调，同 exe 15:42:14）

| 机位 | t4 | t7（冠层 ×1.14,0.94,1.14） | Δ |
|---|---|---|---|
| village | 30.23 / 0.4745 | 30.20 / 0.4746 | −0.03 / +0.0001 |
| tLowSun | 27.40 / 0.5597 | **27.31 / 0.5617** | −0.09 / +0.0020 |
| aerial | 26.90 / 0.4370 | 27.01 / 0.4383 | +0.11 / +0.0013 |
| swashAbove | 30.94 / 0.5410 | **30.63 / 0.5435** | −0.31 / +0.0025 |
| palms | 30.87 / 0.6552 | 30.86 / 0.6553 | −0.01 / +0.0001 |

### 4.5 地毯暖调（t7 → t8，`TW_CARPET=1.0,1.18,0.86,1.20,1.25`；同 exe 15:42:14）

| 机位 | t7 默认地毯 | t8 暖地毯 | Δ |
|---|---|---|---|
| village | 30.20 / 0.4746 | **30.14 / 0.4745** | −0.06 / −0.0001 |
| tLowSun | 27.31 / 0.5617 | 27.30 / 0.5613 | −0.01 / −0.0004 |
| aerial | 27.01 / 0.4383 | **26.95 / 0.4385** | −0.06 / +0.0002 |
| swashAbove | 30.63 / 0.5435 | 30.63 / 0.5435 | 0 |
| palms | 30.86 / 0.6553 | **30.84 / 0.6554** | −0.02 / +0.0001 |

→ 采纳为默认（`g_carpetWarm=(1.18,0.86,1.20)`）。

### 4.6 分块/区域诊断（关键证据）
- **village 山坡森林块（16×9 分块，y 280–560）**：t0 无 carpet 时 `R −20..−28 / G −9..−18 / B −20..−29`（林太暗、偏绿）；t2 carpet 后 `R −13..−27 / G −1..−9 / B −13..−29`；t4 proxy off `R −6..−18 / G +1..+9 / B −7..−27`；t8（+暖调/暖地毯）≈ `R +2.7 / G +4.5 / B −1.1`（crop 960,280,560,280）。区域均值（crop 480,0,1900,480）：t0 (52.1,61.0,45.4)／t2 (50.5,62.1,42.9)／t8 (61.3,68.2,46.2) vs ref (56.2,61.5,50.3)；RMSE 30.39→30.01→28.58。
- **aerial 密林（1100,0,1460,400）**：ref (61.0,67.3,46.6)；t0 (59.6,74.5,43.3) 偏绿；t4 proxy off (70.3,86.1,46.8) 偏亮偏绿；t8 (74.4,82.5,48.2)。即 aerial 密林在 proxy off 后偏亮 ~15：这是 aerial RMSE 未 ≤26.7 的主因之一（另：横幅下带水体 G −16.3 属 ocean）。
- **tLowSun**：tLowSun 的 ΔG −8.5 大头其实是右下水体（格点 G −30..−60，ocean 域）；森林部分：左侧山坡（0..700,300..860）ref (78.4,73.9,59.8) vs t8 (65.5,64.9,49.8)（−13/−9/−10；参考低日角金色受光，port 仍偏暗偏绿）；密林下带（760,280,1760,300）ref (36.2,35.9,20.8) vs t8 (31.4,33.6,14.3)。
- **palms**：crop 均值 ref (153.6,152.9,123.8) vs t0 (146.7,150.3,123.2) → t8 区域 RMSE 38.76→（见 §1 全幅 31.83→30.84）；左山丘密林/右前粗干棕榈区整体提亮约 +7R。

## 5. 夜间（lead/night5 关注：night-village 左上/中山体）
- `night-village` 全幅：wave13 14.59/0.6504 → **final 13.76/0.6493**（−0.83 / −0.0011，SSIM 容差内）；`night-aerial` 13.91/0.5427 → 13.93/0.5425（+0.02 / −0.0002，中性）。final exe 含 night5 的夜灯/窗 WIP，**−0.83 不能全归我**；本轮对夜山的作用是：canopy 由「草/裸岩」变暗绿（夜间反照更低）+ 代理默认关。
- 指定区域（x0..1024,y0..384，占 54% 误差）：
  - ref mean (6.0,10.9,18.1)；**final port (8.2,15.5,27.7)**（Δ +2.2/+4.6/+9.5）；wave13 port (8.2,15.4,27.6) — **本区域几乎未变**。
  - 该区域 RMSE 30.7，但 port 的亮像素是**左上蓝色夜云/雾霭**（`refnight-village.jpg` 同一位置也有云带但更暗），山体本身已近黑；`forestFrac` ref 7.7% vs port 0.2%（port 不是亮绿，而是偏蓝）。
  - night-aerial 左上（0..1280,0..500）：ref (3.3,5.3,7.7) vs port (6.7,14.1,26.5)（Δ +3.4/+8.7/+18.8）——同样是**夜天/月光海面偏蓝偏亮**，非植被。
  - **结论**：night 残差主因是夜 sky/cloud/haze 与月光海面（sky/post/ocean 域），不在 canopy/carpet；我未加夜向 canopy 压暗（carpet 已在夜间把山坡反照压低，再加会把参考里仍可见的树影也压没）。建议 lead 交 night5/post 处理夜空/云/海面；本轮不改。
- night-village SSIM 0.6504→0.6493（−0.0011，±0.003 内）；night-aerial −0.0002。**未新增夜向 env**。

## 6. 性能 / 确定性 / 并发
- **几何/显存**：无新增几何；`TW_CANOPYPROXY` 默认关 → **少 647,040 shadow tris / 784 tiles**（shadow pass 更省）；256 atlas 已回退，显存回到 2×11.8 MB。`createTerrain` 里每顶点多 ~20 次标量运算（h/slope/macro/micro 都是已有量）→ CPU 启动 <10 ms 量级；`TW_CARPET` 读取一次。`TW_CARPET` 默认值=落盘值，不产生额外渲染成本；冠层暖调 = 每片元 3 次乘法（2 处）。
- **fps（final，2560×1267，122 帧 final / steady=frame120+；并发负载大，噪声 ±20–60，仅记录）**：village 78.2 / 270.4；tLowSun 62.4 / 42.1（该 run 与 coast5 重建/截图重叠，steady 异常低，t8 同机位 66.6/85，另 15:42 run 有效）；aerial 75.8 / 261.2；palms 97.1 / 303.4；swashAbove 60.0 / 275.1；beach 89.5 / 281.7；pier 85.8 / 244.4；boatHelm 81.5 / 262.4；night-village 78.0 / 273.1；night-aerial 60.6 / 163.5。**无一致下降**（t8 干净一组：village 87.3/277.7、tLowSun 66.6/85.0、aerial 70.5/190.5、palms 93.9/293.1、swash 75.0/242.7）。未跑 TW_PROF（时间不够）。
- **960×540 确定性**（默认 `-View beach`，exe 15:52:13，两次）：`det-a = det-b = A9327A18A3659616D3912A529A0F6349`（MD5，逐字节一致 ✅）。与 wave13 基线不同是预期的（carpet/阴影/并发均改画面），非确定性回归。
- **并发**：15:52:13 exe 含 coast5（shaderlib shore/breakers/water_query/props_scene）、night5（local_lights/village.frag）、perf4/ux5（post_process/shell/panel/player/window）WIP；aerial/tLowSun 相对 t8 漂 +0.12/+0.14 主要来自海面 WIP；beach/pier/boat 的改善亦含 shore/boat WIP。**最终以 lead 集成 exe 复测为准**。另：15:49 的交互窗口曾锁 exe 致我一次 LNK1104；已按 lead 授权清掉孤儿窗口后重建成功。

## 7. 产物
- 报告：本文件（`tmp/m2/forest5.md`）。
- 截图/裁图（`tmp/m2/forest5/crops/`，ref | W13 | after 三联 + 单幅）：`village-hillside-{ref,w13,after,ref-w13-after}.png`（1900×480）、`village-entrance-*`、`palms-rightfore-*`（棕榈林）、`palms-hill-*`、`aerial-forest-*`、`tLowSun-forest-*`、`swashAbove-headland-*`。
- 全帧 2560×1267 + log + json：`tmp/m2/forest5/final/`（11 机位：village,tLowSun,aerial,palms,swashAbove,beach,pier,boatHelm,boatFish,night-village,night-aerial）；A/B 中间态：`t0-128/`、`t1-256/`、`t2-carpet/`、`t3-carpetA/`、`t4-proxyoff/`、`t5-proxyon/`、`t6-proxyoff/`、`t7-tint/`、`t8-carpetB/`；960：`det-a.*`、`det-b.*`；裁图源：`base/`、`t2/`；脚本：`shoot5.ps1`、`final.ps1`、`an.mjs`、`grid.mjs`、`crops5.mjs`；atlas 备份：`base-atlas/`。
- 未 commit / 未 push。

## 8. 未完成 / 风险 / 建议
1. **aerial RMSE 未达 ≤26.7**（final 27.09 / 干净 exe 26.95；SSIM 0.4383 已达 ≥0.432）：proxy off 后 aerial 密林偏亮偏绿（+13..+15 RGB，crop 1100,0,1460,400）；若继续：给 aerial 高机位/远距树冠一点距离衰减暗化（`canopy_imp.frag` 里按距离/高度微调，~2 行），或对 >150 m 树冠保留极轻自阴影；需再 A/B 保 village/tLowSun/swash。另 aerial 下带泻湖 G −16（水）不属我，coast5 定稿后可能自然下降。
2. **tLowSun 27.42 / 27.30**（target ≤27.4）：t8 干净 exe 27.30 达标；final +0.12 来自海面 WIP。左山丘仍偏暗偏绿（−13/−9/−10），若继续可做低日角冠层受光（translucency/sun 分量，+暖）但 4.4 已把 tLowSun 从 27.40 拉到 27.31，继续调有 palms SSIM 0.6554（余量 +0.0014）风险。
3. **林缘过渡带**：`forestW` 用 main 的 `macro`（fbm 0.045），scatter 用 `tw_gen_veg` 的 `detailAt`（173/47 m）；山坡（slope>0.36）两者都=1 无差；村口/谷地林缘可能出现 ±数米的 carpet/树位错位（现看 village/aerial 可接受）。若要严格一致，可把 scatter 的 `forest` 存进 `twVegData` 或复制 `detailAt` 到 main（~20 行）。
4. **近景 broadleaf 不再投影**：proxy off 后 <65 m 树也失去地面投影（参考里近景树是真投影）。当前画面不显眼；若要补，可给代理加「距眼睛 >130 m 剔除」的 cull callback（shadow cascade 0/1 内保留），或只保留近景 tile。
5. **阴影代理默认 off 的 README 说明**：lead 要求「在 README 说明」；因 README 正被 ux5/lead 改（且原任务范围「不碰 README/docs」），**我未改 README**；建议 lead 加一句：`The whole-island canopy shadow proxy is off by default since the canopy carpet was restored (it over-shadowed the far forest); TW_CANOPYPROXY=1 re-enables it.`（同理 `TW_CARPET` 可写或不写）。
6. 未改（范围外，供 lead/其他 agent）：`twVegData::land`（仍空；cover() 仍 0，但已无调用方依赖——可留作 dead code 或后续清理）、`terrain.frag` 的 GRASS_FADE 近场草（山坡下缘仍有一条偏亮的绿带）、海洋/天空/夜云。
7. 未跑：全 20 机位（时间；跑了 lead 要求的 11 机位 + 960×2）；`TW_PROF`；`TW_GEN=1` 重烘（未改 bake 参数，128 atlas 缓存与备份 `base-atlas/` 一致；`FRAME_PX` 仍 128，无需重烘）。
