# M0 音频：43 ogg + 3 层 WAV 与 audio.inc（Win32 waveOut 小混音）

- 执行：agent `m0-audio`（task-5），2026-12-14
- 范围：TIDEWATER_FIDELITY_PLAN B5 / N6 的 **M0/S 部分**（43 ogg 落盘、3 层 wav 转码、audio.inc 真实打开/播放与日志、master/mute 接口）
- 未做：M3 游戏层；完整 SoundScape / 事件音 / HRTF / 水下低通（留 M2）；M 键按键绑定（baseline/lead 接）
- 改动的文件（仅这些）：
  - `tools/assets/convert_audio.mjs`（新增）
  - `osgverse/applications/tidewater_demo/assets/audio/*`（新增，gitignored）
  - `osgverse/applications/tidewater_demo/audio.inc`（重写实现，保留 update 语义）
  - `tmp/m0/audio*`（日志、探测脚本、截图、本报告）
  - 未改 `main.cpp` / `tunables.inc` / `CMakeLists.txt`，未 git commit

## 0. 结论（TL;DR）

1. `assets/audio/` 从 0 → **49 个文件 / 25.11 MiB**：43 个参考 ogg（5.15 MiB，逐字节等于 `reference/public/audio`）+ `CREDITS.md` + `README.md` + `conversion-manifest.json` + 3 个 PCM WAV（共 19.95 MiB）。
2. 三层映射固定为：`surf.wav <- surf_far.ogg`、`wind.wav <- wind.ogg`、`gulls.wav <- gull.ogg`；PCM s16le / 44.1 kHz / stereo / 原时长（52.00 / 60.00 / 6.57 s），ffmpeg `+bitexact`，重复运行字节一致。
3. **关键发现：本机 Windows MCI `waveaudio` 驱动不支持 `setaudio ... volume`（MCI 261）和 `play ... repeat`（MCI 259）**，只有 open/play/stop/status 可用；旧 `audio.inc` 的“3 层增益 + 循环”在 MCI 上根本无法工作，修好 open 计数后只会“3/3 started 但无声”。经 lead 同意，`audio.inc` 改用 **Win32 `waveOut` 3 路小混音线程**（winmm 已在链接里；不新增库/target，不改 main/tunables）：采样级无缝循环、每层增益、2.5 s 淡入、距离/水下混合、master/mute、`TW_NOAUDIO`，无音频设备时明确日志并降级静音。
4. 构建成功；`shot.ps1 -Out tmp/m0/audio-smoke -Res 960x540` 日志：
   - `audio: 3/3 layers started (surf, wind, gulls)`（第 29 行）
   - `audio: stopped (3 layers closed, 5.08 s rendered to the output device)`（第 96 行，证明设备真的在消费音频）
   - `audio: missing` 计数 = **0**；MCI 错误 = **0**；waveOut 错误 = **0**；steady fps 61.08（未因混音线程掉帧）
5. 负向验证：`TW_NOAUDIO=1` → `0/3 layers started`、无混音线程、不崩；只放 `surf.wav` → `1/3 layers started (surf)`；全部缺失 → `0/3 layers started (none)`；三次均 exit 0、不阻塞启动。

## 1. 资产清单

### 1.1 `assets/audio/` 非 ogg 文件

| 文件 | 字节 | 说明 |
|---|---:|---|
| `surf.wav` | 9,172,844 | 远岸涛声（<- `surf_far.ogg`），52.00 s，8.75 MiB |
| `wind.wav` | 10,584,044 | 海岸风（<- `wind.ogg`），60.00 s，10.09 MiB |
| `gulls.wav` | 1,159,640 | 6 声鸥鸣切片（<- `gull.ogg`），6.57 s，1.11 MiB |
| `CREDITS.md` | 10,394 | 参考项目 CC0 来源/作者清单，原样复制（sha256 与 reference 一致：`1ce3b28a…5207`） |
| `README.md` | 5,050 | 由脚本生成：来源/许可、映射、转码参数、播放实现、为何不用 MCI、重建命令 |
| `conversion-manifest.json` | 11,615 | 源→目标、时长、字节、sha256、基准增益、实际 ffmpeg 命令、44 个复制文件的字节+sha256 |
| 43 个 `*.ogg` | 5,401,350 | `reference/public/audio` 原样复制（含 3 个已转码源文件本身） |
| **合计** | **26,334,543** | **49 files / 25.11 MiB** |

