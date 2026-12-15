#version 330

// Final pass: composed beauty + bloom chain -> exposure -> grade -> lens flare -> ACES -> sRGB.
// The order follows the reference's final pass (src/post/PostFX.js:477-540): RCAS-style sharpen and
// camera motion blur on the resolved beauty, the accumulated bloom added in linear HDR before the
// exposure, then white balance / saturation / contrast in linear HDR, vignette, grain, ACES, sRGB.
//
// Since M1 this file is only the final pass: AO, sun shafts and the underwater medium run in
// beauty.frag, the bloom chain runs in bloom.frag, and the meter reads the 1/16 bloom level (see
// post_process.inc). That split is what removes the 16-tap single-pass bloom that copied the sun
// disc into 16 ghosts and lets the meter see the same composed image the reference meters.
//
// M2 additions, all in the reference's order (PostFX.js:510-540):
//   - motion blur: the default shutter is now the reference's 0.5 (a still camera stays pixel-identical)
//   - lens flare: LensFlare.js's model (7 aperture ghosts with dispersion + rim, dispersive halo,
//     14-spike starburst, veiling glare) gated by a depth-measured sun visibility and the cloud
//     transmittance instead of the old 4 soft ghosts that only checked the sun's screen projection
//   - lens droplets: LensDroplets.js's two layers of water drops (inverted blurred lens, highlight,
//     dark edge, wet trails), applied to the pre-exposure HDR like the reference's lensDroplets()
uniform sampler2D beautyTex;          // AO + haze + underwater composed HDR, at scene render size
uniform sampler2D bloomTex;           // accumulated 5-level bloom (U0), linear HDR
uniform sampler2D sceneNormalDepth;   // rgb = view normal * 0.5 + 0.5, a = view distance
uniform sampler2D hazeCloudT;         // cloud transmittance toward the sun (cloudt.frag, 1/8 res)
uniform vec2 resolution;              // output pixel size
uniform float exposure;
uniform float bloomStrength;
uniform float evOffset;               // stops of exposure trim, the panel's Exposure slider
uniform vec4  twGrade;                // x = saturation, y = contrast, z = vignette, w = grain
uniform vec3 sunScreen;               // xy = screen uv of the sun, z = 1 when it is on screen
uniform vec2 projParams;              // (tan(fovY/2) * aspect, tan(fovY/2))
uniform vec4 twPost;                  // x = AO strength, y = sun shafts, z = sharpen, w = lens flare
uniform float twAoDebug;              // 62..64 exposure meter diagnostics; 1..8 / 61 pass through
uniform sampler2D titleOverlay;       // baked title screen: bottom scrim + copy
uniform float titleAmount;             // 1 = show it, 0 = bare scene
uniform sampler2D exposureMeter;       // 1x1: r = adapted exposure, g = metered average luminance

uniform mat4  twViewInv;               // camera -> world, for the per-pixel world ray (motion blur)
uniform mat4  twPrevViewProj;          // previous frame's view-projection, for motion blur
uniform float twMotionBlur;            // 0 = off, 1 = full shutter (reference default 0.5)
uniform float twWaterAtCam;            // water surface height at the camera (droplets / flare above water)
uniform vec4  twDroplets;              // x = wet 0..1, y = age seconds, z = seed, w = strength
uniform float twFxaa;                  // 1 = compact FXAA on the output, 0 = raw
uniform float twTaaOn;                 // 1 = TAA resolve follows this pass; FXAA+dither are skipped

in vec2 vUV;
out vec4 fragColor;

const float HZ_PI = 3.14159265358979;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// three.js ACESFilmicToneMapping, fitted curve (src/post/PostFX.js:36-57).
mat3 acesInputMat()
{
    return transpose(mat3(0.59719, 0.35458, 0.04823,
                          0.07600, 0.90834, 0.01566,
                          0.02840, 0.13383, 0.83777));
}
mat3 acesOutputMat()
{
    return transpose(mat3(1.60475, -0.53108, -0.07367,
                          -0.10208, 1.10813, -0.00605,
                          -0.00327, -0.07276, 1.07602));
}
vec3 RRTAndODTFit(vec3 v)
{
    vec3 a = v * (v + 0.0245786) - 0.000090537;
    vec3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}
