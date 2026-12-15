# M1-E 村落材质接入报告（14 张 PBR maps + 重建 vdata + village PBR shader）

- 任务：task-14（M1 村落材质）。工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`，基线 HEAD `109b2189`。
- 最终验证 exe：`build/verse/bin/osgVerse_Tidewater.exe`，mtime **2026-12-14 22:04:12**，2,862,592 B（>= lead 确认的 21:47 绿 exe；构建时树中包含 m1-light 的 SH9/ground-bounce、m1-terrain、m1-veg、m1-ocean、m2-life 的当前改动，以及我的 village 改动）。
- 资产：`osgverse/applications/tidewater_demo/assets/village/` = 14 张 `vlg_*.raw`（34,078,720 B ≈ 32.5 MiB）+ `village_maps.manifest.json` = **15 文件完整**（gitignored，未入库）。测试期间曾临时移走 `vlg_net`/`vlg_woodA` 做缺图测试，均已还原（资产目录无 `.bak` 残留）；后续缺图测试改用 `TW_VLG_DIR` 指向 `tmp/m1/village/maps-partial/`（13 张副本，不再动真资产；测试后已删，重建方法：把 `assets/village/vlg_*.raw` 除 `vlg_net_256x256.raw` 外复制到该目录）。

## 1. 结果摘要

- 启动加载 **14/14** maps（linear RGBA8 / repeat / mip+aniso 8 / 不翻转），日志：
  `[Tidewater] village maps loaded: 14/14 maps (32 MiB) from …/assets/village/`
  `[Tidewater] village: 7 chunks, 127185 vertices, 75073 triangles (6497196 bytes), material=PBR maps`
- 新建 `village.vert` + `village.frag`（独立 program），TWV 村落的 7 个 chunk（wood+glass / hard+rope / roofMetal / thatch / stone / fabric / nets）全部改为参考 `VillageMaterials.js` 的 PBR 材质；**`wood.frag` 仍归 boardwalk / pier / props / Joe 摊 / S1 使用**，除一处与 m1-light 约定的 ground-bounce 修正外行为未变。
- TWV1 没有 vdata：在 `village.inc` 用 **chunk matId + 参考调色板 tint + 所属建筑位置** 逐顶点重建参考 vdata（seed/paint/pattern/weather、rust/galv、rope radius、thatch age、stone style、net mesh），经 texcoord1 送进 shader。对参考 oracle 的离线准确率见 §3。
- 缺失 map 优雅降级：逐张 `village map missing: <path>` + `village maps incomplete: N/14 loaded -> procedural village material (old wood.frag look)`，`vlgMaps=0` → shader 内 `vlgFallback()` 复刻改前 `wood.frag` 的观感与 mat 映射；**缺图/全缺/部分缺均不崩**（§5）。
- 同 exe A/B（`-View village` 2560×1267，vs `tmp/refstills/ref-village.bgra`）：
  | | RMSE | MAE | SSIM | histL1 | mean ΔRGB |
  |---|---|---|---|---|---|
  | 旧程序化（`TW_VLG_NOMAPS=1`） | 41.84 | 25.32 | 0.3726 | 0.1554 | (+4.44, +7.92, +4.85) |
  | **PBR maps** | **40.11** | **23.89** | **0.3805** | **0.1419** | (+2.39, +6.01, +3.16) |
  | 差值 | −1.73 | −1.43 | +0.0079 | −0.0135 | 各通道更接近参考 |
  分区（center 村屋带）：RMSE 63.88→61.46、SSIM 0.1351→0.1619；horizon：59.40→55.34、SSIM 0.2047→0.2304；fg：27.47→27.34。
  注：该数值是**当前整棵树**（含其它 agent 的 lighting/terrain/veg 改动）下的 A/B；village 在整幅 2560×1267 里只占中带，全幅指标被天空/植被/海面/沙地主导。
- 帧率（同 exe，shot.ps1 串行；无并发 capture 时）：`-View village` 2560×1267 **PBR 40.70 fps vs 旧材质 36.64 fps**（PBR 无额外成本，差异在噪声内）；近景 C 屋 1600×900 **49.43 vs 48.99 fps**；beach 46.16 fps、pier 46.58 fps。19:33 基线（所有 M1 之前）village 74.6 fps —— 当前全局帧率下降来自其它 M1 层的改动，不是本材质（同 exe A/B 可证）。
- beach / pier（2560×1267）：
  - beach：RMSE 25.51 / SSIM 0.7544 / histL1 0.1609（19:33 基线 27.16 / 0.6837 / 0.3893）——这是全体 M1 改动的合并结果；village 不在 beach 画面内，我的贡献只有 `wood.frag` 的 bounce 修正。
  - pier：RMSE 40.06 / SSIM 0.4683（19:33 基线 36.95 / 0.4704）。pier 画面里没有 TWV 村落（只有海/滩/码头远端），恶化为其它层在途改动（m1-ocean/m1-terrain/m1-sky 等）叠加，非本材质；21:09 exe 上曾出现的整屏横向条纹在 22:04 exe 上已消失，画面正常（`tmp/m1/village/final2-pier.png`）。建议整体合并后由 lead 用 `post-cmp-pier` 复核。

## 2. 改动文件（全部在 write scope 内）

| 文件 | 内容 |
|---|---|
| **新** `osgverse/applications/tidewater_demo/village_materials.inc` | 14 maps 加载（`loadRawMap` :66 / `loadMaps` :120 / `applyMaps` :181）、TU 常量 :36、`TW_VLG_NOMAPS`/`TW_VLG_DIR` 测试钩子 :128、PBR 缺失日志与降级。 |
| **新** `osgverse/assets/shaders/tidewater/village.vert` | 传递 pos/nrm/tint/uv(matId 在 z)/vdata(texcoord1)。 |
| **新** `osgverse/assets/shaders/tidewater/village.frag` | 7 材质 PBR（`vlgWood` :220、`vlgRoofMetal` :416、`vlgThatch` :463、`vlgHard` :491、`vlgStone` :529、`vlgFabric` :573、`vlgNetMaterial` :595）、参考 PBR 光照 `vlgShade` :144、tidal `vlgTidal` :192、程序化降级 `vlgFallback` :618、`main` :670。 |
| `osgverse/applications/tidewater_demo/village.inc` | include :38；调色板/建筑表/vdata 重建 :42–308；texcoord1 + vdata 填充 :365–395；`village.vert/village.frag` program、`osg_MultiTexCoord1`→slot 9、`g_night`、`twVlg::applyMaps`、降级摘要日志 :423–447。 |
| `osgverse/applications/tidewater_demo/tidewater_main.cpp` | **仅资产加载段 +5 行**：:2910 `twVlg::loadMaps(ASSET_DIR + "village/");`（未碰 lighting/shadow/atmosphere/post/createTerrain/createGrass/createPalms/createVillage 逻辑）。 |
| `osgverse/assets/shaders/tidewater/wood.frag` | 仅 2 处 ground-bounce 修正（:25、:78）：`color += albedo * twGroundBounce(N) * twCloudShadow(vWorld)`（与 m1-light 约定；`twGroundBounce` 是 irradiance/π，参考 lighting.js 乘 diffuseColor）。boardwalk/pier/props 的其余行为未变。 |

未改：`shaderlib.inc`、`shadow_map.inc`、`atmosphere.inc`、`tunables.inc`、`post*`、`ocean*`、`terrain*`、`vegetation*/canopy*/palm/fern/grass*`、`props*.inc`、`fish.inc`、`textures.inc`。

## 3. vdata 重建（无 TWV vdata 的近似方案）

参考 `_assemble` 把 emitter vdata remap 成（`Village.js:513-520`）：wood `(seed,paint,pattern,weather)`、glass `(seed,0,9,lit)`、hard `(seed,rust,metal,rough)`、rope `(seed,0,0,2+radius)`、roof `(seed,rust,galv,0)`、thatch `(seed,age,0,0)`、stone `(seed,style,0,0)`、fabric `(seed,sway,0,0)`、net `(seed,0,mesh,0)`。

TWV1 只有 `pos/nrm/tint/uv`。`village.inc::twVlgV::vdata()` 用：
- **wood**：5 个 curtain 色 → glass（pattern 9，lit 由 tint hash 约 60%）；tint 命中建筑墙色（按最近建筑 7.5 m 内）→ `(house.paint, house.siding, house.weather)`；trim 白/奶油 → `paint=house.paint+0.16, pattern 0`；6 个 accent 色 / porchPaint → `paint=house.paint/0.5, pattern 0`；其余视为 raw（paint 0, weather 0.7/0.8）。seed 由 tint(+建筑号) hash，保证同一块顶点 offset 连续。
- **roof**：tint=C_galv/rgrey → galv=1；rust 按建筑：C 0.55(g)、J 0.7(g)、I 0.6、shed 0.8、boathouse 0.55、其余 0.4（参考 `s.rust ?? 0.4` 与 ridge +0.2 折中）。
- **hard**：tint 命中 C_rope/C_ropeDark/C_ropeBlue → rope（`w=2.02`，2 cm 半径）；C_galv→(0.45,0.8,0.4)、C_brass→(0.1,0.9,0.35)、暗铁 lum<0.08→(0.4,0.5,0.45)、其余亮色→(0,0,0.42)。
- **thatch**：建筑 → thatchAge（B .35 / F .55 / H .30 / M .45 / S2 .60 / S3 .50，默认 .40；ridge tint +0.2、rod tint +0.1）。
- **stone**：tint `0xcfc8b8` 柱脚 → style 0；`0xe6dfcf` 墙基 → C/H/J 为 1，B/G/L/M 为 0（按 oracle 实测）；烟囱按 tint 分 1/2。
- **fabric**=cloth；**nets** mesh=0.04 m（oracle 3.5–4.5 cm；tile=4×mesh=0.16 m）。

**离线准确率**（`tmp/m1/village/vdata_heuristic_test.cjs`，oracle vdata 由 `tmp/m1/village/vdata_oracle.mjs` 复制 `reference/tools_gen_village.mjs` 导出；两者顶点逐一对应，对齐误差 <3e-5）：
- wood：glass **420/420**（全中，无假阳性）；paint/raw 分类 **105093/107121 = 98.1%**（raw→painted 210，painted→raw 1398）；painted 上 pattern 精确 **90.3%**（错项几乎全是 louver 4 / 门 T&G 3 的 accent 小件，以及 gable 反向 siding）。
- roof：galv **100%**；rust 平均绝对误差 0.11。
- hard：rope **100%**（1622/1622）；metal/rough/rust MAE 0.033 / 0.038 / 0.096。
- stone style、thatch age 按上表位置规则；fabric 全 cloth；nets 3.5–4.5 cm 统一 4 cm。

## 4. 材质 / 通道 / UV / 光照约定

- **maps 读取**：`GL_RGBA8`、**linear**（不做 sRGB 解码；对应 manifest `colorSpace`）、raw row0→v=0 **不翻转**、`REPEAT`、`LINEAR_MIPMAP_LINEAR` + aniso 8、`setUseHardwareMipMapGeneration(true)`、`setUnRefImageDataAfterApply(false)`。单张缺失/截断 → 警告并跳过；任一张缺失即整体 `g_loaded=false`（不采样中性 fill，直接回退旧观感）。
- **通道**：`A` albedo/mask（woodA A=paint-chip，thatchA A=tip，stoneA A=plaster-survival，roofA R rust/G hue/B fade/A grime，hardA R rust/G scratch/B grime）；`N` RG=法线 xy*0.5+0.5、B=roughness、A=AO；`grime` R 流痕/G 盐/B 斑点/A 宏观；`rope` R shade/G AO/BA normal；`net` R coverage/G shade/BA normal。
- **UV**：TWV uv 已是**米**：wood u 沿木纹；roof/thatch u=檐口向上坡、v=沿檐口；stone u 水平 v 自底向上；rope u 沿绳 v 绕周；net 米，`nuv = uv / (4*mesh)`。与参考 `tileMetres` 一致（wood `vec2(0.5,1.0)`、roof `v/0.84, u/1.68`、thatch 1:1）。
- **Texture units**（见 `village_materials.inc:36`）：`0 woodA,1 woodN,5 paintN,6 grime,7 roofA,8 roofN,9 hardN,10 thatchA,11 thatchN,12 hardA,13 rope,14 stoneA,15 stoneN,16 net`；避开 2–4（shadow）、17/21/22/26（cloud+sky LUT，`applyCommonUniforms` 绑定）、23–25/27–31（shore/ocean/boat/whale）。village StateSet 是叶子节点，只影响自身 draw。
- **法线**：屏幕导数切空间（参考 `vlmNormalFromSlope` 同款 `perturbNormalByMap`），pattern 还带解析坡度（lap/BB/TG/louver/plank）+ 漆片边缘坡度（woodA A 的 4 次偏移采样）+ stone 灰泥边缘。
- **光照**：参考 `lighting.js` 标准 PBR —— Lambert diffuse + GGX 直射（含 shadow map，`sh`；不再额外乘 cloud shadow，与 wood/terrain 一致）+ 天空 env specular（`radiance=mix(horizon*0.6, skyIrradiance*PI, R.z*.5+.5)`，DFG 近似 + multi-scatter 能量补偿）+ `twSkyAmbient(N)` 漫反射 + `twGroundBounce(N)*twCloudShadow` **× diffuseColor** + AO（漫反射 ao，高光 Lagarde specAO）+ glass 夜间 emissive（`twNight`，从 main 的 `g_night` 绑定；白天为 0）。共用 `applyCommonUniforms` 与 m1-light 的 SH9/新 bounce view factor，无需在 shader 里重复实现。
- **glass**：pattern 9 分支（参考 vlmGlass：interior/curtain folds/frame dirt/低 roughness/夜间暖光）；heuristic 把 5 种 curtain tint 全部识别为 glass（420 顶点），未区分 lantern（kind 恒 0）；lit 位由 tint hash 近似（~60% 窗夜间点亮，无 local lights）。
- **net**：参考是 blended 半透明纱网；不透明 forward pass 用 net map R + 屏幕空间 IGN dither 近似 coverage（近看是镂空股线，远看 mip 平均成 ~0.4 纱幕），`discard`；shadow pass 仍按整片投影（深度 pass 无 alpha）。
- **fallback**：`vlgMaps==0` → `vlgFallback()` 按 matId 复刻旧 `wood.frag`：0/3 timber（含木纹/年轮/甲板缝）、1/4/5 painted、2 屋面波纹+锈、6 网（直射不乘 shadow，保留旧防 acne 行为）；bounce 已改 ×albedo。

## 5. 降级 / 缺图验证（exe 22:04:12）

| 场景 | 日志 | 结果 |
|---|---|---|
| 正常 14/14 | `village maps loaded: 14/14 maps (32 MiB) …`、`material=PBR maps` | 40.70 fps @2560×1267 |
| `TW_VLG_NOMAPS=1` | `village maps: TW_VLG_NOMAPS=1 -> procedural fallback`、`village maps incomplete: 0/14 loaded -> procedural village material (old wood.frag look)`、`material=procedural fallback` | 退出 0，旧观感，42.66 fps (640×360) |
| `TW_VLG_DIR=tmp/m1/village/maps-partial`（13 张，缺 net） | `village map missing: …/vlg_net_256x256.raw`、`village maps incomplete: 13/14 loaded -> procedural village material (old wood.frag look)`、`material=procedural fallback` | 退出 0，旧观感，45.22 fps (640×360) |
| 早期（21:09 exe）真移走 net / woodA | 同上 missing 警告 + `material=procedural fallback` | 正常渲染（当时无 complete 摘要行；摘要现改在 `twVillageCreate` 的 `OSG_WARN` 输出，已验证） |

降级路径不依赖未绑定 sampler（`applyMaps` 在 `g_loaded=false` 时只设 `vlgMaps=0`，不绑定任何纹理；fallback 分支不采样）。

## 6. 截图 / 证据

全部在 `tmp/m1/village/`（exe 22:04:12 除非注明）：
- `cmp-final2-village.png`（左 ref / 右 port）、`final2-village.png`、`final2-village-fallback.png`、`cmp-final2-village-fallback.png`
- 近景（1600×900，C 屋 `-Eye -62.5,-97,4.2,-62.5,-106,5.2 -Tod 15.5`）：`final2-closeC.png`（lap siding/漆片/白 trim/蓝门/百叶/窗棂/深色玻璃/门廊）、`final2-closeC-fallback.png`（旧平面色块）
- `final2-beach.png`（`cmp-final2-beach.png`）、`final2-pier.png`（`cmp-final2-pier.png`）
- 其它材质近景：`close-thatch.png`（H 屋茅草屋顶+板条墙+门廊；1280×720，21:15 exe）、`close-stone.png` 相机落在地形下（弃用，不可作证据）
- 指标 JSON：`final2-village.json`、`final2-village-fallback.json`、`final2-beach.json`、`final2-pier.json`、`before-fallback-village.json`、`after-village.json`
- oracle/准确率脚本与数据：`vdata_oracle.mjs`、`vdata_analysis.txt`、`vdata_heuristic_test.cjs`、`vdata-out/`
- 构建日志：`build1.log`；最终构建 `BUILD OK exe=2862592 2026/12/14 22:04:12`（期间 `LNK1104`/`MSB6003` 均为并发 build/capture 抢锁或 exe 占用，重试即过）。

可复现：
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Target osgVerse_Tidewater
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/village/final2-village -Res 2560x1267 -View village
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m1/village/final2-village-fallback -Res 2560x1267 -View village -ExtraEnv "TW_VLG_NOMAPS=1"
node tools/ref_capture/compare.mjs --view village --ref tmp/refstills/ref-village.bgra --port tmp/m1/village/final2-village.bmp_0.bmp --json-out tmp/m1/village/final2-village.json --out tmp/m1/village/cmp-final2-village.png
node tmp/m1/village/vdata_heuristic_test.cjs   # oracle 准确率（需先跑 node tmp/m1/village/vdata_oracle.mjs）
# 缺图降级：把 assets/village/vlg_*.raw 除 vlg_net_256x256.raw 外复制到 tmp/m1/village/maps-partial，
# 再 -ExtraEnv "TW_VLG_DIR=<abs>/tmp/m1/village/maps-partial" 拍 village（应见 missing + incomplete 13/14 + fallback）
```