目录被 `assets/.gitignore`（`*`）忽略；`node tools/assets/convert_audio.mjs --check` 可重新校验（见 §2）。

### 1.2 三层 WAV 明细

| audio.inc 层 | 播放文件 | 上游源 | 时长 | 字节 | sha256 | 基准增益 |
|---|---|---|---|---:|---|---:|
| surf | `surf.wav` | `surf_far.ogg` | 52.000 s | 9,172,844 | `515ab85a46bfa14ef39ea2326f44daf3885e2f709bf6ecfd5e12ba9b6570fd62` | 0.78 |
| wind | `wind.wav` | `wind.ogg` | 60.000 s | 10,584,044 | `f5b193e8606ddf7cc36ae2440f709ccfcdf6bb8cc7dece9645ec3b73ad75d1e6` | 0.30 |
| gulls | `gulls.wav` | `gull.ogg` | 6.574 s | 1,159,640 | `f711fa07cec232f44637b840863667e8840e7873bec9604f28e9c3f636ad4b8f` | 0.15 |

`ffprobe` 复核三层均为 `codec_name=pcm_s16le, sample_rate=44100, channels=2, bits_per_sample=16`；源 ogg 时长 52.0065 / 60.0065 / 6.5802 s，WAV 相差 ≤ 6.5 ms（整数帧取整）。

### 1.3 43 个 ogg（原样复制，5.15 MiB；逐文件 sha256 见 manifest）

- bail_click.ogg (13.1 KiB)； big_splash.ogg (31.0 KiB)
- bird_dove.ogg (125.9 KiB)； bird_forest.ogg (155.9 KiB)
- birds_dawn.ogg (369.3 KiB)； boat_engine.ogg (402.2 KiB)
- boat_lap.ogg (286.4 KiB)； boat_rush.ogg (310.7 KiB)
- coins.ogg (15.5 KiB)； crickets.ogg (333.5 KiB)
- emerge.ogg (9.0 KiB)； fish_flop.ogg (24.5 KiB)
- fish_splash.ogg (37.3 KiB)； gull.ogg (54.6 KiB)
- hull_slap.ogg (26.8 KiB)； line_out.ogg (5.7 KiB)
- line_snap.ogg (20.4 KiB)； line_strain.ogg (9.0 KiB)
- palms.ogg (348.7 KiB)； pier_lap.ogg (280.5 KiB)
- plop.ogg (11.0 KiB)； reel_drag.ogg (37.3 KiB)
- reel_wind.ogg (69.0 KiB)； rod_swish.ogg (23.5 KiB)
- splash.ogg (61.6 KiB)； step_grass.ogg (18.8 KiB)
- step_rock.ogg (21.0 KiB)； step_sand.ogg (22.4 KiB)
- step_water.ogg (37.1 KiB)； step_wetsand.ogg (17.2 KiB)
- step_wood.ogg (21.9 KiB)； submerge.ogg (15.6 KiB)
- surf_backwash.ogg (106.3 KiB)； surf_crash.ogg (129.3 KiB)
- surf_far.ogg (356.6 KiB)； surf_wash.ogg (73.5 KiB)
- swim.ogg (28.9 KiB)； tern.ogg (106.2 KiB)
- under_reef.ogg (402.7 KiB)； uw_swim.ogg (36.8 KiB)
- whale_blow.ogg (36.7 KiB)； whale_song.ogg (365.2 KiB)
- wind.ogg (406.2 KiB)

其余 40 个 ogg 当前不被 `audio.inc` 播放，作为 M2 事件音/位置音频素材保留；`CREDITS.md` 说明全部录音来自 Freesound、CC0 1.0。

