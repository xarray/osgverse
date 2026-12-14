#!/usr/bin/env node
// launch_chrome.mjs - start a dedicated headless Chrome with WebGPU enabled and a CDP port, so the
// capture tools (cdp_grab.mjs / cdp_console.mjs) have a browser to attach to. The process is
// spawned detached and this script returns immediately, leaving Chrome running in the background.
//
// Portability: pure Node >= 22, works on Linux, macOS and Windows. This is the one tool where the
// platform matters, and it is handled here:
//   * the Chrome/Chromium executable is discovered per OS (PATH on Linux, the .app bundle on
//     macOS, the Program Files / LOCALAPPDATA locations on Windows),
//   * the WebGPU backend flag differs: Linux needs ANGLE-on-Vulkan (--use-angle=vulkan), while
//     Windows (D3D12) and macOS (Metal) use Chrome's default backend.
//   * --no-sandbox is added automatically on Linux when running as root (common in CI/containers),
//     unless --sandbox is passed to force it off.
//
// Usage:
//   node launch_chrome.mjs [--port 9222] [--profile <dir>] [--chrome <exe>] [--size 800,600]
//                          [--angle vulkan|gl|default] [--no-sandbox]
//
// Env fallbacks: CDP_PORT, CHROME_EXECUTABLE / CHROME_PATH, CHROME_PROFILE.

import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { spawn } from 'node:child_process';
import { parseArgs, pick, sleep, fail } from './cdp_client.mjs';

const args = parseArgs(process.argv.slice(2));
const port = Number(pick(args, 'port', 'CDP_PORT', 9222));
const profile = path.resolve(String(pick(args, 'profile', 'CHROME_PROFILE',
  path.join(os.tmpdir(), 'osgverse-chrome-cdp-profile'))));
const size = String(pick(args, 'size', null, '1280,800'));

function exists(p) { try { return fs.existsSync(p); } catch { return false; } }

// PATH lookup that also tries the Windows executable extensions.
function which(cmd) {
  const exts = process.platform === 'win32'
    ? (process.env.PATHEXT || '.EXE;.CMD;.BAT;.COM').split(';') : [''];
  for (const dir of (process.env.PATH || '').split(path.delimiter)) {
    if (!dir) continue;
    for (const ext of exts) {
      const full = path.join(dir, cmd + ext.toLowerCase());
      if (exists(full)) return full;
      const fullUp = path.join(dir, cmd + ext);
      if (exists(fullUp)) return fullUp;
    }
  }
  return null;
}

function findChrome() {
  const explicit = pick(args, 'chrome', 'CHROME_EXECUTABLE', null)
                || pick(args, 'chrome', 'CHROME_PATH', null);
  if (explicit) { if (exists(explicit)) return explicit; fail(`--chrome not found: ${explicit}`); }

  if (process.platform === 'darwin') {
    const candidates = [
      '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
      '/Applications/Google Chrome Canary.app/Contents/MacOS/Google Chrome Canary',
      '/Applications/Chromium.app/Contents/MacOS/Chromium',
    ];
    const found = candidates.find(exists);
    if (found) return found;
  } else if (process.platform === 'win32') {
    const roots = [process.env['ProgramFiles'], process.env['ProgramFiles(x86)'],
                   process.env['LOCALAPPDATA']].filter(Boolean);
    for (const r of roots) {
      for (const rel of ['Google\\Chrome\\Application\\chrome.exe',
                         'Google\\Chrome Beta\\Application\\chrome.exe',
                         'Chromium\\Application\\chrome.exe']) {
        const p = path.join(r, rel);
        if (exists(p)) return p;
      }
    }
  }
  for (const name of ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser', 'chrome'])
    { const p = which(name); if (p) return p; }
  return null;
}

async function alreadyUp() {
  try {
    const res = await fetch(`http://127.0.0.1:${port}/json/version`);
    return res.ok ? await res.json() : null;
  } catch { return null; }
}

async function main() {
  const running = await alreadyUp();
  if (running) {
    console.log(`CDP already listening on ${port}: ${running.Browser || 'chrome'} (reusing)`);
    return;
  }

  const chrome = findChrome();
  if (!chrome) fail('could not find Chrome/Chromium: pass --chrome <path> '
                  + 'or set CHROME_EXECUTABLE');

  const chromeArgs = [
    '--headless=new',
    '--enable-unsafe-webgpu',
    `--remote-debugging-port=${port}`,
    `--user-data-dir=${profile}`,
    `--window-size=${size}`,
    '--no-first-run',
    '--no-default-browser-check',
    '--disable-features=Translate',
    '--disable-background-networking',
    'about:blank',
  ];

  // Backend: default to ANGLE-on-Vulkan on Linux; Windows/macOS keep Chrome's default.
  const angle = pick(args, 'angle', null, process.platform === 'linux' ? 'vulkan' : 'default');
  if (angle && angle !== 'default') chromeArgs.splice(2, 0, `--use-angle=${angle}`);

  // WebGPU needs to bypass the GPU sandbox in containers; root even needs --no-sandbox on Linux.
  if (args['no-sandbox'] || (process.platform === 'linux' && typeof process.getuid === 'function' && process.getuid() === 0))
    chromeArgs.unshift('--no-sandbox');

  fs.mkdirSync(profile, { recursive: true });
  console.log(`launching: ${chrome}\n  ${chromeArgs.join(' ')}`);
  const child = spawn(chrome, chromeArgs, { detached: true, stdio: 'ignore' });
  child.unref();
  console.log(`chrome pid ${child.pid}; profile ${profile}`);

  // Give it a moment, then report the CDP endpoint so the caller can proceed immediately.
  for (let i = 0; i < 40; i++) {
    const info = await alreadyUp();
    if (info) { console.log(`CDP ready on http://127.0.0.1:${port}`); return; }
    await sleep(250);
  }
  console.log(`warning: CDP not confirmed on ${port} yet; check '${chrome}' output manually`);
}

main().catch((e) => fail(e && e.stack ? e.stack : String(e)));
