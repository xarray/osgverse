# M2 N9 尾迹 / 船材质（WakeSim 并入海面 + boat 材质）报告

- 任务：task-26（M2 Wave4，N9）；工作目录 `D:\BaiduSyncdisk\wmj_work\XJ\OSG`；HEAD `a45f9f73`；**未 commit**（与其它 agent 共享工作树，由 lead 统一提交）。
- 改动文件（仅这些）：新建 `osgverse/applications/tidewater_demo/wake_sim.inc`；改 `boat.inc`、`boat.frag`、`boat.vert`、`ocean.frag`、`tunables.inc`（仅 `wake/boatMat` 两变量+env）、`tidewater_main.cpp`（仅 boat/wake 段：`3925-3931`；其它 diff 是 shadow2/life2 的）。未改 whale/whalewake、post/shaderlib/terrain/village/veg/audio/player/shell/fish。
- 验收 exe：**23:47:29 首次 build 绿**（含 boat 零报错）；最终截图在 **00:19:13** 的 exe（3,097,088 B）上抓取；抓取期间别的 agent 又在 00:25:36 重编过 exe（post2/shadow2 改动），**合并后请用最终 exe 复跑下列命令**。构建日志：`tmp/m2/build3.log` 早期失败为并行 agent 半成品（birds/vegetation），与 boat 无关；boat 编译错误均已修（见 §5）。
- **复验（00:25:36 当前 exe，3,097,088 B，build 绿）**：`final2_wake_on.png` 与 `final_wake_on.png` 逐字节相同（RMSE 0.00）；`final2_boatHelm256.png` vs `final_boatHelm256.png` RMSE 1.34 / 0.06% 像素，ref 对拍 **RMSE 34.59 / SSIM 0.4714**；fps：boatHelm 2560 **42.9**、wake 1280 **18.1**。
- 产物目录：`tmp/m2/boat/`（截图 `final_*.png`、对拍 `cmp-*.png`、A/B 与调试 `wake_*`, `dbg*`, `fish_*`, `cur_*`；日志 `.log`；小工具 `bmpdiff.cjs`）。

## 1. WakeSim：尾迹并入 ocean（P0）

