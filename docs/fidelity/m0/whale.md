# M0 / task-3：鲸鱼资产恢复与验证（B6）

日期：2026-12-14（18:47–18:57）｜执行：m0-whale｜状态：**完成**（资产 4 件 + 工具 + 现有 exe 运行验证 + 截图；另修 1 个 whale.inc RNG 移植 bug 并重建重验）

写入范围：`tools/assets/make_whale_assets.mjs`（新建）、`osgverse/applications/tidewater_demo/assets/whale/*`（gitignore 内）、`osgverse/applications/tidewater_demo/whale.inc`（小修：wrand + 头部注释）、`tmp/m0/whale*`。未改 `tidewater_main.cpp`/其它资产，未 commit。

---

## 1. 结果一览

| 项 | 结果 |
|---|---|
| 工具 | `tools/assets/make_whale_assets.mjs`：自包含（仅 node 内置模块）、可从仓库根重复运行、带 `--check`/`--in`/`--out` |
| 资产 | `assets/whale/` 4 件齐全，尺寸/哈希与审计原型逐字节一致（见 §2） |
| 日志 | `whale model: 3469416 B, LOD tris 79870 / 11602 / 1734`；`whale rig: zHead 5.95 dz 0.40641 root frame 15`；albedo / normal 两个 raw 均 `loaded: 1024x512`；无 `whale rig file missing` |
| 可视验证 | `TW_WHALECAM` 在 `--shot` 模式下**生效**；已拍并读图确认：喷气柱 + 背脊/胸鳍（`whale-whalecam.png`、`whale-blow-close.png`）、尾鳍上举 + 滴水 + 躯干（`whale-fluke-behind.png`、`whale-fluke.png`、`whale-fluke-side.png`） |
| whale.inc 小修 | ① `wrand()` 漏了 `t ^ (t >> 14)`（参考 mulberry32），导致随机数恒 ≈0：喷气恒 3 次、d 恒 7 s、拍鳍恒左侧/18 s；修复后与参考 seed=1 一致：**5 次喷气 / 26 keys**、d=7.016/10.165/12.886/12.810、breach 选中（0.2811<0.5）。② 头部注释更新（height→normal 已不是“未采样”）。已用 `tools/build.ps1` 重建并重验 |
| 新发现（未修，M2） | breach 实际“不跃出”：breach 前下潜被海底夹紧（`yT=max(water-9, floor+5.2)`，该处 floor≈-7.5 → y 卡在 ≈-2.4 m），launch key 1 帧内就转入 `air`，vy≈0.2 → 没有腾空。证据 `whale-breach-probe.*`；详见 §6 |

---

## 2. 资产与 SHA256

输入 `reference/public/models/whale/`：`humpback.bin` 3,469,416 B；`humpback.json` 4,106 B；`humpback_albedo.png` 4,289,686 B（4096×2048 RGBA8）；`humpback_height.png` 12,896,017 B（4096×2048，16-bit packed R/G）。

输出 `osgverse/applications/tidewater_demo/assets/whale/`：

| 文件 | 尺寸 | SHA256 |
|---|---|---|
| `humpback.bin` | 3,469,416 B | `b3a31801a393489331bc3dd4fd5be64cbad32ac4e159f5180e0eb028d489a92d` |
| `twwhale_rig.txt` | 3,571 B | `4bedff6ac4917e981380a1aa3ab2a4e322e86050b8c645733137f8f75908bf01` |
| `whale_albedo_1024x512.raw` | 2,097,152 B | `b4f6678484f27bcca958487b5e7285d1f4b4061df7d60c64a9c474933b0f535c` |
| `whale_normal_1024x512.raw` | 2,097,152 B | `fb06881a15cb2b7f1dc5e244b4b063ebf6ddf725289273b74362ebd5c8e35c3f` |

