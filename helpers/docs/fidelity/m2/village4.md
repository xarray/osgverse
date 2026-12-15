# Wave 12 建筑/村落继续细化（village4）报告

> 任务：`task-43`；用户「其它的你继续修改吧 继续细化」的 **建筑/村落** 一半（海岸=shore3、植被=veg4）。
> 结论：**可验收**。2560 默认 `village` RMSE **32.77 → 31.49–31.58 / SSIM 0.4455 → 0.4484–0.4486**（目标 ≤32.5 / ≥0.4465 达成）；`night-village` **16.48 → 16.40 / 0.6372 → 0.6371–0.6378**（RMSE 改善，SSIM 与基线持平）；广场补回参考里被 bake 丢掉的 **市场摊/长椅/灯柱/木桶/围栏**；`colliders` 保持 120/74；无 crash / GL error / shader 失败（village/wood/prop.frag 均编译通过）。
> 未 commit / 未 push。只改任务 scope 内文件：`village.frag`、`wood.frag`、`prop.frag`、`village.inc`、`props_scene.inc`、`props.inc`。**未改** `village.vert` / `props_detail.inc` / `tidewater_main.cpp` / `tunables.inc` / `colliders.inc` / `gen/tw_gen_village.h` / `assets/village/*` / `assets/props/*` / `reference/*` / `tools/*` / `docs/*`。

> ⚠️ 并发说明：本任务验收期间 veg4（canopy/palm）、shore3（ocean/terrain/water_query/shaderlib）仍在持续改并多次 rebuild exe（08:05:25 / 08:08:48 / 08:11:40 …）。本报告的 **before = Wave11 交付 exe 07:02:07**；**after = 08:05:25（本任务 build，含当时集成改动）与 08:08:48（他人 rebuild，源码含本任务）两次实测**。纯本任务 A/B 用「旧 exe + 只换本任务 shader」的 A1 隔离（§4）。最终以 lead 的集成 exe 为准。

---

## 0. 验收对象与环境

| 项 | 值 |
|---|---|
| HEAD | `a9060e71`（Wave 11 完成；工作树含本任务 + veg4/shore3 在制改动，未 commit） |
| **after exe A（本任务 build）** | **2026-12-15 08:05:25 / 3,360,768 B / sha256 `E020284B17368328…`**（含我的全部 C++ + shader + 当时 veg4/shore3 改动） |
| **after exe B（他人 rebuild）** | **08:08:48 / 3,360,768 B / sha256 `23BF9448096125DA…`**；**08:11:40 / 3,360,768 B / sha256 `885F19C7EE51028A…`**；**08:17:01 / 3,360,256 B / sha256 `435910A6F44FFFFF…`**（village/night 复测：31.577/0.4484、16.403/0.6376，与 08:11 一致） |
| before exe | Wave11：07:02:07 / 3,339,776 B / sha `91CCB99F…C87DE000` |
| 本任务改动文件 | `osgverse/assets/shaders/tidewater/{village.frag,wood.frag,prop.frag}`；`osgverse/applications/tidewater_demo/{village.inc,props_scene.inc,props.inc}` |
| 几何缓存 | `build/verse/bin/gen_cache/s7/village/twvillage.bin` **未重建**（8,532,164 B，06:54，sha256 `A47612F7…`；TWV1+VDA1 保持 Wave11 的 oracle 对齐，`village_check` 结论不变） |
| 资产 | `assets/village/` 14 图未改；`assets/props/` 未改；未重 bake；`assets/village/` 保留原样 |
| 新增几何 | 市场摊 **462 tris**（新 1 draw：`village_market_stall`，走 village 材质/真实 thatch）；广场长椅×2（~312）+ 灯柱（~150）+ 木桶×2（~160）+ 围栏 4 段（~2,030 = 尖桩 2 段 1,332 + 柱 264 + 横档 432）≈ **+2,650 tris**（并进 `twBeach` 现有 geode，**0 新 draw**）；合计新增 ≈ **+3,100 tris**：village 75,073 → ≈78,200（+4.1%），props 61,087 → ≈63,700（+4.3%）；draw **+1**（总数仍 7 chunks + 摊 + 既有 5 props drawables） |
| 碰撞 | `colliders: 120 boxes, 74 cylinders`（未动 `colliders.inc`；新增的摊/椅/灯/桶/围栏与现有 collider 一致） |

---

## 1. 参考 vs Wave11 port：实际看到的差距（先看图，再改）

对照：`tmp/refstills/ref-village.png` vs `tmp/m2/qa/wave11/village.png`；裁图 `tmp/m2/village4/crops/`（`a3-*` 改后中间态、`compare-*` ref/before/after 三联、`a6-fence2.png` 等）。参考代码：`reference/src/world/village/{Buildings.js,VillageMaterials.js}`、`reference/src/world/Village.js`、`reference/src/game/{FishStand.js,StallKit.js}`、`reference/src/world/Props.js`、`reference/src/materials/GroundBounce.js`。