## 2. 生成与复现：`tools/assets/convert_audio.mjs`

```powershell
node tools/assets/convert_audio.mjs          # 复制 44 个参考文件 + 转码 3 层 + 写 manifest/README（缺/变才重做）
node tools/assets/convert_audio.mjs --check  # 只校验：复制件哈希、WAV 格式/时长、manifest 一致性；不符 exit 1
node tools/assets/convert_audio.mjs --force  # 强制重新复制与转码
```

- 源：`reference/public/audio`（存在性校验；缺则报错提示先抓参考，不静默）。
- ffmpeg：默认 `C:\Program Files\nodejs\ffmpeg.exe`（`FFMPEG` 环境变量可覆盖），本次 `ffmpeg version 6.1.1-essentials_build-www.gyan.dev`；同目录 `ffprobe.exe` 用于读源时长。
- 实际转码命令（manifest 中逐层记录，相对仓库根）：
  ```
  ffmpeg -hide_banner -loglevel error -y -i reference/public/audio/surf_far.ogg -vn -map_metadata -1 \
    -ac 2 -ar 44100 -c:a pcm_s16le -fflags +bitexact -flags:a +bitexact -f wav \
    osgverse/applications/tidewater_demo/assets/audio/surf.wav
  ```
  wind/gull 同理。先写临时文件 → 校验 RIFF/WAVE、PCM、44.1k、2ch、16-bit、与源时长差 ≤ 0.1 s → 再原子改名；失败不留半成品。
- 未额外做裁剪/淡入淡出/滤波：参考的 `CREDITS.md` 说明其成片已在循环点做过裁剪、淡入淡出与等功率交叉淡化，保持原时长即为循环友好。
- `+bitexact` 使重复运行字节一致；脚本按「源/目标 sha256 + WAV 头校验」跳过已是最新的转换。
- 复跑证据：第二次运行输出 `44 already up to date`、三层 `up to date`；`--check` 输出见 `tmp/m0/audio-convert.log`：
  ```
  [audio] check  surf.wav: PCM s16le 44100 Hz 2ch, 52.000 s, 8.75 MiB
  [audio] check  wind.wav: PCM s16le 44100 Hz 2ch, 60.000 s, 10.09 MiB
  [audio] check  gulls.wav: PCM s16le 44100 Hz 2ch, 6.574 s, 1.11 MiB
  [audio] check  manifest matches; README.md present
  [audio] PASS   44 reference files, 3 WAV layers, 19.95 MiB of WAV
  ```
- `CREDITS.md` 哈希与 reference 相同（`1CE3B28A…5207`）；43 个 ogg 的复制以 sha256 校验。

## 3. 关键发现：MCI `setaudio` / `play repeat` 在本机不可用

探测脚本 `tmp/m0/audio-mci-probe.ps1`（P/Invoke `mciSendStringA`，对 `gulls.wav` 实测），完整输出 `tmp/m0/audio-mci-probe.log`：

| MCI 命令 | 结果 |
|---|---|
| `open "...gulls.wav" type waveaudio alias twprobe` | OK（返回 1） |
| `status twprobe mode` / `length` | OK：`stopped` / `6574` |
| `play twprobe` | OK；`status mode` → `playing`；`status position` → 0，随后 `audio-device-probe.log` 中 1.2 s 后为 1200 ms |
| `setaudio twprobe volume to 500` | **ERR 261：驱动程序无法识别指定的命令** |
| `set twprobe volume to 500` | **ERR 259：驱动程序无法识别指定的命令参数** |
| `play twprobe repeat` | **ERR 259：驱动程序无法识别指定的命令参数** |
| `play twprobe from 0` / `pause` / `resume` / `stop` / `close` | OK |

