#!/usr/bin/env node
// Tidewater reference capture server.
//
//   static  (default http://127.0.0.1:5191)  serves reference/ (public/, root, src/)
//   collector (default http://127.0.0.1:5190) receives POST <name> from the reference page
//                                            (Bench.shots uploads <tag>-<view>.bgra here)
//
// The reference app (reference/src/core/Bench.js) is a plain Vite-style static site: it loads
// /src/main.js, /public assets and generated JSON from the repo, so a static file server is enough.
//
// Usage:
//   node tools/ref_capture/ref_server.mjs [--root reference] [--out tmp/refstills]
//        [--port 5191] [--collector 5190] [--host 127.0.0.1]
//
// Env: TW_REF_ROOT, TW_REF_OUT, TW_REF_PORT, TW_REF_COLLECTOR_PORT, TW_REF_HOST
//
// Paths are resolved against the repository root (two levels above this file), so the server can
// be started from any working directory. capture_ref.mjs starts this server automatically; run it
// by hand only when you want to reuse it (`capture_ref.mjs --no-server`).
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO = path.resolve(HERE, '..', '..');

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.jpg': 'image/jpeg',
  '.jpeg': 'image/jpeg',
  '.png': 'image/png',
  '.webp': 'image/webp',
  '.svg': 'image/svg+xml',
  '.ico': 'image/x-icon',
  '.ogg': 'audio/ogg',
  '.wav': 'audio/wav',
  '.mp3': 'audio/mpeg',
  '.bin': 'application/octet-stream',
  '.glb': 'model/gltf-binary',
  '.gltf': 'model/gltf+json',
  '.md': 'text/plain; charset=utf-8',
  '.txt': 'text/plain; charset=utf-8',
  '.ttf': 'font/ttf',
  '.woff': 'font/woff',
  '.woff2': 'font/woff2',
  '.wasm': 'application/wasm',
};

function parseArgs(argv) {
  const o = {
    root: process.env.TW_REF_ROOT || 'reference',
    out: process.env.TW_REF_OUT || 'tmp/refstills',
    port: Number(process.env.TW_REF_PORT || 5191),
    collector: Number(process.env.TW_REF_COLLECTOR_PORT || 5190),
    host: process.env.TW_REF_HOST || '127.0.0.1',
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      const v = argv[++i];
      if (v === undefined) fail(`missing value for ${a}`);
      return v;
    };
    if (a === '--root') o.root = next();
    else if (a === '--out') o.out = next();
    else if (a === '--port') o.port = Number(next());
    else if (a === '--collector') o.collector = Number(next());
    else if (a === '--host') o.host = next();
    else if (a === '--help' || a === '-h') {
      console.log(`Tidewater reference capture server

  --root <dir>        reference checkout (default: reference)
  --out <dir>         where collector POSTs are written (default: tmp/refstills)
  --port <n>          static server port (default: 5191)
  --collector <n>     collector port (default: 5190)
  --host <addr>       bind address (default: 127.0.0.1)
  --help              this text

Env: TW_REF_ROOT, TW_REF_OUT, TW_REF_PORT, TW_REF_COLLECTOR_PORT, TW_REF_HOST`);
      process.exit(0);
    } else fail(`unknown argument: ${a}`);
  }
  o.root = path.resolve(REPO, o.root);
  o.out = path.resolve(REPO, o.out);
  if (!Number.isInteger(o.port) || o.port <= 0 || o.port > 65535) fail(`invalid --port ${o.port}`);
  if (!Number.isInteger(o.collector) || o.collector <= 0 || o.collector > 65535) fail(`invalid --collector ${o.collector}`);
  return o;
}

function fail(msg) {
  console.error('[ref_server] ERROR: ' + msg);
  process.exit(1);
}

const opts = parseArgs(process.argv.slice(2));
if (!fs.existsSync(opts.root)) {
  fail(`reference directory not found: ${opts.root}\n` +
    '  The reference checkout is gitignored; fetch Tidewater (MIT) into reference/ first, ' +
    'or pass --root <path> / TW_REF_ROOT=<path>.');
}
if (!fs.existsSync(path.join(opts.root, 'src', 'main.js'))) {
  fail(`reference directory does not look like the Tidewater app (missing src/main.js): ${opts.root}`);
}
fs.mkdirSync(opts.out, { recursive: true });

const ROOT = opts.root;
const OUT = opts.out;

function resolveFile(urlPath) {
  let p;
  try {
    p = decodeURIComponent(urlPath.split('?')[0]);
  } catch {
    return null;
  }
  if (p === '/' || p === '') p = '/index.html';
  const rel = p.replace(/^\/+/, '');
  // Vite serves public/ at the root and src/ at /src; index.html sits at the app root.
  const candidates = [
    path.join(ROOT, 'public', rel),
    path.join(ROOT, rel),
    path.join(ROOT, 'src', rel),
  ];
  for (const c of candidates) {
    const resolved = path.resolve(c);
    if (resolved !== ROOT && !resolved.startsWith(ROOT + path.sep)) continue; // traversal guard
    if (fs.existsSync(resolved) && fs.statSync(resolved).isFile()) return resolved;
  }
  return null;
}

