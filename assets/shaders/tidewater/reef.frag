#version 330

// P12 / M2: reef / coral shading. The geometry is a bake of the reference Reef.js reef (own cull
// result, own instance transform + per-colony warp, surface albedo). This stage is the port of
// reference/src/world/reef/ReefMaterials.js: the 21 per-surface patterns (brain meanders, corallite
// cups, polyp bumps, pores, ridges, dead turf bases), the soft-fan alpha lattice, the bump normal,
// roughness / specular / translucency, the underwater light path (Beer-Lambert + caustics) and --
// new in M2 -- the above-water path so the bay reef can be seen from the beach / pier / aerial
// cameras through the water. The reference does all of this with a 64^3 noise volume; the same kind
// of tile is generated in reef.inc and fetched here (the port tile holds value noise with about the
// amplitude of the reference's gradient noise, see reefVol).
//
// Vertex data (reef.inc): vColor = baked linear albedo (c1/c2 tone + per-type base + baked AO),
// vData = (height fraction, occlusion, reference surface id, per-colony seed). `part` / `rnd` of
// the reference are not carried by the port bake; where the reference used them, t stands in.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;   // baked linear albedo (instance colours + surface tone + occlusion)
in vec4 vData;    // t (height fraction), occlusion, reference surface id, per-colony seed

uniform vec3 waterAbsorption;   // 1/m
uniform vec3 waterScattering;   // 1/m
uniform float reefSun;          // calibration: underwater direct term scale
uniform float reefAmb;          // calibration: underwater ambient term scale
uniform float reefAlbedo;       // calibration: palette scale
uniform float reefMeadow;       // M2 Wave9: 1 = back-reef dark meadow mats, 0 = TW_REEFMEADOW=0 fallback
uniform sampler3D reefNoiseTex; // 64^3 tileable 4-channel value noise (unit 31)

out vec4 fragColor;

// Reference: reefVol(p) = (texture - 0.5) * NOISE_SCALE (2.55). The reference tile is unit-gradient
// Perlin stored as v*0.55+0.5, i.e. roughly +-0.7 in the returned range; the port tile is value
// noise on a 0..1 lattice with the same 8 cells, whose raw (s-0.5) has about half that spread, so
// the scale here is ~1.5 instead of 2.55 to land on the same amplitude the reference thresholds
// (smoothstep(-0.3, 0.3, ..), abs(mn) < 0.12, ..) were written for.
vec4 reefVol(vec3 p) { return (texture(reefNoiseTex, p) - 0.5) * 1.5; }

float reefSat(float x) { return clamp(x, 0.0, 1.0); }

// reference reefPixel / reefFade: 1 -> 0 fade for patterns of the given spacing (m), from the
// screen-space footprint. (The old port used exp(-dist * 0.33), which switched every pattern off
// beyond ~6 m: the close brain corals came out as smooth blobs.)
float reefFade(float spacing, float px) { return 1.0 - smoothstep(0.25, 0.6, px / spacing); }

// cheap packed polyp / corallite bumps (0..1) with about `spacing` metres between them
float reefPolyps(vec3 p, float spacing)
{
    vec3 q = p * (3.14159265 / spacing);
    vec3 w = q + sin(q.yzx * 0.47) * 1.4 + sin(q.zxy * 0.29 + 1.7) * 1.1;
    return abs(sin(w.x) * sin(w.y) * sin(w.z));
}

vec3 reefHash3(vec3 p)
{
    return fract(sin(vec3(dot(p, vec3(127.1, 311.7, 74.7)),
                          dot(p, vec3(269.5, 183.3, 246.1)),
                          dot(p, vec3(113.5, 271.9, 124.6)))) * 43758.5453);
}

// Round features on a jittered 3D grid of `size` metres: distance from the cell's feature point
// (0 .. ~0.9) and a random value per cell. (Reference uses mx_cell_noise_float3; a hash of the cell
// gives the same distribution.)
vec2 reefCells(vec3 p, float size)
{
    vec3 q = p / size;
    float h = reefHash3(floor(q)).x;
    vec3 c = vec3(h, fract(h * 7.13), fract(h * 3.71)) * 0.3 + 0.35;
    return vec2(length(fract(q) - c), h);
}

