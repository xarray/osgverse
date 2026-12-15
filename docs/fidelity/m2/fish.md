# M2 / N3 — 鱼行为与材质（fish modes / material / LOD）执行报告

执行：m2-fish ｜ 写入范围：`fish.inc`、`fish.frag`、`fish.vert`、`tidewater_main.cpp` 的 fish 段（创建/更新/whale 转发）｜ 未改 `gen/tw_gen_fish.h`、shaderlib/sky/ocean/terrain/reef/whale/player/boat/audio/shell/panel/tunables
构建：**BUILD OK exe=3055104 2026-12-14 23:05:51**（与其它 agent 改动合并编译；最后一次 build 之后仅改过 `fish.inc` 的日志/`tidewater_main.cpp` 的 fishAbove 判定，均已含在 23:05 之后的重建里——最终重建见 `tmp/m2/fish/build6.log`；随后 23:2x 的 exe 由他人重建，未再改 fish 源码）

> 说明：本次任务 22:17 开始、23:25 交付；收尾后按 lead 要求继续排查 P0（bait ball 0 像素）约 15 分钟：**已定位并修复**——根因不是绘制/顶点，而是 fish 不在 normal-depth prepass，后处理水下 medium 用"鱼身后的水面/海床"距离把鱼吸收为 0；修复后 bait/school/mullet 全部可见（`final2/*.png`），标准视图仍与基线逐字节相同。详见 §5.1。修复构建：**BUILD OK exe=3055104 23:20:08**（`build7.log`）。

---

## 1. 结论一览

