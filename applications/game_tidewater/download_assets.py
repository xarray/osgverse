#!/usr/bin/env python3
"""Download and bootstrap the runtime assets of the osgVerse Tidewater demo.

The demo's non-generated assets (cloud shape volume, whale model/textures, scanned
props, audio recordings, app-shell keyart) are derived from the upstream MIT project
https://github.com/dgreenheck/tidewater and are not stored in this repository.
This script downloads the upstream source archive, performs the same conversions as
tools/assets/*.mjs, and writes the result to ``<exe_dir>/../tidewater`` (or the
directory passed with ``--out``).

Usage:
    python download_assets.py [--out DIR] [--source UPSTREAM_DIR] [--force]

Environment:
    TW_TIDEWATER_SOURCE   local upstream checkout (overrides --source; avoids download)
    TW_TIDEWATER_URL      zip URL of the upstream archive or of a prebuilt asset pack
    FFMPEG                path to ffmpeg.exe (needed for Ogg/Opus -> WAV and JPEG decode)

The script exits with a non-zero status on any failure, so the C++ launcher can stop
and report the error to the user. Requires Python 3.8+; FFmpeg must be installed.
"""

import argparse
import array
import gzip
import hashlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
import zlib
from pathlib import Path

TEX_W, TEX_H = 1024, 512
NORMAL_STRENGTH = 10.0
ATLAS_SIZE, CELL, GRID = 2048, 512, 4
SIGN_W, SIGN_H = 2048, 1024
NEUTRAL = (128, 128, 128, 255)
UV_INSET = 0.5 / CELL

BED_LAYERS = [
    ("surf_far.ogg", "surf.wav"),
    ("wind.ogg", "wind.wav"),
    ("gull.ogg", "gulls.wav"),
]

EVENT_NAMES = [
    "step_sand", "step_wetsand", "step_grass", "step_wood", "step_rock", "step_water",
    "splash", "big_splash", "fish_splash", "plop", "fish_flop", "swim", "uw_swim",
    "submerge", "emerge", "hull_slap", "surf_crash", "surf_wash", "surf_backwash",
    "gull", "tern", "bird_forest", "bird_dove", "whale_blow", "bail_click", "coins",
    "boat_engine", "boat_rush", "boat_lap", "whale_song", "crickets", "palms",
    "birds_dawn", "under_reef", "pier_lap",
]

REQUIRED_FILES = [
    "clouds/cloudshape64.raw",
    "whale/humpback.bin",
    "whale/twwhale_rig.txt",
    "whale/whale_albedo_1024x512.raw",
    "whale/whale_normal_1024x512.raw",
    "props/props_atlas_a.raw",
    "props/signs_2048x1024.raw",
    "props/props_catalog.txt",
    "props/meshes/wooden_crate_01.obj",
    "audio/surf.wav",
    "audio/wind.wav",
    "audio/gulls.wav",
    "audio/events/splash.wav",
    "audio/events/boat_engine.wav",
    "ui/keyart.jpg",
]

DEFAULT_URLS = [
    "https://codeload.github.com/dgreenheck/tidewater/zip/refs/heads/main",
    "https://github.com/dgreenheck/tidewater/archive/refs/heads/main.zip",
]


def log(msg):
    print("[tidewater-assets] " + msg, flush=True)


def fail(msg):
    print("[tidewater-assets] ERROR: " + str(msg), file=sys.stderr, flush=True)
    sys.exit(1)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def js_round(x):
    return int(math.floor(x + 0.5))


def js_num(v):
    """Format a JSON number like JavaScript's Number::toString (used for the whale rig)."""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return str(v)
    r = repr(float(v))
    if r.endswith(".0"):
        r = r[:-2]
    if "e" in r or "E" in r:
        from decimal import Decimal
        r = format(Decimal(r), "f")
    return r


