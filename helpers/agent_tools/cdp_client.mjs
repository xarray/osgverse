#!/usr/bin/env node
// cdp_client.mjs - minimal Chrome DevTools Protocol client used by the agent capture tools.
//
// Portability: this only uses Node's built-in modules (node:fs/node:path) plus the *global*
// fetch() and WebSocket that Node >= 22 provides. It therefore runs unchanged on Linux, macOS
// and Windows; nothing here shells out to a POSIX-only command.

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Wait until a debuggable page target shows up on the CDP port, then return it.
export async function waitForTarget(port, tries = 120, delayMs = 500) {
  let lastError = 'not started';
  for (let i = 0; i < tries; i++) {
    try {
      const res = await fetch(`http://127.0.0.1:${port}/json`);
      const list = await res.json();
      const target = list.find((t) => t.type === 'page' && t.webSocketDebuggerUrl);
      if (target) return target;
      lastError = 'no page target yet';
    } catch (e) {
      lastError = e && e.message ? e.message : String(e);
    }
    await sleep(delayMs);
  }
  throw new Error(`no CDP page target on port ${port} (${lastError})`);
}

// Open a session against the first page target. Returns { send, close, target }.
// onEvent(msg) receives every non-response protocol message (console, log, events).
export async function openSession({ port = 9222, onEvent = null } = {}) {
  if (typeof WebSocket === 'undefined')
    throw new Error('global WebSocket not found: use Node >= 22 (node --version)');

  const target = await waitForTarget(port);
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  let id = 0;
  const pending = new Map();

  const send = (method, params = {}) =>
    new Promise((resolve, reject) => {
      const mid = ++id;
      pending.set(mid, { resolve, reject });
      ws.send(JSON.stringify({ id: mid, method, params }));
    });

  ws.addEventListener('message', (ev) => {
    const msg = JSON.parse(ev.data);
    if (msg.id && pending.has(msg.id)) {
      const p = pending.get(msg.id);
      pending.delete(msg.id);
      if (msg.error) p.reject(new Error(JSON.stringify(msg.error)));
      else p.resolve(msg.result);
    } else if (msg.method && onEvent) {
      onEvent(msg);
    }
  });

  await new Promise((r) => ws.addEventListener('open', r, { once: true }));
  await send('Runtime.enable');
  await send('Page.enable');
  return { send, close: () => ws.close(), target };
}

// Parse "--key value" / "--flag" style arguments. Works identically in bash, PowerShell and cmd,
// which is why the tools prefer CLI args over environment variables (see env fallbacks too).
export function parseArgs(argv) {
  const out = {};
  for (let i = 0; i < argv.length; i++) {
    const tok = argv[i];
    if (!tok.startsWith('--')) continue;
    const key = tok.slice(2);
    const next = argv[i + 1];
    if (next === undefined || next.startsWith('--')) out[key] = true;
    else { out[key] = next; i++; }
  }
  return out;
}

// Resolve a value from CLI args first, then an env var, then a default. The env fallback keeps
// the older ad-hoc invocations working (FOO=bar node tool.mjs / $env:FOO='bar'; node tool.mjs).
export function pick(args, key, envKey, fallback) {
  if (args[key] !== undefined) return args[key];
  if (envKey && process.env[envKey] !== undefined) return process.env[envKey];
  return fallback;
}

export function fail(msg) { console.error(`error: ${msg}`); process.exit(1); }