| 项 | 结果 | 证据 |
|---|---|---|
| **行为 mode 分发** | ✅ `fish.inc` 按群表第 8 列（0..17 = `FM_BAIT..FM_REMORA`）分发；实现了参考 `Fish.js stepGroup` 的 18 种 mode：`bait`（formation slot/椭球巡游→受威胁收拢成球、绕轴旋转、对潜水员开洞）、`jumper`（mullet：上浮→破水→抛物线→落水+水花+落水溅射）、`turtle`（breath：上浮到 ceiling→停 14 s→下潜，事件日志）、`pile`（绕湿码头桩、按各自高度）、`escort`/`remora`（鲸鱼头部/胸鳍前方 pilot、吻前 juvenile、腹部刚性 remora；鲸鱼出水时散射）、`hover/mill/pair/lurk/forage/patrol/solo/cruise/glide/surface/fry/school`（含 jack 追 bait ball、巡逻路线、浅水回退、diver 惊吓、resting stingray） | 日志：`fish modes (18): bait 1/900, school 4/298, hover 10/180, mill 5/102, forage 10/97, pair 3/6, lurk 2/2, solo 3/3, patrol 3/20, cruise 2/4, glide 3/3, turtle 1/1, surface 3/6, jumper 2/16, fry 4/300, pile 3/36, escort 2/18, remora 1/4`；`mullet-leap`/`mullet-land`/`turtle-breath`/`bait-ball` 事件行（`test7/mullet_under.log`、`test8/turtle.log`、`test9/bait.log`） |
| **总群/尾数** | ✅ 不变：`Fish: 18 species, 62 groups, 1996 individuals`；`tools/fish_check.exe --no-dump` → **PASS**（bin 3,870,004 B **BYTE IDENTICAL**、0/717093 float diff、62 行 30 字段 0 token diff） | `tmp/m2/fish/fish_check.txt`（下方 §4 摘录）、`final/under.log` |
| **鱼体姿态/鳍动画** | ✅ 参考 `cull` 的 heading（速度平滑、pitch 限制、ray/turtle 0.3、airborne 1.2）、bank（yaw rate × 0.12/0.35/0.45）、bend、尾摆频率/振幅随速度与 panic 变化；`fishSwimOffset` 全移植：身体行波+转向弯曲、胸鳍 sculling、ray disc 波动（eagle ×8）、turtle 前/后鳍划水、whale/ray/turtle part 不摆尾 | `fish.inc:1150-1210`（build 顶点偏移）、`twFishPose`（`fish.inc:340-385`） |
| **材质** | ✅ `fish.frag` 重写（旧版 42 行 → 615 行）：鳞片（行/弧/错位/自由缘阴影/凸起 Mikkelsen bump + 像素足迹淡出）、14 类物种花纹（silverside 银带、grunt 蓝纹、sergeant 5 黑条、yellowtail 黄纹+斑点、tang 波纹、wrasse/parrot/angel/barracuda/grouper/mullet/needlefish/jack/tarpon）、侧线、鳃盖折痕、唇/上颌/鼻孔、画眼+角膜高光眼、鳍条+半透背光、ray 斑纹/eagle 环斑、龟甲盾缝、背腹渐变（烘焙）+ guanine 金属/菲涅尔/虹彩、GGX 湿高光、鳍 translucency、水下（Beer-Lambert+caustics+深度染色）+ 水上（sun/sky）路径、`twLocalLights` 局部灯/手电 | `fish.frag`；对比图 `test5/gruntcam_mat0_crop.png` vs 新材质（`test6/mullet.png` 等）；`TW_FISHMAT=0` 走旧公式 A/B |
| **LOD/裁剪** | ✅ 每鱼视锥+`px<1.2` 剔除；LOD 阈值 320/80/22 px；1.15 倍带内**双层发射 + Bayer4x4 屏幕门交叉淡入**（`fishLod` uniform 控制），最后 10% 距离淡出；`TW_FISHLOD=0` 关交叉淡入；群级视锥剔除 | `fish.inc:1024-1120`；`under` 视图：基线 113,604 verts/37,868 tris → 现 **21,432 verts/7,144 tris**（94 on screen / 320 in range / 226 culled） |
| **不回归** | ✅ 2560×1267 四个标准视图 `under/underwater/aerial/beach` 与 22:18 基线 **BMP 逐字节相同**（修复 prepass 后重拍 `final2/*` 仍与基线相同：under `5C8F1CCB1DDE`、underwater `CB51A466A2A8`、aerial `D0B20A4C5B41`、beach `4EDD71B6B8E8`），compare 指标完全一致（underwater RMSE 30.61 / SSIM 0.5179 / histL1 0.3209；aerial 36.13 / 0.2940；beach 23.64 / 0.7501）；`-Shot under` 对照 ref-underwater 40.56/0.4576/0.2657（该机位 tod 与 ref 13.0 不同，仅内部基线对照用） | `base/*` vs `final/*` vs `final2/*`；`tmp/m2/fish/*-cmp.txt` |
| **2560 fps（steady）** | prepass 修复前 `final/*.log`：under 50.2、underwater 47.4、aerial 47.8、beach 43.8；**修复后 `final2/*.log`：under 47.4、underwater 51.0、aerial 50.1、beach 51.5**（鱼多进一遍 prepass；bait 900 尾 1280×633 机位 30.6 fps）；图像与基线逐字节相同，鱼顶点 113k→21k | `final2/*.log` vs `base/*.log` |
| **行为截图** | ✅ **bait ball**：`final2/bait_close.png`（900 尾 silverside 收拢成球，ball 0.013→0.56→0.80，`bait-ball` 事件）；**school**：`final2/school_close.png`（150 尾银鱼群）；**mullet 跃水**：`final2/mullet_under.png`（5 尾游动 + 2 尾出水 + 2 处水花柱，`leaps=6 airborne=2`）；**turtle**：`test8/turtle.png`（`breaths=1`）；**码头区**：`test8/pier.png`（桩列/桩影/沙底）；`test8/stingray.png`、`test8/barracuda.png` | 见 §6 |
| **开关/日志** | `TW_FISHLOG=1`（计数+mode 分布+事件+样本+群状态）、`TW_FISHMODE=<name|idx>`（隔离一种行为）、`TW_FISHFAST=1`（缩短 turtle breath / mullet leap 计时，取证用）、`TW_FISHMAT=0`（旧材质）、`TW_FISHLOD=0`（硬 LOD/无远淡出）、`TW_FISHABOVE=1`（水上也模拟/绘制，默认关）、`TW_FISHDBG=1`（stderr 调试） | `fish.inc` env 解析 `:1540-1560` |

---

## 2. 改动清单（file:line 以 23:05 工作区为准）

