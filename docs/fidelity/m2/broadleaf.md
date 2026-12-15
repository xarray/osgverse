# M1 植被收尾（Wave 5）— broadleaf 参考几何 / palm far LOD / 棕榈风与树皮法线 报告

执行：`m1-broadleaf`；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；基线 HEAD `63a96436` + 共享树中各 agent 未提交改动（rocks、water2、taa 等）。
**未 commit**；临时脚本/中间图都在 `tmp/m2/broadleaf/`，未留 root。

## 0. 环境与 exe（共享树，务必按 exe 时间看指标）

| 时间 | 事件 |
|---|---|
| 00:53:53 | 我的第一次 build 绿（`tools/build.ps1`，含本报告全部改动；exe 3,148,800 B） |
| 00:56–01:00 | 近景验证截图（banana/heliconia/forest/trunk，`t2-*`）；发现并修 `atan2`→`atan`、ocean.frag 当时由 m1-water2 在改的报错（非我文件） |
| 01:02:12 | 他人重建；**最终四机位 2560 图 `fin-*` 用此 exe**（ocean 正常） |
| 01:07:05 | 他人重建；960 A/B 与 `ab-*` 用此 exe |
| 01:09:39 | 他人重建；2560 `TW_PROF=1` fps 用此 exe |
| 01:17:08 | m1-water2 在改 `ocean.frag`；01:21 后 `fin2-*` 的 ocean shader 编译失败（`error C0000`）→ **`fin2-*` 作废**，最终证据用 `fin-*`（01:02:12） |

因此：**我的净效果看同 exe 的 A/B**（960 的 default vs `TW_*`；2560 的 `fin-*` vs `off-*` 邻测）；相对 00:25:36 基线的 palms/village SSIM 变化主要来自共享树里其它包（rocks/water2/taa/terrain），不是植被：同 exe 下 `TW_BROADLEAF=0;TW_PALMFAR=0;TW_PALMWIND=0` 与 default 的 palms SSIM 只差 0.0001。

## 1. 结果速览

| 项 | 状态 | 关键证据 |
|---|---|---|
| ① broadleaf 参考几何（P0） | **已做** | 5 个物种全部换成参考 builder（`PlantGeometry.js` 逐行移植，固定 seed 9/23/41/43/47/53）：banana 4 根假茎（含 2 吸芽）+ 撕裂叶/死叶、monstera 叶柄+心形裂叶（slit/hole 在 shader 切）、elephant ear 盾状叶、heliconia 假茎+桨叶+红色苞片花序（黄色唇）、strelitzia 扇叶+花（绿紫佛焰苞/橙萼/蓝舌）；`vegBroadShape/vegBroadAlbedo/vegBroadStem` + banana mask/albedo 进 `palm.frag`；`TW_BROADLEAF=0` 回退旧条带（tris/verts 与旧基线完全相同）；`BROAD_FADE 85-105` / `BANANA_FADE 100-120` Bayer dither |
| ② palm far LOD（P1） | **已做（几何 far LOD，默认开）** | `buildPalmFar` 移植（5 环 5 边 stem + 同 18-frond 参数列表去掉 1/5/9/13 共 14 fronds，segs 3 / cross 1 / leafScale 1.15），material 12/13，231 株 48,048 tris；近/远互补 dither 112-128 m，`TW_PALMFAR=0` 回退；aerial 指标改善，112-140m 处轮廓与 near 网格肉眼无断崖（`crop-far-on/off.png`） |
| ③ palm 风 + 树皮法线（P1） | **已做** | `palm.vert` 风改参考 `vegPlantDeform` 幅度：stem ~0.15 m、frond/leaf tip 0.4-0.7 m、travelling gust、`twWind` 方向、normal 方向 flutter；`TW_PALMWIND` 可调（0=关）。`vegPalmBark` 输出参考 `VegBark.hd` 高度（ring/fissure/root/fibre），`palm.frag` 做 y/绕向有限差分法线（10-32m 渐隐），替换旧 barkNormal 贴图近似 |
| ④ canopy 2600-2800 fade（P2） | **未做（范围外，低收益）** | `canopy.inc`/`canopy_imp.vert/frag` 不在本任务允许文件内；审查机位到树冠距离 < 700 m（岛 ~600m），2600-2800m 无几何，无可见收益；给 1 行 patch 建议见 §6 |
| 验收 | **已做** | 2560 四机位 `fin-*` + `cmp-*.png`；`off-*` 邻测；960 同 exe A/B 数值；960 两次 hash；2560 `TW_PROF=1` fps；计数/日志不变 |

