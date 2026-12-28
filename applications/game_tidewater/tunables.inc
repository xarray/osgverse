// Live tunables and the settings panel that drives them.
//
// The parameter tree is the reference project's own (src/ui/UI.js, src/ui/AppUI.js) widened to
// every knob this build has: the panel is the single place a value can be moved, and every green
// row writes the same number the renderer reads that frame. The TW_* environment variables still
// seed the same fields (headless stills keep working), so `TW_HAZE=0 tidewater.exe --shot` and the
// panel's 雾浓度 slider are two ways to write one float.
//
// The values live in one struct in the units a human would use, and apply() pushes them into the
// uniforms every frame. A control that needs a rebuild (a shadow-map size, a scene pass) is marked
// 重启 in the panel and says so in round31/REPORT31.md.
#ifndef TW_TUNABLES_INC
#define TW_TUNABLES_INC

#include <osg/Uniform>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>
#ifdef _WIN32
// Include the panel's system headers HERE, at global scope. panel.inc is included inside
// namespace tw_tune, and a header first pulled in there would define a nested tw_tune::std, after
// which every later std::max / std::getenv in this namespace fails to resolve.
#include <windows.h>
#include <windowsx.h>
#include <gdiplus.h>
#endif

extern float g_timeScale;
extern float g_fps;
extern float g_frameDt;
// Wall time the frame took on the CPU and the size the scene is actually rendered at. Both are
// rows on the performance page: without them "100 fps" says nothing about what is being drawn.
extern float g_cpuMs;
extern int g_renderW, g_renderH;

