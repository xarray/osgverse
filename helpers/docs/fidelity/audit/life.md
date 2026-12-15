# 生命与载具保真度审计（life & vehicles）— 鲸鱼 / 鱼群 / 礁石 / 鸟类 / 蟹 / 雪与浮尘 / 船与尾迹

审计对象：参考实现 `reference/`（Tidewater, dgreenheck/tidewater, MIT）与 C++/OSG 移植
`osgverse/applications/tidewater_demo/`。只读审计；本目录下所有 demo 运行都通过
`TW_ASSET_DIR` 指向 `tmp/audit/life/stage/` 的临时资产目录，未修改任何工程文件、未重建、未提交。

证据位置（本目录）：

| 文件 | 内容 |
|---|---|
| `whale.log` / `whale2.log` / `whale3.log` + `whale_state*.csv` | 3 次 demo 运行（鲸鱼首次端到端跑通），见 §1 |
| `whale2.png` | 鲸鱼出水 + 喷气柱（20 m，eye 3 m）|
| `whale_shot.png`, `whale3.png` | 水下的鲸背轮廓 / 喷气尾声 |
| `crop_boat.png` | 现船 2× 裁剪（尾舱 / 甲板杂物 / 轮舵室）|
| `reefview.png`, `under_fish.png`, `fishcam.png` | 现有水下珊瑚/鱼/水体（build/ Dec13）|
| `hero.png`, `d_pier.png`, `mb_boat.png` | 现有沙滩/码头/船（build/）|
| `ref_gull_rail.png` | 参考 hero 图码头栏杆上“停歇的海鸥”（裁剪证据）|
| `make_whale_assets.mjs` | 鲸鱼资产还原原型（rig 展平 + albedo 下采样 + height→normal），已验证可跑 |

---

## 0. 结论（先看这一段）

1. **鲸鱼（旗舰特性）在移植版里从未渲染过，不是“效果差”而是“完全没有”。** 287 份 `build/*.log`
   里 `whale rig file missing` 出现 187 次、`whale model:` 出现 **0** 次。缺的是 4 个资产文件
   （`assets/whale/` 整个目录）。好消息：参考的 `public/models/whale`（含 `humpback.bin` 3.3 MB、
   albedo/height PNG）今天已补进 `reference/public/`，我据此复刻了缺失的“rig 展平 + 贴图转换”工具，
   并在临时资产目录里**首次把鲸鱼跑起来**（模型、LOD、40 帧骨架、喷气、鲸尾泡沫都工作，见 `whale2.png`）。
   **修复工作量 S（0.5–1 天）**，是全部缺口里性价比最高的一项。

2. **鱼群少 63% 的个体 + 全部偏亮**：群表第一列写的是“行为名”而不是“模型名”，`fish.inc` 用它查
   模型表 → 11 个群/1258 尾被静默丢弃（900 尾饵球、300 尾浅滩幼鱼、36 尾码头鱼、22 尾鲸鱼护航鱼），
   日志同时打出 `generated ... 1996` 与 `Fish: ... 738`；另外提交的鱼 bake 存的是 **sRGB 颜色**而
   `fish.frag` 当线性 albedo 用（重烘焙后 575,125/3,870,004 B 不同，首顶点 0.7765→0.5647）。
   两项都是 **S（半天内，同一次重烘焙可一起修）**。

3. **礁石保真度的主要问题不是“画错”，而是“只烘了一个相机周围 70×70 m”**：静态 bake 只有
   10,040/83,601 个实例（12%），参考是任意相机按 45 m（水下）/35–110 m（水上）流式 LOD；
   并且移植版把礁石**整块隐藏在水面以上**。游开 30–40 m 就只剩空海床，从沙滩/船上完全看不到礁石和
   湾内岩礁。RUN.md §24 的“surface id 映射抄错”经复核是**标准答案工具**的 bug，移植版的映射
   （`gen/tw_gen_reef.h` 的 typeTable）反而与 `Reef.js` 的 TYPES 一致——不要按 §24 去“修”移植版。

4. **鸟类系统移植错了参考文件**：移植的是参考里没人 import 的孤儿文件 `world/Gulls.js`（18 只盘旋鸥），
   参考实际用的是 `world/wildlife/Birds.js`：15 海鸥（7 只停在码头栏杆/小屋/船上、4 只沙滩歇息、4 只盘旋）
   + 4 燕鸥 + 9 鹈鹕（编队贴浪、俯冲入水、2 只栖停）+ 5 军舰鸟 = **33 只 4 种**。
   参考 hero 图左侧栏杆上就停着一只海鸥（`ref_gull_rail.png`），移植版没有，这是“细节没复刻”里
   一眼能看出来的典型。**M（先做栖停海鸥 + 鹈鹕/燕鸥，2–3 天）**。

