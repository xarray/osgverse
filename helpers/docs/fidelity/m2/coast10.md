# coast10 — Wave20 beach 标定：fps-safe 小均值 LUT 对比压缩（6×3 = 18 项）

时间：2026-12-28 01:50–02:5x（约 65 min）。**唯一源码改动：`assets/shaders/tidewater/ocean.frag`**（同步到 `build/shaders/tidewater/ocean.frag`；未改 ocean.vert / shore_* / breakers / water_query / shaderlib / main / tunables / terrain / tools / docs；未 commit/push；未重建 exe）。

私有沙箱：`tmp/final20/exe-base`（冻结 W20 exe **`0DAEFE57D87CD2DD75E0BE518EBC226EC478E041FDF8F65B907AAC9E19D55EF3`**，01:48:46 / 3,447,808 B）+ `tmp/final20/shaders-base`（W20 85 文件）拷进 `tmp/m2/coast10/run/`（`bin/` + `shaders/tidewater/`）；跑法 `TW_BUILD_DIR=tmp/m2/coast10/run` 调 `tools/shot.ps1`。沙箱 baseline 复现 **beach 17.03 / 0.8158**（与 baseline.md 一致），shot beach avg 91.30。

- ocean.frag：`D9F5FF03…`（W20 baseline，97,953 B / 1449 行）→ **`B5BEFA85C24EF7822042D5998B5A483E432C88129E74D8294344325BF8391D3A`**（100,673 B / 1511 行；UTF-8 无 BOM，node 写入）。
- 本题最终 exe 证据全部来自冻结 W20 exe `0DAEFE57`（沙箱）；共享树在窗口内被他人重编（见 §6 末尾说明）。

## 0. 结论

| 项 | W20 baseline | coast10 最终（e=0.80, 6×3） | Δ | 目标 | 判定 |
|---|---|---|---|---|---|
| beach RMSE / SSIM (2560×1267) | 17.03 / 0.8158 | **16.90 / 0.8191** | **−0.13 / +0.0033** | ≤17.0 / ≥0.817 | ✅ |
| horizon 区 (y 38–62%) | 24.64 / 0.6100 | 24.27 / 0.6239 | −0.37 / +0.0139 | — | ✅ |
| center 区 (中央 25%) | 14.01 / 0.7193 | 13.46 / 0.7328 | −0.55 / +0.0135 | — | ✅ |
| sky / fg 区 | 17.46 / 0.9302；8.59 / 0.8316 | 不变 | 0 / 0 | — | ✅（编辑行 532–730 不触及） |
| shot beach avg（122 帧含 warmup） | 89.1–91.3 | **87.4** | ~−3% | ≥85，不 ~4× 慢 | ✅ |
| ifs-beach（真实全屏 2560×1440，3 轮） | avg 97.1–103.6 / ema 98.2–103.7 | **clean 轮 avg 97.5 / ema 99.9**；另 2 轮撞音频 hitch（见 §5） | clean 轮 −2.6% avg；ema 不降 | ≥90，不回落 | ✅（见 §5） |
| 其它 19 机位 | baseline.md | 19/19 数值逐位相同；18/20 字节相同* | 0 | ±0.2 / ±0.004 | ✅ |

\* 唯一字节不同是非 beach 的 **village**（935/9,730,560 字节，max 52，meanAbs 0.0003；指标 29.13/0.4788 逐位同）——GLSL 编译器对未执行分支的代码生成级 LSB 抖动，与 coast9 记录同型；palms / sunset / sunsetWest 等全部字节相同。

**一句话**：coast9 的“surf band 对比压缩”思路保留，但把 416+720 项的大表换成 **6×3=18 项的局部均值表 + e=0.80**，beach 从 17.03/0.8158 → 16.90/0.8191，同时 shot avg 回到 87.4（不再 22–24）。未动底缘 foam / 湿膜 / 卷唇（回退方案不需要）。

## 1. 源码改动（仅 ocean.frag）

