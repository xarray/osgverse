# M1 阴影补全：alpha-cutout 植被阴影、canopy 低模代理、heightfield 山影

执行：m2-shadow2（task-25）。基座 HEAD `a45f9f73` + 工作树（含 lead 的 `TW_PROF/TW_VSYNC/TW_NODB` 诊断及 boat2/post2/life2 同期改动）。
最终 exe：`build/verse/bin/osgVerse_Tidewater.exe` **2026-12-15 00:25:36**（build 绿）。
最终截图：`tmp/m2/shadow/`（`fin2-*`=960 验收，`final3-*`=2560 验收，`fin-det*`=确定性）。未 commit。

---

## 1. 结论（对照参考与验收）

| 项 | 状态 | 关键证据 |
|---|---|---|
| ① alpha-cutout 叶片阴影（棕榈/阔叶/香蕉/龟背竹等，参考 `castShadow:true`） | ✅ | 专用 `shadow_alpha` program + 与可见几何共享数组的 shadow twins；程序化 mask 与 `palm.frag` 逐行同构，broad/strap 用 `leafBroad/frondAlbedo` alpha。`TW_ALPHASHADOW=0` 完整回退 |
| ① 蕨类 | ✅ 按参考**默认不投影** | 参考 `Vegetation.js:174` understory（young palms + ferns）`castShadow:false`；`TW_FERNSHADOW=1` 可开（mode 2 已验证可跑，村景 5 株影响 9 px）。**没有**把蕨默认加进 casters（与 lead 初稿的"蕨进 casters"不同，遵循参考 + 审计 S5"蕨类/草从 casters 移出"） |
| ② canopy shadow proxy | ✅ | 每棵树一个低模八面体冠壳（12 733 棵树 → 101 864 tris / 773 个 32 m tile），只进阴影级联；`TW_CANOPYPROXY=0` 回退。灌木与近冠自遮蔽见 §4 |
| ③ heightfield 山影 | ✅ | 512² / 24 步 / 同一参考常数，CPU 烘焙 + RG32F `(top, occ)`；`twHillShadow()` 折进 `sampleShadow()` → terrain/village/wood/prop/boat/whale/植被/ocean 全部自动接收；`TW_HILLSHADOW=0` 回退；日角变化按 0.0015 rad 重烘 |
| ④ 级联/bias | 保持原样 | 45/130/420 m、4096/2048/2048、ref normalBias/NDC bias、cloud-in-shadow 未动；未发现需要调 bias 的远级联问题 |
| 白天 2560 指标 | 不回归（见 §3） | ON vs 同 exe 全 OFF：beach +0.02 RMSE / 0.0000 SSIM；pier −0.04 / +0.0002；village +0.46 / −0.0004；aerial +0.80 / −0.0007。相对 M1 基线四项全部更好（含同期其它 agent 改动，见 §3 说明） |
| 960 默认 hash | 确定、变了 | 两次 `-Res 960x540`（默认机位）逐字节一致：`9CF7D41046EE7E32…C540`；同 exe 全 OFF = `9AB6FD49C20E6D55…7A69`；ON/OFF 在该机位只差 **39 px（max 16）**，均值 0.0001 → 我的阴影在默认机位几乎不可见；相对基线 `1C32BB4B…B243` 的变化主要来自同期 post2/boat2/life2 的 shader/场景改动（同一 exe 差异无法再拆分，报告见 §5） |
| 性能 2560 | 42.0–44.0 fps（ON） | 见 §4；off 37.4–48.3 波动大（并发 agent 占机），960 隔离 A/B 估算总代价 ~4–8 %，无塌陷 |

参考落点：`engine/render/Shadows.js`（级联保持）、`world/TerrainGPU.js:39-43,128-194,285-297`（山影）、`world/vegetation/VegMaterials.js:265-300,505,638-722`（`vegPlantMask` / `vegCanopyMask` shadow hook）、`world/Vegetation.js:157-201`（castShadow 名单）。

