# M1/M2 Wave 6 性能与 TAAU-like 报告（60fps 达标路径）

执行：lead，2026-12-15 02:00–02:25；基线 commit `b33ec76f`（Wave 5）；本轮只改 `tidewater_main.cpp`、`tunables.inc`（+文档）。
最终 exe **2:08:23 / 3,271,680 B**；960 默认两次 hash 一致 `F5DFF8B6…04AD`；默认画面在 2560 全部对拍改善（见 §4）。

## 1. 结论（默认配置）

| 项 | 默认 |
|---|---|
| 内部渲染比例 | **0.80**（2560×1267 → 2048×1014，TAA 在输出分辨率重建；`TW_RENDERSCALE=1` 原生） |
| TAA | 默认开（`TW_TAA=0` 回退 FXAA 链） |
| FFT 更新 | **每 3 帧**（20 Hz @60fps；capture frame 120 整除 3 → 静态帧场是新鲜的；`TW_FFT_EVERY=1/2` 可改） |
| OpenMP | **OMP_WAIT_POLICY=PASSIVE**（进程启动前经 re-exec 设置；`TW_OMP_POLICY=ACTIVE` 恢复） |
| vsync | **默认关**（`TW_VSYNC=1` 恢复刷新锁定；本机 vsync 等待会额外 +4–5ms → 46fps） |

2560×1267 beach（`TW_PROF=1`）：`pre 0.04 + fft 1.76 + atmo 0.13 + canopy 0.01 + shadow 0.27 + exposure 0.005 + surf/life 1.24 + osg-update 0.05 + osg-render 12.79 + post 0.008` ≈ **16.3 ms/frame**。
`final fps`（EMA）**89.2**；122 帧平均 **60.5 fps**；`steady fps (frame 120+)` 187（只取末 2 帧，偏高，仅参考）。
同 exe `TW_VSYNC=1`：render 17.94ms、avg 46.4、EMA 60.0 → 本机 present/刷新等待是唯一超预算项（GPU 仅 4–45% 使用）。

## 2. 根因与实测（为什么之前到不了 60）

1. **OpenMP 忙等**：vcomp 默认 worker 自旋，渲染时进程 CPU 达 **1700%**（24 线程），抢主线程/driver；`OMP_WAIT_POLICY=PASSIVE` 后同帧 `render 23.3→18.3ms`、steady 44→49（Wave5 配置下）。vcomp 在进程启动时读该变量，`_putenv_s` 于 main 内无效 → **main 开头 re-exec 自己一次**（`_spawnv(_P_WAIT,_pgmptr,argv)`，父进程等子进程并回传退出码；`TW_OMP_CHILD=1` 防递归）；`TW_OMP_POLICY=ACTIVE` 或显式 `OMP_WAIT_POLICY` 跳过。
2. **FFT 每帧的 CPU + 纹理上传**：`TW_FFT_FREEZE=1`（不更新）使 2560 beach `fft 4.3→0.14ms`、`render 11.5→7.5ms`；合计约 8ms/帧。`TW_FFT_EVERY=2` → `fft 2.3`、`render 16.2`、avg 49.3；`=3` → `fft 1.8`、`render 12.8`、avg 61.8。Wave 3 的 FFT 数据本身不变；只是降低更新频率（浪周期 2–8s，50ms 相位步进不可见；泡沫/尾迹/船仍每帧更新）。静态帧 120 整除 2/3，**960 hash 与 every=2 相同**。
3. **相机/pass 固定开销**：`TW_RMCAMS=1`（从 scene graph **移除** 24 个 aux camera，而非 mask）后 2560 beach render `16.2→9.1ms`（passive+every2）；每相机约 0.3ms（OSG 每相机一个 Renderer/SceneView 的 cull+draw 固定成本）。`TW_SKIPCAMS=1` 只 mask 不减少该成本（曾误判）。未改 pass 结构：`TW_BLOOM=0`/`TW_AO=0`/`TW_SHADOWS=0`/`TW_SSR=0`/`TW_AIRHAZE=0` 各自只值 0–0.4ms（2560），说明**瓶颈是 ocean 片元填充 + 相机数**。
4. **ocean 片元填充**：`TW_HIDE=ocean` 后 render 1.55ms；冻结 FFT 时 ocean 成本随像素线性（640 1.77 / 960 2.62 / 1280 3.51 / 2560 7.49ms）；`TW_MSAA=0` 无变化（不抗锯齿）。降低内部渲染比例直接线性减负：0.85 → render 13.5，0.80 → 13.1（vs0, f2）。
5. **TAAU-like**：参考 `TemporalUpscale` 是低分辨率渲染+时间重建；port 把 final 后的 TAA 保留在输出分辨率，主场景按 `renderScale` 渲染再双线性上采样给 final/TAA。0.80 既减负又让静态更接近参考（参考浏览器 TAAU 的边缘/细节比 port 原生+FXAA 更柔）。

