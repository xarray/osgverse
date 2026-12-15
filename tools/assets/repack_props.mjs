#!/usr/bin/env node
// Repack the reference's photo-scanned stall props into the layout the port's prop path expects.
//
//   reference/public/models/props  ->  osgverse/applications/tidewater_demo/assets/props
//
// The reference ships the Poly Haven CC0 prop set as one vertex/index buffer (`props.bin` +
// `props.json`), 15 512x512 albedo JPEGs (`p_<layer>_a.jpg`), one `signs.png` and the tiling
// `s_*` surfaces. The port's scanned-prop path (props_scene.inc -> twScan -> prop.vert/prop.frag)
// loads one OBJ per prop plus a single 4x4 albedo atlas and the sign atlas:
//
//   props_atlas_a.raw       2048x2048 RGBA8, 4x4 cells of 512x512, cell c = layers[c] (row = c/4,
//                           col = c%4; 15 layers -> cell 15 stays neutral grey)
//   signs_2048x1024.raw     2048x1024 RGBA8, decoded signs.png verbatim (RGBA, alpha = paint)
//   props_catalog.txt       `name cell vc ic` per prop (props_scene.inc:553-558); cell = primary
//                           layer index (col/row as above); bbox is listed in the comment header
//   meshes/<name>.obj/.mtl  14 OBJs: v / vn / vt / f from props.bin, UVs remapped into the atlas
//
// Conventions (must match textures.inc `twLoadRawRGBA` + prop.frag):
//
//   * Rows are top-down: row 0 is the top of the image. `twLoadRawRGBA` uploads the bytes as-is
//     with OSG's default image origin, so GL's v=0 lands on the first row in memory; the source
//     UVs are glTF / Poly Haven ("image v runs down"), OSG's OBJ reader passes `vt` through
//     unflipped, and the sign geometry in props_scene.inc maps v=0 to the top of the board.
//     Therefore nothing is flipped anywhere: cell row r occupies pixel rows [r*512,(r+1)*512),
//     and the atlas UV is (col+u)/4, (row+v)/4.
//   * Color: the atlases keep the source bytes (albedo JPEGs are sRGB, signs.png is sRGB), exactly
//     what the reference uploads (`rgba8unorm-srgb` in StallKit.js). The decode to linear happens
//     in prop.frag (`twSrgbToLinear`), because twLoadRawRGBA (textures.inc, out of this task's
//     scope) creates the textures as plain RGBA8. So the raw files are faithful copies of the
//     upstream pixels and the color space is explicit in the shader.
//   * Vertex = pos(3), normal(3), uv(2), layer(1) floats; layer indexes `props.json.layers` and
//     picks the atlas cell. indices are local to the prop. Coordinates stay in the reference's
//     prop space (Y up, metres); twScan::place() does the Y-up -> Z-up rotation.
//   * The reference's `wooden_lantern_01` lost its material split in props.bin: StallKit.js
//     `propLayers()` rediscovers the four glass panes (thin, tall, 5.5..30 cm) as connected
//     components and switches them to the `wooden_lantern_01_1` layer. That is reproduced here
//     so the panes map to cell 7 instead of the frame's cell 6 (and cell 7 is not unused).
//   * Winding: a handful of scan triangles are wound opposite to their vertex normals; they are
//     flipped at pack time exactly as OSG's OBJ loader would (otherwise it logs "Some faces ...
//     were reversed by the plugin" once per mesh), so the OBJ is already consistent with the
//     supplied normals.
//   * UVs are clamped half a texel inside the cell before the remap: source UVs reach exactly
//     0.0/1.0 and the atlas has no padding, so an unclamped 1.0 would bilinearly blend in the
//     neighbouring cell.
//
// JPEG decoding needs ffmpeg (the repo has no image library): pass --ffmpeg or set FFMPEG, else
// the script tries `ffmpeg` on PATH and the known local install. PNG (signs.png) is decoded in
// pure Node (zlib) so the sign atlas is byte-exact and does not depend on external tools; a
// preview PNG of both atlases can be written with --preview <dir> for a visual check.
//
// Usage:
//   node tools/assets/repack_props.mjs
//   node tools/assets/repack_props.mjs --preview tmp/m0
//   node tools/assets/repack_props.mjs --src reference/public/models/props --out osgverse/applications/tidewater_demo/assets/props
//
// Deterministic and self-contained: rerunning overwrites the same bytes.

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import crypto from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, '../..');
const DEFAULT_SRC = path.join(ROOT, 'reference/public/models/props');
const DEFAULT_OUT = path.join(ROOT, 'osgverse/applications/tidewater_demo/assets/props');

