# Game_HumanSculpt

Starter application for the osgVerse procedural character / face-sculpting
workflow, built on Meta's **Momentum Human Rig (MHR) v1.2.2** (Apache-2.0).

Current scope (M0 + M1 + M2):

- loads `assets/models/Characters/mhr/mhr_base_v1.mhrc`, a compact custom
  format (7,649,678 bytes = 7.30 MiB) containing the MHR LOD0 base mesh, UVs,
  skeleton, top-4 skin weights and all 117 embedded shape vectors
  (45 identity + 72 facial expression, 12-bit quantized);
- creates an `osgVerse::PlayerAnimation` from the index-based
  `JointBinding` / `MeshBinding` API and lets its OZZ skinning drive the
  rendered mesh (rest pose);
- CPU morph layer (`MhrMorphDeformer`): evaluates the 45 identity and 72
  expression vectors, recomputes area-weighted normals (shared across UV
  seams), expands to render vertices and injects the result into the OZZ
  submesh buffers through `PlayerAnimation::MeshModifierFunc` before skinning;
  recomputation is lazy/generation-tracked so unchanged frames cost nothing;
- **M2 body parameters** (`BodyParameters` + `MhrMorphDeformer`):
  - 55 sliders: 29 high-level body/limb/head sliders adapted from Humanoit
    (`frame`, `fullness`, `muscle`, `shoulders`, `chest`, `bust`, `waist`,
    `hips`, `seat`, `depth`, lengths, limb girths, `neck*`, `headSize`, ...)
    plus 26 direct identity detail sliders covering all remaining MHR identity
    dimensions (45/45 reachable);
  - identity mapping + regional anatomical sculpt masks (arms/legs/neck/torso)
    + smooth rest-skeleton bone-length/head/hand scaling; the matching bind
    pose is pushed to `PlayerAnimation::updateBindPose()` so OZZ skinning stays
    self-consistent;
  - height slider fits the final mesh to the requested height (145–210 cm) and
    anchors the lowest vertex on the floor;
  - six presets (`neutral`, `slim`, `athletic`, `curvy`, `heavy`, `anime`)
    loaded/overridable from `assets/models/Characters/mhr/mhr_body_params.json`;
  - seeded random body generation (`N` / `--body-preset random --body-seed`),
    undo/redo (`Ctrl+Z` / `Ctrl+Y`), and project JSON save/load (`--project`;
    default `<exe>/../humansculpt/project.json`, auto-saved on exit in
    interactive mode);
- displays the character + ground grid + HUD in a Y-up viewport;
- optional `--skeleton` draws the PlayerAnimation skeleton via
  `applyTransforms()`.

## Run

```bat
cmake --build D:/Projects/osgVerse/verse-build/compat_x64 --config Release --target osgVerse_Game_HumanSculpt
D:/Projects/osgVerse/verse-build/compat_x64/bin/osgVerse_Game_HumanSculpt.exe
```

Body-mode options: `--body-preset <neutral|slim|athletic|curvy|heavy|anime|random>`,
`--body "<slider>=<value>;..."`, `--body-seed <n>`, `--project <file.json>`,
`--verify-body`, `--skeleton`, `--no-hud`.

M1 raw-morph compatibility options: `--morph
<neutral|identity|expression|mix|random-identity|random-expression|random-mix>`,
`--morph-seed <n>`, `--morph-scale <f>`, `--verify-morph`.

Common options: `--model <file.mhrc>`, `--no-hud`, `--agent*` automation (see
`pipeline/Utilities.h`). If the installed asset is missing, the app also falls
back to the source-tree asset recorded at build time
(`HUMANSCULPT_MODEL_SOURCE`).

M2 interactive keys (default mode): `Up/Down` select slider, `Left/Right`
adjust (hold `Shift` for x5), `0` reset, `1`–`6` presets, `N` new seeded random
body, `Ctrl+Z`/`Ctrl+Y` undo/redo, `R` reset camera, `Esc` quit.

M1 legacy `--morph` mode keys: `0` neutral, `1` identity, `2` expression, `3`
identity+expression, `4/5/6` random identity / expression / mixed, `R` reset
view, `Esc` quit.

## Verification

```sh
D:/Projects/osgVerse/verse-build/compat_x64/bin/osgVerse_Game_HumanSculpt.exe --verify-morph
D:/Projects/osgVerse/verse-build/compat_x64/bin/osgVerse_Game_HumanSculpt.exe --verify-body
```

`--verify-morph` checks the 12-bit quantization bound (0.0086 mm vs 0.05 mm
limit), exact raw-neutral base match, finite/unit-normal morph results and
bounds for identity/expression/mixed presets, plus raw deform timing.

`--verify-body` checks 45/45 identity dimension coverage, neutral height/floor
and bind-pose consistency, all six presets, all 55 sliders at their extremes
(84 cases: finite, unit normals, non-zero effect, bind error < 1e-3), and
typical body edit timing (~3.6 ms on this machine).

## Data size measurement

MHR v1.2.2 assets were tested from the official release:

| Source / derived | Size |
| --- | ---: |
| `assets.zip` (full, all LODs + FBX + correctives) | 198,943,157 bytes |
| `mhr-assets-v1-common.zip` (`rig.npz`) | 241,332 bytes zipped / 4,517,218 unpacked |
| `mhr-assets-v1-lod0.zip` (`lod0.npz`) | 105,456,872 bytes zipped / 2,764,132,222 bytes unpacked |
| `lod0.npz` shape vectors (117) | 98.6 MB float32 |
| `lod0.npz` pose correctives (3000) | ~2.5 GB float32 |
| our compact `mhr_base_v1.mhrc` | **7,649,678 bytes (7.30 MiB)** |

Because the compact render/sculpt base is below the 10 MB single-file limit,
it lives in `assets/models/Characters/mhr/`. If later foundation data (pose
correctives, extra LODs, textures) must be shipped, it is over the limit and
should follow the `Game_Tidewater` / `Valdrada` first-launch downloader
pattern instead of being committed.

## Packing

`tools/pack_mhr.py` regenerates the archive from an extracted MHR assets
folder (`rig.npz`, `lod0.npz`):

```sh
python applications/game_humansculpt/tools/pack_mhr.py \
  --assets path/to/mhr/assets --out assets/models/Characters/mhr/mhr_base_v1.mhrc
```

The payload is quantized (positions u16, UV u16, weights u16 top-4, shape
vectors 12-bit signed with per-vector scale) and xz-compressed; the loader
uses `osgVerse::decompressData()` from `readerwriter/Utilities.h`.

## Credits / licenses

- MHR assets: Meta Momentum Human Rig v1.2.2, Apache-2.0 (`LICENSE.txt`,
  `NOTICE.md` next to the compact asset).
- Body slider mapping, regional sculpt formulas, region masks and presets are
  adapted from [Humanoit](https://github.com/azakhary/humanoit), MIT license;
  see [`HUMANOIT_NOTICE.md`](HUMANOIT_NOTICE.md).

## Development plan

See [`DEVELOPMENT_PLAN.md`](DEVELOPMENT_PLAN.md) for the staged character
parameterization and face-sculpting roadmap.