namespace tw_tune
{
struct Values
{
    // ---- 海况 Sea state
    // Breezy is the reference's default preset: OceanFFT.js:90 local windSpeed 7 / direction 25 /
    // fetch 120, OceanFFT.js:102 choppiness 0.90, OceanFFT.js:91 swell scale 0.48. The old
    // 9.0 / 0.92 were leftover local values that made the default sea visibly rougher than the
    // reference's Breezy and put the foam bias 0.02 high (tidewater_main.cpp foamBias).
    float wind        = 7.0f;     // m/s at 10 m (reference Breezy)
    float windDir     = 25.0f;    // deg
    float fetch       = 120.0f;   // km
    float chop        = 0.90f;
    float swell       = 0.48f;
    float whitecaps   = 0.50f;
    // ---- 水体 Water
    float clarity     = 1.00f;
    float caustics    = 0.75f;
    float turbidity   = 0.16f;    // TW_TURBIDITY, shore-zone sediment scattering
    // M1 Wave9 (water in-scatter): TW_INSCATTER is the in-scatter master gain (1 = reference
    // formula, 0 = attribution arm that keeps only the refracted bed/reflection). TW_SANDK is the
    // baseline of the surf-zone suspended-sand medium.
    // The reference's WaterMaterial.js:487 uses sandK = 1.0 when the shore sim is not sampled
    // (SIM=false) and 0.45 + 1.8*simFoam when it is; but this port's twShoreSurfMedium applies
    // clamp(exposure*1.4) where the reference (ShoreWaves.js:501) uses the raw exposure (the *1.4
    // belongs to the env / crest envelope only), so the port medium is 1.4x the reference at the
    // same sandK. 0.71 = the reference SIM-off level once that 1.4x is accounted for (1.0/1.4).
    // Measured: sandK 1.0 is too strong -- pier dR +9.1 -> +11.1 (the white medium scatter is the
    // pier foreground R floor), tLowSun 28.78 -> 28.93, aerial B -1.1; 0.45 (Wave8) is below the
    // reference level; 0.71 keeps pier/tLowSun/night at the Wave8 numbers while preserving the
    // reference-equivalent bay medium. TW_SANDK=0.45 restores the exact Wave8 look;
    // TW_SANDK=1.0 is the literal reference SIM-off value; TW_INSCATTER=0 is the A/B off arm.
    float inscatter   = 1.00f;    // TW_INSCATTER: in-scatter master gain (0..2; 1 = reference)
    float sandK       = 0.71f;    // TW_SANDK: baseline surf-zone suspended-sand medium
    bool  ssr         = true;     // 水面反射 (screen-space reflections)
    // ---- 岸线与浪 Surf
    // Wave height is the offshore amplitude in metres (the panel shows 2x, the shore break).
    // Default 0.34 / period 9 / gamma 0.78 / curl 1.0 are the reference's "Breezy" sea.
    float waveHeight  = 0.34f;
    // PORT-ONLY extra control (NOT in the reference): open-sea FFT amplitude multiplier,
    // TW_WAVEAMP, relative to the reference default image (1.0). The reference's "Wave height"
    // above only drives shore.amplitude (AppUI.js:125) and must not scale the FFT; the open sea
    // follows wind/fetch/chop/swell. This row exists purely for isolated FFT A/B (0.5 vs 1.5);
    // it is implemented in tidewater_main.cpp twWaveAmpNow() through the FFT calibration gain so
    // displacement, normals, foam Jacobian and the CPU water query all scale together.
    float waveAmp     = 1.00f;    // TW_WAVEAMP, port-only FFT amplitude multiplier (1.0 = default)
    float wavePeriod  = 9.0f;     // s
    float breakGamma  = 0.78f;    // break when H > gamma * depth
    float curl        = 1.00f;    // how far the face folds over
    float spray       = 1.00f;    // breaker spray / whitewater multiplier
    float lipSheet    = 1.00f;    // how wide the plunging lip is thrown
    // Shore3: 1.70 kept. The 1.7x gain was introduced while the old ocean.vert ADDED the swash
    // level to the wave height (the film sank under the sand wherever the wave trough dipped and
    // only ~2 m of run-up showed). With the reference composition (smooth max of wave and sheet,
    // WaterSurface.js:198-223) a 1280 A/B of TW_SWASHGAIN 1.25/1.5/1.7/1.9 gives swash-region RMSE
    // 20.17 / 19.02 / 18.86 / 18.94: 1.70 puts the sheet front at the reference's foam line and
    // the wet band at the reference's dark edge; 1.9 pushes the wet onto the dry sand.
    float swashGain   = 1.70f;    // TW_SWASHGAIN, swash run-up excursion
    float brkPush     = 1.15f;    // TW_BRK_PUSH, breaker ribbon offset
    // Shore3: after the lead's T0 scan + a 1280 A/B, the beach water-band improvement at
    // T0 = 2..4 s is NOT the FFT phase. Offsetting only the FFT (TW_OCEAN_OFF) changes the deep
    // rows but leaves the water-band RMSE unchanged (48.44 -> 48.43); what T0=2..4 changes is the
    // SHORE WAVE index/set: at 0.26 s the port's shore wave is m=-231 (waveSet 0.55, the breaker
    // band sits ~50 px too far out and the surf band is pale), at ~2.7 s it is m=-230 (waveSet
    // 0.81 = the reference's m=-120), which lands the thick white band on the reference's row
    // (640-680) and turns the surf band dark teal: water-band RMSE 45.2 -> 35.3, total 21.7 -> 19.0.
    // Two independent clocks:
    //   shoreOff -> SHORE WAVE PHASE only (shaderlib twShorePhase `s` + breakers + water query).
    //               The swash run-up keeps `time` = 0.26 (best for swashAbove/swashFilm).
    //   oceanOff -> FFT wave field + SeaDetail/foam-flow. Default 0: a 2.7 s FFT offset drops
    //               boatHelm SSIM 0.5241 -> 0.5093 (its water is FFT-dominated) while the beach
    //               deep rows barely move.
    float shoreOff    = 2.70f;    // TW_SHORE_OFF, shore wave phase offset (s)
    float oceanOff    = 0.00f;    // TW_OCEAN_OFF, FFT / sea-detail clock offset (s)
    // ---- 天空 Sky
    // 16.2 h is the reference's own default (app.settings.timeOfDay read live at the start pose on
    // the bench page). It gives 27.1 degrees of elevation; the old 16.5 was a local fudge and put
    // the sun 4.5 degrees higher than the frame the reference rendered.
    float timeOfDay   = 16.2f;    // hours
    float sunAzimuth  = 0.0f;     // deg, offset from the real path
    // P7: the reference ships with the clock paused (App.js:78 timeSpeed = 0, the Advance time
    // checkbox off) because it is a game waiting for a player. This build is asked to be a living
    // world by default, so the clock runs at the reference's own "advance" rate (AppUI.js:39,
    // 0.05 h/s) and TW_TOD freezes it -- TW_TOD keeps the screenshot-freeze semantics.
    // The reference ships with the clock *paused* (App.js:78 timeSpeed = 0, and AppUI.js:38 reads
    // advance = timeSpeed !== 0), so a fresh session sits at 16.2 h until the user turns it on.
    bool  advance     = false;    // let the clock run
    float timeSpeed   = 0.05f;    // hours per second (AppUI.js default when advancing)
    // shape.coverage in the reference preset is 0.49, and the shader's slider mapping is built
    // around that: it feeds -0.9*(cover-0.49) into the base floor, so any other default shifts the
    // floor away from the reference and the deck empties out (0.30 puts the floor at 0.71, above
    // the weather field's own 0.571 ceiling).
    float cloudCover  = 0.40f;    // effective deck coverage (SkyProClouds PRESET.shape.coverage)
    // Wave20 misc10: the 0.40 daylight calibration is camera dependent. Boat cameras (deck/helm
    // modes, incl. the boatFish/boatHelm bench views) and high daylight aerial eyes keep the
    // reference's 0.49 deck cover; everything else (beach, sunFlare, waterline, low-sun tLowSun...)
    // stays at 0.40. TW_CCGATE=0 turns the gate off for a same-exe A/B.
    float cloudCoverGate = 1.0f;
    float cirrus      = 0.25f;    // high ice-crystal veil
    float cirrusGain  = 1.00f;    // TW_CIRG, the cirrus optical-depth gain
    float shafts      = 1.00f;    // volumetric light shafts in the haze
    float haze        = 1.60f;
    float exposure    = 0.00f;    // EV
    // ---- 云层 Cloud deck (TW_CB / TW_CT, and the two lighting gains TW_CSUN / TW_CAMB)
    float cloudBase   = 4000.0f;  // m, SkyProClouds PRESET.shape.altitude
    float cloudThick  = 5200.0f;  // m, SkyProClouds PRESET.shape.thickness
    // B7: the reference's cloud lighting has NO extra gains: SkyProClouds.js:309 is
    //   light = direct * energy * powder * baseShadow + ambient
    // i.e. sun gain 1 and ambient gain 1. The old 0.30 / 3.20 were a local colour correction
    // that desaturated and cooled the deck (sun -70 %, ambient +220 %); they belong to the M1
    // re-calibration, not to the baseline. TW_CSUN / TW_CAMB remain as A/B overrides.
    float cloudSunGain     = 1.00f;   // TW_CSUN
    float cloudAmbientGain = 1.00f;   // TW_CAMB
    float cloudPhaseX      = 3000.0f; // TW_CPH x (forward lobe)
    float cloudPhaseY      = 2000.0f; // TW_CPH y (back lobe)
    // Wave 16 (night7): night-only weather-field phase offset in metres (TW_NCPH=x,y), faded in
    // from twNight 0.15 to 0.60 so day/sunset keep cloudPhaseX/Y bit-for-bit. The reference's
    // 21 h sky puts the bright cumulus street well left of the port's; day cloud placement is
    // already calibrated, so the offset is gated by twNight (see tmp/m2/night7.md).
    float nightCloudShiftX = 0.0f;    // TW_NCPH x (metres of weather field)
    float nightCloudShiftY = 0.0f;    // TW_NCPH y
    // Wave 16 (night7): camera-relative cloud sampling tilt (degrees) for the night sky. Positive
    // yaw moves the cloud image right on screen, positive pitch moves it down (TW_NCSHIFT=yaw,pitch);
    // fades in over twNight 0.15..0.60 in twApplyAtmosphere so day/sunset never sample the tilt.
    float nightCloudYawDeg   = -5.0f; // TW_NCSHIFT x (Wave16 night7: best of the -3..-8 deg sweep)
    float nightCloudPitchDeg = -1.0f; // TW_NCSHIFT y
    // Wave 16 (night7): night-only low-elevation horizon glow in sky.frag (0 = off). The night
    // sky darkens below ~2 deg elevation while the reference stays at the horizon-sky colour.
    float nightHorizonGlow   = 0.0f;  // TW_NHGLOW (0..1), faded in over twNight 0.15..0.60
    // Wave 18 (night8): night-only low-elevation cloud-deck fill in sky.frag. The cumulus march
    // stops below d.z <= 0.012 (cloudBase/thickness shell is never entered), so without this the
    // night horizon sky falls back to the ~10x darker moonlit base and the sea/sky seam reads as a
    // dark band (night-beach 2560 rows 521-548). 1 = carry the deck's own fill down to the
    // horizon; 0 = old behaviour (TW_NHFILL=0 for the same-exe A/B). Faded over twNight 0.15..0.60.
    float nightHorizonFill   = 1.0f;  // TW_NHFILL (0..1)
    // ---- 相机 Camera
    float fov         = 62.0f;    // deg
    bool  freeCam     = false;
    int   adaptMode   = 1;        // TW_ADAPT: 0 instant / 1 smoothed / 2 frozen 1.0
    bool  shadows     = true;
    float shadowRefBias = 1.0f;   // TW_SBIAS: 1 = reference normalBias/NDC bias on all cascades (M1)
    float cloudInShadow = 1.0f;   // TW_CLOUDSH: 1 = cloud shadow folded into sampleShadow (M1 direct)
    // ---- 后期 Post
    float ao          = 1.00f;    // ambient-occlusion strength
    float bounce      = 1.00f;    // light the sand throws back up
    float ambientModel = 1.0f;    // TW_AMB: 1 = M1 Environment SH9 ambient, 0 = old two-colour K fallback
    float sharpen     = 0.45f;
    float flare       = 1.00f;
    // M2 post: lens droplets (LensDroplets.js). -1 = automatic: the reference's wet state (wet after
    // surfacing from the underwater camera, dry otherwise; the review stills keep the reference
    // bench's sequence state), 0 = off (TW_DROPLETS=0), 1 = force the lens wet above water.
    float droplets    = -1.0f;    // TW_DROPLETS
    // M2 post: compact FXAA in the final pass (1 = on, TW_FXAA=0 falls back to the raw output).
    float fxaa        = 1.0f;     // TW_FXAA
    // M2 TAA (native-res, final-pass history; see post_process.inc / taa.frag). TW_TAA=1 puts the
    // sub-pixel jitter + temporal resolve in the chain and bypasses FXAA; TW_TAA=0 is the old
    // chain (FXAA when TW_FXAA=1). The three tuning knobs are for A/B: history weight at rest,
    // jitter amplitude in render pixels (0 disables the jitter only), variance-clip sigma width.
    float taa         = 1.0f;     // TW_TAA (1 = TAA resolve default; 0 = the old FXAA path)
    // 0.96 = the reference's native-res TAAU steady state (maxAccumulation 2 -> alpha ~0.04): it
    // halves the static jitter shimmer of a 0.92 weight while motion still drops the history
    // (exp(-vel/24), clamp drop). Measured: static village sequence frame delta RMSE 1.85 -> 1.1.
    float taaWeight   = 0.96f;    // TW_TAA_WEIGHT: history weight at rest
    float taaJitter   = 0.5f;     // TW_TAAJITTER: jitter amplitude in render px (1 = +-0.5 px)
    float taaSigma    = 2.0f;     // TW_TAA_SIGMA: variance box half width in sigmas
    // M2 Wave 7 true TAAU (see post_process.inc / taau_display.frag): the temporal resolve runs at
    // the *render* resolution (g_renderW x g_renderH = 2048x1014 at renderScale 0.8) with the
    // render-res history, and the display pass reconstructs the 2560x1267 output with a Lanczos-2
    // kernel (4x4 + deringing). TW_TAAU=0 keeps the Wave 6 chain (final bilinearly upsamples beauty,
    // TAA at output resolution). Only effective when TW_TAA=1.
    // Default 0: the 10-view 2560 A/B (tmp/m2/taa2.md) measured TAAU RMSE better on 5/10 views but
    // SSIM lower on 8/10 (beach -0.0022, pier -0.0028, village -0.0083, sunGlitter -0.0035, ...),
    // i.e. not "overall better or equal" on the project's SSIM-first metric; the Wave 6 chain stays
    // the default and TAAU is the opt-in TW_TAAU=1 path (see the report for the full table).
    float taaU        = 0.0f;     // TW_TAAU (1 = render-res history + Lanczos-2 upscale; 0 = output-res TAA)
    // Bloom ring size: 9 = 5 down + 4 up (the reference's levels), 7 = 4 down + 3 up, 5 = 3 down +
    // 2 up. Reduces the number of POST_RENDER cameras (each has a fixed OSG cost, see TW_RMCAMS) and
    // drops the widest (1/32, 1/16) glow levels. A/B: TW_BLOOMLEVELS=7/5 (default 9 = unchanged).
    int   bloomLevels = 9;        // TW_BLOOMLEVELS (9 / 7 / 5)
    // M2 post: AirHaze screen-space god rays + cloud transmittance map (1 = on, TW_AIRHAZE=0 off).
    float airhaze     = 1.0f;     // TW_AIRHAZE
    float bloom       = 0.050f;   // PostFX.params.bloom
    float saturation  = 1.06f;
    float contrast    = 1.04f;
    float vignette    = 0.28f;
    float grain       = 0.012f;
    // 水下光学 (P11/P22): the shafts gain, the TIR deep-sun switch, the medium on/off and its
    // debug channel. TW_UW_SHAFTS / TW_UW_DEEPSUN / TW_UW_OFF / TW_UW_DEBUG.
    float uwShafts    = 1.80f;
    float uwDeepSun   = 0.00f;
    bool  underwater  = true;     // underwater medium on (TW_UW_OFF=1 clears it)
    float uwDebug     = 0.0f;
    // ---- 调试通道 Debug channels (visual only; 0 = off)
    float aoDebug     = 0.0f;     // TW_AO_DEBUG
    float waterDebug  = 0.0f;     // TW_WATER_DEBUG (1..14, 41..)
    float terrainDebug = 0.0f;    // TW_TERRAIN_DEBUG (1..5)
    // M1 Wave7: per-pixel seabed cover in terrain.frag (reference Terrain.js:219-266 seagrass /
    // rubble masks). 1 = on (default); 0 = the old 1.6 m vertex-colour bed (fallback; pair with
    // OCEAN_BEDCOVER 0.4 in ocean.frag for the Wave5/6 look).
    float seabed      = 1.0f;     // TW_SEABED
    bool  foamDebug   = false;    // TW_FOAM_DEBUG
    float sprayDebug  = 0.0f;     // TW_SPRAY_DEBUG
    float brkDebug    = 0.0f;     // TW_BRK_DEBUG
    // P8 A/B switches: 1 = shore-simulation path (default), 0 = the P7 analytic one.
    float p8Tide      = 1.0f;
    float p8Foam      = 1.0f;
    float p8Flow      = 1.0f;
    float p8Alpha     = 1.0f;
    // Reef calibration (TW_REEFSUN / TW_REEFAMB / TW_REEFALB): the reference's reef is strongly
    // self-shadowed by its own canopy, which this static shade approximates.
    float reefSun     = 0.25f;
    float reefAmb     = 0.80f;
    float reefAlb     = 1.00f;
    // M2 Wave9: back-reef dark seagrass mats + dark patch heads in the pier / waterline
    // foregrounds (gen/tw_gen_reef.h placeReefMeadow, reef.frag surface 21). 0 = fallback (the
    // layer is discarded in reef.frag; the bay scatter / terrain / water are untouched).
    float reefMeadow  = 1.00f;    // TW_REEFMEADOW
    // ---- 模拟 Simulation
    // P7: 1.0 = real seconds, which is what the reference's OceanFFT / SkyProClouds / shore system
    // all run on (OceanFFT.time.value += dt * timeScale, with timeScale 1). The old 0.16 was the
    // direct cause of "nothing moves": every animated system was 6.25x slow, not just the sun.
    float timeScale   = 1.0f;
    // 水下生命 / 场景对象. These select whether the system steps this frame (live), or whether the
    // node is in the graph at all (restart).
    bool  showFish    = true;
    bool  showWhale   = true;
    bool  showSnow    = true;
    bool  showReef    = true;
    bool  showGulls   = true;
    bool  showShorebirds = true;
    bool  showCrabs   = true;
    // M2 N5: contact shadow blobs under crabs / sanderlings / sand+low gulls (ShadowBlobs); off =
    // exact pre-blob behaviour. birdRest: flushed / restless gulls and pelicans fly back to their
    // home perch; TW_NOREST=1 restores the old "roam forever" behaviour.
    bool  showShadowBlobs = true;  // TW_SHADOWBLOBS=0
    bool  birdRest    = true;      // TW_NOREST=1
    bool  showBoat    = true;
    bool  showSpray   = true;
    bool  floatBody   = true;
    // ---- 夜晚 / 局部灯 Night & local lights (M2 N1; TW_* only, not on the panel)
    // TW_NIGHT: -1 = follow the sun elevation (default), 0..1 = force the night factor (1 = full
    // night, key light = moon, stars/moon on, lamps on). TW_STAR / TW_MOON are debug gains on the
    // stars and the moon disk + moonlit sky. TW_LOCAL=0 disables the lamps and the flashlight (the
    // A/B switch); TW_LOCAL_STRENGTH scales the lamps; TW_FLASH=1 starts with the flashlight on.
    float nightForce    = -1.0f;   // TW_NIGHT
    float starGain      = 1.0f;    // TW_STAR
    float moonGain      = 1.0f;    // TW_MOON
    // TW_NIGHTFILL: 1 = the reference bench-night sky fill (its dt=0 frozen readback leaves the
    // 16.2 h clear-sky E/pi in G.skyIrradiance, which lights the clouds/foam blue); 0 = strictly
    // physical interactive night (nightAmb only, much darker). See tmp/m2/night.md.
    float nightFill     = 1.0f;    // TW_NIGHTFILL
    bool  localLights   = true;    // TW_LOCAL=0
    float localStrength = 1.0f;    // TW_LOCAL_STRENGTH
    bool  flashlight    = false;   // TW_FLASH=1
    // ---- 性能 Performance
    int   shadowRes0  = 4096;     // TW_SHADOW_RES0, cascade-0 shadow map (restart)
    // Anti-aliasing. The reference exposes a TAA sample count (AppUI.js: Off/2x/4x/8x/16x); this
    // port has no temporal resolve, so the panel drives the pipeline's MSAA sample count instead --
    // same slot in the UI, the closest thing this renderer can actually do.
    int   msaa        = 4;        // TW_MSAA: multisample count for every pass (restart)
    // Boat camera, the reference's Camera > View select (AppUI.js:190 camMode 'first'/'third').
    // 0 = the authored review shot, 1 = third person, 2 = first person (helm view).
    int   boatCamMode = 0;        // TW_BOATCAM_MODE
    // M2 N9: wake / boat material A/B switches (restart). TW_WAKE=1 (default) integrates the wake
    // field into ocean.frag (Kelvin slopes / foam / aeration); TW_WAKE=0 restores the old
    // boatwake decal sheet and leaves the ocean untouched. TW_BOATMAT=0 restores P15 boat shading.
    int   wake        = 1;        // TW_WAKE
    int   boatMat     = 1;        // TW_BOATMAT
    // AppUI.js Performance > Quality: internal render resolution, the upscaler reconstructs the
    // full output. 1.0 is the reference default; the FBOs are created at this size (restart).
    // Reference TAAU renders below output size and reconstructs (App.js renderScale; default 1
    // there, but the reference's browser TAAU is sharper than our FXAA/TAA without the upscale).
    // 0.80 + TAA is both faster (2048x1014 internal for a 2560 output, ~2.9 ms less render) and
    // closer to the reference stills: beach 22.70/0.7733 -> 22.51/0.8085, pier 31.66/0.4729 ->
    // 30.85/0.5041, aerial 32.66/0.3671 -> 30.85/0.4116, village 38.03/0.3969 -> 33.49/0.4434.
    // TW_RENDERSCALE=1 restores native rendering; the panel slider still overrides it.
    float renderScale = 0.8f;     // TW_RENDERSCALE (0.5 .. 1)
    // M2 post: the reference's default shutter is 0.5 (180 degrees, MotionBlur.js:56-57). A still
    // camera gives zero velocity, so --shot frames stay pixel-identical; TW_MOTIONBLUR=0 turns it off.
    float motionBlur  = 0.5f;     // TW_MOTIONBLUR: shutter amount, 0 = off (AppUI.js Effects)
    bool  noSceneCopy = false;    // TW_NOSCENECOPY (restart)
    bool  noGbuf      = false;    // TW_NOGBUF (restart)
    bool  noShoreSim  = false;    // TW_NOSHORESIM (restart)
    bool  noProg      = false;    // TW_NOPROG (restart: fixed-function fallback)
    bool  billboards  = false;    // TW_BILLBOARDS (restart)
    bool  showImp     = false;    // TW_SHOW_IMP (restart)
    float vegLod      = 118.0f;   // TW_LOD: vegetation mesh/impostor switch distance
    // M1 Wave 5 vegetation: reference broadleaf builders (TW_BROADLEAF=0 -> old leaf strips),
    // low-poly far palm LOD (TW_PALMFAR=0 -> full mesh everywhere), palm wind gain (TW_PALMWIND).
    bool  broadleaf   = true;     // TW_BROADLEAF (restart)
    bool  palmFar     = true;     // TW_PALMFAR (restart)
    float palmWind    = 1.0f;     // TW_PALMWIND: palm/broadleaf wind gain (vertex shader)
    // M2 Wave19 det9: grass LOD determinism A/B switches (env only, deliberately not on the panel).
    // TW_GRASSLODQ=1 quantises the LOD distance d to a 1/8 m grid; measured on the frozen baseline:
    // village 960x540 x3 identical (B3882D37...), 0.71% pixels differ from baseline (meanAbsRGB
    // 0.0073). TW_GRASSOWNCUT=1 collapses blades whose tier fade has shrunk them below 2% of their
    // height; it did NOT make the village stills deterministic (x5: 3 hashes), so it stays off.
    // Both default off; they are injected into grass.vert as preprocessor defines so one exe can
    // A/B them. See tmp/m2/det9.md for the full matrix and the 20-view caveat.
    float grassLodQ   = 0.0f;     // TW_GRASSLODQ
    float grassOwnCut = 0.0f;     // TW_GRASSOWNCUT
    // ---- 调试 Debug
    bool  debugCam    = false;    // TW_DEBUG_CAM (restart)
    bool  mark        = false;    // TW_MARK (restart)
    bool  cullDbg     = false;    // TW_CULLDBG (restart)
    bool  proLog      = false;    // TW_PROFLOG=1 (restart)
    bool  gullBig     = false;    // TW_GULL_BIG (live: 8x scale)
    bool  lifeBig     = false;    // TW_LIFE_BIG (live: 25x shore-bird scale)
    // ---- 声音 Audio (M2 N7): the panel's own copy of the mixer's master/mute. apply() syncs it
    // with tw_audio through tw_tune::cbAudioSync (defined in shell.inc after audio.inc), so the M
    // key and these rows always show the same state. TW_MASTER / TW_MUTE seed them like any other
    // TW_* value.
    float masterVolume = 1.0f;    // TW_MASTER 0..1
    bool  muted        = false;   // TW_MUTE
    // ---- 显示 Display (Wave 14, ux5): live window state, refreshed from twWindow by cbDisplaySync
    // (main's glue). These are NOT persisted: --shot never reads or writes a settings file, so the
    // still hash stays deterministic. fullscreen/vsync mirror the real window; win/out/desk are
    // read-only info rows.
    bool  fullscreen  = false;    // 全屏（默认窗口化 = 现状）
    bool  vsync       = false;    // 垂直同步（默认关 = 现状；TW_VSYNC=1 启动时由 glue 同步为开）
    bool  showHud     = true;     // HUD 完整卡片（默认开 = 现状）
    bool  showFps     = true;     // 帧率/CPU 浮层（默认开 = 现状；--shot 不进 shell）
    int   winW = 0, winH = 0;     // 当前 client 尺寸
    int   outW = 0, outH = 0;     // 当前内部输出尺寸
    int   deskW = 0, deskH = 0;   // 主显示器尺寸
    bool  dispReady = false;      // twWindow ready()
    // ---- 操作手感 Feel (Wave 14, ux5): every default below is EXACTLY the pre-Wave-14 behaviour,
    // so a default run (and every --shot) is unchanged.
    float mouseSens    = 1.0f;    // 0.4..2.5 x LOOK_SENS (1.0 = old behaviour)
    bool  invertY      = false;   // 反转 Y（默认关）
    bool  invertX      = false;   // 反转 X（默认关）
    float eyeSpring    = 6.0f;    // 镜头升降平滑 = EYE_SPRING (6.0 = old behaviour)
    float boatThrottle = 1.0f;    // 船油门响应倍率（1.0 = W 0.7 / Shift+W 1.0）
    float boatSteer    = 1.0f;    // 船转向响应倍率（1.0 = A/D +/-1.0）
    float chaseFollow  = 6.0f;    // 追尾相机跟随 = exp(-dt*6) (6.0 = old behaviour)
};
static Values g_v;
static Values g_defaults;   // captured after construction, for Reset

// ---- Wave 16 (ux7): the one range table for every number the feel/display page exposes ----------
// Used twice: the settings file clamps each value into [lo, hi] (a 999 or -4 in a hand-edited ini
// can never reach the renderer), and the TW_* env overrides go through the same clamp so
// TW_FOV=500 / TW_MOUSESENS=99 cannot blow up the projection or the look speed either. Every
// default is inside its range, so an ordinary run is numerically unchanged.
struct FeelRange { const char* key; float* dst; float lo, hi; const char* env; const char* env2; };
static const FeelRange g_feelRanges[] = {
    { "feel.mouse_sensitivity", &g_v.mouseSens, 0.4f, 2.5f, "TW_MOUSESENS", 0 },
    { "feel.fov", &g_v.fov, 60.0f, 90.0f, "TW_FOV", 0 },
    { "feel.camera_spring", &g_v.eyeSpring, 2.0f, 10.0f, "TW_EYESPRING", 0 },
    { "boat.throttle", &g_v.boatThrottle, 0.5f, 1.2f, "TW_BOATTHROTTLE", 0 },
    { "boat.steer", &g_v.boatSteer, 0.5f, 1.5f, "TW_BOATSTEER", 0 },
    { "boat.chase_follow", &g_v.chaseFollow, 2.0f, 12.0f, "TW_CHASEFOLLOW", 0 },
    { "quality.render_scale", &g_v.renderScale, 0.5f, 1.0f, "TW_RENDERSCALE", 0 },
    { "quality.veg_detail", &g_v.vegLod, 60.0f, 400.0f, "TW_LOD", 0 },
    { "quality.motion_blur", &g_v.motionBlur, 0.0f, 1.0f, "TW_MOTIONBLUR", "TW_MB" },
    { "audio.master_volume", &g_v.masterVolume, 0.0f, 1.0f, "TW_MASTER", 0 },
};

// ---------------------------------------------------------------------------- settings persistence (Wave 15, ux6)
// tidewater_settings.ini lives next to the exe (override with TW_SETTINGS=<path>). Only interactive
// runs read or write it: --shot and --bake-assets skip both, so every reference still and hash stays
// deterministic. Precedence at launch: TW_* env / -Fullscreen / TW_RES  >  the file  >  defaults.
// The panel edits auto-save 0.8 s after the last change; the panel also has explicit
// "保存设置" / "恢复默认设置" buttons. A missing/corrupt file falls back to the defaults; unknown
// keys and unparsable lines are ignored and only counted in the log.
static char  g_settingsPath[1024] = "";
static bool  g_settingsLoaded = false;
static bool  g_defaultsCaptured = false;
static int   g_iniWinW = 0, g_iniWinH = 0;      // windowed preset stored in the file (0 = none)
static int   g_iniFullscreen = -1;              // -1 = absent, 0/1 = value in the file
static int   g_iniVsync = -1;
static int   g_lastWinW = 0, g_lastWinH = 0;    // last non-fullscreen client preset (saved)
static int   g_defWinW = 0, g_defWinH = 0;      // built-in default window preset (reset target)
static bool  g_settingsSnapValid = false;
static bool  g_settingsDirty = false;
static double g_settingsDirtyAt = 0.0;

static double twNowSeconds()
{
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
}

static void setSettingsPath(const char* path)
{
    g_settingsPath[0] = 0;
    if (path && path[0]) std::snprintf(g_settingsPath, sizeof(g_settingsPath), "%s", path);
}

static void noteStartupWindow(int w, int h)
{
    if (w > 0 && h > 0) { g_lastWinW = w; g_lastWinH = h; }
}

// The default windowed preset main computed before consulting TW_RES / the settings file: what
// "恢复默认设置" returns to.
static void noteDefaultWindow(int w, int h)
{
    if (w > 0 && h > 0) { g_defWinW = w; g_defWinH = h; }
}

struct SettingsSnap
{
    int resW, resH, fullscreen, vsync, hud, fps;
    float sens, fov, eyeSpring, throttle, steer, chase;
    int invX, invY, boatCam;
    float renderScale, vegLod, motionBlur, master;
    int msaa, shadowRes, shadows, ssr, noSceneCopy, noGbuf, noShoreSim, noProg, billboards,
        showImp, muted;
};
static SettingsSnap g_settingsSnap;

static SettingsSnap settingsSnap()
{
    SettingsSnap s;
    s.resW = g_lastWinW; s.resH = g_lastWinH;
    s.fullscreen = g_v.fullscreen ? 1 : 0; s.vsync = g_v.vsync ? 1 : 0;
    s.hud = g_v.showHud ? 1 : 0; s.fps = g_v.showFps ? 1 : 0;
    s.sens = g_v.mouseSens; s.fov = g_v.fov; s.eyeSpring = g_v.eyeSpring;
    s.throttle = g_v.boatThrottle; s.steer = g_v.boatSteer; s.chase = g_v.chaseFollow;
    s.invX = g_v.invertX ? 1 : 0; s.invY = g_v.invertY ? 1 : 0; s.boatCam = g_v.boatCamMode;
    s.renderScale = g_v.renderScale; s.vegLod = g_v.vegLod; s.motionBlur = g_v.motionBlur;
    s.master = g_v.masterVolume; s.msaa = g_v.msaa; s.shadowRes = g_v.shadowRes0;
    s.shadows = g_v.shadows ? 1 : 0; s.ssr = g_v.ssr ? 1 : 0;
    s.noSceneCopy = g_v.noSceneCopy ? 1 : 0; s.noGbuf = g_v.noGbuf ? 1 : 0;
    s.noShoreSim = g_v.noShoreSim ? 1 : 0; s.noProg = g_v.noProg ? 1 : 0;
    s.billboards = g_v.billboards ? 1 : 0; s.showImp = g_v.showImp ? 1 : 0;
    s.muted = g_v.muted ? 1 : 0;
    return s;
}

static bool settingsSnapSame(const SettingsSnap& a, const SettingsSnap& b)
{
    return a.resW == b.resW && a.resH == b.resH && a.fullscreen == b.fullscreen
        && a.vsync == b.vsync && a.hud == b.hud && a.fps == b.fps
        && std::fabs(a.sens - b.sens) < 1e-5f && std::fabs(a.fov - b.fov) < 1e-5f
        && std::fabs(a.eyeSpring - b.eyeSpring) < 1e-5f
        && std::fabs(a.throttle - b.throttle) < 1e-5f
        && std::fabs(a.steer - b.steer) < 1e-5f && std::fabs(a.chase - b.chase) < 1e-5f
        && a.invX == b.invX && a.invY == b.invY && a.boatCam == b.boatCam
        && std::fabs(a.renderScale - b.renderScale) < 1e-5f
        && std::fabs(a.vegLod - b.vegLod) < 1e-5f
        && std::fabs(a.motionBlur - b.motionBlur) < 1e-5f
        && std::fabs(a.master - b.master) < 1e-5f
        && a.msaa == b.msaa && a.shadowRes == b.shadowRes && a.shadows == b.shadows
        && a.ssr == b.ssr && a.noSceneCopy == b.noSceneCopy && a.noGbuf == b.noGbuf
        && a.noShoreSim == b.noShoreSim && a.noProg == b.noProg
        && a.billboards == b.billboards && a.showImp == b.showImp && a.muted == b.muted;
}

static bool twEnvPresent(const char* a, const char* b = 0, const char* c = 0)
{
    const char* names[3] = { a, b, c };
    for (int i = 0; i < 3; ++i)
        if (names[i] && std::getenv(names[i])) return true;
    return false;
}

static std::string twTrimCopy(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static bool twIniBool(const std::string& v, bool& out)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s.push_back((char)std::tolower((unsigned char)v[i]));
    if (s == "1" || s == "true" || s == "on" || s == "yes") { out = true; return true; }
    if (s == "0" || s == "false" || s == "off" || s == "no") { out = false; return true; }
    return false;
}

static bool twIniFloat(const std::string& v, float& out)
{
    if (v.empty()) return false;
    char* end = 0;
    const float f = (float)std::strtod(v.c_str(), &end);
    if (end == v.c_str() || !std::isfinite(f)) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end) return false;
    out = f;
    return true;
}