5. **船尾迹是已知简化**：参考 `WakeSim.js` 是 512² 线性自由面谱模拟（真实 Kelvin 尾迹、变水深/浅化破碎、
   障碍反射、曝气，驱动水面高度/法线/折射），移植版只有 256² 泡沫场 + 解析 Kelvin 臂贴片。
   船体几何/物理/喷溅是忠实的；船材质、玻璃/夜灯、甲板行走是缺口。**尾迹 L（1–2 周），其余 S/M**。

6. 其余：空气浮尘/盐雾/蚋群（AirMotes）完全缺失（S）；鸟类/蟹/岸鸟接触阴影（ShadowBlobs）缺失（S）；
   鲸鱼尾迹 slick、拍鳍水花、鲸影、鲸歌缺失（S/M）；鱼的行为模式（16 种）、鱼皮材质（鳞片/侧线/眼/
   虹彩）、跃水溅水、LOD 交叉淡入缺失（M）；海雪基本忠实（缺手电背散射）。

**#1 建议：先做“鲸鱼资产还原 + 鱼 bake 重烘焙（颜色空间 + 群表 name/model 合同）”，两项都是 S，
一次重烘焙即可让旗舰鲸鱼出现、鱼群从 738 恢复到 1996 尾并修正颜色。**

---

## 1. 方法与证据

- 代码对照：逐文件读参考 JS 与移植 `.inc`/`.glsl`，行号见 §2 表。
- 日志统计：`build/*.log` 共 287 份；`whale rig file missing` 187 行、`whale model:` 0 行；
  `Fish: 18 species, 51 groups, 738 individuals`（唯一值）；`reef generated from code` 14 次。
- demo 运行 3 次（全部用于验证鲸鱼还原；未并行运行；输出只在 `tmp/audit/life/` 与 `build/`）：
  - 临时资产 `tmp/audit/life/stage/`：`whale/` 由 `make_whale_assets.mjs` 生成（`humpback.bin` 原样拷贝，
    `twwhale_rig.txt` 由 `humpback.json` 展平，albedo 4096×2048→1024×512 RGBA8，height→normal+height/AO）；
    `reef/`、`boat/` 用 NTFS 硬链接指向 `build/verse/bin/gen_cache/`（不复制、不改动）。
  - 运行参数：`TW_ASSET_DIR=<stage>`、`TW_RES=960x540`、`TW_WHALE_SKIP=<s>`、`TW_WHALECAM="dist,az,height"`、
    `TW_WHALELOG=<csv>`，直接调用 `build/verse/bin/osgVerse_Tidewater.exe --shot ...`（不经 `run_tidewater.ps1`，
    因为脚本会覆盖 `TW_ASSET_DIR`）。
  - 日志：`whale model: 3469416 B, LOD tris 79870 / 11602 / 1734`、`whale rig: zHead 5.95 dz 0.40641 root frame 15`、
    `whale surfacing: 3 breaths, 18 keys`；`whale2.png` 里能看到喷气柱与出水背部。
  - 复现喷气瞬间的配方：`TW_WHALE_SKIP≈22.8`（单张 `--shot` 在第 120 帧抓图，即 skip+2.0 s，
    落在 24.2–25.6 s 的喷气窗口内），相机 `TW_WHALECAM="20,200,3.0"`。

**关于色彩管理的复核（lead 询问项）**：

- `reference/src/engine/math/Color.js:1-10,61-71` 表明 `new Color(hex)` 会把 sRGB **分段曲线**线性化。
  提交的 `gen/tw_gen_fish.h:459-465` 的 `hexToRgb` 却是 `byte/255`（注释写明“复刻 ColorManagement disabled 的 shim”），
  `build/ref/twfish.bin` 也来自 shim。`tmp/twfish_real.bin` 与提交 bake 逐字节比较：**575,125 / 3,870,004 B 不同**
  （占顶点色字节的 87%），首顶点颜色 `0.7765,0.7922,0.7373` → `0.5647,0.5906,0.5029`（恰为 sRGB→linear）。
- 移植侧：`fish.inc:491` 把顶点记录 `[6..8]` 原样写进 `osg_Color`，`fish.frag:39` 直接 `vColor.rgb * lit`
  当线性 albedo —— **没有任何 sRGB 转换**。所以当前 build 的鱼整体偏亮/发灰（约 1.4–1.9×），参考是线性 albedo。
  修法二选一：① 用真引擎重跑 `tools_gen_fish.mjs` 并重生成 `gen/tw_gen_fish.h`（同时修下面的群表 bug，
  推荐）；② 临时在 `fish.frag` 里对 `vColor.rgb` 做 `SRGBToLinear`（仅止血，头顶色仍会与参考有偏差）。
- 礁石：`reference/src/world/reef/ReefMaterials.js:60-77` 的 `reefUnpackColor` 本身就是 `pow(c, 2.2)`，
  `tools_gen_reef.mjs:181` 的 `hexLin` 也用 `pow(c,2.2)`，移植 `gen/tw_gen_reef.h:3140-3144` 同样 `pow 2.2`。
  **三者一致，礁石不受 ColorManagement 影响**（把 2.2 换成分段曲线反而会引入偏差；2.2 与曲线在 0.5 灰处差
  ~1.7%，暗部 <0.04 处差数倍，但礁石调色板基本在中间调）。Canopy 颜色差可忽略（lead 已测），且 canopy bake
  用 `new Color` 会受影响——但实测 ~1e-16，无需动作。

