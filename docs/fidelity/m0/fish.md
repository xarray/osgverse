# M0 鱼修复（B2/B3/B4）执行报告

任务：`task-2`（owner: m0-fish）。范围：`reference/tools_gen_fish.mjs`、`tools/oracle/tools_gen_fish.mjs`、
`gen/tw_gen_fish.h`、`fish.inc`、`tools/fish_check.cpp`、`build/ref/twfish*`、`tmp/m0/fish*`。
未改 `tidewater_main.cpp`、其他 `.inc`、`assets/`、其他资产；未 git commit；未恢复 shim。

## 1. 结论

- 真引擎（`reference/src/engine/index.js` 为上游原版，`Color` 启用 ColorManagement）重跑参考 bake：
  `build/ref/twfish.bin` = 3,870,004 B，与 lead 的 `tmp/twfish_real.bin` **逐字节 0 差异**。
- 首顶点颜色 = `(0.56471, 0.59062, 0.50289)` ≈ 要求的 `0.565, 0.591, 0.503`（线性 sRGB）。
- 群表新增第 30 列 `model`（`Fish.js sp.model`）；`fish.inc` 用 `model` 解析几何，**62 群 / 1996 尾**全部恢复。
  旧逻辑（拿第 1 列 `sp.name` 查模型）会丢 11 群 / 1258 尾 → 51 群 / 738 尾，与审计完全吻合。
- C++ 生成器改为精确 `SRGBToLinear`；`fish_check` **PASS**：bin **BYTE IDENTICAL**（0/717,093 float 差异、
  0 索引差异），群表 62 行 / 1996 尾 / 30 字段 / 0 token 差异。
- 运行期 `TW_GEN` / 自动生成日志：`fish generated from code: 18 species, 62 groups, 1996 individuals` 与
  `Fish: 18 species, 62 groups, 1996 individuals`；运行期 C++ 写出的 `gen_cache/reef/twfish.{bin,txt}`
  与 `build/ref` **逐字节一致**。

## 2. 根因与修改

### 2.1 颜色（B3）

- 旧 shim 禁用 ColorManagement，`new THREE.Color(hex)` 直接返回 `byte/255`（sRGB）；上游原版 `Color.setHex` 走
  `SRGBToLinear(c) = c < 0.04045 ? c*0.0773993808 : pow(c*0.9478672986 + 0.0521327014, 2.4)`，得到线性 sRGB。
- `reference/tools_gen_fish.mjs` 本身已通过 `new THREE.Color(hex)` 取色，恢复真引擎后无需改算法，只需更新注释
  （原注释还写着 “ColorManagement is disabled in the shim / sRGB fractions”）。
- `gen/tw_gen_fish.h`：
  - 新增 `srgbToLinear()`，`hexToRgb()` 从 `byte/255` 改为 `srgbToLinear(byte/255)`，公式与 `Color.js` 完全一致；
  - `SKIN_TABLE` 仍是参考的 sRGB hex 常量（与 `FishSpecies.js SKIN` 一一对应），运行时线性化，无需重写常量表；
  - 头注释同步为线性 sRGB / ColorManagement enabled。
- 结果：`hexToRgb` 后的全部颜色运算（`eyeCol`、`mix3`、`scale3`、皮色分支）在 double 中与 JS 同序，导出转 float；
  C++ 输出与真引擎 bake 逐字节相同。

### 2.2 群表 model 列（B4）

- 参考 `Fish.js:55-83`：`BEHAVIOUR` 每项同时有 `name` 和 `model`，且 11 群不同（`pilot/juvenile → jack`、
  `remora → mullet`、`pierGrunt → grunt`、`pierSnapper → yellowtail`、`pierSergeant → sergeant`、
  `bait → silverside`、`fry → silverside`×4）。
- `reference/tools_gen_fish.mjs`：`groupLines` 末尾追加 `sp.model`；其余 29 字段顺序、格式（`f4` 4 位小数、
  mode 整数）完全不变；表头注释更新为 30 字段并说明 name/model 区别。
- `gen/tw_gen_fish.h`：群表写出在 `minDepth` 后追加 `' ' + sp.model + '\n'`；头注释同步。
- `fish.inc`：`sscanf` 增加 `%31s` 读第 30 列 `modelName`，`n < 30` 跳过；`g.model = twFishModelIndex(modelName)`；
  `name` 只作行为标签保留；头部注释记录 11 群 / 1258 尾的历史丢失与修复。
- `fish_check.cpp`：`FIELD_NAMES` 扩到 30（新增 `model`）；逐字段对比循环 29→30；新增 30 字段完整性检查
  （ref/gen 每行必须 30 字段、model 非空），失败会 FAIL。

## 3. 命令与结果（可复现）

所有命令在仓库根 `D:\BaiduSyncdisk\wmj_work\XJ\OSG` 执行。

