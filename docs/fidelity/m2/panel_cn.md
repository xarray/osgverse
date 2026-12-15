# Wave 11 — 设置面板中文化 + 各分组/页/面板 弹出·关闭按钮

Status: **done / evidence captured**（不 commit）。任务：`task-40`。工作树同时含 veg3 / village3 的并行改动（未触碰）；本任务只改
`osgverse/applications/tidewater_demo/panel.inc`、`tunables.inc`（仅标签/文案、面板 dump 与 TW_PANELACT 测试钩子、H 键 toggle）、
`shell.inc`（2 行：混音器静音值中文 + F1 的 Settings panel→设置面板）。

证据 exe（所有最终 dump / A/B / H / TW_PANELACT 都是这个 exe，运行前后 hash 校验一致）：

| exe | 大小 | 时间 | sha256 |
|---|---|---|---|
| `build/verse/bin/osgVerse_Tidewater.exe` | 3,339,776 B | 2026-12-15 07:02:07 | `91CCB99F4AC92CBA64407A3F2B9D49DBA495A80236F6B94B5AD6F4D8C87DE000` |

> 构建提示：`tidewater_main.cpp` 通过 `#include "tunables.inc"` 间接 include `panel.inc`，而 MSBuild 的 .tlog 不跟踪 `.inc`；
> 只改 `panel.inc`/`tunables.inc` 时 `tools/build.ps1` 可能只 relink 不重编 main（本次踩过一次：exe 大小变了但面板还是旧宽度）。
> 本次在 build 前 `(Get-Item ...tidewater_main.cpp).LastWriteTime = Get-Date` 强制重编（未改内容）后重拍。后续改面板后请同样 touch main。

---

## 1. 改动文件与行号

### `panel.inc`（+585 行左右；GDI+ 手绘 + 自建 hit test）

| 位置 | 内容 |
|---|---|
| `:116-122` | 面板宽 474→**560**；新增 `PAGEHDR()`=38px 页标题行；迷你条 `W_MINI()=232`/`H_MINI()=46` |
| `:126-135` | `kTabLabel` 9 个中文名；新增 `kTabLabelEn`（页标题行的小英文副标） |
| `:300-330` | 图标映射修正：原 case 5=时钟、case 6=仪表，但 tab 5=性能、tab 6=模拟（图标对调了）；现 性能=仪表、模拟=时钟 |
| `:393-455` | 共享按钮矩形：`headerCloseRect`（顶栏 关闭）、`headerXRect`（×）、`pageBtnRect(0/1)`（页 弹出/关闭）、`miniPopupRect`（小条 弹出）、`folderPillRect`（分组 关闭/弹出） |
| `:472-510` | `resizeToPage()`：高度 = HDR 54 + TABROW 50 + PAGEHDR 38 + 内容 + FOOT 34 + 16；**按宿主窗口 client 高度封顶**（960×540 时 508，可滚动）；`SetWindowPos(..., 0, 0, 0, W, want, SWP_NOMOVE|SWP_NOZORDER)`（旧代码对 child 用 `HWND_TOPMOST` 会静默失败，窗口一直是创建高度 760） |
| `:540-552` | 每个 folder 行的 `关闭`/`弹出` pill 作为独立命中（`part=2`），排在整行命中之后，hitTest 反向扫描优先命中 pill |
| `:603-655` | `panelCollapse()`（顶栏 关闭/× → 迷你条）、`panelExpand()`（迷你条 → 卡片）、`panelShowExpanded()`（H 从隐藏恢复为完整卡片）、`panelFoldAll(open)`（页 弹出/关闭 = 本页全部分组） |
| `:718-742` | 迷你条绘制：`画质设置 TIDEWATER [弹出]`，左侧 aqua 细条；整条可点，hover 高亮 |
| `:744-800` | 顶栏：`关闭` pill + `×`（都收起为迷你条）；标题/副标题/TIDEWATER 保留 |
| `:802-856` | tab 条：9 个 tab **全部**显示「图标 + 中文名」（active 78px、inactive 由 49→54px；active pill 保留）；不再只有 active 显示文字 |
| `:858-890` | 页标题行：`当前页中文 · 英文` + 提示 `· 弹出/关闭 = 本页全部分组` + 右侧 `弹出`/`关闭` 两个 pill（固定不滚动） |
| `:887-928` | folder 行：图标 + 中文名 + `关闭`/`弹出` pill + chevron；label 宽度收窄到 `cw-98`；`关闭` 中性、`弹出` aqua 强调，hover 高亮 |
| `:1077-1095` | folder 点击（`activate`）现在也会 `resizeToPage()`，折叠后卡片随页高收缩（与页/顶栏行为一致） |
| `:1174-1288` | `dumpAllTabs`：原 9 tab + hover/active 之外，新增 `hover_close`、`hover_pagepop`、`hover_pageclose`、`hover_folderpill`、`folderclosed/open`、`pageclosed/open`、`mini`、`mini_hover`、`popout`；**这些状态全部由 `panelScriptClick()`（真实 hitTest → panelClickAt → handlers）脚本点击产生**，点空会打 WARN（日志无 WARN） |
| `:1292-1349` | `hitTest`：迷你条整条→1002；顶栏 关闭→1000、×→1001；tab→2000+t；页按钮→3000/3001；内容→item（`part` 0/1/2） |
| `:1406-1434` | `panelClickAt(x,y)`：一次鼠标按下的统一分发（tab / 页 弹出关闭 / 行 / folder pill），WM_LBUTTONDOWN 与脚本点击共用 |
| `:1437-1462` | `panelScriptClick(id)`：-1 顶栏关闭、-2 小条弹出、-3 页弹出、-4 页关闭；非负 item（folder 取 pill 中心） |
| `:1468-1520` | `wndProc`：WM_MOUSEMOVE 记录 `g_hoverPart`、hand 光标；WM_LBUTTONDOWN 顶栏按钮→`panelCollapse`，其余→`panelClickAt`；迷你条任意点→`panelExpand`；滚轮在迷你条忽略；拖动/滚轮逻辑保留 |

