#!/usr/bin/env node
// Capture reference stills from the Tidewater reference app with headless Chrome (WebGPU).
//
//   reference page:  http://127.0.0.1:5191/?bench&shots=<views>&tag=<tag>
//                    (?oldClouds adds the pre-SkyProClouds cloud system: tag=refold)
//   reference code:  reference/src/core/Bench.js `shots()` — 2560x1267, dt=0 (G.time=1000),
//                    64 warm-up frames per view, raw BGRA8 upload + 8-byte w/h header to the
//                    collector on :5190 -> tmp/refstills/<tag>-<view>.bgra
//
// This script starts ref_server.mjs (unless --no-server), launches Chrome, waits for the .bgra
// uploads, retries views that failed on their own, and always tears the Chrome process tree down.
//
// Usage:
//   node tools/ref_capture/capture_ref.mjs                          # full standard set -> tag=ref
//   node tools/ref_capture/capture_ref.mjs --tag refold --old-clouds --views beach,pier,sunGlitter
//   node tools/ref_capture/capture_ref.mjs --views beach,pier --timeout 300 --png
//   node tools/ref_capture/capture_ref.mjs --no-server              # reuse a running ref_server
//
// Run `--help` for all options. See README.md for the full workflow and troubleshooting.
import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO = path.resolve(HERE, '..', '..');
const SELF = fileURLToPath(import.meta.url);

// Standard review set (23): the 8 default bench views + boatHelm from Bench.DEFAULT_VIEWS/auto(),
// then 14 more key DebugViews cameras. The 7 DebugViews left out of the standard set are
// pierShallowsE, swashFilmE, tHeadW, tValley, tSummit, tStacks, tMorning — pass --views to grab them.
// boatFish/boatHelm are Bench poses, not DebugViews (window.__views lists 28 names).
const DEFAULT_VIEWS = [
  // bench default set + boatHelm (also what ?bench&auto=... captures)
  'beach', 'pier', 'sunGlitter', 'village', 'underwater', 'aerial', 'palms', 'boatFish', 'boatHelm',
  // extra DebugViews key cameras
  'sunset', 'sunsetWest', 'waterline', 'swashFilm', 'swashAbove', 'shallowSeabed', 'pierShallows',
  'surf', 'surfSide', 'swash', 'deepBlue', 'sunFlare', 'tLowSun', 'tCove',
];
const BENCH_VIEWS = DEFAULT_VIEWS.slice(0, 9);

const DEFAULT_CHROME = 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe';

