#!/usr/bin/env python3
"""Generate compact procedural PBR textures for Game_HumanSculpt.

MHR v1.2.2 ships without texture maps, so this script creates deterministic
procedural skin / eye / teeth textures and stores them as compressed WebP
files (decoded by osgdb_verse_webp) to keep the repository footprint small.

Outputs (in the folder passed with --out, default assets/models/Characters/mhr/textures):
  skin_albedo.webp   1024x1024 RGB   subtle mottled skin tone + micro pores
  skin_orm.webp      1024x1024 RGB   R=AO, G=roughness, B=metallic (glTF layout)
  skin_normal.webp   1024x1024 RGB   tangent-space normal map (pores/wrinkles)
  eye_albedo.webp     512x256  RGB   equirect sclera + iris/pupil at UV (0.5, 0.5)
  teeth_albedo.webp   512x512  RGB   ivory enamel with vertical tooth grooves
"""

import argparse
import math
from pathlib import Path

import numpy as np
from PIL import Image


def fbm(rng, size_hw, octaves=(4, 8, 16, 32, 64), weights=(0.45, 0.25, 0.15, 0.10, 0.05)):
    """Tileable value-noise fBm in [0, 1]."""
    h, w = size_hw
    acc = np.zeros((h, w), dtype=np.float32)
    for cells, weight in zip(octaves, weights):
        gh, gw = max(2, cells), max(2, cells)
        grid = rng.random((gh, gw), dtype=np.float32)
        ys = (np.arange(h, dtype=np.float32) + 0.5) * gh / h
        xs = (np.arange(w, dtype=np.float32) + 0.5) * gw / w
        y0 = np.floor(ys).astype(np.int32) % gh
        x0 = np.floor(xs).astype(np.int32) % gw
        y1 = (y0 + 1) % gh
        x1 = (x0 + 1) % gw
        ty = ys - np.floor(ys)
        tx = xs - np.floor(xs)
        ty = ty * ty * (3.0 - 2.0 * ty)
        tx = tx * tx * (3.0 - 2.0 * tx)
        v00 = grid[np.ix_(y0, x0)]
        v01 = grid[np.ix_(y0, x1)]
        v10 = grid[np.ix_(y1, x0)]
        v11 = grid[np.ix_(y1, x1)]
        top = v00 * (1.0 - tx)[None, :] + v01 * tx[None, :]
        bot = v10 * (1.0 - tx)[None, :] + v11 * tx[None, :]
        acc += weight * (top * (1.0 - ty)[:, None] + bot * ty[:, None])
    acc -= acc.min()
    mx = acc.max()
    return acc / mx if mx > 1e-6 else acc


def save_webp(array_u8, path: Path, quality: int):
    path.parent.mkdir(parents=True, exist_ok=True)
    img = Image.fromarray(array_u8, mode="RGB")
    img.save(path, format="WEBP", quality=quality, method=6)


def make_skin(out: Path):
    rng = np.random.default_rng(20261220)
    size = 1024
    low = fbm(rng, (size, size), (3, 6, 12, 24), (0.5, 0.25, 0.15, 0.10))
    mid = fbm(rng, (size, size), (32, 64, 128), (0.5, 0.3, 0.2))
    fine = rng.normal(0.0, 1.0, (size, size)).astype(np.float32)
    # micro pore speckles: sparse darker dots
    pores = (rng.random((size, size), dtype=np.float32) > 0.994).astype(np.float32)
    pores = np.clip(pores + 0.35 * fbm(rng, (size, size), (128, 256), (0.6, 0.4)), 0.0, 1.0)

    base = np.array([0.80, 0.64, 0.53], dtype=np.float32)  # sRGB base skin tone
    tone = 1.0 + 0.055 * (low - 0.5) + 0.020 * (mid - 0.5) + 0.006 * fine
    albedo = base[None, None, :] * tone[:, :, None]
    # subtle warm/red mottling and cooler shadows
    albedo[:, :, 0] += 0.035 * (low - 0.5) + 0.012 * (mid - 0.5)
    albedo[:, :, 1] += 0.010 * (low - 0.5)
    albedo[:, :, 2] += -0.020 * (low - 0.5) + 0.010 * (mid - 0.5)
    albedo *= (1.0 - 0.075 * pores)[:, :, None]
    albedo = np.clip(albedo, 0.0, 1.0)
    save_webp((albedo * 255.0 + 0.5).astype(np.uint8), out / "skin_albedo.webp", 88)

    # ORM: AO (R), roughness (G), metallic (B=0)
    ao = np.clip(0.96 + 0.04 * low - 0.03 * pores, 0.85, 1.0)
    rough = np.clip(0.56 + 0.10 * (low - 0.5) + 0.08 * (mid - 0.5) + 0.03 * fine, 0.34, 0.78)
    orm = np.stack([ao, rough, np.zeros_like(ao)], axis=-1)
    save_webp((np.clip(orm, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8), out / "skin_orm.webp", 86)

    # Normal map from a pore/wrinkle height field.
    height = 0.65 * mid + 0.35 * fbm(rng, (size, size), (96, 160, 256), (0.5, 0.3, 0.2)) - 0.25 * pores
    gx = np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)
    gy = np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)
    strength = 2.4
    nx = -gx * strength
    ny = -gy * strength
    nz = np.ones_like(nx)
    length = np.sqrt(nx * nx + ny * ny + nz * nz)
    normal = np.stack([nx / length, ny / length, nz / length], axis=-1)
    save_webp(((normal * 0.5 + 0.5) * 255.0 + 0.5).astype(np.uint8), out / "skin_normal.webp", 90)


