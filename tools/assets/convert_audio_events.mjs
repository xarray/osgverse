#!/usr/bin/env node
// Tidewater M2 N6 audio bootstrap: reference/public/audio/*.ogg -> assets/audio/events/*.wav.
//
//   node tools/assets/convert_audio_events.mjs           # transcode every event (skip up-to-date), write manifest
//   node tools/assets/convert_audio_events.mjs --force   # re-transcode everything
//   node tools/assets/convert_audio_events.mjs --check   # verify only: no writes; exit 1 on drift/bad WAV
//
// Why this script exists
// ----------------------
// The reference's SoundScape plays 43 Ogg Vorbis recordings through Web Audio (soundBank.js holds the
// loop flags, loudness and the per-file one-shot slice table). The port's mixer (audio.inc) is a
// dependency-free Win32 waveOut + software mixer, so it needs PCM. The three ambience beds were
// already converted by tools/assets/convert_audio.mjs (surf/wind/gulls, 44.1 kHz stereo). This script
// converts the remaining event recordings into mono 16-bit 22.05 kHz WAVs under
// assets/audio/events/, which the mixer resamples (linear) to its 44.1 kHz mix rate at load time.
//
// Mono 22.05 kHz is deliberate: every event is a point source that the mixer pans and distance-
// attenuates, so a mono source is what the positional mix wants, and 22.05 kHz keeps the whole
// event bank around 29 MB (44.1 kHz stereo would be ~116 MB for the same 43 files; the ogg payload
// is 24.5 MB). The long loops (whale_song, boat_engine, boat_rush, boat_lap, crickets, palms,
// birds_dawn, under_reef, pier_lap) are 38-50 s; the one-shots are 1-19 s. Nothing is trimmed or
// filtered here: the reference already trimmed/faded the recordings, and the slice table in
// soundBank.js selects the one-shot region at playback time (the C++ event table mirrors it).
//
// The conversion is deterministic: ffmpeg runs in +bitexact mode and the input/source sha256 and the
// output sha256 are recorded in events/manifest.json. The script is self-contained: the event list,
// loop flags, LUFS and slice table are read from reference/src/audio/soundBank.js so the port can
// never drift from the reference's own catalogue.
//
// Requirements: Node >= 18 and ffmpeg. Default executable is C:\Program Files\nodejs\ffmpeg.exe
// (override with the FFMPEG env var). ffprobe next to ffmpeg is used for the output duration when
// present; otherwise the duration is read from the WAV header.