function parseArgs(argv) {
  const o = {
    tag: null,
    views: DEFAULT_VIEWS.slice(),
    timeout: 600,
    retryTimeout: 240,
    retries: 1,
    oldClouds: false,
    out: path.join(REPO, 'tmp', 'refstills'),
    root: path.join(REPO, 'reference'),
    port: 5191,
    collector: 5190,
    host: '127.0.0.1',
    debugPort: 9223,
    chrome: process.env.CHROME_PATH || DEFAULT_CHROME,
    headed: process.env.HEADED === '1',
    noServer: false,
    profile: null,
    freshProfile: false,
    png: false,
    quiet: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => {
      const v = argv[++i];
      if (v === undefined) fatal(`missing value for ${a}`);
      return v;
    };
    if (a === '--tag') o.tag = next();
    else if (a === '--views') {
      const raw = next();
      if (raw === 'default' || raw === 'all') o.views = DEFAULT_VIEWS.slice();
      else if (raw === 'bench') o.views = BENCH_VIEWS.slice();
      else o.views = raw.split(',').map((s) => s.trim()).filter(Boolean);
    } else if (a === '--timeout') o.timeout = Number(next());
    else if (a === '--retry-timeout') o.retryTimeout = Number(next());
    else if (a === '--retries') o.retries = Number(next());
    else if (a === '--old-clouds') o.oldClouds = true;
    else if (a === '--out') o.out = next();
    else if (a === '--root') o.root = next();
    else if (a === '--port') o.port = Number(next());
    else if (a === '--collector') o.collector = Number(next());
    else if (a === '--debug-port') o.debugPort = Number(next());
    else if (a === '--chrome') o.chrome = next();
    else if (a === '--headed') o.headed = true;
    else if (a === '--no-server') o.noServer = true;
    else if (a === '--profile') o.profile = next();
    else if (a === '--fresh-profile') o.freshProfile = true;
    else if (a === '--png') o.png = true;
    else if (a === '--quiet') o.quiet = true;
    else if (a === '--help' || a === '-h') {
      console.log(`Tidewater reference still capture (headless Chrome + WebGPU)

  --tag <name>          output prefix: tmp/refstills/<tag>-<view>.bgra (default: ref, or refold with --old-clouds)
  --views <list>        comma separated view names; "default"/"all" = 23-view standard set,
                        "bench" = 8 default bench views + boatHelm (default: default set)
  --old-clouds          load ?oldClouds (previous Clouds.js system instead of SkyProClouds)
  --timeout <sec>       wall-clock budget for the batch attempt (default: 600)
  --retries <n>         per-view single-view retries for views still missing (default: 1)
  --retry-timeout <sec> budget for each single-view retry (default: 240)
  --out <dir>           output dir (default: tmp/refstills)
  --root <dir>          reference checkout (default: reference)
  --port <n>            static server port (default: 5191)
  --collector <n>       collector port (default: 5190)
  --debug-port <n>      Chrome DevTools port (default: 9223)
  --chrome <exe>        Chrome/Edge executable (default: ${DEFAULT_CHROME}; env CHROME_PATH)
  --headed              non-headless window (env HEADED=1; slower, for debugging)
  --no-server           reuse an already running ref_server.mjs instead of starting one
  --profile <dir>       Chrome profile dir (default: tmp/chrome-ref-<headless|headed>)
  --fresh-profile       delete the profile before and after the run (cold shader cache)
  --png                 also write <tag>-<view>.png next to each .bgra (runs bgra2png.cjs)
  --quiet               less per-poll chatter
  --help                this text

Exit codes: 0 = all views captured; 2 = finished but some views failed/missing; 1 = fatal.`);
      process.exit(0);
    } else fatal(`unknown argument: ${a}`);
  }
  if (!o.tag) o.tag = o.oldClouds ? 'refold' : 'ref';
  if (!/^[\w.-]+$/.test(o.tag)) fatal(`--tag must match [A-Za-z0-9_.-]+: ${o.tag}`);
  if (!o.views.length) fatal('no views given');
  for (const v of o.views) {
    if (!/^[\w-]+$/.test(v)) fatal(`bad view name: ${v}`);
  }
  if (!Number.isFinite(o.timeout) || o.timeout <= 0) fatal('--timeout must be > 0');
  if (!Number.isFinite(o.retries) || o.retries < 0) fatal('--retries must be >= 0');
  o.out = path.resolve(REPO, o.out);
  o.root = path.resolve(REPO, o.root);
  o.chrome = path.resolve(o.chrome);
  o.profile = path.resolve(REPO, o.profile || path.join('tmp', 'chrome-ref-' + (o.headed ? 'headed' : 'headless')));
  return o;
}

function fatal(msg) {
  console.error('[capture_ref] ERROR: ' + msg);
  process.exit(1);
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const log = (...a) => console.log('[capture_ref]', ...a);
const vlog = (...a) => { if (!opts.quiet) console.log('[capture_ref]', ...a); };

const opts = parseArgs(process.argv.slice(2));
const WANT_EXPECT = { w: 2560, h: 1267 };

let serverProc = null;
let chromeProc = null;
let cdp = null;
let exitCode = 0;
let cleaning = false;

// ---------------------------------------------------------------- cleanup
function killChromeTree() {
  const p = chromeProc;
  if (!p) return;
  chromeProc = null;
  if (p.exitCode !== null) return;
  try { p.kill(); } catch {}
  if (process.platform === 'win32' && p.pid) {
    // chrome.exe forks renderer/GPU children; kill the whole tree.
    spawnSync('taskkill', ['/PID', String(p.pid), '/T', '/F'], { stdio: 'ignore', timeout: 15000 });
  }
}

function killServer() {
  const p = serverProc;
  if (!p) return;
  serverProc = null;
  if (p.exitCode !== null) return;
  try { p.kill(); } catch {}
  if (process.platform === 'win32' && p.pid) {
    spawnSync('taskkill', ['/PID', String(p.pid), '/T', '/F'], { stdio: 'ignore', timeout: 15000 });
  }
}

const sleepSync = (ms) => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);

function removeProfile() {
  if (!opts.freshProfile) return;
  for (let attempt = 0; attempt < 8; attempt++) {
    try {
      fs.rmSync(opts.profile, { recursive: true, force: true });
      return;
    } catch {
      // Chrome children may still hold files for a moment; wait, then retry.
      sleepSync(250);
    }
  }
  console.warn(`[capture_ref] WARN: could not fully remove profile ${opts.profile}`);
}

