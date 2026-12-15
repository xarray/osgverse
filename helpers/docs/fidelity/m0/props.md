# M0 / W2：扫描道具 + 招牌 repack 与路径修复报告

> 任务：`task-4`（M0 props/signs）。只改了 scope 内文件：
> `tools/assets/repack_props.mjs`、`osgverse/applications/tidewater_demo/assets/props/*`、
> `osgverse/applications/tidewater_demo/props_scene.inc`、`osgverse/assets/shaders/tidewater/prop.frag`、
> `tmp/m0/props*`。未改 `main.cpp`/`village.inc`/`gen`/`textures.inc`/`props.inc`；未 git commit。

## 0. 结论摘要

- 缺的 props 资产已从 `reference/public/models/props/` 完整重生：`props_atlas_a.raw`（2048² RGBA8，15 格）、
  `signs_2048x1024.raw`（= `signs.png` 解码，逐字节一致）、`props_catalog.txt`（14 行）、
  `meshes/<name>.obj` + `.mtl`（14 套，合计 40,587 v / 131,850 i = 43,950 tris）。
- 运行日志：`scanned props loaded: 14 meshes, atlas 2048^2`；两个 atlas 从 `TW_ASSET_DIR` 指向的
  `…/tidewater_demo/assets/props/` 加载；`props: 5 drawables, 92514 vertices, 60835 triangles`
  （审计基线 69,669 / 33,852；9 个扫描实例三角数精确 +26,983）；无 `props_catalog.txt missing`、
  无 `missing texture: …/props/…`、无 OBJ `were reversed` 警告。
- `twScan::DIR` 已从写死的 `D:/OSG/...` 改为运行时 `g_assetDir + "props/"`（`props.inc:999` 调用处未动）。
- 颜色空间：raw 保持源文件的 sRGB 字节（与 `signs.png`/JPEG 解码逐字节一致）；`prop.frag` 里补了
  精确 sRGB→linear 解码（对应参考的 `rgba8unorm-srgb`）。`textures.inc` 未改。
- 额外发现并修复（在 `props_scene.inc` 内）：扫描实例表原来把 9 个道具**整体镜像**到摊子另一侧
  （`local(-s.x,…)` 的符号），且 `fish_knife`/`fishermans_hat`/`lifebuoy` 的参考 `rx/rz` 没传。
  已按 `FishStand.js`/`StallKit.js` 修正；投影与参考逐项对齐，见 §6 与 `tmp/m0/props-compare-stall.png`。
- 截图：`tmp/m0/props-title*.png`（起始/标题机位：Joe 摊在右缘，招牌 `JOE'S FR…`、箱堆可见）、
  `props-stall-frontal/closeup.png`（近景）、`props-counter-close.png`（招牌全文 + 案板/刀/帽子/灯笼/救生圈）、
  `props-village*.png`（`-View village`，与 `ref-village` 同机位同宽高比对照）、`props-start.png`（beach DebugView）。
- 注意：`-Eye "-15,-58,3,-15,81.55,-8.19"` 的 beach 相机**朝向码头/大海**，扫描道具全部在 Joe 摊（其背后），
  所以 `props-start.png` 里没有扫描道具（参考 `ref-beach.png` 也没有）；“起始处的箱堆/招牌”请看
  `props-title*.png`、`props-stall-*.png`。

## 1. 交付物与校验值

