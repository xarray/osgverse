#!/usr/bin/env node
// Build the Tidewater demo's humpback whale asset drop from the upstream reference assets.
//
//   node tools/assets/make_whale_assets.mjs            # generate assets/whale/*
//   node tools/assets/make_whale_assets.mjs --check    # verify the checked-in/generated files (no writes)
//   node tools/assets/make_whale_assets.mjs --out DIR  # write somewhere else (e.g. a staging drop)
//   node tools/assets/make_whale_assets.mjs --in DIR   # read another reference/public/models/whale copy
//
// Inputs  (default reference/public/models/whale/):
//   humpback.bin          upstream geometry, copied byte for byte (3 469 416 B; 3 LODs)
//   humpback.json         rig manifest (centerline, snout/notch, blowhole, pectoral pivots)
//   humpback_albedo.png   4096x2048 RGBA8 sRGB albedo
//   humpback_height.png   4096x2048 RGBA8 height, 16-bit packed in R (hi) / G (lo)
//
// Outputs (default osgverse/applications/tidewater_demo/assets/whale/):
//   humpback.bin                geometry, unchanged
//   twwhale_rig.txt             flattened manifest, parsed by whale.inc readRigFile():
//                                 snoutZ / notchZ / blowhole x y z / pecL x y z / pecR x y z / c z y
//   whale_albedo_1024x512.raw   sRGB albedo, 4x box-downsampled, RGBA8 (2 097 152 B)
//   whale_normal_1024x512.raw   tangent normal (xyz, 8-bit) + height/AO (a), RGBA8 (2 097 152 B)
//
// whale.inc reads the two .raw files with twLoadRawRGBA(1024, 512) and the bin with a hard-coded
// LOD table; --check cross-checks that table against humpback.json ("levels") too. The raw formats
// and the normal derivation are the ones the P16 port was built against (the audit's
// tmp/audit/life/make_whale_assets.mjs), kept byte-identical so the drop is reproducible.
//
// No external dependencies: the PNG decode uses node:zlib only and supports the 8-bit RGBA,
// non-interlaced PNGs the upstream ships. Run from anywhere; the default paths are anchored at
// the repository root (this file lives in tools/assets/).

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, '..', '..');
const DEFAULT_IN = path.join(ROOT, 'reference', 'public', 'models', 'whale');
const DEFAULT_OUT = path.join(ROOT, 'osgverse', 'applications', 'tidewater_demo', 'assets', 'whale');
const WHALE_INC = path.join(ROOT, 'osgverse', 'applications', 'tidewater_demo', 'whale.inc');

// ---- target format constants (must match whale.inc and the reference manifest) -----------------
const TEX_W = 1024, TEX_H = 512;          // raw texture size expected by whale.inc twLoadRawRGBA
const EXPECTED_BIN_BYTES = 3469416;       // 3 469 416 B, as logged by whale.inc ("whale model:")
const EXPECTED_RIG_BYTES = 3571;          // 3.5 KB flattened rig manifest (informational)
const EXPECTED_TEX_BYTES = TEX_W * TEX_H * 4;   // 2 097 152 B
// Height relief slope gain. The upstream's missing decode_height.py had its own; this is the P16
// tuning (tmp/audit/life/make_whale_assets.mjs). Changing it changes every normal byte + hash.
const NORMAL_STRENGTH = 10.0;

const OUTPUTS = [
  'humpback.bin',
  'twwhale_rig.txt',
  'whale_albedo_1024x512.raw',
  'whale_normal_1024x512.raw',
];

function parseArgs(argv) {
  const opt = { check: false, inDir: DEFAULT_IN, outDir: DEFAULT_OUT, help: false };
  for (let i = 0; i < argv.length; ++i) {
    const a = argv[i];
    if (a === '--check') opt.check = true;
    else if (a === '--help' || a === '-h') opt.help = true;
    else if (a === '--in' || a === '--out') {
      const v = argv[++i];
      if (!v) throw new Error(`${a} needs a directory`);
      if (a === '--in') opt.inDir = path.resolve(v);
      else opt.outDir = path.resolve(v);
    } else if (a.startsWith('--in=')) opt.inDir = path.resolve(a.slice(5));
    else if (a.startsWith('--out=')) opt.outDir = path.resolve(a.slice(6));
    else throw new Error(`unknown argument: ${a} (try --help)`);
  }
  return opt;
}

