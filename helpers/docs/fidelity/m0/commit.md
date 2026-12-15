# M0 提交记录（2026-12-14）

- **提交**：`80ef8e9f` — `M0: restore reference assets and build a trustworthy parity baseline`
- **范围**：M0 可信基线与资产恢复（`TIDEWATER_FIDELITY_PLAN.md` §4.1 的 B1–B9；B9 文档同步在本次提交之后由 `task-7` 完成，见 `docs/fidelity/README.md`）。
- **不做**：M3 游戏层（用户已确认 M0–M2 做、M3 不做）；M1/M2 的视觉与系统项留待后续里程碑。
- **资产**：`assets/` 仍不入库（`.gitignore`）；运行时非生成资产约 62.5 MiB + 运行时生成缓存 `gen_cache/` 20 文件 163.3 MiB。清单见 `osgverse/applications/tidewater_demo/assets/MANIFEST.md`。

## 6 个工作包 → 报告

| 工作包 | 任务 | 报告 | 关键结果 |
|---|---|---|---|
| baseline（B1/B7/B8 机位） | task-1 | [`baseline.md`](baseline.md) | `--shot` 固定 `dt=1/60`、`T0=0.26`、warmup/capture=120；beach 960×540 两次运行 SHA256 相同 `6FA357B8…F15630`；`TW_DBGVIEW` 28/28 机位；云反射纹理单元 21/22→scene copy 27/28；`TW_WAVEAMP`（port-only）；默认海况 Breezy 7.0/0.90；`T` 键暂停；云增益 1/1 |
| fish（B2/B3/B4） | task-2 | [`fish.md`](fish.md) | 真 ColorManagement 重烘焙；线性 sRGB；群表 30 列（新增 `model`）→ **62 群 / 1996 尾**；C++ bake 与参考 **BYTE IDENTICAL**（0/717,093 float 差异）；`fish_check` PASS；oracle `tools/oracle/tools_gen_fish.mjs` |
| whale（B6） | task-3 | [`whale.md`](whale.md) | 4 件资产（7.31 MiB）；`wrand` xor-shift 修复（5 次喷气 / 26 keys）；`TW_WHALECAM="dist,azDeg,height"` 三值；模型/喷气/尾鳍可见；breach 不腾空留 M2 |
| props（W2） | task-4 | [`props.md`](props.md) | 14 OBJ+MTL、2048² atlas、signs、catalog 重生（29.11 MiB）；`twScan::DIR` 改 `TW_ASSET_DIR`；`prop.frag` 精确 sRGB→linear；扫描实例镜像/刀帽摆放修复；`scanned props loaded: 14` |
| audio（N6/M0） | task-5 | [`audio.md`](audio.md) | 43 ogg + 3 wav = 49 文件 25.11 MiB；本机 MCI 不支持 `setaudio`/`repeat` → Win32 `waveOut` 3 路混音线程（无新库）；`tw_audio::setMuted/setMasterVolume/toggleMute`；`TW_NOAUDIO`；`3/3 layers started`；M 键留 M2 |
| harness（B8） | task-6 | [`harness.md`](harness.md) | `tools/ref_capture/` + `refshots/` 26 JPEG（19.83 MiB）；参考 23 机位 + oldClouds 3 机位；安静基线 **beach RMSE 27.63 / SSIM 0.5997**、**pier 35.11 / 0.4471**；参考噪声地板 ~0.7 RMSE |

## 验收数字（同一 exe：`build/verse/bin/osgVerse_Tidewater.exe`，2026-12-14 19:01:00，2,748,416 B，SHA256 `7caa43bd…`）

- 确定性：beach 960×540 `6FA357B8…F15630`（3 次运行、两版 exe 同 hash）；`TW_SEQ=3` 两次运行逐帧同 hash。
- 资产：`scanned props loaded: 14 meshes`、`whale model: 3469416 B`、`audio: 3/3 layers started (surf, wind, gulls)`；仅剩预期中的 `title overlay missing`（M2 keyart 替代）。
- 鱼：`Fish: 18 species, 62 groups, 1996 individuals`；`fish_check` PASS。
- 对拍：beach 27.63 / 0.5997；pier 35.11 / 0.4471；sunFlare 51.82 / 0.7401（仅确认 lookSun 指向，不作阈值）。

> 数值绑定“同 exe + 同 assets + 同 GPU/驱动”；重建、换资产或换机器后需重拍，不能跨版本混用。完整方法、证据与限制见 6 份报告和 `tools/ref_capture/README.md`。