def make_eye(out: Path):
    w, h = 512, 256
    rng = np.random.default_rng(20261221)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    # Equirect: u=0.5,v=0.5 is the forward direction (+Z). 512x256 is 2:1 so
    # angular pixels are square; iris radius ~26 degrees.
    dx = (xx + 0.5 - w * 0.5) / w * 2.0 * 180.0  # horizontal degrees
    dy = (yy + 0.5 - h * 0.5) / h * 180.0
    r = np.sqrt(dx * dx + dy * dy)
    theta = np.arctan2(dy, dx)
    sclera_noise = fbm(rng, (h, w), (4, 8, 16, 32), (0.4, 0.3, 0.2, 0.1))
    base = np.array([0.93, 0.91, 0.88], dtype=np.float32)
    albedo = np.ones((h, w, 3), dtype=np.float32) * base[None, None, :]
    albedo *= (0.97 + 0.05 * sclera_noise)[:, :, None]
    # faint veins away from the iris
    vein = np.clip(np.sin(theta * 11.0 + 4.0 * sclera_noise) * 0.5 + 0.5, 0.0, 1.0)
    vein = np.clip((vein - 0.90) * 8.0, 0.0, 1.0) * np.clip((r - 48.0) / 60.0, 0.0, 1.0)
    albedo[:, :, 0] -= 0.10 * vein
    albedo[:, :, 1] -= 0.20 * vein
    albedo[:, :, 2] -= 0.20 * vein
    # iris: blue-grey with radial fibers and dark limbal ring
    fibers = fbm(rng, (h, w), (16, 32, 64), (0.45, 0.35, 0.2))
    iris_m = np.clip((42.0 - r) / 3.0, 0.0, 1.0)
    iris_col = np.stack([0.24 + 0.16 * fibers + 0.02 * np.sin(theta * 37.0),
                         0.42 + 0.20 * fibers + 0.02 * np.sin(theta * 23.0),
                         0.52 + 0.22 * fibers], axis=-1)
    limbal = np.clip((r - 31.0) / 7.0, 0.0, 1.0)
    iris_col *= (1.0 - 0.72 * limbal)[:, :, None]
    albedo = albedo * (1.0 - iris_m)[:, :, None] + iris_col * iris_m[:, :, None]
    # pupil
    pupil = np.clip((15.0 - r) / 2.0, 0.0, 1.0)
    albedo = albedo * (1.0 - pupil)[:, :, None] + 0.02 * pupil[:, :, None]
    # subtle catchlight
    glint = np.clip(1.0 - np.sqrt((dx + 11.0) ** 2 + (dy + 12.0) ** 2) / 4.5, 0.0, 1.0)
    albedo += 0.35 * glint[:, :, None]
    albedo = np.clip(albedo, 0.0, 1.0)
    save_webp((albedo * 255.0 + 0.5).astype(np.uint8), out / "eye_albedo.webp", 90)


def make_teeth(out: Path):
    size = 512
    rng = np.random.default_rng(20261222)
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    noise = fbm(rng, (size, size), (4, 8, 16, 32), (0.4, 0.3, 0.2, 0.1))
    fine = fbm(rng, (size, size), (64, 128), (0.6, 0.4))
    base = np.array([0.92, 0.89, 0.82], dtype=np.float32)
    albedo = np.ones((size, size, 3), dtype=np.float32) * base[None, None, :]
    albedo *= (0.94 + 0.08 * noise + 0.03 * (fine - 0.5))[:, :, None]
    # vertical grooves separating individual teeth (12 around the arch)
    groove = np.power(np.abs(np.sin(xx / size * math.pi * 12.0)), 12.0)
    albedo *= (1.0 - 0.18 * groove)[:, :, None]
    # gentle warm yellowing near the upper/lower edges (gum line)
    edge = np.clip(np.abs((yy / size) - 0.5) * 2.0, 0.0, 1.0)
    albedo[:, :, 2] -= 0.05 * edge
    albedo[:, :, 1] -= 0.02 * edge
    albedo = np.clip(albedo, 0.0, 1.0)
    save_webp((albedo * 255.0 + 0.5).astype(np.uint8), out / "teeth_albedo.webp", 90)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="assets/models/Characters/mhr/textures")
    args = parser.parse_args()
    out = Path(args.out)
    make_skin(out)
    make_eye(out)
    make_teeth(out)
    total = 0
    for p in sorted(out.glob("*.webp")):
        sz = p.stat().st_size
        total += sz
        print("[mhr-textures] %-20s %8d bytes" % (p.name, sz))
    print("[mhr-textures] total %.1f KB" % (total / 1024.0))


if __name__ == "__main__":
    main()