const USAGE = `usage: node tools/assets/make_whale_assets.mjs [--check] [--in DIR] [--out DIR]

  --check     verify the output files without writing (sizes, bytes, whale.inc LOD table)
  --in DIR    reference whale asset dir (default reference/public/models/whale)
  --out DIR   output whale asset dir (default osgverse/applications/tidewater_demo/assets/whale)
  --help      this text`;

// ---- PNG: 8-bit RGBA, non-interlaced (the only format the upstream albedo/height use) ----------
function decodePNG(file) {
  const u8 = fs.readFileSync(file);
  if (u8.length < 8 || u8.readUInt32BE(0) !== 0x89504e47 || u8.readUInt32BE(4) !== 0x0d0a1a0a)
    throw new Error(`not a PNG: ${file}`);
  const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
  let p = 8, w = 0, h = 0, bit = 0, ct = 0, inter = 0, sawIhdr = false;
  const idat = [];
  while (p + 8 <= u8.length) {
    const len = dv.getUint32(p);
    const type = String.fromCharCode(u8[p + 4], u8[p + 5], u8[p + 6], u8[p + 7]);
    const body = p + 8;
    if (body + len + 4 > u8.length) throw new Error(`truncated PNG chunk ${type} in ${file}`);
    if (type === 'IHDR') {
      w = dv.getUint32(body); h = dv.getUint32(body + 4);
      bit = u8[body + 8]; ct = u8[body + 9]; inter = u8[body + 12];
      sawIhdr = true;
      if (bit !== 8 || ct !== 6 || inter !== 0)
        throw new Error(`unsupported PNG ${file}: bit=${bit} ct=${ct} inter=${inter} (need 8-bit RGBA non-interlaced)`);
    } else if (type === 'IDAT') idat.push(u8.subarray(body, body + len));
    else if (type === 'IEND') break;
    p += 12 + len;
  }
  if (!sawIhdr || !w || !h) throw new Error(`PNG has no IHDR: ${file}`);
  const raw = zlib.inflateSync(Buffer.concat(idat));
  const stride = w * 4;
  if (raw.length !== (stride + 1) * h)
    throw new Error(`PNG scanline size mismatch in ${file}: ${raw.length} != ${(stride + 1) * h}`);
  const out = Buffer.alloc(stride * h);
  for (let y = 0; y < h; ++y) {
    const f = raw[y * (stride + 1)];
    const src = y * (stride + 1) + 1, dst = y * stride, prev = dst - stride;
    for (let x = 0; x < stride; ++x) {
      const a = x >= 4 ? out[dst + x - 4] : 0;
      const b = y > 0 ? out[prev + x] : 0;
      const c = x >= 4 && y > 0 ? out[prev + x - 4] : 0;
      let v = raw[src + x];
      if (f === 1) v += a;
      else if (f === 2) v += b;
      else if (f === 3) v += (a + b) >> 1;
      else if (f === 4) {
        const pp = a + b - c, pa = Math.abs(pp - a), pb = Math.abs(pp - b), pc = Math.abs(pp - c);
        v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      } else if (f !== 0) throw new Error(`bad PNG filter ${f} at row ${y} in ${file}`);
      out[dst + x] = v & 255;
    }
  }
  return { w, h, data: out };
}

// ---- the four payloads, built in memory so --check can compare against the files ----------------
function readManifest(inDir) {
  const file = path.join(inDir, 'humpback.json');
  if (!fs.existsSync(file)) throw new Error(`missing manifest: ${file} (set --in or restore reference/public/models/whale)`);
  return JSON.parse(fs.readFileSync(file, 'utf8'));
}

function buildRig(man) {
  // readRigFile format: comments start with '#', one directive per line, then "c z y" per centerline
  // sample from snout to notch (Whale.js rig manifest).
  const lines = ['# flattened from humpback.json v' + man.version + ' (Whale.js rig manifest)'];
  lines.push(`snoutZ ${man.snoutZ}`);
  lines.push(`notchZ ${man.notchZ}`);
  lines.push(`blowhole ${man.blowhole[0]} ${man.blowhole[1]} ${man.blowhole[2]}`);
  lines.push(`pecL ${man.pectoral.left.origin.join(' ')}`);
  lines.push(`pecR ${man.pectoral.right.origin.join(' ')}`);
  for (let i = 0; i < man.centerline.z.length; ++i)
    lines.push(`c ${man.centerline.z[i]} ${man.centerline.y[i]}`);
  return Buffer.from(lines.join('\n') + '\n', 'utf8');
}

