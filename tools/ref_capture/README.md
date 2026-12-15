# tools/ref_capture — 参考静帧抓取与 ref/port 对拍套件（M0 / B8）

把 Tidewater 参考页面（`reference/`，WebGPU）在固定机位、固定 2560×1267、固定时钟下抓成原始 `.bgra`，
再把移植端（osgVerse / OpenGL）用同一机位拍出的 BMP 与参考逐像素/分区对比，输出 mean RGB 差、RMSE、
简化 SSIM、亮度分位数、亮度直方图距离和并排对比图。

本目录是 M0 对拍工具链的唯一入口；`refshots/` 是入库的参考 JPEG 集（人类查阅/回归基线，不参与数值指标）。
`reference/`、`tmp/` 都在 `.gitignore` 里：参考源码需另行获取（MIT，见 `refshots/README.md`），原始
`.bgra` 与移植端截图按需重抓。

## 依赖

| 依赖 | 说明 |
|---|---|
| Node.js ≥ 22 | 用到全局 `WebSocket` / `fetch` / `AbortSignal.timeout`；本机实测 v24.15.0。无 npm 依赖，全部脚本直接用 `node` 跑。 |
| Chrome / Edge（WebGPU） | 参考页面要在真 GPU 上跑 WebGPU；本机实测 Chrome 158 headless（`--headless=new` + `--enable-unsafe-webgpu`）。可用 `--chrome <exe>` 或 `CHROME_PATH` 指定。 |
| GPU | 参考抓帧与移植端渲染都需要 GPU；远程桌面/无 GPU 环境会失败。 |
| `reference/` | Tidewater 参考源码（MIT，`git clone` 上游后放到 `reference/`，或 `--root <dir>` / `TW_REF_ROOT`）。需要 `reference/src/main.js` 存在。 |
| ffmpeg（可选但推荐） | `make_refshots.mjs` 必需；`compare.mjs --out` 优先用它拼并排图（缺失时退回纯 JS PNG，文件更大）。默认找 `C:\Program Files\nodejs\ffmpeg.exe`，可用 `--ffmpeg` / `FFMPEG` / PATH。本机实测 ffmpeg 6.1.1。 |
| 移植端构建（仅 port 侧） | `build/verse/bin/osgVerse_Game_TideWater.exe` + `tools/shot.ps1`（`tools/build.ps1` 构建）。 |

工具只在 Windows 上验证过（`taskkill`、`C:\...` 默认路径）；Linux/macOS 理论可用，但需改 `--chrome`、`--ffmpeg`，
且进程清理不会用 `taskkill`。

## 文件

| 文件 | 作用 |
|---|---|
| `ref_server.mjs` | 静态服务器（默认 `127.0.0.1:5191`，服务 `reference/public`、`reference/`、`reference/src`）+ 收集器（默认 `127.0.0.1:5190`，接收参考页面 `POST <tag>-<view>.bgra`）。参考路径/输出目录/端口可配。 |
| `capture_ref.mjs` | 驱动 headless Chrome：自动起停 `ref_server`、启动 Chrome、等待 `.bgra` 上传、单视图重试、结束时杀 Chrome 进程树/关服务器。参数见下。 |
| `bgra2png.cjs` | `.bgra`（8 字节小端 w/h 头 + BGRA8 行，top-down）→ 8-bit RGB PNG；纯 Node(zlib)。支持 `--all`。 |
| `compare.mjs` | 解析参考 `.bgra` 与移植端 BMP（8/24/32-bit 无压缩），输出整帧/分区指标；`--out` 生成并排 PNG；`--json` 输出机器可读结果。 |
| `make_refshots.mjs` | 把 `tmp/refstills/ref-*.bgra` 转成 `refshots/ref-*.jpg`（ffmpeg `-q:v 2` ≈ JPEG q90–95，2560×1267）。 |
| `viewmap.mjs` | **fallback 映射**：参考 `DebugViews.js` 的 28 个机位 → 移植端 `TW_EYE` / `TW_TOD`（给 `TW_DBGVIEW` 尚不可用/排查时用）。 |
| `README.md` | 本文件。 |

## 快速开始

### 1) 抓参考静帧（标准 23 机位，2560×1267，tag=ref）

```powershell
node tools/ref_capture/capture_ref.mjs
```

- 输出：`tmp/refstills/ref-<view>.bgra`（23 个，每个 12,974,088 B = 8 + 2560×1267×4）。同名 `.png` 可用
  `node tools/ref_capture/bgra2png.cjs --all --tag ref` 生成，或抓取时加 `--png`。