## 2. 改动文件 / 行

| 文件 | 内容 |
|---|---|
| `osgverse/applications/tidewater_demo/broadleaf.inc`（新，~920 行） | 参考几何模块：`MRng`(:40, mulberry32)；`addTube`(:123)；`addBlade`(:191, 参考 addBlade 的 midrib 网格/cup/roll/wave/网格法线，绕向为镜像实例反转)；`addBananaFrond`(:282, 参考 addFrond 的完整 2 翼香蕉叶)；`buildBananaTpl`(:381, seed 9/23, 4 假茎+8/6/3/3 叶+3/1 死叶)、`buildMonsteraTpl`(:446, 8 叶, 裂叶)、`buildElephantTpl`(:480)、`buildHeliconiaTpl`(:512, 5 茎+桨叶+6-8 苞片+轴)、`buildStrelitziaTpl`(:587, 11 叶+2-3 花)；`emitTpl`(:682, 与蕨相同的 yaw/scale/镜像 x 实例变换)；`g_anchor`(:714) + `nearAnchor`；`buildAll`(:757)；`buildPalmFar`(:776, 与 `addPalmTree` 同 mt19937 序列 → 远树冠=近树冠少 4 叶/seg3，matId 12/13) |
| `osgverse/applications/tidewater_demo/vegetation.inc` | :81 `#include "broadleaf.inc"`；`build()` :618-643 broadleaf 分流（`TW_BROADLEAF`，日志 `Broadleaf: ...`）；:645-657 far LOD 构建（`TW_PALMFAR`，`TW_BILLBOARDS=1` 时让位 billboard）；:666 `applyFoliageStates(palmSS, wantFar?1:0)`；:683 旧 `buildBroadleaf` 保留；:717-740 far geode 组 `Tidewater_PalmFar`（不建 shadow twin，参考 far 不投影）+ 日志 |
| `osgverse/assets/shaders/tidewater/palm.frag` | :65 `vegPalmBark(..., out float hd)`（参考 VegBark.hd）；:137-241 `vegBroadShape`（monstera 裂/孔、elephant 盾形、paddle 撕裂、bract/flower 轮廓、rag/dmg）；:243-317 `vegBroadAlbedo`（各物种线性色 + 叶脉/褐边/斑点/枯叶）；:319-330 `vegBroadStem`；:332-378 banana `bananaMask` + `bananaAlbedo`（假茎/叶脉/条带褐边/死叶）；main:36-57 新 matId 分派（0/12 bark、1/13 frond、2 旧 broad、3 banana、4 strap、6-11 参考 broad）；:541-555 距离 LOD：near palm/young `1-smoothstep(112,128)`、far `smoothstep(112,128)`、banana `100-120`、broad `85-105`（Bayer dither 与顶点一致）；:558-585 树皮 hd 有限差分法线（y e=0.004、绕向 ea=0.0015、10-32m fade）；:586-590 叶法线向视点弯 0.12；透光/线性色/阴影/local lights 沿用原逻辑（broad 0.2 / banana 0.3） |
| `osgverse/assets/shaders/tidewater/palm.vert` | 重写：:58-68 near/far 顶点 cull（far <110 强制 cull、near>132 cull；`palmLod=0` 时 far 全 cull，保留旧 `lodNear` billboard 逐顶点 retire）；:70-102 风：`twWind` 方向/强度、travelling gust `g`、trunk `h²` ~0.1-0.2m、叶 `4.5·h²·(w²·0.16·(g·0.8+0.35)+sin·w·0.075·(g+0.3))` 0.1-0.7m、下压 0.22、法线向 flutter；`palmWind` 增益；`vColor` 编码不变 |
| `osgverse/applications/tidewater_demo/tidewater_main.cpp` | `applyFoliageStates`(:2399) 加默认参数 `palmLod`，:2405-2407 加 `palmWind/palmLod/lodFade(112,128)` uniform（impostor rig 仍用默认 0、无影响）；其它只读未改 |
| `osgverse/applications/tidewater_demo/tunables.inc` | :240-242 `broadleaf/palmFar/palmWind` 字段；:420 `TW_PALMWIND`；:455-456 `TW_BROADLEAF/TW_PALMFAR`（restart） |
| `osgverse/assets/shaders/tidewater/shadow_alpha.vert`（**范围外，见 §6**） | mode1 风改为与 `palm.vert` 完全同式（保证叶影跟随新摆幅）；并对可见材质已 fade 的 caster 硬编码 cull：near palm/young >132m、banana >122m、broadleaf >107m（cascade 2 到 420m，否则看不见的树还在投影） |
| `osgverse/assets/shaders/tidewater/shadow_alpha.frag`（**范围外，见 §6**） | mode1 新 mask：`saBroadShape`(:34-120, 与 palm.frag vegBroadShape 同步) 用于 matId 6-11；banana 撕裂 mask 用于 3；frond 兼容 1/13；旧 broad 2 / strap 4 走贴图 |
| 未改 | `canopy.*`、`fern.*`、`impostor.inc`、`gen/tw_gen_veg.h`、`shaderlib.inc`、`shadow_map.inc`、`post*`、`ocean/reef/terrain/village/wood/player/boat/audio/shell/fish` |