| # | 差距（Wave11 实测） | 证据（2560 采样 / 裁图） | 处理 |
|---|---|---|---|
| D1 | **门廊/檐下竖直阴影面偏亮**：C 门廊 interior 0.42 vs ref 0.31（偏暖偏亮，ref 是偏蓝的阴影）；根因是 village 走自带前向着色、共享光照没有 SSAO，地面反弹 `twGroundBounce`（M1 给竖直面 0.5 view）在檐下全额到达 | `C porch (1600..1700,538..556)` ref 0.312,0.343,0.350 / before 0.421,0.416,0.399；debug 输出显示该处 `direct≈0.04`、`indirect≈0.35`，即几乎全是 sky+bounce | ✅ 材质侧局部遮蔽（§2.1）→ **0.321,0.327,0.328**；区域 RMSE 25.04→**18.97** |
| D2 | **大屋 C 奶油墙偏暗**：受光 cream lap 墙 0.71 vs 0.79；C 正面在 port 里被树影覆盖约 27%（`sh≈0.73`，ref 该处受光），且 lap 漆面版比白饰板暗得多 | `C wall (1640..1680,488..500)` ref 0.786,0.737,0.630 / before 0.706,0.649,0.540；`C wall top` ref 0.818,0.768,0.658 / before 0.719,0.662,0.553；Palm 阴影差异见 veg4 范围 | ✅ 低彩度亮漆 lap 墙提亮 + 参考中性 chalk（§2.1）→ **0.759,0.706,0.604**（wall band RMSE 28.56→**20.43**，−28.5%） |
| D3 | **C 的水箱半锈**：参考是深蓝黑镀锌罐（高光/暗面 0.16/0.12），port 罐体右半被屋顶的檐口 rust 带/宏观锈斑/板缝染成锈棕 | `tank right (1808..1818,525..545)` ref 0.124,0.141,0.153 / before 0.213,0.167,0.135；水箱 UV 是 u=周向、v=高度（`Props.js:865 swapUV`），与屋面的 u=上坡 不同 | ✅ 屋顶材质按 `|N.z|` 识别圆柱：短檐口、去宏观锈斑/板缝/换板，镀锌基色与粗糙度单独给（§2.1）→ 区域 RMSE 29.14→**27.17**（左半 0.158,0.194,0.230 对 ref 0.159,0.183,0.200；右半仍略亮 0.18/0.21/0.24 vs 0.12/0.14/0.15，残余 R3） |
| D4 | **Joe 招牌文字对比低**：port 的 `texture(signAtlas)` 会按屏幕导数取 mip，细笔画被深绿底平均掉；参考是用**零梯度**采样（`StallKit.js:246 textureSampleGrad(skSigns,…,0,g2x,g2y)`）保持字迹 | 改前 sign 区域亮 10% 像素 0.66,0.62,0.52；参考 0.85,0.80,0.70 | ✅ `textureLod(signAtlas,…,0.0)` + 参考的 letter noise/0.86（§2.2）→ 亮 10% **0.81,0.77,0.68**（P95 0.81 vs 0.85；均值 0.31 vs 0.27） |
| D5 | **Joe 摊正面过亮**：深色风化木 counter 正面 0.21 vs 0.13；侧面 0.38 vs 0.40 已对；正面 ndl=0（背阳）只吃 sky+bounce | `Joe counter (790..890,790..820)` ref 0.132,0.110,0.097 / before 0.206,0.188,0.159；debug 木/摊 ndl≈0 | ✅ `wood.frag` 增 `twStall` uniform（仅 stall geode=1）：竖直面背阳/被顶棚遮 → sky×0.58、bounce×0.14；侧面（掠射 ndl≈0.24）不动（§2.2）→ **0.134,0.128,0.111**；侧面 0.363,0.288,0.194（ref 0.396,0.288,0.204） |
| D6 | **广场缺一整组参考内容**：参考在 2560 (1160..1300, 480..565) 有**茅草四坡市场摊**（Buildings.js:1174，ref 40.2,-113.2）、两张彩漆长椅（Village.js:248/250）、广场灯柱（:252）、木桶（:256）、主屋 A/C 及上坡小路的**白/奶油尖桩围栏与木栏**（:410-413）；port 广场是空的（参考 bake 的 3.2 m footprint 过滤把这些丢了，local_lights.inc:135 注释也确认灯/摊不在 bake 里） | `z-plaza` / `a2-plaza` / `compare-plaza.png`：ref 有摊+蓝椅+橙粉椅+灯，before 只有草地与棕榈树干；plaza 区域 RMSE 49.46 | ✅ 补回：market stall（village.inc，真实 thatch 材质）、2 椅+灯柱+2 桶+4 段围栏（props_scene.inc，位置/朝向/颜色按参考）（§2.3）→ plaza 区域 **49.46 → 42.15**（−14.8%） |
| D7 | **黄墙 G/B 偏高、茅草屋顶偏冷**：S3 黄墙 G +0.03/B +0.03；S3 茅草顶 R −0.02、B +0.03 | `S3 wall (90..150,660..730)` ref 0.445,0.359,0.215 / before 0.445,0.388,0.244；`S3 roof` ref 0.384,0.340,0.268 / before 0.361,0.355,0.304 | ✅ 黄墙按色相识别把 G×0.925/B×0.935 → 0.444,0.371,0.236（G +0.012，B +0.021 残余）；茅草暖调 ×(1.13,0.92,0.80) → 0.361,0.344,0.299（B 仍 +0.03，残余 R3；该区域还含草/山背景） |
| D8 | **Joe 摊屋顶**：参考是灰蓝镀锌铁皮 + 锈斑/锈边（肋距 ~0.09 m），port 主片是整块橙棕（tint 0.115,0.055,0.032），肋距 0.185 m 在 2560 下读成宽条 | `joes` 裁图；`stall roof` ref 0.423,0.417,0.296 / before 0.344,0.380,0.249 | ✅ 三片改灰蓝/微锈 tint；`twStall` 时肋距 34→70 rad/m（§2.2）→ **0.437,0.405,0.296** |
| D9 | **夜景**：大屋窗光/before 已基本对位（Wave11 真 vdata `lit`）；残余是门廊铁皮顶反射夜空偏亮（ref 0.02/0.02/0.04 vs port 0.09/0.15/0.25） | `compare-night-big.png` | ⚠️ 未做 night hack（village2.md 已列）；night RMSE 仍改善（§3.4） |
| D10 | **Joe 摊主 NPC**：ref 柜台后有人（蓝衬衫+帽），port 无；`reference/src/game/Vendor.js` 是程序化人物+可选 skinned GLB，port 无对应 mesh | `ref-joes.png` vs `a3-joes.png` | ❌ 未做（风险高/无资产），列残余 |