const ATLAS_SIZE = 2048, CELL = 512, GRID = 4;
const SIGN_W = 2048, SIGN_H = 1024;
const NEUTRAL = [128, 128, 128, 255];
const UV_INSET = 0.5 / CELL;          // half a texel, see header

// ------------------------------------------------------------------------------------------------
// CLI
function usage(exitCode) {
    const text = `repack_props.mjs -- repack the reference photo-scanned props for the port

  --src <dir>      reference props directory (default: reference/public/models/props)
  --out <dir>      output directory (default: osgverse/applications/tidewater_demo/assets/props)
  --ffmpeg <path>  ffmpeg executable used to decode the albedo JPEGs
  --preview <dir>  also write props-atlas-preview.png / props-signs-preview.png there
  --help           this text

Paths may be absolute or relative to the repository root.`;
    (exitCode === 0 ? console.log : console.error)(text);
    process.exit(exitCode);
}

function parseArgs(argv) {
    const o = { src: DEFAULT_SRC, out: DEFAULT_OUT, ffmpeg: null, preview: null };
    for (let i = 0; i < argv.length; i++) {
        const a = argv[i];
        const next = () => {
            if (i + 1 >= argv.length) usage(1);
            return argv[++i];
        };
        if (a === '--help' || a === '-h') usage(0);
        else if (a === '--src') o.src = resolveRoot(next());
        else if (a === '--out') o.out = resolveRoot(next());
        else if (a === '--ffmpeg') o.ffmpeg = next();
        else if (a === '--preview') o.preview = resolveRoot(next());
        else { console.error('unknown argument: ' + a); usage(1); }
    }
    return o;
}

function resolveRoot(p) {
    return path.isAbsolute(p) ? p : path.resolve(ROOT, p);
}

const args = parseArgs(process.argv.slice(2));
const SRC = args.src, OUT = args.out;
const MESH_DIR = path.join(OUT, 'meshes');

// ------------------------------------------------------------------------------------------------
// Small helpers
const sha256 = (buf) => crypto.createHash('sha256').update(buf).digest('hex');
const fmt = (n, d = 6) => Number(n).toFixed(d);
const mean = (a) => a.reduce((s, v) => s + v, 0) / a.length;

