#!/usr/bin/env python3
"""Generate compact MHR face landmark metadata from mhr_base_v1.mhrc.

The canonical landmark coordinates are expressed in MHR centimetre character
space (Y-up, +Z facing forward) and snapped to the nearest unique vertex of the
loaded mesh. Paired landmarks are generated for both sides with explicit mirror
vertex indices. Run after pack_mhr.py:

  python applications/game_humansculpt/tools/build_face_landmarks.py \
    --asset assets/models/Characters/mhr/mhr_base_v1.mhrc \
    --out assets/models/Characters/mhr/mhr_face_landmarks.json
"""
import argparse
import json
import lzma
import struct

import numpy as np


def load_asset(path):
    data = open(path, "rb").read()
    assert data[:4] == b"MHRC"
    version, header_size, payload_size = struct.unpack_from("<III", data, 4)
    header = json.loads(data[16:16 + header_size].decode("utf-8"))
    payload = lzma.decompress(data[16 + header_size:])
    arrays = header["arrays"]

    def arr(name, dtype):
        a = arrays[name]
        return np.frombuffer(payload, dtype=dtype,
                             count=a["bytes"] // np.dtype(dtype).itemsize,
                             offset=a["offset"])

    vcount = header["vertexCount"]
    pos_min = np.array(header["posMin"], dtype=np.float64)
    pos_max = np.array(header["posMax"], dtype=np.float64)
    raw = arr("basePositions", np.uint16).reshape(-1, 3) / 65535.0
    pos_cm = pos_min + (pos_max - pos_min) * raw  # header min/max are in cm
    assert len(pos_cm) == vcount
    return pos_cm


MIDLINE = [
    # id, label, region, canonical cm, kernel radius cm
    ("crown", "Crown", "Top", (0.0, 172.5, 2.5), 5.0),
    ("forehead", "Forehead", "Top", (0.0, 167.0, 12.6), 4.5),
    ("glabella", "Glabella", "Brows", (0.0, 164.3, 13.4), 3.5),
    ("noseBridge", "Nasal bridge", "Nose", (0.0, 162.0, 14.4), 3.0),
    ("noseTip", "Nose tip", "Nose", (0.0, 159.1, 15.5), 3.0),
    ("noseBase", "Nose base", "Nose", (0.0, 157.5, 14.6), 2.8),
    ("philtrum", "Philtrum", "Mouth", (0.0, 156.4, 14.4), 2.8),
    ("upperLip", "Upper lip", "Mouth", (0.0, 155.94, 14.18), 2.8),
    ("lipLine", "Lip line", "Mouth", (0.0, 155.55, 14.1), 2.6),
    ("lowerLip", "Lower lip", "Mouth", (0.0, 155.24, 14.15), 2.8),
    ("chinCrease", "Chin crease", "Jaw", (0.0, 153.5, 13.8), 3.5),
    ("chin", "Chin point", "Jaw", (0.0, 150.94, 12.67), 4.0),
    ("neckFront", "Neck front", "Neck", (0.0, 146.5, 9.5), 4.5),
]

PAIRS_LEFT = [
    ("eyeInner", "Eye inner corner", "Eyes", (1.84, 162.15, 11.74), 2.8),
    ("eyeUpper", "Upper lid", "Eyes", (3.17, 162.75, 12.12), 2.8),
    ("eyeOuter", "Eye outer corner", "Eyes", (4.64, 162.24, 11.18), 2.8),
    ("eyeLower", "Lower lid", "Eyes", (3.25, 161.87, 12.01), 2.8),
    ("browInner", "Inner brow", "Brows", (1.8, 164.0, 12.6), 3.2),
    ("browArch", "Brow arch", "Brows", (3.3, 164.3, 12.7), 3.2),
    ("browOuter", "Outer brow", "Brows", (5.1, 164.0, 11.8), 3.2),
    ("temple", "Temple", "Proportions", (6.7, 164.5, 8.5), 4.5),
    ("cheekbone", "Cheekbone", "Cheeks", (5.0, 160.0, 11.5), 3.8),
    ("cheek", "Cheek", "Cheeks", (4.8, 157.5, 11.8), 4.0),
    ("noseSide", "Nose sidewall", "Nose", (1.8, 160.0, 14.3), 2.8),
    ("nostril", "Nostril wing", "Nose", (1.35, 157.6, 14.7), 2.6),
    ("upperLipSide", "Upper lip side", "Mouth", (1.3, 156.0, 14.2), 2.8),
    ("mouthCorner", "Mouth corner", "Mouth", (2.45, 155.72, 13.01), 3.0),
    ("lowerLipSide", "Lower lip side", "Mouth", (1.3, 155.2, 14.1), 2.8),
    ("jawAngle", "Jaw angle", "Jaw", (4.7, 152.0, 8.5), 4.2),
    ("jawSide", "Jaw side", "Jaw", (4.3, 154.0, 10.5), 4.0),
    ("chinSide", "Chin side", "Jaw", (1.5, 151.5, 12.5), 3.2),
    ("earTop", "Ear top", "Ears", (8.2, 162.5, 1.0), 3.5),
    ("earLobe", "Ear lobe", "Ears", (8.0, 157.2, 1.5), 3.2),
    ("skullSide", "Skull side", "Proportions", (7.5, 166.0, 3.5), 5.0),
    ("skullTopSide", "Skull top side", "Proportions", (5.0, 170.5, 4.0), 5.0),
    ("skullBackSide", "Skull back side", "Proportions", (4.5, 164.0, -5.0), 5.0),
]