---

## 2. 实现（文件:行号）

### 2.1 `village.frag` 材质（阴影/漆面/屋顶/茅草）

- **局部遮蔽**（`village.frag:154-162,186-188`）：`vlgShade` 里用已有的 `sh = sampleShadow(...)`（sun 阴影）与 `ndl`，定义
  `occl = (1-|N.z|垂直度) × smoothstep(0.10,0.24,ndl) × (1-smoothstep(0.15,0.60,sh))`：**朝太阳但被阴影遮住的竖直面**（门廊后墙、深檐下墙、摊内）才生效；`bounce × mix(1,0.10,occl)`、sky `× mix(1,0.82,occl)`、spec `× mix(1,0.7,occl)`。开敞背阳墙（S3 侧墙 ndl=0）、受光墙（C 墙 sh 0.73）、坡地/屋面（|N.z| 大）不受影响——不改共享光照，beach/pier/aerial 无回归（§3.1）。
- **亮漆/奶油田园墙**（`:298-321`）：新增 `chroma` 与 `bright = smoothstep(0.55,0.85,lum) × (1-smoothstep(0.28,0.42,chroma))`（只认低彩度亮漆 → cream/white，不误伤 turquoise/teal 中排屋）。`chalk` 在亮漆时切回参考中性 chalk `aTint*0.64+(0.27,0.265,0.25)`（黄墙等饱和中调保留保色相 chalk）；`fade` 0.36→0.5（亮漆）；`paintCol *= 1+0.36*bright*mLap`（只提 lap 墙 pattern 1：C/I/L；白饰板 pattern 0、山墙 pattern 2 不动 —— trim 仍 0.76 vs ref 0.74，未被拉亮）。黄墙 `yel` 色相识别后 `g×0.925, b×0.935`。
- **水箱/屋顶**（`:463-500`）：`cyl = 1-smoothstep(0.30,0.60,|N.z|)`；檐口带 `1.25→0.55 m`（cyl）、`replaced`/宏观锈斑 `×(1-0.9cyl)`、`rust×= (1-0.55cyl)`、板缝线 `×(1-cyl)`；`galvCol = mix(暖银灰 0.54,0.53,0.48, 0.35,0.36,0.37, cyl)`、`metal ×mix(1,0.72,cyl)`、`rough + cyl*0.18`；rust 高端提暖 `(0.64,0.29,0.10)`（C 屋面/檐口略提亮）。
- **茅草**（`:538`）：`col *= vec3(1.13,0.92,0.80)` 暖调（S3 顶 R/B 对位）。
- 其余（VDA1 反照率/板缝/雨痕/玻璃/窗帘/Lit 位）沿 Wave11 不动。

### 2.2 Joe 摊（`wood.frag` + `prop.frag` + `props.inc`/`props_scene.inc`）