### 1.1 现状 vs 参考
- 参考 `reference/src/ocean/WakeSim.js`：512²/0.4 m 线性自由面谱模拟（精确色散 `|k|tanh(|k|d)`、4 个深度算子、FFT）输出 `(h, dh/dx, dh/dz, foam)` + aeration；`WaterSurface.js:309-312` 消费：`slopes += w.slopes; foamSum += w.foam; aeration += w.aeration`。
- P15 port 已把 **foam / aeration / turbulence** 场（船尾 wash、螺旋桨 race、船首带、Kelvin 臂、break-up，`hull-immersion` 图同参考）逐式移植到 CPU 256²/1 m 窗口（`boat.inc wakeUpdate`），但只画成一张平贴片 `boatwake.frag`（无波面法线、无粗糙度/白水合成 → “贴纸”）。
- 本次补上 **free-surface（斜率）** 并把三通道全部并入 `ocean.frag`：
  - `wake_sim.inc`（新）：稳态深水 Kelvin 近似，CPU 生成 (dh/dx, dh/dz)：
    - 近场 3.6 m 短波（船尾后 ~7 m 衰减，`wake_sim.inc:88-96`）；
    - 横向波：`k_T=2π/λ_T`，`λ_T=clamp(2πU²/g, 7, 24 m)`（同参考深水色散；限幅是为在 256 m 窗口/演示航速下可读）（`:98-107`）；
    - 发散波：两条 Kelvin 臂（19.47°，波矢 35.26°），`k_D=1.5 k_T`（cusp 波长 = 2/3 横向波），沿臂高斯包络 + `exp(-aft/40)`（`:109-123`）；
    - 船体 footprint 内（`hull.at`）与静止时置 0；斜坡由航速 ramp（`speedK`）。
  - `boat.inc:968 wakeTexture`：R=foam/2，G=aer/1.4，**B/A = 0.5+0.5·slope**（世界系 x/z，clamp ±1）；`wakeClearSlopes`（`:1018`）在停泊睡眠时把 B/A 复位 128，避免波面冻结；`wakeBuildSheet()` 仅在 `TW_WAKE=0` 时构建（`:1427`，省掉每帧 6k quad + 水面高度查询）。
  - 窗口：`wakeUpdate` 原有的 256×1 m 随船窗口（世界系）；`uWakeRect = (wOx·cell, wOz·cell, 1/256, 0)` 每帧写（`boat.inc:1439`）。
  - `boat.inc:1726 bindOceanWake(g_oceanSS)`：把 `wakeTex`(unit 29，ocean StateSet 上空闲)、`twWake=1`、`twWakeRect` 绑到 ocean；main `tidewater_main.cpp:3925-3931` 在 boat 建好后调用；`TW_WAKE=0` 时不绑、不建 sheet 以外的东西，把旧 `wakeNode()` 加回 root（旧贴片行为）。
  - `ocean.frag`：
    - `:68-70` 新 uniform；`:378-402` 采样：`field xy = (-vWorld.x, vWorld.y)`（参考系 `x_ref,z_ref` ↔ 场景 `local=(-x, z, y)` 的映射，**关键坑**），窗口内 `smoothstep(0,0.10,edge)` 长淡出（对应参考 `wakeFadeLong`，256 m 窗口外缘 ~25 m），`slopes += ws*1.25`；
    - `:474` `foamSum += min(wakeFoam*0.50, 0.62)`（参考是 `foamSum += w.foam` 直接相加；直接加原场峰值 ~2 会把整条航迹变成实心白带，压到 <1 让泡沫 lace 撕裂、曝气水透出来；A/B 见 §1.3）；
    - `:545` `aer = clamp((shoreFoam+edgeFoam)*1.2 + simFoam*0.7 + wakeAer*0.8)`（曝气进入 `sigS`/backscatter → 尾迹核心的乳白青绿）；
    - `:977-979` `TW_WATER_DEBUG=50` = (wakeFoam, wakeAer, |slope|)；`51` = foamCol；`52` = (foam, sunLight.r, wakeFoam)（调试用，均在作用域内）。
  - 泡沫/曝气仍在世界系残留衰减（原 `wakeUpdate` 逻辑未改），波面随船（转向时 V 随船摆，旧泡沫留在水里）——与参考“h 世界系传播 + 泡沫留在原地”的差别见 §4。

### 1.2 验证 / A/B（1280×720，`TW_BOAT_PATH=sea;TW_BOAT_SKIP=6;TW_BOATCAM=17,12,6`；`TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1`）
场景：船离泊后沿 demo S 弯航行 ~8 s（log：speed ~9.7 m/s，`wakeFoam` 峰值 1.69，`sprayEmitted` 1.5 万），追尾机位。

| 文件 | 内容 | 说明 |
|---|---|---|
| `final_wake_on.png` | **默认（TW_WAKE=1）** | 船尾清晰白色泡沫带（近船密、向后撕裂成 lace）+ 核心曝气青绿 + 波面法线扰动；尾迹从船尾拖出、与海面泡沫/白水同一套 `foam`/`aer` 通道（不再有独立贴片） |
| `final_wake_legacy.png` | `TW_WAKE=0` 旧 `boatwake` 贴片 | 旧外观（略透明、有纹理）；用于回退 A/B |
| `final_wake_hloff.png` | `TW_HILLSHADOW=0` | **与 `final_wake_on` 逐字节相同**（sha256 同 `C6DFE30504A9`）→ 当前 exe 上 hill shadow 不再盖住该水域 |
| `wake_on_hl.png` / `wake_off_hl.png` / `wake_off.png` | 08:xx 过程中间 A/B（hill shadow 未修时） | `wake_on_hl`（hill off）白尾迹；`wake_off`（TW_WAKE=0）旧贴片；`wake_on2.png` 为坐标系修复后 |
| `wake_dbg50b.png` / `dbg26.png` / `dbg5.png` / `dbg27.png` | 调试视图 | 50 显示场到达海面（黄=foam+aer、紫边=slope 强区）；5=foam；26=(coverage,foam,ww)；27=aer |
| `wake_drv_on/legacy` | hill shadow 修复前的默认/旧贴片 | 默认当时偏暗蓝（hill shadow 把水体直射光压到 0，见 §5.3） |