---

## 2. 缺口表

图例：影响 = P0（整个特性缺失/不渲染，用户必然看到）｜P1（明显可见、属于“细节没复刻”的主体）｜
P2（近看/特定时刻可见，或属于打磨）。工作量 S ≤1 天，M 2–5 天，L ≥1–2 周（单人，含验证）。

### A. 鲸鱼（humpback，flagship）

| # | 参考 | 移植 | 现象 / 影响 | 修法 | 量 |
|---|---|---|---|---|---|
| W1 | `world/marine/Whale.js:60-112`、`WhaleTextures.js:71-89`、`App.js:293-303` | `whale.inc:889-918`（`readRigFile` 必需）、`:1211-1251`（`load` 需 `twwhale_rig.txt`+`humpback.bin`）、`tidewater_main.cpp:2592-2599`；`assets/` 只有 `clouds/cloudshape64.raw` | **P0：鲸鱼完全不渲染**。`hide=0`；187/287 份日志“whale rig file missing”，0 份“whale model”。参考的 4 件资产：`humpback.bin` 3.3 MB、`twwhale_rig.txt`（由 `humpback.json` 展平，3.5 KB）、albedo/normal raw 各 2 MB。上游 `reference/public/models/whale/` 今天已补齐 | 放入 `assets/whale/`（4 文件；rig 展平 + albedo 下采样 + height→normal 的脚本已在本目录 `make_whale_assets.mjs` 验证），跑 `TW_WHALECAM` 验收 | **S** |
| W2 | `Whale.js:419-424`（height 位移 relief）、`:506-540`（三 tap bump，4096×2048 sRGB albedo + 12.9 MB height） | `whale.inc:12-14`（height 未采样）、`whale.frag:59-125`（1024×512 albedo + 近似 normal + cavity） | P2：近看皮肤缺海豚褶/结节/藤壶的真实起伏；正常贴图是二次推导，非参考 height 语义 | 随资产还原一起：直接采参考 height（顶点 relief 只 LOD0 需要）+ 复刻 `decode_height.py`；否则明确接受降级 | M |
| W3 | `Whale.js:95-96`（`castShadow=receiveShadow=true`） | `tidewater_main.cpp:2595-2596` 只进 `opaque`，不进 `casters` | P2：水面/甲板上没有鲸鱼投影（近距出水时很明显） | 把鲸鱼加进 caster 组（几何是 CPU 逐帧改的，需评估 shadow map 更新） | S |
| W4 | `ocean/WhaleWater.js:1-41`（foam+slick 融入海面材质，受光/反射）、`:110-117`（slick）、`App.js:298` | `whale.inc:23-26,1010-1097`（最多 6 个独立泡沫贴片 + `whalewake.frag`） | P2：鲸鱼尾迹不反光、不折射、不参与曝气；“fluke print”光滑尾迹未做（`whale.inc:1089-1096` 只补了一小块 foam） | 把 whale marks 接进海洋材质（foam/slick 通道），或至少给 slick 一个负值通道 + 高光响应 | M |
| W5 | `Whale.js:337-351`（拍鳍 4×SPRAY + 4×DROPLET） | `whale.inc:832,850` 定义并初始了 `prevSlaps`，**全文件再无使用**；`wakeMarks` 只处理 `breaches/splashes` | P2：拍鳍只有骨架动作、没有水花（文档注释说做了，实际没接） | 在 `wakeMarks` 加 `b.slaps != prevSlaps` 分支，按 `Whale.js:342-349` 发粒子 | S |
| W6 | `audio/SoundScape.js:81-108`（鲸歌/喷气/入水/尾鳍滴水，距离 <100 m） | `audio.inc:37-41`（只有 surf/wind/gulls 三层） | P2：鲸鱼完全没有声音；靠近时缺“存在感” | 接 `whale_song.ogg`/`whale_blow.ogg`（`reference/public/audio/` 已有），先做纯距离衰减也行 | S（最低版）|
| W7 | `Fish.js:78-82,407-408,658-664,1251-1370`（pilot 12/juvenile 6/remora 4 护航） | 无（见 F1/F3） | P1：鲸鱼周边没有护航鱼群，参考“a humpback with an escort of fish”是 README 明写的特性 | 同 F1 + 实现 `attachEscort/stepEscort/escortTarget`（依赖鲸鱼 pose，`Whale.toWorld` 已有 C++ 版 `toWorld`） | M |

### B. 鱼群（Fish）

