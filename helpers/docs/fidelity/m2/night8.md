# Wave 18 night8：夜间海天线暗带根因（低仰角夜空缺云层填充）+ night-only 天光填充

> task-67。2026-12-21 23:29–00:2x。**未 commit / 未 push**。范围：`assets/shaders/tidewater/sky.frag`、`ocean.frag`（仅夜间门控段 + TW_WATER_DEBUG 调试通道）、`applications/game_tidewater/tidewater_main.cpp`、`tunables.inc`。
> 结论先说：**暗带不是薄 ocean 片，而是夜间低仰角（d.z < ~0.019，约 1.1°）的夜空本身缺了积云层的 ambient 填充**（`twCloudMarch` 在 `d.z <= 0.012` 直接 return 0；再往上的云层在掠射时也变薄），只剩 `twSkyDome` 的月光底 ≈ 亮天 1/10。修法是 night-only 的在 `sky.frag` 里把云层自己的填充（在抬到 `d.z=0.04` 的方向上算的同一条 march）铺到真正的海平线。修完 night-beach **33.6131/0.65663 → 31.72/0.6698**，night-pier **36.4665/0.50715 → 35.00/0.51440**，night-aerial 回到基线，day/sunset 逐位不变。

## 0. 结果（2560×1267，compare.mjs 对 tmp/refstills/refnight-*.bgra）

| view | W17 基线（exe 865237AB / 17:28:35） | after A（exe 23:45:54 / 3,438,592 B / `64960B836B89`） | after B（共享 exe 00:01:15 / 3,441,152 B / `5FECADD56674`，含同期他人改动） | 目标 | 判定 |
|---|---|---|---|---|---|
| **night-beach** | 33.6131 / 0.65663 | **31.7239 / 0.66977**（horR 34.77→26.41，skyR 45.91 不变） | **31.8181 / 0.66746** | ≤33.0 / ≥0.663 | ✅ |
| **night-pier** | 36.4665 / 0.50715 | **34.9979 / 0.51440**（horR 33.54→26.26） | 同左（fix4-pier，exe `64960B836B89`） | ≤36.1 / ≥0.510 | ✅ |
| **night-village** | 12.40 / 0.8501 | 12.3958 / 0.85006（horR 10.44→10.11） | **12.3184 / 0.85016** | ≤12.25 / ≥0.855 | ⚠ RMSE 达标，SSIM 差 0.005（见 §5） |
| **night-aerial** | 9.0337 / 0.87374 | **9.0337 / 0.87372** | fin-aerial（同左） | 不回归 | ✅（与 W17 相同） |
| sunset | 12.0013 / 0.83699 | 12.0013 / 0.83699 | fin-sunset（默认）与 `TW_NHFILL=0` 逐位相同（见 §3） | 不变 | ✅ |
| day beach | 17.68 / 0.8046（基线表；本机 17.2366/0.80602 因同期他改） | 17.2366 / 0.80602，默认 vs `TW_NHFILL=0` 同 hash | — | 不变 | ✅ |

> after A 的 exe 25960… 之后被他人重建为 `5FECADD56674`（forest8 的 `shadowlib.inc` lowSunBias + 其余 WIP）；`fix6-beach-sb0`（`TW_SBIASLOW=0,0.48,0.56`）与默认逐位相同，说明低太阳 bias 门在夜间没生效。night-beach 31.724→31.818 的漂移来自 23:47–00:01 之间其他 agent 的共享改动（不是本行 A/B 变化：见 §3，`TW_NHFILL=0` 仍逐位 == W17 基线）。**最终验收请在统一 exe 上复测**。

## 1. 干净的 debug 读数（TW_WATER_DEBUG 70–93 threshold ladders + 96 discard + 97 real colour）

**为什么之前读不清**：`alphaOut = smoothstep(0, aThresh, thickness)*…` 把 debug 颜色也按 alpha 混合了（band 处 ≈0.02–0.15），所以 TW_WATER_DEBUG=25 的灰值只是 15% 权重后的结果，按 depth/V.z/F 去门控才会全部 no-op。本次在 `ocean.frag` 里：
- 新增 `TW_WATER_DEBUG=70..93`：每通道一个 `step(value, threshold)`（0/1），后处理链下仍能直接读回；`96` = ocean 整片 `discard`（背景判别）；`97` = 真实 ocean 颜色（强制不透明）。
- 只要 `twWaterDebug > 0.5`，末尾 `alphaOut = 1.0`，**debug 值不再与天空混合**（coast8 的 94/95 dbgBayW/dbgBayD 保留，96/97 避开）。
- 注意：Ladder 抓图用的是 `TW_WATER_DEBUG`，所以其余镜头（无 debug）完全不走这些分支。