---

## 2. 改动清单（只动授权文件）

| 文件 | 改动 |
|---|---|
| `osgverse/applications/tidewater_demo/hill_shadow.inc`（新，~280 行） | 512² 高度场山影：`SUN_N=512, T0=24, DT0=6, GROWTH=1.22, STEPS=24`，域 origin −1024 / size 2048；`(top, occ)` RG32F 持久 Image（memcpy+`dirty()`）；`twHill::init/apply/update`；`TW_HILLSHADOW`；`TW_HILLLOG=1|2`（2 = 打印 pier/beach/bay/village/hill/center 探针）；每 StateSet 纹理单元选择（见 §6 踩坑） |
| `osgverse/assets/shaders/tidewater/shadow_alpha.vert`（新） | 3 模式：1 palm/broadleaf（`palm.vert` 摆动）、2 fern（`fern.vert` 风 + 42–58 m fade）、3 near canopy（`canopy.vert` 风 + near-LOD 收缩） |
| `osgverse/assets/shaders/tidewater/shadow_alpha.frag`（新） | 与 `palm.frag`/`fern.frag`/canopy mask **逐行同构**的 alpha 测试后 `discard`；输出与 depth-only 相同：`gl_FragCoord.z + shadowSlopeScale*slope` 到 R32F |
| `shaderlib.inc`（+33，仅 shadow 段） | `twHillShadowTex/twHillParams/twHillShadowOn` + `twHillShadow()`；`sampleShadow()` 在级联之后乘 `twHillShadow(wp)`（再乘云影）。未触碰 local lights / sky / bounce / 云影逻辑 |
| `shadow_map.inc`（+67） | `applyShadowUniforms()` 末尾 `twHill::apply(ss)`；`shadowAlphaProgram()`/`createShadowAlphaStateSet()`（PROTECTED override，见 §6）；`updateShadowCascades()` 里 `twHill::update(sunDir)`；`TW_SHADOWALPHA_DBG=1` 强制 depth-only 便于区分"没画/被 mask 裁掉" |
| `vegetation.inc`（+53） | `twVeg::build()`：棕榈/幼棕/香蕉/龟背竹/象耳/蝎尾蕉/鹤望兰的 shadow twin（**共享 Geometry 数组**，仅换 Geode StateSet，零额外显存）；`twVeg::buildFerns()` 可选 shadow twin（`TW_FERNSHADOW=1`）；`shadowNode()/fernShadowNode()` |
| `canopy.inc`（+96） | `buildShadowProxy()`：每棵树一个八面体椭球（6 顶点/8 三角），按烘焙的 `g_treeAxis`（centreY/radius/rh/hv）定位；合并进 32 m tile 供级联视锥裁剪；只进阴影级联。`shadowProxyNode()`；`TW_CANOPYPROXY=0` 跳过 |
| `tidewater_main.cpp`（+35，仅 shadow/caster 段） | `#include "hill_shadow.inc"`（在 `shadow_map.inc` 前）；新建 `foliageShadow`（alpha twins + proxy）→ `shadowCasters = casters + foliageShadow` → 只把 `shadowCasters` 交给 `createShadowMaps`（`casters` 仍留在 root/opaque，**阴影专用节点绝不进主场景**）；A/B env；日志 `Shadow casters: 6 base + 2 foliage/proxy groups` |

**未改**：`terrain.frag`、`palm.frag`、`fern.frag`、`canopy.frag`、`canopy_imp.frag`、`tunables.inc`（A/B 全部走 env，无面板项）、`village/wood/prop/boat/whale/ocean`（山影经 `sampleShadow` 自动生效）。`main.cpp`/`shaderlib.inc` 与 boat2/post2/life2 的段落不重叠，改前均重读。