// ------------------------------------------------------------------------------------------------
// PNG decode (pure Node; signs.png is 8-bit RGBA). Supports colour types 6 (RGBA), 2 (RGB),
// 4 (grey+alpha) and 0 (grey); non-interlaced 8-bit only, which is what the asset is.
function decodePng(buf, label) {
    const SIG = [137, 80, 78, 71, 13, 10, 26, 10];
    for (let i = 0; i < 8; i++) if (buf[i] !== SIG[i]) throw new Error(label + ': not a PNG');
    let pos = 8, w = 0, h = 0, bitDepth = 0, colorType = -1, interlace = 0;
    const idat = [];
    let palette = null, trns = null;
    while (pos + 8 <= buf.length) {
        const len = buf.readUInt32BE(pos);
        const type = buf.toString('ascii', pos + 4, pos + 8);
        const data = buf.subarray(pos + 8, pos + 8 + len);
        if (type === 'IHDR') {
            w = data.readUInt32BE(0); h = data.readUInt32BE(4);
            bitDepth = data[8]; colorType = data[9]; interlace = data[12];
        } else if (type === 'PLTE') palette = data;
        else if (type === 'tRNS') trns = data;
        else if (type === 'IDAT') idat.push(data);
        else if (type === 'IEND') break;
        pos += 12 + len;
    }
    if (bitDepth !== 8 || interlace !== 0) throw new Error(label + ': unsupported PNG (bit depth ' + bitDepth + ', interlace ' + interlace + ')');
    const channels = { 0: 1, 2: 3, 4: 2, 6: 4 }[colorType];
    if (!channels) throw new Error(label + ': unsupported PNG colour type ' + colorType);
    const raw = zlib.inflateSync(Buffer.concat(idat));
    const stride = w * channels;
    if (raw.length !== (stride + 1) * h) throw new Error(label + ': unexpected PNG payload size ' + raw.length);
    const out = Buffer.alloc(w * h * 4);
    let prev = Buffer.alloc(stride);
    let p = 0;
    for (let y = 0; y < h; y++) {
        const filter = raw[p++];
        const line = Buffer.from(raw.subarray(p, p + stride)); p += stride;
        // unfilter in place (bpp = bytes per pixel; 1 for 8-bit grey)
        const bpp = channels;
        for (let x = 0; x < stride; x++) {
            const a = x >= bpp ? line[x - bpp] : 0, b = prev[x], c = x >= bpp ? prev[x - bpp] : 0;
            let v = line[x];
            if (filter === 1) v = (v + a) & 255;
            else if (filter === 2) v = (v + b) & 255;
            else if (filter === 3) v = (v + ((a + b) >> 1)) & 255;
            else if (filter === 4) {
                const pp = a + b - c, pa = Math.abs(pp - a), pb = Math.abs(pp - b), pc = Math.abs(pp - c);
                v = (v + (pa <= pb && pa <= pc ? a : pb <= pc ? b : c)) & 255;
            } else if (filter !== 0) throw new Error(label + ': bad PNG filter ' + filter + ' at row ' + y);
            line[x] = v;
        }
        for (let x = 0; x < w; x++) {
            const o = (y * w + x) * 4, s = x * channels;
            if (colorType === 6) { out[o] = line[s]; out[o + 1] = line[s + 1]; out[o + 2] = line[s + 2]; out[o + 3] = line[s + 3]; }
            else if (colorType === 2) { out[o] = line[s]; out[o + 1] = line[s + 1]; out[o + 2] = line[s + 2]; out[o + 3] = 255; }
            else if (colorType === 4) { out[o] = out[o + 1] = out[o + 2] = line[s]; out[o + 3] = line[s + 1]; }
            else { out[o] = out[o + 1] = out[o + 2] = line[s]; out[o + 3] = 255; }
        }
        prev = line;
    }
    return { width: w, height: h, data: out };
}

// PNG encode (only used for the optional previews; RGBA8, filter 0).
const CRC_TABLE = (() => {
    const t = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
        let c = n;
        for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
        t[n] = c >>> 0;
    }
    return t;
})();
function crc32(buf) {
    let c = 0xffffffff;
    for (let i = 0; i < buf.length; i++) c = CRC_TABLE[(c ^ buf[i]) & 255] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
}
function encodePng(w, h, rgba) {
    const raw = Buffer.alloc((w * 4 + 1) * h);
    for (let y = 0; y < h; y++) {
        raw[y * (w * 4 + 1)] = 0;
        rgba.copy(raw, y * (w * 4 + 1) + 1, y * w * 4, (y + 1) * w * 4);
    }
    const chunk = (type, data) => {
        const len = Buffer.alloc(4); len.writeUInt32BE(data.length, 0);
        const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
        const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(body), 0);
        return Buffer.concat([len, body, crc]);
    };
    const ihdr = Buffer.alloc(13);
    ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4);
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    return Buffer.concat([
        Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
        chunk('IHDR', ihdr),
        chunk('IDAT', zlib.deflateSync(raw, { level: 6 })),
        chunk('IEND', Buffer.alloc(0)),
    ]);
}

// ------------------------------------------------------------------------------------------------
// JPEG decode through ffmpeg -> RGBA rawvideo on stdout
function findFfmpeg(explicit) {
    const candidates = [];
    if (explicit) candidates.push(explicit);
    if (process.env.FFMPEG) candidates.push(process.env.FFMPEG);
    candidates.push('ffmpeg');
    if (process.platform === 'win32') {
        candidates.push('C:/Program Files/nodejs/ffmpeg.exe', 'C:/ffmpeg/bin/ffmpeg.exe');
    }
    for (const c of candidates) {
        const r = spawnSync(c, ['-hide_banner', '-version'], { encoding: 'utf8' });
        if (r.status === 0) {
            const m = /ffmpeg version (\S+)/.exec(r.stdout || '');
            return { path: c, version: m ? m[1] : '?' };
        }
    }
    throw new Error('ffmpeg not found: pass --ffmpeg, set FFMPEG, or put ffmpeg on PATH');
}