function cleanup() {
  if (cleaning) return;
  cleaning = true;
  try { if (cdp) cdp.close(); } catch {}
  cdp = null;
  killChromeTree();
  killServer();
  removeProfile();
}

process.on('SIGINT', () => { console.error('\n[capture_ref] interrupted'); cleanup(); process.exit(130); });
process.on('SIGTERM', () => { cleanup(); process.exit(143); });
process.on('exit', () => { try { killChromeTree(); killServer(); } catch {} });

// ---------------------------------------------------------------- ports / health
function portOpen(port, host = opts.host) {
  return new Promise((resolve) => {
    const s = net.connect({ host, port });
    let done = false;
    const finish = (v) => { if (done) return; done = true; try { s.destroy(); } catch {} resolve(v); };
    s.setTimeout(700, () => finish(false));
    s.once('connect', () => finish(true));
    s.once('error', () => finish(false));
  });
}

async function httpOk(url, timeoutMs = 1500) {
  try {
    const r = await fetch(url, { signal: AbortSignal.timeout(timeoutMs) });
    return r.ok;
  } catch {
    return false;
  }
}

function portHint(port) {
  return [
    `  port ${port} is in use.`,
    '  Windows:  Get-NetTCPConnection -LocalPort ' + port + ' -State Listen | Select-Object OwningProcess',
    '            Get-CimInstance Win32_Process -Filter "Name=\'chrome.exe\'" | Where-Object { $_.CommandLine -match \'chrome-ref\' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }',
    '  Or: stop the leftover process, or reuse a running reference server with --no-server.',
  ].join('\n');
}

async function ensureServer() {
  const staticUp = await portOpen(opts.port);
  const collectorUp = await portOpen(opts.collector);
  if (opts.noServer) {
    if (!staticUp || !collectorUp) {
      fatal(`--no-server given but no reference server is listening on ${opts.host}:${opts.port} / :${opts.collector}.\n` +
        '  Start it first:  node tools/ref_capture/ref_server.mjs');
    }
    log(`reusing reference server on :${opts.port} / collector :${opts.collector}`);
    return;
  }
  if (staticUp || collectorUp) {
    const isOurs = (staticUp ? await httpOk(`http://${opts.host}:${opts.port}/`) : false) &&
      (collectorUp ? await httpOk(`http://${opts.host}:${opts.collector}/health`) : false);
    fatal(`cannot start ref_server: ${staticUp ? `static port ${opts.port}` : `collector port ${opts.collector}`} is already in use` +
      (isOurs ? ' (it looks like a ref_server is already running — pass --no-server to reuse it)' : '') + '\n' + portHint(staticUp ? opts.port : opts.collector));
  }
  if (!fs.existsSync(opts.root)) {
    fatal(`reference directory not found: ${opts.root}\n  Fetch the reference checkout (MIT) into reference/ or pass --root <dir>.`);
  }
  if (!fs.existsSync(opts.chrome)) {
    fatal(`Chrome executable not found: ${opts.chrome}\n  Install Chrome/Edge or pass --chrome <exe> / CHROME_PATH=<exe> (needs WebGPU, Chrome 113+).`);
  }
  log('starting ref_server.mjs ...');
  serverProc = spawn(process.execPath, [
    path.join(HERE, 'ref_server.mjs'),
    '--root', opts.root, '--out', opts.out,
    '--port', String(opts.port), '--collector', String(opts.collector), '--host', opts.host,
  ], { stdio: ['ignore', 'pipe', 'pipe'] });
  serverProc.stdout.on('data', (d) => process.stdout.write('[server] ' + d));
  serverProc.stderr.on('data', (d) => process.stderr.write('[server] ' + d));
  serverProc.on('exit', (code) => {
    if (code !== 0 && !cleaning) console.error(`[capture_ref] ref_server exited with code ${code}`);
  });
  const deadline = Date.now() + 15000;
  while (Date.now() < deadline) {
    if (serverProc.exitCode !== null) fatal(`ref_server exited early with code ${serverProc.exitCode}`);
    if (await portOpen(opts.port) && await portOpen(opts.collector)) {
      log(`ref_server ready: static :${opts.port}, collector :${opts.collector}`);
      return;
    }
    await sleep(100);
  }
  fatal('timed out waiting for ref_server to listen');
}