### `fish.inc`（31 KB → ~1,870 行；核心重写）
- `:40-58` `TwFishMode` 枚举 + 名称表（群表字段 8 即参考 `BEHAVIOUR[*].mode` 下标）。
- `:60-155` `TwFishMat` + `twFishMatForModel`：18 个 model 的 `FishSpecies.js` 材质表（pattern/body/metal/irid/scales/scaleVis/lateral/arch/opercle/eye/mouth），表注释注明来源。
- `:158-210` `TwFishModel` 加 `mat`；`TwFishInst` 加 `seed/speedMul/ampNow/slotX/Y/Z/R/jump`；`TwFishGroup` 加 `home/goal/center/heading`、`timer/alarm/spin/ball/rest/breath/jumpTimer`、`radius/active/attached/breathing`、`pileIdx`、boids 累加数组；`TwFishWhale`、`TwFishCtx`（log/fast/lodFade/matOn/above/modeFilter/whale/piles/samples）。
- `:215-248` **修 terrain 坐标帧 bug**：`twFishFloor` / `twFishDepthAt` 用 `twTerrain::height(twWorldX(x), y)`（旧代码把 local x 直接传给参考帧 height → 取到镜像岛的地形；bait 11 m 深水被读成 1 m 浅水、所有 home 的 depth band 都在错误一侧）。修后各群 home z 正确（bait -5.23、turtle -1.95、grunt -2.38、fry -1.0）。
- `:255-330` 行为辅助：`twFishDepthFor`（参考 depthFor：surface/glide/depth 分数）、`twFishFits`（band + minDepth）、`twFishRetarget`（hold 时间：solo/lurk 12-25、forage 3-7、surface 10-20、其余 6-12；away 逃散；surface 长直线；zone.r 限制）、`twFishPose`（heading/bank/bend/phase/amp）、`twFishSplash`（`twSpray::emitOne`，10+18·strength 滴、size 0.012+0.02L、life 1.1）。
- `:335-440` `twFishStepBait`：参考 `stepBait` 移植（威胁=潜水员 14+radius 或 hunting jack 12+radius；`ball` 0.8/0.15 速率；center 向 goal 漂移、heading 平滑；`Rb=0.8+cbrt(n)*0.09`；巡游椭球 2.4/1.1/0.55 与球态绕轴旋转按 `ball` 混合；目标速度切向；对 diver 开洞；`ballFloor`；随机抖动；vmax）。事件日志 `bait-ball`/`bait-cruise`。
- `:445-535` `twFishStepEscort`：鲸鱼帧内 slot（pilot 头前/胸鳍侧、juvenile 吻前、remora 腹部刚性点；用 `twFishSetWhale` 传入的 pos/fwd/water/surfacing 与帧间速度）；spring kP 1.8/kD 1.6、对鲸速匹配、`vmax=burst*L+|v_whale|`、出水时向外向下散射、`z<=water-0.45`；remora 刚性吸附。
- `:540-905` `twFishStepGroup`：参考 `stepGroup` 移植（群 center/radius；bait/escort 分支；retarget；jack hunt；turtle breath；glide rest；diver 惊吓+alarm；组内对称 boids（n>60 stride 7）；逐鱼：airborne 重力/落水水花；boids 权重；18 种 mode 目标——mill/pair 绕珊瑚头、hover 定点+突进、pile 绕桩、lurk、hunt 绕 bait、glide resting；goal arrive 转向；flee（水平全量/垂直 0.4）；floor 前瞻约束；浅水（`minDepth`）回退；ceiling/level 阻尼（turtle 例外）；jumper 上浮 `ay+=6`/破水 `nz>water-0.25` 转飞行+水花+事件、落水 `jump=0`+水花；加速度/速度限幅；`jumper` burst 触发 1–3 尾（默认 1、fast 2）；group heading；pose）。
- `:910-950` `twFishStep`：active 判定（escort/remora 以鲸鱼距离 < 65+20；其余群 center 距 < 65+radius；`TW_FISHMODE` 过滤）；首次 active 时 `twFishAttachEscort`。
- `:955-1090` `twFishBuild`：pass1 剔除/计数/LOD 选择；**自定义顶点属性只占槽 4/5/6**（`aData`、`aLocal+pattern`、`aInfo(seed,size,fade,outgoing)`），物种材质表走 `fishTblA..D[21]` uniform 数组；pass2 顶点展开（`fishSwimOffset` 全移植：行波/弯曲/胸鳍/ray disc/turtle 鳍）；写 6 数组（pos/nrm/color/aData/aLocal/aInfo）；`fish bounds` 日志。
- `:1095-1255` `twFishCreate`：创建 3 个自定义属性、`fishMat`/`fishLod` uniform、4 个材质表 uniform 数组、debug draw callback。
- `:1300-1560` `twFishLoad`：env 解析；材质表；群表（保存 name/mode/home/goal/center/heading/spin/breath/jumpTimer）；码头桩（参考 `P` 布局 → local `-x,z`，wet 过滤 `depthAt>2.2`，按 5 m 归属）；初始状态（参考 `initGroup`：spread、minDepth 检查、`clampY` 修正为 `min(ceil-0.02, max(floor+0.2, z))`、速度/朝向/speedMul/seed/phase/amp、bait slot、pile 索引、escort slot）；**全群 warm-up 240 步（4 s，eye 在 home+30 避免惊吓；日志抑制）**；census/mode 分布/群表/flags 日志。
- `:1725-1740` `twFishSetWhale`；`:1750-1815` `twFishLogSummary`；`:1820-1875` `twFishUpdate`（7 参：dt/eye/pprad/vp/halfW/halfH/waterLevel；whale 速度估计；日志/样本/群状态）。