function decodeJpeg(ffmpeg, file, w, h) {
    const r = spawnSync(ffmpeg, [
        '-v', 'error', '-i', file, '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgba', '-',
    ], { maxBuffer: 64 * 1024 * 1024 });
    if (r.status !== 0) {
        throw new Error('ffmpeg failed on ' + file + ': ' + (r.stderr ? r.stderr.toString().trim() : 'exit ' + r.status));
    }
    const want = w * h * 4;
    if (!r.stdout || r.stdout.length !== want) {
        throw new Error(file + ': decoded ' + (r.stdout ? r.stdout.length : 0) + ' bytes, expected ' + want +
                        ' (' + w + 'x' + h + ' RGBA)');
    }
    return r.stdout;
}

// ------------------------------------------------------------------------------------------------
// props.bin / props.json
function readProps(ffmpeg) {
    const jsonPath = path.join(SRC, 'props.json');
    const binPath = path.join(SRC, 'props.bin');
    const info = JSON.parse(fs.readFileSync(jsonPath, 'utf8'));
    const bin = fs.readFileSync(binPath);
    const F = info.vertexFloats;
    if (F !== 9) throw new Error('props.json vertexFloats = ' + F + ', expected 9 (pos3/nrm3/uv2/layer1)');
    if (info.layers.length > GRID * GRID) throw new Error(info.layers.length + ' layers do not fit a ' + GRID + 'x' + GRID + ' atlas');
    if (info.indexCount % 3 !== 0) throw new Error('indexCount is not a multiple of 3');
    if (info.indexByteOffset !== info.vertexCount * F * 4) {
        throw new Error('indexByteOffset ' + info.indexByteOffset + ' != vertexCount*F*4 ' + (info.vertexCount * F * 4));
    }
    const wantBytes = info.indexByteOffset + info.indexCount * 4;
    if (bin.length !== wantBytes) throw new Error('props.bin is ' + bin.length + ' B, expected ' + wantBytes + ' B');
    // copy out of the Buffer's slab so the typed-array views are aligned and independent of it
    const vf = new Float32Array(bin.subarray(0, info.indexByteOffset).buffer.slice(
        bin.byteOffset, bin.byteOffset + info.indexByteOffset));
    const idx = new Uint32Array(bin.buffer.slice(
        bin.byteOffset + info.indexByteOffset, bin.byteOffset + info.indexByteOffset + info.indexCount * 4));
    return { info, vf, idx, jsonPath, binPath };
}

// StallKit.js propLayers(): the decimated lantern came out as one material; its four glass panes
// are the thin flat pieces between the rails (0.2..0.3 m tall, < 1.5 cm thin in one axis) and use
// the second lantern layer (wooden_lantern_01_1). Runs over one prop's local vertices/indices.
function lanternPaneMask(vf, vOff, vCount, idx, iOff, iCount, F) {
    const parent = new Int32Array(vCount);
    for (let i = 0; i < vCount; i++) parent[i] = i;
    const find = (a) => { while (parent[a] !== a) a = parent[a] = parent[parent[a]]; return a; };
    const union = (a, b) => { parent[find(a)] = find(b); };
    const seen = new Map();
    const q = (v) => Math.round(v * 1e4);
    for (let i = 0; i < vCount; i++) {
        const k = (vOff + i) * F;
        const key = q(vf[k]) + ',' + q(vf[k + 1]) + ',' + q(vf[k + 2]);
        if (seen.has(key)) union(i, seen.get(key)); else seen.set(key, i);
    }
    for (let t = 0; t < iCount; t += 3) {
        const a = idx[iOff + t];
        union(a, idx[iOff + t + 1]);
        union(a, idx[iOff + t + 2]);
    }
    const box = new Map();
    for (let i = 0; i < vCount; i++) {
        const r = find(i), k = (vOff + i) * F;
        let b = box.get(r);
        if (!b) { b = [1e9, 1e9, 1e9, -1e9, -1e9, -1e9]; box.set(r, b); }
        for (let j = 0; j < 3; j++) {
            b[j] = Math.min(b[j], vf[k + j]);
            b[j + 3] = Math.max(b[j + 3], vf[k + j]);
        }
    }
    const mask = new Uint8Array(vCount);
    for (let i = 0; i < vCount; i++) {
        const b = box.get(find(i));
        const pane = (b[4] - b[1] > 0.2) && (b[1] > 0.045) && (b[4] < 0.3) &&
                     (Math.min(b[3] - b[0], b[5] - b[2]) < 0.015);
        mask[i] = pane ? 1 : 0;
    }
    return mask;
}