- `wood.frag:14` 新 `uniform float twStall;`（默认 0 = pier/boardwalk/beach 原样；**gated**，twStall=0 时所有 mix 系数为 1/0，数学上与改前一致）。`:86-96` stall 局部遮蔽：`occ = sideV*twStall*max(1-smoothstep(0.02,0.12,ndl), smoothstep(0.08,0.24,ndl)*(1-smoothstep(0.15,0.60,sh)))`；`ambient × mix(1,0.58,occ)`、`bounce × mix(1,0.14,occ)`。counter 正面（ndl≈0）→ 0.134；背墙（ndl 高但被顶棚遮）也压暗；右/左侧墙（掠射 ndl≈0.24、受光）不动。
- `wood.frag:73` 瓦楞肋距 `34→70 rad/m`（只 `twStall`）。
- `props.inc:942-944` `buildFishStand` geode 上加 `twStall=1.0` uniform。
- `props_scene.inc:154-160` 摊顶三片改灰蓝/微锈 tint（0.160,0.153,0.145 / i==2 0.150,0.115,0.095）。
- `prop.frag:46-59` 招牌/粉笔板/表盘 atlas 改 `textureLod(signAtlas, vUv.xy, 0.0)`（对齐参考零梯度）；letter 加参考的 `mix(0.82,1.0,twNoise(uv*400))`；`paint.rgb * 0.86`（原 0.82）。**pier 的 scanned props 走 `vUv.z < 0.5` 分支，不受影响**（§3.1 pier 变化来自 shore3 的 ocean/terrain，§4）。

### 2.3 广场补齐（参考里有、bake 丢掉的高可见度内容）

- **市场摊**（`village.inc:319-569` `twVlgX`，`:712-720` 挂进 village group）：按 `Buildings.js:1174` 尺寸重建：3.4×2.4 m、4 柱（g−0.4..g+2.55，Ø7 边）、2 根顶拉杆、**四坡茅草顶**（XE=2.2/ZE=1.7/XR=0.5，ye=g+2.63、yR=g+3.84，u=上坡/ v=沿檐 米制 UV → 真实 thatch 材质 mat 3，vdata age 0.5/0.7）、脊卷、4 块柜台板 + 4 腿 + **青色前板**（0x5aa7a0, paint 0.55, T&G 3, weather 0.7）、3 个鱼盆（2 冰 1 蕉叶，各 4 条鱼）。位置/朝向走参考的 `ref(x=40.2,z=-113.2,yaw=0.05)` → port 变换（x_p=−x_ref,y_p=z_ref,z_p=y_ref）。462 tris，1 新 draw；**同一 group StateSet → 与屋群同材质/光照/fog**。
- **长椅 ×2**（`props_scene.inc:522-573`，`Village.js:248/250`）：蓝 0x4f8fa0 @ (36.2,−108.2,yaw 0.9)、橙粉 0xb05a45 @ (45.8,−108.6,yaw −0.85)，len 1.6，参考 3 座板 + 4 腿 + 横撑 + 斜靠背撑 + 2 背板；位置映射 `x_p=−(x+lx·cos+lz·sin)`、`y_p=z−lx·sin+lz·cos`、port yaw=ry+π。
- **灯柱**（`:562-566`）：`twProp::lampPost(B, ground(44.3,−106.2), −2.4, 3.3)`（参考 armYaw −2.4；`local_lights.inc:140-146` 的广场暖光早已在该位置）。
- **木桶 ×2**（`:568-577`）@ (37.4,−115.6)/(38.1,−116.1)。
- **围栏 4 段**（`:575-650`，`Village.js:410-413`）：白尖桩 [5.2,−101.5]→[5.6,−108.5]→[9,−111.2]；木栏 [21.5,−124]→[23.6,−131.5]→[22.8,−135.5]；奶油尖桩 [70,−102.5]→[72.5,−106]；木栏 [86.5,−150]→[87.8,−158.5]。柱 2 m 一根、双横档、尖桩 14 cm（高 0.9–0.95）、参考朝向/颜色。改后 `a6-fence2.png`：A 屋左侧白栏已出现在 ref 对应位置（约 500..552, 538..556）。

### 2.4 未做 / 边界

- 摊主 NPC（D10）、夜景门廊顶反光（D9）、黄墙/B 通道残余、S3 茅草 B 残余（R3）。
- 未重 bake 贴图（`assets/village` 14 图原样，`bake_village_maps.mjs` 未动）。
- 未改 `colliders.inc`（120/74 由碰撞表决定；新几何与现有 collider 对位）。
- 未改 `tidewater_main.cpp`/`tunables.inc`/`village.vert`/`props_detail.inc`；新几何全部走已有 builder/StateSet。

---

## 3. 验证

### 3.1 2560×1267 默认对拍（`compare.mjs` vs `tmp/refstills/ref-*.bgra`）

**exe A = 08:05:25 / 3,360,768 B / `E020284B…`（本任务 build；矩阵 `tmp/m2/village4/final/`）**