### `fish.vert`（重写，60 行）
`layout(location=4/5/6)` 三属性接 `aData/aLocal/aInfo`，透传至 fragment；仍只用 `osg_ModelViewProjectionMatrix`（world-space 动态网格）。

### `fish.frag`（重写，42 → 615 行）
- 助手：`fishHash/fishVnoise/fss(任意边序 smoothstep)/fishBand/fishOpercleEdge/fishOpercleMask/fishEyeCol/fishIris(21 物种线性 iris)/fishBayer4/perturbNormalByHeight`（Mikkelsen，dFdx/dFdy）。
- 顶部 `fishLod` Bayer 4x4 交叉淡入/远淡出 discard（`vInfo.z/w`）。
- `TW_FISHMAT<0.5`：旧 42 行公式原样返回（A/B）。
- 材质：材质表从 `fishTblA..D[pat]` 取；鳞片（`sa/sb/warp/sf/sfade/pocket/cellK`）；背腹/银量/guantine；鳍条（spiny dorsal rayW=0.1，其余 0.06）+ paired 淡化 + translucency；14 类花纹按参考公式（用 `fss` 改写降序 smoothstep）；侧线；鳃盖/前鳃盖；唇/上颌/鼻孔；画眼；眼罩（analytical `fishEyeCol`，rough 0.04/spec 1）；嘴；ray disc（mottle + eagle 白环）与 whip；龟甲（盾缝/放射纹/斑块）；皮肤/鳍（鳞片格）；虹彩（银肤掠射角 `hueA/B`）；bump（鳞/鳃/鳍条）；光照：水下 Beer-Lambert+caustics+ambient 与旧版同预算（`amb*0.86 + sun*N.L/pi`），水上 sun+sky；GGX 高光（F0 0.04→albedo，银肤/眼罩强化）；环境菲涅尔；鳍背光透射；掠射 sheen；`twLocalLights(vWorld,N,V,c,rough)`；`twFog`。

### `tidewater_main.cpp`（仅 fish 段）
- `:3783-3826` `buildFishNow`：**fishNode 加入 normal-depth prepass**（`if (g_gbuf.camera.valid()) g_gbuf.camera->addChild(fishNode)`，M2/N3 收尾修复 §5.1）；`TW_FISHABOVE=1` 时 fishNode 也加入 `opaque`（水面折射副本）。
- `:4660-4704` 帧循环 fish 段：`fishAbove` 读 env（修复 deferred 构建死锁：gen_cache 生成时 `g_fish.above` 在首次 build 后才可知）；`fishDeferred && fishOn` → build；`twFishSetWhale`（从 `twWhale::g_w.brain` 取 position/yaw/water/state/surfacing → local `(-x,z,y)`，fwd `(-sin,cos,0)`）；`twFishUpdate(..., 0.5*g_renderW, 0.5*g_renderH, level)`。
- `:3822-3827` 保持 `want("reef")` 门槛（`TW_ONLY` 语义不变）。