// ---------------------------------------------------------------- Chrome / CDP
async function launchChrome() {
  if (!fs.existsSync(opts.chrome)) {
    fatal(`Chrome executable not found: ${opts.chrome}\n  Install Chrome/Edge or pass --chrome <exe> / CHROME_PATH=<exe> (needs WebGPU, Chrome 113+).`);
  }
  if (await httpOk(`http://127.0.0.1:${opts.debugPort}/json/version`, 800)) {
    fatal(`Chrome DevTools port ${opts.debugPort} is already in use — another capture/Chrome is probably still running.\n` +
      portHint(opts.debugPort) + '\n  Or pass --debug-port <n>.');
  }
  fs.mkdirSync(opts.profile, { recursive: true });
  const args = [
    opts.headed ? '--new-window' : '--headless=new',
    `--remote-debugging-port=${opts.debugPort}`,
    '--user-data-dir=' + opts.profile,
    '--enable-unsafe-webgpu', '--ignore-gpu-blocklist', '--disable-gpu-sandbox',
    '--no-first-run', '--no-default-browser-check', '--disable-extensions',
    '--disable-background-timer-throttling', '--disable-renderer-backgrounding',
    '--disable-backgrounding-occluded-windows', '--autoplay-policy=no-user-gesture-required',
    '--window-size=1600,900', '--window-position=40,40',
    'about:blank',
  ];
  chromeProc = spawn(opts.chrome, args, { stdio: 'ignore' });
  chromeProc.on('exit', (code) => {
    if (code !== 0 && code !== null && !cleaning) console.error(`[capture_ref] chrome exited with code ${code}`);
  });
  log(`chrome pid ${chromeProc.pid} (${opts.headed ? 'headed' : 'headless'}) profile=${opts.profile}`);

  const deadline = Date.now() + 30000;
  let page = null;
  while (Date.now() < deadline) {
    if (chromeProc.exitCode !== null) fatal(`Chrome exited early (code ${chromeProc.exitCode}); try without --headed or check the Chrome install.`);
    try {
      const r = await fetch(`http://127.0.0.1:${opts.debugPort}/json/list`, { signal: AbortSignal.timeout(1000) });
      const list = await r.json();
      page = list.find((t) => t.type === 'page');
      if (page) break;
    } catch {}
    await sleep(400);
  }
  if (!page) fatal(`no DevTools page target on port ${opts.debugPort} (Chrome did not come up)`);
  vlog('devtools target:', page.url);

  const ws = new WebSocket(page.webSocketDebuggerUrl);
  let msgId = 0;
  const pending = new Map();
  const logs = [];
  ws.onmessage = (ev) => {
    let m;
    try { m = JSON.parse(ev.data); } catch { return; }
    if (m.id && pending.has(m.id)) {
      const p = pending.get(m.id);
      pending.delete(m.id);
      p(m);
      return;
    }
    if (m.method === 'Runtime.consoleAPICalled') {
      const txt = m.params.args.map((a) => (a.value !== undefined ? String(a.value) : (a.description || a.type))).join(' ');
      logs.push('[console.' + m.params.type + '] ' + txt);
      if (/error|webgpu|gpu|adapter|device|lost/i.test(txt)) {
        if (logs.length <= 400) console.log('[console.' + m.params.type + ']', txt.slice(0, 500));
      }
    } else if (m.method === 'Runtime.exceptionThrown') {
      const d = m.params.exceptionDetails;
      const txt = (d.exception && (d.exception.description || d.exception.value)) || d.text;
      logs.push('[exception] ' + txt);
      console.log('[exception]', String(txt).slice(0, 800));
    } else if (m.method === 'Log.entryAdded') {
      const e = m.params.entry;
      logs.push('[log.' + e.level + '] ' + e.text);
      if (e.level === 'error') console.log('[log.error]', e.text.slice(0, 400));
    }
  };
  const send = (method, params = {}) => new Promise((resolve) => {
    const i = ++msgId;
    pending.set(i, resolve);
    try { ws.send(JSON.stringify({ id: i, method, params })); } catch (e) { pending.delete(i); resolve({ error: String(e) }); }
  });
  await new Promise((resolve, reject) => {
    ws.onopen = resolve;
    ws.onerror = (e) => reject(new Error('CDP websocket error: ' + (e && e.message ? e.message : 'unknown')));
  });
  await send('Runtime.enable');
  await send('Log.enable');
  await send('Page.enable');
  await sleep(300);
  const gpu = await send('Runtime.evaluate', {
    expression: 'JSON.stringify({ gpu: !!navigator.gpu, ua: navigator.userAgent })',
    returnByValue: true,
  });
  const env = gpu.result && gpu.result.result && gpu.result.result.value;
  // about:blank does not expose WebGPU; navigator.gpu only becomes true once the app page is
  // loaded (the state poll below reports it). Log the environment only, no premature warning.
  log('browser env:', env);
  return { send, logs, close: () => { try { ws.close(); } catch {} } };
}