| # | 参考 | 移植 | 现象 / 影响 | 修法 | 量 |
|---|---|---|---|---|---|
| F1 | `Fish.js:55-83`（行为表里 `model:` 与 `name:` 不同，如 `pilot→jack`）、`:407-408`（62 群） | `fish.inc:164-185`（第一列当模型名查 `twFishModelIndex`）、`gen/tw_gen_fish.h:2149-2167`（写 `sp.name`，没写 `sp.model`） | **P1：11 行/8 种行为、1258 尾被静默丢弃**：bait 900、fry 300、pierGrunt 14、pierSergeant 12、pierSnapper 10、pilot 12、juvenile 6、remora 4。日志 `generated ... 1996` vs `Fish: 51 groups, 738 individuals` | 群表增加 model 列（或 `fish.inc` 用行为→模型映射）；顺带实现 escort/remora | **S** |
| F2 | `engine/math/Color.js:61-71`、`FishMaterial.js:46,53-57`（线性肤色表）、`tools_gen_fish.mjs:35-37,168` | `gen/tw_gen_fish.h:459-465`（sRGB 字节）、`fish.inc:491`、`fish.frag:39`（无转换） | **P1：所有鱼的颜色空间错了**，当线性用 → 偏亮/去饱和；重烘焙差异 575,125/3,870,004 B，首顶点 0.7765→0.5647 | 用真引擎重跑 `tools_gen_fish.mjs` + 重生成 `tw_gen_fish.h`（`hexToRgb` 改精确 `SRGBToLinear`），或 shader 里转换止血 | **S** |
| F3 | `Fish.js:721-763`（mode 分发：bait/escort/remora/turtle）、`:733-741`（jack 追饵球、海龟上浮呼吸）、`:841-850`（mullet 跃水 + 溅水）、`:879-919`（mill/hover/pile/lurk/jack 环绕） | `fish.inc:247-352`（单一通用 boids：goal+boid+depth+flee；`mode` 读入但从未使用） | **P1：鱼群只有“悬浮游动”，没有饵球收拢/散开、没有跃水、没有海龟呼吸、没有码头群聚、没有鲸鱼护航**；礁石“活着”的感觉主要来自这些 | 按 mode 分支实现（先 bait ball、jumper+splash、turtle、pile）；参考逐段可搬 | M |
| F4 | `fish/FishMaterial.js:1-30,315-380`（程序化鳞片/侧线/鳃盖/眼/鳍条纹/虹彩/金属/半透明；LOD 淡入由 `bandFade`） | `fish.frag:17-41`（每顶点三色 counter-shading + Lambert + sheen） | P1/P2：近看鱼是“塑料色块”，参考是有鳞片高光、眼、鳍纹的鱼；鱼群密集时整体观感差距明显 | 把 `FishMaterial.surface` 的要点搬进 GLSL（至少 scales/lateral line/opercle/eye/fin 条纹 + 虹彩），或保留烘焙+按物种加 pattern | M–L |
| F5 | `Fish.js:41`（LOD_BAND 1.15）、`:1519-1525`（交叉淡入） | `fish.inc:388-389`（按像素阈值硬切） | P2：鱼游远/游近时 LOD 跳变；参考用抖动交叉淡入 | 在 CPU 合并网格时按 screen size 做两档混合（dither 或顶点插值） | S |
| F6 | `Fish.js:996-1060`（mullet 跃出水面、落水溅花）、`App.js:282`（`reef.setSpray`） | 无 | P2：水面没有跃鱼和溅水，参考“one now and then leaps out with a splash” | 依赖 F3 的 jumper 模式 + `twSpray` 发射 | S |
| F7 | `Fish.js:1425-1520`（任意相机 45 m 内绘制，含 needlefish 贴面、跃水） | `tidewater_main.cpp:3309-3323`（只有 `eye.z < level` 才入图） | P2：从船/沙滩看不到浅水鱼群、贴面针鱼、跃鱼 | 去掉水下门控（改为鱼自身深度/距离门控），注意别影响水面 A/B | S–M |
| F8 | `fish/FishProps.js`（鱼摊死鱼/挂鱼） | `props_scene.inc:120-160` 只有碎冰鱼箱，没有鱼 | P2：Joe 的鱼摊是空的 | 用同一套鱼几何做 `pose:'dead'` 实例（或在 props 里加几条） | M |

### C. 礁石（Reef）

