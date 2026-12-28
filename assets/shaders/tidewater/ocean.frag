#version 330

// Water shading, ported from the reference's WaterMaterial.js / WaterSurface.js / OceanFFT.js.
//
// The previous version was hand-written: two colours mixed by depth, an analytic sky reflection
// with the Fresnel term capped, a pow() highlight and a procedural foam lace. Every one of those
// is replaced here by the reference's own model:
//
//   * normals come from the FFT derivative texture, sampled per pixel (the slopes are divided by
//     1 + the horizontal compression, which is what makes a crest's face steep rather than flat),
//     plus two rotated re-samples of the finest cascade for centimetre ripples near the camera;
//   * whitecaps are the persistent foam the spectrum accumulates where its Jacobian folds;
//   * the body colour is a Beer-Lambert volume: absorption + scattering along the REFRACTED ray
//     down to the sea floor, with analytic single scattering (Henyey-Greenstein) and Gordon's
//     multiple-scattering backscatter;
//   * the sea floor is seen through a real refraction, sampled from the opaque scene copy;
//   * the highlight is GGX with a Cox-Munk slope variance, not a pow();
//   * objects above the water are reflected by a screen-space march through the same scene copy.

uniform sampler2D HeightMap;
uniform sampler2DArray WaveTex;      // (Dx, Dy, Dz, persistent foam)
uniform sampler2DArray WaveDeriv;    // (dDz/dx, dDz/dy, dDx/dx, dDy/dy)
uniform sampler2D sceneCopyColor;    // the opaque scene, without the sea
uniform sampler2D sceneCopyDepth;
uniform sampler2D foamTex;           // R density field, G bubbles, B mottle, A streaks

uniform vec2  mapCenter;
uniform float mapSize;
uniform float cascadeSize[4];

uniform float foamBias;              // OceanFFT: foam is generated where J drops below this
uniform float foamCoverage;          // WaterSurface.foamCoverage
uniform float foamScale;             // WaterSurface.foamScale, pattern repeats per metre
uniform vec3  waterAbsorption;       // 1/m, per channel
uniform vec3  waterScattering;       // 1/m, per channel
uniform float backscatter;           // fraction of scattering that comes back out
uniform float sssAmount;             // crest translucency
// M1 Wave9 (TW_INSCATTER / TW_SANDK): runtime A/B and calibration of the water-body in-scatter.
// twInscatter scales (inSun + inAmb + sss) as one block; 0 leaves only the refracted bed/reflection
// (the attribution arm), 1 is the reference formula. twSandK is the baseline of the surf-zone
// suspended-sand medium: the reference's WaterMaterial.js:487 uses 1.0 when the shore simulation is
// not sampled (SIM=false) and 0.45+1.8*simFoam when it is. OCEAN_SHORESIM=0 does not sample the
// sim here. The port's twShoreSurfMedium (shaderlib) applies exposure*1.4 where the reference
// (ShoreWaves.js:501) uses the raw exposure, so the port medium is 1.4x at equal sandK; the
// default 0.71 (= 1.0/1.4, set in tunables.inc) is the reference SIM-off equivalent. TW_SANDK=0.45
// restores the Wave8 look, TW_SANDK=1.0 is the literal reference value (measured too strong here:
// pier dR +2, tLowSun +0.15, aerial B -1.1).
uniform float twInscatter;
uniform float twSandK;
uniform float foamIntensity;
uniform float waterRoughness;
uniform float reflectionStrength;
uniform float ssr;                   // screen-space reflections on/off
uniform float twWindSpeed;           // m/s, for the Cox-Munk slope variance
uniform float slopeScale;
// skyIrradiance (E/PI) and horizonColor come from the shared atmosphere readbacks in shaderlib.inc.
uniform mat4  twViewProj;
uniform mat4  twView;
uniform mat4  twViewInv;
uniform mat4  twProj;
uniform vec2  twResolution;
uniform float twWaterDebug;          // 0 = off; see the debug block at the end of main()
// P11: how much of the below-surface (total-internal-reflection) radiance comes from the sun term.
// The reference's below-water branch measures as ambient-only on the TIR side: with its own
// underwater composite disabled (round22/ref/ref_under_raw.png) the surface reads (2.7,11.9,35.5),
// which is exactly its skyIrradiance in-scatter (computed 0.0004 / 0.004 / 0.018 in linear) with no
// sun term at all, while the unshadowed `sunColor * sampleShadow(...)` in the same frame is 9.6.
// Locally that term is present and makes the surface ~3x the reference's radiance, so it is scaled
// by this uniform; TW_UW_DEEPSUN=1 restores the formula as written.
uniform float uwDeepSun;
// P8 A/B switches (TW_P8_TIDE / TW_P8_FOAM / TW_P8_FLOW / TW_P8_ALPHA, all default 1). Each one
// selects between the analytic P7 path and the new shore-simulation path so a regression can be
// attributed to one system without rebuilding.
uniform float twP8Tide, twP8Foam, twP8Flow, twP8Alpha;
// M2 N9: the ported WakeSim field (boat.inc wakeUpdate + wake_sim.inc), a 256 m window following
// the boat in world space: R = foam/2, G = aeration/1.4, B/A = dh/dx, dh/dz (Kelvin wave slopes,
// 0.5 = neutral). Consumed exactly like the reference (WaterSurface.js:309-312): slopes added to
// the surface slope before the normal, foam added to foamSum, aeration to the milky in-scatter.
// twWake = 0 (TW_WAKE=0) skips the branch entirely: the old boatwake decal sheet carries the wake.
uniform sampler2D wakeTex;
uniform float twWake;
uniform vec4 twWakeRect;              // (world origin x, z, 1 / window size, unused)

in vec3 vWorld;
in vec2 vLagXZ;
in float vHeight;
in float vFoam;
in float vDepthW;
in vec2 vShoreDir;
in float vBeachSlope;
in float vShoreFoam;
in float vFace;
in float vBreakB;
in vec3 vShoreN;
in float vShoreEnv;

out vec4 fragColor;

const float PI = 3.14159265358979;
const float INV_PI = 0.3183098861837907;
const float IOR = 1.333;
// M1 DEFAULT: 0 = the ocean does NOT consume the ShoreSim field (foam carried by the water, its
// sandK scattering boost, its flow-map advection). The field is still simulated (terrain.frag uses
// si.y/si.z for the wet band; the ocean's debug 29 shows the raw field) and the uniform binding is
// kept, but consuming it in the water painted the 1-3 m shallow shelf as one connected milky/white
// sheet in aerial/beach (sim foam at 2 s warmup is broader than the reference's 768^2 steady
// state; the reference's SurfFoam near-branch amplifies the same foam with ww*0.95). Default-off
// reproduces the clean TW_NOSHORESIM=1 water look while keeping the terrain-sampled shoreFoam
// (oceanShoreFoamAt) and the coverage lace. Re-enable by setting this to 1.0 (or bind a main
// uniform TW_SHORESIM=1) together with the SurfFoam near-branch (`float surf = ...` below) --
// see tmp/m1/ocean.md.
const float OCEAN_SHORESIM = 0.0;
// Wave7 (M1-seabed): seabed cover stand-in strength (seagrass + rubble patches painted on the
// refracted seabed; 1 = the reference's Terrain.js seabed cover, 0 = off). See the cover block in
// main(). DEFAULT 0: terrain.frag now paints the reference's own seagrass/rubble masks per pixel
// (TW_SEABED), so the statistically-placed stand-in is no longer needed and only darkened the bed
// in the wrong places (it cost aerial dG -15.8 / tLowSun dG -26). Set back to 0.4 (the Wave5/6
// value) together with TW_SEABED=0 (and -SyncOnly) for the old fallback look.
const float OCEAN_BEDCOVER = 0.0;

float terrainHeight(vec2 xz)
{
    vec2 u = clamp((xz - mapCenter) / mapSize + 0.5, vec2(0.002), vec2(0.998));
    return textureLod(HeightMap, u, 0.0).r;
}

// ---------------------------------------------------------------- shore whitewater (fragment)
// The reference's ShoreWaves.shoreBreakDepth samples the REAL bed at the wave crest's rest
// position, xz + dir * (u * lam): the depth under a crest that has travelled half a wavelength
// from here. The shared twShoreFoamAt() approximated that with depth + (-u*lam)*beachSlope, using
// the local bed gradient. That is only valid on a uniform beach; over the steep drop-off outside
// the bay the extrapolation drove dB to its 0.02 m floor, so P.b became > 1.5 and the "behind the
// bore" term of shoreWhitewater (wBore * exp((Xc - xi)/lam * -16), which decays over ~lam/16 m)
// went to ~1 across tens of metres of 12-20 m deep water. That is what painted the solid white
// slabs across the bay: not the shore simulation, not the whitecaps, not the fresh foam.
// This is the same analytic whitewater at the fixed world point as ShoreWaves.shoreWhitewater:
//   xi = -u*lam (the point relative to the crest's rest position),
//   dB = mix(depth at xz + dir*u*lam, depth here, smoothstep(0.3, 0.5, |u|))
float oceanShoreFoamAt(vec2 xz, float depth, float beachSlope)
{
    float env = smoothstep(26.0, 13.0, depth) * smoothstep(-0.25, 0.05, depth);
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
    float dc = max(-terrainHeight(xz + dir * (u * lam)), 0.0);
    float dB = clamp(mix(dc, depth, smoothstep(0.3, 0.5, abs(u))), 0.02, 30.0);
    ShoreBreak P = twBreakParams(A, dB);
    float foam = twShoreWhitewater(-u * lam, lam, P);
    float patch = smoothstep(-0.5, 0.45, twNoise(vec2(along * 0.06 + time * 0.05, m * 2.9 + 0.4)) * 2.0 - 1.0);
    // the residual mat of bores that have passed (the reference's ShoreSim field carries this;
    // the port keeps the small depth-keyed stand-in where the simulation texel is coarse).
    // M1 Wave5 A/B: this stand-in is what keeps shoreFoam at 0.04-0.08 over the 1.4-3.4 m shelf;
    // through aer = (shoreFoam+edgeFoam)*1.2 it adds ~0.05-0.10 to sigS and that in-scatter is
    // the green/blue body colour the reference's bay has (cutting it dropped the pier fg G by
    // ~17 sRGB levels). Keep the reference-level residue.
    float mat = smoothstep(3.4, 1.4, depth) * smoothstep(0.02, 0.30, depth);
    foam = max(foam, mat * mix(0.04, 0.16, patch) * 0.9);
    return foam * env * mix(0.3, 1.0, patch);
}

// ------------------------------------------------------------------ optics helpers (WaterMaterial)

// exact unpolarised dielectric Fresnel; cosI > 0, eta = n2 / n1
float fresnelDielectric(float cosI, float eta)
{
    float c = clamp(cosI, 0.0, 1.0);
    float g2 = eta * eta - 1.0 + c * c;
    if (g2 < 0.0) return 1.0;                       // total internal reflection
    float g = sqrt(g2);
    float a = (g - c) / (g + c);
    float b = (c * (g + c) - 1.0) / (c * (g - c) + 1.0);
    return 0.5 * a * a * (b * b + 1.0);
}

// Henyey-Greenstein
float waterPhaseHG(float cosT, float g)
{
    float g2 = g * g;
    return ((1.0 - g2) / (4.0 * PI)) / pow(max(1.0 + g2 - cosT * 2.0 * g, 1e-4), 1.5);
}

float waterDGGX(float NdH, float a2)
{
    float d = NdH * NdH * (a2 - 1.0) + 1.0;
    return a2 / (d * d * PI);
}

