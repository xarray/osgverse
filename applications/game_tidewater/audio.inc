// Tidewater audio: ambience beds + event sound, one Win32 waveOut software mixer.
//
// M0 shipped three looping beds (surf, wind, gulls) through a mixer thread. M2 N6 adds the reference's
// event sound on top (src/audio/soundBank.js + SoundScape.js): footsteps per surface, water
// entry/exit, swim strokes, the lobster boat's engine/rush/lap/hull slaps, the humpback's song and
// surface events, birds/gulls/terns/crickets/palms, near-shore surf crash/wash/backwash, and the
// underwater muffle. The reference's 43 Ogg recordings are converted by
// tools/assets/convert_audio_events.mjs into mono 16-bit 22.05 kHz WAVs under assets/audio/events/
// (the three beds stay 44.1 kHz stereo WAVs from tools/assets/convert_audio.mjs); the mixer plays the
// events at 44.1 kHz with linear interpolation, so pitch/rate changes are just a fractional read
// step and need no resampler.
//
// Mixer layout (one output pass per 1024-frame buffer, ~23 ms):
//
//   beds       surf / wind / gulls                 (stereo, 44.1 kHz, looped sample-accurately)
//   16 voices  steps, splashes, surf, birds, hull... (mono 22.05 kHz source, random slice, rate/pan)
//   10 loops   boat_engine/rush/lap, whale_song, crickets, palms, birds_dawn, under_reef, pier_lap
//   above bus  beds + above-water events           -> underwater: one-pole LP (520->260 Hz) + duck
//   under bus  whale_song, under_reef, uw_swim, submerge/emerge: no LP (they are already "wet")
//   master     TW_MASTER / TW_MUTE / M key; events are gain-staged here, beds in update()
//
// The reference's per-event target loudness (SoundScape.js MIX) is honoured as relative balance, but
// the port's bed gains are much hotter than the reference's -31 LUFS surf bed, so the event table
// below stores practical linear base gains (0.22..0.90) rather than raw LUFS differences; each base
// is commented with the reference's own MIX figure.
//
// Concurrency: the main thread only allocates/retargets voices under a CRITICAL_SECTION; the mixer
// thread mixes and advances them under the same lock (held for the whole buffer, ~0.5 ms) and never
// blocks on anything else. The three beds keep their original contract (main writes volatile gain,
// mixer reads pcm/pos/ramp only). No new library, no new target: winmm is already linked.
//
// Test hooks (read once in init()):
//   TW_NOAUDIO=1        disable everything (no device opened, no WAV read; APIs are safe no-ops)
//   TW_AUDIOLOG=<abs>   CSV: frame,time,kind,name,voice,active,loops,gain,pan,rate,uw,night,master,
//                       muted,detail -- event/footstep/loop/state/tick/overflow/audio rows
//   TW_MASTER=0.5       initial master volume       TW_MUTE=1   start muted
//   TW_AUDIO_EVENT=...  handled in tidewater_main.cpp's audio trigger block (frame 30, 60, ...)
#ifndef TW_AUDIO_INC
#define TW_AUDIO_INC

// M2 N6: callers included after audio.inc (player.inc, boat.inc, ...) can guard their event calls
// with `#ifdef TW_AUDIO_EVENTS_API`. The macro is defined as soon as this file is included.
#define TW_AUDIO_EVENTS_API 1

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>

namespace tw_audio
{
static const int kSampleRate = 44100;
static const int kChannels = 2;
static const int kBufferFrames = 1024;      // ~23 ms per buffer
static const int kBufferCount = 4;          // ~93 ms ring
static const int kBufferBytes = kBufferFrames * kChannels * (int)sizeof(short);

// Event voice pool. 16 one-shot voices (reference SoundScape categories: steps 3, swim 2, splash 3,
// trans 2, hull 3, gull 2, crash 7, wash 5, back 5, bird 4, tern 2, whale 4) plus 10 persistent loop
// channels (the "beds" of the event world: boat engine/rush/lap, whale song, crickets, palms, dawn
// chorus, reef, pier lapping -- 9 used, one spare).
static const int kVoiceCount = 16;
static const int kLoopCount = 10;

struct Layer
{
    const char* alias;     // legacy MCI alias, kept for the log/probe naming
    const char* file;      // file under assets/audio/ that the mixer plays
    const char* source;    // reference/public/audio/ file it was converted from
    const char* label;     // short name used in the startup log
    float base;            // target gain at the reference distance, 0..1
    float target;
    float current;
    bool  open;            // true only once the WAV is loaded and handed to the mixer
    std::vector<short> pcm; // interleaved stereo frames (mixer reads; set before the thread starts)
    size_t frames;
    size_t pos;            // mixer-thread cursor
    float ramp;            // mixer-thread gain at the end of the previous buffer
    volatile float gain;   // effective output gain written by the main thread via setGain()

