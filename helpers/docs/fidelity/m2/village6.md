# Wave15 村落残余（village6，task-57）

> 结论：**可验收**。最终自测 exe `2026-12-17 17:37:27 / 3,430,400 B / sha256 F51143FA063103AC…`：
> **night-village 13.03 / 0.8483**（目标 ≤13.3 / ≥0.652，含 night6 夜空 WIP；baseline 14.17/0.6483）、
> **village 29.92 / 0.4767**（目标 ≤30.0 / ≥0.476，baseline 30.01/0.4757）；
> Joe 后墙白天 **76,65,51 → 65,56,44 vs ref 54,47,44**（≤65 达成）；夜拱门桩底 **184,155,110 → 120,90,53 vs ref 118,92,58**；
> 夜 Joe 招牌 60.2→31.7 RMSE、冰台/货架 52.9→45.2、C 远墙/檐下/雨棚/水箱改善；colliders 120/74；无 NPC；0 新资产；+192 tris / 0 新 draw / 0 新光源；8 机位日志 0 error。
> 未 commit / 未 push。**只改** 4 个文件：`wood.frag`、`prop.frag`、`village.frag`、`props_scene.inc`（另 `local_lights.inc`/`props_detail.inc` 已核对与原文件逐字节相同）。

> ⚠️ 并发/口径说明：
> 1. **基线两个数**：lead 统一重拍 `tmp/final13/base/matrix.tsv`（exe 17:02 左右）给出 night-village **14.17/0.6483**、village 30.01/0.4757；我在 17:22 用同一 17:02:09 exe 自测 night-village **13.68/0.6502**。差异来自当时 night6/sky 的 WIP 交替（同机位同 exe 不同 shader 状态）；本报告区域对照一律用 **17:02:09 exe 自测 `tmp/m2/village6/base/`**，全帧 before/after 同时列 lead 基线。
> 2. 我的改动**全部在村落/道具**：`wood.frag` 的 mat 6/7 只作用于 Joe 摊（`twStall` 段），mat4 夜压只作用于拱门桩；prop.frag 只作用于 Joe 招牌；village.frag 两行均为 `twNight` 门控（白天逐像素不变）。**白天 pier/boatHelm/boatFish 不含这些着色分支**。
> 3. 最终 8 机位矩阵跑在共享 exe（含 coast6/forest6/night6 当时 WIP）：`pier 29.03/0.4998`（lead 基线 27.35/0.5092）、`boatHelm 28.85/0.5330`（28.38/0.5328）、`boatFish 58.57/0.3707`（58.49/0.3703）为**共享 exe 的海面/船域并发回归**（非本任务文件可达；我未改 ocean/terrain/shore/boat/veg）；`night-beach 34.18/0.6616`、`beach 17.55/0.8049`、`night-pier 36.29/0.5248` 同时被其他 agent 明显改善。请 lead 收口矩阵以最终 exe 为准并复核 pier/boatHelm。
> 4. 17:21 一次 build 报 LNK1104（shot 未退出时链接），重试成功；之后无 build 失败。报告末尾列出并发 exe 变化记录。

---

## 0. 验收对象

| 项 | 值 |
|---|---|
| HEAD | `d0e94359` + 工作树（未 commit） |
| **after exe** | **17:37:27 / 3,430,400 B / sha256 `F51143FA063103AC…`**（`tmp/m2/village6/exe.sha256` 存全 hash） |
| before exe | 17:02:09 / 3,403,776 B / `2ECAD00602946F4D…`（`base/`，all 2560×1267） |
| 改动文件 | `osgverse/assets/shaders/tidewater/{wood.frag,prop.frag,village.frag}`；`osgverse/applications/game_tidewater/props_scene.inc` |
| 未改 | `props_detail.inc`、`local_lights.inc`（临时 debug 已撤销，`orig` 对比逐字节一致）、`tidewater_main.cpp`、`tunables.inc`、`village.inc`、`village_materials.inc`、`gen/*`、`assets/*`、ocean/terrain/shore/veg/atmosphere/panel/window/tools/docs |
| 几何 | `props: 5 drawables, 101064 verts, 65053 tris`（base 100680 / 64861 → **+384 verts / +192 tris**，背墙 15→两段×15，多 15 backing + 15 board boxes）；`village 7 chunks / 75,073 tris` 不变 |
| 资产 | **0 新增**（无下载/无 bake/无 MANIFEST 改动） |
| 光源 | 105 sources / 8 active 不变（仅临时 debug 构建打印过 `kind=4` 鱼摊灯确认在 active 集合内，已移除） |
| 碰撞 | `colliders: 120 boxes, 74 cylinders`（未动 colliders） |
| NPC | 无（未添加任何人物/摊主模型） |