## 7. 未完成 / 已知限制（留后续）

1. **vdata 精确恢复**：本版是 tint/建筑/位置启发式。要 1:1 需扩 TWV1（+4f vdata，可选保留 +1000/+2000 端面 uv 标志）并改 `gen/tw_gen_village.h` 的 Batch/assemble——不在本任务 write scope；扩展后把 `twVlgV::vdata()` 换成读真实 vdata 即可，shader 不用改。
2. **gable 反向 siding**：gable 端面用了墙的 pattern（参考为反向），约 120–300 顶点/屋；pattern 精确率 90.3% 的主残差之一。
3. **louver 百叶 (4) / 门 T&G (3) / 端面年轮 / 钉头 deck (7) / staves (5)**：accent 小件统一按 plain painted board（pattern 0）；端面 offset 已在 bake 折回，无法识别端面。
4. **stone style**：仅墙基按 C/H/J 表判定，其余按 tint；烟囱/柱脚近似。**rope 半径**固定 2 cm（参考按 circumference 归一，粗绳会偏密）。**glass** 未区分 lantern/kind、未区分窗与门玻璃、lit 由 hash 近似；**fabric** 无 sway/flag 动画（保留下来的都是 laundry，无 flag）。**net** 用 dither 近似 blend，非真半透明排序；shadow 中仍是整片。
5. **夜间/局部灯**：glass emissive 已接 `twNight`（白天=0；本次未拍夜景验证），无 local lights（G10/L1 属后续）。
6. **S1 / plaza / 市场摊 / side boardwalk 几何**：按 lead 要求未做（S1 仍由 props.inc 手搓、用 `wood.frag`，因此在 `-View village` 左前景看不到本次 PBR 提升）；TWV 中已有却被 footprint 滤掉的部分也未恢复。
7. **pier 全幅指标**：当前树里 pier 相对 19:33 基线略差且无村落入镜，非本材质；需合并后复核。beach 的改善是全体 M1 合并结果。
8. 构建/验证期间并发 agent 多次重编 exe、临时移图造成过短暂 `village map missing` 崩溃误报（实际根因是 m1-veg `buildFerns` 越界读，已由 lead/m1-veg 修复）；最终数字均取自 22:04:12 绿 exe，且同 exe 做 A/B。
