#version 330

// ShoreSim (src/ocean/ShoreSim.js): the Eulerian state over the main beach that the water, the sand
// and the swash all read. One texel per 0.74 m, updated every frame with a semi-Lagrangian
// backtrace along the depth-averaged flow:
//
//   r = foam carried by the water (made by the bore roller, the plunge point, the swash front and the
//       spray falling back; advected with the real flow; thinned where the flow spreads it out)
//   g = sand wetness (1 while covered, dries over ~half a minute)
//   b = foam stranded on the sand when the water drains away (pops over a few seconds)
//   a = depth-averaged flow speed along the local wave direction (m/s): carries the foam pattern
//       (SurfFoam's flow map) and gives the divergence that thins the foam
//
// This is the reference's compute kernel as a fragment pass: the same formulas, evaluated per texel
// in a 512^2 FBO with the previous frame's texture as input. The terrain height comes from the same
// R32F height map the ocean displaces with, and the shore state (wave phase, whitewater, run-up,
// flow) from the shared GLSL library, so the simulation can never disagree with the surface.

uniform sampler2D HeightMap;
uniform vec2  mapCenter;
uniform float mapSize;

uniform sampler2D shoreSimPrev;     // the previous state (ping-pong)
uniform sampler2D shoreSimLace;     // the tileable foam pattern (R density, G bubbles, B mottle, A streaks)
uniform vec2  shoreSimMin;
uniform float shoreSimSize;
uniform float shoreSimRes;
uniform float twSimDt;
uniform float twSimDryTime;
uniform float twSimFoamLife;
uniform float twSimSurfFoamLife;
uniform float twSimResidueLife;
uniform float twSimFoamGen;

// P9: the breakers' crest field (breakers.inc uploads it, the lip ribbon reads the same texture).
// Rows 0-3 are crest slot 0, rows 4-7 slot 1:
//   (root.xyz, b) (back.xyz, H) (dir.xy, trough, wave id) (Hb, Wt, Xc, bore weight)
uniform sampler2D brkCrest;
uniform float brkNS;
uniform float brkAlong0;
uniform float brkAlong1;

out vec4 fragColor;

// Foam injected where the thrown lip lands (Breakers.js writes ShoreSim at the plunge point from
// its compute kernel). The crest finder stores the lip root and b; the lip is thrown Xi*q forward
// from the root and lands in the trough there, and the splash-up is a short, violent burst.
float breakersPlungeFoam(vec2 p, float along)
{
    float u = clamp((along - brkAlong0) / max(brkAlong1 - brkAlong0, 1e-3), 0.0, 1.0)
            * (brkNS - 1.0);
    int i0 = int(floor(u));
    int i1 = min(i0 + 1, int(brkNS) - 1);
    float fr = fract(u);
    float gen = 0.0;
    for (int s = 0; s < 2; ++s)
    {
        for (int j = 0; j < 2; ++j)
        {
            int st = (j == 0) ? i0 : i1;
            float w = (j == 0) ? (1.0 - fr) : fr;
            if (w < 1e-4) continue;
            vec4 c0 = texelFetch(brkCrest, ivec2(st, s * 4 + 0), 0);
            float b = c0.w;
            if (b < 0.55 || b > 1.30) continue;
            vec4 c2 = texelFetch(brkCrest, ivec2(st, s * 4 + 2), 0);
            float H = c0.z - c2.z;                       // root height above the trough
            float Xi = max(H * 0.8, 0.05);
            float q = clamp(b / 0.9, 0.0, 1.35);
            vec2 lp = c0.xy + c2.xy * (Xi * q);          // where the lip tip reaches the trough
            float d = length(p - lp);
            // landing burst, and a slower pulse while the collapsed curtain is still churning
            float impact = smoothstep(0.86, 0.93, b) * (1.0 - smoothstep(1.02, 1.22, b));
            float churn = smoothstep(1.02, 1.12, b) * (1.0 - smoothstep(1.18, 1.32, b));
            gen += w * (impact * smoothstep(2.4, 0.3, d) + churn * 0.35 * smoothstep(2.8, 0.6, d));
        }
    }
    return gen;
}

float simGround(vec2 xz)
{
    vec2 uv = clamp((xz - mapCenter) / mapSize + 0.5, vec2(0.002), vec2(0.998));
    return textureLod(HeightMap, uv, 0.0).r;
}

// local beach slope, metres of rise per metre of run (the shore model needs it to know how much
// deeper the water is under a crest that is still a wavelength offshore)
float simSlope(vec2 xz)
{
    const float e = 2.0;
    float hl = simGround(xz - vec2(e, 0.0)), hr = simGround(xz + vec2(e, 0.0));
    float hd = simGround(xz - vec2(0.0, e)), hu = simGround(xz + vec2(0.0, e));
    return length(vec2(hr - hl, hu - hd)) / (2.0 * e);
}