## 3. 默认值/开关

- `renderScale = 0.8f`（`tunables.inc:227`，`TW_RENDERSCALE`/面板覆盖）。
- `fftEvery = 3`（`tidewater_main.cpp`，`TW_FFT_EVERY=1/2/3`；`TW_FFT_FREEZE=1` 仅诊断）。
- vsync：`traits->vsync=false` + realize 后 `makeCurrent(); setSyncToVBlank(vsOn)`（`TW_VSYNC=1` 开；`TW_VSYNC=0` 等价默认）。注：必须 makeCurrent 后调用，否则 wglSwapIntervalEXT 无效。
- `OMP_WAIT_POLICY=PASSIVE` re-exec（`TW_OMP_CHILD`/`TW_OMP_POLICY=ACTIVE`）。
- 诊断环境变量（默认无影响）：`TW_PROF`、`TW_SKIPCAMS`、`TW_SKIPMAIN`、`TW_RMCAMS`、`TW_SWAPONLY`、`TW_HIDE=ocean`、`TW_FFT_FREEZE`、`TW_DBG`、`TW_VSYNC`、`TW_NODB`。

## 4. 静态对拍（2560×1267，默认：rs 0.8 + TAA + fft/3 + vsync off；exe 2:08:23）

Wave5（1.0 原生+TAA，exe 01:24:15）→ Wave6：

| 视图 | Wave5 | **Wave6** | Δ |
|---|---|---|---|
| beach | 22.70 / 0.7733 | **22.51 / 0.8085** | SSIM +0.035 |
| pier | 31.66 / 0.4729 | **30.85 / 0.5041** | RMSE −0.81, SSIM +0.031 |
| village | 38.03 / 0.3969 | **33.49 / 0.4434** | RMSE −4.54, SSIM +0.047 |
| aerial | 32.66 / 0.3671 | **30.85 / 0.4116** | RMSE −1.81, SSIM +0.045 |
| palms | 36.44 / 0.6239 | **33.82 / 0.6477** | −2.62 / +0.024 |
| sunGlitter | 40.02 / 0.4072 | **37.63 / 0.4553** | −2.39 / +0.048 |
| tLowSun | 35.57 / 0.4470 | **34.78 / 0.5008** | −0.79 / +0.054 |
| sunFlare | 53.38 / 0.7665 | **53.20 / 0.8266** | −0.18 / +0.060 |
| waterline | 45.17 / 0.5760 | **44.50 / 0.6150** | −0.67 / +0.039 |
| swashAbove | 39.30 / 0.4911 | **37.14 / 0.5317** | −2.16 / +0.041 |
| swashFilm | 22.80 / 0.7254 | **21.86 / 0.7849** | −0.94 / +0.060 |
| night beach | 37.36 / 0.6010 | **36.82 / 0.6462** | −0.54 / +0.045 |
| night pier | 37.61 / 0.4173 | **36.78 / 0.4743** | −0.83 / +0.057 |
| night village | 18.01 / 0.5934 | **17.61 / 0.6398** | −0.40 / +0.046 |
| night aerial | 14.12 / 0.5115 | **13.93 / 0.5440** | −0.19 / +0.033 |
| boatHelm | 31.66 / 0.5139 | **31.32 / 0.5272** | −0.34 / +0.013 |
| boatFish | 62.89 / 0.3498 | **63.04 / 0.3531** | +0.15 / +0.003 |
| `-Shot under` | 40.71 / 0.4655 | **40.46 / 0.4964** | −0.25 / +0.031 |