- 本机首轮已缓存 shader：23 机位约 **26 s**；冷启动（`--fresh-profile` 或首次）shader 编译可能需要 1–2 分钟。
- 脚本会自己启动 `ref_server.mjs` 并在结束时关闭；Chrome 进程树结束时用 `taskkill /T /F` 清理。
- 退出码：`0` 全部成功；`2` 抓完但有视图失败/缺失（日志列出，可用 `--views` 单独重抓）；`1` 致命错误。

### 2) 旧云系统基线（`?oldClouds`，tag=refold）

```powershell
node tools/ref_capture/capture_ref.mjs --tag refold --old-clouds --views beach,pier,sunGlitter
```

输出 `tmp/refstills/refold-{beach,pier,sunGlitter}.bgra`（+ `.png`）。详见下文「参考默认云 vs oldClouds」。

### 3) 移植端同机位拍照 + 对比（标准命令）

`TW_DBGVIEW` 由 M0 baseline 任务实现；`tools/shot.ps1 -View <name>` 会设置 `TW_DBGVIEW=<name>` 并清掉旧的
`TW_EYE` / `TW_SHOT` 等变量：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/port-beach.bmp_0.bmp
```

`shot.ps1 -Out tmp/m0/port-beach` 产出 `tmp/m0/port-beach.bmp_0.bmp`（24-bit BI_RGB）、`port-beach.png`、`port-beach.log`。
`compare.mjs --view beach` 也会自动找 `tmp/refstills/ref-beach.bgra` 与 `tmp/m0/port-beach.bmp_0.bmp`，
上面的显式 `--ref/--port` 是为了让命令自解释；再加 `--out tmp/m0/cmp-beach.png` 出并排图（左 ref / 右 port）：

```powershell
node tools/ref_capture/compare.mjs --view beach --out tmp/m0/cmp-beach.png
```

`tools/shot.ps1` 默认 `-T0 0.26`；M0 baseline 的 `--shot` 固定 `dt=1/60`、`warmup=120`、`capture frame=120`
（日志会打印 `shot: fixed dt = 0.0166667 s, T0 = 0.26 s, capture frame = 120, warmup frames = 120`）。
`-View` 会写入 `TW_DBGVIEW`，日志出现 `[Tidewater] TW_DBGVIEW <name> eye = ... target = ... timeOfDay = ...` 即生效
（对照参考 `DebugViews.js` 的 p/yaw/pitch/time；本机实测 beach 为 `eye = -15 -58 3 target = -15 81.5522 -8.18806 yaw = 3.14159 pitch = -0.08 timeOfDay = 16.2`）。

> **TW_DBGVIEW 未就绪/旧构建时（TW_EYE fallback）**：不传 `-View`，改用 `viewmap.mjs` 生成的 `-Eye`/`-Tod`：
>
> ```powershell
> node tools/ref_capture/viewmap.mjs --shot beach pier
> # beach: -Eye "-15,-58,3,-15,81.55,-8.19" -Tod 16.2
> # pier:  -Eye "-75,-10,4,-138.24,114.12,-9.98" -Tod 15.5
> powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -Eye "-15,-58,3,-15,81.55,-8.19" -Tod 16.2
> ```
>
> fallback 只覆盖普通 DebugViews：**`lookSun` 视图（`sunFlare`/`swashFilm`/`swashFilmE`）的 yaw/pitch 是占位值，
> 需朝太阳二次瞄准，TW_EYE 只能近似**；`boatFish`/`boatHelm` 是 Bench 的船载机位，不在 DebugViews 里，
> 无法用 TW_EYE 映射。这两类必须用 `TW_DBGVIEW`（或 `TW_BOATCAM`/`TW_WHALECAM` 等其他机制）。
>
> **`TW_DBGVIEW` 只映射 28 个 DebugViews**（与参考 `window.__views` 一致）：`boatFish`/`boatHelm` 的参考静帧已抓，
> 但 port 端 `-View boatFish/boatHelm` 不在表内（会打印 `TW_DBGVIEW: unknown view ... keeping the authored camera`），
> 船载机位的 port 对拍需另用 `TW_BOATCAM`/`TW_BOATCAM_MODE` 或后续扩展；见 `tmp/m0/harness.md` 风险清单。

### 4) 生成入库的参考 JPEG 集（`refshots/`）

```powershell
node tools/ref_capture/make_refshots.mjs                         # 23 张 ref-*.jpg, 2560x1267, q:v 2, 约 19.33 MiB
node tools/ref_capture/make_refshots.mjs --tag refold --width 1280 --q 3   # 旧云 3 张, 1280x634, 约 0.5 MiB
```

`refshots/` 现有 26 张：23 张标准参考 + 3 张 oldClouds 低分辨率基线，合计约 **19.83 MiB**（README 说明见 `refshots/README.md`）。

## capture_ref.mjs 选项

| 选项 | 默认 | 说明 |
|---|---|---|
| `--tag <name>` | `ref`（`--old-clouds` 时 `refold`） | 输出前缀：`tmp/refstills/<tag>-<view>.bgra` |
| `--views <list>` | 标准 23 机位 | 逗号分隔；`default`/`all` = 23 标准集；`bench` = bench 默认 8 + `boatHelm`（9 个） |
| `--old-clouds` | 关 | URL 加 `oldClouds`，加载旧 `Clouds.js` 而不是默认 `SkyProClouds`（见下） |
| `--timeout <sec>` | `600` | 批量一轮的墙钟预算 |
| `--retries <n>` | `1` | 批量里缺失的视图逐张单拍重试次数 |
| `--retry-timeout <sec>` | `240` | 单张重试的预算 |
| `--out <dir>` | `tmp/refstills` | 输出目录（相对仓库根） |
| `--root <dir>` | `reference` | 参考源码目录 |
| `--port <n>` / `--collector <n>` | `5191` / `5190` | 静态 / 收集器端口 |
| `--debug-port <n>` | `9223` | Chrome DevTools 端口 |
| `--chrome <exe>` | `C:\Program Files\Google\Chrome\Application\chrome.exe` | 可用 `CHROME_PATH` 覆盖 |
| `--headed` | 关 | 非 headless（调试用；自动化请用 headless） |
| `--no-server` | 关 | 不启动 `ref_server`，复用已在运行的服务 |
| `--profile <dir>` | `tmp/chrome-ref-headless`（headed 为 `-headed`） | Chrome profile（保留 shader 缓存，加速重抓） |
| `--fresh-profile` | 关 | 开始前和结束后删除 profile（冷 shader 缓存） |
| `--png` | 关 | 每张 `.bgra` 顺带转 `.png` |
| `--quiet` | 关 | 减少轮询日志 |

行为要点：

- 批量 `shots()` 在一个页面会话里抓全部机位；若批量失败/超时，脚本对缺失视图逐张重拍并记录失败，不因单个视图
  失败而丢弃已抓结果（退出码 `2`，日志 `MISSING/FAILED: <view>`）。
- 每个输出文件在收集器端先写 `<name>.part` 再 `rename`，驱动端用「8 字节头 + `w*h*4` 大小 + 尺寸」校验后才算成功；
  开始前会删除同名旧文件，避免把上一轮文件误判为本轮成功。
- 页面内把 `window.__job`（`Bench.shots()` 的 Promise）包一层，捕获 `error:` 状态提前结束而不是干等到超时；
  输出末尾列出页面 `exception`/`error`（`/favicon.ico` 的 404 已由服务器回 204 静默）。
- Chrome 退出：先 `kill()`，Windows 上再 `taskkill /PID <pid> /T /F` 杀整棵进程树；`SIGINT/SIGTERM` 也会清理。
- 端口/进程占用会明确报错（见「故障排查」），不会自动去杀别人的进程；只有自己启动的 `ref_server`/Chrome 会被清理。

## ref_server.mjs

```powershell
node tools/ref_capture/ref_server.mjs [--root reference] [--out tmp/refstills] [--port 5191] [--collector 5190] [--host 127.0.0.1]
```

- 静态路由：`/` → `reference/index.html`；依次尝试 `reference/public/<rel>`、`reference/<rel>`、`reference/src/<rel>`；
  带路径穿越保护；`Cache-Control: no-store`；加 COOP/COEP 头。`GET /favicon.ico` 不存在时回 204。
- 收集器：`POST /<name>`（`name` 需匹配 `[\w.-]+`）→ 写 `<out>/<name>`（`.part` + rename）；`GET /health` 回 `ok`。
  收集器带 CORS 头，参考页面（`http://127.0.0.1:5191`）可直接 `fetch('http://127.0.0.1:5190/...')`。