| # | 参考 | 移植 | 现象 / 影响 | 修法 | 量 |
|---|---|---|---|---|---|
| R1 | `Reef.js:36-45`（RANGE 45/35/110、SOFT_RANGE 40）、`:1275-1418`（每帧按相机剔除 + LOD + 交叉淡入） | `gen/tw_gen_reef.h:67-71`（BAKE_EYE=review 相机、BAKE_RANGE 45、BAKE_TURN 24）、`build/ref/reef_ref_stats.json`（instances 83,601 / baked **10,040**、bbox 70×70 m）、`reef.inc:6-19` | **P1：静态单相机烘焙只覆盖 12% 实例、约 70×70 m**。在 review 相机附近画面与参考接近；游开 30–40 m 就是空海床；参考任意相机 45 m 内都有珊瑚 | ①完整流式：`tw_gen_reef.h` 已有 placement+40 个生成器，改为按 kind 输出 LOD 几何 + 实例变换，运行时 CPU 剔除 + 实例化绘制（L）；②务实折中：review 区保留细节 bake，其余礁区/湾内烘一层 LOD2/LOD3 合并壳（M，数据 ~50–100 MB）；③最小：把已有 bake 的可见范围按 45 m 放出来 + 补近岸岩礁 | L / M |
| R2 | `Reef.js:39-43,1305-1310`（水上 range=35+1.4·h，最高 110 m；`far` 类型 bayRock/baySlab/bayBoulder/shoreRock 到 110 m） | `tidewater_main.cpp:3224`（`twReefSetVisible(eye.z()<level)`）；`Reef.js:305-314` 的 setSpray/setWhale 无对应 | **P1：水面以上完全没有礁石/湾岩/浅水珊瑚**。从沙滩、码头、船上看不到参考里透过浅水可见的礁盘和岩礁；`bayRock`/`shoreRock` 类完全看不到 | 至少允许已烘部分在水上绘制（立即有效但范围小）；配合 R1② 在浅水/岸边补低模岩礁 | S（门控）/ M（补内容） |
| R3 | `reef/ReefMaterials.js:197-211`（flex 摆动）、`Reef.js:298-302`（setOcean 涌浪）、`ReefMaterials.js:98-140`（reefSurge） | `reef.inc:119-221` 静态顶点；`reef.frag` 无位移 | P2：珊瑚/海扇完全静止，参考随涌浪摆动（海扇最明显） | 顶点着色器按 `flex`+涌浪位移（参考公式已给出；需传 per-vertex flex/height 或按 surface id 近似） | M |
| R4 | `ReefMaterials.js:529+`（SOFT_SURFACE：程序化格栅 + alpha test）、`:267+`（HARD_SURFACE 21 类） | `reef.frag:198-213`（fans/plumes 用屏幕抖动 + 径向脉络近似） | P2：海扇/海羽近看是“带孔平板”，参考是真格栅；软珊瑚半透明/透光 | 在 baked 顶点里补 UV/局部坐标，复刻格栅 alpha（需 bake 扩展） | M |
| R5 | `Reef.js:104-200`（TYPES 的 `surface`）、`ReefMaterials.js:45-58`（SURFACE 枚举） | `gen/tw_gen_reef.h:2155-2210`（typeTable 的 surface 列）；`tools_gen_reef.mjs:128-131,346` | **不是移植 bug**：我按两种 bake 统计 surface-id 直方图（下表），移植版含 1/4/5/10/11/19（与 `Reef.js` 一致），标准答案 `build/ref/reef_ref.bin` 反而没有这些 id，因为工具用 **type 名**查 **surface 名**字典，boulder/lobes/starlet/… 全部落到 rock。RUN.md §24 的“修法”若执行会把移植版改错 | 修 `tools_gen_reef.mjs`（`type→surface` 映射）并重跑 `reef_check`；更新 RUN.md §24 结论；**不要改 `gen/tw_gen_reef.h` 的 typeTable** | S（工具）|
| R6 | `Reef.js:1138-1175`（per-instance LOD/castShadow/range） | 静态 bake，无 LOD/无 shadow proxy/无距离淡出 | 影响小（静态不跳变，但远处结构少、没有珊瑚自阴影） | 随 R1 | — |

surface-id 直方图（按顶点数，本次实测）：

```
id:      0      1     2     3     4     5     6     7     8    10    11    12    13    14    16    17    18    19    20
参考bake 54.8%  -   3.3%  0.2%   -     -   4.5%  9.4%  0.2%   -     -   5.2%  1.9%  3.3%  5.4%  2.7%  2.8%   -   6.4%
移植bake 11.2% 1.7% 3.3%  0.2% 8.2% 11.0% 4.5%  9.4%  0.2% 13.0% 1.5%  5.2%  1.9%  3.3%  5.3%  2.7%  2.8%  8.4% 6.3%
```

（`build/ref/reef_ref.bin` 的 54.8% rock / 缺失 1/4/5/10/11/19 与移植版互补，正好是 `SURFACE_ID[b.it.name]` 的错配指纹。）

### D. 鸟类 / 岸鸟 / 蟹 / 空气浮尘（wildlife & fx）

