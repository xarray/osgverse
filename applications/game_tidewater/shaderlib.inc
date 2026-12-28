// ============================================================================ GLSL library
//
// Every scene material used to carry its own copy of the noise, the sky gradient and the shadow
// lookup. That worked while there was one shadow cascade and one flat sky; it does not work with
// three cascades, a volumetric cloud deck that also has to cast shadows on the ground, physical
// atmosphere shared with the water's reflection, and caustics. So all of it lives here once and
// createProgram() prepends it to every fragment shader.
//
// Consequence worth remembering: a fragment shader must NOT redeclare any uniform or function that
// appears below, or the program fails to link with "redefinition".

#ifndef TW_SHADERLIB_INC
#define TW_SHADERLIB_INC

static const std::string GLSL_COMMON =
    std::string(R"GLSL(
// ---------------------------------------------------------------- shared uniform block
uniform vec3 sunDir;
uniform vec3 sunColor;
uniform vec3 skyZenith;
uniform vec3 skyHorizon;
uniform vec3 fogColor;
uniform vec3 eyePos;
uniform float fogDensity;
uniform float time;
// Ocean-only clock: the FFT / sea-detail / foam-flow phase. It runs at `time + TW_OCEAN_OFF`
// (the reference's bench stills are captured at G.time = 1000 s, so the port's FFT phase is
// aligned with them by an offset instead of moving the whole scene clock -- the swash/breakers/
// sky were calibrated at T0 = 0.26 and stay there).
uniform float twOceanTime;
// Shore-wave phase clock (TW_SHORE_OFF): the shore wave index/set + crest positions. The swash
// run-up (twShoreRunup) stays on `time`.
uniform float twWaveTime;

// ---------------------------------------------------------------- physical sky readbacks
// atmosphere.inc runs the reference's Hillaire LUT kernels on the CPU for the live sun and camera
// height, uploads the sky-view LUT and writes these values once per frame:
//   twSkyViewLUT     192x108 rgba16f sky radiance (Hillaire 2020, no sun disk)
//   twSkyViewParams  x = view height (km), yz = sun direction in the reference Y-up frame
//   skyIrradiance    cosine-weighted hemisphere mean of the sky radiance, E / PI
//                    (src/App.js:472-474 G.skyIrradiance)
//   horizonColor     average sky radiance just above the horizon (G.horizonColor)
//   twSunTrans       sun transmittance at sea level (G.sunColor / SUN_ILLUMINANCE)
uniform sampler2D twSkyViewLUT;
uniform vec4  twSkyViewParams;
uniform vec3  skyIrradiance;
uniform vec3  horizonColor;
uniform vec3  twSkyAmbientIrr;   // clear sky + cloud deck ambient (E/PI)
uniform vec3  twSunTrans;
// M1 Environment SH9 of the clear sky (cosine-convolved irradiance / PI, local z-up basis), baked on
// the CPU in atmosphere.inc from the same sky-view LUT the dome draws. See twSkyAmbient().
uniform vec3  twEnvSH[9];
uniform float twAmbModel;        // TW_AMB: 1 = M1 Environment SH9, 0 = old two-colour K fallback (A/B)

// ---------------------------------------------------------------- M2 night sky / local lights
// Reference: src/sky/Sky.js (skyStars / skyMoon / skyMoonSky), src/App.js:440-480 (night, moonDir,
// key light = moon after sunset, nightAmb), src/materials/LocalLights.js (8 nearest lights + the
// flashlight). sunDir is the KEY light (the sun by day, the moon once the sun is below -0.07);
// twRealSunDir is the actual sun, used by the sky's sun disk only. twNight is App.js's
// smoothstep(-sunDir.y, 0.02, 0.18), written once per frame by twApplyAtmosphere().
uniform float twNight;           // 0 = day, 1 = full night
uniform vec3  moonDir;           // moon direction (local z-up), App.js:449
uniform vec3  twRealSunDir;      // the real sun (below the horizon at night)
uniform float twStarGain;        // TW_STAR, debug multiplier on stars
uniform float twMoonGain;        // TW_MOON, debug multiplier on moon disk + moonlit sky
uniform vec4  twLocalPos[8];     // xyz, range^2
uniform vec4  twLocalCol[8];     // rgb * intensity, cos(inner cone)
uniform vec4  twLocalDir[8];     // spot axis, cos(outer cone) (-2: point light)
uniform int   twLocalCount;      // number of active slots (flashlight first, then lamps)
uniform float twFlashOn;         // for effects outside the lighting model (beam / motes)
uniform vec3  twFlashPos;
uniform vec3  twFlashDir;
uniform vec3  twFlashCol;
uniform vec2  twFlashCone;

// Mean sea level is z = 0; waterLevel is the running swash height, so the waterline moves up and
// down the beach instead of sitting on one fixed contour. underwater is 1 when the eye is below
// the surface.
uniform float waterLevel;
uniform float underwater;

// Lambertian diffuse divides the incident irradiance by pi; the reference's lighting module does
// this in one place (engine/render/wgsl/lighting.js: acc.directDiffuse += irradiance * albedo *
// INV_PI). The materials here used to multiply sunColor (which already carries the reference's
// SUN_ILLUMINANCE = 11) by a bare artistic gain of 1.35..1.75, so the lit sand arrived about 5x
// above the sky and the auto exposure had to crush the whole frame to keep it off the ACES
// shoulder -- the sand went white, the palms went black, and every shadow disappeared.
const float TW_INV_PI = 0.31830988618;

// Swash height at a beach position. This is the edge that defines the waterline, so its shape is
// the shape of the shore: one long beat gives the tide, and three shorter ones ride on top so the
// edge wanders instead of retracting along a perfect contour. The shorter beats do not scale with
// the tide level -- when the set drains out the runnels are still there, a few centimetres deep.
float twSwashAt(vec2 xz)
{
    float tide = waterLevel;
    float run = 0.058 * sin(xz.x * 0.212 + xz.y * 0.171 + time * 1.15)
              + 0.032 * sin(xz.x * 0.553 - xz.y * 0.487 - time * 1.94)
              + 0.017 * sin(xz.x * 1.370 + xz.y * 1.180 + time * 2.90);
    return tide * (0.82 + 0.18 * sin(xz.x * 0.055 + xz.y * 0.037 + time * 0.63)) + run;
}

// ------------------------------------------------------------------------------ hashing
float twHash(vec2 p)
{
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}

// The generic hash above is fine for continuous noise coordinates, but on integer cell ids
// fract(id * 127.1) == fract(id * 0.1) and fract(id * 311.7) == fract(id * 0.7): it repeats every
// ten cells and paints diagonal stripes across any cellular field. This variant has no such
// periodicity and is used only for the discrete cumulus cells.
float twHashCell(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float twNoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = twHash(i);
    float b = twHash(i + vec2(1.0, 0.0));
    float c = twHash(i + vec2(0.0, 1.0));
    float d = twHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float twFbm(vec2 p, int octaves)
{
    float s = 0.0, a = 0.5, n = 0.0;
    for (int i = 0; i < 6; ++i)
    {
        if (i >= octaves) break;
        s += a * twNoise(p);
        n += a;
        p = p * 2.03 + 17.3;
        a *= 0.5;
    }
    return s / max(n, 1e-4);
}

// F2 - F1 of a Worley cell: the bright ridges between cells are the classic caustic web.
float twCausticCell(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    float d1 = 8.0, d2 = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
        {
            vec2 g = vec2(float(x), float(y));
            vec2 o = vec2(twHash(i + g), twHash(i + g + 19.7));
            vec2 r = g + o - f;
            float d = dot(r, r);
            if (d < d1) { d2 = d1; d1 = d; }
            else if (d < d2) { d2 = d; }
        }
    return clamp(sqrt(d2) - sqrt(d1), 0.0, 1.0);
}

// ------------------------------------------------------------------- physical atmosphere
// Analytic exponential atmosphere (Rayleigh + Mie, single scattering). The optical depth along a
// straight ray through an exponential profile has a closed form, so the only loop is the one that
// integrates in-scattering, not the one that integrates density.
const float ATMO_H_R  = 8000.0;                 // Rayleigh scale height, m
const float ATMO_H_M  = 1200.0;                 // Mie scale height, m
const vec3  ATMO_BETA_R = vec3(5.802e-6, 13.558e-6, 33.1e-6);
// 7.2e-6, not 21e-6. 21 is marine haze at its worst, and with the 0.76 forward lobe on top of it the
// grazing rays picked up so much Mie that the whole lower sky came out neutral grey -- a blue dome
// seen through a permanent fog bank. The reference's mieScale of 1 works out to about 4e-6, so this
// still carries a touch more haze than it does, and the horizon stays pale without going white.
const float ATMO_BETA_M = 7.2e-6;
const float ATMO_TOP = 60000.0;

// Height-integrated density from h0 to the top of the atmosphere, for a ray with vertical
// component dz. Grazing rays asymptote, so |dz| is floored.
float twDensityIntegral(float h0, float dz, float scaleHeight)
{
    float d = max(abs(dz), 0.008);
    float e0 = exp(-max(h0, 0.0) / scaleHeight);
    float e1 = exp(-ATMO_TOP / scaleHeight);
    return scaleHeight / d * max(e0 - e1, 0.0);
}

float twRayleighPhase(float mu)
{
    return 0.0596831 * (1.0 + mu * mu);          // 3 / (16 pi)
}

float twMiePhase(float mu, float g)
{
    float g2 = g * g;
    return 0.0795775 * (1.0 - g2) / pow(max(1.0 + g2 - 2.0 * g * mu, 1e-3), 1.5);
}

// Radiance of the sky in direction d, as seen from the ground. Returns linear radiance.
vec3 twAtmosphere(vec3 d)
{
    const int STEPS = 10;
    float mu = dot(d, sunDir);

    // Up-going rays travel to space; grazing and downward rays get a capped slab so the horizon
    // stays hazy instead of blowing up.
    float dz = max(d.z, 0.0);
    float pathLen = (dz > 0.02) ? min(ATMO_TOP / dz, 120000.0) : 60000.0;

    vec3 sumR = vec3(0.0), sumM = vec3(0.0);
    float odR = 0.0, odM = 0.0;
    for (int i = 0; i < STEPS; ++i)
    {
        float t = (float(i) + 0.5) / float(STEPS) * pathLen;
        float h = t * dz;                        // eye height is negligible at this scale
        float dR = exp(-h / ATMO_H_R);
        float dM = exp(-h / ATMO_H_M);
        float stepLen = pathLen / float(STEPS);
        odR += dR * stepLen;
        odM += dM * stepLen;

        // Transmittance from this sample point to the sun.
        float sr = twDensityIntegral(h, sunDir.z, ATMO_H_R);
        float sm = twDensityIntegral(h, sunDir.z, ATMO_H_M);
        vec3 tau = ATMO_BETA_R * (odR + sr) + ATMO_BETA_M * 1.11 * (odM + sm);
        vec3 atten = exp(-tau);

        sumR += atten * dR * stepLen;
        sumM += atten * dM * stepLen;
    }

    vec3 scat = ATMO_BETA_R * sumR * twRayleighPhase(mu)
              + ATMO_BETA_M * sumM * twMiePhase(mu, 0.76);
    // The radiance has to sit in the same range as the lit ground, not three times above it. At
    // 34 the sky came out at HDR 4-5 while sunlit sand sat at 1.4, so the whole dome landed inside
    // the ACES shoulder and every bit of its colour was compressed into a grey band: a physically
    // plausible blue sky that tonemaps to dishwater. Bring it down and the gamut survives.
    // sunColor now carries the reference's 11-unit illuminance; the old 20x gain was written for
    // a unit sun. At 20 the Rayleigh term alone clipped to white and the whole dome tonemapped to
    // a flat pale sheet. 1.8 restores a deep blue zenith with a pale horizon.
    vec3 single = scat * sunColor * 1.8;
    // Multiple scattering: light that has bounced more than once fills the sky with a fairly
    // isotropic glow. Leaving it out is the classic tell of a single-scattering-only sky -- a
    // zenith far too dark and too saturated to look like air.
    vec3 multi = skyZenith * (0.50 + 0.30 * pow(clamp(d.z, 0.0, 1.0), 0.6));
    return single + multi * 0.45;
}

// Total sun transmittance: the reference reads this back from the transmittance LUT
// (Atmosphere.js:454, readback [4..6]) and multiplies it by SUN_ILLUMINANCE for G.sunColor. The CPU
// port stores exactly that value in twSunTrans; the old Kasten-Young fit here was warm-neutral where
// the reference is amber (R/B 1.58 at 27 degrees instead of 1.19).
vec3 twSunTransmittance()
{
    return twSunTrans;
}

// ---------------------------------------------------------------- visible sky dome
// The *drawn* sky *and* the sea's mirror of it, as one function. This is the reference's
// atmosphereSkyLuminance() (src/sky/Atmosphere.js:197-216) applied to the sky-view LUT that
// atmosphere.inc builds with the same kernels: the warp is a line-for-line port, so the dome, the
// water reflection and the aerial haze all sample the same physical sky (multiple scattering and
// ozone included) instead of the old authored three-stop gradient.
//
// d is this scene's z-up direction; the LUT is in the reference's Y-up frame. The world mapping is
// P_local = (-x_ref, z_ref, y_ref), so d_ref = (-d.x, d.z, d.y).
const float ATMO_RG = 6360.0;
const float ATMO_PI = 3.14159265358979;

// ---------------------------------------------------------------- M2 night sky
// Port of the reference's skyStars / skyMoon / skyMoonSky (src/sky/Sky.js:98-160). The reference
// composites them over the same sky-view LUT this port already samples:
//   skyBackground = atmosphereSkyLuminance + skyMoonSky + skyStars * starK
// with starK = 1 in the main view and 0.08 in water reflections / cloud ambient (rough water
// spreads point sources). twSkyDome() is the shared "everything behind the clouds" sample, so the
// night terms live here: the dome, the water's mirror, the wet-sand mirror, the breakers, the fog
// and the cloud ambient all read the same moonlit sky. sky.frag adds the remaining 0.92 of the
// stars plus the moon disk on the main view.
float twHash13(vec3 p)
{
    vec3 p3 = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Stars: one candidate per cell of a 160-cell cube-face grid, jittered inside it, power-law
// magnitude distribution, denser along the Milky Way. They emerge after civil twilight: the
// brightest first, the faintest once the sun is 16 degrees down.
vec3 twStars(vec3 dir)
{
    float nightK = twNight * twStarGain;
    if (nightK < 0.001) return vec3(0.0);
    const float STAR_CELLS = 160.0;
    vec3 a = abs(dir);
    bool onX = a.x > a.y && a.x > a.z;
    bool onY = a.y > a.z;
    float face = onX ? (sign(dir.x) + 2.0) : (onY ? (sign(dir.y) + 5.0) : (sign(dir.z) + 8.0));
    vec2 uv = (onX ? dir.yz / a.x : (onY ? dir.xz / a.y : dir.xy / a.z)) * STAR_CELLS;
    vec3 cell = vec3(floor(uv), face);
    float h = twHash13(cell);
    // pole of the Milky Way band: MW = normalize(0.3, 0.2, 1) in the reference's Y-up frame; the
    // port's z-up frame maps it as (-x, z, y), i.e. (-0.2822, 0.9408, 0.1882).
    float bx = dot(dir, vec3(-0.2822, 0.9408, 0.1882)) * 4.0;
    float band = exp(-bx * bx);
    bool has = h < band * 0.035 + 0.025;
    float uc = max(twHash13(cell + 7.7), 2e-4);
    float m = log2(uc) * 0.602 + 6.5;
    // limiting magnitude: -1 when the sun is 6 deg below the horizon, 6.5 below 16 deg
    float dark = 1.0 - smoothstep(-0.28, -0.10, twRealSunDir.z);
    dark = max(dark, smoothstep(0.9, 0.999, twNight));   // TW_NIGHT=1 forces a fully dark sky
    float vis = smoothstep(m - 0.6, m + 0.6, dark * 7.5 - 1.0) * (has ? 1.0 : 0.0);
    vec2 sp = (floor(uv) + vec2(twHash13(cell + 3.1), twHash13(cell + 5.7)) * 0.4 + 0.3) / STAR_CELLS;
    vec3 sdir = normalize(onX ? vec3(sign(dir.x), sp)
                    : (onY ? vec3(sp.x, sign(dir.y), sp.y) : vec3(sp, sign(dir.z))));
    float d = length(dir - sdir) * STAR_CELLS;
)GLSL")
    + R"GLSL(    float flux = pow(uc, -0.8);
    float size = log2(flux) * 0.08 + 1.0;
    float psf = exp(d * d / (size * size) * -50.0) / (size * size);
    // subtle scintillation, stronger low in the sky
    float tw = sin(time * (twHash13(cell + 13.3) * 9.0 + 5.0) + h * 60.0)
             * mix(0.18, 0.06, clamp(dir.z * 2.0, 0.0, 1.0)) + 1.0;
    vec3 col = mix(vec3(1.0, 0.8, 0.6), vec3(0.75, 0.85, 1.0), twHash13(cell + 17.0)) * 0.5 + 0.5;
    vec3 star = col * (psf * flux * vis * tw * 0.0075);
    // diffuse glow of the Milky Way
    vec3 glow = vec3(0.55, 0.6, 0.75) * (band * dark * 0.0035);
    // atmospheric extinction toward the horizon
    return (star + glow) * nightK * smoothstep(0.0, 0.2, dir.z);
}

vec3 twMoonSky(vec3 dir)
{
    if (twNight < 0.001) return vec3(0.0);
    float cosA = dot(dir, moonDir);
    float ang = acos(clamp(cosA, -1.0, 1.0));
    float aureole = exp(ang * -14.0) * 2.4 + exp(ang * -2.5) * 0.9;
    float grad = mix(1.7, 1.0, clamp(dir.z * 3.0, 0.0, 1.0));
    float up = smoothstep(-0.05, 0.15, moonDir.z);
    return vec3(0.005, 0.0068, 0.0105) * (grad + aureole) * twNight * up * twMoonGain;
}

vec3 twMoonDisk(vec3 dir)
{
    if (twNight < 0.001) return vec3(0.0);
    float cosA = dot(dir, moonDir);
    float ang = acos(clamp(cosA, -1.0, 1.0));
    float r = ang / 0.0048;
    float mask = 1.0 - smoothstep(0.92, 1.0, r);
    return vec3(0.9, 0.92, 1.0) * mask * 3.0 * twNight * twMoonGain * smoothstep(-0.02, 0.02, dir.z);
}

vec3 twSkyDome(vec3 d)
{
    if (twSkyViewParams.w < 0.5) return vec3(0.0);
    vec3 dr = vec3(-d.x, d.z, d.y);

    float viewH = twSkyViewParams.x;
    float vHorizon = sqrt(max(viewH * viewH - ATMO_RG * ATMO_RG, 0.0));
    float beta = acos(vHorizon / viewH);
    float zenithHorizonAngle = ATMO_PI - beta;
    float viewZenithAngle = acos(clamp(dr.y, -1.0, 1.0));

    float vCoordA = (1.0 - sqrt(max(1.0 - viewZenithAngle / zenithHorizonAngle, 0.0))) * 0.5;
    float vCoordB = sqrt(max((viewZenithAngle - zenithHorizonAngle) / beta, 0.0)) * 0.5 + 0.5;
    float v = (viewZenithAngle < zenithHorizonAngle) ? vCoordA : vCoordB;

    // azimuth relative to the sun (the LUT is symmetric about the sun's azimuth)
    vec2 sunH = normalize(vec2(twSkyViewParams.y, twSkyViewParams.z) + vec2(1e-5, 0.0));
    vec2 dirH = normalize(vec2(dr.x, dr.z) + vec2(1e-5, 0.0));
    float lightViewCos = dot(sunH, dirH);
    float u = sqrt(clamp(lightViewCos * -0.5 + 0.5, 0.0, 1.0));

    vec2 suv = vec2(u * (191.0 / 192.0) + 0.5 / 192.0, v * (107.0 / 108.0) + 0.5 / 108.0);
    // NOTE: a half-texel dither here was measured and did NOT change the fan-shaped streaks that
    // show up at a low sun, so the artifact is not LUT sampling jitter; they are left un-dithered
    // on purpose until the real source is found (see RUN.md section 20).
    vec3 L = texture(twSkyViewLUT, suv).rgb;
    // M2: moonlit sky + a trace of the stars for every reflection/ambient consumer (the reference's
    // skyReflectionRadiance, STAR_REFLECTION = 0.08). sky.frag adds the remaining 0.92 of the stars
    // and the moon disk for the main view.
    if (twNight > 0.001) L += twMoonSky(d) + twStars(d) * 0.08;
    return L;
}

// Sky radiance used for the cloud ambient / aerial perspective / far melt and the haze: the
// reference's scSky() = atmosphereSkyLuminance(dir) + skyIrradiance * night (SkyProClouds.js:207-
// 209; AirHaze uses the same sky). At night the LUT is black and the moonlit cloud deck + horizon
// band are lit by the blue skyIrradiance fill; in daylight twNight is 0 and this is twSkyDome().
vec3 twSkyAmbientDir(vec3 d)
{
    return twSkyDome(d) + skyIrradiance * twNight;
}

// Ambient (irradiance / PI) from the sky: defined after the cloud uniforms below (it reads
// twCloudCover / skyIrradiance / sunColor). The old two-colour fallback that used to live here
// (mix(horizonColor*0.25, skyIrradiance, N.z*0.5+0.5)) was replaced by the Environment SH9 in M1;
// see twSkyAmbient() further down.

// ---------------------------------------------------------------- volumetric cloud deck
//
// Port of src/sky/SkyProClouds.js ("Partly cloudy"). One shell of cumulus density built from
//
//   * the reference's 29 km weather field (WEATHER_WGSL: 4-cell 5-octave mass + 6-cell 6-octave
//     detail, its `weather.coverage` 0.26 offset folded in) -- baked to weather_1024.raw;
//   * mip 0 of its 64^3 Perlin-Worley base shape (baseShape64.bin) for the dilation of the column
//     top and the two erosion octaves that carve the silhouette;
//   * an 8-tap cone march toward the sun (25 m local segment + 7 taps growing 1.7x and spread 3
//     degrees off-axis), Beer-Powder, base self-shadow and three multiple-scattering octaves;
//   * a sky-visibility-weighted ambient plus the sea's bounce, as in the reference's lighting.
//
// The same density is used by the ground bounce and the water reflection, so every consumer sees
// one deck. Before P4 the sky was a thresholded fbm on one plane while this 3-D field existed only
// for the ground shadow: the visible clouds had no volume and the shadow belonged to a deck that
// was never drawn.
const vec2  CLOUD_WIND = vec2(4.6, 2.7);
uniform sampler2D twCloudWeather;  // 29 km tileable weather field (round15/tools/bake_weather.py)
uniform sampler3D twCloudShape;    // reference baseShape64.bin: R/G/B = three octaves
uniform vec2  twCloudShell;        // x = deck base altitude (m), y = deck thickness (m)
uniform float twCloudCover;        // 0..1
uniform float twCirrus;            // 0..1, the high ice-crystal veil
uniform float cloudSunGain;        // debug gain on the sun term (TW_CSUN)
uniform float cloudAmbientGain;    // debug gain on the sky ambient (TW_CAMB)
uniform float cirrusGain;          // P6: optical-depth gain of the high cirrus sheet (TW_CIRG)

// ---------------------------------------------------------------- M1 Environment SH9 ambient
// Reference: src/sky/Environment.js:171-248. The reference renders sky+clouds (no sun disk) into a
// 128^2 cube every few seconds, projects the upper hemisphere onto SH9 and installs hookEnvDiffuse;
// every material's indirect diffuse is diffuseColor * envDiffuse(N) (lighting.js:441-461). The port
// has no cube pass, so:
//   * the clear-sky half is integrated on the CPU in atmosphere.inc from the same sky-view LUT the
//     dome samples (cosine-convolved irradiance / PI, 9 coefficients in the local z-up basis);
//   * the cloud deck's share (the cloud layer is most of the diffuse ambient) is added here from the
//     reference's own full-sky SH9, probed headless with Dawn at the review TODs:
//       16.2  up=(0.158,0.242,0.406) toward-sun=(0.173,0.238,0.335) away/side=(0.093,0.156,0.256)
//       15.5  up=(0.168,0.266,0.459) toward-sun=(0.171,0.247,0.368) away/side=(0.088,0.156,0.271)
//        9.5  up=(0.168,0.280,0.504) toward-sun=(0.146,0.229,0.374) away/side=(0.090,0.164,0.288)
//       18.05 up=(0.143,0.076,0.065) toward-sun=(0.131,0.068,0.046) away/side=(0.074,0.047,0.040)
//     (all cloudCover 0.49; the cloudless reference SH is up=(0.100,0.186,0.375) at 16.2). The old
//     hand-tuned K=(2.27,1.31,0.49) fallback gave up=(0.192,0.287,0.456) at 16.2 -- +20% at up -- and
//     the SAME (0.170,0.242,0.331) on every horizontal face, so away/side faces were +75% too bright;
//     the SH9 makes the fill directional and lowers the blue share (the old K over-added B at the
//     zenith, which is most of why the sand read +20 in blue after the correct bloom was restored).
// Cloud term calibration: during the day the cloud delta (full - clear) is
//   up = cloudCover * E/pi * (1.33, 0.70, 0.20), toward = 0.63*up, away = 0.18*up
// (16.2: (0.058,0.056,0.031)/(0.039,0.035,0.016)/(0.010,0.008,0.001); 15.5 and 9.5 agree within
// 0.01). At low sun the deck is lit warm: at 18.05 the delta is (0.089,0.024,-0.003) at up, i.e.
// cloudCover * sunColor * (0.054, 0.061, 0). Both regimes are blended by sun elevation.
vec3 twEnvSH9(vec3 d)
{
    const float K0 = 0.282095, K1 = 0.488603, K2 = 1.092548, K3 = 0.315392, K4 = 0.546274;
    float y0 = K0;
    float y1 = K1 * d.z;
    float y2 = K1 * d.x;
    float y3 = K1 * d.y;
    float y4 = K2 * d.x * d.z;
    float y5 = K2 * d.y * d.z;
    float y6 = K3 * (3.0 * d.z * d.z - 1.0);
    float y7 = K2 * d.x * d.y;
    float y8 = K4 * (d.x * d.x - d.y * d.y);
    return twEnvSH[0] * y0 + twEnvSH[1] * y1 + twEnvSH[2] * y2 + twEnvSH[3] * y3
         + twEnvSH[4] * y4 + twEnvSH[5] * y5 + twEnvSH[6] * y6 + twEnvSH[7] * y7
         + twEnvSH[8] * y8;
}

vec3 twSkyAmbient(vec3 N)
{
    // A/B switch (TW_AMB=0): the old pre-M1 fallback, kept so the SH9 change can be measured on one
    // build. twSkyAmbientIrr then carries the old (1 + cover*K) zenith ambient.
    if (twAmbModel < 0.5)
        return mix(horizonColor * 0.25, twSkyAmbientIrr, N.z * 0.5 + 0.5);
    vec3 d = normalize(N);
    // Clear sky: the reference's environment cube is ~0 below the horizon (its SH at down is 0.006).
    vec3 clear = max(twEnvSH9(d), vec3(0.0)) * smoothstep(-0.35, 0.0, d.z);
    // Cloud deck share. lowSun: 0 above 0.22 sun elevation, 1 at/below 0.06.
    float lowSun = smoothstep(0.22, 0.06, sunDir.z);
    // M2: at night the deck is lit by the moon (sunColor is the moon colour), so the daylight
    // calibration (which removes 80 % of the blue because the day deck is sunlit) must not be
    // applied: a moonlit deck scatters a neutral-blue fill. skyIrradiance already carries the
    // reference's nightAmb (0.012 * night), baked in by twApplyAtmosphere().
    vec3 cloudDay = mix(skyIrradiance * vec3(1.33, 0.70, 0.20),
                        sunColor * vec3(0.0536, 0.0606, 0.0), lowSun);
    // Night: the moonlit-cloud share, scaled down (the reference's Environment cube carries the
    // full cloud radiance; the ground ambient here is calibrated against the refnight captures'
    // sand/grass values, so the deck contributes about half of the sky fill to the ground).
    vec3 cloudNight = skyIrradiance * vec3(0.90, 0.85, 0.75) * 0.12;
    vec3 cloudUp = twCloudCover * mix(cloudDay, cloudNight, clamp(twNight, 0.0, 1.0));
    float upness = clamp(d.z, 0.0, 1.0);
    vec2 sunH = sunDir.xy;
    float sl = length(sunH);
    vec2 nH = d.xy;
    float nl = length(nH);
    float toward = (sl > 1e-4 && nl > 1e-4) ? max(dot(nH / nl, sunH / sl), 0.0) : 0.0;
    // up: 1.0; horizontal toward the sun: 0.70; horizontal away/side: 0.18; below the horizon: 0.
    float shape = 0.18 + 0.82 * upness + 0.52 * toward * toward * (1.0 - 0.5 * upness);
    vec3 cloud = cloudUp * shape * smoothstep(-0.25, 0.02, d.z);
    return clear + cloud;
}

// ---------------------------------------------------------------- local lights (M2)
// Port of src/materials/LocalLights.js (WGSL hookLocalLights + localLightsSpotProfile). The CPU
// (local_lights.inc) picks the 8 nearest sources each frame and packs them into twLocalPos/Col/Dir;
// slot 0 is the flashlight when it is on. A uniform loop bound (twLocalCount) makes the whole
// block a no-op in daylight without the torch, which is the reference's design.
//   light = col * Beer-Lambert(underwater path) * (1 - (d/r)^4)^2 * spot / (d^2 + 0.15 m^2)
//   diffuse += light * ndl * albedo / pi;   specular += light * GGX(L,V,N,0.04,1,rough)
float twLocalSpot(float cd, float cosInner, float cosOuter)
{
    float m = smoothstep(cosOuter, cosInner, cd);
    return max(m * m, smoothstep(cosOuter - 0.55, cosOuter, cd) * 0.05);
}

// Cheap Lambert-only loop for foliage (heavy overdraw; the reference's LOCAL_LIGHTS_CHEAP).
vec3 twLocalDiffuse(vec3 P, vec3 N, vec3 albedo)
{
    if (twLocalCount <= 0) return vec3(0.0);
    vec3 acc = vec3(0.0);
    const vec3 SIG_T = vec3(0.432, 0.093, 0.059);   // default waterAbsorption + waterScattering
    for (int i = 0; i < 8; ++i)
    {
        if (i >= twLocalCount) break;
        vec4 p = twLocalPos[i];
        vec3 d = p.xyz - P;
        float d2 = dot(d, d);
        if (d2 >= p.w) continue;
        float r = sqrt(d2);
        vec3 L = d / max(r, 1e-4);
        vec4 c = twLocalCol[i];
        vec4 sd = twLocalDir[i];
        float x = d2 / p.w;
        float win = max(1.0 - x * x, 0.0);
        float spot = twLocalSpot(dot(-L, sd.xyz), c.w, sd.w);
        float under = clamp((waterLevel - min(P.z, p.z)) / max(abs(p.z - P.z), 1e-3), 0.0, 1.0);
        vec3 Tw = exp(-SIG_T * (r * under));
        vec3 lc = c.xyz * Tw * (win * win * spot / (d2 + 0.15));
        acc += lc * (max(dot(N, L), 0.0) * TW_INV_PI) * albedo;
    }
    return acc;
}

// Full local-light contribution: Lambert diffuse + GGX specular (the reference's BRDF_GGX).
vec3 twLocalLights(vec3 P, vec3 N, vec3 V, vec3 albedo, float rough)
{
    if (twLocalCount <= 0) return vec3(0.0);
    vec3 F0 = vec3(0.04);
    float a = max(rough * rough, 0.004);
    float a2 = a * a;
    float ndv = max(dot(N, V), 1e-3);
    vec3 acc = vec3(0.0);
    const vec3 SIG_T = vec3(0.432, 0.093, 0.059);
    for (int i = 0; i < 8; ++i)
    {
        if (i >= twLocalCount) break;
        vec4 p = twLocalPos[i];
        vec3 d = p.xyz - P;
        float d2 = dot(d, d);
        if (d2 >= p.w) continue;
        float r = sqrt(d2);
        vec3 L = d / max(r, 1e-4);
        vec4 c = twLocalCol[i];
        vec4 sd = twLocalDir[i];
        float x = d2 / p.w;
        float win = max(1.0 - x * x, 0.0);
        float spot = twLocalSpot(dot(-L, sd.xyz), c.w, sd.w);
        float under = clamp((waterLevel - min(P.z, p.z)) / max(abs(p.z - P.z), 1e-3), 0.0, 1.0);
        vec3 Tw = exp(-SIG_T * (r * under));
        vec3 lc = c.xyz * Tw * (win * win * spot / (d2 + 0.15));
        float ndl = max(dot(N, L), 0.0);
        if (ndl <= 0.0) continue;
        acc += lc * (ndl * TW_INV_PI) * albedo;
        // dielectric GGX: D * F * G-ish / (4 * N.V); attenuated so the lamps read as specular
        // highlights on wet sand / paint without blowing the exposure
        vec3 H = normalize(L + V);
        float ndh = max(dot(N, H), 0.0);
        float vdh = max(dot(V, H), 0.0);
        float dd = ndh * ndh * (a2 - 1.0) + 1.0;
        float D = a2 / (3.14159265 * dd * dd + 1e-5);
        vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
        acc += lc * ndl * (D * F * 0.25 / max(ndv, 0.08)) * 0.5;
    }
    return acc;
}

// PRESET "Partly cloudy" (SkyProClouds.js:29-48), shape + lighting. The shell altitude/thickness
// and the cover stay uniforms because they are on the panel.
const float CLOUD_WEATHER_SCALE  = 29000.0;   // shape.weatherScale (the reference's own 29 km tile)
const float CLOUD_BASE_SCALE     = 7500.0;    // shape.baseScale
const float CLOUD_BASE_STRENGTH  = 0.69;      // shape.baseStrength (top dilation)
// The floor uses a *different* preset value: SkyProClouds.js:117 multiplies by
// shape.baseWeatherStrength (0.54), not baseStrength (0.69). With 0.69 here the weather field
// (which peaks at 0.571 because its own 0.26 coverage bias is baked in) never clears the floor
)GLSL"
    + R"GLSL(// and the deck is empty no matter what the coverage slider says.
const float CLOUD_BASE_WEATHER   = 0.54;      // shape.baseWeatherStrength (base floor)
const float CLOUD_BASE_HEIGHT    = 0.13;      // shape.baseWeatherHeightEnd
const float CLOUD_EDGE           = 0.095;     // shape.edgeSoftness (fraction of the shell height)
const float CLOUD_EROSION_SCALE  = 0.13;      // shape.erosionScaleBaseMultiplier
const float CLOUD_EROSION_BASE   = 0.24;      // shape.erosionStrengthBase
const float CLOUD_EROSION_PEAK   = 2.15;      // shape.erosionStrengthPeak
const float CLOUD_EXTINCTION     = 0.019;     // shape.density, 1/m at unit density
const float CLOUD_AP_DIST        = 30000.0;   // AP_DIST: aerial perspective toward the horizon
const float CLOUD_MELT_START     = 25000.0;   // fade.horizonMeltStart
const float CLOUD_MELT_END       = 45000.0;   // fade.horizonMeltEnd

// The weather field's phase: the reference's wind offset at bench time is not recoverable from the
// source, so the field is placed once so the deck's masses sit where the bench frame's do (a clear
// zenith and a street of cumulus in the 10-20 degree band). This is a composition match, not the
// same weather.
// P7: the drift rate is the reference's, in metres of cloud per real second. SkyProClouds.js:45
// sets wind.speed = 12 m/s (Clouds.js:247 uses the same 12 for the old deck) and the scene clock is
// now real seconds. |CLOUD_WIND| = 5.3338, so the 2.25 factor makes the weather field translate at
// exactly 12.0 m/s. The old 1.10 was a phase calibration that also happened to hide the 0.16 clock.
uniform vec2 cloudPhase;   // weather-field placement, TW_CPH (composition match to the bench)
vec2 twCloudDrift() { return CLOUD_WIND * time * 2.25 + cloudPhase; }

// The reference widens the deck toward the horizon (horizonCoverageStart/Ramp/Amount): a grazing
// ray stacks many cells, so it compensates for the ones it misses between samples.
float twCloudCoverAt(float t)
{
    return clamp(twCloudCover + 0.12 * smoothstep(20000.0, 65000.0, t), 0.0, 1.0);
}

// Henyey-Greenstein, normalised to 1 over the sphere (the reference divides by 4*pi; 12.566 is the
// same thing written as a constant so the compiler can fold it).
float twCloudHG(float mu, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (12.5663706 * pow(max(1.0 + g2 - 2.0 * g * mu, 1e-3), 1.5));
}

// Normalised droplet phase: 80 % forward / 20 % backscatter, each higher order halving the
// asymmetry (scPhases). The three channels are the three multiple-scattering octaves.
vec3 twCloudPhase(float mu)
{
    return vec3(twCloudHG(mu, 0.80), twCloudHG(mu, 0.40), twCloudHG(mu, 0.20)) * 0.8
         + vec3(twCloudHG(mu, -0.20), twCloudHG(mu, -0.10), twCloudHG(mu, -0.05)) * 0.2;
}

// Three multiple-scattering octaves: the first is the full path, each higher one scatters off a
// shorter path and contributes a quarter (scLightEnergy). This is what keeps a thick tower pale
// instead of extinguishing to black.
float twCloudLightEnergy(float tau, vec3 phase)
{
    float quarter = exp(-tau * 0.25);
    float halfT = quarter * quarter;
    return dot(vec3(halfT * halfT, halfT * 0.5, quarter * 0.25), phase);
}

// Density of one sample, 0 when clear. cheap=true stops after the conservative bound (one 3D
// fetch): that is what the sun cone and the ground shadow need.
//
// The column exists where the weather field clears a height-dependent floor; its top is the
// weather value plus coverage plus the base-shape dilation; the two erosion octaves then cut the
// soft silhouette out of it. This is scCandidate()/scErodedDensity() from SkyProClouds.js.
float twCloudDensityAt(vec3 wp, float cov, float lod, float lodEro, bool cheap,
                       out float localHeight)
{
    localHeight = 0.0;
    if (cov <= 0.001) return 0.0;
    float h = (wp.z - twCloudShell.x) / max(twCloudShell.y, 1.0);
    if (h <= 0.0 || h >= 1.25) return 0.0;

    // Wind drift; the reference shears the base against the crown as the deck evolves (wind.skew).
    vec2 windDir = normalize(CLOUD_WIND);
    float hh = clamp(h, 0.0, 1.0);
    vec2 xz = wp.xy - twCloudDrift();
    float weather = texture(twCloudWeather, xz / CLOUD_WEATHER_SCALE).r;

    // Base floor. TW_CC slides the floor rather than only the column height, so the cover slider
    // still opens blue lanes between the masses (the reference's preset fixes coverage at 0.49 and
    // bakes its own `weather.coverage` into the map).
    float required = (1.0 - smoothstep(0.0, CLOUD_BASE_HEIGHT, h)) * CLOUD_BASE_WEATHER
                   - 0.9 * (cov - 0.49);
    float floorMask = smoothstep(required - 0.10, required, weather);
    if (floorMask <= 0.0) return 0.0;

    // P16: the softening band is not constant over the shell. The reference multiplies edgeSoftness
    // by 2^(-h) (edgeSoftnessFalloff = 1), so a crown has a sharper silhouette than a base; with a
    // constant 0.095 the local puffs read as fog with flat tops and no dark underside.
    float edge = max(CLOUD_EDGE * exp2(-max(h, 0.0)), 0.0001);
    vec2 shapeXZ = xz + windDir * (1750.0 * (1.0 - hh));
    vec3 baseSample = textureLod(twCloudShape, vec3(shapeXZ, wp.z) / CLOUD_BASE_SCALE, lod).rgb;
    float dilation = dot(baseSample, vec3(0.7, 0.41, 0.23)) * CLOUD_BASE_STRENGTH;
    float top = weather + cov - 1.0 + dilation * cov;
    localHeight = clamp(h / max(top, 0.001), 0.0, 1.0);

    float cons = smoothstep(-edge, edge, top - h)
               * smoothstep(-edge, edge, h) * floorMask;
    if (cheap || cons <= 0.0) return cons;

    float strength = mix(CLOUD_EROSION_BASE, CLOUD_EROSION_PEAK, localHeight);
    float maxErosion = 0.173 * strength * cov;
    if (min(top - h, h) >= maxErosion + edge) return floorMask;
    vec3 s = textureLod(twCloudShape,
                        vec3(shapeXZ, wp.z) / (CLOUD_BASE_SCALE * CLOUD_EROSION_SCALE), lodEro).rgb;
    float erosion = dot(s, vec3(0.113, 0.04, 0.02)) * strength * cov;
    return smoothstep(-edge, edge, top - erosion - h)
         * smoothstep(-edge, edge, h - erosion) * floorMask;
}

// Conservative density for the sun probe and the ground shadow: one fetch, no erosion.
float twCloudDensityProbe(vec3 wp)
{
    float lh;
    return twCloudDensityAt(wp, twCloudCover, 1.5, 2.5, true, lh);
}

// Cone-traced sun optical depth: the reference's lightOffsets (SkyProClouds.js:984-996) -- a 25 m
// local segment (added by the caller as sigmaT*25) plus taps that grow 1.7x in distance, each
// displaced up to 3 degrees off the sun ray so a sample deep inside a tower still reaches 0.1-0.3
// transmittance instead of exp(-30).
const int CLOUD_LIGHT_TAPS = 5;
float twCloudSunTau(vec3 wp, float cov, float lod, float lodEro)
{
    vec3 up = cross(sunDir, vec3(0.0, 0.0, 1.0));
    vec3 u = (dot(up, up) > 1e-6) ? normalize(up) : vec3(1.0, 0.0, 0.0);
    vec3 v = cross(sunDir, u);
    float tau = 0.0;
    float growth = 1.0;
    for (int i = 1; i <= 7; ++i)
    {
        if (i > CLOUD_LIGHT_TAPS) break;
        float fi = float(i);
        growth *= 1.7;
        float mid = 25.0 * ((growth - 1.0) / 0.7 + growth * 0.5);
        float ang = fi * 2.399963;
        float rad = sqrt((fi + 0.5) / 6.0);
        vec3 p = wp + sunDir * mid + (u * cos(ang) + v * sin(ang)) * (rad * 0.05 * mid);
        float lh;
        tau += twCloudDensityAt(p, cov, lod, lodEro, true, lh) * (25.0 * growth);
        if (tau > 30.0) break;
    }
    return tau * CLOUD_EXTINCTION;
}

// March the deck along a view ray. Returns premultiplied in-scattered radiance in rgb and coverage
// in a, so a caller composites `base * (1 - a) + rgb`. The reference's spherical shell reduces to
// two plane intersections here: the deck is 5.2 km thick and the camera is 4 m above the sea, so
// the Earth curvature term over the 40 km where it is visible is below the sampling error.
vec4 twCloudMarch(vec3 d, int steps, float dither)
{
    if (twCloudCover <= 0.001 || d.z <= 0.012) return vec4(0.0, 0.0, 0.0, 0.0);
    float t0 = (twCloudShell.x - eyePos.z) / d.z;
    float t1 = (twCloudShell.x + twCloudShell.y - eyePos.z) / d.z;
    t0 = max(t0, 0.0);
    if (t1 <= t0 + 1.0) return vec4(0.0, 0.0, 0.0, 0.0);

    float mu = dot(d, sunDir);
    vec3 phase = twCloudPhase(mu);
    // The key light at the deck, not at the beach. twSunTrans is the sea-level transmittance;
    // a plane-parallel atmosphere of ~8 km scale height attenuates the deck's path by
    // exp(-base/H) of the sea-level optical depth, so T(deck) = T(sea)^(exp(-base/H)) ~ T^0.6.
    // Using sunColor unchanged made every cumulus warm grey: it is the *sea-level* amber.
    vec3 direct = sunColor * clamp(pow(max(twSunTrans, vec3(0.03)), vec3(-0.39)), 0.0, 2.2);
    // M2 N1: the reference's cloud ambient is atmosphereSkyLuminance(dir) + skyIrradiance * night
    // (SkyProClouds.js:207-209). At night the LUT is black, so the moonlit deck is lit entirely by
    // this blue fill; in daylight twNight is 0 and twSkyAmbientDir() is twSkyDome().
    vec3 zenith = twSkyAmbientDir(vec3(0.0, 0.0, 1.0));
    vec3 horizonSky = twSkyAmbientDir(normalize(vec3(sunDir.xy, 0.03) + vec3(1e-5, 0.0, 0.0)));
    vec3 bounce = vec3(0.009134, 0.015209, 0.018500) * direct * max(sunDir.z, 0.0);
    // fov 62 degrees over the render height: the footprint of one pixel at distance t.
    float pixelCone = 0.0010;

    // The distance through the shell spans 1.6 km (looking up) to a few hundred km (grazing), so
    // fixed steps cannot serve both. Sampling logarithmically between the two shell intersections
    // keeps the step at ~1.5 % of the distance from the eye: a 15-degree ray (deck 15-36 km out)
    // gets ~230 m at the base and ~530 m at the top.
    t1 = min(t1, 120000.0);
    float ratio = max(t1 / max(t0, 1.0), 1.0001);
    float stepMul = pow(ratio, 1.0 / float(steps));
    float t = t0 * pow(stepMul, dither);
    float T = 1.0;
    vec3 inscatter = vec3(0.0);
    float wDepth = 0.0;
    for (int i = 0; i < 96; ++i)
    {
        if (i >= steps || T < 0.015 || t >= t1) break;
        vec3 wp = eyePos + d * t;
        float cov = twCloudCoverAt(t);
        float footprint = t * pixelCone;
        float lod = max(0.0, log2(max(footprint * 64.0 / CLOUD_BASE_SCALE, 1.0)));
        float lodEro = max(0.0, log2(max(footprint * 64.0 / (CLOUD_BASE_SCALE * CLOUD_EROSION_SCALE), 1.0)));
        float lh;
        float dens = twCloudDensityAt(wp, cov, lod, lodEro, false, lh);
        float dt = t * (stepMul - 1.0);
        if (dens <= 0.004) { t *= stepMul; continue; }

        float sigmaT = dens * CLOUD_EXTINCTION;
        float tau = twCloudSunTau(wp, cov, lod, lodEro) + sigmaT * 25.0;
        float energy = twCloudLightEnergy(tau, phase);
        float height = clamp(lh, 0.0, 1.0);
        float baseShadow = mix(1.0, mix(0.15, 1.0, smoothstep(0.0, CLOUD_BASE_HEIGHT, height)), 0.88);
        float powder = mix(1.0, 1.0 - exp(-dens * 2.0),
                           0.7 * (1.0 - smoothstep(0.2, 0.95, mu)));
        // Sky occlusion: two probes straight up at 125 m and 600 m, exactly as the reference
        // (scLightDensity). A crown sees the whole sky; a base sees the column above it.
        float lh2;
        float skyTau = (twCloudDensityAt(wp + vec3(0.0, 0.0, 125.0), cov, lod + 1.0, lodEro + 1.0, true, lh2) * 250.0
                      + twCloudDensityAt(wp + vec3(0.0, 0.0, 600.0), cov, lod + 1.0, lodEro + 1.0, true, lh2) * 700.0)
                     * CLOUD_EXTINCTION;
        float skyVis = 0.2 + 0.8 / (1.0 + (skyTau + sigmaT * 25.0) * 0.35);
        vec3 ambient = (mix(mix(zenith, horizonSky, 0.55), zenith, sqrt(height)) * skyVis
                      + bounce * (1.0 - height)) * 0.70 * 1.99;
        vec3 light = direct * (energy * powder * baseShadow * cloudSunGain) + ambient * cloudAmbientGain;

        float stepT = exp(-sigmaT * dt);
        float alpha = T * (1.0 - stepT);
        inscatter += alpha * light;
        wDepth += alpha * t;
        T *= stepT;
        t *= stepMul;
    }

    float alpha = 1.0 - T;
    if (alpha > 1e-4)
    {
        float depth = wDepth / alpha;
        vec3 sky = twSkyAmbientDir(d);
        float ap = exp(-depth / CLOUD_AP_DIST);
        inscatter = inscatter * ap + sky * alpha * (1.0 - ap);
        float melt = smoothstep(CLOUD_MELT_START, CLOUD_MELT_END, depth);
        inscatter = mix(inscatter, sky * alpha, melt);
    }
    return vec4(inscatter, alpha);
}

// Cheap march for the water's mirror: the reflection cone is a couple of degrees wide, so this
// needs the deck's radiance to a few percent, not a clean silhouette. Half the steps. Returns the
// same (premultiplied rgb, coverage) pair so the caller can composite it over the clear sky.
vec4 twCloudReflection(vec3 d)
{
    return twCloudMarch(d, 24, 0.5);
}

// How much sun is blocked at a ground point by the deck above it. Marched through the same density
// field as the visible clouds, so a shadow always belongs to a cloud that is actually overhead.
// Reference: SkyProClouds.js:815-840 bakes a 256^2 map around the camera: 16 taps from the ground to
// the cloud shell along the key light (low sun clamped to 0.08), tau = sum(density * densityConst *
// dt), then T = 0.8*exp(-tau) + 0.2*exp(-0.25*tau) for multiple scattering, and the scene samples it
// as mix(1, T, shadowStrength=0.85) (SkyProClouds.js:529-552). That modulation is applied to EVERY
// non-water direct light through hookDirectModulation (UnderwaterLighting.js:259-267) and to the
// ground bounce (GroundBounce.js:148). The old port marched 6 taps and clamped the result to
// [0.5, 1] (never more than 50% darkening) and was only multiplied into the bounce / vegetation, so
// sand, planks and props had no cloud shadow at all while the palms did. Now it reproduces the
// reference formula (6 taps per pixel instead of a baked map -- the reference's 16 taps live in a
// once-per-quarter-second 256^2 map, while this runs per fragment on every material including the
// sea; 10 taps measured ~17 fps slower on the pier view, so 6 keeps the saturating multi-scatter T
// and the 0.85 strength at roughly the old per-fragment cost; the tap count mainly changes the
// shadow edge, not the depth in the middle of a cloud) and is folded
// into sampleShadow() so every material that reads the sun shadow gets the same cloud modulation.
float twCloudShadow(vec3 wp)
{
    if (sunDir.z <= 0.02 || twCloudCover <= 0.001) return 1.0;
    float ly = max(sunDir.z, 0.08);
    float t0 = max((twCloudShell.x - wp.z) / ly, 0.0);
    float t1 = (twCloudShell.x + twCloudShell.y - wp.z) / ly;
    if (t1 <= t0) return 1.0;
    const int N = 6;
    float stepLen = (t1 - t0) / float(N);
    float tau = 0.0;
    for (int i = 0; i < N; ++i)
    {
        vec3 p = wp + vec3(sunDir.x, sunDir.y, ly) * (t0 + (float(i) + 0.5) * stepLen);
        tau += twCloudDensityProbe(p) * stepLen * CLOUD_EXTINCTION;
        if (tau > 12.0) break;
    }
    float T = exp(-tau) * 0.8 + exp(-tau * 0.25) * 0.2;
)GLSL"
    + R"GLSL(    // Wave 19 (forest9): low-sun cloud-shadow gate. At tLowSun (sunDir.z 0.137) the march length
    // through the deck is (shell thickness)/max(sunDir.z, 0.08) ~ 11 km, so tau saturates and the
    // whole frame is multiplied by the 0.15 floor: tLowSun came out 5.8/7.8/6.4 RGB too dark
    // (TW_CLOUDSH=0 same exe: 26.94/0.5629 -> 24.74/0.5659, full delta -5.8,-7.8,-6.4 ->
    // +10.5,+6.4,-0.8, histL1 0.2836 -> 0.1492). The reference's cloud shadow is a top-down baked
    // 256^2 map (SkyProClouds.js:529-552) and does not collapse at grazing sun. Fade the cloud
    // modulation out over sunDir.z 0.14..0.42: tLowSun (0.137) gets the measured clear result,
    // sunset (-0.04) / sunsetWest (0.031) have cloud shadow off already or measured identical
    // (31.33/0.7121) with TW_CLOUDSH=0, and every sunlit view (>= 0.455: swashAbove, beach, under,
    // boat, village, aerial, palms...) is bit-for-bit untouched.
    float lowK = 1.0 - smoothstep(0.14, 0.42, sunDir.z);
    return mix(mix(1.0, T, 0.85), 1.0, lowK);
}

