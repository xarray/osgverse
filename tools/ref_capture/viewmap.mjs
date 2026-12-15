#!/usr/bin/env node
// Fallback mapping: reference DebugViews camera -> port TW_EYE / TW_TOD environment values.
//
// The supported port-side path is `TW_DBGVIEW=<DebugViews name>` (implemented in M0, driven by
// `tools/shot.ps1 -View <name>`). This helper exists so a view can still be reproduced with the
// older `TW_EYE="ex,ey,ez,tx,ty,tz"` + `TW_TOD` port knobs if TW_DBGVIEW is unavailable or under
// investigation. It reads reference/src/core/DebugViews.js directly (28 named views).
//
// Coordinate mapping (reference -> port local frame, see twWorldX / player.inc):
//   port x = -reference x,  port y = reference z,  port z = reference y
//   port forward = (-ref.fx, ref.fz, ref.fy), target = eye + forward * 140 m
//
// IMPORTANT: views with `lookSun` (sunFlare, swashFilm, swashFilmE) aim at the sun after the sky
// updates; their stored yaw/pitch are placeholders, so TW_EYE cannot reproduce them exactly.
// boatFish / boatHelm are Bench poses (camera attached to the boat), not DebugViews: not mapped.
//
// Usage:
//   node tools/ref_capture/viewmap.mjs [view ...] [--shot] [--json]
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO = path.resolve(HERE, '..', '..');
const DV = path.join(REPO, 'reference', 'src', 'core', 'DebugViews.js');

const args = process.argv.slice(2);
const shot = args.includes('--shot');
const json = args.includes('--json');
const names = args.filter((a) => !a.startsWith('--'));

if (args.includes('--help') || args.includes('-h')) {
  console.log(`Map reference DebugViews cameras to port TW_EYE / TW_TOD.

  node tools/ref_capture/viewmap.mjs [view ...] [--shot] [--json]

  (no view)   all 28 views
  --shot      print ready-to-paste tools/shot.ps1 arguments (-Eye "..." -Tod ...) per view
  --json      JSON array {view, tod, eye, lookSun}
  --help      this text

TW_EYE fallback does not cover lookSun views (sunFlare, swashFilm, swashFilmE) or boatFish/boatHelm.`);
  process.exit(0);
}

if (!fs.existsSync(DV)) {
  console.error(`[viewmap] ERROR: ${DV} not found — the reference checkout is gitignored; fetch it into reference/ or use TW_DBGVIEW.`);
  process.exit(1);
}

let VIEWS;
try {
  ({ VIEWS } = await import(pathToFileURL(DV).href));
} catch (e) {
  console.error(`[viewmap] ERROR: could not import ${DV}: ${e.message}`);
  process.exit(1);
}

function map(v) {
  const cp = Math.cos(v.pitch), sp = Math.sin(v.pitch);
  const fx = -Math.sin(v.yaw) * cp, fy = sp, fz = -Math.cos(v.yaw) * cp;
  const eye = [-v.p[0], v.p[2], v.p[1]];
  const tgt = [eye[0] - fx * 140, eye[1] + fz * 140, eye[2] + fy * 140];
  const r = (x) => Math.round(x * 100) / 100;
  return { tod: v.time, eye: [...eye, ...tgt].map(r), lookSun: v.lookSun || null };
}

const all = Object.keys(VIEWS);
const use = names.length ? names : all;
const missing = use.filter((n) => !VIEWS[n]);
if (missing.length) {
  console.error(`[viewmap] unknown view(s): ${missing.join(', ')} (known: ${all.join(', ')})`);
  process.exit(1);
}

const rows = use.map((n) => ({ view: n, ...map(VIEWS[n]) }));
if (json) {
  console.log(JSON.stringify(rows, null, 2));
  process.exit(0);
}
if (shot) {
  for (const r of rows) {
    const eye = `-Eye "${r.eye.join(',')}" -Tod ${r.tod}`;
    console.log(`${r.view}: ${eye}` + (r.lookSun ? '   # lookSun: TW_EYE approximate only' : ''));
  }
  process.exit(0);
}
for (const r of rows) {
  console.log(
    r.view.padEnd(16) +
    ` TW_TOD=${r.tod}` +
    `  TW_EYE=${r.eye.join(',')}` +
    (r.lookSun ? '   # lookSun -> aim at sun; TW_EYE approximate only' : '')
  );
}
console.log(`\n${rows.length} view(s). TW_DBGVIEW is the supported port-side mapping; this is the TW_EYE fallback.`);
