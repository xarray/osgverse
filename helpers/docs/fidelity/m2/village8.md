# Wave18 村落（village8，task-69）

> 结论：**RMSE 目标全部达成，SSIM 两个机位仍差一点（差在非村落区域）**。最终（W17 exe `865237AB` + 本轮 shader；共享 exe `64960B83` 同值）：
> **village 29.8950/0.47703 → 29.6461/0.47715**（−0.249 RMSE，目标 ≤29.80 ✅；SSIM 距 ≥0.478 差 0.00085，村域改动只贡献 +0.00013，缺口在森林/地面）
> **night-village 12.3958/0.85006 → 12.3183/0.85017**（−0.078 RMSE；目标 ≤12.25 差 0.068，SSIM ≥0.855 差 0.0048 —— MSE 约 60% 在夜空/云，SSIM<0.52 的 0..768/y0..256 区，属 night8 的 sky/ocean，村域无法再吃）
> **Joe 冰/台面 27,18,10 → 23,16,9（ref 22,16,12）**：目标「27→24」达成；块 RMSE 35.0→28.7；Joe 区 21.4→20.0。
> **village 白天**：中排奶油屋 L 的墙 120,110,98→106,95,84（ref 94,88,78，RMSE 46.2→36.6）；村景木栈道 6 段全部压到 ref（如 204,191,171→194,179,156 vs ref 186,173,155，整条 34.9→30.9 等，RMSE 约 −4~−5/段）。
> **不回归**：beach/pier/boatHelm/night-beach/night-pier 与 W17 基线 BMP **逐像素相同**（0 diff）；boatFish 仅 1277 px 异（max 18，temporal 抖动），指标 58.5178/0.37027 vs 58.52/0.3703；全部在 ±0.2/0.004 内。
> 只改 **2 个 shader**：`assets/shaders/tidewater/village.frag`(+11/−1)、`wood.frag`(+38/−3)。**0 新资产 / 0 几何 / 0 光源 / 0 collider / 无 C++ 改动**（所以无新 exe，构建只 sync shader）。未 commit/push；未改 tools/docs/README/sky/ocean/terrain。

---

## 0. 验收对象 / exe