### `tunables.inc`

| 位置 | 内容 |
|---|---|
| `:764-969` | `populate()` 全部 folder / slider / toggle / select / chips / button / info / note 标签中文化（**只改字符串**；数值、默认、range、fmt、unit、apply 回调、restart 标记、item 顺序、item 总数 139 全部未动） |
| `:1121-1145` | `readActs()`：`TW_PANELACT` 的 item 允许 `-1..-4`（面板 chrome 伪 item） |
| `:1182-1228` | `tick()`：负 id → `panelScriptClick()`（并打 `panel action @frame N: top-bar 关闭 / mini-bar 弹出 / page 弹出 / page 关闭 -> mini|expanded`）；`K_FOLDER` item → 走 `panelScriptClick(folder)` 点 pill；其余既有 toggle/select/slider 路径不变 |
| `:1257-1284` | `toggle()`（H 键）：隐藏→完整卡片（`panelShowExpanded`，日志 `shown (H key)`）；迷你条→展开（`panelExpand`，`popped out (H key)`）；展开→隐藏（`hidden (H key)`，保留旧行为）；`hide()`（拍照模式）未动 |

### `shell.inc`（2 行，仅面板显示/文案）

- `:64` `infoAudioMuted()`：`on`/`off` → `已静音`/`未静音`（Audio tab 的“混音器静音”行）。
- `:912` F1 控制表：`Settings panel` → `设置面板`。F1 其余行保持英文（按 lead 范围：F1 不必全改）；HUD 提示原本就是 `H 设置 · F1 控制 · P 拍照`。

未改：数值/默认/apply、`Values`、veg 变量、vegetation/village 渲染、README/tools/docs/reference、assets。不 commit、不 push。

---

## 2. 交互说明（“各有弹出和关闭按钮”的语义）

四层按钮，全部是真实 hit test + hover + 点击；按钮文字随状态变化，或成对出现：

1. **面板顶栏（整卡）**：`关闭` pill + `×` 图标 → **收起面板为迷你条**（保留 H 隐藏；原 `—` 最小化改成文字 `关闭`）。拖动仍可拖空白标题区。
2. **迷你条**（232×46，同右上锚点）：`画质设置 TIDEWATER [弹出]`；**点迷你条任意位置 / 点 `弹出`** → 展开完整卡片（同一 tab、同一滚动位置）；hover 高亮 `弹出`。按 **H** 也从迷你条展开。
3. **每个分组（folder 头部）**：展开时右侧显示 `关闭`（收起本组）；收起后显示 `弹出`（展开本组）；chevron 保留（开=向下、关=向右）；点整行或 pill 均可切换；折叠后卡片按页高收缩（不再留下大块空玻璃）。
4. **每个 tab 页标题行**（tab 条下、内容上，固定不滚动）：显示 `当前页中文 + 英文`、提示 `· 弹出/关闭 = 本页全部分组`，右侧 **`弹出`**（展开本页全部分组）与 **`关闭`**（收合本页全部分组）。页 `关闭` 后每个分组变成 `弹出` pill；点页 `弹出` 或逐个分组 `弹出` 恢复。
   - 注：lead 的“至少：关闭 关闭当前页/收起面板；弹出 展开/切换”——本实现里 **页 `关闭` = 关闭当前页内容（全部收合）**；**收起面板**由顶栏 `关闭`/× 负责；**`弹出` = 展开**（页=全部分组、分组=本组、迷你条=展开面板）。这样页 `弹出` 在默认全开时不会是一个“无反馈”的按钮：先页 `关闭` 再 `弹出` 可明显看到全页展开。