    Layer(const char* a, const char* f, const char* s, const char* l, float b)
        : alias(a), file(f), source(s), label(l), base(b), target(b), current(0.0f),
          open(false), pcm(), frames(0), pos(0), ramp(0.0f), gain(0.0f) {}
};

// surf has to be the loudest thing in the mix, wind sits under it, and the gulls are a detail you
// only notice when you stop listening to the water.
static Layer g_layers[3] = {
    Layer("twsurf", "surf.wav",  "surf_far.ogg", "surf",  0.78f),
    Layer("twwind", "wind.wav",  "wind.ogg",     "wind",  0.30f),
    Layer("twbird", "gulls.wav", "gull.ogg",     "gulls", 0.15f),
};

// ================================================================================================
// Event bank: mirrors reference/src/audio/soundBank.js (name, loop, LUFS) and SoundScape.js (MIX
// target loudness, per-surface trims, categories, slices). See tools/assets/convert_audio_events.mjs
// for the ogg -> mono 22.05 kHz WAV conversion and events/manifest.json for the byte-level record.
// ================================================================================================
struct Slice { float start, dur; };

enum
{
    CAT_STEP = 0, CAT_SWIM, CAT_SPLASH, CAT_TRANS, CAT_HULL, CAT_GULL,
    CAT_CRASH, CAT_WASH, CAT_BACK, CAT_BIRD, CAT_TERN, CAT_WHALE, CAT_MISC, CAT_COUNT
};
// SoundScape.LIMITS: max simultaneous one-shots per category (oldest faded out beyond this).
static const int kCatLimit[CAT_COUNT] = { 3, 2, 3, 2, 3, 2, 7, 5, 5, 4, 2, 4, 4 };

static const Slice kSlStepSand[]   = { {0.08f,0.191f},{0.351f,0.3153f},{0.7463f,0.2237f},{1.05f,0.516f},{1.646f,0.436f} };
static const Slice kSlStepWet[]    = { {0.08f,0.171f},{0.331f,0.376f},{0.787f,0.226f},{1.093f,0.246f},{1.419f,0.221f} };
static const Slice kSlStepGrass[]  = { {0.08f,0.304f},{0.464f,0.3553f},{0.8993f,0.284f},{1.2633f,0.254f},{1.5973f,0.2473f} };
static const Slice kSlStepWood[]   = { {0.08f,0.4267f},{0.5867f,0.424f},{1.0907f,0.424f},{1.5947f,0.417f},{2.0917f,0.4326f} };
static const Slice kSlStepRock[]   = { {0.08f,0.504f},{0.664f,0.504f},{1.248f,0.504f},{1.832f,0.504f},{2.416f,0.504f} };
static const Slice kSlStepWater[]  = { {0.08f,0.854f},{1.014f,0.704f},{1.798f,0.624f},{2.502f,0.624f},{3.206f,0.854f} };
static const Slice kSlSplash[]     = { {0.08f,1.604f},{1.764f,2.2067f},{4.0507f,2.2133f},{6.344f,1.906f} };
static const Slice kSlBigSplash[]  = { {0.08f,2.1477f},{2.3077f,1.7777f} };
static const Slice kSlFishSplash[] = { {0.08f,0.464f},{0.624f,0.324f},{1.028f,0.504f},{1.612f,1.204f},{2.896f,1.304f} };
static const Slice kSlPlop[]       = { {0.08f,0.624f},{0.784f,0.264f} };
static const Slice kSlFishFlop[]   = { {0.08f,1.354f},{1.514f,0.304f},{1.898f,0.304f},{2.282f,0.324f} };
static const Slice kSlSwim[]       = { {0.08f,0.754f},{0.914f,0.5547f},{1.5487f,0.604f},{2.2327f,0.804f} };
static const Slice kSlUwSwim[]     = { {0.08f,0.626f},{0.786f,0.836f},{1.702f,0.786f},{2.568f,1.1053f} };
static const Slice kSlSubmerge[]   = { {0.08f,0.804f},{0.964f,0.754f} };
static const Slice kSlEmerge[]     = { {0.08f,0.904f} };
static const Slice kSlHullSlap[]   = { {0.08f,0.554f},{0.714f,0.754f},{1.548f,0.404f},{2.032f,0.5087f},{2.6207f,0.406f} };
static const Slice kSlCrash[]      = { {0.08f,3.254f},{3.414f,2.504f},{5.998f,2.554f},{8.632f,1.304f},{10.016f,2.804f},{12.9f,2.204f},{15.184f,2.7493f} };
static const Slice kSlWash[]       = { {0.08f,1.404f},{1.564f,2.054f},{3.698f,1.504f},{5.282f,1.354f},{6.716f,1.904f},{8.7f,1.154f} };
static const Slice kSlBack[]       = { {0.08f,1.804f},{1.964f,1.904f},{3.948f,3.804f},{7.832f,2.254f},{10.166f,2.394f},{12.64f,2.404f} };
static const Slice kSlGull[]       = { {0.08f,1.001f},{1.161f,1.404f},{2.645f,0.904f},{3.629f,1.114f},{4.823f,1.044f},{5.947f,0.5267f} };
static const Slice kSlTern[]       = { {0.08f,2.1097f},{2.2697f,1.85f},{4.1997f,2.4098f},{6.6894f,1.3657f},{8.1351f,1.02f},{9.2351f,1.99f} };
static const Slice kSlBirdForest[] = { {0.08f,1.47f},{1.63f,1.45f},{3.16f,1.23f},{4.47f,1.59f},{6.14f,1.55f},{7.77f,1.38f},{9.23f,1.16f},{10.47f,1.3f},{11.85f,1.12f},{13.05f,1.45f},{14.58f,1.99f},{16.65f,1.2f},{17.93f,1.06f} };
static const Slice kSlBirdDove[]   = { {0.08f,3.12f},{3.28f,3.18f},{6.54f,3.13f},{9.75f,3.36f},{13.19f,3.31f} };
static const Slice kSlWhaleBlow[]  = { {0.08f,2.0057f},{2.1657f,1.3331f},{3.5789f,1.5137f} };
static const Slice kSlBail[]       = { {0.08f,0.164f},{0.324f,0.174f},{0.578f,0.144f},{0.802f,0.184f} };
static const Slice kSlCoins[]      = { {0.08f,1.604f} };

// base: linear gain at gain=1.0. Reference MIX target (LUFS) in the comment; steps carry their
// per-surface trim already (SoundScape.STEP: wood +2 dB, grass +2 dB, rock +1 dB).
// under: mixed on the un-lowpassed "under" bus (already-wet sounds).
struct EventDef
{
    const char* name;
    const char* file;      // under assets/audio/events/
    float base;
    bool loop;
    bool under;
    unsigned char cat;
    const Slice* slices;
    int sliceCount;
};

static const EventDef g_events[] = {
    // footsteps (MIX.step -56; boosted here so a step reads over the port's hot surf bed)
    { "step_sand",     "step_sand.wav",     0.36f, false, false, CAT_STEP,   kSlStepSand,   5 },
    { "step_wetsand",  "step_wetsand.wav",  0.36f, false, false, CAT_STEP,   kSlStepWet,    5 },
    { "step_grass",    "step_grass.wav",    0.42f, false, false, CAT_STEP,   kSlStepGrass,  5 },
    { "step_wood",     "step_wood.wav",     0.42f, false, false, CAT_STEP,   kSlStepWood,   5 },
    { "step_rock",     "step_rock.wav",     0.38f, false, false, CAT_STEP,   kSlStepRock,   5 },
    { "step_water",    "step_water.wav",    0.36f, false, false, CAT_STEP,   kSlStepWater,  5 },
    // water
    { "splash",        "splash.wav",        0.72f, false, false, CAT_SPLASH, kSlSplash,     4 },  // MIX.splash -30
    { "big_splash",    "big_splash.wav",    0.90f, false, false, CAT_WHALE,  kSlBigSplash,  2 },  // whaleSplash -11
    { "fish_splash",   "fish_splash.wav",   0.36f, false, false, CAT_MISC,   kSlFishSplash, 5 },  // -24
    { "plop",          "plop.wav",          0.32f, false, false, CAT_MISC,   kSlPlop,       2 },  // -30
    { "fish_flop",     "fish_flop.wav",     0.30f, false, false, CAT_MISC,   kSlFishFlop,   4 },  // -32
    { "swim",          "swim.wav",          0.36f, false, false, CAT_SWIM,   kSlSwim,       4 },  // -43
    { "uw_swim",       "uw_swim.wav",       0.36f, false, true,  CAT_SWIM,   kSlUwSwim,     4 },  // -43
    { "submerge",      "submerge.wav",      0.52f, false, true,  CAT_TRANS,  kSlSubmerge,   2 },  // -36
    { "emerge",        "emerge.wav",        0.56f, false, true,  CAT_TRANS,  kSlEmerge,     1 },  // -38
    // boat one-shots
    { "hull_slap",     "hull_slap.wav",     0.60f, false, false, CAT_HULL,   kSlHullSlap,   5 },  // -24 at helm
    // near-shore surf (the beds carry the distant roar; these are the wave-by-wave events)
    { "surf_crash",    "surf_crash.wav",    0.80f, false, false, CAT_CRASH,  kSlCrash,      7 },  // -13
    { "surf_wash",     "surf_wash.wav",     0.62f, false, false, CAT_WASH,   kSlWash,       6 },  // -13.7
    { "surf_backwash", "surf_backwash.wav", 0.56f, false, false, CAT_BACK,   kSlBack,       6 },  // -14.4
    // birds
    { "gull",          "gull.wav",          0.36f, false, false, CAT_GULL,   kSlGull,       6 },  // -21 at 10 m
    { "tern",          "tern.wav",          0.36f, false, false, CAT_TERN,   kSlTern,       6 },  // -25 at 10 m
    { "bird_forest",   "bird_forest.wav",   0.34f, false, false, CAT_BIRD,   kSlBirdForest, 13 }, // -31 at 10 m
    { "bird_dove",     "bird_dove.wav",     0.36f, false, false, CAT_BIRD,   kSlBirdDove,   5 },  // -34 at 10 m
    // whale one-shots
    { "whale_blow",    "whale_blow.wav",    0.80f, false, false, CAT_WHALE,  kSlWhaleBlow,  3 },  // -20 at 10 m
    // UI / extras: bail_click is the reference's short click; "ui" is an alias of it in findEvent()
    { "bail_click",    "bail_click.wav",    0.50f, false, false, CAT_MISC,   kSlBail,       4 },
    { "coins",         "coins.wav",         0.50f, false, false, CAT_MISC,   kSlCoins,      1 },
    // persistent loops (reference loop flags; no slices)
    { "boat_engine",   "boat_engine.wav",   0.55f, true,  false, CAT_MISC,   0, 0 },  // MIX engineIdle -30 / engineRun -22
    { "boat_rush",     "boat_rush.wav",     0.42f, true,  false, CAT_MISC,   0, 0 },  // -27
    { "boat_lap",      "boat_lap.wav",      0.22f, true,  false, CAT_MISC,   0, 0 },  // -34
    { "whale_song",    "whale_song.wav",    0.55f, true,  true,  CAT_MISC,   0, 0 },  // -26 underwater at 30 m
    { "crickets",      "crickets.wav",      0.30f, true,  false, CAT_MISC,   0, 0 },  // -33 inland at night
    { "palms",         "palms.wav",         0.26f, true,  false, CAT_MISC,   0, 0 },  // -39 inland in a gust
    { "birds_dawn",    "birds_dawn.wav",    0.26f, true,  false, CAT_MISC,   0, 0 },  // -35 dawn chorus bed
    { "under_reef",    "under_reef.wav",    0.34f, true,  true,  CAT_MISC,   0, 0 },  // -43 hydrophone reef
    { "pier_lap",      "pier_lap.wav",      0.22f, true,  false, CAT_MISC,   0, 0 },  // -32 at the piles
};
static const int kEventCount = (int)(sizeof(g_events) / sizeof(g_events[0]));

// One loaded recording per event (mono s16, source sample rate; 22.05 kHz for the converted bank).
struct Sample
{
    std::vector<short> pcm;
    int rate;
    size_t frames;
    bool loaded;
    Sample() : pcm(), rate(0), frames(0), loaded(false) {}
};
static Sample g_samples[kEventCount];

// One-shot voice. pos/end/step are in source frames; playedOut/totalOut in output frames (envelope
// and end detection work the same for any source rate / pitch).
struct Voice
{
    int ev;
    bool active;
    bool under;
    double pos, end;
    double step;
    double playedOut, totalOut;
    float rate;
    float gain;
    float ramp;
    float pan;
    float age;
    Voice()
        : ev(-1), active(false), under(false), pos(0), end(0), step(1), playedOut(0), totalOut(0),
          rate(1.0f), gain(0.0f), ramp(0.0f), pan(0.0f), age(0.0f) {}
};

// Persistent loop channel (mixed like a voice but never ends; gain/rate are retargeted by main).
struct LoopVoice
{
    int ev;
    bool used;
    bool forced;     // TW_AUDIO_EVENT forced it: the trigger block must not retarget it
    bool enabled;    // target gain above the mute floor
    bool under;
    float gain, ramp; // target / current gain
    float mult;       // last requested multiplier (main-thread bookkeeping + log dedupe)
    float rate;
    double step;
    double pos;
    LoopVoice() : ev(-1), used(false), forced(false), enabled(false), under(false), gain(0.0f), ramp(0.0f),
                  mult(0.0f), rate(1.0f), step(0.5), pos(0.0) {}
};

static Voice g_voices[kVoiceCount];
static LoopVoice g_loops[kLoopCount];
// Fixed loop-channel indices, resolved from the event names in init().
static int g_slotEngine = -1, g_slotRush = -1, g_slotLap = -1, g_slotWhale = -1;
static int g_slotCrickets = -1, g_slotPalms = -1, g_slotDawn = -1, g_slotReef = -1, g_slotPier = -1;

// ---- state written by the main thread, read by the mixer --------------------------------------
static bool g_started = false;
static bool g_disabled = false;          // TW_NOAUDIO=1
static volatile bool g_muted = false;
static volatile float g_master = 1.0f;
static volatile bool g_uwTarget = false; // mixer: target for the underwater crossfade
static volatile float g_uwDepth = 0.0f;  // mixer: metres below the surface (sets the LP cutoff)
static volatile float g_surfMul = 1.0f, g_windMul = 1.0f, g_gullMul = 1.0f;
static double g_clock = 0.0;
static double g_lastGainSet = -1.0;
static int g_openCount = 0;
static int g_loadedEvents = 0;
static long g_eventBytes = 0;
// log/state bookkeeping
static bool g_underwaterState = false;
static bool g_nightState = false;
static int g_frame = 0;
static double g_simTime = 0.0;
static int g_lastTickFrame = -1;
static int g_playCount = 0, g_stepCount = 0, g_loopStarts = 0, g_stolenCount = 0;
static unsigned int g_rng = 0x9e3779b9u;
static double g_lastStepClock = -1.0e9;

// test hooks
static FILE* g_log = 0;
static int g_logRows = 0;

// waveOut state. The mixer thread is the only reader of Layer::pcm/pos/ramp (and of voice/loop
// runtime state); the main thread is the only writer of Layer::gain and retargets voices/loops under
// g_lock. init() fills pcm before starting the thread, shutdown() joins the thread before releasing
// it, so sample data needs no locking.
static HWAVEOUT g_hwo = 0;
static HANDLE g_hEvent = 0;
static HANDLE g_hThread = 0;
static WAVEHDR g_hdr[kBufferCount];
static short g_buf[kBufferCount][kBufferFrames * kChannels];
static bool g_prepared[kBufferCount] = { false, false, false, false };
static volatile bool g_running = false;
static CRITICAL_SECTION g_lock;
static bool g_lockInit = false;

// mixer-thread filter / crossfade state
static float g_uwMix = 0.0f;
static float g_lpL = 0.0f, g_lpR = 0.0f;

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float smoothf(float a, float b, float x)
{
    const float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
static inline float rnd01()
{
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (float)(g_rng >> 8) * (1.0f / 16777216.0f);
}

static unsigned int le32(const unsigned char* p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}
static unsigned int le16(const unsigned char* p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

// Load a PCM s16le 44.1 kHz stereo WAV into interleaved shorts (the three beds). Only the format
// the conversion script writes is accepted; anything else is reported and the layer stays silent
// rather than being played as noise.
static bool loadWav(const std::string& path, std::vector<short>& pcm, std::string& why)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { why = "file not found"; return false; }
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 44 || size > 200 * 1024 * 1024)
    {
        std::fclose(f);
        why = "unexpected file size";
        return false;
    }
    std::vector<unsigned char> bytes((size_t)size);
    const size_t got = std::fread(&bytes[0], 1, (size_t)size, f);
    std::fclose(f);
    if (got != (size_t)size) { why = "short read"; return false; }
    if (std::memcmp(&bytes[0], "RIFF", 4) != 0 || std::memcmp(&bytes[8], "WAVE", 4) != 0)
    {
        why = "not a RIFF/WAVE file";
        return false;
    }

    bool haveFmt = false;
    unsigned int fmtTag = 0, channels = 0, rate = 0, bits = 0;
    size_t dataOff = 0, dataLen = 0;
    size_t off = 12;
    while (off + 8 <= bytes.size())
    {
        const unsigned char* p = &bytes[off];
        const size_t sz = (size_t)le32(p + 4);
        const size_t body = off + 8;
        if (std::memcmp(p, "fmt ", 4) == 0 && sz >= 16 && body + 16 <= bytes.size())
        {
            fmtTag = le16(&bytes[body]);
            channels = le16(&bytes[body + 2]);
            rate = le32(&bytes[body + 4]);
            bits = le16(&bytes[body + 14]);
            haveFmt = true;
        }
        else if (std::memcmp(p, "data", 4) == 0)
        {
            dataOff = body;
            dataLen = sz < bytes.size() - body ? sz : bytes.size() - body;
            break;
        }
        off = body + sz + (sz & 1);
    }
    if (!haveFmt || dataLen == 0) { why = "missing fmt/data chunk"; return false; }
    if (fmtTag != 1 || channels != (unsigned int)kChannels ||
        rate != (unsigned int)kSampleRate || bits != 16)
    {
        why = "expected PCM s16le 44.1 kHz stereo";
        return false;
    }
    dataLen -= dataLen % (size_t)(kChannels * 2);     // whole frames only
    if (dataLen == 0) { why = "empty data chunk"; return false; }
    pcm.resize(dataLen / 2);
    std::memcpy(&pcm[0], &bytes[dataOff], dataLen);
    return true;
}

// Load a mono s16 PCM WAV (any sample rate in 8..48 kHz) for an event. The mixer reads at the source
// rate and resamples on the fly (fractional step from event rate -> 44.1 kHz * pitch), so nothing is
// resampled at load and the 22.05 kHz bank costs half the RAM of a 44.1 kHz one.
static bool loadEventWav(const std::string& path, Sample& out, long& bytesOut, std::string& why)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { why = "file not found"; return false; }
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 44 || size > 64 * 1024 * 1024)
    {
        std::fclose(f);
        why = "unexpected file size";
        return false;
    }
    std::vector<unsigned char> bytes((size_t)size);
    const size_t got = std::fread(&bytes[0], 1, (size_t)size, f);
    std::fclose(f);
    if (got != (size_t)size) { why = "short read"; return false; }
    if (std::memcmp(&bytes[0], "RIFF", 4) != 0 || std::memcmp(&bytes[8], "WAVE", 4) != 0)
    {
        why = "not a RIFF/WAVE file";
        return false;
    }
    bool haveFmt = false;
    unsigned int fmtTag = 0, channels = 0, rate = 0, bits = 0;
    size_t dataOff = 0, dataLen = 0;
    size_t off = 12;
    while (off + 8 <= bytes.size())
    {
        const unsigned char* p = &bytes[off];
        const size_t sz = (size_t)le32(p + 4);
        const size_t body = off + 8;
        if (std::memcmp(p, "fmt ", 4) == 0 && sz >= 16 && body + 16 <= bytes.size())
        {
            fmtTag = le16(&bytes[body]);
            channels = le16(&bytes[body + 2]);
            rate = le32(&bytes[body + 4]);
            bits = le16(&bytes[body + 14]);
            haveFmt = true;
        }
        else if (std::memcmp(p, "data", 4) == 0)
        {
            dataOff = body;
            dataLen = sz < bytes.size() - body ? sz : bytes.size() - body;
            break;
        }
        off = body + sz + (sz & 1);
    }
    if (!haveFmt || dataLen == 0) { why = "missing fmt/data chunk"; return false; }
    if (fmtTag != 1 || channels != 1 || bits != 16)
    {
        why = "expected mono s16 PCM (run tools/assets/convert_audio_events.mjs)";
        return false;
    }
    if (rate < 8000 || rate > 48000) { why = "unsupported sample rate"; return false; }
    dataLen -= dataLen & 1;
    if (dataLen < 256) { why = "too short"; return false; }
    out.pcm.resize(dataLen / 2);
    std::memcpy(&out.pcm[0], &bytes[dataOff], dataLen);
    out.rate = (int)rate;
    out.frames = dataLen / 2;
    out.loaded = true;
    bytesOut = (long)out.pcm.size() * 2;
    return true;
}

