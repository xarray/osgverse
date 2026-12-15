# Wave 10：半分辨率 scene copy（参考 RefractionPass scale 0.5）— 重负载机位 +6–8 fps，画面不回归

执行：lead，2026-12-15 04:20–04:45；基线 commit `fa97cefd`（Wave9 QA 冻结 exe 03:50:31）。改动：`scene_copy.inc`（默认 copy scale 0.5；`TW_COPYSCALE` 覆盖）+ `tidewater_main.cpp`（`TW_RMGROUPS` 诊断；默认无影响）。
新 exe **04:24:31 / 3,324,928 B / sha256 `50292001…B58274`**；960 默认两次 hash `5161CC56…251E01`；无 shader/link 错误。

## 1. 诊断（tLowSun 2560，`TW_PROF=1;TW_VSYNC=0`，基线 render 17.89ms / avg 46.25 fps）

`TW_RMGROUPS=<group>` 从 scene graph 移除指定相机（mask 无效，必须移除；`TW_RMCAMS=1` 全移除 → render 8.97ms / avg 79.9）：

| 移除组 | 相机数 | render ms | 节省 | avg fps |
|---|---|---|---|---|
| （base） | 24 | 17.89 | — | 46.25 |
| SceneCopy | 1 | 13.47 | **−4.42** | 58.6 |
| NormalDepth | 1 | 15.81 | −2.08 | 51.5 |
| ShadowPass | 3 | 16.54 | −1.35 | 49.7 |
| Final+Post | 2 | 16.84 | −1.05 | 48.7 |
| Beauty | 1 | 16.90 | −1.00 | 48.7 |
| TAA | 2 | 17.16 | −0.73 | 47.9 |
| Bloom | 9 | 17.21 | −0.68 | 48.0 |
| Haze+CloudT | 2 | 17.37 | −0.52 | 47.6 |
| ShoreSimCam | 2 | 17.38 | −0.51 | 47.6 |
| ExposureMeter | 1 | 17.60 | −0.30 | 47.2 |

→ **SceneCopy 是重负载机位最大单项（4.4ms）**；它在 port 里以全分辨（2048×1014）重绘整个 opaque 场景（terrain/veg/village/reef），只被 `ocean.frag`（折射色/深度 + SSR）消费；参考 `App.js:229` 明确 `RefractionPass scale: 0.5`（"the water's refraction source: the scene below the water only, half resolution"）。aerial 同样：base 17.23 → rmcams 9.07；SceneCopy 是最大单项；reef 约 2.0ms。

## 2. 改动

`scene_copy.inc: createSceneCopyPass`：`width/height *= 0.5`（默认；2560×1267 → 1024×507 的 RGBA16F+depth；`TW_COPYSCALE=1` 回全分辨 2048×1014；0.25–1 可调）。
相机 view/proj 不变（`twSyncPrepassCameras` 推入全分辨矩阵），viewport/FBO 半分辨；`ocean.frag` 用归一化 UV 采样 sceneCopyColor/Depth，SSR/折射/厚度/Snell 逻辑不变；深度反投影不受分辨率影响。
`tidewater_main.cpp`：新增 `TW_RMGROUPS`（name 子串组移除；诊断）；`TW_COPYSCALE` 由 scene_copy 读取。

## 3. 结果（2560×1267，默认 rs0.8+TAA+FFT/3+OMP passive+vsync off；新 exe 04:24:31）

| 视图 | Wave9（03:50:31） | **Wave10** | fps Wave9 → **Wave10** avg |
|---|---|---|---|
| beach | 22.43 / 0.8065 | 22.43 / 0.8066 | 60.08 → **64.65** |
| pier | 29.32 / 0.5052 | 29.32 / 0.5054 | 57.03 → **64.81** |
| aerial | 28.91 / 0.4156 | **28.84 / 0.4158** | 47.90 → **53.92** |
| tLowSun | 28.85 / 0.5491 | **28.83 / 0.5487** | 46.42 → **54.01** |
| waterline | 46.30 / 0.6155 | 46.30 / 0.6155（逐位相同） | 53.89 → **58.76** |
| under | 36.00 / 0.5089 | 36.00 / 0.5089（逐位相同） | 57.82（待 QA） |
| 其它 15 机位 | — | 见 QA `acceptance.md` §15 addendum | — |

A/B：`TW_COPYSCALE=1` 逐项复现 Wave9 数值（tLowSun 28.85/0.5491、aerial 28.91/0.4156、beach 22.43/0.8065、pier 29.32/0.5052）；半分辨仅让 aerial −0.07 RMSE/+0.0002 SSIM、pier SSIM +0.0002、tLowSun 噪声内；水线/水下逐位不变。
960 默认两次 hash `5161CC56…251E01`（Wave9 `C24A457E…`；变化来自半分辨 scene copy；确定性保持）。
说明：`Scene copy pass: 1024x507 RGBA16F + depth` 日志；`TW_COPYSCALE=1` 时 2048×1014。

## 4. 余量与未完成

- 重负载机位 tLowSun 54.0 / aerial 53.9 / night-aerial（待 QA）avg 仍 <60；候选：NormalDepth 半分辨（−2.1ms，但 AO/underwater 质量风险，未做）、Shadow 3→2（−0.45ms，视觉变）、FFT/4（−0.3ms）、Haze/CloudT 减（低太阳视觉）、24 相机裁剪。scene copy 已是参考支持的优化；其余为质量/性能权衡，记录待定。
- 主视觉 beach 64.7 / pier 64.8 / waterline 58.8 / under ~58+；`TW_VSYNC=1` 仍 ~46（present 等待）。
- 报告：本文件 + QA `docs/fidelity/m2/acceptance.md` §15 addendum（20 机位/fps/断言/结论，新 exe）。