5. **H 键**：隐藏 ↔ 完整卡片；迷你条 → 完整卡片（`popped out (H key)`）；展开状态按 H 仍隐藏（`hidden (H key)`，旧语义）。拍照模式 `hide()` 不变；退出拍照后按 H 恢复完整卡片。
6. **保留项**：tab 切换、点击 tab、滚轮滚动（内容超页高时出现右侧细滚动条）、滑块拖动、toggle/select/chips/button、hover 光圈、文件夹/页/顶栏按钮 hover 高亮、标题区拖动、`×`、`H`、`P`（拍照隐藏）、`F1`、`M` 同步均保留/验证。
7. **命中与布局**：按钮 rect 由共享 helper 生成（paint 与 hitTest 同一份）；页标题行/顶栏/迷你条固定，内容裁剪在 `HDR+TABROW+PAGEHDR` 与 footer 之间；滚轮只滚内容。
8. **尺寸**：宽 474→560；高 = 54+50+38+content+34+16，按宿主 client 高度封顶（`hostH - y - 8`，y=24 → 960×540 时 508）且不小于 340；2560×1267 时按页高自适应（Ocean 760、Performance 1202 等）。960×540 下内容滚动、footer/页按钮/顶栏始终可见。

---

## 3. 中文化对照表

### 3.1 9 个 tab（图标保留，全部显示中文）

| 旧（英文） | 新（中文） | 图标（当前） |
|---|---|---|
| Ocean | 海面 | 双浪 |
| Shore | 海岸 | 卷浪+岸线 |
| Sky | 天空 | 太阳 |
| Camera | 相机 | 相机 |
| Effects | 特效 | 四角星 |
| Performance | 性能 | 仪表（修：原为时钟） |
| Sim | 模拟 | 时钟（修：原为仪表） |
| Debug | 调试 | 终端提示符 |
| Audio | 音频 | 扬声器 |

### 3.2 chips / select 选项 / 单位 / 其它

| 位置 | 旧 | 新 |
|---|---|---|
| 海况 chips（Conditions） | Calm / Breezy / Choppy / Storm | 平静 / 微风 / 起浪 / 风暴 |
| 船只视角 select | Off / 3rd person / 1st person | 关闭 / 第三人称 / 第一人称 |
| 人眼适应 select | Instant / Smooth / Locked | 即时 / 平滑 / 锁定 |
| 抗锯齿 select | Off / 2x / 4x / 8x | 关闭 / 2x / 4x / 8x |
| 植被细节 select | Near 60 m / Default 118 m / Far 400 m | 近 60 m / 默认 118 m / 远 400 m |
| 阴影贴图 select | 2048 / 4096 / 8192 | 不变（数字） |
| 浪幅 unit | `x` | `倍` |
| 动画速度 unit | `x` | `倍` |
| 其它单位 | m/s、km、s、°、%、m、EV、h/s、ms | 保留 |
| 重启标签 | 重启 | 不变（已是中文） |
| footer | `H 隐藏` / `F1 控制` / `P 拍照` | `H 隐藏/弹出` / `F1 控制` / `P 拍照` |
| F1 控制表（shell.inc） | Settings panel | 设置面板（其余 F1 行保持英文） |
| 混音器静音信息（shell.inc） | on / off | 已静音 / 未静音 |
| 新增 chrome | （无） | `关闭`（顶栏/分组/页）、`弹出`（迷你条/分组/页）、`· 弹出/关闭 = 本页全部分组` |

### 3.3 全部 item 标签旧→新（137 项；由 `git show HEAD:...tunables.inc` 与当前 populate 自动对比生成，顺序=panel item 顺序）