vec3 acesFilmicToneMapping(vec3 colorIn, float exposure)
{
    vec3 color = colorIn * exposure / 0.6;
    color = acesInputMat() * color;
    color = RRTAndODTFit(color);
    color = acesOutputMat() * color;
    return clamp(color, vec3(0.0), vec3(1.0));
}

// three's linearToSrgb (engine/render/wgsl/common.js:254-256).
vec3 linearToSrgb(vec3 c)
{
    return mix(1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, c * 12.92,
               step(c, vec3(0.0031308)));
}

// integer hash (per pixel) -> [0,1), for the output dither (PostFX.js:501-506)
float postHash(vec2 p)
{
    uvec2 q = uvec2(p);
    uint x = q.x * 1664525u + q.y * 1013904223u + 2654435761u;
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu; x ^= x >> 16u;
    return float(x >> 8u) / 16777216.0;
}

// View-space position of a pixel, reconstructed from the normal-depth pass.
vec3 viewPosition(vec2 uv, float dist)
{
    vec3 ray = vec3((uv * 2.0 - 1.0) * projParams, -1.0);
    return ray / length(ray) * dist;
}

// ============================================================ lens flare (LensFlare.js)
// 7 aperture ghosts strung along the sun -> centre axis, a dispersive halo around the centre and the
// 14-spike starburst + veiling glare around the sun. The visibility (fraction of the sun disc not
// hidden by geometry, times the cloud transmittance) is measured from the normal-depth buffer each
// frame so a palm frond, mast or cloud crossing the sun switches the flare off instead of drawing a
// decal over it.
const int FLARE_BLADES = 7;
const float FLARE_ROT = 0.3;
const float FLARE_SEG = 2.0 * HZ_PI / float(FLARE_BLADES);
const float FLARE_ASPECT_MAX = 3.0;

float flarePolyDist(vec2 d)
{
    float a = atan(d.y, d.x) + FLARE_ROT;
    return length(d) * cos(floor(a / FLARE_SEG + 0.5) * FLARE_SEG - a);
}

float flareVisibility()
{
    // 9 golden-angle taps over the sun disc (LensFlare.js uses 24; the disc is ~5 px at 1267p, and
    // the port has no temporal easing, so 9 samples the disc and its immediate surround reliably at
    // a fraction of the fetch cost).
    float sky = 0.0;
    float discPx = max(2.0, 0.004625 / max(projParams.y, 1e-3) * resolution.y * 0.5);
    for (int i = 0; i < 9; ++i)
    {
        float r = sqrt((float(i) + 0.5) / 9.0);
        float t = float(i) * 2.39996323;
        vec2 sp = sunScreen.xy + vec2(cos(t) * r, sin(t) * r) * discPx / resolution;
        if (sp.x < 0.0 || sp.x > 1.0 || sp.y < 0.0 || sp.y > 1.0) continue;
        sky += (texture(sceneNormalDepth, sp).a <= 0.0) ? 1.0 : 0.0;
    }
    sky /= 9.0;
    float cloudT = texture(hazeCloudT, clamp(sunScreen.xy, vec2(0.0), vec2(1.0))).r;
    float above = (eyePos.z > twWaterAtCam) ? 1.0 : 0.0;
    // inView: fade over the last 5 % before the frame edge (LensFlare.js:212)
    float edge = min(min(sunScreen.x, 1.0 - sunScreen.x), min(sunScreen.y, 1.0 - sunScreen.y));
    float inView = clamp(edge / 0.05, 0.0, 1.0);
    return sky * cloudT * above * inView;
}

