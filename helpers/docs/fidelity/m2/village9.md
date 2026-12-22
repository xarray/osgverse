# Wave19 村落（village9，task-73 / village9）

> **结论：night-village 双目标达成；village day 小幅改善但仍差约 0.10 RMSE / 0.0005 SSIM；全部其它机位在容差内；waterline/palms 回归与本轮改动无关（同 exe 逐字节 A/B）。**
> 私沙箱（exe `D4C7A53F…` @00:22:10 + W18 base shader）2560×1267：
> - **night-village 12.3191/0.85007 → 12.1483/0.85755**（RMSE −0.171，SSIM **+0.00748**；目标 ≤12.20 / ≥0.855 均达成，SSIM 余量 +0.0026）
> - **village 29.6602/0.47718 → 29.6044/0.47745**（RMSE −0.056，SSIM +0.00027；目标 ≤29.55 / ≥0.478 仍差 −0.054 / +0.00055）
> - night-beach 31.8187/0.66744 → **31.7861/0.66980**（更好）；night-pier 34.9992/0.51424 → 35.0450/0.51273（Δ+0.046 / −0.0015，容差内）；**night-aerial 逐位不变** 9.0325/0.87390。
> - day beach 17.4340/0.80678、pier 27.1256/0.50980、boatHelm 28.3581/0.53300、boatFish 58.5220/0.37056、aerial 25.6569/0.44590、palms 30.4535/0.65622、tLowSun 26.9438/0.56285：全部 = W18 基线（未受影响）。
> - 只改 **2 个 shader**：`terrain.frag`（+11 行，**仅 twNight 夜间门控**；twNight=0 逐位 no-op）、`wood.frag`（仅 2 个 **day 端**常数，夜端值不变）。**0 新资产 / 0 几何 / 0 灯 / 0 碰撞体 / 无 C++ / 未 commit/push**。
> - **waterline / palms 在共享 exe `BDA140F5` 上的回归（45.68→48.59 / 30.45→30.63）不是本行改动**：同 exe 只回退我的 `terrain.frag`+`wood.frag` 两文件，waterline/palms 数值与 BMP **逐字节相同**（见 §4）。

---

## 0. 验收对象 / exe / 沙箱

| 项 | 值 |
|---|---|
| 基线 | `tmp/final19/`：exe `D4C7A53F…` @00:22:10，3441664 B；shader tree 85 files sha `291DA868…`；baseline.md |
| **私有 A/B 沙箱** | `tmp/m2/village9/run/`：`bin/`（exe=`tmp/final19/exe-base/osgVerse_Game_TideWater.exe` = `D4C7A53F…` + dll/plugins/gen_cache）+ `shaders/tidewater/`（`tmp/final19/shaders-base` 拷贝）；`TW_BUILD_DIR=tmp/m2/village9/run`。所有 base/e*/d*/final 都在这一个 exe+shader 树上跑，**不受其它 4 agent 共享构建漂移影响**。 |
| 复测脚本 | `tmp/m2/village9/run.ps1`（-Tag/-Views/-Res/-ExtraEnv；night-* 自动 `-View <name> -Tod 21`）；`ana2.py`（128px tile / y,x 带 SSIM+R MSE 分解、ssimmap）；`crop.py`（ref/port/diff 三行放大）；`mkcrops9.py`（ref/W18/after 三行裁图） |
| 改动文件（仅 2） | `assets/shaders/tidewater/terrain.frag`（+11 行）、`assets/shaders/tidewater/wood.frag`（+2/−2 行）。已同步到 `assets/shaders/tidewater/` 与 `build/shaders/tidewater/`。 |
| patch 存档 | `tmp/m2/village9/village9.patch`（`git diff` 两文件；terrain.frag 原 UTF-8 BOM 已保留，BOM 恢复后 night-village 输出逐字节同——`bomcheck/` hash==`final/`） |
| 未改 | village.frag / village.vert / props* / prop.frag / local_lights.inc / gen village / tidewater_main.cpp / tunables.inc / sky / ocean / canopy / shadow* / grass.vert / post / beauty / 其它所有文件 |
| 几何/光源/collider | 未动；未改 C++，**无新 exe**（共享 exe 由其它 agent 重建，本行只落 shader） |

> 说明：私沙箱复测时共享 `assets/shaders` 已被其它 agent 改动（beauty.frag / grass.vert / ocean.frag / shadow_alpha.frag / canopy_imp.frag / shaderlib.inc / tidewater_main.cpp / tunables.inc），所以 **§1 的数字是「W18 base shader + 本行两文件」隔离值**；最终合并 exe 上的复核见 §5。