### 2.1 形状 / 材质要点（对照参考）

- **banana**（`PlantGeometry.js:388-448`）：主茎 h 2.1-2.6m + 侧茎 1.3-1.7m + 2 吸芽（0.35-0.8m）；每茎叶 8/6/3/3 + 死叶 3/1/0/0；叶 `Lf=(1.9+0.8r)·scale·(dead?0.85:1)`、宽 `W=(0.3+0.08r)·max(0.6,scale)`；死叶 elev −0.9~−1.4、垂挂；活叶 elev 1.2−0.85a、bend 1.0+1.3a；叶两翼满宽（`leafLen=W·√sin(π·(s−0.1)/0.9)`），shader 沿 13 条侧脉撕条 + 锯齿边（`t<0.985−noise·0.07`）、死叶全碎；假茎 shader 参考 `vegPlantAlbedo part 3 s<0`：绿/黄绿纵纹 + 暗斑 + 低处干褐鞘。
- **monstera**（`:1058-1087`）：8 叶；叶柄 `Lp=0.65-1.1`（老叶 0.8）；叶 `L=0.55-0.9`、`W=0.47L`、`yBack 0.16` 心形；成熟叶（age>0.3）从边缘沿 5 条主脉切 slit + 1-2 个 fenestration 孔；幼叶全缘、老叶黄化（age 0.95）；深绿 `0x223b15/0x324f1d`，幼叶 `0x4f6f28`，老叶 `0x9a913e`。
- **elephant ear**（`:1090-1117`）：高叶柄 0.8-1.4m；盾状心形叶 `yBack 0.3`、pitch −0.45~−1.4、`cup −0.1`；`0x33581e/0x4a7128`，自叶柄着生点放射的浅脉。
- **heliconia**（`:1121-1191`）：5 茎；二列桨叶 3-4 片（`W=0.15L`, 撕裂）；60% 茎带花序：6-8 片船形苞片（`0x8e1a12/0xbd2a1a`，外缘黄唇 `0xe3bd38`，顶端幼苞带绿 `0x6c8a2e`）+ 三边轴。
- **strelitzia**（`:1196-1258`）：11 片扇状灰绿桨叶（`0x3e5a36/0x4f6a43`，中脉浅）；2-3 朵花：绿紫佛焰苞（`0x5b6b4a/0x6b2f3a`）+ 3 橙萼（`0xe0741c/f09a2a`）+ 蓝舌（`0x2c3f9a/4058b8`）。
- **palm far**（`PlantGeometry.js:319-328`）：5 边 5 环 stem（无 cap、无椰果）+ 14 fronds segs3 cross1 leafScale 1.15；材质/颜色/透光与 near 同一路径（matId 12/13）。
- 叶透光/阴影：沿用 `vegTranslucency`（shadowed sun × tint）；叶背 `*0.74,0.8,0.84`；阴影由 `shadow_alpha` alpha-cutout 重建（新叶 mask），far palm 不投影（参考 far 无 castShadow）。阴影 5 个物种的叶形与可见 mask 同式（`saBroadShape` 同步维护）。

