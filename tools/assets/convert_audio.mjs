#!/usr/bin/env node
// Tidewater audio bootstrap: reference/public/audio -> assets/audio.
//
//   node tools/assets/convert_audio.mjs           # copy 43 ogg + CREDITS.md, transcode 3 beds, write manifest + README
//   node tools/assets/convert_audio.mjs --check   # verify only: no writes; exit 1 on drift/bad WAV
//   node tools/assets/convert_audio.mjs --force   # re-copy and re-transcode everything
//
// Why this script exists
// ----------------------
// The reference ships 43 Ogg Vorbis recordings under public/audio (CC0, see CREDITS.md). The port's
// ambience (osgverse/applications/tidewater_demo/audio.inc) plays three of them through the Windows
// MCI "waveaudio" device, which only accepts PCM WAV. This script copies the reference payload
// verbatim (so the rest of the recordings are available for the M2 event-sound work), transcodes the
// three beds the port currently plays, and records exactly what it did.
//
// Mapping (reference name -> port name in audio.inc):
//   surf_far.ogg -> surf.wav   distant surf roar, loop            (audio.inc layer "surf",  alias twsurf)
//   wind.ogg     -> wind.wav   coastal wind, loop                 (audio.inc layer "wind",  alias twwind)
//   gull.ogg     -> gulls.wav  gull calls (6-call sprite), looped (audio.inc layer "gulls", alias twbird)
//
// The output is 44.1 kHz stereo signed-16-bit PCM (pcm_s16le), with the original duration preserved.
// The reference already trimmed/faded and equal-power crossfaded the loop points, so no additional
// trim/fade/filter is applied here. ffmpeg runs in +bitexact mode, so reruns are byte-identical.
//
// Requirements: Node >= 18 and ffmpeg. Default executable is C:\Program Files\nodejs\ffmpeg.exe
// (override with the FFMPEG env var). ffprobe next to ffmpeg is used for durations when present;
// otherwise the duration is read from ffmpeg's own banner.

import { execFileSync, spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const REF_REL = 'reference/public/audio';
const OUT_REL = 'osgverse/applications/tidewater_demo/assets/audio';
const REF_DIR = path.join(ROOT, REF_REL);
const OUT_DIR = path.join(ROOT, OUT_REL);
const MANIFEST_NAME = 'conversion-manifest.json';
const README_NAME = 'README.md';
const DEFAULT_FFMPEG = 'C:\\Program Files\\nodejs\\ffmpeg.exe';

const FORMAT = { codec: 'pcm_s16le', sampleRate: 44100, channels: 2, bitsPerSample: 16 };
const LAYERS = [
    {
        layer: 'surf',
        alias: 'twsurf',
        source: 'surf_far.ogg',
        target: 'surf.wav',
        baseGain: 0.78,
        role: 'distant surf roar (cliff top) — loop, loudest bed',
    },
    {
        layer: 'wind',
        alias: 'twwind',
        source: 'wind.ogg',
        target: 'wind.wav',
        baseGain: 0.30,
        role: 'coastal wind through bushes — loop, under the surf',
    },
    {
        layer: 'gulls',
        alias: 'twbird',
        source: 'gull.ogg',
        target: 'gulls.wav',
        baseGain: 0.15,
        role: 'gull calls (6-call sprite, looped) — distant gull colony',
    },
];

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

function usage() {
    console.log([
        'Usage: node tools/assets/convert_audio.mjs [options]',
        '',
        'Options:',
        '  --check     verify only; do not write. Exit 1 on missing/drift/bad WAV.',
        '  --force     re-copy every reference file and re-transcode every layer.',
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
        return { version: (out.split(/\r?\n/)[0] || '').trim(), first: out };
    } catch (e) {
        return { version: 'unknown', first: '' };
    }
}

function resolveFfprobe(ffmpeg) {
    const dir = path.dirname(ffmpeg);
    const exe = process.platform === 'win32' ? 'ffprobe.exe' : 'ffprobe';
    const beside = path.join(dir, exe);
    if (fs.existsSync(beside)) return beside;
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
        } catch { /* fall through to the ffmpeg banner */ }
    }
    try {
        const r = spawnSync(ffmpeg, ['-hide_banner', '-i', file], { encoding: 'utf8' });
        const m = /Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)/.exec((r.stderr || '') + (r.stdout || ''));
        if (m) return Number(m[1]) * 3600 + Number(m[2]) * 60 + Number(m[3]);
    } catch { /* ignore */ }
    return null;
}