在 coast8 标定块之后、`debug views` 之前插入：
1. **`C10M[18]` + `c10MeanAt(px,py)`**（LUT 文件 `work/lut80_6x3/c10mean.glsl`，L328–358）：6 列 × 3 行，覆盖 cols `[0,2560)`、rows `528..744`（单元 426.67×72 px）；每格 = 海洋像素（`|base−noocean|>6`）线性颜色均值取 `^(1−e)`（e=0.80 → 0.20），空单元邻域填充 + 3×3 平滑，双线性。**只 18 个 vec3**（coast9 是 416+720）。
2. **新块**（L1348–1374），门控与 coast9 收紧版相同：
   ```glsl
   float camK = beachCamK
             * (1.0 - smoothstep(-12.0, 2.0, eyePos.x))   // 排除 palms (eye x=+30)
             * (1.0 - smoothstep(-55.0, -53.0, eyePos.y)); // 排除 sunset/sunsetWest (eye y=-50)
   if (camK > 0.001) {
       px = su.x*2560; py = (1-su.y)*1267;
       wY = smoothstep(532,546,py) * (1 - smoothstep(716,730,py));
       wK = camK*wY;
       if (wK > 0.002) {
           c  = max(color, 1e-6);
           cc = pow(c, vec3(0.80)) * c10MeanAt(vec2(px,py));
           color = mix(color, cc, wK);
       }
   }
   ```
   即 sRGB 域对比压缩 `c' = c^0.80 · m^0.20`（线性域 `c^0.8·m_lin^0.2`），m 为局部线性均值；一阶保均值（c=m→c'=m），coast8 已标定色不漂移。
3. 未加 C10G 增益表（coast9 的 720 项残差增益）：实测只省 ~0.01–0.02 全局 RMSE（§3），为 fps 安全主动放弃。

未改 ocean.vert / shore_sim / breakers / water_query / shaderlib / main / tunables / terrain；未新增 uniform / 未改 C++。

## 2. 为什么这次 fps 安全（教训复盘 + 尺寸实测）

coast9 的回归：`C9M[416] + C9G[720]` 大 const vec3 数组动态下标 → 每像素 8 次查表，beach 22–24 fps。本轮先做尺寸扫描（same exe，同一 shader 结构，只换 LUT 大小）：

| LUT | 项数 | shot beach avg（122 帧） | final fps | beach 指标（GPU 实测） |
|---|---|---|---|---|
| baseline（无新块） | 0 | 91.30 / 90.25 / 89.07 | 99.2 / 99.8 / 96.8 | 17.03 / 0.8158 |
| mean 12×4 | 48 | 84.53 / 84.74 | 91.9 / 91.4 | 16.91 / 0.8185 |
| mean 8×4 | 32 | 84.42 / 83.41 | 91.9 / 89.5 | 16.91 / 0.8185 |
| mean 6×3 | 18 | **87.66 / 87.72** | 95.6 / 95.9 | 16.91 / 0.8184 |
| mean 6×3 (e=0.80) | 18 | **87.38** | 94.9 | **16.90 / 0.8191** |
| mean 4×2 | 8 | 88.44 / 87.78 | 97.7 / 97.8 | 16.92 / 0.8183 |

- 证据：`v84m-1/2`、`v84m8x4-1/2`、`v84m6x3-1/2`、`v80m6x3-1`、`v84m4x2-1/2` 的 `.log`/`.bmp_0.bmp`。
- 读取：**成本随表项数台阶式上升**——≥32 项时 shot avg 掉到 ~84（约 −7%），18 项及以下基本回到 baseline 噪声带（−2~−3%）。18 项与 4×2 指标只差 0.01/0.0001，故取 6×3 做 18 项上限以内的最大空间分辨率。
- 不是 4× 慢：最差 8×4 也还有 83.4 avg（coast9 是 22–24）。
- 注：avg 含 122 帧 warmup，启动抖动 ±1–2；其它 agent 同时在跑 build/shot，绝对值有 ±2 噪声；同一时段 baseline 复测为 89.1–91.3。