static bool twIniInt(const std::string& v, int& out)
{
    if (v.empty()) return false;
    char* end = 0;
    const long n = std::strtol(v.c_str(), &end, 10);
    if (end == v.c_str()) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end) return false;
    out = (int)n;
    return true;
}

static float twClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---- Wave 16 (ux7): display.resolution validation -------------------------------------------
// The 5 windowed presets are defined again below (the panel chips use the same table). A file
// value is accepted only when it is one of those presets or a 16:9 custom size inside 320..desktop
// (a window saved after -Res 1440x810 is still fine). Everything else -- notably QA's corrupt
// 999x999 -- is rejected as invalid, so the built-in/default window is used instead of resizing
// the app to 999x999. The window creation in main() still clamps to the desktop.
static const int kResPresets[5][2] = {
    { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2400, 1350 }, { 2560, 1440 }
};
static const int kResCount = 5;

static void twDeskSize(int& w, int& h)
{
#ifdef _WIN32
    w = (int)::GetSystemMetrics(SM_CXSCREEN);
    h = (int)::GetSystemMetrics(SM_CYSCREEN);
    if (w < 320 || h < 200) { w = 2560; h = 1440; }
#else
    w = 2560; h = 1440;
#endif
}

static bool twValidWinRes(int w, int h)
{
    for (int i = 0; i < kResCount; ++i)
        if (w == kResPresets[i][0] && h == kResPresets[i][1]) return true;
    int dw = 0, dh = 0;
    twDeskSize(dw, dh);
    if (w < 320 || h < 200 || w > dw || h > dh) return false;
    return std::abs(w * 9 - h * 16) <= 16;      // 16:9 within rounding (custom TW_RES windows)
}

// One key=value from the file (full = "section.key"). Counts: applied, invalid, skipped-by-env.
static void settingsApplyKey(const std::string& full, const std::string& val,
                             int& applied, int& invalid, int& envSkipped)
{
    if (full == "display.resolution")
    {
        int w = 0, h = 0;
        if (std::sscanf(val.c_str(), "%dx%d", &w, &h) == 2 && twValidWinRes(w, h))
        {
            if (twEnvPresent("TW_RES")) ++envSkipped;
            else { g_iniWinW = w; g_iniWinH = h; ++applied; }
        }
        else
        {
            OSG_NOTICE << "[Tidewater] settings: invalid resolution '" << val
                       << "' ignored (use a panel preset, or a 16:9 size within 320..desktop)"
                       << std::endl;
            ++invalid;
        }
        return;
    }
    if (full == "display.fullscreen")
    {
        bool b = false;
        if (!twIniBool(val, b)) { ++invalid; return; }
        if (twEnvPresent("TW_FULLSCREEN")) ++envSkipped;
        else { g_iniFullscreen = b ? 1 : 0; ++applied; }
        return;
    }
    if (full == "display.vsync")
    {
        bool b = false;
        if (!twIniBool(val, b)) { ++invalid; return; }
        if (twEnvPresent("TW_VSYNC")) ++envSkipped;
        else { g_iniVsync = b ? 1 : 0; ++applied; }
        return;
    }

    for (size_t i = 0; i < sizeof(g_feelRanges) / sizeof(g_feelRanges[0]); ++i)
        if (full == g_feelRanges[i].key)
        {
            float f = 0.0f;
            if (!twIniFloat(val, f)) { ++invalid; return; }
            if (twEnvPresent(g_feelRanges[i].env, g_feelRanges[i].env2)) ++envSkipped;
            else
            {
                const float c = twClampF(f, g_feelRanges[i].lo, g_feelRanges[i].hi);
                if (c != f)
                    OSG_NOTICE << "[Tidewater] settings: " << g_feelRanges[i].key << "=" << f
                               << " clamped to " << c << " (allowed "
                               << g_feelRanges[i].lo << ".." << g_feelRanges[i].hi << ")"
                               << std::endl;
                *g_feelRanges[i].dst = c;
                ++applied;
            }
            return;
        }

    struct BK { const char* key; bool* dst; const char* env; };
    static const BK bks[] = {
        { "hud.show", &g_v.showHud, "TW_HUD" },
        { "hud.fps", &g_v.showFps, "TW_HUD" },
        { "feel.invert_x", &g_v.invertX, "TW_INVERTX" },
        { "feel.invert_y", &g_v.invertY, "TW_INVERTY" },
        { "quality.shadows", &g_v.shadows, "TW_SHADOWS" },
        { "quality.ssr", &g_v.ssr, "TW_SSR" },
        { "quality.no_scene_copy", &g_v.noSceneCopy, "TW_NOSCENECOPY" },
        { "quality.no_gbuf", &g_v.noGbuf, "TW_NOGBUF" },
        { "quality.no_shore_sim", &g_v.noShoreSim, "TW_NOSHORESIM" },
        { "quality.no_prog", &g_v.noProg, "TW_NOPROG" },
        { "quality.billboards", &g_v.billboards, "TW_BILLBOARDS" },
        { "quality.show_impostors", &g_v.showImp, "TW_SHOW_IMP" },
        { "audio.muted", &g_v.muted, "TW_MUTE" },
    };
    for (size_t i = 0; i < sizeof(bks) / sizeof(bks[0]); ++i)
        if (full == bks[i].key)
        {
            bool b = false;
            if (!twIniBool(val, b)) { ++invalid; return; }
            if (twEnvPresent(bks[i].env)) ++envSkipped;
            else { *bks[i].dst = b; ++applied; }
            return;
        }

    if (full == "boat.camera_mode")
    {
        int n = 0;
        if (!twIniInt(val, n) || n < 0 || n > 2) { ++invalid; return; }
        if (twEnvPresent("TW_BOATCAM_MODE")) ++envSkipped;
        else { g_v.boatCamMode = n; ++applied; }
        return;
    }
    if (full == "quality.msaa")
    {
        int n = 0;
        if (!twIniInt(val, n) || (n != 0 && n != 2 && n != 4 && n != 8)) { ++invalid; return; }
        if (twEnvPresent("TW_MSAA")) ++envSkipped;
        else { g_v.msaa = n; ++applied; }
        return;
    }
    if (full == "quality.shadow_resolution")
    {
        int n = 0;
        if (!twIniInt(val, n) || (n != 2048 && n != 4096 && n != 8192)) { ++invalid; return; }
        if (twEnvPresent("TW_SHADOW_RES0")) ++envSkipped;
        else { g_v.shadowRes0 = n; ++applied; }
        return;
    }
    ++invalid;   // unknown key: ignored
}

static bool settingsWrite(const char* path)
{
    if (!path || !path[0]) return false;
    const int rw = (g_lastWinW > 0 && g_lastWinH > 0) ? g_lastWinW : g_v.winW;
    const int rh = (g_lastWinW > 0 && g_lastWinH > 0) ? g_lastWinH : g_v.winH;
    char buf[4096];
    std::snprintf(buf, sizeof(buf),
        "# Tidewater settings (Wave 15). Saved automatically by the settings panel (H); delete this\r\n"
        "# file to return to the built-in defaults. --shot / --bake-assets never read or write it.\r\n"
        "# TW_* env, -Fullscreen and TW_RES override these values at launch.\r\n"
        "[display]\r\n"
        "resolution=%dx%d\r\n"
        "fullscreen=%d\r\n"
        "vsync=%d\r\n"
        "[hud]\r\n"
        "show=%d\r\n"
        "fps=%d\r\n"
        "[feel]\r\n"
        "mouse_sensitivity=%.2f\r\n"
        "invert_x=%d\r\n"
        "invert_y=%d\r\n"
        "fov=%.1f\r\n"
        "camera_spring=%.1f\r\n"
        "[boat]\r\n"
        "throttle=%.2f\r\n"
        "steer=%.2f\r\n"
        "chase_follow=%.1f\r\n"
        "camera_mode=%d\r\n"
        "[quality]\r\n"
        "render_scale=%.2f\r\n"
        "msaa=%d\r\n"
        "shadow_resolution=%d\r\n"
        "veg_detail=%.1f\r\n"
        "shadows=%d\r\n"
        "ssr=%d\r\n"
        "motion_blur=%.2f\r\n"
        "no_scene_copy=%d\r\n"
        "no_gbuf=%d\r\n"
        "no_shore_sim=%d\r\n"
        "no_prog=%d\r\n"
        "billboards=%d\r\n"
        "show_impostors=%d\r\n"
        "[audio]\r\n"
        "master_volume=%.2f\r\n"
        "muted=%d\r\n",
        rw, rh, g_v.fullscreen ? 1 : 0, g_v.vsync ? 1 : 0,
        g_v.showHud ? 1 : 0, g_v.showFps ? 1 : 0,
        g_v.mouseSens, g_v.invertX ? 1 : 0, g_v.invertY ? 1 : 0, g_v.fov, g_v.eyeSpring,
        g_v.boatThrottle, g_v.boatSteer, g_v.chaseFollow, g_v.boatCamMode,
        g_v.renderScale, g_v.msaa, g_v.shadowRes0, g_v.vegLod, g_v.shadows ? 1 : 0,
        g_v.ssr ? 1 : 0, g_v.motionBlur, g_v.noSceneCopy ? 1 : 0, g_v.noGbuf ? 1 : 0,
        g_v.noShoreSim ? 1 : 0, g_v.noProg ? 1 : 0, g_v.billboards ? 1 : 0,
        g_v.showImp ? 1 : 0, g_v.masterVolume, g_v.muted ? 1 : 0);

    const std::string tmp = std::string(path) + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f)
    {
        OSG_WARN << "[Tidewater] settings: cannot write " << tmp << " (kept in memory only)"
                 << std::endl;
        return false;
    }
    const size_t n = std::strlen(buf);
    const bool wrote = (std::fwrite(buf, 1, n, f) == n);
    std::fclose(f);
    bool moved = false;
    if (wrote)
    {
#ifdef _WIN32
        moved = (::MoveFileExA(tmp.c_str(), path, MOVEFILE_REPLACE_EXISTING) != 0);
#else
        moved = (std::rename(tmp.c_str(), path) == 0);
#endif
    }
    if (!moved)
    {
        std::remove(tmp.c_str());
        OSG_WARN << "[Tidewater] settings: cannot replace " << path << std::endl;
        return false;
    }
    g_settingsLoaded = true;
    g_settingsDirty = false;
    g_settingsSnapValid = true;
    OSG_NOTICE << "[Tidewater] settings: saved " << n << " bytes -> " << path << std::endl;
    return true;
}

static void loadSettings()
{
    // "Reset to defaults" must mean the built-in (env-seeded) values, not what the file just loaded.
    g_defaults = g_v;
    g_defaultsCaptured = true;
    g_iniWinW = g_iniWinH = 0; g_iniFullscreen = -1; g_iniVsync = -1;
    g_settingsSnapValid = false; g_settingsDirty = false;
    if (!g_settingsPath[0]) return;
    FILE* f = std::fopen(g_settingsPath, "rb");
    if (!f)
    {
        OSG_NOTICE << "[Tidewater] settings: " << g_settingsPath
                   << " not found (built-in defaults)" << std::endl;
        return;
    }
    std::string text;
    char buf[1024];
    while (std::fgets(buf, sizeof(buf), f)) text += buf;
    std::fclose(f);
    if (text.size() > 131072)
    {
        OSG_WARN << "[Tidewater] settings: " << g_settingsPath
                 << " is not a settings file (too large); ignored" << std::endl;
        return;
    }
    int applied = 0, invalid = 0, envSkipped = 0;
    std::string sec;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line))
    {
        const std::string t = twTrimCopy(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t[0] == '[')
        {
            const size_t e = t.find(']');
            if (e != std::string::npos) sec = twTrimCopy(t.substr(1, e - 1));
            continue;
        }
        const size_t eq = t.find('=');
        if (eq == std::string::npos) { ++invalid; continue; }
        const std::string k = twTrimCopy(t.substr(0, eq));
        const std::string v = twTrimCopy(t.substr(eq + 1));
        if (k.empty()) { ++invalid; continue; }
        settingsApplyKey(sec.empty() ? k : sec + "." + k, v, applied, invalid, envSkipped);
    }
    g_settingsLoaded = true;
    OSG_NOTICE << "[Tidewater] settings: loaded " << applied << " key(s) from " << g_settingsPath
               << " (" << invalid << " invalid/unknown ignored, " << envSkipped
               << " overridden by env)" << std::endl;
    OSG_NOTICE << "[Tidewater] settings: resolution=" << g_iniWinW << "x" << g_iniWinH
               << " fullscreen=" << g_iniFullscreen << " vsync=" << g_iniVsync
               << " hud=" << (g_v.showHud ? 1 : 0) << "/" << (g_v.showFps ? 1 : 0)
               << " sens=" << g_v.mouseSens << " fov=" << g_v.fov
               << " throttle=" << g_v.boatThrottle << " steer=" << g_v.boatSteer
               << " chase=" << g_v.chaseFollow << " master=" << g_v.masterVolume << std::endl;
}