// Minimal RIFF/WAVE parser, enough to prove MCI will see PCM 16-bit 44.1 kHz stereo.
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
        }
        off = body + size + (size % 2);
    }
    if (!fmt || dataBytes <= 0 || !fmt.byteRate) return null;
    return {
        ...fmt,
        dataBytes,
        fileBytes: buf.length,
        durationSeconds: dataBytes / fmt.byteRate,
    };
}

function wavFormatProblem(w) {
    if (!w) return 'not a readable RIFF/WAVE file';
    if (w.formatTag !== 1) return `format tag ${w.formatTag} (want PCM=1)`;
    if (w.channels !== FORMAT.channels) return `${w.channels} channels (want ${FORMAT.channels})`;
    if (w.sampleRate !== FORMAT.sampleRate) return `${w.sampleRate} Hz (want ${FORMAT.sampleRate})`;
    if (w.bitsPerSample !== FORMAT.bitsPerSample) return `${w.bitsPerSample}-bit (want ${FORMAT.bitsPerSample})`;
    if (w.dataBytes <= 0) return 'empty data chunk';
    return null;
}

function sameFile(a, b) {
    try {
        const sa = fs.statSync(a);
        const sb = fs.statSync(b);
        if (sa.size !== sb.size) return false;
        return sha256File(a) === sha256File(b);
    } catch {
        return false;
    }
}

