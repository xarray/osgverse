#!/usr/bin/env python3
"""Pack Meta MHR v1.2.2 LOD0 pose correctives into a compact osgVerse archive.

Input (extracted from the official ``assets.zip`` release, Apache-2.0):
  * ``corrective_blendshapes_lod0.npz`` -> corrective_blendshapes (3000, 73639, 3)
  * ``corrective_activation.npz``       -> sparse first layer of the pose MLP

The raw float32 blendshapes are 2.65 GB uncompressed (84 MB inside assets.zip).
Analysis shows 96.9% zeros, only 91 unique vertex supports shared by the 2184
non-empty components, and smooth small values. We store:
  * one sorted vertex index list per unique support (uint32)
  * per-component support id + max scale (cm)
  * per-component values quantized to signed 7-bit int8, stored in planar
    (all X, all Y, all Z) order for LZMA compression
  * sparse activation layer offsets / input indices / float weights
and wrap the whole binary payload in an xz stream (same container style as
mhr_base_v1.mhrc). 7-bit quantization has a worst-case error of <0.07 mm.

Usage:
    python pack_mhr_correctives.py --assets path/to/extracted/assets \
        --out assets/models/Characters/mhr/mhr_correctives_v1.mhrp
"""

import argparse
import json
import lzma
import math
import struct
import zipfile
from pathlib import Path

import numpy as np

QUANT_BITS = 7
QUANT_MAX = (1 << (QUANT_BITS - 1)) - 1


def open_npz_memmap(path: Path, key: str):
    """Return a memmap when the .npy member is stored uncompressed in the npz."""
    zf = zipfile.ZipFile(path)
    info = zf.getinfo(key + ".npy")
    if info.compress_type != zipfile.ZIP_STORED:
        return np.load(path)[key]
    with open(path, "rb") as fp:
        fp.seek(info.header_offset)
        rec = fp.read(30)
        nlen, elen = struct.unpack_from("<HH", rec, 26)
        name = fp.read(nlen).decode("utf-8", "replace")
        fp.read(elen)
        magic = fp.read(6)
        if magic != b"\x93NUMPY":
            raise ValueError("not an npy member: " + name)
        major = fp.read(1)[0]
        fp.read(1)
        hlen = struct.unpack("<H" if major == 1 else "<I", fp.read(2 if major == 1 else 4))[0]
        header = eval(fp.read(hlen).decode("latin1"), {"__builtins__": {}}, {})
        data_offset = fp.tell()
    return np.memmap(path, dtype=header["descr"], mode="r", offset=data_offset,
                     shape=tuple(header["shape"]), order="F" if header["fortran_order"] else "C")