def choose(pos_cm, candidates, xyz):
    d = np.linalg.norm(pos_cm[candidates] - np.array(xyz), axis=1)
    k = int(np.argmin(d))
    return int(candidates[k]), float(d[k])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--asset", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    pos_cm = load_asset(args.asset)
    head_candidates = np.where(
        (pos_cm[:, 1] > 143.0) & (pos_cm[:, 1] < 175.0) & (np.abs(pos_cm[:, 0]) < 12.0)
    )[0]

    landmarks = []
    report = []
    for lid, label, region, xyz, radius in MIDLINE:
        idx, dist = choose(pos_cm, head_candidates, xyz)
        if abs(pos_cm[idx][0]) > 1.5:
            # Force a true midline vertex near x=0.
            near = head_candidates[np.abs(pos_cm[head_candidates][:, 0]) < 0.6]
            idx, dist = choose(pos_cm, near, xyz)
        landmarks.append({
            "id": lid, "label": label, "region": region,
            "vertex": idx, "mirror": idx, "radiusCm": radius,
            "baseCm": [round(float(x), 3) for x in pos_cm[idx]],
        })
        report.append((lid, idx, dist))

    for base_lid, label, region, xyz, radius in PAIRS_LEFT:
        lid_l = base_lid + "L"
        lid_r = base_lid + "R"
        v_l, d_l = choose(pos_cm, head_candidates, xyz)
        mirrored_xyz = (-xyz[0], xyz[1], xyz[2])
        v_r, d_r = choose(pos_cm, head_candidates, mirrored_xyz)
        if v_l == v_r:
            v_r, d_r = choose(pos_cm, head_candidates, (-xyz[0] - 0.5, xyz[1], xyz[2]))
        for lid, vid, mirror, lbl, dist in [
            (lid_l, v_l, v_r, label + " L", d_l),
            (lid_r, v_r, v_l, label + " R", d_r),
        ]:
            landmarks.append({
                "id": lid, "label": lbl, "region": region,
                "vertex": int(vid), "mirror": int(mirror), "radiusCm": radius,
                "baseCm": [round(float(x), 3) for x in pos_cm[vid]],
            })
            report.append((lid, vid, dist))

    # FaceParameters/FaceSculptState address landmarks by landmark index for mirroring.
    by_vertex = {int(item["vertex"]): i for i, item in enumerate(landmarks)}
    for item in landmarks:
        mirror_vertex = int(item["mirror"])
        item["mirrorVertex"] = mirror_vertex
        item["mirror"] = by_vertex.get(mirror_vertex, by_vertex[int(item["vertex"])])

    out = {
        "version": 1,
        "description": "MHR v1.2.2 LOD0 face landmarks snapped to unique vertices; canonical coordinates in MHR cm character space. 'mirror' is the paired landmark index. Generated by tools/build_face_landmarks.py.",
        "landmarks": landmarks,
    }
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(out, f, indent=2)
        f.write("\n")
    print("Wrote %d landmarks to %s" % (len(landmarks), args.out))
    for lid, vid, dist in report:
        print("  %-16s vertex %6d snap %.2f cm" % (lid, vid, dist))


if __name__ == "__main__":
    main()