定量（`bmpdiff.cjs`，全帧 RGB）：
- `final_wake_on` vs `final_wake_legacy`：RMSE **14.88**、MAE 4.97、changed>30 = **6.86%**（差异集中在航迹区；即 A/B 开关确实生效）。
- `final_wake_on` vs `final_wake_hloff`：RMSE 0.00（hill shadow 已不干扰）。
- 性能：同机位 1280×720 稳态 fps：`final_wake_on` **17.4**、`final_wake_hloff` 17.6、`final_wake_legacy` 17.7（该机位本身受近景海面+spray 限制，与尾迹无关；`TW_WAKE=1` 不比旧贴片慢，因为省掉了 sheet 构建；CPU 新增仅 256² 循环内 ~2.5k 格写 B/A，`wakeKelvinSlopes` 只对 ~84 m 半径内的 cell 调 sin/exp）。`TW_WAKE=0` 与 `TW_WAKE=1` 在停泊的 `boatFish` 机位差异仅 RMSE 4.38 / 0.22% 像素（尾迹在停泊时正确淡出/无残留）。
- 尾迹随船行进/停泊：`TW_BOAT_SKIP=6` 时已有长航迹；`benchPose`/停泊时 `wakeSleep`→B/A 复位、无新泡沫；`final_boatHelm256`/`final_boatFish256` 中无尾迹残留。
- 失败/坑（已修）：
  1. **坐标镜像**：场在参考系 `x_ref`，ocean 世界是 `-x_ref`；最初用 `vWorld.xy` 采样 → 尾迹整体落在错误一侧（`TW_WATER_DEBUG=50` 全黑）。修 `ocean.frag:389`（`vec2(-vWorld.x, vWorld.y)`）后正常。
  2. `wake_sim.inc` 被 include 在 `namespace twBoat` 内，最初又套了一层 `namespace twBoat` → 嵌套命名空间；已去掉内层。
  3. 调试分支 51/52 曾引用 `foamCol`（块内变量）导致 **ocean.frag link 失败、海面全黑**（shadow2 报告）；已把 `dbgFoamCol/dbgSunR` 提到分支外并重测（`dbg51/dbg52` 正常，后续因精简又删除旧分支，现 51/52 为 hoisted 版）。
  4. 默认全白实心带：`foamSum` 加原场过饱和 → 改 `min(wakeFoam*0.50, 0.62)`（§1.3）。

### 1.3 观感调参
- 初版 `foamSum += wakeFoam`：整条航迹 coverage=1 → 实心白带、无 lace、无曝气色（`wake_on_hl.png`）。
- 调为 `min(wakeFoam*0.55, 0.72)`（`wake_on_hl2.png`）：边缘开始撕裂，仍偏白。
- 最终 `min(wakeFoam*0.50, 0.62)` + slope×1.25 + 波幅 0.20/0.16/0.30（`final_wake_on.png`）：白泡沫带 + 青绿曝气晕 + 可见波面起伏，最接近参考的“白色泡沫撕裂成股 + 下方乳白水”。
- 说明：参考的 Kelvin 波在截图机位（追尾俯视 + 低太阳）下主要表现为折射/高光细节，本 port 的波面斜率已进法线/反射/折射，但“V 形波脊”不如参考谱模拟明显；这是近似模型的已知上限（§4）。

## 2. 船材质（P0/P1）