void main()
{
    vec2 uv = gl_FragCoord.xy / shoreSimRes;
    vec2 p = shoreSimMin + uv * shoreSimSize;
    float ground = simGround(p);
    // depth against the tide the swash rides on, exactly like the water shader's `depth`
    float depth = waterLevel - ground;
    float dt = max(twSimDt, 0.0);
    vec4 here = textureLod(shoreSimPrev, uv, 0.0);

    // far from the surf and swash zone nothing happens: just let everything decay
    if (depth > 7.0 || ground > 3.2)
    {
        float k = exp(-dt / 2.0);
        fragColor = vec4(here.x * k, here.y * exp(-dt / twSimDryTime), here.z * k, 0.0);
        return;
    }

    ShoreWorldS sw = twShoreWorldAt(p, depth, ground, simSlope(p));

    // The whitewater source at this fixed world point, with the reference's shoreBreakDepth:
    // the bed is sampled at the crest's rest position p + dir*(u*lam), not extrapolated from the
    // local slope. twShoreWorldAt's linear extrapolation clamped dB to 0.02 m over the steep
    // drop-off outside the bay, which made the bore term ~1 across tens of metres of deep water
    // and filled the shore simulation with a broad foam mat (the ocean's coverage then painted
    // it as white sheets in the surf zone and the bay). See ocean.frag oceanShoreFoamAt.
    float foamW = sw.foam;
    {
        vec2 dirW; float expW, alongW, sW, tShoreW;
        twShorePhase(p, dirW, expW, alongW, sW, tShoreW);
        float cW = sqrt(clamp(depth, 0.3, 25.0) * SHORE_G);
        float lamW = cW * max(twPeriod, 0.5);
        float mW = floor(sW + 0.5);
        float uW = sW - mW;
        float A0W = twShoreAmp(mW, alongW);
        float AnW = twShoreAmp(mW + sign(uW), alongW);
        float AW = mix(A0W, AnW, smoothstep(0.32, 0.5, abs(uW)) * 0.5);
        float dcW = max(-simGround(p + dirW * (uW * lamW)), 0.0);
        float dBW = clamp(mix(dcW, depth, smoothstep(0.3, 0.5, abs(uW))), 0.02, 30.0);
        ShoreBreak PW = twBreakParams(AW, dBW);
        foamW = twShoreWhitewater(-uW * lamW, lamW, PW);
    }

    // fraction of this texel covered by water: open water, or the swash sheet up to its leading
    // edge (soft over one texel, so no field stored here shows the texel grid)
    float cell = shoreSimSize / shoreSimRes;
    float cov = depth > 0.03 ? 1.0 : clamp((sw.runup - sw.inland) / cell + 0.5, 0.0, 1.0);
    vec2 vel = cov > 0.5 ? sw.flow : vec2(0.0);

    // semi-Lagrangian advection (backtrace)
    vec2 back = uv - vel * dt / shoreSimSize;
    vec4 prev = textureLod(shoreSimPrev, clamp(back, vec2(0.0), vec2(1.0)), 0.0);

    // foam: made where the bore roller / plunge point / swash front pass, torn into patches by the
    // mottling of the lace texture, then it decays (bubbles rising and popping) and drains into the
    // sand once the water has gone
    float mott = texture(shoreSimLace, p / 15.0).b;
    float patchK = smoothstep(0.25, 0.75, mott) * 0.8 + 0.35;
    float swashy = smoothstep(0.35, 0.05, depth);
    // dense foam collapses within a second or two (big bubbles burst first), the lace it leaves lingers
    float laceLife = mix(twSimSurfFoamLife, twSimFoamLife, swashy);
    float life = mix(0.7, mix(laceLife, 0.8, smoothstep(0.3, 0.8, prev.x)), cov);
    float gen = (foamW * 2.2 + sw.swashFoam * 1.4) * patchK * cov;
    // P9: the lip landing is its own foam source, so a breaking wave leaves foam where it actually
    // broke instead of only where the analytic whitewater formula puts it.
    if (depth > 0.02 && depth < 4.5 && cov > 0.0)
        gen += breakersPlungeFoam(p, sw.along) * 2.6 * patchK * cov;
    // the foam is diluted where the flow spreads it out (the uprush thinning as it climbs, the
    // backwash draining): d(foam)/dt = - foam * du/ds along the flow
    vec2 duv = sw.dir / shoreSimRes;
    float uAhead = textureLod(shoreSimPrev, uv + duv, 0.0).w;
    float uBehind = textureLod(shoreSimPrev, uv - duv, 0.0).w;
    float spreadRate = max((uAhead - uBehind) / (2.0 * cell), 0.0);
    float foam = min(prev.x * exp(-dt * (1.0 / max(life, 0.05) + spreadRate))
                     + gen * twSimFoamGen * dt, 1.0);

    // wetness: saturated while covered, then dries
    float wet = max(here.y * exp(-dt / twSimDryTime), cov);

    // residue: foam stranded on the sand when the water leaves (the draining film gathers its
    // bubbles into lines, so it concentrates); washed away by the next uprush
    float stranded = min(here.x * 2.4, 1.0) * (1.0 - cov);
    float residue = max(here.z * mix(exp(-dt / twSimResidueLife), 0.85, cov), stranded);

    fragColor = vec4(foam, wet, residue, dot(vel, sw.dir));
}