// ---------------------------------------------------------------- cascaded shadow map
// Three ortho cascades fit to the view: 45 m, 130 m and 420 m half-extents, with receiver splits at
// 48 m and 138 m (P18's windows). Cascade 0 is rendered at 4096^2 (2.2 cm texels) so a 13 cm fence
// post is 6 texels wide -- the reference's finest cascade is fitted to a 10 m slice at ~1.3 cm, and
// at 2048^2 the same post was only 3 texels and its penumbra read as dither. Cascades 1 and 2 stay
// at 2048^2 (12.7 / 41 cm); the reference's are ~7.8 / 46 cm over their slices.
uniform sampler2D shadowMap0;
uniform sampler2D shadowMap1;
uniform sampler2D shadowMap2;
uniform mat4 shadowMat0;
uniform mat4 shadowMat1;
uniform mat4 shadowMat2;
uniform vec3 shadowCascade;        // x = split0, y = split1, z = (unused, 1 / 2048)
// Per-cascade texel size in shadow UV. Cascade 0 renders at 4096^2 (2.2 cm texels), the other two
// at 2048^2 (12.7 / 41 cm), so the PCF footprint has to be looked up per cascade.
uniform vec3 shadowTexelUV;
// Per-cascade receiver normal offset in metres -- the reference's Shadows.js normalBias
// [0.015, 0.06, 0.3]. A normal offset, not a depth bias, is what keeps a contact shadow attached to
// the object that casts it while still removing self-shadow acne: it lifts the receiver off its own
// surface by roughly one shadow texel, so it is proportional to the cascade resolution.
uniform vec3 shadowNormalBias;
// Panel switches. twShadowOn = 0 turns the cascades off in every material at once (the reference
// panel's "Shadows" toggle) without rebuilding a single program; twBounce is the strength of the
// light the ground throws back up.
uniform float twShadowOn;
uniform float causticGain;
uniform float twBounce;
// A/B switches for the M1 shadow work (start-up values from TW_SBIAS / TW_CLOUDSH):
//   twShadowRefBias  1 = reference normalBias + NDC bias on all three cascades (the old build kept
//                    P18's 3-9.5 m far-cascade bias), 0 = old P18 bias on cascades 1/2.
//   twCloudInShadow  1 = cloud shadow folded into sampleShadow() (reference hookDirectModulation),
//                    0 = old behaviour (direct light has no cloud shadow).
uniform float twShadowRefBias;
uniform float twCloudInShadow;
// Wave 18 (forest8) / Wave 20 (forest10): far-cascade legacy-bias gate. x = legacy-bias strength
// 0..1, yz = the UPPER sunDir.z ramp start/end; the lower edge is fixed at 0.32..0.40.
// The gate is an elevation BAND: legacy bias is blended in only for sunDir.z 0.40..0.50 (the
// 27 deg sun of swashAbove/beach/under/boat) and is OFF both below (tLowSun 0.137, sunset
// -0.04, sunsetWest 0.031) and above (village 0.596, aerial 0.685, palms 0.763).
// Wave 18's one-sided ramp (everything below 0.48 got the legacy bias) was measured wrong at
// grazing sun on the Wave 20 baseline (same exe, 2560x1267, TW_SBIASLOW=0):
//   tLowSun    legacy 24.37/0.5706 -> reference bias 23.43/0.5729 (horizon RMSE 25.62 -> 23.15,
//              delta (8.90, 5.31, -0.90) -> (5.06, 1.95, -2.32); the 0.0045-of-depth-range bias is
//              12 m of world offset on cascade 2 and erases the far terrain self-shadow)
//   swashAbove legacy 27.08/0.5578 -> reference bias 28.37/0.5510 (the 0.0035*838 m = 2.9 m
//              cascade-1 offset is what the 27 deg terrain shadow needs; strength 0.5 -> 27.10,
//              0.85 -> 27.09, 1.0 -> 27.08, 1.4 -> 27.07, so 1.0 is already at the plateau)
//   beach      legacy 17.03/0.8158 -> reference bias 16.85/0.8150 (within tolerances either way)
//   sunset 11.97/0.8374 and sunsetWest 27.48/0.7434: bit-identical with the gate off.
// The upper edge keeps village/aerial/palms on the reference bias bit-for-bit.
// Default (1, 0.50, 0.56); TW_SBIASLOW="strength,upper0,upper1" overrides for A/B, the boat
// cameras set strength 0 (twShadowSetBoatView).
uniform vec3 twShadowLowBias;