| 文件 | 大小 | 说明 / sha256 |
|---|---:|---|
| `assets/props/props_atlas_a.raw` | 16,777,216 B | 2048² RGBA8，4×4×512² cells，cell = layer（15 个），cell 15 填中性灰 `128,128,128,255`；sha256 `1e59830f08b9f683e999c4e7de052fb6dd7a673b4cab040c4ef0ba81e93969fc` |
| `assets/props/signs_2048x1024.raw` | 8,388,608 B | 2048×1024 RGBA8 = `signs.png` 解码（alpha 保留）；sha256 `299aa97547b8815d793f169047d5b6a28f16aa2c91daa605ccf63ffc2313bcfa` |
| `assets/props/props_catalog.txt` | 2,407 B | 14 行 `name cell vc ic` + 注释（layer↔cell、bbox）；sha256 `662a5aaba7b81cd1e9f764b29f760bf2493ae48f4bd01cff8b83c4551e8c52e5` |
| `assets/props/meshes/*.obj` | 14 个，5,349,908 B | `v/vn/vt/f`，每 prop 一个 `o`，UV 已映射到 atlas |
| `assets/props/meshes/*.mtl` | 14 个，4,410 B | 占位白材质（`Kd 1 1 1`），避免 OSG OBJ loader 缺 mtllib 警告；运行时用 prop shader + atlas |
| `tools/assets/repack_props.mjs` | 新文件 | 自包含 Node 脚本（PNG 用 zlib 纯 JS 解码；JPEG 用 ffmpeg） |

未生成 `props_atlas_a.png` / `signs_2048x1024.png`（MANIFEST 里标注“运行时不读”）；预览图在
`tmp/m0/props-atlas-preview.png`、`tmp/m0/props-signs-preview.png`（与 raw 逐字节同序，可直接看 cell 布局）。

## 2. 脚本用法

```powershell
# 在仓库根；生成 assets/props（覆盖写、结果确定），可选写 atlas/signs 预览 PNG 到 tmp/m0
node tools/assets/repack_props.mjs
node tools/assets/repack_props.mjs --preview tmp/m0
node tools/assets/repack_props.mjs --src reference/public/models/props --out osgverse/applications/tidewater_demo/assets/props
```

- `--ffmpeg <path>` / 环境变量 `FFMPEG` / PATH 上的 `ffmpeg` / `C:/Program Files/nodejs/ffmpeg.exe` 依次探测；
  本次用的是 `ffmpeg version 6.1.1-essentials_build-www.gyan.dev`。
- `--preview <dir>` 额外写 `props-atlas-preview.png`、`props-signs-preview.png`（只用于目检，不参与运行时）。
- 确定性：重复运行 atlas/signs 的 sha256 不变（已实测）；OBJ 内容逐字节确定。
- 运行时会打印：每个 cell 的文件/cell/行列、每个 prop 的 cell/vc/ic/layers/panes/winding-flipped/UV 范围、
  总顶点/索引、文件数。脚本内部有自检（bin 长度/偏移、索引越界、layer 范围、14 个 prop 覆盖整个 buffer、
  signs 尺寸、JPEG 解码长度等），失败即非零退出。

## 3. 数据格式 / UV / 行序约定（已核对参考与 port）

来源：`reference/public/models/props/{props.bin,props.json,signs.png,p_*_a.jpg}`；
参考加载/着色：`reference/src/game/StallKit.js`（`loadStallAssets`、`KitBuilder.prop`、`propLayers`、shader）、
`reference/src/game/FishStand.js`（`K.prop` 位置/角度）、`reference/tools/props/build.mjs`（资产生成）。

1. **props.bin**：`vertexFloats=9` = `pos3, normal3, uv2, layer1`；`indexByteOffset = 1461132`，索引 `uint32`
   相对本 prop 的顶点起点。`props.json`：14 个 prop、15 个 layer（`layers` 顺序：wooden_crate_02, wooden_crate_01,
   wooden_bucket_01, fish_knife, wooden_cutting_board, lifebuoy, wooden_lantern_01_0, wooden_lantern_01_1,
   fishermans_hat, WoodenTable_03, metal_jerrycan_green, plastic_jerrycan, life_jacket, metal_toolbox,
   wooden_display_shelves_01）。
