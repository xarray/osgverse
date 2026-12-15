#!/usr/bin/env node
// Compare a reference still (raw .bgra from capture_ref.mjs) with a port still (BMP from
// tools/shot.ps1) at the same resolution. Pure Node; ffmpeg is only used (optionally) to encode
// the side-by-side PNG, with a pure-JS PNG fallback.
//
// Usage:
//   node tools/ref_capture/compare.mjs --view beach
//       ref  = tmp/refstills/ref-beach.bgra
//       port = tmp/m0/port-beach.bmp_0.bmp
//   node tools/ref_capture/compare.mjs --view beach --ref tmp/refstills/ref-beach.bgra \
//        --port tmp/m0/port-beach.bmp_0.bmp --out tmp/m0/cmp-beach.png
//   node tools/ref_capture/compare.mjs --ref ... --port ... --json --json-out tmp/m0/beach.json
//
// Metrics: per region — mean RGB (ref, port, signed delta port-ref), RMSE and MAE over R,G,B,
// SSIM on Rec.709 luminance (non-overlapping 8x8 blocks, block-centre region assignment),
// luminance percentiles p5/p25/p50/p75/p95 and 256-bin luminance histogram total-variation
// distance ("histL1", 0 = identical distribution, 1 = disjoint).
//
// Regions are FIXED BANDS of the frame (not semantic segmentation):
//   full     entire frame
//   sky      top 38%        (y 0.00-0.38)
//   horizon  middle band    (y 0.38-0.62)
//   fg       bottom 38%     (y 0.62-1.00)
//   center   central 25% box (x 0.375-0.625, y 0.375-0.625)
// For aerial / underwater / waterline views the bands are still well-defined, but read them as
// "upper / middle / lower third" rather than sky/sea/land.
//
// BMP support: 8-bit paletted, 24-bit and 32-bit (BI_RGB or BI_BITFIELDS), bottom-up or top-down,
// uncompressed (BI_RGB) or bitfield masks. The port's --shot output is 24-bit BI_RGB bottom-up.
// Pixel data is read with the header's data offset/palette; 24/32-bit BGR order is converted to RGB.
//
// Differences are expected to be non-zero: this is a WebGPU->OpenGL port, not a bit-exact copy.
// Use the numbers as a regression baseline (same view before/after a change) and to rank gaps.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO = path.resolve(HERE, '..', '..');
const require = createRequire(import.meta.url);
const { encodePng } = require('./bgra2png.cjs');

const REGIONS = [
  { name: 'full', note: 'entire frame', x0: 0, x1: 1, y0: 0, y1: 1 },
  { name: 'sky', note: 'top 38% (y 0.00-0.38)', x0: 0, x1: 1, y0: 0, y1: 0.38 },
  { name: 'horizon', note: 'middle band (y 0.38-0.62)', x0: 0, x1: 1, y0: 0.38, y1: 0.62 },
  { name: 'fg', note: 'bottom 38% (y 0.62-1.00)', x0: 0, x1: 1, y0: 0.62, y1: 1 },
  { name: 'center', note: 'central 25% box', x0: 0.375, x1: 0.625, y0: 0.375, y1: 0.625 },
];

const DEFAULT_FFMPEG = 'C:\\Program Files\\nodejs\\ffmpeg.exe';
const BLOCK = 8;