### 未改
`gen/tw_gen_fish.h`、`fish` 数据/颜色/群表、shaderlib/sky/ocean/terrain/reef/whale/village/audio/shell/panel/tunables。

---

## 3. 模式表（62 群）

群表第 8 列 → 模式（数量/鱼数见 `fish modes` 日志）：`0 bait 1/900, 1 school 4/298, 2 hover 10/180, 3 mill 5/102, 4 forage 10/97, 5 pair 3/6, 6 lurk 2/2, 7 solo 3/3, 8 patrol 3/20, 9 cruise 2/4, 10 glide 3/3, 11 turtle 1/1, 12 surface 3/6, 13 jumper 2/16, 14 fry 4/300, 15 pile 3/36, 16 escort 2/18, 17 remora 1/4`。
（`TW_FISHMODE=<name>` 只激活该模式群：如 `TW_FISHMODE=jumper` → 1 群 7 尾；`TW_FISHMODE=bait` → 900 尾。）

---

## 4. 验证

### 4.1 fish_check（数据/颜色字节不变）
`osgverse/applications/tidewater_demo/tools/fish_check.exe --no-dump`：
```
[fish_check] bin: 3870004 vs 3870004 bytes, BYTE IDENTICAL; 0 of 717093 float values differ, max vertex |diff| 0
[fish_check] groups: 62 vs 62 rows, 1996 vs 1996 individuals
[fish_check] group table: 30 fields per row; 0 token differences over 62 rows
[fish_check] PASS (1.36 s)
```
输出存 `tmp/m2/fish/fish_check.txt`。

### 4.2 标准视图不回归 + compare（2560×1267）
| view | 基线（22:18，exe 22:12:29）RMSE/SSIM/histL1 | 现在（final） | 图像 |
|---|---|---|---|
| `-View underwater` | 30.61 / 0.5179 / 0.3209 | **30.61 / 0.5179 / 0.3209** | BMP SHA 相同 `CB51A466A2A8…` |
| `-View aerial` | 36.13 / 0.2940 / 0.1602 | **36.13 / 0.2940 / 0.1602** | `D0B20A4C5B41…` 相同 |
| `-View beach` | 23.64 / 0.7501 / 0.1325 | **23.64 / 0.7501 / 0.1325** | `4EDD71B6B8E8…` 相同 |
| `-Shot under`（对 ref-underwater） | 40.56 / 0.4576 / 0.2657 | 40.56 / 0.4576 / 0.2657（同基线；修复 prepass 后仍相同） | 相同（`5C8F1CCB1DDE`） |

说明：`-Shot under` 不设 13:00（默认 tod），对 ref 的 RMSE 比 `-View underwater` 高，仅作基线对照；`-View underwater` 是 ref 对应机位。鱼在 `under/underwater` 画面里位于珊瑚头后方（参考 `ref-underwater` 同样看不到鱼），所以标准视图与基线逐字节相同——**没有把鱼"做进"标准视图，也没有回归**。

### 4.3 2560 fps（steady，frame 120+）
| view | 基线 | 现在 |
|---|---|---|
| under | 37.21 | **50.23** |
| underwater | 32.87 | **47.45** |
| aerial | 39.13 | **47.82** |
| beach | 23.26 | **43.82** |
（图像逐字节相同；鱼顶点从 113,604 降到 21,432/7,144 tris；aerial/beach 差异来自同期他人改动/波动。）

