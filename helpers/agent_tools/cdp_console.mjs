#!/usr/bin/env node
// cdp_console.mjs - navigate a page in a headless Chrome and stream its console + browser log
// over the Chrome DevTools Protocol. Optionally evaluate one expression in the page first
// (--eval) and print the result - handy to poke at a live emscripten Module/FS/scene.
//
// Portability: pure Node >= 22 (built-in modules + global fetch/WebSocket); the same command line
// works on Linux, macOS and Windows. CLI args are preferred over env vars (identical across
// bash / PowerShell / cmd); env vars kept for backward compatibility.
//
// Usage:
//   node cdp_console.mjs --url <page-url> [--port 9222] [--wait 15000]
//   node cdp_console.mjs --url <page-url> --eval "Module.FS.readdir('/')" [--wait 20000]
//
// Env fallbacks: PAGE_URL, WAIT_MS, CDP_PORT, EVAL.
//
// Console entries are printed as  [console.<type>] ...   and browser log entries as  [log.<level>] ...
// Note: enabling Runtime/Log replays entries logged before the client attached, so the first lines
// may come from a previous navigation to the same page.

import { openSession, parseArgs, pick, sleep, fail } from './cdp_client.mjs';

const args = parseArgs(process.argv.slice(2));
const url = pick(args, 'url', 'PAGE_URL');
const port = Number(pick(args, 'port', 'CDP_PORT', 9222));
const waitMs = Number(pick(args, 'wait', 'WAIT_MS', 15000));
const evalExpr = pick(args, 'eval', 'EVAL', null);

if (!url) fail('missing --url (page to navigate)');

function fmtArg(a) {
  if (a == null) return '';
  if (a.value !== undefined) return typeof a.value === 'string' ? a.value : JSON.stringify(a.value);
  return a.description ?? a.unserializableValue ?? '';
}

const onEvent = (msg) => {
  if (msg.method === 'Runtime.consoleAPICalled')
    console.log(`[console.${msg.params.type}] ${(msg.params.args || []).map(fmtArg).join(' ')}`);
  else if (msg.method === 'Log.entryAdded')
    console.log(`[log.${msg.params.entry.level}] ${msg.params.entry.text}`);
};

async function main() {
  const { send, close } = await openSession({ port, onEvent });
  await send('Network.enable');
  await send('Network.setCacheDisabled', { cacheDisabled: true });
  await send('Log.enable');
  console.log(`navigating to ${url}`);
  await send('Page.navigate', { url });
  await sleep(waitMs);

  if (evalExpr) {
    const res = await send('Runtime.evaluate', { expression: evalExpr, returnByValue: true });
    if (res.exceptionDetails)
      console.log(`[eval] threw: ${res.exceptionDetails.text || JSON.stringify(res.exceptionDetails)}`);
    else
      console.log(`[eval] ${JSON.stringify(res.result && res.result.value)}`);
  }
  close();
}

main().catch((e) => fail(e && e.stack ? e.stack : String(e)));