function buildAlbedo(man, inDir) {
  // 4096x2048 -> 1024x512 box average, RGBA8 (sRGB bytes kept as-is; whale.frag decodes sRGB).
  const file = path.join(inDir, man.textures.albedo);
  const alb = decodePNG(file);
  if (alb.w !== 4096 || alb.h !== 2048)
    throw new Error(`unexpected albedo size ${alb.w}x${alb.h} in ${file} (expected 4096x2048)`);
  if (alb.w % TEX_W !== 0 || alb.h % TEX_H !== 0)
    throw new Error(`albedo ${alb.w}x${alb.h} is not an integer multiple of ${TEX_W}x${TEX_H}`);
  const sx = alb.w / TEX_W, sy = alb.h / TEX_H;
  if (sx !== sy) throw new Error(`albedo downscale is not square: ${sx} vs ${sy}`);
  const S = sx, n = S * S;
  const out = Buffer.alloc(TEX_W * TEX_H * 4);
  for (let y = 0; y < TEX_H; ++y) for (let x = 0; x < TEX_W; ++x) {
    const acc = [0, 0, 0, 0];
    for (let dy = 0; dy < S; ++dy) for (let dx = 0; dx < S; ++dx) {
      const o = ((y * S + dy) * alb.w + (x * S + dx)) * 4;
      for (let k = 0; k < 4; ++k) acc[k] += alb.data[o + k];
    }
    const o = (y * TEX_W + x) * 4;
    for (let k = 0; k < 4; ++k) out[o + k] = Math.round(acc[k] / n);
  }
  return { data: out, size: `${alb.w}x${alb.h}`, bytes: alb.data.length };
}

function buildNormal(man, inDir) {
  // Height PNG: 16-bit packed in R (hi) / G (lo) -> downsample -> tangent normal (rgb) + height/AO (a).
  const file = path.join(inDir, man.textures.height);
  const hgt = decodePNG(file);
  if (hgt.w !== 4096 || hgt.h !== 2048)
    throw new Error(`unexpected height size ${hgt.w}x${hgt.h} in ${file} (expected 4096x2048)`);
  if (hgt.w % TEX_W !== 0 || hgt.h % TEX_H !== 0)
    throw new Error(`height ${hgt.w}x${hgt.h} is not an integer multiple of ${TEX_W}x${TEX_H}`);
  const sx = hgt.w / TEX_W, sy = hgt.h / TEX_H;
  if (sx !== sy) throw new Error(`height downscale is not square: ${sx} vs ${sy}`);
  const S = sx, n = S * S;
  const hf = new Float32Array(TEX_W * TEX_H);
  for (let y = 0; y < TEX_H; ++y) for (let x = 0; x < TEX_W; ++x) {
    let acc = 0;
    for (let dy = 0; dy < S; ++dy) for (let dx = 0; dx < S; ++dx) {
      const o = ((y * S + dy) * hgt.w + (x * S + dx)) * 4;
      // 16-bit packed height: R * 255/256 + G / 256, over the 0..255 range
      acc += (hgt.data[o] * 0.99611 + hgt.data[o + 1] * 0.00389) / 255;
    }
    hf[y * TEX_W + x] = acc / n;
  }
  const out = Buffer.alloc(TEX_W * TEX_H * 4);
  for (let y = 0; y < TEX_H; ++y) for (let x = 0; x < TEX_W; ++x) {
    const at = (xx, yy) => hf[Math.min(TEX_H - 1, Math.max(0, yy)) * TEX_W
                               + Math.min(TEX_W - 1, Math.max(0, xx))];
    const du = (at(x + 1, y) - at(x - 1, y)) * NORMAL_STRENGTH;
    const dv = (at(x, y + 1) - at(x, y - 1)) * NORMAL_STRENGTH;
    let nx = -du, ny = -dv, nz = 1.0;
    const l = Math.hypot(nx, ny, nz); nx /= l; ny /= l; nz /= l;
    const o = (y * TEX_W + x) * 4;
    out[o] = Math.round((nx * 0.5 + 0.5) * 255);
    out[o + 1] = Math.round((ny * 0.5 + 0.5) * 255);
    out[o + 2] = Math.round((nz * 0.5 + 0.5) * 255);
    out[o + 3] = Math.round(hf[y * TEX_W + x] * 255);
  }
  return { data: out, size: `${hgt.w}x${hgt.h}`, bytes: hgt.data.length };
}