static void settingsAutoSave()
{
    if (!g_settingsPath[0]) return;
    const SettingsSnap s = settingsSnap();
    if (!g_settingsSnapValid)
    {
        g_settingsSnap = s;
        g_settingsSnapValid = true;
        return;
    }
    if (!settingsSnapSame(s, g_settingsSnap))
    {
        g_settingsSnap = s;
        g_settingsDirty = true;
        g_settingsDirtyAt = twNowSeconds();
        return;
    }
    if (g_settingsDirty && twNowSeconds() - g_settingsDirtyAt > 0.8)
        settingsWrite(g_settingsPath);
}

static void saveSettingsNow()
{
    if (!g_settingsPath[0])
    {
        OSG_NOTICE << "[Tidewater] settings: nothing to save (shot/bake mode has no settings file)"
                   << std::endl;
        return;
    }
    g_settingsSnap = settingsSnap();
    settingsWrite(g_settingsPath);
}

// Called just before main() returns: if a change has not reached its 0.8 s debounce yet, write it
// now so closing the window right after a slider drag never loses the edit.
static void flushSettingsOnExit()
{
    if (!g_settingsPath[0] || !g_settingsSnapValid) return;
    if (!settingsSnapSame(settingsSnap(), g_settingsSnap)) settingsWrite(g_settingsPath);
}

static const char* infoSettings()
{
    static char b[96];
    if (!g_settingsPath[0]) { std::snprintf(b, sizeof(b), "--"); return b; }
    const char* a = std::strrchr(g_settingsPath, '/');
    const char* c = std::strrchr(g_settingsPath, '\\');
    const char* base = (c && (!a || c > a)) ? c + 1 : (a ? a + 1 : g_settingsPath);
    std::snprintf(b, sizeof(b), "%s%s", base, g_settingsLoaded ? " (已载入)" : " (自动保存)");
    return b;
}

// Current camera position, written by the frame loop and read by the camera page.
static osg::Vec3 g_eyeNow(0.0f, 0.0f, 0.0f);
static bool g_panelShotDone = false;

// Uniforms owned by the renderer. Assigned at state-set build time; apply() writes them every frame.
static osg::ref_ptr<osg::Uniform> u_cloudShell, u_cloudCover;
static osg::ref_ptr<osg::Uniform> u_ev, u_grade, u_bloom, u_chop, u_motionBlur;
static osg::ref_ptr<osg::Uniform> u_sunDir, u_realSunDir, u_sunColor, u_skyZenith, u_skyHorizon;
static osg::ref_ptr<osg::Uniform> u_fogDensity, u_fogColor;
static osg::ref_ptr<osg::Uniform> u_waterDeep, u_waterShallow, u_causticGain, u_foamGain, u_turbidity;
// Physical atmosphere readbacks (atmosphere.inc). Created in applyCommonUniforms() so every
// material sees the same objects; written by twApplyAtmosphere() once per frame.
static osg::ref_ptr<osg::Uniform> u_skyViewParams;   // x = view height km, yz = ref sun xz, w = ready
static osg::ref_ptr<osg::Uniform> u_skyIrr;          // E/PI of the sky hemisphere (G.skyIrradiance)
static osg::ref_ptr<osg::Uniform> u_sunTrans;        // sun transmittance at sea level (G.sunColor / 11)
static osg::ref_ptr<osg::Uniform> u_horizonColor;    // average horizon sky radiance (G.horizonColor)
static osg::ref_ptr<osg::Uniform> u_skyAmbientIrr;   // E/PI of the clear sky + the cloud deck's share
static osg::ref_ptr<osg::Uniform> u_envSH;           // M1: Environment SH9 (clear sky), 9 x vec3
// Water optics (WaterMaterial.params): absorption / scattering coefficients and the SSR switch.
static osg::ref_ptr<osg::Uniform> u_waterAbs, u_waterScat, u_ssr;
static osg::ref_ptr<osg::Uniform> u_inscatter, u_sandK;   // M1 Wave9 in-scatter A/B + sandK baseline
static osg::ref_ptr<osg::Uniform> u_post, u_cirrus, u_bounce, u_shadowOn;
static osg::ref_ptr<osg::Uniform> u_fxaa, u_airhaze;
static osg::ref_ptr<osg::Uniform> u_ambModel;
// Cloud lighting gains (P4) and the cirrus gain (P6). TW_CSUN / TW_CAMB / TW_CPH / TW_CIRG.
static osg::ref_ptr<osg::Uniform> u_cloudSunGain, u_cloudAmbientGain, u_cloudPhase;
static osg::ref_ptr<osg::Uniform> u_cirrusGain;
// Surf: the shore wave field and the numbers the panel moves on it.
static osg::ref_ptr<osg::Uniform> u_period, u_shoreAmp, u_gamma, u_curl, u_spray, u_sheet;
// ---- the knobs that used to be start-up-only debug uniforms. Each one is created at its own
// state-set build site (so the same object is shared) and rewritten by apply() every frame.
static osg::ref_ptr<osg::Uniform> u_waterDebug, u_uwDeepSun, u_uwShafts, u_uwDebug, u_uwOn;
static osg::ref_ptr<osg::Uniform> u_p8tide, u_p8foam, u_p8flow, u_p8alpha;
static osg::ref_ptr<osg::Uniform> u_aoDebug;
static osg::ref_ptr<osg::Uniform> u_reefSun, u_reefAmb, u_reefAlb, u_reefMeadow;
static osg::ref_ptr<osg::Uniform> u_gullScale, u_sprayDebug, u_brkDebug, u_brkPush;
static osg::ref_ptr<osg::Uniform> u_foamDebug, u_terrainDebug, u_swashGain;
static osg::ref_ptr<osg::Uniform> u_oceanTime;   // TW_OCEAN_OFF: FFT/ocean-only clock (main sets it)
static osg::ref_ptr<osg::Uniform> u_waveTime;    // TW_SHORE_OFF: shore wave phase clock (main sets it)
static osg::ref_ptr<osg::Uniform> u_seabed;   // M1 Wave7: TW_SEABED (terrain.frag per-pixel seabed)

// ---------------------------------------------------------------------------- reference cameras
// B7/B8: the 28 named review cameras of reference/src/core/DebugViews.js, copied 1:1. The port's
// frame mapping is P_local = (-x_ref, z_ref, y_ref); the yaw/pitch convention agrees numerically
// between the two frames (local forward = (sin yaw cos pitch, -cos yaw cos pitch, sin pitch)), so
// the pose numbers are used unchanged. `time` seeds timeOfDay (TW_TOD overrides it); the three
// lookSun views do not have a fixed yaw/pitch -- they are aimed at the sun once the view's time
// of day is applied (reference Bench.js:298-305) and then offset by (lookYaw, lookPitch).
struct DbgView
{
    const char* name;
    float px, py, pz;        // reference position (x_ref, y_ref, z_ref)
    float yaw, pitch;        // radians (used directly in the local frame)
    float time;              // time of day, hours
    bool  lookSun;
    float lookYaw, lookPitch; // added to the sun-aimed yaw/pitch (radians)
};

static const DbgView g_dbgViews[] = {
    { "beach",          15.0f,   3.0f,   -58.0f,    (float)M_PI,        -0.08f, 16.2f, false, 0.0f,  0.0f  },
    { "surf",           12.0f,   1.7f,   -44.0f,    (float)M_PI + 0.25f, -0.02f, 16.2f, false, 0.0f,  0.0f  },
    { "surfSide",       40.0f,   2.2f,   -36.0f,    (float)M_PI * 0.62f, -0.08f, 10.5f, false, 0.0f,  0.0f  },
    { "swash",          10.0f,   1.6f,   -49.0f,    (float)M_PI + 0.10f, -0.35f, 16.2f, false, 0.0f,  0.0f  },
    { "sunGlitter",      0.0f,  12.0f,   120.0f,    (float)M_PI * 0.50f, -0.10f, 16.2f, false, 0.0f,  0.0f  },
    { "deepBlue",        0.0f,   3.0f,   200.0f,   -(float)M_PI * 0.50f, -0.06f, 12.5f, false, 0.0f,  0.0f  },
    { "aerial",         60.0f,  95.0f,   140.0f,    (float)M_PI * 0.08f, -0.55f, 15.0f, false, 0.0f,  0.0f  },
    { "shallowSeabed",   8.0f,   1.6f,   -30.0f,    (float)M_PI,        -0.75f, 13.0f, false, 0.0f,  0.0f  },
    { "underwater",    -70.0f,  -2.5f,    50.0f,    (float)M_PI * 0.80f,  0.25f, 13.0f, false, 0.0f,  0.0f  },
    { "waterline",       5.0f,   0.02f,  -10.0f,    (float)M_PI,         0.00f, 14.0f, false, 0.0f,  0.0f  },
    { "sunset",         20.0f,   2.5f,   -50.0f,    (float)M_PI * 1.35f,  0.02f, 18.35f, false, 0.0f,  0.0f  },
    { "sunsetWest",     20.0f,   2.5f,   -50.0f,    2.02f,                0.03f, 18.05f, false, 0.0f,  0.0f  },
    { "pier",           75.0f,   4.0f,   -10.0f,    (float)M_PI * 1.15f, -0.10f, 15.5f, false, 0.0f,  0.0f  },
    { "village",        62.0f,   7.0f,   -62.0f,    0.34f,               -0.12f, 15.5f, false, 0.0f,  0.0f  },
    { "pierShallows",   53.4f,   3.92f,    5.0f,    1.20f,               -0.45f,  9.0f, false, 0.0f,  0.0f  },
    { "pierShallowsE",  56.6f,   3.92f,    5.0f,   -1.20f,               -0.45f, 16.5f, false, 0.0f,  0.0f  },
    { "sunFlare",       15.0f,   3.0f,   -58.0f,    0.0f,                 0.0f,  11.0f, true,  0.18f, -0.08f },
    { "swashFilm",      10.0f,   1.7f,   -44.0f,    0.0f,                 0.0f,  16.2f, true, -0.50f, -1.00f },
    { "swashFilmE",     30.0f,   1.7f,   -39.0f,    0.0f,                 0.0f,  16.2f, true, -0.50f, -0.90f },
    { "swashAbove",     46.08f, 23.35f,  -53.27f,   1.87f,               -0.57f, 16.2f, false, 0.0f,  0.0f  },
    { "palms",         -30.0f,   3.2f,   -58.0f,    (float)M_PI * 0.42f, -0.10f,  9.5f, false, 0.0f,  0.0f  },
    { "tHeadW",       -150.0f,   6.0f,    40.0f,    1.156f,               0.02f, 15.0f, false, 0.0f,  0.0f  },
    { "tLowSun",        60.0f,  95.0f,   140.0f,    (float)M_PI * 0.08f, -0.35f, 17.6f, false, 0.0f,  0.0f  },
    { "tValley",        35.0f,  16.0f,  -175.0f,    0.10f,                0.12f, 10.0f, false, 0.0f,  0.0f  },
    { "tSummit",       -60.0f, 300.0f,  -470.0f,    (float)M_PI * 1.02f, -0.35f, 16.0f, false, 0.0f,  0.0f  },
    { "tStacks",      -240.0f,   8.0f,   300.0f,    0.15f,               -0.05f, 16.5f, false, 0.0f,  0.0f  },
    { "tCove",        -160.0f,   2.2f,   -30.0f,    1.35f,               -0.08f, 10.5f, false, 0.0f,  0.0f  },
    { "tMorning",       18.0f,   3.0f,   -60.0f,    0.20f,                0.05f,  7.2f, false, 0.0f,  0.0f  },
};
static const int g_dbgViewCount = (int)(sizeof(g_dbgViews) / sizeof(g_dbgViews[0]));
static const DbgView* findDbgView(const char* name)
{
    if (!name || !name[0]) return 0;
    for (int i = 0; i < g_dbgViewCount; ++i)
        if (std::strcmp(g_dbgViews[i].name, name) == 0) return &g_dbgViews[i];
    return 0;
}

// Hooks into the renderer. Set once during scene construction; the panel only ever calls these.
static void (*cbFov)() = 0;
static void (*cbSpectrum)() = 0;
static void (*cbReset)() = 0;
static void (*cbFreeCam)() = 0;
// Audio tab sync, implemented in shell.inc (after audio.inc); apply() calls it every frame.
static void (*cbAudioSync)() = 0;
// Display/window glue (Wave 14, ux5): declared here, assigned in tidewater_main.cpp next to
// cbFov/cbFreeCam (the glue calls twWindow::* from window.inc). The panel only ever talks to these,
// so a build without window.inc still compiles and the display rows simply show "—".
static void (*cbSetResolution)(int, int) = 0;   // twWindow::setResolution
static void (*cbSetFullscreen)(bool) = 0;       // twWindow::setFullscreen
static bool (*cbSetVSync)(bool) = 0;            // twWindow::setVSync -> applied?
static void (*cbDisplaySync)() = 0;             // read twWindow state into g_v.fullscreen/vsync/win/out/desk

