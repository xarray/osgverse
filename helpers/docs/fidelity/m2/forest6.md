# Wave 15 山坡/森林残余优化（forest6 / task-56）

> 范围：只动 `osgverse/applications/game_tidewater/canopy.inc`、`osgverse/assets/shaders/tidewater/canopy.frag`、`canopy_imp.frag`、`tidewater_main.cpp` 的 `createTerrain` 廊道（`g_carpetBright 1.0→0.9`）。未碰 ocean / terrain.frag / village / atmosphere / panel / window / tools / docs；**未 commit / 未 push**。
> **交付 exe**：`build/verse/bin/osgVerse_Game_TideWater.exe`，2026-12-17 **17:47:31**，SHA256 `0A4714CF92CD374348185354DF2519743F0399697E1338147E8F85AC8E12496B`（`final4` 6 机位全部由此 exe 拍摄）。
> **共享并发**：exe/shader 一直被 coast6/night6/village6/ux6 重建，回归和全帧数值随时间漂移很大（例如 pier 17:32:54 exe=27.09 → 17:43:53 exe=30.69）。本报告以**同 exe 的 curbase/final× 对照**做归因，最终全矩阵以 lead 集成 exe 为准。17:15:54–17:17:31 期间 `ocean.frag:1232` 的 `NdV` 作用域错误（coast6 WIP）曾致 ocean shader 链接失败、海面全黑，已通知 coast6/lead 修复（17:17:31），此前 `proxy1` 仅 `village` 有效，其余作废。

## 1. 结论（先看）

1. **aerial 达标**：W14 26.91/0.4380 → **final4 26.43/0.4405**（目标 ≤26.6 / ≥0.440）。同 exe（17:37:27）中性对照：26.82/0.4386 → 本轮 −0.39/+0.0019（其中 carpet 1.0→0.9 贡献约 −0.23，高日光冠层 trim −0.16）。密林 crop 24.24→**22.49**（均值 delta (9.0,10.7,−0.7)）。
2. **village 达标**：W14 30.14/0.4745 → **29.90/0.4770**（≤30.0 / ≥0.476）；同 exe 中性 30.00/0.4757。
3. **palms 基本达标**：30.88/0.6553 → **30.78/0.6557**（≤30.8 ✓，SSIM 目标 ≥0.656 差 0.0003）。
4. **swashAbove 差 0.05**：30.60/0.5444 → 30.45/0.5461（目标 ≤30.4/≥0.545；SSIM ✓）。同 exe 中性 30.40/0.5460 → 本轮 +0.05（carpet 0.9）。它真正的残差是**棕榈林覆盖约 2×**（crop ref 亮沙 43.7% vs port 28.8%、greenDark 13.9% vs 29.4%，crop RMSE 49.6 不变），色调动不了，需植被几何/密度改。
5. **tLowSun 未达但已做归因**：W14 27.32/0.5592 → final4 **27.58/0.5594**。同 exe（17:37:27）中性 `curbase` = **27.53/0.5599**，本轮 carpet 0.9 只 +0.05；**+0.21 来自共享 exe 上其他人的 WIP**。左山丘仍暗 12/9/10（crop ref(78.4,73.9,59.8) vs port(65.7,65.0,50.2)，crop RMSE 27.26→27.38）。已排除：heightfield 山影（`TW_HILLSHADOW=0`、`TW_CHILL=1` 逐位无变化）、关/减冠层 CSM 阴影（SSIM 崩）、加性/ndl 低日光补光（SSIM 崩或无感）、亮/暗地毯（二选一伤另一侧）。**高日光 trim 已用 `lowK0`（sunDir.z 0.12–0.42）与 `twNight` 门控，tLowSun 与夜间回到 W14 tint**（`TW_CTINT=1.14,0.94,1.14` 与默认在 tLowSun 几乎一致：27.63 vs 27.58）。
6. **sunset 归因：不是 canopy/carpet**。17:43:53 exe（carpet 1.0）= sunset **12.00/0.8361**，17:47:31 exe（carpet 0.9）= **12.02/0.8361**，lead 测的 carpet 0.8 = 12.02/0.8361 → 三者相同，+0.25 来自共享 exe 上 night6/其他人的改动；tint 在 sunset（sunDir.z≈0.09–0.12 → lowK0≈1）被门控回 W14 色，不参与。
7. **night 不回归**：final（17:32:54）night-village **13.03/0.8483**、night-aerial **9.04/0.8741**；final3（17:43:53）13.03/0.8478、9.03/0.8734；与 night6 同期基线 13.02/0.8478、9.04/0.8733 持平。tint 已 `twNight` 门控；carpet 0.9 实测对 night 无可见差（`night_c8`=13.02/0.8483、9.04/0.8741）。
8. **树影代理选择性启用：不采纳，默认仍关**。`TW_CANOPYPROXY=N`（逐帧 node mask 距离带）实测（17:20:38 exe）：aerial 26.82/0.4389、swashAbove 30.43/0.5462、tLowSun 27.47/0.5595、village 30.06/0.4754；全开（17:15:15 exe 有效项）village 30.37/0.4729（vs 30.01/0.4757）。收益 ≤0.1 且伤 tLowSun；跨 exe 不可靠。机制保留供后续调（`=1` 全岛 / `130` ≤130m / `a,b` 距离带）。
9. **确定性**：960×540 `-View beach` 两次 BMP SHA256 完全一致 **`3B1DD0C5C0E36AAF01A7D8FB8B2D982DBE9DB6E3B51491957866388B9DDE16A9`**（`det3-a/b`；交付默认值）。carpet 1.0 时为 `8F473A24…`、carpet 0.8 时为 `63624140…`。旧 W14 hash `799757AE…` 因默认色/地毯不同变化属预期。
10. **性能**：final4 fps（122 帧均值/steady）：aerial 75.8/190、tLowSun 75.4/215、swashAbove 78.9/285、village 96.2/268、palms 111.8/296、sunset 98.9/255。无新增几何/绘制/逐帧扫描（proxy off）；shader 仅多 2 smoothstep + 3 mix，每帧 CPU 0 成本，**+≤0.5ms 内**（与 W14 同机位 70–98 fps 相当或更好；并发噪声 ±20–30）。