| 项 | 值 |
|---|---|
| 基线 | `tmp/final17/matrix/`（W17 exe 17:28:35 / 3,437,568 B / `865237AB…`，shader tree 85 files） |
| **私有 A/B 沙箱** | `tmp/m2/village8/run/`：exe = `tmp/final18/exe-base`（`865237AB…`）+ `tmp/final18/shaders-base`；`TW_BUILD_DIR=tmp/m2/village8/run`（`tools/shot.ps1` 用 `bin/` + `shaders/tidewater`）。所有 e0..e12 与 final 均在此 exe 上跑，**不受其他 agent 构建漂移影响**。 |
| 共享 exe（终测） | `build/bin/osgVerse_Game_TideWater.exe` 2026-12-21 23:45:54 / 3,438,592 B / **`64960B836B89C2F43C4378ECA919B282CDDA5EF955DC12E75B9DE3288F4ED75C`**；已把最终 `village.frag`/`wood.frag` 同步到 `assets/shaders/tidewater` 与 `build/shaders/tidewater`。共享 exe 测：village 29.6463/0.47715、night-village 12.3184/0.85016（=私有值，说明本轮其它 agent 改动未影响村域）。 |
| 之前共享 exe | 23:32:41 / 3,438,080 B / 25BB91E4（追测 village 29.8950/0.47702，等价基线）；23:45:54 起 64960B83。 |
| 改动文件（仅 2） | `assets/shaders/tidewater/village.frag`、`assets/shaders/tidewater/wood.frag`（`git diff` 也见其它 agent 的 canopy/veg/ocean/sky/shadow/tunables，非本任务） |
| 未改 | `village.inc`、`village_materials.inc`、`props*.inc`、`local_lights.inc`、`prop.frag`、`tidewater_main.cpp`、`tunables.inc`、gen/*、sky/ocean/terrain/veg |
| 几何/光源/collider | 未动任何 C++，`props 101064 v/65053 t`、`colliders 120/74`、`local lights 105` 保持 |
| patch 存档 | `tmp/m2/village8/village8.patch` |

## 1. 最终 2560×1267 指标（`tmp/m2/village8/final/`，私有 W17 exe + 最终 shader）

| 机位 | W17 基线 | **village8** | Δ | 判定 |
|---|---|---|---|---|
| **village** | 29.8950 / 0.47703（`base/village.json`，复现 final17 的 29.90/0.4770） | **29.6461 / 0.47715** | −0.2489 / +0.00013 | RMSE ✅ ≤29.80；SSIM ⚠️ 0.47715<0.478 |
| **night-village** | 12.3958 / 0.85006（`base/night-village.json`） | **12.3183 / 0.85017** | −0.0775 / +0.00011 | RMSE 12.32（≤12.25 差 0.068，待 night8 sky）；SSIM ⚠️ 0.85017<0.855 |
| beach | 17.68 / 0.8046 | 17.6789 / 0.80463 | 0 / 0（BMP 0 diff） | ✅ 逐像素不变 |
| pier | 27.11 / 0.5098 | 27.1128 / 0.50982 | 0 / 0（BMP 0 diff） | ✅ 逐像素不变 |
| boatFish | 58.52 / 0.3703 | 58.5178 / 0.37027 | 1277 px 异（max 18，船景 temporal） | ✅ ±0.2/0.004 内 |
| boatHelm | 28.36 / 0.5329 | 28.3587 / 0.53290 | 0 / 0（BMP 0 diff） | ✅ 逐像素不变 |
| night-beach | 33.61 / 0.6566 | 33.6131 / 0.65663 | 0 / 0（BMP 0 diff） | ✅ 逐像素不变 |
| night-pier | 36.47 / 0.5072 | 36.4665 / 0.50715 | 0 / 0（BMP 0 diff） | ✅ 逐像素不变 |

逐像素 diff（`final/*.bmp_0.bmp` vs `tmp/final17/matrix/*.bmp_0.bmp`，`mkcrops8.py` 打印）：
`beach maxdiff 0; pier 0; boatHelm 0; night-beach 0; night-pier 0`；`boatFish maxdiff 18, px>2 206`；`village 154,644 px 变（bbox x0..2390,y418..1266）`；`night-village 3,801 px 变（bbox x736..852, y685..771，仅 Joe 摊）`。

## 2. 改动清单（file:line）

### 2.1 `assets/shaders/tidewater/village.frag`（L327–339，+11/−1）
`vlgWood` 的奶油 lap 漆面白天抬升 `paintCol *= 1.0 + 0.47 * bright * mLap;` 只对 **中排高屋 L**（g_houses `L` = world `(-30.5,-149)`，半径 7–11 m 淡出）取消：
- `vlgDayK = 1 - smoothstep(0.15,0.75,twNight)`（1=白天、0=夜；**夜 21h 时 twNight≈1**）；
- 白天：`1 + 0.47*(1-vlgHouseL*vlgDayK)`（L 去掉 0.47）再 `× (1 - 0.30*vlgHouseL*bright*mLap*vlgDayK)`（L 的奶油 lap 再 −30% linear，ref 的 L 墙是更灰更暗的蓝灰壁板）；
- **夜完全不变**（vlgDayK=0 时原式 1.47，保留原来的夜间 2.2 抬升；e7 曾误把 0.47 在夜里也删了，使 L 夜墙 23,25,29→20,21,24，已修回，见 e7→e9）。
- 影响：L 墙 patch `(1215..1322,430..512)` 120,110,98 → **106,95,84**（ref 94,88,78），RMSE 46.2→**36.6**；tile (1152,384) RMSE 37.4→34.2、SSIM 0.262→~0.27；(1280,384) 32.7→29.6、SSIM 0.337→~0.35。C 屋/其它屋/左屋/黄墙/白饰板不受影响（C 屋 day 32.4→32.4、left hut 14.8→14.8）。

### 2.2 `assets/shaders/tidewater/wood.frag`（+38/−3）
1. **村景木栈道白天压暗（L128–138, L224–236）**：白天栈道整体比 ref 亮 +18 sRGB（204,191,171 vs 186,173,155）。用**栈道世界包围盒**（port x −61..−41、y −110..−63，对应 `twBoardwalk` spline 全段）+ `N.z>0.5` + 白天门控（`1-smoothstep(0.15,0.75,twNight)`），`color *= mix(1, vec3(0.80,0.785,0.76), bwDay)`。日落/夜/其它视角为 0 → beach/pier/boat*/night-* 逐像素不变。
   - 6 段 patch RMSE：near 34.9→30.9、1050 29.8→24.4、950 27.0→23.4、850 34.4→32.2、750 42.4→36.8、660 32.9→27.5；mean 204,191,171→194,179,156（ref 186,173,155）等。
   - 栈道木纹本身（gap 阈值/板宽 0.252/缝隙深 0.28/v 坐标）保持 W17 原样：试过加深加宽缝（e4/e11）、0.20 板距（e5）、沿 ribbon v 的 0.20/0.25 板缝（e12/e12b）均使 SSIM 掉 0.0004–0.001、RMSE 变差，全部回退。