// ---------------------------------------------------------------------------- environment
// Every TW_* this build accepts as a *value* seeds the same field the panel edits. Called once at
// start-up, before the scene is built, so the start-up-only settings (shadow-map size, pass
// toggles, which props exist) read the same numbers the panel shows.
static void readEnv()
{
    struct F { const char* name; float* dst; };
    const F floats[] = {
        { "TW_TS",          &g_v.timeScale },
        { "TW_BLOOM",       &g_v.bloom },
        { "TW_AO",          &g_v.ao },
        { "TW_SHAFTS",      &g_v.shafts },
        { "TW_SHARPEN",     &g_v.sharpen },
        { "TW_FLARE",       &g_v.flare },
        { "TW_DROPLETS",    &g_v.droplets },
        { "TW_FXAA",        &g_v.fxaa },
        { "TW_TAA",         &g_v.taa },
        { "TW_TAA_WEIGHT",  &g_v.taaWeight },
        { "TW_TAAJITTER",   &g_v.taaJitter },
        { "TW_TAA_SIGMA",   &g_v.taaSigma },
        { "TW_TAAU",        &g_v.taaU },
        { "TW_AIRHAZE",     &g_v.airhaze },
        { "TW_BOUNCE",      &g_v.bounce },
        { "TW_AMB",         &g_v.ambientModel },
        { "TW_EV",          &g_v.exposure },
        { "TW_CIRRUS",      &g_v.cirrus },
        { "TW_CIRG",        &g_v.cirrusGain },
        { "TW_SHOREAMP",    &g_v.waveHeight },
        { "TW_WAVEAMP",     &g_v.waveAmp },
        { "TW_SHOREPERIOD", &g_v.wavePeriod },
        { "TW_GAMMA",       &g_v.breakGamma },
        { "TW_CURL",        &g_v.curl },
        { "TW_SPRAY",       &g_v.spray },
        { "TW_LIPSHEET",    &g_v.lipSheet },
        { "TW_WHITECAPS",   &g_v.whitecaps },
        { "TW_HAZE",        &g_v.haze },
        { "TW_CB",          &g_v.cloudBase },
        { "TW_CT",          &g_v.cloudThick },
        { "TW_CC",          &g_v.cloudCover },
        { "TW_CCGATE",      &g_v.cloudCoverGate },
        { "TW_CSUN",        &g_v.cloudSunGain },
        { "TW_CAMB",        &g_v.cloudAmbientGain },
        { "TW_TURBIDITY",   &g_v.turbidity },
        { "TW_INSCATTER",   &g_v.inscatter },
        { "TW_SANDK",       &g_v.sandK },
        { "TW_SWASHGAIN",   &g_v.swashGain },
        { "TW_BRK_PUSH",    &g_v.brkPush },
        { "TW_OCEAN_OFF",   &g_v.oceanOff },
        { "TW_SHORE_OFF",   &g_v.shoreOff },
        { "TW_UW_SHAFTS",   &g_v.uwShafts },
        { "TW_UW_DEEPSUN",  &g_v.uwDeepSun },
        { "TW_UW_DEBUG",    &g_v.uwDebug },
        { "TW_AO_DEBUG",    &g_v.aoDebug },
        { "TW_WATER_DEBUG", &g_v.waterDebug },
        { "TW_TERRAIN_DEBUG", &g_v.terrainDebug },
        { "TW_SEABED",      &g_v.seabed },
        { "TW_SPRAY_DEBUG", &g_v.sprayDebug },
        { "TW_BRK_DEBUG",   &g_v.brkDebug },
        { "TW_P8_TIDE",     &g_v.p8Tide },
        { "TW_P8_FOAM",     &g_v.p8Foam },
        { "TW_P8_FLOW",     &g_v.p8Flow },
        { "TW_P8_ALPHA",    &g_v.p8Alpha },
        { "TW_REEFSUN",     &g_v.reefSun },
        { "TW_REEFAMB",     &g_v.reefAmb },
        { "TW_REEFALB",     &g_v.reefAlb },
        { "TW_REEFMEADOW",  &g_v.reefMeadow },
        { "TW_LOD",         &g_v.vegLod },
        { "TW_PALMWIND",    &g_v.palmWind },
        { "TW_GRASSLODQ",   &g_v.grassLodQ },
        { "TW_GRASSOWNCUT", &g_v.grassOwnCut },
        { "TW_NIGHT",       &g_v.nightForce },
        { "TW_STAR",        &g_v.starGain },
        { "TW_MOON",        &g_v.moonGain },
        { "TW_NIGHTFILL",   &g_v.nightFill },
        { "TW_LOCAL_STRENGTH", &g_v.localStrength },
        // Wave 14 (ux5): feel knobs. All neutral values = the old behaviour; used for A/B evidence.
        { "TW_FOV",         &g_v.fov },
        { "TW_MOUSESENS",   &g_v.mouseSens },
        { "TW_EYESPRING",   &g_v.eyeSpring },
        { "TW_BOATTHROTTLE", &g_v.boatThrottle },
        { "TW_BOATSTEER",   &g_v.boatSteer },
        { "TW_CHASEFOLLOW", &g_v.chaseFollow },
    };
    for (size_t i = 0; i < sizeof(floats) / sizeof(floats[0]); ++i)
        if (const char* e = std::getenv(floats[i].name)) *floats[i].dst = (float)std::atof(e);

    // Wave 16 (ux7): env overrides share the panel ranges with the settings file. TW_FOV=500 or
    // TW_MOUSESENS=99 now clamp to 90 / 2.5 (and say so) instead of reaching the projection / look
    // code. In-range values -- every default and every documented A/B -- are left bit-for-bit.
    for (size_t i = 0; i < sizeof(g_feelRanges) / sizeof(g_feelRanges[0]); ++i)
    {
        float& v = *g_feelRanges[i].dst;
        const float c = twClampF(v, g_feelRanges[i].lo, g_feelRanges[i].hi);
        if (c != v)
        {
            OSG_NOTICE << "[Tidewater] " << g_feelRanges[i].env << "=" << v << " clamped to " << c
                       << " (allowed " << g_feelRanges[i].lo << ".." << g_feelRanges[i].hi << ")"
                       << std::endl;
            v = c;
        }
    }

    if (const char* e = std::getenv("TW_CPH")) std::sscanf(e, "%f,%f", &g_v.cloudPhaseX, &g_v.cloudPhaseY);
    if (const char* e = std::getenv("TW_NCPH")) std::sscanf(e, "%f,%f", &g_v.nightCloudShiftX, &g_v.nightCloudShiftY);
    if (const char* e = std::getenv("TW_NCSHIFT")) std::sscanf(e, "%f,%f", &g_v.nightCloudYawDeg, &g_v.nightCloudPitchDeg);
    if (const char* e = std::getenv("TW_NHGLOW")) g_v.nightHorizonGlow = (float)std::atof(e);
    if (const char* e = std::getenv("TW_NHFILL")) g_v.nightHorizonFill = (float)std::atof(e);
    if (const char* e = std::getenv("TW_SHADOWS"))   g_v.shadows = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_SBIAS"))     g_v.shadowRefBias = (float)std::atof(e);
    if (const char* e = std::getenv("TW_CLOUDSH"))   g_v.cloudInShadow = (float)std::atof(e);
    if (const char* e = std::getenv("TW_SHADOW_RES0")) g_v.shadowRes0 = std::atoi(e);
    if (const char* e = std::getenv("TW_MSAA"))        g_v.msaa = std::max(0, std::atoi(e));
    if (const char* e = std::getenv("TW_BOATCAM_MODE")) g_v.boatCamMode = std::atoi(e);
    if (const char* e = std::getenv("TW_WAKE"))        g_v.wake = std::atoi(e);
    if (const char* e = std::getenv("TW_BOATMAT"))     g_v.boatMat = std::atoi(e);
    if (const char* e = std::getenv("TW_RENDERSCALE"))  g_v.renderScale = (float)std::atof(e);
    if (const char* e = std::getenv("TW_MOTIONBLUR"))   g_v.motionBlur = (float)std::atof(e);
    if (const char* e = std::getenv("TW_MB"))           g_v.motionBlur = (float)std::atof(e);
    if (const char* e = std::getenv("TW_FOAM_DEBUG")) g_v.foamDebug = (e[0] == '1');
    if (const char* e = std::getenv("TW_UW_OFF"))     g_v.underwater = (e[0] != '1');
    if (const char* e = std::getenv("TW_ADAPT"))      g_v.adaptMode = std::atoi(e);
    if (const char* e = std::getenv("TW_BLOOMLEVELS")) g_v.bloomLevels = std::atoi(e);
    if (const char* e = std::getenv("TW_MASTER"))     g_v.masterVolume = (float)std::atof(e);
    if (const char* e = std::getenv("TW_MUTE"))       g_v.muted = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_INVERTX"))    g_v.invertX = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_INVERTY"))    g_v.invertY = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_HUD"))        { g_v.showHud = (e[0] != '0'); g_v.showFps = (e[0] != '0'); }
    if (const char* e = std::getenv("TW_P8_TIDE"))    g_v.p8Tide = (float)std::atof(e);
    if (const char* e = std::getenv("TW_NOSCENECOPY")) g_v.noSceneCopy = (e[0] == '1');
    if (const char* e = std::getenv("TW_NOGBUF"))      g_v.noGbuf = (e[0] == '1');
    if (const char* e = std::getenv("TW_NOSHORESIM"))  g_v.noShoreSim = (e[0] == '1');
    if (const char* e = std::getenv("TW_NOPROG"))      g_v.noProg = (e[0] == '1');
    if (const char* e = std::getenv("TW_SSR"))         g_v.ssr = (e[0] != '0');
    if (const char* e = std::getenv("TW_BILLBOARDS"))  g_v.billboards = (e[0] == '1');
    if (const char* e = std::getenv("TW_SHOW_IMP"))    g_v.showImp = (e[0] == '1');
    if (const char* e = std::getenv("TW_BROADLEAF"))   g_v.broadleaf = (e[0] != '0');
    if (const char* e = std::getenv("TW_PALMFAR"))     g_v.palmFar = (e[0] != '0');
    if (const char* e = std::getenv("TW_DEBUG_CAM"))   g_v.debugCam = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_LOCAL"))       g_v.localLights = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_FLASH"))       g_v.flashlight = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_MARK"))        g_v.mark = (e[0] == '1');
    if (const char* e = std::getenv("TW_CULLDBG"))     g_v.cullDbg = (e[0] == '1');
    if (const char* e = std::getenv("TW_PROFLOG"))     g_v.proLog = (e[0] == '1');
    if (const char* e = std::getenv("TW_GULL_BIG"))    g_v.gullBig = true;
    if (const char* e = std::getenv("TW_GULL_LOW"))    g_v.gullBig = false;
    if (const char* e = std::getenv("TW_LIFE_BIG"))    g_v.lifeBig = true;
    if (const char* e = std::getenv("TW_NOFISH"))      g_v.showFish = false;
    if (const char* e = std::getenv("TW_NOWHALE"))     g_v.showWhale = false;
    if (const char* e = std::getenv("TW_NOSNOW"))      g_v.showSnow = false;
    if (const char* e = std::getenv("TW_NOREEF"))      g_v.showReef = false;
    if (const char* e = std::getenv("TW_NOGULLS"))     g_v.showGulls = false;
    if (const char* e = std::getenv("TW_BIRDS"))       g_v.showGulls = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_SHADOWBLOBS")) g_v.showShadowBlobs = (std::atoi(e) != 0);
    if (const char* e = std::getenv("TW_NOREST"))      g_v.birdRest = (std::atoi(e) == 0);
    if (const char* e = std::getenv("TW_NOBIRDS"))     g_v.showShorebirds = false;
    if (const char* e = std::getenv("TW_NOCRABS"))     g_v.showCrabs = false;
    if (const char* e = std::getenv("TW_NOBOAT"))      g_v.showBoat = false;
    if (const char* e = std::getenv("TW_NOSPRAY"))     g_v.showSpray = false;
    if (const char* e = std::getenv("TW_NOFLOAT"))     g_v.floatBody = false;
    // B8: TW_DBGVIEW=<name> seeds the review camera's time of day (reference DebugViews.js `time`).
    // The camera pose itself is applied in tidewater_main.cpp; TW_TOD below overrides this time so
    // an explicit time always wins.
    if (const char* e = std::getenv("TW_DBGVIEW"))
    {
        const DbgView* dv = findDbgView(e);
        if (dv)
        {
            g_v.timeOfDay = dv->time;
            g_v.advance = false;
        }
    }
    // TW_TOD seeds the clock and FREEZES it: that is its screenshot semantics ("render this time of
    // day, deterministically"). Without it the clock runs at the reference's 0.05 h/s.
    if (const char* e = std::getenv("TW_TOD"))
    {
        g_v.timeOfDay = (float)std::atof(e);
        g_v.advance = false;
    }
    g_timeScale = g_v.timeScale;
}

// ---------------------------------------------------------------------------- sun
// Exact reference solar position (src/sky/Sky.js: sunDirectionFromTime, latitude 24 deg N,
// declination 6 deg). Measured against the running reference
// (app.atmosphere.sunDir = (-0.8861, 0.4550, 0.0882) at 16.2 h, Y-up) the local sun used to end up
// on the *opposite* side of the sky: every azimuth-dependent term (sky gradient, the sun's forward
// scatter, ground bounce, shadows) was sampling the anti-solar quarter. The mapping below is the
// same one twWorldX() uses for positions: local = (-x_ref, z_ref, y_ref). sunAzimuth stays at 0.
static void applySunPath()
{
    const float phi = 24.0f * (float)M_PI / 180.0f;
    const float dec = 6.0f * (float)M_PI / 180.0f;
    const float H = (g_v.timeOfDay - 12.0f) * 15.0f * (float)M_PI / 180.0f;
    float east  = -std::cos(dec) * std::sin(H);
    float north = std::cos(phi) * std::sin(dec) - std::sin(phi) * std::cos(dec) * std::cos(H);
    float up    = std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(H);
    osg::Vec3 dir(-east, -north, up);
    dir.normalize();
    // The panel still lets the whole daily path be turned about the vertical (App.js updateSun
    // applies the same rotation). The reference default is 0.
    if (g_v.sunAzimuth != 0.0f)
    {
        const float a = g_v.sunAzimuth * (float)M_PI / 180.0f;
        const float ca = std::cos(a), sa = std::sin(a);
        dir.set(dir.x() * ca - dir.y() * sa, dir.x() * sa + dir.y() * ca, dir.z());
    }
    // M2 N1: the real sun goes to twRealSunDir (the sky LUT, the sun disk and the twilight terms);
    // sunDir is the KEY light: the sun until it is below -0.07, then the moon (App.js:450-456).
    // twApplyAtmosphere() rewrites both every frame (and applies TW_NIGHT's forced moon key).
    if (u_realSunDir.valid()) u_realSunDir->set(dir);
    {
        osg::Vec3 moon(-dir.x(), -dir.y(), std::fabs(dir.z()) * 0.8f + 0.25f);
        moon.normalize();
        if (u_sunDir.valid()) u_sunDir->set((dir.z() > -0.07f) ? dir : moon);
    }
    // sunColor / skyZenith / skyHorizon / fogColor / the sky-view LUT all come from the physical
    // atmosphere now; twApplyAtmosphere() in tidewater_main.cpp derives them from this direction.
}

// Wave height and whitecaps are multipliers the ocean shader reads directly.
static void applySpectrum()
{
    if (cbSpectrum) cbSpectrum();
}

// ---------------------------------------------------------------------------- sea state presets
// The reference's four Conditions presets (src/ui/AppUI.js SEA): each one moves the whole sea
// state, including the surf -- waves and period -- not just the wind. Breezy is identical to the
// reference values (wind 7 / fetch 120 / chop 0.90 / swell 0.48 / surf 0.34 / period 9 / caps 0.5).
struct SeaPreset { float wind, fetch, chop, swell, surf, period, whitecaps; };
static const SeaPreset g_seaPresets[4] = {
    {  3.5f,   40.0f, 0.75f, 0.28f, 0.18f, 11.0f, 0.20f },   // 平静 Calm
    {  7.0f,  120.0f, 0.90f, 0.48f, 0.34f,  9.0f, 0.50f },   // 微风 Breezy
    { 12.0f,  300.0f, 1.05f, 0.68f, 0.56f,  8.5f, 0.75f },   // 涌浪 Choppy
    { 20.0f,  900.0f, 1.20f, 1.00f, 0.90f, 12.0f, 1.00f },   // 风暴 Storm
};

// B7: the chip highlight is DERIVED from the current values instead of being a sticky index that
// only presetSea() wrote. Dragging any sea-state slider off a preset clears the highlight, and
// putting every value back on a preset lights it again. Tolerances are half the smallest slider
// step (wind 0.1, chop/swell/surf/whitecaps 0.01, period 0.1; fetch is logarithmic, ~0.5 %).
static int presetMatch()
{
    for (int i = 0; i < 4; ++i)
    {
        const SeaPreset& p = g_seaPresets[i];
        const float fetchTol = std::max(0.5f, p.fetch * 0.005f);
        if (std::fabs(g_v.wind - p.wind) < 0.051f
            && std::fabs(g_v.fetch - p.fetch) < fetchTol
            && std::fabs(g_v.chop - p.chop) < 0.0051f
            && std::fabs(g_v.swell - p.swell) < 0.0051f
            && std::fabs(g_v.waveHeight - p.surf) < 0.0051f
            && std::fabs(g_v.wavePeriod - p.period) < 0.051f
            && std::fabs(g_v.whitecaps - p.whitecaps) < 0.0051f)
            return i;
    }
    return -1;
}

static void presetSea(int idx)
{
    if (idx < 0 || idx > 3) return;
    const SeaPreset& p = g_seaPresets[idx];
    g_v.wind = p.wind;
    g_v.fetch = p.fetch;
    g_v.chop = p.chop;
    g_v.swell = p.swell;
    g_v.waveHeight = p.surf;
    g_v.wavePeriod = p.period;
    g_v.whitecaps = p.whitecaps;
    applySpectrum();
}

// ---------------------------------------------------------------------------- panel
#ifdef _WIN32
#include "panel.inc"

static const char* infoFps()
{
    static char b[32];
    std::snprintf(b, sizeof(b), "%d", (int)(g_fps + 0.5f));
    return b;
}

static const char* infoCpu()
{
    static char b[32];
    std::snprintf(b, sizeof(b), "%.2f ms", g_cpuMs);
    return b;
}

static const char* infoSize()
{
    static char b[48];
    std::snprintf(b, sizeof(b), "%d x %d", g_renderW, g_renderH);
    return b;
}

static const char* infoEye()
{
    static char b[64];
    std::snprintf(b, sizeof(b), "%.1f, %.1f, %.1f", g_eyeNow.x(), g_eyeNow.y(), g_eyeNow.z());
    return b;
}

static const char* infoHeight()
{
    static char b[32];
    std::snprintf(b, sizeof(b), "%.1f m", g_eyeNow.z());
    return b;
}

static const char* infoClock()
{
    static char b[16];
    const int mins = (int)std::floor(g_v.timeOfDay * 60.0f + 0.5f);
    std::snprintf(b, sizeof(b), "%02d:%02d", (mins / 60) % 24, mins % 60);
    return b;
}

// ---- Wave 14 (ux5): 显示 / 操作手感 helpers --------------------------------------------------
// Resolution presets the panel offers (all 16:9; the table itself is at the top, next to the
// settings validation that shares it). twWindow::setResolution() takes the client size; fullscreen
// is the desktop (2560x1440 here) and the internal output is fixed at the desktop size in
// interactive mode, so only the present size changes (perf4's window.inc).
static int g_resSel = -1;

static const char* infoWindow()
{
    static char b[64];
    if (g_v.winW > 0 && g_v.winH > 0)
        std::snprintf(b, sizeof(b), "%d x %d%s", g_v.winW, g_v.winH,
                      g_v.fullscreen ? " (全屏)" : "");
    else std::snprintf(b, sizeof(b), "--");
    return b;
}

static const char* infoOutput()
{
    static char b[80];
    if (g_v.outW > 0 && g_v.outH > 0)
    {
        if (g_renderW > 0 && (g_renderW != g_v.outW || g_renderH != g_v.outH))
            std::snprintf(b, sizeof(b), "%d x %d (场景 %d x %d)", g_v.outW, g_v.outH,
                          g_renderW, g_renderH);
        else
            std::snprintf(b, sizeof(b), "%d x %d", g_v.outW, g_v.outH);
    }
    else std::snprintf(b, sizeof(b), "--");
    return b;
}