**960×540 的读数（x=480 中线；2560 行 = ×1267/540 ≈ ×2.346）**：

| 960 行 | 含义 | thickness | depth | sheetW | F | dFog | vWorld.z | inside | 结论 |
|---|---|---|---|---|---|---|---|---|---|
| 226–233 | **暗带** | <0.05 | 0.02（clamp） | <0.01 | <0.02 | <50 m | <0.02 | 0（背景：非 ocean） | ocean 几乎全透明；像素 = 天空 |
| 234–239 | 海平线以下第一段 | 10–25 m | 10–25 m | 0 | >0.8 | 200–800 m | 0.2–0.5 | 1 | 真正的不透明海面 |
| 240–245 | 远海 | — | — | — | — | 100–200 m | — | 1 | |
| 246–253 | 中远海 | — | — | — | — | 50–100 m | — | 1 | |
| 254+ | 近海 | — | — | — | — | <50 m | — | 1 | |

- 决定性：**`base960` 与 `d96`（ocean discard）在 226–233 行逐像素差 ≤1 LSB** → 该带几乎全是背景，不是 ocean；`d90`（inside/sheetW/dOcc）在这几行也全是 0 → 不是 ocean 写出的 debug。
- **`TW_CC=0`（关云）时夜间天空整片变黑 (3,5,9)**（base960 的亮蓝天 (64,101,152) 全没了）→ 低空"亮蓝"其实是积云层的 ambient 填充（`skyIrradiance * night` 驱动，TW_NIGHTFILL=0 时 village 12.32→14.22/0.768 也证实），不是 `twSkyDome`。
- 暗带就是这层填充在低仰角断掉：`twCloudMarch` 开头 `if (… || d.z <= 0.012) return 0`，`sky.frag` 的云 march 又 `if (d.z > 0.010 && …)`；再往上掠射角云层变薄。断掉后 `color = twSkyDome`（月光底 0.005*(1.7+aureole) ≈ 亮云填充的 1/10）→ 暗带 (5,12,25)…(20,35,59)，而参考海天线以上直到 2560 行 548 都是 (68,107,159)。
- 海面自己的 alpha 渐变只是"接缝几何"：它恰好在 960 行 234 = 2560 行 549 变成不透明，跟参考的海天交界（548→554）一致；所以**不需要动 ocean 的 alpha**，只要把天空补亮，带内自然变成亮天，与参考一致（night-beach 的 2560 行 521–548）。

## 2. 修复（全部 twNight 门控）

**`sky.frag`**（horizon mix 之后、twNightHorizonGlow 之后新增一段；uniform `twNightHorizonFill`）：
```glsl
if (twNightHorizonFill > 0.001) {
    vec3 df = normalize(vec3(dCloud.x, dCloud.y, max(dCloud.z, 0.040)));
    vec4 cf = vec4(0.0);
    if (twCloudCover > 0.001) cf = twCloudMarch(df, 64, 0.5);
    vec3 cbase = twSkyDome(df) + twStars(df) * 0.92;
    vec3 fill = cbase * (1.0 - cf.a) + cf.rgb;
    float band = (1.0 - smoothstep(0.012, 0.040, d.z)) * smoothstep(-0.008, 0.002, d.z)
               * (1.0 - smoothstep(15.0, 30.0, eyePos.z));
    color = mix(color, fill, clamp(band * twNightHorizonFill, 0.0, 1.0));
}
```
- 用**同一条云 march 在抬高到 d.z=0.040 的方向上**重算，取云层+底的合成色，所以与 band 上边界外的亮天空无缝；`dCloud`（night7 tilt）保持一致。
- `band` 下探到 d.z=-0.008：海面网格在真正海平线下还有 ~2–3 行 alpha≈0 透明，露出的天空穹也要填（不然 31.72→31.80）；上界 0.040（约 2.3°）平滑收尾。
- **eyePos.z 门控 15–30 m**：aerial 相机在 95 m 高、整帧都在地平线以下（顶行 d.z≈-0.005…-0.009），填充会漏到最上面几行海面（aerial 9.03→9.29 / 9.116）。用眼高门（beach 3、pier 4、village 7、aerial 95）比截 band 干净（截到 d.z≥0 救回 aerial 但 beach 只有 31.80）。
- uniform 在 `twApplyAtmosphere()`：`g_nightHorizonFill = g_v.nightHorizonFill * smoothstepf(0.15f, 0.60f, night)`；默认 `nightHorizonFill = 1.0`（`TW_NHFILL` 覆盖，A/B 用）。sunset night=0.0455 → 0；day → 0；只有 night view 生效。
- `twApplyAtmosphere` 的 `night` 来自 21 h；night7 tilt 默认 -5°/-1° 未动（beach SSIM 折中）。