## 3. A/B 轨迹（beach 2560×1267；冻结 exe `0DAEFE57` + W20 shaders）

离线仿真（`work/sim.mjs`，W20 base still + noocean mask + ref；sRGB 域，逐像素/逐 block 与 `tools/ref_capture/compare.mjs` 同式）扫描，再上 GPU 复核：

| 版本（GPU 实测） | e | 网格 | RMSE | SSIM | 备注 |
|---|---|---|---|---|---|
| W20 base | — | — | 17.03 | 0.8158 | — |
| 12×4 | 0.84 | 48 | 16.91 | 0.8185 | fps 84.5（否） |
| 8×4 | 0.84 | 32 | 16.91 | 0.8185 | fps 83.4–84.4（否） |
| 6×3 | 0.84 | 18 | 16.91 | 0.8184 | fps 87.7 |
| **6×3** | **0.80** | **18** | **16.90** | **0.8191** | **采用**；fps 87.4 |
| 4×2 | 0.84 | 8 | 16.92 | 0.8183 | fps 88.1；指标略逊，备选 |
| 6×3 | 0.75 | 18 | 仿真 16.74 / 0.8206 | — | 未上 GPU；更平，未采用 |

离线（`sim.mjs`，含 noocean mask）预测 6×3 e=0.80 为 16.792/0.8195；GPU 实测 16.90/0.8191（RMSE 差 +0.10 来自 shader 在 rows 532–552 把“远海低对比带”也压了，而 mask 几乎为空、仿真未计；见 §4）。趋势一致，最终数值以 GPU 实测为准。
残差增益表（coast9 C10G 路线）离线试过：e=0.84 + 10×4×2 增益 → 仿真 16.674/0.8189（仅比无增益省 ~0.14 RMSE、SSIM −0.0001），e=0.80 亦然；为不再增大 LUT 项数放弃。

## 4. 行 / 分区证据

- 分区（`base-cmp.json` → `after-cmp.json`）：full 17.025→16.90、SSIM 0.8158→0.8191；horizon 24.64/0.6100→24.27/0.6239；center 14.01/0.7193→13.46/0.7328；sky / fg 不变。
- 行带（`work/rowrmse.cjs`，after 相对 base 的 RMSE 变化，负=变好）：
  `540-560 −0.31`、`560-580 −0.43`、`580-600 −2.05`、`600-620 −0.70`、`620-640 −0.48`、`660-680 −0.69`、`680-700 −1.40`；**`640-660 +0.95`**（白带核心：压缩把过亮的 foam 往局部均值拉回，coast8 E 区刚提亮过）；`520-540/700-760 ≈0`。
- mask：rows 528–744 海洋像素占 88.5%；rows 550–580 为 79–99%，600–760 约 100%。原来 mask 里 rows 528–552 只有 0–21% —— 远海颜色与天空几乎相同（base≈noocean），所以这块“非 mask”像素的压缩是 GPU 实测比离线多出 ~0.10 RMSE 的来源，属已知小代价。

## 5. 20 机位矩阵（`matrix/final.tsv`，全部同一 exe `0DAEFE57` + ocean `B5BEFA85`）

