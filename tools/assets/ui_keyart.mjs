#!/usr/bin/env node
// Tidewater app-shell keyart bootstrap: reference/public/ui -> assets/ui.
//
//   node tools/assets/ui_keyart.mjs          # copy the keyart into the runtime asset drop
//   node tools/assets/ui_keyart.mjs --check  # verify only: no writes; exit 1 on missing/drift
//   node tools/assets/ui_keyart.mjs --force  # re-copy even when the destination already matches
//
// What this is for
// ----------------
// The M2 app shell (osgverse/applications/tidewater_demo/shell.inc) draws the reference's keyart
// behind the start screen and the "Building world…" splash, exactly like reference/index.html
// (#loader .loader-art + ui.css .tw-start). The keyart is upstream artwork from the reference
// project (reference/public/ui/keyart.jpg, 2560x1440; keyart-720.jpg is the 1280x720 srcset
// variant), so it is copied verbatim rather than re-encoded: both files are the reference's own
// JPEG bytes.
//
// The runtime asset drop (osgverse/applications/tidewater_demo/assets/) is out-of-band and
// git-ignored (assets/.gitignore keeps only .gitignore + MANIFEST.md), so this script is the
// reproducible way to provision the two UI files; rerunning it is a no-op once they match.
// Like every other asset script it records what it copied in a manifest next to the files
// (assets/ui/manifest.json: source, destination, bytes, sha256, JPEG dimensions).
//
// No dependencies: JPEG dimensions are read from the SOF marker in the copied bytes, so the
// script works in a bare Node >= 18 checkout.

import { createHash } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const REF_REL = 'reference/public/ui';
const OUT_REL = 'osgverse/applications/tidewater_demo/assets/ui';
const REF_DIR = path.join(ROOT, REF_REL);
const OUT_DIR = path.join(ROOT, OUT_REL);
const MANIFEST_NAME = 'manifest.json';

// The reference's own preload/srcset pair (reference/index.html:7,24).
const FILES = [
    { name: 'keyart.jpg', role: 'start overlay + splash background (full 2560x1440 keyart)' },
    { name: 'keyart-720.jpg', role: '1280x720 srcset variant retained for parity with the reference' },
];

const args = new Set(process.argv.slice(2));
const CHECK = args.has('--check');
const FORCE = args.has('--force');

function sha256(buf) {
    return createHash('sha256').update(buf).digest('hex');
}

// Minimal JPEG walker: SOF0..SOF15 markers carry the frame size. Enough for a JPEG we copied
// ourselves; the reference never ships progressive/arithmetic variants of these two files.
function jpegSize(buf) {
    if (buf.length < 4 || buf[0] !== 0xff || buf[1] !== 0xd8) return null;
    let i = 2;
    while (i + 9 < buf.length) {
        if (buf[i] !== 0xff) { i += 1; continue; }
        let m = buf[i + 1];
        while (m === 0xff) { i += 1; m = buf[i + 1]; }
        i += 2;
        if (m === 0xd8 || m === 0xd9 || (m >= 0xd0 && m <= 0xd7)) continue;
        const len = buf.readUInt16BE(i);
        if (len < 2) return null;
        const isSof = (m >= 0xc0 && m <= 0xc3) || (m >= 0xc5 && m <= 0xc7)
                   || (m >= 0xc9 && m <= 0xcb) || (m >= 0xcd && m <= 0xcf);
        if (isSof) {
            return { height: buf.readUInt16BE(i + 3), width: buf.readUInt16BE(i + 5) };
        }
        if (m === 0xda) break; // start of scan
        i += len;
    }
    return null;
}

function fail(msg) {
    console.error(`ui_keyart: ${msg}`);
    process.exitCode = 1;
}

function main() {
    fs.mkdirSync(OUT_DIR, { recursive: true });
    const manifestPath = path.join(OUT_DIR, MANIFEST_NAME);
    const entries = [];
    let drift = 0;
    let copied = 0;

    for (const f of FILES) {
        const src = path.join(REF_DIR, f.name);
        const dst = path.join(OUT_DIR, f.name);
        if (!fs.existsSync(src)) {
            fail(`missing reference file ${path.relative(ROOT, src)}`);
            continue;
        }
        const srcBuf = fs.readFileSync(src);
        const srcHash = sha256(srcBuf);
        const dim = jpegSize(srcBuf);
        const haveDst = fs.existsSync(dst);
        const dstBuf = haveDst ? fs.readFileSync(dst) : null;
        const dstHash = dstBuf ? sha256(dstBuf) : null;
        const same = dstHash === srcHash;

        if (CHECK) {
            if (!same) {
                fail(`${f.name}: ${haveDst ? 'drifted from reference' : 'missing in ' + OUT_REL} (run node tools/assets/ui_keyart.mjs)`);
                drift += 1;
            }
        } else if (!same || FORCE) {
            fs.writeFileSync(dst, srcBuf);
            copied += 1;
        }

        const entry = {
            name: f.name,
            role: f.role,
            source: `${REF_REL}/${f.name}`,
            destination: `${OUT_REL}/${f.name}`,
            bytes: srcBuf.length,
            sha256: srcHash,
            width: dim ? dim.width : null,
            height: dim ? dim.height : null,
        };
        entries.push(entry);
        const state = CHECK ? (same ? 'ok' : 'DRIFT') : (same && !FORCE ? 'cached' : 'copied');
        console.log(`[ui_keyart] ${f.name}: ${entry.width}x${entry.height}, ${entry.bytes} bytes, sha256 ${srcHash.slice(0, 16)}… -> ${state}`);
    }

    if (!CHECK) {
        const manifest = {
            format: 'tidewater-ui-keyart/1',
            generatedBy: 'tools/assets/ui_keyart.mjs',
            description: 'Reference Tidewater keyart for the app shell (start overlay + splash), copied verbatim from the reference project.',
            reference: {
                source: 'reference/public/ui/keyart.jpg + keyart-720.jpg',
                usedBy: 'reference/index.html #loader .loader-art (srcset) and src/ui/UI.js _buildStart; port: shell.inc paintStart()/paintSplash()',
                consumers: 'osgverse/applications/tidewater_demo/shell.inc (paintStart, paintSplash, drawKeyart)',
            },
            runtimePath: 'osgverse/applications/tidewater_demo/assets/ui/ (TW_ASSET_DIR/ui/), git-ignored like the rest of the asset drop',
            files: entries,
        };
        fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 2) + '\n');
        console.log(`[ui_keyart] manifest -> ${path.relative(ROOT, manifestPath)} (${copied} copied, ${entries.length - copied} already current)`);
    } else if (drift === 0) {
        console.log(`[ui_keyart] check ok: ${entries.length} files match the reference`);
    }
}

main();