static const char* infoDesktop()
{
    static char b[40];
    if (g_v.deskW > 0 && g_v.deskH > 0) std::snprintf(b, sizeof(b), "%d x %d", g_v.deskW, g_v.deskH);
    else std::snprintf(b, sizeof(b), "--");
    return b;
}

static const char* infoFpsCpu()
{
    static char b[48];
    std::snprintf(b, sizeof(b), "%d fps / %.1f ms", (int)(g_fps + 0.5f), g_cpuMs);
    return b;
}

static void syncResSel()
{
    int sel = -1;
    for (int i = 0; i < kResCount; ++i)
        if (g_v.winW == kResPresets[i][0] && g_v.winH == kResPresets[i][1]) { sel = i; break; }
    g_resSel = sel;
}

static void applyResolution()
{
    if (g_resSel < 0 || g_resSel >= kResCount) return;
    const int w = kResPresets[g_resSel][0], h = kResPresets[g_resSel][1];
    if (cbSetResolution) cbSetResolution(w, h);
    OSG_NOTICE << "[Tidewater] display: resolution -> " << w << "x" << h
               << (cbSetResolution ? "" : " (no window glue)") << std::endl;
}

static void applyFullscreen()
{
    if (cbSetFullscreen) cbSetFullscreen(g_v.fullscreen);
    OSG_NOTICE << "[Tidewater] display: fullscreen " << (g_v.fullscreen ? "on" : "off")
               << (cbSetFullscreen ? "" : " (no window glue)") << std::endl;
}

static void applyVSync()
{
    bool ok = false;
    if (cbSetVSync) ok = cbSetVSync(g_v.vsync);
    if (!ok) g_v.vsync = false;
    OSG_NOTICE << "[Tidewater] display: vsync " << (g_v.vsync ? "on" : "off")
               << (ok ? "" : " (not applied)") << std::endl;
}

// "恢复默认手感": the neutral values that reproduce the pre-Wave-14 behaviour exactly. Display
// (fullscreen / vsync) goes back to windowed / off; window size and all renderer settings stay.
static void resetFeel()
{
    g_v.mouseSens = 1.0f;
    g_v.invertX = false; g_v.invertY = false;
    g_v.fov = 62.0f;
    g_v.eyeSpring = 6.0f;
    g_v.boatThrottle = 1.0f; g_v.boatSteer = 1.0f;
    g_v.chaseFollow = 6.0f;
    g_v.showHud = true; g_v.showFps = true;
    if (cbFov) cbFov();
    if (cbSetFullscreen) { g_v.fullscreen = false; cbSetFullscreen(false); }
    if (cbSetVSync) { g_v.vsync = false; cbSetVSync(false); }
    OSG_NOTICE << "[Tidewater] feel: reset to defaults (sens 1.00, FOV 62, invert off, "
                  "eyeSpring 6.0, throttle/steer 1.0, chase 6.0, HUD/fps on, windowed, vsync off)"
               << std::endl;
}

// Audio tab: the live mixer state and the panel<->M-key sync, implemented in shell.inc (which is
// included after audio.inc; this file is included before it). Declared here so populate()/apply()
// can reference them.
static const char* infoAudioMaster();
static const char* infoAudioMuted();
static void syncAudioUi();

static bool g_panelBuilt = false;

static void callFov() { if (cbFov) cbFov(); }
static void callFreeCam() { if (cbFreeCam) cbFreeCam(); }

static void resetAll()
{
    g_v = g_defaults;
    // Display state is runtime, not a renderer setting: reset the feel/overlay toggles and put the
    // window back to windowed / vsync off (the renderer fields above are already restored).
    g_v.showHud = true; g_v.showFps = true;
    // Wave 15 (ux6): also return to the launch windowed preset (env/TW_RES-seeded default) so
    // "恢复默认设置" really resets resolution too. The saved resolution follows on the next save.
    if (g_defWinW >= 320 && g_defWinH >= 200 && cbSetResolution)
    {
        g_lastWinW = g_defWinW; g_lastWinH = g_defWinH;
        cbSetResolution(g_defWinW, g_defWinH);
    }
    if (cbSetFullscreen) { g_v.fullscreen = false; cbSetFullscreen(false); }
    if (cbSetVSync) { g_v.vsync = false; cbSetVSync(false); }
    applySunPath();
    applySpectrum();
    if (cbFov) cbFov();
}

// Wave 15 (ux6): "恢复默认设置" writes the defaults straight back to tidewater_settings.ini so the
// reset survives a restart immediately (the normal auto-save path would also pick it up).
static void resetAllAndSave()
{
    resetAll();
    saveSettingsNow();
}

// ---------------------------------------------------------------------------- fonts
// Chinese needs a CJK face with a full glyph set; the mono face is for the numbers only, exactly
// like the reference (its values use --tw-mono). Segoe UI has no CJK coverage, which is why the old
// panel drew every Chinese label as tofu.
static FontFamily* g_cjkFam = 0;
static FontFamily* g_monoFam = 0;

static Font* makeFont(FontFamily* fam, float px, int style)
{
    return new Font(fam, px * g_scale, style, UnitPixel);
}

static void ensureFonts()
{
    if (g_fLabel) return;
    const wchar_t* cjk[] = { L"Microsoft YaHei UI", L"Microsoft YaHei", L"微软雅黑",
                             L"Noto Sans CJK SC", L"SimHei", L"Tahoma" };
    for (size_t i = 0; i < sizeof(cjk) / sizeof(cjk[0]); ++i)
    {
        g_cjkFam = new FontFamily(cjk[i]);
        if (g_cjkFam->IsAvailable()) break;
        delete g_cjkFam;
        g_cjkFam = 0;
    }
    if (!g_cjkFam) g_cjkFam = new FontFamily(L"Tahoma");
    g_monoFam = new FontFamily(L"Consolas");
    if (!g_monoFam->IsAvailable()) { delete g_monoFam; g_monoFam = g_cjkFam; }

    g_fLabel   = makeFont(g_cjkFam, 13.0f, FontStyleRegular);
    g_fValue   = makeFont(g_monoFam, 12.5f, FontStyleRegular);
    g_fSmall   = makeFont(g_cjkFam, 10.5f, FontStyleRegular);
    g_fTitle   = makeFont(g_cjkFam, 17.0f, FontStyleRegular);
    g_fSection = makeFont(g_cjkFam, 13.0f, FontStyleRegular);
    g_fSub     = makeFont(g_cjkFam, 10.5f, FontStyleRegular);
    g_fNav     = makeFont(g_cjkFam, 12.5f, FontStyleRegular);
}

// ---------------------------------------------------------------------------- pages
static int g_adaptSel = 0;
static int g_shadowSel = 1;
static int g_lodSel = 0;
static int g_msaaSel = 2;   // 0 off / 1 2x / 2 4x / 3 8x

static void populate()
{
    g_items.clear();
    g_tabFirst.clear();
    // Display rows read the live window state; sync once before the panel tree is built so the
    // resolution chips and the 全屏/垂直同步 toggles open on the real values (and the defaults are
    // the neutral windowed / vsync-off state).
    if (cbDisplaySync) cbDisplaySync();
    syncResSel();

    // ============================================================ Ocean
    // Mirrors src/ui/AppUI.js: tab Ocean, folders "Sea state" (with the reference's four
    // Conditions presets) and "Water".
    g_tabFirst.push_back((int)g_items.size());
    {
        static const char* const cond[] = { "平静", "微风", "起浪", "风暴" };
        folder("海况");
        chips(cond, 4, presetSea);
        slider("风速", &g_v.wind, 0.5f, 30.0f, 0.1f, 1, "m/s", false, applySpectrum);
        slider("风向", &g_v.windDir, 0.0f, 360.0f, 1.0f, 4, "", false, applySpectrum);
        slider("风区长度", &g_v.fetch, 5.0f, 2000.0f, 0.0f, 2, "km", true, applySpectrum);
        slider("碎浪度", &g_v.chop, 0.0f, 1.6f, 0.01f);
        slider("涌浪", &g_v.swell, 0.0f, 2.0f, 0.01f, 0, "", false, applySpectrum);
        slider("白浪", &g_v.whitecaps, 0.0f, 1.0f, 0.01f, 3);
        folder("水体");
        slider("清澈度", &g_v.clarity, 0.3f, 2.0f, 0.01f);
        slider("浑浊度", &g_v.turbidity, 0.0f, 0.6f, 0.01f);
    }

    // ============================================================ Shore
    g_tabFirst.push_back((int)g_items.size());
    {
        folder("近岸浪");
        slider("浪高", &g_v.waveHeight, 0.0f, 1.4f, 0.01f, 5);
        // PORT-ONLY A/B row (not in the reference): FFT amplitude multiplier TW_WAVEAMP.
        // 1.0 = the reference default image. "Wave height" above is reference shore-only and does
        // not touch the FFT; this row is the isolated open-sea knob for A/B testing.
        slider("浪幅", &g_v.waveAmp, 0.25f, 3.0f, 0.01f, 0, "倍");
        slider("浪周期", &g_v.wavePeriod, 5.0f, 16.0f, 0.1f, 1, "s");
        slider("破碎水深比", &g_v.breakGamma, 0.5f, 1.1f, 0.01f);
        slider("卷浪", &g_v.curl, 0.0f, 1.5f, 0.01f);
        slider("水雾", &g_v.spray, 0.0f, 2.0f, 0.01f);
        slider("浪唇水膜", &g_v.lipSheet, 0.0f, 1.5f, 0.01f);
        folder("焦散");
        slider("焦散强度", &g_v.caustics, 0.0f, 2.0f, 0.01f);
        folder("海岸细节");
        slider("冲流增益", &g_v.swashGain, 0.5f, 3.0f, 0.05f);
        slider("破浪推力", &g_v.brkPush, 0.8f, 1.6f, 0.01f);
        folder("海岸生物");
        toggle("海鸥", &g_v.showGulls, 0, true);
        toggle("岸鸟", &g_v.showShorebirds, 0, true);
        toggle("螃蟹", &g_v.showCrabs, 0, true);
        toggle("接触阴影", &g_v.showShadowBlobs, 0, true);
    }

    // ============================================================ Sky
    // AppUI.js: tab Sky, folders "Sun" (time of day, azimuth, advance time, time speed) and
    // "Atmosphere" (cloud cover, cirrus, haze, sun shafts, air particles, exposure).
    g_tabFirst.push_back((int)g_items.size());
    {
        folder("太阳");
        slider("时刻", &g_v.timeOfDay, 0.0f, 24.0f, 0.0f, 6, "", false, applySunPath);
        slider("太阳方位角", &g_v.sunAzimuth, -180.0f, 180.0f, 1.0f, 4, "", false, applySunPath);
        toggle("时间推进", &g_v.advance);
        slider("时间流速", &g_v.timeSpeed, 0.002f, 1.0f, 0.0f, 7, "h/s", true);
        folder("大气");
        slider("云量", &g_v.cloudCover, 0.0f, 1.0f, 0.01f, 3);
        slider("卷云", &g_v.cirrus, 0.0f, 1.0f, 0.01f, 3);
        slider("雾霾", &g_v.haze, 0.0f, 4.0f, 0.05f);
        slider("阳光光柱", &g_v.shafts, 0.0f, 3.0f, 0.05f);
        slider("曝光", &g_v.exposure, -3.0f, 3.0f, 0.1f, 1, "EV");
        folder("云层调校");
        slider("卷云增益", &g_v.cirrusGain, 0.0f, 3.0f, 0.01f);
        slider("云底高度", &g_v.cloudBase, 1500.0f, 8000.0f, 10.0f, 9);
        slider("云层厚度", &g_v.cloudThick, 1000.0f, 9000.0f, 10.0f, 9);
        slider("云层日照增益", &g_v.cloudSunGain, 0.0f, 1.5f, 0.01f);
        slider("云层环境光增益", &g_v.cloudAmbientGain, 0.0f, 6.0f, 0.01f);
        slider("云相位 X", &g_v.cloudPhaseX, 0.0f, 6000.0f, 10.0f, 9);
        slider("云相位 Y", &g_v.cloudPhaseY, 0.0f, 6000.0f, 10.0f, 9);
    }

    // ============================================================ Camera
    g_tabFirst.push_back((int)g_items.size());
    {
        static const char* const adapt[] = { "即时", "平滑", "锁定" };
        g_adaptSel = std::min(2, std::max(0, g_v.adaptMode));
        static const char* const camModes[] = { "关闭", "第三人称", "第一人称" };
        folder("视角");
        selectRow("船只视角", &g_v.boatCamMode, camModes, 3);
        // 视野（FOV） moved to the 显示页 > 操作手感 group in Wave 14 (ux5); the range is now the
        // requested 60..90 deg (default 62 = unchanged).
        button("自由相机（F）", callFreeCam);
        selectRow("人眼适应", &g_adaptSel, adapt, 3, []() { g_v.adaptMode = g_adaptSel; });
        folder("当前镜头");
        infoRow("相机位置", infoEye);
        infoRow("相机高度", infoHeight);
        infoRow("太阳时刻", infoClock);
    }

    // ============================================================ Effects
    // AppUI.js: tab Effects, folder "Post-processing" with these exact sliders.
    g_tabFirst.push_back((int)g_items.size());
    {
        folder("后期处理");
        slider("环境光遮蔽（AO）", &g_v.ao, 0.0f, 1.5f, 0.01f);
        slider("反弹光（SSGI）", &g_v.bounce, 0.0f, 2.0f, 0.01f);
        slider("锐化", &g_v.sharpen, 0.0f, 1.0f, 0.01f);
        slider("泛光（Bloom）", &g_v.bloom, 0.0f, 0.3f, 0.005f, 7);
        slider("镜头光晕", &g_v.flare, 0.0f, 2.0f, 0.05f);
        slider("饱和度", &g_v.saturation, 0.5f, 1.5f, 0.01f);
        slider("对比度", &g_v.contrast, 0.8f, 1.3f, 0.01f);
        slider("暗角", &g_v.vignette, 0.0f, 1.0f, 0.01f);
        slider("运动模糊", &g_v.motionBlur, 0.0f, 1.0f, 0.05f);
        slider("胶片颗粒", &g_v.grain, 0.0f, 0.06f, 0.001f, 7);
        folder("水下");
        slider("水下光柱", &g_v.uwShafts, 0.0f, 4.0f, 0.05f);
        slider("水下深光", &g_v.uwDeepSun, 0.0f, 1.0f, 0.01f);
        toggle("水下介质", &g_v.underwater);
        slider("水下调试", &g_v.uwDebug, 0.0f, 6.0f, 1.0f, 10);
        folder("调试通道");
        g_items.back().open = false;   // the channel switches stay folded away
        slider("AO 通道", &g_v.aoDebug, 0.0f, 4.0f, 1.0f, 10);
        slider("水体通道", &g_v.waterDebug, 0.0f, 41.0f, 1.0f, 10);
        slider("地形通道", &g_v.terrainDebug, 0.0f, 5.0f, 1.0f, 10);
        toggle("泡沫通道", &g_v.foamDebug);
        slider("水雾通道", &g_v.sprayDebug, 0.0f, 3.0f, 1.0f, 10);
        slider("破浪通道", &g_v.brkDebug, 0.0f, 2.0f, 1.0f, 10);
        slider("潮汐场 A/B", &g_v.p8Tide, 0.0f, 1.0f, 1.0f, 10);
        slider("泡沫场 A/B", &g_v.p8Foam, 0.0f, 1.0f, 1.0f, 10);
        slider("流场 A/B", &g_v.p8Flow, 0.0f, 1.0f, 1.0f, 10);
        slider("叠加层 A/B", &g_v.p8Alpha, 0.0f, 1.0f, 1.0f, 10);
    }

    // ============================================================ Performance
    g_tabFirst.push_back((int)g_items.size());
    {
        static const char* const sres[] = { "2048", "4096", "8192" };
        static const char* const lod[] = { "近 60 m", "默认 118 m", "远 400 m" };
        g_shadowSel = (g_v.shadowRes0 <= 2048) ? 0 : (g_v.shadowRes0 >= 8192 ? 2 : 1);
        g_lodSel = (g_v.vegLod <= 80.0f) ? 0 : (g_v.vegLod >= 300.0f ? 2 : 1);
        folder("实时");
        infoRow("帧率", infoFps);
        infoRow("每帧 CPU", infoCpu);
        infoRow("渲染尺寸", infoSize);
        static const char* const aa[] = { "关闭", "2x", "4x", "8x" };
        g_msaaSel = (g_v.msaa <= 0) ? 0 : (g_v.msaa <= 2 ? 1 : (g_v.msaa <= 4 ? 2 : 3));
        folder("画质");
        // The reference's Anti-aliasing select drives its TAA; this renderer has MSAA only, so the
        // same row drives that and the label says so.
        selectRow("抗锯齿（MSAA）", &g_msaaSel, aa, 4,
                  []() { static const int s[4] = { 0, 2, 4, 8 }; g_v.msaa = s[g_msaaSel]; },
                  true);
        slider("渲染比例", &g_v.renderScale, 0.5f, 1.0f, 0.05f, 2, "", false, 0, true);
        toggle("阴影", &g_v.shadows);
        selectRow("阴影贴图", &g_shadowSel, sres, 3,
                  []() { g_v.shadowRes0 = (g_shadowSel == 0) ? 2048 : (g_shadowSel == 2 ? 8192 : 4096); },
                  true);
        toggle("水面反射（SSR）", &g_v.ssr);
        toggle("场景拷贝", &g_v.noSceneCopy, 0, true);
        toggle("法线/深度缓冲", &g_v.noGbuf, 0, true);
        toggle("近岸模拟", &g_v.noShoreSim, 0, true);
        toggle("固定管线", &g_v.noProg, 0, true);
        folder("植被");
        selectRow("植被细节", &g_lodSel, lod, 3,
                  []() { g_v.vegLod = (g_lodSel == 0) ? 60.0f : (g_lodSel == 2 ? 400.0f : 118.0f); });
        toggle("公告板替身", &g_v.billboards, 0, true);
        toggle("显示替身", &g_v.showImp, 0, true);
        folder("日志记录");
        toggle("性能日志", &g_v.proLog);
        noteRow("帧率与 CPU 耗时每 0.5 秒刷新；标有“重启”的开关需重启后生效，日志开关会写入控制台。");
    }

    // ============================================================ Sim (port only)
    g_tabFirst.push_back((int)g_items.size());
    {
        folder("时间");
        slider("动画速度", &g_v.timeScale, 0.02f, 4.0f, 0.0f, 0, "倍", true);
        button("重置全部设置", resetAll);
        folder("水下生物");
        toggle("鱼群", &g_v.showFish);
        toggle("鲸鱼", &g_v.showWhale);
        toggle("海雪", &g_v.showSnow);
        toggle("礁石", &g_v.showReef);
        folder("场景对象");
        toggle("渔船", &g_v.showBoat, 0, true);
        toggle("破浪水雾", &g_v.showSpray, 0, true);
        toggle("浮体物理", &g_v.floatBody, 0, true);
        folder("关于");
        noteRow("本面板的所有设置会直接写入渲染器；标有“重启”的项目在启动时读取。");
    }

    // ============================================================ Debug (port only)
    g_tabFirst.push_back((int)g_items.size());
    {
        folder("礁石与生物校准");
        slider("礁石日照", &g_v.reefSun, 0.0f, 1.0f, 0.01f);
        slider("礁石环境光", &g_v.reefAmb, 0.0f, 2.0f, 0.01f);
        slider("礁石反照率", &g_v.reefAlb, 0.0f, 2.0f, 0.01f);
        toggle("放大海鸥", &g_v.gullBig);
        toggle("放大岸鸟", &g_v.lifeBig);
        folder("相机与剔除");
        toggle("环绕相机", &g_v.debugCam, 0, true);
        toggle("地平线标尺", &g_v.mark, 0, true);
        toggle("剔除日志", &g_v.cullDbg, 0, true);
        folder("关于");
        noteRow("所有 TW_* 环境变量仍然有效；面板与命令行写入的是同一组数值。");
    }

    // ============================================================ Audio (M2 N7, port tab)
    // The reference's settings panel has no audio section (its sound is a handful of loops with
    // no mixer). This tab drives the port's own mixer (audio.inc: 3 ambience layers + master
    // gain/mute) and shows the live values from tw_audio, so the M key and the rows agree.
    g_tabFirst.push_back((int)g_items.size());
    {
        folder("混音器");
        slider("主音量", &g_v.masterVolume, 0.0f, 1.0f, 0.01f, 3);
        toggle("静音（M）", &g_v.muted);
        infoRow("混音器主输出", infoAudioMaster);
        infoRow("混音器静音", infoAudioMuted);
        folder("关于");
        noteRow("主音量与静音立即写入混音器；M 键同样切换静音，面板与 M 键双向同步。");
        noteRow("3 层环境声（海浪 / 风 / 海鸥）随相机贴近水面与入水状态自动变化，主音量与静音在其之上生效。");
    }

    // ============================================================ Display & Feel (Wave 14, ux5)
    // A dedicated page (10th tab) for what the 7-minute playtest asked for: resolution / fullscreen
    // / vsync, HUD + fps overlay, mouse sensitivity / invert / FOV and the boat & chase-camera feel.
    // Every default is the pre-Wave-14 behaviour, so --shot and a default interactive run are
    // unchanged; the display rows go through the twWindow glue (cbSetResolution/cbSetFullscreen/
    // cbSetVSync/cbDisplaySync, assigned in tidewater_main.cpp).
    g_tabFirst.push_back((int)g_items.size());
    {
        static const char* const resPresets[] = {
            "1280 x 720", "1600 x 900", "1920 x 1080", "2400 x 1350", "2560 x 1440"
        };
        folder("显示");
        selectRow("窗口分辨率", &g_resSel, resPresets, kResCount, applyResolution);
        toggle("全屏（F11 / Alt+Enter）", &g_v.fullscreen, applyFullscreen);
        toggle("垂直同步", &g_v.vsync, applyVSync);
        infoRow("当前窗口", infoWindow);
        infoRow("输出 / 场景尺寸", infoOutput);
        infoRow("主显示器", infoDesktop);
        infoRow("帧率 / 每帧 CPU", infoFpsCpu);
        folder("HUD 与浮层");
        toggle("HUD 显示", &g_v.showHud);
        toggle("帧率 / CPU 浮层", &g_v.showFps);
        noteRow("全屏与分辨率立即生效（16:9；内部输出固定为桌面尺寸，仅缩放呈现）。F11 / Alt+Enter 切换全屏；Esc 先关面板、再释放鼠标。");
        folder("操作手感");
        slider("鼠标灵敏度", &g_v.mouseSens, 0.4f, 2.5f, 0.05f, 11);
        toggle("反转 Y 轴", &g_v.invertY);
        toggle("反转 X 轴", &g_v.invertX);
        slider("视野（FOV）", &g_v.fov, 60.0f, 90.0f, 1.0f, 4, "", false, callFov);
        slider("镜头升降平滑", &g_v.eyeSpring, 2.0f, 10.0f, 0.5f, 12);
        slider("船油门响应", &g_v.boatThrottle, 0.5f, 1.2f, 0.05f, 11);
        slider("船转向响应", &g_v.boatSteer, 0.5f, 1.5f, 0.05f, 11);
        slider("追尾相机跟随", &g_v.chaseFollow, 2.0f, 12.0f, 0.5f, 12);
        button("恢复默认手感", resetFeel);
        folder("配置文件");
        infoRow("设置文件", infoSettings);
        button("保存设置", saveSettingsNow);
        button("恢复默认设置", resetAllAndSave);
        noteRow("改动后约 1 秒自动保存到 exe 同目录的 tidewater_settings.ini（也可点“保存设置”）；启动时载入；--shot / --bake-assets 不读不写；TW_* 环境变量与 -Fullscreen / TW_RES 优先于文件。");
        noteRow("文件按 [display] / [hud] / [feel] / [boat] / [quality] / [audio] 分节、key=value；缺失、损坏或未知的行会被忽略并回退默认值。");
        noteRow("默认值即原版手感：灵敏度 1.00×、FOV 62°、无反轴、平滑 6.0×、油门/转向 1.00×、跟随 6.0×。除“重启”项外均即时生效。");
    }
    g_tabFirst.push_back((int)g_items.size());   // terminator

    g_wlabel.assign(g_items.size(), std::wstring());
    for (size_t i = 0; i < g_items.size(); ++i) g_wlabel[i] = widen(g_items[i].label);
}