**`tunables.inc`**：`float nightHorizonFill = 1.0f; // TW_NHFILL`；`getenv("TW_NHFILL")` 解析。
**`tidewater_main.cpp`**：`g_nightHorizonFill` 声明/创建为 `osg::Uniform("twNightHorizonFill", 0.0f)`（DYNAMIC）、只加到 sky geode StateSet、`twApplyAtmosphere` 里按上式 set。
**`ocean.frag`**：
- 新增调试通道 70–93（thickness/depth/alphaOut/sheetW/F/dRz/dFog/vWorld.z/seaFloor/dOcc/inside/V.z 的 0/1 ladder；70–75 thickness/depth，76–77 alphaOut，78 sheetW，79–80 F，81 dRz，82–83 dFog，84 vWorld.z，85–86 -seaFloor，87 dOcc，88 dRz，89 tide，90 inside，91 V.z，92 depth，93 混合）、96 discard、97 real colour；`twWaterDebug>0.5 → alphaOut=1`。
- coast8 把左湾 `bayW` 的 gain 1.0→1.30、tint (0.36,0.52,0.60)→(0.33,0.50,0.58)（按日间 beach 标定）；它们在夜间 beach 同样命中 bayCam。本行加 `bayDayK = 1 - smoothstep(0.05,0.35,twNight)`，夜间恢复 W17 的 gain 1.0/旧 tint，日间保留 coast8 值（实测对夜 beach 是 no-op，保留作夜间安全门；如实记录）。

### 2.1 最终共享 exe 上的四机位（exe 00:01:15 / 3,441,152 B / `5FECADD56674`，2560×1267）

| view | RMSE | SSIM | skyR | skyS | horR | 判定 |
|---|---|---|---|---|---|---|
| night-beach | **31.8181** | **0.66746** | 45.9076 | 0.56758 | 26.88 | ✅ |
| night-pier | **34.9979** | **0.51440** | 50.1247 | 0.52790 | 26.26 | ✅ |
| night-village | **12.3184** | **0.85016** | 16.6005 | 0.89922 | 9.70 | RMSE ✅ / SSIM ⚠ |
| night-aerial | **9.03373** | **0.87372** | 6.2319 | 0.90650 | 13.187 | ✅ 与 W17 相同 |
| sunset（默认） | 12.00204 | 0.83688 | 4.5724 | 0.89153 | 15.674 | 与 `TW_NHFILL=0` 同 hash `BAD6007A93D62E42…` |
| day beach（默认） | 17.42256 | 0.80674 | 18.5252 | 0.90686 | 24.587 | 与 `TW_NHFILL=0` 同 hash `D89559F2698C69EF…` |

## 3. 门控 / 逐位不变 / 回归（同 exe A/B）

- **`TW_NHFILL=0` vs 基线（逐字节）**：`a0-beach.bmp_0.bmp`（exe `64960B836B89`，fill 关）hash `B7628337BE796BD8307DED2FE56EE46FC6C6DCF9B7D0B7F87E9AB8597704D0EA` **== `tmp/m2/night8/base-beach.bmp_0.bmp` == `tmp/final17/matrix/night-beach.bmp_0.bmp`**。即新 exe 的 night-beach 在 fill 关掉时与 W17 基线**逐位相同**（证明调试段 + 夜间 bay 门没有改变基线；同时 33.61309/0.656632 与基线数值一致）。
- **fill 开 vs 关（同 exe `64960B836B89`）**：night-beach 33.6131/0.65663 → **31.7239/0.66977**；`skyR 45.9117→45.9076`（不变），`horR 34.7741→26.4139`。
- **day beach**：`fix1-daybeach`（默认）与 `fix1-daybeach-off`（`TW_NHFILL=0`）BMP hash 同为 `28362B8CCB1057AD9B1924F5B2468E387FDC87FD75F0A6EED3ED7D3012594BC4` → **逐位相同**（17.2366/0.80602）。
- **sunset**（exe `5FECADD56674`，连续两拍）：`fin-sunset` 与 `fin-sunset-off`（`TW_NHFILL=0`）BMP hash 同为 `BAD6007A93D62E42ED04557D6BEC2F356A69182A20FDDF12CA6588038647F978`（12.00204/0.83688）；代码上 night=0.0455→uniform=0 走旧分支。W17 时 sunset 12.0013/0.8370；现 12.0020/0.8369 的 0.0007 来自同期他人共享改动（本行 gate 关/开同 hash 已证）。`sunsetWest` 未改代码路径（twNight 同层），预期同样不变（他人在改共享树，建议 QA 统一复测）。
- **day beach**（exe `5FECADD56674`，连续两拍）：`fin-daybeach` 与 `fin-daybeach-off` hash 同为 `D89559F2698C69EF7FAFA341…`（17.42256/0.80674）。
- **night-aerial**：无眼高门 9.291/0.87233（回归）→ d.z≥0 gate 9.1165/0.87278 → **眼高门 9.03373/0.873717**（=W17 9.0337/0.87374，逐值相同；horR 13.18722 对 13.18725）。
- **night-pier**：36.4665/0.50715 → **34.9979/0.51440**（skyS 0.5279 不变，horR 33.54→26.26）。