# --------------------------------------------------------------------------- ffmpeg
def find_ffmpeg():
    env = os.environ.get("FFMPEG")
    candidates = []
    if env:
        candidates.append(env)
    which = shutil.which("ffmpeg")
    if which:
        candidates.append(which)
    candidates += [
        r"C:\Program Files\nodejs\ffmpeg.exe",
        r"C:\ffmpeg\bin\ffmpeg.exe",
        r"C:\Program Files\ffmpeg\bin\ffmpeg.exe",
        r"C:\Program Files (x86)\ffmpeg\bin\ffmpeg.exe",
    ]
    local = os.environ.get("LOCALAPPDATA", "")
    if local:
        candidates.append(os.path.join(local, "Microsoft", "WinGet", "Links", "ffmpeg.exe"))
    import glob
    for pat in (
        r"C:\Program Files\JianyingPro\*\ffmpeg.exe",
        r"D:\Program Files\JianyingPro\*\ffmpeg.exe",
        r"C:\Program Files\**\ffmpeg.exe",
    ):
        try:
            candidates.extend(glob.glob(pat, recursive=False))
        except Exception:
            pass
    seen = set()
    for c in candidates:
        if not c or c in seen:
            continue
        seen.add(c)
        exe = c if os.path.isabs(c) or os.sep in c or "/" in c else shutil.which(c)
        if not exe or not os.path.isfile(exe):
            continue
        try:
            r = subprocess.run([exe, "-hide_banner", "-version"],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=15)
            if r.returncode == 0:
                return exe
        except Exception:
            pass
    fail("ffmpeg was not found. Install FFmpeg (or set the FFMPEG environment variable "
         "to ffmpeg.exe); it is needed to decode the upstream Ogg/Opus audio and JPEG textures.")


def ffmpeg_convert_audio(ffmpeg, src, dst, channels, rate):
    dst.parent.mkdir(parents=True, exist_ok=True)
    args = [
        ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
        "-i", str(src), "-vn", "-map_metadata", "-1",
        "-ac", str(channels), "-ar", str(rate), "-c:a", "pcm_s16le",
        "-fflags", "+bitexact", "-flags:a", "+bitexact", "-f", "wav", str(dst),
    ]
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 0:
        fail("ffmpeg failed on %s: %s" % (src, r.stderr.decode("utf-8", "replace").strip()))
    if not dst.is_file() or dst.stat().st_size < 44:
        fail("ffmpeg produced no WAV for %s" % src)


def ffmpeg_decode_jpeg(ffmpeg, path, w, h):
    args = [
        ffmpeg, "-v", "error", "-i", str(path), "-frames:v", "1",
        "-f", "rawvideo", "-pix_fmt", "rgba", "-",
    ]
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 0:
        fail("ffmpeg failed to decode %s: %s" % (path, r.stderr.decode("utf-8", "replace").strip()))
    want = w * h * 4
    if len(r.stdout) != want:
        fail("%s: decoded %d bytes, expected %d (%dx%d RGBA)" % (path, len(r.stdout), want, w, h))
    return r.stdout