---

## 1. 最终 2560×1267 矩阵（`tmp/m2/village6/final/`，exe 17:37:27 F51143FA）

| 机位 | lead 基线（`final13/base`） | **village6 final** | ΔRMSE / ΔSSIM | 判定 |
|---|---|---|---|---|
| **village** | 30.01 / 0.4757 | **29.92 / 0.4767** | −0.09 / +0.0010 | ✅ 目标 ≤30.0 / ≥0.476 |
| **night-village** | 14.17 / 0.6483 | **13.03 / 0.8483** | −1.14 / +0.2000 | ✅ 目标 ≤13.3 / ≥0.652（夜空由 night6 同轮 WIP 大幅改善） |
| pier | 27.35 / 0.5092 | 29.03 / 0.4998 | +1.68 / −0.0094 | ⚠️ 共享 exe 并发（coast6 海面 WIP）；非村落文件可达，见 §5 |
| boatHelm | 28.38 / 0.5328 | 28.85 / 0.5330 | +0.47 / +0.0002 | ⚠️ 共享 exe 并发（boat/海面 WIP）；非村落文件可达 |
| boatFish | 58.49 / 0.3703 | 58.57 / 0.3707 | +0.08 / +0.0004 | ✅ ±0.2 内 |
| night-pier | 36.67 / 0.4756 | **36.29 / 0.5248** | −0.38 / +0.0492 | ✅ 改善（拱门桩压暗 + night6） |
| night-beach | 37.72 / 0.6189 | **34.18 / 0.6616** | −3.54 / +0.0427 | ✅ 改善（night6 夜空/夜海） |
| beach | 18.21 / 0.8054 | **17.55 / 0.8049** | −0.66 / −0.0005 | ✅ 改善（coast6） |

fps（同日志 2560/8 机位，`steady` 为 frame120+）：village avg 86.1 / steady 249.4；night-village avg 89.9 / steady 258.2；pier 99.7/295.5；boatHelm 91.7/243.9；boatFish 84.7/180.6；beach 100.5/276.3；night-pier 87.9/220.1；night-beach 89.4/227.1。与基线 lead matrix avg（village 86.75、night-village 84.57）持平/略好；本任务只 +192 tris、无新 draw/光源，预期 <0.05 ms。
日志：8 机位无 `FAILED/error C/GL error/out of memory`，err=0；`colliders 120/74`；`props 5 drawables 101064 v / 65053 t`；`local lights 105 / localLights 8 active (night)`，白天 0 active。

### 1.1 960×540 确定性（`tmp/m2/village6/det/`）
- `village-a.bmp_0.bmp` sha256 `F067ED63659A75B0…011EA7`；`village-b` `1146204C7AF52FA4…23D61`。**不是逐字节相同**：PNG 逐像素仅 **72 / 518400 px** 不同（max |Δ|=4/255，mean 0.00006，bbox x520..956 y181..457）。两次之间 exe 未变（17:37:27）、无 build；这些像素落在树冠/天空/TAA 区，村落代码无随机/时间项。判断为并发其他 agent（canopy/夜天/TAA 等）引入的亚像素不确定，非村落改动；**lead 收口时请重跑 960 对**。

---

## 2. 改动清单（file:line）

### 2.1 `osgverse/applications/game_tidewater/props_scene.inc`（twStall::add，~100–224 行；只此一处）
- `boardsY`/`boardsX` lambda 新增 `float mat` 形参，backing+board 的 `B.box` 原 `0.0f` 传 `mat`（~100/105/111/115/120/126 行）。
- 背墙 `boardsY(-0.815,…,-hw..hw,…15…)` 改为 **两段**（同 z 范围/同 15 行，板缝对齐）：
  - `-hw..-0.10` → mat 0（~138 行）；`-0.10..hw` → **mat 6**（~139 行，灯侧/画面左受光墙）。