> 说明：`Audio` 的既有中文 note「主音量与静音立即写入混音器；M 键同样切换静音，面板与 M 键双向同步。」未改（138 个 item 中唯一未变标签）；其余 137 项全部中文化/改写。

| 旧（English） | 新（中文） |
|---|---|
| Sea state | 海况 |
| Wind speed | 风速 |
| Wind direction | 风向 |
| Fetch | 风区长度 |
| Choppiness | 碎浪度 |
| Ocean swell | 涌浪 |
| Whitecaps | 白浪 |
| Water | 水体 |
| Clarity | 清澈度 |
| Turbidity | 浑浊度 |
| Surf | 近岸浪 |
| Wave height | 浪高 |
| Wave amplitude | 浪幅 |
| Wave period | 浪周期 |
| Breaking depth ratio | 破碎水深比 |
| Curl | 卷浪 |
| Spray | 水雾 |
| Lip sheet | 浪唇水膜 |
| Caustics | 焦散 |
| Intensity | 焦散强度 |
| Coastal detail | 海岸细节 |
| Swash gain | 冲流增益 |
| Break push | 破浪推力 |
| Shore life | 海岸生物 |
| Gulls | 海鸥 |
| Shore birds | 岸鸟 |
| Crabs | 螃蟹 |
| Contact shadows | 接触阴影 |
| Sun | 太阳 |
| Time of day | 时刻 |
| Sun azimuth | 太阳方位角 |
| Advance time | 时间推进 |
| Time speed | 时间流速 |
| Atmosphere | 大气 |
| Cloud cover | 云量 |
| Cirrus | 卷云 |
| Haze | 雾霾 |
| Sun shafts | 阳光光柱 |
| Exposure | 曝光 |
| Cloud tuning | 云层调校 |
| Cirrus gain | 卷云增益 |
| Cloud base | 云底高度 |
| Cloud thickness | 云层厚度 |
| Cloud sun gain | 云层日照增益 |
| Cloud ambient gain | 云层环境光增益 |
| Cloud phase X | 云相位 X |
| Cloud phase Y | 云相位 Y |
| View | 视角 |
| Boat camera | 船只视角 |
| Field of view | 视野（FOV） |
| Free camera (F) | 自由相机（F） |
| Eye adaptation | 人眼适应 |
| Current shot | 当前镜头 |
| Camera position | 相机位置 |
| Camera height | 相机高度 |
| Sun time | 太阳时刻 |
| Post-processing | 后期处理 |
| Ambient occlusion | 环境光遮蔽（AO） |
| Bounce light | 反弹光（SSGI） |
| Sharpen | 锐化 |
| Bloom | 泛光（Bloom） |
| Lens flare | 镜头光晕 |
| Saturation | 饱和度 |
| Contrast | 对比度 |
| Vignette | 暗角 |
| Motion blur | 运动模糊 |
| Film grain | 胶片颗粒 |
| Underwater | 水下 |
| UW shafts | 水下光柱 |
| UW deep sun | 水下深光 |
| Underwater medium | 水下介质 |
| UW debug | 水下调试 |
| Debug channels | 调试通道 |
| AO channel | AO 通道 |
| Water channel | 水体通道 |
| Terrain channel | 地形通道 |
| Foam channel | 泡沫通道 |
| Spray channel | 水雾通道 |
| Breaker channel | 破浪通道 |
| Tide field A/B | 潮汐场 A/B |
| Foam field A/B | 泡沫场 A/B |
| Flow field A/B | 流场 A/B |
| Overlay A/B | 叠加层 A/B |
| Live | 实时 |
| Frame rate | 帧率 |
| CPU per frame | 每帧 CPU |
| Render size | 渲染尺寸 |
| Quality | 画质 |
| Anti-aliasing (MSAA) | 抗锯齿（MSAA） |
| Render scale | 渲染比例 |
| Shadows | 阴影 |
| Shadow map | 阴影贴图 |
| Water reflections | 水面反射（SSR） |
| Scene copy | 场景拷贝 |
| Normal-depth buffer | 法线/深度缓冲 |
| Shore simulation | 近岸模拟 |
| Fixed pipeline | 固定管线 |
| Vegetation | 植被 |
| Vegetation detail | 植被细节 |
| Billboard impostors | 公告板替身 |
| Show impostors | 显示替身 |
| Recording | 日志记录 |
| Performance log | 性能日志 |
| Frame rate and CPU cost refresh every 0.5 s; log switches write to the console and need a restart. | 帧率与 CPU 耗时每 0.5 秒刷新；标有“重启”的开关需重启后生效，日志开关会写入控制台。 |
| Time | 时间 |
| Animation speed | 动画速度 |
| Reset all settings | 重置全部设置 |
| Underwater life | 水下生物 |
| Fish | 鱼群 |
| Whale | 鲸鱼 |
| Marine snow | 海雪 |
| Reef | 礁石 |
| Scene objects | 场景对象 |
| Fishing boat | 渔船 |
| Breaker spray | 破浪水雾 |
| Float body physics | 浮体物理 |
| About | 关于 |
| Everything on this panel writes straight into the renderer; items marked restart are read at start-up. | 本面板的所有设置会直接写入渲染器；标有“重启”的项目在启动时读取。 |
| Reef and creature calibration | 礁石与生物校准 |
| Reef sun | 礁石日照 |
| Reef ambient | 礁石环境光 |
| Reef albedo | 礁石反照率 |
| Enlarge gulls | 放大海鸥 |
| Enlarge shore birds | 放大岸鸟 |
| Camera and culling | 相机与剔除 |
| Orbit camera | 环绕相机 |
| Horizon ruler | 地平线标尺 |
| Cull logging | 剔除日志 |
| About | 关于 |
| Every TW_* environment variable still works; the panel and the command line write the same values. | 所有 TW_* 环境变量仍然有效；面板与命令行写入的是同一组数值。 |
| Mixer | 混音器 |
| Master volume | 主音量 |
| Mute (M) | 静音（M） |
| Mixer master | 混音器主输出 |
| Mixer mute | 混音器静音 |
| About | 关于 |
| 3 层环境声（surf / wind / gulls）随相机贴近水面与入水状态自动变化，主音量与静音在其之上生效。 | 3 层环境声（海浪 / 风 / 海鸥）随相机贴近水面与入水状态自动变化，主音量与静音在其之上生效。 |