| 机位 | Wave11 | after（08:05:25） | ΔRMSE | ΔSSIM | 判定（±0.2 / ±0.004） |
|---|---|---|---|---|---|
| **village** | 32.77 / 0.4455 | **31.49 / 0.4486** | **−1.28** | **+0.0031** | ✅ 目标（≤32.5 / ≥0.4465） |
| night-village | 16.48 / 0.6372 | **16.405 / 0.6371** | −0.08 | −0.0001 | ✅ RMSE 改善；SSIM 持平（另次 0.6378） |
| pier | 29.32 / 0.5054 | 28.99 / 0.5026 | −0.33 | −0.0028 | ✅ 在容差内（且 RMSE 更好；受 shore3 影响） |
| beach | 22.43 / 0.8066 | 22.16 / 0.8082 | −0.27 | +0.0016 | ✅ 更好（shore3 修复已进） |
| palms | 33.58 / 0.6477 | 32.76 / 0.6478 | −0.83 | +0.0001 | ✅ 更好（veg4） |
| aerial | 28.80 / 0.4162 | 27.19 / 0.4185 | −1.61 | +0.0023 | ✅ 更好（veg4 + 广场补回） |
| boatHelm | 31.87 / 0.5242 | 31.78 / 0.5241 | −0.09 | −0.0001 | ✅ 在容差内（受 shore3 影响） |

**exe B = 08:08:48 / 3,360,768 B / `23BF9448…`（他人 rebuild；矩阵 `tmp/m2/village4/final2/`）**：village 31.58/0.4484、night-village 16.403/0.63762、pier 29.40/0.5032、beach 22.54/0.8034、palms 32.82/0.6476、aerial 27.07/0.4179、boatHelm 31.79/0.5241 —— 全部在 Wave11 容差内（beach/pier 的波动来自 shore3 仍在改的 ocean/terrain；boatHelm 同）。

**exe C = 08:11:40 / 3,360,768 B / `885F19C7…`（最新 rebuild；矩阵 `tmp/m2/village4/final3/`，全套同 exe）**：village **31.58 / 0.4484**（与 08:08 逐像素相同：`village 08:08 vs 08:11 mean abs diff 0.00`，说明我的内容已稳定）；night-village **16.403 / 0.63762**；pier 29.18 / 0.5023（−0.14 RMSE / −0.0030 SSIM，在容差内）；beach **19.73 / 0.8087**（shore3 持续改善）；palms 32.86 / 0.6476；aerial 27.70 / 0.4191；**boatHelm 31.96 / 0.5093** —— RMSE +0.09 在 ±0.2 内，但 **SSIM 0.5242→0.5093（−0.015）超出 ±0.004**：`boatHelm 08:08→08:11` 画面 mean abs diff 16.35、集中在 mid（水面 29.6），是 shore3 这一轮 ocean/水面的改动（village 画面 0.00 变化；本任务不涉及 boat/water）。**已同步给 shore3/lead，需其在集成前复核 boatHelm**。

**exe D = 08:17:01 / 3,360,256 B / `435910A6…`（最新 rebuild，`final4/` 只复测 village + night-village）**：village **31.577 / 0.4484**、night-village **16.403 / 0.6376**（与 08:11 一致 → 本任务内容稳定）；colliders 120/74；fps village 61.34 / 94.59、night 58.94 / 89.60（并发负载）；日志无 FAILED/error。pier/beach/boatHelm 随 shore3 收尾会继续变，需 lead 最终矩阵确认（尤其 boatHelm 的 SSIM 已提示 shore3）。

> `pier/beach` 的差异确认不是本任务：diff `tmp/m2/qa/wave11/{pier,beach}.png` 的 top 差异块落在水面/浪带（pier: (128..256, 256..320)，beach: y≈700 岸线），不在 pier 木构/沙滩道具；`wood.frag` 在 `twStall=0` 时数学等价、`prop.frag` 的 `textureLod` 只在 `vUv.z>0.5`（签/粉笔/表盘）分支，pier 的 scanned props `z=0`。
> `village` 两次实测 31.49–31.58（SSIM 0.4484–0.4486）；run-to-run 天空/云与植被渲染有 ±0.08 RMSE / ±0.0008 SSIM 噪声（见 §4）。

### 3.2 分区 RMSE（ref vs before=wave11 vs after=A6 08:05）

| 区域（2560 坐标） | before | after | Δ | % |
|---|---|---|---|---|
| 全帧 | 32.77 | **31.49** | −1.28 | −3.9% |
| 建筑带 y 360..760 | 38.98 | **37.42** | −1.56 | −4.0% |
| 大屋 C (1500..1920,360..660) | 33.97 | **31.58** | **−2.40** | −7.1% |
| C 墙带 (1550..1760,480..505) | 28.56 | **20.43** | **−8.13** | −28.5% |
| C 门廊 (1580..1750,530..560) | 25.04 | **18.97** | **−6.07** | −24.2% |
| 水箱 (1780..1830,490..560) | 29.14 | **27.17** | −1.96 | −6.7% |
| 左黄屋 S3 (30..510,560..890) | 25.32 | 25.24 | −0.08 | −0.3% |
| Joe 摊 (660..1040,660..900) | 45.87 | 45.71 | −0.16 | −0.3% |
| 广场/市场摊 (1040..1320,460..580) | 49.46 | **42.15** | **−7.31** | −14.8% |
| 中排屋 (560..1250,430..640) | 44.22 | 41.60 | −2.62 | −5.9%（含 veg） |
| 右排屋 (1800..2560,430..650) | 37.23 | 36.17 | −1.07 | −2.9% |