```powershell
# 1) 参考真引擎 bake（写 build/ref/twfish.bin + twfish_groups.txt，30 字段）
node reference/tools_gen_fish.mjs
#   -> groups: 62, individuals: 1996；elapsed ~3.2 s

# 2) 可追踪 oracle 副本（读 reference/src，写 build/ref；从仓库根即可跑）
node tools/oracle/tools_gen_fish.mjs
#   与参考脚本输出完全一致（见下方 sha256）

# 3) 统计/验收
node tmp/m0/fish_stats.mjs
#   bin: 3870004 bytes, species 18 header 1600 sha256 ae6ae04e...5204
#   vs tmp/twfish_real.bin: same size 0 differing bytes
#   first vertex: pos -0.00699 0.49526 -0.00040 | col 0.56471 0.59062 0.50289
#   groups: 62 individuals: 1996 field counts: 30
#   models (18): sergeant×5 chromis×6 grunt×6 yellowtail×3 tang×2 wrasse×4 parrot×4 angel×3
#                grouper×2 barracuda×3 silverside×7 jack×5 eagleRay×1 stingray×3 turtle×1
#                tarpon×1 needlefish×3 mullet×3
#   groups where name != model (11 groups): bait→silverside×900 fry→silverside×90 ×70 ×80 ×60
#                pilot→jack×12 juvenile→jack×6 remora→mullet×4 pierGrunt→grunt×14
#                pierSnapper→yellowtail×10 pierSergeant→sergeant×12   (合计 1258 尾)

# 4) 重新编译 fish_check（仓库无 CMake target，原先就是手工 cl 编译）
#    VS 18 Community / MSVC 14.51.36231；仅 tw_gen_reef.h 的既有 C4244 警告
cmd /c 'call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" && ^
  cd /d osgverse\applications\tidewater_demo\tools && ^
  cl /nologo /std:c++17 /O2 /EHsc /I.. fish_check.cpp /Fe:fish_check.exe'

# 5) 对拍 + 导出 C++ bake 到 tmp/m0/fish_cpp_bake 后与 build/ref 比对
.\osgverse\applications\tidewater_demo\tools\fish_check.exe `
  build/ref/twfish.bin build/ref/twfish_groups.txt tmp/m0/fish_cpp_bake
#   -> [fish_check] C++: 18 species, 62 groups, 1996 individuals, 3.691 MB, 55161 verts, 83336 tris
#   -> bin: 3870004 vs 3870004 bytes, BYTE IDENTICAL; 0 of 717093 float values differ
#   -> groups: 62 vs 62 rows, 1996 vs 1996 individuals
#   -> group table: 30 fields per row (29 reference layout fields + model)
#   -> group table: 0 token differences over 62 rows
#   -> PASS (2.22 s)   exit 0
#   C++ dump vs build/ref: diff bytes 0, groups identical True

# 6) 编译应用（串行锁）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
#   -> BUILD OK exe=2739200 2026/12/14 18:50:00

# 7) 运行 demo（TW_GEN=1 强制从代码生成；TW_FISHLOG=1 打印鱼可见性）
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/fish_under -Res 960x540 `
  -Shot under -ExtraEnv "TW_GEN=1;TW_FISHLOG=1"
#   -> [Tidewater] fish generated from code: 18 species, 62 groups, 1996 individuals
#   -> [Tidewater] Fish: 18 species, 62 groups, 1996 individuals
#   -> fish visible 98 on screen / 414 in range (97380 verts, 32460 tris)
#   -> exit 0

# 8) 非强制生成路径复查（assets/reef 缺失时自动从代码生成）+ reef 机位
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/fish_reef -Res 960x540 `
  -Shot reef -ExtraEnv "TW_FISHLOG=1"