2. **Atlas 布局**：2048²，4×4 cells ×512²；`cell = layer`，`col = cell % 4`，`row = cell / 4`；
   15 个 layer 占 cell 0–14，cell 15 填中性灰 `(128,128,128,255)`。albedo 来自 `p_<layer>_a.jpg`（全部存在，512²）。
3. **行序（top-down）**：raw 的第 0 行 = 图像顶部；`twLoadRawRGBA` 按原样上传（OSG 默认 origin），GL 的 `v=0`
   落在内存第一行；源 UV 是 glTF/Poly Haven 的“v 向下”，OSG OBJ loader 对 `vt` 不做翻转，`props_scene.inc`
   的 signs 矩形也是 v=0 在顶部（`ATLAS_JOE = {0,0,1,0.25}` 对应顶部 256 行）。因此**全程不翻转**：
   cell (col,row) 放像素行 `[row*512,(row+1)*512)`、列 `[col*512,(col+1)*512)`；UV 映射
   `u_atlas=(col+u)/4, v_atlas=(row+v)/4`。已用 `signs.png` 解码（见 §5）与截图文字方向验证。
4. **UV 重映射细节**：
   - 每个顶点按自己的 `layer` 选 cell（不是按 prop 统一）：`wooden_lantern_01` 按参考 `propLayers()` 的
     连通分量 + 薄/高启发式把 531 个玻璃片顶点分到 cell 7（`wooden_lantern_01_1`），其余 3,573 个在 cell 6。
     实际渲染：灯笼玻璃片用“烟熏玻璃”albedo，不再用木框纹理。`props_catalog.txt` 的 `cell` 是主 layer（6）。
   - 源 UV 会到 0.000/1.000；atlas 无 padding，所以先把 u/v clamp 到 `[0.5/512, 1-0.5/512]` 再映射，
     避免 cell 边界双线性采到相邻 cell（会表现为 1px 接缝/串色）。各 prop 的 atlas UV 范围都在自己 cell 内，
     脚本已打印（如 crate_02 `[0.0006,0.2492]×[0.0012,0.2494]`）。
   - 参考用 per-layer `REPEAT`；atlas 内无法跨 cell 环绕，clamp 在 cell 内；源贴图是 tileable 的，边缘可视差异 ≤ 半个 texel。
5. **OBJ**：`v`（参考 prop 空间，Y up，米）/`vn`（源法线原样）/`vt`（atlas UV）/`f a/a/a b/b/b c/c/c`（1-based）。
   顶点坐标/法线不做任何空间变换（`twScan::place()` 负责 Y-up→Z-up 与旋转）。索引保持源顺序。
6. **绕序归一化**：源里有 67 个三角的绕序与顶点法线相反（wooden_crate_02 2、crate_01 3、bucket 1、lifebuoy 8、
   lantern 1、hat 1、jerrycan_green 7、life_jacket 1、metal_toolbox 43；其余 0）。OSG OBJ loader 会按
   `computeNormal·averageNormal < 0` 自动翻面并打 `Some faces … were reversed by the plugin` 警告
   （每个 mesh 一条，9 条/次）。脚本在写 OBJ 时按同一判据先交换 2/3 角点（等价于 loader 的行为），
   现在运行时不再出现该警告，绕序与源法线/参考背面剔除约定一致。
7. **catalog**：`name cell vc ic`，顺序同 `props.json.props`；port 的 `twScan::load` 只读前 4 列（cell/vc/ic
   实际未用，OBJ 自带 UV/计数）；bbox 与 layer 映射放在 `#` 注释里（MANIFEST 说的 bbox 列运行时并不解析，
   保持 4 列以严格符合 `props_scene.inc:553-558` 的 `%63s %d %d %d`）。
8. **颜色空间**：见 §4。

## 4. 颜色空间（关键决策，已改 `prop.frag`）