2. **Joe 摊白天前柜台**（`vUv.z>7.5` 的 mat8 分支，L95–99）：白天 albedo ×1.22（夜不变）。效果很小（Joe front patch 57,50,42 不变，只让 e6 总 RMSE −0.0005、SSIM +0.00004），保留无害。
3. **夜：Joe 冰床提亮（L78）**：`iceK` 分支夜间段 `0.75 → 1.25`；冷 glint `0.035 → 0.09`（L222）。冰床 patch 31,25,17 → **39,33,24**（ref 42,35,27）；冰/台面整块 RMSE 35.0→**28.7**。
4. **夜：Joe 前柱浮球串压暗（L218–228）**：lantern 旁 0.2 m 的拖网浮球串被 local light+bloom 打爆（框 760..780 x 720..760 是 139,110,71 / 90,55,28，ref 33,23,18 / 24,14,9），这是「Joe 冰/台面」均值 27 的主因。按 stall local (1.36,0.82,1.35..1.95) → world (`-50.55,-73.15,3.86`) 椭球 `(0.30,0.30,0.46)`，夜门控 `× mix(1, 0.22)`。
   - 浮球框 84,60,36 → **48,31,15**（ref 36,22,14），RMSE 63.6→**26.0**；**Joe 冰/台面 27,18,10 → 23,16,9（ref 22,16,12）**；Joe 区 21.4→**20.0**。
   - 后墙（world≈−49）//侧墙/灯/沙不受影响：`Joe lit wall` 87,62,34 → 86,61,34；`Joe front` 8.0→8.0；`C 屋` 7.8→7.8；`mid high` 夜 23,25,29 不变；`right row` 7.6、`arch pool` 9.8、`sand mid` 31.6 不变。
   - 试过改 `prop.frag`（扫描灯笼木壳）压暗：**没打中**亮斑（亮斑是浮球不是灯笼），已回退 `prop.frag`，最终不在 diff 里。

## 3. 三行裁图（上 ref / 中 W17 / 下 after；`tmp/m2/village8/crops/`）

- `cmp-night-joe.png`（650,620,1010,900 ×2）：浮球串压暗、冰床提亮
- `cmp-night-C.png`（1500,350,1900,680）：C 屋/远窗/檐下（未改，保持）
- `cmp-night-full.png`（全幅）
- `cmp-day-boardwalk.png`（400,620,1250,1267）：栈道压暗 + Joe
- `cmp-day-Lhouse.png`（1120,380,1420,600 ×2）：L 屋白天去掉抬升 + 再压 30%
- `cmp-day-joe.png`（650,600,1010,900 ×2）
- `cmp-day-full.png`（全幅）
- 脚本 `mkcrops8.py`；分析脚本 `ana.py`（128px tile RMSE/SSIM 贡献）；材质 mask `mask/`（village=洋红 / wood=绿 / prop=蓝 临时 shader 渲一张定位，已还原）。

## 4. 定位依据（为什么 SSIM 缺口不在村域）

- 128px tile 贡献（`ana.py`）：night-village MSE 的 ~60% 在天空/云 tile（(640,0) RMSE 54.0 share 9.9% ssim 0.475；(512,128) 50.0 8.5%；(256,0) 49.4 8.3%；(640,128) 44.8 6.8%；(0,128) 43.9、(128,128) 43.6、(384,0) 37.4、(512,0) 34.6 等），其余为山/树/草/沙（terrain/veg）。夜空 tile 的 SSIM 0.36–0.52，是 night-village 从 0.850→0.855 的唯一来源（村域 night 改动仅 +0.00011）。
- 白天 village：village.frag 270,434 px 占 MSE 5.91%（RMSE 25.0）、wood 33,699 px 2.03%（41.5）、prop 8,078 px 0.14%（22.4）→ **村域可达总 MSE 8.1%**；其余 91.9% 是森林/山/草/沙/天空/阴影，不归 village shader。先前以为「中排/后排墙偏亮偏蓝」的 (1280,512)/(1408,512) tiles 放大看主要是地面+草（terrain≈+35..+65）而非墙；漆墙 patch 均值除 L 外都在 ±12 内（C −2,−3,−1；cyan +2,+4,+8；salmon +12,+6,+9；blue +6,−1,+1；far-yellow 0）。村域块 SSIM：village 4,204 blocks 均值 0.594、wood 483 blocks 0.305（主要是栈道 0.12–0.39 与 Joe 0.20–0.29）、prop 111 blocks 0.610。
- 白天 SSIM 的深坑是森林/草 tile（y256–384 SSIM 0.177，y640 后半 0.08–0.23），属 veg/terrain；本轮 forest/其他 agent 若动 canopy/草会直接带动 village SSIM。村域内可动的「亮/暗均值」已做（L 屋、栈道）；栈道缝/板距/朝向一改就掉 SSIM，说明剩下的 0.30 是板缝相位/结构不匹配，非亮度。