def build(assets: Path, out_path: Path):
    blendshapes_path = assets / "corrective_blendshapes_lod0.npz"
    activation_path = assets / "corrective_activation.npz"
    data = open_npz_memmap(blendshapes_path, "corrective_blendshapes")
    if data.ndim != 3 or data.shape[2] != 3:
        raise ValueError("unexpected corrective_blendshapes shape: %r" % (data.shape,))
    hidden_count, vertex_count = int(data.shape[0]), int(data.shape[1])
    print("[mhr-correctives] blendshapes", data.shape, data.dtype)

    # Pass 1: collect unique vertex supports and per-component scale.
    support_map = {}
    supports = []
    hidden_support = np.full(hidden_count, -1, dtype=np.int16)
    hidden_scale = np.zeros(hidden_count, dtype=np.float32)
    for start in range(0, hidden_count, 100):
        chunk = np.array(data[start:start + 100])
        for i in range(chunk.shape[0]):
            comp = start + i
            mask = np.any(chunk[i] != 0.0, axis=1)
            if not mask.any():
                continue
            key = mask.tobytes()
            sid = support_map.get(key)
            if sid is None:
                sid = len(supports)
                support_map[key] = sid
                supports.append(np.flatnonzero(mask).astype(np.uint32))
            hidden_support[comp] = sid
            hidden_scale[comp] = float(np.abs(chunk[i][mask]).max())

    support_offsets = np.zeros(len(supports) + 1, dtype=np.uint32)
    for i, verts in enumerate(supports):
        support_offsets[i + 1] = support_offsets[i] + len(verts)
    support_vertices = (np.concatenate(supports) if supports else np.zeros(0, np.uint32))
    print("[mhr-correctives] supports=%d vertices=%d nonzero=%d" %
          (len(supports), len(support_vertices), int((hidden_support >= 0).sum())))

    # Component value offsets in the planar streams.
    value_offsets = np.zeros(hidden_count, dtype=np.uint32)
    total_entries = 0
    for comp in range(hidden_count):
        value_offsets[comp] = total_entries
        sid = int(hidden_support[comp])
        if sid >= 0:
            total_entries += int(support_offsets[sid + 1] - support_offsets[sid])

    values_x = np.zeros(total_entries, dtype=np.int8)
    values_y = np.zeros(total_entries, dtype=np.int8)
    values_z = np.zeros(total_entries, dtype=np.int8)
    max_error_cm = 0.0
    sum_error_cm = 0.0
    error_count = 0

    # Pass 2: quantize values in component order (planar X/Y/Z streams).
    for start in range(0, hidden_count, 100):
        chunk = np.array(data[start:start + 100])
        for i in range(chunk.shape[0]):
            comp = start + i
            sid = int(hidden_support[comp])
            if sid < 0:
                continue
            verts = supports[sid]
            vals = chunk[i][verts]
            scale = float(hidden_scale[comp])
            q = np.clip(np.rint(vals / scale * QUANT_MAX), -QUANT_MAX, QUANT_MAX)
            q = q.astype(np.int8)
            off = int(value_offsets[comp])
            n = len(verts)
            values_x[off:off + n] = q[:, 0]
            values_y[off:off + n] = q[:, 1]
            values_z[off:off + n] = q[:, 2]
            err = np.abs(q.astype(np.float32) / QUANT_MAX * scale - vals)
            max_error_cm = max(max_error_cm, float(err.max()))
            sum_error_cm += float(err.sum())
            error_count += err.size

    # Sparse activation layer: row-major (output hidden, input feature).
    act = np.load(activation_path, allow_pickle=False)
    mask = act["posedirs_sparse_mask"]
    if mask.shape[0] != hidden_count or mask.shape[1] != 750:
        raise ValueError("unexpected posedirs_sparse_mask shape: %r" % (mask.shape,))
    sparse_offsets = np.zeros(hidden_count + 1, dtype=np.uint32)
    sparse_inputs = []
    sparse_weights = []
    raw_indices = act["0.sparse_indices"]
    raw_weights = act["0.sparse_weight"]
    order = np.lexsort((raw_indices[1], raw_indices[0]))
    rows = raw_indices[0][order]
    cols = raw_indices[1][order].astype(np.uint16)
    weights = raw_weights[order].astype(np.float32)
    counts = np.bincount(rows, minlength=hidden_count)
    sparse_offsets[1:] = np.cumsum(counts)
    if int(sparse_offsets[-1]) != len(cols):
        raise ValueError("sparse activation row counts mismatch")
    sparse_inputs = cols
    sparse_weights = weights
    print("[mhr-correctives] sparse entries=%d, quant max error=%.4f mm (mean %.4f mm)" %
          (len(cols), max_error_cm * 10.0, sum_error_cm / max(error_count, 1) * 10.0))

    arrays = {}
    chunks = []
    cursor = 0

    def put(name, arr, dtype):
        nonlocal cursor
        raw = np.ascontiguousarray(arr).tobytes()
        pad = (-len(raw)) & 3
        arrays[name] = {"offset": cursor, "bytes": len(raw), "dtype": dtype}
        chunks.append(raw + b"\0" * pad)
        cursor += len(raw) + pad

    put("hiddenSupport", hidden_support.astype("<i2"), "i16")
    put("hiddenScales", hidden_scale.astype("<f4"), "f32")
    put("hiddenValueOffsets", value_offsets.astype("<u4"), "u32")
    put("supportOffsets", support_offsets.astype("<u4"), "u32")
    put("supportVertices", support_vertices.astype("<u4"), "u32")
    put("valuesX", values_x, "i8")
    put("valuesY", values_y, "i8")
    put("valuesZ", values_z, "i8")
    put("sparseOffsets", sparse_offsets.astype("<u4"), "u32")
    put("sparseInputs", sparse_inputs.astype("<u2"), "u16")
    put("sparseWeights", sparse_weights.astype("<f4"), "f32")

    # Deterministic test pose for --verify-correctives (end-to-end feature + MLP check).
    def test_euler(i):
        return (0.25 * math.sin(i * 1.1), 0.20 * math.cos(i * 0.7), 0.15 * math.sin(i * 0.3))

    def batch6d(rx, ry, rz):
        cx, cy, cz = math.cos(rx), math.cos(ry), math.cos(rz)
        sx, sy, sz = math.sin(rx), math.sin(ry), math.sin(rz)
        # result matrix rows from MHR utils.batch6DFromXYZ, then columns 0 and 1
        r00, r01 = cy * cz, -cx * sz + sx * sy * cz
        r10, r11 = cy * sz, cx * cz + sx * sy * sz
        r20, r21 = -sy, sx * cy
        return [r00 - 1.0, r10, r20, r01, r11 - 1.0, r21]

    feat = np.zeros(750, dtype=np.float32)
    for i in range(125):
        feat[i * 6:(i + 1) * 6] = batch6d(*test_euler(i))
    hidden = np.zeros(hidden_count, dtype=np.float32)
    for row in range(hidden_count):
        a, b = int(sparse_offsets[row]), int(sparse_offsets[row + 1])
        acc = float(np.dot(sparse_weights[a:b], feat[sparse_inputs[a:b]]))
        hidden[row] = acc if acc > 0.0 else 0.0
    test_verts = [0, 10000, 25000, 40000, 60000, 73638]
    verify_offsets = []
    for v in test_verts:
        ox = oy = oz = 0.0
        for comp in range(hidden_count):
            if hidden[comp] <= 0.0:
                continue
            sid = int(hidden_support[comp])
            if sid < 0:
                continue
            begin, end = int(support_offsets[sid]), int(support_offsets[sid + 1])
            rel = np.searchsorted(supports[sid], v)
            if rel >= (end - begin) or int(supports[sid][rel]) != v:
                continue
            off = int(value_offsets[comp]) + int(rel)
            sc = float(hidden[comp]) * float(hidden_scale[comp]) / QUANT_MAX
            ox += sc * int(values_x[off]); oy += sc * int(values_y[off]); oz += sc * int(values_z[off])
        verify_offsets.append((v, ox, oy, oz))
    print("[mhr-correctives] test pose active hidden=%d, sample offsets (cm): %s" %
          (int((hidden > 0).sum()), [(v, round(ox, 4), round(oy, 4), round(oz, 4))
                                      for v, ox, oy, oz in verify_offsets]))

    payload = b"".join(chunks)
    compressed = lzma.compress(payload, format=lzma.FORMAT_XZ, preset=9)
    header = {
        "format": "osgVerse-MHRP",
        "version": 1,
        "source": "Momentum Human Rig v1.2.2 pose correctives LOD0 (Apache-2.0)",
        "hiddenCount": hidden_count,
        "featureCount": 750,
        "jointCount": 125,
        "vertexCount": vertex_count,
        "quantBits": QUANT_BITS,
        "quantMax": QUANT_MAX,
        "supportCount": len(supports),
        "nonzeroComponents": int((hidden_support >= 0).sum()),
        "valueEntryCount": total_entries,
        "sparseEntryCount": int(len(cols)),
        "quantMaxErrorMm": max_error_cm * 10.0,
        "quantMeanErrorMm": sum_error_cm / max(error_count, 1) * 10.0,
        "verifyOffsets": verify_offsets,
        "arrays": arrays,
    }
    header_bytes = json.dumps(header, separators=(",", ":")).encode("utf-8")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with open(out_path, "wb") as fp:
        fp.write(b"MHRP")
        fp.write(struct.pack("<III", 1, len(header_bytes), len(payload)))
        fp.write(header_bytes)
        fp.write(compressed)
    print("[mhr-correctives] wrote %s: payload %.2f MB -> compressed %.2f MB, file %.2f MB" %
          (out_path, len(payload) / 1e6, len(compressed) / 1e6, out_path.stat().st_size / 1e6))
    if out_path.stat().st_size > 10_000_000:
        raise SystemExit("ERROR: packed file exceeds the 10 MB single-file limit")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, help="folder with corrective_*.npz files")
    parser.add_argument("--out", required=True, help="output .mhrp path")
    args = parser.parse_args()
    build(Path(args.assets), Path(args.out))