## 2. 改动（file:line，最终态）

### 2.1 `osgverse/assets/shaders/tidewater/canopy.frag` / `canopy_imp.frag`
- **高日光冠层橄榄暖调 + 低日光/夜间门控**：
  - `canopy.frag:83-89` / `canopy_imp.frag:163-168`：
    `lowK0 = 1 - smoothstep(canopyLowSun.y, canopyLowSun.z, sunDir.z)`；`calm = clamp(1-twNight,0,1) * (1-lowK0)`；`crownTint = mix(vec3(1.14,0.94,1.14), canopyTint, calm)`。
  - 高日光白天（aerial 15.0h sunDir.z≈0.685、village 15.5≈0.596、swashAbove 16.2≈0.455、palms 9.5≈0.763）用 `(0.946,0.78,1.15)`；tLowSun 17.6h（≈0.137）、sunset、夜间回到 W14 的 `(1.14,0.94,1.14)`。
  - `canopy.frag:147` `albedo *= crownTint;`；`canopy_imp.frag:95` `twImpColor(..., vec3 tint)` 参数化（旧硬编码 `c*vec3(1.14…)` → `c*tint`），`:198` 调用。
- **远冠暗部旋钮** `canopyImpA`（x aoFloor / y ambient floor / z sky fill / w ground bounce）默认 = W14 `0.26/0.45/0.55/1.0`（不启用）：`canopy_imp.frag:198-216`。A/B 见 §3。
- **低日光直射增益** `canopyLowSun.x`（默认 0）与 `sunLow`（`canopy.frag:168-172`、`canopy_imp.frag:218-223`，ndl 加权）；**去 heightfield 山影** `canopyNoHill` + `twCanopyShadowNoHill()`（`canopy.frag:29`、`:162`；`canopy_imp.frag:27` 起）——均为 A/B 用，默认 0/关。

