#!/usr/bin/env python3
"""Download and bootstrap the runtime assets of the osgVerse Valdrada demo.

The C++ viewer reads the compiled city tiles, the landmark/elevated data, the
fleet/liberty GLB models and a few client data modules. None of them live in
the osgVerse repository; this script downloads them from the upstream Valdrada
project (https://github.com/mkturkcan/valdrada, MIT) and its compiled dataset
(https://huggingface.co/datasets/mehmetkeremturkcan/valdrada, v0.7.1) and
writes them to ``<exe_dir>/../valdrada`` (or ``--out DIR``) in this layout:

    <root>/tiles/       compiled city tiles + manifest.json + bridges.json
    <root>/data/        elevated.json, landmarks.json
    <root>/models/      fleet24/{taxi,suv,van}.glb, landmarks/liberty_statue_l0..l3.glb
    <root>/src/city/    cpLandData.js, cpFloraData.js, ... (from the v0.7.1 tag)

By default only the tiles around the viewer's default spawn (tile 1_5, center
768, -2816) are fetched: near tiles within 2048 m and far tiles within 10240 m
(~140 MB). Pass --full-tiles (or set VALDRADA_FULL_TILES=1) to download the
whole city (~3.3 GB), or use --source DIR / VALDRADA_SOURCE to copy from a local
Valdrada checkout (hard links are used when possible).

Environment:
    VALDRADA_SOURCE      local upstream Valdrada checkout (skips network)
    VALDRADA_HF_REVISION Hugging Face dataset revision (default v0.7.1)
    VALDRADA_FULL_TILES  set to 1 to download all tiles
    VALDRADA_FORCE       set to 1 to re-download existing files

Exits non-zero with a descriptive message on any failure so the C++ launcher
can stop and report the error. Requires Python 3.8+ and network access (unless
a local source is given).
"""

import argparse
import concurrent.futures
import json
import math
import os
import shutil
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

VERSION = "v0.7.1"
HF_REPO = "mehmetkeremturkcan/valdrada"
GITHUB_TAG = "v0.7.1"
CITY_FILES = [
    "cpLandData.js", "cpFloraData.js", "cpDrivesData.js", "cpReliefData.js",
    "cpRelief.js", "bryantParkData.js", "w125cData.js",
]
MODEL_FILES = [
    "fleet24/taxi.glb", "fleet24/suv.glb", "fleet24/van.glb",
    "landmarks/liberty_statue_l0.glb", "landmarks/liberty_statue_l1.glb",
    "landmarks/liberty_statue_l2.glb", "landmarks/liberty_statue_l3.glb",
]
DATA_FILES = ["elevated.json", "landmarks.json"]
DEFAULT_TILE = (1, 5)
DEFAULT_NEAR_RADIUS = 2048.0
DEFAULT_MACRO_RADIUS = 10240.0

REQUIRED_FILES = [
    "tiles/t_1_5.bin", "tiles/bridges.json",
    "data/elevated.json", "data/landmarks.json",
    "models/fleet24/taxi.glb", "models/fleet24/suv.glb", "models/fleet24/van.glb",
    "models/landmarks/liberty_statue_l0.glb",
] + ["src/city/" + f for f in CITY_FILES]


def log(msg):
    print("[valdrada-assets] " + msg, flush=True)


def fail(msg):
    print("[valdrada-assets] ERROR: " + str(msg), file=sys.stderr, flush=True)
    sys.exit(1)


def download_url(url, dst, timeout=120):
    req = urllib.request.Request(url, headers={
        "User-Agent": "osgVerse-Valdrada-AssetLoader/1.0",
        "Accept-Encoding": "identity",
    })
    with urllib.request.urlopen(req, timeout=timeout) as resp, open(dst, "wb") as fp:
        while True:
            chunk = resp.read(1024 * 256)
            if not chunk:
                break
            fp.write(chunk)
        expected = resp.headers.get("Content-Length")
    size = dst.stat().st_size if dst.exists() else 0
    if size <= 0:
        raise RuntimeError("empty response")
    if expected and expected.isdigit() and int(expected) != size:
        raise RuntimeError("incomplete download: got %d of %s bytes" % (size, expected))
    return size


def fetch_file(url, dst, force=False, retries=4):
    dst = Path(dst)
    if not force and dst.is_file() and dst.stat().st_size > 0:
        return dst.stat().st_size
    dst.parent.mkdir(parents=True, exist_ok=True)
    part = dst.with_name(dst.name + ".part")
    last_err = None
    for attempt in range(retries):
        try:
            if part.exists():
                part.unlink()
            size = download_url(url, part)
            os.replace(part, dst)
            return size
        except urllib.error.HTTPError as e:
            last_err = "HTTP %s %s" % (e.code, e.reason)
        except Exception as e:
            last_err = str(e)
        try:
            if part.exists():
                part.unlink()
        except Exception:
            pass
        if attempt + 1 < retries:
            time.sleep(1.0 + attempt * 2.0)
    raise RuntimeError("download failed for %s: %s" % (url, last_err))