`boat.inc`：`twBoatMat`（`TW_BOATMAT`，默认 1；0 = P15 旧 fragment 逐行保留，A/B 见下）；每个 bucket 传 `boatKind`（0 hull/1 gelcoat/2 wood/3 fittings/4 trap/5 glow/6 glass）；aux=(rough,metal,pattern,anim) 经 texcoord1（`osg_MultiTexCoord1`）进 shader（`boat.vert` 同时传 `vLocal`）；`boat.inc:1558-1630`；boat-glass 单独 blend/depth-write-off/renderBin 7（`boat.inc:1616`）。
`boat.frag`（对照 `reference/src/world/boat/BoatMaterials.js`）：
- **hull**（`:125-171`）：按船体高度程序化涂装 —— 防污红 `0x7a1d15` / 水线 boot stripe 深蓝 `0x0f1a30` / 白色胶衣 `0xf2efe6` / 舷缘 cove 线；scum、藻斑、竖向水渍、右舷陷阱刮痕（twFbm 近似 mx_noise）；rough 按层 0.75/0.35/0.2；**clearcoat**（`aboveBottom` 权重，`boat.frag:318-325`）第二高光叶 + 天空镜像。
- **gelcoat**（`:172-192`）：白玻纤；pattern 1 防滑（rough 0.72）/ 2 驾驶室内饰（偏黄做旧、降反照）/ 3 顶棚；轻污渍。
- **wood**（`:193-221`）：柚木/桃花心木程序木纹（参考 `grain` 公式，uv.x 方向），pattern 1 plain（黄铜/漆，乘回 vColor）、2 teak-and-holly 甲板条；清漆 clearcoat。→ 旧 port 里近白的舷缘/护栏现在呈参考的红褐木色（`final_boatFish256.png` 前景）。
- **fittings / trap**（`:222-238`）：每顶点 rough + **metal**（旧 port 丢弃了 metal）；不锈钢/青铜高光；patterns 4..9 只做粗糙度/色调响应（未移植 wrinkle/纸张/海图/照片/织物程序细节）；trap 保持不透明（参考是 alpha-test 网，未做）。
- **glow**（`:239-304`）：参考自发光公式：nav `vColor*(night*7+1.5)`、flood `*(night*9+0.02)`、cabin dome `*(night*2.2+0.02)`、LCD `*(night*0.5+0.45)`；albedo=`vColor*0.06`；radar PPI（24 rpm 扫描 + 环 + 回波）、gauge（背光刻度 + 摆动指针）为程序化近似；chart plotter 用面板色近似。
- **glass**（`:95-117`）：雷达罩（`boat-glass` 只有 189 顶点 = 雷达穹顶；**驾驶室“玻璃”在参考和本 port 都是 gelcoat 墙上的开洞，没有玻璃面**，所以内舱/仪表通过洞口直接可见）——透明高反介质：Fresnel 天空反射 + 盐雾 alpha 0.16..0.38 + 太阳 glint + 局部灯，blend 排序在 opaque 之后。
- **接收阴影 + 云影**（`:306-307`）：opaque 全部走 `sampleShadow(vWorld,N,ndl)`（12-tap PCF 级联 + `twCloudShadow`）；船是 caster，同时接收自己的桅杆/舱体阴影。
- **局部灯**：保留 night agent 的 `twLocalLights`（`:344`，hull/gelcoat/wood/fittings/glow 全路径；glass 也加少量）；夜间驾驶舱 dome/仪表/航行灯与 `local_lights.inc` 的 6 船灯协同。

### 2.1 验证
- **A/B**：`cur_boatHelm_mat0.bmp_0.bmp` vs `cur_boatHelm_mat1.bmp_0.bmp`（1280×720，同 exe 同机位）：RMSE **17.90**、MAE 2.94、changed>30 = **2.51%**（船体像素）；`fish_mat0` vs `fish_cur`：RMSE 30.23、changed **6.10%**（前景木舷缘/内舱）。`TW_BOATMAT=0` 回退 P15 着色已验证。
- **白天 boatHelm / boatFish（2560×1267，ref 对拍 `compare.mjs`；与 player 基线同 env `TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1`）**：

| 机位 | 基线 RMSE / SSIM | 本次 RMSE / SSIM | 均值 Δ(port-ref) | 结论 |
|---|---|---|---|---|
| `boatHelm` | 37.28 / 0.4704 | **34.62 / 0.4713** | (+7.28,+12.02,+0.85) | RMSE 降 2.7，SSIM 基本持平；船体涂装/内舱/木色更接近参考 |
| `boatFish` | 71.57 / 0.2993 | **66.05 / 0.3105** | (-3.62,+2.41,-0.80) | RMSE 降 5.5，SSIM +0.011 |

  对拍图：`cmp-final-boatHelm.png`、`cmp-final-boatFish.png`；json：`final_boatHelm.json`、`final_boatFish.json`；截图：`final_boatHelm256.png`、`final_boatFish256.png`。（指标随并行 agent 的 post/shadow/veg 改动浮动；以上为 00:19:13 exe 上同口径。）