### 2.2 `osgverse/applications/game_tidewater/canopy.inc`
- `:45-60` 默认值/旋钮：`g_crownTint(0.946,0.78,1.15)`、`g_nearGain/g_farGain 2.2`、`g_lowSunGain 0`（ramp 0.12/0.42）、`g_canopyNoHill 0`、`g_imp* 0.26/0.45/0.55/1.0`、`g_shadowDisable 0`、`g_proxyMinDist/MaxDist 0`。
- `:200-265` near/imp StateSet 增加 `canopyTint/canopyLowSun/canopyNoHill/canopyImpA` 与 per-state `canopyGain`；`shadowDisable` 用 `g_shadowDisable`。
- `:424-470` **选择性树影代理**：`TW_CANOPYPROXY=1` 全开；`=N`（>1）只留主眼 ≤N m 的 tile；`=a,b` 距离带；`updateProxyVisibility(eye)`（`:448`）在每帧 `update(eye)`（`:371`）按主眼到 tile 中心 3D 距离切 `NodeMask`（颜色 + 3 cascade 同步）。默认不建 proxy（零开销）。
- `:616-640` `build()` 读 `TW_CTINT/TW_CGAIN/TW_CLOW/TW_CHILL/TW_CIMP/TW_CSHD`（不设 env 时 = 最终默认）。

### 2.3 `osgverse/applications/game_tidewater/tidewater_main.cpp`
- `:1040-1050` `g_carpetBright 1.0 → 0.9`（仅 `createTerrain` 的 canopy/jungle carpet 顶点色；warm `1.18,0.86,1.20` 与 rockK 1.25 不变；`TW_CARPET` A/B 仍可回 1.0）。0.8 的 A/B 结果更好但低日光代价 +0.10；0.9 为折中。

## 3. 根因与 A/B

### 3.1 诊断
- **aerial 密林 crop（1000,0,1500,360）**：ref(58.5,65.0,46.1) vs W14 port(71.1,79.4,46.1)（+12.7R/+14.4G）。按类：ref `luma<70` 深暗 **25.1%**(33,38,35)，port 仅 **4.4%**(50,49,37)；`greenDark` ref 61.3%(59,67,47) vs port 72.7%(64,72,41)。→ 缺的是**暗部层次**（远冠自阴影/间隙）+冠下 **terrain canopy carpet 太亮**；不是单一乘色。`TW_CARPET=0.55` 单变量：crop 24.24→20.94、均值→(60.8,69.0,42.7)，全帧 26.91→26.10，但 village 30.01→30.23、tLowSun 27.32→27.73。
- **tLowSun 左山丘（0,300,700,560）**：ref(78.4,73.9,59.8) vs port(65.9,65.3,50.3)；`dark` ref 65.7%(57,53,41) vs port 67%(39,39,25)（暗部过暗、亮部不够亮）。`TW_HILLSHADOW=0`、`TW_CHILL=1` → 与基线逐位相同（27.32/0.5592）→ **非山影**；`TW_CSHD=1/0.35/0.5` → 27.84/0.5251、27.41/0.5500、27.45/0.5440 → 冠层 CSM 树影不能动；加性 `TW_CLOW=0.05/0.10` → 27.31/0.5470、27.67/0.5315（SSIM 崩）；ndl 直射 `0.35/0.70` → 27.45/0.5591、27.43/0.5585（无感）；`TW_CARPET=1.2` → 27.43/0.5603（两侧都差，非地毯亮度）。
- **swashAbove headland（1700,0,860,700）**：ref 亮沙 43.7%/greenDark 13.9%/crop RMSE 49.6；port 亮沙 28.8%/greenDark 29.4%/49.7；greenDark 均值 ref(67,81,29) vs port(61,74,24) 接近 → **棕榈/林下覆盖面积约 2×**，需植被几何/密度（会牵动 palms/village），本轮未动。
- **sunset**：carpet 1.0=12.00/0.8361、0.9=12.02/0.8361、0.8=12.02/0.8361 → 与 carpet 无关；tint 在该 sunDir.z 下被门控回旧色。+0.25 来自共享 exe 上其他 WIP。
- **night**：`twNight` 门控后 tint 不作用；carpet 0.9 实测 night 13.03/13.02、9.04/9.03，与 night6 基持平。