function parseArgs(argv) {
  const o = {
    view: null,
    ref: null,
    port: null,
    tag: 'ref',
    refDir: 'tmp/refstills',
    portDir: 'tmp/m0',
    out: null,
    json: false,
    jsonOut: null,
    resize: false,
    ffmpeg: process.env.FFMPEG || null,
    failRmse: null,
    failSsim: null,
    quiet: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      const v = argv[++i];
      if (v === undefined) fatal(`missing value for ${a}`);
      return v;
    };
    if (a === '--view') o.view = next();
    else if (a === '--ref') o.ref = next();
    else if (a === '--port') o.port = next();
    else if (a === '--tag') o.tag = next();
    else if (a === '--ref-dir') o.refDir = next();
    else if (a === '--port-dir') o.portDir = next();
    else if (a === '--out') o.out = next();
    else if (a === '--ffmpeg') o.ffmpeg = next();
    else if (a === '--json') o.json = true;
    else if (a === '--json-out') o.jsonOut = next();
    else if (a === '--resize') o.resize = true;
    else if (a === '--fail-rmse') o.failRmse = Number(next());
    else if (a === '--fail-ssim') o.failSsim = Number(next());
    else if (a === '--quiet' || a === '-q') o.quiet = true;
    else if (a === '--help' || a === '-h') {
      console.log(`Tidewater ref-vs-port compare

  --view <name>        view name; derives default --ref/--port paths
  --ref <file.bgra>    reference raw capture (default: <ref-dir>/<tag>-<view>.bgra)
  --port <file>        port still: BMP (default: <port-dir>/port-<view>.bmp_0.bmp; .bmp fallback);
                        a raw .bgra is also accepted (compare two reference captures)
  --tag <name>         reference tag for the default --ref path (default: ref)
  --ref-dir <dir>      default reference dir (default: tmp/refstills)
  --port-dir <dir>     default port dir (default: tmp/m0)
  --out <file.png>     write side-by-side PNG (left = ref, right = port); ffmpeg if available else pure JS
  --ffmpeg <exe>       ffmpeg path for --out (default: env FFMPEG, else ${DEFAULT_FFMPEG}, else PATH ffmpeg)
  --resize             if sizes differ, area-resample the port frame to the reference size
  --json               print the full result as JSON instead of the human table
  --json-out <file>    also write the JSON result to a file
  --fail-rmse <x>      exit 3 if the full-frame RMSE is greater than x (regression gate)
  --fail-ssim <x>      exit 3 if the full-frame SSIM is lower than x (regression gate)
  --help               this text

Exit codes: 0 = compared; 3 = regression gate failed; 1 = error (missing file, bad header, size mismatch).`);
      process.exit(0);
    } else fatal(`unknown argument: ${a}`);
  }
  o.refDir = path.resolve(REPO, o.refDir);
  o.portDir = path.resolve(REPO, o.portDir);
  if (o.ref) o.ref = path.resolve(REPO, o.ref);
  if (o.port) o.port = path.resolve(REPO, o.port);
  if (o.out) o.out = path.resolve(REPO, o.out);
  if (o.jsonOut) o.jsonOut = path.resolve(REPO, o.jsonOut);
  if (o.failRmse !== null && !Number.isFinite(o.failRmse)) fatal('--fail-rmse must be a number');
  if (o.failSsim !== null && !Number.isFinite(o.failSsim)) fatal('--fail-ssim must be a number');
  return o;
}

function fatal(msg) {
  console.error('[compare] ERROR: ' + msg);
  process.exit(1);
}

// ---------------------------------------------------------------- image readers
function readBgra(file) {
  const b = fs.readFileSync(file);
  if (b.length < 8) throw new Error(`${file}: too small for a .bgra header (${b.length} B)`);
  const w = b.readUInt32LE(0);
  const h = b.readUInt32LE(4);
  if (!w || !h || w > 20000 || h > 20000) throw new Error(`${file}: bad .bgra header ${w}x${h}`);
  const expect = 8 + w * h * 4;
  if (b.length !== expect) {
    throw new Error(`${file}: .bgra size ${b.length} != ${expect} for ${w}x${h} (expected 8 + w*h*4)`);
  }
  const data = b.subarray(8);
  const rgb = Buffer.alloc(w * h * 3);
  for (let i = 0, n = w * h; i < n; i++) {
    rgb[i * 3] = data[i * 4 + 2];
    rgb[i * 3 + 1] = data[i * 4 + 1];
    rgb[i * 3 + 2] = data[i * 4];
  }
  return { w, h, rgb, bytes: b.length, kind: 'BGRA8 raw (8-byte w/h header)' };
}

// Any supported still: "BM" signature -> BMP, otherwise raw .bgra (8-byte w/h header).
// Autodetection lets `--port x.bgra` compare two reference captures (e.g. determinism checks).
function readAnyImage(file) {
  const fd = fs.openSync(file, 'r');
  const sig = Buffer.alloc(2);
  let n = 0;
  try { n = fs.readSync(fd, sig, 0, 2, 0); } finally { fs.closeSync(fd); }
  if (n === 2 && sig[0] === 0x42 && sig[1] === 0x4D) return readBmp(file);
  return readBgra(file);
}