// ================================================================================================
// Logging (TW_AUDIOLOG): one CSV row per event / footstep / loop change / state change / tick.
// Only the main thread writes to g_log (the mixer never logs here), so no lock is needed.
// ================================================================================================
// Active one-shot / loop counts for a CSV row, taken under the voice lock (the mixer can retire a
// voice between frames, so an unlocked read would be a data race).
static void logCounts(int& active, int& loops)
{
    active = 0;
    loops = 0;
    if (!g_lockInit) return;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < kVoiceCount; ++i) if (g_voices[i].active) ++active;
    for (int i = 0; i < kLoopCount; ++i)
        if (g_loops[i].used && (g_loops[i].gain > 0.003f || g_loops[i].ramp > 0.003f)) ++loops;
    LeaveCriticalSection(&g_lock);
}

static void logRow(const char* kind, const char* name, int voice, float gain, float pan, float rate,
                   const char* detail)
{
    if (!g_log) return;
    int active = 0, loops = 0;
    logCounts(active, loops);
    std::fprintf(g_log, "%d,%.3f,%s,%s,%d,%d,%d,%.3f,%.2f,%.3f,%d,%d,%.2f,%d,%s\n",
                 g_frame, g_simTime, kind, name ? name : "", voice,
                 active, loops, gain, pan, rate, g_underwaterState ? 1 : 0, g_nightState ? 1 : 0,
                 (float)g_master, g_muted ? 1 : 0, detail ? detail : "");
    ++g_logRows;
    if ((g_logRows & 31) == 0) std::fflush(g_log);
}