- 端口占用：`EADDRINUSE` 时打印端口、占用排查命令并退出 1。环境变量：`TW_REF_ROOT`、`TW_REF_OUT`、`TW_REF_PORT`、
  `TW_REF_COLLECTOR_PORT`、`TW_REF_HOST`。

## 机位

标准集 = 23 个：**bench 默认 8 + boatHelm**（`Bench.DEFAULT_VIEWS` + `Bench.auto()` 的 `boatHelm`）+ **14 个额外 DebugViews 关键机位**。

| 组 | 机位 |
|---|---|
| bench 默认 + 船 | `beach`, `pier`, `sunGlitter`, `village`, `underwater`, `aerial`, `palms`, `boatFish`, `boatHelm` |
| 额外 DebugViews | `sunset`, `sunsetWest`, `waterline`, `swashFilm`, `swashAbove`, `shallowSeabed`, `pierShallows`, `surf`, `surfSide`, `swash`, `deepBlue`, `sunFlare`, `tLowSun`, `tCove` |
| 未纳入标准集（7 个 DebugViews） | `pierShallowsE`, `swashFilmE`, `tHeadW`, `tValley`, `tSummit`, `tStacks`, `tMorning` — 需要时 `--views` 指定 |
| Bench 专有（2 个，不在 `window.__views` 的 28 个 DebugViews 里） | `boatFish`, `boatHelm` |