#   -> 同上 62 群 / 1996 尾；fish visible 99 on screen / 411 in range
#   -> 运行期 build/verse/bin/gen_cache/reef/twfish.bin 与 build/ref 0 字节差异；groups 文本完全相等
```

确定性：`reference/tools_gen_fish.mjs` 与 `tools/oracle/tools_gen_fish.mjs` 各跑一遍，`build/ref/twfish.bin`
sha256 均为 `ae6ae04ef36f5bc94333c34eff60d5b05a13a8ad94f2dbed5483499cf0005204`，
`twfish_groups.txt` sha256 均为 `3bf974e73eea8815b99d688bb35497162be57c3543bf1d64570c2ca7e6e1a4d6`。

## 4. 改动文件与 diff 摘要

| 文件 | 改动 | 补丁 |
|---|---|---|
| `reference/tools_gen_fish.mjs` | 群表追加 `sp.model`（第 30 列）；注释改为真 ColorManagement / 线性颜色 / 30 字段与 name≠model 说明 | `tmp/m0/fish_tool.patch`（对照重构原版；`reference/` 被 gitignore） |
| `tools/oracle/tools_gen_fish.mjs` | 上述文件的**逐字可运行副本**；仅改路径常量：`ROOT=../..`、`REF=ROOT/reference`、`OUT_DIR=ROOT/build/ref`、import 从 `REF/src`；顶部注明同步约定 | 新文件（未跟踪，待 lead 归档） |
| `gen/tw_gen_fish.h` | `srgbToLinear` + `hexToRgb` 线性化；群表写 `sp.model`；头注释（30 字段、线性颜色、model 列语义） | `tmp/m0/fish_cpp.patch` |
| `fish.inc` | 30 字段解析（`modelName`）；用 `twFishModelIndex(modelName)`；注释记录 62 群/1996 尾与 11 群差异 | `tmp/m0/fish_cpp.patch` |
| `tools/fish_check.cpp` | `FIELD_NAMES[30]`、循环 29→30、30 字段完整性检查 | `tmp/m0/fish_cpp.patch` |
| `build/ref/twfish.bin`、`build/ref/twfish_groups.txt` | 真引擎重烘焙；groups 30 字段 | 生成物 |
| `osgverse/.../tools/fish_check.exe` | 重新编译（`fish_check.cpp` 同目录 exe；obj 由 cl 覆盖） | 二进制生成物 |
| `tmp/m0/fish*` | 报告、patch、日志、截图、`fish_cpp_bake/`、`fish_stats.mjs`、`fish_tool_orig.mjs`（重构原版，仅用于生成 patch） | — |

注：该生成器没有 JSON 输出（只有 TWFISH01 二进制 + 群表文本），原有约定原样保留；`fish_check` 的
`--no-dump` / `<ref.bin> <ref.txt> <dumpDir>` 用法未变。

## 5. 证据文件

- `tmp/m0/fish_stats.mjs` + 输出（见上）
- `tmp/m0/fish_check.log`（PASS 全量输出）、`tmp/m0/fish_compile.log`（cl 编译）
- `tmp/m0/fish_ref_run.log` / `tmp/m0/fish_oracle_run.log`（参考/副本重跑）
- `tmp/m0/fish_build.log`（BUILD OK）
- `tmp/m0/fish_under.log` + `tmp/m0/fish_under.png`（`-Shot under`，TW_GEN=1）
- `tmp/m0/fish_reef.log` + `tmp/m0/fish_reef.png`（`-Shot reef`，自动生成）
- `tmp/m0/fish_cpp_bake/twfish.bin`、`twfish_groups.txt`（C++ fish_check 导出，与 build/ref 0 差异）
- `tmp/m0/fish_tool.patch`、`tmp/m0/fish_cpp.patch`

## 6. 风险 / 交接注意

1. **资产必须成对更新**：新 `fish.inc` 严格要求 30 字段群表。若 `assets/reef/` 或 `gen_cache/` 里只换 bin 不换
   groups（或沿用旧 29 字段表），所有行会被 `n < 30` 跳过 → `Fish: 18 species, 0 groups, 0 individuals`。
   当前 `assets/reef/` 为空，运行时会自动从代码生成到 `build/verse/bin/gen_cache/reef/`（日志 62/1996）。
   建议 B5/bootstrap 直接复制 `build/ref/twfish.bin` + `build/ref/twfish_groups.txt` 这一对。
2. **`build/gen_assets/reef/twfish.*` 仍是旧 shim/29 字段版本**（12/13 14:43，不在本任务写 scope，未动）。
   如其他 agent 以它为资产源会带回旧数据；请刷新：
   `.\osgverse\applications\tidewater_demo\tools\fish_check.exe build/ref/twfish.bin build/ref/twfish_groups.txt build/gen_assets/reef`
   或直接复制 `build/ref/twfish*`。
3. **不要恢复 shim**：`reference/src/engine/index.js` 必须保持上游 ColorManagement 版；恢复 shim 后 bake 颜色退回
   sRGB，C++ 线性输出会重新出现约 16 万 float 差异（旧基线 161,811 个颜色 float 不一致）。
4. `reference/` 被 `.gitignore` 忽略（`tools_gen_fish.mjs` 的改动只存在于工作区）；可追踪副本在
   `tools/oracle/tools_gen_fish.mjs`，两者后续需手动同步（`diff` 仅路径常量 + 顶部说明不同）。
5. `fish_check.exe` 是手工 `cl` 编译，仓库无 CMake target；重编命令见 §3 第 4 步。
6. 截图复核：`-Shot under` 是参考的贴礁机位，鱼在画面里很小；`-Shot reef` 为检查机位（非参考机位），
   日志有 98/99 尾在屏、可见 fish 样例（`fish sergeant ndc=... size=...`）。M0 不要求鱼画面像素级验收。