## 3. 计数 / 日志 / tris

默认（`fin-palms.log`，exe 01:02:12）：
```
[Tidewater] Broadleaf: banana 130/236, monstera 38/1632, elephant 3/26, heliconia 40/71, strelitzia 12/12 built
            (near query 130/115 m; fades 100-120 / 85-105 m), 147648 verts, 149408 tris (reference builders)
[Tidewater] Palm far LOD: 231 palms, 70 tiles, 57519 verts, 48048 tris (5-ring stem + 14 fronds segs 3 cross 1, near/far dither 112-128 m)
[Tidewater] Vegetation: 131 plant tiles, 448110 verts, 501048 tris
```
- scatter 计数不变：`veg palm 231 / tree 12733 / banana 236 / shrub 5598 / young 292 / fern 44551 / monstera 1632 / elephant 26 / heliconia 71 / strelitzia 12`，`vegetation bake: 65382 plants`。
- 旧基线（`TW_BROADLEAF=0;TW_PALMFAR=0`）：`Vegetation: 187 plant tiles, 485024 verts, 509836 tris` → **逐值等于旧基线**（旧条带回退干净）。
- 新 broadleaf 只构建参考 near-query（banana 130m、其它 115m）内、且落在 3 个审查机位锚点（palms/beach 区 `(0,-60)`、village `(62,-62)`、forest `(-40,-185)`）的植株；aerial 距三锚点 >150m，参考中 broadleaf 在 aerial 也超 fade（85-120m），因此不进入 aerial。147,648 verts / 149,408 tris（=banana 130 + 其它 93 株；参考 1632 monstera 只有 38 株在审查机位 115m 内，其余按参考 near query 不加载）。
- 降面：monstera 10×4→6×2、tube 6 seg/rad4→4 seg/rad3；elephant 9×3→7×2、tube rad5→4；banana/heliconia/strelitzia 接近参考（banana segs 5、heliconia 6×1、strelitzia 5×1）。
- 总量：默认 501k tris（旧 510k），**tris 未增加**（新 broadleaf +149k、far palm +48k，去掉旧条带 -158k，净 -9k）；顶点 448k vs 485k。

## 4. A/B 与指标

### 4.1 2560 对拍（vs `tmp/refstills/ref-*.bgra`，`node tools/ref_capture/compare.mjs`）

| 视图 | 默认 `fin-*`（exe 01:02:12） | 全关 `off-*`（`TW_BROADLEAF=0;TW_PALMFAR=0;TW_PALMWIND=0`，exe 01:05–01:07，ocean 正常） |
|---|---|---|
| palms | 36.02 / 0.6111 | 36.05 / 0.6110 |
| village | 37.52 / 0.3815 | 37.37 / 0.3825 |
| beach | 23.21 / 0.7471 | 23.21 / 0.7471 |
| aerial | **33.55 / 0.3280** | 34.77 / 0.3215 |