// ---------------------------------------------------------------- .bgra validation
function inspectBgra(file) {
  let st;
  try { st = fs.statSync(file); } catch { return { ok: false, reason: 'missing' }; }
  if (st.size < 8) return { ok: false, reason: `too small (${st.size} B)` };
  const fd = fs.openSync(file, 'r');
  const head = Buffer.alloc(8);
  try { fs.readSync(fd, head, 0, 8, 0); } finally { fs.closeSync(fd); }
  const w = head.readUInt32LE(0);
  const h = head.readUInt32LE(4);
  if (!w || !h || w > 20000 || h > 20000) return { ok: false, reason: `bad header ${w}x${h}` };
  const expect = 8 + w * h * 4;
  if (st.size !== expect) return { ok: false, reason: `size ${st.size} != ${expect} for ${w}x${h}` };
  return { ok: true, w, h, bytes: st.size };
}

const outFile = (tag, view) => path.join(opts.out, `${tag}-${view}.bgra`);
const viewUrl = (views, tag) => {
  const q = new URLSearchParams();
  q.set('bench', '');
  if (opts.oldClouds) q.set('oldClouds', '');
  q.set('shots', views.join(','));
  q.set('tag', tag);
  return `http://${opts.host}:${opts.port}/?${q.toString()}`;
};

const STATE_EXPR = `(() => {
  const j = window.__job;
  if (j && typeof j.then === 'function' && !window.__jobWatch) {
    window.__jobWatch = 'pending';
    j.then((v) => { window.__jobWatch = 'done:' + v; }, (e) => { window.__jobWatch = 'error:' + (e && e.message ? e.message : String(e)); });
  } else if (typeof j === 'string' && !window.__jobWatch) {
    window.__jobWatch = 'done:' + j;
  }
  return JSON.stringify({
    gpu: !!navigator.gpu,
    views: Array.isArray(window.__views) ? window.__views.length : 0,
    job: window.__jobWatch || null,
    loader: (document.getElementById('loader') || {}).className || '',
    fps: (document.getElementById('fps') || {}).textContent || '',
  });
})()`;

// Navigate and wait for `views` to show up in `tag`-prefixed .bgra files.
async function attempt(views, tag, timeoutSec, { removeExisting = true } = {}) {
  const want = views.map((v) => outFile(tag, v));
  if (removeExisting) for (const f of want) { try { fs.unlinkSync(f); } catch {} }
  const url = viewUrl(views, tag);
  log(`navigate: ${url}`);
  await cdp.send('Page.navigate', { url });
  const t0 = Date.now();
  let lastState = '';
  let lastError = null;
  while (Date.now() - t0 < timeoutSec * 1000) {
    await sleep(2500);
    const stateRes = await cdp.send('Runtime.evaluate', { expression: STATE_EXPR, returnByValue: true });
    const raw = stateRes.result && stateRes.result.result && stateRes.result.result.value;
    let state = null;
    try { state = raw ? JSON.parse(raw) : null; } catch {}
    const stateStr = JSON.stringify(state);
    if (stateStr !== lastState) {
      vlog(`state t+${Math.round((Date.now() - t0) / 1000)}s ${stateStr}`);
      lastState = stateStr;
    }
    const have = views.filter((v) => inspectBgra(outFile(tag, v)).ok);
    if (have.length === views.length) {
      return { ok: true, captured: have, missing: [], seconds: (Date.now() - t0) / 1000 };
    }
    if (state && typeof state.job === 'string' && state.job.startsWith('error:')) {
      lastError = state.job.slice(6);
      break;
    }
  }
  const captured = views.filter((v) => inspectBgra(outFile(tag, v)).ok);
  const missing = views.filter((v) => !captured.includes(v));
  return {
    ok: false,
    captured,
    missing,
    error: lastError,
    seconds: (Date.now() - t0) / 1000,
  };
}