// Mikkelsen's surface-gradient bump from a height field (reference bumpNormal). Evaluated at the
// top level in uniform control flow so the screen-space derivatives are well defined.
vec3 bumpNormal(vec3 P, vec3 N, float height)
{
    vec3 dpx = dFdx(P), dpy = dFdy(P);
    float dhdx = dFdx(height), dhdy = dFdy(height);
    vec3 r1 = cross(dpy, N), r2 = cross(N, dpx);
    float det = dot(dpx, r1);
    vec3 grad = (det < 0.0 ? -1.0 : 1.0) * (dhdx * r1 + dhdy * r2);
    return normalize(abs(det) * N - grad + N * 1e-6);
}

// srgb(hex) constants from ReefMaterials.js, linearised (the reference's `new Color(hex)`).
const vec3 TURF_A    = vec3(0.112, 0.084, 0.034);   // 0x5e5234
const vec3 TURF_B    = vec3(0.168, 0.107, 0.062);   // 0x725c46
const vec3 SEDIMENT  = vec3(0.392, 0.343, 0.245);   // 0xa89e88
const vec3 RUBB_A    = vec3(0.658, 0.604, 0.503);   // 0xd4ccbc
const vec3 RUBB_B    = vec3(0.485, 0.418, 0.314);   // 0xb9ad98
const vec3 SARG_BLAD = vec3(0.392, 0.194, 0.030);   // 0xa87a30
const vec3 GRASS_AGED= vec3(0.254, 0.201, 0.065);   // 0x8a7c48
const vec3 ENC_A     = vec3(0.360, 0.252, 0.080);   // 0xa89048-ish
const vec3 ENC_B     = vec3(0.268, 0.150, 0.068);   // 0x8a6a48
const vec3 ENC_C     = vec3(0.193, 0.174, 0.072);   // 0x7a7c4a

