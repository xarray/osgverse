
const fs = require('fs'), zlib = require('zlib');
function bmpToPng(src, dst) {
  const b = fs.readFileSync(src);
  if (b.toString('ascii', 0, 2) !== 'BM') throw new Error('not bmp');
  const dataOff = b.readUInt32LE(10);
  const W = b.readInt32LE(18), Hraw = b.readInt32LE(22);
  const bpp = b.readUInt16LE(28);
  const comp = b.readUInt32LE(30);
  if (comp !== 0) throw new Error('compressed bmp ' + comp);
  const H = Math.abs(Hraw), bottomUp = Hraw > 0;
  const bytesPP = bpp / 8;
  const stride = Math.ceil((W * bytesPP) / 4) * 4;
  const rgb = Buffer.alloc(W * H * 3);
  for (let y = 0; y < H; y++) {
    const srcY = bottomUp ? (H - 1 - y) : y;
    const rowOff = dataOff + srcY * stride;
    for (let x = 0; x < W; x++) {
      const p = rowOff + x * bytesPP;
      const o = (y * W + x) * 3;
      rgb[o] = b[p + 2]; rgb[o + 1] = b[p + 1]; rgb[o + 2] = b[p];
    }
  }
  // PNG encode
  const raw = Buffer.alloc((W * 3 + 1) * H);
  for (let y = 0; y < H; y++) {
    raw[y * (W * 3 + 1)] = 0;
    rgb.copy(raw, y * (W * 3 + 1) + 1, y * W * 3, (y + 1) * W * 3);
  }
  const table = new Int32Array(256);
  for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; table[n] = c; }
  const crc32 = buf => { let c = 0xFFFFFFFF; for (const byte of buf) c = table[(c ^ byte) & 0xFF] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const td = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td));
    return Buffer.concat([len, td, crc]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(W, 0); ihdr.writeUInt32BE(H, 4); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  const png = Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
    chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw, { level: 9 })),
    chunk('IEND', Buffer.alloc(0)),
  ]);
  fs.writeFileSync(dst, png);
  console.log('wrote', dst, W + 'x' + H, bpp + 'bpp', (png.length / 1024).toFixed(0) + 'KB');
}
bmpToPng(process.argv[2], process.argv[3]);