参考 `window.__views` 列出 28 个 DebugViews 名称；`DebugViews.js` 里 `lookSun` 视图为 `sunFlare`、`swashFilm`、
`swashFilmE`（`Bench.shots()` 先跑 2 帧让天空/太阳更新，再按太阳方向重设 yaw/pitch）。

## compare.mjs

```powershell
node tools/ref_capture/compare.mjs --view beach
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra --port tmp/m0/port-beach.bmp_0.bmp --out tmp/m0/cmp-beach.png
node tools/ref_capture/compare.mjs --ref tmp/refstills/ref-beach.bgra --port tmp/refstills/refold-beach.bgra --quiet   # 两个 .bgra 也可比
```

| 选项 | 说明 |
|---|---|
| `--view <name>` | 由 view 推导默认路径：ref `tmp/refstills/<tag>-<view>.bgra`，port `tmp/m0/port-<view>.bmp_0.bmp`（找不到时试 `.bmp`） |
| `--ref <bgra>` / `--port <file>` | 显式路径；`--port` 接受 BMP，也接受 `.bgra`（自动按文件头 `BM` 识别，用于两次参考抓取/旧云对比） |
| `--tag <name>` | 默认 ref 文件前缀（默认 `ref`）；`--ref-dir`/`--port-dir` 改默认目录 |
| `--out <png>` | 并排 PNG：左 ref、右 port（5120×1267）。优先 ffmpeg `hstack`，无 ffmpeg 时退回纯 JS PNG（更大） |
| `--json` / `--json-out <file>` | JSON 结果（stdout / 写文件）；`--quiet` 只打印 SUMMARY 一行 |
| `--resize` | 尺寸不一致时把 port 面积重采样到 ref 尺寸（仅示意；默认直接报错并提示用 `-Res 2560x1267`） |
| `--fail-rmse <x>` / `--fail-ssim <x>` | 回归闸门：全帧 RMSE > x 或 SSIM < x 时退出码 3（可接 CI） |
| `--ffmpeg <exe>` | 并排图用 ffmpeg 路径 |

### 指标定义

- 颜色按 **RGB 0..255**（`.bgra` 的 BGRA 与 BMP 的 BGR 都先转成 RGB；不读/不比较 alpha）。
- **mean RGB**：区域 R/G/B 均值；`delta = port - ref`（有符号）。`RMSE`/`MAE` 在 R、G、B 三个通道上合并统计。
- **SSIM**：Rec.709 亮度 `Y = 0.2126R + 0.7152G + 0.0722B`；**不重叠 8×8 块**，每块用标准常数
  `C1=(0.01·255)²`、`C2=(0.03·255)²` 计算 SSIM，区域 SSIM = 落在该区域的块均值（按块中心归属）；`full` 即全帧
  块均值（本机 2560×1267 → 320×158 = 50,560 块，最后 3 行不参与 SSIM）。这是**简化的分块 SSIM**（不是 11×11 高斯
  滑窗版），对局部结构/边缘错位比全局均值敏感，适合做同机位回归；跨版本绝对值只作参考。