| # | 参考 | 移植 | 现象 / 影响 | 修法 | 量 |
|---|---|---|---|---|---|
| B1 | `wildlife/Birds.js:11-31`（鸥/燕鸥/鹈鹕/军舰鸟）、`:57-95`（7 栖停+4 沙滩+4 盘旋鸥、4 燕鸥、5+2+2 鹈鹕、5 军舰鸟）、`:106-166`（码头栏杆/小屋/船的栖停点）、行为段 `:472/658/789/1077`，`BirdShapes.js/BirdPose.js/Flight.js`；`App.js:312-316` 用 Wildlife 而非 Gulls | `gulls.inc:1-11` 明写“port of src/world/Gulls.js”；`Gulls.js` 在参考里**没有任何 import**（唯一被引用的是同名的其它注释） | **P1：物种/数量/行为都少了一截**：只有 18 只盘旋鸥，没有栖停鸥（参考 hero 栏杆上那只）、沙滩歇息群、燕鸥、鹈鹕编队俯冲、军舰鸟。`ref_gull_rail.png` 是参考 hero 的裁剪证据 | 移植 `Birds.js` + `BirdShapes/BirdPose/Flight`（栖停/惊飞/俯冲/编队）；先做栖停海鸥 + 鹈鹕贴浪编队 + 4 燕鸥即可拿到大部分观感 | **M–L** |
| B2 | `wildlife/ShadowBlobs.js`、`Wildlife.js:89-90,160-167`（岸鸟/蟹/栖停鸥的软接触阴影） | 无 | P2：地面小生物/鸟“没有影子”，贴在沙上不够落地 | 复刻 ShadowBlobs（一个 instanced 软盘，late pass 混合） | S |
| B3 | `Shorebirds.js:10-14,32-35`（2 群 12+9=21 只）、`:92-129`（追潮/惊飞/落地）、`:182-304`（啄食/停走/跳）、`:309-413`（惊飞 CatmullRom 路径） | `shorebirds.inc:1-16`（SwashProbe→water query，注释说明）、`:188-488` 自建网格与状态机 | 基本忠实（数量/惊吓/惊飞/啄食在）；差异：无夜栖、无阴影、骨架细节简化 | 保留；补夜栖 + B2 阴影 | S |
| B4 | `Crabs.js:7-20,45+`（幽灵蟹/寄居蟹、ACTIVE 36/DRAW 34、MAX 32+14、昼夜活动） | `crabs.inc:1-15`（418 洞/60 家、池 72+14、日落后活动、状态机） | 基本忠实；几何是简化自建网格（参考 `CritterShapes.js` 有腿/螯/眼柄/寄居蟹壳细节）；无阴影斑 | 补阴影；几何可后续精修 | S |
| B5 | `fx/AirMotes.js:12-25`（3000 粒浮尘/盐雾/种子、4 群×12 蚋、12 m box、逆光发亮、云/山/阴影遮挡） | 无（只有水下 marine snow） | **P2：水面以上空气中完全没有悬浮物**；参考在逆光/贴近植被时可见，是“空气感”来源 | 直接移植 AirMotes（一个 instanced quad + hash 位置 + 前向散射），S | S |
| B6 | `fx/MarineSnow.js:8-20`（12000/8 m box、程序化、FFT 涌浪、手电背散射）、`:34-111` | `snow.inc:1-17`、`snow.vert:30-58`（正弦近似、无 torch） | 基本忠实；缺手电背散射（依赖 LocalLights/手电系统，属夜景域） | 与手电系统一起接 | S |
| B7 | `Windlife.js:149-171`（相机/玩家驱动惊吓） | `tidewater_main.cpp:3343-3356`（lifeViewer=walker；相机自由飞行不惊扰） | 忠实（与参考的 `updateViewer` 语义一致） | — | — |

### E. 船（lobster boat）与尾迹