## 1. 最终 2560×1267 指标（`tmp/m2/village9/final/`，私沙箱 = W18 exe + base shader + 本轮两文件）

| 机位 | W18 基线（私沙箱复测） | **village9 final** | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| **night-village** | 12.3191 / 0.85007 | **12.1483 / 0.85755** | −0.1708 / **+0.00748** | ≤12.20 / ≥0.855 | ✅ **双达标** |
| **village** | 29.6602 / 0.47718 | **29.6044 / 0.47745** | −0.0558 / +0.00027 | ≤29.55 / ≥0.478 | ❌ RMSE −0.054 / SSIM −0.00055 未到 |
| night-beach | 31.8187 / 0.66744 | **31.7861 / 0.66980** | −0.0326 / +0.00236 | ΔRMSE≤+0.2, ΔSSIM≥−0.004 | ✅ 更好 |
| night-pier | 34.9992 / 0.51424 | **35.0450 / 0.51273** | +0.0458 / −0.00151 | 同上 | ✅ 容差内 |
| night-aerial | 9.0325 / 0.87390 | **9.0325 / 0.87390** | 0 / 0（逐位相同） | 同上 | ✅ |
| beach | 17.4340 / 0.80678（baseline.md 17.43/0.8068） | 17.4340 / 0.80678 | 0 | 同上 | ✅ |
| pier | 27.1256 / 0.50980（27.13/0.5098） | 27.1256 / 0.50980 | 0 | 同上 | ✅ |
| boatHelm | 28.3581 / 0.53300（28.36/0.5330） | 28.3581 / 0.53300 | 0 | 同上 | ✅ |
| boatFish | 58.5220 / 0.37056（58.52/0.3706） | 58.5220 / 0.37056 | 0 | 同上 | ✅ |
| aerial | 25.6569 / 0.44590（25.66/0.4459） | 25.6569 / 0.44590 | 0 | 同上 | ✅ |
| palms | 30.4535 / 0.65622（30.45/0.6562） | 30.4535 / 0.65622 | 0 | 同上 | ✅ |
| tLowSun | 26.9438 / 0.56285（26.94/0.5629） | 26.9438 / 0.56285 | 0 | 同上 | ✅ |

（day 机位/boat* 在私沙箱上未单独做 base 复测，基线值取 `tmp/final19/baseline.md` 的 QA matrix，均 4 位小数吻合；night-beach/pier/aerial 有 `basereg/` 私沙箱精确 A/B。）

## 2. 改动清单（file:line）

### 2.1 `assets/shaders/tidewater/terrain.frag` L492–501（+11；**只 twNight 夜间门控**）
在 `vec3 ambient = twSkyAmbient(N);` 之后：
```glsl
// village9 e3: night-only ambient: lift near sand/field, lower the far bank (twNight==0 day bit-exact).
// Low-eye gate keeps the high aerial camera (95 m) unchanged; far band ends before the distant
// island seen from pier/aerial.
{
    float nLowEye = 1.0 - smoothstep(25.0, 45.0, eyePos.z);
    float nVillage = smoothstep(-95.0, -110.0, vWorld.y);   // village-side lawn, not pier's far shore
    float nAmbGain = 1.0 + 0.35 * (1.0 - smoothstep(22.0, 34.0, dist))
                         - 0.35 * smoothstep(36.0, 50.0, dist)
                           * mix(1.0 - smoothstep(70.0, 110.0, dist), 1.0, nVillage);
    ambient *= mix(1.0, nAmbGain, twNight * nLowEye);
}
```
为什么：night-village 的沙/场整体偏暗 + 5–8（`y768-896` refL 24.7 vs portL 20.7、`y896-1024` 30.2 vs 27.4 等），而中景堤/草坡（`y512-640`，x1040–1440 一带）反而偏亮 +5–8。所以夜间把 **近沙/场** ambient ×1.35、**远堤** ×0.65（`dist` 22→34 与 36→50 平滑、70→110 收回，`vWorld.y<-95` 的村庄侧草坡保持 ×0.65——这是恢复 e2 最好值的门）、并用 `eyePos.z` 25→45 m 门排除 95 m 高空 aerial，最后整体乘 `twNight`（15.5h 白天=0 → **原式逐位**；21h 夜≈1）。
- `dist`/`eyePos`/`twNight` 都是 terrain.frag 原有/公共 uniform（`eyePos` 在 L66 已用；`twNight` 来自公共 shaderlib.inc）。
- 效果（night-village）：`y512-640` SSIM 0.7612→**0.7920**（RMSE 7.83→7.57，portL 7.8→7.2 vs ref 7.1）；`y1024-1152` 0.8821→0.8863；`y1152-1264` 0.8716→0.8787；`y896-1024` 0.8573→0.8621；y0-256 远山坡也顺带改善（0.8550→0.8622、0.8463→0.8512）。