# --------------------------------------------------------------------------- PNG
def decode_png_pure(data, label="png"):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(label + ": not a PNG")
    pos = 8
    w = h = bit_depth = 0
    color_type = -1
    interlace = 0
    idat = []
    palette = None
    trns = None
    while pos + 8 <= len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        typ = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, bit_depth, color_type = struct.unpack(">IIBB", body[:10])
            interlace = body[12]
        elif typ == b"PLTE":
            palette = body
        elif typ == b"tRNS":
            trns = body
        elif typ == b"IDAT":
            idat.append(body)
        elif typ == b"IEND":
            break
        pos += 12 + ln
    if bit_depth != 8 or interlace != 0:
        raise ValueError("%s: unsupported PNG (bit depth %d, interlace %d)" % (label, bit_depth, interlace))
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(color_type)
    if not channels:
        raise ValueError("%s: unsupported PNG colour type %d" % (label, color_type))
    raw = zlib.decompress(b"".join(idat))
    stride = w * channels
    if len(raw) != (stride + 1) * h:
        raise ValueError("%s: unexpected PNG payload size %d" % (label, len(raw)))
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        flt = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if flt == 1:
            for x in range(channels, stride):
                line[x] = (line[x] + line[x - channels]) & 255
        elif flt == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif flt == 3:
            for x in range(stride):
                a = line[x - channels] if x >= channels else 0
                line[x] = (line[x] + ((a + prev[x]) >> 1)) & 255
        elif flt == 4:
            for x in range(stride):
                a = line[x - channels] if x >= channels else 0
                b = prev[x]
                c = prev[x - channels] if x >= channels else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        elif flt != 0:
            raise ValueError("%s: bad PNG filter %d at row %d" % (label, flt, y))
        ro = y * w * 4
        if color_type == 6:
            out[ro:ro + w * 4] = line
        elif color_type == 2:
            for x in range(w):
                o, s = ro + x * 4, x * 3
                out[o] = line[s]
                out[o + 1] = line[s + 1]
                out[o + 2] = line[s + 2]
                out[o + 3] = 255
        elif color_type == 4:
            for x in range(w):
                o, s = ro + x * 4, x * 2
                out[o] = out[o + 1] = out[o + 2] = line[s]
                out[o + 3] = line[s + 1]
        elif color_type == 0:
            for x in range(w):
                o = ro + x * 4
                out[o] = out[o + 1] = out[o + 2] = line[x]
                out[o + 3] = 255
        elif color_type == 3:
            for x in range(w):
                idx = line[x]
                o = ro + x * 4
                out[o:o + 3] = palette[idx * 3:idx * 3 + 3]
                out[o + 3] = trns[idx] if trns and idx < len(trns) else 255
        prev = line
    return w, h, bytes(out)


def decode_png(data, label="png"):
    try:
        from PIL import Image  # optional; much faster for the 4096x2048 whale textures
        import io
        im = Image.open(io.BytesIO(data))
        im = im.convert("RGBA")
        return im.width, im.height, im.tobytes()
    except Exception:
        return decode_png_pure(data, label)


# --------------------------------------------------------------------------- upstream
def find_upstream_root(path):
    path = Path(path)
    if (path / "public" / "audio").is_dir() and (path / "src" / "audio" / "soundBank.js").is_file():
        return path
    # extracted archive has a single top-level directory
    for d in sorted(path.iterdir()) if path.is_dir() else []:
        if d.is_dir() and (d / "public" / "audio").is_dir():
            return d
    return None