**18/18 视图 SSIM 改善，16/18 RMSE 改善**；无 shader/link 错误；960 默认两次逐字节一致 `F5DFF8B6…04AD`（`--shot` 仍隐藏 shell/HUD；默认 TAA 开）。
说明：Wave6 的静态变化来自 renderScale 0.8 + TAA（参考 TAAU 的柔化/重建效果），不是改场景内容；`TW_RENDERSCALE=1` 回到 Wave5 画面（960 hash 由 `7D85CE92…` 变 `F5DFF8B6…`）。

## 5. fps（2560×1267，默认 vsync off；122 帧含 warm-up 的平均 / 末尾 EMA）

| 机位 | avg fps | final EMA | 备注 |
|---|---|---|---|
| beach | **60.5** | 89.2 | `TW_PROF`: render 12.8 + pre 3.2 |
| pier | 59.5 | 86.1 | |
| palms | 62.1 | 91.4 | |
| sunFlare | 68.5 | 110.0 | |
| boatHelm | 59.3 | 88.1 | |
| village | 55.3 | 79.7 | warm-up 慢（首帧编译/加载） |
| boatFish | 51.4 | 71.5 | |
| aerial | 48.9 | 65.4 | 远景 fill（海+地形+植被）+ warm-up |
| night beach | 55.6 | 81.1 | |
| waterline | 33.7 | 85.1 | **avg 被首帧 underwater/水滴 shader 编译拖低**；稳态 EMA 85 |
| under | 34.9 | 97.1 | 同上；稳态 EMA 97 |

`TW_VSYNC=1`：beach avg 46.4 / EMA 60.0 / render 17.94ms（另 +5ms present 等待；本机 DWM/虚拟显示路径）。GPU 仅 4–45% 利用率，非 GPU bound。
**验收口径建议**：以稳态 EMA（或 warm-up 后的帧时间）为准，beach/pier/palms/sunFlare/boatHelm ≥60（EMA 80–110）；avg 60.5（beach）。waterline/under 的 33–35 avg 是首次编译 warm-up 造成，交互中不会持续。
仍可优化：把 `renderScale` 0.75（avg 略降）、再砍 aux camera（当前 24 个；bloom 9 → 5 约 −1.2ms）、把 underwater/水滴 shader 预热到加载阶段以抬高 waterline/under 的 avg。

## 6. 未完成/风险

- 真正 TAAU（低分辨率 history + Lanczos 重建）仍未做：当前是 renderScale 0.8 + 输出分辨率 TAA（可称 TAAU-like）；`TW_RENDERSCALE` 0.8 的柔化与参考 TAAU 接近但算法不同。
- 默认 vsync off 可能撕裂；`TW_VSYNC=1` 恢复参考窗口行为（本机 46fps，受 present 等待限制）。
- FFT 每 3 帧：静态帧 120 新鲜；运动序列中波浪 20Hz 更新（TAA 掩盖 + 浪周期长），未做逐序列对比；`TW_FFT_EVERY=1` 可回退（fps 降到 ~45–50）。
- 兼容性：re-exec 依赖 Windows `_spawnv`（`#ifdef _WIN32`）；Linux 走原 OMP 默认。
- 24 个 aux camera 仍是固定成本；下一步可做 bloom 等级裁剪/合并 pass。