function readBmp(file) {
  const b = fs.readFileSync(file);
  if (b.length < 54 || b[0] !== 0x42 || b[1] !== 0x4D) throw new Error(`${file}: not a BMP (missing "BM" signature)`);
  const dataOff = b.readUInt32LE(10);
  const hdrSize = b.readUInt32LE(14);
  const w = b.readInt32LE(18);
  const hRaw = b.readInt32LE(22);
  const planes = b.readUInt16LE(26);
  const bpp = b.readUInt16LE(28);
  const comp = b.readUInt32LE(30);
  const topDown = hRaw < 0;
  const h = Math.abs(hRaw);
  if (w <= 0 || h <= 0) throw new Error(`${file}: bad BMP dimensions ${w}x${h}`);
  if (planes !== 1) throw new Error(`${file}: unsupported BMP planes=${planes}`);
  if (![8, 24, 32].includes(bpp)) throw new Error(`${file}: unsupported BMP bit depth ${bpp} (supported: 8, 24, 32)`);
  if (comp !== 0 && comp !== 3) throw new Error(`${file}: unsupported BMP compression ${comp} (supported: 0=BI_RGB, 3=BI_BITFIELDS)`);
  if (comp === 3 && bpp !== 32) throw new Error(`${file}: BI_BITFIELDS only supported for 32-bit BMP (got ${bpp}-bit)`);
  if (dataOff < 14 + hdrSize) throw new Error(`${file}: bad BMP data offset ${dataOff} (header ${hdrSize})`);
  const bytesPer = bpp / 8;
  const stride = Math.floor((w * bytesPer + 3) / 4) * 4;
  if (dataOff + stride * h > b.length) {
    throw new Error(`${file}: truncated BMP (dataOff=${dataOff}, stride=${stride}, h=${h}, file=${b.length})`);
  }

  let palette = null;
  if (bpp === 8) {
    const palOff = 14 + hdrSize;
    const n = Math.min(256, Math.floor((dataOff - palOff) / 4));
    if (n < 1) throw new Error(`${file}: 8-bit BMP has no palette`);
    palette = new Array(n);
    for (let i = 0; i < n; i++) {
      const o = palOff + i * 4;
      palette[i] = [b[o + 2], b[o + 1], b[o]];
    }
  }

  let masks = null;
  if (comp === 3) {
    // BI_BITFIELDS: masks follow the 40-byte core header, or are embedded at offset 40 when V4/V5.
    const mo = hdrSize >= 52 ? 14 + 40 : 14 + 40;
    masks = { r: b.readUInt32LE(mo), g: b.readUInt32LE(mo + 4), b: b.readUInt32LE(mo + 8) };
    if (!masks.r || !masks.g || !masks.b) throw new Error(`${file}: invalid BI_BITFIELDS masks`);
  }
  const extract = (v, mask) => {
    let shift = 0;
    while (((mask >>> shift) & 1) === 0) shift++;
    const max = mask >>> shift;
    return Math.round((((v & mask) >>> shift) * 255) / max);
  };

  const rgb = Buffer.alloc(w * h * 3);
  for (let y = 0; y < h; y++) {
    const sy = topDown ? y : h - 1 - y;
    const rowOff = dataOff + sy * stride;
    for (let x = 0; x < w; x++) {
      const o = rowOff + x * bytesPer;
      let r, g, bl;
      if (bpp === 8) {
        const p = palette[b[o]] || [0, 0, 0];
        r = p[0]; g = p[1]; bl = p[2];
      } else if (bpp === 24) {
        bl = b[o]; g = b[o + 1]; r = b[o + 2];
      } else if (comp === 0) {
        bl = b[o]; g = b[o + 1]; r = b[o + 2]; // alpha ignored
      } else {
        const v = b.readUInt32LE(o);
        r = extract(v, masks.r); g = extract(v, masks.g); bl = extract(v, masks.b);
      }
      const d = (y * w + x) * 3;
      rgb[d] = r; rgb[d + 1] = g; rgb[d + 2] = bl;
    }
  }
  const kind = `BMP ${bpp}-bit ${comp === 3 ? 'BI_BITFIELDS' : 'BI_RGB'}, dataOff=${dataOff}, ${topDown ? 'top-down' : 'bottom-up'}`;
  return { w, h, rgb, bytes: b.length, kind };
}

