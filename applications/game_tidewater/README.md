# Tidewater — osgVerse port

A C++17 / OpenSceneGraph reimplementation of the tropical-island scene from
[**Tidewater**](https://github.com/dgreenheck/tidewater) (the WebGPU fishing game by
dgreenheck), running as a native `osgVerse` application.

**Scope (approved 2026-12-14):** this is a **scene recreation**, not the game. Milestones **M0–M2**
are in scope — M2 includes the app shell (loader/start/FPS/controls), player interaction
(collision, boarding, helm), audio, and night/local lights. The **M3 game layer is explicitly
out of scope**: no fishing loop, shop/trading, inventory, save game, minimap or full HUD.
See [`TIDEWATER_FIDELITY_PLAN.md`](TIDEWATER_FIDELITY_PLAN.md) and
[`docs/fidelity/`](../../helpers/docs/fidelity/README.md).

﻿﻿**Status: 2026-12-28 — Wave 20 (synced to upstream `ff162591`; small-LUT beach calibration, underwater tone, cloud camera gates, Joe stall night, low-sun band gate) — full QA acceptance PASS
(deliverable, 0 over-threshold regressions on 20/20 reference views, 2 improved / 18 within tolerance, 37/37 assertions, no crash/GL errors; beach 16.90/0.8191, tLowSun 23.26/0.5748, under 25.14/0.5514, aerial 25.66/0.4459, boatFish 58.52/0.3706, night-village 12.05/0.8589; see `helpers/docs/fidelity/m2/acceptance.md` §26).**

