# M2 N7 — App shell: keyart start, HUD, F1 controls, photo mode, Audio tab

Status: **done / evidence captured** (M2 N7). No commit made. Working tree also contains the
parallel M2 agents' changes (night, player/boat, audio, fish, life); the shell work is the files
listed in §1 and the shell sections of `tidewater_main.cpp`.

Final builds used for evidence:

| exe | time | sha256 (16) | used for |
|---|---|---|---|
| `build/verse/bin/osgVerse_Tidewater.exe` | 22:59:53 | `D3DF1663` | first parity + first screenshots (superseded) |
| same | 23:08:24 | `7D42D345` | `shot-*-2560` screenshots, `final2-*` parity, `final-perf-*` (2560 fps) |
| same | 23:12:29 | `574EE77F` | final: interactive keys/click, desktop captures, `final3-*` parity, `panel_tab*` |

`574EE77F` vs `7D42D345` is one harness-only change: `TW_PANELACT` now releases mouse capture after
a scripted slider drag (`tunables.inc:1099`, otherwise a stray WM_MOUSEMOVE kept dragging the last
scripted slider and reset Master volume to 0). No visual/render code differs between the two.
The exe was not rebuilt between each run pair below (hash checked before/after; see logs).

## 1. Files changed

| file | role |
|---|---|
| `osgverse/applications/tidewater_demo/shell.inc` (new, ~1650 lines) | the shell: keyart start overlay, HUD, F1 controls sheet, photo hint, "Building world…" splash, per-pixel-alpha layered overlay window, key entry point, audio-tab glue, composite evidence dump |
| `.../panel.inc` | 9th tab `Audio` (+ speaker icon, `panel.inc:120-123`, `:328`), footer `H 隐藏 · F1 控制 · P 拍照` (`:874-878`) |
| `.../tunables.inc` | `masterVolume`/`muted` values + `TW_MASTER`/`TW_MUTE` (`:214-219`, `:397`), Audio tab rows (`:851-866`), `cbAudioSync` hook called from `apply()` (`:322`, `:1262`), `hide()` for photo mode (`:1137`), panel hidden at startup when `TW_PANEL` not set (`:988`), `TW_PANELACT` capture release (`:1099`) |
| `.../tidewater_main.cpp` | shell hook points only: forward decls (`:187-193`), `tw_shell::onKey` first in `TimeScaleHandler::handle` (`:219`), `#include "shell.inc"` after `local_lights.inc` (`:2466`), `TW_SHELL_LOG` unbuffered stdout (`:2946`), `twTick` → `splashStatus` (`:2955`), `splashStart` before generation (`:2990`), `tw_shell::init(wantShot)` after the panel block (`:4343`), `tw_shell::frame(frame)` after `tw_tune::apply()` (`:4461`), player-update gate `&& !tw_shell::startVisible()` (`:4479`), `tw_shell::dumpShot` at frame `seqLastFrame+1` (`:4796`), `tw_shell::shutdown()` (`:4809`). No player/boat/camera/fish/audio/lighting logic was edited here. |
| `tools/assets/ui_keyart.mjs` (new) | reproducible copy of `reference/public/ui/keyart.jpg` + `keyart-720.jpg` → `osgverse/applications/tidewater_demo/assets/ui/`; `--check` / `--force`; JPEG SOF dims + sha256; writes `assets/ui/manifest.json` |
| `osgverse/applications/tidewater_demo/assets/ui/*` (gitignored) | `keyart.jpg` 2560×1440 / 630,621 B / sha256 `98b2446b…dec6a`; `keyart-720.jpg` 1280×720 / 161,268 B / sha256 `51d0c22f…3b1c1`; `manifest.json` |
| `tmp/m2/shell/*` (gitignored) | evidence images/logs + the three tmp-only test helpers (`interactive_test.ps1`, `desktop_capture.ps1`, `diffbmp.cjs`) |