// M1 heightfield hill shadow (reference world/TerrainGPU.js:39-43,128-194,285-297). A 512^2 map
// over the 2048 m terrain domain holds (top, occ): top = the lowest height that still sees the
// light past the hills along the sun azimuth, occ = distance to that occluder. The march runs on
// the CPU in hill_shadow.inc and is re-baked when the key light moves (0.0015 rad). The reference
// applies it through materialSunModulation / hookDirectModulation to every non-water direct light,
// which in this port is the same sun-shadow term sampleShadow() returns -- folded in below so
// terrain, village, wood, props, boat, whale, foliage and the sea all get the long hill shadows.
uniform sampler2D twHillShadowTex;
uniform vec4 twHillParams;       // xy = domain origin, z = 1 / domain size, w = resolution
uniform float twHillShadowOn;    // 1 = baked hill shadow active (TW_HILLSHADOW=0 -> off)
float twHillShadow(vec3 wp)
{
    if (twHillShadowOn < 0.5) return 1.0;
    float N = twHillParams.w;
    vec2 st = clamp((wp.xy - twHillParams.xy) * twHillParams.z * N - 0.5,
                    vec2(0.0), vec2(N - 1.001));
    ivec2 i = ivec2(floor(st));
    vec2 t = fract(st);
    vec2 a = texelFetch(twHillShadowTex, i, 0).rg;
    vec2 b = texelFetch(twHillShadowTex, i + ivec2(1, 0), 0).rg;
    vec2 c = texelFetch(twHillShadowTex, i + ivec2(0, 1), 0).rg;
    vec2 d = texelFetch(twHillShadowTex, i + ivec2(1, 1), 0).rg;
    vec2 s = mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
    // Soft penumbra that widens with the occluder distance (TerrainGPU.js:294-296).
    float w = s.y * 0.012 + 0.35;
    return smoothstep(-w, w, wp.z - s.x);
}