function resizeArea(src, sw, sh, dw, dh) {
  const out = Buffer.alloc(dw * dh * 3);
  for (let dy = 0; dy < dh; dy++) {
    const sy0 = (dy * sh) / dh, sy1 = ((dy + 1) * sh) / dh;
    const iy0 = Math.max(0, Math.floor(sy0)), iy1 = Math.min(sh, Math.ceil(sy1));
    for (let dx = 0; dx < dw; dx++) {
      const sx0 = (dx * sw) / dw, sx1 = ((dx + 1) * sw) / dw;
      const ix0 = Math.max(0, Math.floor(sx0)), ix1 = Math.min(sw, Math.ceil(sx1));
      let r = 0, g = 0, b = 0, wsum = 0;
      for (let sy = iy0; sy < iy1; sy++) {
        const wy = Math.min(sy + 1, sy1) - Math.max(sy, sy0);
        if (wy <= 0) continue;
        for (let sx = ix0; sx < ix1; sx++) {
          const wx = Math.min(sx + 1, sx1) - Math.max(sx, sx0);
          if (wx <= 0) continue;
          const wgt = wx * wy;
          const i = (sy * sw + sx) * 3;
          r += src[i] * wgt; g += src[i + 1] * wgt; b += src[i + 2] * wgt; wsum += wgt;
        }
      }
      const o = (dy * dw + dx) * 3;
      out[o] = Math.round(r / wsum); out[o + 1] = Math.round(g / wsum); out[o + 2] = Math.round(b / wsum);
    }
  }
  return out;
}

// ---------------------------------------------------------------- metrics
const LUMA_R = 0.2126, LUMA_G = 0.7152, LUMA_B = 0.0722;

function lumaPlane(rgb, n) {
  const y = new Float32Array(n);
  for (let i = 0; i < n; i++) y[i] = LUMA_R * rgb[i * 3] + LUMA_G * rgb[i * 3 + 1] + LUMA_B * rgb[i * 3 + 2];
  return y;
}

function regionBounds(r, W, H) {
  return {
    x0: Math.round(r.x0 * W), x1: Math.round(r.x1 * W),
    y0: Math.round(r.y0 * H), y1: Math.round(r.y1 * H),
  };
}

function histPercentile(hist, count, p) {
  const target = p * count;
  let acc = 0;
  for (let i = 0; i < 256; i++) {
    acc += hist[i];
    if (acc >= target) return i;
  }
  return 255;
}

function regionPixelMetrics(r, W, H, refRgb, portRgb, refY, portY) {
  const { x0, x1, y0, y1 } = regionBounds(r, W, H);
  let sr = 0, sg = 0, sb = 0, pr = 0, pg = 0, pb = 0;
  let sumAbs = 0, sumSq = 0, count = 0;
  const hRef = new Float64Array(256), hPort = new Float64Array(256);
  for (let y = y0; y < y1; y++) {
    const row = y * W;
    for (let x = x0; x < x1; x++) {
      const i = row + x;
      const d = i * 3;
      const rr = refRgb[d], rg = refRgb[d + 1], rb = refRgb[d + 2];
      const qr = portRgb[d], qg = portRgb[d + 1], qb = portRgb[d + 2];
      sr += rr; sg += rg; sb += rb;
      pr += qr; pg += qg; pb += qb;
      const dr = qr - rr, dg = qg - rg, db = qb - rb;
      sumAbs += Math.abs(dr) + Math.abs(dg) + Math.abs(db);
      sumSq += dr * dr + dg * dg + db * db;
      // 256-bin luminance histograms from the same luma planes used by SSIM
      let a = Math.round(refY[i]); if (a < 0) a = 0; else if (a > 255) a = 255;
      let q = Math.round(portY[i]); if (q < 0) q = 0; else if (q > 255) q = 255;
      hRef[a]++; hPort[q]++;
      count++;
    }
  }
  if (!count) return null;
  const n3 = count * 3;
  const refMean = [sr / count, sg / count, sb / count];
  const portMean = [pr / count, pg / count, pb / count];
  const delta = portMean.map((v, k) => v - refMean[k]);
  let histL1 = 0;
  for (let i = 0; i < 256; i++) histL1 += Math.abs(hRef[i] / count - hPort[i] / count);
  histL1 /= 2;
  const luma = (hist) => ({
    p5: histPercentile(hist, count, 0.05),
    p25: histPercentile(hist, count, 0.25),
    p50: histPercentile(hist, count, 0.5),
    p75: histPercentile(hist, count, 0.75),
    p95: histPercentile(hist, count, 0.95),
  });
  return {
    pixels: count,
    refMean, portMean, delta,
    rmse: Math.sqrt(sumSq / n3),
    mae: sumAbs / n3,
    refLuma: luma(hRef),
    portLuma: luma(hPort),
    histL1,
  };
}