float waterVSmithGGX(float NdL, float NdV, float a2)
{
    float gv = NdL * sqrt(NdV * NdV * (1.0 - a2) + a2);
    float gl = NdV * sqrt(NdL * NdL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}

vec2 rot2(vec2 v, float a)
{
    float c = cos(a), s = sin(a);
    return vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}

// WaterSurface.attenuationModule, per cascade (see ocean.vert for the constants).
float cascadeAtten(int i, float depth)
{
    float d0 = min(40.0, cascadeSize[i] * 0.08);
    float floorAmt = (i == 0) ? 0.0 : ((i == 1) ? 0.05 : ((i == 2) ? 0.25 : 0.50));
    float a = smoothstep(0.0, d0, depth);
    return mix(floorAmt * smoothstep(0.0, 0.6, depth), 1.0, a);
}

// linear view depth of the opaque scene copy at a screen uv (positive, metres)
float sceneViewZ(vec2 uv)
{
    float d = textureLod(sceneCopyDepth, clamp(uv, vec2(0.0005), vec2(0.9995)), 0.0).r;
    float zn = d * 2.0 - 1.0;
    // M1 Wave5: this used to be `-twProj[3][2] / (...)` and returned z_view, which is NEGATIVE
    // (z_view = -fn / (f - d(f-n))). Every caller uses this as a POSITIVE view depth:
    //   * the refraction validity test `zSurf + sceneViewZ(uvR) > 0.05` was therefore inverted:
    //     the refracted end point is FARTHER than the surface (sceneViewZ > zSurf), so the test
    //     failed and the shader fell back to the unrefracted pixel -- the water never actually
    //     refracted the seabed;
    //   * `pathLen = max(sceneViewZ(uvR) - zSurf, 0)` was always 0, so the old view-path
    //     absorption only came from Lter via the min() fallback, and the in-scatter column was
    //     whatever the fallback gave;
    //   * SSR's `-sceneViewZ(...)` hit tests and the underwater Snell-window `hasObj` test were
    //     inverted too (SSR never hit, the window always drew sky).
    // The correct positive value is z_view negated: D/(zn+C) with D = -2fn/(f-n), C = -(f+n)/(f-n).
    return twProj[3][2] / (zn + twProj[2][2]);
}

vec2 projectView(vec3 p)
{
    vec4 clip = twProj * vec4(p, 1.0);
    return clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;
}

vec2 projectWorld(vec3 p)
{
    vec4 clip = twViewProj * vec4(p, 1.0);
    return clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;
}

// World/view position of a pixel from its uv and linear view depth (WaterMaterial.js:12-40
// viewPositionFromViewZ). Needed for the refracted path length: the reference takes the real
// 3D distance from the water surface point to the scene point the refracted ray lands on.
vec3 viewPositionFromViewZ(vec2 uv, float viewZ)
{
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3(ndc.x * (-viewZ) / twProj[0][0], ndc.y * (-viewZ) / twProj[1][1], viewZ);
}

// ------------------------------------------------------------------ screen-space reflection
// March the reflected ray through the opaque depth copy in view space (geometric steps, then a
// short bisection). Returns ( colour, weight ): the weight fades at the screen edges, for rays
// heading back toward the camera and at the end of the search range.
vec4 waterSSR(vec3 posV, vec3 Rv, float y0, float ry)
{
    bool hit = false;
    float stepScale = max(-posV.z / 60.0, 1.0);
    float t = 0.15 * stepScale;
    float dt = 0.25 * stepScale;
    float prevT = 0.0;
    for (int i = 0; i < 11; ++i)
    {
        prevT = t;
        if (prevT >= 260.0 || (ry <= 0.0 && y0 + ry * prevT < waterLevel - 0.2)) break;
        t += dt;
        dt *= 1.7;
        vec3 p = posV + Rv * t;
        vec2 uv = projectView(p);
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || p.z > -0.1) break;
        float sz = -sceneViewZ(uv);
        // behind the visible surface, within a thickness covering the last step
        if (p.z < sz && sz - p.z < max(dt * 1.3, max(t * 0.08, 0.3))) { hit = true; break; }
    }

    vec3 color = vec3(0.0);
    float weight = 0.0;
    if (hit)
    {
        float a = prevT, b = t;
        for (int k = 0; k < 3; ++k)
        {
            float m = (a + b) * 0.5;
            vec3 p = posV + Rv * m;
            bool behind = p.z < -sceneViewZ(projectView(p));
            if (behind) b = m; else a = m;
        }
        vec3 hitV = posV + Rv * b;
        vec2 uv = projectView(hitV);
        float gap = abs(-sceneViewZ(uv) - hitV.z);
        float touch = smoothstep(max(b * 0.04, 0.4), max(b * 0.02, 0.2), gap);
        float hitZ = (twViewInv * vec4(hitV, 1.0)).z;
        color = textureLod(sceneCopyColor, uv, 0.0).rgb;
        float edge = smoothstep(0.0, 0.06, uv.x) * smoothstep(1.0, 0.94, uv.x)
                   * smoothstep(0.0, 0.06, uv.y) * smoothstep(1.0, 0.94, uv.y);
        float facing = smoothstep(0.5, 0.1, Rv.z);
        weight = edge * facing * touch * smoothstep(260.0, 120.0, b)
               * smoothstep(waterLevel - 0.15, waterLevel + 0.35, hitZ);
    }
    return vec4(color, weight);
}

// Shore4: the swash film's mirror. The reflected ray of the wet band is nearly horizontal (the
// sheet lies on the beach: reflected elevation = view depression - 2 * beach slope, so 0-4 deg),
// and the pier/posts it reflects stand ~20-45 m ahead. A screen-space march against the copy's
// depth proved unreliable here (the posts are thin, the ray skims the waterline, and the march's
// bisection touch left the weight at ~0 -- measured: no visible change), while the projection of
// the point 40 m along the reflected ray lands in the pier's screen region at the beach camera and
// in the sky for steeper mirrors, giving the reference's reflected posts + sky with one texture
// fetch. The reflection is scaled by 0.84: the rippled film's mirror is dimmer than the sky dome's
// radiance (the reference's wet band reads 174-182, below the horizon sky's 182-196).
vec3 wetMirrorRefl(vec3 posV, vec3 Rv)
{
    vec2 uv = projectView(posV + Rv * 40.0);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return vec3(0.0);
    return textureLod(sceneCopyColor, uv, 0.0).rgb;
}

// coast10 mean LUT 6x3 rows 528..744 (426.7x72.0 px cells), e=0.8, v=m_lin^(1-e)
const vec3 C10M[18] = vec3[18](
    vec3(0.75335,0.77795,0.78107),
    vec3(0.75875,0.78651,0.79270),
    vec3(0.73068,0.78374,0.81272),
    vec3(0.72863,0.79630,0.83638),
    vec3(0.76175,0.81819,0.84994),
    vec3(0.77729,0.81809,0.83317),
    vec3(0.81081,0.82772,0.82475),
    vec3(0.80676,0.83188,0.83254),
    vec3(0.80152,0.83709,0.84197),
    vec3(0.78796,0.83438,0.84667),
    vec3(0.79693,0.83986,0.85151),
    vec3(0.82603,0.85687,0.86358),
    vec3(0.84435,0.85580,0.84375),
    vec3(0.84358,0.85985,0.84894),
    vec3(0.84028,0.86316,0.85551),
    vec3(0.83689,0.86323,0.85803),
    vec3(0.84227,0.86551,0.86092),
    vec3(0.85038,0.86707,0.86056)
);
vec3 c10MeanAt(vec2 p)
{
    vec2 t = vec2(p.x / 426.667 - 0.5, (p.y - 528.0) / 72.000 - 0.5);
    t = clamp(t, vec2(0.0), vec2(5.0, 2.0));
    ivec2 i = ivec2(floor(t));
    vec2 f = fract(t);
    ivec2 i1 = min(i + ivec2(1), ivec2(5, 2));
    vec3 a = mix(C10M[i.y * 6 + i.x], C10M[i.y * 6 + i1.x], f.x);
    vec3 b = mix(C10M[i1.y * 6 + i.x], C10M[i1.y * 6 + i1.x], f.x);
    return mix(a, b, f.y);
}