## 5. 未完成 / 残差 / 交接

1. **village SSIM 0.47715 < 0.478（差 0.00085）**、**night-village SSIM 0.85017 < 0.855（差 0.0048）**。数值缺口来自非村域（白天：森林/草/地形；夜：天空/云）。请 lead 以最终合并 exe 复核；night8 的 sky/cloud 若到位，night-village RMSE 12.25 与 SSIM 0.855 由天空端收口。village 白天 SSIM 若还差 0.0008，需 forest/veg/terrain 端（y256–384 山体 0.177 或 y640 草 0.08–0.23 任一改善 0.01 即可）。
2. **Joe 冰/台面 target 27→24 达成**（23,16,9）。仍残：`ice bright` 800..845 x 720..755 = 26,22,16 vs ref 57,49,39（ref 冰/鱼块在 y720..735 更高处，port 冰床位置/高度是几何差，不能再提亮——整体均值已对位）。
3. **夜间中段沙池 +14、右场/底右角偏暗 5–8**：terrain 夜环境，未改（sand mid 100,74,44 vs 86,65,42；fg 不变）。
4. **C 远窗暗墙** 15,18,21 vs 13,17,22：R/G 高 2、B 低 1（RMSE 3.6，20×10 px），未再动（改 2.2 抬升会联动 C 屋/中排，收益 <0.001 RMSE）。
5. **中排高屋（L）夜态** 23,25,29 vs ref 34,31,31（RMSE 40.1，veg 遮挡），夜抬升 2.2 已在 W17 定；本轮未动。
6. Joe 摊屋顶/后墙/缺 NPC 的几何差是白天 Joe 区 RMSE 41 的主因（屋顶右片 156,142,106 vs 103,94,75；立面形状不同），非 shader 可补。
7. 共享 exe 后续若有人改 `village.frag`/`wood.frag`，请保留上述 6 处（或直接取 `tmp/m2/village8/village8.patch`）。本轮未 commit/push。

## 6. 过程 A/B（全部在私有 W17 exe `865237AB` 上，`tmp/m2/village8/e*/`）
| 轮 | 内容 | village / night-village |
|---|---|---|
| base | W17 基线 | 29.8950/0.47703 ; 12.3958/0.85006 |
| e1 | L 去 0.47 + 栈道弱 tint(0.945) | 29.7858/0.47713 |
| e2 | 栈道 tint 0.80 + 宽 box | 29.6564/0.47707 |
| e3 | L 再 −30% | 29.6467/0.47711 |
| e4 | 栈道缝加宽加深（回退） | 29.7466/0.47598 |
| e5 | 栈道板距 0.20（回退） | 29.6301/0.47650 |
| e6 | Joe 前柜白天 ×1.22 | 29.6462/0.47715 |
| e7 | 夜：冰 1.05/glint 0.075（L 夜误伤） | night 12.3963/0.85021 |
| e8 | +浮球串 0.42 | night 12.3369/0.85024 |
| e9 | 修 L 夜 leak + 浮球 0.30 | night 12.3242/0.85013 |
| **e10** | 冰 1.25/glint 0.09 + 浮球 0.22 → **最终** | **29.6461/0.47715 ; 12.3183/0.85017** |
| e11 | 栈道缝对比 + tint 0.86（回退） | 29.7140/0.47641 |
| e12/e12b | 板缝沿 ribbon v 0.20/0.25（回退） | 29.6632/0.47663 ; 29.6490/0.47714 |

## 7. 证据文件
- `tmp/m2/village8/final/{village,night-village,beach,pier,boatFish,boatHelm,night-beach,night-pier}.{bmp_0.bmp,png,log,json}`
- `tmp/m2/village8/base/`（私有 W17 基线 village/night-village 复测）、`shared2/`（共享 exe 64960B83 同值）
- `tmp/m2/village8/crops/`（三行裁图）、`mask/`（材质 mask）、`ana.py`、`mkcrops8.py`、`village8.patch`
- `tmp/m2/village8/work/{village,wood,prop}.frag`（最终工作副本；prop 与基线相同）