void main()
{
    vec3 Ng = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    float dist = length(eyePos - vWorld);
    float depth = max(waterLevel - vWorld.z, 0.0);

    vec3 albedo = vColor.rgb * reefAlbedo;
    float t = vData.x;
    float ao = vData.y;
    float stype = vData.z;
    float seed = vData.w;
    vec3 P = vWorld + seed * 17.0;

    // M2 Wave9: TW_REEFMEADOW=0 — hide the back-reef meadow layer (surface 21) without touching
    // the rest of the reef; the bay scatter / terrain / water stay exactly as before.
    if (stype > 20.5 && reefMeadow < 0.5) discard;

    // pixel footprint in metres (reference reefPixel: length(fwidth(view * P)) * 0.7; the view
    // rotation does not change fwidth(P), so fwidth(vWorld) is the same quantity)
    float px = length(fwidth(vWorld)) * 0.7;

    vec3 base = albedo;
    vec4 A = reefVol(P * 0.4);              // ~30 cm features (colony mottling)
    vec4 B = reefVol(P * 1.25 + 0.37);      // ~10 cm features
    float n1 = A.x, n2 = B.x;
    float upN = clamp(Ng.z, 0.0, 1.0);      // reference `up = sat(in.N.y)` in the z-up frame
    vec3 turf = mix(TURF_A, TURF_B, smoothstep(-0.3, 0.4, n2));

    float height = 0.0;     // per-surface relief (m), turned into the normal by bumpNormal()
    float rough = 0.8;
    float specK = 0.3;
    float thin = 0.0;       // light passing through thin tissue (blades / fronds / rods)

    // ---- 21 surfaces, in ReefMaterials.js SURFACE order --------------------------------------
    if (stype < 0.5)
    {
        // 0 rock: dead coral framework, algal turf, sediment on the tops, coralline crusts,
        // encrusting colonies and sponges, bio-eroded pits, rugged relief
        float fs = reefFade(0.04, px);
        float fg = reefFade(0.012, px);
        float speck = reefVol(P * 3.2 + 0.71).x * fs;
        vec4 gv = reefVol(P * 12.0 + 1.7);
        float grainF = (gv.x + gv.y * 0.5) * fg;
        float n3 = A.y, n4 = B.y;
        vec3 turfC = mix(TURF_A, TURF_B, smoothstep(-0.4, 0.4, n2 + speck * 0.6));
        vec3 c = mix(base, turfC, smoothstep(-0.3, 0.3, n1 + upN * 0.3) * 0.7);
        c = mix(c, SEDIMENT, smoothstep(0.82, 0.97, upN) * smoothstep(-0.1, 0.3, A.z) * 0.55);
        float cca = smoothstep(0.05, 0.3, n3 * 0.7 + n4 * 0.5) * (1.0 - upN * 0.5);
        c = mix(c, base * (0.88 + speck * 0.2 + grainF * 0.25), cca * 0.8);
        float col = smoothstep(0.18, 0.26, B.z + A.w * 0.25);
        vec3 colC = mix(mix(ENC_A, ENC_B, smoothstep(-0.3, 0.3, A.w)), ENC_C, smoothstep(0.2, 0.5, A.x));
        float colPol = reefPolyps(P, 0.006) * reefFade(0.006, px) * col;
        c = mix(c, colC * (0.8 + colPol * 0.35 + grainF * 0.2), col * 0.75);
        vec2 pc = reefCells(P, 0.03);
        float pitR = pc.y * 0.16 + 0.06;
        float pit = (1.0 - smoothstep(pitR, pitR + 0.08, pc.x)) * step(0.55, fract(pc.y * 5.3))
                  * smoothstep(0.0, 0.3, -A.w) * reefFade(0.045, px);
        float r3 = (1.0 - abs(n3)) * 2.0 - 1.0;
        float r4 = (1.0 - abs(n4)) * 2.0 - 1.0;
        float grain = speck * 1.4;
        float cav = smoothstep(-0.9, 0.2, r4 + grain * 0.4 + grainF * 0.3);
        c *= (0.88 + speck * 0.25 + grainF * 0.3) * (1.0 - pit * mix(0.35, 0.7, pc.y)) * mix(0.72, 1.0, cav);
        albedo = c;
        height = n1 * 0.04 + r3 * 0.016 + r4 * 0.008 + grain * 0.003 + grainF * 0.0018
               + col * 0.003 + colPol * 0.0008 - pit * 0.008;
        rough = 0.95;
    }
    else if (stype < 1.5)
    {
        // 1 star coral: packed corallite cups with raised walls, mottled colony tissue
        float fz = reefFade(0.006, px);
        vec2 cup = reefCells(P, 0.0055);
        float rim = smoothstep(0.3, 0.55, cup.x) * fz;
        float lump = B.z * reefFade(0.05, px);
        vec3 tone = base * (0.9 + lump * 0.15);
        albedo = mix(tone * 0.7, tone * 1.12, rim + (1.0 - fz) * 0.5);
        height = rim * 0.0018 + n2 * 0.004 + lump * 0.004 + n1 * 0.01;
        rough = 0.78;
    }
    else if (stype < 3.5)
    {
        // 2 brain / 3 brainWide: meandering valleys (zero set of warped noise); wide-valley species
        // have a pale groove along the ridge. This is the close-up hero surface of the under shot.
        float wide = (stype > 2.5) ? 1.0 : 0.0;
        float freq = mix(52.0, 28.0, wide) * mix(0.85, 1.15, fract(seed * 7.3));
        vec3 q = P * freq;
        vec3 wq = q + reefVol(q * (0.31 / 8.0) + seed).xyz * 0.9;
        float mn = reefVol(wq).x * 1.7;
        float aa = max(px * freq * 2.2, 1e-4);
        float width = mix(0.075, 0.12, wide);
        float ridge = mix(0.55, smoothstep(width - aa, width + aa, abs(mn)), reefFade(1.0 / freq, px));
        vec3 valley = base * 0.55;
        vec3 top = base * 1.15;
        float groove = smoothstep(0.3, 0.34, abs(mn)) * (1.0 - smoothstep(0.36, 0.4, abs(mn)))
                     * reefFade(0.5 / freq, px) * mix(0.7, 1.0, wide);
        albedo = mix(valley, top, ridge) * (1.0 - groove * 0.25);
        height = ridge * mix(0.0035, 0.006, wide) - groove * 0.001 + n1 * 0.006;
        rough = 0.7;
    }
    else if (stype < 4.5)
    {
        // 4 porites / mustard hill / starlet: fine pitted surface, knobby, mottled
        float pit = reefPolyps(P, 0.004) * reefFade(0.004, px);
        float knob = reefPolyps(P + 3.3, 0.025) * reefFade(0.025, px);
        albedo = base * (0.74 + pit * 0.22 + knob * 0.28);
        height = pit * 0.0008 + knob * 0.006 + n2 * 0.008 + B.z * 0.004;
        rough = 0.75;
    }
    else if (stype < 5.5)
    {
        // 5 acropora (elkhorn / staghorn): protruding corallites, rough bumpy tissue, pale tips
        float fz = reefFade(0.005, px);
        float bump = reefPolyps(P, 0.005) * fz;
        float rough2 = reefVol(P * 4.75).x * reefFade(0.04, px);
        float tip = smoothstep(0.6, 1.0, t);
        vec3 mott = base * mix(vec3(1.0), vec3(1.08, 0.96, 0.82), smoothstep(-0.3, 0.4, n2));
        albedo = mix(mott, base * 1.35, tip * 0.55) * (0.84 + bump * 0.2 + rough2 * 0.14);
        height = bump * 0.0016 + rough2 * 0.0025 + n2 * 0.002;
        rough = 0.8;
    }
    else if (stype < 6.5)
    {
        // 6 finger coral: fuzzy with extended polyps, blunt pale tips
        vec4 fzv = reefVol(P * 18.0);
        float fz = fzv.x * reefFade(0.008, px) + fzv.y * reefFade(0.03, px) * 0.6;
        float tip = smoothstep(0.5, 1.0, t);
        albedo = mix(base, base * 1.3, tip * 0.5) * (0.88 + fz * 0.25);
        height = fz * 0.002;
        rough = 0.95;
    }
    else if (stype < 7.5)
    {
        // 7 fire coral: smooth, finely porous, mottled mustard with white growing edges
        float edge = smoothstep(0.86, 1.0, t);
        float pore = reefPolyps(P, 0.003) * reefFade(0.003, px);
        albedo = mix(base, base * 1.45, edge * 0.6) * (0.92 + pore * 0.12);
        height = n2 * 0.004 + B.z * 0.002 + pore * 0.0004;
        rough = 0.6;
    }
    else if (stype < 8.5)
    {
        // 8 plate / wallPlate: concentric ridges on top, pale growing margin (t stands in for the
        // reference's radial `part`)
        float rad = length(P.xz);
        float ridges = sin(rad * 42.0 + n1 * 3.0) * reefFade(0.025, px) * mix(0.4, 1.0, t);
        float margin = smoothstep(0.85, 1.0, t);
        albedo = mix(base * mix(0.55, 1.0, t), base * 1.35, margin * 0.55) * (1.0 + ridges * 0.10);
        height = ridges * 0.0012;
        rough = 0.7;
        thin = 0.15;
    }
    else if (stype < 9.5)
    {
        // 9 pillar coral: long parallel ridges running down the column, fuzzy polyps
        float col = 0.5 + 0.5 * sin(atan(P.y, P.x) * 9.0 + seed * 3.0);
        float fz = reefVol(P * 18.0).x * reefFade(0.01, px);
        albedo = mix(base, base * 1.3, smoothstep(0.5, 1.0, t) * 0.45) * (0.88 + fz * 0.22);
        albedo *= 1.0 + (col - 0.5) * 0.20 * reefFade(0.05, px);
        height = fz * 0.002 + (col - 0.5) * 0.004;
        rough = 0.9;
    }
    else if (stype < 10.5)
    {
        // 10 gorgonian (sea rods / whips): fuzzy with polyps; tips a little paler
        float fz = reefVol(P * 27.0).x * reefFade(0.006, px);
        albedo = mix(base, base * 1.35, smoothstep(0.6, 1.0, t) * 0.5) * (0.85 + fz * 0.25);
        height = fz * 0.001;
        rough = 0.95;
        thin = 0.3;
    }
    else if (stype < 11.5)
    {
        // 11 sponge: pores and oscula, a dark inner cavity
        float fz = reefFade(0.008, px);
        vec2 pc = reefCells(P, 0.009);
        float pore = (1.0 - smoothstep(0.1, 0.25, pc.x)) * fz;
        albedo = base * (1.0 - pore * 0.45) * mix(1.0, 0.4, smoothstep(0.5, 0.9, t));
        height = -pore * 0.0015 + n2 * 0.004;
        rough = 0.92;
    }
    else if (stype < 12.5)
    {
        // 12 urchin: glossy black spines with faint bands, dark purple test
        albedo = base * (1.0 + (sin(t * 40.0) * 0.5 + 0.5) * 0.20);
        height = n2 * 0.003;
        rough = 0.35;
        specK = 1.0;
    }
    else if (stype < 13.5)
    {
        // 13 anemone: pale translucent tentacles with coloured tips
        albedo = mix(base, base * 1.35, smoothstep(0.6, 1.0, t) * 0.7);
        height = n2 * 0.003;
        rough = 0.6;
        specK = 0.6;
        thin = 0.35;
    }
    else if (stype < 14.5)
    {
        // 14 rubble: bleached fragments and turf-covered pieces
        vec3 bleached = mix(RUBB_A, RUBB_B, n2 * 0.5 + 0.5);
        albedo = mix(base * 0.9, bleached, 0.35 + 0.35 * smoothstep(-0.3, 0.4, n1));
        height = reefPolyps(P, 0.004) * 0.0008 * reefFade(0.004, px);
        rough = 0.9;
    }
    else if (stype < 15.5)
    {
        // 15 seagrass: dark bases, epiphyte-covered older tips
        float blade = 0.5 + 0.5 * sin((P.x * 0.6 + P.y) * 120.0);
        float fz = smoothstep(0.0, 0.4, t);
        albedo = base * mix(0.55, 1.0, fz);
        albedo = mix(albedo, GRASS_AGED, smoothstep(0.5, 1.0, t) * 0.45);
        albedo *= 1.0 + (blade - 0.5) * 0.18 * reefFade(0.02, px);
        height = (blade - 0.5) * 0.004;
        rough = 0.6;
        thin = 0.55;
    }
    else if (stype < 17.5)
    {
        // 16 fan / 17 plume: the lattice itself is built by the alpha test below; soft tissue lets
        // light through (reference SOFT_SURFACE) and is glossier
        float fz = reefVol(P * 12.0).z * reefFade(0.01, px);
        albedo *= 0.90 + fz * 0.22;
        height = fz * 0.002;
        rough = 0.85;
        specK = 0.2;
        thin = 0.45;
    }
    else if (stype < 18.5)
    {
        // 18 lettuce coral: thin brown blades with fine ridges up to a pale growing edge
        float r = reefFade(0.004, px);
        float ridges = sin((P.x + P.z) * 700.0 + n1 * 4.0) * r;
        float edgeK = smoothstep(0.82, 1.0, t);
        albedo = mix(base * (0.9 + ridges * 0.08), base * 1.4, edgeK * 0.55);
        height = ridges * 0.0007 + n2 * 0.002;
        rough = 0.7;
        thin = 0.3;
    }
    else if (stype < 19.5)
    {
        // 19 calcareous green algae (halimeda / penicillus): segments dusted with lime
        float lime = smoothstep(0.0, 0.6, n2 + t * 0.4) * 0.35;
        albedo = mix(base, base * 1.4, lime + smoothstep(0.5, 1.0, t) * 0.2) * mix(0.85, 1.05, fract(seed * 7.7));
        height = reefPolyps(P, 0.01) * 0.001 * reefFade(0.01, px);
        rough = 0.85;
        thin = 0.3;
    }
    else if (stype < 20.5)
    {
        // 20 sargassum: olive-golden fronds, darker wiry axes, amber gas bladders
        float tone = mix(0.8, 1.15, fract(seed * 5.3)) * mix(0.75, 1.05, t);
        vec3 c = base * tone;
        c = mix(c * 0.6, c, smoothstep(0.2, 0.6, t));
        c = mix(c, SARG_BLAD, smoothstep(0.8, 1.0, t) * 0.55);
        albedo = c * (0.9 + 0.2 * (n2 * 0.5 + 0.5));
        height = n2 * 0.004;
        rough = 0.55;
        specK = 0.45;
        thin = 0.55;
    }
    else
    {
        // 21 M2 Wave9 back-reef dark seagrass mat / dark turf patch head. The baked albedo is the
        // reference's own seagrass range (Terrain.js:240: 0.012..0.07 linear, dark olive) so the
        // water's downwelling budget (ocean.frag, applied to the refraction scene copy) leaves a
        // near-black green bed; the blade streaks and the epiphyte tips only modulate it within
        // that range (no pale growing margins, no bright turf).
        float blade = 0.5 + 0.5 * sin((P.x * 0.9 + P.y * 0.4) * 150.0 + n1 * 2.0);
        float fz = smoothstep(0.0, 0.45, t);
        albedo = base * mix(0.70, 1.10, fz) * (1.0 + (blade - 0.5) * 0.34 * reefFade(0.012, px));
        albedo = mix(albedo, vec3(0.020, 0.034, 0.015), smoothstep(0.55, 1.0, t) * 0.42);
        albedo *= 0.92 + 0.16 * (n2 * 0.5 + 0.5);
        height = (blade - 0.5) * 0.006;
        rough = 0.88;
        thin = 0.22;
    }

    // ---- dead turf base + pale growing margin of the encrusting colony types (reference) -----
    {
        float colonyK = (stype > 0.5 && stype < 9.5) ? 1.0 : 0.0;
        float edge = t + n2 * 0.03;
        float deadBase = (1.0 - smoothstep(0.0, 0.06, edge)) * colonyK;
        float margin = smoothstep(0.04, 0.07, edge) * (1.0 - smoothstep(0.07, 0.12, edge)) * colonyK;
        albedo = mix(albedo, turf, deadBase * 0.9) * (1.0 + margin * 0.25);
    }

    // ---- soft sea fans / plumes: alpha-tested lattice ----------------------------------------
    // The reference builds the lattice from the instance-local frame, which the bake does not
    // carry; a hierarchical dither + radial veins gives the same "net with holes" silhouette, and
    // fills in once the holes fall below a pixel (reefFade, like the reference's `resolve`).
    float softK = 0.0;   // 1 for the two alpha-tested surfaces (used for the normal/backlight below)
    if (stype > 15.5 && stype < 17.5)
    {
        softK = 1.0;
        float rf = reefFade(0.007, px);
        vec2 q = vWorld.xy + vec2(seed * 13.1, seed * 7.7);
        float h = fract(sin(dot(floor(q / 0.007), vec2(127.1, 311.7))) * 43758.5453);
        float keep = step(0.42, h);
        float vein = step(0.86, fract(atan(q.x, q.y) * 7.0 / 3.14159 + seed));
        if (t < 0.07) keep = 1.0;                 // solid stem
        if (mix(1.0, max(keep, vein), rf) < 0.5) discard;
    }

    // ---- bump normal (reference bumpNormal) ---------------------------------------------------
    vec3 N = Ng;
    if (softK < 0.5 && px < 0.06)
        N = bumpNormal(vWorld, Ng, height);

    // ---- lighting: the reference's UnderwaterLighting hooks + the above-water scene path ------
    // Above the surface: the reference's ordinary material lighting (sun * shadow + sky ambient +
    // ground bounce, cloud shadow on the direct term) -- the water surface then refracts this
    // scene-copy colour and applies absorption/tint on top. Under the surface (eye submerged): the
    // full hook -- Beer-Lambert along the refracted sun ray, caustics, depth-tinted ambient. The
    // reefSun / reefAmb calibration knobs only scale the underwater path (they reproduce the
    // reference's underwater light budget); above water the scene's own sun / sky are used.
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 ambient = twSkyAmbient(N);
    float under = smoothstep(0.0, 0.08, depth);
    float eyeUnder = (underwater > 0.5) ? 1.0 : 0.0;
    float uw = eyeUnder * under;

    // The cascade lookup (12 PCF taps) and the cloud march (16 density probes) are per-pixel and the
    // reef fills whole frames: under water they cost half the frame rate (43 -> 24 fps at 960x540
    // measured on the under view), and the reference water path does not use the dry shadow lookup
    // there. Only the above-water path casts/receives the sun shadow (pier / boat on the shallows)
    // and the cloud deck, and only at the distances where either can read; beyond that the water
    // surface's own shadowing/absorption dominates. `sh` stays 1 underwater, which is also what the
    // reefSun/reefAmb calibration was tuned against.
    float sh = 1.0;
    float cs = 1.0;
    if (uw < 0.5)
    {
        if (dist < 90.0) sh = sampleShadow(vWorld, Ng, ndl);
        if (dist < 70.0) cs = twCloudShadow(vWorld);
    }

    vec3 sigT = waterAbsorption + waterScattering;
    vec3 Ls = -refract(-sunDir, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
    float mu = max(Ls.z, 0.15);
    vec3 sunAtt = exp(-sigT * depth / mu);
    vec3 ambAtt = exp(-sigT * depth * 1.2) * 0.85 + vec3(0.0, 0.02, 0.04) * exp(-depth * 0.1);

    float fp = length(fwidth(vWorld.xy));
    float caus = twCausticsUnderwater(vWorld.xy, max(depth, 1e-3), fp, dist);

    float upK = 0.70 + 0.30 * clamp(N.z, 0.0, 1.0);
    // NOTE: sampleShadow() already folds the cloud deck into the direct term (m1-light), so the
    // direct sun is NOT multiplied by twCloudShadow again; the deck only attenuates the ground
    // bounce (reference GroundBounce.js:148), which is the one place `cs` is still used.
    vec3 sunL = sunColor;
    sunL *= mix(vec3(1.0), reefSun * sunAtt * caus, uw);
    vec3 ambL = ambient * upK * mix(vec3(1.0), reefAmb * ambAtt, uw);
    vec3 lit = ambL * mix(0.92, 1.0, sh) + sunL * ndl * TW_INV_PI * sh;
    // ground bounce (above water only; the reference's GroundBounce is a sand-to-object fill, and
    // the caller multiplies it by the surface albedo when `lit` is applied below)
    if (uw < 0.5) lit += twGroundBounce(N) * cs * 0.7;

    // rough specular (the reference roughness per surface: urchin 0.35 glossy .. rock 0.95 matte)
    vec3 H = normalize(sunDir + V);
    float NdH = max(dot(N, H), 0.0);
    lit += sunL * pow(NdH, mix(140.0, 12.0, rough)) * specK * 0.10 * sh;

    vec3 color = albedo * lit;
    // translucency: thin tissue lit from behind (reference s.translucency = albedo * thin * back)
    float back = reefSat(dot(-Ng, sunDir)) * 0.8 + 0.2;
    color += albedo * thin * back * sunL * 0.30;

    // M2 N1: local lights (pier lanterns above the shallows, the flashlight underwater; the path
    // attenuation inside twLocalLights keeps the red out of the deeper parts).
    color += twLocalLights(vWorld, N, V, albedo, rough);
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