- **亮度分位数** `p5/p25/p50/p75/p95`：由 256 桶整数亮度直方图求（0..255），可看阴影抬升/压暗、云覆盖率变化。
- **histL1**：ref 与 port 的 256 桶亮度直方图总变差距离 `½·Σ|p_i - q_i|` ∈ [0,1]，0=分布相同，1=完全不重叠。
- 区域是**固定分带**，不是语义分割：`full`；`sky` = 顶部 38%（y 0–0.38）；`horizon` = 中带 38–62%；
  `fg` = 底部 38%（y 0.62–1.0）；`center` = 中心 25% 盒（x/y 0.375–0.625）。对 `aerial`/`underwater`/`waterline`
  等视角请按「上/中/下」读，不要当天空/海面/地面。需要语义区域时可在本文件 `REGIONS` 里加。
- BMP 解析：按头读 `dataOffset`、`biSize`、宽高（负高=top-down）、`bpp`、`compression`；支持 8-bit 调色板、
  24-bit BGR、32-bit BI_RGB / BI_BITFIELDS，行按 4 字节对齐；移植端 `--shot` 是 24-bit BI_RGB bottom-up。
- 尺寸不同默认报错（提示 `-Res 2560x1267`）；`--resize` 用面积平均重采样到 ref 尺寸。

### 为什么不是 0 差异 / 参考噪声地板

参考是 WebGPU/WGSL，移植端是 OpenGL/GLSL；参考 bench 用 `dt=0`、`G.time=1000` 冻结时间，移植端用固定
`T0` + 固定 `dt=1/60` + 固定帧数近似冻结。两边不是 bit-exact，目标是「同机位/同时间/同分辨率下统计与观感接近」。
参考侧**安静环境**下重复抓取是逐像素一致的：同一脚本多次抓 `beach` 的 SHA256 相同（`7b6f6ae8…`），互比
`RMSE=0.00, SSIM=1.0000`（实测见 `tmp/m0/harness.md` / `tmp/m0/determinism.txt`）。

但参考默认云路径有一个**很小的环境/时序敏感项**：GPU 繁忙（其它进程同时渲染/构建）时抓的 23 张，整帧均匀比安静
重抓暗约 `+0.42/255`（beach `RMSE=0.66, SSIM=0.9982, histL1=0.0171`，分区 delta 都在 +0.3~+0.5）；`?oldClouds` 的
3 张不受影响（前后 hash 相同）。因此把 **~0.7 RMSE 当作参考噪声地板**：远小于 port 与参考的 27–35 RMSE，不影响
结论，但若重抓后与 `refshots`/基线差 RMSE≈0.66，先怀疑这个变体，安静环境重抓即可；回归比较以同一次/同一环境会话为准。
本仓库的基线（`tmp/refstills` 与 `refshots/`）是安静重抓结果，与 17:51 旧抓取一致。移植端数值应主要与自身前后版本比较趋势。

## 参考默认云 vs oldClouds

`reference/src/App.js:119-120`：

```js
// sky-pro-webgpu's clouds ("Partly cloudy"); ?oldClouds: the previous ones
this.clouds = qs.has( 'oldClouds' ) ? new Clouds( renderer, this.atmosphere ) : new SkyProClouds( renderer, this.atmosphere );
```

- **默认（`ref`）**：`SkyProClouds`（sky-pro-webgpu 的 "Partly cloudy" 云，参考当前代码实际运行的云系统）→ **验收目标**。
- **`?oldClouds`（`refold`）**：旧的 `Clouds.js`（低空小积云 + 纤维状卷云，早期 README/截图那一版）→ 仅作旧云基线/对照。
  两者不只是云形不同，云阴影/环境光/水面反射也会跟着变，所以整帧差异明显。本次实测（2560×1267，同机位）：

| view | 全帧 delta RGB (old - default) | RMSE | SSIM | histL1 |
|---|---|---|---|---|
| beach | (+0.49, -1.08, -1.21) | 15.57 | 0.9177 | 0.0760 |
| pier | (+0.07, -0.99, -0.69) | 13.99 | 0.9116 | 0.0712 |
| sunGlitter | (-3.44, -2.39, -0.21) | 12.46 | 0.9070 | 0.0497 |

