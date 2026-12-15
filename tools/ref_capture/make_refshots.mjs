#!/usr/bin/env node
// Build the tracked reference JPEG set (refshots/) from raw reference captures (tmp/refstills/).
//
//   node tools/ref_capture/make_refshots.mjs                # ref-*.bgra -> refshots/ref-*.jpg
//   node tools/ref_capture/make_refshots.mjs --width 1920   # downscale before JPEG
//   node tools/ref_capture/make_refshots.mjs --tag refold --views beach,pier,sunGlitter
//
// Raw .bgra files stay in tmp/refstills/ (gitignored) and are what compare.mjs uses for
// pixel metrics. refshots/ holds small JPEGs for humans, code review and quick visual diffs;
// they are NOT used for metrics (JPEG loss would pollute them).
//
// ffmpeg is required (default C:\Program Files\nodejs\ffmpeg.exe, override with --ffmpeg / FFMPEG).
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO = path.resolve(HERE, '..', '..');
const DEFAULT_FFMPEG = 'C:\\Program Files\\nodejs\\ffmpeg.exe';

function parseArgs(argv) {
  const o = {
    tag: 'ref',
    dir: 'tmp/refstills',
    out: 'refshots',
    width: 2560,
    q: 2,
    ffmpeg: process.env.FFMPEG || null,
    views: null,
    maxMb: 20,
    help: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      const v = argv[++i];
      if (v === undefined) { console.error(`[refshots] missing value for ${a}`); process.exit(1); }
      return v;
    };
    if (a === '--tag') o.tag = next();
    else if (a === '--dir') o.dir = next();
    else if (a === '--out') o.out = next();
    else if (a === '--width') o.width = Number(next());
    else if (a === '--q' || a === '--quality') o.q = Number(next());
    else if (a === '--ffmpeg') o.ffmpeg = next();
    else if (a === '--views') o.views = next().split(',').map((s) => s.trim()).filter(Boolean);
    else if (a === '--max-mb') o.maxMb = Number(next());
    else if (a === '--help' || a === '-h') o.help = true;
    else { console.error(`[refshots] unknown argument: ${a}`); process.exit(1); }
  }
  o.dir = path.resolve(REPO, o.dir);
  o.out = path.resolve(REPO, o.out);
  return o;
}

const o = parseArgs(process.argv.slice(2));
if (o.help) {
  console.log(`Build reference JPEGs from raw .bgra captures.

  --tag <name>      capture tag / filename prefix (default: ref -> ref-<view>.bgra)
  --views <list>    comma-separated views (default: every <tag>-*.bgra in --dir)
  --dir <dir>       raw captures dir (default: tmp/refstills)
  --out <dir>       output dir (default: refshots)
  --width <px>      target width; height keeps aspect, even (default: 2560; 0 = keep original)
  --q <n>           ffmpeg mjpeg qscale 1..31, lower = better (default: 2, ≈ JPEG q90-95)
  --ffmpeg <exe>    ffmpeg path (default: env FFMPEG, ${DEFAULT_FFMPEG}, PATH)
  --max-mb <n>      warn if total output exceeds n MB (default: 20)
  --help            this text`);
  process.exit(0);
}

function findFfmpeg() {
  if (o.ffmpeg) return fs.existsSync(o.ffmpeg) ? o.ffmpeg : null;
  if (fs.existsSync(DEFAULT_FFMPEG)) return DEFAULT_FFMPEG;
  const r = spawnSync('ffmpeg', ['-version'], { encoding: 'utf8' });
  return r.status === 0 ? 'ffmpeg' : null;
}

const ffmpeg = findFfmpeg();
if (!ffmpeg) {
  console.error(`[refshots] ERROR: ffmpeg not found (looked for ${DEFAULT_FFMPEG} and PATH). Pass --ffmpeg <exe> or set FFMPEG.`);
  process.exit(1);
}
if (!fs.existsSync(o.dir)) {
  console.error(`[refshots] ERROR: raw capture dir not found: ${o.dir}\n  Capture first: node tools/ref_capture/capture_ref.mjs`);
  process.exit(1);
}
fs.mkdirSync(o.out, { recursive: true });

let views = o.views;
if (!views) {
  views = fs.readdirSync(o.dir)
    .filter((f) => f.startsWith(o.tag + '-') && f.endsWith('.bgra'))
    .map((f) => f.slice(o.tag.length + 1, -'.bgra'.length))
    .sort();
}
if (!views.length) {
  console.error(`[refshots] ERROR: no ${o.tag}-*.bgra files in ${o.dir}`);
  process.exit(1);
}

let total = 0, ok = 0;
const failed = [];
for (const view of views) {
  const src = path.join(o.dir, `${o.tag}-${view}.bgra`);
  if (!fs.existsSync(src)) { failed.push(`${view} (missing ${path.basename(src)})`); continue; }
  const b = fs.readFileSync(src);
  if (b.length < 8) { failed.push(`${view} (too small)`); continue; }
  const w = b.readUInt32LE(0), h = b.readUInt32LE(4);
  if (b.length !== 8 + w * h * 4) { failed.push(`${view} (size mismatch)`); continue; }
  const dst = path.join(o.out, `${o.tag}-${view}.jpg`);
  const args = [
    '-y', '-hide_banner', '-loglevel', 'error',
    '-f', 'rawvideo', '-pixel_format', 'bgra', '-video_size', `${w}x${h}`, '-i', 'pipe:0',
  ];
  if (o.width && o.width !== w) args.push('-vf', `scale=${o.width}:-2:flags=lanczos`);
  args.push('-frames:v', '1', '-q:v', String(o.q), dst);
  const r = spawnSync(ffmpeg, args, { input: b.subarray(8), encoding: 'utf8', maxBuffer: 32 * 1024 * 1024 });
  if (r.status !== 0 || !fs.existsSync(dst) || fs.statSync(dst).size === 0) {
    failed.push(`${view} (ffmpeg: ${(r.stderr || '').trim().split('\n').slice(-1)[0] || 'failed'})`);
    continue;
  }
  const kb = fs.statSync(dst).size / 1024;
  total += fs.statSync(dst).size;
  ok++;
  console.log(`  ${o.tag}-${view}.jpg  ${kb.toFixed(0)} KB` + (o.width && o.width !== w ? `  (${w}x${h} -> ${o.width}w)` : `  (${w}x${h})`));
}
console.log(`[refshots] wrote ${ok}/${views.length} JPEG(s) to ${o.out}, total ${(total / 1048576).toFixed(2)} MB (q:v ${o.q}${o.width && o.width !== 2560 ? `, width ${o.width}` : ''})`);
if (failed.length) {
  console.error('[refshots] FAILED: ' + failed.join('; '));
}
if (total / 1048576 > o.maxMb) {
  console.warn(`[refshots] WARN: total ${(total / 1048576).toFixed(2)} MB is over the ${o.maxMb} MB budget; consider --width 1920 (or 1600) or --q 3.`);
}
process.exit(failed.length ? 1 : 0);