- 参考的 albedo 与 signs 都以 `rgba8unorm-srgb` 采样（`StallKit.js:72,94,246`），即**硬件 sRGB→linear**。
  port 的 `twLoadRawRGBA`（`textures.inc:671-710`）用 `GL_RGBA8` 原样上传，不做 sRGB 解码；
  `prop.frag` 的原有常量（sign ground `0.030,0.062,0.068`、dial `0.72,0.68,0.58`、chalk 等）是从参考 shader
  抄来的 **linear** 值，说明它本来就期待“采样结果是 linear”。
- 因此：**raw 文件保留源像素字节**（albedo JPEG 解码后的 sRGB 字节；signs.png 解码后的 RGBA 原样），
  在 `prop.frag` 里加 `twPropSrgbToLinear()`（精确 sRGB EOTF：`mix(c/12.92, ((c+0.055)/1.055)^2.4, step(0.04045,c))`），
  对 `propAtlas` 与 `signAtlas.rgb` 解码；alpha 不变。
  这样 raw 与上游逐字节对应（signs raw 与 PNG 解码 SHA 相等、可校验），颜色空间在 shader 里显式且与参考一致。
  未采用 `whale.frag` 的 `pow 2.2` 近似，因为参考是硬件精确 sRGB；差异只在中间调几个百分点。
- 为什么不把 raw 线性化：那样 `signs_2048x1024.raw` 就不再等于 PNG 解码（审计/A1 的校验口径是“raw 像素 = PNG 解码”），
  也不能直接目检；而且线性化会丢 8-bit 暗部精度（暗绿/深色木纹）。
- `textures.inc` **未改**。如果 lead 更想用硬件 sRGB：给 atlas 设 `GL_SRGB8_ALPHA8`（`setInternalFormat`）并**同时**
  删掉 `twPropSrgbToLinear` 两处调用（切忌只做一边，否则二次解码发暗）。两者二选一，当前实现选 shader 解码。
- 验证：signs 文字奶油色 `#f1ead6`×0.82、深绿底、dull yellow 鱼、粉笔白、表盘黑刻度在 `props-counter-close.png` /
  `props-closeup-crop2.png` 里与参考 `ref-village`（及 `tmp/m0/props-ref-stall-crop.png`）的观感一致；
  木箱/桶/案板是自然木色，不是“发白/发灰”。

## 5. 路径修复（`twScan::DIR`）

`props_scene.inc` 原 `static const char* DIR = "D:/OSG/osgverse/…/assets/props/"` 改为：

```cpp
struct DirProxy { operator std::string() const { return g_assetDir + "props/"; } };
static const DirProxy DIR = {};
```

`props.inc:999` 的 `twScan::load(twScan::DIR)` 未改：调用时隐式转成 `std::string`，在 `main()` 已经设置
`g_assetDir`（`TW_ASSET_DIR` 或默认路径）之后才取值（普通 `static std::string` 会在静态初始化时抓到空串）。
`g_assetDir` 在 `tidewater_main.cpp:243` 声明、`props.inc` 于 L1792 include，可见。

日志证据（`tmp/m0/props-village.log`）：
```
[Tidewater] D:\BaiduSyncdisk\wmj_work\XJ\OSG\osgverse\applications\tidewater_demo\assets/props/props_atlas_a.raw loaded: 2048x2048
[Tidewater] D:\BaiduSyncdisk\wmj_work\XJ\OSG\osgverse\applications\tidewater_demo\assets/props/signs_2048x1024.raw loaded: 2048x1024
[Tidewater] scanned props loaded: 14 meshes, atlas 2048^2
[Tidewater] props: 5 drawables, 92514 vertices, 60835 triangles
```
不再出现 `props_catalog.txt missing in D:/OSG/…`；路径随 `TW_ASSET_DIR`（`shot.ps1` 指到仓库 assets）走。

## 6. 额外修复：扫描实例摆放（`props_scene.inc`，超出“只改 DIR”的最小要求，请 lead review）