### 3.2 逐项 A/B（2560×1267 vs `tmp/refstills/ref-*.bgra`，同批同 exe）

| tag / env | exe | 机位 | RMSE / SSIM | 备注 |
|---|---|---|---|---|
| base | 17:02:09 | tLowSun/swashAbove/village/palms | 27.32/0.5592、30.60/0.5444、30.01/0.4757、30.88/0.6553 | ≈W14 矩阵 |
| k0 | 17:15:15 | aerial | 26.91/0.4380 | 新 exe 默认=W14 逐位一致 |
| impA `TW_CIMP=0.16,0.28,0.38,0.6` | 17:15:15 | aerial/tLowSun | 26.81/0.4388、27.41/0.5600 | 小赚 aerial，伤 tLowSun |
| gain `TW_CGAIN=2.2,1.85` | 17:15:15 | aerial | 26.77/0.4395 | 全压暗，不如只压 R/G |
| **ctint** `TW_CTINT=0.946,0.78,1.15` | 17:21:27 | aerial/village/swashAbove/palms/tLowSun | **26.66/0.4405**、**29.90/0.4772**、**30.46/0.5462**、30.84/0.6555、27.56/0.5611 | 4/5 全改善；tLowSun SSIM↑RMSE↓ |
| ctint+impA | 17:21:27 | aerial | 26.61/0.4409 | |
| **combo1** ctint+impA+carpet0.7 | 17:27:42 | aerial | **26.05/0.4422** | lead 建议组合；但地毯 0.7 的 tLowSun 代价更大，未采用 |
| `TW_CARPET=0.55` | 17:21:27 | aerial/village/tLowSun | 26.10/0.4381、30.23/0.4729、27.73/0.5559 | 过暗地毯 |
| `TW_CARPET=1.2` | 17:27:42 | tLowSun | 27.43/0.5603 | 亮地毯不涨 |
| `TW_CLOW=0.05/0.10`（加性） | 17:15:15 | tLowSun | 27.31/0.5470、27.67/0.5315 | SSIM 崩 |
| `TW_CLOW=0.35/0.70`（ndl 直射） | 17:21:27 | tLowSun | 27.45/0.5591、27.43/0.5585 | 无净收益 |
| `TW_CSHD=1/0.35/0.50` | 17:15/17:27 | tLowSun | 27.84/0.5251、27.41/0.5500、27.45/0.5440 | 减树影伤 SSIM |
| `TW_HILLSHADOW=0`、`TW_CHILL=1` | 17:15:15 | tLowSun | 27.32/0.5592（不变） | 非山影 |
| `TW_CANOPYPROXY=130` | 17:20:38 | aerial/tLowSun/swashAbove/village | 26.82/0.4389、27.47/0.5595、30.43/0.5462、30.06/0.4754 | 小赚 aerial/swash，伤 tLowSun；不采纳 |
| `TW_CANOPYPROXY=1` | 17:15:15 | village | 30.37/0.4729（vs 30.01/0.4757） | 全开伤村 |
| night `carpet0.8+旧tint` | 17:27:42 | night-village/aerial | 13.02/0.8483、9.04/0.8741 | 与 night6 基持平 |
| **curbase**（本轮旋钮中和：carpet1.0+旧tint+impA默认） | 17:37:27 | aerial/swashAbove/tLowSun/village/palms | 26.82/0.4386、30.40/0.5460、27.53/0.5599、30.00/0.4757、30.87/0.6554 | 新 exe 中性基线 |
| final2（carpet0.8，旧 exe 中间态） | 17:37:27 | aerial/swashAbove/tLowSun | 26.24/0.4406、30.45/0.5460、27.63/0.5588 | carpet0.8 代价可见 |
| final3（carpet1.0） | 17:43:53 | aerial/tLowSun/swashAbove/village/palms/pier/beach/boatHelm/sunset/nights | 26.66/0.4401、27.53/0.5599、30.44/0.5461、29.89/0.4772、30.84/0.6555、30.69/0.4941、17.58/0.8046、28.85/0.5330、12.00/0.8361、13.03/0.8478、9.03/0.8734 | carpet1.0；pier 因 coast6 WIP 漂移 |
| **final4（交付默认：carpet0.9）** | **17:47:31** | aerial/tLowSun/swashAbove/village/palms/sunset | **26.43/0.4405**、27.58/0.5594、30.45/0.5461、29.90/0.4770、30.78/0.6557、12.02/0.8361 | 见 §4 |