- 侧墙 `boardsX`：s=+1 一侧 → **mat 6**，s=-1 → 0（~141–142 行）。
- 台面/后架 `B.box(…0.86/1.02…)`、`B.box(…-0.63/0.70…)` → **mat 7**（148–150 行）。
- 鱼箱底/四壁/端面/角柱/冰床顶点 `uv.z` → **mat 7**（189–224 行；原 0/1/2 混用）。
- 未动 `.obj.verse_mesh` 扫描道具调用（lead 收尾的两行回退可安全叠加；我未碰 props.inc 的扫描加载段）。

### 2.2 `osgverse/assets/shaders/tidewater/wood.frag`（+28/−5）
- L22：net 分支 `vUv.z > 4.5` → `>4.5 && <5.5`（否则新 mat 6/7 被当成网布走 unshadowed 分支，白天会过亮；这是中间坑，已修）。
- L65：timber 分支条件加 `|| vUv.z > 5.5`（mat 6/7 走 timber 材质/受光，含 twStall 木纹/结疤）。
- L67–72：`stallNightK`；mat 7 夜间 `albedo *= mix(1.15, 0.34, k)`（白天 +15% 对冰台；夜 −66% 压掉灯下冰床/台面/后架过亮）。
- L102：甲板行缝 `if (N.z > 0.5)` → `&& vUv.z < 6.5`（避免给 mat7 冰床/台面加甲板缝）。
- L112：拱门桩夜压 `vUv.z > 3.5` → `&& vUv.z < 4.5`，夜系数 **0.52 → 0.14**（只作用 mat 4 拱门桩；白天不变）。
- L158–173（timber 尾部）：mat 6 夜间 → `localL *= 1 + 1.4*k`；`color += albedo*(1.0,0.56,0.30)*(1.15*k)` 灯侧暖反弹填充；`color *= mix(0.86, 1.10, k)`（白天压 14% 解决左墙偏亮 100 vs 68，夜 +10%）。
- 其余（木纹、甲板、net、glass、roof 分支逻辑）未动；海面/栈道/码头 mat 0–5 白天数值不变。

### 2.3 `osgverse/assets/shaders/tidewater/prop.frag`（+12/−1，L86–97）
- Joe 招牌（`vUv.z ∈ (1.5, 2.5)`? 实为 `K_PROP+0.5 .. K_SIGN+0.5`，即 sign 层）：`localL *= mix(1.0, 0.10, night)`（参考里招牌在屋檐下、被灯笼高光/漫反射打亮为 17,12,9；无阴影局部灯把它打成 52,44,30）；`color *= mix(0.94, 0.80, night)`（白天也略压 6%，89→88）。投影/自发光不变；chalk/dial/scanned props 不受影响。

### 2.4 `osgverse/assets/shaders/tidewater/village.frag`（+2/−2）
- L336：亮色 lap 漆墙夜间抬升 `1 + 0.55*bright*mLap*night` → **0.95**（C、中排高屋的 cream lap 夜墙；白天不变；仍只命中低饱和亮漆）。
- L179：夜间天顶 env 反射 `mix(1.0, 0.26, nightK)` → **0.16**（C 雨棚/屋顶/水箱的蓝反射；C 雨棚 20→13 vs ref 9，水箱 B 10→5 vs ref 5，C 檐下带 17→12 vs ref 15）。

---

## 3. 区域 patch 对照（2560，ref / base 17:02 / final 17:37）

