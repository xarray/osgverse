#!/usr/bin/env python3
"""Pack Meta Momentum Human Rig (MHR) v1.2.2 LOD0 into the compact osgVerse format.

Input is the extracted converted MHR asset folder (rig.npz + lod0.npz from
mhr-assets-v1-common.zip and mhr-assets-v1-lod0.zip, Apache-2.0). Output is one
small ``*.mhrc`` file with an xz-compressed payload:

  * skeleton (127 joints: names, parents, rest offsets, prerotations)
  * LOD0 unique vertices (quantized u16, cm), UVs, triangle indices
  * top-4 skin influences per unique vertex (joint u8 + weight u16)
  * all 117 shape vectors (45 identity + 72 facial expression), 12-bit packed

The full MHR LOD0 asset is ~2.6 GB uncompressed (101 MB zipped); this render /
sculpt base is about 7 MB. Pose correctives (3,000 x 73,639 x 3) are not included.
"""
import argparse
import json
import lzma
import struct
from pathlib import Path

import numpy as np


def build(rig_path: Path, lod_path: Path, out_path: Path):
    rig = np.load(rig_path)
    lod = np.load(lod_path)
    names = [str(x) for x in rig["joint_names"].tolist()]
    parents = rig["joint_parents"].astype("<i2")
    offsets = rig["joint_offsets"].astype("<f4")
    prerot = rig["joint_prerotations"].astype("<f4")

    base = lod["base_shape"].astype(np.float64)
    faces = lod["faces"].astype(np.int64)
    texcoords = lod["texcoords"].astype(np.float64)
    texfaces = lod["texcoord_faces"].astype(np.int64)
    skin_indices = lod["skin_indices"]
    skin_weights = lod["skin_weights"]

    # MHR keeps UV seams as separate vertices. Map every UV vertex to its base
    # (welded) vertex, mirroring the layout Humanoit uses for morph + skinning.
    remap = np.full(len(texcoords), -1, dtype=np.int32)
    remap[texfaces.ravel()] = faces.ravel()
    if remap.min() < 0 or not np.array_equal(remap[texfaces], faces):
        raise RuntimeError("UV seam layout is not consistent with base faces")

    pos_min = base.min(axis=0).astype("<f4")
    pos_max = base.max(axis=0).astype("<f4")
    span = (pos_max - pos_min).astype(np.float64)
    base_q = np.clip(np.rint((base - pos_min) / span * 65535.0), 0, 65535).astype("<u2")
    uv_q = np.clip(np.rint(texcoords * 65535.0), 0, 65535).astype("<u2")

    # Top-4 influences per unique vertex (renderers / OSG PlayerAnimation use 4).
    order = np.argsort(skin_weights, axis=1)[:, ::-1][:, :4]
    rows = np.arange(len(base))[:, None]
    w = skin_weights[rows, order].astype(np.float64)
    w_sum = w.sum(axis=1, keepdims=True)
    w = np.divide(w, w_sum, out=np.zeros_like(w), where=w_sum > 0)
    # Vertices with no weights fall back to joint 0.
    empty = (w_sum[:, 0] <= 0)
    w[empty, 0] = 1.0
    skin_ids = skin_indices[rows, order].astype(np.uint8)
    skin_ids[empty] = 0
    skin_w = np.clip(np.rint(w * 65535.0), 0, 65535).astype("<u2")

    # 12-bit signed quantization per shape vector (bias 2048); max error here is
    # ~0.01 mm in centimetre MHR units. Packed two values into three bytes.
    shapes = lod["shape_vectors"].astype(np.float32)
    shape_count, vertex_count, _ = shapes.shape
    shape_scales = np.max(np.abs(shapes), axis=(1, 2)).astype("<f4")
    scale_safe = np.where(shape_scales > 0, shape_scales, 1.0)
    q = np.clip(np.rint(shapes / scale_safe[:, None, None] * 2047.0), -2048, 2047).astype(np.int32)
    flat = q.reshape(-1) + 2048
    n = len(flat)
    pairs = n // 2
    a = flat[: pairs * 2].reshape(-1, 2).astype(np.uint32)
    packed = np.empty((pairs, 3), dtype=np.uint8)
    packed[:, 0] = a[:, 0] & 0xFF
    packed[:, 1] = ((a[:, 0] >> 8) & 0x0F) | ((a[:, 1] & 0x0F) << 4)
    packed[:, 2] = (a[:, 1] >> 4) & 0xFF
    shape_bytes = packed.tobytes()
    if n & 1:
        tail = int(flat[-1])
        shape_bytes += bytes((tail & 0xFF, (tail >> 8) & 0x0F))

    joint_names_bytes = b"".join(
        name.encode("ascii", "replace")[:31].ljust(32, b"\0") for name in names
    )

    chunks = []
    arrays = {}
    cursor = 0

    def put(key, data, dtype):
        nonlocal cursor
        payload = data if isinstance(data, (bytes, bytearray)) else np.ascontiguousarray(data).tobytes()
        pad = (-len(payload)) & 3
        arrays[key] = {"offset": cursor, "bytes": len(payload), "dtype": dtype}
        chunks.append(payload + b"\0" * pad)
        cursor += len(payload) + pad

    put("jointNames", joint_names_bytes, "u8x32")
    put("jointParents", parents, "i16")
    put("jointOffsets", offsets, "f32")
    put("jointPrerotations", prerot, "f32")
    put("basePositions", base_q, "u16")
    put("uvs", uv_q, "u16")
    put("baseIndices", remap.astype("<u4"), "u32")
    put("indices", texfaces.astype("<u4"), "u32")
    put("skinIndices", skin_ids, "u8")
    put("skinWeights", skin_w, "u16")
    put("shapeScales", shape_scales, "f32")
    put("shapeData", shape_bytes, "u8")

    payload = b"".join(chunks)
    compressed = lzma.compress(payload, format=lzma.FORMAT_XZ, preset=6)
    header = {
        "format": "osgVerse-MHRC",
        "version": 1,
        "source": "Momentum Human Rig v1.2.2 LOD0 (Apache-2.0)",
        "jointCount": len(names),
        "vertexCount": int(vertex_count),
        "renderVertexCount": int(len(remap)),
        "indexCount": int(texfaces.size),
        "shapeCount": int(shape_count),
        "shapeQuantBits": 12,
        "shapeBias": 2048,
        "shapeMax": 2047,
        "posMin": [float(x) for x in pos_min],
        "posMax": [float(x) for x in pos_max],
        "arrays": arrays,
    }
    header_bytes = json.dumps(header, separators=(",", ":")).encode("utf-8")
    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sIII", b"MHRC", 1, len(header_bytes), len(payload)))
        f.write(header_bytes)
        f.write(compressed)
    print(
        f"{out_path}: {out_path.stat().st_size:,} bytes "
        f"({out_path.stat().st_size / 1024 / 1024:.2f} MiB), "
        f"payload {len(payload):,} -> {len(compressed):,} bytes xz"
    )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True, help="directory with rig.npz and lod0.npz")
    ap.add_argument("--out", required=True, help="output .mhrc file")
    args = ap.parse_args()
    assets = Path(args.assets)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    build(assets / "rig.npz", assets / "lod0.npz", out)


if __name__ == "__main__":
    main()