**问题**：`twScan::build()` 里 `const osg::Vec3 local(-s.x, s.z, s.y);` 把实例表 x 取反了。
实例表的 `s.x` 已经是 **port stall-local x = −reference x**（例：`FishStand.js place(-1.85,0,0.25)` → 表里 `1.85`；
`place(1.55,0,1.05)`（桶）→ 表里 `-1.55`），而 stall 自身几何就是按 `ref (x,y,z) → port local (-x, z, y)` 建的
（例：参考浮标串 `x=-1.36` → `twStall::add` 里 `x=+1.36`）。所以 `local(-s.x, …)` 让 9 个扫描道具**全部左右镜像**：
箱堆跑到摊子右边（参考在左）、桶/长箱/救生圈/案板/刀/灯笼/帽子全在反侧；`build()` 的注释
“a child yaw … becomes -yaw …” 也是不准确的。
**另外**：参考 `K.prop` 的 `rx/rz` 没传——`fish_knife` 应 `rx=-π/2` 平放在案板上（原来立着）、
`fishermans_hat` 应 `rx=π/2-0.3` 斜挂在钉上、`lifebuoy` 应 `rz=0.1` 略倾。

**修复**（均在 `props_scene.inc` 内）：
- `local(s.x, s.z, s.y)`（表值不动）；更新注释说明 ref↔port 坐标/角度关系。
- `place(p, yaw, rx, rz)` 按参考 `StallKit.js place()` 的 **YXZ Euler**（`R_y(yaw)·R_x(rx)·R_z(rz)`）再映射
  `(x,y,z)→(-x,z,y)`；`stamp(..., yaw, rx, rz, scale, tint)`；`Inst` 增加 `rx, rz` 字段；
  `fish_knife` rx=-1.5708，`fishermans_hat` rx=1.5708-0.3，`lifebuoy` rz=0.1（其余 0）。yaw 表值原本就是参考 yaw，未改。
  `toSceneYaw(s.yaw)=s.yaw+YAW` 的既有组合经推导与参考一致（`M R_y(yaw+YAW) = R_z(YAW) R_z(yaw) M`）。

**验证**：用 `ref-village` 的 2560×1267 视角（`-View village -Res 2560x1267`）投影，修正后 port 与参考的每个道具
屏幕位置完全重合（如 crate_01a x=484/484、crate_02 635/635、bucket 672/672、chalkboard 702/702、lifebuoy 611/611）；
修正前 crate_01 在 653、crate_02 在 469、bucket 在 533、lifebuoy 在 486（与参考不符）。
`tmp/m0/props-compare-stall.png` = 参考 crop（左）| port crop（右）：箱堆在左、长箱/桶/黑板在右、招牌/救生圈/案板位置一致。
`props-stall-frontal.png` 可直接看到：左箱堆、右长箱+桶、右黑板、右柱救生圈、后墙帽子、柜台案板/刀、左侧灯笼。

> 这是 `props_scene.inc` 里的事，属于“只有加载了资产才暴露”的既有 bug；如果不想要这部分改动，可只回退
> `build()/place()/stamp()/Inst` 这一段，资产/路径/颜色修复不受影响，但箱堆会回到参考的反侧。

## 7. 构建与验证命令

```powershell
node tools/assets/repack_props.mjs --preview tmp/m0
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
# 用户要求的两张
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-start   -Res 960x540  -Eye "-15,-58,3,-15,81.55,-8.19" -Tod 16.2
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-village -Res 960x540  -View village -Tod 15.5
# 起始/标题机位（默认 hero 相机 = 玩家出生点，Joe 摊在右缘）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-title   -Res 960x540  -Tod 16.2
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-title-hd -Res 1920x1080 -Tod 16.2
# 近景与对拍
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-stall-frontal -Res 1280x720 -Eye "-55.3,-73.7,4.4,-49.9,-74.6,1.7" -Tod 15.5
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-stall-closeup -Res 1280x720 -Eye "-53.9,-76.8,4.5,-49.9,-74.6,2.0" -Tod 15.5
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-counter-close -Res 1280x720 -Eye "-52.6,-74.5,4.3,-50.3,-74.6,3.5" -Tod 15.5
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-bucket-close -Res 1280x720 -Eye "-53.4,-75.9,3.9,-50.9,-75.2,2.9" -Tod 15.5
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/props-village-refmatch -Res 2560x1267 -View village -Tod 15.5
```