### A/B 开关
- `TW_ALPHASHADOW=0`：不建 palm/broadleaf/fern shadow twin（回到"无植被叶影"基线）。
- `TW_CANOPYPROXY=0`：不建树冠代理。
- `TW_HILLSHADOW=0`：不烘焙 + shader 早退 1.0。
- 三者同关 = 旧阴影基线；`TW_FERNSHADOW=1` 额外开蕨（默认关，参考 understory 不投影）；`TW_HILLLOG=1|2`、`TW_SHADOWALPHA_DBG=1` 诊断。

---

## 3. 2560×1267 白天指标（`tools/ref_capture/compare.mjs`；`final3-*`）

> 说明：当前 exe 同时包含 post2/boat2/life2 的未提交改动，因此 "M1 基线"→"新" 的改善 **不能全部归因于阴影**；我的净贡献看 **ON vs 同 exe 全 OFF**（最后一列）。ON 与 OFF 均为最终 exe、同一时刻拍摄（`final3-*-on` 00:29–00:30，`final3-*-off` 00:30）。

| 视图 | M1 基线 (`tmp/final2/day-*`) | 新 ON | 同 exe 全 OFF | 我的净 Δ (ON−OFF) | fg ON / OFF | horizon ON / OFF |
|---|---|---|---|---|---|---|
| beach 16.2h | 23.64 / 0.7501 | **23.19 / 0.7515** | 23.17 / 0.7515 | +0.02 RMSE / 0.0000 SSIM | 8.51/0.7587 同 | 38.79/0.5558 vs 38.73/0.5554 |
| pier 15.5h | 35.31 / 0.4588 | **34.36 / 0.4625** | 34.40 / 0.4623 | −0.04 / +0.0002 | 36.70/0.2702 同 | 38.80/0.2726 vs 38.41/0.2742 |
| village 15.5h | 40.11 / 0.3805 | **36.40 / 0.3959** | 35.94 / 0.3963 | +0.46 / −0.0004 | 25.32/0.6664 同 | 48.68/0.2536 vs 48.25/0.2556 |
| aerial 15.0h | 36.13 / 0.2940 | **35.26 / 0.3050** | 34.46 / 0.3057 | +0.80 / −0.0007 | 36.51/0.3089 同 | 33.64/0.4762 vs 32.30/0.4836 |

解读：
- beach / pier：几乎不动（beach fg/horizon 基本逐像素同；pier 只有左岸树影/hill 的极小差异）。这符合参考：16.2h 的 ref-beach 前景无树，pier 全亮；山影在 15.5–16.2h 对海湾是 no-op（§5 探针）。
- village / aerial：变化集中在森林/山坡（fg 完全不变）。RMSE 小幅 **+0.46 / +0.80**（+1.3 % / +2.3 %），SSIM 基本持平/略降（−0.0004 / −0.0007）。原因：参考的林冠比我们 OFF 时更暗（aerial 上部 band delta R：OFF 时 port 比 ref **亮** +6.5，ON 后变 **暗** −11.3，overshoot；village 同向 +6.3 → −8.3）。第一次调参前 proxy 用全尺寸（1.06/1.03，含灌木）时更暗（−16.8 / −12.7），RMSE 更差（aerial +1.24 / village +0.71）；现已收缩到冠壳内 0.82/0.80 并跳过灌木，RMSE 代价明显减小（aerial +0.80 / village +0.46）。**若以 RMSE 严格优先，`TW_CANOPYPROXY=0` 可回到 OFF 数值**；保留默认 ON 是因为参考里确有林冠/树影（ref-village / ref-aerial 的林下与树冠暗部），且视觉上补上了山坡树影。详见 §4 限制。
- 相对 M1 基线四项均更好，但改善主要来自同期其它 agent（post/haze、海面、生命等）；本包不冒领。

---

## 4. 960 定向 A/B 与视觉证据（`fin2-*`，最终 exe，同刻 ON/OFF）