- 4 个哈希与 life 审计 agent 临时生成的 `tmp/audit/life/stage/whale/` **逐字节相同**（`--check --out tmp/audit/life/stage/whale` 也全 OK）→ 算法/格式与已验证原型一致，无回归。
- 格式与 `whale.inc` 对齐：rig = `snoutZ / notchZ / blowhole xyz / pecL xyz / pecR xyz / c z y`（200 个 centerline 采样）；纹理 = 1024×512 RGBA8（albedo sRGB 字节；normal rgb=切空间法线×0.5+0.5、a=height/AO）；`humpback.bin` 原样拷贝；LOD 偏移表由 `--check` 与 `humpback.json levels` 交叉核对（当前 `whale.inc LODS[3]` 一致）。
- 输出目录被 `osgverse/applications/tidewater_demo/assets/.gitignore` 忽略（`git check-ignore` 命中 `*`），符合“assets 被 gitignore”的约定。
- normal 统计（确认不是空图/纯平）：rgb mean = 127.5/127.4/248.1，std = 18.1/33.8/15.8；height(a) mean=109.4 std=10.6。
- 选 `--check` 只读校验（重新在内存中构建并逐字节比较，不写盘；同时校验 bin 尺寸 3,469,416、两张 raw 2,097,152、`whale.inc` LOD 表）。失败时退出码 1。

运行/校验命令：

```powershell
node tools/assets/make_whale_assets.mjs            # 生成 4 文件
node tools/assets/make_whale_assets.mjs --check    # 退出码 0；输出 4 行 OK + whale.inc LODS 核对 OK + CHECK OK
node tools/assets/make_whale_assets.mjs --check --out tmp/audit/life/stage/whale   # 对照审计原型，同样 OK
```

`--check` 实测输出（节选）：

```
 OK   humpback.bin  3469416 B  sha256=b3a31801...
 OK   twwhale_rig.txt  3571 B  sha256=4bedff6a...
 OK   whale_albedo_1024x512.raw  2097152 B  sha256=b4f66784...
 OK   whale_normal_1024x512.raw  2097152 B  sha256=fb06881a...
 OK whale.inc: whale.inc LODS[3] matches humpback.json (nv/ni/pos/nrm/uv/rig/index)
CHECK OK: 4 files match a fresh build from the upstream reference assets
```

---

## 3. whale.inc 小修（+ 重建）

### 3.1 `wrand()` RNG 移植 bug（功能修复，1 行）

参考 `reference/src/world/marine/WhaleBrain.js:506-517`：

```js
t = t + Math.imul( t ^ t >>> 7, 61 | t ) ^ t;
return ( ( t ^ t >>> 14 ) >>> 0 ) / 4294967296;
```

旧移植 `whale.inc:158-169`（修复前）返回 `(t >> 14) / 2^32`（漏了 `^ (t >> 14)`），结果每次抽样 ≤ 262143/2^32 ≈ 6.1e-5，几乎恒 0：

- `n = 3 + floor(w*4)` → 恒 3 次喷气（参考 seed=1 为 5 次）；
- `d.t = 7 + w*6` → 恒 7.0 s（参考 7.016 / 10.165 / 12.886 / 12.810）；
- `w < 0.5` 恒真 → breach 每轮必选（参考 seed=1 的 0.2811 也恰好选中，但逻辑上失去随机性）；
- 拍鳍恒左侧、恒 18 s 一次（参考 side/计时随机 18–43 s）。

修复为 `(unsigned int)(t ^ (t >> 14)) * (1.0/4294967296.0)`（与 `WhaleBrain.js` 位运算一致；`_startSequence`/`_flippers` 的抽取顺序已逐行核对一致）。用参考 mulberry(1) 复核得到：n=5，d=[7.016, 10.165, 12.886, 12.810]，breachRoll=0.2811 → 26 keys。

修复前后运行日志对比：

```
# 修复前（旧 exe）
[Tidewater] whale surfacing: 3 breaths, 18 keys
# 修复后（新 exe）
[Tidewater] whale surfacing: 5 breaths, 26 keys
```

### 3.2 头部注释（文档）

旧注释：“The 12 896 017 B height map is not sampled (see REPORT25)”（与 P16 代码/`REPORT25` 不存在矛盾）。改为：height 已解码为 tangent normal + height/AO，4 件资产由 `tools/assets/make_whale_assets.mjs` 从 `reference/public/models/whale` 生成。