// Sunlight reflected off bright sand, arriving from below. The reference traces this in
// GroundBounce.js: a 512^2 map holds albedo*cos(sun,ground)*hillVis - ENV_GROUND*max(L.y,0)
// (~0.287 for sunlit coral sand at 16.2 h), and the hook returns
//   E * sunColor * cloud * view * fade * selfShade * SURROUND(0.6) / PI,
// with view = (1 - N.y)/2 (GroundBounce.js:158-188). In this z-up frame N.y is N.z.
// M1: the old shape was max(0, -N.z) * 0.060, which gave vertical faces (wall, trunk, hull, pier
// post) exactly ZERO and horizontal ones the full value -- the audit's A2 bug. Now:
//   view      = (1 - N.z)/2  -> 0 up, 0.5 on a vertical face, 1 on a downward face;
//   selfShade = 1 - sat(-dot(Nh, sunH)) * sat(1 - sunDir.z) * 0.6 -> a face turned away from a low
//               sun looks at the ground its own object shadows (GroundBounce.js:180-181);
//   sunUp     = smoothstep(-0.02, 0.05, sunDir.z) (GroundBounce.js:101) -> no bounce at night.
// The magnitude 0.060 is the beach-sand readback the old down-facing value was calibrated to (the
// audit measured the reference at ~0.0619 per unit sunColor on a fully downward face), so downward
// faces are unchanged and vertical/oblique faces gain the warm fill they were missing. The map's
// albedo/height/sea-bounce variation needs the receiver position (P), which the existing call sites
// do not pass; that is the remaining approximation (see tmp/m1/lighting.md).
vec3 twGroundBounce(vec3 N)
{
    float view = clamp(0.5 - 0.5 * N.z, 0.0, 1.0);
    if (view <= 0.001) return vec3(0.0);
    vec2 Lh = sunDir.xy;
    float ll = length(Lh);
    Lh = (ll > 1e-4) ? Lh / ll : vec2(0.0, 0.0);
    vec2 Nh = N.xy;
    float nl = length(Nh);
    float selfShade = 1.0 - ((nl > 1e-4) ? max(-dot(Nh / nl, Lh), 0.0) : 0.0)
                          * clamp(1.0 - sunDir.z, 0.0, 1.0) * 0.6;
    float sunUp = smoothstep(-0.02, 0.05, sunDir.z);
    return sunColor * (0.060 * view * selfShade * sunUp) * twBounce;
}