| 视图 | ON vs 全 OFF（mean abs / >10 px） | 说明 |
|---|---|---|
| palms 9.5h | full 3.80 / **55 436 px**（top 6.15；bottom 0） | 棕榈带叶影 + proxy 树冠影；近景沙地无影（见限制） |
| village 15.5h | full 5.08 / **93 021 px**（top 8.21；bottom 0） | 山坡树冠影 + 近处棕榈/阔叶叶影；沙地前景不变 |
| tLowSun 17.6h | full 0.74 / 2 655 px（bottom 0.80 / 2 280） | 山影落在滩/海（右岬角方向），量级小（§5） |
| beach 16.2h | full 0.01 / 61 px | 参考 ref-beach 前景无树；正确 no-op |
| sunset 18.35h | **0.000 / 0 px** | 日角已落（direct=0），三个开关都精确 no-op → 无状态泄漏 |

分项（更早的同 exe 对照，`p-new-*`、`h5-*`、`dbg-*`）：
- **palm alpha**（`TW_CANOPYPROXY=0;TW_HILLSHADOW=0`，ON vs `TW_ALPHASHADOW=0`）：top mean 3.54 / 30 034 px >10（`p-new-alpha` vs `p-new-off`）。
- **solid card 对照**（`TW_SHADOWALPHA_DBG=1` 用 depth-only 画 twin）：top mean 10.41 / 48 450 px >10。即 alpha mask 把"实心卡片影"裁成叶片影（同区域改动 30k vs 48k），沙地/林下不再出现整块暗矩形；`palm-solid` vs `palm-alpha` 裁剪图见 `crop-palm-solid.png` / `crop-palm-alpha.png`（960 下该机位棕榈带在 30–60 m 外，叶影落带内/树冠上，近景沙地本来无影）。
- **canopy proxy**（村景，hill/alpha 全关，仅 proxy ON/OFF）：top mean 9.11 / 102 213 px（调参前）；最终 2560 下 village top 7.84 / 542k px、aerial top 9.88 / 617k px。8 三角/树、6 顶点/树；日志 `Canopy shadow proxy: 18331 plants in 773 tiles, 101864 tris`——18331 是 `g_inst` 总数（含 5598 灌木），实际只对 **12 733 棵树**建椭球（12733×8 = 101 864 tris），灌木跳过。
- **hill**：pier 15.5h ON vs OFF = **0.000 / 0 px**（单元冲突修好后）；tLowSun 见上；`TW_HILLLOG=2` 探针（pier 机位）：pier(-75,-10) top=−19.6 occ=24 vis=1；beach(-15,-58) top=−17.0 vis=1；bay(-60,40) top=−22.4 vis=1；village(-62,-62) top=−16.7 vis=1；hill(-20,-150) top=−11.6 vis=1。即 16.2h/15.5h 海湾在参考算法下本来就是全亮；17.6h 时 +x 方向的岬角/山体在滩与海面投下局部阴影（tLowSun A/B 的 2.6k px 就是它 + proxy 树影）。

---

## 5. 山影实现与验证细节

