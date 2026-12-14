#!/usr/bin/env node
// cdp_grab.mjs - navigate a page in a headless Chrome and pull files out of it over the Chrome
// DevTools Protocol. Two modes:
//
//   1) Read files from the page's Emscripten MEMFS (default) - used to lift the PNGs an offscreen
//      osgVerse/wasm build writes with Emscripten's FS.
//   2) Take a screenshot of the page (--screenshot <file.png>).
//
// Portability: pure Node >= 22 (built-in modules + global fetch/WebSocket), so the same command
// line runs on Linux, macOS and Windows. Prefer CLI args over env vars - they are identical in
// bash, PowerShell and cmd; the env vars below are kept for backward compatibility.
//
// Usage:
//   node cdp_grab.mjs --url <page-url> --out <dir> --files a.png,b.png [--port 9222] [--wait 30000]
//   node cdp_grab.mjs --url <page-url> --screenshot out.png [--wait 15000]
//
// Env fallbacks: PAGE_URL, OUT_DIR, FILES, WAIT_MS, CDP_PORT.
//
// It attaches to the FIRST debuggable page target, so start a dedicated headless Chrome (see
// launch_chrome.mjs) instead of pointing it at a browser where the user has real tabs open.
// MEMFS paths are relative to the Emscripten module root (its working directory).

import * as fs from 'node:fs';
import * as path from 'node:path';
import { openSession, parseArgs, pick, sleep, fail } from './cdp_client.mjs';

const args = parseArgs(process.argv.slice(2));
const url = pick(args, 'url', 'PAGE_URL');
const outDir = pick(args, 'out', 'OUT_DIR', '.');
const port = Number(pick(args, 'port', 'CDP_PORT', 9222));
const waitMs = Number(pick(args, 'wait', 'WAIT_MS', 25000));
const screenshot = pick(args, 'screenshot', null);
const files = screenshot ? [] : String(pick(args, 'files', 'FILES', 'frame.png')).split(',').map((s) => s.trim()).filter(Boolean);

if (!url) fail('missing --url (page to navigate)');
if (!screenshot && files.length === 0) fail('nothing to grab: pass --files a,b or --screenshot out.png');

async function main() {
  const { send, close } = await openSession({ port });
  await send('Network.enable');
  await send('Network.setCacheDisabled', { cacheDisabled: true });

  console.log(`navigating to ${url}`);
  await send('Page.navigate', { url });
  await sleep(waitMs);

  if (screenshot) {
    const out = path.resolve(screenshot);
    fs.mkdirSync(path.dirname(out), { recursive: true });
    const res = await send('Page.captureScreenshot', { format: 'png' });
    fs.writeFileSync(out, Buffer.from(res.data, 'base64'));
    console.log(`wrote ${out} (${fs.statSync(out).size} bytes)`);
  }

  for (const f of files) {
    // Read the file inside the page and base64 it out; chunked to avoid huge spread() calls.
    const res = await send('Runtime.evaluate', {
      expression: `(function(){
        try {
          var fs = (typeof Module !== 'undefined' && Module.FS) ? Module.FS
                 : (typeof FS !== 'undefined' ? FS : null);
          if (!fs) return 'ERR:no FS';
          var arr = fs.readFile(${JSON.stringify(f)});
          var chunk = 0x8000, s = '';
          for (var i = 0; i < arr.length; i += chunk)
            s += String.fromCharCode.apply(null, arr.subarray(i, i + chunk));
          return btoa(s);
        } catch (e) { return 'ERR:' + (e && e.message); }
      })()`,
      returnByValue: true,
    });
    const val = res.result && res.result.value;
    if (typeof val !== 'string' || val.startsWith('ERR:') || val.length < 100) {
      console.error(`  ${f}: read failed: ${val}`);
      continue;
    }
    const out = path.join(outDir, f);
    fs.mkdirSync(path.dirname(path.resolve(out)), { recursive: true });
    const buf = Buffer.from(val, 'base64');
    fs.writeFileSync(out, buf);
    console.log(`wrote ${out} (${buf.length} bytes)`);
  }
  close();
}

main().catch((e) => fail(e && e.stack ? e.stack : String(e)));