// One cascade lookup. `wp` is the receiver's world position, `N` its shading normal. The reference
// (engine/render/wgsl/lighting.js sunShadowCascade) samples P + N*normalBias and compares against
// z - bias with bias = 0.00002 of its cascade's depth range; the caller passes this build's
// rescaled equivalent (see sampleShadow). P18 instead used 0.0006..0.0045 of the cascade's DEPTH
// RANGE -- 0.17..1.31 m of world offset for the 290 m near cascade, which is larger than the 1.9 m
// post's 0.19 m light-space extent and the 0.26 m boardwalk lift, so every near caster was fully
// peter-panned (P19 root cause).
float twShadowPcf(sampler2D map, mat4 mat, vec3 wp, vec3 N, float radius, float normalBias,
                  float bias, float texelUV)
{
    vec3 P = wp + N * normalBias;
    vec4 sp = mat * vec4(P, 1.0);
    vec3 proj = sp.xyz / sp.w;
    if (proj.x < 0.002 || proj.x > 0.998 || proj.y < 0.002 || proj.y > 0.998 || proj.z > 0.9996)
        return 1.0;

    float rot = fract(sin(dot(proj.xy, vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    float sc = cos(rot), sr = sin(rot);
    mat2 rmat = mat2(sc, -sr, sr, sc);

    float s = 0.0;
    // Twelve taps on a sunflower spiral, not nine on a grid. A 3x3 kernel can only produce three
    // grey levels across the penumbra, so every shadow edge came out as a staircase of three
    // visible bands -- which at a 14 degree sun, where the shadow is a metre from the object that
    // casts it, is the whole shadow. The spiral gives twelve levels for a third more fetches.
    const int TAPS = 12;
    for (int i = 0; i < TAPS; ++i)
    {
        float a = float(i) * 2.39996323 + rot;
        float r = sqrt((float(i) + 0.5) / float(TAPS));
        vec2 off = vec2(cos(a), sin(a)) * r * texelUV * radius;
        s += step(proj.z - bias, texture(map, proj.xy + off).r);
    }
    return s / float(TAPS);
}

// Softness grows with distance: that is the cheap stand-in for contact hardening, and it also
// hides the coarser texels of the far cascades. The near cascade radius is 1.15 texels: the
// reference's PCSS penumbra for a deck 0.26 m above the sand is only ~2 mm (a sun 0.53 deg wide),
// so a near contact shadow has to read as sharp.
//
// Receiver model, all cascades. The reference (Shadows.js:24, 149-171; lighting.js sunShadowCascade)
// uses a per-cascade receiver normal offset [0.015, 0.06, 0.3] m plus a comparison bias of 2e-5 of
// the cascade's depth range (= 4.53 mm of world offset). Our cascades span 6.45*extent:
//   cascade 0: 290.25 m -> 1.56e-5   cascade 1: 838.50 m -> 5.40e-6   cascade 2: 2709 m -> 1.67e-6
// The old build only used that model on cascade 0; cascades 1/2 kept P18's 0.0006..0.0045 of the
// depth range, which is 0.5..3.8 m of world offset -> ~3..9.5 m at 27 degrees, so far shadows
// detached from their casters ("feet off the ground"). P19 kept it because the base lighting was
// darker than the reference; with the M1 ambient/bounce fixed the reference model is restored on
// all cascades (TW_SBIAS=0 puts the old far-cascade bias back for an A/B).
// Cloud shadow (twCloudShadow) is folded in here so the same direct modulation reaches every
// material that reads the sun shadow (terrain, wood, props, vegetation, ocean, breakers); the
// reference applies it through hookDirectModulation to all non-water direct light. TW_CLOUDSH=0
// isolates it for an A/B.
float sampleShadow(vec3 wp, vec3 N, float ndl)
{
    float s = 1.0;
    if (twShadowOn >= 0.5)
    {
        float d = length(wp - eyePos);
        // P18's bias: 0.0006..0.0045 of the cascade's depth range (legacy / A-B path only).
        float legacyBias = clamp(0.0018 * tan(acos(clamp(ndl, 0.03, 1.0))), 0.0006, 0.0045);
        // Wave 20 (forest10): band gate -- legacy bias only around the 27 deg sun, never at
        // grazing sun (see the comment on twShadowLowBias).
        float lowSunBias = smoothstep(0.32, 0.40, sunDir.z)
                         * (1.0 - smoothstep(twShadowLowBias.y, twShadowLowBias.z, sunDir.z))
                         * twShadowLowBias.x;
        float refBias = step(0.5, twShadowRefBias) * (1.0 - lowSunBias);
        const float refBias0 = 0.0000156;
        const float refBias1 = 0.0000054;
        const float refBias2 = 0.00000167;
        float bias1 = mix(legacyBias, refBias1, refBias);
        float bias2 = mix(legacyBias, refBias2, refBias);
        if (d < shadowCascade.x)
        {
            float ramp = smoothstep(shadowCascade.x * 0.55, shadowCascade.x, d);
            float a = twShadowPcf(shadowMap0, shadowMat0, wp, N, mix(1.15, 2.8, ramp),
                                  shadowNormalBias.x, refBias0, shadowTexelUV.x);
            if (ramp < 0.35) s = a;
            else
            {
                float b = twShadowPcf(shadowMap1, shadowMat1, wp, N, 2.8, shadowNormalBias.y,
                                      bias1, shadowTexelUV.y);
                s = mix(a, b, smoothstep(0.0, 0.35, ramp));
            }
        }
        else if (d < shadowCascade.y)
        {
            float ramp = smoothstep(shadowCascade.y * 0.82, shadowCascade.y, d);
            float a = twShadowPcf(shadowMap1, shadowMat1, wp, N, mix(2.8, 3.8, ramp),
                                  shadowNormalBias.y, bias1, shadowTexelUV.y);
            if (ramp < 0.35) s = a;
            else
            {
                float b = twShadowPcf(shadowMap2, shadowMat2, wp, N, 3.8, shadowNormalBias.z,
                                      bias2, shadowTexelUV.z);
                s = mix(a, b, smoothstep(0.0, 0.35, ramp));
            }
        }
        else
            s = twShadowPcf(shadowMap2, shadowMat2, wp, N, 3.8, shadowNormalBias.z, bias2,
                            shadowTexelUV.z);
    }
    // M1: the heightfield hill shadow (reference materialSunModulation) multiplies the same sun
    // visibility the cascade shadow uses, so every material that already reads sampleShadow()
    // receives it -- including the ocean and the far cascades where the hills are outside the CSM
    // coverage or too coarse to read as a long ridge shadow. TW_HILLSHADOW=0 returns 1.0.
    s *= twHillShadow(wp);
    s *= mix(1.0, twCloudShadow(wp), step(0.5, twCloudInShadow));
    return s;
}

// ------------------------------------------------------------------------------- caustics
// Two Worley layers drifting in opposite directions, multiplied: the ridges that remain are the
// bright lines a wavy surface focuses onto the sand.
//
// P11 adds the scale selection. A seabed 1-40 m from an underwater camera is a plane seen almost
// edge-on: at 1-4 m a 40 cm cell covers 100-300 px (the reference's 512-texel caustic map over a
// 157 m cascade is ~0.3 m per texel), while at 10-30 m the same web is sub-pixel and what survives is
// the swell-scale focusing. `fp` is the pixel's world footprint and `dist` the distance to the bed;
// the three scales are cross-faded instead of popping, and the fade below the surface is what keeps
// the far floor from turning into a uniform shimmer.
float twCausticsLod(vec2 xz, float depth, float fp, float dist)
{
    if (depth <= 0.0) return 1.0;
    // fine: 30-43 cm cells, the web the bed metres away shows
    vec2 p = xz * 2.3;
    float a = twCausticCell(p + vec2(time * 0.47, time * 0.31));
    float b = twCausticCell(p * 1.37 - vec2(time * 0.39, -time * 0.27) + 7.3);
    float fine = pow(clamp(a * 0.58 + b * 0.50, 0.0, 1.0), 3.4);
    // mid: ~1.0 m cells, the swell's own focusing
    vec2 m = xz * 1.0;
    float c = twCausticCell(m + vec2(time * 0.27, time * 0.19) + 21.3);
    float d = twCausticCell(m * 1.31 - vec2(time * 0.23, -time * 0.17) + 5.9);
    // F2-F1 of a Worley cell is a narrow ridge whose mean is ~0.2, so the pow() only lights the few
    // pixels where the ridges of both layers agree. Near the waterline that is the right web; on a
    // bed metres down the reference's network is broader and higher contrast, so the sum is
    // renormalised with depth (mitigating: 2.4 fills the cells in as soft blobs and the web is gone).
    float wD = smoothstep(0.45, 2.2, depth);
    float wN = mix(1.0, 1.7, wD);
    float mid = pow(clamp((c * 0.60 + d * 0.46) * wN, 0.0, 1.0), 3.0);
    // broad: ~2.8 m cells, the slow sway of the whole network
    vec2 q = xz * 0.36;
    float e = twCausticCell(q + vec2(time * 0.13, time * 0.09) + 3.1);
    float f = twCausticCell(q * 1.27 - vec2(time * 0.11, -time * 0.08) + 11.7);
    float broad = pow(clamp((e * 0.62 + f * 0.46) * wN, 0.0, 1.0), 2.6);
    // scale by what the pixel and the distance can resolve: near = the web, far = the swell
    float wNear = smoothstep(2.5, 10.0, dist);
    float wFar = clamp(smoothstep(0.25, 1.5, fp) * 0.6 + smoothstep(12.0, 34.0, dist) * 0.6,
                       0.0, 1.0);
    float net = mix(fine, mid, wNear);
    net = mix(net, broad * 1.15, wFar);
    // Focus only works in the first couple of metres for the fine web; the swell-scale focusing
    // reaches much deeper (the reference's caustic strength falls as exp(-0.06 depth) and is still
    // obvious on a bed 5-10 m down, which is the whole point of the underwater view).
    float falloff = exp(-depth * mix(0.30, 0.10, wD));
    float amp = mix(1.9, 2.6, wD);   // the shallow web keeps the P3-P10 calibration
    return 1.0 + net * amp * falloff * causticGain;
}

// P10's caustics, unchanged: the above-water views were calibrated against this and must not move.
)GLSL"
    + R"GLSL(// Two Worley layers drifting in opposite directions, multiplied: the ridges that remain are the
// bright lines a wavy surface focuses onto the sand.
float twCaustics(vec2 xz, float depth)
{
    if (depth <= 0.0) return 1.0;
    vec2 p = xz * 2.3;
    float a = twCausticCell(p + vec2(time * 0.47, time * 0.31));
    float b = twCausticCell(p * 1.37 - vec2(time * 0.39, -time * 0.27) + 7.3);
    float c = pow(clamp(a * 0.58 + b * 0.50, 0.0, 1.0), 3.4);
    float falloff = exp(-depth * 0.30);
    return 1.0 + c * 1.9 * falloff * causticGain;
}

// P11's caustics, used only when the eye is under the surface (see the comment above).
float twCausticsUnderwater(vec2 xz, float depth, float fp, float dist)
{
    return twCausticsLod(xz, depth, fp, dist);
}

// ------------------------------------------------------------------------------- helpers
vec3 twAces(vec3 x)
{
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// 4x4 ordered dither, used for the vegetation LOD cross-fade.
float twBayer4(vec2 fc)
{
    int x = int(mod(fc.x, 4.0));
    int y = int(mod(fc.y, 4.0));
    float m[16] = float[16](0.0, 8.0, 2.0, 10.0,
                            12.0, 4.0, 14.0, 6.0,
                            3.0, 11.0, 1.0, 9.0,
                            15.0, 7.0, 13.0, 5.0);
    return (m[y * 4 + x] + 0.5) / 16.0;
}

// Aerial perspective. The reference's haze is the sky radiance just above the horizon in the view
// direction (src/post/AirHaze.js:359-361: vh = normalize(dir.x, max(dir.y, 0.02), dir.z);
// fog = atmosphereSkyLuminance(vh)), so the far water and the horizon dissolve into the sky that is
// actually drawn above them instead of into a constant fog card. In this z-up frame the max()
// applies to the local z (ref y).
//
// P17: the opacity is the reference's own TWO exponential layers (AirHaze.js:47-48), not the old
// `1 - exp(-(density d)^2)` card: marine sigma 1.5e-4 / scale height 110 m plus aerosol 3.2e-5 /
// 1400 m, times the panel density (default 1.6, exactly the reference's `HazeParams.density`).
// The old quadratic law was calibrated on the 100-500 m shore views, where it is a few per mille,
// but it grows until the far sea is half fog at 3 km: at the 300 m summit camera the far water read
// (114,142,154) against the reference's (75,109,133), and `TW_HAZE=0` matched the reference to 5
// units. The layer model also has the right shape for a camera *above* the marine layer (the ray
// descends through 110 m of dense air and then 1400 m of aerosol), which the quadratic one cannot
// know. `hazeLayerDepth` below is the exact integral of exp(-h/H) along the straight ray:
//   integral = sigma * H * d * (exp(-hc/H) - exp(-hEnd/H)) / (hEnd - hc)
// with hEnd clamped at sea level, i.e. the same quantity AirHaze.js integrates; its
// `H (1 - exp(-vy d/H)) / vy` form is this expression, written with `vy` measured upward.
float twHazeLayer(float sigma, float H, float hc, float hEnd, float d)
{
    float dh = hEnd - hc;
    if (abs(dh) < 1e-3) return sigma * exp(-hc / H) * d;
    return sigma * H * d * (exp(-hc / H) - exp(-hEnd / H)) / dh;
}
vec3 twFog(vec3 color, vec3 wp, float density)
{
    if (density <= 0.0) return color;
    vec3 dv = wp - eyePos;
    float d = length(dv);
    if (d < 1e-3) return color;
    vec3 vd = dv / d;
    float hc = max(eyePos.z, 0.0);
    float hEnd = max(hc + vd.z * d, 0.0);
    float tau = twHazeLayer(1.5e-4, 110.0, hc, hEnd, d)
              + twHazeLayer(3.2e-5, 1400.0, hc, hEnd, d);
    float f = 1.0 - exp(-tau * density);
    // AirHaze.js:357-376: the haze in front of near geometry is reduced by the sun's own
    // forward-scattered share (fSun); without it a low sun behind the subject washes the sea out
    // to white. Cornette-Shanks with g = 0.62 plus 30 % isotropic, then
    //   fSun = eL / (eL + luminance(skyIrradiance))   (the reference's shafts multiplier is 1)
    //   h    = smoothstep(0, 900 m, distance)         (HZ_NEAR = 900)
    vec3 vh = normalize(vec3(vd.x, vd.y, max(vd.z, 0.02)));
    // Wave 15 (night6): the reference's haze radiance is AirHaze.js:361-366
    //   fog = atmosphereSkyLuminance(vh);  #if HZ_MOON  fog += skyMoonSky(vh);
    // i.e. the sky view LUT plus the moonlit sky ONLY. It never adds skyIrradiance * night (that
    // term belongs to the cloud *ambient* in SkyProClouds.js:209 / scSky, not to the aerial
    // perspective): at 21 h it washed every distant hill to ~(30,51,83) against the reference's
    // near-black silhouettes (night-village sky-band SSIM 0.40 -> 0.90, night-aerial RMSE
    // 13.6 -> 9.6 with TW_HAZE=0). twSkyDome() is exactly LUT + twMoonSky (+ 0.08 stars), and it
    // equals twSkyAmbientDir() by day because twNight is 0 there.
    // The fill is faded out only in deep night: at the 18.05 h sunset benchmark twNight is 0.0455
    // and removing it there moved sunset 11.76/0.8379 -> 12.00/0.8370 (the twilight light is still
    // sun-dominated, so the old small fill stays bit-for-bit); from twNight 0.6 up the reference's
    // pure haze is used.
    vec3 haze = twSkyDome(vh) + skyIrradiance * twNight
              * (1.0 - smoothstep(0.15, 0.60, twNight));
    const float twPI = 3.14159265358979;
    float g = 0.62, g2 = g * g;
    float cosT = dot(vd, sunDir);
    float cs = 3.0 * (1.0 - g2) / (8.0 * twPI * (2.0 + g2)) * (cosT * cosT + 1.0)
             / pow(max(1.0 + g2 - 2.0 * g * cosT, 1e-4), 1.5);
    float ph = cs * 0.7 + 0.3 / (4.0 * twPI);
    float eL = dot(sunColor * ph, vec3(0.2126, 0.7152, 0.0722));
    float eSky = dot(skyIrradiance, vec3(0.2126, 0.7152, 0.0722)) + 1e-5;
    float fSun = clamp(eL / (eL + eSky), 0.0, 1.0);
    float h = smoothstep(0.0, 900.0, d);
    f *= 1.0 - fSun * (1.0 - h);
    return mix(color, haze, clamp(f, 0.0, 0.96));
}

// ============================================================ shore waves (surf zone)
//
// A port of the reference's src/ocean/ShoreWaves.js. The cross-section of a wave is analytic: from
// the depth under its crest it decides where the wave is in its life (shoaling -> plunging -> bore),
// and the profile is then built from that state alone. Nothing here is a sine draped over the
// terrain: the crest peaks and leans as it shoals, the front face becomes the concave wall of a
// plunging wave, the lip lands at a plunge point, and behind it the collapsed tube becomes a
// turbulent roller. Depth comes from the bathymetry, the phase from the arrival-time field built by
// shore_field.inc, and the wave heights from the beach's own bar-and-rip pattern.
//
// Units: metres, seconds, sea level z = 0. The "xi" axis runs shoreward (towards the beach).
uniform sampler2D shoreField;
uniform vec2  shoreFieldMin;      // world (x,z) of the field's lower-left corner
uniform float shoreFieldSize;     // metres across
uniform float twPeriod;           // s, the panel's Wave period
uniform float twShoreAmplitude;         // m, offshore amplitude (H/2), driven by Wave height
uniform float twShoreGamma;       // breaking depth ratio: break when H > gamma * depth
uniform float twShoreCurl;        // how far the face folds over (0..1.5)
uniform float twBreakSpan;        // fraction of the break depth over which the lip plunges
uniform float twSpray;            // emission multiplier for the breaker spray
uniform float twSheet;            // lip-sheet width multiplier
uniform float twTurbidity;        // sediment + bubble scattering in the surf zone (1/m)

// ---------------------------------------------------------------- the shore simulation's field
// ShoreSim (src/ocean/ShoreSim.js) is a 512^2 Eulerian state over the main beach, advected with the
// real flow:   r = foam carried by the water, g = sand wetness, b = foam left on the sand,
// a = depth-averaged flow speed along the wave direction. Every material that draws the beach reads
// this one texture, so the foam and the waterline are one field instead of several unrelated
// analytic approximations.
uniform sampler2D shoreState;
uniform vec2  shoreStateMin;
uniform float shoreStateSize;

vec4 twShoreStateAt(vec2 xz)
{
    vec2 uv = (xz - shoreStateMin) / shoreStateSize;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return vec4(0.0);
    return textureLod(shoreState, uv, 0.0);     // textureLod: also legal in the ocean vertex shader
}

const float SHORE_PI = 3.14159265359;
const float SHORE_TAU = 6.28318530718;
const float SHORE_G = 9.81;
const float SHORE_SLOPE = 0.066;  // run-up converted to a horizontal excursion with this slope
const float SHORE_UP = 0.4;       // fractions of the period: uprush, backwash
const float SHORE_DOWN = 0.55;
const float SHORE_VARIATION = 0.55;

struct ShoreBar { float k; float rip; };
struct ShoreBreak
{
    float db, b, Ash, p, meanP, crestPeak, yc, yt, H, wBore, Xi, Hb, ycB, ytB, Xc, Wt;
};
struct ShoreProf { float x, y, foam, face, roller; };
struct ShoreWave
{
    vec3 disp;      // world displacement of the surface (x, y ground, z up)
    vec3 nrm;       // surface normal
    float foam;     // whitewater coverage 0..1
    float face;     // the clear glassy face of a plunging wave (no foam carried over it)
    float roller;   // relief (m) of the turbulent roller, for the normal
    float b;        // breaking progress: <0 shoaling, 0..1 plunging, >1 bore
    float env;      // 0 offshore, 1 in the surf zone
};

// P10: stable per-wave hash. P8 used fract(sin(x*127.1+311.7)*43758.5453), and x here is the wave
// index m ~ -230: sin() is then taken of ~-29000, where one ulp of the float argument is larger
// than the fractional phase. The GPU contract its a*b+c into an FMA and the CPU does not, the two
// sines land in different periods, and every wave got a different random amplitude on the CPU than
// on the GPU -- which is exactly the 0.7 m CPU/GPU water-query disagreement measured at the
// shoreline. Integer arithmetic is bit-identical on both sides, so the CPU mirror now reproduces
// the water the shader draws. The distribution (uniform 0..1) is unchanged.
float twShoreHash1(float x)
{
    uint u = uint(int(floor(x))) * 747796405u + 2654435769u;
    u = ((u >> ((u >> 28u) + 4u)) ^ u) * 277803737u;
    u = (u >> 22u) ^ u;
    return float(u & 0xFFFFFFu) * (1.0 / 16777216.0);
}

// Bathymetry the travel-time field does not resolve: a sand bar with rip channels cut through it
// every ~100 m. Over the bar the waves are bigger and break first and farther out (the peaks); in
// the channels they are smaller and roll through almost to the shorebreak, so a set never closes
// out along the whole beach at once.
ShoreBar twShoreBar(float along)
{
    float w = sin(along * 0.021 + 1.9) * 1.4 + sin(along * 0.009 + 0.3) * 0.9;
    float r = sin(along * 0.059 + w);
    float width = 0.8 + sin(along * 0.017 + 4.1) * 0.08;
    ShoreBar o;
    o.rip = smoothstep(width, 0.985, r);
    float bar = 0.9 + (sin(along * 0.031 + 7.3) * 0.6 + sin(along * 0.083 + 1.1) * 0.4) * 0.14;
    o.k = bar * (1.0 - o.rip * 0.58);
    return o;
}

// Crests bend over the uneven bottom and run ahead in the deeper rip channels.
float twShoreWobble(float along)
{
    return sin(along * 0.029 + 0.7) * 0.07 + sin(along * 0.083 + 2.1) * 0.035
         + sin(along * 0.19 + 0.4) * 0.022 + sin(along * 0.37 + 2.6) * 0.011
         + twShoreBar(along).rip * 0.045;
}

// Height of wave number m along the beach: sets of ~7 waves, per-wave randomness, and an
// along-shore variation wide enough (40-50 m peaks) that waves peel instead of closing out.
float twShoreAmp(float m, float along)
{
    float waveSet = abs(sin(m * (SHORE_PI / 7.0))) * 0.6 + 0.55;
    float rnd = (twShoreHash1(m) - 0.5) * 2.0;
    float warp = sin(along * 0.016 + m * 0.9) * 1.6;
    float a1 = sin(along * 0.062 + m * 1.7 + warp);
    float a2 = sin(along * 0.13 + m * 4.1 + 1.3 - warp * 0.7);
    float a3 = sin(along * 0.29 + m * 2.3 + warp * 0.5) * 0.6 + sin(along * 0.47 + m * 5.9 + 0.8) * 0.4;
    float alongV = a1 * 0.6 + a2 * 0.4 + a3 * 0.28;
    return max(twShoreAmplitude * waveSet * (1.0 + rnd * SHORE_VARIATION * 0.5 + alongV * SHORE_VARIATION * 0.7)
               * twShoreBar(along).k, 0.02);
}

// Everything that follows from the depth under the crest: the break depth itself (Green's law
// shoaling up to H = gamma d), how far through the plunge the wave is, the crest and trough
// levels, the roller, and where the lip is thrown to.
ShoreBreak twBreakParams(float A, float d)
{
    ShoreBreak P;
    P.db = pow(A * 3.556 / max(twShoreGamma, 0.1), 0.8);
    P.b = (P.db - d) / (P.db * twBreakSpan);          // <0 shoaling, 0..1 plunging, >1 bore
    float shoal = pow(10.0 / clamp(d, 0.35, 10.0), 0.25);
    P.Ash = A * shoal;
    P.p = mix(1.0, 3.0, smoothstep(-2.5, 0.0, P.b));
    P.meanP = 1.0 / sqrt((P.p + 0.25) * SHORE_PI);
    P.crestPeak = 1.0 + smoothstep(-1.0, 0.3, P.b) * 0.22;
    P.yc = P.Ash * 2.0 * (1.0 - P.meanP) * P.crestPeak;
    P.yt = P.Ash * -2.0 * P.meanP * P.crestPeak;
    P.H = P.yc - P.yt;
    P.wBore = smoothstep(0.85, 1.35, P.b);
    P.Xi = P.H * 0.8;                                  // lip throw at impact
    P.Hb = min(P.H * 0.6, max(d, 0.0) * 0.75) * (smoothstep(0.0, 0.3, d) * 0.7 + 0.3);
    P.ycB = mix(P.yc, P.yt * 0.6 + P.Hb, P.wBore);
    P.ytB = mix(P.yt, P.yt * 0.6, P.wBore);
    P.Xc = mix(0.0, P.Xi - P.Hb * 0.55, P.wBore) * smoothstep(0.03, 0.3, P.Hb);
    P.Wt = mix(P.H * mix(0.25, 0.55, smoothstep(0.1, 0.9, P.b)), P.Hb * 0.6 + 0.08, P.wBore)
         * mix(0.72, 1.35, clamp(twSheet, 0.0, 1.5));
    return P;
}

// Whitewater over the face after the plunge: s = 0 at the crest, 1 at the foot of the face.
float twShoreFaceFill(float b, float s)
{
    float k = (1.0 - s) * 0.45;
    return smoothstep(k + 0.9, k + 1.08, b);
}

// Whitewater made by the breaking wave at xi (m, positive shoreward). Nothing while the lip is in
// the air; a burst at the plunge point where it lands; then the roller, shedding foam behind it.
float twShoreWhitewater(float xi, float lam, ShoreBreak P)
{
    float landed = smoothstep(0.86, 0.99, P.b);
    float spread = clamp((P.b - 0.9) / 0.45, 0.0, 1.0);
    float reach = P.Xi * 0.25 + spread * (P.Xi * 0.9 + 1.0);
    float impact = landed * smoothstep(reach, reach * 0.6, abs(xi - P.Xi))
                 * (1.0 - smoothstep(1.4, 1.9, P.b));
    float toe = P.Xc + P.Wt;
    float faceFill = twShoreFaceFill(P.b, clamp((xi - P.Xc) / max(P.Wt, 0.05), 0.0, 1.0));
    float ahead = exp((xi - toe) * -3.0) * P.wBore;
    // The flat water between the bore and the next crest is not clean: a collapsed bore keeps
    // pushing a mat of whitewater shoreward for the rest of its life. The reference gets this from
    // ShoreSim -- a 512^2 semi-Lagrangian advection of the foam the bores deposit. There is no
    // simulation here, so the same field is approximated from the section itself: once the crest
    // has collapsed (wBore) the foam covers the trough in front of it and thins out over ~10 m.
    // Without it the whitewater is a thin line ruled along the shorebreak, which is exactly what
    // "a row of flat white strips" looked like.
    ahead = max(ahead, P.wBore * (1.0 - smoothstep(0.0, 10.0, xi - toe)) * 0.45);
    float behind = exp((P.Xc - xi) / lam * -16.0) * P.wBore;
    float roller = (xi > toe) ? ahead : ((xi < P.Xc) ? max(faceFill, behind) : max(faceFill, P.wBore));
    return clamp(max(impact, roller), 0.0, 1.0);
}

// The cross-section itself. u: local phase in [-0.5, 0.5], crest at 0, u < 0 in front of it.
// x: shoreward displacement, y: height above mean, foam: whitewater, face/roller: shading hints.
ShoreProf twShoreProfile(float u, float lam, ShoreBreak P, bool withFoam)
{
    // --- shoaling: cnoidal-like peaked crest, the front compressed by a phase skew
    float skew = smoothstep(-3.0, 0.0, P.b) * 0.55;
    float phi = u - skew * (1.0 - cos(u * SHORE_TAU)) / SHORE_TAU;
)GLSL"
    + R"GLSL(    float c = max((cos(phi * SHORE_TAU) + 1.0) * 0.5, 0.0);
    float yPre = P.Ash * 2.0 * (pow(c, P.p) - P.meanP) * P.crestPeak;
    float Q = smoothstep(-3.0, 0.0, P.b) * 0.25 + 0.1;
    float xPre = sin(u * SHORE_TAU) * P.Ash * Q;

    // --- plunging / bore profile. The upper uf of the phase is an elliptic arc from crest to
    // trough (concave tube face -> convex roller front); the rest of the front is trough stretched
    // to meet the next wave. The back is the shoaling back, exponential once it is a bore.
    const float uf = 0.09;
    bool inFace = u > -uf;
    // P6: the arc runs past 90 degrees when the wave is plunging, so the lip curls forward and
    // *down* over the hollow instead of stopping at a vertical wall. At twShoreCurl=1 the arc is
    // 155 degrees: the crest is thrown shoreward by 1.9 lip-widths and drops to 0.58 of the face
    // height, which is the fold the reference's 20-point ribbon draws (Breakers.js). The
    // shoaling (P.b<0) and the bore (P.b>1) keep the shallow arc, so only the tube folds.
    float arc = mix(0.5, 0.86, clamp(twShoreCurl, 0.0, 1.5) / 1.5);
    arc = mix(0.5, arc, smoothstep(-0.6, 0.2, P.b) * (1.0 - smoothstep(1.0, 1.6, P.b)));
    float th = clamp(-u / uf, 0.0, 1.0) * (SHORE_PI * arc);
    float fx = mix(1.0 - cos(th), sin(th), P.wBore);
    float fy = mix(1.0 - sin(th), cos(th), P.wBore);
    float sTr = clamp((-u - uf) / (0.5 - uf), 0.0, 1.0);
    float ul = u * lam;
    float xFront = (inFace ? P.Xc + P.Wt * fx : mix(P.Xc + P.Wt, lam * 0.5, sTr)) + ul;
    float yFront = inFace ? P.ytB + (P.ycB - P.ytB) * fy : P.ytB;
    float cb = pow(max((cos(u * (SHORE_TAU * 0.85)) + 1.0) * 0.5, 0.0), P.p);
    float yBack = P.ytB + (P.ycB - P.ytB) * mix(cb, exp(u * -7.0), P.wBore);
    float xBack = P.Xc * exp(u * -6.0) * smoothstep(0.5, 0.35, u) + xPre * (1.0 - P.wBore);
    bool front = u < 0.0;
    float wC = smoothstep(-0.35, 0.25, P.b) * twShoreCurl;

    ShoreProf r;
    r.x = mix(xPre, front ? xFront : xBack, wC);
    r.y = mix(yPre, front ? yFront : yBack, wC);
    r.foam = 0.0; r.face = 0.0; r.roller = 0.0;
    if (withFoam)
    {
        // whitewater as a function of where the parcel is now, and per parcel the clear face of a
        // plunging wave and the relief of the roller
        r.foam = twShoreWhitewater(r.x - u * lam, lam, P);
        float faceFill = twShoreFaceFill(P.b, fx);
        r.face = (front && inFace ? 1.0 : 0.0) * smoothstep(-0.4, 0.0, P.b) * (1.0 - faceFill);
        r.roller = (front ? (inFace ? 1.0 : 0.0) : exp(u * -25.0)) * P.wBore * P.Hb * wC;
    }
    return r;
}

// Local wave phase at a point, from the arrival-time field. dir points in the direction the wave
// travels (shoreward); along is arc length across the crests; s is the continuous wave index.
void twShorePhase(vec2 xz, out vec2 dir, out float exposure, out float along, out float s,
                  out float tShore)
{
    vec2 uv = (xz - shoreFieldMin) / shoreFieldSize;
    vec4 f = textureLod(shoreField, clamp(uv, vec2(0.001), vec2(0.999)), 0.0);
    float len = length(f.gb);
    dir = (len > 1e-5) ? f.gb / len : vec2(0.0, -1.0);
    exposure = min(1.0, len);
    along = dot(xz, vec2(-dir.y, dir.x));
    // Shore wave phase runs on the shore-wave clock (TW_SHORE_OFF); the swash (twShoreRunup) keeps
    // `time`. See tunables.inc: this is what lands the breaker band on the reference's row.
    s = (twWaveTime - f.r) / max(twPeriod, 0.5) + twShoreWobble(along);
    tShore = f.a;
}

// ---------------------------------------------------------------- swash (run-up / backwash)
// ShoreWaves.shoreSwashRunup: run-up of the most recent wave at a point on the beach, in metres up
// the beach face. The run-up is compared against the height of the sand (converted with the nominal
// beach slope), so the leading edge is exact at the waterline and follows the contours of the sand.
// RhMax ~ 2 * H on this gentle beach: with a 1:15 slope that is a horizontal excursion of several
// metres per wave -- the thing that was missing while the waterline sat on a slow global sine.
const float SHORE_RUNUP = 1.0;
const float SHORE_OVERSHOOT = 1.2;
// P8: the run-up's horizontal excursion (RhMax) is scaled by this. The reference's sheet covers the
// lower beach face for most of the wave cycle (its front runs 6-10 m up a 1:15 beach every period,
// and the draining film lingers), while the analytic form alone only just reached the first metre.
uniform float twSwashGain;

struct ShoreRunup
{
    float tau;      // 0..1 time since that wave's bore reached the shoreline
    float Rt;       // leading edge, metres inland of the waterline
    float inland;   // this point, metres inland of the waterline
    float RhMax;    // the wave's full run-up
    float su, sb;   // uprush / backwash progress
    bool  isUp;
};

ShoreRunup twShoreRunup(float tShore, float exposure, float along, float groundH)
{
    float Tp = max(twPeriod, 0.5);
    ShoreRunup r;
    r.inland = max(groundH, 0.0) / SHORE_SLOPE;
    float ss = (time - tShore) / Tp + twShoreWobble(along);
    float ms = floor(ss);
    r.tau = ss - ms;
    float Am = twShoreAmp(ms, along);
    // vertical run-up ~ H, converted to a horizontal excursion
    r.RhMax = Am * 2.1 * SHORE_RUNUP * clamp(exposure * 1.4, 0.0, 1.0) / SHORE_SLOPE
            * max(twSwashGain, 0.05);
    // decelerating uprush, then a backwash that starts slowly and accelerates as the sheet drains
    r.su = clamp(r.tau / SHORE_UP, 0.0, 1.0);
    r.sb = clamp((r.tau - SHORE_UP) / SHORE_DOWN, 0.0, 1.0);
    r.isUp = r.tau < SHORE_UP;
    float Rh = (r.isUp ? 1.0 - pow(1.0 - r.su, 1.5) : 1.0 - pow(r.sb, 1.6)) * r.RhMax - 0.3;
    // the front is lobed, not a straight line: each wave runs up a little differently along the beach
    float lobes = sin(along * 0.61 + ms * 2.3) * 0.5 + sin(along * 1.73 + ms * 5.1) * 0.3
                + sin(along * 4.3 + ms * 1.7) * 0.2;
    // the backwash never quite exposes the lower beach face: a film always covers the first
    // decimetres past the shoreline
    r.Rt = max(Rh + lobes * (max(Rh, 0.0) * 0.07 + 0.35), 0.35);
    return r;
}

// The swash sheet's leading-edge velocity along the slope (m/s, positive uphill) and the water
// surface at a fixed world point. This is the edge that defines the waterline: the ocean mesh and
// the terrain both take their tide from here, so the sheet climbs and drains with the real per-wave
// run-up instead of a global sine.
//   returns the water surface height; thickOut = film thickness (<= 0: not covered)
float twSwashSurface(vec2 xz, float groundH, out float thickOut)
{
    thickOut = -1.0;
    float depth = waterLevel - groundH;
    if (depth > 0.6) return waterLevel;                 // open water: no sheet to clip against
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    ShoreRunup r = twShoreRunup(tShore, exposure, along, groundH);
    float front = r.Rt - r.inland;                      // > 0 under the sheet
    if (front <= 0.0) return waterLevel;
    // thin sheet (a few cm, thickening behind the leading edge); the sheet overshoots the front a
    // little so the per-pixel cut, not the mesh triangles, decides where it ends
    float fm = front + SHORE_OVERSHOOT;
    float thick = clamp(min(fm * 0.3, max(fm - 0.1, 0.0) * (SHORE_SLOPE * 0.22) + 0.03),
                        -0.1, 0.12);
    thickOut = thick;
    // Offshore the surface is the mean level plus the swell; only where the water is a decimetre
    // deep does the sheet on the sand take over (otherwise the film would carve a trough into the
    // surf zone: at 0.3 m of depth the sand is a metre below the surface, not at it).
    float wSheet = smoothstep(0.35, 0.05, depth);
    return mix(waterLevel, groundH + max(thick, 0.02), wSheet);
}

float twSwashLevel(vec2 xz, float groundH)
{
    float t;
    return twSwashSurface(xz, groundH, t);
}

// The absolute level of the run-up sheet on the sand (ShoreWaves.js:143: groundH + thick where the
// sheet covers the point) or -1e4 where it does not. This is what the WATER MESH takes a smooth max
// with (WaterSurface.js:198-209: "take whichever surface is higher"). twSwashLevel above is the
// fragment-side value -- in open water it returns the mean level -- so feeding it to the smooth max
// would lift every wave trough in the surf up to the tide and flatten the breakers; the mesh must
// use this sheet-only level.
float twSwashSheetLevel(vec2 xz, float groundH)
{
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    ShoreRunup r = twShoreRunup(tShore, exposure, along, groundH);
    float front = r.Rt - r.inland;
    if (front <= 0.0) return -1e4;
    float fm = front + SHORE_OVERSHOOT;
    float thick = clamp(min(fm * 0.3, max(fm - 0.1, 0.0) * (SHORE_SLOPE * 0.22) + 0.03),
                        -0.1, 0.12);
    return groundH + max(thick, 0.02);
}

// 1 where the swash sheet is climbing this piece of sand (between the mean waterline and the
// run-up front). Only there is the opaque thin-film alpha wanted: in the open shallow surf the film
// is a fraction of a metre deep and the old soft alpha is what keeps the sand visible through it.
float twSwashSheetMask(vec2 xz, float groundH)
{
    if (groundH < waterLevel - 0.35 || groundH > waterLevel + 1.6) return 0.0;
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    ShoreRunup r = twShoreRunup(tShore, exposure, along, groundH);
    return step(0.0, r.Rt - r.inland);
}

// The foam line riding the swash's leading edge (ShoreWaves.swashFoam): a bright, bubbly band a
// metre or so behind the front, present while the sheet is climbing. This is the edge that makes a
// beach read as alive -- it sweeps several metres up the sand and back every wave -- so it is drawn
// on the sand as well as on the water. Gated to the low beach: a terrain fragment inland would
// otherwise pay for a shore-field fetch.
float twSwashEdgeFoam(vec2 xz, float groundH)
{
    if (groundH > waterLevel + 1.6 || groundH < waterLevel - 0.8) return 0.0;
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    ShoreRunup r = twShoreRunup(tShore, exposure, along, groundH);
    float front = r.Rt - r.inland;
    float band = smoothstep(-0.12, 0.12, front) * smoothstep(1.4, 0.15, front);
    float uprush = smoothstep(0.46, 0.30, r.tau);
    return band * uprush * smoothstep(0.0, 1.0, r.Rt);
}

// ---------------------------------------------------------------- the surf state at a fixed
// world point (ShoreWaves.shoreEvaluateWorld + the swash part of shoreEvaluate). This is what the
// Eulerian shore simulation advects its foam with: the whitewater at this point, the depth-averaged
// flow velocity, and the swash sheet's own run-up / flow so the foam climbs the sand and drains.
struct ShoreWorldS
{
    float foam;       // whitewater coverage at this world point
    float swashFoam;  // the bubbly line riding the swash front
    float height;     // water height above mean level
    float runup;      // leading edge (m inland)
    float inland;     // this point (m inland)
    float tau;        // swash phase
    float dRdt;       // leading-edge speed (m/s)
    float flowSpeed;  // along dir
    float b;          // breaking progress
    vec2  flow;
    vec2  dir;
    float env;
    float along;      // arc coordinate across the crests (P9: the breakers' station lookup)
};

ShoreWorldS twShoreWorldAt(vec2 xz, float depth, float groundH, float beachSlope)
{
    ShoreWorldS o;
    o.foam = 0.0; o.swashFoam = 0.0; o.height = 0.0; o.runup = 0.0; o.inland = 0.0;
    o.tau = 0.0; o.dRdt = 0.0; o.flowSpeed = 0.0; o.b = -1.0; o.flow = vec2(0.0);
    o.dir = vec2(0.0, 1.0); o.env = 0.0; o.along = 0.0;

    float env = smoothstep(26.0, 13.0, depth) * smoothstep(-0.25, 0.05, depth);
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    env *= clamp(exposure * 1.4, 0.0, 1.0);
    o.dir = dir;
    o.env = env;
    o.along = along;

    float d = max(depth, 0.0);
    float c = sqrt(clamp(d, 0.3, 25.0) * SHORE_G);
    float lam = c * max(twPeriod, 0.5);
    float m = floor(s + 0.5);
    float u = s - m;
    float A0 = twShoreAmp(m, along);
    float An = twShoreAmp(m + sign(u), along);
    float A = mix(A0, An, smoothstep(0.32, 0.5, abs(u)) * 0.5);
    float dB = clamp(depth + (-u * lam) * beachSlope, 0.02, 30.0);

    float foam = 0.0;
    float eta = 0.0;
    float b = -1.0;
    if (env > 0.0)
    {
        ShoreBreak P = twBreakParams(A, dB);
        ShoreProf s0 = twShoreProfile(u, lam, P, false);
        // the surface at a fixed world point: the parcel shown here rests ~x up-wave
        ShoreProf s1 = twShoreProfile(u + s0.x * env / max(lam, 0.5), lam, P, false);
        eta = s0.y * env;
        o.height = s1.y * env;
        // whitewater as a function of where the parcel is now
        foam = twShoreWhitewater(-u * lam, lam, P) * env;
        b = P.b;
    }
    o.foam = foam * mix(0.3, 1.0, smoothstep(-0.5, 0.45,
              twNoise(vec2(along * 0.06 + time * 0.05, m * 2.9 + 0.4)) * 2.0 - 1.0));
    o.b = b;

    // ---- swash
    ShoreRunup r = twShoreRunup(tShore, exposure, along, groundH);
    o.runup = r.Rt; o.inland = r.inland; o.tau = r.tau;
    float front = r.Rt - r.inland;
    bool covered = front > 0.0;
    o.dRdt = (r.isUp ? pow(max(1.0 - r.su, 1e-3), 0.5) * (1.5 / SHORE_UP)
                     : pow(max(r.sb, 1e-3), 0.6) * (-1.6 / SHORE_DOWN)) * r.RhMax / max(twPeriod, 0.5);
    // the bubbly foam line riding the leading edge all the way up (left behind as the swash mark)
    float uprush = smoothstep(0.46, 0.32, r.tau);
    float edge = smoothstep(0.8, 0.0, front) * smoothstep(-0.05, 0.05, front)
               * uprush * smoothstep(0.0, 1.0, r.Rt);
    o.swashFoam = edge * 0.9;

    // ---- depth-averaged flow (along dir), for the foam advection
    float uWave = clamp(c * eta / (max(d, 0.0) + max(eta, d * -0.8) + 0.15), -2.5, 4.0);
    float rel = clamp(r.inland / max(r.Rt, 0.5), 0.0, 1.0);
    float uSwash = o.dRdt * (r.isUp ? ((1.0 - rel) * 0.6 + 0.9)
                                    : clamp((r.inland + 3.0) / (r.Rt + 3.0), 0.15, 1.0));
    float wSwash = smoothstep(0.3, 0.05, depth);
    float uFlow = mix(uWave, uSwash, wSwash) * ((covered || depth > 0.02) ? 1.0 : 0.0);
    o.flow = dir * uFlow;
    o.flowSpeed = uFlow;
    return o;
}

// ---------------------------------------------------------------- whitewater only
// The fragment stage needs the coverage, not the geometry: no normal, no roller relief, no second
// profile sample. One phase lookup, one break state, one section -- cheap enough to run per pixel,
// which is what keeps the whitewater crisp instead of a row of interpolated vertex blobs.
float twShoreFoamAt(vec2 xz, float depth, float beachSlope)
{
)GLSL"
    + R"GLSL(    float env = smoothstep(26.0, 13.0, depth) * smoothstep(-0.25, 0.05, depth);
    if (env <= 0.0) return 0.0;

    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    env *= clamp(exposure * 1.4, 0.0, 1.0);
    if (env <= 0.0) return 0.0;

    float c = sqrt(clamp(depth, 0.3, 25.0) * SHORE_G);
    float lam = c * max(twPeriod, 0.5);
    float m = floor(s + 0.5);
    float u = s - m;
    float A0 = twShoreAmp(m, along);
    float An = twShoreAmp(m + sign(u), along);
    float A = mix(A0, An, smoothstep(0.32, 0.5, abs(u)) * 0.5);
    float dB = clamp(depth + (-u * lam) * beachSlope, 0.02, 30.0);

    ShoreBreak P = twBreakParams(A, dB);
    ShoreProf s0 = twShoreProfile(u, lam, P, false);
    // the parcel's own position, which is where the whitewater actually is
    float foam = twShoreWhitewater(s0.x - u * lam, lam, P);
    float patch = smoothstep(-0.5, 0.45, twNoise(vec2(along * 0.06 + time * 0.05, m * 2.9 + 0.4)) * 2.0 - 1.0);
    // The whitewater of one wave is a line a few metres wide. What a beach actually shows is a
    // broad band, because the foam of the bores that have already passed stays on the water and
    // drifts shoreward for tens of seconds -- the reference's ShoreSim (a 512^2 semi-Lagrangian
    // advection of the deposited foam). There is no simulation here, so the residual mat is
    // approximated from the depth alone: the surf zone is where the bores have been, from the
    // shorebreak out to a few metres of depth, and the mottling keeps it from reading as a sheet.
    float mat = smoothstep(3.4, 1.4, depth) * smoothstep(0.02, 0.30, depth);
    foam = max(foam, mat * mix(0.04, 0.16, patch) * 0.9);
    return foam * env * mix(0.3, 1.0, patch);
}

// ---------------------------------------------------------------- surf-zone optics
// ShoreWaves.shoreSurfMedium (ShoreWaves.js:497-505): the water the breakers have stirred up is not
// ocean-clear. Suspended sand and fine bubbles scatter light (milky, luminous), fine sediment and
// dissolved matter absorb the blue. Without this the surf zone is the same navy as the open sea and
// the only thing that marks it is the whitewater -- a hard-edged band instead of a turquoise shelf.
void twShoreSurfMedium(vec2 xz, float depth, out vec3 absorb, out vec3 scatter)
{
    absorb = vec3(0.0); scatter = vec3(0.0);
    if (depth >= 4.5 || depth <= -0.2) return;
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    float k = smoothstep(4.5, 1.2, depth) * smoothstep(-0.2, 0.15, depth)
            * clamp(exposure * 1.4, 0.0, 1.0) * twTurbidity;
    absorb = vec3(0.10, 0.20, 0.62) * k;
    scatter = vec3(0.90, 1.00, 0.85) * k;
}

// ---------------------------------------------------------------- light through thin crests
// ShoreWaves.shoreCrestPath (ShoreWaves.js:528): water path (m) along the refracted view ray from
// this point until the ray leaves through the back of the wave, or 1e4 if it does not. The upper
// part of a steep wave is only a few metres thick horizontally, so the view ray crosses it and
// exits into the sky behind: that is what makes a breaking face and its crest glow turquoise
// instead of going flat dark green as soon as the volume term takes over.
float twShoreCrestPath(vec2 p, float depth, vec3 T, float beachSlope)
{
    if (depth >= 6.0) return 1e4;
    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(p, dir, exposure, along, s, tShore);
    float tXi = dot(T.xy, dir);                 // shoreward component of the ray
    if (tXi >= -0.05) return 1e4;
    float env = smoothstep(26.0, 13.0, depth) * clamp(exposure * 1.4, 0.0, 1.0);
    if (env <= 0.05) return 1e4;

    float c = sqrt(clamp(depth, 0.3, 25.0) * SHORE_G);
    float lam = c * max(twPeriod, 0.5);
    float m = floor(s + 0.5);
    float u = s - m;
    float A0 = twShoreAmp(m, along);
    float An = twShoreAmp(m + sign(u), along);
    float A = mix(A0, An, smoothstep(0.32, 0.5, abs(u)) * 0.5);
    float dB = clamp(depth + (-u * lam) * beachSlope, 0.02, 30.0);
    ShoreBreak P = twBreakParams(A, dB);
    ShoreProf s0 = twShoreProfile(u, lam, P, false);
    float y0 = s0.y * env;
    // only the upper part of steep (nearly breaking) waves is thin enough to see through
    if (y0 <= A * 0.2 || P.b <= -1.5) return 1e4;

    float xi0 = -u * lam + s0.x * env;
    float slope = T.z / max(-tXi, 1e-4);        // ray rise per metre of horizontal travel
    float prevGap = 0.0, prevDist = 0.0, off = 1.1, outT = 1e4;
    for (int k = 0; k < 3; ++k)
    {
        float uk = min(u + off / lam, 0.5);
        ShoreProf sk = twShoreProfile(uk, lam, P, false);
        float dist = abs(xi0 - (-uk * lam + sk.x * env));
        float gap = y0 + slope * dist - sk.y * env;  // > 0: the ray has left the water
        if (gap > 0.0)
        {
            float fr = -prevGap / max(gap - prevGap, 1e-4);
            outT = mix(prevDist, dist, clamp(fr, 0.0, 1.0)) / max(-tXi, 1e-4);
            break;
        }
        prevGap = gap; prevDist = dist; off *= 2.6;
    }
    return outT;
}

// ---------------------------------------------------------------- the whole surface at a point
// depth: metres of water under the rest position, groundH: terrain height there.
ShoreWave twShoreEvaluate(vec2 xz, float depth, float groundH, float beachSlope)
{
    ShoreWave o;
    o.disp = vec3(0.0); o.nrm = vec3(0.0, 0.0, 1.0);
    o.foam = 0.0; o.face = 0.0; o.roller = 0.0; o.b = -1.0; o.env = 0.0;

    // Offshore nothing here applies: the FFT swell owns deep water. On land the run-up sheet does.
    // The envelope reaches out to 26 m of depth (smoothstep(26, 13, d), ShoreWaves.js:78). The old
    // 8 -> 3 m band squeezed every swell of the set into a strip a few metres wide just outside the
    // shorebreak: one row of identical crests, all of them breaking at once, and the open sea
    // behind them had nothing but the FFT -- which is why the surf read as a painted white band
    // pasted onto flat water instead of a set rolling in from the horizon.
    float env = smoothstep(26.0, 13.0, depth) * smoothstep(-0.25, 0.05, depth);
    if (env <= 0.0) return o;

    vec2 dir; float exposure, along, s, tShore;
    twShorePhase(xz, dir, exposure, along, s, tShore);
    env *= clamp(exposure * 1.4, 0.0, 1.0);
    if (env <= 0.0) return o;

    float d = depth;
    float c = sqrt(clamp(d, 0.3, 25.0) * SHORE_G);
    float lam = c * max(twPeriod, 0.5);

    float m = floor(s + 0.5);
    float u = s - m;

    // hand-over between consecutive waves at the trough
    float A0 = twShoreAmp(m, along);
    float An = twShoreAmp(m + sign(u), along);
    float A = mix(A0, An, smoothstep(0.32, 0.5, abs(u)) * 0.5);

    // depth under this wave's crest: step seaward by the parcel's own lag, up the beach slope
    float dB = clamp(d + (-u * lam) * beachSlope, 0.02, 30.0);

    // one sample, plus a second one a little up-wave for the normal
    ShoreBreak P = twBreakParams(A, dB);
    ShoreProf s0 = twShoreProfile(u, lam, P, true);
    ShoreProf s1 = twShoreProfile(u - 0.15 / lam, lam, twBreakParams(A, dB), false);

    vec2 dirW = vec2(dir.x, dir.y);
    o.disp = vec3(dirW.x * s0.x, dirW.y * s0.x, s0.y) * env;

    // normal from the analytic section: dh/dxi from the two samples, dx/dxi from the horizontal
    // displacement. Never facing down -- the mesh does not overhang, only the lip sheet does.
    // (cross(tAlong, tAcross), not the other way round: the z-up frame is a mirror of the
    // reference's y-up one, so the handedness flips.)
    float dX = 0.15 + (s1.x - s0.x) * env;
    float dY = (s1.y - s0.y) * env;
    vec3 tAlong = vec3(dirW.x * dX, dirW.y * dX, dY);
    vec3 tAcross = vec3(-dirW.y, dirW.x, 0.0);
    vec3 n = normalize(cross(tAlong, tAcross) + vec3(0.0, 0.0, 1e-4));
    o.nrm = normalize(vec3(n.x, n.y, max(n.z, 0.04)));

    // the whitewater roller is not a smooth tube: lumps tumble along its front and over its top
    if (s1.roller != 0.0)
    {
        float rl = abs(s1.roller);
        vec2 q1 = vec2(along * 0.28, u * lam * 0.7 - time * 0.8);
        vec2 q2 = vec2(along * 0.8 + 11.3, u * lam * 1.6 - time * 1.5);
        float L0 = twNoise(q1) * 0.7 + twNoise(q2) * 0.3;
        float La = twNoise(q1 + vec2(0.07, 0.0)) * 0.7 + twNoise(q2 + vec2(0.2, 0.0)) * 0.3;
        float Ls = twNoise(q1 + vec2(0.0, 0.175)) * 0.7 + twNoise(q2 + vec2(0.0, 0.4)) * 0.3;
        float lumpy = clamp(L0 * 1.2 + 0.55, 0.0, 1.0);
        float amp = rl * mix(0.25, 0.7, lumpy);
        float lump = max(L0 * 1.5 + 0.2, -0.3);
        float on = step(-0.3, L0 * 1.5 + 0.2);
        float dAlong = on * (La - L0) / 0.25 * 1.5;
        float dSx = on * (Ls - L0) / 0.25 * 1.5;
        o.disp.z += lump * amp;
        vec3 g = (vec3(tAcross.x, tAcross.y, 0.0) * dAlong + vec3(dirW, 0.0) * (-dSx)) * amp * o.nrm.z;
        o.nrm = normalize(vec3(o.nrm.x - g.x, o.nrm.y - g.y, max(o.nrm.z, 0.04)));
    }

    // uneven churn along the crest: dense in some stretches, torn into lace in others
    float patch = smoothstep(-0.5, 0.45, twNoise(vec2(along * 0.06 + time * 0.05, m * 2.9 + 0.4)) * 2.0 - 1.0);
    o.foam = s0.foam * env * mix(0.3, 1.0, patch)
           * mix(0.80, 1.30, clamp(twSpray, 0.0, 2.0) * 0.5);
    // A plunging crest carries its own white fringe before it lands: the lip is in the air,
    // but the top of the face is already aerated. Without this the break line is a green
    // ridge with a foam band trailing it, which reads as a swell rather than a breaker.
    // (Only once the wave is actually steepening: on a shoaling crest out at 20 m of depth the
    // same term painted every swell with a white fringe and drove the aeration of clear water.)
    float crestFoam = smoothstep(0.30, 0.62, P.b) * (1.0 - smoothstep(0.70, 1.15, P.b))
                    * exp(-abs(u) * 9.0) * (0.4 + 0.6 * patch);
    o.foam = max(o.foam, crestFoam * env * 0.85);
    o.face = s1.face * env;
    o.roller = abs(s1.roller) * env;
    o.b = P.b;
    o.env = env;
    return o;
}
)GLSL";