- 参考 `TerrainGPU.js` 的 kernel 逐常数搬到 CPU（`hill_shadow.inc`）：对每个 4 m cell，`q = xz + dir*t`，`t=24, dt=6, dt*=1.22 ×24`，`top=max(h(q) − t·tanEl)`、`occ=t`；`w=occ*0.012+0.35`，`vis=smoothstep(−w,w,P.z−top)`。CPU 用 512² 4 m 高度网格双线性（参考用 4 m 高度纹理 + mip，等价但更准）；R32F→RG32F `(top,occ)`，shader 里 4 次 `texelFetch` 手动双线性（与参考 `terrainSunShadowAt` 一致）。
- 重新烘焙：`updateShadowCascades()` 每帧调用 `twHill::update(sunDirNow)`，仅当 key light 移动 > 0.0015 rad 或首次；`--shot` 固定 TOD 只烘一次（512²×24 步，未单独计时，在启动 warm-up 内）。16.2h 的 key 方向由公式得 `sunDir=(0.886, 0.088, 0.455)`、elev 27.1°；实测 log：pier 15.5h `sunDir = 0.789 0.151 0.596 elev = 36.5554 deg`，tLowSun 17.6h `sunDir = 0.989 -0.053 0.137 elev = 7.90226 deg`。
- 接入面：`sampleShadow()` 在级联块之后 `s *= twHillShadow(wp)`。所有已用 `sampleShadow` 的材质（terrain、village PBR、wood、prop、boat、whale、canopy/palm/fern/grass、ocean、fish/reef 直射）自动生效；与 `twCloudInShadow` 并列，互相独立（`TW_CLOUDSH=0` 不影响山影，反之亦然）。`TW_SHADOWS=0` 时 `sampleShadow` 仍返回 `s=1` 再乘山影 → 山影仍生效（与参考 `materialSunModulation` 独立于阴影贴图一致）。
- 日角/夜晚：key = 月亮时（日角 ≤ −0.07）用月亮方向烘焙；18.35h（日角 −0.04 但 horizon fade 使 sunColor=0）探针/截图均 no-op。**未**在 21h 夜景基线上重新验收（夜景基线是 M2 night 的，参考同样用 key 方向做 hill，预期有月影；如需夜景零变化可 `TW_HILLSHADOW=0`）。
- 已知近似：参考低日角还有地形草甸自阴影（`Terrain.js:140-143` 的 meadow 调制）和"岛影落到更远海面"的远距离效果，本包未做 meadow 调制；山影只含地形（树/林影由 proxy/alpha 负责）。tLowSun 下我们地形算法的遮挡量小于 ref-tLowSun 中的大片滩涂暗区（ref 的暗区主要来自林/山在更低高度角的投影 + 参考自己的场景差异）；当前 17.6h 只覆盖右岬角方向的局部条带。若 lead 希望 tLowSun 更接近 ref，可把 `STEPS`/`T0` 或树冠 proxy 的覆盖范围再标定（当前严格按参考 GT 常数）。

---

## 6. 踩坑记录（都已在最终版修复，供后续参考）

1. **子材质无法覆盖级联相机的 OVERRIDE 程序**：OSG `State::applyAttributeList` 中，父级 `OVERRIDE` 对只带 `OVERRIDE` 的子级仍胜出；必须 `ON|OVERRIDE|PROTECTED` 才能覆盖（源码注释 `"state from above cannot override this and below state"`）。`TW_SHADOWALPHA_DBG=1` 就是这个结论的对照实验。
2. **山影纹理单元 28 与海面 `sceneCopyDepth` 冲突**：ocean 把 `sceneCopyDepth` 绑在 unit 28；山影绑 28 后，海面把山影图当折射深度采样、山影把 scene copy 深度当 top/occ → 整片海湾被误判为阴影（boat2 在 16h 观测到 `sunLight.r≈0`，正是这个）。最终：`twHill::apply(ss)` 按 StateSet 选单元——默认 **5**（除 village PBR 外所有接收材质都空闲），village（占 5–8）用 **19**，再退 23/24；每 SS 一个 sampler uniform。修复后 pier hills ON/OFF = 0.000 diff。
3. **动态纹理换 Image 不生效**：最初每次烘焙换新 `osg::Image` + `dirtyTextureObject()`，材质 StateSet 持有同一 `Texture` 指针导致不重新 apply，shader 读到全 0（海面 z≈0 → vis≈0.5、水底 → 0）。改成持久 Image + `memcpy` + `img->dirty()`（boat wake 同款）。诊断：`TW_HILLLOG=2` 的 CPU 探针全 1 但画面全暗 → 定位为采样侧。
4. **共享几何的 shadow twin**：`Geometry` 没有 StateSet，StateSet 挂在 Geode 上；把同一 `Geometry*` 加到主 Geode 与 shadow Geode（不同 StateSet）即可，零额外 VBO。`TW_SHADOWALPHA_DBG` 证明 twin 确实被级联相机渲染。
5. **并行污染**：活动期间 boat2 的 `ocean.frag` 曾两次短暂 link 失败（`foamCol` / `dbgSunR`），导致一版 A/B 里海面变黑；已告知并确认修复，最终 `fin2-*/final3-*` 日志无任何 `glLinkProgram FAILED / error C`。最终数字全部取自修复后。