- 错误码：261 = `MCIERR_UNRECOGNIZED_COMMAND`；259 = `MCIERR_UNRECOGNIZED_KEYWORD`（`mmsystem.h`：`MCIERR_BASE(256)+5` / `+3`）。中文系统提示即“驱动程序无法识别指定的命令/参数”。
- 结论：`waveaudio` MCI 驱动**没有逐流音量，也没有循环标志**；旧 `audio.inc` 的 `setGain()` 与 `play ... repeat` 在运行时会全部失败，即便把 open 计数修对，也只是“3/3 started”但无声、不循环、无距离/水下混合。原 `mci()` 仅在传入输出缓冲时才打印错误，恰好把这两类失败静默吞掉了。
- 设备探测 `tmp/m0/audio-device-probe.ps1` / `.log`：`waveOut devices: 5`、`waveOutOpen(WAVE_MAPPER) OK`、MCI 播放 1.2 s 后 `status position = 1200`（说明机器有可用输出设备，MCI 的 `play` 本身能出声，缺的只是音量和循环）。
- 处理：**经 lead 同意**（“同意改 Win32 waveOut 小混音线程…符合决策记录”），`audio.inc` 改用 `waveOut`（同属 winmm；`CMakeLists.txt` 已链接 `winmm`），不新增库/target，不改 main/tunables。MCI 探测脚本与日志保留作为证据；`audio.inc` 不再调用 MCI。

## 4. `audio.inc` 改动（472 insertions / 46 deletions）

### 4.1 三层映射（写实在注释、`Layer` 结构、日志里）

```
audio.inc 层  播放文件    上游源        基准增益   role
surf          surf.wav    surf_far.ogg  0.78      远岸涛声（loop，最响）
wind          wind.wav    wind.ogg      0.30      海岸风（loop，压在 surf 下）
gulls         gulls.wav   gull.ogg      0.15      6 声鸥鸣切片（采样级循环）
```

旧注释声称“与参考同样的三个文件、原样复制到 assets/audio”不实（文件名与格式都不一致）；已改为记录真实映射与转码脚本。`alias`（twsurf/twwind/twbird）保留作历史/日志命名。

### 4.2 `init()`：只有真正可播才算 opened/started

- `TW_NOAUDIO=1`（非空且非 `0`）：直接 `audio: disabled by TW_NOAUDIO (0/3 layers started)`，不加载、不开设备。
- 日志 `audio: backend Win32 waveOut mixer (2 ch, 44100 Hz, s16, 4 x 1024 frames); MCI waveaudio has no per-stream volume or repeat on this driver`。
- 每层：读取并校验 WAV（RIFF/WAVE、PCM、44.1 kHz、2ch、16-bit）；**成功加载才 `L.open=true`、`g_openCount++`**，日志 `audio: layer surf loaded (surf.wav <- surf_far.ogg, 52.00 s)`。
- 缺文件：`audio: layer wind unavailable: file not found (<path>); run tools/assets/convert_audio.mjs`；格式坏：`unavailable: <原因>`；旧日志里的 `audio: missing` 字样已移除（`audio: missing` 计数 0）。
- 所有文件加载完成且 **waveOut 打开、缓冲排入、混音线程创建成功** 后，才 `g_started=true`，并打印 `audio: 3/3 layers started (surf, wind, gulls)`（实际打开数/层名；部分缺失如 `1/3 layers started (surf)`；全缺 `0/3 layers started (none)`）。
- 无设备/`waveOutOpen` 失败：`audio: waveOut open failed (no output device?): <错误文本> (code N)` → 关闭已准备资源、`0/3 layers started (waveOut unavailable)`；不崩、不阻塞启动（没有等待循环）。`CreateEvent`/`PrepareHeader`/`Write`/`CreateThread` 失败同样走清理并降级 0/3。

### 4.3 混音线程（纯 winmm，无新依赖）

