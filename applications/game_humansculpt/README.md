# Game_HumanSculpt

Starter application for the osgVerse procedural character / face-sculpting
workflow, built on Meta's **Momentum Human Rig (MHR) v1.2.2** (Apache-2.0).

Current scope (M0 + M1):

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
- displays the character + ground grid + HUD in a Y-up viewport;
- optional `--skeleton` draws the PlayerAnimation skeleton via
  `applyTransforms()`.

## Run

```bat
cmake --build D:/Projects/osgVerse/verse-build/compat_x64 --config Release --target osgVerse_Game_HumanSculpt
D:/Projects/osgVerse/verse-build/compat_x64/bin/osgVerse_Game_HumanSculpt.exe
```

Options: `--model <file.mhrc>`, `--no-hud`, `--skeleton`, `--morph
<neutral|identity|expression|mix|random-identity|random-expression|random-mix>`,
`--morph-seed <n>`, `--morph-scale <f>`, `--verify-morph`, `--agent*`
automation (see `pipeline/Utilities.h`). If the installed asset is missing,
the app also falls back to the source-tree asset recorded at build time
(`HUMANSCULPT_MODEL_SOURCE`).

Interactive keys: `0` neutral, `1` identity preset, `2` expression preset,
`3` identity+expression preset, `4/5/6` new seeded random identity /
expression / mixed vector, `R` reset camera, `Esc` quit.

## M1 verification

```sh
D:/Projects/osgVerse/verse-build/compat_x64/bin/osgVerse_Game_HumanSculpt.exe --verify-morph
```

The self-check reports the 12-bit quantization error bound (0.0086 mm vs
0.05 mm limit), exact neutral base match, finite/unit-normal morph results and
updated bounds for the identity/expression/mixed presets, plus deform timing
(sparse 2-vector interactive edit and dense all-117-vector stress case).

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

## Development plan

See [`DEVELOPMENT_PLAN.md`](DEVELOPMENT_PLAN.md) for the staged character
parameterization and face-sculpting roadmap.