// ------------------------------------------------------------------------------------------------
// Atlas
function buildAtlas(info, ffmpeg, report) {
    const atlas = Buffer.alloc(ATLAS_SIZE * ATLAS_SIZE * 4);
    for (let i = 0; i < atlas.length; i += 4) {
        atlas[i] = NEUTRAL[0]; atlas[i + 1] = NEUTRAL[1]; atlas[i + 2] = NEUTRAL[2]; atlas[i + 3] = NEUTRAL[3];
    }
    info.layers.forEach((layer, cell) => {
        const file = path.join(SRC, 'p_' + layer + '_a.jpg');
        if (!fs.existsSync(file)) throw new Error('missing albedo for layer ' + cell + ' (' + layer + '): ' + file);
        const rgba = decodeJpeg(ffmpeg, file, CELL, CELL);
        const col = cell % GRID, row = Math.floor(cell / GRID);
        for (let y = 0; y < CELL; y++) {
            const src = y * CELL * 4;
            rgba.copy(atlas, ((row * CELL + y) * ATLAS_SIZE + col * CELL) * 4, src, src + CELL * 4);
        }
        report.layers.push({ cell, layer, col, row, file: path.basename(file) });
    });
    const used = info.layers.length;
    report.atlas = {
        size: ATLAS_SIZE, cell: CELL, grid: GRID, usedCells: used,
        neutralCells: GRID * GRID - used, neutral: NEUTRAL.join(','),
        bytes: atlas.length, sha256: sha256(atlas),
        png: null,
    };
    return atlas;
}

function buildSigns(report) {
    const file = path.join(SRC, 'signs.png');
    const png = fs.readFileSync(file);
    const img = decodePng(png, 'signs.png');
    if (img.width !== SIGN_W || img.height !== SIGN_H) {
        throw new Error('signs.png is ' + img.width + 'x' + img.height + ', expected ' + SIGN_W + 'x' + SIGN_H);
    }
    const raw = img.data;
    let transparent = 0, opaque = 0, partial = 0;
    const rgb = [];
    for (let i = 0; i < raw.length; i += 4) {
        if (raw[i + 3] === 0) transparent++; else if (raw[i + 3] === 255) opaque++; else partial++;
        rgb.push(raw[i], raw[i + 1], raw[i + 2]);
    }
    report.signs = {
        file: path.basename(file), pngBytes: png.length, width: img.width, height: img.height,
        bytes: raw.length, sha256: sha256(raw),
        alpha: { transparent, opaque, partial },
        meanRGB: [0, 1, 2].map((c) => +mean(rgb.filter((_, i) => i % 3 === c)).toFixed(2)),
        png: null,
    };
    return raw;
}