def download_file(url, dst):
    log("downloading " + url)
    req = urllib.request.Request(url, headers={"User-Agent": "osgVerse-Tidewater-AssetLoader/1.0"})
    with urllib.request.urlopen(req, timeout=60) as resp, open(dst, "wb") as fp:
        total = int(resp.headers.get("Content-Length") or 0)
        got = 0
        last = 0
        while True:
            chunk = resp.read(1024 * 256)
            if not chunk:
                break
            fp.write(chunk)
            got += len(chunk)
            if got - last >= 4 * 1024 * 1024:
                last = got
                if total:
                    log("  %d / %d MB" % (got // (1024 * 1024), total // (1024 * 1024)))
                else:
                    log("  %d MB" % (got // (1024 * 1024)))
    if got < 1024:
        raise RuntimeError("downloaded file is too small (%d B)" % got)
    return dst


def obtain_upstream(work_dir):
    local = os.environ.get("TW_TIDEWATER_SOURCE")
    if local:
        root = find_upstream_root(local)
        if root:
            log("using local upstream source: " + str(root))
            return root
        fail("TW_TIDEWATER_SOURCE is not an upstream Tidewater checkout: " + local)

    urls = []
    env_url = os.environ.get("TW_TIDEWATER_URL")
    if env_url:
        urls.append(env_url)
    urls += DEFAULT_URLS
    last_err = None
    for i, url in enumerate(urls):
        zpath = Path(work_dir) / ("download_%d.zip" % i)
        try:
            download_file(url, zpath)
            if not zipfile.is_zipfile(zpath):
                raise RuntimeError("downloaded file is not a zip archive")
            extract_dir = Path(work_dir) / ("extract_%d" % i)
            with zipfile.ZipFile(zpath) as zf:
                zf.extractall(extract_dir)
            # A prebuilt asset pack (the zip already has the output layout)?
            for d in [extract_dir] + [p for p in extract_dir.iterdir() if p.is_dir()]:
                if (d / "props" / "props_atlas_a.raw").is_file() and (d / "audio" / "surf.wav").is_file():
                    return ("assetpack", d)
            root = find_upstream_root(extract_dir)
            if root:
                log("upstream archive extracted: " + str(root))
                return root
            raise RuntimeError("archive does not contain Tidewater public/ assets")
        except Exception as e:
            last_err = e
            log("download failed: %s (%s)" % (url, e))
    fail("could not download the upstream Tidewater archive: %s" % last_err)


# --------------------------------------------------------------------------- clouds
def build_clouds(src_root, out):
    dst_dir = out / "clouds"
    dst_dir.mkdir(parents=True, exist_ok=True)
    src = src_root / "public" / "clouds" / "baseShape64.bin"
    if not src.is_file():
        fail("missing upstream cloud shape: " + str(src))
    buf = src.read_bytes()
    if len(buf) > 2 and buf[0] == 0x1F and buf[1] == 0x8B:
        buf = gzip.decompress(buf)
    magic = buf.find(b"NZZ1")
    if magic < 0:
        fail("NZZ1 magic not found in " + str(src))
    start = magic + 16
    nbytes = 64 * 64 * 64 * 4
    if len(buf) < start + nbytes:
        fail("cloud shape payload too short")
    mip0 = buf[start:start + nbytes]
    (dst_dir / "cloudshape64.raw").write_bytes(mip0)
    log("clouds: cloudshape64.raw %d B sha256 %s" % (len(mip0), sha256(mip0)[:16]))


# --------------------------------------------------------------------------- whale
def build_whale(src_root, out):
    src = src_root / "public" / "models" / "whale"
    dst = out / "whale"
    dst.mkdir(parents=True, exist_ok=True)
    jpath = src / "humpback.json"
    if not jpath.is_file():
        fail("missing upstream whale manifest: " + str(jpath))
    man = json.loads(jpath.read_text(encoding="utf-8"))

    lines = ["# flattened from humpback.json v" + str(man["version"]) + " (Whale.js rig manifest)"]
    lines.append("snoutZ " + js_num(man["snoutZ"]))
    lines.append("notchZ " + js_num(man["notchZ"]))
    lines.append("blowhole " + " ".join(js_num(x) for x in man["blowhole"]))
    lines.append("pecL " + " ".join(js_num(x) for x in man["pectoral"]["left"]["origin"]))
    lines.append("pecR " + " ".join(js_num(x) for x in man["pectoral"]["right"]["origin"]))
    cz, cy = man["centerline"]["z"], man["centerline"]["y"]
    for i in range(len(cz)):
        lines.append("c " + js_num(cz[i]) + " " + js_num(cy[i]))
    rig = ("\n".join(lines) + "\n").encode("utf-8")
    if len(rig) != 3571:
        log("warning: rig manifest is %d B (reference size is 3571 B)" % len(rig))
    (dst / "twwhale_rig.txt").write_bytes(rig)

    bin_path = src / "humpback.bin"
    if not bin_path.is_file():
        fail("missing upstream whale geometry: " + str(bin_path))
    shutil.copyfile(bin_path, dst / "humpback.bin")

    # albedo: 4096x2048 RGBA8 -> 1024x512 4x box average
    aw, ah, alb = decode_png((src / man["textures"]["albedo"]).read_bytes(), "whale albedo")
    if (aw, ah) != (4096, 2048):
        fail("unexpected whale albedo size %dx%d" % (aw, ah))
    S = aw // TEX_W
    n = S * S
    outa = bytearray(TEX_W * TEX_H * 4)
    for y in range(TEX_H):
        for x in range(TEX_W):
            r = g = b = a = 0
            for dy in range(S):
                base = ((y * S + dy) * aw + x * S) * 4
                for dx in range(S):
                    o = base + dx * 4
                    r += alb[o]; g += alb[o + 1]; b += alb[o + 2]; a += alb[o + 3]
            o = (y * TEX_W + x) * 4
            outa[o] = js_round(r / n)
            outa[o + 1] = js_round(g / n)
            outa[o + 2] = js_round(b / n)
            outa[o + 3] = js_round(a / n)
    (dst / "whale_albedo_1024x512.raw").write_bytes(outa)

    # normal: height PNG (16-bit packed R hi / G lo) -> downsample -> normal + height/AO
    hw, hh, hgt = decode_png((src / man["textures"]["height"]).read_bytes(), "whale height")
    if (hw, hh) != (4096, 2048):
        fail("unexpected whale height size %dx%d" % (hw, hh))
    S = hw // TEX_W
    n = S * S
    hf = [0.0] * (TEX_W * TEX_H)
    for y in range(TEX_H):
        for x in range(TEX_W):
            acc = 0.0
            for dy in range(S):
                base = ((y * S + dy) * hw + x * S) * 4
                for dx in range(S):
                    o = base + dx * 4
                    acc += (hgt[o] * 0.99611 + hgt[o + 1] * 0.00389) / 255.0
            hf[y * TEX_W + x] = acc / n
    outn = bytearray(TEX_W * TEX_H * 4)
    for y in range(TEX_H):
        for x in range(TEX_W):
            def at(xx, yy):
                xx = 0 if xx < 0 else (TEX_W - 1 if xx >= TEX_W else xx)
                yy = 0 if yy < 0 else (TEX_H - 1 if yy >= TEX_H else yy)
                return hf[yy * TEX_W + xx]
            du = (at(x + 1, y) - at(x - 1, y)) * NORMAL_STRENGTH
            dv = (at(x, y + 1) - at(x, y - 1)) * NORMAL_STRENGTH
            nx, ny, nz = -du, -dv, 1.0
            ln = math.sqrt(nx * nx + ny * ny + nz * nz)
            nx /= ln; ny /= ln; nz /= ln
            o = (y * TEX_W + x) * 4
            outn[o] = js_round((nx * 0.5 + 0.5) * 255)
            outn[o + 1] = js_round((ny * 0.5 + 0.5) * 255)
            outn[o + 2] = js_round((nz * 0.5 + 0.5) * 255)
            outn[o + 3] = js_round(hf[y * TEX_W + x] * 255)
    (dst / "whale_normal_1024x512.raw").write_bytes(outn)
    log("whale: 4 files (%d B geometry, rig %d B)" % (bin_path.stat().st_size, len(rig)))


# --------------------------------------------------------------------------- props
def lantern_pane_mask(vf, v_off, v_count, idx, i_off, i_count, F):
    parent = list(range(v_count))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a, b):
        parent[find(a)] = find(b)

    seen = {}
    for i in range(v_count):
        k = (v_off + i) * F
        key = (round(vf[k] * 1e4), round(vf[k + 1] * 1e4), round(vf[k + 2] * 1e4))
        if key in seen:
            union(i, seen[key])
        else:
            seen[key] = i
    for t in range(0, i_count, 3):
        a = idx[i_off + t]
        union(a, idx[i_off + t + 1])
        union(a, idx[i_off + t + 2])
    boxes = {}
    for i in range(v_count):
        r = find(i)
        k = (v_off + i) * F
        b = boxes.get(r)
        if b is None:
            b = [1e9, 1e9, 1e9, -1e9, -1e9, -1e9]
            boxes[r] = b
        for j in range(3):
            b[j] = min(b[j], vf[k + j])
            b[j + 3] = max(b[j + 3], vf[k + j])
    mask = [0] * v_count
    for i in range(v_count):
        b = boxes[find(i)]
        pane = (b[4] - b[1] > 0.2) and (b[1] > 0.045) and (b[4] < 0.3) and (min(b[3] - b[0], b[5] - b[2]) < 0.015)
        mask[i] = 1 if pane else 0
    return mask


def fmt(v, d):
    return ("%." + str(d) + "f") % v


def write_prop_mesh(out, name, prop, layers, vf, idx):
    F = 9
    v_off, v_count, i_off, i_count = prop["vOff"], prop["vCount"], prop["iOff"], prop["iCount"]
    layer = [int(round(vf[(v_off + i) * F + 8])) for i in range(v_count)]
    panes = 0
    pane_layer = -1
    if name == "wooden_lantern_01":
        pane_layer = layers.index("wooden_lantern_01_1") if "wooden_lantern_01_1" in layers else -1
        if pane_layer >= 0:
            mask = lantern_pane_mask(vf, v_off, v_count, idx, i_off, i_count, F)
            for i in range(v_count):
                if mask[i]:
                    layer[i] = pane_layer
                    panes += 1
    layer_counts = {}
    for i in range(v_count):
        l = layer[i]
        if not (0 <= l < len(layers)):
            fail("%s: vertex %d has layer %d outside range" % (name, i, l))
        layer_counts[l] = layer_counts.get(l, 0) + 1
    cell, best = -1, -1
    for l, n in layer_counts.items():
        if n > best or (n == best and l < cell):
            best, cell = n, l

    v_lines, n_lines, t_lines, f_lines = [], [], [], []
    for i in range(v_count):
        k = (v_off + i) * F
        v_lines.append("v %s %s %s" % (fmt(vf[k], 6), fmt(vf[k + 1], 6), fmt(vf[k + 2], 6)))
        n_lines.append("vn %s %s %s" % (fmt(vf[k + 3], 6), fmt(vf[k + 4], 6), fmt(vf[k + 5], 6)))
        u = min(1 - UV_INSET, max(UV_INSET, vf[k + 6]))
        v = min(1 - UV_INSET, max(UV_INSET, vf[k + 7]))
        l = layer[i]
        col, row = l % GRID, l // GRID
        t_lines.append("vt %s %s" % (fmt((col + u) / GRID, 7), fmt((row + v) / GRID, 7)))
    for t in range(0, i_count, 3):
        a = idx[i_off + t]
        b = idx[i_off + t + 1]
        c = idx[i_off + t + 2]

        def pos(i):
            k = (v_off + i) * F
            return vf[k], vf[k + 1], vf[k + 2]

        def nrm(i):
            k = (v_off + i) * F
            return vf[k + 3], vf[k + 4], vf[k + 5]
        pa, pb, pc = pos(a), pos(b), pos(c)
        na, nb, nc = nrm(a), nrm(b), nrm(c)
        ux, uy, uz = pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]
        vx, vy, vz = pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2]
        gx, gy, gz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
        ax, ay, az = na[0] + nb[0] + nc[0], na[1] + nb[1] + nc[1], na[2] + nb[2] + nc[2]
        if gx * ax + gy * ay + gz * az < 0:
            b, c = c, b
        ia, ib, ic = a + 1, b + 1, c + 1
        f_lines.append("f %d/%d/%d %d/%d/%d %d/%d/%d" % (ia, ia, ia, ib, ib, ib, ic, ic, ic))

    header = [
        "# Tidewater photo-scanned prop: " + name,
        "# source: public/models/props/props.bin (vOff %d, iOff %d)" % (v_off, i_off),
        "# atlas: 2048^2 RGBA8, 4x4 cells of 512; cell = layer, col = cell%4, row = cell/4",
        "# layers used: " + str(sorted(layer_counts.keys())) + " (primary cell %d)" % cell +
            ("; %d glass-pane vertices on cell %d" % (panes, pane_layer) if panes else ""),
        "# rows are top-down; vt = (col+u)/4, (row+v)/4 in atlas space (see textures.inc / prop.frag)",
        "# generated by applications/game_tidewater/download_assets.py -- do not edit by hand",
    ]
    obj = "\n".join(header + ["mtllib " + name + ".mtl", "o " + name] + v_lines + n_lines + t_lines +
                    ["usemtl prop"] + f_lines + [""])
    mtl = "\n".join([
        "# generated by applications/game_tidewater/download_assets.py",
        "newmtl prop", "Ka 0.000000 0.000000 0.000000", "Kd 1.000000 1.000000 1.000000",
        "Ks 0.000000 0.000000 0.000000", "Ns 0.000000", "d 1.000000", "illum 1", "",
    ])
    mesh_dir = out / "props" / "meshes"
    mesh_dir.mkdir(parents=True, exist_ok=True)
    (mesh_dir / (name + ".obj")).write_text(obj, encoding="utf-8", newline="\n")
    (mesh_dir / (name + ".mtl")).write_text(mtl, encoding="utf-8", newline="\n")
    return cell, v_count, i_count, layer_counts


def build_props(src_root, out, ffmpeg):
    src = src_root / "public" / "models" / "props"
    dst = out / "props"
    dst.mkdir(parents=True, exist_ok=True)
    info = json.loads((src / "props.json").read_text(encoding="utf-8"))
    bin_data = (src / "props.bin").read_bytes()
    F = info["vertexFloats"]
    if F != 9:
        fail("props.json vertexFloats = %d, expected 9" % F)
    layers = info["layers"]
    if len(layers) > GRID * GRID:
        fail("too many prop layers for the atlas")
    if info["indexByteOffset"] != info["vertexCount"] * F * 4:
        fail("props.bin layout mismatch")
    if len(bin_data) != info["indexByteOffset"] + info["indexCount"] * 4:
        fail("props.bin unexpected size")
    vf = array.array("f")
    vf.frombytes(bin_data[:info["indexByteOffset"]])
    idx = array.array("I")
    idx.frombytes(bin_data[info["indexByteOffset"]:])

    # atlas
    atlas = bytearray(bytes(NEUTRAL) * (ATLAS_SIZE * ATLAS_SIZE))
    for cell, layer in enumerate(layers):
        jfile = src / ("p_" + layer + "_a.jpg")
        if not jfile.is_file():
            fail("missing prop albedo: " + str(jfile))
        rgba = ffmpeg_decode_jpeg(ffmpeg, jfile, CELL, CELL)
        col, row = cell % GRID, cell // GRID
        for y in range(CELL):
            s = y * CELL * 4
            d = ((row * CELL + y) * ATLAS_SIZE + col * CELL) * 4
            atlas[d:d + CELL * 4] = rgba[s:s + CELL * 4]
    (dst / "props_atlas_a.raw").write_bytes(atlas)

    # signs
    sw, sh, signs = decode_png((src / "signs.png").read_bytes(), "signs.png")
    if (sw, sh) != (SIGN_W, SIGN_H):
        fail("signs.png is %dx%d, expected %dx%d" % (sw, sh, SIGN_W, SIGN_H))
    (dst / "signs_2048x1024.raw").write_bytes(signs)

    # meshes + catalog
    names = list(info["props"].keys())
    catalog_lines = [
        "# Tidewater props_catalog.txt -- photo-scanned props (read by twScan::load, props.inc)",
        "# columns: name cell vc ic",
        "# layer -> cell: " + " ".join("%s=%d" % (l, i) for i, l in enumerate(layers)),
        "# generated by applications/game_tidewater/download_assets.py -- do not edit by hand",
    ]
    rows = []
    total_v = total_i = 0
    for name in names:
        prop = info["props"][name]
        if prop["vOff"] + prop["vCount"] > info["vertexCount"] or prop["iOff"] + prop["iCount"] > info["indexCount"]:
            fail("%s: buffer range out of bounds" % name)
        cell, vc, ic, _lc = write_prop_mesh(out, name, prop, layers, vf, idx)
        rows.append((name, cell, vc, ic))
        total_v += vc
        total_i += ic
    for name, cell, vc, ic in rows:
        catalog_lines.append("%s %d %d %d" % (name, cell, vc, ic))
    catalog_lines.append("")
    (dst / "props_catalog.txt").write_text("\n".join(catalog_lines), encoding="utf-8", newline="\n")
    log("props: %d meshes, %d vertices, %d indices; atlas 2048^2; signs 2048x1024" %
        (len(rows), total_v, total_i))


# --------------------------------------------------------------------------- audio
def build_audio(src_root, out, ffmpeg):
    src = src_root / "public" / "audio"
    dst = out / "audio"
    dst.mkdir(parents=True, exist_ok=True)
    oggs = sorted(src.glob("*.ogg"))
    if not oggs:
        fail("no .ogg files found under " + str(src))
    for f in oggs:
        shutil.copyfile(f, dst / f.name)
    credits = src / "CREDITS.md"
    if credits.is_file():
        shutil.copyfile(credits, dst / "CREDITS.md")

    for src_name, dst_name in BED_LAYERS:
        s = src / src_name
        if not s.is_file():
            fail("missing upstream audio: " + str(s))
        ffmpeg_convert_audio(ffmpeg, s, dst / dst_name, 2, 44100)

    ev_dir = dst / "events"
    ev_dir.mkdir(parents=True, exist_ok=True)
    for name in EVENT_NAMES:
        s = src / (name + ".ogg")
        if not s.is_file():
            fail("missing upstream event audio: " + str(s))
        ffmpeg_convert_audio(ffmpeg, s, ev_dir / (name + ".wav"), 1, 22050)
    log("audio: %d ogg, 3 ambience beds, %d event WAVs" % (len(oggs), len(EVENT_NAMES)))


# --------------------------------------------------------------------------- ui
def build_ui(src_root, out):
    src = src_root / "public" / "ui"
    dst = out / "ui"
    dst.mkdir(parents=True, exist_ok=True)
    for name in ("keyart.jpg", "keyart-720.jpg"):
        s = src / name
        if s.is_file():
            shutil.copyfile(s, dst / name)
    if not (dst / "keyart.jpg").is_file():
        fail("missing upstream keyart: " + str(src / "keyart.jpg"))
    log("ui: keyart copied")


# --------------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description="Download and bootstrap Tidewater runtime assets")
    ap.add_argument("--out", default=None, help="asset output dir (default: <exe_dir>/../tidewater)")
    ap.add_argument("--source", default=None, help="local upstream Tidewater checkout (skips download)")
    ap.add_argument("--force", action="store_true", help="regenerate even when assets already exist")
    args = ap.parse_args()

    script_dir = Path(__file__).resolve().parent
    if args.out:
        out = Path(args.out).resolve()
    else:
        out = (script_dir.parent / "tidewater").resolve()
    out.mkdir(parents=True, exist_ok=True)
    marker = out / ".tidewater_ready"

    if not args.force and all((out / rel).is_file() and (out / rel).stat().st_size > 0 for rel in REQUIRED_FILES):
        if not marker.is_file():
            marker.write_text("ok\n", encoding="utf-8")
        log("assets already present in " + str(out))
        return 0

    if args.source:
        os.environ["TW_TIDEWATER_SOURCE"] = args.source
    ffmpeg = find_ffmpeg()
    log("ffmpeg: " + ffmpeg)

    work = tempfile.mkdtemp(prefix="tidewater_assets_")
    try:
        src = obtain_upstream(work)
        if isinstance(src, tuple) and src[0] == "assetpack":
            log("extracting prebuilt asset pack to " + str(out))
            src_dir = src[1]
            for p in src_dir.iterdir():
                target = out / p.name
                if p.is_dir():
                    shutil.copytree(p, target, dirs_exist_ok=True)
                else:
                    shutil.copyfile(p, target)
        else:
            root = src
            build_clouds(root, out)
            build_whale(root, out)
            build_props(root, out, ffmpeg)
            build_audio(root, out, ffmpeg)
            build_ui(root, out)
    finally:
        shutil.rmtree(work, ignore_errors=True)

    missing = [rel for rel in REQUIRED_FILES if not (out / rel).is_file() or (out / rel).stat().st_size == 0]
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