def copy_local(src, dst, force=False, allow_link=True):
    src = Path(src)
    dst = Path(dst)
    if not src.is_file():
        raise RuntimeError("missing local source file: %s" % src)
    if not force and dst.is_file() and dst.stat().st_size == src.stat().st_size:
        return dst.stat().st_size
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        dst.unlink()
    if allow_link:
        try:
            os.link(src, dst)
            return dst.stat().st_size
        except Exception:
            pass
    shutil.copyfile(src, dst)
    return dst.stat().st_size


def find_source(path):
    root = Path(path)
    if (root / "client" / "public" / "tiles").is_dir():
        return root / "client" / "public", root / "client" / "src" / "city"
    if (root / "tiles").is_dir() and (root / "data").is_dir():
        city = root / "src" / "city"
        return root, city
    return None, None


def select_tiles(manifest, center_tile, near_r, macro_r, full):
    cx = center_tile[0] * 512.0 + 256.0
    cy = -(center_tile[1] * 512.0 + 256.0)
    selected = []
    for key, rec in manifest.get("tiles", {}).items():
        fname = rec.get("f") or ("t_" + key + ".bin")
        try:
            tx, tz = key.split("_")
            tx, tz = int(tx), int(tz)
        except Exception:
            continue
        if full:
            selected.append(fname)
            continue
        x = tx * 512.0 + 256.0
        y = -(tz * 512.0 + 256.0)
        if math.hypot(x - cx, y - cy) <= near_r:
            selected.append(fname)
    for key, rec in manifest.get("macros", {}).items():
        fname = rec.get("f") or ("far_" + key + ".bin")
        try:
            mx, mz = key.split("_")
            mx, mz = int(mx), int(mz)
        except Exception:
            continue
        if full:
            selected.append(fname)
            continue
        x = mx * 2048.0 + 1024.0
        y = -(mz * 2048.0 + 1024.0)
        if math.hypot(x - cx, y - cy) <= macro_r:
            selected.append(fname)
    return selected


def run_parallel(jobs, workers=8, label="files"):
    """jobs: list of (callable-thunk, description). Returns (done, bytes)."""
    total = len(jobs)
    if not total:
        return 0, 0
    done = 0
    total_bytes = 0
    failures = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        futs = {pool.submit(fn): desc for fn, desc in jobs}
        for fut in concurrent.futures.as_completed(futs):
            desc = futs[fut]
            try:
                total_bytes += fut.result()
                done += 1
            except Exception as e:
                failures.append("%s: %s" % (desc, e))
            if done and done % 25 == 0:
                log("  %s: %d/%d (%.1f MB)" % (label, done, total, total_bytes / 1048576.0))
    if failures:
        msg = "%d of %d %s failed:\n  - " % (len(failures), total, label) + "\n  - ".join(failures[:10])
        if len(failures) > 10:
            msg += "\n  - ... %d more" % (len(failures) - 10)
        raise RuntimeError(msg)
    return done, total_bytes


def build_from_source(source, out, force, args):
    pub, city = find_source(source)
    if pub is None:
        fail("VALDRADA_SOURCE is not a Valdrada checkout: " + str(source))
    log("using local upstream source: " + str(source))
    manifest_path = pub / "tiles" / "manifest.json"
    if not manifest_path.is_file():
        fail("missing local tile manifest: " + str(manifest_path))
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if args.tiles:
        tiles = list(args.tiles)
    else:
        tiles = select_tiles(manifest, args.center_tile, args.near_radius,
                             args.macro_radius, args.full_tiles or os.environ.get("VALDRADA_FULL_TILES") == "1")
    jobs = []
    for name in tiles:
        jobs.append((lambda n=name: copy_local(pub / "tiles" / n, out / "tiles" / n, force),
                     "tiles/" + name))
    jobs.append((lambda: copy_local(manifest_path, out / "tiles" / "manifest.json", force),
                 "tiles/manifest.json"))
    jobs.append((lambda: copy_local(pub / "tiles" / "bridges.json",
                                    out / "tiles" / "bridges.json", force), "tiles/bridges.json"))
    for name in DATA_FILES:
        jobs.append((lambda n=name: copy_local(pub / "data" / n, out / "data" / n, force),
                     "data/" + name))
    for name in MODEL_FILES:
        jobs.append((lambda n=name: copy_local(pub / "models" / n, out / "models" / n, force),
                     "models/" + name))
    for name in CITY_FILES:
        jobs.append((lambda n=name: copy_local(city / n, out / "src" / "city" / n, force),
                     "src/city/" + name))
    done, nbytes = run_parallel(jobs, workers=8, label="local copies")
    log("copied %d files (%.1f MB) from %s" % (done, nbytes / 1048576.0, pub))