static void logTick()
{
    if (!g_log) return;
    int active = 0, loops = 0;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < kVoiceCount; ++i) if (g_voices[i].active) ++active;
    float lg[kLoopCount];
    for (int i = 0; i < kLoopCount; ++i)
    {
        const LoopVoice& L = g_loops[i];
        lg[i] = (L.used && (L.gain > 0.003f || L.ramp > 0.003f)) ? (L.gain > L.ramp ? L.gain : L.ramp) : 0.0f;
        if (lg[i] > 0.003f) ++loops;
    }
    LeaveCriticalSection(&g_lock);
    auto gv = [&](int slot) { return slot >= 0 ? lg[slot] : 0.0f; };
    char d[512];
    std::snprintf(d, sizeof(d),
                  "bed=%.2f/%.2f/%.2f;engine=%.2f;rush=%.2f;lap=%.2f;whale=%.2f;crickets=%.2f;palms=%.2f;dawn=%.2f;reef=%.2f;pier=%.2f;depth=%.1f",
                  (float)g_layers[0].gain, (float)g_layers[1].gain, (float)g_layers[2].gain,
                  gv(g_slotEngine), gv(g_slotRush), gv(g_slotLap), gv(g_slotWhale),
                  gv(g_slotCrickets), gv(g_slotPalms), gv(g_slotDawn), gv(g_slotReef), gv(g_slotPier),
                  (float)g_uwDepth);
    logRow("tick", "", -1, 0.0f, 0.0f, 1.0f, d);
    if (g_logRows > 0 && (g_logRows & 31) == 0) std::fflush(g_log);
}

static void openLog()
{
    if (g_log) return;
    const char* path = std::getenv("TW_AUDIOLOG");
    if (!path || !path[0]) return;
    g_log = std::fopen(path, "w");
    if (!g_log)
    {
        OSG_NOTICE << "[Tidewater] audio: could not open TW_AUDIOLOG '" << path << "'" << std::endl;
        return;
    }
    std::fprintf(g_log, "frame,time,kind,name,voice,active,loops,gain,pan,rate,uw,night,master,muted,detail\n");
    OSG_NOTICE << "[Tidewater] audio: probe log -> " << path << std::endl;
}

// ================================================================================================
// Mixer
// ================================================================================================
// Mix one 1024-frame buffer: 3 beds + 16 event voices + 10 loop channels, then the underwater
// low-pass/duck on the above-water bus. Called from the mixer thread (and from startPlayback while
// priming, before the thread exists), so it takes g_lock for the event state.
static void fillBuffer(int b)
{
    EnterCriticalSection(&g_lock);
    const float inv = 1.0f / (float)kBufferFrames;
    float from[3], to[3];
    for (int i = 0; i < 3; ++i)
    {
        Layer& L = g_layers[i];
        to[i] = (L.open && L.frames > 0) ? (float)L.gain : 0.0f;
        from[i] = L.ramp;
    }

    // Master: the beds already get g_master baked into their gain by update(); event voices and loops
    // take it here so an M key / volume change is heard on the very next buffer.
    const float emaster = g_muted ? 0.0f : (float)g_master;
    const float uwT = g_uwTarget ? 1.0f : 0.0f;
    const float uwFrom = g_uwMix;
    const float depth = g_uwDepth;
    const float fc = 520.0f - 260.0f * std::min(1.0f, depth / 12.0f);         // 520 Hz at the surface
    const float lpCoef = 1.0f - std::exp(-6.2831853f * fc / (float)kSampleRate);
    const float uwAtt = 0.58f - 0.16f * std::min(1.0f, depth / 12.0f);        // 0.58 .. 0.42
    float lpL = g_lpL, lpR = g_lpR;
    short* out = g_buf[b];
    for (int f = 0; f < kBufferFrames; ++f)
    {
        const float t = ((float)f + 0.5f) * inv;
        float layerL = 0.0f, layerR = 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            Layer& L = g_layers[i];
            if (!L.open || L.frames == 0) continue;
            const float g = from[i] + (to[i] - from[i]) * t;
            const short* s = &L.pcm[L.pos * 2];
            layerL += (float)s[0] * g;
            layerR += (float)s[1] * g;
            if (++L.pos >= L.frames) L.pos = 0;
        }

        float evAboveL = 0.0f, evAboveR = 0.0f, evUnderL = 0.0f, evUnderR = 0.0f;

        // ---- one-shot voices
        for (int v = 0; v < kVoiceCount; ++v)
        {
            Voice& V = g_voices[v];
            if (!V.active) continue;
            const Sample& S = g_samples[V.ev];
            if (!S.loaded || S.frames < 2) { V.active = false; continue; }
            const double p = V.pos;
            const size_t i0 = (size_t)p;
            if (i0 >= S.frames) { V.active = false; continue; }
            const float fr = (float)(p - (double)i0);
            const size_t i1 = (i0 + 1 < S.frames) ? i0 + 1 : i0;
            const float a0 = (float)S.pcm[i0], a1 = (float)S.pcm[i1];
            const float smp = a0 + (a1 - a0) * fr;
            // 4 ms attack / 15 ms release in output frames (click-free starts and slice ends)
            float env = 1.0f;
            if (V.playedOut < 176.0) env = (float)(V.playedOut / 176.0);
            const double remain = V.totalOut - V.playedOut;
            if (remain < 661.0) env = std::min(env, (float)(remain > 0.0 ? remain / 661.0 : 0.0));
            const float g = (V.ramp + (V.gain - V.ramp) * t) * env;
            const float ang = (V.pan + 1.0f) * 0.78539816f;
            const float gl = std::cos(ang) * 1.41421356f;      // centre = 1.0, hard pan = 1.414
            const float gr = std::sin(ang) * 1.41421356f;
            const float a = smp * g * emaster;
            if (V.under) { evUnderL += a * gl; evUnderR += a * gr; }
            else         { evAboveL += a * gl; evAboveR += a * gr; }
            V.pos += V.step;
            V.playedOut += 1.0;
            if (V.playedOut >= V.totalOut || V.pos >= V.end) V.active = false;
        }

        // ---- persistent loops
        for (int l = 0; l < kLoopCount; ++l)
        {
            LoopVoice& L = g_loops[l];
            if (!L.used) continue;
            if (L.gain <= 0.0001f && L.ramp <= 0.0001f) continue;
            const Sample& S = g_samples[L.ev];
            if (!S.loaded || S.frames < 2) continue;
            const float g = (L.ramp + (L.gain - L.ramp) * t) * emaster;
            double p = L.pos;
            if (p >= (double)S.frames) p = 0.0;
            const size_t i0 = (size_t)p;
            const float fr = (float)(p - (double)i0);
            const size_t i1 = (i0 + 1 < S.frames) ? i0 + 1 : i0;
            const float smp = (float)S.pcm[i0] + ((float)S.pcm[i1] - (float)S.pcm[i0]) * fr;
            // loops are un-panned (their sources are ambient; the beds are stereo); pan stays 0
            const float a = smp * g;
            if (L.under) { evUnderL += a; evUnderR += a; }
            else         { evAboveL += a; evAboveR += a; }
            L.pos += L.step;
            if (L.pos >= (double)S.frames) L.pos -= (double)S.frames;
        }

        // ---- underwater: one-pole LP + duck on the above-water bus, crossfaded per buffer
        const float aboveL = layerL + evAboveL;
        const float aboveR = layerR + evAboveR;
        lpL += (aboveL - lpL) * lpCoef;
        lpR += (aboveR - lpR) * lpCoef;
        const float u = uwFrom + (uwT - uwFrom) * t;
        const float l = aboveL * (1.0f - u) + lpL * uwAtt * u + evUnderL;
        const float r = aboveR * (1.0f - u) + lpR * uwAtt * u + evUnderR;

        int il = (int)(l + (l >= 0.0f ? 0.5f : -0.5f));
        int ir = (int)(r + (r >= 0.0f ? 0.5f : -0.5f));
        if (il > 32767) il = 32767; else if (il < -32768) il = -32768;
        if (ir > 32767) ir = 32767; else if (ir < -32768) ir = -32768;
        out[f * 2] = (short)il;
        out[f * 2 + 1] = (short)ir;
    }
    for (int i = 0; i < 3; ++i) g_layers[i].ramp = to[i];
    const float bufSec = (float)kBufferFrames / (float)kSampleRate;
    for (int v = 0; v < kVoiceCount; ++v)
        if (g_voices[v].active) { g_voices[v].ramp = g_voices[v].gain; g_voices[v].age += bufSec; }
    for (int l = 0; l < kLoopCount; ++l)
        if (g_loops[l].used) g_loops[l].ramp = g_loops[l].gain;
    g_uwMix = uwT;
    g_lpL = lpL;
    g_lpR = lpR;
    LeaveCriticalSection(&g_lock);
}

// Audio thread: wait for a buffer to finish (the CALLBACK_EVENT rings the event on WOM_DONE), refill
// every finished buffer and queue it again. A timeout scan makes the loop robust against a lost
// event; with four buffers the ring never runs dry under normal scheduling.
static DWORD WINAPI mixThread(LPVOID)
{
    bool reported = false;
    while (g_running)
    {
        DWORD w = WaitForSingleObject(g_hEvent, 100);
        if (!g_running) break;
        if (w != WAIT_OBJECT_0 && w != WAIT_TIMEOUT) break;
        for (int b = 0; b < kBufferCount && g_running; ++b)
        {
            if (!g_prepared[b]) continue;
            if (!(g_hdr[b].dwFlags & WHDR_DONE)) continue;
            g_hdr[b].dwFlags &= ~WHDR_DONE;
            fillBuffer(b);
            MMRESULT r = waveOutWrite(g_hwo, &g_hdr[b], sizeof(WAVEHDR));
            if (r != MMSYSERR_NOERROR)
            {
                if (!reported)
                {
                    char msg[160] = { 0 };
                    waveOutGetErrorTextA(r, msg, sizeof(msg) - 1);
                    OSG_NOTICE << "[Tidewater] audio: waveOutWrite failed: "
                               << (msg[0] ? msg : "unknown error") << " (code "
                               << (unsigned long)r << ")" << std::endl;
                    reported = true;
                }
                g_running = false;
                break;
            }
        }
    }
    return 0;
}