function buildReadme(manifest) {
    const layerRows = manifest.layers.map((l) => {
        const dur = l.durationSeconds != null ? `${l.durationSeconds.toFixed(2)} s` : '?';
        return `| \`${l.layer}\` | \`${l.target}\` | \`${l.source}\` | ${dur} | ${humanBytes(l.targetBytes)} | ${l.baseGain.toFixed(2)} |`;
    }).join('\n');
    const otherOgg = manifest.copied.files.filter((f) => f.name.endsWith('.ogg') && !manifest.layers.some((l) => l.source === f.name));
    const otherList = otherOgg.map((f) => '`' + f.name + '`').join('、');
    return `# assets/audio — Tidewater 环境声与事件音

本目录由 \`tools/assets/convert_audio.mjs\` 从参考仓库的 \`${REF_REL}/\` 生成（参考项目
[dgreenheck/tidewater](https://github.com/dgreenheck/tidewater) 的 \`public/audio\`）。\`assets/\` 被 \`.gitignore\` 整体忽略，重建命令：

\`\`\`powershell
node tools/assets/convert_audio.mjs          # 复制 43 ogg + CREDITS.md，转码 3 层 wav，写 manifest/README
node tools/assets/convert_audio.mjs --check  # 只校验不写文件；缺文件/哈希漂移/WAV 格式不对时退出码 1
node tools/assets/convert_audio.mjs --force  # 强制重新复制与转码
\`\`\`

依赖：Node（已用 v24 验证）与 ffmpeg（默认 \`C:\\Program Files\\nodejs\\ffmpeg.exe\`，
可用 \`FFMPEG\` 环境变量覆盖；同目录有 \`ffprobe.exe\` 时用来读时长）。本次生成环境：
\`${manifest.ffmpeg.version}\`。

## 来源与许可

全部录音来自 [Freesound](https://freesound.org)，均为 **CC0 1.0**（公有领域贡献）；逐文件
的来源、作者与用途见同目录 \`CREDITS.md\`（参考项目原样复制，未修改）。本脚本不合成任何声音。

## \`audio.inc\` 当前实际播放的三层（Win32 \`waveOut\` 小混音器，PCM s16le 44.1 kHz stereo）

| audio.inc 层 | 播放文件 | 上游源 | 时长 | 大小 | 基准增益 |
|---|---|---|---|---|---|
${layerRows}

- 映射原点：参考 \`src/audio/soundBank.js\` 的 \`surf_far.ogg\`（远岸涛声）、\`wind.ogg\`（海岸风）、
  \`gull.ogg\`（6 声鸥鸣 sprite）；参考的 SoundScape 会对鸥声做变调/多声部，这里按 M0 范围循环播放
  原文件，完整 SoundScape 留待 M2。
- 转码参数：\`-vn -map_metadata -1 -ac 2 -ar 44100 -c:a pcm_s16le -fflags +bitexact -flags:a +bitexact\`。
  44.1 kHz / stereo / signed-16-bit PCM，**时长与原 ogg 一致**（参考已在循环点做过裁剪、淡入淡出与
  等功率交叉淡化，因此这里不再额外裁剪/淡入淡出/滤波）。\`+bitexact\` 保证重复运行字节一致。
- 播放实现：\`audio.inc\` 用 Win32 \`waveOut\`（winmm，已在 CMake 链接）开 4×1024 帧缓冲，混音线程把
  三路 PCM 按每层增益逐采样相加并**无缝循环**（gulls.wav 6.57 s 也按采样点回绕）；每层增益
  仍由 \`update()\` 以 4 Hz 计算（离水高度/水下/2.5 s 淡入），并叠加 master/mute。主音量接口：
  \`tw_audio::setMasterVolume(float)\`、\`setMuted(bool)\`、\`toggleMute()\`、\`isMuted()\`、
  \`setMaster(volume, muted)\`；\`TW_NOAUDIO=1\` 整体静音。无音频设备或 WAV 损坏时不会崩，日志明确
  \`audio: 0/3 layers started (...)\` 并降级静音。
- 为什么不用 MCI：本机 Windows \`waveaudio\` MCI 驱动实测**不支持** \`setaudio ... volume\`
  （MCI 错误 261，UNRECOGNIZED_COMMAND）与 \`play ... repeat\`（错误 259，UNRECOGNIZED_KEYWORD），
  只有 open/play/stop/status 可用；旧实现因此“3/3 started 但无声、不循环、无逐层增益”。探测脚本与
  原始输出见 \`tmp/m0/audio-mci-probe.ps1\` / \`tmp/m0/audio.md\`。MCI 仍支持 PCM WAV，所以同名 ogg
  只作为原样存档与 M2 事件音素材，不被 \`audio.inc\` 直接播放。
- \`gull.ogg\` 是 6 声鸥鸣的切片（6.58 s），由混音器循环它；不是连续环境录音。

## 其余 ${otherOgg.length} 个 ogg

${otherList} 等，作为参考 43 段录音的完整副本保留，
当前构建不播放，供 M2（脚步/水花/引擎/鲸歌/海鸥事件音）使用。清单与逐文件 sha256 见
\`${MANIFEST_NAME}\`。

## 清单字段（${MANIFEST_NAME}）

- \`layers[]\`：源 → 目标、时长、字节数、基准增益、源/目标 sha256、实际执行的 ffmpeg 命令（相对仓库根）。
- \`copied\`：原样复制的文件（43 ogg + \`CREDITS.md\`）、字节数、sha256。
- \`format\` / \`ffmpeg\`：转码参数与 ffmpeg 版本。

> 注意：\`assets/MANIFEST.md\` 的音频段是早期估计（写 14 文件 / 6.5 MiB），与本目录实际内容
> （43 ogg + 3 wav + CREDITS + README + manifest）不一致；以本 README 与
> \`${MANIFEST_NAME}\` 为准。
`;
}