- 构建：`BUILD OK exe=2748416 2026/12/14 18:5x`，随后其它 agent 的构建继续产出（最终截图用 `19:01:00` 的 exe，
  `props_scene.inc`/`prop.frag` 仍在其中；未改动这些文件后再无变化）。`TW_DBGVIEW` 由 baseline 在 `main.cpp:2378`
  落地后，`-View village` 可用（日志 `TW_DBGVIEW village eye = -62 -62 7 target = -15.6476 -193.036 -9.75971`）。
- **构建注意**：中途出现过一次 `build.ps1` 之后 exe 时间戳变了但 `.inc` 改动没生效（截图仍是旧摆放），
  18:57:53 重新构建后生效。MSBuild 增量 + 并发构建下建议 lead 在最终集成时确认 `.inc` 被重编（可看 exe 时间戳
  或 `build/verse/.../tidewater_main.obj` 时间，必要时删 obj 强制重编）后再拍验收图。
- 日志断言（`tmp/m0/props-village.log` / `props-title.log`）：同上 §5；另外 `title overlay missing` 仍在
  （`overlays/title_2400x1350.raw` 属 keyart/对拍 agent 的资产，不在本任务范围）。
- 所有最终 `props-*.log` 中：`reversed` / `missing texture` / `props_catalog` / `scanned prop missing|empty` 计数均为 0。

### 资产自检结果

- **signs**：`signs_2048x1024.raw` 与 `PIL.Image.open(signs.png).convert('RGBA')` 的 `tobytes()` **逐字节相等**；
  大小 8,388,608 B；alpha 统计 0/partial/255 = 1,707,023 / 67,820 / 322,309（保留透明底与奶油/粉笔覆盖率）。
- **atlas**：15 格全填、cell 15 唯一值 `(128,128,128,255)`；各 cell 与 `PIL` 解码对应 JPEG 的 mean abs diff 0.680、
  max 33（ffmpeg 与 libjpeg 的 IDCT 舍入差；atlas 内就是 ffmpeg 解码字节，逐字节等于 `ffmpeg -f rawvideo -pix_fmt rgba` 输出）；
  预览 `tmp/m0/props-atlas-preview.png` 目检：0–14 依次为 crate_02/crate_01/bucket/knife/board/lifebuoy/
  lantern 框/lantern 玻璃/hat/table/jerrycan_green/jerrycan_plastic/life_jacket/toolbox/shelves，15 为灰，顺序正确。
- **OBJ**：14/14 个文件解析：`v == vn == vt == props.json.vCount`，`f == iCount/3`；顶点/索引合计 40,587 / 131,850
  （43,950 tris）；`props_catalog.txt` 14 行，名字/计数与 `props.json` 一致；索引全部在 `[0,vCount)`。
- **灯笼**：vt 反算 cell 分布 `{6: 3573, 7: 531}`（与 `StallKit.propLayers()` 的玻璃片判定一致）。
- **UV**：全部落在各自 cell 内（脚本打印的 `uvAtlas` 每项都在 `cell` 的 1/4 区间内，含 half-texel 内缩）。
- **绕序**：翻转数合计 67（见 §3.6），OSG 不再告警。
- **实例数**：`props_scene.inc` 只实例化 9 个扫描道具（8 个模型：crate_01 ×2、crate_02、bucket、cutting_board、
  knife、lifebuoy、lantern、hat）；三角数 +26,983 与之精确一致；顶点 +22,845 vs 实例顶点合计 22,848（差 3，
  OSG OBJ loader 或并行基线微调，索引/三角精确，不影响画面）。