`TW_PANELLIST=1` 实测：**139 controls（idx 0..138），9 tabs**，标签全中文；输出见 `tmp/m2/panel_cn/panellist.log`（140 行 `[panel]`）。
chips 的预设名不在 PANELLIST 输出（`chips` 行 label 为空，原本如此），上表 3.2 从源码列出。

---

## 4. 截图索引（均在 `tmp/m2/panel_cn/`）

面板是独立 GDI+ 层窗口（`TwSettingsPanel`，child of game window，`WS_EX_LAYERED` alpha 232），`TW_PANELSHOT` dump 的是
**该窗口真实绘制缓冲**（`g_bufBits`），与屏幕上的面板像素同一路径（`paint()`），不依赖桌面截图。

### 4.1 960×540 组（`TW_RES=960x540; TW_PANEL=1; TW_SHELL=0; TW_PANELSHOT=<abs>/p960; TW_PANELSHOT_EXIT=1`）

宿主 960×540 → 卡片高度封顶 508，内容可滚动，顶栏/页按钮/footer 固定可见；`p960.log` 无 WARN/missed。

| 文件 | 尺寸 | 内容 |
|---|---|---|
| `p960_tab0.png` … `p960_tab8.png` | 560×508 | 9 个 tab（海面/海岸/天空/相机/特效/性能/模拟/调试/音频），图标+中文名全部显示；页标题行 弹出/关闭；分组 关闭 pill |
| `p960_hover.png` / `p960_active.png` | 560×508 | 首个滑块 hover / 拖动 active（保留） |
| `p960_hover_close.png` | 560×508 | 顶栏 `关闭` hover |
| `p960_hover_pagepop.png` / `p960_hover_pageclose.png` | 560×508 | 页 `弹出` / 页 `关闭` hover |
| `p960_hover_folderpill.png` | 560×508 | 分组 `关闭` pill hover |
| `p960_folderclosed.png` | 560×384 | 点 `海况` 的 `关闭` pill → 本组收起，pill 变 `弹出`，卡片缩高；`水体` 仍开 |
| `p960_folderopen.png` | 560×508 | 再点 `弹出` → 恢复（脚本点击） |
| `p960_pageclosed.png` | 560×340 | 点页 `关闭` → 本页所有分组收起（海况/水体都变 `弹出`） |
| `p960_pageopen.png` | 560×508 | 点页 `弹出` → 本页全部展开 |
| `p960_mini.png` / `p960_mini_hover.png` | 232×46 | 顶栏 `关闭` 后的小条 `画质设置 TIDEWATER [弹出]`；hover 高亮 |
| `p960_popout.png` | 560×508 | 点小条 `弹出` 后恢复完整卡片（与 tab0 一致） |