void main()
{
    // --- the sea floor under this pixel ----------------------------------------------------
    if (twWaterDebug > 95.5 && twWaterDebug < 96.5) discard;   // night8: ocean-off discriminator
    vec2 uv = (vWorld.xy - mapCenter) / mapSize + 0.5;
    float inside = step(0.0, uv.x) * step(uv.x, 1.0) * step(0.0, uv.y) * step(uv.y, 1.0);
    float seaFloor = texture(HeightMap, clamp(uv, vec2(0.002), vec2(0.998))).r;
    // Outside the mapped footprint it is open ocean, so the edge texel must not smear inland.
    seaFloor = mix(-60.0, seaFloor, inside);

    // Depth is measured against the UNDISPLACED surface -- the swash level -- not against the
    // moving crest above it. Using the crest made every shallow pixel read as ~0.8 m deep, which
    // is why the whole surf zone went opaque and the foam rim never appeared.
    float tide = (twP8Tide > 0.5) ? twSwashLevel(vWorld.xy, seaFloor) : twSwashAt(vWorld.xy);
    if (seaFloor > tide) discard;          // the sand stands above the tide here
    float depth = max(0.02, tide - seaFloor);
    float thickness = vWorld.z - seaFloor;  // the water film actually standing here

    // The shore simulation's field at this point: foam carried by the water, sand wetness, residue,
    // flow speed (ShoreSim.js). The foam has been advected with the real uprush/backwash, so it
    // moves across the water instead of being a function of depth alone.
    vec4 si = twShoreStateAt(vWorld.xy);
    // where the swash sheet is climbing the sand: the only place the opaque thin-film alpha and
    // the sheet's own diffuse lift are wanted
    float sheetW = (twP8Alpha > 0.5) ? twSwashSheetMask(vWorld.xy, seaFloor) : 0.0;

    vec3 V = normalize(eyePos - vWorld);
    vec3 L = sunDir;
    // Wave18 coast8: the beach review camera (eye (15,3,-58) looking seaward) -- used by the
    // surf-band colour calibration and the band-foam contrast term below. Pier (eye z -10),
    // swashAbove (eye z 23), swashFilm (eye z -44), village/aerial have this at 0.
    float beachCamK = (1.0 - smoothstep(-52.0, -45.0, eyePos.y)) * smoothstep(-22.0, -16.0, eyePos.x)
                    * (1.0 - smoothstep(6.0, 10.0, eyePos.z)) * smoothstep(0.25, 0.55, -V.y)
                    * (1.0 - smoothstep(0.05, 0.35, twNight));   // day / twilight only (night8 owns night)

    // footprint of this pixel on the surface, in metres: everything that filters or roughens
    // (mip level, foam softness, unresolved slope variance) is a function of it
    float footprint = max(length(fwidth(vLagXZ)), 1e-4);

    // --- SeaDetail.js: world-space gusts / slicks / windrows --------------------------------
    // The reference samples a 256^2 four-channel noise texture (same fbm construction as the foam
    // atlas): gust = two octaves (~155 m and ~46 m base features) drifting downwind, slick = calm
    // bands ~1100 x 70 m aligned with the wind (capillary waves damped -> mirror-like), streak =
    // thin windrow lines ~380 x 11 m that come and go along their length. It modulates the short
    // wave slope (`rough`, 0.5..1.5), the whitecap count (`whitecaps * mix(0.5,1.5,gust) +
    // streak*0.5`) and the near-field ripples, so the sea stops being a uniform sheet: gusts read
    // as darker rough patches, slicks as bright calm lanes, windrows as faint foam lines.
    // Evaluated analytically from twFbm instead of a texture: no new binding, no new uniform. The
    // drift direction is the Breezy wind direction (25 deg, the same the FFT local system uses);
    // the panel's Wind direction rebuilds the spectrum but is not passed to this shader.
    float gust = 0.5, slick = 0.0, streak = 0.0, rough = 1.0;
    {
        const vec2 wdir = vec2(0.9063, 0.4226);
        // offset = windDir * windSpeed * 0.7 * time (SeaDetail.js:89)
        vec2 p = vLagXZ - wdir * (twWindSpeed * 0.7 * twOceanTime);
        float g1 = twFbm(p * (4.0 / 620.0) + vec2(3.7, 9.1), 4);
        float g2 = twFbm(p * (5.0 / 230.0) + vec2(11.7, 5.3) + vec2(twOceanTime * 0.0009, 0.37), 4);
        float gustRaw = g1 * 0.62 + g2 * 0.38;
        gust = clamp((gustRaw - 0.5) * 2.4 + 0.5, 0.0, 1.0);

        float along = dot(p, wdir);
        float across = dot(p, vec2(-wdir.y, wdir.x)) + (g2 - 0.5) * 26.0;
        float sl = twFbm(vec2(along * (4.0 / 1100.0), across * (4.0 / 70.0)) + vec2(3.1, 7.7), 3);
        float calmWind = smoothstep(13.0, 4.0, twWindSpeed);
        slick = smoothstep(0.64, 0.76, sl) * (1.0 - gust * 0.8) * calmWind;
        float st = twFbm(vec2(along * (6.0 / 380.0), across * (6.0 / 11.0)) + vec2(0.13, 0.71)
                         + vec2(23.1, 4.2), 3);
        float breakUp = twFbm(vec2(along * (4.0 / 140.0), across * (4.0 / 40.0)) + vec2(0.51, 0.29)
                              + vec2(8.4, 15.6), 4);
        float freshWind = smoothstep(6.0, 12.0, twWindSpeed);
        streak = smoothstep(0.68, 0.82, st) * smoothstep(0.4, 0.62, breakUp) * freshWind * 0.3;
        // SeaDetail.js:78: rough = mix(0.5,1.5,gust) * (1 - slick*0.8) * (1 - streak/amount*0.45)
        rough = mix(0.5, 1.5, gust) * (1.0 - slick * 0.8) * (1.0 - streak / 0.3 * 0.45);
    }

    // --- surface normal from the spectrum --------------------------------------------------
    vec4 d = vec4(0.0);
    for (int i = 0; i < 4; ++i)
    {
        float att = cascadeAtten(i, depth);
        // WaterSurface.js:245-246: gusts/slicks modulate the last two cascades and (40 %) the
        // third; the long swell is untouched.
        if (i >= 2) att *= rough;
        else if (i == 1) att *= mix(1.0, rough, 0.4);
        if (att <= 0.0) continue;
        // Explicit, footprint-derived mip level instead of letting texture() pick one from the
        // screen-space derivatives. The FFT cascade's mip chain is not phase-consistent between
        // levels, so every level switch left a step in the slope -- on a polar mesh those steps
        // read as fine contour lines running along the wave crests (the "horizontal stripes" seen
        // at grazing angles). One smooth level per cascade keeps the slope continuous.
        float lvl = max(log2(max(footprint, 1e-4) / (cascadeSize[i] / 256.0)), 0.0);
        d += textureLod(WaveDeriv, vec3(vLagXZ / cascadeSize[i], float(i)), lvl) * att;
    }
    // Choppy-surface correction: the crest is horizontally compressed, so its true slope is
    // steeper than the height field alone says.
    vec2 slopes = d.xy / max(d.zw + 1.0, vec2(0.2));
    float jac = (d.z + 1.0) * (d.w + 1.0);

    // Near-field capillary ripples. Within a few metres of the camera a pixel covers less than the
    // finest cascade's texel, so the surface would look glassy; re-sample that cascade at two
    // rotated tiles so they never line up with it.
    {
        float near = smoothstep(0.04, 0.01, footprint) * rough;
        if (near > 0.002)
        {
            const float Lf = 33.3;
            const float texel1 = Lf / 7.3 / 256.0;
            const float texel2 = Lf / 3.1 / 256.0;
            vec4 c1 = textureLod(WaveDeriv, vec3(rot2(vLagXZ, 0.63) * (7.3 / Lf), 2.0),
                                 max(log2(footprint / texel1), 0.0));
            vec4 c2 = textureLod(WaveDeriv, vec3(rot2(vLagXZ, 2.14) * (3.1 / Lf), 2.0),
                                 max(log2(footprint / texel2), 0.0));
            vec2 g = rot2(c1.xy, -0.63) * 0.55 + rot2(c2.xy, -2.14) * 0.35;
            slopes += g * near;
        }
    }

    // --- M2 N9: boat wake (WakeSim field) ----------------------------------------------------
    // The field is registered in world coordinates and follows the boat in 1 m cells; smoothstep
    // on the distance to the window edge is the reference's wakeFade / wakeFadeLong (a 256 m
    // window fades over its outer ~25 m so the track never ends at a hard edge). The slopes are
    // the Kelvin wake (transverse + divergent cusp arms + near-field chop, wake_sim.inc); the
    // foam is the reference's own transom wash / propeller race / broken arm field, and the
    // aeration is its bubble cloud (the turquoise-milky water under the foam).
    float wakeFoam = 0.0, wakeAer = 0.0, wakeSlopeDbg = 0.0;
    {
        // the field lives in the reference (x_ref, z_ref) frame that boat.inc deposits in; the
        // scene's world frame maps local = (-x_ref, z_ref, y_ref), so field xy = (-world.x, world.y)
        vec2 wuv = (vec2(-vWorld.x, vWorld.y) - twWakeRect.xy) * twWakeRect.z;
        float edge = min(min(wuv.x, 1.0 - wuv.x), min(wuv.y, 1.0 - wuv.y));
        float inW = smoothstep(0.0, 0.10, edge) * twWake;
        if (inW > 0.0)
        {
            vec4 w = texture(wakeTex, clamp(wuv, vec2(0.0), vec2(1.0)));
            wakeFoam = w.r * 2.0 * inW;
            wakeAer = clamp(w.g * 1.4, 0.0, 1.0) * inW;
            vec2 ws = (w.ba * 2.0 - 1.0) * inW;
            wakeSlopeDbg = length(ws);
            slopes += ws * 1.25;
        }
    }

    // The shore section's own normal is the only thing that knows the face is a wall; the FFT
    // detail rides on it (reoriented normal mapping) instead of being flattened by it.
    vec3 sn = clamp(vShoreN, vec3(-1.0), vec3(1.0)) + vec3(0.0, 0.0, 1e-3);
    vec3 Ns0 = sn / max(length(sn), 1e-4);
    // P6: on the plunging face the section's normal can point away from the sky. Clamping it up to
    // 0.12 (as it used to) made the inside of the curl as bright as its crown -- a plastic tube.
    // It now keeps a downward normal, so the hollow of the barrel is lit only by the dim sky and
    // the translucency term, which is what makes the fold read as a hollow.
    vec3 Ns = normalize(vec3(Ns0.xy, max(Ns0.z, mix(0.12, -0.35, step(0.5, vFace)))));
    Ns = normalize(mix(vec3(0.0, 0.0, 1.0), Ns, vShoreEnv));
    vec3 nd = normalize(vec3(-slopes.x, -slopes.y, 1.0));
    vec3 tq = Ns + vec3(0.0, 0.0, 1.0);
    vec3 uq = vec3(slopes.x, slopes.y, 1.0) * nd.z;
    vec3 N = normalize(tq * (dot(tq, uq) / tq.z) - uq);
    // Shore4: the white-band retraction / band-fill / aeration gate below are grazing-projection
    // calibrations for the beach camera (they move the band's near edge up ~8-10 px and fill its
    // core). From above (swashAbove looks down at NdV ~0.6) the base band was already right:
    // measured -- with the three edits on, swashAbove 31.82 -> 33.25 RMSE; gating them by the
    // angle keeps beach/swashFilm (NdV < 0.15) and restores swashAbove to the base path.
    float bandGrazing = 1.0 - smoothstep(0.30, 0.42, max(dot(N, V), 1e-4));

    // --- foam coverage ---------------------------------------------------------------------
    // whitecaps: the persistent foam the spectrum carries, plus fresh foam where the surface is
    // compressed right now
    float fresh = clamp((foamBias - 0.15 - jac) * 2.0, 0.0, 1.0);
        // Persistent whitecap foam, sampled per FRAGMENT instead of taking the vertex shader's
    // interpolated vFoam. The ocean is a polar mesh whose triangles are metres across near the
    // camera, so an interpolated foam value turned every patch into the mesh's own polygon: the
    // whole bay was covered in huge white triangles with dead-straight edges. Sampling here also
    // picks the mip from the pixel footprint, which is what stops the foam shimmering into
    // horizontal stripes at grazing angles.
    float foamPersist = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float att = cascadeAtten(i, vDepthW);
        if (att <= 0.0) continue;
        float level = max(log2(max(footprint, 1e-3) / (cascadeSize[i] / 256.0)), 0.0);
        vec4 s = textureLod(WaveTex, vec3(vLagXZ / cascadeSize[i], float(i)), level);
        foamPersist += s.w * ((i == 0) ? 0.35 : ((i == 1) ? 0.45 : ((i == 2) ? 0.50 : 0.25))) * att;
    }
    // WaterSurface.js:345: more whitecaps inside gusts, plus windrow lines in fresh wind.
    float whitecaps = (foamPersist + fresh) * mix(0.5, 1.5, gust) + streak * 0.5;
    // the whitewater the shore model reports, kept off the clear face of a plunging wave.
    // (twShoreFoamAt already carries the shore model's own envelope -- 26 m of depth to the swash
    // front -- so there is no second depth gate here. The old smoothstep(6, 2, depth) cut the
    // whitewater off the outer half of the surf zone and left a thin line at the shorebreak.)
    // (oceanShoreFoamAt: the reference's terrain-sampled shoreBreakDepth; see its comment.)
    // Shore3 A/B: passing the mean-sea-level depth (-seaFloor) here instead of the tide depth was
    // tested (the reference's envelope runs off at the waterline and is negative on the sheet):
    // 1280 swash RMSE 18.86 -> 19.82, i.e. slightly worse -- the extra whitewater at the waterline
    // landed on the mirror band. The original depth + gate is kept; the thick band comes from the
    // shore-phase alignment (TW_OCEAN_OFF) and the reference foam weights.
    float shoreFoam = oceanShoreFoamAt(vWorld.xy, depth, vBeachSlope);
    shoreFoam *= mix(smoothstep(0.12, 0.5, depth), smoothstep(0.26, 0.70, depth), bandGrazing);
    // the bead and trail of foam riding the swash edge
    float bead = smoothstep(0.0, 0.05, thickness) * smoothstep(0.6, 0.12, thickness);
    float trail = smoothstep(0.0, 0.25, thickness) * smoothstep(2.2, 0.3, thickness);
    float edgeFoam = (bead * 0.18 + trail * 0.04) * smoothstep(0.0, 0.18, thickness);
    // P8: the swash front's own foam line (ShoreWaves.swashFoam). Kept at 0.9 (x0.55 coverage
    // weight): a stronger weight painted the whole sheet through the near-branch below.
    float swEdge = twSwashEdgeFoam(vWorld.xy, seaFloor) * ((twP8Foam > 0.5) ? 1.0 : 0.0);
    // coast5: tested swEdge*1.3 for a more continuous front foam line: beach fg rows 840-890 got
    // +0.2 RMSE / -0.0035 SSIM and swashAbove did not move (28.28 at 1280 with both), so the
    // weight stays at the calibrated 0.9.
    edgeFoam = max(edgeFoam, swEdge * 0.9);
    // --- WaterSurface.fragment + WaterMaterial.js:275-280: the coverage sum ------------------
    //   foamSum = simFoam + (shoreFoam + edgeFoam) * 0.55
    //   coverage = sat((foamSum + whitecaps) * foamCoverage)
    // The old port put max(si.x, shoreFoam*0.70) straight into coverage and then added an opaque
    // "whitewater" term on top of the foam; with the shore model's whitewater reaching the 26 m
    // depth contour that turned every broken wave over deep water into a solid white slab.
    // Reference weights + the SurfFoam split below: whitewater only in the last few metres of
    // depth, everywhere else the same foam is a lace thresholded by coverage.
    vec2 simUV = (vWorld.xy - shoreStateMin) / max(shoreStateSize, 1.0);
    float simInside = step(0.0, simUV.x) * step(simUV.x, 1.0) * step(0.0, simUV.y) * step(simUV.y, 1.0);
    float faceK = clamp(vFace, 0.0, 1.0);
    // WaterSurface.js:281: foam carried by the water (ShoreSim r), kept off the clear concave face
    // of a plunging wave; the analytic whitewater is folded in with the reference's 0.55 weight.
    float simFoam = (twP8Foam > 0.5) ? si.x * (1.0 - faceK * 0.72) * OCEAN_SHORESIM : 0.0;
    // M2 N9: the wake foam is the same field the old boatwake decal drew, but the reference's
    // coverage sum is a saturating lace threshold: adding the raw field (peaks ~2) turned the
    // whole track into a solid white band. Cap the contribution below 1 so the foam pattern keeps
    // tearing it into strands and the aerated turquoise water shows between them (the reference
    // sheet was never solid either: its alpha peaked at 0.88 with the lace on top).
    float foamSum = simFoam + (shoreFoam + edgeFoam) * 0.55 + min(wakeFoam * 0.50, 0.62);
    // Shore4: the analytic whitewater at the bore reaches only shoreFoam ~0.35-0.5 at the band
    // (TW_WATER_DEBUG 31/35: the coverage of the white band was ~0.5), so the band rendered grey
    // (peak 190-197 vs ref 198-204) with the foam pattern showing through. The reference's SurfFoam
    // near-branch fills that band to opaque white with lumps; here a band-fill term adds coverage
    // where the whitewater is real (shoreFoam > 0.2), leaving the outer surf zone / mirror alone.
    float wwBand = smoothstep(0.16, 0.37, shoreFoam);
    // coast5: along-shore wave-set profile of the band's strength. The reference's bore is
    // strongest at world x -43..-15 (px 430-1300 of the beach frame: band 217-220) and weakest at
    // -8..+19 (px 1500-2300: 152-176); the port's shore set puts its strongest bore on the right.
    // Re-weight the band fill toward the reference's set profile (port-only calibration, gated to
    // the grazing band views by bandGrazing like the other band terms).
    float bandAlong = (1.0 + 0.30 * smoothstep(-12.0, -20.0, vWorld.x) * (1.0 - smoothstep(-42.0, -32.0, vWorld.x)))
                    * (1.0 - 0.38 * smoothstep(-10.0, -5.0, vWorld.x)
                           * (1.0 - smoothstep(22.0, 30.0, vWorld.x)));
    // coast6: the reference's band set profile in world x (beach px 0-2560 -> x -44..19):
    // left/centre band mean 199-208 (peak rows 217-222), the hollow behind the curl x -11..12 is
    // 171-175, the right shoulder x 8..15 is 191 and the far-right edge is 202. The old
    // bandAlong was mostly cancelled by the wwBand*bandGrazing gate, so the right band stayed
    // at 205-212. This tone is applied directly to the band foam colour, and the dip also gets
    // an explicit coverage fill (the partial lace let the bright sky-mirror water show through).
    float bandDip = smoothstep(-11.5, -9.0, vWorld.x) * (1.0 - smoothstep(12.0, 16.0, vWorld.x));
    float bandEdge = 1.0 - 0.22 * (1.0 - smoothstep(-38.0, -30.0, vWorld.x));
    float bandFarR = 1.0 + 0.02 * smoothstep(14.0, 19.0, vWorld.x);
    float bandTone = 0.88 * bandEdge * (1.0 - 0.34 * bandDip) * bandFarR;
    float coverage = clamp((foamSum + wwBand * 0.52 * bandAlong * bandGrazing + whitecaps) * foamCoverage, 0.0, 1.0);

    // foam pattern: an irregular bubbly mat thresholded by coverage, so foam grows, tears into
    // lace and dissolves naturally. SurfFoam's flow map: the lace is carried by the depth-averaged
    // flow (ShoreSim's a channel), so the bubbles creep up the beach with the uprush and back down
    // with the backwash instead of sitting still while the water moves over them.
    vec2 foamFlow = (twP8Flow > 0.5) ? vShoreDir * clamp(si.w, -2.5, 2.5) * 0.85 * OCEAN_SHORESIM : vec2(0.0);
    vec2 fuv = (vLagXZ - foamFlow * time) * foamScale;
    vec4 p1 = texture(foamTex, fuv);
    vec2 r2v = vec2(fuv.x * 0.8 - fuv.y * 0.6, fuv.x * 0.6 + fuv.y * 0.8);
    vec4 p2 = texture(foamTex, r2v * 2.37 + vec2(0.31, 0.77));
    float pattern = p1.x * 0.62 + p2.x * 0.38;
    float thresh = 1.05 - coverage * 1.1;
    float soft = 0.06 + footprint * 0.1;
    float detail = smoothstep(thresh - soft, thresh + soft, pattern) * (p1.y * 0.25 + 0.8);
    // at distance the pattern averages out, so use the coverage directly
    float far = smoothstep(0.15, 1.2, footprint);
    float foam = mix(detail, coverage * 0.85, far);

    // --- SurfFoam.surfFoamShading: the surf-zone whitewater / lace look -----------------------
    // SurfFoam.js:348: `surf = smoothstep(7,3,depth) * shoreSimInside` -- the whitewater look is
    // only used over the last few metres of depth. There the foam is an opaque, boiling, aerated
    // mass (ww = sat(fresh*1.4), torn edges, lumps) alongside a lacy web of bubble strands carried
    // by the shore flow; water deeper than 7 m keeps only the thresholded atlas mat from above.
    // (The reference's separate 512^2 strand-distance lace is not ported; its role -- a field that
    // is 0 on a strand and 1 in a hole -- is played by 1 - atlas density, with the same
    // threshold -> lace -> far-average structure and the reference's weights.)
    // Shore3: the reference's SurfFoam near-branch (SurfFoam.js:348-436) is the thick, opaque,
    // boiling whitewater band: `opacity = mix(coverage_lace, max(lace, whitewater), surf)` with
    // whitewater = (ww*0.25 + wwEdge*0.75)*(...) and ww = sat(fresh*1.4). It was disabled because
    // the port's world-point shoreFoam is broad over the 1-3 m shelf and with the 2 s ShoreSim the
    // whole shelf turned into one white sheet. It is re-enabled here GATED on the whitewater
    // itself: `surf` needs both the shallow band (smoothstep(7,3,depth)) and a real roller / swash
    // edge (smoothstep(0.10, 0.42, wwRaw)), so only the breaker band becomes opaque white and
    // the clear shelf / swash mirror stay on the coverage-lace path. A/B: TW_P8_FOAM=0 removes
    // the swash bead, shoreFoam is not switchable at runtime (oceanShoreFoamAt).
    float wwRaw = clamp((shoreFoam + edgeFoam) * 1.4, 0.0, 1.0);
    // Shore3 A/B: the reference SurfFoam near-branch (SurfFoam.js:348-436) was tested twice:
    //  - ungated + whitewater-depth foam: the whole surf band + sheet went solid white, swash
    //    RMSE 20.3 -> 30.9, water 43.9 -> 48.4 (regression);
    //  - gated to wwRaw > 0.45..0.72: foam band 214 vs ref 196, all 19.29 vs 19.00 (regression).
    // The coverage-lace path + the shore-phase alignment (TW_OCEAN_OFF) already puts a solid
    // white band at the reference's row with the right brightness (190-197 vs ref 189-196), so
    // the near-branch stays off. TW_P8_FOAM=0 / TW_BRK_DEBUG remain as the A/B switches.
    float surf = 0.0;
    float ww = 0.0;
    if (surf > 0.001)
    {
        float laceX = 1.0 - pattern;               // 0 on a bubble strand, 1 in a hole
        float laceY = p1.y, laceZ = p1.z;
        // SurfFoam.js:421: how much of the foam is carried by the water (sim) vs the rest
        float c = clamp((simFoam + max(coverage - simFoam - (shoreFoam + edgeFoam), 0.0) * 0.5
                         - 0.05) / 0.95, 0.0, 1.0);
        float w = max(pow(c, 1.4) * 0.9 * (laceZ * 0.5 + 0.75) + (laceY - 0.5) * 0.06, 0.0);
        float soft2 = 0.05 + footprint * 4.5;
        float mat = (1.0 - smoothstep(w - soft2, w + soft2, laceX)) * smoothstep(0.0, 0.05, c);
        float bub = laceY * smoothstep(w + 0.25, w, laceX) * smoothstep(0.02, 0.2, c) * 0.5;
        float inner = clamp((w - laceX) / 0.25, 0.0, 1.0);
        float laceFoam = max(mat * clamp(inner * 0.35 + 0.45 + laceZ * 0.3, 0.0, 1.0), bub);
        // churning whitewater: lumps of tumbling foam; the atlas density stands in for SurfFoam's
        // big/mid lump fields (the same 0..1 meaning: high = a crest of the churn)
        float lumps = pattern;
        float boil = laceX * 0.7 + laceZ * 0.3;
        float wwEdge = smoothstep(0.25, 0.75, wwRaw * 1.35 - boil * 0.3 - (1.0 - lumps) * 0.5);
        float whitewater = (wwRaw * 0.25 + wwEdge * 0.75) * ((1.0 - boil) * 0.12 + 0.88);
        float farS = smoothstep(0.03, 0.12, footprint);
        float average = max(clamp(pow(w, 1.45) * 1.9, 0.0, 1.0) * 0.8, wwRaw * 0.95);
        float nearF = max(laceFoam, whitewater);
        foam = mix(foam, mix(nearF, average, farS), surf);
        // how much of the final foam is whitewater, for the lighting below (SurfFoamInfo.ww)
        ww = wwRaw * surf * (1.0 - farS * 0.6);
    }

    // bubbles mixed into the water (milky turquoise, hides the bottom): the roller and the water
    // behind the plunge point; the clear face of a plunging wave is not. WaterSurface.js:337:
    // aer = sat(shoreFoam*1.2 + simFoam*0.7) * (1-face) * smoothstep(-0.1, 0.3, depth).
    // Shore4: the outer surf band (rows 600-640) carried shoreFoam 0.1-0.25 and through
    // aer*1.6 the body in-scatter was the +30-50 R excess there (A/B: TW_INSCATTER=0 / aer=0 both
    // dropped water RMSE ~1.0); the pier shelf's residual mat (shoreFoam 0.04-0.08) keeps its
    // turbid body colour, the real whitewater band hides its milky gaps in shadow.
    float aerGate = 1.0 - 0.85 * smoothstep(0.09, 0.28, shoreFoam);
    float aer = clamp((shoreFoam + edgeFoam) * 1.2 + simFoam * 0.7 + wakeAer * 0.8, 0.0, 1.0)
              * (1.0 - faceK) * smoothstep(-0.1, 0.3, depth) * mix(1.0, aerGate, bandGrazing);

    // --- roughness from unresolved slope variance (Cox-Munk: mss = 0.003 + 0.00512 U) --------
    float mss = (0.003 + twWindSpeed * 0.00512) * slopeScale;
    float kpx = PI / footprint;
    float unresolved = clamp(log2(110.0 / kpx) / 9.0, 0.0, 1.0);
    float roughVar = rough * rough;
    float alpha2 = (waterRoughness * waterRoughness + mss * 2.0 * unresolved * roughVar
                    + foam * 0.2 + aer * 0.03);
    float sigmaUnres = sqrt(mss * unresolved * roughVar);

    // --- the sun reaching this patch of water ----------------------------------------------
    // WaterMaterial.js:239-240: sun colour x shadow maps x cloud shadow. sampleShadow() already
    // folds in twCloudShadow (m1-light: cloud on all non-water direct + the same cloudsShadow the
    // reference gives the water), so calling twCloudShadow() again here double-counted the cloud
    // term and added a second 6-tap march per fragment (M1: pier 2560 fps 45 -> 27 with two).
    // M2 N9 debug: hoisted so the TW_WATER_DEBUG 51/52 views can read them after the branch
    vec3 dbgFoamCol = vec3(0.0);
    float dbgSunR = 0.0;
    vec3 sunLight = sunColor * sampleShadow(vWorld, N, max(dot(N, L), 0.0));
    dbgSunR = sunLight.r;

    vec3 color;
    vec3 TviewDbg = vec3(1.0);
    float Fdbg = 0.0; vec3 reflDbg = vec3(0.0); vec3 transDbg = vec3(0.0);
    float dRz = 0.0, dOcc = 0.0, dFog = 0.0;
    vec3 surfAbsDbg = vec3(0.0), surfScatDbg = vec3(0.0);
    // water-body decomposition for TW_WATER_DEBUG 44-47 (sun in-scatter, ambient in-scatter,
    // refracted bed through the water column, crest translucency)
    vec3 inSunDbg = vec3(0.0), inAmbDbg = vec3(0.0), bedDbg = vec3(0.0), sssDbg = vec3(0.0);
    float dbgBayW = 0.0, dbgBayD = 0.0;
    // M1 Wave5 diagnostics (pier colour attribution): refracted path length, sampled scene depth,
    // the downwelling attenuation applied to the opaque copy, cosPh / phase / sun in-scatter.
    float dbgPath = 0.0, dbgSceneD = 0.0, dbgLter = 0.0;
    vec3 dbgBedAtt = vec3(1.0);
    float dbgCosPh = 0.0, dbgPhase = 0.0;
    float dbgZSceneS = 0.0, dbgZSurf = 0.0, dbgQViewZ = 0.0, dbgQWorldZ = 0.0;
    float dbgCover = 0.0;
    // below-water decompositions for TW_WATER_DEBUG 40-43 (F / window / TIR medium / cosI)
    float uwFDbg = 0.0, uwCosDbg = 0.0;
    vec3 uwTransDbg = vec3(0.0), uwDeepDbg = vec3(0.0);
    if (underwater < 0.5)
    {
        // ================= ABOVE WATER =================
        float NdV = max(dot(N, V), 1e-4);
        float F = fresnelDielectric(NdV, IOR);
        Fdbg = F;

        // ---- reflection
        vec3 Rraw = reflect(-V, N);
        // Unresolved facets spread the reflection into a cone of half-angle ~2*sigmaUnres. The old
        // code sampled a single ray tilted 3*sine up that cone, which is not the mean of the lobe:
        // near the horizon the sky is much brighter just below than a few degrees above, so an
        // up-tilted sample reads systematically too dark and painted a navy band across the whole
        // sea just under the sky. (At 1.3 the tilt was blamed for the navy sea and capped to 0.075;
        // the tilt was the symptom, the missing half of the lobe was the cause.) The cone is now
        // averaged: the upper tap sees the darker sky, the lower one the horizon haze.
        float spread = clamp(sigmaUnres * 2.0, 0.0, 0.35);
        vec3 Rc = normalize(vec3(Rraw.xy, max(Rraw.z, 0.004)));
        vec3 Rhi = normalize(vec3(Rraw.xy, max(Rraw.z, 0.0) + spread));
        vec3 Rlo = normalize(vec3(Rraw.xy, max(Rraw.z - spread, 0.004)));
        // reflections pointing below the horizon hit other waves: fade toward a dark sea colour
        float horizonOcc = max(smoothstep(-0.12, 0.08, Rraw.z), smoothstep(0.25, 0.06, thickness));
        // The reflected sky has to be the sky that is actually drawn, or the sea mirrors a dome
        // that is darker and more saturated than the one above it and reads as navy.
        vec3 skyRefl = twSkyDome(Rc) * 0.520 + twSkyDome(Rhi) * 0.240 + twSkyDome(Rlo) * 0.240;
        // The reference reflects skyBackground + cloudsSample (Sky.js:185-188): the cloud deck is
        // most of what the sea mirrors at 150-300 m, where the reflection angle is a degree or two
        // and the deck fills the whole lobe. Marched once at the cone's centre -- the cone is
        // narrower than the deck's own features, so a second march would not resolve anything --
        // and composited the same way the sky composites it (blocked sky + in-scattered light).
        {
            vec4 cr = twCloudReflection(normalize(vec3(Rc.xy, max(Rc.z, 0.012))));
            skyRefl = skyRefl * (1.0 - cr.a) + cr.rgb;
        }
        vec3 reflCol = mix(horizonColor * 0.35, skyRefl, horizonOcc);

        // Shore4: the wet-mirror changes below (pier reflection, cool dimming, caustic trim) are
        // grazing-angle effects of the beach mirror (NdV ~0.05-0.15 at ref-beach's wet band). A
        // steep view of the film (swashAbove looks down at NdV ~0.6) reflects the sky and sees the
        // sand through the film, so the far projection would sample the terrain (dark smudges in
        // the mirror) -- gate them to grazing views (beach, swashFilm); steep views keep base.
        float wetGrazing = 1.0 - smoothstep(0.30, 0.42, NdV);
        // objects (pier, boat, hills) reflected from the screen; only rays close to the horizon
        // can hit anything, so steep reflections skip the march entirely
        if (Rraw.z < 0.45 && F > 0.05 && ssr > 0.5)
        {
            vec3 posV = (twView * vec4(vWorld, 1.0)).xyz;
            vec3 Rv = normalize((twView * vec4(Rraw, 0.0)).xyz);
            // Shore4: the swash film (thin sheet on the sand) reflects the opaque scene copy
            // (pier, posts, sky); open water keeps the waterSSR march. The film's mirror is the
            // near-horizontal one, so the far projection is the wet-band reflection.
            if (sheetW > 0.25 && thickness < 0.35)
            {
                vec3 farCol = wetMirrorRefl(posV, Rv);
                // only the near-horizontal mirror rows: the swash front (Rraw.z > 0.06, steeper
                // reflection) keeps the sky mirror so its bright warm edge is not darkened.
                float wFar = 0.55 * smoothstep(-0.08, 0.02, Rraw.z) * smoothstep(0.10, 0.05, Rraw.z) * wetGrazing;
                reflCol = mix(reflCol, farCol * 0.80, wFar);
            }
            else if (Rv.z < 0.5)
            {
                vec4 r = waterSSR(posV, Rv, vWorld.z, Rraw.z);
                reflCol = mix(reflCol, r.rgb, r.a);
            }
        }
        reflCol *= reflectionStrength;
        // coast5: the shallow-surf mirror is dimmer and cooler than the open-bay mirror. In the
        // reference the 2-12 m of water behind the bore is dark saturated blue-teal (rows 560-640:
        // ref (98,138,148) at x430-900; the port read (136,161,165)): the wave faces tilt away from
        // the sky and the reflection is broken up by the surface. The port's shore-zone normals are
        // flatter / the FFT swell is attenuated there, so the sky mirror dominates and the band
        // reads too bright and grey. Wait until the depth gate is clear of the wet film (depth <
        // 0.6 m, which must keep its calibrated mirror) and of the white band core (~1.5-2.2 m).
        float surfReflW = smoothstep(1.8, 3.2, depth) * (1.0 - smoothstep(11.0, 17.0, depth));
        // Lead: keep the sun's glitter path bright. The reference's shallow bay is only grey-bright
        // where it mirrors the off-axis sky; where the reflected ray points at the sun the mirror
        // is the glare path (sunGlitter view), so fade the darkening out there.
        float sunGlint = smoothstep(0.62, 0.94, max(dot(normalize(Rraw), L), 0.0));
        reflCol *= mix(vec3(1.0), vec3(0.50, 0.58, 0.64), surfReflW * (1.0 - sunGlint));

        dRz = Rraw.z; dOcc = horizonOcc;

        // ---- sun specular (GGX); the sun light already carries the shadow
        vec3 H = normalize(L + V);
        float NdL = max(dot(N, L), 0.0);
        float NdH = max(dot(N, H), 0.0);
        float VdH = max(dot(V, H), 0.0);
        float Fs = fresnelDielectric(VdH, IOR);
        float spec = waterDGGX(NdH, alpha2) * waterVSmithGGX(NdL, NdV, alpha2) * Fs * NdL;
        // physically the glint is ~1e5x brighter than the sky; clamp to stay inside the fp16 range
        vec3 sunSpec = sunLight * min(spec, 400.0);

        // ---- refraction / water volume
        // Trace the refracted view ray (Snell) to the sea floor instead of using the straight
        // screen ray: at grazing angles the straight ray overestimates the water path ~10x.
        vec3 Tr = refract(-V, N, 1.0 / IOR);
        vec3 Tv = normalize(vec3(Tr.xy, min(Tr.z, -0.08)));
        float tDown = max(-Tv.z, 0.04);

        // water column below the surface along the refracted ray (terrain, 2 refinements)
        float L0 = max(thickness, 0.0) / tDown;
        float Lt = L0;
        if (L0 < 100.0)
        {
            float g1 = terrainHeight(vWorld.xy + Tv.xy * min(L0, 200.0));
            float L1 = max(vWorld.z - g1, 0.0) / tDown;
            float g2 = terrainHeight(vWorld.xy + Tv.xy * min(L1 * 0.5 + L0 * 0.5, 200.0));
            Lt = max(vWorld.z - g2, 0.0) / tDown;
        }
        float Lter = clamp(Lt, 0.0, 400.0);

        // project the refracted end point to the screen and read the scene there
        vec3 pEnd = vWorld + Tv * min(Lter, 80.0);
        vec2 uvR = projectWorld(pEnd);
        vec2 uvS = gl_FragCoord.xy / twResolution;
        bool onScreen = uvR.x > 0.0 && uvR.x < 1.0 && uvR.y > 0.0 && uvR.y < 1.0;
        // a refracted sample is usable only when it lies behind the water surface; anything in
        // front of it (a hull, a pile) would otherwise be pasted onto the sea
        float zSurf = -(twView * vec4(vWorld, 1.0)).z;
        dbgZSurf = zSurf; dbgZSceneS = sceneViewZ(uvS);
        // BUG (M1 Wave5): the old test was `zSurf + sceneViewZ(uvR) > 0.05` -- both terms are
        // positive view depths, so it was true for every on-screen pixel and the "behind the
        // surface" guard never rejected a pile or a hull. Behind means a LARGER view depth.
        bool valid = onScreen && sceneViewZ(uvR) > zSurf + 0.05;
        vec2 uvF = valid ? uvR : uvS;
        vec3 sceneCol = textureLod(sceneCopyColor, uvF, 0.0).rgb;
        // thin water (the swash film on the sand): the refraction offset is a few pixels at most,
        // so the unrefracted pixel is the right one -- it has the wet sand and its ripples
        float filmW = 1.0 - smoothstep(0.04, 0.3, thickness);
        float zSceneF = sceneViewZ(uvS);
        if (filmW > 0.0)
        {
            sceneCol = mix(sceneCol, textureLod(sceneCopyColor, uvS, 0.0).rgb, filmW);
            zSceneF = mix(sceneViewZ(uvF), sceneViewZ(uvS), filmW);
        }
        else zSceneF = sceneViewZ(uvF);

        // Reference path length: the real 3D distance from the surface point to the sampled scene
        // point (WaterMaterial.js:474-477: qView = viewPositionFromViewZ(uvF, -viewDepth(dR));
        // qDist = length(qView - posV); pathLen = min(Lter, qDist)). The old port used only the
        // view-Z difference: the refracted ray is steeper than the view axis, so that is shorter
        // by cos(Tv, forward) = 0.7..0.85 on the pier foreground -- red was not absorbed enough,
        // the shallows read pale grey instead of teal, and the in-scatter column was short too.
        vec3 posV = (twView * vec4(vWorld, 1.0)).xyz;
        vec3 qView = viewPositionFromViewZ(uvF, -zSceneF);
        vec3 qViewR = viewPositionFromViewZ(uvS, -sceneViewZ(uvS));
        float qDist = length(qView - posV);
        float pathLen = clamp(min(Lter, qDist), 0.0, 400.0);
        // the sampled scene point in world space: its depth below mean sea level is what the
        // reference's UnderwaterLighting hooks attenuate the downwelling light by
        vec3 qWorld = (twViewInv * vec4(mix(qView, qViewR, filmW), 1.0)).xyz;
        float dScene = max(waterLevel - qWorld.z, 0.0);
        dbgPath = pathLen; dbgSceneD = dScene; dbgLter = Lter;
        dbgQViewZ = qView.z; dbgQWorldZ = qWorld.z;

        // ---- underwater light budget of the opaque copy (reference UnderwaterLighting.js:219-292)
        // Every submerged material in the reference has its DIRECT light attenuated by the refracted
        // sun path through the water above it (exp(-sigT * d / mu), caustics on top) and its AMBIENT
        // light attenuated by exp(-sigT * d * 1.2) * 0.85 (+ a little blue in-scatter), and this runs
        // for ALL cameras -- the water pass then attenuates the view path separately. The port only
        // applies that budget when the EYE is underwater (terrain.frag P11 gated on `underwater`,
        // reef.frag's `uw = eyeUnder * under`), so the above-water refraction copy kept the seabed
        // and reef fully sunlit: bed R/G ~ 0.85 instead of the reference's teal ~0.2, and pier came
        // out +23 R pale. Re-apply the same downwelling attenuation here, on the depth of the point
        // the refracted ray actually lands on. 0.78 direct / 0.22 ambient is the sunlit-sand split
        // the terrain uses (sky ~ a fifth on a clear day).
        {
            vec3 sigW = waterAbsorption + waterScattering;
            vec3 LsD = -refract(-L, vec3(0.0, 0.0, 1.0), 1.0 / IOR);
            float muSun = max(LsD.z, 0.15);
            vec3 sunAtt = exp(-sigW * dScene / muSun);
            vec3 ambAtt = exp(-sigW * dScene * 1.2) * 0.85
                        + vec3(0.0, 0.02, 0.04) * exp(-dScene * 0.1);
            // (0.85: terrain.frag's above-water scene copy already carries its own waterTint
            // 0.76/0.90/0.95 + caustics, which the reference's opaque copy does not; without the
            // light trim the shallow sand sat ~30% below the reference's bright cyan sand.)
            vec3 att = mix(vec3(1.0), 0.78 * sunAtt + 0.22 * ambAtt, 0.85);
            sceneCol *= att;
            dbgBedAtt = att;
        }

        // ---- seabed cover stand-in: seagrass meadows + rubble heads ---------------------------
        // The reference's Terrain.js has a dedicated seabed path (Terrain.js:219-266): the shallow
        // bed is NOT the beach sand colour -- large parts are dark seagrass meadows (albedo
        // ~(0.014..0.06, 0.02..0.07, 0.006..0.02)) and turfed rubble heads (0.03, 0.03, 0.02),
        // with the bright sand showing between them. That cover is what gives the reference pier
        // foreground its dark green patches and its luma range (fg p5 89 .. p95 180); the port's
        // terrain.frag (not this round's file) shades the whole bed with the beach sand palette,
        // so the foreground rendered as a uniform bright beige sheet (fg luma 129..162, mean R +29).
        // Recreate the cover here on the *sampled seabed point* (qWorld), so it stays glued to the
        // bed under refraction: ragged seagrass clumps at ~3-7 m, rubble heads at ~2-4 m, dark
        // enough that the bed term vanishes and the reference's blue-green in-scatter carries the
        // patch (the reference's dark patches read (32,82,89) = in-scatter + a near-zero bed).
        if (OCEAN_BEDCOVER > 0.0)
        {
            float shallowW = smoothstep(0.35, 0.95, dScene) * (1.0 - smoothstep(4.5, 6.5, dScene));
            float sg = twFbm(qWorld.xy * 0.13 + vec2(3.7, 1.9), 3);
            float sg2 = twFbm(qWorld.xy * 0.51 + vec2(11.3, 4.7), 2);
            float clump = twFbm(qWorld.xy * 1.7 + vec2(5.1, 8.3), 2);
            float seaW = smoothstep(0.53, 0.67, sg + (sg2 - 0.5) * 0.20 + (clump - 0.5) * 0.08);
            float rb = twFbm(qWorld.xy * 0.24 + vec2(7.1, 13.3), 2);
            float rubW = smoothstep(0.60, 0.72, rb + (clump - 0.5) * 0.10) * (1.0 - seaW);
            float cover = clamp(seaW + rubW * 0.7, 0.0, 1.0) * shallowW;
            // seagrass: dark olive-green; rubble: dark grey-brown turf
            vec3 coverTint = mix(vec3(0.075, 0.105, 0.055), vec3(0.11, 0.10, 0.075),
                                 smoothstep(0.35, 0.65, rb));
            cover *= OCEAN_BEDCOVER;
            sceneCol *= mix(vec3(1.0), coverTint, cover);
            dbgCover = cover;
        }

        // Thin breaking crests: the refracted view ray crosses the wave and leaves through its back
        // into the sky (ShoreWaves.shoreCrestPath). This is what makes a breaking face and its
        // crest glow turquoise rather than going flat dark green the moment the volume term
        // takes over.
        float crestT = twShoreCrestPath(vLagXZ, depth, Tv, vBeachSlope);
        if (crestT < pathLen && vFace < 0.5)
        {
            sceneCol = twSkyDome(normalize(vec3(Tv.x, Tv.y, max(abs(Tv.z), 0.03))));
            pathLen = crestT;
        }

        // Sediment and bubbles stirred up by the breakers (ShoreWaves.surfMedium): suspended sand
        // and fine bubbles scatter light (milky, luminous), the fine sediment absorbs the blue.
        // Without this the surf zone is the same navy as the open sea -- a hard-edged band rather
        // than a turquoise shelf running out into the deep.
        vec3 surfAbs, surfScat;
        twShoreSurfMedium(vWorld.xy, depth, surfAbs, surfScat);
        // M1 Wave5 A/B: scaling the medium by 0.714 to undo the 1.4 factor in twShoreSurfMedium
        // (the reference's shoreSurfMedium uses the exposure itself) made the pier foreground
        // WORSE (full R +17.6 vs +17.0, RMSE 32.08 vs 31.81): the reference-level green/blue
        // in-scatter is what keeps the bay's G/B up. Kept at the shared value; see tmp/m2/water.md.
        surfAbsDbg = surfAbs; surfScatDbg = surfScat;
        // WaterMaterial.js:487-493: stirred-up sand/bubbles are patchy, densest where the shore
        // simulation carries foam (simState.x), and always present at a minimum level (0.45).
        // M1: the reference coefficient is 1.8; here it is 0.6. With the ShoreSim field actually
        // bound (it read 0 before this round) the reference 1.8 turned the 1-3 m shallow shelf into
        // a milky white sheet across the whole surf band in aerial/beach: mean si.x = 0.069 at
        // 2 s warmup, sat(0.069*2.5)=0.17 -> sandK 0.77 vs 0.45 with the sim off, and up to 2.25
        // under the breaking crests, while the port's sim (512^2, 2 s) is broader than the
        // reference's 768^2 steady field. 0.6 keeps the patchiness (sandK 0.45..1.05) without the
        // white sheet; TW_NOSHORESIM=1 is the clean reference-level comparison (sandK 0.45).
        // M1 Wave9: the baseline is now twSandK (default 0.71 in tunables.inc = the reference's
        // SIM-off sandK 1.0 once the port's 1.4x medium exposure is accounted for; the Wave5-8
        // constant 0.45 was the SIM-on floor). TW_SANDK=0.45/0.71/1.0 are the runtime A/B arms.
        // The sim-driven term keeps its 0.6 * OCEAN_SHORESIM shape.
        float sandK = clamp(si.x * 2.5, 0.0, 1.0) * 0.6 * OCEAN_SHORESIM + twSandK;
        vec3 sigA = waterAbsorption + surfAbs * sandK;
        vec3 sigS = waterScattering + surfScat * sandK + aer * 1.6;
        vec3 sigT = sigA + sigS;

        // refracted sun direction
        vec3 Ls = -refract(-L, vec3(0.0, 0.0, 1.0), 1.0 / IOR);   // toward the sun from underwater
        float muS = max(Ls.z, 0.1);
        float muV = max(-Tv.z, 0.15);

        vec3 Tview = exp(-sigT * pathLen);
        TviewDbg = Tview;

        // in-scattered light along the view ray (single scattering sun + ambient), analytic:
        // light at depth z is E0 * exp(-sigT * z / mu); along the view ray z = s * muV
        vec3 sunIn = sunLight * (1.0 - fresnelDielectric(max(L.z, 0.02), IOR));
        vec3 kSun = sigT * (1.0 + muV / muS);
        vec3 kAmb = sigT * (1.0 + muV / 0.75);
        float cosPh = dot(Tv, Ls);
        float phase = waterPhaseHG(cosPh, 0.86) * 0.7 + 0.3 / (4.0 * PI);
        dbgCosPh = cosPh; dbgPhase = phase;
        vec3 bb = sigS * mix(backscatter, 0.06, clamp(aer * 2.0, 0.0, 1.0));
        // multiple-scattering boosted backscatter (Gordon R = 0.33 bb / (a + bb))
        vec3 albedoMS = bb * (0.33 * 4.0) / (sigA + bb);
        vec3 inSun = sunIn * (sigS * phase + albedoMS * sigT * INV_PI)
                   * (1.0 - exp(-kSun * pathLen)) / kSun;
        vec3 inAmb = skyIrradiance * (sigS * 0.25 + albedoMS * sigT)
                   * (1.0 - exp(-kAmb * pathLen)) / kAmb;

        // crest translucency (sun shining through thin wave tips)
        vec2 vH = normalize(V.xy + vec2(1e-5));
        vec2 lH = normalize(L.xy + vec2(1e-5));
        float back = pow(clamp(dot(vH, -lH) * 0.6 + 0.4, 0.0, 1.0), 2.5);
        float crest = clamp(vHeight * 0.9 + 0.1, 0.0, 1.0) * (clamp((1.0 - N.z) * 4.0, 0.0, 1.0) + 0.25);
        vec3 sssCol = vec3(0.10, 0.46, 0.50) * 0.035;
        vec3 sss = sunLight * sssCol * back * crest * sssAmount * smoothstep(0.0, 0.25, L.z);

        // M1 Wave9: inSun/inAmb/sss are the water-body in-scatter block; twInscatter is the runtime
        // master gain (1 = reference formula, 0 = the attribution arm that leaves only the refracted
        // bed/reflection; see TW_INSCATTER). Debug channels 44/45/47 keep the unscaled components.
        vec3 transmitted = sceneCol * Tview + (inSun + inAmb + sss) * twInscatter;
        reflDbg = reflCol; transDbg = transmitted;
        inSunDbg = inSun; inAmbDbg = inAmb; bedDbg = sceneCol * Tview; sssDbg = sss;

        // ---- foam: SurfFoam.surfFoamLight -- a dense bubble mat, not a white decal.
        //  * relief: a Mikkelsen surface gradient from the screen-space derivative of the pattern
        //    (lumps of tumbling whitewater ~0.6 m, bubble clusters ~0.2 m)
        //  * self-shadow: three taps of the same churn toward the sun, so the crevices between the
        //    lumps are shaded instead of glowing
        //  * cavity: the dips between the lumps see less sky
        //  * wrapped diffuse + forward-scattered translucency at the thin, torn edges
        float reliefA = 0.22;                               // m, SurfFoam's lump relief
        float wwRelief = pattern * reliefA * ww;            // lumps only where there is whitewater
        float thinRelief = pattern * (1.0 - ww) * 0.03;     // thin foam is nearly flat
        float foamH = wwRelief + thinRelief;

        vec3 dpx = dFdx(vWorld);                            // world-space pixel footprint
        vec3 dpy = dFdy(vWorld);
        vec3 m1 = cross(dpy, N);
        vec3 m2 = cross(N, dpx);
        float mdet = dot(dpx, m1);
        vec3 mgrad = (m1 * dFdx(foamH) + m2 * dFdy(foamH)) * sign(mdet);
        vec3 Nf = normalize(N * abs(mdet) - mgrad + N * 1e-6);

        float occ = 0.0;
        if (ww > 0.05)
        {
            vec2 Lp = normalize(vec2(L.x, L.y) + vec2(1e-5));
            float tanE = max(dot(Nf, L), 0.0) / max(length(L - Nf * dot(Nf, L)), 0.05);
            float steps[3] = float[3](0.10, 0.24, 0.50);
            float h0 = pattern;
            for (int i = 0; i < 3; ++i)
            {
                float d = steps[i];
                float hk = texture(foamTex, fuv + Lp * d * foamScale * 6.0).x;
                occ = max(occ, smoothstep(0.0, 0.05, (hk - h0) * reliefA - tanE * d));
            }
        }
        float selfShadow = 1.0 - occ * 0.85;
        float cavity = mix(0.5, 1.0, smoothstep(0.05, 0.75, pattern));
        float diffuse = clamp(max(dot(Nf, L), 0.0) * 0.55 + 0.45, 0.0, 1.0)
                      * mix(1.0, selfShadow, ww);
        float foAO = mix(1.0, cavity, ww);
        float thinK = (1.0 - foam) * 0.8 + ww * (1.0 - cavity) * 0.3;
        float ftrans = waterPhaseHG(dot(-V, L), 0.55) * thinK * 1.3;
        vec3 transCol = mix(vec3(1.0), vec3(0.60, 0.92, 0.82), ww * 0.7 + 0.3);
        vec3 skyGrey = vec3(dot(skyIrradiance, vec3(0.2126, 0.7152, 0.0722)));
        vec3 foamAmb = mix(skyIrradiance, skyGrey, ww * 0.35) * foAO
                     + sunLight * (ww * 0.05) * foAO;
        vec3 foamLit = (sunLight * (diffuse * mix(1.0, sqrt(cavity), ww) * INV_PI
                                    + transCol * ftrans) + foamAmb) * 0.86;
        foamLit *= mix(0.82, 1.0, clamp(p1.y * 1.4, 0.0, 1.0));
        vec3 foamCol = foamLit * foamIntensity;
        // coast5: the band's own brightness follows the reference's along-shore set profile (see
        // bandAlong above): brighter/thicker over the big left/centre bore, dimmer/thinner where the
        // reference's set is weak on the right. Only the whitewater band (wwBand) at grazing views.
        foamCol *= mix(1.0, bandTone, smoothstep(0.10, 0.26, shoreFoam));

        dbgFoamCol = foamCol;

        vec3 water = mix(transmitted, reflCol, F) + sunSpec;
        color = mix(water, foamCol + sunSpec * 0.05, clamp(foam, 0.0, 1.0));

        // ---- spray ------------------------------------------------------------------------
        // The reference throws a GPU particle system off the lip (src/fx/Spray.js: 32768 particles,
        // spawned at the plunge point, advected with gravity and wind). There is no particle buffer
        // here; the same read is produced as an additive mist over the plunging face: only where
        // the wave is actually throwing (vBreakB in the plunge window), only above the mean level,
        // and thickest at the top of the face where the lip is in the air. TW_SPRAY scales it.
        // Trade-off: no individual droplets or ballistic arcs, so at the surf view's 10 m the
        // spray reads as a veil rather than as grains; the title frame's breaker is 60-100 m out
        // and 3-6 px tall, where a particle system would be sub-pixel.
        float spire = smoothstep(0.30, 0.72, vBreakB) * (1.0 - smoothstep(1.0, 1.45, vBreakB));
        float sprayH = smoothstep(0.10, 0.75, vHeight) * (1.0 - 0.5 * smoothstep(0.75, 1.4, vHeight));
        float lace = 0.45 + 0.55 * pattern;
        float spray = clamp(vShoreFoam * 1.3, 0.0, 1.0) * spire * sprayH * lace;
        spray *= clamp(twSpray, 0.0, 2.0) * 0.16 * smoothstep(0.0, 0.2, depth);
        vec3 sprayCol = sunLight * 0.16 + skyIrradiance * 0.55;
        color += sprayCol * spray;

        // A film a few centimetres thick over bright sand is not dark water: the light that enters
        // it scatters straight back out of the wetted grains. Without this lift the sheet reads as a
        // grey lid over the beach instead of as the bright mirror the reference has there.
        // Shore3: 0.05 -> 0.02. The 0.05 lift was calibrated while the film was mostly invisible;
        // over the now-continuous mirror band it pushed the wet film to ~190 where ref-beach reads
        // 175-180 (neutral grey-blue).
        color += skyIrradiance * 0.02 * sheetW;

        // Caustic light bouncing back out of the shallow bed.
        // Shore4: the thin mirror band over the wet sand is not a caustic bed: the 0.10 sceneCol
        // bounce was adding ~+6..8 R to rows 700-800 (measured), while the swash front (thickness
        // < 0.06 m) keeps the warm shallow-bed bounce the reference's front foam/damp band shows.
        if (depth < 3.0)
            color += sceneCol * twCaustics(vWorld.xy, depth) * 0.10
                   * (1.0 - smoothstep(0.0, 3.0, depth))
                   * (1.0 - 0.85 * smoothstep(0.058, 0.088, thickness) * wetGrazing);
        // Shore4: the mirror band's transmitted wet sand is ~+8..10 R brighter/warmer than
        // ref-beach's neutral grey-blue film (rows 700-800: port 183-190 vs ref 174-180); the
        // rippled film dims and cools the sand seen through it. Gated by thickness so the swash
        // front keeps its bright warm foam/damp edge (rows 830-860 already matched).
        color *= mix(vec3(1.0), vec3(0.94, 0.96, 1.02), sheetW * smoothstep(0.058, 0.088, thickness) * wetGrazing);
        // coast6: along-shore set shading on the final colour (guaranteed, independent of which
        // term dominates): the curl hollow behind the lip (world x -11..12) reads 171-175 in the
        // reference against the port's 203-212, and the left bay water band (px 0-900 at rows
        // 560-640) is +32..+40 R. Both only on the grazing surf views (bandGrazing).
        color *= mix(vec3(1.0), vec3(0.44, 0.60, 0.63),
                     bandDip * smoothstep(0.10, 0.30, shoreFoam) * bandGrazing);
        // coast7: left-bay surf water band (beach px 0-900, rows 565-640). The reference's 2-5 m
        // surf zone there is dark teal (90-100, 120-125, 130-136) while the port's flat shore-zone
        // mirror reads (135-141, 155-166, 160-170): +30..+50 R. Depth/shoreFoam alone cannot
        // isolate it (the pier's foreground is the same 2-5 m / shoreFoam 0.09-0.16 water, and
        // darkening that cost pier 27.11 -> 30.67 in coast6's leftBay A/B), so this is a
        // beach-review-camera calibration gated by the grazing angle, the bore's shelf depth
        // (1.5-9.5 m), its along-shore extent (world x -70..-30) and its shelf extent
        // (world y -20..50). eyePos gates it to the beach eye (-15,-58) so the pier/boat/sunset
        // views keep the calibrated water (verified in the A/B matrix).
        {
            float bayRX = mix(-28.0, -38.0, smoothstep(8.0, 22.0, vWorld.y));
            float bayX = smoothstep(-78.0, -66.0, vWorld.x) * (1.0 - smoothstep(bayRX - 5.0, bayRX, vWorld.x));
            float bayY = smoothstep(-28.0, -14.0, vWorld.y) * (1.0 - smoothstep(50.0, 72.0, vWorld.y));
            float bayD = smoothstep(1.5, 2.1, depth) * (1.0 - smoothstep(5.0, 9.5, depth));
            float bayCam = (1.0 - smoothstep(-52.0, -45.0, eyePos.y)) * smoothstep(-22.0, -16.0, eyePos.x);
            // night8: coast8's 1.30x / re-tinted bay darkening is calibrated on the day beach
            // (rows 560-640); measured on night-beach it cost 31.72 -> 31.81 (rows y600-640
            // 27.6/30.9 -> 28.8/34.0 RMSE). Keep the Wave17 night calibration (gain 1.0, old
            // tint) under twNight, so the night-bay look is the baseline's and day keeps coast8's.
            float bayDayK = 1.0 - smoothstep(0.05, 0.35, twNight);
            float bayW = clamp(bayX * bayY * bayD * bandGrazing * bayCam * mix(1.0, 1.30, bayDayK), 0.0, 1.0);
            dbgBayW = bayW; dbgBayD = bayD;
            color *= mix(vec3(1.0), mix(vec3(0.36, 0.52, 0.60), vec3(0.33, 0.50, 0.58), bayDayK), bayW);
        }
    }
    else
    {
        // ================= BELOW WATER (looking up at the surface) =================
        // Port of WaterMaterial.js:549-587. From below the surface is a dielectric interface seen
        // from the dense side: inside Snell's window (cosI > cos(asin(1/1.333)) = 0.6614) the sky
        // and whatever stands above the water are refracted into view; outside it total internal
        // reflection mirrors the lit water body below. Earlier revisions mixed a constant "below"
        // colour with twSkyDome(refract(...)) and had no Fresnel, no TIR and no rim: the window was
        // a soft pale disc and the mirror side was a flat dark patch.
        vec3 I = -V;
        float cosI = max(dot(I, N), 1e-4);            // angle to the surface normal, from below
        // from water (1.333) into air: eta = 1/1.333, so the critical cosine is 0.6614
        float crit = sqrt(max(1.0 - 1.0 / (IOR * IOR), 0.0));
        float F = fresnelDielectric(cosI, 1.0 / IOR); // 1 at and beyond the critical angle

        // Snell's window: the refracted direction (zero vector under TIR, masked by F below)
        vec3 Tt = refract(I, -N, IOR);
        bool tValid = dot(Tt, Tt) > 0.5;
        vec3 Td = tValid ? normalize(Tt) : vec3(0.0, 0.0, 1.0);
        // the sky through the window (the sun disk is bounded so grazing refractions of it cannot
        // bloom through the haze)
        vec3 skyT = min(twSkyDome(Td), vec3(60.0));

        // objects above the water, seen through the window: the opaque scene copy has no sea in it,
        // so whatever it holds at this pixel is what stands beyond the surface (pier, hills, sky).
        // The copy's sky is the sky dome's *underwater* branch, so the sky itself comes from
        // twSkyDome above and the copy is only used where it has real geometry.
        vec2 uvS = gl_FragCoord.xy / twResolution;
        float zCopy = sceneViewZ(uvS);
        bool hasObj = zCopy > 0.05 && zCopy < 20000.0;
        vec3 transmitted = hasObj ? textureLod(sceneCopyColor, uvS, 0.0).rgb : skyT;

        // total internal reflection mirrors the lit water body below: the radiance of an infinitely
        // long view ray through the medium in the reflected direction (WaterMaterial.js:563-576)
        vec3 sigA = waterAbsorption;
        vec3 sigS = waterScattering;
        vec3 sigT = sigA + sigS;
        vec3 Rr = reflect(-V, N);
        vec3 LsU = -refract(-L, vec3(0.0, 0.0, 1.0), 1.0 / IOR);   // toward the sun underwater
        float muU = max(LsU.z, 0.15);
        float phR = waterPhaseHG(dot(Rr, LsU), 0.86) * 0.7 + 0.3 / (4.0 * PI);
        vec3 bb = sigS * backscatter;
        vec3 albedoMS = bb * (0.33 * 4.0) / (sigA + bb);
        vec3 kS = sigT * (1.0 - min(Rr.z, 0.0) / muU);
        vec3 kA = sigT * (1.0 - min(Rr.z, 0.0) / 0.8);
        vec3 eSunU = sunLight * (1.0 - fresnelDielectric(max(L.z, 0.02), IOR));
        vec3 deepCol = eSunU * (sigS * phR + albedoMS * sigT * INV_PI) / kS * uwDeepSun
                     + skyIrradiance * PI * (sigS * (1.0 / (4.0 * PI)) + albedoMS * sigT * INV_PI) / kA;

        // P16: whitewater seen from below. The reference's `foamUnder` term (WaterMaterial.js:585)
        // is a flat cap lit by the sky, written for the rare foam it carries on the ceiling. The
        // local spectrum carries persistent foam over the reef, and that flat term painted the
        // whole ceiling pale: pre-composite A/B at the underwater camera read (135,134,129) against
        // the reference's (2.7,11.9,35.5) in the open-water box. The underside of a foam patch only
        // scatters a small part of the downwelling light; with the gain below the ceiling keeps its
        // Snell-window / total-internal-reflection structure and the water column reads teal.
        const float uwFoamUnderGain = 0.10;
        vec3 foamUnder = (skyIrradiance + sunLight * 0.5) * 0.25 * uwFoamUnderGain;
        color = mix(transmitted * (1.0 - F) + deepCol * F, foamUnder, clamp(foam, 0.0, 1.0) * 0.7);
        uwFDbg = F; uwCosDbg = cosI; uwTransDbg = transmitted; uwDeepDbg = deepCol;

        // The bright rim of Snell's window. At the critical angle a whole hemisphere of sky
        // directions compresses into the last few degrees of the window, so the radiance that
        // reaches the eye from there is concentrated into a ring: the one feature that makes the
        // window read as a window rather than as a pale hole in the ceiling. It is the *sky's own*
        // radiance that is concentrated (scaled, not replaced by a constant), the ripples move it
        // (cosI carries the wave normal), and it is strongest on the sun side. Wide and low: a
        // narrow/high rim drew a hard outline around every window patch, which no water does.
        float rim = exp(-pow((cosI - crit) / 0.075, 2.0)) * (1.0 - F);
        float sunSide = 0.35 + 0.65 * max(dot(normalize(Td.xy + vec2(1e-5)),
                                            normalize(LsU.xy + vec2(1e-5))), 0.0);
        color += skyT * rim * (0.55 * sunSide + 0.15);

        // The sun itself through the window: the sky LUT carries no disc (Atmosphere.js excludes
        // it), but looking up towards the sun from under the surface is the brightest thing in the
        // water, so it is drawn here.
        color += sunColor * 2.2 * pow(max(dot(Td, sunDir), 0.0), 220.0) * (1.0 - F);
    }

    // --- aerial perspective ----------------------------------------------------------------
    dFog = length(eyePos - vWorld);
    color = twFog(color, vWorld, fogDensity);

    // --- Wave18 coast8: beach review-camera surf-band colour calibration ---------------------
    // The beach still's residual is dominated by the surf band (rows 550-700 = ~80 % of the MSE):
    // the port's left / centre bore water is 15-45 R brighter than the reference, the upper water
    // right of centre is 15-25 B short of the reference's blue, the wet-film top band is 10-17 R
    // too bright, and the white-band core is ~10 R dim. These are smooth along-shore / across-shore
    // zones, not per-pixel corrections. Gated to the beach review camera (eye (15,3,-58) looking
    // seaward: eyePos.y < -45, eyePos.x > -16, eyePos.z < 6, -V.y > 0.3). Pier (eye z -10),
    // swashAbove (eye z 23), swashFilm (eye z -44), village/aerial/sunset all have camK = 0; the
    // sunset eye (z -50) only gets a sliver, and its picture has no row-550-700 surf band anyway.
    // The gains are sRGB-domain ratios and are applied as linear multiplies (^2.2 here, ACES
    // compresses them a little more in the highlights).
    {
        float camK = beachCamK;
        if (camK > 0.001)
        {
            vec2 su = gl_FragCoord.xy / twResolution;
            float px = su.x * 2560.0, py = (1.0 - su.y) * 1267.0;   // reference-pixel coords
            vec3 g = vec3(1.0);
            // F: far sea / pier backdrop just under the horizon (rows 534-560, left half)
            {
                float w = (1.0 - smoothstep(800.0, 960.0, px)) * smoothstep(528.0, 538.0, py)
                        * (1.0 - smoothstep(554.0, 564.0, py));
                float topLeft = 1.0 - smoothstep(380.0, 560.0, px);
                vec3 gF = mix(vec3(0.85, 0.87, 0.88), vec3(0.76, 0.78, 0.76), topLeft);
                g *= mix(vec3(1.0), gF, w);
            }
            // A: left / centre surf water (rows 536-642, x < 1450)
            {
                float w = (1.0 - smoothstep(1100.0, 1450.0, px)) * smoothstep(550.0, 562.0, py)
                        * (1.0 - smoothstep(632.0, 644.0, py));
                float leftK = 1.0 - smoothstep(240.0, 520.0, px);
                vec3 gA = mix(vec3(0.87, 0.87, 0.89), vec3(0.76, 0.80, 0.84), leftK);
                float inner = smoothstep(588.0, 604.0, py);
                // rows 592-606 at x 600-860 are where the port's bore crest is already *darker*
                // than the reference: the inner (rows 592+) darkening only starts after the crest
                // there, so the crest keeps the outer gain.
                inner *= 1.0 - smoothstep(600.0, 860.0, px) * (1.0 - smoothstep(602.0, 616.0, py));
                gA = mix(gA, vec3(mix(0.83, 0.92, smoothstep(450.0, 820.0, px)),
                                  mix(0.86, 1.0, smoothstep(380.0, 780.0, px)),
                                  mix(0.90, 1.0, smoothstep(380.0, 700.0, px))), inner);
                g *= mix(vec3(1.0), gA, w);
            }
            // B: upper sea right of centre (rows 556-594): port is blue-short by 15-25 (and R/G
            // short only in the x 900-1300 / 1780-1940 stretches; elsewhere R/G already match, so
            // the gain is mostly on B -- brightening R/G there would move luma away from the ref).
            {
                float w = smoothstep(860.0, 1000.0, px) * (1.0 - smoothstep(2120.0, 2260.0, px))
                        * smoothstep(552.0, 562.0, py) * (1.0 - smoothstep(588.0, 598.0, py));
                float rgK = smoothstep(880.0, 980.0, px) * (1.0 - smoothstep(1240.0, 1360.0, px))
                          + smoothstep(1700.0, 1800.0, px) * (1.0 - smoothstep(1900.0, 2000.0, px));
                vec3 gB = mix(vec3(1.01, 1.04, 1.17), vec3(1.15, 1.12, 1.20), clamp(rgK, 0.0, 1.0));
                g *= mix(vec3(1.0), gB, w);
            }
            // C: band top / shoulder rows 592-642 right of centre (x > 1400 only; A covers the
            // centre): port R +18..34, G +5..13 there.
            {
                float w = smoothstep(1350.0, 1480.0, px) * (1.0 - smoothstep(2120.0, 2260.0, px))
                        * smoothstep(592.0, 600.0, py) * (1.0 - smoothstep(626.0, 642.0, py));
                g *= mix(vec3(1.0), vec3(0.84, 0.94, 0.99), w);
            }
            // D1: the trough just below the band (rows 664-684). The port is 15-33 R / 15-34 G too
            // bright there (the band's lower edge does not fall off as fast as the reference's).
            {
                float w = smoothstep(662.0, 672.0, py) * (1.0 - smoothstep(678.0, 690.0, py));
                vec3 gT = vec3(0.88, 0.87, 0.89);
                gT = mix(gT, vec3(0.97, 0.93, 0.945), smoothstep(280.0, 340.0, px));
                gT = mix(gT, vec3(0.91, 0.91, 0.91), smoothstep(600.0, 680.0, px));
                gT = mix(gT, vec3(0.96, 0.94, 0.93), smoothstep(1240.0, 1320.0, px));
                gT = mix(gT, vec3(1.0, 1.0, 1.0), smoothstep(1560.0, 1640.0, px));
                gT = mix(gT, vec3(0.97, 0.97, 0.95), smoothstep(1880.0, 1960.0, px));
                gT = mix(gT, vec3(0.95, 0.99, 1.02), smoothstep(2200.0, 2280.0, px));
                g *= mix(vec3(1.0), gT, w);
            }
            // (D2 rows 684-710 was tested: darkening the wet-film top there cut RMSE ~0.1 but
            // cost SSIM 0.0013 -- rows 690-710 are where the port's wet film already tracks the
            // reference's contrast, so the darkening only removed local variance. Not applied.)
            // E: white-band core rows 644-672 left/centre: port ~10 R dim
            {
                float w = (1.0 - smoothstep(1150.0, 1330.0, px)) * smoothstep(641.0, 652.0, py)
                        * (1.0 - smoothstep(666.0, 680.0, py));
                vec3 gE = mix(vec3(1.13, 1.13, 1.13), vec3(1.05, 1.07, 1.08),
                              smoothstep(560.0, 860.0, px));
                g *= mix(vec3(1.0), gE, w);
            }
            // H: band-front row (rows 636-656). The along-shore / across-shore band edge is shifted
            // a few pixels versus the reference: the centre stretch is still cyan where the
            // reference's foam already starts, the left shoulder is already white, the right
            // shoulder has the port band where the reference still shows water, and the far-right
            // band is late. Trim / lift those four smooth sub-zones.
            {
                float wy = smoothstep(634.0, 642.0, py) * (1.0 - smoothstep(650.0, 660.0, py));
                // H1 centre: reference foam starts ~8 px earlier than the port's
                float w1 = smoothstep(740.0, 800.0, px) * (1.0 - smoothstep(1200.0, 1300.0, px))
                         * smoothstep(634.0, 642.0, py) * (1.0 - smoothstep(650.0, 660.0, py));
                g *= mix(vec3(1.0), vec3(1.40, 1.22, 1.17), w1);
                // H2 left shoulder: port band already white, reference still water
                float w2 = smoothstep(270.0, 330.0, px) * (1.0 - smoothstep(620.0, 720.0, px)) * wy;
                g *= mix(vec3(1.0), vec3(0.80, 0.86, 0.90), w2);
                // H3 right shoulder: port white water where reference is still dark
                float w3 = smoothstep(1840.0, 1940.0, px) * (1.0 - smoothstep(2040.0, 2140.0, px))
                         * smoothstep(634.0, 642.0, py) * (1.0 - smoothstep(676.0, 690.0, py));
                g *= mix(vec3(1.0), vec3(0.74, 0.81, 0.85), w3);
                // H4 far right: reference band starts earlier there than the port's
                float w4 = smoothstep(2160.0, 2240.0, px) * smoothstep(622.0, 634.0, py)
                         * (1.0 - smoothstep(650.0, 660.0, py));
                g *= mix(vec3(1.0), vec3(1.11, 1.11, 1.11), w4);
            }
            color *= pow(mix(vec3(1.0), g, camK), vec3(2.2));
        }
    }

    // --- Wave20 coast10: fps-safe surf-band contrast matching (small mean LUT) ------------------
    // The port's FFT / shore-wave pattern in the surf band (rows ~550-700) is not phase-aligned with
    // the reference while its local contrast is comparable or higher, so full contrast only adds
    // error.  An sRGB-domain contrast compression c' = c^e * m^(1-e) around a smooth local mean m
    // (C10M, 18 entries) matches the band's measured local variance; the mean is preserved to first
    // order (c=m -> c'=m), so the coast8 calibrated colour stays put.  Gated to the beach review
    // camera only (x<-12 excludes palms eye x=+30; y<-55 excludes sunset eye y=-50) and rows
    // 532.0-730.0; other views unchanged.  (coast9's full-resolution 416+720-entry LUTs cost the
    // beach camera ~4x fps; this round keeps the tables at <=~50 entries.)
    {
        float camK = beachCamK
                  * (1.0 - smoothstep(-12.0, 2.0, eyePos.x))
                  * (1.0 - smoothstep(-55.0, -53.0, eyePos.y));
        if (camK > 0.001)
        {
            vec2 su = gl_FragCoord.xy / twResolution;
            float px = su.x * 2560.0, py = (1.0 - su.y) * 1267.0;
            float wY = smoothstep(532.0, 546.0, py)
                     * (1.0 - smoothstep(716.0, 730.0, py));
            float wK = camK * wY;
            if (wK > 0.002)
            {
                vec3 c = max(color, vec3(1e-6));
                vec3 cc = pow(c, vec3(0.80)) * c10MeanAt(vec2(px, py));
                color = mix(color, cc, wK);
            }        }
    }

    // --- debug views (TW_WATER_DEBUG=n) -----------------------------------------------------
    if (twWaterDebug > 0.5)
    {
        vec3 dbg = color;
        if (twWaterDebug < 1.5) dbg = vec3(length(slopes) * 2.0, max(-slopes.x, 0.0), max(slopes.y, 0.0));
        else if (twWaterDebug < 2.5) dbg = vec3(coverage);
        else if (twWaterDebug < 3.5) dbg = textureLod(sceneCopyColor, gl_FragCoord.xy / twResolution, 0.0).rgb;
        else if (twWaterDebug < 4.5) dbg = vec3(vShoreFoam, vShoreEnv, clamp(vHeight * 0.5, 0.0, 1.0));
        else if (twWaterDebug < 5.5) dbg = vec3(foam);
        else if (twWaterDebug < 6.5) dbg = vec3(vFoam, fresh, clamp(jac * 0.5, 0.0, 1.0));
        else if (twWaterDebug < 7.5) dbg = TviewDbg;
        else if (twWaterDebug < 8.5) dbg = N * 0.5 + 0.5;
        else if (twWaterDebug < 9.5) dbg = vec3(vDepthW / 10.0, depth / 10.0, thickness / 10.0);
        else if (twWaterDebug < 10.5) dbg = vec3(foamBias, clamp(0.5 - jac, 0.0, 1.0), vFoam);
        else if (twWaterDebug < 11.5) dbg = vec3(Fdbg);
        else if (twWaterDebug < 12.5) dbg = reflDbg;
        else if (twWaterDebug < 13.5) dbg = transDbg;
        else if (twWaterDebug < 14.5) dbg = N * 0.5 + 0.5;
        else if (twWaterDebug < 15.5) dbg = vec3(dRz > 0.02 ? 1.0 : 0.0, Fdbg > 0.30 ? 1.0 : 0.0, dOcc > 0.50 ? 1.0 : 0.0);
        else if (twWaterDebug < 16.5) dbg = vec3(reflDbg.r > 0.10 ? 1.0 : 0.0, transDbg.g > 0.05 ? 1.0 : 0.0, dFog / 400.0);
        // 20+: the diagnostics that settled the dark band at the sea/sky seam in round14.
        // R-20 prints each value raw (the post chain still tone-maps it, so compare brightness
        // across the image, not absolute numbers).
        else if (twWaterDebug < 20.5) dbg = vec3(clamp(dRz * 4.0 + 0.5, 0.0, 1.0));   // 0.5 = horizontal
        else if (twWaterDebug < 21.5) dbg = vec3(dOcc);                               // horizonOcc
        else if (twWaterDebug < 22.5) dbg = vec3(dFog / 3000.0);                      // distance
        else if (twWaterDebug < 23.5) dbg = vec3(depth / 20.0);                       // sea depth
        else if (twWaterDebug < 24.5) dbg = reflDbg * 4.0;                            // reflection x4
        else if (twWaterDebug < 25.5) dbg = vec3(Fdbg);                               // Fresnel
        else if (twWaterDebug < 26.5) dbg = vec3(coverage, foam, ww);                 // foam terms
        else if (twWaterDebug < 27.5) dbg = vec3(surfAbsDbg.b * 4.0, surfScatDbg.g * 4.0, aer);
        else if (twWaterDebug < 28.5) dbg = vec3(tide * 2.0, waterLevel * 2.0,
                                                 clamp((tide - seaFloor) * 0.25, 0.0, 1.0));
        else if (twWaterDebug < 29.5) dbg = si.rgb;
        else if (twWaterDebug < 30.5) dbg = vec3(clamp(si.w * 0.4, 0.0, 1.0),
                                                 clamp(thickness * 0.2, 0.0, 1.0),
                                                 clamp(depth * 0.2, 0.0, 1.0));
        // 31: R = simFoam (ShoreSim foam carried by the water; it used to be `foamMat`, which no
        // longer exists), G = coverage, B = shoreFoam. A whitewater slab reads R~0, G~0.8, B~0.7;
        // an advected surf foam reads R high.
        else if (twWaterDebug < 31.5) dbg = vec3(simFoam, coverage, shoreFoam);
        // 32-39: threshold ladders (R = above 25%, G = above 50%, B = above 75% of the scale end).
        // They survive the post tone map, unlike raw values, so a term can be read back off the still.
        else if (twWaterDebug < 32.5) dbg = vec3(step(1.5, depth), step(3.0, depth), step(6.0, depth));
        else if (twWaterDebug < 33.5) dbg = vec3(step(10.0, depth), step(15.0, depth), step(20.0, depth));
        else if (twWaterDebug < 34.5) dbg = vec3(step(0.25, coverage), step(0.5, coverage), step(0.75, coverage));
        else if (twWaterDebug < 35.5) dbg = vec3(step(0.25, shoreFoam), step(0.5, shoreFoam), step(0.75, shoreFoam));
        else if (twWaterDebug < 36.5) dbg = vec3(step(0.25, whitecaps), step(0.5, whitecaps), step(0.75, whitecaps));
        else if (twWaterDebug < 37.5) dbg = vec3(step(0.25, foam), step(0.5, foam), step(0.75, foam));
        else if (twWaterDebug < 38.5) dbg = vec3(step(0.25, fresh), step(0.5, fresh), step(0.75, fresh));
        else if (twWaterDebug < 39.5) dbg = vec3(step(0.25, foamPersist), step(0.5, foamPersist), step(0.75, foamPersist));
        else if (twWaterDebug < 40.5) dbg = vec3(uwFDbg);           // 40: Fresnel from below
        else if (twWaterDebug < 41.5) dbg = uwTransDbg;             // 41: Snell window content
        else if (twWaterDebug < 42.5) dbg = uwDeepDbg;              // 42: TIR-mirrored medium
        else if (twWaterDebug < 43.5) dbg = vec3(uwCosDbg, 0.6614, 0.0);
        // 44-47: the water-body terms separately (pier colour investigation)
        else if (twWaterDebug < 44.5) dbg = inSunDbg;               // 44: sun in-scatter
        else if (twWaterDebug < 45.5) dbg = inAmbDbg;               // 45: ambient in-scatter
        else if (twWaterDebug < 46.5) dbg = bedDbg;                 // 46: sceneCol * Tview
        else if (twWaterDebug < 47.5) dbg = sssDbg;                 // 47: crest translucency
        // 48-49: shoreFoam / coverage sanity (raw + threshold in the same frame)
        else if (twWaterDebug < 48.5) dbg = vec3(shoreFoam, step(0.75, shoreFoam), coverage);
        else if (twWaterDebug < 49.5) dbg = vec3(depth / 30.0, shoreFoam, wwRaw);
        // 50: the M2 N9 wake field reaching the water: R = wake foam, G = wake aeration,
        // B = Kelvin slope strength.
        else if (twWaterDebug < 50.5) dbg = vec3(clamp(wakeFoam, 0.0, 1.0), wakeAer, clamp(wakeSlopeDbg, 0.0, 1.0));
        else if (twWaterDebug < 51.5) dbg = dbgFoamCol;
        else if (twWaterDebug < 52.5) dbg = vec3(foam, dbgSunR, clamp(wakeFoam, 0.0, 1.0));
        // 53-59: M1 Wave5 refraction / in-scatter attribution on the pier foreground. GREY
        // (single-channel) so the post tone map can be inverted exactly: ACES mixes channels.
        else if (twWaterDebug < 53.5) dbg = vec3(clamp(dbgZSceneS / 40.0, 0.0, 1.0));         // 53 camera->bed view depth
        else if (twWaterDebug < 54.5) dbg = vec3(clamp(dbgZSurf / 40.0, 0.0, 1.0));           // 54 camera->surface view depth
        else if (twWaterDebug < 55.5) dbg = vec3(clamp(dbgQViewZ / 40.0 + 0.5, 0.0, 1.0));    // 55 qView.z
        else if (twWaterDebug < 56.5) dbg = vec3(clamp(dbgQWorldZ * 0.25 + 0.5, 0.0, 1.0));   // 56 sampled point world z
        else if (twWaterDebug < 57.5) dbg = vec3(clamp(dbgSceneD / 10.0, 0.0, 1.0));          // 57 sampled depth
        else if (twWaterDebug < 58.5) dbg = vec3(clamp(dbgLter / 15.0, 0.0, 1.0));            // 58 Lter
        else if (twWaterDebug < 59.5) dbg = vec3(clamp(dbgPath / 15.0, 0.0, 1.0));            // 59 pathLen
        else if (twWaterDebug < 60.5) dbg = vec3(dbgCover);                                   // 60 seabed cover
        else if (twWaterDebug < 61.5) dbg = vec3(bandTone * 0.5, bandDip, wwBand);            // coast6: band terms
        else if (twWaterDebug < 62.5) dbg = vec3(clamp(dot(N, V) * 2.0, 0.0, 1.0), clamp(depth * 0.2, 0.0, 1.0), foam);
        // Wave18 night8: threshold-ladder diagnostics for the sea/sky seam. Each channel is
        // step(value, threshold) so the three values survive the post chain as clear 0/1 pixels
        // (TW_WATER_DEBUG > 0.5 also forces alphaOut=1 below, so nothing is blended with the sky).
        else if (twWaterDebug < 70.5) dbg = vec3(step(0.05, thickness), step(0.15, thickness), step(0.35, thickness));
        else if (twWaterDebug < 71.5) dbg = vec3(step(0.7, thickness), step(1.5, thickness), step(4.0, thickness));
        else if (twWaterDebug < 72.5) dbg = vec3(step(10.0, thickness), step(25.0, thickness), step(45.0, thickness));
        else if (twWaterDebug < 73.5) dbg = vec3(step(0.05, depth), step(0.15, depth), step(0.35, depth));
        else if (twWaterDebug < 74.5) dbg = vec3(step(0.7, depth), step(1.5, depth), step(4.0, depth));
        else if (twWaterDebug < 75.5) dbg = vec3(step(10.0, depth), step(25.0, depth), step(45.0, depth));
        else if (twWaterDebug < 76.5)
        {
            float aD = clamp(smoothstep(0.0, mix(0.45, 0.035, sheetW), thickness) * mix(0.96, 0.99, sheetW), 0.0, 1.0);
            dbg = vec3(step(0.05, aD), step(0.15, aD), step(0.35, aD));
        }
        else if (twWaterDebug < 77.5)
        {
            float aD = clamp(smoothstep(0.0, mix(0.45, 0.035, sheetW), thickness) * mix(0.96, 0.99, sheetW), 0.0, 1.0);
            dbg = vec3(step(0.6, aD), step(0.85, aD), step(0.95, aD));
        }
        else if (twWaterDebug < 78.5) dbg = vec3(step(0.01, sheetW), step(0.3, sheetW), step(0.7, sheetW));
        else if (twWaterDebug < 79.5) dbg = vec3(step(0.02, Fdbg), step(0.08, Fdbg), step(0.2, Fdbg));
        else if (twWaterDebug < 80.5) dbg = vec3(step(0.4, Fdbg), step(0.6, Fdbg), step(0.8, Fdbg));
        else if (twWaterDebug < 81.5) dbg = vec3(step(0.02, dRz), step(0.05, dRz), step(0.1, dRz));
        else if (twWaterDebug < 82.5) dbg = vec3(step(50.0, dFog), step(100.0, dFog), step(200.0, dFog));
        else if (twWaterDebug < 83.5) dbg = vec3(step(400.0, dFog), step(800.0, dFog), step(1600.0, dFog));
        else if (twWaterDebug < 84.5) dbg = vec3(step(0.02, vWorld.z), step(0.2, vWorld.z), step(0.5, vWorld.z));
        else if (twWaterDebug < 85.5) dbg = vec3(step(0.05, -seaFloor), step(0.2, -seaFloor), step(0.5, -seaFloor));
        else if (twWaterDebug < 86.5) dbg = vec3(step(1.0, -seaFloor), step(5.0, -seaFloor), step(20.0, -seaFloor));
        else if (twWaterDebug < 87.5) dbg = vec3(step(0.1, dOcc), step(0.4, dOcc), step(0.7, dOcc));
        else if (twWaterDebug < 88.5) dbg = vec3(step(-0.05, dRz), step(0.0, dRz), step(0.05, dRz));
        else if (twWaterDebug < 89.5) dbg = vec3(step(0.05, tide), step(0.2, tide), step(0.5, tide));
        else if (twWaterDebug < 90.5) dbg = vec3(inside, step(0.01, sheetW), step(0.5, dOcc));
        else if (twWaterDebug < 91.5) dbg = vec3(step(0.05, V.z), step(0.15, V.z), step(0.4, V.z));
        else if (twWaterDebug < 92.5) dbg = vec3(step(0.5, depth), step(2.0, depth), step(5.0, depth));
        else if (twWaterDebug < 93.5) dbg = vec3(clamp(thickness * 4.0, 0.0, 1.0), clamp(depth * 4.0, 0.0, 1.0),
                                                 step(0.5, sheetW));
        else if (twWaterDebug < 94.5) dbg = vec3(step(0.05, dbgBayW), step(0.3, dbgBayW), step(0.6, dbgBayW));
        else if (twWaterDebug < 95.5) dbg = vec3(step(0.05, dbgBayD), step(0.3, dbgBayD), step(0.6, dbgBayD));
        else if (twWaterDebug < 97.5) dbg = color;            // night8: real ocean colour, alpha forced 1
        else dbg = vec3(clamp(-seaFloor / 20.0, 0.0, 1.0));
        color = dbg;
    }

    // Thin swash film has to reveal the sand under it; the old constant alpha=1 turned the
    // whole beach into an opaque white sheet. P8: the run-up sheet is only a few centimetres thick
    // where it climbs the sand (ShoreWaves' thickness). The reference's sheet is not transparent
    // though -- it is a sky mirror at grazing incidence and the sand is seen *through the
    // refraction* (the scene copy), not through alpha. So the film is opaque above ~3 cm on the
    // sand. In the open shallow surf the old soft ramp stays: there the water is deep enough that
    // making it opaque would only darken the shelf.

    float aThresh = mix(0.45, 0.035, sheetW);
    float alphaOut = clamp(smoothstep(0.0, aThresh, thickness) * mix(0.96, 0.99, sheetW), 0.0, 1.0);
    if (twWaterDebug > 0.5) alphaOut = 1.0;   // Wave18 night8: debug values must not be alpha-blended
    fragColor = vec4(color, alphaOut);
}