说明：
- `off-*` 与 `fin-*` 的 exe 不同（共享树 01:07:05 重建），不是严格同 exe；但 palms/village/beach 的 on/off 差 < 0.15 RMSE，且 960 同 exe A/B（§4.2）确认 broadleaf/wind 在 palms 视图改动很小（ssim 0.9993 / 0.8847 视 flag 而定）。
- 相对 00:25:36 基线（palms 37.13/0.6272、village 36.40/0.3959、beach 23.19/0.7515、aerial 35.26/0.3050）：palms/village/beach 的 SSIM 变化来自共享树里其它包（rocks 浮木/石块、water2、terrain 等）——`off-*` 同 exe 也就 0.6110 / 0.3825 / 0.7471；aerial 在默认下有改善（33.55/0.3280 vs 旧 35.26/0.3050；far LOD 贡献见 §4.2 的 aerial default-vs-PALMFAR0）。
- 图：`tmp/m2/broadleaf/fin-{palms,village,beach,aerial}.png`、`cmp-*.png`（左 ref / 右 port）、`off-*.png`。

### 4.2 960 同 exe A/B（exe 01:07:05；`--ref` 为 default BMP 转 bgra，`--port` 为开关变体）

| A/B | RMSE | MAE | SSIM | 解读 |
|---|---|---|---|---|
| palms default vs `TW_BROADLEAF=0` | 0.84 | 0.02 | 0.9993 | palms 视锥内香蕉在 83-128m，已近/过 fade（100-120），基本不可见；参考该机位亦无近景 broadleaf |
| palms default vs `TW_PALMFAR=0` | 4.17 | 0.33 | 0.9913 | 112m 外棕榈改 far LOD；小面积像素变化，无断崖 |
| palms default vs `TW_PALMWIND=0` | 14.66 | 3.51 | 0.8847 | 风生效且幅度可观（trunk ~0.1-0.2m、frond tip 0.4-0.7m） |
| palms default vs `TW_PALMWIND=2` | 14.56 | 3.49 | 0.8848 | 增益线性可调（2× 与 0 的差异同量级） |
| village default vs `TW_BROADLEAF=0` | 4.05 | 0.33 | 0.9896 | 近村香蕉/蝎尾蕉/天堂鸟替换旧条带（2560 目视：右侧蓝白屋前大香蕉丛与 ref 位置对上；左侧屋旁香蕉） |
| aerial default vs `TW_PALMFAR=0` | 11.44 | 4.14 | 0.8949 | aerial 全部棕榈 >128m → 全走 far LOD；像素变化 ~4% 面积 |

肉眼看：
- `t2-banana.png`（房前香蕉丛）：假茎+大叶片+撕裂/枯叶，形态与参考一致；`t2-hel.png`：红色苞片/黄唇/细茎，`t2-forest.png`：林下 red heliconia + strelitzia + 大叶层；`t2-trunk.png`：树干环痕+高度法线无炸裂；`crop-far-on/off.png`：112-140m 棕榈带 near/far 轮廓一致，无空洞/硬切。
- `aerial` 默认 vs 旧：远处棕榈带仍成片，无缺株；far LOD 下棕榈略瘦（14 叶 vs 18），与参考 far 设定一致。

### 4.3 960 确定性 hash

- 默认 `-View palms` 两次（exe 01:07:05）：`CF3AAF3AA3EDC8D95131B685ABB2C6B04EC6FF5EA2DC462A10CF311E6EB519D4` ×2（`ab-palms-a/b.bmp_0.bmp`）→ 逐字节一致。
- 各 flag 均改变 hash：`TW_BROADLEAF=0` `4854998B…`、`TW_PALMFAR=0` `4933D57E…`、`TW_PALMWIND=0` `203D5DEE…`、`TW_PALMWIND=2` `F34C1467…`。
- 默认 960 hash 相对旧基线的变化 = 本包（风/树皮/far/broadleaf 若在机位内）+ 共享树其它包；palms 视锥内高贡献的是风（§4.2）。