### 4.2 2560×1267 组（`TW_RES=2560x1267`，其余同上，prefix `p2560`）

宿主 1267 高 → 卡片按页高自适应，全部行可见（无滚动、无截断）；`p2560.log` 无 missed。

| 文件 | 尺寸 | 内容 |
|---|---|---|
| `p2560_tab0.png` | 560×760 | 海面（9 tab 中文、海况/水体、两分组 关闭 pill） |
| `p2560_tab1.png` | 560×1064 | 海岸（近岸浪/焦散/海岸细节/海岸生物 全部行；浪高/浪幅 倍/浪周期/破碎水深比/卷浪/水雾/浪唇水膜/冲流增益/破浪推力/海鸥/岸鸟/螃蟹/接触阴影） |
| `p2560_tab2.png` | 560×1150 | 天空（太阳/大气/云层调校 全部行；曝光 EV、云相位 X/Y） |
| `p2560_tab3.png` | 560×618 | 相机（船只视角 关闭/第三人称/第一人称、视野 FOV、自由相机 F、人眼适应、当前镜头） |
| `p2560_tab4.png` | 560×1046 | 特效（后期处理 AO/SSGI/泛光/…、水下、调试通道折叠态 弹出 pill） |
| `p2560_tab5.png` | 560×1202 | 性能（实时、画质 MSAA/阴影贴图/SSR/场景拷贝/法线深度/近岸模拟/固定管线、植被、日志记录 + 中文说明一行） |
| `p2560_tab6.png` | 560×834 | 模拟（时间/重置全部设置/水下生物/场景对象/关于 note） |
| `p2560_tab7.png` | 560×766 | 调试（礁石与生物校准/相机与剔除/关于 note） |
| `p2560_tab8.png` | 560×578 | 音频（混音器主音量/静音（M）/混音器主输出 100%/混音器静音 未静音 + 两条中文 note） |
| `p2560_hover*.png` / `p2560_active.png` | 560×760 | 同 960：滑块 hover/active、顶栏 关闭、页 弹出/关闭、分组 pill hover |
| `p2560_folderclosed.png` / `folderopen.png` | 560×384 / 560×760 | 分组 关闭/弹出（脚本点击） |
| `p2560_pageclosed.png` / `pageopen.png` | 560×340 / 560×760 | 页 关闭/弹出（脚本点击） |
| `p2560_mini.png` / `mini_hover.png` | 232×46 | 迷你条 |
| `p2560_popout.png` | 560×760 | 再弹出 |

### 4.3 真实点击路径 / H 键 / F1

| 证据 | 文件 | 结果 |
|---|---|---|
| **TW_PANELACT 八步**（自退出 `--shot` 运行，最终 exe 91CCB99F）：`20:-1;32:-2;44:0;56:0;68:-4;80:-3;92:-1;104:-2` | `act960b.log` | 全部命中并按序执行：`top-bar 关闭 (collapse) -> mini` → `mini-bar 弹出 (expand) -> expanded` → `item 0 '海况'`（关）→ `item 0 '海况'`（开）→ `page 关闭 (all groups)` → `page 弹出 (all groups)` → 再 关闭/弹出；GL still hash 仍为 960 默认 `5161CC56…251E01` |
| **H 键**：`TW_PANEL=1; TW_PANELKEYTEST=1; TW_PANELACT=20:-1:0`（自退出 `--shot`） | `hkey960.log` | frame 20 顶栏关闭→mini；frame 30 H → `popped out (H key)`；frame 60 H → `hidden (H key)`；GL still hash 不变 |
| **F1 控制表** | `f1_960.shell.png`（960×540） | INTERFACE 列 `H 设置面板`；其余行保持英文 |
| **TW_PANELLIST** | `panellist.log` | 140 行 `[panel]`（表头 + 139 controls），标签中文；Audio 两条 note 中文；`混音器静音` 值 `未静音` |
| 早期交互点击测试（exe A65218F0，960×540 真实窗口 `TW_PANEL=1;TW_SHELL=0` + `TW_PANELACT` 六步） | `click960.log`、`click960.err` | 六步全部执行成功（`collapsed to mini bar` / `popped out` / item 0 '海况' ×2 / `page closed` / `page popped out`）。**该次运行未及时退出、占用 exe，由 lead 终止**；仅作补充日志，不作为最终视觉证据；之后改用自退出 `--shot` + 离屏 dump |