> Joe 摊区域 RMSE 只 −0.16，是因为区域里 counter 正面/背墙的改善（patch 0.206→0.134）被摊主缺失、招牌/顶棚/扫描道具等主导误差摊薄；counter 所在小块的 RMSE 单独看明显下降（见 §3.3）。
> 中排/右排/广场含 veg4 的 canopy/palm 改动与 shore3 的地形/水面，不能全归本任务；纯本任务归因见 §4。

### 3.3 关键 patch（2560 均值，ref | before | after）

| patch | ref | before (Wave11) | after (08:05) |
|---|---|---|---|
| C 受光奶油墙 (1640..1680,488..500) | 0.786,0.737,0.630 | 0.706,0.649,0.540 | **0.759,0.706,0.604** |
| C 墙顶 (1700..1720,436..442) | 0.818,0.768,0.658 | 0.719,0.662,0.553 | **0.768,0.715,0.612** |
| C 门廊 interior (1600..1700,538..556) | 0.312,0.343,0.350 | 0.421,0.416,0.399 | **0.321,0.327,0.328** |
| C 屋面 (1560..1700,455..475) | 0.440,0.464,0.467 | 0.410,0.436,0.454 | 0.418,0.442,0.460 |
| C 白饰板 (1600..1720,528..533) | 0.738,0.667,0.587 | 0.760,0.699,0.636 | 0.766,0.706,0.645（未被拉亮） |
| 左黄墙 (90..150,660..730) | 0.445,0.359,0.215 | 0.445,0.388,0.244 | 0.444,0.371,0.236 |
| 左黄屋茅草顶 (100..250,600..640) | 0.384,0.340,0.268 | 0.361,0.355,0.304 | 0.361,0.344,0.299 |
| Joe counter 正面 (790..890,790..820) | 0.132,0.110,0.097 | 0.206,0.188,0.159 | **0.134,0.128,0.111** |
| Joe 左侧墙 (700..740,760..830) | 0.396,0.288,0.204 | 0.383,0.306,0.209 | 0.363,0.288,0.194 |
| 水箱暗面 (1808..1818,525..545) | 0.124,0.141,0.153 | 0.213,0.167,0.135 | 0.183,0.206,0.239（残余 R3） |
| 市场摊顶 (1170..1250,490..510) | 0.423,0.417,0.296 | 0.344,0.380,0.249 | **0.437,0.405,0.296** |
| 蓝长椅 (1085..1110,540..555) | 0.434,0.420,0.228 | 0.490,0.499,0.276 | 0.489,0.499,0.277（位置对位，略亮） |

Joe 招牌（785..895,668..692）：亮 10% 像素 ref 0.85,0.80,0.70 / before ≈0.66,0.62,0.52 / after 0.81,0.77,0.68；P50 ref 0.17 / after 0.22（字迹从"绿糊"恢复可读，底色略亮）。

### 3.4 night-village

- 08:05:25 exe：**RMSE 16.405 / SSIM 0.6371**（Wave11 16.484 / 0.63725）；08:08:48 exe：**16.403 / 0.63762**；更早 07:57 exe：16.402 / 0.63775。RMSE 稳定改善 ~0.08；SSIM 在 0.6371–0.6378 抖动（±0.0006，run-to-run），与基线 0.6372 持平。目标（RMSE ≤16.48 / SSIM ≥0.6372）**RMSE 达成；SSIM 持平（噪声级）**。
- 窗光/lit 位沿用 Wave11 真 vdata（大屋 3 窗对位）；夜景裁图 `crops/compare-night-big.png`：after 与 before 基本一致，新增的广场摊/灯柱不在该裁图内；灯柱的暖光在 `local_lights.inc` 原本就有，新增灯体 mesh 使夜里能看见光源本体。
- 未做 night hack（门廊铁皮顶反射夜空偏亮 0.09/0.15/0.25 vs 0.02/0.02/0.04，已知残余 D9；`village2.md` 已记录，避免破坏白天屋顶）。

### 3.5 960×540 确定性（`det-a` / `det-b`，beach 默认）

- 08:08:48 exe：两次**逐字节一致**：`.bmp_0.bmp` sha256 **`29A6F915BF8011AF…`**、`.png` **`A30D9CC98618089B…`**（完整 hash 见 `tmp/m2/village4/final2/matrix.json`）。
- 08:05:25 exe：`E77403C44AD456EA…`（×2 一致）。
- 与 Wave11 960 基线（`5161CC56…`）不同：因 shore3 改了 ocean/terrain/water_query（beach 机位含水面/岸线），属预期；**两次一致**满足确定性。`village` 的 960 未单测（矩阵 2560；village 的帧间确定性与 beach 同渲染路径；village 有云/植被时间项，按 2560 复测波动 ±0.08）。