const staticServer = http.createServer((req, res) => {
  if (req.method !== 'GET' && req.method !== 'HEAD') {
    res.writeHead(405, { 'Content-Type': 'text/plain' });
    res.end('only GET/HEAD');
    return;
  }
  const f = resolveFile(req.url || '/');
  if (!f) {
    // The reference page has no favicon; answer the browser's automatic request quietly so the
    // console stays free of a spurious 404 during captures.
    if ((req.url || '').split('?')[0] === '/favicon.ico') {
      res.writeHead(204, { 'Cache-Control': 'no-store' });
      res.end();
      return;
    }
    console.log('[static] 404', req.url);
    res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
    res.end('404 ' + req.url);
    return;
  }
  const ext = path.extname(f).toLowerCase();
  const headers = {
    'Content-Type': MIME[ext] || 'application/octet-stream',
    'Cache-Control': 'no-store',
    'Cross-Origin-Opener-Policy': 'same-origin',
    'Cross-Origin-Embedder-Policy': 'require-corp',
  };
  if (req.method === 'HEAD') {
    res.writeHead(200, headers);
    res.end();
    return;
  }
  res.writeHead(200, headers);
  fs.createReadStream(f).pipe(res);
});

const CORS = {
  'Access-Control-Allow-Origin': '*',
  'Access-Control-Allow-Headers': '*',
  'Access-Control-Allow-Methods': 'POST, GET, OPTIONS',
  'Access-Control-Allow-Private-Network': 'true',
};

const collector = http.createServer((req, res) => {
  if (req.method === 'OPTIONS') {
    res.writeHead(204, CORS);
    res.end();
    return;
  }
  // Health probe for capture_ref.mjs / manual checks; the reference page only ever POSTs.
  if (req.method === 'GET' && (req.url === '/health' || req.url === '/health/')) {
    res.writeHead(200, { ...CORS, 'Content-Type': 'text/plain' });
    res.end('ok');
    return;
  }
  if (req.method !== 'POST') {
    res.writeHead(405, CORS);
    res.end('only POST');
    return;
  }
  const name = path.basename(decodeURIComponent((req.url || '/').split('?')[0])) || 'out.bin';
  if (!/^[\w.-]+$/.test(name)) {
    res.writeHead(400, CORS);
    res.end('bad name');
    return;
  }
  const chunks = [];
  let bytes = 0;
  req.on('data', (c) => {
    bytes += c.length;
    if (bytes > 256 * 1024 * 1024) {
      res.writeHead(413, CORS);
      res.end('payload too large');
      req.destroy();
      return;
    }
    chunks.push(c);
  });
  req.on('end', () => {
    if (res.writableEnded) return;
    const body = Buffer.concat(chunks);
    const dst = path.join(OUT, name);
    // Write to a temporary name and rename so the capture driver never sees a partial file.
    const tmp = dst + '.part';
    try {
      fs.writeFileSync(tmp, body);
      fs.renameSync(tmp, dst);
    } catch (e) {
      try { fs.unlinkSync(tmp); } catch {}
      console.error('[collector] write failed for', name, e.message);
      res.writeHead(500, CORS);
      res.end('write failed');
      return;
    }
    console.log('[collector]', name, body.length, 'B');
    res.writeHead(200, CORS);
    res.end('ok ' + body.length);
  });
});

function listen(server, port, label) {
  return new Promise((resolve, reject) => {
    const onError = (err) => reject(Object.assign(err, { label, port }));
    server.once('error', onError);
    server.listen(port, opts.host, () => {
      server.removeListener('error', onError);
      resolve();
    });
  });
}

function inUseHint(port) {
  return [
    `  port ${port} is already in use.`,
    '  Another ref_server / capture_ref run may still be alive, or another app owns the port.',
    '  Windows:  Get-NetTCPConnection -LocalPort ' + port + ' -State Listen | Select-Object OwningProcess',
    '            Get-Process -Id <pid>   (then stop the owning process if it is a leftover Chrome/node)',
    '  If a reference server is already running on purpose, skip starting it: capture_ref.mjs --no-server',
  ].join('\n');
}

process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
let closing = false;
function shutdown() {
  if (closing) return;
  closing = true;
  for (const s of [staticServer, collector]) {
    try { s.close(); } catch {}
  }
  setTimeout(() => process.exit(0), 100).unref();
}

try {
  await listen(staticServer, opts.port, 'static');
  await listen(collector, opts.collector, 'collector');
} catch (err) {
  if (err && err.code === 'EADDRINUSE') {
    fail(`cannot listen on ${opts.host}:${err.port} (${err.label} server)\n` + inUseHint(err.port));
  }
  fail(`failed to start: ${err && err.stack ? err.stack : err}`);
}

console.log(`[ref_server] static    http://${opts.host}:${opts.port}/  root=${ROOT}`);
console.log(`[ref_server] collector http://${opts.host}:${opts.collector}/  out=${OUT}`);