function buildBin(inDir) {
  // The geometry itself is the upstream file, copied byte for byte.
  const file = path.join(inDir, 'humpback.bin');
  if (!fs.existsSync(file)) throw new Error(`missing geometry: ${file}`);
  return fs.readFileSync(file);
}

function sha256(buf) { return crypto.createHash('sha256').update(buf).digest('hex'); }
const hex8 = (buf) => sha256(buf).slice(0, 8);

function buildAll(opt) {
  const man = readManifest(opt.inDir);
  const bin = buildBin(opt.inDir);
  const rig = buildRig(man);
  const albedo = buildAlbedo(man, opt.inDir);
  const normal = buildNormal(man, opt.inDir);

  // Sanity: the manifest and the bin must describe the same three LOD blocks, and whale.inc's
  // hard-coded LODS[] table must still match the manifest (it indexes the bin at fixed offsets).
  const levels = man.levels || [];
  if (levels.length !== 3)
    throw new Error(`humpback.json: expected 3 LOD levels, found ${levels.length}`);
  let maxEnd = 0;
  for (const lv of levels) {
    const end = Math.max(lv.position + lv.vertices * 12, lv.normal + lv.vertices * 6,
                         lv.uv + lv.vertices * 8, lv.rig + lv.vertices * 16,
                         lv.index + lv.indices * 4);
    maxEnd = Math.max(maxEnd, end);
  }
  if (bin.length < maxEnd)
    throw new Error(`humpback.bin is ${bin.length} B but the manifest needs ${maxEnd} B`);
  if (bin.length !== EXPECTED_BIN_BYTES)
    throw new Error(`humpback.bin is ${bin.length} B; whale.inc expects ${EXPECTED_BIN_BYTES} B`);
  if (man.length !== 14.5)
    console.warn(`warning: manifest length ${man.length} m (whale.inc assumes ~14.5 m)`);
  if (rig.length !== EXPECTED_RIG_BYTES)
    console.warn(`warning: rig manifest is ${rig.length} B (expected ${EXPECTED_RIG_BYTES} B)`);
  if (albedo.data.length !== EXPECTED_TEX_BYTES || normal.data.length !== EXPECTED_TEX_BYTES)
    throw new Error(`texture byte size: albedo ${albedo.data.length}, normal ${normal.data.length}; expected ${EXPECTED_TEX_BYTES}`);

  let incCheck = { status: 'skipped', detail: 'whale.inc not found' };
  if (fs.existsSync(WHALE_INC)) {
    const inc = fs.readFileSync(WHALE_INC, 'utf8');
    const m = inc.match(/static const LodDesc LODS\[3\]\s*=\s*\{([\s\S]*?)\};/);
    if (!m) incCheck = { status: 'fail', detail: 'whale.inc: could not find the LODS[3] table' };
    else {
      const rows = [...m[1].matchAll(/\{\s*([\d\s,]+)\}/g)].map((r) =>
        r[1].split(',').map((s) => s.trim()).filter(Boolean).map(Number));
      const fields = ['nv', 'ni', 'pos', 'nrm', 'uv', 'rig', 'index'];
      const want = levels.map((lv) => [lv.vertices, lv.indices, lv.position,
                                       lv.normal, lv.uv, lv.rig, lv.index]);
      const ok = rows.length === 3 && rows.every((row, i) =>
        row.length === 7 && row.every((v, j) => v === want[i][j]));
      incCheck = ok
        ? { status: 'ok', detail: `whale.inc LODS[3] matches humpback.json (${fields.join('/')})` }
        : { status: 'fail', detail: `whale.inc LODS[3] != humpback.json\n  whale.inc: ${JSON.stringify(rows)}\n  manifest:  ${JSON.stringify(want)}` };
    }
  }

  return { man, files: {
    'humpback.bin': bin,
    'twwhale_rig.txt': rig,
    'whale_albedo_1024x512.raw': albedo.data,
    'whale_normal_1024x512.raw': normal.data,
  }, albedo, normal, incCheck };
}