// ---------------------------------------------------------------------------- window
static void listControls();
static void build()
{
    if (g_panelBuilt) return;
    if (!g_defaultsCaptured) { g_defaults = g_v; g_defaultsCaptured = true; }

    // The shell's splash starts GDI+ before the panel is built (when the window does not exist
    // yet); only start it here if nobody has. One token for the process, matching the panel's
    // existing "never shut down at exit" policy.
    if (!g_gdiToken)
    {
        GdiplusStartupInput gi;
        GdiplusStartup(&g_gdiToken, &gi, 0);
    }

    // The panel is GDI+ text, and a DPI-virtualised process gets its whole window bitmap-stretched
    // by Windows: Chinese glyphs at 12-13 px then read as grey mush. Marking *this thread* per
    // monitor DPI aware makes the panel draw at real device pixels; the already-created GL window
    // and the rest of the app are untouched (they stay virtualised, so the measured frame rate and
    // the authored 2400x1350 shot size do not change).
    {
        HMODULE user32 = GetModuleHandleA("user32.dll");
        if (user32)
        {
            typedef BOOL (WINAPI *SetThreadDpiFn)(HANDLE);
            SetThreadDpiFn setCtx = (SetThreadDpiFn)(void*)GetProcAddress(
                user32, "SetThreadDpiAwarenessContext");
            if (setCtx) setCtx((HANDLE)(INT_PTR)-4);   // PER_MONITOR_AWARE_V2
        }
    }

    HDC screen = GetDC(0);
    g_scale = GetDeviceCaps(screen, LOGPIXELSY) / 96.0f;
    if (g_scale < 1.0f) g_scale = 1.0f;
    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);
    ReleaseDC(0, screen);

    ensureFonts();

    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandle(0);
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.lpszClassName = "TwSettingsPanel";
    RegisterClassA(&wc);

    // The panel is a CHILD of the game window, not a floating topmost popup. As a popup it read as a
    // second application: its own toolwindow, always on top of everything, and it stayed put when the
    // game window moved. A child window shares the game's activation, z-order and clipping, so the
    // settings card looks like part of the program. WS_EX_LAYERED still gives the translucent card
    // (supported for child windows since Windows 8).
    HWND game = FindWindowA(0, "Tidewater");
    RECT client = { 0, 0, 0, 0 };
    if (game) GetClientRect(game, &client);   // child coordinates are client-relative
    int anchorRight = (game && client.right > W() + 80) ? client.right - (int)(28 * g_scale)
                                                        : screenW - (int)(28 * g_scale);
    int anchorTop = (int)(24 * g_scale);
    const int x = std::max(8, anchorRight - W());
    const int y = std::max(0, anchorTop);
    const DWORD exStyle = WS_EX_NOACTIVATE | WS_EX_LAYERED;
    const DWORD style = game ? (WS_CHILD | WS_VISIBLE) : WS_POPUP;
    g_win = CreateWindowExA(exStyle, "TwSettingsPanel", "Tidewater 设置",
                            style, x, y, W(), (int)(760 * g_scale), game, 0, wc.hInstance, 0);
    if (!g_win && game)
    {
        // A layered child is documented for Windows 8+, but this session rejects the combination
        // (CreateWindowEx returns 0 with no error). Retry as an ordinary child first: an opaque
        // card still belongs to the game window, which is the point.
        g_win = CreateWindowExA(WS_EX_NOACTIVATE, "TwSettingsPanel", "Tidewater 设置",
                                WS_CHILD | WS_VISIBLE, x, y, W(), (int)(760 * g_scale),
                                game, 0, wc.hInstance, 0);
        if (g_win) OSG_NOTICE << "[Tidewater] panel is an opaque child of the game window" << std::endl;
    }
    if (!g_win)
    {
        // Last resort: the standalone card, so a session that rejects child windows still gets a
        // settings panel instead of none.
        g_win = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_LAYERED,
                                "TwSettingsPanel", "Tidewater 设置",
                                WS_POPUP, x, y, W(), (int)(760 * g_scale), 0, 0, wc.hInstance, 0);
        if (g_win) OSG_NOTICE << "[Tidewater] panel fell back to a standalone popup" << std::endl;
    }
    if (!g_win) return;
    // 232/255: the glass reads as glass over the game without the Chinese labels losing contrast.
    SetLayeredWindowAttributes(g_win, 0, 232, LWA_ALPHA);
    OSG_NOTICE << "[Tidewater] settings panel is a " << (game ? "child" : "popup");
    if (game) OSG_NOTICE << " of the game window";
    OSG_NOTICE << " (hwnd " << (void*)g_win << ", parent-ok=" << (game && GetParent(g_win) == game)
               << ")" << std::endl;

    populate();
    // TW_TAB=4 opens on the fifth page, so a still can show any tab without a mouse.
    if (const char* tabEnv = std::getenv("TW_TAB"))
    {
        const int t = std::atoi(tabEnv);
        if (t >= 0 && t < kTabCount) g_tab = t;
    }
    layout();
    g_screenH = screenH;
    resizeToPage();
    {
        // (the window is sized to the page it shows, see resizeToPage(); this only makes sure the
        // first paint happens after the resize, not at the construction height)
    }

    // Hidden by default: the panel is a settings surface, not a HUD. H shows it.
    const char* panelEnv = std::getenv("TW_PANEL");
    const bool wantShow = (panelEnv && std::atoi(panelEnv) != 0);
    // The child window is created with WS_VISIBLE so the first paint has a real client rect; a
    // settings surface is not a HUD, so hide it again unless TW_PANEL=1 asked for it. (The old
    // `if (wantShow) Show...` left an already-visible window on screen, so H's first press read
    // "hidden" and the panel sat over the game from launch.)
    ShowWindow(g_win, wantShow ? SW_SHOWNOACTIVATE : SW_HIDE);
    g_panelBuilt = true;
    listControls();
    OSG_NOTICE << "[Tidewater] settings panel: " << g_items.size() << " controls, "
               << kTabCount << " tabs, " << (wantShow ? "shown" : "hidden (H toggles)")
               << std::endl;

    // Offscreen evidence: TW_PANELSHOT=<prefix> writes every page (plus the hover / active states)
    // as PNG without needing a desktop screenshot of a topmost window.
    if (const char* shot = std::getenv("TW_PANELSHOT"))
    {
        if (shot[0])
        {
            layout();
            dumpAllTabs(shot);
            if (std::getenv("TW_PANELSHOT_EXIT")) g_panelShotDone = true;
        }
    }
}

// ---------------------------------------------------------------------------- scripted UI
// TW_PANELACT="frame:item:pos;frame:item:pos;..." calls the real mouse handler (activate()) at the
// given frame, so an A/B still can prove that moving a control changes the frame through the same
// code path a drag takes -- not through a private back door.
struct PanelAct { int frame; int item; float pos; };
static std::vector<PanelAct> g_acts;
static bool g_actsRead = false;

static void readActs()
{
    if (g_actsRead) return;
    g_actsRead = true;
    const char* e = std::getenv("TW_PANELACT");
    if (!e || !e[0]) return;
    const char* p = e;
    while (p && *p)
    {
        int f = -1, i = -1;
        float v = -1.0f;
        // i may be -1..-4 for the panel chrome buttons (see tick()): top-bar 关闭, mini-bar 弹出,
        // page 弹出, page 关闭. Non-negative ids are item indices, as before.
        if (std::sscanf(p, "%d:%d:%f", &f, &i, &v) == 3 && f >= 0 && i >= -4)
        {
            PanelAct a; a.frame = f; a.item = i; a.pos = v;
            g_acts.push_back(a);
        }
        // Wave 15 (ux6): ';' and ',' both separate actions, so several edits can be chained
        // ("30:59:0.8;30:60:0.8" -- multiple actions on the same frame already worked).
        const char* semi = std::strpbrk(p, ";,");
        if (!semi) break;
        p = semi + 1;
    }
}

// TW_PANELLIST=1: one line per control, so the mapping table in the report is generated from the
// panel itself instead of being typed by hand.
static void listControls()
{
    if (!std::getenv("TW_PANELLIST")) return;
    static const char* kindName[] = { "folder", "section", "slider", "toggle", "select",
                                      "button", "info", "chips", "note" };
    int tab = 0;
    OSG_NOTICE << "[panel] idx\ttab\tkind\tlabel\tvalue\trange\tunit\tbind" << std::endl;
    for (size_t i = 0; i < g_items.size(); ++i)
    {
        while (tab + 1 < (int)g_tabFirst.size() && (int)i >= g_tabFirst[tab + 1]) ++tab;
        const Item& it = g_items[i];
        char v[96] = "", r[64] = "", bind[32] = "";
        if (it.kind == K_SLIDER && it.f)
        {
            std::snprintf(v, sizeof(v), "%.4g", *it.f);
            std::snprintf(r, sizeof(r), "%.4g..%.4g", it.lo, it.hi);
            std::snprintf(bind, sizeof(bind), "float*");
        }
        else if (it.kind == K_TOGGLE && it.b)
        {
            std::snprintf(v, sizeof(v), "%s", *it.b ? "on" : "off");
            std::snprintf(bind, sizeof(bind), "bool*");
        }
        else if (it.kind == K_SELECT && it.sel)
        {
            // The resolution select may legitimately have no active chip (a window size that is
            // not one of the presets, e.g. 960x540 in --shot): never index opts[-1].
            std::snprintf(v, sizeof(v), "%s",
                          (it.opts && *it.sel >= 0 && *it.sel < it.nopts) ? it.opts[*it.sel] : "");
            std::snprintf(bind, sizeof(bind), "int*");
        }
        else if (it.kind == K_CHIPS) std::snprintf(bind, sizeof(bind), "presets");
        OSG_NOTICE << "[panel] " << (int)i << "\t" << tab << "\t" << kindName[it.kind] << "\t"
                   << it.label << "\t" << v << "\t" << r << "\t" << it.unit << "\t" << bind
                   << (it.restart ? "\trestart" : "") << std::endl;
    }
}