## 4. night-village SSIM（未达 0.855；证据指向非天空）

- 数值：12.40/0.8501 → 12.3958/0.85006（after A）→ **12.3184/0.85016**（after B，共享 exe，含 village8/forest8 同期改动）。
- SSIM 损失按行带（fix6-village，8×8 块同 compare 公式）：y700–800 2.2%、y600–700 1.8%、y500–600 1.7%、y800–900 1.6%、y100–200 1.5%……**loss 主要在 y500–900 的中景/前景**（栈道、摊亭、灯池、沙地、草），不是夜空；region SSIM：sky 0.8992 / fg 0.8515 / horizon 0.7701。
- 夜空敏感度扫描（2560，同 exe `5FECADD56674`，village）：
  | 设置 | RMSE / SSIM | 结论 |
  |---|---|---|
  | 默认（fill 开） | 12.3184 / 0.85016 | |
  | `TW_STAR=0` | 12.3163 / 0.85025 | 噪声级，不采用 |
  | `TW_MOON=0` | 12.2557 / 0.84403 | RMSE 更好但 SSIM −0.006（月光结构有用），不采用 |
  | `TW_NIGHTFILL=0` | 14.2219 / 0.76784 | 夜间亮云/填充不可或缺 |
  | `TW_CC=0`（关云） | 13.2239 / 0.83553 | 云层是 SSIM 结构来源，不能关 |
  - night7 的 tilt 扫描 SSIM 平台 ≈0.8495–0.8502（-5,-1 为折中），改 tilt 也拿不到 +0.005。→ 结论：night-village 的 SSIM 缺口的 90% 不在天空/ocean；需 village/灯光/前景（village8 正在做）。本行未采用任何降低其它机位的夜空调参。

## 5. 证据文件（`tmp/m2/night8/`）
- 调试：`d70..d93.bmp_0.bmp`（ladders）、`d96.bmp_0.bmp`（ocean discard）、`base960.bmp_0.bmp`、`d76/d77/d90.bmp_0.bmp`、`cc0.bmp_0.bmp`（TW_CC=0）、`decode.mjs/decode2.mjs/rawvals.mjs/colcmp.mjs/readbmp.mjs`；`ladder-exes.txt`（每次 ladder 的 exe 时间/sha；ladders 用 23:32:41 `25BB91E497DA`，shader 是运行时读 `build/shaders`）。
- 取证脚本：`shot1.ps1`（shot + exe sha + compare json）、`results.txt`（所有 2560 结果 + exe 信息）、`ssimrows.mjs`、`diff.mjs`、`bathy.mjs`（高度场剖面：view 朝 +y 是海，y=2 处 -2.0 m … y=382 处 -16.5 m）。
- 关键图：`base-beach.bmp_0.bmp`（==W17 基线）、`fix1-beach`/`fix4-beach`/`fix6-beach`、`a0-beach`（TW_NHFILL=0 == 基线 hash）、`fix1/fix4-pier`、`fix1/fix6-village`、`fix1/fix2/fix3/fix4-aerial`；`crops/` 三行裁图（ref / W17 / after）。

## 6. 备注 / 漂移

- 共享 exe 在 23:32:41（`25BB91E497DA`，forest8 诊断 env）、23:45:54（`64960B836B89`，本行构建）、00:01:15（`5FECADD56674`，forest8 shaderlib lowSunBias 等）被重建；每个结果都在 `results.txt` 标了 exe 时间/大小/sha。
- night-beach 在 `64960B836B89` 上 31.724/0.6698；`5FECADD56674` 上 31.818/0.6675（`TW_SBIASLOW=0` 无效，非 lowSunBias；同期 village.frag/wood.frag/shadow_alpha/ocean bay 等 WIP 导致，无法在本行隔离）。两版都满足目标。
- 未改动：ocean 白天逻辑（coast8 段原样保留，仅加 night 门）、cloudt/atmosphere/post/相机、README/docs/PLAN/tools。