// ------------------------------------------------------------------------------------------------
// OBJ / MTL / catalog
function writeMesh(name, prop, layers, vf, idx, report) {
    const { vOff, vCount, iOff, iCount } = prop;
    const F = 9;
    // per-vertex texture layer; the lantern's glass panes are split out like StallKit.propLayers
    const layer = new Int32Array(vCount);
    for (let i = 0; i < vCount; i++) layer[i] = Math.round(vf[(vOff + i) * F + 8]);
    let panes = 0, paneLayer = -1;
    if (name === 'wooden_lantern_01') {
        paneLayer = layers.indexOf('wooden_lantern_01_1');
        if (paneLayer >= 0) {
            const mask = lanternPaneMask(vf, vOff, vCount, idx, iOff, iCount, F);
            for (let i = 0; i < vCount; i++) if (mask[i]) { layer[i] = paneLayer; panes++; }
        }
    }
    const layerCounts = new Map();
    for (let i = 0; i < vCount; i++) {
        const l = layer[i];
        if (!(l >= 0 && l < layers.length)) throw new Error(name + ': vertex ' + i + ' has layer ' + l + ' outside 0..' + (layers.length - 1));
        layerCounts.set(l, (layerCounts.get(l) || 0) + 1);
    }
    // primary cell = the layer most vertices use (the OBJ itself remaps each vertex's own layer)
    let cell = -1, best = -1;
    for (const [l, n] of layerCounts) if (n > best || (n === best && l < cell)) { best = n; cell = l; }

    // UVs: clamp half a texel inside the cell, then remap layer cell -> 4x4 atlas
    const uv = new Float64Array(vCount * 2);
    let uMin = 9, uMax = -9, vMin = 9, vMax = -9;
    for (let i = 0; i < vCount; i++) {
        const k = (vOff + i) * F;
        const u = Math.min(1 - UV_INSET, Math.max(UV_INSET, vf[k + 6]));
        const v = Math.min(1 - UV_INSET, Math.max(UV_INSET, vf[k + 7]));
        const l = layer[i], col = l % GRID, row = Math.floor(l / GRID);
        const ua = (col + u) / GRID, va = (row + v) / GRID;
        uv[i * 2] = ua; uv[i * 2 + 1] = va;
        uMin = Math.min(uMin, ua); uMax = Math.max(uMax, ua);
        vMin = Math.min(vMin, va); vMax = Math.max(vMax, va);
    }
    // validate indices
    for (let t = 0; t < iCount; t++) if (idx[iOff + t] >= vCount) throw new Error(name + ': index ' + idx[iOff + t] + ' out of range (vCount ' + vCount + ')');
    if (iCount % 3 !== 0) throw new Error(name + ': iCount ' + iCount + ' not a multiple of 3');

    const vLines = [], nLines = [], tLines = [], fLines = [];
    for (let i = 0; i < vCount; i++) {
        const k = (vOff + i) * F;
        vLines.push('v ' + fmt(vf[k], 6) + ' ' + fmt(vf[k + 1], 6) + ' ' + fmt(vf[k + 2], 6));
        nLines.push('vn ' + fmt(vf[k + 3], 6) + ' ' + fmt(vf[k + 4], 6) + ' ' + fmt(vf[k + 5], 6));
        tLines.push('vt ' + fmt(uv[i * 2], 7) + ' ' + fmt(uv[i * 2 + 1], 7));
    }
    // OSG's OBJ loader auto-reverses any triangle whose winding disagrees with its vertex normals
    // ("Some faces ... were reversed by the plugin", one warning per mesh). A few faces of the
    // scan set are wound opposite to their normals; normalize them here exactly as the loader
    // would (swap the 2nd/3rd corner), so the OBJ is already consistent with the reference's
    // normals/back-face convention and the runtime log stays free of that warning.
    const cornerPos = (i) => { const k = (vOff + i) * F; return [vf[k], vf[k + 1], vf[k + 2]]; };
    const cornerNrm = (i) => { const k = (vOff + i) * F; return [vf[k + 3], vf[k + 4], vf[k + 5]]; };
    let flipped = 0;
    for (let t = 0; t < iCount; t += 3) {
        let a = idx[iOff + t], b = idx[iOff + t + 1], c = idx[iOff + t + 2];
        const pa = cornerPos(a), pb = cornerPos(b), pc = cornerPos(c);
        const na = cornerNrm(a), nb = cornerNrm(b), nc = cornerNrm(c);
        const ux = pb[0] - pa[0], uy = pb[1] - pa[1], uz = pb[2] - pa[2];
        const vx = pc[0] - pa[0], vy = pc[1] - pa[1], vz = pc[2] - pa[2];
        const gx = uy * vz - uz * vy, gy = uz * vx - ux * vz, gz = ux * vy - uy * vx;
        const ax = na[0] + nb[0] + nc[0], ay = na[1] + nb[1] + nc[1], az = na[2] + nb[2] + nc[2];
        if (gx * ax + gy * ay + gz * az < 0) { const tmp = b; b = c; c = tmp; flipped++; }
        const ia = a + 1, ib = b + 1, ic = c + 1;
        fLines.push('f ' + ia + '/' + ia + '/' + ia + ' ' + ib + '/' + ib + '/' + ib + ' ' + ic + '/' + ic + '/' + ic);
    }
    const header = [
        '# Tidewater photo-scanned prop: ' + name,
        '# source: reference/public/models/props/props.bin (vOff ' + vOff + ', iOff ' + iOff + ')',
        '# atlas: 2048^2 RGBA8, 4x4 cells of 512; cell = layer, col = cell%4, row = cell/4',
        '# layers used: ' + [...layerCounts.keys()].sort((a, b) => a - b).join(', ') +
            ' (primary cell ' + cell + ')' + (panes ? '; ' + panes + ' glass-pane vertices on cell ' + paneLayer : ''),
        '# rows are top-down; vt = (col+u)/4, (row+v)/4 in atlas space (see textures.inc / prop.frag)',
        '# generated by tools/assets/repack_props.mjs -- do not edit by hand',
    ];
    const obj = [
        ...header,
        'mtllib ' + name + '.mtl',
        'o ' + name,
        ...vLines,
        ...nLines,
        ...tLines,
        'usemtl prop',
        ...fLines,
        '',
    ].join('\n');
    const mtl = [
        '# generated by tools/assets/repack_props.mjs',
        '# The runtime uses its own prop.vert/prop.frag and the atlas; this is only so OSG\'s OBJ',
        '# loader does not warn about a missing material.',
        'newmtl prop',
        'Ka 0.000000 0.000000 0.000000',
        'Kd 1.000000 1.000000 1.000000',
        'Ks 0.000000 0.000000 0.000000',
        'Ns 0.000000',
        'd 1.000000',
        'illum 1',
        '',
    ].join('\n');
    fs.writeFileSync(path.join(MESH_DIR, name + '.obj'), obj);
    fs.writeFileSync(path.join(MESH_DIR, name + '.mtl'), mtl);

    const p = { name, cell, vc: vCount, ic: iCount, layers: [...layerCounts.keys()].sort((a, b) => a - b), panes, flipped,
                min: prop.min, max: prop.max,
                uvAtlas: [uMin, uMax, vMin, vMax], objBytes: Buffer.byteLength(obj), mtlBytes: Buffer.byteLength(mtl) };
    report.props.push(p);
    return p;
}