vec3 flareLight(vec2 uv, float vis)
{
    if (vis <= 0.0 || twPost.w <= 0.0) return vec3(0.0);
    float aspect = min(resolution.x / resolution.y, FLARE_ASPECT_MAX);
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    vec2 s = (sunScreen.xy - 0.5) * vec2(aspect, 1.0);
    vec3 light = sunColor * vis * twPost.w * 0.02;

    // aperture ghosts (LensFlare.js:30-38): position along the axis, radius as a fraction of the
    // image height, tint and strength; smaller ghosts concentrate the reflected energy.
    const float GA[7] = float[7](0.72, 0.44, 0.16, -0.18, -0.42, -0.75, -1.15);
    const float GR[7] = float[7](0.018, 0.045, 0.022, 0.07, 0.03, 0.11, 0.05);
    const float GK[7] = float[7](0.55, 0.35, 0.45, 0.22, 0.40, 0.14, 0.28);
    const vec3 GT[7] = vec3[7](vec3(1.00, 0.85, 0.60), vec3(0.55, 0.90, 1.00),
                               vec3(0.80, 1.00, 0.70), vec3(0.60, 0.75, 1.00),
                               vec3(1.00, 0.70, 0.90), vec3(0.70, 1.00, 0.85),
                               vec3(1.00, 0.80, 0.55));
    vec3 ghosts = vec3(0.0);
    for (int i = 0; i < 7; ++i)
    {
        float r = GR[i];
        float pd = flarePolyDist(p - s * GA[i]);
        // dispersion: the R/G/B images of the aperture sit at slightly different radii
        vec3 body = vec3(
            1.0 - smoothstep(r * 0.975 * 0.9, r * 0.975, pd),
            1.0 - smoothstep(r * 0.9, r, pd),
            1.0 - smoothstep(r * 1.025 * 0.9, r * 1.025, pd));
        float rim = smoothstep(r * 0.55, r, pd) * 0.7 + 0.3;
        ghosts += body * rim * GT[i] * (GK[i] * 0.0028 / (r * r));
    }
    // ghosts collapse onto the sun and fade as it nears the centre
    float offAxis = smoothstep(0.02, 0.2, length(s));

    // halo: faint dispersive ring around the image centre, strongest with the sun off-axis
    float rc = length(p);
    vec3 halo = vec3(
        1.0 - smoothstep(0.0, 0.03, abs(rc - 0.43)),
        1.0 - smoothstep(0.0, 0.03, abs(rc - 0.445)),
        1.0 - smoothstep(0.0, 0.03, abs(rc - 0.46)))
        * smoothstep(0.25, 0.8, length(s)) * 0.12;

    // starburst + veiling glare around the disc (LensFlare.js:166-195)
    vec2 q = p - s;
    float rq = max(length(q), 1e-4);
    float aq = atan(q.y, q.x) + FLARE_ROT;
    float px = 1.0 / max(resolution.y, 1.0);
    float seg = HZ_PI / float(FLARE_BLADES);
    float k = floor(aq / seg + 0.5);
    float perp = abs(sin(aq - k * seg)) * rq;
    float ki = k - 2.0 * float(FLARE_BLADES) * floor(k / (2.0 * float(FLARE_BLADES)));
    float h1 = fract(sin(ki * 12.9898 + 4.1) * 43758.5453);
    float h2 = fract(sin(ki * 78.233 + 1.7) * 43758.5453);
    float width = px * 0.8 + rq * 0.003;
    float line = exp(-(perp * perp) / (width * width)) * (px * 0.8 / width);
    float len = 0.05 + 0.08 * h1;
    vec3 lenC = vec3(len * 1.12, len, len * 0.88);
    vec3 taper = exp(-rq / lenC - (rq * rq) / (lenC * lenC * 4.0));
    vec3 spikes = line * taper * (0.45 + 0.55 * h2) * 1.4;
    // fine short streaks around the disc: smooth angular noise
    float t = (aq * (1.0 / (2.0 * HZ_PI)) + 0.5) * 48.0;
    float ti = floor(t);
    float hA = fract(sin((ti - 48.0 * floor(ti / 48.0)) * 91.345) * 43758.5453);
    float hB = fract(sin((ti + 1.0 - 48.0 * floor((ti + 1.0) / 48.0)) * 91.345) * 43758.5453);
    float n = mix(hA, hB, smoothstep(0.0, 1.0, t - ti));
    float fine = pow(n, 5.0) * exp(-rq / 0.03) * 0.3;
    float glow = exp(rq * -5.0) * 0.05 + exp(rq * -40.0) * 0.4;
    vec3 burst = spikes + vec3(fine + glow);

    return light * (ghosts * offAxis + halo + burst);
}

// ============================================================ lens droplets (LensDroplets.js)
// Water left on the lens after surfacing: two layers of small de-focused drops (clinging / sliding),
// each a tiny fisheye that shows a blurred inverted view with a bright highlight and a dark edge,
// plus thin wet trails above the sliding drops. Applied at output resolution to the pre-exposure
// HDR (the reference wraps its lensSharp in lensDroplets before `* exposure`), so the drops stay
// glued to the lens while the scene moves. `twDroplets.x` is wet (0..1), `y` age in seconds.
struct LensAcc { vec2 n2; float cover; float trail; };