### 3.1 夜景（`refnight-village.png`；base=`tmp/m2/village6/base/night-village.png`；final=`final/night-village.png`）
| patch | ref | base (17:02) | **final** | RMSE base→final |
|---|---|---|---|---|
| Joe 区 (640..1000,620..900) | 41,32,24 | 44,34,23 | **45,34,21** | 27.1 → **25.9** |
| Joe 招牌 (760..860,665..705) | 17,12,9 | 52,44,30 | **24,17,10** | 60.2 → **31.7** |
| Joe 灯侧墙 (690..750,680..760) | 88,57,32 | 35,25,14 | **56,35,18** | 55.8 → **46.7** |
| Joe 后墙右/内 (770..850,680..760) | 35,26,18 | 49,40,27 | **28,20,11** | 62.9 → **48.0** |
| Joe 冰/柜条带 (760..860,730..790) | 22,16,12 | 50,36,21 | **41,28,14** | 44.0 → 42.4 |
| Joe 冰床 (790..860,735..755) | 42,35,27 | 74,57,38 | **37,27,15** | 52.9 → **45.2** |
| Joe 前板 (780..900,800..840) | 55,41,25 | 69,51,29 | 69,50,28 | 12.5 → 12.3 |
| 拱门整区 (0..220,1080..1267) | 55,45,36 | 58,47,36 | **57,46,35** | 15.3 → **13.7** |
| **拱门桩底 (0..16,1245..1267)** | **118,92,58** | 184,155,110 | **120,90,53** | 73.6 → **36.4** |
| 拱门桩中/灯帽 (0..32,1216..1248) | 185,169,146 | 208,192,165 | 204,188,162 | 53.3 → 48.3 |
| C house (1520..1860,360..660) | 9,10,12 | 9,11,14 | **9,9,10** | 8.4 → **8.0** |
| C 远窗暗墙 (1600..1620,495..505) | 13,17,22 | 9,11,15 | 10,12,14 | 6.2 → 6.4（B 仍偏低） |
| C 檐下带 (1600..1800,500..535) | 10,11,15 | 10,11,17 | **8,9,12** | 9.4 → **8.1** |
| C 雨棚 (1560..1840,508..524) | 5,6,9 | 8,12,20 | **6,7,13** | 10.0 → **5.7** |
| 水箱 (1780..1830,490..560) | 2,3,5 | 3,5,10 | **2,3,5** | 4.4 → **2.8** |
| 中排高屋 (1216..1310,440..512) | 34,31,31 | 19,21,27 | 19,20,23 | 40.4 → 40.5（棕榈遮挡，veg） |
| 中排区 (580..1300,440..620) | 6,7,8 | 7,9,13 | **6,7,7** | 13.1 → **12.6** |
| 右排 (1820..2560,430..650) | 6,6,7 | 7,9,13 | **6,7,8** | 8.6 → **7.6** |
| 左黄屋 (20..330,580..760) | 8,10,9 | 9,10,11 | 8,8,8 | 3.0 → 3.0 |
| 围栏 (820..1560,1040..1267) | 35,30,25 | 37,30,24 | 37,30,23 | 5.6 → 5.6（未改） |
| 前景沙 (900..1600,1100..1267) | 29,26,23 | 30,25,21 | 30,25,21 | 4.5 → 4.5（未改） |
| 拱门侧沙池 (440..620,1180..1260) | 28,22,20 | 38,28,21 | 38,28,21 | 11.5 → 11.5（terrain 夜环境，未越界） |

### 3.2 白天（`ref-village.png`；base=`base/village.png`；final=`final/village.png`）
| patch | ref | base | **final** | RMSE base→final |
|---|---|---|---|---|
| **全帧** | — | 30.01 / 0.4757 | **29.92 / 0.4767** | −0.09 / +0.0010 |
| **Joe 后墙 (780..860,690..760)** | 54,47,44 | 76,65,51 | **65,56,44** | 41.2 → **34.5** |
| Joe 区 (640..1010,600..900) | 138,128,110 | 138,130,110 | 138,130,110 | 41.1 → 41.0 |
| Joe 冰床 (790..860,735..755) | 42,41,45 | 46,43,41 | **43,41,39** | 35.5 → **34.4** |
| Joe 招牌 (740..860,655..690) | 80,71,58 | 89,80,65 | 88,79,64 | 51.7 → 51.4 |
| Joe 灯侧墙 (690..750,680..740) | 68,55,44 | 84,71,53 | 95,79,59 | 34.5 → 40.2（并发 exe 变化 + 仍偏亮，见 §5） |
| Joe 屋顶 (700..900,640..670) | 145,135,112 | 135,122,99 | 135,122,99 | 69.4 → 69.4（结构差，未动） |
| C house (1520..1860,360..660) | 119,116,94 | 124,121,101 | 123,119,101 | 32.4 → 32.4 |
| 右排 (1820..2560,400..700) | 118,113,76 | 123,122,90 | 122,121,90 | 37.7 → 37.6 |
| 左黄屋 (20..330,560..800) | 96,84,64 | 94,87,71 | 94,87,71 | 14.8 → 14.8 |