// Milliseconds the output device has consumed since waveOutOpen(); logged at shutdown as evidence
// that the mixer was really feeding the device (not just "started" in the log).
static double playedSeconds()
{
    if (!g_hwo) return 0.0;
    MMTIME tm;
    std::memset(&tm, 0, sizeof(tm));
    tm.wType = TIME_MS;
    if (waveOutGetPosition(g_hwo, &tm, sizeof(tm)) != MMSYSERR_NOERROR) return 0.0;
    if (tm.wType == TIME_MS) return (double)tm.u.ms * 0.001;
    if (tm.wType == TIME_SAMPLES) return (double)tm.u.sample / (double)kSampleRate;
    if (tm.wType == TIME_BYTES) return (double)tm.u.cb / (double)(kSampleRate * kChannels * 2);
    return 0.0;
}

static void stopPlayback()
{
    g_running = false;
    if (g_hEvent) SetEvent(g_hEvent);
    if (g_hThread)
    {
        WaitForSingleObject(g_hThread, 2000);
        CloseHandle(g_hThread);
        g_hThread = 0;
    }
    if (g_hwo)
    {
        waveOutReset(g_hwo);
        for (int b = 0; b < kBufferCount; ++b)
        {
            if (!g_prepared[b]) continue;
            waveOutUnprepareHeader(g_hwo, &g_hdr[b], sizeof(WAVEHDR));
            g_prepared[b] = false;
        }
        waveOutClose(g_hwo);
        g_hwo = 0;
    }
    if (g_hEvent) { CloseHandle(g_hEvent); g_hEvent = 0; }
}

static bool startPlayback()
{
    WAVEFORMATEX wfx;
    std::memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = (WORD)kChannels;
    wfx.nSamplesPerSec = (DWORD)kSampleRate;
    wfx.nAvgBytesPerSec = (DWORD)(kSampleRate * kChannels * 2);
    wfx.nBlockAlign = (WORD)(kChannels * 2);
    wfx.wBitsPerSample = 16;

    for (int b = 0; b < kBufferCount; ++b)
    {
        std::memset(&g_hdr[b], 0, sizeof(WAVEHDR));
        g_hdr[b].lpData = (LPSTR)g_buf[b];
        g_hdr[b].dwBufferLength = (DWORD)kBufferBytes;
        g_prepared[b] = false;
    }

    g_hEvent = CreateEventA(0, FALSE, FALSE, 0);
    if (!g_hEvent)
    {
        OSG_NOTICE << "[Tidewater] audio: CreateEvent failed; cannot start the mixer" << std::endl;
        return false;
    }
    MMRESULT r = waveOutOpen(&g_hwo, WAVE_MAPPER, &wfx, (DWORD_PTR)g_hEvent, 0, CALLBACK_EVENT);
    if (r != MMSYSERR_NOERROR)
    {
        char msg[160] = { 0 };
        waveOutGetErrorTextA(r, msg, sizeof(msg) - 1);
        OSG_NOTICE << "[Tidewater] audio: waveOut open failed (no output device?): "
                   << (msg[0] ? msg : "unknown error") << " (code " << (unsigned long)r
                   << ")" << std::endl;
        stopPlayback();
        return false;
    }

    for (int b = 0; b < kBufferCount; ++b)
    {
        r = waveOutPrepareHeader(g_hwo, &g_hdr[b], sizeof(WAVEHDR));
        if (r != MMSYSERR_NOERROR)
        {
            char msg[160] = { 0 };
            waveOutGetErrorTextA(r, msg, sizeof(msg) - 1);
            OSG_NOTICE << "[Tidewater] audio: waveOutPrepareHeader failed: "
                       << (msg[0] ? msg : "unknown error") << " (code " << (unsigned long)r
                       << ")" << std::endl;
            stopPlayback();
            return false;
        }
        g_prepared[b] = true;
    }

    // Prime the ring, then let the thread keep it topped up.
    for (int b = 0; b < kBufferCount; ++b)
    {
        fillBuffer(b);
        r = waveOutWrite(g_hwo, &g_hdr[b], sizeof(WAVEHDR));
        if (r != MMSYSERR_NOERROR)
        {
            char msg[160] = { 0 };
            waveOutGetErrorTextA(r, msg, sizeof(msg) - 1);
            OSG_NOTICE << "[Tidewater] audio: waveOutWrite failed while priming: "
                       << (msg[0] ? msg : "unknown error") << " (code " << (unsigned long)r
                       << ")" << std::endl;
            stopPlayback();
            return false;
        }
    }
    g_running = true;
    g_hThread = CreateThread(0, 0, mixThread, 0, 0, 0);
    if (!g_hThread)
    {
        OSG_NOTICE << "[Tidewater] audio: CreateThread failed; cannot start the mixer" << std::endl;
        stopPlayback();
        return false;
    }
    return true;
}

// Effective per-layer gain, written by update() at 4 Hz. The mixer thread ramps to it over the next
// buffer.
static bool setGain(int i, float g)
{
    g_layers[i].gain = std::max(0.0f, std::min(1.0f, g));
    return true;
}

// Master bus: applied on top of the per-layer distance mix at output time, so it takes effect on the
// next update without waiting for the per-layer smoothing. Event voices/loops read it every buffer.
// Callers should be prepared for the audio being disabled (TW_NOAUDIO=1).
inline void setMasterVolume(float volume)
{
    g_master = std::max(0.0f, std::min(1.0f, volume));
    g_lastGainSet = -1.0e9;    // force the next update to push the new master through
}
inline float masterVolume() { return g_master; }
inline void setMuted(bool muted)
{
    g_muted = muted;
    g_lastGainSet = -1.0e9;
}
inline bool isMuted() { return g_muted; }
inline bool toggleMute()
{
    g_muted = !g_muted;
    g_lastGainSet = -1.0e9;
    return g_muted;
}
inline void setMaster(float volume, bool muted)
{
    setMasterVolume(volume);
    setMuted(muted);
}

// ================================================================================================
// Event API
// ================================================================================================
static int findEvent(const char* name)
{
    if (!name || !name[0]) return -1;
    // friendly aliases: "ui" is the short click; "engine_start"/"engine_stop" are handled by
    // playEvent/stopEvent through the boat_engine loop.
    if (std::strcmp(name, "ui") == 0 || std::strcmp(name, "click") == 0) name = "bail_click";
    else if (std::strcmp(name, "engine_start") == 0 || std::strcmp(name, "engine_stop") == 0)
        name = "boat_engine";
    for (int i = 0; i < kEventCount; ++i)
        if (std::strcmp(g_events[i].name, name) == 0) return i;
    return -1;
}

static int findLoopSlot(int ev)
{
    for (int l = 0; l < kLoopCount; ++l)
        if (g_loops[l].used && g_loops[l].ev == ev) return l;
    return -1;
}

static int activeVoiceCountLocked()
{
    int n = 0;
    for (int i = 0; i < kVoiceCount; ++i) if (g_voices[i].active) ++n;
    return n;
}

static void logSuppressed(const char* name, const char* why)
{
    if (!g_log) return;
    char d[96];
    std::snprintf(d, sizeof(d), "suppressed;%s", why ? why : "audio off");
    logRow("event", name, -1, 0.0f, 0.0f, 1.0f, d);
}