vec2 lensHash2(vec2 p)
{
    uvec2 v = floatBitsToUint(p) * 1664525u + 1013904223u;
    v.x += v.y * 1664525u; v.y += v.x * 1664525u;
    v = v ^ (v >> uvec2(16u));
    v.x += v.y * 1664525u; v.y += v.x * 1664525u;
    v = v ^ (v >> uvec2(16u));
    return vec2(v >> uvec2(8u)) / 16777216.0;
}

// lensSharp at another pixel: the un-exposed composed HDR (beauty + bloom). Flare/sharpen are
// skipped inside a drop (the reference evaluates its full lensSharp, but a drop is a defocused
// 4-30 px lens; the difference is below the blurred interior).
vec3 lensAt(vec2 uv)
{
    return textureLod(beautyTex, uv, 0.0).rgb
         + textureLod(bloomTex, uv, 0.0).rgb * bloomStrength;
}

// lensBlurred: the reference's half-res resolved image + bloom. The port has no half-res resolved
// target; a 4-tap box of the beauty plus the bloom is the same out-of-focus look.
vec3 lensBlurredAt(vec2 uv)
{
    vec2 px = 1.0 / resolution;
    vec3 b = textureLod(beautyTex, uv + vec2(px.x, 0.0), 0.0).rgb
           + textureLod(beautyTex, uv - vec2(px.x, 0.0), 0.0).rgb
           + textureLod(beautyTex, uv + vec2(0.0, px.y), 0.0).rgb
           + textureLod(beautyTex, uv - vec2(0.0, px.y), 0.0).rgb;
    b *= 0.25;
    return b + textureLod(bloomTex, uv, 0.0).rgb * bloomStrength;
}

void lensLayer(vec2 p, float cell, float rMin, float rMax, float density, bool slide,
               float wet, float age, float seed, inout LensAcc acc)
{
    vec2 c0 = floor(p / cell);
    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec2 c = c0 + vec2(float(i), float(j));
            vec2 h = lensHash2(c + vec2(seed));
            if (h.x >= density) continue;               // no drop in this cell
            vec2 h2 = lensHash2(c + vec2(seed + 17.3));
            vec2 center = (c + (vec2(0.2) + h2 * 0.6)) * cell;
            // evaporation shrinks drops; big ones last longer
            float life = clamp(wet * 1.6 - h2.y * 0.6, 0.0, 1.0);
            float r = mix(rMin, rMax, h.y * h.y) * sqrt(life);
            if (slide)
            {
                // heavy drops start sliding after a delay and accelerate
                float t0 = h2.x * 3.0 + 0.4;
                float s = max(age - t0, 0.0);
                float dy = s * s * (r * 3.5);
                center.y += dy;
                // wet streak above a sliding drop (p.y grows downward)
                float dxT = abs(p.x - center.x);
                float above = center.y - p.y;
                float tr = (1.0 - smoothstep(0.0, r * 0.45, dxT))
                         * smoothstep(0.0, 0.01, above) * (1.0 - smoothstep(0.0, dy + 0.01, above));
                acc.trail = max(acc.trail, tr * life);
            }
            // irregular outline: a few lobes, sliding drops stretched vertically
            vec2 d = (p - center) * vec2(1.0, slide ? 0.8 : 1.0);
            float rB = max(r * 1.18, 1e-4);
            if (dot(d, d) >= rB * rB) continue;
            float ang = atan(d.y, d.x);
            float wobble = 1.0 + sin(ang * 3.0 + h.x * 40.0) * 0.12 + sin(ang * 5.0 + h2.y * 30.0) * 0.06;
            vec2 q = d / max(r * wobble, 1e-4);
            float rq = dot(q, q);
            float a = 1.0 - smoothstep(0.7, 1.0, rq);
            if (a > acc.cover) { acc.n2 = q; acc.cover = a; }
        }
    }
}