### 3.6 fps（2560×1267，默认，122 帧 avg / 末尾 EMA；受并发负载影响）

| 机位 | Wave11 | 08:05:25 | 08:08:48 | 判定 |
|---|---|---|---|---|
| village | 63.5 / 97.6（另 63.08/99.09） | **62.38 / 97.94** | 61.39 / 97.64 | 未塌（EMA 97.6–97.9） |
| night-village | 59.8 / 92.0 | 58.85 / 89.82 | 58.45 / 89.44 | 未塌（并发负载） |
| pier | 64.7 / 100.0 | 63.48 / 98.57 | 63.41 / 99.66 | 未塌 |
| beach | 60.0 / 101 | 64.05 / 98.44 | 64.97 / 99.66 | 未塌 |
| palms | — | 65.48 / 104.8 | 64.47 / 106.3 | 未塌 |
| aerial | 53.5 / 74.6 | 53.61 / 75.72 | 52.25 / 75.45 | 未塌 |
| boatHelm | 63.3 / 97.3 | 62.58 / 99.92 | 60.91 / 98.66 | 未塌 |

### 3.7 `TW_PROF=1` village（2560）

- 08:05:25：`osg-render=12.22`（含摊+椅+灯+桶，未含围栏）vs Wave11 12.32 → 无回归；08:08:48：`osg-render=12.61`，08:11:40：`osg-render=12.74`（两次含 +3.1k tris；同时段 shore3 的 ocean/terrain/water_query 也在改、并发负载波动；`fft 1.63–1.65` vs Wave11 1.53 即 shore3 的 ocean）。结论：**本任务新增成本在噪声内（≲0.3 ms）**，draw +1；`pre/atmo/shadow/exposure/post` 均与 Wave11 同量级（pre 0.04、atmo 0.56、shadow 0.27、exposure 0.011、post 0.008）。另 08:05 的 23.21 是并发 agent 同跑时的抖动，不复现。

### 3.8 日志 / 几何 / collider

- `village: 7 chunks, 127185 vertices, 75073 triangles (8532164 bytes), material=PBR maps`；`village vdata: reference data for 107121 vertices, palette heuristic fallback for 0`；`village maps loaded: 14/14`；`colliders: 120 boxes, 74 cylinders`（日志 `tmp/m2/village4/final/village.log`）。新增 `village_market_stall` geode 未计入 `7 chunks` 统计（统计只算 TWV1 chunks），实际多 1 draw / 462 tris。
- 缓存未重建（mtime 06:54 / sha256 `A47612F7…`）→ TWV1+VDA1 与 Wave11 相同，`village_check` PASS 结论沿用（未改 `gen/tw_gen_village.h`、未动 oracle）。
- 无 crash、无 `glLinkProgram FAILED`、无 shader 编译错误（`final*/village.log` 均无 FAILED/error C；仅 `osgPlugins` 的既有提示）。

---

## 4. A/B 归因（区分本任务 / veg4 / shore3）

1. **纯本任务 shader A/B（最干净）**：旧 exe（07:02:07，Wave11 全部代码）+ 只同步本任务 `village.frag`/`prop.frag`/`wood.frag`（twStall 未用=0）→ **A1 = 31.918 / 0.4488**；Wave11 = 32.77 / 0.4455 → **−0.85 RMSE / +0.0033 SSIM**，全是本任务 shader 的贡献（C 墙 + 门廊遮蔽 + 水箱 + 招牌）。A1 期间 `prop.frag` 的 `textureLod` 已生效；`wood.frag` 的 stall 路径因旧 exe 未设 `twStall` 未生效（A3 起生效）。
2. **本任务 C++（摊/椅/灯/桶/围栏/摊顶 tint）**：旧 exe 无法测；对比 A3（07:57 exe，已含摊/椅/灯/桶，无围栏）31.494/0.4470 → A6（08:05 exe，+围栏 + bench 尺寸修正 + 摊顶）31.490/0.4486；plaza 区域 49.46→42.15（−7.31）里也含 veg4 的棕榈/植被变化（原 port 的大棕榈树干恰在摊前）。**摊/椅/灯/桶/围栏本身位置按参考，区域误差明显下降**。
3. **veg4**：canopy/palm 改动影响 village 的中排/右排/山坡/天地（A1→A3 的 SSIM −0.0018 主要来自植被与我的摊同时进入；纯 shader A1 的 SSIM 0.4488 高于 A3）。本任务未改 `canopy*`/`palm*`/`vegetation.inc`。
4. **shore3**：`ocean/terrain/shaderlib/water_query` 改动使 pier/beach/boatHelm 与 960 hash 变化；A1 的旧 exe 不含这些。`shaderlib.inc` 仅加了 `twOceanTime`（ocean 相位），对所有材质是新增 uniform，不改变 village 亮度方程；`terrain.frag` 为岸线/山坡，影响 village 山坡背景（中排/右排）。
5. 结论：**village 的 32.77→31.49–31.58 中，−0.85 可干净归因本任务 shader；其余（−0.4 左右）来自本任务 C++ 广场补齐 + veg4/shore3 的集成改动**；night-village/RMSE、pier/beach 的最终值以 lead 集成 exe 为准。