- **夜间** `-Tod 21 -Shot boatHelm`（`final_boatHelm_night.png`）：航行灯（左红右绿）自发光 + 桅灯/艉灯白点、驾驶舱 dome 暖光与仪表/雷达/海图屏微光可见、内舱面板被局部灯照亮，船体被月光/局部灯勾边；glass（雷达罩）呈反射。`TW_LOCAL=0`/`TW_NIGHT` 等 night agent 开关未动。
- 性能：`boatHelm` 2560 steady **44.8 fps**（基线 49.6，含并行 post/shadow 改动；boat 采样阴影只覆盖船体像素）；`boatFish` 2560 steady **25.7 fps**（基线 46.4，**需注意**：同期 `final_day_*` 各机位也普遍掉 15-25%，主要来自并行 shadow/hill/post；boat 仅占小部分像素，`sampleShadow` 为 12 tap×级联。若最终仍偏低，可给 boat 的 shadow 降 tap 或只在 cascade0 取样）。

## 3. 白天回归（2560×1267，`-View`，默认 env；`tmp/final2/day-*` 基线；`bmpdiff.cjs`）

| 机位 | RMSE | MAE | changed>30 | 均值 A→B (R,G,B) | 说明 |
|---|---|---|---|---|---|
| pier | **8.71** | 2.04 | 2.25% | (120,152,163)→(119,150,162) | 基本不变（船在右侧码头，涂装/木色变化 + 并行 shadow 微调）；`final_day_pier.png` |
| aerial | 20.67 | 9.46 | 12.24% | (98,121,109)→(88,112,105) | 偏暗来自并行 shadow/hill（岛体/植被阴影），非本块；`final_day_aerial.png` |
| beach | **2.98** | 0.38 | 0.21% | 完全一致 | **未变**；`final_day_beach.png` |
| village | 18.23 | 8.43 | 10.40% | (140,140,118)→(134,134,116) | 并行 shadow/post 改动（船不在画面）；`final_day_village.png` |

- 2560 fps（`final_day_*`，与并行 agent 同机）：pier **43.2**、aerial **35.5**、beach **39.0**、village **42.2**；`final2/day-*` 基线：pier 52.5、beach 50.0（load 与并行改动影响；同 exe 的 boat/wake 增量很小：§1.2 驾驶机位 `TW_WAKE=1` ≈ `TW_WAKE=0`）。
- 960 hash：本轮验收截图以 1280/2560 为主；`final_*` PNG sha256 前 12 位见下表（若需 960 hash 可复跑 `tools/shot.ps1` 记录）。

| 文件 | sha256[:12] |
|---|---|
| final_boatHelm256.png | D9A3C5FEB657 |
| final_boatFish256.png | 4823E3A4964E |
| final_boatHelm_night.png | 4323A956C55F |
| final_day_pier.png | 4F3B2489B42F |
| final_day_aerial.png | 3AA08B992DB3 |
| final_day_beach.png | 91EC7EF4BC9B |
| final_day_village.png | 7BFFD6594151 |
| final_wake_on.png | C6DFE30504A9 |
| final_wake_legacy.png | 93F5115F818B |