结论：默认与 oldClouds 的差异（RMSE 12–16）远大于参考噪声地板（~0.7 RMSE）也大于当前移植端与参考的典型差异量级；
对拍/验收**一律用默认 `ref`**，`refold` 只用于评估「换云系统」的观感/指标变化，别把两者混用。oldClouds 低分辨率
JPEG 基线在 `refshots/refold-{beach,pier,sunGlitter}.jpg`（1280×634, `-q:v 3`），原始 2560×1267 在
`tmp/refstills/refold-*.bgra`（不入库）。

## 故障排查

**重抓后与 `refshots/` 或基线差 RMSE≈0.66（SSIM≈0.9982）**：这是参考默认云路径的负荷/时序小变体（整帧均匀
~+0.42/255；`?oldClouds` 不受影响），不是抓坏了。安静环境重抓即可回到基线；见上文「参考噪声地板」与
`tmp/m0/determinism.txt`。若差值远大于 1，再查机位/源码/端口。

**端口占用（5191 / 5190 / 9223）**：`capture_ref` 会报 `cannot start ref_server: static port 5191 is already in use ...`
或 `Chrome DevTools port 9223 is already in use`，并给出排查命令。常见来源：
- 旧版 `tmp/refharness.mjs` 还占着 5190/5191（历史遗留）。清掉：
  `Get-CimInstance Win32_Process -Filter "Name='node.exe'" | Where-Object { $_.CommandLine -match 'refharness|ref_server' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }`
- 上次 Chrome 没退干净：
  `Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" | Where-Object { $_.CommandLine -match 'chrome-ref' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }`
- 查看端口占用：`Get-NetTCPConnection -LocalPort 5190,5191,9223 -State Listen | Select-Object LocalPort,OwningProcess`
- 若已有 `ref_server` 在跑且想复用：`capture_ref.mjs --no-server`。
- 调试端口冲突可换 `--debug-port <n>`；端口本身可换 `--port/--collector`（注意换后 Chrome 页面 URL 会跟着变）。

**Chrome 起不来 / `navigator.gpu` 为 false / 抓不到文件**：
- 更新 Chrome/Edge 到支持 WebGPU 的版本；确认不是远程桌面/无 GPU 会话；`--headed` 可看页面（但自动化请用 headless）。
- 首次/清缓存后 shader 编译慢，适当调大 `--timeout`（默认 600 s）。
- `--views` 拼写错误会显示在 `MISSING/FAILED`；可只重抓失败机位：`--views <失败列表>`。
- 页面 `exception`/`console.error` 会打印在日志末尾；`--quiet` 只减少状态轮询。

**Chrome profile / 清理**：默认保留 `tmp/chrome-ref-headless` 作 shader 缓存（不入库）。`--fresh-profile` 会在开始前
和结束后删除它（冷缓存，首轮慢）。脚本只自动杀自己启动的 Chrome 进程树（`taskkill /T /F`）和 `ref_server`，不会动
其它 Chrome 窗口；结束时如果 profile 被占用，会等 300 ms 再退出。抓完可自查：
`Get-CimInstance Win32_Process -Filter "Name='chrome.exe'" | Where-Object { $_.CommandLine -match 'chrome-ref' }` 应为空，
`Get-NetTCPConnection -LocalPort 5190,5191 -State Listen` 应无监听。

**compare 报尺寸不一致**：移植端默认可能是 1600×900/1920×1080；对拍请用 `tools/shot.ps1 -Res 2560x1267`，
与参考 bench 的 2560×1267 一致；`--resize` 只是应急的示意值。

**`refshots` 体积**：2560×1267、`-q:v 2` 共约 19.33 MiB；加 3 张 1280×634 oldClouds 后约 19.83 MiB。若需更小：
`--width 1920`（约 11–12 MiB）或 `--width 1600 --q 3`；**不要用 JPEG 做 compare 指标**（压缩损失会污染数值），
指标一律用 `.bgra`。

## 许可与来源

- 工具脚本为本项目代码（随仓库）。
- 参考静帧/JPEG 来自 Tidewater 参考页面（截图由 `capture_ref.mjs` 在 headless Chrome 中生成），Tidewater 以
  **MIT License** 发布（Copyright (c) 2026 DRG Software Solutions LLC，见 `reference/LICENSE`、`reference/CREDITS.md`）。
- `refshots/` 仅作回归基线/审阅用途；来源、日期、分辨率与许可见 `refshots/README.md`。
- `reference/` 不入库（`.gitignore`），需从上游获取；`tmp/refstills/*.bgra`、`tmp/chrome-ref-*`、移植端 BMP 也不入库。