| # | 参考 | 移植 | 现象 / 影响 | 修法 | 量 |
|---|---|---|---|---|---|
| V1 | `ocean/WakeSim.js:1-60`（512²/0.4 m、线性自由面谱、变水深 4 个谱算子、浅化破碎、障碍反射、曝气，输出 h/dhdx/dhdz/foam 给水面） | `boat.inc:18-23`（自述简化）、`:767-903`（256²/1 m 泡沫场 + 解析 Kelvin 臂）、`:926-1046`（贴水面 decal） | **P1：驾驶时没有真实抬水/Kelvin V 波/浅水变形**；泡沫贴片有，但不反光、不折射、不参与水下曝气 | ①GLSL compute 移植谱模拟（L）；②CPU 高度场 + 色散近似（M）；最低限度把现有 foam 场喂给水面材质（M） | L / M |
| V2 | `world/boat/BoatMaterials.js`（28 KB：程序化木纹、漆面、清漆、图案遮罩、金属） | `boat.frag:1-9` 自述“保留 per-vertex albedo + metal/rough，去掉程序化表面细节”；`:17-63` Blinn-Phong 代替 BRDF | P2：近看（8–25 m）船体/舱壁/木箱缺木纹和漆面细节；金属高光近似 | 把 BoatMaterials 的主要 pattern 复刻到 fragment（按 aux.pattern 选择） | M |
| V3 | `App.js:262`（`boat-glass` 走透明层）、`App.js:232-237`（`addBoatLights`：舱灯/航行灯/甲板泛光灯）、`BoatModel.js`（glow 自发光） | `boat.inc:1267-1290` 只对 5 个可动件做变换；12 个 mesh 全部用不透明 `boat.frag`；无自发光、无局部灯（`boat-glow` 616 verts 也在不透明里） | P2：轮舵室玻璃是黑面板；夜间船没有灯（参考可购买甲板泛光灯） | 玻璃单独用混合材质；glow mesh 加 emissive + 几个简单点光/贴花光（局部灯系统缺失，属夜景域） | S/M |
| V4 | `player/Player.js:24-34,48,82-86`（走/游/甲板/舵位四模式，E 上船/离船，V 切换 1st/3rd）、`:122-142`（nearBoat/board） | `player.inc:332`（只有 `mode` 0 走 / 1 游）、`boat.inc:672-717`（脚本航线 + `TW_BOAT_DRIVE` 手控 W/S/A/D/E） | P2：不能上船在甲板/轮舵室走动，只能切相机；参考的“walk the deck and the wheelhouse while the boat drifts”缺失 | 给 player 加 boat/deck 模式（碰撞体/甲板高度已有 hull 数据） | M |
| V5 | `Player.js:72-86`（helm 相机、甲板高度、眼高） | `boat.inc:1585-1592`（`cameraFirstPerson`：原点 + 2.35 m，前 1.2 m） | P2：第一人称舵位存在（`tunables.inc:161,566` 面板可选 / `TW_BOATCAM_MODE=2`），但相机是参数近似，未与 Wheelhouse 座椅/眼高对齐 | 按 `Wheelhouse.HOUSE.helmX/seatZ` 对齐（几何已 bake，可从 mesh 取） | S |
| V6 | `BoatSpray.js`（forebody contact、sheet/ligament/droplet/mist、prop race） | `boat.inc:1048-1250`（逐段移植，含 budget/喷溅类型/螺旋桨尾流） | 忠实 | — | — |
| V7 | `BoatController.js:96-450`（质量/浮力采样/附加质量/阻力/龙骨升力/桨/舵/系泊/搁浅/碰撞） | `boat.inc:421-644`（逐语句移植） | 忠实（一处替代：GPU query 1–3 帧延迟→CPU 同步） | — | — |

### F. 音频（life/boat 相关）

| # | 参考 | 移植 | 现象 / 影响 | 修法 | 量 |
|---|---|---|---|---|---|
| A1 | `audio/SoundScape.js:62-86`（42 段 CC0：surf/engine/boatRush/hull/gull/tern/whaleSong/whaleBlow/whaleBurst/whaleSplash/whaleDrip/whaleFluke/uwSwim…）、`:106-108`（鲸鱼 100 m 内）、`:26-28`（HRTF 定位） | `audio.inc:37-41`（MCI 播 3 层 bed：surf/wind/gulls）；`audio.inc:95-132`（仅按离水高度调音量） | P2：鲸鱼/船引擎/鸥燕鸥叫声/水下 ambience 全无；参考是“有生命的声音世界”，这是“细节没复刻”的听觉部分 | 资产在 `reference/public/audio/`（42 文件）；最低：鲸喷气/入水 + 船引擎 loop（MCI 只能做非定位音量）；完整：换 OpenAL/自混音做位置化（M–L） | M/L |

---

## 3. 已经忠实复刻的部分（不要回退）

- **鲸鱼**：`whale.inc` 把 `WhaleBrain.js` 的环线（618.45 m、40 帧脊骨、stride/dz/root frame 15）、
  3–6 次呼吸的 keyframe 序列、breach（launch/air）、fluke-up dive、拍鳍弹簧、LOD
  （79870/11602/1734 tris，与 `humpback.json` 一致）、鲸尾泡沫贴片、喷气/入水/尾鳍滴水粒子都搬了；
  本次已用真实资产端到端验证（首次）。C++ 版 `toWorld`/骨架姿态与参考 `Whale._pose` 对齐。
- **鱼**：几何 **逐字节一致**（18 物种 × 4 LOD，参考侧 717,093 float 0 差异）；45 m 绘制范围、
  65 m 冻结、像素 LOD 阈值、底/面约束、flee 与参考相同；烘焙的 counter-shading 函数是参考
  `fish/FishMaterial.surface` 的远距近似。
- **礁石**：`tw_gen_reef.h` 移植了 `Reef.js` 的完整放置（framework + 5 层 dart-throwing + bay + meadows）
  与 `ReefGeometry.js` 40/40 个生成器；30 chunk、880,749 顶点、三角形与参考 bake 差 +0.57%；
  palette（c1/c2 hex）、flex warp、surface 表与 `Reef.js` **一致**；`reef.frag` 覆盖全部 21 个 surface
  的逐像素纹样 + 距离淡出 + 表面梯度 bump；64³ noise 体积与参考同类。
- **船**：几何 exact（12 mesh / 45,025 verts / 46,845 tris，逐顶点 albedo + rough/metal/pattern/anim，
  5 个可动件的 pivot/axis 与参考一致，`boat-wheel/throttle/radar/propeller/rudder` 都按 RPM/舵角动）；
  物理逐语句移植；喷溅逐段移植；第一/第三人称相机与面板开关存在。