function writeCatalog(report) {
    const lines = [
        '# Tidewater props_catalog.txt -- photo-scanned props (read by twScan::load, props.inc)',
        '# columns: name cell vc ic',
        '#   cell = primary atlas cell (layer index); atlas cell = (col = cell%4, row = cell/4) in the',
        '#   2048^2 4x4 atlas props_atlas_a.raw. The OBJ carries the per-vertex cell remap in its vt',
        '#   (wooden_lantern_01 uses cell 6 for the frame and cell 7 for the glass panes).',
        '#   vc/ic are the reference vertex/index counts from props.json (triangles = ic/3).',
        '# layer -> cell: ' + report.layers.map((l) => l.layer + '=' + l.cell).join(' '),
        '# bbox (reference prop space, metres, min / max):',
        ...report.props.map((p) => '#   ' + p.name.padEnd(26) + ' ' +
            p.min.map((x) => fmt(x, 4)).join(' ') + ' / ' + p.max.map((x) => fmt(x, 4)).join(' ')),
        '# generated by tools/assets/repack_props.mjs -- do not edit by hand',
    ];
    for (const p of report.props) lines.push([p.name, p.cell, p.vc, p.ic].join(' '));
    lines.push('');
    fs.writeFileSync(path.join(OUT, 'props_catalog.txt'), lines.join('\n'));
}