import { execFileSync, spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const REF_REL = 'reference/public/audio';
const BANK_REL = 'reference/src/audio/soundBank.js';
const OUT_REL = 'osgverse/applications/tidewater_demo/assets/audio/events';
const REF_DIR = path.join(ROOT, REF_REL);
const BANK_FILE = path.join(ROOT, BANK_REL);
const OUT_DIR = path.join(ROOT, OUT_REL);
const MANIFEST_NAME = 'manifest.json';
const README_NAME = 'README.md';
const DEFAULT_FFMPEG = 'C:\\Program Files\\nodejs\\ffmpeg.exe';

// Mono, 16-bit, 22.05 kHz PCM. audio.inc resamples to 44.1 kHz when it loads the bank.
const FORMAT = { codec: 'pcm_s16le', sampleRate: 22050, channels: 1, bitsPerSample: 16 };

function usage() {
    console.log([
        'Usage: node tools/assets/convert_audio_events.mjs [options]',
        '',
        'Options:',
        '  --check     verify only; do not write. Exit 1 on missing/drift/bad WAV.',
        '  --force     re-transcode every event even when the WAV is up to date.',
        '  -h, --help  show this help.',
        '',
        'Environment:',
        '  FFMPEG      path to ffmpeg (default: ' + DEFAULT_FFMPEG + ')',
    ].join('\n'));
}

function parseArgs(argv) {
    const opts = { check: false, force: false, help: false };
    for (const a of argv) {
        if (a === '--check') opts.check = true;
        else if (a === '--force') opts.force = true;
        else if (a === '-h' || a === '--help') opts.help = true;
        else throw new Error(`unknown argument: ${a} (try --help)`);
    }
    return opts;
}

function rel(p) {
    return path.relative(ROOT, p).split(path.sep).join('/');
}

function sha256File(file) {
    return createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

function humanBytes(n) {
    if (n < 1024) return `${n} B`;
    if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KiB`;
    return `${(n / 1024 / 1024).toFixed(2)} MiB`;
}

function resolveFfmpeg() {
    const candidates = [];
    if (process.env.FFMPEG) candidates.push(process.env.FFMPEG);
    candidates.push(DEFAULT_FFMPEG, 'ffmpeg');
    for (const c of candidates) {
        if (!c) continue;
        if (c === 'ffmpeg') {
            const r = spawnSync('ffmpeg', ['-version'], { encoding: 'utf8' });
            if (r.status === 0) return 'ffmpeg';
        } else if (fs.existsSync(c)) {
            return c;
        }
    }
    throw new Error(
        'ffmpeg not found. Install it or set FFMPEG=<path to ffmpeg.exe> ' +
        `(tried: ${candidates.filter(Boolean).join(', ')}).`);
}

function ffmpegVersion(ffmpeg) {
    try {
        const out = execFileSync(ffmpeg, ['-version'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
        return (out.split(/\r?\n/)[0] || '').trim();
    } catch {
        return 'unknown';
    }
}

function resolveFfprobe(ffmpeg) {
    const dir = path.dirname(ffmpeg);
    const exe = process.platform === 'win32' ? 'ffprobe.exe' : 'ffprobe';
    if (ffmpeg !== 'ffmpeg') {
        const beside = path.join(dir, exe);
        if (fs.existsSync(beside)) return beside;
    }
    const r = spawnSync(exe, ['-version'], { encoding: 'utf8' });
    if (r.status === 0) return exe;
    return null;
}

function probeDuration(file, ffmpeg, ffprobe) {
    if (ffprobe) {
        try {
            const out = execFileSync(ffprobe, [
                '-v', 'error', '-show_entries', 'format=duration',
                '-of', 'default=nw=1:nk=1', file,
            ], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }).trim();
            const d = parseFloat(out);
            if (Number.isFinite(d) && d > 0) return d;
        } catch { /* fall through to the WAV header */ }
    }
    const w = inspectWav(file);
    if (w && w.sampleRate > 0) return w.dataBytes / (w.sampleRate * w.channels * (w.bitsPerSample / 8));
    return null;
}

// Minimal RIFF/WAVE parser: proves the output really is the PCM format the mixer expects.
function inspectWav(file) {
    let buf;
    try { buf = fs.readFileSync(file); } catch { return null; }
    if (buf.length < 44) return null;
    if (buf.toString('ascii', 0, 4) !== 'RIFF' || buf.toString('ascii', 8, 12) !== 'WAVE') return null;
    let off = 12;
    let fmt = null;
    let dataBytes = 0;
    while (off + 8 <= buf.length) {
        const id = buf.toString('ascii', off, off + 4);
        const size = buf.readUInt32LE(off + 4);
        const body = off + 8;
        if (id === 'fmt ' && size >= 16 && body + 16 <= buf.length) {
            fmt = {
                formatTag: buf.readUInt16LE(body),
                channels: buf.readUInt16LE(body + 2),
                sampleRate: buf.readUInt32LE(body + 4),
                byteRate: buf.readUInt32LE(body + 8),
                blockAlign: buf.readUInt16LE(body + 12),
                bitsPerSample: buf.readUInt16LE(body + 14),
            };
        } else if (id === 'data') {
            dataBytes = Math.min(size, buf.length - body);
            break;
        }
        off = body + size + (size & 1);
    }
    if (!fmt || dataBytes === 0) return null;
    return { ...fmt, dataBytes, fileBytes: buf.length, frames: dataBytes / (fmt.channels * (fmt.bitsPerSample / 8)) };
}

// The reference's soundBank.js is the single source of truth for the event catalogue: name, source
// file, loop flag, LUFS and the one-shot slice table. It is a plain object literal, so evaluating the
// literal between `export const BANK = {` and the closing `};` is exact and needs no regex heroics.
function readBank() {
    const text = fs.readFileSync(BANK_FILE, 'utf8');
    const m = /export\s+const\s+BANK\s*=\s*(\{[\s\S]*?\n\});/.exec(text);
    if (!m) throw new Error(`could not find the BANK literal in ${BANK_REL}`);
    const bank = new Function(`"use strict"; return (${m[1]});`)();
    const names = Object.keys(bank);
    if (names.length < 30) throw new Error(`only ${names.length} events parsed from ${BANK_REL}`);
    return bank;
}

// Every event is a mono 22.05 kHz 16-bit PCM WAV named after its soundBank key.
function eventList(bank) {
    return Object.keys(bank).map((name) => {
        const e = bank[name];
        return {
            name,
            source: e.file,
            target: `${name}.wav`,
            loop: !!e.loop,
            lufs: e.lufs,
            slices: e.slices || null,
        };
    });
}

const FFMPEG_ARGS = (srcRel, dstRel) => [
    '-hide_banner', '-loglevel', 'error', '-y',
    '-i', srcRel,
    '-vn', '-map_metadata', '-1',
    '-ac', String(FORMAT.channels),
    '-ar', String(FORMAT.sampleRate),
    '-c:a', FORMAT.codec,
    '-fflags', '+bitexact', '-flags:a', '+bitexact',
    '-f', 'wav',
    dstRel,
];

function inspectEventWav(file) {
    const w = inspectWav(file);
    if (!w) return { ok: false, why: 'not a RIFF/WAVE file (or no data chunk)' };
    if (w.formatTag !== 1) return { ok: false, why: `formatTag ${w.formatTag} (want PCM=1)` };
    if (w.channels !== FORMAT.channels) return { ok: false, why: `${w.channels} channels (want ${FORMAT.channels})` };
    if (w.sampleRate !== FORMAT.sampleRate) return { ok: false, why: `${w.sampleRate} Hz (want ${FORMAT.sampleRate})` };
    if (w.bitsPerSample !== 16) return { ok: false, why: `${w.bitsPerSample} bits (want 16)` };
    if (w.frames < 64) return { ok: false, why: `only ${w.frames} frames` };
    return { ok: true, wav: w };
}

function main() {
    const opts = parseArgs(process.argv.slice(2));
    if (opts.help) { usage(); return; }
    const ffmpeg = resolveFfmpeg();
    const ffprobe = resolveFfprobe(ffmpeg);
    const bank = readBank();
    const events = eventList(bank);
    const manifestPath = path.join(OUT_DIR, MANIFEST_NAME);

    if (!fs.existsSync(REF_DIR)) {
        console.error(`missing reference audio directory: ${REF_REL}`);
        process.exit(1);
    }
    if (!opts.check) fs.mkdirSync(OUT_DIR, { recursive: true });

    const previous = (() => {
        try { return JSON.parse(fs.readFileSync(manifestPath, 'utf8')); } catch { return null; }
    })();
    const prevByName = new Map(((previous && previous.events) || []).map((e) => [e.name, e]));

    const rows = [];
    const failures = [];
    let converted = 0, skipped = 0, totalBytes = 0, totalFrames = 0;

    for (const ev of events) {
        const src = path.join(REF_DIR, ev.source);
        const dst = path.join(OUT_DIR, ev.target);
        const srcRel = rel(src);
        const dstRel = rel(dst);
        if (!fs.existsSync(src)) {
            failures.push(`${ev.name}: missing source ${srcRel}`);
            continue;
        }
        const srcHash = sha256File(src);
        const srcBytes = fs.statSync(src).size;

        // Up to date when the target exists, passes the format check, and (in the manifest) was
        // built from the same source hash and the same conversion parameters.
        const prev = prevByName.get(ev.name);
        const upToDate = (() => {
            if (opts.force || !fs.existsSync(dst)) return false;
            const chk = inspectEventWav(dst);
            if (!chk.ok) return false;
            if (!prev) return false;
            return prev.sourceSha256 === srcHash && prev.format && prev.format.sampleRate === FORMAT.sampleRate
                && prev.format.channels === FORMAT.channels;
        })();

        if (opts.check) {
            if (!fs.existsSync(dst)) {
                failures.push(`${ev.name}: missing ${dstRel} (run tools/assets/convert_audio_events.mjs)`);
                continue;
            }
            const chk = inspectEventWav(dst);
            if (!chk.ok) { failures.push(`${ev.name}: bad WAV (${chk.why})`); continue; }
            if (prev && prev.sourceSha256 !== srcHash) {
                failures.push(`${ev.name}: source drift (${ev.source} changed since the WAV was made)`);
                continue;
            }
            if (!prev) {
                failures.push(`${ev.name}: not in ${MANIFEST_NAME} (run the script without --check)`);
                continue;
            }
            if (prev.outputSha256 && prev.outputSha256 !== sha256File(dst)) {
                failures.push(`${ev.name}: output drift (${ev.target} sha256 differs from the manifest)`);
                continue;
            }
            totalBytes += fs.statSync(dst).size;
            totalFrames += chk.wav.frames;
            rows.push(prev);
            continue;
        }

        if (upToDate) {
            const chk = inspectEventWav(dst);
            totalBytes += fs.statSync(dst).size;
            totalFrames += chk.wav.frames;
            rows.push(prev);
            skipped++;
            continue;
        }

        const r = spawnSync(ffmpeg, FFMPEG_ARGS(srcRel, dstRel), { cwd: ROOT, encoding: 'utf8' });
        if (r.status !== 0) {
            failures.push(`${ev.name}: ffmpeg failed (${r.status}): ${(r.stderr || '').trim().split(/\r?\n/).pop()}`);
            continue;
        }
        const chk = inspectEventWav(dst);
        if (!chk.ok) { failures.push(`${ev.name}: ffmpeg output rejected: ${chk.why}`); continue; }
        converted++;
        const dur = probeDuration(dst, ffmpeg, ffprobe);
        const row = {
            name: ev.name,
            source: `${REF_REL}/${ev.source}`,
            target: `${OUT_REL}/${ev.target}`,
            loop: ev.loop,
            lufs: ev.lufs,
            slices: ev.slices,
            format: { ...FORMAT },
            sampleRate: chk.wav.sampleRate,
            channels: chk.wav.channels,
            frames: chk.wav.frames,
            duration: dur == null ? null : Number(dur.toFixed(4)),
            bytes: chk.wav.fileBytes,
            sourceBytes: srcBytes,
            sourceSha256: srcHash,
            outputSha256: sha256File(dst),
        };
        rows.push(row);
        totalBytes += chk.wav.fileBytes;
        totalFrames += chk.wav.frames;
    }

    if (failures.length) {
        console.error(`${failures.length} problem(s):`);
        for (const f of failures) console.error('  - ' + f);
        process.exit(1);
    }

    if (opts.check) {
        const totalSrc = rows.reduce((s, r) => s + (r.sourceBytes || 0), 0);
        console.log(`events OK: ${rows.length}/${events.length} WAVs, ${humanBytes(totalBytes)} on disk ` +
            `(${humanBytes(totalSrc)} ogg source), ${(totalFrames / FORMAT.sampleRate).toFixed(1)} s total, ` +
            `${FORMAT.channels} ch ${FORMAT.sampleRate} Hz s16`);
        return;
    }

    const manifest = {
        generatedBy: 'tools/assets/convert_audio_events.mjs',
        referenceBank: BANK_REL,
        format: { ...FORMAT, note: 'mono s16le 22.05 kHz; audio.inc linear-resamples to 44.1 kHz at load' },
        ffmpeg: ffmpegVersion(ffmpeg),
        eventCount: rows.length,
        totalBytes,
        totalDuration: Number((totalFrames / FORMAT.sampleRate).toFixed(3)),
        events: rows,
    };
    fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 2) + '\n');

    const readme = [
        '# Tidewater event audio (generated)',
        '',
        `Generated by \`tools/assets/convert_audio_events.mjs\` from \`${REF_REL}/*.ogg\` using the`,
        `catalogue in \`${BANK_REL}\` (43 field recordings, CC0; see reference/public/audio/CREDITS.md).`,
        '',
        `Format: PCM s16le, ${FORMAT.channels} channel, ${FORMAT.sampleRate} Hz — mono point sources for the`,
        'software mixer in osgverse/applications/tidewater_demo/audio.inc, which linear-resamples to',
        '44.1 kHz at load. The 3 ambience beds (surf/wind/gulls) are still 44.1 kHz stereo WAVs made by',
        'tools/assets/convert_audio.mjs and live one directory up.',
        '',
        `- events: ${rows.length}, ${humanBytes(totalBytes)} on disk, ${(totalFrames / FORMAT.sampleRate).toFixed(1)} s of audio`,
        '- loop flags, LUFS and one-shot slice tables are mirrored in audio.inc (EVENTS table) from soundBank.js',
        '- the conversion is byte-deterministic (+bitexact); events/manifest.json records source+output sha256',
        '',
        'Regenerate: `node tools/assets/convert_audio_events.mjs`  |  Verify: `--check`  |  Force: `--force`',
        '',
    ].join('\n');
    fs.writeFileSync(path.join(OUT_DIR, README_NAME), readme);

    console.log(`events converted: ${converted}, up to date: ${skipped}, total ${rows.length}; ` +
        `${humanBytes(totalBytes)} on disk, ${(totalFrames / FORMAT.sampleRate).toFixed(1)} s, ` +
        `${FORMAT.channels} ch ${FORMAT.sampleRate} Hz s16 -> ${OUT_REL}/`);
    const biggest = rows.slice().sort((a, b) => b.bytes - a.bytes).slice(0, 6);
    console.log('largest: ' + biggest.map((r) => `${r.name} ${humanBytes(r.bytes)}`).join(', '));
}

try {
    main();
} catch (e) {
    console.error('convert_audio_events: ' + (e && e.message ? e.message : e));
    process.exit(1);
}