function ssimPass(W, H, refY, portY) {
  const C1 = (0.01 * 255) ** 2;
  const C2 = (0.03 * 255) ** 2;
  const nbX = Math.floor(W / BLOCK);
  const nbY = Math.floor(H / BLOCK);
  const acc = {};
  for (const r of REGIONS) acc[r.name] = { sum: 0, n: 0 };
  for (let by = 0; by < nbY; by++) {
    const cy = by * BLOCK + BLOCK / 2;
    for (let bx = 0; bx < nbX; bx++) {
      const cx = bx * BLOCK + BLOCK / 2;
      let sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
      for (let yy = 0; yy < BLOCK; yy++) {
        const base = (by * BLOCK + yy) * W + bx * BLOCK;
        for (let xx = 0; xx < BLOCK; xx++) {
          const a = refY[base + xx], b = portY[base + xx];
          sa += a; sb += b; saa += a * a; sbb += b * b; sab += a * b;
        }
      }
      const N = BLOCK * BLOCK;
      const ma = sa / N, mb = sb / N;
      const va = saa / N - ma * ma, vb = sbb / N - mb * mb;
      const cov = sab / N - ma * mb;
      const s = ((2 * ma * mb + C1) * (2 * cov + C2)) / ((ma * ma + mb * mb + C1) * (va + vb + C2));
      for (const r of REGIONS) {
        const inX = r.x0 === 0 && r.x1 === 1 ? true : cx >= r.x0 * W && cx < r.x1 * W;
        const inY = r.y0 === 0 && r.y1 === 1 ? true : cy >= r.y0 * H && cy < r.y1 * H;
        if (inX && inY) { acc[r.name].sum += s; acc[r.name].n++; }
      }
    }
  }
  return { acc, nbX, nbY };
}

// ---------------------------------------------------------------- side-by-side PNG
function findFfmpeg(explicit) {
  if (explicit) {
    if (explicit === 'ffmpeg') {
      const r = spawnSync('ffmpeg', ['-version'], { encoding: 'utf8' });
      return r.status === 0 ? 'ffmpeg' : null;
    }
    return fs.existsSync(explicit) ? explicit : null;
  }
  if (fs.existsSync(DEFAULT_FFMPEG)) return DEFAULT_FFMPEG;
  const r = spawnSync('ffmpeg', ['-version'], { encoding: 'utf8' });
  return r.status === 0 ? 'ffmpeg' : null;
}

function writeSideBySide(outFile, W, H, refRgb, portRgb, ffmpegOpt) {
  fs.mkdirSync(path.dirname(outFile), { recursive: true });
  const toBgra = (rgb) => {
    const o = Buffer.alloc(W * H * 4);
    for (let i = 0, n = W * H; i < n; i++) {
      o[i * 4] = rgb[i * 3 + 2];
      o[i * 4 + 1] = rgb[i * 3 + 1];
      o[i * 4 + 2] = rgb[i * 3];
      o[i * 4 + 3] = 255;
    }
    return o;
  };
  const ff = findFfmpeg(ffmpegOpt);
  if (ff) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tw-cmp-'));
    try {
      const a = path.join(dir, 'ref.raw'), b = path.join(dir, 'port.raw');
      fs.writeFileSync(a, toBgra(refRgb));
      fs.writeFileSync(b, toBgra(portRgb));
      const r = spawnSync(ff, [
        '-y', '-hide_banner', '-loglevel', 'error',
        '-f', 'rawvideo', '-pixel_format', 'bgra', '-video_size', `${W}x${H}`, '-i', a,
        '-f', 'rawvideo', '-pixel_format', 'bgra', '-video_size', `${W}x${H}`, '-i', b,
        '-filter_complex', '[0:v][1:v]hstack=inputs=2,format=rgb24',
        '-frames:v', '1', outFile,
      ], { encoding: 'utf8' });
      if (r.status === 0 && fs.existsSync(outFile)) return 'ffmpeg';
      console.error('[compare] ffmpeg side-by-side failed, falling back to pure JS:', (r.stderr || '').trim().split('\n').slice(-2).join(' '));
    } finally {
      try { fs.rmSync(dir, { recursive: true, force: true }); } catch {}
    }
  }
  // Pure-JS fallback: two RGB frames side by side, filter-0 PNG (larger, but dependency-free).
  const sw = W * 2;
  const out = Buffer.alloc(sw * H * 3);
  for (let y = 0; y < H; y++) {
    refRgb.copy(out, y * sw * 3, y * W * 3, (y + 1) * W * 3);
    portRgb.copy(out, y * sw * 3 + W * 3, y * W * 3, (y + 1) * W * 3);
  }
  fs.writeFileSync(outFile, encodePng(out, sw, H));
  return 'pure-js';
}