// ============================================================================ canopy / vegetation
//
// The reference project's canopy shading (vegetation/VegMaterials.js, VegNodes.js, Impostors.js):
// species split, the sRGB hex palette, the per-card colour random, the crown exposure, the leaf
// tile choice, the coverage threshold that compensates mip loss, and the impostor colour. Only
// the canopy pair of shaders gets it (vegMode in createProgram), because part of it uses
// derivatives and would not compile in a vertex shader.
static const char* GLSL_VEG = R"GLSL(
uniform vec4  twWind;             // xy = wind direction, z = strength (0.03 .. 2.5)
uniform vec2  canopyNear;         // near -> impostor hand-over distance: trees (x), shrubs (y)
uniform vec4  vegTree;            // axis sphere of the tree variants: centreY, radius, rh, hv
uniform vec4  vegShrub;
uniform float vegOctN;            // impostor frames per side
uniform float vegCells;           // variantCount * vegOctN
uniform float vegShrubVariantBase;
uniform float canopyGain;

const float VEG_LOD_BAND = 0.12;
const float VEG_BLEND_DIST = 100.0;
const vec2  VEG_THIN = vec2(140.0, 320.0);
const float VEG_THIN_FRACTION = 0.5;
const float VEG_THIN_GROW = 0.41421356;

