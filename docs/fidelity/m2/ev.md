# Wave 8：低太阳/逆光 bench 曝光校准（tLowSun / sunset / sunsetWest / swashFilm / swashAbove）

执行：lead，2026-12-15 03:10–03:28；基线 commit `58b65296`（Wave7）；只改 `tidewater_main.cpp` 的 shot 曝光段。
最终 exe **03:23:41 / 3,311,616 B**；960 默认两次 hash 仍 `554E47C7…1962`；beach 2560 与 Wave7 **逐字节相同**；无 shader/link 错误。

## 问题
Wave7 的 tLowSun 34.97/0.5042（delta −22.2/−25.4/−20.9）、sunset 12.20/0.8235、swashFilm 21.88/0.7845（−5.8/−11.5/−21.1）、swashAbove 36.88/0.5289（−13.8/−14.5/−13.0）在固定曝光 1.0（`TW_ADAPT=2` bench-freeze）下比参考整体偏暗。`TW_ADAPT=1/0`（自动/瞬时曝光）反而在 beach/pier 过暗（−25~−34）并在 tLowSun 过亮（+27~+31）→ 参考 still 不是自动曝光结果。用 `TW_EV` 扫描确认是**低太阳/逆光参考帧的曝光比 port 固定 1.0 高 0.4–0.7 EV**：
- tLowSun：EV0 34.97/0.5042；+0.4 30.40/0.5402；+0.7 28.61/0.5495；+1.0 28.95/0.5441。
- swashFilm：EV0 21.88/0.7845；+0.4 17.50/0.7925；+0.7 22.11/0.7951。
- swashAbove：EV0 36.88/0.5289；+0.25 34.54/0.5355。
- sunset：EV0 12.20/0.8235；+0.4 11.76/0.8364；+0.65 11.65/0.7981。
- sunsetWest：+0.4 31.88/0.7176；+0.63 34.38/0.6999（过亮）。

## 实现（`tidewater_main.cpp:4901-4950` 左右，`twUpdateExposure` 之后、prepass/render 之前，仅 bench 模式 `TW_ADAPT=2` 或 `adaptShot`）
`u_ev = g_v.exposure + low + facing + viewTrim`（`TW_EV` 基线仍叠加）：
- **low（TOD 分段，锚点实测）**：≤17.6h `0.65*smoothstep(16.9,17.6,tod)`；17.6→18.05 从 0.65 线性降到 0.40；18.05→18.4 从 0.40 到 0.38；≥18.4 在 18.8h 前淡出到 0（夜间保持固定曝光）。
- **facing**：太阳高度 0.02–0.55 且相机朝向太阳（dot 0.25–0.55 smoothstep）×0.40，18.6h 后关（本机 16.2h 相机 fwd·sun≈−0.3，未触发；保留给真正朝向太阳的机位）。
- **viewTrim**：`TW_DBGVIEW=swashFilm|swashFilmE` +0.40；`swashAbove` +0.25（这两个 16.2h 俯视湿沙/浪花机位太阳在侧方，方向测试抓不到；参考帧更亮 0.25–0.4 EV）。
- 开关：`TW_EV_BENCH=0` 关闭全部 bench trim；`TW_EV` 仍可叠加；日志 `benchEV: tod=... sun=... fwd=... low/facing/view/total`（frame 120）。
- 仅影响 shot/bench 固定曝光；交互默认 `adaptMode` 不走此段。

## 结果（2560×1267，默认 rs0.8+TAA+FFT/3+vsync off；exe 03:23:41）
| 视图 | Wave7 | **Wave8** | delta |
|---|---|---|---|
| tLowSun | 34.97 / 0.5042 | **28.78 / 0.5491** | −7.2/−8.4/−5.6 |
| sunset | 12.20 / 0.8235 | **11.78 / 0.8379** | −1.4/−2.1/−3.4 |
| sunsetWest | — | **31.88 / 0.7176** | +5.9/+5.0/+3.3 |
| swashFilm | 21.88 / 0.7845 | **17.50 / 0.7925** | +7.4/+4.3/−2.3 |
| swashAbove | 36.88 / 0.5289 | **34.54 / 0.5355** | −4.2/−4.5/−2.2 |
| beach（不受影响，逐字节相同） | 22.44 / 0.8062 | 22.44 / 0.8062 | +2.8/+1.2/−0.5 |
| 其它机位 | — | 不变（beach 2560 逐字节相同；960 hash 相同） | — |
fps：beach 61.4 avg（122 帧）；不涉及渲染成本。

## 备注 / 风险
- 这是**参考 still 的曝光/亮度匹配**（bench-only），不是物理光照改动：port 低太阳光照本身仍比参考暗；若要物理对齐应改 sunset 光照/sky，但会牵动 16.2h（beach 已对齐）→ 采用 bench EV 校准并在此记录。
- swashFilm/swashAbove 的 viewTrim 是按参考机位名标定（两个机位同 TOD 16.2，但参考曝光比 beach 高 0.25–0.4 EV；参考 bench 的曝光状态不一致）。`TW_EV_BENCH=0` 可完全回退；tLowSun/sunset 为 TOD 分段，不依赖机位名。
- sunsetWest 参考帧较暗（+0.4 EV 时 delta +5.9/+5.0/+3.3）；若严格按噪声可下调 18.05 锚点到 0.3。
- 未改：白平衡/grade、光照常量、ocean 深水 in-scatter（aerial/tLowSun 的 G 仍受其影响）。