// ---------------------------------------------------------------- reporting
const f = (v, d = 2) => (v >= 0 ? ' ' : '') + v.toFixed(d);
const f3 = (arr, d = 2) => '(' + arr.map((v) => f(v, d)).join(', ') + ')';

function printTable(res, o) {
  const { width: W, height: H } = res;
  const lines = [];
  lines.push(`=== Tidewater ref vs port: ${res.view} ===`);
  lines.push(`ref  : ${res.ref}`);
  lines.push(`       ${res.refKind}, ${W}x${H}, ${(res.refBytes / 1048576).toFixed(2)} MB`);
  lines.push(`port : ${res.port}`);
  lines.push(`       ${res.portKind}, ${W}x${H}, ${(res.portBytes / 1048576).toFixed(2)} MB` + (res.resized ? '  [area-resampled to ref size]' : ''));
  lines.push('metrics: RGB 0..255, delta = port - ref, RMSE/MAE over R,G,B; SSIM on Rec.709 luma,');
  lines.push('         non-overlapping 8x8 blocks (block-centre region assignment); histL1 = total-variation');
  lines.push('         distance of 256-bin luma histograms (0 identical, 1 disjoint).');
  lines.push('regions: fixed bands, NOT semantic segmentation — sky=top 38%, horizon=38-62%, fg=62-100%,');
  lines.push('         center=central 25% box. For aerial/underwater read them as upper/middle/lower.');
  lines.push('');
  for (const r of REGIONS) {
    const m = res.regions[r.name];
    if (!m) { lines.push(`[${r.name}] (empty)`); continue; }
    lines.push(`[${r.name}] ${m.pixels} px  (${r.note})`);
    lines.push(`  mean RGB   ref  R=${f(m.refMean[0])}  G=${f(m.refMean[1])}  B=${f(m.refMean[2])}`);
    lines.push(`             port R=${f(m.portMean[0])}  G=${f(m.portMean[1])}  B=${f(m.portMean[2])}`);
    lines.push(`             delta (port-ref)  R=${f(m.delta[0])}  G=${f(m.delta[1])}  B=${f(m.delta[2])}`);
    lines.push(`  error      RMSE=${f(m.rmse)}  MAE=${f(m.mae)}`);
    lines.push(`  ssim       ${m.ssim === null ? 'n/a' : f(m.ssim, 4)}  (${m.ssimBlocks} blocks)`);
    lines.push(`  luma ref   p5=${m.refLuma.p5}  p25=${m.refLuma.p25}  p50=${m.refLuma.p50}  p75=${m.refLuma.p75}  p95=${m.refLuma.p95}`);
    lines.push(`  luma port  p5=${m.portLuma.p5}  p25=${m.portLuma.p25}  p50=${m.portLuma.p50}  p75=${m.portLuma.p75}  p95=${m.portLuma.p95}`);
    lines.push(`  histL1     ${m.histL1.toFixed(4)}`);
    lines.push('');
  }
  const full = res.regions.full;
  lines.push(`SUMMARY view=${res.view} full: delta=${f3(full.delta)} RMSE=${f(full.rmse)} MAE=${f(full.mae)} SSIM=${f(full.ssim, 4)} histL1=${full.histL1.toFixed(4)}`);
  if (res.out) lines.push(`side-by-side: ${res.out}  (left = ref, right = port; ${res.outVia})`);
  if (res.gates && res.gates.length) for (const g of res.gates) lines.push(g);
  console.log(lines.join('\n'));
}