// Allocate a one-shot voice for event `ev`, stealing the oldest voice of the same category past the
// reference category limit (or the oldest voice overall when the pool is full). Caller holds no lock.
static int startOneShot(int ev, float gain, float pan, float pitch, const char* kind, const char* extra)
{
    if (!g_started) return -1;
    const EventDef& E = g_events[ev];
    const Sample& S = g_samples[ev];
    if (!S.loaded || S.frames < 64) return -1;

    EnterCriticalSection(&g_lock);
    int sameCat = 0, oldestSame = -1, oldestAny = -1;
    float oldestSameAge = -1.0f, oldestAnyAge = -1.0f;
    for (int v = 0; v < kVoiceCount; ++v)
    {
        const Voice& V = g_voices[v];
        if (!V.active) continue;
        if (V.ev >= 0 && g_events[V.ev].cat == E.cat)
        {
            ++sameCat;
            if (V.age > oldestSameAge) { oldestSameAge = V.age; oldestSame = v; }
        }
        if (V.age > oldestAnyAge) { oldestAnyAge = V.age; oldestAny = v; }
    }
    int slot = -1, stolen = -1;
    for (int v = 0; v < kVoiceCount; ++v)
        if (!g_voices[v].active) { slot = v; break; }
    if (slot >= 0 && sameCat >= kCatLimit[E.cat] && oldestSame >= 0)
    {
        slot = oldestSame; stolen = oldestSame;          // category cap: fade out the oldest of this kind
    }
    else if (slot < 0)
    {
        slot = oldestAny; stolen = oldestAny;            // pool full: steal the oldest voice overall
    }
    if (slot < 0) { LeaveCriticalSection(&g_lock); return -1; }
    // Remember what was stolen before the slot is overwritten (the overflow row names the victim).
    const char* stolenName = (stolen >= 0 && g_voices[stolen].ev >= 0) ? g_events[g_voices[stolen].ev].name : "";

    // Random slice from the reference's soundBank table (pos/end in source frames at S.rate).
    double pos = 0.0, end = (double)S.frames;
    if (E.sliceCount > 0 && E.slices)
    {
        int idx = (int)(rnd01() * (float)E.sliceCount);
        if (idx >= E.sliceCount) idx = E.sliceCount - 1;
        pos = (double)E.slices[idx].start * (double)S.rate;
        end = (double)(E.slices[idx].start + E.slices[idx].dur) * (double)S.rate;
        if (end > (double)S.frames) end = (double)S.frames;
        if (end - pos < 512.0) { pos = 0.0; end = (double)S.frames; }
    }
    Voice& V = g_voices[slot];
    V.ev = ev;
    V.active = true;
    V.under = E.under;
    V.pos = pos;
    V.end = end;
    V.rate = pitch;
    V.step = (double)S.rate / (double)kSampleRate * (double)pitch;
    if (V.step < 0.05) V.step = 0.05;
    V.gain = E.base * gain;
    V.ramp = 0.0f;
    V.pan = clampf(pan, -1.0f, 1.0f);
    V.age = 0.0f;
    V.playedOut = 0.0;
    V.totalOut = (end - pos) / V.step;
    if (V.totalOut < 128.0) V.totalOut = 128.0;
    const int active = activeVoiceCountLocked();
    LeaveCriticalSection(&g_lock);

    ++g_playCount;
    if (kind && std::strcmp(kind, "footstep") == 0) ++g_stepCount;
    char d[160];
    if (extra && extra[0])
        std::snprintf(d, sizeof(d), "%s;dur=%.2f", extra, (double)(end - pos) / (double)S.rate);
    else
        std::snprintf(d, sizeof(d), "dur=%.2f", (double)(end - pos) / (double)S.rate);
    if (stolen >= 0)
    {
        ++g_stolenCount;
        char sd[200];
        std::snprintf(sd, sizeof(sd), "%s;stole=%s", d, stolenName[0] ? stolenName : "?");
        logRow("overflow", E.name, slot, V.gain, V.pan, V.rate, sd);
    }
    logRow(kind ? kind : "event", E.name, slot, V.gain, V.pan, V.rate, d);
    OSG_NOTICE << "[Tidewater] audio: " << (kind ? kind : "event") << " " << E.name << " (voice "
               << slot << ", active " << active << "/" << kVoiceCount << ", gain "
               << V.gain << ", rate " << V.rate << ")" << std::endl;
    return slot;
}

// Set a loop channel's multiplier/rate. mult < 0 keeps the current multiplier; rate <= 0 keeps the
// current rate. Forced channels (TW_AUDIO_EVENT) are left alone so a forced test event is not
// overwritten by the trigger block on the next frame. Logs only material changes.
static void setLoop(int slot, float mult, float rate)
{
    if (slot < 0 || slot >= kLoopCount) return;
    LoopVoice& L = g_loops[slot];
    if (!L.used) return;
    if (!g_started) return;                 // disabled / no device: nothing to retarget
    if (L.forced && mult >= 0.0f) return;   // a forced event owns this channel
    const float m = mult >= 0.0f ? mult : L.mult;
    const float r = rate > 0.0f ? rate : L.rate;
    const float target = g_events[L.ev].base * std::max(0.0f, m);
    const bool wasOn = L.enabled;
    const float oldMult = L.mult;
    EnterCriticalSection(&g_lock);
    L.mult = m;
    L.gain = target;
    L.enabled = target > 0.0005f;
    L.rate = r;
    L.step = (double)g_samples[L.ev].rate / (double)kSampleRate * (double)r;
    LeaveCriticalSection(&g_lock);

    const bool nowOn = target > 0.0005f;
    if (nowOn != wasOn || std::fabs(m - oldMult) > 0.10f)
    {
        char d[128];
        std::snprintf(d, sizeof(d), "mult=%.2f;rate=%.2f;%s", m, r, nowOn ? "on" : "off");
        logRow("loop", g_events[L.ev].name, slot, target, 0.0f, r, d);
        if (nowOn != wasOn)
        {
            OSG_NOTICE << "[Tidewater] audio: loop " << g_events[L.ev].name
                       << (nowOn ? " on" : " off") << " (gain " << target << ", rate " << r
                       << ")" << std::endl;
        }
    }
}

// Start (or retarget) a one-shot or loop event by name. gain multiplies the event's base gain
// (1.0 = the table's reference balance). Returns true when a sample was actually started.
// For a loop event this starts the loop and marks it forced (the trigger block leaves it alone
// until stopEvent()); for a one-shot it allocates a voice from the 16-voice pool.
inline bool playEventPan(const char* name, float gain, float pan)
{
    const int ev = findEvent(name);
    if (ev < 0)
    {
        OSG_NOTICE << "[Tidewater] audio: unknown event '" << (name ? name : "") << "'" << std::endl;
        return false;
    }
    const EventDef& E = g_events[ev];
    if (!g_started)
    {
        logSuppressed(E.name, g_disabled ? "TW_NOAUDIO=1" : "audio not started");
        return false;
    }
    if (E.loop)
    {
        const int slot = findLoopSlot(ev);
        if (slot < 0 || !g_samples[ev].loaded) { logSuppressed(E.name, "loop sample missing"); return false; }
        EnterCriticalSection(&g_lock);
        LoopVoice& L = g_loops[slot];
        L.enabled = true;
        L.forced = true;
        L.mult = gain;
        L.gain = E.base * gain;
        L.rate = 1.0f;
        L.step = (double)g_samples[ev].rate / (double)kSampleRate;
        LeaveCriticalSection(&g_lock);
        ++g_loopStarts;
        logRow("loop", E.name, slot, L.gain, 0.0f, 1.0f, "start;forced");
        OSG_NOTICE << "[Tidewater] audio: loop " << E.name << " forced on (gain " << L.gain << ")"
                   << std::endl;
        return true;
    }
    return startOneShot(ev, gain, pan, 1.0f, "event", 0) >= 0;
}

inline bool playEvent(const char* name, float gain)
{
    return playEventPan(name, gain, 0.0f);
}

// Stop an event: for a loop, switch the channel off and release the forced flag; for a one-shot,
// cut any voices currently playing that event.
inline bool stopEvent(const char* name)
{
    const int ev = findEvent(name);
    if (ev < 0) return false;
    if (g_events[ev].loop)
    {
        const int slot = findLoopSlot(ev);
        if (slot < 0) return false;
        EnterCriticalSection(&g_lock);
        LoopVoice& L = g_loops[slot];
        L.forced = false;
        L.enabled = false;
        L.mult = 0.0f;
        L.gain = 0.0f;
        LeaveCriticalSection(&g_lock);
        if (g_started) logRow("loop", g_events[ev].name, slot, 0.0f, 0.0f, L.rate, "stop");
        return true;
    }
    EnterCriticalSection(&g_lock);
    for (int v = 0; v < kVoiceCount; ++v)
        if (g_voices[v].active && g_voices[v].ev == ev) g_voices[v].active = false;
    LeaveCriticalSection(&g_lock);
    return true;
}

// Public loop helpers (multiplier on the event's base gain; 1.0 = table balance).
inline bool setLoopGain(const char* name, float gain)
{
    const int ev = findEvent(name);
    if (ev < 0 || !g_events[ev].loop) return false;
    const int slot = findLoopSlot(ev);
    if (slot < 0) return false;
    setLoop(slot, gain, 0.0f);
    return true;
}
inline bool setLoopRate(const char* name, float rate)
{
    const int ev = findEvent(name);
    if (ev < 0 || !g_events[ev].loop) return false;
    const int slot = findLoopSlot(ev);
    if (slot < 0) return false;
    setLoop(slot, -1.0f, rate);
    return true;
}

// Footstep: surface 0 sand, 1 wetsand, 2 grass, 3 wood, 4 rock, 5 water (the reference's STEP table
// trims are already in the event base gains). Random slice, +-6% pitch, +-3 dB gain, slight pan
// jitter. A ~0.11 s debounce makes a double caller (player.inc + fallback) harmless and keeps a
// single step from firing twice in one frame.
inline void footstep(int surface)
{
    static const char* kNames[6] = { "step_sand", "step_wetsand", "step_grass", "step_wood", "step_rock", "step_water" };
    static const char* kSurf[6] = { "sand", "wetsand", "grass", "wood", "rock", "water" };
    if (surface < 0 || surface > 5) surface = 0;
    const double t = g_clock;
    if (t - g_lastStepClock < 0.11) return;
    g_lastStepClock = t;
    if (!g_started)
    {
        logSuppressed(kNames[surface], g_disabled ? "TW_NOAUDIO=1" : "audio not started");
        return;
    }
    const int ev = findEvent(kNames[surface]);
    if (ev < 0) return;
    const float gain = 0.90f + 0.20f * rnd01();
    const float pitch = 0.94f + 0.12f * rnd01();
    const float pan = (rnd01() - 0.5f) * 0.24f;
    char extra[64];
    std::snprintf(extra, sizeof(extra), "surface=%s", kSurf[surface]);
    startOneShot(ev, gain, pan, pitch, "footstep", extra);
}