// ---------------------------------------------------------------- main
async function main() {
  if (!fs.existsSync(opts.chrome)) {
    fatal(`Chrome executable not found: ${opts.chrome}\n  Install Chrome/Edge or pass --chrome <exe> / CHROME_PATH=<exe> (needs WebGPU, Chrome 113+).`);
  }
  if (opts.freshProfile) {
    try { fs.rmSync(opts.profile, { recursive: true, force: true }); } catch {}
  }
  fs.mkdirSync(opts.out, { recursive: true });

  await ensureServer();
  try {
    cdp = await launchChrome();
  } catch (e) {
    fatal((e && e.stack) || String(e));
  }

  log(`tag=${opts.tag}${opts.oldClouds ? ' (oldClouds)' : ''} views(${opts.views.length}): ${opts.views.join(',')}`);
  const tStart = Date.now();
  const first = await attempt(opts.views, opts.tag, opts.timeout);
  let captured = first.captured.slice();
  let failed = [];

  if (first.missing.length) {
    console.warn(`[capture_ref] batch attempt missed ${first.missing.length} view(s): ${first.missing.join(', ')}` +
      (first.error ? ` (job error: ${first.error})` : ''));
    for (const v of first.missing) {
      let ok = false;
      for (let r = 0; r < opts.retries && !ok; r++) {
        log(`retry ${r + 1}/${opts.retries}: ${v}`);
        const one = await attempt([v], opts.tag, opts.retryTimeout);
        if (one.ok) {
          ok = true;
          captured.push(v);
        } else {
          const info = inspectBgra(outFile(opts.tag, v));
          console.warn(`[capture_ref] retry failed for ${v}: ${one.error || info.reason || 'not captured'}`);
        }
      }
      if (!ok) failed.push(v);
    }
  }

  captured = opts.views.filter((v) => captured.includes(v));
  // Final validation + dims report.
  const dims = new Map();
  const bad = [];
  for (const v of captured) {
    const info = inspectBgra(outFile(opts.tag, v));
    if (!info.ok) { bad.push(v + ' (' + info.reason + ')'); continue; }
    dims.set(`${info.w}x${info.h}`, (dims.get(`${info.w}x${info.h}`) || 0) + 1);
    if (info.w !== WANT_EXPECT.w || info.h !== WANT_EXPECT.h) {
      console.warn(`[capture_ref] WARN: ${opts.tag}-${v}.bgra is ${info.w}x${info.h}, expected ${WANT_EXPECT.w}x${WANT_EXP.h}`);
    }
  }
  const dimStr = [...dims.entries()].map(([k, n]) => `${k} x${n}`).join(', ') || '-';
  for (const b of bad) if (!failed.includes(b)) failed.push(b);

  if (opts.png) {
    for (const v of captured) {
      const bgra = outFile(opts.tag, v);
      if (!inspectBgra(bgra).ok) continue;
      const png = path.join(opts.out, `${opts.tag}-${v}.png`);
      const r = spawnSync(process.execPath, [path.join(HERE, 'bgra2png.cjs'), bgra, png], { encoding: 'utf8' });
      if (r.status !== 0) console.warn(`[capture_ref] bgra2png failed for ${v}: ${(r.stderr || r.stdout || '').trim()}`);
    }
  }

  const elapsed = ((Date.now() - tStart) / 1000).toFixed(1);
  console.log('');
  console.log(`[capture_ref] captured ${captured.length}/${opts.views.length} in ${elapsed}s -> ${opts.out} (tag=${opts.tag}, ${dimStr})`);
  if (captured.length) console.log('[capture_ref] ok: ' + captured.join(','));
  for (const v of failed) console.log('[capture_ref] MISSING/FAILED: ' + v);
  if (failed.length) {
    exitCode = 2;
    console.error(`[capture_ref] ${failed.length} view(s) failed — see messages above; cached files are kept, rerun with --views ${failed.join(',')} to retry.`);
  }
  if (cdp && cdp.logs.length) {
    const errs = cdp.logs.filter((l) => /exception|error/i.test(l));
    if (errs.length) {
      // Keep the noise at the end so a failed run is diagnosable without --headed.
      console.log('--- last page errors ---');
      for (const l of errs.slice(-12)) console.log(String(l).slice(0, 600));
    }
  }
}

try {
  await main();
} catch (e) {
  console.error('[capture_ref] FATAL:', (e && e.stack) || e);
  exitCode = 1;
} finally {
  cleanup();
  // Give taskkill a moment, then exit with a deterministic code.
  await sleep(300);
  process.exit(exitCode);
}