- **岸鸟/蟹/海雪**：21 只 2 群沙鸻（数量/惊吓/惊飞/啄食）、418 洞+60 家+82 只池的幽灵/寄居蟹
  （昼夜活动）、12,000 粒 8 m box 海雪（程序化、仅水下）都与参考同量级。
- 海鸥飞行公式（爬升/滑翔/扑翼门控、M 形翼）是从 `Gulls.js` 忠实搬的——只是参考项目自己没用这个文件。

---

## 4. 推荐实施顺序

**第 1 批（1–2 天，S，立刻改变“缺东西”的观感）**

1. **W1 鲸鱼资产还原**（4 文件 + rig 展平脚本；本目录 `make_whale_assets.mjs` 可作起点）→ 逐帧验收
   `TW_WHALECAM`/`TW_WHALE_SKIP`；顺带 W5 拍鳍水花、W3 鲸影。
2. **F2 + F1 一次重烘焙**：`tw_gen_fish.h` 的 `hexToRgb` 改精确 sRGB→linear + 群表写 model 名
   （或 `fish.inc` 建行为→模型映射）→ 验收：日志 `Fish: 62 groups, 1996 individuals`、
   `twfish.bin` 与 `tmp/twfish_real.bin` 颜色一致、bait ball 出现。
3. **B2 ShadowBlobs + B5 AirMotes**（各 1 天，直接提升“有生命/有空气”的观感）。
4. **R5 修工具 + 改 RUN.md §24 结论**（避免后续有人把正确的 surface 表改错）。

**第 2 批（1–2 周，M，把“生命”补成参考的水平）**

5. **B1 鸟类系统**：先栖停海鸥（码头栏杆/小屋/船）+ 沙滩歇息群 + 4 燕鸥 + 鹈鹕贴浪编队，
   再补鹈鹕俯冲/军舰鸟；这是 hero/码头视角最显眼的缺口。
6. **R1/R2 礁石覆盖策略**：先放开门控 + 补近岸/浅水低模岩礁（快速可见），再决定完整流式
   （L）或“review 区细节 + 全礁 LOD2 壳”折中（M）。
7. **F3 鱼行为模式**（bait ball、jumper+splash、turtle、pile），F7 水上可见性。
8. **V1 尾迹**（先 CPU 高度场/把 foam 场接进水面材质，再评估 GLSL 谱模拟），**V3 玻璃/自发光/船灯**。
9. **W4 鲸尾迹 slick 并入海面 + W6 鲸音最低版**。

**第 3 批（打磨，L）**

10. F4 鱼皮材质、R3 珊瑚摆动、R4 海扇格栅、V2 船材质、V4 甲板行走/上船、A1 完整位置化音频、
    W2 鲸皮 relief、V5 舵位相机精调。

---

## 5. 边界、风险与跨域接口

- **水下“黑/空”不能全归到礁石**：`reefview.png` 的暗与 `fishcam.png` 的水体黑是水下光照/post 的问题
  （另一路审计），本审计只确认：礁石几何/纹样不是主因；**鱼群少 63%、礁石覆盖 12%** 才是“空”的主因。
  修 R1/F1 前先别调 `TW_REEFSUN/TW_REEFAMB/TW_REEFALB` 校准值。
- **海面白斑 bug**（另一路审计）：会直接影响船尾迹/鲸鱼泡沫贴片的可读性；V1/W4 的验收要在该 bug
  修好之后做 A/B。
- **沙滩“空”还有两个非本域缺口**：`Rocks.js`（4 种岩形状 × 2 LOD，近 60 m/远 700 m）与
  `Debris.js`（漂积线、椰壳、贝壳、珊瑚、浮木、渔网、卵石带）都没有移植；参考 beach 截图里沙面上
  的小杂物/漂积线大部分来自它们。建议与 world/vegetation 审计合并排期。
- **夜景/局部灯**（LocalLights：灯笼、窗、船灯、手电）缺失，牵连 V3 船灯与 B6 海雪手电背散射。
- 资产策略：`reference/public/`（51.8 MB）是今天补进来的上游原包，应按 `assets/MANIFEST.md`
  的清单落盘（至少 `whale/` 4 件 + `audio/` 14 件），MIT 许可与 `audio/CREDITS.md` 随包；
  不建议把 51 MB 提进 git，继续用 fetch 脚本/out-of-band 资产包。
- 本次 3 次 demo 运行额度已全部用于鲸鱼验证；礁石/鱼/鸟的现状证据使用既有 `build/` 截图与日志
  （Dec13–14，代码此后未动这些模块）。若需要新拍水下/驾驶验证图，需要再开运行额度。

---

## 6. 一句话给计划用

> 先把“没有的东西”补上（鲸鱼资产 S、鱼群 63% 与颜色 S、空气浮尘/阴影 S），再把“数量/行为”补到参考
> （鸟类系统 M、鱼行为 M、礁石覆盖 M/L），最后才是材质与尾迹的物理级复刻（L）。鲸鱼和鱼群两项都是
> 半天级修复，却对应旗舰特性和水下画面的主体，应排在最前。