static void tick(int frame)
{
    readActs();
    for (size_t k = 0; k < g_acts.size(); ++k)
    {
        if (g_acts[k].frame != frame) continue;
        const int idx = g_acts[k].item;
        if (idx < 0)
        {
            // Chrome buttons: panelScriptClick() locates the real button rectangle through the
            // same hit test the mouse uses and runs the mouse handler (TW_PANELACT evidence).
            if (panelScriptClick(idx))
            {
                invalidate();
                static const char* const names[] = { "", "top-bar 关闭 (collapse)",
                                                     "mini-bar 弹出 (expand)",
                                                     "page 弹出 (all groups)",
                                                     "page 关闭 (all groups)" };
                OSG_NOTICE << "[Tidewater] panel action @frame " << frame << ": "
                           << names[-idx] << " -> " << (g_collapsed ? "mini" : "expanded")
                           << std::endl;
            }
            continue;
        }
        if (idx >= (int)g_items.size()) continue;
        // Wave 15 (ux6): make the scripted item reachable regardless of the current page / scroll
        // (switch tab + scroll its row into view; layout() rebuilds the hit list).
        panelRevealItem(idx);
        Item& it = g_items[idx];
        if (it.kind == K_FOLDER)
        {
            // Click the folder's own 关闭 / 弹出 pill: same hit test (part 2) and toggle as a mouse
            // click. A collapsed folder still owns its pill, so this works in both directions.
            panelScriptClick(idx);
        }
        else if (it.kind == K_TOGGLE && it.b) { *it.b = !*it.b; if (it.fn) it.fn(); }
        else if (it.kind == K_BUTTON && it.fn)
        {
            // Wave 14 (ux5): buttons were not reachable through TW_PANELACT (the tick had no
            // K_BUTTON branch), so 恢复默认手感 / 重置全部设置 could only be clicked by hand. Run the
            // same handler activate() calls.
            it.fn();
        }
        else if (it.kind == K_SELECT && it.sel)
        {
            const int chip = (int)g_acts[k].pos;
            if (chip >= 0 && chip < it.nopts) { *it.sel = chip; if (it.fn) it.fn(); }
        }
        else if (it.kind == K_SLIDER)
        {
            const float x = (float)(contentX() + 7 * g_scale)
                          + (float)(contentW() - 14 * g_scale) * g_acts[k].pos;
            activate(idx, (int)x, 0);
            // activate() takes mouse capture for a real drag; the scripted move has no matching
            // button-up, so release it here or a later stray WM_MOUSEMOVE would keep dragging the
            // last scripted slider (it reset Master volume to 0 when the cursor moved over the
            // hidden panel). TW_PANELACT stays a one-shot value set.
            ReleaseCapture();
            g_drag = -1;
        }
        invalidate();
        OSG_NOTICE << "[Tidewater] panel action @frame " << frame << ": item " << idx << " '"
                   << it.label << "' pos " << g_acts[k].pos << std::endl;
    }
}

static void pump()
{
    if (!g_panelBuilt || !g_win) return;    MSG msg;
    while (PeekMessageA(&msg, g_win, 0, 0, PM_REMOVE))
    {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    // The live rows (frame rate, CPU per frame, camera position) only change if the window is asked
    // to repaint. Eight times a second is enough to read and costs nothing next to the renderer.
    static DWORD lastPaint = 0;
    const DWORD nowTick = GetTickCount();
    if (nowTick - lastPaint > 120)
    {
        lastPaint = nowTick;
        if (IsWindowVisible(g_win)) InvalidateRect(g_win, 0, FALSE);
    }
}

static void toggle()
{
    if (!g_win) return;
    // H keeps its old show/hide role for the full card, and also re-opens the folded mini bar
    // ("点击或按 H/× 可重新弹出"): hidden -> full card; mini bar -> full card; expanded -> hidden.
    if (!IsWindowVisible(g_win))
    {
        panelShowExpanded();
        OSG_NOTICE << "[Tidewater] settings panel shown (H key)" << std::endl;
        return;
    }
    if (g_collapsed)
    {
        panelExpand();
        OSG_NOTICE << "[Tidewater] settings panel popped out (H key)" << std::endl;
        return;
    }
    ShowWindow(g_win, SW_HIDE);
    OSG_NOTICE << "[Tidewater] settings panel hidden (H key)" << std::endl;
}

// Wave 14 (ux5): Esc / Tab / mouse-capture cooperation. shell::onKey calls panelVisible() so Esc
// closes an open panel BEFORE it falls through to the player's "Esc releases the mouse"; Tab cycles
// the pages while the panel is visible. Both are no-ops when the panel was never built.
static bool panelVisible()
{
    return g_win && IsWindowVisible(g_win);
}

static void panelNextTab(int dir)
{
    if (!g_win || !IsWindowVisible(g_win) || g_collapsed || kTabCount <= 0) return;
    const int t = ((g_tab + dir) % kTabCount + kTabCount) % kTabCount;
    switchTab(t);
    OSG_NOTICE << "[Tidewater] settings panel page -> " << kTabLabel[t] << " (Tab)" << std::endl;
}

// Photo mode (shell.inc) hides the panel; the reference's is-photo state hides all interface.
static void hide(const char* how = "photo mode")
{
    if (g_win && IsWindowVisible(g_win))
    {
        ShowWindow(g_win, SW_HIDE);
        OSG_NOTICE << "[Tidewater] settings panel hidden (" << how << ")" << std::endl;
    }
}

#else
static void build() {}
static void pump() {}
static void toggle() {}
static void hide(const char*) {}
static void tick(int) {}
static void listControls() {}
static bool panelVisible() { return false; }
static void panelNextTab(int) {}
static void panelFollowHost() {}
// Used by apply() outside the _WIN32 block; no-op without the GDI+ panel.
static void syncResSel() {}
static bool g_panelBuilt = false;
#endif

// ---------------------------------------------------------------------------- apply
static void apply()
{
    // Wave 14 (ux5): mirror the live window state (fullscreen / vsync / window / output / desktop)
    // into the display rows before anything else reads them. F11 / Alt+Enter go through the same
    // twWindow state, so the panel toggles follow those keys; the resolution chip follows a window
    // size change. No-op when the window glue is absent.
    if (cbDisplaySync) cbDisplaySync();
    syncResSel();
    // Wave 15 (ux6): remember the last windowed preset (even while fullscreen) so the settings file
    // stores a usable window size rather than the monitor rect the fullscreen window reports.
    if (g_v.winW > 0 && g_v.winH > 0 && !g_v.fullscreen)
    {
        g_lastWinW = g_v.winW; g_lastWinH = g_v.winH;
    }
    // Wave 14 (ux5): keep the panel card anchored to the game window's top-right corner when the
    // window changes size (fullscreen / resolution preset); the WS_CHILD coordinates were set once
    // at creation from the old client width.
    {
        static int lastWinW = -1, lastWinH = -1;
        if (g_v.winW != lastWinW || g_v.winH != lastWinH)
        {
            lastWinW = g_v.winW; lastWinH = g_v.winH;
            if (g_panelBuilt) panelFollowHost();
        }
    }
    const Values& v = g_v;
    g_timeScale = v.timeScale;

    if (u_chop.valid())        u_chop->set(v.chop);
    // The surf is driven by its own amplitude, not by the FFT swell: a 0.34 m beach break on a
    // 1:11 slope is a different animal from a 0.34 m ocean wave, and the shore model expects the
    // offshore amplitude of the wave it is about to shoal.
    if (u_shoreAmp.valid())    u_shoreAmp->set(v.waveHeight);
    if (u_period.valid())      u_period->set(v.wavePeriod);
    if (u_gamma.valid())       u_gamma->set(v.breakGamma);
    if (u_curl.valid())        u_curl->set(v.curl);
    if (u_spray.valid())       u_spray->set(v.spray);
    if (u_sheet.valid())       u_sheet->set(v.lipSheet);
    if (u_cloudCover.valid())  u_cloudCover->set(v.cloudCover);
    if (u_cloudShell.valid())  u_cloudShell->set(osg::Vec2(v.cloudBase, v.cloudThick));
    if (u_ev.valid())          u_ev->set(v.exposure);
    if (u_bloom.valid())       u_bloom->set(v.bloom);
    if (u_motionBlur.valid())  u_motionBlur->set(v.motionBlur);
    if (u_grade.valid())       u_grade->set(osg::Vec4(v.saturation, v.contrast, v.vignette, v.grain));
    // P17: u_fogDensity is the reference's dimensionless `HazeParams.density` (AirHaze.js:87,
    // default 1.6) consumed by the two exponential layers in shaderlib.inc:twFog.
    if (u_fogDensity.valid())  u_fogDensity->set(v.haze);
    if (u_causticGain.valid()) u_causticGain->set(v.caustics);
    if (u_post.valid())        u_post->set(osg::Vec4(v.ao, v.shafts, v.sharpen, v.flare));
    if (u_fxaa.valid())        u_fxaa->set(v.fxaa);
    if (u_airhaze.valid())     u_airhaze->set(v.airhaze);
    if (u_cirrus.valid())      u_cirrus->set(v.cirrus);
    if (u_bounce.valid())      u_bounce->set(v.bounce);
    if (u_shadowOn.valid())    u_shadowOn->set(v.shadows ? 1.0f : 0.0f);

    // ---- cloud deck lighting / cirrus / sediment (were TW_* start-up reads)
    if (u_cloudSunGain.valid())     u_cloudSunGain->set(v.cloudSunGain);
    if (u_cloudAmbientGain.valid()) u_cloudAmbientGain->set(v.cloudAmbientGain);
    if (u_cloudPhase.valid())       u_cloudPhase->set(osg::Vec2(v.cloudPhaseX, v.cloudPhaseY));
    if (u_cirrusGain.valid())       u_cirrusGain->set(v.cirrusGain);
    if (u_turbidity.valid())        u_turbidity->set(v.turbidity);
    if (u_inscatter.valid())        u_inscatter->set(v.inscatter);
    if (u_sandK.valid())            u_sandK->set(v.sandK);
    if (u_swashGain.valid())        u_swashGain->set(v.swashGain);

    // ---- water / shore debug channels
    if (u_waterDebug.valid())  u_waterDebug->set(v.waterDebug);
    if (u_terrainDebug.valid()) u_terrainDebug->set(v.terrainDebug);
    if (u_seabed.valid())      u_seabed->set(v.seabed);
    if (u_foamDebug.valid())   u_foamDebug->set(v.foamDebug ? 1.0f : 0.0f);
    if (u_sprayDebug.valid())  u_sprayDebug->set(v.sprayDebug);
    if (u_brkDebug.valid())    u_brkDebug->set(v.brkDebug);
    if (u_brkPush.valid())     u_brkPush->set(v.brkPush);
    if (u_p8tide.valid())      u_p8tide->set(v.p8Tide);
    if (u_p8foam.valid())      u_p8foam->set(v.p8Foam);
    if (u_p8flow.valid())      u_p8flow->set(v.p8Flow);
    if (u_p8alpha.valid())     u_p8alpha->set(v.p8Alpha);

    // ---- post / underwater
    if (u_aoDebug.valid())     u_aoDebug->set(v.aoDebug);
    if (u_uwShafts.valid())    u_uwShafts->set(v.uwShafts);
    if (u_uwDeepSun.valid())   u_uwDeepSun->set(v.uwDeepSun);
    if (u_uwDebug.valid())     u_uwDebug->set(v.uwDebug);
    if (u_uwOn.valid())        u_uwOn->set(v.underwater ? 1.0f : 0.0f);

    // ---- reef shade + life debug scales
    if (u_reefSun.valid())     u_reefSun->set(v.reefSun);
    if (u_reefAmb.valid())     u_reefAmb->set(v.reefAmb);
    if (u_reefAlb.valid())     u_reefAlb->set(v.reefAlb);
    if (u_reefMeadow.valid())  u_reefMeadow->set(v.reefMeadow);
    if (u_gullScale.valid())   u_gullScale->set(v.gullBig ? 8.0f : 1.0f);

    // Clarity: how much sediment and plankton the water carries (AppUI.clarity). 1.0 is the
    // tropical default; lower values scale both coefficients up, which is what turns the sea
    // greener and murkier, and the scattering term is scaled quadratically.
    {
        const float k = 1.0f / std::max(0.2f, v.clarity);
        // Wave7 (m1-seabed, lead-approved): restore the reference's waterAbsorption
        // (Frame.js:50: 0.42, 0.075, 0.035; the value main:616 creates the uniform with). The old
        // 0.22/0.062/0.038 override was written when refraction never sampled the refracted bed
        // (the sceneViewZ sign bug); with the Wave5/6 refraction in place it halved red absorption
        // and left every water pixel too red / desaturated: pier fg ref(88,168,157) vs port
        // (141,180,169) was a pure +R gap with G/B already aligned. The clarity scale
        // (*(0.6+0.4/clarity)) is kept as it was; scattering is untouched.
        if (u_waterAbs.valid())
            u_waterAbs->set(osg::Vec3(0.42f, 0.075f, 0.035f) * (0.6f + 0.4f * k));
        // M1 Wave9: waterScattering stays at the port's (0.010, 0.017, 0.026) (not the reference
        // Frame.js:52 / AppUI.js:84 (0.012, 0.018, 0.024)): restoring the reference value was
        // A/B-tested in this wave (TW_SANDK A/B on the same exe) and barely moved the ocean
        // (aerial 29.11->29.12 at sandK 0.45; the ocean in-scatter is absorption/medium dominated),
        // while the shared uniform also drives the UNDERWATER post medium and regressed `under`
        // 36.00/0.5089 -> 36.15/0.5075. Per lead's conservative-default decision the old value is
        // kept so `under` stays at its Wave8 number; the reference value is available for a
        // future underwater re-calibration (one-line change here).
        if (u_waterScat.valid())
            u_waterScat->set(osg::Vec3(0.010f, 0.017f, 0.026f) * (k * k));
    }
    if (u_foamGain.valid())    u_foamGain->set(1.0f);
    if (u_ssr.valid())         u_ssr->set(v.ssr ? 1.0f : 0.0f);

    // Clarity: how much sediment and plankton the water carries. 1.0 is the tropical default,
    // lower values push both ends of the depth ramp toward green and lift the deep water.
    const float clear = std::min(2.0f, std::max(0.3f, v.clarity)) - 1.0f;
    if (u_waterDeep.valid())
        u_waterDeep->set(osg::Vec3(0.006f, 0.060f, 0.128f) * (1.0f - 0.28f * clear)
                         + osg::Vec3(0.030f, 0.045f, 0.012f) * std::max(0.0f, -clear));
    if (u_waterShallow.valid())
        u_waterShallow->set(osg::Vec3(0.055f, 0.430f, 0.412f) * (1.0f - 0.16f * clear)
                            + osg::Vec3(0.120f, 0.075f, 0.020f) * std::max(0.0f, -clear));

    // Let the clock run when Advance time is on. Simulated hours per real second, so the sun
    // crosses the sky in a couple of minutes at the default 0.05 h/s.
    if (v.advance && g_frameDt > 0.0f)
    {
        g_v.timeOfDay += v.timeSpeed * g_frameDt;
        while (g_v.timeOfDay >= 24.0f) g_v.timeOfDay -= 24.0f;
    }

    // The sun is only re-derived when the clock or the azimuth moves.
    static float lastTime = -999.0f, lastAz = -999.0f;
    if (v.timeOfDay != lastTime || v.sunAzimuth != lastAz)
    {
        lastTime = v.timeOfDay;
        lastAz = v.sunAzimuth;
        applySunPath();
    }

    // Audio tab: push panel edits into the mixer and pull M-key changes back into the rows.
    if (cbAudioSync) cbAudioSync();
    // Wave 15 (ux6): debounced auto-save of the persisted settings (no-op in --shot / --bake).
    settingsAutoSave();
}
} // namespace tw_tune
#endif // TW_TUNABLES_INC