### 3.3 构建

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
```

```
osgVerse_Tidewater.vcxproj -> D:\...\build\verse\bin\osgVerse_Tidewater.exe
BUILD OK  exe=2739712  2026/12/14 18:51:43  D:\...\build\verse\bin\osgVerse_Tidewater.exe
```

- 构建走 `tools/build.ps1` 的 `tmp/build.lock` 串行锁；此次构建同时带上了并行 agent 当时已落盘的 fish/audio/props 改动（运行日志出现 `scanned props loaded: 14 meshes`、`audio: 3/3 layers started`），与本任务无关。
- 之后其他 agent 又重建过：**当前 exe = 2,742,784 B，2026/12/14 18:54:29，SHA256 `71819d65c2bfad296d4c9f7ae42d93b84b237d070f1aef1b5d2a879f461a0353`**；最终验证（18:54:55）即在这版 exe 上跑，仍含本修复（日志 `5 breaths, 26 keys`）；18:55:48 复核 exe 未再变化。
- 重建后 `tmp/m0/whale-whalecam.png` 与修复前同一时刻/机位截图**逐字节相同**（SHA256 `9e49bf74…`）→ 首喷窗口/画面未受 RNG 修复影响。

---

## 4. 运行验证（现有 exe，`--shot`）

**关于 `TW_WHALECAM`**：`whale.inc:1472-1488 cameraFollow()` 解析 `"dist,azDeg,height"`（默认 26,200,4.0，height 是相对本地水面的高度），在 `tidewater_main.cpp:3239-3240` 每帧 `twWhale::step` 之后调用；`--shot` 不屏蔽它（只有 `TW_EYE/TW_VIEW/TW_SHOT/TW_CAM` 会改静态相机，`tidewater_main.cpp:3076-3077`，本任务都没设）。所以 **`TW_WHALECAM` 在 shot 模式生效**。

- ⚠️ `TW_WHALECAM=1` 不是开关：`sscanf("1","%f,%f,%f")` 只设 dist=1.0（az 仍 200、h 仍 4.0）→ 相机贴到鲸鱼 1 m 处，不可用。必须给三值，本报告用 `TW_WHALECAM=20,200,3.0` 等。
- `TW_WHALE_SKIP=<秒>`：启动时以 1/60 步进脑模拟；`--shot` 在固定 1/60 下于 **第 120 帧**抓图 → **抓图时刻 ≈ skip + 2.0 s**（抓图后循环跑到 138 帧，CSV 会多 0.3 s）。
- `TW_WHALELOG=<绝对路径>`：逐帧状态 CSV（`t,u,frac,y,state,seqI,pitch,roll,blow,flukeUp,speed,px,pz,lod,dist,nx,ny,blowH,wakeEmit`）；相对路径会落在 `build\verse\bin`，要用绝对路径。
- shot.ps1 默认 `TW_T0=0.26`、`TW_ADAPT=2`（固定曝光）；`-ExtraEnv` 用 `;` 分隔。

参考时间线（修复后，seed=1；实测 seq 开始 ≈ 14.4 s）：

| 事件 | key 开始(全局 s) | 备注 |
|---|---|---|
| 第 1 次喷气 | 23.3 | 喷气窗口 24.1–25.5，峰值 ≈24.8；抓图用 `TW_WHALE_SKIP=22.8` |
| 第 2/3/4/5 次喷气 | 43.0 / 65.7 / 91.0 / 116.4 | 窗口分别 +0.6..+2.0 s |
| breach a (下潜) | 119.8 | 实际被海底夹紧，见 §6 |
| breach launch→air | 126.85 | 1 帧内转 air，无腾空 |
| 尾鳍上举 (fluke) | 141.86–146.36 | flukeUp 0.79 @145.4；`TW_WHALE_SKIP=143.4`（抓 145.4）/ 143.6 / 143.8 |
| 终潜→巡航 | 146.36–160.36 | 之后 state=0 |

日志（`tmp/m0/whale-whalecam.log`，当前 exe，节选）：

```
[Tidewater] whale model: 3469416 B, LOD tris 79870 / 11602 / 1734
[Tidewater] whale route: 618.451 m, 2474 samples, yawWrap 6.2805 rad
[Tidewater] whale rig: zHead 5.95 dz 0.40641 root frame 15
[Tidewater] .../assets/whale/whale_albedo_1024x512.raw loaded: 1024x512
[Tidewater] .../assets/whale/whale_normal_1024x512.raw loaded: 1024x512
[Tidewater] whale surfacing: 5 breaths, 26 keys
[Tidewater] whale skipped 22.8 s: u 169.02 frac 0.273297 y -1.70759 state 1
```

默认视角（`whale-default.log`）同样出现 `whale model: 3469416 B, LOD tris 79870 / 11602 / 1734` 与两个 raw 的 `loaded: 1024x512`；**没有** `whale rig file missing` / `whale geometry missing` / `whale LOD out of range`。当前产物里仅剩标题叠图 `title overlay missing`（属其他 agent 范围；props/audio/signs 已由并行任务补齐）。

### 截图（均已读图确认）

| 文件 | 机位/时刻/状态 | 画面内容 | SHA256（节选） |
|---|---|---|---|
| `tmp/m0/whale-whalecam.png` | `TW_WHALECAM=20,200,3.0`，skip 22.8 → t=24.8，blow=0.94，y=-1.66，dist=20.45，LOD0 | 海面中央白色喷气柱 + 水线下深色鲸背/身体；与修复前同帧逐字节相同 | `9e49bf748376…` |
| `tmp/m0/whale-blow-close.png` | `10,200,1.0`，skip 22.9 → t=24.9，blow=0.87，y=-1.66，dist=10.25 | 更近：大喷气柱 + 水下深色躯干/胸鳍轮廓；喷气略过曝（粒子白） | `67e118d3678a…` |
| `tmp/m0/whale-fluke-behind.png` | `14,215,3.0`，skip 143.6 → t=145.6，flukeUp≈0.83，y≈-4.0 | 躯干 + 胸鳍清晰可见；尾鳍上举出水面（半透明尾叶 + 滴水） | `e40eca8388fe…` |
| `tmp/m0/whale-fluke.png` | `16,255,3.0`，skip 143.8 → t=145.8，flukeUp≈0.87 | 正后方：尾鳍上举 + 成串滴水 + 水下躯干（end-on，较细） | `508f9da7d703…` |
| `tmp/m0/whale-fluke-side.png` | `16,180,4.0`，skip 143.6 → t=145.6，flukeUp≈0.83 | 侧视：尾鳍/滴水在右上方，逆光水面高光较强 | `51dd1fe12cdd…` |
| `tmp/m0/whale-default.png` | 默认 walker 视角 | 默认开场机位（鲸鱼不在画面内，仅作日志/默认路径基线） | `f3759b277761…` |
| `tmp/m0/whale-breach-probe.png` | `22,200,4.0`，skip 125.6 → t=127.6（breach air 段） | 鲸鱼未跃出（y=-2.46 仍在水下，只见水面/水滴）→ §6 证据 | `261c9ae09f31…` |

对应状态 CSV：`whale-whalecam.csv`、`whale-blow-close.csv`、`whale-fluke-behind.csv`、`whale-breach-probe.csv`（`whale-fluke` / `whale-fluke-side` 未单独开 CSV，状态取自相邻时刻的 `whale-fluke-behind.csv` 与日志；`whale-fluke-behind.csv` 记录的是 az=215 之前 skip=143.4 那次的状态，t=145.4 时 flukeUp=0.785）。

---

## 5. whale.inc 资产相关检查结论

- 4 件资产缺失导致的路径已全部打通：`load()` 读取 rig + bin；`create()` 加载 albedo（sRGB、mipmap）与 normal raw（LINEAR、CLAMP），`whaleHasTex/whaleHasNormal` 均为 1，日志有 `loaded: 1024x512`。
- `whale.frag` 的 normal 用法与生成格式一致：`nm.xyz*2-1`、`tn.xy*=0.55`、与几何法线 `mix 0.35`；`nm.a` 作 height/AO `cavity = mix(0.72,1.0,smoothstep(0.30,0.75,a))`；无通道/编码错位迹象（截图里背部有明暗起伏，不是平贴花）。
- 资产缺失时不会静默：`readRigFile` / `load` 分别打 `whale rig file missing` / `whale geometry missing` / `whale LOD ... out of range`（`twLoadRawRGBA` 缺文件走 neutral fill 并打 `missing texture`）。
- 除 §6 外，W2（normal 由 height 二次推导 ≠ 参考 3-tap bump/顶点 relief）、W3（鲸影，未进 caster）、W4（尾迹 slick 未并入海面材质）、W5（拍鳍水花：`prevSlaps` 定义了但 `wakeMarks` 未用，确认属实）、W6（鲸音）均按计划留待 M2，本次未动。

---

## 6. 未完成项 / 新发现（建议 M2 处理）

1. **breach 不腾空（新发现，未修）**：修复 RNG 后 breach 在 key18 `a`（目标 depth=9，7 s）开始下潜，但该处深度被 `yT = max(water - depth, floorz + 5.2f)` 夹住：`whale-breach-probe.csv` 显示 key18（t≈119.85–126.85）里 y 始终在 ≈-2.3…-2.4（key18 结束 126.845 时 y=-2.405；若自由下潜应≈-8.6），`floorz ≈ -7.5`（该段海床约 7.5 m，低于注释里路线“≥8.8 m 水深”的设计值，或 24 m 前视采样扫到了浅处）；随后 launch key 因 `y > water - 2.5` 已成立而 1 帧内（126.846→126.863 s）转入 `air`，vy≈0.24，无腾空/入水水花；快照 t=127.6 时 y=-2.46 仍在水下（`whale-breach-probe.png` 看不到鲸鱼跃出）。修复前（3 次喷气）的 breach 时刻未单独截拍，是否同样被夹紧未验证。建议 M2 检查该段 `islandHeight` 与参考地形/路线水深，或核对 `floorAtRef` 的坐标系与 lookahead 采样；本轮未改以免超出资产恢复范围。
2. **W2/W3/W4/W5/W6** 同 §5，留待 M2。
3. **`TW_WHALECAM=1` 不是布尔开关**（见 §4）；文档/脚本若引用应写 `dist,azDeg,height`。`TW_WHALECAM` 的值会与 `TW_BOATCAM` 同时生效（后者在 main 里 else-if 之外独立 setViewMatrix）——本轮未同时使用。
4. `--check` 会核对 `whale.inc` 的 `LODS[3]`；若 M2 改了 LOD 表/偏移，需同步更新 `humpback.json` 或让检查跟随新的约定（当前一致，无需动作）。
5. 并行 agent 仍在改 fish/audio/props 等并重建 exe；本报告的“当前 exe”为 18:54:29 那版（SHA256 见 §3.3）。若后续重建，whale 行为应保持（whale.inc 未再变）。

---

## 7. 复现命令（可直接粘贴）

```powershell
# 1) 资产（生成 + 只读校验）
node tools/assets/make_whale_assets.mjs
node tools/assets/make_whale_assets.mjs --check