- 格式：PCM s16le、44.1 kHz、2ch；4 × 1024 帧（约 23 ms/缓冲，约 93 ms 环）；`waveOutOpen(..., CALLBACK_EVENT)`，缓冲区完成时事件唤醒。
- 每路 PCM 独立游标，**到末尾按采样点回绕**（surf 52 s / wind 60 s / gulls 6.57 s 均无缝循环；gulls 循环频率较高属 M0 近似）。
- `fillBuffer()` 把三路 `sample * gain` 逐采样相加（float 累加、四舍五入、硬限幅到 int16；实测峰值余量很大，见 §5.3，不会削波），每层增益在单个缓冲内从上次值线性 ramp 到新目标（避免 4 Hz 更新的台阶声）。
- 增益仍由原 `update()` 计算：离水高度/水下系数、`sin(clock*0.37)` 涌浪、2.5 s 淡入、4 Hz 节流，全部保持原语义；仅把末尾 `setGain` 从“MCI setaudio”换成写 `Layer::gain`。
- 主线程只写 `Layer::gain`（`volatile float`，对齐 32 位）；混音线程只读 gain、独占 `pcm/pos/ramp`；`pcm` 在启动线程前填充、`shutdown` 先 join 再释放，无锁、无生命周期竞争。

### 4.4 master / mute 接口（供 M 键，未改 main/tunables）

```cpp
namespace tw_audio {
    inline void setMasterVolume(float volume); // 0..1，立即在下一次 update 生效
    inline float masterVolume();
    inline void setMuted(bool muted);
    inline bool isMuted();
    inline bool toggleMute();                  // 返回新的 muted 状态
    inline void setMaster(float volume, bool muted);
}
```

- 实现：`update()` 在 4 Hz 推送时写 `setGain(i, g_muted ? 0.0f : L.current * g_master)`；mute/volume 直接在输出端相乘，不等逐层平滑（下一次 update，约 1 帧内生效；混音线程 23 ms ramp），取消静音后 `L.current` 仍保留，平滑恢复。
- `setMuted/setMasterVolume/toggleMute` 会重置 `g_lastGainSet` 强制下一帧推送；在 `init()` 之前设置也保留（init 不重置 g_master/g_muted）。
- 建议 M 键接法（示例，未落地）：`if (key == 'm') tw_audio::toggleMute();`；设置面板音量用 `tw_audio::setMasterVolume(v)`。接入后请实际听测一次静音/恢复与音量。
- `TW_NOAUDIO=1` 可用于 A/B 与自动测试。

### 4.5 `shutdown()` 与退出

- `tidewater_main.cpp` **已有** `tw_audio::shutdown();`（当前行 3577，紧邻 `twPlayer::shutdown()`；init 在 2456，update 在 3400）——无需改 main。
- `shutdown()`：先 `waveOutGetPosition` 记录已播秒数 → 停线程（事件唤醒 + 2 s 超时）→ `waveOutReset` → `waveOutUnprepareHeader` → `waveOutClose` → 关事件 → 释放 PCM；日志 `audio: stopped (3 layers closed, 5.08 s rendered to the output device)`（单层为 `1 layer closed`；0 层不打印）。
- 运行中的 `waveOutWrite` 失败：日志 `audio: waveOutWrite failed: ...`、停线程，不崩。

## 5. 构建与验证

