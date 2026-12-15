#!/usr/bin/env node
// Convert a reference raw capture (.bgra: uint32 LE width, uint32 LE height, then BGRA8 rows,
// top-down) to an 8-bit RGB PNG. Pure Node (zlib only), no native deps.
//
// Usage: node tools/ref_capture/bgra2png.cjs <in.bgra> <out.png>
//        node tools/ref_capture/bgra2png.cjs --all [--dir tmp/refstills] [--tag ref]
const fs = require('fs'), path = require('path'), zlib = require('zlib');

const REPO = path.resolve(__dirname, '..', '..');

function crcTable() {
  const table = new Int32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c;
  }
  return table;
}
const TABLE = crcTable();
function crc32(buf) {
  let c = 0xFFFFFFFF;
  for (let i = 0; i < buf.length; i++) c = TABLE[(c ^ buf[i]) & 0xFF] ^ (c >>> 8);
  return (c ^ 0xFFFFFFFF) >>> 0;
}
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td));
  return Buffer.concat([len, td, crc]);
}
function encodePng(rgb, W, H) {
  // rgb: Buffer of W*H*3 (top-down R,G,B); filter type 0 per row.
  const stride = W * 3;
  const raw = Buffer.alloc((stride + 1) * H);
  for (let y = 0; y < H; y++) {
    raw[y * (stride + 1)] = 0;
    rgb.copy(raw, y * (stride + 1) + 1, y * stride, (y + 1) * stride);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(W, 0); ihdr.writeUInt32BE(H, 4); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
    chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 6 })), chunk('IEND', Buffer.alloc(0)),
  ]);
}

function readBgra(src) {
  const b = fs.readFileSync(src);
  if (b.length < 8) throw new Error(`too small: ${src} (${b.length} B)`);
  const W = b.readUInt32LE(0), H = b.readUInt32LE(4);
  if (b.length !== 8 + W * H * 4) throw new Error(`size mismatch: ${b.length} vs ${8 + W * H * 4} (${W}x${H})`);
  return { W, H, data: b.subarray(8) };
}

function convert(src, dst) {
  const { W, H, data } = readBgra(src);
  const rgb = Buffer.alloc(W * H * 3);
  for (let i = 0, n = W * H; i < n; i++) {
    rgb[i * 3] = data[i * 4 + 2];
    rgb[i * 3 + 1] = data[i * 4 + 1];
    rgb[i * 3 + 2] = data[i * 4];
  }
  const png = encodePng(rgb, W, H);
  fs.mkdirSync(path.dirname(path.resolve(dst)), { recursive: true });
  fs.writeFileSync(dst, png);
  console.log('wrote', dst, `${W}x${H}`, (png.length / 1024).toFixed(0) + 'KB');
}

function main() {
  const argv = process.argv.slice(2);
  if (argv.includes('--help') || argv.includes('-h') || argv.length === 0) {
    console.log(`Usage:
  node tools/ref_capture/bgra2png.cjs <in.bgra> <out.png>
  node tools/ref_capture/bgra2png.cjs --all [--dir tmp/refstills] [--tag ref]

--all converts every <tag>-<view>.bgra in --dir to <tag>-<view>.png next to it.`);
    process.exit(argv.length === 0 ? 1 : 0);
  }
  const opt = (name, def) => {
    const i = argv.indexOf(name);
    return i >= 0 && argv[i + 1] !== undefined ? argv[i + 1] : def;
  };
  if (argv.includes('--all')) {
    const dir = path.resolve(REPO, opt('--dir', 'tmp/refstills'));
    const tag = opt('--tag', 'ref');
    let n = 0, failed = 0;
    for (const f of fs.readdirSync(dir).sort()) {
      if (!f.startsWith(tag + '-') || !f.endsWith('.bgra')) continue;
      const view = f.slice(tag.length + 1, -'.bgra'.length);
      try {
        convert(path.join(dir, f), path.join(dir, `${tag}-${view}.png`));
        n++;
      } catch (e) {
        failed++;
        console.error('FAILED', f, e.message);
      }
    }
    console.log(`converted ${n} file(s)` + (failed ? `, ${failed} failed` : ''));
    process.exit(failed ? 1 : 0);
  }
  const [src, dst] = argv;
  if (!src || !dst) { console.error('need <in.bgra> <out.png>'); process.exit(1); }
  convert(src, dst);
}

if (require.main === module) {
  try { main(); } catch (e) { console.error('ERROR:', e.message); process.exit(1); }
}
module.exports = { readBgra, encodePng, crc32 };