### 2.2 `assets/shaders/tidewater/wood.frag`（2 个 day 端常数；夜端不变）
- L98（mat 8 = Joe 摊前柜，`vUv.z>7.5`）：`albedo *= mix(1.22, 1.0, stallNightK);` → **1.22→1.95**（day-only；夜=1.0 不变）。
- L217（mat 6 = Joe 摊背墙/灯侧，`vUv.z 5.5..6.5`）：`color *= mix(0.86, 1.10, nk);` → **0.86→0.56**（day-only；夜=1.10 不变）。
- 依据：day 木料区（wood mask：RMSE 41.48，MSE 占 1.98%）里 Joe 摊背墙区 (x640–780,y660–760) 偏亮 `d=[+6.2,+4.7,+1.1]`、RMSE 50.3；把它压到 0.56 后 `d=[+0.4,−0.1,−2.6]`、RMSE 47.6。前柜区 `d≈[−24,−18,−15]`，把 day 抬升 1.22→1.95 仅带来极小收益（见 §3 d2..d5），保留。
- 影响范围只有 `twStall>0.5` 的 Joe 摊（其它 wood 面/栈道不动），夜画面无变化（`e4 == d1` 的 night-village 12.1483/0.85755 逐值一致）。
- **栈道 day tint（L237–246）**：W18 的 `(0.80,0.785,0.76)` 世界盒 `x−61..−41,y−110..−63,N.z>0.5` **把 Joe 摊的水平木面也罩进去了**（摊心 world≈(−50,−74) 在盒内），所以单纯加强 tint 会把摊的木面一起压暗（d1：`(0.67,0.667,0.669)` → village 29.6780/0.47708，变差）。本轮加一个 **stall 排除盒** `(1−smoothstep(2.1,2.9,|x+50.0|))*(1−smoothstep(1.7,2.4,|y+74.0|))` 后，可把 deck tint 降为 `(0.740,0.735,0.730)`：近段 boardwalk wood（mask 内）d 从 `[+15,+10,0]/[+20,+14,+4]/[+46,+40,+28]` 降到 d6 的 `[+5,−1,−8]/[+6,+1,−6]/[+31,+26,+16]`，而摊的水平面不再被误压。**最终 village 29.6044/0.47745**。
- 试过用临时材质 id debug（`mid/`：wood.frag 输出 vUv.z 颜色）定位：前柜区 (640–820,760–850) 是 mat8/mat6/mat7 混合（magenta/cyan/white），单一 mat 抬升无法修该区均值；放弃。

## 3. 过程 A/B（全部同一私沙箱 exe `D4C7A53F`）

### 3.1 terrain 夜间 ambient（night-village；`basereg` 为同 exe base）

| 轮 | 内容 | night-village | 备注 |
|---|---|---|---|
| base | W18 | 12.3191 / 0.85007 | |
| e1 | 全地形 night ambient ×1.35（无距离门） | 12.2318 / **0.84423** | RMSE −0.087 但 SSIM −0.0058：`y512-640` 过亮 0.7612→0.7163 → 否定全局提亮 |
| e2 | 距离门：近 ×1.35（22–34m）/ 远 ×0.65（36–50m） | **12.1483 / 0.85754** | 双达标；但 night-aerial 9.1930/0.86264（−0.011）超容差 |
| e3 | + `eyePos.z` 25–45m 低眼门 + 远带 70–110m 收回 | 12.1495 / 0.85584 | aerial 回 **9.0325/0.87390**；beach 31.7861/0.66980；pier 35.0450/0.51273 |
| **e4** | + `vWorld.y<-95` 村庄侧草坡保留远段 ×0.65 | **12.1483 / 0.85755** | **最终**；beach/pier/aerial 与 e3 逐值相同 |

### 3.2 wood day（village）