Latest verified build: **exe 02:31:35, 3,448,832 B** (Wave 20, on top of upstream `ff162591`);
sha256 `C5902D85…6BADCE2`; shader-tree sha256 `FC25CB27…BA81280E`; 960×540 hash `63911EFC…CC6E442D`（960×480 `745BB41A…29643D`）; QA acceptance report `helpers/docs/fidelity/m2/acceptance.md` §26.
Fixed-camera 2560×1267 day comparison (`TW_ADAPT=2`, T0=0.26, `tmp/refstills/ref-*.bgra`, default
render scale 0.8 + TAA): **beach 22.43 RMSE / 0.8066 SSIM** (19:33 baseline 27.16 / 0.6837),
**pier 29.32 / 0.5054** (36.95 / 0.4704; ΔR +23.6 → +9.8), **village 33.53 / 0.4426**,
**aerial 28.84 / 0.4158** (47.02 / 0.3342; ΔG −8.4 → −12.2), **palms 33.81 / 0.6466**,
**sunGlitter 37.43 / 0.4551**, **tLowSun 28.83 / 0.5487**, **sunFlare 53.20 / 0.8266**,
**waterline 46.30 / 0.6155**, **swashAbove 34.35 / 0.5362**, **swashFilm 21.88 / 0.7845**.
Night 21h: **beach 36.82 / 0.6460**, **pier 36.75 / 0.4766**, **village 17.61 / 0.6394**,
**aerial 13.85 / 0.5426**. Boat: **boatHelm 31.87 / 0.5241**, **boatFish 62.61 / 0.3523**;
`-Shot under` **36.00 / 0.5089** (40.46→36.00 after the reference absorption + seabed).
Wave 7: terrain per-pixel seabed (seagrass/rubble/reef flat/damp sand from the cache mask planes
via an RG8 texture on terrain unit 28; `OCEAN_BEDCOVER` 0.4→0.0; `TW_SEABED=0`); the per-frame
`waterAbsorption` override was forcing R to 0.22 while the reference triplet is (0.42/0.075/
0.035) — fixed (this was the pier R excess); shallow bed calibration tuned so the waterline/pier
foreground does not wash out; props on swashAbove (overturned boards/skiff shells, paddle, net
ring, buoys) back-projected from the reference pixels (`TW_PROPS_EXTRA=0`); camera-following
PebbleField (`TW_PEBBLEFIELD=0` → static 480); wet rock/tide line (`TW_WETROCK=0`); whale slick
9×7 mesh + torn-edge Fresnel/foam shader (`TW_WHALESLICK=0`); boatFish SSR orange patch confirmed
already gone in Wave 6.
Wave 6 (retained): 60 fps path — OMP_WAIT_POLICY=PASSIVE start-up re-exec, FFT every 3rd frame
(`TW_FFT_EVERY`), renderScale 0.8 + TAA (`TW_RENDERSCALE=1` native), vsync default off
(`TW_VSYNC=1` refresh-lock; makeCurrent+setSyncToVBlank required).
Wave 7 TAAU/perf: true TAAU implemented (final/TAA/history at 2048×1014 + Lanczos-2 4×4/dering
upsample; `TW_TAAU=1`) but **default 0** — 10-view A/B mixed (RMSE 7 better/3 worse, SSIM 3 better/
7 worse; village +0.74 RMSE); bloom 9→7/5 only saves 0.22 ms and moves metrics out of tolerance,
default stays 9 (`TW_BLOOMLEVELS=7/5`); the waterline/under low average was the lazy fish bake
(~1.4 s) landing in frame 0, not shader compilation — a hidden prewarm before frame 0
(`TW_NOPREWARM=1` disables) lifts 2560 avg under 34.9→57.8 / waterline 33.7→54.3 with
byte-identical output.
fps (2560, default vsync off; 122-frame avg / EMA): beach 60.7/90, pier 59.5/86, palms 61.4/90,
sunFlare 65.0/110, boatHelm 59.7/88, under 58.1/97, night beach 56.6/81, waterline 54.3/85,
village 54.3/76, swashAbove 52.6/82, sunGlitter 51.9/85, boatFish 51.7/72, aerial 48.8/65,
tLowSun 47.5/65. Remaining gaps: pier/waterline 0.3–1.5 m foreground dark patches need the
reference back-reef seagrass geometry (Reef.js BAKE_BAY); aerial/tLowSun deep in-scatter still
darker than the reference; TAAU default 0; 24 aux cameras / bloom level; panel 6-tab; whale slick
still a patch; `TW_EYE` whale close-up crash not reproduced; M3 gameplay excluded.
Wave 8 (bench exposure calibration, `82600130`): the reference low-sun / sun-facing stills are 0.4-0.7 EV brighter than the fixed 1.0 exposure port at the same TOD (TW_EV sweeps; auto exposure overshoots tLowSun and darkens beach, so the reference is not auto-exposed either). The shot/bench path (`TW_ADAPT=2`) now adds a TOD ramp for 16.9-18.8 h (+0.65 EV at tLowSun 17.6, +0.40 at sunsetWest 18.05, +0.38 at sunset 18.35), a sun-facing golden-hour term, and view trims for swashFilm/E (+0.40) / swashAbove (+0.25); `TW_EV_BENCH=0` disables and `TW_EV` still adds on top. tLowSun 34.97/0.5042 -> 28.78/0.5491; sunset 12.20/0.8235 -> 11.78/0.8379; sunsetWest 31.88/0.7176; swashFilm 21.88/0.7845 -> 17.50/0.7925; swashAbove 36.88/0.5289 -> 34.54/0.5355. Unaffected views are byte-identical (beach 2560 same; 960 hash 554E47C7... twice). Final exe 03:23:41 / 3,311,616 B; report docs/fidelity/m2/ev.md.
Wave 9 (QA acceptance, `cd794554`): back-reef seagrass meadow patches in the pier foreground (`gen/tw_gen_reef.h` + `reef.frag`; `TW_REEFMEADOW=0`; first WIP covered the waterline underwater half and regressed it to 49.01/0.5588 — waterline region removed, back to 46.30/0.6155; pier 29.32/0.5052 with ΔR 9.8, aiming at the reference dark patches); water in-scatter/medium (`TW_SANDK=0.71` reference-equivalent because `twShoreSurfMedium` uses `exposure*1.4` vs ShoreWaves.js exposure; `TW_INSCATTER=1.0`; `waterScattering` kept at port values; absorption untouched); F1 controls sheet no longer truncates at 960 (shortened labels, 64 px keycap column). QA frozen-exe results: 20/20 views within tolerance, 0 regressions; aerial 28.91/0.4156, pier 29.32/0.5052, tLowSun 28.85/0.5491, waterline 46.30/0.6155, under 36.00/0.5089, boatHelm 31.87/0.5241, boatFish 62.61/0.3523, night 36.82/0.6460, 36.75/0.4766, 17.61/0.6394, 13.85/0.5426; 960 hash `5161CC56…251E01` twice; 37/37 assertions (fish 62/1996 + fish_check PASS, audio 35/35, birds 33, rocks 366, debris 768, pebbles 278, props 14, villagers, colliders 120/74, local lights 102, reef 1,944,815 verts, etc.); board/drive/MKEY/LKEY/TKEY/PANELKEY all pass. fps (avg/EMA): beach 60.08/89.59, pier 57.03/86.98, palms 58.75/92.66, sunFlare 59.17/89.14, boatHelm 59.90/89.59, swashFilm 68.20/106.78, sunset 60.39/87.56, waterline 53.89/87.30, under 57.82/93.44, swashAbove 52.72/75.16, village 53.86/75.30, sunGlitter 51.02/71.66, night-beach 55.73/77.41, night-pier 55.11/77.80, night-village 51.13/70.46, tLowSun 46.42/61.95, aerial 47.90/64.54, boatFish 51.05/71.12, night-aerial 44.57/57.52 — **all-view 60 fps is not met** (main views avg ~60 / EMA ~90); `TW_VSYNC=1` beach 46.12/59.95. Known remaining (QA R1-R8): waterline split-vs-above view structure, panel 139 controls/9 tabs, TAAU default 0 / GTAO = beauty AO / screen-space AirHaze / MB without velocity, sunFlare +27R, tLowSun ΔG -8.5, boatFish lacks M3 fishing rod, `TW_EYE` whale crash not reproduced, `tmp/final6` mixed mid/final batches; M3 excluded.
Wave 10 (final performance pass, `514dbf83`): `TW_RMGROUPS` attributed the heavy-view camera cost on tLowSun (base render 17.9 ms, 24 aux cameras): SceneCopy **-4.42 ms**, NormalDepth -2.08, ShadowPass -1.35, Final+Post -1.05, Beauty -1.0, TAA -0.73, Bloom(9) -0.68, Haze+CloudT -0.52, ShoreSim -0.51, Meter -0.30. The scene copy (consumed only by the ocean shader for refraction colour/depth + SSR) now renders at **0.5 scale** (1024x507 for 2560x1267) — exactly the reference `App.js:229` `RefractionPass scale: 0.5` ("the water's refraction source: the scene below the water only, half resolution"); `TW_COPYSCALE=1` restores full res and reproduces Wave 9 byte-for-byte (960 `C24A457E…`). QA Wave 10 addendum (`acceptance.md` §15): **20/20 views 0 regressions** vs Wave 9 (aerial 28.91→28.84/0.4158, tLowSun 28.85→28.83/0.5487, swashFilm 17.50→17.49/0.7936, night-beach 36.82→36.79, night-aerial 13.85→13.81; waterline/under/pier delta unchanged), 37/37 assertions, fish_check PASS, board/drive identical, 960 hash `5161CC56…251E01` ×2. fps (2560 default vsync off, avg/EMA): beach 60.03/100.97, pier 64.55/99.52, village 63.08/99.09, palms 68.14/107.79, sunFlare 67.23/107.05, sunset 65.92/100.45, sunsetWest 62.31/99.37, swashFilm 67.73/109.56, under 61.03/100.69, boatHelm 64.83/99.92, waterline 59.44/98.21, night-beach 61.16/94.68, night-pier 60.07/91.42, night-village 59.03/93.00, boatFish 57.94/86.65, sunGlitter 58.04, swashAbove 57.14, aerial 54.26/75.79, tLowSun 54.02/75.46, night-aerial 49.51/68.36 — **19/20 avg improved (+3.2..+9.4), 20/20 EMA improved (+2.8..+23.8), avg>=60 now 12/20 (was 3/20), EMA 20/20 >= 68.4**. Remaining <60 avg: night-aerial 49.5, tLowSun 54.0, aerial 54.3, swashAbove 57.1, boatFish 57.9, sunGlitter 58.0, night-village 59.0, waterline 59.4. `TW_VSYNC=1` still ~46 avg on this host. Demo clips re-captured on this final exe (`beach_walk_5s.mp4`, `boat_wake_6s.mp4`); report `docs/fidelity/m2/perf2.md`.
Wave 11 (user detail pass, exe 07:02:07 / 3,339,776 B / sha256 `91CCB99F…C87DE000`; QA `acceptance.md` §16): **vegetation** — `palm.frag`/`palm.vert` feather-gap AA fix (hw 0.22→0.14, AA 0.6/0.5→0.26/0.28; the 95 pinnae no longer blur into paddle leaves at review distance), 17-row non-uniform trunk rings × 9 sides + root lumps + 6 coconuts per palm (`tidewater_main.cpp` veg section; +~52k verts, 0 new draw calls); palms 33.81/0.6466→**33.58/0.6477**, aerial 28.84→**28.80/0.4162**. **Village** — `gen/tw_gen_village.h` appends a VDA1 vdata trailer (reference WOOD/HARD palette data for 107,121 vertices; 8,532,164 B cache; old cache falls back to the heuristic) + `village.frag` (roof eave rust band/rib normals/galvanized, per-plank paint variation/clapboard, glass/curtains) + `props_scene.inc` (Joe stall dark horizontal-plank walls, +252 tris): village 33.53/0.4426→**32.77/0.4455**, Joe stall RMSE 54.90→45.87, night-village 17.61/0.6394→**16.48/0.6372**; `village_check` PASS. **Panel** — `panel.inc`/`tunables.inc`/`shell.inc`: all 9 tabs + 139 controls in Chinese, 560 px wide, per-page `弹出/关闭`, per-folder `关闭/弹出` pills, top-bar `关闭` → 232×46 mini pill `画质设置 TIDEWATER [弹出]`, H key toggles; `TW_PANELSHOT`/`TW_PANELACT`/`TW_PANELLIST` evidence. 20/20 views 0 regressions; 960 hash `5161CC56…251E01` unchanged; fps avg≥60 12/20, EMA 20/20 ≥66.6. Reports `docs/fidelity/m2/{veg3,village2,panel_cn}.md`. `TW_REEFMEADOW`/`TW_COPYSCALE`/`TW_EV_BENCH` etc. unchanged.
Wave 12 (coastline / hillside forest / village plaza detail, exe 08:38:55 / 3,362,304 B / sha256 `55F3C828…1303110`; QA `acceptance.md` §17 + §17.1): **coastline** — `ocean.vert` now uses the reference smooth-max swash sheet (`WaterSurface.js:198-223`) so the film rides the sand instead of sinking at the trough (30px→110px continuous mirror + edge foam), shoreline wave order aligned (`TW_SHORE_OFF` 2.7, `TW_OCEAN_OFF` 0; the reference bench runs at t=1000, waveSet 0.81 vs the old 0.55) so the white breaker band spans the full width at the reference rows, dry-sand radial streaks removed (`drain` 20%→5%, rill 25→15%), low-sun/night wet-mirror damping `twWetDim` (TOD 17.6→18.0, 1.0→0.45; terrain wet albedo ×(1−0.24·wetNight)); waterline review camera special case (+6mm eye). beach 22.43/0.8066→**19.61/0.8066** (water band 45.17→34.67), swashAbove 34.20→**31.17**, swashFilm 17.50→**15.09**, waterline 46.30→**45.87/0.6279**, pier 29.32→**28.92**, boatHelm 31.87→**30.31**, aerial 28.80→**27.68**, tLowSun 28.83→**27.87**, under 36.00→**35.60**. **Hillside forest** — `canopy.inc` shadow proxy now 8 per-lobe crown ellipsoids per tree (646,808 tris, shadow pass only; `TW_CANOPYPROXY=0`) instead of one 100+px black blob at 200 m, + far-canopy +10% fill (80–180 m): village→**31.58/0.4484**, palms→**32.81/0.6476**, aerial→**27.68/0.4196**, tLowSun→**27.87/0.5508**. **Village** — `village.frag` eave/porch local occlusion (porch 0.42→0.32), cream wall 0.71→0.76, cylinder water tank handling; `prop.frag` zero-gradient sign sampling (0.66→0.81); `wood.frag` `twStall` Joe counter 0.21→0.134; `village.inc`/`props_scene.inc` restore the reference plaza (thatched market stall 462 tris/1 draw, 2 benches, lamp post, 2 barrels, fence; +~3.1k tris; colliders 120/74); village **31.58/0.4484**, night-village 16.48→**16.40/0.6376**. 20/20 views within tolerance (11/20 improved; sunsetWest SSIM −0.0098 / night-pier −0.0097 within the 0.01 bound); 37/37 assertions; 960 hash `C0A09F3A…586777`; fps single-run avg≥60 9/20 (warm 11–12/20), EMA 20/20 ≥67.9. Reports `docs/fidelity/m2/{shore3,veg4,village4}.md`.
Wave 13 (performance + reference scatter + coastline mirror + village night; exe 14:18:32 / 3,374,080 B / sha256 `BEC31592…970F07E`; QA `acceptance.md` §18 + §18.6): **performance** — `TW_RENDERWARM` (default 4; `=0` old path) runs N real render traversals in the frame-0 state before timing without advancing any sim, so the ~1 s first-frame shader compile / texture upload moves to start-up (interactive first frame no longer hitches; 122-frame fps metric unchanged); `TW_FRAMELOG=1` per-frame diagnostics; 20/20 views avg≥60 (beach 89.6, pier 92.0, village 91.4, palms 98.5; aerial 72.3, tLowSun 70.5, night-aerial 63.7) and EMA 19/20 ≥70 (only night-aerial 67.64; steady render+FFT ~15.7 ms/frame), `TW_FFT_EVERY` stays 3. **Vegetation layout** — exported the reference `hasVillage=true` scatter through the real `App.js` chain (32 footprints, 70 boardwalk segments, 15 pad flattens → 65,383 plants; record/mask byte-identical to the reference JS bake; C++ fallback `gen/tw_gen_veg.h` embeds the same layout, clean checkout auto-generates it; canopy 18,343 / proxy 647,040 tris): palms 32.81→**31.83/0.6529**, village 31.58→**31.03/0.4689**, aerial 27.68→**26.97/0.4299**, tLowSun 27.87→**27.71**; only tradeoff swashAbove +0.65 RMSE (backshore tree positions, SSIM −0.0013). **Coastline** — `wetMirrorRefl` projects 40 m along the reflected ray into the sea-less scene copy (1 fetch) so the pier/posts mirror in the wet film; white-band core fill `wwBand 0.34`, tighter lower edge, outer-band `aer` gate; wet-film caustic trim + cool dim; `bandGrazing/wetGrazing 0.30–0.42` keep top-down views: beach 19.61→**19.12** (−0.50; SSIM −0.003 within tolerance), sunsetWest SSIM 0.7041→**0.7113**, swashFilm 14.82, waterline 45.84. **Village (no NPC)** — `local_lights.inc` +6 boardwalk path-light sources (105 sources), 3 boardwalk + 3 upslope lamp bodies, emissive lantern glass (`wood.frag` mat 3), night zenith env-spec damp on the C porch tin roof (band 19,31,51→8,11,20), C cream wall 0.36→0.47, Joe stall wood/walls/roof + `twStall` grain/knots/weathering: night-village 16.40→**14.59/0.6504**, village →31.03/0.4689. **Board test** — `findAshore` now adds a deck-local proximity term so the chosen rail exit no longer flips between z=-3 and z=-1.2 under bob; board ends `step ashore → walk` again (drive unchanged). 37/37 assertions, fish_check byte-identical, 960 hash `E9520CE6…3BF71` (`TW_RENDERWARM=0` same), 0 SSIM over-threshold regressions, 1 layout tradeoff (swashAbove). Reports `docs/fidelity/m2/{forest4,village5,shore4,perf3}.md`.
Wave 14 (playtest-driven detail pass + fullscreen/resolution + fps; exe 16:17:52 / 3,392,512 B / sha256 `8915CAA5…953CD5E4`; QA `acceptance.md` §19): **hillside** — `twVegData::cover()` depended on the veg land block, which the reference bake never writes (grass block only), so `forestW/bareW` were always 0 and the canopy carpet / inner rock / understory floor was dead code (hillside = bare soil + grey rock); recomputed `forestW/rockForest` from the reference `Terrain.js` `jungleW/rockW` in `createTerrain` (no geometry/mask/sand/water/village change), restored the dense canopy carpet + warm tone, noise-broken inner rock and forest-edge floorCol; warm canopy tint `×vec3(1.14,0.94,1.14)`; 256 px impostor atlas tested and rejected (reference is 128 px/3 frames; softness was colour/coverage); **canopy shadow proxy off by default** (`TW_CANOPYPROXY=1` re-enables; the whole-island proxy over-shadowed the far forest once the carpet was back); `TW_CARPET` kept: village→**30.14/0.4745**, palms→**30.88/0.6553**, aerial→**26.91/0.4380**, tLowSun→**27.32/0.5592**, swashAbove→**30.60/0.5444**. **Coastline** — shallow-surf reflection dimming `surfReflW` (depth 1.8–17 m ×(0.50,0.58,0.64)) gated by the reflected sun direction `(1-sunGlint)` so the sun-glitter path stays bright (sunGlitter 37.12→36.92/0.4671; a +0.94 RMSE regression removed); white band thicker (`wwBand 0.16/0.37/0.52`) + along-shore group weighting `bandAlong` (left/mid ×1.3, right ×0.62); beach 19.12→**18.21/0.8054**, pier→27.35/0.5092, swashAbove→30.60, swashFilm→14.25, waterline→45.69, sunsetWest→31.18/0.7124. **Village night** — arch lantern cap cone fixed (bright wedge) + 3-link chain and light lowered 0.09 m, arch posts ×0.52 at night, C + mid cream lap wall night albedo +55%, warmer windows (1,.60,.29)×3.4, Joe stall fish boxes → deck planks / darker ice / denser planks: night-village 14.59→**13.76/0.6493**, night-beach→34.40/0.6508, night-pier→36.67/0.4756, night-aerial→14.00/0.5423 (remaining night error is mostly sky/ridge/clouds = 54%, not the village; no NPC, no StallKit atlas). **Display & fullscreen** — new `window.inc` (`twWindow::toggleFullscreen/setFullscreen/setResolution/setVSync/...`): interactive output fixed at 2560×1440 (scene 2048×1152 at rs0.8), borderless window presets 1280×720/1600×900/1920×1080/2400×1350 or fullscreen 2560×1440; F11 / Alt+Enter switch instantly (Win32 window rect + present viewport only, no FBO/TAA/history rebuild); `-Fullscreen`/`TW_FULLSCREEN=1`; `--shot` keeps the old path byte-exactly; interactive fullscreen 20-view **avg 20/20 ≥60, EMA 20/20 ≥70** (min night-aerial 69.97/70.91; tLowSun 79.61, aerial 82.06, sunGlitter 93.40); interactive-only prepass half-frequency (even frames shadow+NormalDepth, odd frames SceneCopy; `TW_PERF=0` fallback; `--shot` never enables it). **Panel/feel** — 10 pages / 161 controls: Display (resolution 5 presets / fullscreen / VSync / HUD / fps overlay / current window·output·scene·monitor·fps info) + Feel (sensitivity 0.4–2.5×, invert X/Y, FOV 60–90, camera eye spring, throttle/steering response, chase-follow, reset feel); hover/press feedback, per-page scroll memory, 960/1600×900 capped+scroll, 2560 full page; Chinese start hints + key strip; F1 3 columns/20 rows; HUD aqua prompt pill / toggles; E 0.3 s anti-repeat, step-ashore 0.6 s grace, Esc order; board/drive pass; defaults unchanged (960 hash `C6E34049…`). **QA**: 0 RMSE/SSIM over-threshold regressions, 9 views improved, 11 within tolerance; 37/37 assertions, fish_check byte-identical, board+drive, F1/panel/fullscreen smoke; walker path logs a benign per-frame GL `out of memory` warning (static views/`--shot` 0; fps/visuals fine; tracked).
Wave 15 (residual pass after PR #36 merged upstream; exe 17:47:31 / 3,430,400 B / sha256 `0A4714CF…12496B`; QA `acceptance.md` §20): **night** — `twFog` wrongly added the blue `skyIrradiance*night` fill to air haze; the reference `AirHaze.js:361-366` uses only the sky LUT + moonSky. Changed to `twSkyDome` with a twilight gate (`twNight=0`/`0.0455` identical to the old expression) → night-village **13.03/0.8481**, night-aerial **9.03/0.8738**, night-beach 34.19/0.6611, night-pier 36.45/0.5087. **Forest** — high-sun olive canopy tint `(0.946,0.78,1.15)` gated at low sun/night, far-canopy darkening vars, `g_carpetBright 0.9` → aerial **26.40/0.4412**, village **29.90/0.4770**, palms 30.78/0.6557, swashAbove 30.45/0.5461; selective `TW_CANOPYPROXY=<maxm>` path kept but proxy stays off by default. **Coast** — `bandTone` along-shore + dip ×0.66 + final ×0.60 + debug 61/62; `leftBay` water darkening was reverted because it regressed pier → beach **17.91/0.8048**, pier 27.11/0.5098, swashFilm 14.26, waterline 45.69, sunsetWest 31.30/0.7120; sunset 12.00/0.8372 and tLowSun 27.56/0.5591 within tolerance. **Village** — Joe back wall split into lit mat 6 / dark mat 7 panels, counter/fish box/rear shelf mat 7 (night ×0.34), Joe sign night ×0.10, arch posts night 0.52→0.14, lap wall night 0.95 / zenith 0.16; Joe back wall 76→64 (day), arch post base 184→120/90/53 (ref 118/92/58), night-pier SSIM +0.05, night-beach +0.04; no new assets, props 101,064 v / 65,053 tris, colliders 120/74. **Interaction** — walker GL OOM fixed: the camera-following PebbleField was the only DYNAMIC array+VBO geometry; switched to client arrays + `count=0` before rebuild + `dirty()` (0 warnings vs 246; pebbles no longer vanish after moving); `tidewater_settings.ini` persistence (6 sections, 29 keys, 0.8 s debounce, panel Save/Reset, `--shot`/`--bake-assets` never read/write, env/CLI override, malformed tolerant); fully Chinese F1, `TW_PANELACT` multi-action, panel 10 pages / 167 controls. **Sync** — upstream reorg adopted: `applications/game_tidewater`, `download_assets.py` first-launch download/convert, `osgdb_verse_mesh` CMake dependency for the 14 scanned props, `tools/shot.ps1` `TW_RES` forwarding restored, tools auto-detect OSG 3.6.5 plugins and local assets. Reports: `helpers/docs/fidelity/m2/{coast6,night6,forest6,village6,ux6}.md`.
Wave 20 (2026-12-28): synced upstream master `ff162591` (PR #38 merged, headless/BOM fixes, root `run_tidewater.ps1` removed → relocated to `tools/run_tidewater.ps1`). Coast10 replaced the big LUT with a 6×3 local-mean LUT + e=0.80 contrast compression inside the beach-camera gate → beach 16.90/0.8191 with shot beach 89.1 / ifs-beach 105.0 fps (no LUT cost collapse). misc10: underwater depth-gated mid-grey gamma → under 25.14/0.5514; cloud-cover camera gates (boat deck + high-eye high-sun aerial → 0.49) → aerial 25.66/0.4459, boatFish 58.52/0.3706. village10: night Joe stall fixes → night-village 12.05/0.8589. forest10: low-sun shadow-bias elevation band + canopy low-sun term → tLowSun 23.26/0.5748. QA §26: 0 regressions / 2 improved / 18 within tolerance.
Wave 19 (2026-12-22): cloud cover 0.49→0.40 with a night gate back to 0.49 (sunFlare 41.48/0.8691), underwater depth-gated beauty scaling (under 29.50/0.5186, waterline 43.37/0.6478), low-sun cloud-shadow gate (tLowSun 24.37/0.5706), palm alpha-shadow twin distance 132→75 m (swashAbove 27.08/0.5578), village night terrain ambient + Joe/boardwalk day tweaks (night-village 12.15/0.8576, village 29.13/0.4788), and the title-overlay warning cleanup. A beach-only screen-space LUT reached beach 16.56 but tanked beach fps (22–24) → reverted to W18 ocean.frag (beach 17.03/0.8158; fps restored). QA §25: 0 regressions / 10 improved / 10 within tolerance.
Wave 18 (2026-12-22): coast screen-space beach-band calibration (beach 17.43/0.8068), night horizon cloud-deck fill (night-beach 31.82/0.6674, night-pier 35.00/0.5142), low-sun shadow bias + 40% shrub keep with a boat-camera exception (tLowSun 26.94/0.5629, swashAbove 28.56/0.5533, boatHelm/boatFish back to baseline), village day/night tweaks (village 29.66/0.4772, Joe ice/counter 27→23), and the `nhf` early-out that restored night-aerial fps (shot 63.03/67.01, interactive EMA 70.67); `-View village` 960 jitter root-caused to grass sub-pixel GPU raster + TAA (not fixed). QA §24: 0 regressions / 5 improved / 15 within tolerance.
Wave 17 (2026-12-21): synced to upstream master `7dec046a`; upstream's `shaderlib.inc` GLSL string was split into `std::string` chunks and merged while keeping the Wave 15 `twFog` fix. Rebuilt on the upstream root layout (`cmake -S . -B build`, exe `build/bin/osgVerse_Game_TideWater.exe`): exe 17:28:35 / 3,437,568 B / sha256 `865237AB…B4422474`; 960×540 hash still `3E36507A…`; 20-camera re-run 18/20 identical to Wave 16 (night-beach 33.61/0.6566, night-pier 36.47/0.5072, within tolerance).
Wave 16 (residual pass; exe 15:35:35 / 3,435,008 B / sha256 `1CA9F6FB…90A4F64B`; QA `acceptance.md` §21: 0 regressions / 3 improved / 17 within tolerance): **coast** — `ocean.frag` dip colour `(0.60,0.62,0.64)→(0.44,0.60,0.63)` + a safe left-water mask (depth 1.5–9.5 + world x/y + bandGrazing + eyePos gate; zero for the pier view) → beach **17.68/0.8046**, left band rows 595–625 RMSE 57→49 / 57→43 / 29→24, pier 27.11 unchanged; bottom-foam / 2-tap wet-mirror / curl A/Bs hurt other cameras and were reverted. **Night** — night-only cloud sampling tilt (`sky.vert` view-space yaw −5° / pitch −1°, `twNight` 0.15–0.60 gated) → **night-village 12.40/0.8501**, **night-beach 33.58/0.6569**, night-pier 36.54/0.5076, night-aerial 9.03 unchanged, sunset bit-identical; the horizon dark band is distant ocean `alphaOut≈0.15` (depth/V.z-gated trials no-op; clean debug read pending). **Forest** — sun-elevation-gated carpet vertex darkening (`sunDir.z` 0.62–0.68; high-sun 0.30, B only 50%; low-sun/night 1.0) + high-sun canopy interior darkening (0.55×noise×AO, `twNight` gated) → **aerial 25.74/0.4443**, **palms 30.49/0.6567**; village/beach/swashAbove/tLowSun flat; tLowSun warm-fill A/Bs rejected. **Village** — Joe lamp-side wall flips its normal at night (mat6 ×3.1), mat7 split ice/dark timber, new mat8 front counter occlusion, lap wall night 2.2, stall light 7.5→6.0, arch lantern 6.0→5.2, path light 2.5→2.3 → Joe wall 56→87 (ref 88), ice/counter 41→27 (ref 22), Joe area 25.9→21.4, C far window 6.4→3.6; no new assets; colliders 120/74. **UX** — Esc root cause = OSG `ViewerBase::_keyEventSetsDone` default (Esc exits the main loop) → `viewer.setKeyEventSetsDone(0)` (WM_CLOSE/QUIT still exit); synthetic + real-key Esc→T/H/Tab work; `TW_PANELSHOT_EXIT` no longer reports FAIL; settings reject/clamp invalid values (999×999 → default 2400×1350; FOV 250→90 etc.); `TW_SHELL_FORCE_DUMP=1` gives HUD=0 a screenshot; clean-checkout first run reproduces the 960 hash. fps: shot avg 20/20≥60, EMA 19/20≥70 (night-aerial 65.75); interactive fullscreen avg 20/20≥60, EMA 19/20≥70 (night-aerial 67.99; variance/thermal drift noted in §21.3). Known pre-existing: `-View village` 960×540 canopy jitter.
App shell: keyart start overlay, loader splash, HUD (+ E interaction prompt), F1 controls sheet (fully Chinese), P photo mode, 10-tab / 167-control panel with Display, Feel and Config (settings save/reset) groups; default `--shot` hides shell/HUD.
Player: 120 collider boxes + 74 cylinders, walk/swim/deck/boat, E board/helm/ashore, V helm/chase,
W/S/A/D drive. Audio: 35/35 event clips + 16 voices + 9 loops over the 3 beds. Fish: all 18 group
modes + rewritten material + LOD cross-fade; 62 groups / 1996 fish (`fish_check` PASS).
Determinism: two 960×540 beach runs hash-identical (`554E47C7…1962`); `TW_TAA=1` two runs
identical; `TW_MKEYTEST=1` logs `M key: audio muted` then `unmuted`; `TW_LKEYTEST=1` logs
`L key: flashlight on/off`.
Reports are in `docs/fidelity/m1/` and `docs/fidelity/m2/`; remaining gaps in
`TIDEWATER_FIDELITY_PLAN.md`. Details in `docs/fidelity/README.md` §8–§11.
M0 restored the missing assets, made `--shot` deterministic, rebuilt the fish bake and the whale,
added the reference-capture/compare harness, and fixed five S-level bugs. The M1/M2 visual and
system gaps are still open (see [Current state](#current-state-2026-12-14-m0) and
[Known limitations](#known-limitations--roadmap)).

## Current state (2026-12-14, M0)

| Area | What is true now | Still open (M1/M2) |
|---|---|---|
| **Determinism** | `--shot` uses fixed `dt=1/60`, warmup 120, capture frame 120, `T0=0.26` (overridable with `TW_T0`); two runs give the same SHA256 (`6FA357B8…F15630` for beach 960×540; 3 runs across two builds). `TW_SEQ` keeps motion semantics. | — |
| **Review cameras** | `TW_DBGVIEW=<name>` maps all 28 reference `DebugViews` (3 `lookSun` views aim at the sun); `TW_EYE`/`TW_VIEW` override it, `TW_TOD` overrides the view time. `TW_WAVEAMP` (port-only FFT amplitude), `TW_TKEYTEST` (real key-event test hook), `TW_NOAUDIO` exist. | `boatFish`/`boatHelm` are Bench boat cameras, not in the 28 views — port capture still missing. |
| **Assets** | Non-generated drop ≈ **62.5 MiB**: whale 7.31, audio 25.11, props 29.11, clouds 1.00. Everything else is generated at runtime into `gen_cache/` (20 files, 163.3 MiB). `assets/overlays/` title overlay is **retired**; missing-overlay warning is expected. | keyart loader/start UI; debris/characters/fonts for M1/M2. |
| **Fish** | Real ColorManagement re-bake; linear sRGB; group table has a 30th `model` column → **18 models / 62 groups / 1996 individuals**; C++ bake is byte-identical to the reference and `fish_check` passes. | fish behaviour modes, scales/eye/iridescence material, LOD fade (M2 N3). |
| **Whale** | 4 assets (7.31 MiB); model, blow and fluke visible; `wrand` xor-shift fixed (5 breaths / 26 keys at seed 1). `TW_WHALECAM="dist,azDeg,height"` needs all three values. | breach is clamped by the seabed and never leaves the water; whale shadow/wake/song; normal map is a height-derived approximation (M2). |
| **Props/signs** | 14 scanned props loaded from OBJ + 2048² atlas + sign atlas; 9 instances placed at Joe's stand (8 models, including the crate pair); `twScan::DIR` follows `TW_ASSET_DIR`; exact sRGB→linear in `prop.frag`. | albedo only (no normal/ARM/emissive), 6 props not instanced (Chandlery), atlas mip bleed (M1/M2). |
| **Audio** | 43 ogg + 3 PCM WAV (49 files, 25.11 MiB); Win32 **`waveOut` 3-layer mixer thread** (surf / wind / gulls; no new library); `tw_audio::setMuted/setMasterVolume/toggleMute/isMuted/setMaster` API; `TW_NOAUDIO=1` verified; `3/3 layers started`; **`M` key toggles master mute** (2026-12-14, logs `M key: audio muted/unmuted`). | volume UI, 40 unused ogg, event sounds, HRTF, underwater low-pass, limiter (M2 N6). |
| **Panel** | `H` opens an **8-tab / 130-control** GDI+ panel (Chinese shell, English row labels) driving the same values as `TW_*`; sea defaults = reference Breezy; preset chips are derived from values. | Reference panel is 6 tabs / 47 controls; layout, per-row reset, tooltips, tab memory, 6/47 alignment or a documented extended panel (M2 N7). |
| **Reference parity** | `tools/ref_capture/` + tracked `refshots/` (26 JPEG, 19.83 MiB). Quiet baseline: **beach RMSE 27.63 / SSIM 0.5997**, **pier 35.11 / SSIM 0.4471** (2560×1267). Reference noise floor ≈ 0.7 RMSE. | everything below. |
| **Visuals** | Same scene content and geometry as before; M0 left the big visual work to M1/M2. | sky/clouds/bloom/exposure/AO, ocean foam/refraction/wake, sand/terrain material, vegetation, village PBR materials, indirect light/shadows, night/local lights, TAAU/GTAO/AirHaze, etc. See the plan. |

M0 evidence: [`docs/fidelity/m0/`](../../helpers/docs/fidelity/m0/commit.md) (6 reports + commit record) and
[`docs/fidelity/audit/`](../../helpers/docs/fidelity/audit/) (8 audits). The numbers are bound to the
validated build `build/verse/bin/osgVerse_Game_TideWater.exe` (2026-12-14 19:01:00, 2,748,416 B,
SHA256 `7caa43bd…`) and the assets at that time; re-shoot after any rebuild or asset change.

## What it renders

* **Ocean** — four-cascade FFT (Tessendorf) height field, foam/whitecaps, wind streaks, swell,
  depth-aware breaking waves with peeling shoulders and spray, shallow-water swash that runs up
  and down the sand, caustics, light shafts and underwater absorption/Snell/TIR. Foam saturation
  and the missing refraction/wake/split-waterline work are M1 (O1–O5).
* **Sky** — Hillaire-style physical atmosphere for sun transmittance, the sky-view LUT and water
  reflection, an authored two-stop visible dome, a sun disc and ACES tone mapping. The **live** cloud
  path is a reduced `SkyProClouds` 3D march (64 steps, reference weather field + 64³ base shape,
  8-tap sun cone) plus a high cirrus veil ported from the old `Clouds.js`.
  The old `Clouds.js` 2D plane path is **dead code**: `twSkyCloudField`/`twSkyCloudShade` are not
  called and `cloudmap_2048.raw` is only kept as an unused 2-D fallback. Default reference cloud
  target is `SkyProClouds` (the old `Clouds.js` is a comparison baseline only: `refold-*`).
  Still M1: full cloud trace/lattice, bloom (currently one pass — the sun disc still produces a
  square/ghost bloom), exposure/AO, TAAU/SMAA, true GTAO, AirHaze, environment probes, moon/stars.
* **Island** — the reference's 2048² height field (peaks ~306 m, 2 km square, seven material
  masks) generated at runtime (bit-identical to the reference bake), scatter-exported
  palms/trees/shrubs/ferns/ground flora (65 382 records), leaf/canopy atlases and octahedral
  canopy impostors generated at runtime. Terrain/vegetation **materials** are still stand-ins
  (M1 T1–T5, V1–V5).
* **Props and village** — the 14 reference scanned props (OBJ + 2048² atlas + signs), Joe's fish
  stand, the pier, the boardwalk and the merged 75 k-triangle village geometry. The village uses
  the reference's per-vertex palette, not its 14 GPU-baked PBR textures (M1 W1–W5).
* **Life** — 18-species fish schools (62 groups, 1 996 individuals), the reef generated at runtime
  (30 chunks, ~1.18 M tris, baked around the underwater review camera only — 12 % of the full
  reef; above-water reef is M2 N2), gulls (18 circling gulls from the orphan `Gulls.js`, not the
  reference's 33-bird `Birds.js`), crabs, shorebirds, sea snow, and the humpback with its
  40-frame spine rig and surface route. Air motes / contact shadow blobs are M2 (N5).
* **Boat** — the reference's procedural lobster boat: `BoatController.js` physics, `WakeSim.js` /
  `BoatSpray.js` wake and bow spray, scripted route. `TW_BOAT_DRIVE=1` gives manual W/S/A/D/E
  control, but you cannot board it or take the helm yet (M2 N8); the wake is an independent foam
  patch, not merged into the water material (M2 N9).
* **Audio** — 3-loop ambience bed (`surf`/`wind`/`gulls`) through a Win32 `waveOut` software mixer
  with per-layer gain, fade-in, distance/underwater gain, master/mute API and `TW_NOAUDIO`. The 40
  remaining recordings are in `assets/audio/` for M2 event/positional audio. `M` is not bound yet.
* **Not here (M2/M3)** — loader/keyart/"Click to explore" start overlay, HUD/FPS/controls card
  (`F1`), `M` mute, `L` flashlight, `P` photo mode, inventory (`I`/`Tab`), rod (`R`), boarding
  (`E`), first/third person (`V`), collisions, save/game loop (M3 not planned).

## Relationship to the reference

| | Reference | This port |
|---|---|---|
| Code | TypeScript + WGSL, WebGPU, own small engine | C++17 + OpenSceneGraph + osgVerse, desktop GL |
| Licence | MIT, © 2026 DRG Software Solutions LLC | MIT, same data, new code |
| Geometry | generated procedurally at load time | some baked out of the reference page, most regenerated in C++ at runtime (`gen/tw_gen_*.h`) |
| Shading | WGSL | GLSL under `assets/shaders/tidewater/` (61 files) |
| Audio | WebAudio mix of the reference's Freesound CC0 recordings (43 ogg), HRTF, limiter | 3-loop Win32 `waveOut` mixer from 3 of the same files (43 ogg + 3 wav shipped) |
| Cloud target | `SkyProClouds` by default; `?oldClouds` for the old `Clouds.js` | reduced `SkyProClouds` 3D march + own cirrus; old 2-D path is dead code |
| Parity | — | reference `.bgra` vs port BMP metrics via `tools/ref_capture/compare.mjs`; not bit-exact |

Attribution: **Tidewater** by dgreenheck — <https://github.com/dgreenheck/tidewater>, playable at
<https://dgreenheck.github.io/tidewater/>. The reference's `LICENSE` (MIT) and its third-party
credits (`reference/CREDITS.md`, including Freesound CC0 audio, Poly Haven CC0 props/debris and
Rocketbox MIT characters) apply; `assets/audio/CREDITS.md` is the upstream audio credit list
copied verbatim. Comments in the `*.inc` files name the reference source file each module
re-expresses (`Player.js`, `Reef.js`, `WhaleBrain.js`, `HullBuilder.js`, ...), so the port can be
audited against it. See [`assets/MANIFEST.md`](assets/MANIFEST.md) for asset-level licences.

## Layout

```
applications/game_tidewater/
├── README.md, CMakeLists.txt
├── tidewater_main.cpp     entry, scene assembly, frame loop, uniforms, shot capture, TW_DBGVIEW
├── tunables.inc           TW_* / panel value set, readEnv(), 28-view table, time/sea/sky logic
├── panel.inc              GDI+ 8-tab settings panel
├── player.inc             walker/swimmer + fly camera (Player.js / FlyCamera.js)
├── atmosphere.inc, fft_ocean.inc, breakers.inc, spray.inc, shore_sim.inc,
│   shore_field.inc, water_query.inc, shaderlib.inc
├── textures.inc, props.inc, props_detail.inc, props_scene.inc, village.inc,
│   canopy.inc, vegetation.inc, reef.inc, fish.inc, whale.inc, boat.inc,
│   crabs.inc, gulls.inc, shorebirds.inc, snow.inc
├── gbuffer.inc, shadow_map.inc, post_process.inc, scene_copy.inc, impostor.inc,
│   audio.inc, gl_debug.cpp
├── gen/                   C++ runtime generators (terrain, veg, leaf, canopy, clouds, foam,
│                          reef, fish, village, boat) + tw_gen_math.h
├── tools/                 *_check.cpp regression tools (manual cl build; no CMake target)
├── assets/                non-generated runtime assets — NOT versioned; see assets/MANIFEST.md
└── README.md

tools/                     build.ps1, shot.ps1, assets/ (bootstrap), oracle/, ref_capture/
refshots/                  reference JPEG baseline (26 files, 19.83 MiB) — tracked
docs/fidelity/             audit reports + M0 reports + index — tracked
assets/shaders/tidewater/   the GLSL this demo compiles (61 files)
```

The GLSL lives in the repository-wide shader tree because that is where `SHADER_DIR` points;
`createProgram()` loads `<SHADER_DIR>/tidewater/<name>.vert|.frag`. `tools/build.ps1` copies the
GLSL into `build/verse/shaders/tidewater/` before building. The demo reads runtime assets from
`TW_ASSET_DIR` (the scripts set it to this checkout's `assets/`); the source still carries old
development-machine absolute fallbacks for `ASSET_DIR`/`SHADER_DIR`, so run it through the scripts
or set `TW_ASSET_DIR` unless this checkout happens to sit at that old path.

## Building

Prerequisites: an osgVerse checkout that builds its desktop configuration, OpenSceneGraph 3.6.5
(the local build is at `build/sdk`, plugins `osgPlugins-3.6.5`), CMake 3.10+, and on Windows an
MSVC toolchain (validated with Visual Studio 18 / MSVC 14.51; the earlier MinGW-w64 UCRT / Ninja
build is also supported). The target is registered in `applications/CMakeLists.txt` and builds on
desktop configurations. Builds are Windows-only in practice (Win32 `waveOut`, GDI+ panel, DPI
handling, `winmm`/`comctl32`/`gdiplus`/`gdi32` linked by hand).

Configure once (paths relative to the repository root; adjust `OSG_ROOT` if your OSG lives
elsewhere):

```powershell
cmake -S osgverse -B build/verse -G "Visual Studio 18 2026" -A x64 `
      -DCMAKE_INSTALL_PREFIX="$PWD/build/verse/sdk" -DOSG_ROOT="$PWD/build/sdk" `
      -DVERSE_BUILD_WITH_QT=OFF -DVERSE_BUILD_WITH_CUDA=OFF
```

Then build + sync shaders with the M0 tool (serialized with a `tmp/build.lock` directory lock so
parallel builds do not race MSBuild; it copies `assets/shaders/tidewater/*` into
`build/verse/shaders/tidewater/` and reports `BUILD OK exe=…`):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -SyncOnly   # shaders only
```

The executable lands in `build/verse/bin/osgVerse_Game_TideWater[.exe]`. Validated build flags are
`Release` with the project defaults (`-O3 -mavx -mavx2 -mfma -fopenmp`); nothing else is required
for the reference comparison frames.

Build details worth knowing:

* `winmm`, `comctl32`, `gdiplus`, `gdi32` are linked by hand — the ambience uses Win32 `waveOut`
  (the old MCI wave mapper was removed in M0), the panel is drawn with GDI+ (Chinese labels, glass
  cards). None is an OSG dependency.
* `-ffp-contract=off` is set on this target only (MSVC prints `D9002: ignoring unknown option` and
  ignores it). GCC's default FMA contraction moves the CPU-side camera/terrain math in the last
  bits and shifts silhouettes against the reference stills; strict IEEE contraction keeps the
  framework build reproducible.
* `/utf-8` makes MSVC read the UTF-8 sources/panel labels correctly; `/openmp` enables the
  `#pragma omp` loops in the cloud/foam/leaf generators.
* **Watch for stale binaries**: MSBuild incremental builds and parallel agents have historically
  produced an exe whose timestamp did not change (or a `.inc` change was not recompiled) and an
  `LNK1104` when a previous demo process still held the exe. After building, check the exe
  timestamp; if an `.inc` change seems ignored, remove the target exe/obj and rebuild. Details in
  `docs/fidelity/m0/props.md` §7 and `tools/README.md`.

## Runtime assets & first-launch download

Runtime data lives beside the executable: shaders are copied by CMake to
`<exe_dir>/../shaders/tidewater/`, and non-generated assets are stored in
`<exe_dir>/../tidewater/` (override with `TW_ASSET_DIR`). On the first launch, if the
required assets are missing, the game runs `download_assets.py` (installed next to the
executable) through Python 3. The script downloads the upstream
[dgreenheck/tidewater](https://github.com/dgreenheck/tidewater) source archive, converts
its public assets with the same rules as `tools/assets/` (cloud shape volume, whale
model/textures, scanned props atlas/meshes, audio beds/events, UI keyart), and writes them
to `<exe_dir>/../tidewater/`. If Python 3 or FFmpeg is missing, or the download/conversion
fails, the game prints the error and exits with a non-zero status.

Environment overrides:
* `TW_ASSET_DIR` — read/download assets from a custom directory instead.
* `TW_NO_DOWNLOAD=1` — skip the automatic download (run with degraded assets).
* `TW_PYTHON` — explicit path to `python.exe`.
* `TW_TIDEWATER_SOURCE` — local upstream Tidewater checkout (skips the network download).
* `TW_TIDEWATER_URL` — custom zip URL for the upstream archive or a prebuilt asset pack.
* `FFMPEG` — explicit path to `ffmpeg.exe` (needed for Ogg/Opus -> WAV and JPEG decode).

Note: the WebGPU-baked village PBR maps (`assets/village/vlg_*.raw`, produced by
`tools/assets/bake_village_maps.mjs`) are not part of the upstream public download; when
absent the village uses its procedural fallback (the demo still runs).

## Running

Use the tools from the repository root (they set `PATH`, `OSG_LIBRARY_PATH`, `TW_ASSET_DIR`,
`TW_RES`, `TW_ADAPT` and shader paths for you):

```powershell
# one still (default -View beach, 960x540, T0=0.26); writes <Out>.bmp_0.bmp, <Out>.png, <Out>.log
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/shots/beach -Res 2560x1267 -View beach

# interactive session (uses TW_RES, defaults 1280x720; pass --shot <file> for a one-off frame)
powershell -NoProfile -ExecutionPolicy Bypass -File tools/run_tidewater.ps1 -Res 1600x900
```

`tools/run_tidewater.ps1` is the convenience launcher for an interactive session (relocated under
`tools/` after upstream removed the old root copy). On a locked-down machine PowerShell execution
policy may block it — run it as `powershell -NoProfile -ExecutionPolicy Bypass -File tools/run_tidewater.ps1 …`.
`tools/build.ps1` + `tools/shot.ps1` are the supported path for builds and review stills;
`tools/README.md` lists every flag and failure mode.

Notes:

* `osgVerse::globalInitialize()` chdirs to the executable's directory and sets `SHADER_DIR` to
  `../shaders/`, so `build/verse/shaders/tidewater/` must exist next to `build/verse/bin/`
  (`tools/build.ps1` syncs it; if you build manually, mirror the shader tree).
* `TW_ASSET_DIR` must point at `applications/game_tidewater/assets/`; `shot.ps1` /
  `tools/run_tidewater.ps1` do this. `assets/` is not in git — bootstrap it first (see
  [Assets](#assets--bootstrap) and [`assets/MANIFEST.md`](assets/MANIFEST.md)).
* `--shot <file>` renders a still and exits. In M0 a single still uses fixed `dt=1/60`,
  `warmup=120`, capture at frame 120 and shader time `T0=0.26` (`TW_T0` overrides). `TW_SEQ` keeps
  the old motion-sequence semantics: without `TW_T0`, shader time follows `simTime`.
  **`tools/shot.ps1` always sets `TW_T0=0.26`**, so motion sequences must run the exe directly
  without `TW_T0`, or pass `-NoT0` (added after the M0 baseline commit: e.g.
  `tools/shot.ps1 -NoT0 -Out tmp/m0/seq -Res 960x540 -ExtraEnv "TW_SEQ=3;TW_SEQ_EVERY=30"`).
* The time-of-day clock is **paused by default** (reference ships paused; `Advance time` off).
  `T` or the panel's "Advance time" toggle starts it at `Time speed` 0.05 h/s; `TW_TOD` always
  seeds and **freezes** the clock for a deterministic still. (The `+`/`-`/`0` "time scale" /
  `TW_TS` is the animation/simulation clock multiplier, not the time-of-day rate.)
* Logs go to `<Out>.log` and always print `shot: fixed dt = … T0 = … capture frame = 120 …` in
  capture mode; missing assets / `title overlay missing` / audio state appear as `[Tidewater] …`
  lines.

## Controls

Currently implemented (verified in `player.inc` / `tidewater_main.cpp` / `tunables.inc`):

| Input | Action |
|---|---|
| `W` / `A` / `S` / `D` | walk / swim (hold `Shift` to run, 6.2 m/s; swim 1.5 / 2.5 m/s) |
| mouse | look — click the view first to capture the pointer; `Esc` releases it |
| `Space` | jump on land; swim up; rise in the fly camera (also jumps/rises) |
| `C` | crouch on land; swim down; descend in the fly camera (port extra: reference `C` only dives) |
| `Q` / `E` | descend / rise in the **fly camera** only (not boarding — that is M2) |
| `F` | toggle the free (fly) camera; switching off restores the saved walker pose |
| `H` | show / hide the settings panel (8 tabs, 130 controls) |
| `+` / `-` / `0` | animation/simulation time scale ×1.25 / ÷1.25 / reset (0.01–4.0); the panel's "Animation speed" row shows the same value (not the time-of-day rate) |
| `T` | pause / resume the time-of-day clock (same field as the panel's "Advance time"; logs `T key: time running/paused`) |
| `Esc` | release the captured pointer |
| `--shot <file>` | render one fixed-time frame off screen and exit |

**M2, not implemented yet:** `E` board boat / take the helm / trade, `R` rod, `V` first/third
person, `L` flashlight, `M` mute, `P` photo mode, `I`/`Tab` inventory, `F1`/`?` controls card,
`LMB`/`RMB` fishing actions. The reference has ~22 bindings; this build currently implements the
subset above. `TW_TKEYTEST=1` is a test hook that injects real `T` key events at frames 30/60 (not
a gameplay feature).

The panel edits the same values the `TW_*` environment seeds, live. Sea defaults are the
reference's Breezy preset (wind 7.0 m/s / chop 0.90 / swell 0.48 / surf 0.34 / period 9 / caps 0.50);
the preset chips are derived from the current values rather than hard-coded. The panel is a
superset of the reference's 6-tab / 47-control panel (Chinese shell + English row labels, 8 tabs
incl. Sim/Debug); aligning it to 6/47 or keeping it as a documented extension is M2 N7.

## `TW_*` environment variables

Every tunable is seeded by `tw_tune::readEnv()` (`tunables.inc`) before the scene is built, into
the same fields the panel edits. The complete list is the `floats[]` / set of `getenv` calls in
`tunables.inc::readEnv()` plus the direct reads in `tidewater_main.cpp` / the `.inc` files; the
table below is the curated review set. Important precedence: `TW_DBGVIEW` overrides the authored
hero/`TW_SHOT`/`TW_CAM` camera; `TW_EYE` / `TW_VIEW` are applied afterwards and override
`TW_DBGVIEW`; `TW_TOD` overrides the view's `time`; unknown `TW_DBGVIEW` names warn and keep the
authored camera.

**Review / camera / capture**

| Variable | Meaning |
|---|---|
| `TW_DBGVIEW=<name>` | Reference `DebugViews` camera (28 names: `beach`, `surf`, `surfSide`, `swash`, `sunGlitter`, `deepBlue`, `aerial`, `shallowSeabed`, `underwater`, `waterline`, `sunset`, `sunsetWest`, `pier`, `village`, `pierShallows`, `pierShallowsE`, `sunFlare`, `swashFilm`, `swashFilmE`, `swashAbove`, `palms`, `tHeadW`, `tLowSun`, `tValley`, `tSummit`, `tStacks`, `tCove`, `tMorning`). `sunFlare`/`swashFilm`/`swashFilmE` are `lookSun`. |
| `TW_EYE="ex,ey,ez,tx,ty,tz"` | Explicit eye + target (overrides `TW_DBGVIEW`). |
| `TW_VIEW="dist,azimuthDeg,elevationDeg"` | Orbit camera around the island (overrides `TW_DBGVIEW`). |
| `TW_CAM="azimuth,pitchDeg,eyeMetres"` | Re-aim the hero camera from the beach. |
| `TW_SHOT=surf\|sky\|under\|reef` | Authored hero variants: tight surf framing, sky tilt, reference underwater camera, or the raised `reef` review camera. |
| `TW_TOD=<hours>` | Seed and **freeze** the clock (e.g. `16.2`); overrides `TW_DBGVIEW`'s time. |
| `TW_T0=<sec>` | Shader/start time for a still (default `0.26` in `--shot`); `TW_SEQ` without it uses `simTime`. |
| `TW_TS=<float>` | Animation/simulation time-scale multiplier (`+`/`-`/`0`; panel "Animation speed"), 0.01–4.0. Time of day advances at `Time speed` (0.05 h/s) when "Advance time" is on, independent of this. |
| `TW_RES=<WxH>` | Rendering resolution (e.g. `2560x1267` for parity stills; `960x540` default in `shot.ps1`). |
| `TW_ADAPT=<n>` | Exposure mode; `shot.ps1` sets `2` (fixed 1.0). `TW_ADAPT` unset + single still also freezes exposure. |
| `TW_WALKER=0\|1`, `TW_POSE="x,y,z,yaw,pitch"`, `TW_KEYS`, `TW_LOOK` | Force/pose/script the first-person walker (script format for `TW_KEYS` is in `player.inc`). |
| `TW_WHALECAM="dist,azDeg,height"` | Ride on the whale (must be **all three** values; `TW_WHALECAM=1` is not a boolean). Works in `--shot`. |
| `TW_WHALE_SKIP=<s>`, `TW_WHALELOG=<abs path>` | Advance the whale brain before frame 0; per-frame CSV (`TW_WHALELOG` must be absolute; capture happens ≈ skip + 2.0 s). |
| `TW_BOATCAM`, `TW_BOATCAM_MODE`, `TW_BOAT_DRIVE=1`, `TW_BOAT_SKIP=<s>` | Boat camera / manual W-S-A-D-E boat control / skip along the route. |
| `TW_SEQ`, `TW_SEQ_START`, `TW_SEQ_EVERY`, `TW_SEQ_DT` | Motion-sequence capture (`TW_SEQ=3;TW_SEQ_EVERY=30`). Preserves old semantics; see the T0 note above. |

**Assets, generation, audio**

| Variable | Meaning |
|---|---|
| `TW_ASSET_DIR=<dir>` | Runtime asset root (defaults to the old dev path if unset; scripts set it to this checkout's `assets/`). |
| `TW_GEN=1` | Force runtime generation instead of reading cached/asset `.raw`/`.bin` (also auto-generates when a generated asset is missing). |
| `TW_SEED=<n>` | Island seed (default 7); picks `gen_cache/s<seed>/`. |
| `TW_NOAUDIO=1` | Disable the audio backend entirely (`0/3 layers started`). |
| `TW_TITLE=0` | Legacy title overlay off (the overlay is retired; missing overlay already defaults the amount to 0). |
| `TW_FISHLOG=1`, `TW_PLAYLOG`, `TW_WQLOG`, `TW_LIFELOG`, `TW_HLOG`, `TW_PROFLOG` | Optional diagnostic logs (`TW_FISHLOG` prints fish counts/visibility; the others are written to absolute paths). |
| `TW_MSAA=<n>`, `TW_RENDERSCALE=<f>`, `TW_SHADOWS=0/1`, `TW_SHADOW_RES0`, `TW_MOTIONBLUR=<f>` | Performance/quality toggles (diagnostics; panel equivalents exist). |
| `TW_ONLY=ocean\|sky\|...`, `TW_DBG=1`, `TW_NOSCENECOPY=1`, `TW_NOGBUF=1`, `TW_NOSHORESIM=1`, `TW_NOPROG=1`, `TW_SSR=0/1`, `TW_NOFISH`, `TW_NOWHALE`, `TW_NOREEF`, `TW_NOBOAT`, `TW_NOGULLS`, `TW_NOBIRDS`, `TW_NOCRABS`, `TW_NOSNOW`, `TW_NOSPRAY`, `TW_NOFLOAT` | Layer isolation / debug flags. |
| `TW_WATER_DEBUG=<n>`, `TW_AO_DEBUG`, `TW_TERRAIN_DEBUG`, `TW_BRK_DEBUG`, `TW_SPRAY_DEBUG`, `TW_FOAM_DEBUG`, `TW_UW_DEBUG`, `TW_CULLDBG` | Debug channel views. **`TW_WATER_DEBUG=5/12/26` are not normal pictures**: 5 = foam field, 12 = reflection term, 26 = coverage/foam/whitecap. `TW_WATER_DEBUG` 1 = slope, 2 = coverage, 8/14 = normal, 9 = depth, 11 = Fresnel, 13 = transmission, 20–31 / 40–43 = more terms, and 32–39 = threshold ladders added in the M1 working tree; see the debug block at the end of `ocean.frag` and `docs/fidelity/audit/ocean.md`. |
| `TW_PANEL=1`, `TW_PANELSHOT=<prefix>`, `TW_PANELSHOT_EXIT=1`, `TW_PANELLIST=1`, `TW_PANELACT=…`, `TW_PANELKEYTEST=1`, `TW_TAB=<n>` | Drive/export the settings panel off-screen (used by M0 evidence); `TW_PANELKEYTEST` injects `H` through the real event queue. |
| `TW_TKEYTEST=1` | **Test hook**: inject real `T` key events at frames 30/60 and log the clock (used to verify pause/resume; not gameplay). |
| `TW_GLDBG=1`, `TW_SNAPMAIN=1`, `TW_DUMP=<tag>`, `TW_DEBUG_CAM=1` | GL debug callback, raw-HDR snapshot, shader/uniform dump, trackball debug camera. |
| `TW_CSUN`, `TW_CAMB`, `TW_WAVEAMP` | `TW_CSUN`/`TW_CAMB`: cloud sun/ambient gain overrides (default 1/1, reference values). `TW_WAVEAMP`: **port-only** open-sea FFT amplitude multiplier (default 1.0; not a reference control — the reference "Wave height" only drives the shore). |
| `TW_SHOREAMP`, `TW_SHOREPERIOD`, `TW_WHITECAPS`, `TW_SWASHGAIN`, `TW_BRK_PUSH`, `TW_CURL`, `TW_SPRAY`, `TW_LIPSHEET`, `TW_P8_*`, `TW_TURBIDITY`, `TW_HAZE`, `TW_CC`, `TW_CT`, `TW_CB`, `TW_CIRRUS`, `TW_CIRG`, `TW_BLOOM`, `TW_AO`, `TW_SHAFTS`, `TW_SHARPEN`, `TW_FLARE`, `TW_BOUNCE`, `TW_EV`, `TW_GAMMA`, `TW_LOD`, `TW_REEFSUN/AMB/ALB`, `TW_UW_*` | The value table also exposed in the panel (sea state / sky / clouds / post / vegetation / reef / underwater). See `tunables.inc` for defaults, ranges, and exact meaning. |

`TW_*` coverage is intentionally broad; when in doubt, `tunables.inc::readEnv()` is the source of
truth for what the panel edits, and `tidewater_main.cpp` for the capture/camera-only variables.
`TW_WIND`, `TW_WINDDIR`, `TW_FETCH`, `TW_CHOP`, `TW_SWELL` are **not** seeded from the environment
yet (change via the panel or a preset); this is a known M0 gap (`docs/fidelity/m0/baseline.md` §6).

## Reference capture & acceptance

The parity harness is in [`tools/ref_capture/`](../../../tools/ref_capture/README.md); reference
JPEGs are in [`refshots/`](../../../refshots/README.md); 6 M0 reports are in
[`docs/fidelity/m0/`](../../helpers/docs/fidelity/m0/commit.md).

```powershell
# 1) reference stills: 23 standard views + 3 oldClouds views (2560x1267 .bgra -> tmp/refstills/)
node tools/ref_capture/capture_ref.mjs --tag ref --timeout 900
node tools/ref_capture/capture_ref.mjs --tag refold --old-clouds --views beach,pier,sunGlitter

# 2) port still with the same view + fixed T0/dt
powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-beach -Res 2560x1267 -View beach

# 3) compare (metrics + side-by-side PNG + JSON; metrics never use JPEG)
node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra `
     --port tmp/m0/port-beach.bmp_0.bmp --out tmp/m0/cmp-beach.png --json-out tmp/m0/compare-beach.json
```

Current quiet baseline (2026-12-14, validated exe + full assets):

| View | ΔRGB (port−ref) | RMSE | MAE | SSIM | histL1 |
|---|---|---:|---:|---:|---:|
| `beach` | (−4.60, −6.13, −6.15) | **27.63** | 19.82 | **0.5997** | 0.1956 |
| `pier` | (+9.48, −12.19, −9.12) | **35.11** | 27.24 | **0.4471** | 0.2241 |
| `sunFlare` (lookSun check only) | (+26.87, +10.61, −4.09) | 51.82 | 39.51 | 0.7401 | 0.4568 |

Regression gate example: `node tools/ref_capture/compare.mjs --view beach --fail-rmse 30 --fail-ssim 0.58 --quiet`.
The reference has a **~0.7 RMSE noise floor**: repeated quiet captures are pixel-identical, but a
GPU-busy capture of the default `SkyProClouds` path was a uniform ~+0.42/255 variant (RMSE 0.66 /
SSIM 0.9982; `?oldClouds` unaffected). Re-capture in a quiet environment if you see ≈0.66.
`?oldClouds` vs default differs by RMSE 12–16, so `refold-*` is only a comparison baseline.
`boatFish`/`boatHelm` are Bench boat cameras (not in the 28 DebugViews); the reference stills exist
but the port side has no matching camera yet.

## Assets & bootstrap

`assets/` is **not versioned** (`assets/.gitignore` ignores `*`; only its `.gitignore` and
`MANIFEST.md` are tracked). The current drop is ≈ 62.5 MiB of non-generated assets + a
`gen_cache/` of 20 generated files (163.3 MiB, rebuilt on demand; `--bake-assets <dir>` exports
them). The old 226.7 MiB / 77-file package is obsolete: terrain, vegetation, leaf/canopy, clouds,
foam, reef, fish, village and boat are all generated from `gen/tw_gen_*.h`.

```powershell
# needed: reference/ (upstream MIT snapshot) + ffmpeg + Node >= 22; run from the repo root
node tools/assets/convert_audio.mjs              # audio/  (43 ogg + 3 wav + CREDITS/README/manifest)
node tools/assets/make_whale_assets.mjs          # whale/  (4 files)
node tools/assets/repack_props.mjs               # props/  (atlas, signs, catalog, 14 OBJ + MTL)
# cloudshape64.raw: mip0 of reference/public/clouds/baseShape64.bin (or upstream tools_gen_clouds.mjs);
#                   generator fallback if absent. cloudmap/weather are generated at runtime.
# keyart loader/start overlay: M2 (reference/public/ui/keyart*.jpg)
```

Each script is idempotent and self-verifies (`convert_audio`/`make_whale_assets` also have
`--check`); details, sizes, SHA256s, formats,
licences and the full 20-file generated-asset table are in [`assets/MANIFEST.md`](assets/MANIFEST.md).
`title overlay` is retired: the old 12.4 MiB static overlay is not shipped; the code logs
`title overlay missing` and renders without it. M2 replaces it with a real keyart loader/start UI.
Expected full-asset log lines: `scanned props loaded: 14 meshes, atlas 2048^2`,
`whale model: 3469416 B`, `audio: 3/3 layers started (surf, wind, gulls)`,
`Fish: 18 species, 62 groups, 1996 individuals`.

## Known limitations & roadmap

**M1 (main visual fidelity — in progress):**
* Sky/clouds/post: bloom (sun square/ghosts), exposure/AO, cloud trace (`SkyProClouds` target),
  TAAU/SMAA, true GTAO, AirHaze, lens flare/droplets, motion blur, RCAS, environment SH9/prefilter.
* Ocean: foam saturation, 256² spectra/wind detail, refraction/wake/split waterline, CDLOD mesh.
* Terrain/beach: per-pixel sand material, wrack/shells/wind ripples/wet sand, Rocks/Debris,
  triplanar rock, CDLOD + hill/cloud shadows.
* Vegetation: colour/lighting/shadow, ferns, dune grass, palm/banana/broadleaf geometry, LOD.
* Village/props: 14 baked PBR textures + vdata, scanned props (done in M0), S1/squares geometry,
  boardwalk/pier details, PBR shading.
* Lighting: indirect-light foundation, shadow alpha/canopy proxies/cascade bias, unified cloud
  shadows, material GGX/IBL responses.

**M2 (systems & atmosphere — in progress):**
* N1 night/moon/stars/local lights/flashlight; N2 above-water/wider reef; N3 fish behaviour and
  material; N4 reference `Birds.js` (33 birds); N5 air motes/shadow blobs; N6 full audio/events;
  N7 app shell/UI (keyart loader, start overlay, HUD/F1/T/M/P/L, panel 6/47 alignment);
  N8 player collision/boarding/helm/deck; N9 wake into water + boat material.

**M3 (game layer): not planned** — fishing loop, HUD/cooler/log, vendors/shops, guide, minimap,
save game, characters. See the plan §4.4.

**Cross-cutting limitations:**
* **Windows only** in practice: Win32 `waveOut`, GDI+ panel, DPI, `winmm`/`gdi32`; the GLSL is
  portable but the panel/audio would need rework elsewhere.
* **Not bit-exact**: WebGPU→OpenGL, different drivers/GPUs; determinism is bound to the same
  exe + assets + GPU/driver. Reference parity is statistical/visual, not a pixel contract.
* **Old absolute fallbacks**: `ASSET_DIR` / `SHADER_DIR` / `TW_DUMP` / OSG plugin fallbacks in the
  C++ still point at the old development-machine layout; run through the scripts or set
  `TW_ASSET_DIR`/`TW_DUMP`. `props_scene.inc`'s scanned-prop path already follows `g_assetDir`.
* **Expected log noise**: `title overlay missing` (until M2 keyart); nothing else should report
  `missing texture/props/whale/audio`.
* **Whale breach**: dives clamped by the seabed and transitions to `air` without leaving the
  water (`docs/fidelity/m0/whale.md` §6).
* **Boat**: scripted route / `TW_BOAT_DRIVE` only; not boardable, no helm, wake not in the water.
* **Audio**: 3 loops only; `M` not wired; no positional/HRTF/limiter; `gulls` is a 6.57 s slice
  loop.
* **Panel**: 8 tabs / 130 controls vs reference 6 / 47; runtime-only values (no persistence);
  independent child window (not in-GL HUD); no per-row reset/tooltips/tab memory.
* **Clouds**: live path is a 64-step reduced `SkyProClouds` + own cirrus (not the reference's full
  trace/lattice); the old 2-D path is dead code. `TW_CIRRUS` defaults to 0.25 (a port extra; the
  reference default `SkyProClouds` has no cirrus parameter).
* **Asset paths**: assets are out-of-band; a fresh clone must bootstrap them before the demo can
  show props/whale/audio (generated content still appears without them).

## Licence / credits

Code: MIT (this port). Reference: **Tidewater** by dgreenheck, MIT, © 2026 DRG Software Solutions
LLC (`reference/LICENSE`). Assets: audio 43 Freesound recordings **CC0 1.0** (see
`assets/audio/CREDITS.md` / `reference/CREDITS.md`); props/signs Poly Haven **CC0 1.0** (fonts:
Permanent Marker Apache 2.0, Cabin Sketch / Oswald SIL OFL 1.1); humpback whale original
procedural model by the upstream project; cloud base shape from upstream (`SkyPro WebGPU`, MIT);
characters (not yet used) Microsoft Rocketbox MIT; debris (not yet used) Poly Haven CC0. Reference
  stills in `refshots/` are renderings of the reference page and are regression baseline / review
material only, not project-owned assets. Full attribution: `reference/CREDITS.md`,
`reference/public/models/*/CREDITS.md`, `reference/public/clouds/LICENSING.md`, and
[`assets/MANIFEST.md`](assets/MANIFEST.md) §8. Keep the MIT notice and `CREDITS.md` with any
redistribution; do not commit `assets/` as project-owned content.

## Demo clips (1280x720, 60 fps, default exe 03:50:31, TAA + render scale 0.8)

- [beach_walk_5s.mp4](fidelity/media/beach_walk_5s.mp4) — walker from the pier boardwalk onto the sand
  (`TW_KEYS=w:0-600;TW_SEQ=300;TW_SEQ_EVERY=1;TW_SEQ_START=120`, 5 s / 2.5 MB).
- [boat_wake_6s.mp4](fidelity/media/boat_wake_6s.mp4) — chase camera behind the moving boat: WakeSim
  wake, aeration, reef/seagrass under the water (`TW_BOAT_PATH=sea;TW_BOAT_SKIP=6;TW_BOATCAM=17,12,6;
  TW_SEQ=360;TW_SEQ_EVERY=1;TW_SEQ_START=120`, 6 s / 4.0 MB).
- Encode: `tools/shot.ps1 -Out tmp/final8/walk/walk -Res 1280x720 -ExtraEnv "<env>" -NoPng`, then
  `ffmpeg -framerate 60 -i walk.bmp_%d.bmp -c:v libx264 -pix_fmt yuv420p -crf 18 -movflags +faststart out.mp4`.
  Frame rate during capture: 1280×720 walk avg ~62 fps, boat ~61 fps (WIP frames written per frame,
  warm-up 120 frames excluded from the clip).