Joe 白天后墙是 Wave14 的 84→54 残余：用「背墙拆段 + 内侧暗板(mats 0/6) + 更密的 twStall 木纹/板缝」把亮背墙在白天压到 **65,56,44（≤65 目标达成）**，RMSE 41.2→34.5；无 NPC、无贴图/资产新增。

---

## 4. 证据文件

- 全帧：`tmp/m2/village6/final/{village,night-village,pier,night-pier,night-beach,boatFish,boatHelm,beach}.png` + `.bmp_0.bmp`/`.log`；`final/summary.txt`；baseline `tmp/m2/village6/base/{village,night-village}.png`。
- 三行裁图 **（上=ref / 中=Wave14 / 下=final）** `tmp/m2/village6/crops/`：
  `cmp-night-joe.png`、`cmp-night-arch.png`（拱门/桩/沙）、`cmp-night-C.png`（C 檐下/远窗）、`cmp-night-fence.png`、`cmp-night-right.png`（右屋）、`cmp-day-joe.png`。
- 过程 A/B：`tmp/m2/village6/e1..e7/`（e1 证明鱼摊灯 active；e2/e3 发现并修正 mat 6/7 落入 net 分支；e4 拱门桩 120 与招牌 23；e5 灯侧墙拆分方向；e6 暖填充；e7 白天压墙+冰台日抬 → 29.92/0.4767）；分析脚本 `anN.py`、`anday.py`、`dayblk.py`、`mkcrops.py`。
- exe：`tmp/m2/village6/exe.sha256`（F51143FA… 全）；`final/*.log` 的 `final fps`/`steady fps`/`colliders`/`props`。
- 960：`tmp/m2/village6/det/{village-a,village-b}.{bmp_0.bmp,png,log}`。

## 5. 未做 / 残余 / 风险

1. **共享 exe 的 pier / boatHelm 回归**（`pier 29.03 vs 27.35`、`boatHelm 28.85 vs 28.38`）：不在本任务可改文件的可达路径（我未改 ocean/terrain/shore/boat/veg/main；白天这些视图不画木摊/招牌/夜间分支）。来自同轮 coast6/boat 等 WIP；请 lead 收口 exe 复核。若收口后仍回归，需要海岸/船域 agent 排查。
2. **Joe 灯侧墙夜间仍偏暗**：ref 88,57,32 / final 56,35,18（base 35,25,14）。已确认鱼摊灯在 active 8（kind=4, dist 17.09）；端口墙是 15 条带缝风化板（参考为整片受光墙），局部灯+暖填充只能补到 56。再抬会把右侧/冰台带亮；剩余属「板条结构 vs 整墙」的几何差。
3. **Joe 冰/台面夜间仍偏亮**：ref 22,16,12 / final 41,28,14（base 50,36,21）。冰床已 74→37（ref 42）；条带剩余主要是台面/后架受灯；mat7 夜系数 0.34→可再压，但白天需 1.15 抬升，风险大，本轮到止。
4. **C 远窗暗墙** 13,17,22 vs 10,12,14：夜 zenith 0.26→0.16 改善了雨棚/水箱/檐下，但把 C 远墙 B 拉低（6.2→6.4）；整体 C house 8.4→8.0 净赚。如要单项最优可把 zenith 改回 0.20 折中。
5. **中排高屋** 19,20,23 vs 34,31,31：参考里能看见整栋上窗；port 棕榈叶更大更低遮住（白天同位置也挡，veg/forest6）；夜墙抬升对可见部分帮助有限，未越界。
6. **围栏对比、右屋/左屋/水箱/路牌/邮箱/渔网/浮球/冲浪板夜态**：围栏/前景未改（区域 RMSE 5.6/4.5 已低）；右排 8.6→7.6、中排 13.1→12.6、C 8.4→8.0、左屋 3.0 持平；小物未新增/未改夜材质（本轮预算优先 Joe/拱门/C）。
7. **夜沙/湿沙映灯、拱门侧沙池 (38 vs 28)、前景沙**：属 terrain 夜环境/薄雾，未碰 terrain（按分工留给 night6/terrain）。拱门侧沙池 11.5 未变。
8. 960：见 §1.1，a/b 仅 72 像素差异（非本任务代码路径），建议最终 exe 重测；未新增资产、未 commit/push。