## 4. 未完成 / 已知限制 / 风险
1. **无谱模拟**：参考 WakeSim 的 512²/0.4 m FFT（精确色散、4 深度算子、浅滩折射/浅化、pier 桩散射、跨尾迹传播、近场 hull template、破碎→泡沫反馈）未移植；本 port 用解析 Kelvin 波斜率（近场短波 + 横向 + 两类发散臂）+ 已移植的泡沫/曝气/湍流场。尾迹“V 形波脊”在截图机位不如参考明显，泡沫/曝气/法线/白水是主要读感；浅滩/礁石对尾迹的浅化与遮挡没有（尾迹照常叠在礁石浅水上，`final_wake_on.png` 里可见浅水区）。
2. **波面随船**：转向时 V 随当前航向摆，旧泡沫留世界；参考里旧波会传播/折射。停泊时波面立即清零（参考有自然衰减尾波）。
3. **`TW_HILLSHADOW` 交互（已由 shadow2 修复）**：00:10-00:17 的 exe 上 hill shadow 把整个海湾/码头/尾迹水域判成阴影 → 海面直射光 `sunLight.r`≈0，泡沫/尾迹变暗蓝（`TW_SHADER_DEBUG=52` 实测：默认 (11,12,10)，`TW_HILLSHADOW=0` → (244,254,225)）；00:19 exe 起 `final_wake_on` 与 `TW_HILLSHADOW=0` 逐字节相同、pier 对 final2 RMSE 从 30.3 回到 8.7。已向 shadow2 反馈并闭合。
4. **SSR 反射橙色木舷缘**：`final_boatFish256.png` 中右侧水面出现橙色斑块 —— `TW_WAKE` 无关（`fish_wake0` vs `fish_cur` 仅 RMSE 4.38/0.22%），是 `TW_BOATMAT` 无关的材质颜色变化引发的 SSR 反射/折射：旧 port 舷缘近白，其反射看起来像白色浪花；现在舷缘/船底为参考的红褐木色+防污红，SSR 把它反成橙色斑。参考里没有这么强的反射。后续可把船从 SSR scene copy 排除/给木舷缘降反射，或接受为物理上合理的反射。
5. **玻璃**：`boat-glass` 只有雷达穹顶；驾驶室窗是墙上的洞（参考同构），没有真正的透明玻璃面/折射；内舱可见靠洞口 + 内饰材质 + 仪表自发光 + 局部灯。若要参考级的“玻璃反光/盐雾”，需要 gen 端补窗玻璃几何（超出本块写范围）。
6. **程序细节简化**：trap 网 alpha-test、fittings patterns 4..9（wrinkle/纸张/海图/照片/标签/织物）、garment/fabric、非防滑 bump、木纹/面板 bump、chart plotter 地图、radar/仪表精确 PPI 细节为近似或未做；hull 的噪声用 twFbm 近似参考 mx_noise（色调/位置一致，细节频率不同）。
7. **性能**：boat 的 `sampleShadow` 12-tap（cascade 0/1 各 12 tap，含 cloud）在船体占屏大时可观；`boatFish` 2560 稳态 25.7 fps 低于基线（并行 shadow/post 也占大头）。如最终验收 fps 不够：给 boat 用 cascade0 单级或 4-tap 版本（`boat.frag:307` 一处）。
8. **`TW_WAKE`/`TW_BOATMAT` 是 restart 环境变量**（`tunables.inc:209-213,416-417`），未上 panel；`TW_WAKE=0` 旧贴片回退、`TW_BOATMAT=0` 旧着色回退均已实测。

## 5. 验收命令（复跑）
```
# 尾迹（1280x720，船离泊沿 demo 弯道航行 ~8 s，追尾机位）
tools/shot.ps1 -Out tmp/m2/boat/final_wake_on -Res 1280x720 -ExtraEnv "TW_BOAT_PATH=sea;TW_BOAT_SKIP=6;TW_BOATCAM=17,12,6;TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1"
#   A/B：追加 TW_WAKE=0（旧 boatwake 贴片）；TW_WATER_DEBUG=50/51/52 看场到达/foamCol/直射光
# 船材质 A/B：-Shot boatHelm -ExtraEnv "...;TW_BOATMAT=0"（或 TW_BOATMAT=1）
# 验收机位（2560x1267）
tools/shot.ps1 -Out tmp/m2/boat/final_boatHelm256 -Res 2560x1267 -Shot boatHelm -ExtraEnv "TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1"
tools/shot.ps1 -Out tmp/m2/boat/final_boatFish256 -Res 2560x1267 -Shot boatFish -ExtraEnv "TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1"
tools/shot.ps1 -Out tmp/m2/boat/final_boatHelm_night -Res 1280x720 -Shot boatHelm -Tod 21 -ExtraEnv "TW_NOAUDIO=1;TW_NOFISH=1;TW_NOWHALE=1"
tools/shot.ps1 -Out tmp/m2/boat/final_day_pier -Res 2560x1267 -View pier    # 同理 aerial / beach / village
# 指标
node tools/ref_capture/compare.mjs --ref tmp/refstills/ref-boatHelm.bgra --port tmp/m2/boat/final_boatHelm256.bmp_0.bmp
node tmp/m2/boat/bmpdiff.cjs tmp/final2/day-pier.bmp_0.bmp tmp/m2/boat/final_day_pier.bmp_0.bmp
```