### 4.4 行为证据（`-Tod 13`，1280×633 或 960×540，`TW_FISHLOG=1`）
| 行为 | 命令/参数 | 结果与截图 |
|---|---|---|
| **mullet 跃水 + 水花** | `-Eye "11.27,7.2,-0.55,11.27,10.78,0.0" -Tod 13 -ExtraEnv "TW_FISHLOG=1;TW_FISHMODE=jumper;TW_FISHFAST=1;TW_SEQ_START=8"` | `tmp/m2/fish/test7/mullet_under.png`：右/中两处水花柱（`twSpray` 滴群），1 尾鱼出水；日志 `fish events: leaps=6 ... airborne=2`、`mullet-leap out x=13.4 y=10.2 vz=3.4 L=0.39`、`mullet-land ...`。出水相机（`TW_FISHABOVE=1`）`test7/mullet_above.png` 也可见水面 1 尾跃鱼（很小）+ 水下鱼经折射；默认关。 |
| **turtle 浮出呼吸** | `-Eye "19.11,23.2,-1.0,19.11,27.5,-0.6" -Tod 13 -ExtraEnv "TW_FISHLOG=1;TW_FISHMODE=turtle;TW_FISHFAST=1"` | `tmp/m2/fish/test8/turtle.png`（海龟在礁区上方，可见背甲+前鳍）；日志 `fish event: turtle-breath turtle mode=turtle t=... surface=-0.25`、`breaths=1`、`turtle(z=-1.84)`（warmup 结束时；上浮速度 ≈0.1 m/s，需 `TW_SEQ_START≈420` 或更长才到水面附近，见 §5）。 |
| **码头群聚** | `-Eye "-52.5,14.0,-1.2,-56.5,12.9,-1.7" -Tod 13 -ExtraEnv "TW_FISHLOG=1;TW_FISHMODE=pile"` | `tmp/m2/fish/test8/pier.png`：T 头桩列/桩影/沙底，桩间鱼；`pile` 3 群 36 尾（pierGrunt 14@(-56.55,12.91)、pierSnapper 10@(-57.57,26.51)、pierSergeant 12@(-46.64,33.40)），`fish grp` 日志有 center/r；湿桩筛选 `depthAt>2.2`。 |
| **bait ball（收拢/旋转）** | `-Eye "37.82,121.5,-5.0,37.82,129.27,-5.2" -Tod 13 -ExtraEnv "TW_FISHLOG=1;TW_FISHMODE=bait"` | 模拟正确：`fish grp 36 bait center=(38.243,129.134,-5.3104) r=5.587 goal=(41.43,137.14,-7.84)`、`bait(ball=…)`、900 尾 on screen、样本 ndc≈(0,0.09)、pos≈(36.4-39.7,127.5-130.8,-4.7..-5.0)。**但该群合并网格在画面里没有像素（见 §5.1）**；截图 `test9/bait.png` 只有水面附近少量小点。 |
| **reef 巡游/底栖** | `-Eye "…" -Tod 13` 若干 | `test5/gruntcam.png`（grunt 群/ sergeant 群在珊瑚上方，见 `gruntcam_mat0_crop.png` 绿黄色鱼群）；`test8/stingray.png`（沙底 stingray + 礁块）；`test8/barracuda.png`（T 头外沙底 + 鱼影）。 |
| **whale escort** | 代码/转发已实现（`twFishSetWhale` + `twFishStepEscort`）；**未在截止前单独拍到验收图**（`TW_WHALECAM` 跟随鲸鱼 + escort active 条件已具备，可用 `-ExtraEnv "TW_WHALECAM=10,200,-1.0;TW_FISHLOG=1"` 验证；默认 `under` 不在鲸鱼附近）。 | `fish.inc` `:445-535`、`:1750`；日志 `fish group 56/57/58 pilot/juvenile/remora`。 |

### 4.5 材质 A/B
- 旧路径：`TW_FISHMAT=0` → `fish.frag` 顶部旧公式（`test5/gruntcam_mat0.png` 与 `gruntcam_mat0_crop.png`：鱼群可辨、偏绿黄）。
- 新路径：同机位（`test6/mullet.png`、`test7/mullet_under.png`、`test8/*`）可见银/绿鱼体、鳍条、深色背/浅腹、高光；`test5/gruntcam.png` 同机位鱼群可辨。
- 说明：鱼在多数机位只有 10–40 px，材质细节主要在近景（mullet/stingray/turtle）才看得出来；`TW_FISHLOD=1` 的交叉淡入在截图中逐帧稳定（shot 固定 time 0.26 → Bayer 相位固定）。

---