function main() {
    const opts = parseArgs(process.argv.slice(2));
    if (opts.help) { usage(); return 0; }

    if (!fs.existsSync(REF_DIR)) {
        throw new Error(
            `${REF_REL} does not exist. Fetch the reference payload first ` +
            '(e.g. `git submodule update --init reference` or restore reference/public/audio), then rerun.');
    }
    const refFiles = fs.readdirSync(REF_DIR, { withFileTypes: true })
        .filter((d) => d.isFile())
        .map((d) => d.name)
        .sort();
    const oggFiles = refFiles.filter((n) => n.toLowerCase().endsWith('.ogg'));
    if (!refFiles.includes('CREDITS.md')) {
        throw new Error(`${REF_REL}/CREDITS.md is missing; the reference payload looks incomplete.`);
    }
    for (const l of LAYERS) {
        if (!refFiles.includes(l.source)) {
            throw new Error(`${REF_REL}/${l.source} is missing (needed for ${l.target}); the reference payload looks incomplete.`);
        }
    }

    const ffmpeg = resolveFfmpeg();
    const ffprobe = resolveFfprobe(ffmpeg);
    const { version: ffmpegVersionStr } = ffmpegVersion(ffmpeg);
    console.log(`[audio] reference: ${rel(REF_DIR)} (${refFiles.length} files, ${ggFilesText(oggFiles.length)})`);
    console.log(`[audio] target   : ${rel(OUT_DIR)}`);
    console.log(`[audio] ffmpeg   : ${ffmpeg} (${ffmpegVersionStr})${ffprobe ? '  [ffprobe present]' : ''}`);

    if (!opts.check) fs.mkdirSync(OUT_DIR, { recursive: true });

    // ---- 1. copy the reference payload verbatim ------------------------------------------------
    let copied = 0;
    let copySkipped = 0;
    const copiedEntries = [];
    for (const name of refFiles) {
        const src = path.join(REF_DIR, name);
        const dst = path.join(OUT_DIR, name);
        const srcStat = fs.statSync(src);
        if (opts.check) {
            if (!fs.existsSync(dst)) throw new Error(`--check: missing ${rel(dst)} (run without --check)`);
            if (!sameFile(src, dst)) throw new Error(`--check: ${rel(dst)} differs from ${rel(src)}`);
        } else if (opts.force || !sameFile(src, dst)) {
            fs.copyFileSync(src, dst);
            copied++;
            console.log(`[audio] copy   ${name} (${humanBytes(srcStat.size)})`);
        } else {
            copySkipped++;
        }
        copiedEntries.push({ name, bytes: srcStat.size, sha256: sha256File(src) });
    }
    if (!opts.check) {
        console.log(`[audio] copy   ${copied} copied, ${copySkipped} already up to date`);
    }

    // ---- 2. transcode the three MCI beds -------------------------------------------------------
    const oldManifestPath = path.join(OUT_DIR, MANIFEST_NAME);
    let oldManifest = null;
    if (fs.existsSync(oldManifestPath)) {
        try { oldManifest = JSON.parse(fs.readFileSync(oldManifestPath, 'utf8')); } catch { oldManifest = null; }
    }
    const oldBySource = new Map((oldManifest?.layers || []).map((l) => [l.source, l]));

    const layers = [];
    for (const l of LAYERS) {
        const src = path.join(REF_DIR, l.source);
        const dst = path.join(OUT_DIR, l.target);
        const sourceDuration = probeDuration(src, ffmpeg, ffprobe);
        const srcRel = `${REF_REL}/${l.source}`;
        const dstRel = `${OUT_REL}/${l.target}`;
        const cmdArgs = FFMPEG_ARGS(srcRel, dstRel);
        const command = ['ffmpeg', ...cmdArgs].join(' ');
        const sourceSha = sha256File(src);

        const existingWav = inspectWav(dst);
        const existingProblem = wavFormatProblem(existingWav);
        const prev = oldBySource.get(l.source);
        const upToDate = !opts.force
            && existingWav && !existingProblem
            && prev && prev.sourceSha256 === sourceSha
            && prev.targetSha256 === sha256File(dst)
            && (sourceDuration == null || Math.abs(existingWav.durationSeconds - sourceDuration) <= 0.1);

        if (opts.check) {
            if (!existingWav) throw new Error(`--check: ${rel(dst)} is missing (run without --check)`);
            if (existingProblem) throw new Error(`--check: ${rel(dst)}: ${existingProblem}`);
            if (sourceDuration != null && Math.abs(existingWav.durationSeconds - sourceDuration) > 0.1) {
                throw new Error(`--check: ${rel(dst)} duration ${existingWav.durationSeconds.toFixed(3)}s != source ${sourceDuration.toFixed(3)}s`);
            }
            console.log(`[audio] check  ${l.target}: PCM s16le ${existingWav.sampleRate} Hz ${existingWav.channels}ch, ` +
                `${existingWav.durationSeconds.toFixed(3)} s, ${humanBytes(existingWav.fileBytes)}`);
        } else if (upToDate) {
            console.log(`[audio] wav    ${l.target}: up to date (${existingWav.durationSeconds.toFixed(2)} s, ${humanBytes(existingWav.fileBytes)})`);
        } else {
            const tmpRel = `${dstRel}.tmp`;
            const tmpAbs = path.join(ROOT, tmpRel);
            const runArgs = FFMPEG_ARGS(srcRel, tmpRel);   // transcode to a temp name, rename after validation
            console.log(`[audio] wav    ${l.target}: ${l.source} -> ${l.target}`);
            console.log(`[audio]        ffmpeg ${cmdArgs.join(' ')}`);
            try {
                execFileSync(ffmpeg, runArgs, { cwd: ROOT, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
                const wav = inspectWav(tmpAbs);
                const problem = wavFormatProblem(wav);
                if (problem) throw new Error(`ffmpeg produced an unexpected WAV for ${l.target}: ${problem}`);
                if (sourceDuration != null && Math.abs(wav.durationSeconds - sourceDuration) > 0.1) {
                    throw new Error(`duration mismatch for ${l.target}: ${wav.durationSeconds.toFixed(3)}s vs source ${sourceDuration.toFixed(3)}s`);
                }
                fs.renameSync(tmpAbs, dst);
            } catch (e) {
                try { fs.unlinkSync(tmpAbs); } catch { /* ignore */ }
                throw e;
            }
        }

        const wav = inspectWav(dst);
        if (!wav || wavFormatProblem(wav)) {
            throw new Error(`${rel(dst)} failed WAV validation after conversion: ${wavFormatProblem(wav) || 'unreadable'}`);
        }
        if (sourceDuration != null && Math.abs(wav.durationSeconds - sourceDuration) > 0.1) {
            throw new Error(`${rel(dst)} duration ${wav.durationSeconds.toFixed(3)}s != source ${sourceDuration.toFixed(3)}s`);
        }
        layers.push({
            layer: l.layer,
            alias: l.alias,
            source: l.source,
            target: l.target,
            role: l.role,
            baseGain: l.baseGain,
            sourceBytes: fs.statSync(src).size,
            sourceSha256: sourceSha,
            durationSeconds: Number(wav.durationSeconds.toFixed(4)),
            targetBytes: wav.fileBytes,
            targetSha256: sha256File(dst),
            dataBytes: wav.dataBytes,
            format: `${wav.sampleRate} Hz / ${wav.channels} ch / ${wav.bitsPerSample}-bit PCM`,
            ffmpegArgs: cmdArgs,
            command,
        });
    }

    const manifest = {
        generator: 'tools/assets/convert_audio.mjs',
        sourceDir: REF_REL,
        targetDir: OUT_REL,
        format: FORMAT,
        ffmpeg: { executable: ffmpeg, version: ffmpegVersionStr },
        layers,
        copied: {
            count: copiedEntries.length,
            oggCount: oggFiles.length,
            bytes: copiedEntries.reduce((s, f) => s + f.bytes, 0),
            files: copiedEntries,
        },
        note: 'source -> target mapping for audio.inc; copy is verbatim, WAVs are PCM s16le 44.1 kHz stereo with the original duration.',
    };

    if (opts.check) {
        const actual = JSON.stringify(manifest);
        if (!oldManifest) throw new Error(`--check: ${rel(oldManifestPath)} is missing (run without --check)`);
        const expected = JSON.stringify(oldManifest);
        if (actual !== expected) {
            throw new Error(`--check: ${rel(oldManifestPath)} does not match the current files (run without --check to refresh)`);
        }
        const readmeOk = fs.existsSync(path.join(OUT_DIR, README_NAME));
        if (!readmeOk) throw new Error(`--check: ${rel(path.join(OUT_DIR, README_NAME))} is missing (run without --check)`);
        console.log(`[audio] check  manifest matches; README.md present`);
        console.log(`[audio] PASS   ${refFiles.length} reference files, ${layers.length} WAV layers, ` +
            `${humanBytes(layers.reduce((s, l) => s + l.targetBytes, 0))} of WAV`);
        return 0;
    }

    fs.writeFileSync(oldManifestPath, JSON.stringify(manifest, null, 2) + '\n');
    fs.writeFileSync(path.join(OUT_DIR, README_NAME), buildReadme(manifest));

    console.log(`[audio] manifest ${rel(oldManifestPath)}`);
    console.log(`[audio] readme   ${rel(path.join(OUT_DIR, README_NAME))}`);
    console.log(`[audio] DONE  ${refFiles.length} copied files (${humanBytes(manifest.copied.bytes)}), ` +
        `${layers.length} WAV layers (${humanBytes(layers.reduce((s, l) => s + l.targetBytes, 0))}): ` +
        layers.map((l) => `${l.target} ${l.durationSeconds.toFixed(2)}s`).join(', '));
    return 0;
}

function ggFilesText(n) {
    return `${n} ogg + CREDITS.md`;
}

try {
    process.exitCode = main();
} catch (e) {
    console.error(`[audio] ERROR: ${e.message}`);
    process.exitCode = 1;
}