---

## 7. 性能（2560×1267；fps 取 `steady fps (frame 120+)`）

| 视图 | ON fps | OFF fps |
|---|---|---|
| beach | 42.02 | 37.41 |
| pier | 42.89 | 45.41 |
| aerial | 42.66 | 37.62 |
| village | 43.99 | 48.30 |

机器同时跑着 post2/boat2/life2 的 shot/build，off 侧 37.4–48.3 波动 > on 的 42–44，无法从 2560 数据精确归因。960 隔离 A/B（同一 exe、连续两拍）：`p-new-alpha` 47.85 vs `p-new-off` 51.73（palm alpha ≈ −3.9 fps）；`h5-pier-on` 45.99 vs `h5-pier-off` 47.07（hill ≈ −1 fps）；`t4-aerial-hill-on/off` 44.1 vs 48.8（噪声大）。综合估计新增阴影总代价 ~4–8 %，2560 仍 ≥42 fps，未塌陷；如需再省：`TW_CANOPYPROXY=0`（−102k tris 阴影 pass）或 `TW_ALPHASHADOW=0`。

---

## 8. 确定性 / 960 hash

```
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin-det1 -Res 960x540
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin-det2 -Res 960x540
```
- 两次 `fin-det1/2`：`9CF7D41046EE7E32…C540`（**逐字节一致**，默认机位，最终 exe）。
- 同 exe 全 OFF（`fin2-det-off`）：`9AB6FD49C20E6D55…7A69`。
- 基线（M1/M2 记录）：`1C32BB4B…B243`。
- 默认机位 ON vs OFF：仅 39 px 不同（max 16，mean 0.0001）→ 差异来自 default 机位边缘的少量树影；hash 相对基线变化主要来自同期其它 agent 的 post/boat/life/shader 改动（当前 exe 无法再剥离；阴影贡献 = 那 39 px）。

---

## 9. 已知限制 / 后续可做

1. **near canopy 没有走 alpha twin**：`shadow_alpha` mode 3 与 `canopy.inc` 的 near tile 已具备全部条件（leaf atlas 采样、`canopyNear`/`iDat`/`aVeg` 绑定、`TW_SHADOWALPHA_DBG` 可验），但默认用 **proxy** 统一代表全林（参考本身 near 65 m 内是叶卡投影、远冠 impostor 不投影；本端 near 覆盖只有相机 65 m/45 m 内，海滩/村/空中多数林冠在 near 之外，且 near 网格只活在相机附近、进阴影 pass 需动态同步）。若后续要"近树叶片影"，可在 `canopy.inc::update` 把 live tile 的 shadow twin（mode 3）同步进 `g_canopyShadow` 并在 `TW_CANOPYPROXY` 的 tile 级加"近处隐藏"避免双影。当前 proxy 8 三角/树 = 柔和冠影，近树没有叶级细节。
2. **proxy 对林冠自遮蔽偏强**：已从全尺寸缩到 0.82/0.80 并跳过灌木（aerial sky-band ΔR 从 −16.8 收到 −11.3，参考只比 OFF 暗 ~6.5）；仍略偏暗 → village/aerial RMSE +0.46/+0.80。可按需再缩或分距离淡出。
3. **蕨/幼棕默认不投影**（参考 understory `castShadow:false`）；`TW_FERNSHADOW=1` 可开（mode 2 已跑通，无报错）。
4. 低日角 gr 草甸自阴影（Terrain.js:140-143）未做；山影只含地形（无树/建筑）。
5. ref-palms 前景的棕榈长影在本端 `-View palms` 前景沙地看不到：本端该机位最近的高棕榈在 ~30 m 之外（带内叶影可见，A/B 55k px）；参考同机位近景有 15–20 m 大棕榈。属植被摆放/近景差异，不在本包范围。
6. 夜景（21h）未重新对拍；月 key 下会按月亮方向产生山影/树影（参考同构）。
7. 本次未改 tunables/panel（无阴影 A/B 面板项）；A/B 走 env。