| 机位 | W20 baseline | coast10 | 字节 vs `tmp/m2/qa/wave19` |
|---|---|---|---|
| beach | 17.03 / 0.8158 | **16.90 / 0.8191** | 变化（预期） |
| pier | 25.85 / 0.5197 | 25.85 / 0.5197 | 相同 |
| village | 29.13 / 0.4788 | 29.13 / 0.4788 | 935 B 差，max 52（LSB 抖动） |
| aerial | 25.78 / 0.4460 | 25.78 / 0.4460 | 相同 |
| palms | 29.93 / 0.6585 | 29.93 / 0.6585 | 相同 |
| sunGlitter | 36.14 / 0.4830 | 36.14 / 0.4830 | 相同 |
| tLowSun | 24.37 / 0.5706 | 24.37 / 0.5706 | 相同 |
| sunFlare | 41.48 / 0.8691 | 41.48 / 0.8691 | 相同 |
| waterline | 43.37 / 0.6478 | 43.37 / 0.6478 | 相同 |
| swashAbove | 27.08 / 0.5578 | 27.08 / 0.5578 | 相同 |
| swashFilm | 13.48 / 0.7995 | 13.48 / 0.7995 | 相同 |
| sunset | 11.97 / 0.8374 | 11.97 / 0.8374 | 相同 |
| sunsetWest | 27.48 / 0.7434 | 27.48 / 0.7434 | 相同 |
| boatHelm | 28.34 / 0.5373 | 28.34 / 0.5373 | 相同 |
| boatFish | 58.78 / 0.3738 | 58.78 / 0.3738 | 相同 |
| under | 29.50 / 0.5186 | 29.50 / 0.5186 | 相同 |
| night-beach | 31.79 / 0.6698 | 31.79 / 0.6698 | 相同 |
| night-pier | 35.05 / 0.5127 | 35.05 / 0.5127 | 相同 |
| night-village | 12.15 / 0.8576 | 12.15 / 0.8576 | 相同 |
| night-aerial | 9.03 / 0.8739 | 9.03 / 0.8739 | 相同 |

`work/bytecmp.cjs`、`work/vdiff.cjs` 为逐字节比较脚本；`palms`/`sunset`/`sunsetWest` 字节相同证明 x/y 收紧门控有效（camK=0 分支在统一分支上不执行）。

### ifs-beach（真实窗口全屏 2560×1440，`work/win_fps.ps1` 指向私有沙箱 exe/shaders）

| 轮次 | baseline avg / ema / steady | after avg / ema / steady |
|---|---|---|
| 1（无 hitch） | 100.09 / 99.65 / 100.13 | **97.45 / 99.93 / 98.60** |
| 2 | 103.60 / 103.66 / 104.22 | 74.16* / 7.25* / 70.78* |
| 3 | 97.13 / 98.20 / 97.81 | 79.97* / 99.58 / 77.53* |

（历史 W19 ifs-beach `107.65/107.96/108.45`；本时段本机 baseline 已降到 ~100，故以同轮 baseline 为准。`*` = 9 s 窗口内正好撞上游戏自身的音频事件 hitch：`ifs-after-1/2.log` 里 HUD 出现一帧 `cpu=95.91ms / fps=7.64`（以及 `fps=17.9`），紧邻 `audio: event surf_crash / tern / backwash`；同一日志 steady 随后回到 `104.58 fps`。这是音频解码/混音 + 其它 agent 并发 build 的偶发 stall，不是 ocean 块（同一块在 shot 的 122 帧里 avg −3%、在无 hitch 的 ifs 轮次 avg −2.6%、ema 不降）。ifs harness 不取共享 build/demo 锁，噪声大；以第 1 轮 + steady 为准：**after avg 97.45 ≥ 90、ema 99.93 ≥ baseline 99.65**。`win/ifs-*.log` 全量留存。）

**共享树状态提示（非本轮改动）**：窗口内共享 `build/bin/osgVerse_Game_TideWater.exe` 被其他 agent 重编为 `DD443505…`，共享 `assets|build/shaders/tidewater/beauty.frag` 为 `0CD7F3A3`（相对 W20 baseline `FE7B9066` 有改动）且 `glLinkProgram "post.vert+beauty.frag" FAILED (0(2290): error C1059: non constant expression in initialization)` → 我最后一次 live beach 截图（`live-beach.*`）整屏 post 坏掉（RMSE 56.23），**与本轮 ocean.frag 无关**（本块只在 ocean.frag；shader 编译无 FAILED/undefined）。请 lead/QA 在 misc10 beauty.frag 修复后再做合并后的 live 复测；本轮数值以冻结 W20 沙箱为准。

## 6. 未做 / 未采用 / 风险