---

## 5. 截图 / 证据

- 全帧：`tmp/m2/village4/final/village.png`（after 08:05）；`tmp/m2/qa/wave11/village.png`（before）；`tmp/refstills/ref-village.png`（ref）；`final2/`、`final3/` 为 08:08/08:11 exe 复测。
- 三联裁图（ref | before | after）：`tmp/m2/village4/crops/compare-{bigC,joes,plaza,lefthut,midrow,rightrow,night-big}.png`；中间态：`a3-{bigC,joes,tank}.png`、`a6-fenceA.png`、`a6-fence2.png`；夜景 `compare-night-big.png`。
- 逐机位 before/after：`tmp/m2/qa/wave11/*.png` vs `tmp/m2/village4/final*/{village,night-village,pier,beach,palms,aerial,boatHelm}.png`；指标 `tmp/m2/village4/final*/cmp-*.json`、`matrix.json`。
- 调试中间产物：`tmp/m2/village4/{dbg-sh,dbg-probe,dbg-terms,dbg-terms3,dbg-albedo}.png`（阴影/探针/光照分解/反照率，均为分析用，未入库/未进报告结论）。

---

## 6. 未完成 / 风险

- **R1（残余）门廊内仍略暖**：0.321,0.327,0.328 vs ref 0.312,0.343,0.350（G −0.016/B −0.022）；继续压 bounce 会连带动 door/rail，收益小，保留。
- **R2（残余）C 墙 −0.03**：0.759 vs 0.786（墙顶 0.768 vs 0.818）；C 正面在 port 被树影盖 ~27%（`sh≈0.73`，ref 该处全受光），本质是植被/树影位置（veg4 范围）；本轮只提亮 lap 漆面，未改阴影逻辑（避免把 ref 的棕榈影也抹掉，且 0.36 提亮已接近 albedo 上限，再高会过曝白饰板/山墙）。
- **R3**：水箱暗面仍偏亮（0.183,0.206,0.239 vs 0.124,0.141,0.153）——圆柱金属对天空的反射（env spec）在 port 的夜空/环境 SH 下偏强；S3 茅草顶 B +0.03、黄墙 G/B +0.01/+0.02。
- **R4**：Joe 摊主 NPC 缺失（ref 有）；摊的鱼盘/冰/扫描道具与 ref 细节仍有差；摊区 RMSE 45.7（被 NPC 与道具主导）。
- **R5**：围栏在 2560 约 15–20 px 高，白尖桩与浅色草/沙背景对比低（`a6-fence2.png`），只算"有且对位"；ref 的白栏更醒目（可能受阴影/背景影响）。
- **R6**：并发 exe 多次变化（08:05:25→08:08:48→08:11:40），`pier/beach/boatHelm` 的最终数值依赖 shore3 收尾；`night-village` SSIM 在 0.6371–0.6378 间抖动（±0.0006），目标 ≥0.6372 处于噪声边界（RMSE 稳定 ≤16.41）。
- **R7**：未改 `village.frag` 的 fallback 分支（无 maps 时）与 `vlgMaps=0` 路径；新增摊几何在 fallback 下按 mat 3 → old wood look，可接受。
- **R8**：`props.inc`/`props_scene.inc` 为共享文件（pier/beach），本任务只加 `twStall` 权限与广场新增代码；pier 的 wood/prop 像素理论上不变（08:05→08:08 pier 变化来自 shore3；建议 lead 最终集成后与 wave11 再 A/B 一次 pier 木构区域确认）。

---

## 7. 文件清单（本任务）

| 文件 | 改动 |
|---|---|
| `osgverse/assets/shaders/tidewater/village.frag` | +69 行：局部遮蔽；亮漆/chalk/黄墙；屋顶圆柱水箱；茅草暖调 |
| `osgverse/assets/shaders/tidewater/wood.frag` | +22 行：`twStall`（默认 0）；stall 遮蔽；肋距 |
| `osgverse/assets/shaders/tidewater/prop.frag` | +11 行：sign atlas `textureLod(0)`；letter noise/0.86 |
| `osgverse/applications/tidewater_demo/village.inc` | +262 行：`twVlgX` 市场摊（462 tris，1 draw） |
| `osgverse/applications/tidewater_demo/props_scene.inc` | +~115 行：摊顶 tint；长椅×2、灯柱、木桶×2、围栏 4 段（~1,600 tris，0 新 draw） |
| `osgverse/applications/tidewater_demo/props.inc` | +5 行：`twStall=1` uniform on FishStand geode |