// ---------------------------------------------------------------- main
function main() {
  const o = parseArgs(process.argv.slice(2));
  if (!o.view && !o.ref && !o.port) fatal('give --view <name> or --ref <bgra> --port <bmp> (see --help)');
  if (!o.ref) {
    if (!o.view) fatal('--ref is required when --view is not given');
    o.ref = path.join(o.refDir, `${o.tag}-${o.view}.bgra`);
  }
  if (!o.port) {
    if (!o.view) fatal('--port is required when --view is not given');
    const a = path.join(o.portDir, `port-${o.view}.bmp_0.bmp`);
    const b = path.join(o.portDir, `port-${o.view}.bmp`);
    o.port = fs.existsSync(a) ? a : fs.existsSync(b) ? b : a;
  }
  if (!fs.existsSync(o.ref)) fatal(`reference file not found: ${o.ref}\n  Capture it first: node tools/ref_capture/capture_ref.mjs --views ${o.view || '<view>'}`);
  if (!fs.existsSync(o.port)) {
    fatal(`port file not found: ${o.port}\n  Capture it first: powershell -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out tmp/m0/port-${o.view || '<view>'} -Res 2560x1267 -View ${o.view || '<view>'}`);
  }

  const ref = readBgra(o.ref);
  let port = readAnyImage(o.port);
  let resized = false;
  if (port.w !== ref.w || port.h !== ref.h) {
    if (!o.resize) {
      fatal(`size mismatch: ref ${ref.w}x${ref.h} vs port ${port.w}x${port.h}.\n` +
        `  The comparison expects the same resolution (reference bench default 2560x1267; pass -Res 2560x1267 to tools/shot.ps1).\n` +
        `  Pass --resize to area-resample the port frame to the reference size (indicative only — aspect differs).`);
    }
    port = { ...port, rgb: resizeArea(port.rgb, port.w, port.h, ref.w, ref.h), w: ref.w, h: ref.h };
    resized = true;
  }
  const W = ref.w, H = ref.h, n = W * H;
  const refY = lumaPlane(ref.rgb, n);
  const portY = lumaPlane(port.rgb, n);

  const ssim = ssimPass(W, H, refY, portY);
  const regions = {};
  for (const r of REGIONS) {
    const m = regionPixelMetrics(r, W, H, ref.rgb, port.rgb, refY, portY);
    if (!m) { regions[r.name] = null; continue; }
    const a = ssim.acc[r.name];
    m.ssim = a.n ? a.sum / a.n : null;
    m.ssimBlocks = a.n;
    regions[r.name] = m;
  }

  const res = {
    view: o.view || path.basename(o.ref).replace(/\.bgra$/, ''),
    ref: o.ref, port: o.port,
    refKind: ref.kind, portKind: port.kind,
    refBytes: ref.bytes, portBytes: port.bytes,
    width: W, height: H, resized,
    block: BLOCK,
    ssimBlocksTotal: ssim.nbX * ssim.nbY,
    regions,
    out: null, outVia: null,
    gates: [],
  };

  if (o.out) {
    try {
      res.outVia = writeSideBySide(o.out, W, H, ref.rgb, port.rgb, o.ffmpeg);
      res.out = o.out;
    } catch (e) {
      console.error('[compare] WARN: could not write side-by-side PNG:', e.message);
    }
  }

  let gateFailed = false;
  const full = regions.full;
  if (o.failRmse !== null) {
    const ok = full.rmse <= o.failRmse;
    res.gates.push(`GATE RMSE ${full.rmse.toFixed(2)} <= ${o.failRmse}: ${ok ? 'PASS' : 'FAIL'}`);
    if (!ok) gateFailed = true;
  }
  if (o.failSsim !== null) {
    const ok = full.ssim !== null && full.ssim >= o.failSsim;
    res.gates.push(`GATE SSIM ${full.ssim === null ? 'n/a' : full.ssim.toFixed(4)} >= ${o.failSsim}: ${ok ? 'PASS' : 'FAIL'}`);
    if (!ok) gateFailed = true;
  }

  if (o.jsonOut) {
    fs.mkdirSync(path.dirname(o.jsonOut), { recursive: true });
    fs.writeFileSync(o.jsonOut, JSON.stringify(res, null, 2) + '\n');
  }
  if (o.json) console.log(JSON.stringify(res, null, 2));
  else if (!o.quiet) printTable(res, o);
  else {
    console.log(`SUMMARY view=${res.view} full: delta=${f3(full.delta)} RMSE=${f(full.rmse)} MAE=${f(full.mae)} SSIM=${f(full.ssim, 4)} histL1=${full.histL1.toFixed(4)}`);
    if (res.out) console.log(`side-by-side: ${res.out} (left=ref, right=port; ${res.outVia})`);
    for (const g of res.gates) console.log(g);
  }
  process.exit(gateFailed ? 3 : 0);
}

try {
  main();
} catch (e) {
  console.error('[compare] ERROR:', (e && e.message) || e);
  process.exit(1);
}