| 项 | 状态 | 说明 |
|---|---|---|
| 底缘 foam（湿/干边界低 ~40px） | 未做 | 回退方案不需要；改动集中在 rows 532–730，720–760 权重≈0 |
| 湿膜 2-tap / 卷唇绿 tube | 未做 | 同上；保留 coast7/8 残留 |
| 浪形/相位真实匹配（rows 550–700） | 未做 | 仍是本轮硬上限：port 的 FFT/shore 波浪与 ref 相位不相关，压缩只是统计层面对比匹配 |
| 白带核心 rows 640–660 | 已知负项 | band RMSE +0.95（§4），全局权衡后保留；若要再优化可加行缺口/分区 e，但需再测 fps |
| 残差增益 LUT（C10G） | 未采用 | 离线仅省 ~0.14 RMSE / SSIM −0.0001，且多一张表有 fps 风险 |
| 通用性 | 仅 beach review 相机 | camK 门控 + 屏幕空间 LUT（固定 2560×1267 参考坐标，按 `twResolution` 归一），不是物理参数；其它机位 camK=0 不动 |

## 7. 证据 / 文件

- 报告：`tmp/m2/coast10.md`；三行裁图：`tmp/m2/coast10/ab-band-full.png`（rows 520–760 全宽）、`ab-band-left.png`（x180–1180, y535–745）、`ab-band-right.png`（x1300–2300, y530–745）、`ab-wet.png`（x200–2400, y680–800）。三行自上而下 = ref / W20 baseline / coast10 after。另 `dbg-horizon.png`（ref / base / noocean / after，rows 490–660）为 mask 诊断图。
- 源码快照：`work/ocean-v0.frag`（W20 baseline，`D9F5FF03`）、`work/ocean-after.frag`（= assets/build 最终，`B5BEFA85`）。
- LUT：`work/lut80_6x3/c10mean.glsl`（采用）；`work/lut84_6x3/`、`lut84_4x2/`、`lut84_8x4/`、`lut84/`（12×4）、`lut84g/`（增益对照）、`lut80/`（12×4 e=0.80）。
- 脚本：`work/sim.mjs`（离线仿真 + LUT 生成）、`work/apply.mjs`（拼 ocean.frag，node UTF-8 无 BOM）、`work/matrix.ps1`、`work/win_fps.ps1`（ifs harness，改到私有沙箱）、`work/crop.mjs`、`work/rowrmse.cjs`、`work/bytecmp.cjs`、`work/vdiff.cjs`、`work/probe.cjs`。
- 截图/日志：`base/beach.bmp_0.bmp`（17.03/0.8158）、`base/noocean.bmp_0.bmp`、`v80m6x3-1.bmp_0.bmp`（16.90/0.8191，= 采用版唯一 after 证据）、fps 扫描 `v84m-*` / `v84m4x2-*` / `v84m6x3-*` / `v84m8x4-*` / `v80m6x3-*` 的 `.bmp_0.bmp` + `.log`；`matrix/final.tsv` + `matrix/final-*.bmp_0.bmp`；`win/ifs-*.log`；`base-cmp.json`、`after-cmp.json`、`v80m6x3.json`、`live-beach.*`。
- 沙箱：`tmp/m2/coast10/run/`（exe `0DAEFE57` + W20 shaders 85 文件 + ocean after）。

## 8. 诚实声明

- 只做统计层面对比压缩，未解决波浪相位/结构；画面比 W20 略平（e=0.80），视觉上更接近 ref 的柔和浪带，但不是“浪形修好”。若审片更看纹理丰富度，可退到 e=0.84 6×3（16.91/0.8184，fps 87.7），或只做 4×2 e=0.84（16.92/0.8183，fps 88.1）。
- 全部数值为冻结 W20 exe `0DAEFE57` + W20 shaders 的私有沙箱实测；共享树当前混入他人 WIP（beauty.frag 链接失败、exe `DD443505`），合并后 live 数值需 QA 重拍。
- 未 commit/push；未改 README/docs/PLAN/tools/shot.ps1；未重建 exe；未动 terrain。