`node tools/assets/ui_keyart.mjs` → copied 2, `--check` → `2 files match the reference`.
`assets/.gitignore` keeps only `.gitignore` + `MANIFEST.md`; **MANIFEST.md was not edited** (outside
this task's allowed file list) — add a `ui/` row there when the lead updates the manifest.

## 2. What the shell does

### 2.1 Keyart start overlay (`shell.inc:794 paintStart`, `:490 drawKeyart`, `:518 drawKeyartScrim`)
- After the splash handoff the full-client overlay is the reference keyart, cover-cropped with
  object-position 60% 50%, the loader scrims (bottom / left / side vignette) and the title block:
  wave emblem, `AN ISLAND FISHING GAME` kicker, `TIDEWATER` (letter-spaced), two-line Chinese
  subtitle, aqua `Click / Enter / Space to start` pill, key-hint bar
  `WASD 移动 · 鼠标 视角 · E 交互 · H 设置 · F1 全部控制`, version `TIDEWATER · M2 · v0.9`, `F1 控制表`.
  (Subtitle avoids the reference's fishing/trade promise: the M3 game layer is out of scope.)
- Start is dismissed by click anywhere on the overlay, `Enter` or `Space`; the log reads
  `shell: start hidden (Enter|Space|click); game input enabled`. `H` is blocked while start is up
  (logged); `F1`/`?` opens the controls sheet over the keyart; closing it returns to start.
- While start is visible the player update is gated (`tidewater_main.cpp:4479`), so WASD/mouse/jump/
  E/V cannot move the walker behind the keyart; the world keeps animating. After start the next
  frame runs the walker normally (no input eaten).
- The keyart + scrims are rendered once per size into a cached bitmap (`startBg`), so F1-over-start
  (repaint) and window moves are fast (~100–250 ms full-window) instead of re-scaling the keyart.
- `TW_START=0` skips start (straight to HUD/scene); `TW_START=1` forces it in shot mode; default
  interactive = shown.

### 2.2 HUD (`shell.inc:725 paintHud`; card 326×122 at 16,16, its own small layered window)
- `TIDEWATER` brand, clock (`16:12` from `g_v.timeOfDay`, `暂停` in sun colour when `advance==false`),
  FPS (`g_fps`) with level colour (aqua ≥50 / sun ≥30 / coral below; `--` before first sample),
  `CPU x ms` (`g_cpuMs`), mode (`● 行走`), muted marker (`静音` when `tw_audio::isMuted()`), key hints
  `H 设置 · F1 控制 · P 拍照`.
- Mode (`shell.inc:590 modeName`): `环绕相机` (TW_DEBUG_CAM), `相机` (no walker), `自由相机`
  (`g_s.freeCam`), `驾驶` (`g_s.mode==3` — N8 boat/helm), `甲板` (`g_s.mode==2` — N8 deck),
  `驾驶` fallback for `twBoat::g_b.keysDrive&&driven` (TW_BOAT_DRIVE=1), `游泳` (`mode==1`), else `行走`.
  This is the single place to extend when another player mode appears.
- HUD is a **click-through** layered window (`WS_EX_TRANSPARENT`); it cannot intercept input or
  block the panel. Repaint at 5 Hz, 3.1–6.5 ms per repaint (avg 3.2–3.9 ms at 2560×1267, measured by
  `TW_SHELL_LOG`); the window is 326×122 so the periodic `UpdateLayeredWindow` is tiny.
- Hidden while start/help/photo is up. `TW_HUD=0` disables; `TW_HUD=1` forces in shot mode.

### 2.3 Controls sheet (`shell.inc:908 paintHelp`, rows `:866-905`)
- Reference `tw-help tw-glass` look: dark veil, 960×464 centred card, `Controls` + subtitle, close X
  (click X or outside the card closes; hover state), three columns with keycaps + hairline rows:
  MOVE (WASD / Mouse / Shift / Space / C / F), INTERACT (E / V / L / T / M / +/- / 0), INTERFACE
  (H / P / F1 ? / Esc). Footer: `TIDEWATER · walk the beach…` + `F1 / Esc closes`.
- `F1` or `?` toggles; it also works before start (card over keyart); `Esc` closes; while photo mode
  is on it is ignored (reference hides help in photo mode). `H` closes help then opens the panel.
- Opening help hides the HUD (cleaner over the dimmed scene); the settings panel stays where it was
  (it is behind the full-window overlay and unreachable while the sheet is up).

### 2.4 Photo mode (`shell.inc:782 paintPhoto`, `setPhoto` `:635`)
- `P` enters: hides HUD, help, and the settings panel (`tw_tune::hide()`); the only UI left is the
  bottom-centre pill `P  Exit photo mode` (200×40 window at client bottom-centre, click-through).
- `P` or `Esc` leaves; HUD returns, panel stays hidden. `H`/`F1` are ignored while in photo mode.
- `TW_PHOTO=1` in shot mode captures the pill-only state.

### 2.5 Audio tab + footer (`panel.inc`, `tunables.inc`, `shell.inc:69 syncAudioUi`)
- 9th tab `Audio` (speaker icon; tab strip auto-fits 9 with the existing formula) with `Mixer`
  folder: `Master volume` 0..1 slider (`%` readout), `Mute (M)` toggle, live `Mixer master` /
  `Mixer mute` info rows read from `tw_audio::masterVolume()/isMuted()`, and Chinese notes.
- Two-way sync per frame: `apply()` calls `cbAudioSync` → `tw_tune::syncAudioUi`; panel edits push
  `tw_audio::setMasterVolume/setMuted` (logged `audio: master = … (settings panel slider)` /
  `audio: mute = … (settings panel toggle)`), and M-key changes pull back into `g_v`
  (`audio: mute = … (M key, panel synced)`). M still goes through `twAudioToggleMute`. Reset uses
  the captured `g_defaults` (1.0 / false). `TW_MASTER`, `TW_MUTE` seed the rows.
- Footer replaced with `H 隐藏 · F1 控制 · P 拍照` (reference UI.js:2106).
- Fixed a pre-existing panel bug found while testing: the panel child is created `WS_VISIBLE` and
  was never hidden when `TW_PANEL` was unset, so it sat over the game from launch and the first H
  logged "hidden"; now `ShowWindow(..., wantShow ? SW_SHOWNOACTIVATE : SW_HIDE)` (`tunables.inc:988`).

### 2.6 Loader / splash (`shell.inc:1041 paintSplash`, `:1135 splashStart`, `:1187 splashStatus`)
- Interactive only: a borderless full-screen topmost click-through layered window with keyart +
  scrims, `AN ISLAND FISHING GAME` / `TIDEWATER` / tagline, `Building world…` + stage text +
  percentage + progress bar + note, shown **before** the GL window exists (the ~3–5 s world build),
  updated from the five `twTick` stages.
- The splash is destroyed only after the overlay's first frame has been painted behind it
  (`init` tail), so there is no black gap between loader and start/HUD.
- Skipped for `--shot`, `--bake-assets`, `TW_SHELL=0`, `TW_START=0`, `TW_SPLASH=0`, `TW_PANELSHOT`.
- Title is `Tidewater Loader`, **not** `Tidewater`: `FindWindowA(0,"Tidewater")` is how the panel
  and overlay find the game window; a second "Tidewater" title made the first version attach the
  overlay to the splash (destroyed with it) — fixed.
- Startup cost: no splash `4.88–4.94 s`; with splash `6.35–7.43 s` (keyart cache paint 0.85–1.02 s
  at 2560×1440 + two throttled stage repaints ~0.17–0.21 s each; the last two stages are <650 ms
  apart and are skipped). The first overlay paint (0.39–0.43 s at 1600×900, 0.77 s at 2560×1267) is
  also paid behind the splash. Recorded trade-off for the keyart loader.

### 2.7 Window / input / test hooks
- Overlay: owned `WS_POPUP` of the game window, `WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW`
  (no `WS_EX_TOPMOST`, so it stays above the game but never floats over other apps; no taskbar
  button; never steals focus). Position/size follow `GetClientRect/ClientToScreen` every frame;
  start/help own the client rect, HUD is the 326×122 card at 16,16, photo is the 200×40 pill at the
  bottom centre. `WS_EX_TRANSPARENT` is on for HUD/photo (click-through), off for start/help so
  clicks reach `overlayProc` (start click, help close X / click-outside, hover).
- Rendering: 32bpp DIB, GDI+ ARGB draw → premultiply in place → `UpdateLayeredWindow(ULW_ALPHA)`;
  verified on the real desktop (`desktop-start.png`, `desktop-hud.png`: DWM-composited
  `CopyFromScreen` captures, not composites).
- Keys: `TimeScaleHandler` calls `tw_shell::onKey(k)` before its own H/T/M/L/+/-/0 branches
  (`tidewater_main.cpp:219`), so every key is seen through the real OSG event path:
  `P` photo, `F1`/`?` controls, `Esc` close help / exit photo / no-op on start, `Enter`/`Space`
  start, `H` blocked on start/photo (and closes help before toggling the panel). Space still jumps
  in game (onKey returns false when start is not up).
- Test hooks: `TW_SHELL=0` (off), `TW_SHELL_SHOT=1` (allow shell in `--shot`), `TW_START=1/0`,
  `TW_HUD=1/0`, `TW_F1=1`, `TW_PHOTO=1`, `TW_SPLASH=0`, `TW_SHELL_LOG=1` (HUD/fps/overlay-paint log,
  unbuffered stdout for the interactive harness), `TW_SHELL_DUMP_OVERLAY=1` (also save the bare
  overlay PNG), `TW_MASTER`/`TW_MUTE`.
- Evidence dump: in a shell-enabled `--shot` run, frame `seqLastFrame+1` composites the overlay
  buffer over the GL still into `<prefix>.shell.png` and logs
  `shell: composite saved … (scene 2560x1267 + overlay … at x,y; start/help/photo/hud)`.
  The GL still itself is never modified.
- Default `--shot` (no `TW_SHELL_SHOT`/`TW_START`/`TW_F1`/`TW_PHOTO`/`TW_HUD`): `init` returns
  before creating any window; `splashStart` returns because `--shot` is in argv; `frame`/`dumpShot`
  are no-ops. Log: `shell: off in shot mode (…)` + `shell: dump skipped (overlay not active)`.

## 3. Acceptance evidence (all in `tmp/m2/shell/`)

### 3.1 `--shot` parity — shell does not touch the frame (final exe `574EE77F`, 23:12:29)
`node tmp/m2/shell/diffbmp.cjs A B` compares every byte of the 32-bit BMP stills.

| comparison | result |
|---|---|
| `final3-960-default.bmp_0.bmp` vs `final3-960-off.bmp_0.bmp` (TW_SHELL=0) | **IDENTICAL** meanAbs 0.00000, diffPx 0/518400 |
| `final3-960-default.bmp_0.bmp` vs pre-change `base960.bmp_0.bmp` (22:17, exe 22:12:29) | **IDENTICAL** 0/518400 |
| `final3-2560-default.bmp_0.bmp` vs `tmp/final/beach.bmp_0.bmp` | **IDENTICAL** meanAbs 0.00000, diffPx 0/3,243,520 |

`final3-960-default.log`: `shell: off in shot mode`, `shell: dump skipped (overlay not active)`,
`final fps 47.36` (122 frames in 2.84 s), `steady fps 51.83`; `final3-2560-default.log`: same shell
lines, 2560×1267, `final fps 45.90` (122 frames in 2.97 s), `steady fps 39.59`; the exe hash was
identical before and after all three runs. Earlier identical results were also obtained on
`7D42D345` (`final2-*`: 960 default/off vs base960 and 2560 vs `tmp/final/beach`) and on
`D3DF1663` (`final-*`, incl. `final-2560-default` 49.2 fps). Other agents' scene changes are
already in these builds; the parity holds against the pre-shell baseline and `tmp/final/beach`.

### 3.2 Shell screenshots (2560×1267; `TW_SHELL_SHOT=1`, exe `7D42D345` 23:08:24)
The `.shell.png` files are the overlay buffer composited over the GL still exactly as the layered
window presents it; `desktop-*.png` are real DWM screenshots (exe `574EE77F`).

| screen | command (tools/shot.ps1) | composite | desktop capture |
|---|---|---|---|
| start (keyart) | `-Out tmp/m2/shell/shot-start-2560 -Res 2560x1267 -View beach -ExtraEnv "TW_SHELL_SHOT=1;TW_START=1;TW_SHELL_LOG=1"` | `shot-start-2560.shell.png` (3.28 MB) | `desktop-start.png` 1600×900 |
| HUD | `-Out tmp/m2/shell/shot-hud-2560 -Res 2560x1267 -ExtraEnv "TW_SHELL_SHOT=1;TW_HUD=1;TW_WALKER=1;TW_SHELL_LOG=1"` | `shot-hud-2560.shell.png` (5.39 MB, overlay 326×122 at 16,16; mode 行走, 47 fps, 16:12 暂停) | `desktop-hud.png` 1600×900 (49 fps) |
| F1 controls | `-Out tmp/m2/shell/shot-f1-2560 -Res 2560x1267 -View beach -ExtraEnv "TW_SHELL_SHOT=1;TW_F1=1;TW_SHELL_LOG=1"` | `shot-f1-2560.shell.png` (2.43 MB) | — |
| photo mode | `-Out tmp/m2/shell/shot-photo-2560 -Res 2560x1267 -View beach -ExtraEnv "TW_SHELL_SHOT=1;TW_PHOTO=1;TW_SHELL_LOG=1"` | `shot-photo-2560.shell.png` (4.65 MB, overlay 200×40 at 1180,1171) | — |
| Audio tab | `TW_PANELSHOT=<abs>/tmp/m2/shell/panel TW_PANELSHOT_EXIT=1 TW_TAB=8 TW_SHELL=0` (direct exe, no `--shot`) | `panel_tab8.png` 474×760 (9 tabs, Audio active); `panel_tab0.png` shows the new footer; full set `panel_tab0..8.png`, `panel_hover.png`, `panel_active.png` | — |

Paint timings from the shot logs: start 766 ms (2560×1267, one-time keyart cache + text; behind
splash in interactive), F1 173 ms (2560) / 105–255 ms (1600), photo 1.9–4.6 ms, HUD 3.1–6.5 ms per
5 Hz repaint. `steady fps` in these logs only covers frames 120–121 (the dump frame repaints +
composites + saves two PNGs), so it is not a steady-state metric; the full-scene loop is
3.22–3.27 s for 122 frames vs 3.00 s default, i.e. the dump + overlay add ≈0.2–0.27 s in a
shell-enabled shot run (never in a default shot).

### 3.3 Real interactive runs (exe `574EE77F` 23:12:29; `-Res 1600x900`, `TW_SHELL_LOG=1`)
Launched by `tmp/m2/shell/interactive_test.ps1`: real `WM_KEYDOWN/UP` (with scan codes, so OSG's
`adaptKey` maps them exactly like the keyboard) are posted to the game window, `WM_LBUTTONDOWN` to
the overlay for the click test, and `WM_CLOSE` ends the run so the app prints its final fps.
(`WScript.SendKeys`/SendInput did not reach the OSG window in this non-interactive harness session,
so the harness posts the same messages the keyboard/mouse would; all handling below is the real
window-proc → OSG event queue → TimeScaleHandler/shell path.)

`final-interactive-keys.log` (start → Enter → F1 → F1 → P → P → H → M → M; `TW_TAB=8`;
`TW_PANELACT=40:131:0.35;60:132:-1` via `TW_PANELACT_PIPE`):
```
shell: start overlay visible (keyart, Enter/Space/click to start)
start-up 6.40465 s (assets + generated content)
shell: start hidden (Enter); game input enabled
panel action @frame 40: item 131 'Master volume' pos 0.35
audio: master = 0.35 (settings panel slider)
panel action @frame 60: item 132 'Mute (M)' pos -1
audio: mute = on (settings panel toggle)
shell: controls shown (F1) / shell: controls hidden (F1)
shell: photo mode on (P) -- HUD, panel and hints hidden; P or Esc exits
shell: photo mode off (P)
settings panel shown (H key)
M key: audio unmuted (master 0.35)   -> audio: mute = off (M key, panel synced)
M key: audio muted (master 0.35)     -> audio: mute = on  (M key, panel synced)
final fps 47.6782  (475 frames in 10.7649 s = 44.125 fps); steady fps (frame 120+) = 47.4905
```
Stage lines in the same log: splash paint 0.85 s / 0.17 s / 0.17 s; start overlay paint 0.40 s;
help paint 0.13 s; photo overlay 1.5 ms; splash hidden before `start-up`.

`final-interactive-click.log`: `shell: start hidden (click); game input enabled` → F1 shown/hidden,
`final fps 45.5` (156 frames in 3.88 s). Confirms the overlay window proc (start click, help close X,
hover) is wired — the earlier run failed because the splash had registered the shared window class
with `DefWindowProc`; fixed at `shell.inc:131` (`overlayProc` forward-declared, splash registers it).

`final-perf-shell2.log` / `final-perf-off2.log` (interactive 2560×1267, `TW_START=0`, 9 s hold,
exe `7D42D345`, consecutive pair):
| run | frames / time | final fps | steady fps (frame 120+) | HUD paint |
|---|---|---|---|---|
| shell on (HUD only) | 468 / 10.264 s | 45.60 | 47.88 | avg 3.4 ms × ~10 per 2 s (5 Hz) |
| `TW_SHELL=0` | 473 / 10.262 s | 46.09 | 47.94 | — |

Δ ≈ 0.1–1.1 % (run-to-run noise; another M2 agent's demo overlapped the first attempt, which is why
the pair was repeated) → the 2D shell does not collapse 2560 fps. The HUD's 3.4 ms every 200 ms is
≈0.4 % of a 16.7 ms frame.

### 3.4 What the screenshots show
- `shot-start-2560.shell.png` / `desktop-start.png`: keyart full-bleed, dark bottom/left/side
  vignette, emblem, kicker, TIDEWATER, Chinese subtitle, aqua CTA, keys bar, version, `F1 控制表`.
  No corner wedges (a GDI+ `PathGradientBrush` radial vignette produced hard wedge artifacts; it is
  replaced by smooth horizontal/vertical ramps, `shell.inc:518`).
- `shot-hud-2560.shell.png` / `desktop-hud.png`: rounded dark-glass card with alpha floating over
  the live scene (no dark rectangle around it) — 47/49 fps, CPU ms, 行走, 暂停 16:12, key hints.
- `shot-f1-2560.shell.png`: centred glass card over the dimmed beach; full control list in the
  reference's three columns; `Interact (Board, helm, ashore)` fits (was elided before the copy was
  shortened).
- `shot-photo-2560.shell.png`: bare scene + `P  Exit photo mode` pill bottom-centre, no HUD.
- `panel_tab8.png`: 9-tab strip with active Audio (speaker icon + label), Mixer rows, live values,
  Chinese notes; footer `H 隐藏 · F1 控制 · P 拍照`.

## 4. Key map in this build (F1 sheet text)
`WASD` move · `Mouse` look (click captures) · `Shift` sprint / boat boost · `Space` jump / swim up ·
`C` crouch / dive · `F` free camera · `E` interact (board / helm / ashore) · `V` boat camera ·
`L` flashlight · `T` pause time · `M` mute · `+/-` time flow speed · `0` reset time flow ·
`H` settings panel · `P` photo mode · `F1`/`?` controls sheet · `Esc` close sheet / exit photo /
release mouse. (E/V/F/L/T/M/H/+/-/0 remain handled by player.inc / TimeScaleHandler / local_lights;
shell only adds P/F1/?/Esc/Enter/Space and gates H during start/photo.)

## 5. Known limitations / follow-ups
1. **E/F/V before start**: `twPlayer::update` is gated while start is visible, which blocks movement,
   jump and E/V inside the update; but `player.inc`'s `Input::handle` still fires `F` (free camera)
   immediately, and E/V edge actions that run in the handler rather than update would also fire.
   WASD/mouse/jump are blocked and no input is eaten after start. If strict pre-start input isolation
   is wanted, gate `twPlayer::g_in` attach or add a start check in player.inc (m2-player's file).
2. `twPlayer::g_s.prompt` (N8 interaction prompts: "E Board boat", "E Take the helm", …) is not drawn
   by the shell yet. The HUD is a 326×122 card; a bottom-centre prompt needs a second small layered
   window (or a full-window overlay), which would also cost a full-size alpha update per prompt
   change. Recommended follow-up: another 40 px pill window like the photo hint.
3. The start subtitle / F1 copy deliberately omit the reference's fishing/trade/I/R/LMB rows — the
   M3 game layer is not in this milestone; add them when the rod and NPCs land.
4. `assets/ui/*` is gitignored: a fresh checkout/install must run `node tools/assets/ui_keyart.mjs`
   (script logs `keyart unavailable`, GDI+ gradient fallback if missing; no crash). `MANIFEST.md`
   was not updated (outside allowed files).
5. Loader costs +1.5–2.5 s startup (see §2.6); the splash is interactive-only and never appears in
   `--shot`. If startup time matters more than the keyart loader, `TW_SPLASH=0` disables it.
6. `--shot` `steady fps`/`final fps` in shell runs include the frame-121 composite + PNG saves; use
   the interactive pair in §3.3 for the 2D cost (or `TW_SHELL_LOG` `overlayPaintAvg`).
7. `TW_PANELSHOT` must be given an **absolute** prefix (GDI+ `Bitmap::Save` silently fails on a
   relative path; pre-existing panel behaviour, unchanged).
8. `TW_SHELL_LOG=1` switches stdout/stderr to unbuffered so the interactive harness can read the log
   while the window is open; default runs keep CRT buffering.
9. Help over the start screen still draws the start content underneath (cached keyart + text) and a
   dark veil, so the help card reads on keyart; closing returns to start. The settings panel is not
   clickable while the full-window help overlay is up (by design).
10. Interactive evidence used `WM_KEYDOWN`/`WM_LBUTTONDOWN` posted to the window handles because
    `SendKeys` did not reach the OSG window in this harness session; the real desktop captures
    (`desktop-*.png`) confirm the on-screen pixels of the layered overlay independent of that.