## 8. 截图索引（均在 `tmp/m0/`）

| 文件 | 内容 / 看什么 |
|---|---|
| `props-start.png` (960×540) | `-Eye "-15,-58,3,…"` beach DebugView：码头/浪/沙滩；**此视角没有扫描道具**（它们在相机背后的 Joe 摊） |
| `props-village.png` (960×540) | `-View village`：村口机位；左侧 Joe 摊、左箱堆、摊上箱/桶/招牌可见（其余村落材质/植被/广场属其它 M0/M1 任务） |
| `props-village-refmatch.png` (2560×1267) | 与 `tmp/refstills/ref-village.png` 同机位同分辨率同宽高比，供逐块 A/B；crop 见下 |
| `props-compare-stall.png` (2010×725) | **参考 crop（左）\| port crop（右）**：箱堆/长箱/桶/黑板/救生圈/招牌位置对照 |
| `props-ref-stall-crop.png` | 参考 `ref_village_1550.png` 的摊子 crop |
| `props-refmatch-stall-crop.png` / `props-refmatch-right-zoom.png` | port 同 crop / 右侧（桶、长箱、A 字黑板）放大 |
| `props-title.png` (960×540) / `props-title-hd.png` (1920×1080) | 默认 hero（起点/标题帧）：右侧摊子与 `JOE'S FR…` 招牌、左下箱堆、摊上冰槽/救生圈 |
| `props-title-stall-crop.png` | `props-title-hd` 右侧摊子放大：`JOE'S FR` 奶油字/深绿底、浮标串、冰槽、左下箱堆、网片 |
| `props-stall-frontal.png` (1280×720) | 摊子正视（客户侧）：招牌全文、左箱堆、右长箱+桶、右黑板、右柱救生圈、后墙帽子、台面案板/刀、左灯笼 |
| `props-stall-closeup.png` (1280×720) + `props-closeup-crop2.png` | 从起点侧的摊子全景；救生圈挂右柱、黑板 `TODAY WE BUY…`、长箱、招牌 |
| `props-counter-close.png` (1280×720) | 柜台近景：`JOE'S FRESH FISH` 完整可读、冰槽、案板/刀、挂帽、灯笼、救生圈、浮标 |
| `props-board-zoom.png` / `props-lantern-hat-zoom.png` | 案板（木纹槽）+ 平放的刀；灯笼（框 cell 6 + 玻璃 cell 7）；斜挂的渔夫帽（cell 8） |
| `props-bucket-close.png` (1280×720) | 从右前侧看：桶（在黑板左后，部分被 A 字黑板遮挡）、长箱、黑板粉笔字 |
| `props-village-hd.png` (1920×1080) + `props-village-hd-crop.png` | 村口高清图/摊子放大 |
| `props-atlas-preview.png` / `props-signs-preview.png` | atlas 4×4 cell 顺序与 signs 内容（JOE/MARTA/粉笔价目/表盘） |
| `props-*.log` | 每次 shot 的完整日志（含 `TW_EYE`/`TW_DBGVIEW`、atlas 加载、`scanned props`、`props:` 统计） |

读图结论：
- 招牌：`JOE'S FRESH FISH` 左→右正向、未镜像；深绿底 + 奶油字 + 两条黄鱼 + 磨损缺口（`prop.frag` 的 chip 逻辑）；
  粉笔板 `TODAY WE BUY / Red snapper .... $18/kg …` 可读；表盘刻度/数字正常（`props-counter-close.png` 左侧可见秤盘与表盘）。
- 道具：木箱（crate_01/02）、桶、案板、刀、救生圈、灯笼、帽子、长箱纹理都来自各自 cell，清晰、无明显偏色；
  没有上下翻转（木纹/帽子/鱼/文字均正向）；没有串 cell（无相邻贴图颜色混入）。
