// Extract the 64^3 Perlin-Worley base cloud shape from the upstream Tidewater bake.
//
//   node tools/assets/extract_cloudshape.mjs          # write assets/clouds/cloudshape64.raw
//   node tools/assets/extract_cloudshape.mjs --check  # verify only (no writes)
//   node tools/assets/extract_cloudshape.mjs --in DIR --out FILE
//
// Input : reference/public/clouds/baseShape64.bin (MIT, (c) 2026 DRG Software Solutions LLC)
//         gzip frame -> 16-byte NZZ1 header (magic + version + 64^3 dims + 7 mip levels)
//         followed by the RGBA8 mip chain of a 64^3 volume.
// Output: assets/clouds/cloudshape64.raw = mip 0 (64*64*64*4 bytes), the exact volume the
//         reference samples for the cloud top dilation (see assets/clouds/README.md).
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import crypto from 'node:crypto';

const args = process.argv.slice(2);
function opt(name, def) { const i = args.indexOf(name); return i >= 0 && args[i + 1] ? args[i + 1] : def; }
const check = args.includes('--check');
const root = process.cwd();
const inFile = path.resolve(opt('--in', path.join(root, 'reference/public/clouds/baseShape64.bin')));
const outFile = path.resolve(opt('--out', path.join(root, 'osgverse/applications/tidewater_demo/assets/clouds/cloudshape64.raw')));

if (!fs.existsSync(inFile)) { console.error(`[cloudshape] missing input: ${inFile}\n  clone the MIT reference project to reference/ first (see README)`); process.exit(1); }
let buf = fs.readFileSync(inFile);
if (buf.length > 2 && buf[0] === 0x1f && buf[1] === 0x8b) buf = zlib.gunzipSync(buf);
const magic = buf.indexOf(Buffer.from('NZZ1', 'ascii'));
if (magic < 0) { console.error('[cloudshape] NZZ1 magic not found in ' + inFile); process.exit(1); }
const start = magic + 16;                          // 16-byte NZZ1 header (magic included), then mip 0
const bytes = 64 * 64 * 64 * 4;                    // RGBA8 64^3
if (buf.length < start + bytes) { console.error(`[cloudshape] payload too short (${buf.length} < ${start + bytes})`); process.exit(1); }
const mip0 = buf.subarray(start, start + bytes);
const sha = crypto.createHash('sha256').update(mip0).digest('hex');
if (check) {
  if (!fs.existsSync(outFile)) { console.error(`[cloudshape] missing ${outFile}`); process.exit(1); }
  const want = crypto.createHash('sha256').update(fs.readFileSync(outFile)).digest('hex');
  if (want !== sha) { console.error(`[cloudshape] DRIFT: ${outFile} sha ${want.slice(0,16)} != extracted ${sha.slice(0,16)}`); process.exit(1); }
  console.log(`[cloudshape] OK ${bytes} B sha256 ${sha.slice(0, 16)}…`);
  process.exit(0);
}
fs.mkdirSync(path.dirname(outFile), { recursive: true });
fs.writeFileSync(outFile, mip0);
console.log(`[cloudshape] wrote ${path.relative(root, outFile)} (${bytes} B, sha256 ${sha.slice(0, 16)}…)`);