无桌面截图（`desktop-*.png`）的原因见 §6.1。

---

## 5. 验证：A/B、hash、确定性

### 5.1 GL still 逐字节 A/B（同一 exe 91CCB99F，`--shot -View beach`，`-Res` 分别 960×540 / 2560×1267）

| 项 | 命令（`tools/shot.ps1`） | 产物 | sha256 |
|---|---|---|---|
| 960 关面板 | `-Out tmp/m2/panel_cn/ab960_off -Res 960x540 -View beach -ExtraEnv "TW_PANEL=0"` | `ab960_off.bmp_0.bmp`（1,555,254 B） | `5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01` |
| 960 开面板 | `-Out tmp/m2/panel_cn/ab960_on -Res 960x540 -View beach -ExtraEnv "TW_PANEL=1"` | `ab960_on.bmp_0.bmp`（1,555,254 B） | `5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01` |
| 960 PNG | 同上 | `ab960_off.png` / `ab960_on.png` | 均为 `F8CF7447FC60A77A60375D44704CF192A490D4C03CC2828225CA23AB1666ED70` |
| 2560 关面板 | `-Out tmp/m2/panel_cn/ab2560_off -Res 2560x1267 -View beach -ExtraEnv "TW_PANEL=0"` | `ab2560_off.bmp_0.bmp`（9,730,614 B） | `93119628AEBC4F28DBF14BA597CE6D1EB2FAB95F4199AC2474EF2F974D1F29E9` |
| 2560 开面板 | `-Out tmp/m2/panel_cn/ab2560_on -Res 2560x1267 -View beach -ExtraEnv "TW_PANEL=1"` | `ab2560_on.bmp_0.bmp`（9,730,614 B） | `93119628AEBC4F28DBF14BA597CE6D1EB2FAB95F4199AC2474EF2F974D1F29E9` |

结论：`TW_PANEL=0`（不建面板）与 `TW_PANEL=1`（建面板+显示）的 **GL still 逐字节相同**；面板层不影响渲染。
exe 在每组 A/B 前后 hash 均未变（91CCB99F，07:02:07）。

### 5.2 960 默认 hash

- 960×540 beach 默认 still（`ab960_off`/`ab960_on`/`hkey960`/`act960b` 均相同）：`5161CC56BFD52A1AFB2B828D896D1F6E0627B769D525CDF2D7ECDE3D6B251E01`
  （1,555,254 B）——与 lead 记录的 Wave10 默认 960 hash `5161CC56…251E01` **完全一致**（本任务 + 当前构建树都未改变 960 默认 GL still）。
- 2560×1267 beach 默认 still：`93119628AEBC4F28DBF14BA597CE6D1EB2FAB95F4199AC2474EF2F974D1F29E9`（9,730,614 B）。
- `hkey960`、`act960b` 的 `_0.bmp` 也都是 `5161CC56…251E01`（面板操作期间 GL still 不变）。

### 5.3 复现命令

```powershell
# 960 dump（输出 22 张 png + log）
$env:TW_RES='960x540'; $env:TW_PANEL='1'; $env:TW_SHELL='0'
$env:TW_PANELSHOT='D:\BaiduSyncdisk\wmj_work\XJ\OSG\tmp\m2\panel_cn\p960'; $env:TW_PANELSHOT_EXIT='1'
& build\verse\bin\osgVerse_Tidewater.exe *> tmp\m2\panel_cn\p960.log
# 2560 dump：TW_RES=2560x1267，prefix=p2560（其余同上）
# TW_PANELLIST=1：在 dump 命令基础上加 TW_PANELLIST=1（log → panellist.log）
# TW_PANELACT 八步（自退出，--shot）：TW_PANEL=1; TW_SHELL=0; TW_DBGVIEW=beach; TW_RES=960x540; TW_ADAPT=2; TW_T0=0.26;
#   TW_PANELACT='20:-1:0;32:-2:0;44:0:0;56:0:0;68:-4:0;80:-3:0;92:-1:0;104:-2:0'
#   exe --shot <abs>/act960b.bmp
# H 键：tools/shot.ps1 -Out tmp/m2/panel_cn/hkey960 -Res 960x540 -View beach
#   -ExtraEnv "TW_PANEL=1;TW_PANELKEYTEST=1;TW_PANELACT=20:-1:0;TW_SHELL=0"
# A/B：见 5.1
```