# 2) 默认 shot（日志基线：whale model / loaded / 5 breaths）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-default -Res 960x540

# 3) 喷气（t=24.8，blow≈0.94；抓图 = skip 22.8 + 2.0 s）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-whalecam -Res 960x540 `
  -ExtraEnv 'TW_WHALECAM=20,200,3.0;TW_WHALE_SKIP=22.8;TW_WHALELOG=D:\BaiduSyncdisk\wmj_work\XJ\OSG\tmp\m0\whale-whalecam.csv'

# 3b) 近景喷气/背脊
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-blow-close -Res 960x540 `
  -ExtraEnv 'TW_WHALECAM=10,200,1.0;TW_WHALE_SKIP=22.9;TW_WHALELOG=D:\BaiduSyncdisk\wmj_work\XJ\OSG\tmp\m0\whale-blow-close.csv'

# 4) 尾鳍上举（flukeUp≈0.83；抓图 = 143.6 + 2.0 s）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-fluke-behind -Res 960x540 `
  -ExtraEnv 'TW_WHALECAM=14,215,3.0;TW_WHALE_SKIP=143.6'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-fluke -Res 960x540 `
  -ExtraEnv 'TW_WHALECAM=16,255,3.0;TW_WHALE_SKIP=143.8'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-fluke-side -Res 960x540 `
  -ExtraEnv 'TW_WHALECAM=16,180,4.0;TW_WHALE_SKIP=143.6'

# 5) breach 探测（证明未腾空；air 段 t=127.6）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/whale-breach-probe -Res 960x540 `
  -ExtraEnv 'TW_WHALECAM=22,200,4.0;TW_WHALE_SKIP=125.6;TW_WHALELOG=D:\BaiduSyncdisk\wmj_work\XJ\OSG\tmp\m0\whale-breach-probe.csv'

# 6) 若改 whale.inc 后重建
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
```