// Listener / environment state (called from the main audio trigger block every frame).
inline void setUnderwater(bool underwater)
{
    g_uwTarget = underwater;
    if (underwater == g_underwaterState) return;
    g_underwaterState = underwater;
    if (g_started)
    {
        logRow("state", "underwater", -1, 0.0f, 0.0f, 1.0f, underwater ? "on" : "off");
        OSG_NOTICE << "[Tidewater] audio: underwater " << (underwater ? "on" : "off") << std::endl;
    }
}
inline bool isUnderwater() { return g_underwaterState; }

inline void setNight(bool night)
{
    if (night == g_nightState) return;
    g_nightState = night;
    if (g_started)
    {
        logRow("state", "night", -1, 0.0f, 0.0f, 1.0f, night ? "on" : "off");
        OSG_NOTICE << "[Tidewater] audio: night " << (night ? "on" : "off") << std::endl;
    }
}
inline bool isNight() { return g_nightState; }

// Beds' environmental multipliers (wind speed, surf intensity, gull activity); 1 = the M0 mix.
inline void setSurface(float surf, float wind, float gulls)
{
    g_surfMul = clampf(surf, 0.0f, 2.0f);
    g_windMul = clampf(wind, 0.0f, 2.0f);
    g_gullMul = clampf(gulls, 0.0f, 2.0f);
}

// Boat: engine pitch/gain from rpm, rush from speed, lapping at rest -- all scaled by `proximity`
// (1 at the helm, 0 beyond ~75 m). The engine loop is silent at rpm 0 (the boat is moored/coasting).
inline void setBoat(float rpm, float throttle, float speed, float proximity)
{
    rpm = clampf(rpm, 0.0f, 1.0f);
    proximity = clampf(proximity, 0.0f, 1.0f);
    speed = std::max(0.0f, speed);
    (void)throttle;
    const float engineOn = clampf(rpm / 0.15f, 0.0f, 1.0f);   // idle = 0.15 rpm; anything below is off
    const float eng = proximity * engineOn * (0.45f + 0.55f * rpm);
    const float engRate = 0.78f + 0.90f * rpm;
    setLoop(g_slotEngine, eng, engRate);
    const float rush = proximity * smoothf(0.4f, 9.0f, speed);
    setLoop(g_slotRush, rush, 0.85f + 0.02f * std::min(speed, 12.0f));
    const float lap = proximity * (1.0f - smoothf(1.5f, 5.0f, speed)) * 0.8f;
    setLoop(g_slotLap, lap, 1.0f);
}
inline void setBoatEngine(float rpm, float throttle, float proximity = 1.0f)
{
    setBoat(rpm, throttle, 0.0f, proximity);
}

// Humpback song: audible within 100 m (faded over the last 30 m), strong underwater and faint/dull
// from above (SoundScape songOut: dB(-20) above); while the whale is on the surface it sings at
// ~12% (the reference's 0.1 "surface" factor).
inline void setWhale(float distance, bool underwater, bool cruising = true)
{
    const float d = std::max(0.0f, distance);
    const float audible = 1.0f - smoothf(70.0f, 100.0f, d);
    const float sing = cruising ? 1.0f : 0.12f;
    const float bus = underwater ? 1.0f : 0.16f;
    setLoop(g_slotWhale, audible * sing * bus, 1.0f);
}

// Underwater reef bed + pier lapping helpers for the trigger block.
inline void setReef(float gain) { setLoop(g_slotReef, gain, 0.0f); }
inline void setPierLap(float gain) { setLoop(g_slotPier, gain, 0.0f); }
inline void setAmbientLoop(const char* name, float gain) { setLoopGain(name, gain); }

// Test/trace hook: main tells the audio clock which rendering frame this is, so CSV rows carry the
// frame number the rest of the M2 evidence (playlog, whale/boat logs) uses.
inline void setFrame(int frame, double simTime)
{
    g_frame = frame;
    g_simTime = simTime;
}

// Forward decls used by the trigger block's footer (defined below init/update).
static std::string layerList();

// ================================================================================================
// init / update / shutdown
// ================================================================================================
static void init(const std::string& dir)
{
    // TW_NOAUDIO=1 disables audio entirely (kept inside audio.inc so no main/tunables edit is
    // needed). The CSV log (if requested) still opens so suppressed trigger attempts are visible.
    const char* noAudio = std::getenv("TW_NOAUDIO");
    const bool disabled = noAudio && noAudio[0] && std::string(noAudio) != "0";
    openLog();
    if (!g_lockInit) { InitializeCriticalSection(&g_lock); g_lockInit = true; }
    g_clock = 0.0;
    g_lastGainSet = -1.0;
    g_lastStepClock = -1.0e9;
    g_playCount = g_stepCount = g_loopStarts = g_stolenCount = 0;
    g_frame = 0;
    g_simTime = 0.0;
    g_lastTickFrame = -1;
    g_rng = 0x9e3779b9u;
    g_underwaterState = false;
    g_nightState = false;

    g_disabled = disabled;
    if (disabled)
    {
        g_started = false;
        g_openCount = 0;
        g_loadedEvents = 0;
        OSG_NOTICE << "[Tidewater] audio: disabled by TW_NOAUDIO (0/3 layers started, events not loaded)"
                   << std::endl;
        if (g_log) logRow("audio", "disabled", -1, 0.0f, 0.0f, 1.0f, "TW_NOAUDIO=1");
        return;
    }

    stopPlayback();               // clean up if init() is ever called twice
    g_started = false;
    g_openCount = 0;
    g_loadedEvents = 0;
    g_eventBytes = 0;
    for (int i = 0; i < 3; ++i)
    {
        Layer& L = g_layers[i];
        L.open = false;
        L.target = L.base;
        L.current = 0.0f;
        L.ramp = 0.0f;
        L.gain = 0.0f;
        L.pos = 0;
        L.frames = 0;
        L.pcm.clear();
    }
    for (int v = 0; v < kVoiceCount; ++v) g_voices[v] = Voice();
    for (int l = 0; l < kLoopCount; ++l) g_loops[l] = LoopVoice();
    for (int e = 0; e < kEventCount; ++e) g_samples[e] = Sample();
    g_slotEngine = g_slotRush = g_slotLap = g_slotWhale = -1;
    g_slotCrickets = g_slotPalms = g_slotDawn = g_slotReef = g_slotPier = -1;
    g_uwTarget = false;
    g_uwDepth = 0.0f;
    g_uwMix = 0.0f;
    g_lpL = g_lpR = 0.0f;
    g_surfMul = g_windMul = g_gullMul = 1.0f;

    // TW_MASTER / TW_MUTE seed the master bus (the M key and the panel's Sound tab then drive the
    // same setMasterVolume/setMuted API).
    g_master = 1.0f;
    g_muted = false;
    if (const char* m = std::getenv("TW_MASTER"))
    {
        const float v = (float)std::atof(m);
        if (v >= 0.0f) g_master = clampf(v, 0.0f, 1.0f);
    }
    if (const char* mu = std::getenv("TW_MUTE"))
        if (mu[0] && std::string(mu) != "0") g_muted = true;

    OSG_NOTICE << "[Tidewater] audio: backend Win32 waveOut mixer (" << kChannels << " ch, "
               << kSampleRate << " Hz, s16, " << kBufferCount << " x " << kBufferFrames
               << " frames); MCI waveaudio has no per-stream volume or repeat on this driver"
               << std::endl;

    for (int i = 0; i < 3; ++i)
    {
        Layer& L = g_layers[i];
        const std::string path = dir + L.file;
        std::string why;
        std::vector<short> pcm;
        if (!loadWav(path, pcm, why))
        {
            if (why == "file not found")
                OSG_NOTICE << "[Tidewater] audio: layer " << L.label
                           << " unavailable: file not found (" << path
                           << "); run tools/assets/convert_audio.mjs" << std::endl;
            else
                OSG_NOTICE << "[Tidewater] audio: layer " << L.label << " unavailable: " << why
                           << " (" << path << ")" << std::endl;
            continue;
        }
        L.pcm.swap(pcm);
        L.frames = L.pcm.size() / 2;
        L.pos = 0;
        L.open = true;
        ++g_openCount;
        char dur[32] = { 0 };
        std::snprintf(dur, sizeof(dur), "%.2f", (double)L.frames / (double)kSampleRate);
        OSG_NOTICE << "[Tidewater] audio: layer " << L.label << " loaded (" << L.file << " <- "
                   << L.source << ", " << dur << " s)" << std::endl;
    }

    // ---- event bank (mono 22.05 kHz WAVs under events/, converted by convert_audio_events.mjs)
    const std::string evDir = dir + "events/";
    {
        int missing = 0;
        for (int e = 0; e < kEventCount; ++e)
        {
            const EventDef& E = g_events[e];
            const std::string path = evDir + E.file;
            std::string why;
            long bytes = 0;
            if (!loadEventWav(path, g_samples[e], bytes, why))
            {
                ++missing;
                if (missing <= 4 || why != "file not found")
                {
                    OSG_NOTICE << "[Tidewater] audio: event " << E.name << " unavailable: " << why
                               << " (" << (why == "file not found" ? "run tools/assets/convert_audio_events.mjs; " : "")
                               << path << ")" << std::endl;
                }
                continue;
            }
            g_eventBytes += bytes;
            ++g_loadedEvents;
        }
        char mb[32] = { 0 };
        std::snprintf(mb, sizeof(mb), "%.2f", (double)g_eventBytes / (1024.0 * 1024.0));
        OSG_NOTICE << "[Tidewater] audio: event bank: " << g_loadedEvents << "/" << kEventCount
                   << " events loaded, " << mb << " MB WAV (mono 22.05 kHz -> 44.1 kHz mixer), "
                   << "slices + loop flags mirrored from reference soundBank.js" << std::endl;
    }

    // Resolve the persistent loop channels.
    struct LoopInit { const char* name; int* slot; };
    LoopInit li[9] = {
        { "boat_engine", &g_slotEngine }, { "boat_rush", &g_slotRush }, { "boat_lap", &g_slotLap },
        { "whale_song", &g_slotWhale },   { "crickets", &g_slotCrickets }, { "palms", &g_slotPalms },
        { "birds_dawn", &g_slotDawn },    { "under_reef", &g_slotReef },  { "pier_lap", &g_slotPier },
    };
    int nLoops = 0;
    for (int i = 0; i < 9; ++i)
    {
        const int ev = findEvent(li[i].name);
        if (ev < 0 || !g_events[ev].loop || !g_samples[ev].loaded) continue;
        LoopVoice& L = g_loops[nLoops];
        L = LoopVoice();
        L.ev = ev;
        L.used = true;
        L.under = g_events[ev].under;
        L.rate = 1.0f;
        L.step = (double)g_samples[ev].rate / (double)kSampleRate;
        L.pos = 0.0;
        *li[i].slot = nLoops;
        ++nLoops;
    }
    OSG_NOTICE << "[Tidewater] audio: voice pool " << kVoiceCount << ", events loaded "
               << g_loadedEvents << "/" << kEventCount << " (" << nLoops
               << " loop channels, " << (kVoiceCount - 0) << " one-shot voices)" << std::endl;

    if (g_openCount == 0 && g_loadedEvents == 0)
    {
        OSG_NOTICE << "[Tidewater] audio: 0/3 layers started (none)" << std::endl;
        return;
    }

    // Only a mixer that actually opened the output device and queued the buffers counts as started.
    if (!startPlayback())
    {
        for (int i = 0; i < 3; ++i) g_layers[i].open = false;
        g_openCount = 0;
        OSG_NOTICE << "[Tidewater] audio: 0/3 layers started (waveOut unavailable)" << std::endl;
        return;
    }

    g_started = true;
    const std::string names = layerList();
    OSG_NOTICE << "[Tidewater] audio: " << g_openCount << "/3 layers started"
               << (names.empty() ? " (none)" : " (" + names + ")") << std::endl;
}