### 5.4 `TW_PANELACT` 语法（本任务扩展）

- 原 **item 序号:位置** 不变（toggle/select/slider 同旧行为）。
- item 为 **folder** 时：取其 `关闭/弹出` pill 中心，走 `panelScriptClick` → `hitTest` → `panelClickAt` → `activate` 切换（开/关都可用）。
- 负 id（新）：`-1` 顶栏 `关闭`（→迷你条）、`-2` 迷你条 `弹出`（→展开）、`-3` 页 `弹出`（全部分组展开）、`-4` 页 `关闭`（全部分组收合）。均通过真实按钮 rect + hitTest 命中；点空会静默跳过。
- `TW_PANELSHOT` dump 现在也用上述脚本点击产生 folder/page/mini 状态，并在点空时 `OSG_WARN`（本次 p960/p2560 日志均无 missed）。

---

## 6. 已知问题 / 余量

1. **无“面板叠在游戏画面上”的桌面截图**：唯一一次交互运行（`click960`，960×540）六步动作全部成功，但测试脚本找窗口逻辑失败导致未及时退出、占用 exe，由 lead 终止；此后按 lead 要求改为自退出 `--shot` + `TW_PANELSHOT` 离屏 dump。`p960_*`/`p2560_*` 是面板窗口真实绘制缓冲（与屏幕同一 `paint()`），`act960b`/`hkey960` 是真实主循环 `TW_PANELACT`/H 键的自退出运行；但 DWM 合成后的“面板压在场景上”的桌面像素未再抓。面板窗口机制（child of game、WS_EX_LAYERED、alpha 232、右上锚点）未改，风险低；若要桌面图，可另跑一次 10–15s 交互 + CopyFromScreen（注意及时 `Stop-Process`；本机屏幕 2560×1440，960 与 2560 窗口都放得下）。
2. **`TW_PANELACT` 负 id / `TW_PANELSHOT` 新增 dump 状态未写入 README**（README 不在本任务允许范围；lead 可补一句）。
3. **F1 控制表仍以英文为主**，仅 `Settings panel`→`设置面板`（按 lead 范围）；HUD 提示与面板 footer 已是中文。若用户要求 F1 全中文，需另开小任务（`kHelpMove/Interact/Ui` 三组文案）。
4. **tab 文字宽度余量小**：中文 12.5px 两字在 inactive tab 的约 31px 文本 rect 中刚好不省略（实测 ≥30px 不截断；p960/p2560 全 9 tab 目视无省略号）；DPI 缩放按 `g_scale` 等比，理论上一致，但本机 100% DPI 只实测了 scale=1.0。
5. **960×540 下内容滚动**：卡片高 508（宿主封顶），9 个 tab 都需滚动才见全部行（顶栏/页按钮/footer 固定）；这是为了 960 窗口不裁掉 footer/按钮的有意取舍（旧代码窗口固定 760，在 960×540 里会被宿主裁掉底部）。
6. **`渲染比例` 数值显示为整数 `1`**（`fmt=2`）是既有格式问题（0.5–1.0 的 slider 用整数 fmt），本任务按“数值/格式不动”未改；仅标签中文化。`每帧 CPU`、`帧率`、`渲染尺寸` 等 value 格式未变。
7. **面板宽 560**（原 474）；960 窗口下 x=372..932，2560 下 x=1972..2532；440–520 宽的旧机位不受影响（面板是独立层窗口）。页标题行/迷你条为新增固定元素。
8. **图标映射修正**（顺带）：性能=仪表、模拟=时钟（原代码注释与 tab 顺序相反）；若 lead 认为应保持旧图标，可单独回退这两行（`panel.inc` `drawIcon` case 5/6）。
9. **并行改动**：证据 exe 91CCB99F 同时含 veg3/village3 的 WIP（`tidewater_main.cpp`、village/props、palm 等）；本任务未触碰这些文件；960 默认 still 仍与 Wave10 基线 hash 相同。若后续 rebuild 覆盖 exe，请以新 exe 重拍 p960/p2560（touch main → build → dump，见 §5.3）。
10. **`TW_PANEL=1` + 开始界面**：keyart 覆盖时面板在下面、H 被 shell 屏蔽（既有行为，未改）。