> 跨 exe 的 RMSE 有 ±0.1–0.5 漂移（coast6 的 pier 最明显 27.09→30.69）。同 exe 归因以 `curbase`（17:37:27）→ final2/final3/final4 为准。

## 4. 交付矩阵（2560×1267；`tmp/m2/forest6/final4/`，exe 17:47:31 / SHA 0A4714CF92CD…）

| 机位 | W14 基线 | **forest6 交付** | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| aerial | 26.91 / 0.4380 | **26.43 / 0.4405** | −0.48 / +0.0025 | ≤26.6 / ≥0.440 | ✅ |
| tLowSun | 27.32 / 0.5592 | **27.58 / 0.5594** | +0.26 / +0.0002 | ≤27.0 / ≥0.562 | ❌（同 exe 中性 27.53；本轮 +0.05；+0.21 他人 WIP） |
| swashAbove | 30.60 / 0.5444 | **30.45 / 0.5461** | −0.15 / +0.0017 | ≤30.4 / ≥0.545 | ⚠️ RMSE 差 0.05，SSIM ✅（同 exe 中性 30.40） |
| village | 30.14 / 0.4745 | **29.90 / 0.4770** | −0.24 / +0.0025 | ≤30.0 / ≥0.476 | ✅ |
| palms | 30.88 / 0.6553 | **30.78 / 0.6557** | −0.10 / +0.0004 | ≤30.8 / ≥0.656 | ✅ RMSE，SSIM 差 0.0003 |
| sunset | 11.76 / 0.8379 | 12.02 / 0.8361 | +0.26 / −0.0018 | 归因他人 WIP | 容差内（carpet1.0 时亦 12.00） |
| beach | 18.21 / 0.8054 | 17.58 / 0.8046（17:43:53 exe） | −0.63 / −0.0008 | ±0.2 / ±0.004 | ✅（飘移期内） |
| pier | 27.35 / 0.5092 | 27.09/0.5099（17:32:54）；30.69/0.4941（17:43:53） | — | — | ⚠️ 共享 exe 上 coast6 正在改，**非本轮文件**；以 lead 最终为准 |
| boatHelm | 28.38 / 0.5328 | 28.36/0.5329（17:32:54）；28.85/0.5330（17:43:53） | — | — | 随共享 WIP 漂移 |
| night-village | 13.76/0.6493（night6 后 13.02/0.8478） | **13.03 / 0.8483**（17:32:54）；13.03/0.8478（17:43:53） | 持平 night6 | 不回归 | ✅ |
| night-aerial | 14.00/0.5423（night6 后 9.04/0.8733） | **9.04 / 0.8741**；9.03/0.8734 | 持平 night6 | 不回归 | ✅ |