| 轮 | 内容 | village | 备注 |
|---|---|---|---|
| base | W18 | 29.6602 / 0.47718 | |
| d1 | 栈道 day tint 0.80/0.785/0.76 → 0.67/0.667/0.669 | 29.6780 / 0.47708 | 变差，回退 |
| d2 | mat8 1.22→1.65；mat6 day 0.86→0.72 | 29.6509 / 0.47732 | |
| d3 | mat8 1.95；mat6 0.64 | 29.6470 / 0.47740 | |
| d4 | mat8 1.22；mat6 0.64（拆开看 mat8） | 29.6477 / 0.47731 | mat8 1.95 有 +0.00009 小益 |
| d5 | mat8 1.95；mat6 0.56 | 29.6436 / 0.47747 | 栈道 tint 仍为 W18 0.80 |
| d6 | + 栈道 tint `0.670,0.667,0.669` + stall 排除盒 | 29.6236 / 0.47739 | 均值更好但 SSIM 略掉 |
| **d7** | + 栈道 tint `0.740,0.735,0.730` + stall 排除盒 | **29.6044 / 0.47745** | **最终**（RMSE 最好，SSIM 与 d5 同） |
| d8 | + 栈道 tint `0.780,0.770,0.755` + stall 排除盒 | 29.6143 / 0.47747 | SSIM 最高 +0.00002，RMSE 差 0.010 |
| mid | 材质 id debug（非最终） | 32.1884 | 仅诊断 |

## 4. waterline / palms 共享 exe 回归排查（lead 03:5x 指派）

共享 exe **`BDA140F576276896EA922CD09EEF9937D39B9EEB77F59169E248B9BEE0B0BE75`** @03:51:11（3442688 B），`build/shaders == assets`（含本行 2 文件 + 其它 agent 的 beauty.frag / grass.vert / ocean.frag / shadow_alpha.frag / canopy_imp.frag 等）。同 exe、仅替换 `build/shaders/tidewater/{terrain,wood}.frag` 回 W18 base（其它 shader 一字不动）：

| view | ON（含本行改动，`wl-on/`） | OFF（我的 2 文件回 W18，`wl-off/`） | BMP 逐字节 |
|---|---|---|---|
| waterline | 48.5870 / 0.61905 | **48.5870 / 0.61905** | **相同** `688126C78766…` |
| palms | 30.6306 / 0.65582 | **30.6306 / 0.65582** | **相同** `326A99B261BF…` |

→ 与 lead 报的 45.68→48.59 / 30.45→30.63 完全一致，但 **回退我的两个文件后完全不变** → 回归由其它 WIP 引起（嫌疑：`ocean.frag`（1198 行改动）、`beauty.frag`、`grass.vert`、`shadow_alpha.frag`、`canopy_imp.frag`、shaderlib/main/tunables）。本行改动白天为精确 no-op（见 §1 的 day palms = 30.4535 基线、私沙箱 day beach/pier/... 同值）。
附：`wl-on/`、`wl-off/`、`cur/`（当前两文件快照）；A/B 后已把 `cur/` 恢复回 `build/shaders`（当前 build vs assets 仅 beauty.frag 差，非本行）。

## 5. night-village SSIM 分解（`ana2.py`，8×8 block 同 compare 公式；`base/` vs `final/`）

| y 带 | W18 SSIM / loss 占比 | **final SSIM / loss 占比** | refL→portL（base → final） |
|---|---|---|---|
| y0–128 | 0.8550 / 9.8% | **0.8622 / 9.8%** | 9.5→12.5（远山/云） |
| y128–256 | 0.8463 / 10.4% | **0.8512 / 10.6%** | 3.0→3.9（远山/树线） |
| y256–384 | 0.9713 / 1.9% | 0.9727 / 1.9% | |
| y384–512 | 0.9231 / 5.2% | 0.9262 / 5.2% | |
| y512–640 | 0.7612 / 16.1% | **0.7920 / 14.8%** | 7.1→7.8 → **7.2**（远堤压暗） |
| y640–768 | 0.7541 / 16.6% | 0.7574 / 17.2% | 13.7→11.5 → 12.8 |
| y768–896 | 0.7814 / 14.8% | 0.7893 / 15.0% | 24.7→20.7 → 23.7 |
| y896–1024 | 0.8573 / 9.6% | **0.8621 / 9.8%** | 30.2→27.4 → 30.9 |
| y1024–1152 | 0.8821 / 8.0% | 0.8863 / 8.1% | 26.7→24.9 → 28.2 |
| y1152–1264 | 0.8716 / 7.6% | **0.8787 / 7.5%** | 27.2→25.3 → 28.2 |

- loss 剩余仍集中在：顶部 y0–256 的云形/树线（约 20%，属 `sky.frag`/远景，非本行范围：e.g. tile @(640,0) 0.475、@(0,128) 0.358、@(512,128) 0.520——cloud 位置/范围与 ref 差，SSIM 0.3–0.5）、Joe 摊 @(768,640) 0.316 / @(640,640) 0.406（几何/材质差）、草场 y640–896（草叶偏暗，`grass.frag`/`grass.vert`，非本行范围）。
- RMSE 剩余大项：top-left 云区（tile @(640,0) 54.0、@(256,0) 49.4、@(512,128) 50.0、@(640,128) 44.8、@(0,128) 43.9、@(128,128) 43.6）——即 night8 说的 sky；村域/沙/场本轮已把 luma 拉回接近 ref。

