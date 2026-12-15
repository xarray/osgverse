# 来源、许可与第三方声明 / Provenance, license and third-party notices

本目录/本 PR 只包含 **Tidewater 场景的 osgVerse/OpenGL 复刻部分**：
- 移植应用代码：`applications/game_tidewater/`
- GLSL 着色器：`assets/shaders/tidewater/`
- 构建/截图/对拍/资产转换工具与文档：`tools/`、`docs/fidelity/`、`TIDEWATER_FIDELITY_PLAN.md`、`RUN.md`

## 上游 Tidewater（参考项目）

- 仓库：<https://github.com/dgreenheck/tidewater> — MIT License, Copyright (c) 2026 DRG Software Solutions LLC
- 场景布局、地形/海面/天空/植被/村落/礁石/角色/船的生成算法与参数、面板结构、音频事件、对拍机位与验收基准均移植/改写自上游 TypeScript + WGSL 实现；移植报告见 `docs/fidelity/`。
- 上游素材授权（见上游 `LICENSE` / `CREDITS.md`）：代码 MIT；音频为 Freesound CC0；扫描道具为 Poly Haven CC0；角色为 Microsoft Rocketbox（MIT）；字体为 OFL/Apache；云形状 `baseShape64.bin` 为上游烘焙（MIT）。
- **运行资产**（约 125 MiB：音频/鲸鱼/道具/村落贴图/云形状/keyart）由上游 MIT/CC0 素材转换而来，**不在本 PR 中**；复现方法见 `applications/game_tidewater/assets/MANIFEST.md`、`tools/assets/` 与 `applications/game_tidewater/README.md`。

## osgVerse / OpenSceneGraph

- osgVerse — MIT License, Copyright (c) 2023-2025 Wang Rui（<https://gitee.com/xarray/osgverse>）
- OpenSceneGraph — OSGPL（<https://github.com/openscenegraph/OpenSceneGraph>）；仅作为构建依赖，不分发源码/二进制。

## 素材与证据说明

- `docs/fidelity/` 为开发/验收证据：报告、并排图、效果图与 2 段演示视频（`docs/fidelity/media/`）。
- 参考静帧（`refshots/`，约 20 MiB 的参考截图）与 `tmp/` 下的日志/临时图未包含在本 PR；可用 `tools/ref_capture/capture_ref.mjs` 从上游参考项目重新抓取，或用 `tools/shot.ps1` 重拍。
- 本复刻新增代码/文档/工具：MIT License（与 osgVerse 一致），Copyright (c) 2026 XiaoJun (WmjXiaoJun)。