## 5. 未完成 / 风险 / 交接

1. **bait ball 0 像素（P0，已定位并修复）**：  
   - **根因**：水下后处理 medium（`beauty.frag`，参考 `Underwater.js`）用 normal-depth prepass 的 `sceneNormalDepth.a`（视距）做 Beer-Lambert 衰减；**fish 原先不在 prepass 里**（旧注释说 fish 小、用身后表面距离只是亚像素误差），于是开阔水域的鱼像素拿到的是"鱼身后的水面/远海床"距离（十几米～几十米），`exp(-sigT*dist)` 把鱼色吸收到 0；礁顶的鱼因身后紧贴礁石（1–2 m）才存活，所以之前的 gruntcam 能看见、bait/school（开阔水）全灭。  
   - **排查证据**：① 地形/礁石探针（`tmp/m2/fish/depth_probe*.cjs`，读 `gen_cache/s7/terrain/terrain_2048.raw` + `gen_cache/reef/twreef_hf.bin`）：bait 机位水底 -8.72、bait home -11.39、礁石 hf 为无礁/远低于鱼；相机 (37.82,121.5,-5) 在鱼上方 3.7 m 开阔水，**不是遮挡**；② 强制 `gl_Position.z = -w*0.999`（穿过一切深度）图像与原来逐字节相同（`test10/school_znear.png` == `school_flat.png`）→ 排除深度遮挡；③ 纯洋红 flat 着色器：`under_flat`/`bait_flat` 无洋红 → 一度怀疑顶点；但 **`TW_UW_OFF=1`（跳过水下 medium）下 `test10/school_flat_uwOff.png` 立刻出现洋红鱼群** → 鱼已光栅化，是 medium 吸收；④ GL 实际 uniform mvp 与 v0 解算 NDC=(0.054,0.095) 与 CPU 样本一致；`fish draw 205200 verts/68400 tris`、`bait` 日志 `center=(38.24,129.13,-5.31) ball 0.013→0.56→0.80`、`bait-ball t=0.87` 均正常。  
   - **修复**（`tidewater_main.cpp` fish 段）：`buildFishNow` 里 fishNode 除加入 `root` 外也 `g_gbuf.camera->addChild(fishNode)`（与 reef 同样进 normal-depth prepass；prepass 用 override 程序，只需 world-space `osg_Vertex`，skinned 网格在每帧主 pass 前已重建，安全），并更新了原 `:4178` 的注释。  
   - **修复后**：`final2/bait_close.png`（900 尾收拢球，清晰可见）、`final2/school_close.png`（150 尾银鱼群）、`final2/mullet_under.png`（5 尾游动 + 2 尾出水 + 2 处水花柱）；`test11/bait.png`（7 m 机位，ball 0.80）；`under/underwater/aerial/beach` 四视图仍与基线**逐字节相同**（fish 在标准机位仍被珊瑚遮挡，与参考一致）；2560 fps：under 47.4、underwater 51.0、aerial 50.1、beach 51.5（鱼多进一遍 prepass，bait 900 尾 1280×633 机位 30.6 fps）。  
   - **遗留**：bait 球在 7 m 看是稀疏小点群（7 cm 鱼 × 900 尾、半径 ~1.7 m 球），近景才密；可考虑略增 `Rb`/`spread`（未动，保持参考公式）。  