// listenerZ: eye height above the sea surface, metres. Underwater: below it, and everything above
// the surface is low-passed and ducked rather than silenced -- a swimmer still hears the surf, it
// just arrives through water. Event triggering lives in tidewater_main.cpp's audio trigger block;
// this function only updates the beds and the underwater state.
static void update(double dt, float listenerZ, bool underwater)
{
    if (!g_started) return;
    g_clock += dt;

    g_uwTarget = underwater;
    g_uwDepth = listenerZ < 0.0f ? -listenerZ : 0.0f;
    if (underwater != g_underwaterState)
    {
        g_underwaterState = underwater;
        char d[32];
        std::snprintf(d, sizeof(d), "depth=%.1f", (float)g_uwDepth);
        logRow("state", "underwater", -1, 0.0f, 0.0f, 1.0f, underwater ? "on" : "off");
        OSG_NOTICE << "[Tidewater] audio: underwater " << (underwater ? "on" : "off")
                   << " (eye " << listenerZ << " m)" << std::endl;
    }

    float depth = listenerZ;                       // < 0 means under
    float surfGain = g_layers[0].base * (float)g_surfMul;
    if (underwater)
        surfGain *= 0.30f;
    else
    {
        // Closer to the water is louder; 2.5 m is the reference height, 30 m is up on the hill.
        surfGain *= 1.0f - 0.45f * std::min(1.0f, std::max(0.0f, (depth - 2.5f) / 28.0f));
        // And a swell that runs up the sand is louder than the same surf seen from the dune.
        surfGain *= 1.0f + 0.10f * (float)std::sin(g_clock * 0.37);
    }
    float windGain = g_layers[1].base * (float)g_windMul
                   * (1.0f + 0.35f * std::min(1.0f, std::max(0.0f, (depth - 2.5f) / 40.0f)));
    if (underwater) windGain *= 0.45f;

    g_layers[0].target = surfGain;
    g_layers[1].target = windGain;
    g_layers[2].target = underwater ? 0.0f : g_layers[2].base * (float)g_gullMul;

    // Fade in over the first seconds so the scene does not start with a slam.
    float fade = (float)std::min(1.0, g_clock / 2.5);
    for (int i = 0; i < 3; ++i) g_layers[i].target *= fade;

    // Four gain updates a second; the mixer ramps between them. Master mute/volume is applied last,
    // straight into the target, so an M key or volume change is heard on the next update.
    if (g_clock - g_lastGainSet >= 0.25)
    {
        g_lastGainSet = g_clock;
        for (int i = 0; i < 3; ++i)
        {
            Layer& L = g_layers[i];
            if (!L.open) continue;
            L.current += (L.target - L.current) * 0.5f;
            setGain(i, g_muted ? 0.0f : L.current * g_master);
        }
    }

    // CSV tick every 15 frames: active/loop counts, bed gains, loop gains, underwater/night state.
    if (g_log && g_frame > 0 && g_frame != g_lastTickFrame && (g_frame % 15) == 0)
    {
        g_lastTickFrame = g_frame;
        logTick();
    }
}

static std::string layerList()
{
    std::string names;
    for (int i = 0; i < 3; ++i)
    {
        if (!g_layers[i].open) continue;
        if (!names.empty()) names += ", ";
        names += g_layers[i].label;
    }
    return names;
}

static void shutdown()
{
    const int closed = g_openCount;
    const double played = playedSeconds();
    stopPlayback();
    for (int i = 0; i < 3; ++i)
    {
        Layer& L = g_layers[i];
        L.open = false;
        L.pcm.clear();
        L.frames = 0;
        L.pos = 0;
        L.gain = 0.0f;
        L.ramp = 0.0f;
    }
    for (int e = 0; e < kEventCount; ++e) g_samples[e] = Sample();
    for (int v = 0; v < kVoiceCount; ++v) g_voices[v] = Voice();
    for (int l = 0; l < kLoopCount; ++l) g_loops[l] = LoopVoice();
    g_slotEngine = g_slotRush = g_slotLap = g_slotWhale = -1;
    g_slotCrickets = g_slotPalms = g_slotDawn = g_slotReef = g_slotPier = -1;
    g_openCount = 0;
    g_loadedEvents = 0;
    g_started = false;
    g_uwMix = 0.0f;
    g_lpL = g_lpR = 0.0f;
    if (closed > 0)
    {
        char buf[48] = { 0 };
        std::snprintf(buf, sizeof(buf), "%.2f", played);
        OSG_NOTICE << "[Tidewater] audio: stopped (" << closed
                   << (closed == 1 ? " layer closed, " : " layers closed, ") << buf
                   << " s rendered to the output device)" << std::endl;
    }
    if (g_playCount > 0 || g_stepCount > 0 || g_loopStarts > 0 || g_stolenCount > 0)
    {
        OSG_NOTICE << "[Tidewater] audio: event stats: " << g_playCount << " one-shot starts ("
                   << g_stepCount << " footsteps), " << g_loopStarts << " loop starts, "
                   << g_stolenCount << " voices stolen" << std::endl;
    }
    if (g_log)
    {
        char d[160];
        std::snprintf(d, sizeof(d), "oneShots=%d;footsteps=%d;loops=%d;stolen=%d;loaded=%d",
                      g_playCount, g_stepCount, g_loopStarts, g_stolenCount, g_loadedEvents);
        logRow("audio", "shutdown", -1, 0.0f, 0.0f, 1.0f, d);
        std::fflush(g_log);
        std::fclose(g_log);
        g_log = 0;
    }
    g_disabled = false;
    if (g_lockInit) { DeleteCriticalSection(&g_lock); g_lockInit = false; }
}
} // namespace tw_audio

#else
// Non-Win32: the mixer (Win32 waveOut) is unavailable, so every entry point degrades to a safe
// no-op. Callers are unguarded (TW_AUDIO_EVENTS_API is defined above), so this stub keeps the
// demo compiling and linking on Linux/macOS with audio disabled.
#include <string>

namespace tw_audio
{
inline void init(const std::string&) {}
inline void update(double, float, bool) {}
inline void shutdown() {}
inline void setMasterVolume(float) {}
inline float masterVolume() { return 1.0f; }
inline void setMuted(bool) {}
inline bool isMuted() { return false; }
inline bool toggleMute() { return false; }
inline bool playEventPan(const char*, float, float) { return false; }
inline bool playEvent(const char*, float) { return false; }
inline bool setLoopGain(const char*, float) { return false; }
inline void footstep(int) {}
inline void setUnderwater(bool) {}
inline void setNight(bool) {}
inline void setSurface(float, float, float) {}
inline void setBoat(float, float, float, float) {}
inline void setWhale(float, bool, bool = true) {}
inline void setReef(float) {}
inline void setPierLap(float) {}
inline void setAmbientLoop(const char*, float) {}
inline void setFrame(int, double) {}
} // namespace tw_audio
#endif // _WIN32
#endif // TW_AUDIO_INC