// Travelling gust field in [0, 1]. The reference samples its detail texture's fbm channel at two
// scales; the shape and the smoothstep window are the same, the noise is this scene's.
float twCanopyGust(vec2 xz, vec2 wdir)
{
    vec2 p = xz - wdir * time * 2.2;
    float n = twNoise(p / 140.0) * 0.62 + twNoise(p / 61.0 + 0.37) * 0.38;
    return smoothstep(0.46, 0.6, n);
}

float vegTreeSpecies(float seed) { return floor(fract(seed * 5.31) * 4.0); }
// shrubs: 0 sea grape 45 %, 1 croton 15 %, 2 hibiscus 40 %
float vegShrubSpecies(float seed)
{
    float h = fract(seed * 3.17);
    return (h < 0.45) ? 0.0 : ((h < 0.6) ? 1.0 : 2.0);
}
float vegVariantOf(float seed, bool isShrub)
{
    return floor(fract(seed * 7.77) * (isShrub ? 2.0 : 3.0));
}
)GLSL";

static const char* GLSL_VEG_FRAG = R"GLSL(
// linear colour of an sRGB hex (VegNodes.C)
vec3 twSrgbHex(int h)
{
    vec3 c = vec3(float((h >> 16) & 255), float((h >> 8) & 255), float(h & 255)) / 255.0;
    return mix(c * 0.0773993808, pow(c * 0.9478672986 + 0.0521327014, vec3(2.4)),
               step(vec3(0.04045), c));
}
float twLuma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

float vegHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
vec3 vegPick4(float s4, vec3 a, vec3 b, vec3 c, vec3 d)
{
    return (s4 < 0.5) ? a : ((s4 < 1.5) ? b : ((s4 < 2.5) ? c : d));
}
vec3 vegPick3(float s3, vec3 a, vec3 b, vec3 c)
{
    return (s3 < 0.5) ? a : ((s3 < 1.5) ? b : c);
}

// base leaf colour of an instance (species, per-card random cr, per-instance tint)
vec3 vegCanopyLeafColor(float seed, float cr, bool isShrub)
{
    float spT = vegTreeSpecies(seed), spS = vegShrubSpecies(seed);
    // tree species: dark glossy (bronze flush), fresh mid green, yellow-green, blue-green
    vec3 t0 = mix(mix(twSrgbHex(0x283a1b), twSrgbHex(0x364a23), cr), twSrgbHex(0x5e4a2e),
                  smoothstep(0.96, 0.995, cr) * 0.5);
    vec3 t1 = mix(twSrgbHex(0x34491f), twSrgbHex(0x485c27), cr);
    vec3 t2 = mix(twSrgbHex(0x4f5a27), twSrgbHex(0x646a31), cr);
    vec3 t3 = mix(twSrgbHex(0x2a3b2a), twSrgbHex(0x3a4a36), cr);
    vec3 s0 = mix(twSrgbHex(0x3f5522), twSrgbHex(0x52662a), cr);
    vec3 s1 = mix(twSrgbHex(0x2c421e), twSrgbHex(0x44561f), cr);
    vec3 s2 = mix(twSrgbHex(0x34521c), twSrgbHex(0x466624), cr);
    float iv = vegHash12(vec2(seed * 17.3, 4.1));
    float iv2 = vegHash12(vec2(seed * 5.9, 8.3));
    vec3 c = (isShrub ? vegPick3(spS, s0, s1, s2) : vegPick4(spT, t0, t1, t2, t3))
           * (iv * 0.36 + 0.74);
    // a few trees dry / dropping leaves (brown-olive), or flowering (flamboyant, orange-red)
    float treeK = isShrub ? 0.0 : 1.0;
    float dry = step(iv2, 0.035) * treeK;
    c = mix(c, mix(twSrgbHex(0x5c5234), twSrgbHex(0x6e5a3a), cr), dry * 0.5);
    float flower = step(0.988, iv2) * treeK * step(0.5, cr);
    c = mix(c, twSrgbHex(0x8a4a2c), flower * 0.5);
    // P13: the reference's canopy seen from above (aerial / village / summit) is a neutral dark
    // olive; this palette at full chroma reads as a green carpet from those cameras. A small
    // desaturation toward its own luma (0.85 -> 0.74), not a hue change.
    return mix(vec3(twLuma(c)), c, 0.70);
}

vec3 vegBarkColor(float n, float n2)
{
    return mix(mix(twSrgbHex(0x302a22), twSrgbHex(0x5c5549), n * 0.6 + n2 * 0.4),
               twSrgbHex(0x7b7b6a), smoothstep(0.64, 0.8, n2) * 0.3);
}

// leaf-cluster tile of a card: trees broad / narrow leaves by species, shrubs round / narrow
float vegLeafTile(float seed, bool isShrub)
{
    float spT = vegTreeSpecies(seed), spS = vegShrubSpecies(seed);
    if (isShrub) return (spS == 1.0) ? 3.0 : 2.0;
    return (fract(spT * 0.5) > 0.25) ? 1.0 : 0.0;
}

// alpha-test threshold compensating the coverage loss of the minified (mipmapped) leaf texture
float vegCoverageThreshold(vec2 st)
{
    float lod = log2(max(max(fwidth(st.x), fwidth(st.y)) * 256.0, 1e-4));
    return mix(0.5, 0.3, clamp(lod / 4.0, 0.0, 1.0));
}

// sample tile (0..3) at card uv st -> (coverage, bright, cell, 1)
vec4 vegLeafSample(sampler2D tex, vec2 st, float tile)
{
    vec2 tuv = (vec2(fract(tile * 0.5) * 2.0, floor(tile * 0.5))
              + clamp(st, vec2(0.004), vec2(0.996))) * 0.5;
    return texture(tex, vec2(tuv.x, 1.0 - tuv.y));
}

// runtime colour of an impostor fragment (same palette as the near canopy)
vec3 vegImpostorColor(float seed, float cr, float leaf, float bright, bool isGroup1)
{
    vec3 leafC = vegCanopyLeafColor(seed, cr, isGroup1) * (bright * 1.4);
    // limbs and twigs seen through the crown gaps are in the crown's shade
    vec3 barkC = mix(twSrgbHex(0x1c1a13), twSrgbHex(0x2e2b20), (bright - 0.4) / 0.5);
    vec3 c = mix(barkC, leafC, smoothstep(0.05, 0.55, leaf));
    // far crowns keep their green through the haze
    return max(mix(vec3(twLuma(c)), c, 1.25), vec3(0.0));
}
)GLSL";

// Fragment sources arrive with their own "#version 330" line; the library has to be spliced in
// after it, because GLSL requires #version to be the very first token.
static std::string injectCommonGLSL(const std::string& source, int vegMode = 0,
                                    const std::string& extraDefs = std::string())
{
    const std::string version = "#version 330";
    size_t pos = source.find(version);
    std::string extra;
    if (vegMode > 0) extra = std::string(GLSL_VEG) + (vegMode > 1 ? GLSL_VEG_FRAG : "");
    if (pos == std::string::npos) return std::string(GLSL_COMMON) + extra + extraDefs + source;
    // Also swallow the trailing newline that follows #version.
    size_t after = pos + version.size();
    while (after < source.size() && (source[after] == '\n' || source[after] == '\r')) ++after;
    return source.substr(0, pos) + version + "\n" + GLSL_COMMON + "\n" + extra + "\n" + extraDefs
         + source.substr(after);
}

#endif