// ------------------------------------------------------------------------------------------------
// Main
function main() {
    if (!fs.existsSync(path.join(SRC, 'props.json'))) throw new Error('props.json not found under ' + SRC);
    fs.mkdirSync(MESH_DIR, { recursive: true });
    const ffmpeg = findFfmpeg(args.ffmpeg);
    console.log('repack_props: src=' + SRC);
    console.log('repack_props: out=' + OUT);
    console.log('repack_props: ffmpeg=' + ffmpeg.path + ' (' + ffmpeg.version + ')');

    const { info, vf, idx } = readProps(ffmpeg);
    const report = { layers: [], props: [], atlas: null, signs: null };

    // 1. prop albedo atlas
    const atlas = buildAtlas(info, ffmpeg.path, report);
    fs.writeFileSync(path.join(OUT, 'props_atlas_a.raw'), atlas);

    // 2. sign atlas
    const signs = buildSigns(report);
    fs.writeFileSync(path.join(OUT, 'signs_2048x1024.raw'), signs);

    // 3. meshes + catalog
    const names = Object.keys(info.props);
    let totalV = 0, totalI = 0;
    for (const name of names) {
        const prop = info.props[name];
        if (prop.vOff + prop.vCount > info.vertexCount) throw new Error(name + ': vOff+vCount beyond vertexCount');
        if (prop.iOff + prop.iCount > info.indexCount) throw new Error(name + ': iOff+iCount beyond indexCount');
        writeMesh(name, prop, info.layers, vf, idx, report);
        totalV += prop.vCount; totalI += prop.iCount;
    }
    if (totalV !== info.vertexCount || totalI !== info.indexCount) {
        throw new Error('props do not cover the buffer: ' + totalV + '/' + totalI + ' vs ' + info.vertexCount + '/' + info.indexCount);
    }
    writeCatalog(report);

    // 4. optional previews (top-down rows, so the PNG matches the raw file 1:1)
    if (args.preview) {
        fs.mkdirSync(args.preview, { recursive: true });
        const atlasPng = path.join(args.preview, 'props-atlas-preview.png');
        const signsPng = path.join(args.preview, 'props-signs-preview.png');
        fs.writeFileSync(atlasPng, encodePng(ATLAS_SIZE, ATLAS_SIZE, atlas));
        fs.writeFileSync(signsPng, encodePng(SIGN_W, SIGN_H, signs));
        report.atlas.png = atlasPng;
        report.signs.png = signsPng;
    }

    // 5. summary
    console.log('atlas  ' + report.atlas.size + '^2 RGBA8, ' + report.atlas.usedCells + ' cells used, ' +
                report.atlas.neutralCells + ' neutral, ' + report.atlas.bytes + ' B  sha256=' + report.atlas.sha256);
    console.log('signs  ' + report.signs.width + 'x' + report.signs.height + ' RGBA8, ' + report.signs.bytes +
                ' B  sha256=' + report.signs.sha256 + '  alpha(0/partial/255)=' +
                report.signs.alpha.transparent + '/' + report.signs.alpha.partial + '/' + report.signs.alpha.opaque);
    console.log('props  ' + report.props.length + ' meshes, ' + totalV + ' vertices, ' + totalI + ' indices (' + (totalI / 3) + ' tris)');
    for (const p of report.props) {
        console.log('  ' + p.name.padEnd(26) + ' cell=' + String(p.cell).padStart(2) +
                    ' vc=' + String(p.vc).padStart(5) + ' ic=' + String(p.ic).padStart(6) +
                    ' layers=[' + p.layers.join(',') + ']' + (p.panes ? ' panes=' + p.panes : '') +
                    (p.flipped ? ' winding-flipped=' + p.flipped : '') +
                    ' uvAtlas=[' + p.uvAtlas.map((x) => fmt(x, 4)).join(', ') + ']');
    }
    const objCount = fs.readdirSync(MESH_DIR).filter((f) => f.endsWith('.obj')).length;
    const mtlCount = fs.readdirSync(MESH_DIR).filter((f) => f.endsWith('.mtl')).length;
    console.log('files  ' + objCount + ' obj, ' + mtlCount + ' mtl, catalog=' +
                fs.statSync(path.join(OUT, 'props_catalog.txt')).size + ' B' +
                (args.preview ? ', previews in ' + args.preview : ''));
    console.log('OK');
}

try {
    main();
} catch (e) {
    console.error('repack_props FAILED: ' + (e && e.stack ? e.stack : e));
    process.exit(1);
}