vec3 lensDroplets(vec3 base, vec2 uv)
{
    float wet = twDroplets.x;
    if (wet <= 0.001 || twDroplets.w <= 0.0) return base;
    float aspect = max(resolution.x / resolution.y, 1.0);
    vec2 p = vec2(uv.x * aspect, 1.0 - uv.y);           // y grows downward on screen
    float age = twDroplets.y;
    float seed = twDroplets.z;
    LensAcc acc;
    acc.n2 = vec2(0.0); acc.cover = 0.0; acc.trail = 0.0;
    lensLayer(p, 0.05, 0.003, 0.011, wet * 0.5, false, wet, age, seed, acc);   // clinging small drops
    lensLayer(p, 0.13, 0.010, 0.026, wet * 0.22, true, wet, age, seed, acc);   // sliding large drops
    vec3 col = base;
    if (acc.cover > 0.001)
    {
        vec2 n2 = acc.n2;
        float r2 = min(dot(n2, n2), 1.0);
        float nz = sqrt(max(1.0 - r2, 0.0));
        // a drop is a strong fisheye lens: the image inside is inverted and blurred
        vec2 off = n2 * -0.05 * (1.0 - nz * 0.5);
        vec2 uv2 = clamp(uv + vec2(off.x / aspect, -off.y), vec2(0.0), vec2(1.0));
        vec3 inside = lensAt(uv2);
        float edge = smoothstep(0.45, 1.0, r2);
        float highlight = (1.0 - smoothstep(0.0, 0.3, length(n2 - vec2(-0.3, -0.4)))) * 0.35;
        vec3 dropCol = inside * mix(1.04, 0.7, edge) + inside * highlight;
        col = mix(col, dropCol, acc.cover);
    }
    // wet trails: slight blur and darkening
    col = mix(col, lensBlurredAt(uv) * 0.9, acc.trail * 0.6);
    return col;
}

// Final display colour at a neighbour pixel (exposure + grade + vignette + ACES + sRGB), used by
// the FXAA edge blend. Flare, droplets and grain are per-pixel lens/tonemap effects and are skipped
// in the neighbours: the blend weight is at most 0.5 and only on luma edges.
vec3 toneAt(vec2 uv, float adapted)
{
    vec3 b = textureLod(beautyTex, uv, 0.0).rgb;
    vec3 bl = textureLod(bloomTex, uv, 0.0).rgb * bloomStrength;
    vec3 x = (b + bl) * adapted;
    x *= vec3(1.0 + 0.02, 1.0, 1.0 - 0.02);
    float l = dot(x, vec3(0.2126, 0.7152, 0.0722));
    x = mix(vec3(l), x, twGrade.x);
    x = pow(max(x, vec3(0.0)) / 0.18, vec3(twGrade.y)) * 0.18;
    vec2 q = uv - 0.5;
    x *= clamp(1.0 - twGrade.z * dot(q, q) * 1.35, 0.0, 1.0);
    x = acesFilmicToneMapping(x, exposure * exp2(evOffset));
    return linearToSrgb(clamp(x, 0.0, 1.0));
}