def build_from_network(out, force, args):
    rev = os.environ.get("VALDRADA_HF_REVISION", VERSION)
    hf_base = "https://huggingface.co/datasets/%s/resolve/%s/" % (HF_REPO, rev)
    gh_base = "https://raw.githubusercontent.com/mkturkcan/valdrada/%s/client/src/city/" % GITHUB_TAG

    def hf_url(rel):
        return hf_base + rel.replace("\\", "/")

    log("Hugging Face dataset %s revision %s" % (HF_REPO, rev))
    manifest_dst = out / "tiles" / "manifest.json"
    fetch_file(hf_url("Content/tiles/manifest.json"), manifest_dst, force, retries=3)
    try:
        manifest = json.loads(manifest_dst.read_text(encoding="utf-8"))
    except Exception as e:
        fail("invalid tile manifest downloaded from Hugging Face: %s" % e)
    if args.tiles:
        tiles = list(args.tiles)
    else:
        tiles = select_tiles(manifest, args.center_tile, args.near_radius,
                             args.macro_radius, args.full_tiles or os.environ.get("VALDRADA_FULL_TILES") == "1")
    log("selected %d tiles%s" % (len(tiles), " (full city)" if args.full_tiles else ""))

    jobs = []
    for name in tiles:
        jobs.append((lambda n=name: fetch_file(hf_url("Content/tiles/" + n),
                                               out / "tiles" / n, force), "tiles/" + name))
    jobs.append((lambda: fetch_file(hf_url("Content/tiles/bridges.json"),
                                    out / "tiles" / "bridges.json", force), "tiles/bridges.json"))
    for name in DATA_FILES:
        jobs.append((lambda n=name: fetch_file(hf_url("Content/data/" + n),
                                               out / "data" / n, force), "data/" + name))
    for name in MODEL_FILES:
        jobs.append((lambda n=name: fetch_file(hf_url("Content/models/" + n),
                                               out / "models" / n, force), "models/" + name))
    for name in CITY_FILES:
        jobs.append((lambda n=name: fetch_file(gh_base + n,
                                               out / "src" / "city" / n, force), "src/city/" + name))
    done, nbytes = run_parallel(jobs, workers=8, label="downloads")
    log("downloaded %d files (%.1f MB)" % (done, nbytes / 1048576.0))


def main():
    ap = argparse.ArgumentParser(description="Download and bootstrap Valdrada runtime assets")
    ap.add_argument("--out", default=None, help="asset root output (default: <exe_dir>/../valdrada)")
    ap.add_argument("--source", default=None, help="local upstream Valdrada checkout (skips download)")
    ap.add_argument("--full-tiles", action="store_true", help="download all city tiles (~3.3 GB)")
    ap.add_argument("--center-tile", default="%d,%d" % DEFAULT_TILE,
                    help="default spawn tile tx,tz used for the core tile selection")
    ap.add_argument("--near-radius", type=float, default=DEFAULT_NEAR_RADIUS,
                    help="near-tile radius in metres around the default spawn")
    ap.add_argument("--macro-radius", type=float, default=DEFAULT_MACRO_RADIUS,
                    help="far-tile radius in metres around the default spawn")
    ap.add_argument("--tiles", default=None,
                    help="comma-separated explicit tile filenames (e.g. t_1_5.bin,far_0_2.bin)")
    ap.add_argument("--force", action="store_true", help="re-copy/re-download existing files")
    args = ap.parse_args()
    if args.tiles:
        args.tiles = [x.strip() for x in args.tiles.split(",") if x.strip()]
    try:
        tx, tz = args.center_tile.split(",")
        args.center_tile = (int(tx), int(tz))
    except Exception:
        fail("invalid --center-tile (expected tx,tz)")

    script_dir = Path(__file__).resolve().parent
    if args.out:
        out = Path(args.out).resolve()
    else:
        out = (script_dir.parent / "valdrada").resolve()
        if out == script_dir.resolve():  # invoked from the source directory, not beside the exe
            out = (Path.cwd() / "valdrada").resolve()
    out.mkdir(parents=True, exist_ok=True)
    force = args.force or os.environ.get("VALDRADA_FORCE") == "1"
    marker = out / ".valdrada_ready"

    if not force and all((out / rel).is_file() and (out / rel).stat().st_size > 0 for rel in REQUIRED_FILES):
        if not marker.is_file():
            marker.write_text("ok\n", encoding="utf-8")
        log("assets already present in " + str(out))
        return 0

    source = args.source or os.environ.get("VALDRADA_SOURCE")
    try:
        if source:
            build_from_source(source, out, force, args)
        else:
            build_from_network(out, force, args)
    except SystemExit:
        raise
    except Exception as e:
        fail(e)

    missing = [rel for rel in REQUIRED_FILES
               if not (out / rel).is_file() or (out / rel).stat().st_size == 0]
    if missing:
        fail("asset setup incomplete, missing: " + ", ".join(missing))
    marker.write_text("ok\n", encoding="utf-8")
    log("assets ready -> " + str(out))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except SystemExit:
        raise
    except Exception as e:
        fail(e)