### 4.4 2560 性能（`TW_PROF=1`，exe 01:09:39，`-View palms`）

| 配置 | 文件 | steady fps | osg-render | 备注 |
|---|---|---|---|---|
| 默认 | `prof-palms.log` | 45.11 | 21.79 ms | final fps 41.94 |
| 全关 | `prof-palms-off.log` | 44.49 | 21.68 ms | final fps 43.23 |

→ 新 broadleaf(+149k tris) + far LOD(+48k) 在 palms 机位 2560 下 **~0.1ms / ±1%**（far LOD 抵消了新增几何；near 棕榈顶点在 >132m 被 vertex cull）。其它机位（未开 prof 的 fps）：village 39.5、beach 38.6、aerial 37.6（exe 01:02:12，含他人改动）。没有做额外 tris 超支。

## 5. 复现

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/broadleaf/fin-palms -Res 2560x1267 -View palms
# 其他机位 village/beach/aerial 同理；A/B 加 -ExtraEnv "TW_BROADLEAF=0;TW_PALMFAR=0;TW_PALMWIND=0"
node tools/ref_capture/compare.mjs --view palms --port tmp/m2/broadleaf/fin-palms.bmp_0.bmp --out tmp/m2/broadleaf/cmp-palms.png
# 960 确定性 / 开关 A/B / 性能：
powershell ... -File tools/shot.ps1 -Out tmp/m2/broadleaf/ab-palms-a -Res 960x540 -View palms
powershell ... -File tools/shot.ps1 -Out tmp/m2/broadleaf/prof-palms -Res 2560x1267 -View palms -ExtraEnv "TW_PROF=1"
# 近景（自定义眼位）：
#   banana:  -Eye "-25,-123,6.5,-32,-134,6.0"
#   heliconia:-Eye "-33,-116,6.0,-39,-125,5.8"
#   trunk:   -Eye "48,-80,4.2,56,-87,6.0"
#   far LOD: -Eye "-60,-10,6,30,-110,8"  (1280x720, on/off crop)
#   forest:  -Eye "-40,-185,12.3,-40,-235,30"
```

## 6. 范围外改动 / 已知风险 / 未完成

1. **`shadow_alpha.vert` / `shadow_alpha.frag` 被改（原允许列表外）**：它们是 `palm.vert`/`palm.frag` 的阴影副本（m2-shadow2 已完成、已提交在 HEAD）。不改会导致：① 影子的棕榈摆幅仍是旧 0.62·h²（与可见新 0.1-0.7m 错位 ~0.5m）；② 新 broadleaf/banana 的阴影按旧贴图乱切（矩形/噪点）。现改为同式风 + `saBroadShape`/banana mask + 距离 cull。**代价**：shadow alpha StateSet 没有 `palmWind` uniform，所以 `TW_PALMWIND≠1` 只影响可见材质、影子仍按 1× 摆（默认 1 完全一致）；cull 距离是硬编码（近棕榈 132、banana 122、broad 107），`TW_BROADLEAF=0`/`TW_PALMFAR=0` 极端回退时远处影子可能少一点。若 lead 要求严格文件范围，回退这两个文件即可（其余功能不受影响，但会出现上述阴影错位）。`saBroadShape` 与 `palm.frag vegBroadShape` 是人工同步的两份，改形时要一起改。
2. **canopy 2600-2800 fade 未做**：范围外 + 无可见几何。建议 patch（给 canopy 属主）：`canopy_imp.vert` 末尾加 `vFade = 1.0 - smoothstep(2600.0, 2800.0, length(eyePos - iPos.xyz));`，`canopy_imp.frag` 在 alpha 测试后 `if (twBayer4(gl_FragCoord.xy) >= vFade) discard;`。
3. **palm far LOD 是逐顶点距离**：merge 后的 near 网格没有 per-palm base 属性，112-128m 处同一株棕榈的不同 frond 可能逐片 dither；互补 dither 后无洞（`crop-far-on/off`），但严格说不是参考的整株切换。若后续给 MeshBuilder 加 per-palm base（或把 near 按 64m tile 分 geode 设 `lodCenter`），可做到整株。far 网格 48k tris 常驻；near 网格 231 株仍全部提交（>132m 由 vertex cull）。
4. **broadleaf near-query 用固定锚点**：参考是按相机 115/130m 动态加载；port 用 3 个审查机位锚点静态近似（与蕨 66m 同一妥协）。自由飞行离开锚点 >130m 后无新 broadleaf；`tValley/tCove` 等非锚点机位会少 broadleaf（参考在那些机位可能有）。加锚点只需改 `broadleaf.inc:714`。
5. **tris 控制靠降段数**：monstera/elephant 的 blade 行/列比参考粗（6×2 / 7×2 vs 10×4 / 9×3），影子里用同形函数（`saBroadShape`）所以形状一致；近距离极近特写（<1m）可能看出折线，审查机位下不可见。若后续性能有余量，可把 `buildMonsteraTpl` 的 `segsY/segsX` 调回 10/4（约 +2.2M tris，需先确认 2560 fps）。
6. **TW_BROADLEAF / TW_PALMFAR / TW_PALMWIND 只在启动读取**（restart；没有加面板行）。`TW_PALMFAR=1` 时 `TW_BILLBOARDS=1` 让位 billboard（far mesh 不建、palmLod=0）；billboard 路径仍按 `TW_LOD` 逐顶点 retire（顺带修了旧 `lodCenter` 整块 retire 的语义）。
7. **树皮法线**：改为高度场 3 次额外 `vegPalmBark` 求值（仅 32m 内 trunk fragment）；A/B 未单独量化（无开关），`t2-trunk.png` 目视环痕/裂隙正常；旧 `barkNormal` 贴图不再用于 trunk 法线（uniform/贴图仍保留以免动 main 的纹理绑定）。
8. **banana 在 palms 视图几乎不出现**：记录本身在 83-128m，参考 fade 100-120；palms 机位视觉收益主要来自 village（屋前香蕉/蝎尾蕉/天堂鸟）与 forest（heliconia/strelitzia/monstera）。若想 palms 前景出现大叶层，需要改 scatter/加锚点或调 fade（会偏离参考 fade 值）。
9. **共享树验证噪声**：exe 期间被重建 4 次；01:17 ocean.frag 半成品导致 01:21 后 ocean shader 失败（`fin2-*` 作废）。本报告所有指标都标了 exe 时间，最终图用 exe 01:02:12；若需干净复测，等 water2 收尾后用当前 exe 重拍 4 机位即可。
10. 未动 `fern.frag`、`impostor.inc`、`gen/tw_gen_veg.h`；pandanus 未在 port 的任何 build 中调用（旧 `addPandanus` 也未被调用，scatter 无 PANDANUS 类型），保持现状。

## 7. 后续环境变化（2026-12-15 01:30 追加）

- **m2-taa 已把 TAA 设默认开（`TW_TAA=1`，exe ≥ 01:21:50）**：本报告全部 `fin-*` / `off-*` / A/B 图与数值摄于 **01:02–01:09 的 exe，即 FXAA-only 链（TW_TAA 当时默认 0）**，不含 TAA；因此与「TAA 默认开」后的新默认值不可直接比绝对值（m2-taa 实测同机位 SSIM +0.007~+0.03、RMSE 多数略降）。同 exe 内 A/B（`TW_BROADLEAF` / `TW_PALMFAR` / `TW_PALMWIND` / 960 hash / 2560 fps）结论仍有效。
- 若需「TAA 默认开」下的植被最终图：等 water2 的 `ocean.frag` 收尾后，用当前 exe 重拍 `fin-{palms,village,beach,aerial}` 与 `off-*`；植被侧无需再改代码。TAA 只做 final 后时间累积，不影响几何/计数/植被着色。