- 摆放：箱堆在摊子左侧、长箱/桶/黑板在右侧、救生圈在右柱、帽子在左后墙、灯笼在左后、案板/刀在台面右半——与
  `FishStand.js`/参考 crop 一致。

## 9. 未完成项 / 风险 / 留给 lead 的决策

1. **`textures.inc` 未改**（scope 外）：atlas 仍是 `GL_RGBA8`，sRGB→linear 在 `prop.frag`。若要改硬件 sRGB，
   必须同时去掉 shader 解码（见 §4）。当前实现正确且 raw 可校验。
2. **扫描道具材质仍只有 albedo**：没有 `_n.jpg`/`_r.jpg`（normal/ARM）atlas、没有 specular/roughness/金属高光、
   没有灯笼玻璃的夜间 emissive（参考 M12/A5；`wooden_lantern_01_1` 现在只换了 albedo cell 7）。
   要做需扩 atlas 或加第二/第三张 raw + 改 `textures.inc`/`prop.frag`（P1/P2）。
3. **Atlas mip 跨 cell 混合**：`twLoadRawRGBA(..., mips=true)` 对整张 4×4 图生成 mip；高 mip（远处）会混合相邻 cell，
   表现为远处道具边缘/高光轻微串色。3 m 近景用 mip 0–2 基本无感；村口 20 m 处道具很小。彻底解决要 per-cell mip 链
   或数组纹理/加 padding（改 `textures.inc` 或 atlas 布局，P2）。
4. **UV 环绕**：源用 REPEAT，atlas 内为 cell 内 clamp（half-texel 内缩）；tileable 贴图在 0/1 边缘无可见接缝，
   但严格说不是真环绕（P2）。
5. **6/14 道具未实例化**：`WoodenTable_03`、`wooden_display_shelves_01`、`metal_toolbox`、`metal_jerrycan_green`、
   `plastic_jerrycan`、`life_jacket` 属 Chandlery（A4/G8，P2）——asset/OBJ/catalog 已生成并通过校验，场景中不出现。
   现有 `twScan::build` 只放 Joe 摊的 9 个实例。
6. **MANIFEST/RUN 未同步**（scope 外）：实际产物是 `props_atlas_a.raw`、`signs_2048x1024.raw`、`props_catalog.txt`、
   `meshes/*.obj` + `meshes/*.mtl`；`props_atlas_a.png` / `signs_2048x1024.png` 未放进 assets（预览在 `tmp/m0`）；
   `props_catalog.txt` 的 bbox 在注释而非列。建议 lead 顺手更新 MANIFEST 的 props 段与 `twScan::DIR` 描述。
7. **实例摆放修复超出最小任务**：改动了 `props_scene.inc` 的 `place/stamp/Inst/build`。已过编译 + 截图 + 投影对拍；
   若 lead 希望本任务只做资产/路径，可单独回退这一段（其余不受影响）。这是目前与参考“箱子左右/刀平放/帽子斜挂”
   一致的关键，建议保留。
8. **`props-start` 的期望**：beach DebugView 看不到扫描道具（朝海/码头）；验收“起始处箱堆/招牌”请用
   `props-title.png`（默认 hero/起点）或 `props-stall-*.png`；“村口道具”用 `props-village*.png`。
   另：`ref-village` 是 2560×1267（2.02:1），`props-village.png` 960×540 是 16:9，取景比例不同，A/B 用
   `props-village-refmatch.png`（2560×1267）或 `props-compare-stall.png`。
9. **构建增量坑**：见 §7（.inc 改动在并发/增量构建下可能未重编；集成后请确认生效）。
10. 本任务不处理（其它 agent/后续）：Joe 摊摊体仍手搓 box（D4）、网片不透明绿（D6）、摊体几何逐板、Chandlery、
   夜景发光/摆动、`title overlay`、村落材质/植被（M1 等）。