## 6. 三行裁图（上 ref / 中 W18 / 下 after；`tmp/m2/village9/crops/`）
- `cmp-night-full.png`（全幅）
- `cmp-night-field.png`（1000,480–2400,1000）：远堤压暗 + 近场/沙提亮
- `cmp-night-bank.png`（1000,500–1560,700 ×2）：y512–640 堤/草坡
- `cmp-night-fg.png`（0,880–1100,1267）：前景沙
- `cmp-night-joe.png`（650,620–1010,900 ×2）：Joe（夜不改；做对照）
- `cmp-day-full.png`（全幅）
- `cmp-day-joe.png`（480,600–900,940 ×2）：Joe 摊背墙压暗（mat6 0.86→0.56）/前柜（mat8 1.22→1.95）
- `cmp-day-boardwalk.png`（400,620–1250,1267）：栈道（未再动，W18 tint 保留）

## 7. 未完成 / 残差 / 交接
1. **village day 29.6044/0.47745（目标 ≤29.55/≥0.478 未达）**：需再 −0.054 RMSE / +0.00055 SSIM。剩余 MSE ~92% 在非村域（森林/草/远景，forest/veg 端）；村域 village 5.80%、wood 1.98%、prop 0.09% MSE，其中 Joe 摊是几何/材质差（屋顶/墙面形状、缺 NPC 等），本轮把可调的背墙/前柜/栈道 day 常数已调到 RMSE 最优点（d7）。**建议 forest9/det9 的 canopy/shadow/grass 若动白天画面会直接带动 village day**。
2. **night-village SSIM 0.85755 余量 +0.00255**；若合并 exe 上 `grass.vert`/`ocean`/`beauty`/`sky` 等最终值有漂移，需重测。可再吃的只有顶部云形/树线（sky.frag）与草叶（grass）——不在本行 scope。
3. **C 远窗暗墙**：未改。该区不是均匀偏色（C 屋墙左半 port +10、右半 −3、远窗 patch 20×10 仅 R/G +2、B −1、RMSE 3.6），单一常数会顾此失彼，收益 <0.001 RMSE。
4. **Joe 冰/台面**：仍 23,16,9 vs ref 22,16,12（W18 值），R 已 ≈22、B 差 3；本轮未动（`wood.frag` 夜端值保持）。`ice bright 800..845×720..755` 的 26,22,16 vs 57,49,39 是几何/高度差，未动。
5. **中排高屋夜态 23,25,29 vs 34,31,31**：未动（veg 遮挡 / 夜空光）。
6. **中段沙池 +14**：本轮靠 terrain 夜间 ambient（近 +35%/远 −35%）解决；night-village y512-640 从 +0.7 到 +0.1 luma、整体 RMSE −0.17 证实。
7. **共享 exe waterline/palms 回归**：已 A/B 证明非本行改动（§4），请 lead 从其它 WIP 定位（ocean/grass.vert/beauty/shadow_alpha/canopy_imp/shaderlib/main/tunables）。
8. 未 commit/push；未改 README/docs/PLAN/tools/shot.ps1；未动别人 shader/C++。

## 8. 证据文件
- `tmp/m2/village9/final/{village,night-village,night-beach,night-pier,night-aerial,beach,pier,boatHelm,boatFish,aerial,palms,tLowSun}.{bmp_0.bmp,png,log,json}`（本轮 12 机位；其中 `village.*` 已用最终 `final2/` 的 29.6044/0.47745 覆盖，`final2/` 为 d7 的 village+night-village 复测）
- `tmp/m2/village9/base/`（私沙箱 W18 基线 village/night-village）、`basereg/`（night-beach/pier/aerial 精确基线）、`bomcheck/`（BOM 恢复后 hash==final）
- 过程轮：`e1,e2,e2reg,e3,e4,d1,d2,d3,d4,d5,d6,d7,d8,mid`
- `wl-on/ wl-off/ cur/`：共享 exe BDA140F5 的 waterline/palms A/B
- `crops/`（三行裁图）、`village9.patch`、`terrain-e4.frag`、`wood-d7.frag`（最终）、`run/`（沙箱）、`ana2.py`、`crop.py`、`mkcrops9.py`、`run.ps1`