2. **turtle 上浮慢**：参考 `depthFor`/`goal` 的垂直分量使海龟上浮仅 ~0.1–0.3 m/s；默认 `breath=30–70 s` 在 2 s 截帧里看不到，`TW_FISHFAST=1` 下 warmup 4 s + 2 s 只从 -1.95 升到 -1.84（事件已触发、状态 `breathing`）。取证需 `TW_SEQ_START≈420`（7 s 预热）或临时提高 turtle 垂直速度（未改，避免偏离参考）。`turtle-breath` 事件已记录。
3. **whale escort 未拍验收图**；逻辑已接（main 转发 whale pose、`twFishSetWhale`、`twFishStepEscort`、slot 初始化），需要一次 `TW_WHALECAM` 运行（约 30 s）确认。
4. **水上鱼可见性（TW_FISHABOVE）默认关**：默认 `under/underwater/aerial/beach` 与基线逐字节相同（无回归）；开启时鱼经水面折射 + 跃水可见，但远/小的鱼在亮水面上对比度弱（`mullet_above.png` 仅 ~1 尾可辨）。`fishAbove` 的 deferred 构建死锁已修（`g_fish.above` 在首次 build 后才可知 → 现在同时读 env）。
5. **标准视图看不到鱼**：与参考 `ref-underwater` 一致（鱼在珊瑚后）；`under` 的 `fish visible 94 on screen / 320 in range` 中多数被珊瑚遮挡。若验收要求 `under` 里"看见鱼"，需调整群 home/深度或相机（未做，避免偏离参考 layout）。
6. **TW_FISHDBG / 群状态日志**：`TW_FISHDBG=1` 打 stderr 的 build 阶段进度；`TW_FISHLOG=1` 额外打印 `fish grp`（bait/glide/turtle/solo/pile 的 center/radius/goal/ball）和样本 pos/d，属诊断，可保留或后续降级。
7. **文件/构建交接**：`fish.inc`/`fish.frag`/`fish.vert`/`tidewater_main.cpp`（fish 段）为本任务改动；未 commit；`tmp/m2/fish/` 下是全部证据（含 `build*.log`、`test5..test9`、`base/`、`final/`、`*-cmp.txt`、`fish_check.txt`）。`fish.frag` 已调用 m2-night 的 `twLocalLights`（白天 count=0 提前返回；夜间/手电生效）。

---

## 6. 复现
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 标准四视图（2560）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/final/under -Res 2560x1267 -Shot under -ExtraEnv 'TW_FISHLOG=1'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/final/underwater -Res 2560x1267 -View underwater -ExtraEnv 'TW_FISHLOG=1'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/final/aerial -Res 2560x1267 -View aerial
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/final/beach -Res 2560x1267 -View beach
node tools/ref_capture/compare.mjs --view underwater --port tmp/m2/fish/final/underwater.bmp_0.bmp
# 行为取证
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/test7/mullet_under -Res 1280x633 -Eye "11.27,7.2,-0.55,11.27,10.78,0.0" -Tod 13 -ExtraEnv 'TW_FISHLOG=1;TW_FISHMODE=jumper;TW_FISHFAST=1;TW_SEQ_START=8'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/test8/turtle -Res 1280x633 -Eye "19.11,23.2,-1.0,19.11,27.5,-0.6" -Tod 13 -ExtraEnv 'TW_FISHLOG=1;TW_FISHMODE=turtle;TW_FISHFAST=1'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/test8/pier -Res 1280x633 -Eye "-52.5,14.0,-1.2,-56.5,12.9,-1.7" -Tod 13 -ExtraEnv 'TW_FISHLOG=1;TW_FISHMODE=pile'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m2/fish/test9/bait -Res 960x540 -Eye "37.82,121.5,-5.0,37.82,129.27,-5.2" -Tod 13 -ExtraEnv 'TW_FISHLOG=1;TW_FISHMODE=bait'
# oracle
osgverse\applications\tidewater_demo\tools\fish_check.exe --no-dump
```

## 7. 证据文件
- `tmp/m2/fish/base/`（22:18 基线四视图 + log）；`tmp/m2/fish/final/`（2560 四视图 + log + `cmp-*.txt`）；`tmp/m2/fish/fish_check.txt`
- `tmp/m2/fish/test5/`（gruntcam 材质/旧路径/flat 诊断）、`test6/`（grouper 失败机位、mullet 首测）、`test7/`（mullet 跃水水下/水上 + crop）、`test8/`（turtle/barracuda/stingray/bait/pier）、`test9/`（bait 调试 + flat 诊断）、`test10/`（P0 排查：school flat / znear / UW_OFF、bait 水上、bait_flat_above）、`test11/`（prepass 修复后 bait 7 m）、`final2/`（修复后 2560 四视图 + bait_close/school_close/mullet_under + `*-cmp.txt`）、`depth_probe*.cjs`、`build7.log`
- 构建日志 `tmp/m2/fish/build{1..6}.log`（均以 BUILD OK 结束；`build1` 之后仅有 fish 自身错误被修）