function describe(name, buf) {
  return `${name}  ${buf.length} B  sha256=${sha256(buf)}`;
}

function main() {
  let opt;
  try { opt = parseArgs(process.argv.slice(2)); }
  catch (e) { console.error(String(e.message || e)); console.error(USAGE); process.exit(2); }
  if (opt.help) { console.log(USAGE); return; }

  console.log(`whale assets: ${opt.check ? 'CHECK' : 'BUILD'}`);
  console.log(`  in : ${opt.inDir}`);
  console.log(`  out: ${opt.outDir}`);
  let built;
  try { built = buildAll(opt); }
  catch (e) { console.error('ERROR: ' + (e.message || e)); process.exit(1); }

  const sizes = {
    'humpback.bin': `${built.files['humpback.bin'].length} B`,
    'twwhale_rig.txt': `${built.files['twwhale_rig.txt'].length} B (${built.man.centerline.z.length} centerline samples)`,
    'whale_albedo_1024x512.raw': `${built.files['whale_albedo_1024x512.raw'].length} B (${TEX_W}x${TEX_H} RGBA8 from ${built.albedo.size})`,
    'whale_normal_1024x512.raw': `${built.files['whale_normal_1024x512.raw'].length} B (${TEX_W}x${TEX_H} RGBA8 from ${built.normal.size})`,
  };
  console.log(`  rig: snoutZ ${built.man.snoutZ}, notchZ ${built.man.notchZ}, blowhole ${built.man.blowhole.join(' ')}`);

  if (!opt.check) {
    fs.mkdirSync(opt.outDir, { recursive: true });
    for (const name of OUTPUTS) {
      const dst = path.join(opt.outDir, name);
      fs.writeFileSync(dst, built.files[name]);
    }
    console.log(`wrote ${OUTPUTS.length} files -> ${opt.outDir}`);
    for (const name of OUTPUTS) console.log(`  ${describe(name, built.files[name])}`);
    console.log(`  ${sizes['twwhale_rig.txt']}  (rig)`);
    console.log(`  ${sizes['whale_albedo_1024x512.raw']}`);
    console.log(`  ${sizes['whale_normal_1024x512.raw']}`);
    if (built.incCheck.status !== 'ok')
      console.log(`whale.inc LOD table: ${built.incCheck.status.toUpperCase()} - ${built.incCheck.detail}`);
    return;
  }

  // ---- --check: compare the files on disk against a fresh in-memory build ---------------------
  let bad = 0;
  for (const name of OUTPUTS) {
    const dst = path.join(opt.outDir, name);
    if (!fs.existsSync(dst)) {
      console.log(` FAIL ${name}: missing (${dst})`);
      ++bad;
      continue;
    }
    const got = fs.readFileSync(dst);
    const want = built.files[name];
    if (got.length !== want.length) {
      console.log(` FAIL ${name}: ${got.length} B on disk, expected ${want.length} B`);
      ++bad;
    } else if (!got.equals(want)) {
      console.log(` FAIL ${name}: bytes differ (disk sha256=${sha256(got)}, expected ${sha256(want)})`);
      ++bad;
    } else {
      console.log(` OK   ${describe(name, got)}`);
    }
  }
  const sizeFails = [
    [built.files['humpback.bin'].length, EXPECTED_BIN_BYTES, 'humpback.bin'],
    [built.files['whale_albedo_1024x512.raw'].length, EXPECTED_TEX_BYTES, 'whale_albedo_1024x512.raw'],
    [built.files['whale_normal_1024x512.raw'].length, EXPECTED_TEX_BYTES, 'whale_normal_1024x512.raw'],
  ].filter(([g, w]) => g !== w);
  if (sizeFails.length) { console.log(' FAIL size expectations: ' + JSON.stringify(sizeFails)); ++bad; }
  if (built.incCheck.status === 'fail') { console.log(' FAIL ' + built.incCheck.detail); ++bad; }
  else console.log(` ${built.incCheck.status.toUpperCase()} whale.inc: ${built.incCheck.detail}`);
  if (bad) { console.log(`CHECK FAILED (${bad} problem(s))`); process.exit(1); }
  console.log('CHECK OK: 4 files match a fresh build from the upstream reference assets');
}

main();