### 5.1 构建

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
...
osgVerse_Tidewater.vcxproj -> D:\BaiduSyncdisk\wmj_work\XJ\OSG\build\verse\bin\osgVerse_Tidewater.exe
BUILD OK  exe=2746880  2026/12/14 18:56:16  ...\build\verse\bin\osgVerse_Tidewater.exe
```

- 唯一编译警告是既有的 `cl : warning D9002: 忽略未知选项“-ffp-contract=off”`（CMake 给 MSVC 传了 GCC 选项，非本次引入）。
- 首两次链接遇到 `LNK1104 无法打开 osgVerse_Tidewater.exe`：当时其他 agent 的 Tidewater 进程正在运行占用 exe；等进程退出后重试即成功，**与代码无关**。之后别的包又把 exe 重建为 18:56:57 的 2,748,416 B（含本 audio.inc，因为工作树已更新）；本报告的运行日志来自 18:56:16 的构建（之后的负向测试日志与 18:56:57 构建行为一致）。
- 未改 `CMakeLists.txt`；`winmm` 原已链接（`TARGET_LINK_LIBRARIES(... winmm ...)`），waveOut 符号可用。

### 5.2 正常冒烟（`shot.ps1 -Out tmp/m0/audio-smoke -Res 960x540`）

命令：`powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/audio-smoke -Res 960x540`
日志：`tmp/m0/audio-smoke.log`，副本 **`tmp/m0/audio.log`**；截图 `tmp/m0/audio-smoke.png`。

```
25: [Tidewater] audio: backend Win32 waveOut mixer (2 ch, 44100 Hz, s16, 4 x 1024 frames); MCI waveaudio has no per-stream volume or repeat on this driver
26: [Tidewater] audio: layer surf loaded (surf.wav <- surf_far.ogg, 52.00 s)
27: [Tidewater] audio: layer wind loaded (wind.wav <- wind.ogg, 60.00 s)
28: [Tidewater] audio: layer gulls loaded (gulls.wav <- gull.ogg, 6.57 s)
29: [Tidewater] audio: 3/3 layers started (surf, wind, gulls)
...
94: [Tidewater] final fps 59.2839  (138 frames in 2.59631 s = 53.1524 fps including the warm-up frames)
95: [Tidewater] steady fps (frame 120+) = 61.0782
96: [Tidewater] audio: stopped (3 layers closed, 5.08 s rendered to the output device)
```

日志断言：`audio: missing` = 0；`MCI ... failed` = 0；`waveOut ... failed` / `waveOutWrite failed` = 0；`unavailable` = 0；`layers started` = 1（3/3）。`5.08 s rendered` > 帧循环 2.60 s，因为音频在 init（场景搭建约 2.5 s）时即开始向设备供流；这是设备真实消费音频的客观证据。steady fps 61.08，混音线程无可见开销（另一轮并发跑图时曾测到 37–42 fps，是其他 agent 同时占 GPU 所致；TW_NOAUDIO 与正常轮次交替也能到 60+）。

### 5.3 音频内容（`ffmpeg -af volumedetect`）

| 文件 | mean_volume | max_volume | 乘基准增益后近似 mean |
|---|---:|---:|---:|
| surf.wav | -25.0 dB | -10.4 dB | ≈ -27.2 dB |
| wind.wav | -25.9 dB | -9.4 dB | ≈ -36.4 dB |
| gulls.wav | -18.4 dB | -3.7 dB | ≈ -34.9 dB |

- 非静音、非削波；按 0.78 / 0.30 / 0.15 混合后 surf 明显主导、wind 次之、gulls 为细节，符合原设计“surf 最响、wind 在其下、gulls 只在安静时注意到”。
- 峰值余量充足（估算最坏叠加也远低于 0 dBFS），硬限幅实际不会触发；未加 limiter（MCI 也没有；参考的 limiter 属完整 SoundScape，留 M2）。

### 5.4 负向验证（均 exit 0，不崩、不阻塞启动）

| 场景 | 构造 | 音频日志 | 日志 |
|---|---|---|---|
| `TW_NOAUDIO=1` | `shot.ps1 ... -ExtraEnv 'TW_NOAUDIO=1'` | 第 25 行 `audio: disabled by TW_NOAUDIO (0/3 layers started)`；无 backend/load/stop 行；fps 60.6 | `tmp/m0/audio-noaudio.log` |
| 只缺 2 层 | `tmp/m0/audio-missing-stage.ps1`：junction 其他资产目录 + `audio/` 只硬链 `surf.wav` | `layer surf loaded`；wind/gulls `unavailable: file not found (...)`；`1/3 layers started (surf)`；`stopped (1 layer closed, 5.17 s rendered...)` | `tmp/m0/audio-missing.log` |
| 三层全缺 | 同上，再删 `stage/audio/surf.wav` | 三层 `unavailable: file not found`；`0/3 layers started (none)`；未打开设备、无 stop 行 | `tmp/m0/audio-missing-none.log` |
| 无输出设备 | 无法在本机真实拔设备；代码路径：`waveOutOpen` 失败 → `stopPlayback()` → `0/3 layers started (waveOut unavailable)`，不创建线程/不等待 | —（未实机注入；逻辑审阅 + `waveOut open failed` 日志分支） | — |

> 负向测试后已移除 `tmp/m0/stage` 的 junction；`audio-missing*.bmp_0.bmp` 保留作截图证据。`audio-missing-stage.ps1` 可重跑（自动重建 stage；当前脚本只建 surf 半缺场景；全缺为删 `surf.wav` 后直接跑 exe）。

## 6. 未完成 / 留给后续

1. **完整 SoundScape（M2，L）**：40 个未播 ogg（脚步 5 表面、水花、入水/出水、引擎、船壳、鲸歌/喷气、鸥/燕鸥、夜虫等）、逐浪事件触发、位置/HRTF、水下低通两级、limiter/总线、鸥声变调多声部。当前只有 surf/wind/gulls 三层且 gulls 是 6.57 s 切片循环。
2. **M 键/音量 UI（另一包）**：API 已就绪（§4.4），但本包未接按键、未做 `setMuted/toggleMute/setMasterVolume` 的运行时端到端测试；接入后请听测静音、恢复、音量与水下切换。`TW_NOAUDIO=1` 已测。
3. **人工听测**：本机无环回采集工具，未做“人耳+频谱”确认；客观证据为：5 个 waveOut 设备、`waveOutOpen` 成功、`5.08 s rendered to the output device`、volumedetect 非静音。建议 lead 跑一次默认启动听 5–10 s，重点听：surf 是否主导、gulls 循环是否自然（6.57 s 重复）、水下是否只剩低闷 surf/wind（当前仅降增益，无低通）。
4. **`assets/MANIFEST.md` 音频段已过期**（不在我的写范围，建议 lead 更新）：它写 “`audio/` — 14 files, 6.5 MiB”，列 3 wav + CREDITS + 10 个 ogg；实际是 49 files / 25.11 MiB（43 ogg + 3 wav + CREDITS + README + manifest），wav 大小/数量也对不上（wav 合计 19.95 MiB，44.1 kHz stereo s16；manifest 的旧估计应是低采样/单声道）。`README.md` 与 `conversion-manifest.json` 是当前准确清单。
5. **`CMakeLists.txt` 注释**仍写 “the ambience (MCI wave mapper)”，实际已是 waveOut；不影响构建，可顺手改（不在我写范围）。
6. `audio.inc` 的 `alias` 字段保留仅为历史/命名；若后续彻底清理可删。
7. 未 git commit（按指示）；`assets/audio` 被 gitignore，fresh clone 需跑 `node tools/assets/convert_audio.mjs`（`--check` 可作验收门）。

## 7. 证据文件索引（`tmp/m0/`）

| 文件 | 内容 |
|---|---|
| `audio.log` | 正常冒烟完整日志（= `audio-smoke.log`，7957 B） |
| `audio-smoke.log` / `audio-smoke.png` | 正常冒烟日志 / 960x540 截图 |
| `audio-convert.log` | `convert_audio.mjs --check` 输出（PASS） |
| `audio-noaudio.log` / `.png` | `TW_NOAUDIO=1` 日志 / 截图 |
| `audio-missing.log` | 半缺（1/3）日志 |
| `audio-missing-none.log` | 全缺（0/3）日志 |
| `audio-missing-stage.ps1` | 半缺 stage 构造 + 运行脚本（可重跑） |
| `audio-mci-probe.ps1` / `.log` | MCI waveaudio 命令探测（setaudio 261、repeat 259） |
| `audio-device-probe.ps1` / `.log` | waveOut 设备数 / waveOutOpen / MCI 播放进度 |
| `audio.md` | 本报告 |

相关源文件：`tools/assets/convert_audio.mjs`、`osgverse/applications/tidewater_demo/audio.inc`、`osgverse/applications/tidewater_demo/assets/audio/{README.md,conversion-manifest.json,CREDITS.md,*.ogg,*.wav}`。