void main()
{
    vec4 probe = texture(sceneNormalDepth, vUV);
    vec3 base = textureLod(beautyTex, vUV, 0.0).rgb;

    // Diagnostics written by the beauty pass (AO channels, raw HDR) pass straight through: they
    // are already in display units and must not be exposed / graded a second time.
    if (twAoDebug > 0.5 && (twAoDebug < 10.0 || (twAoDebug > 60.0 && twAoDebug < 61.5)))
    {
        fragColor = vec4(clamp(base, 0.0, 1.0), 1.0);
        return;
    }

    // Camera motion blur: reproject this pixel's world position with the previous frame's
    // view-projection and blur along the resulting screen-space delta. The reference reads a
    // velocity buffer (camera + objects); this renderer has no velocity target, so this is the
    // camera half of it, which is the one a panning/driving shot actually shows. Sky pixels (depth
    // 0) reproject a far point along their world ray (MotionBlur.js mbUvVelocity): clouds and the
    // sky move with camera rotation too. A still camera gives an exact zero delta.
    vec3 hdr = base;
    if (twMotionBlur > 0.001)
    {
        vec2 vel = vec2(0.0);
        vec3 wp = vec3(0.0);
        bool havePoint = false;
        if (probe.a > 0.0 && probe.a < 3000.0)
        {
            wp = (twViewInv * vec4(viewPosition(vUV, probe.a), 1.0)).xyz;
            havePoint = true;
        }
        else if (probe.a <= 0.0)
        {
            vec3 ray = vec3((vUV * 2.0 - 1.0) * projParams, -1.0);
            vec3 dirW = normalize((twViewInv * vec4(ray, 0.0)).xyz);
            wp = eyePos + dirW * 5000.0;
            havePoint = true;
        }
        if (havePoint)
        {
            vec4 pc = twPrevViewProj * vec4(wp, 1.0);
            if (abs(pc.w) > 1e-5)
                vel = (vUV - (pc.xy / pc.w * 0.5 + 0.5)) * twMotionBlur;
        }
        // A bad previous matrix (first frame, teleport) must not smear across the frame.
        float vl = length(vel * resolution);
        if (vl > 64.0) vel *= 64.0 / vl;
        // Reference MotionBlur.js: a pixel whose velocity is below half a pixel is left untouched.
        // This is what keeps a still --shot pixel-identical (and keeps the 8-tap gather off the
        // GPU when nothing moves).
        if (vl >= 0.25)
        {
            hdr = vec3(0.0);
            const int MB_TAPS = 8;
            for (int i = 0; i < MB_TAPS; ++i)
            {
                float k = float(i) / float(MB_TAPS - 1) - 0.5;
                hdr += textureLod(beautyTex, clamp(vUV + vel * k, vec2(0.0), vec2(1.0)), 0.0).rgb;
            }
            hdr /= float(MB_TAPS);
        }
    }

    // --- sharpen ----------------------------------------------------------------------------
    // Contrast-adaptive unsharp mask: a four-tap cross, weighted by how much the pixel's depth
    // agrees with its neighbours. Sharpening across a silhouette is what produces the white rim
    // around every palm frond against the sky, so the depth difference gates it off there.
    vec2 texel = 1.0 / resolution;
    if (twPost.z > 0.001)
    {
        float d0 = texture(sceneNormalDepth, vUV).a;
        vec3 blur = vec3(0.0);
        float wsum = 0.0;
        for (int i = 0; i < 4; ++i)
        {
            vec2 o = (i == 0) ? vec2(texel.x, 0.0) : (i == 1) ? vec2(-texel.x, 0.0)
                   : (i == 2) ? vec2(0.0, texel.y) : vec2(0.0, -texel.y);
            float dn = texture(sceneNormalDepth, vUV + o).a;
            // Empty depth (sky) is a mismatch of its own: 0 there, real distance here.
            float agree = 1.0 - smoothstep(0.0, 0.06, abs(dn - d0) / max(d0, 1.0));
            if ((dn <= 0.0) != (d0 <= 0.0)) agree = 0.0;
            blur += textureLod(beautyTex, vUV + o, 0.0).rgb * agree;
            wsum += agree;
        }
        if (wsum > 0.5)
        {
            blur /= wsum;
            vec3 detail = hdr - blur;
            // Only the mid frequencies: the reference's sharpen is contrast-adaptive, and clipping
            // the difference keeps a bright sun glint from growing a halo.
            hdr += clamp(detail, vec3(-0.6), vec3(0.6)) * twPost.z * 1.35;
        }
    }

    // --- auto exposure + bloom (still un-exposed: the reference's lensSharp) -------------------
    // The reference accumulates the bloom chain (D0..D4 tent-up sum) and adds it with post.bloom
    // (0.05) before the exposure: lensSharp = rcas + bloomAt; c = lensSharp * exposure. The old
    // single-pass 16-tap ring was thresholded and sampled textureLod(..., 1.5) on a target with no
    // mips, which both missed the sky's ambient glow and copied the sun into 16 ghosts.
    float adapted = texture(exposureMeter, vec2(0.5)).r;
    vec3 bloom = textureLod(bloomTex, vUV, 0.0).rgb;
    vec3 lens = hdr + bloom * bloomStrength;

    // --- lens flare (LensFlare.js; before exposure, like flareLight() in lensSharp) -----------
    if (twPost.w > 0.001 && sunScreen.z > 0.5)
    {
        float vis = flareVisibility();
        lens += flareLight(vUV, vis);
    }

    // --- lens droplets (LensDroplets.js; wraps lensSharp before exposure) ----------------------
    lens = lensDroplets(lens, vUV);

    vec3 c = lens * adapted;

    if (twAoDebug > 0.5)
    {
        // exposure meter readback: 62 shows adapted/6, 63 shows the metered average luminance * 4
        if (twAoDebug > 61.5 && twAoDebug < 62.5)
        { fragColor = vec4(vec3(adapted / 6.0), 1.0); return; }
        if (twAoDebug > 62.5 && twAoDebug < 63.5)
        { fragColor = vec4(vec3(texture(exposureMeter, vec2(0.5)).g * 4.0), 1.0); return; }
        // P7: the meter's three channels directly: r = adapted, g = target, b = average luminance.
        if (twAoDebug > 63.5 && twAoDebug < 64.5)
        {
            vec4 em = texture(exposureMeter, vec2(0.5));
            fragColor = vec4(em.r, em.b, em.g, 1.0);
            return;
        }
    }

    // --- grade (reference order: white balance, saturation, contrast about mid grey) --------
    // PostFX.js:520-524 applies these in linear HDR before the tonemap. Contrast is the slider value
    // itself as the slope around 0.18, not a 0..1 blend.
    c *= vec3(1.0 + 0.02, 1.0, 1.0 - 0.02);
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = mix(vec3(lum), c, twGrade.x);
    c = pow(max(c, vec3(0.0)) / 0.18, vec3(twGrade.y)) * 0.18;

    vec2 q = vUV - 0.5;
    // Vignette is applied before the tonemap, as a lens falloff, and its strength is a slider.
    float vig = 1.0 - twGrade.z * dot(q, q) * 1.35;
    c *= clamp(vig, 0.0, 1.0);

    float n = fract(sin(dot(vUV * resolution, vec2(12.9898, 78.233))) * 43758.5453);
    c += (n - 0.5) * twGrade.w;

    // --- tone map + output transfer ---------------------------------------------------------
    // THREE.ACESFilmicToneMapping's fitted curve, then the sRGB transfer the reference performs
    // explicitly for its bgra8unorm canvas (PostFX.js:535-539).
    c = acesFilmicToneMapping(c, exposure * exp2(evOffset));
    c = linearToSrgb(clamp(c, 0.0, 1.0));

    // --- compact FXAA on the display-referred image (TW_FXAA=0 falls back to the raw output) ---
    // The port has no TAAU; a 5-tap luma-direction edge blend takes the worst of the palm/railing
    // aliasing off the 2560p frames. Neighbours are reconstructed through the same exposure + ACES +
    // sRGB, so it is a colour-preserving blend along the edge, not a blur of the graded image.
    // With TAA in the chain this pass feeds the temporal resolve instead of the window: FXAA is
    // bypassed (the TAA resolve is the anti-aliasing) and the dither moves to the display blit,
    // after the history. TW_FXAA still selects FXAA vs raw when TW_TAA=0.
    if (twFxaa > 0.5 && twTaaOn < 0.5)
    {
        vec2 px = 1.0 / resolution;
        vec3 tN = toneAt(vUV + vec2(0.0, px.y), adapted);
        vec3 tS = toneAt(vUV - vec2(0.0, px.y), adapted);
        vec3 tW = toneAt(vUV - vec2(px.x, 0.0), adapted);
        vec3 tE = toneAt(vUV + vec2(px.x, 0.0), adapted);
        float lM = luma(c), lN = luma(tN), lS = luma(tS), lW = luma(tW), lE = luma(tE);
        float lMin = min(lM, min(min(lN, lS), min(lW, lE)));
        float lMax = max(lM, max(max(lN, lS), max(lW, lE)));
        if (lMax - lMin > max(0.0312, lMax * 0.125))
        {
            // edge direction from the luma gradient; blend along the dominant axis only
            float gx = abs(lW - lE);
            float gy = abs(lN - lS);
            vec3 nb;
            if (gx > gy)
                nb = (tW + tE) * 0.5;
            else
                nb = (tN + tS) * 0.5;
            float w = clamp((lMax - lMin) / max(lMax, 1e-3), 0.0, 1.0) * 0.5;
            c = mix(c, nb, w);
        }
    }

    // +-1 LSB dither before the 8-bit output: no banding in the sky gradient. TAA writes to a
    // half-float target and the display blit adds the dither after the resolve instead.
    if (twTaaOn < 0.5)
        c += (postHash(vUV * resolution) - 0.5) / 255.0;

    // --- title screen -----------------------------------------------------------------------
    // The reference frame is a title screen... Baked into one RGBA texture so the 3D pass stays a
    // 3D pass.
    if (titleAmount > 0.5)
    {
        vec4 ov = texture(titleOverlay, vec2(vUV.x, 1.0 - vUV.y));
        c = mix(c, ov.rgb, ov.a);
    }

    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