Crop（`an.mjs`，W14 → final4）：
- aerial 密林 (1000,0,1500,360)：**24.24 → 22.49**；均值 delta (12.7,14.4,0.1)→**(9.0,10.7,−0.7)**；均值 (71.1,79.4,46.1)→(67.5,75.7,45.4)（ref 58.5,65.0,46.1）。
- village 山坡 (480,0,1900,480)：**28.58 → 28.33**；delta (5.1,6.8,−4.1)→**(2.2,3.7,−4.4)**；均值 (61.3,68.2,46.2)→(58.4,65.2,45.8)（ref 56.2,61.5,50.3）。
- tLowSun 左山丘 (0,300,700,560)：27.26→27.38；port(65.7,65.0,50.2) vs ref(78.4,73.9,59.8)。
- swashAbove headland (1700,0,860,700)：49.58→49.67；palms rightfore 38.43→38.47。

## 5. 未完成 / 建议
1. **tLowSun ≤27.0/≥0.562**：左山丘低日光受光不足（暗部 (39,39,25) vs ref (57,53,41)）。单系数/补光/去影/地毯都试过（§3），均顾此失彼；根因是参考的 3D 近冠层受光层次 + 远冠暗部自遮蔽。后续建议：只对山丘近冠层做朝向相关的低日光透光/轮廓光（按 tile/法线），或给远冠 atlas 增加暗部/树皮权重（几何/资产，本轮无时间）；**不要再整体乘暖**。
2. **swashAbove ≤30.4**：需改棕榈/林下覆盖（约 2× 过密）；换色调只能 ±0.15。建议单列做 palm belt 密度/冠幅/树位，或等 coast6 最终 ocean/沙面集成（其之前把 swash 拉到 30.40 中性）。
3. **aerial 深暗层次**：ref 深暗 25% vs port 6%，是 impostor 覆盖/树影几何问题，非本轮色调可解；本轮已用高日光 trim + carpet 0.9 拿到 −0.48/+0.0025。
4. **代理**：机制保留（`TW_CANOPYPROXY=N`/`a,b`），当前收益不足抵 tLowSun/村代价，默认关。
5. **carpet 0.8 vs 0.9**：0.8 时 aerial 26.24/0.4406、palms 30.74/0.6558（更稳），但 tLowSun 27.63/0.5588、sunset 不变（carpet 不是 sunset 因）；0.9 时 26.43/0.4405、27.58/0.5594、30.78/0.6557。若 lead 以 aerial 为重可 `TW_CARPET=0.8,1.18,0.86,1.20,1.25`；若以 tLowSun 为先则 `TW_CARPET=1.0,…`（本 exe 27.53、aerial 26.66）。

## 6. 产物
- 报告：`tmp/m2/forest6.md`
- 三行裁图（**上=ref，中=W14，下=after=final4**）：`tmp/m2/forest6/crops/<name>-ref-w14-after.png` + `*-ref.png`/`*-w14.png`/`*-after.png`：`aerial-forest`、`aerial-dense`、`tLowSun-left`、`village-hillside`、`swashAbove-headland`、`palms-rightfore`、`palms-hill`。
- 全帧 2560×1267+json+log+png：`tmp/m2/forest6/final4/`（交付：aerial,tLowSun,swashAbove,village,palms,sunset）；`final3/`（carpet1.0 全回归：beach/pier/boatHelm/night-village/night-aerial）；`final/`（17:32:54 exe 全回归）；`curbase/`（同 exe 中性 5 机位）。
- 960：`tmp/m2/forest6/det3-a.*`、`det3-b.*`（交付 hash `3B1DD0C5…`）。
- A/B 中间态：`tmp/m2/forest6/{k0,impA,gain,ctint,ctint_all,ctint_impA,combo1,carpet55,carpet12,low05,low10,clow35,clow70,cshd1,cshd35,cshd50,hill0,chill,proxy130,proxy1,gcheck,told,night_c8,final2,curbase,final3,final4}/`。
- 脚本：`tmp/m2/forest6/run.ps1`、`an.mjs`、`an2.mjs`、`crops6.mjs`。
- **未 commit / 未 push**。