---

## 10. 复现命令

```powershell
# build (final exe 00:25:36)
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1

# 2560 验收（默认 / 全 OFF）
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/final3-beach  -Res 2560x1267 -View beach
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/final3-beach-off -Res 2560x1267 -View beach -ExtraEnv 'TW_ALPHASHADOW=0;TW_CANOPYPROXY=0;TW_HILLSHADOW=0'
node tools/ref_capture/compare.mjs --view beach --port tmp/m2/shadow/final3-beach.bmp_0.bmp
# ... pier / village / aerial 同理

# 960 定向 A/B
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin2-palms -Res 960x540 -View palms
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin2-palms-off -Res 960x540 -View palms -ExtraEnv 'TW_ALPHASHADOW=0;TW_CANOPYPROXY=0;TW_HILLSHADOW=0'
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin2-village -Res 960x540 -View village
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin2-village-off -Res 960x540 -View village -ExtraEnv 'TW_ALPHASHADOW=0;TW_CANOPYPROXY=0;TW_HILLSHADOW=0'
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin2-tLowSun -Res 960x540 -View tLowSun
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin2-tLowSun-off -Res 960x540 -View tLowSun -ExtraEnv 'TW_ALPHASHADOW=0;TW_CANOPYPROXY=0;TW_HILLSHADOW=0'

# 山影探针 / 分项
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/h5-pier-on -Res 960x540 -View pier -ExtraEnv 'TW_CANOPYPROXY=0;TW_ALPHASHADOW=0;TW_HILLLOG=2'
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/h5-pier-off -Res 960x540 -View pier -ExtraEnv 'TW_HILLSHADOW=0;TW_CANOPYPROXY=0;TW_ALPHASHADOW=0'
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/palm-solid -Res 960x540 -View palms -ExtraEnv 'TW_SHADOWALPHA_DBG=1;TW_CANOPYPROXY=0;TW_HILLSHADOW=0'
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/palm-alpha -Res 960x540 -View palms -ExtraEnv 'TW_CANOPYPROXY=0;TW_HILLSHADOW=0'

# 确定性
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin-det1 -Res 960x540
powershell -File tools/shot.ps1 -Out tmp/m2/shadow/fin-det2 -Res 960x540
Get-FileHash tmp/m2/shadow/fin-det1.bmp_0.bmp,tmp/m2/shadow/fin-det2.bmp_0.bmp -Algorithm SHA256
```

## 11. 主要证据文件（`tmp/m2/shadow/`）

- 960 验收：`fin2-{palms,village,tLowSun,sunset,beach}.png` / `-off.png`；A/B 差图 `ab2-*.png`。
- 2560 验收：`final3-{beach,pier,village,aerial}.png` / `-off.png`；对照 `tmp/refstills/ref-*.png`。
- 分项：`palm-solid.png`、`palm-alpha.png`、`crop-palm-solid.png`、`crop-palm-alpha.png`、`h5-pier-on.png` / `h5-pier-off.png`（hill ON/OFF 完全相同）、`h5-pier-on.log`（`TW_HILLLOG=2` 探针）、`p-new-alpha/off.*`、`dbg-alpha-*`、`fernshadow-test.*`、`fin-det1/2.*`、`fin2-det-off.*`。
- 日志：`fin2-*.log`、`final3-*.log`（含 `Palm shadow casters` / `Canopy shadow proxy` / `Shadow casters` / `hill shadow` 行；无 shader link 错误）。
- 工具：`diffbmp.cjs`、`hillcheck.cjs`、`hillcheck2.cjs`、`map.cjs`（临时分析脚本，仅存于 tmp/m2/shadow/）。
