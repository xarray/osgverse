#version 330

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec4 vMask;      // x = sand splat, y = path, z = rock, w = rubble (from createTerrain)

uniform sampler2D sandAlbedo;
uniform sampler2D sandNormal;
uniform sampler2D sandMacro;
// P0-A: reference terrainDetailTex (world/terrain/DetailTextures.js), 512^2 RGBA heights:
// R rock plates, G soil/litter, B sand grains + pebbles, A smooth fbm. Sampled at the reference's
// scales and rotations -- there is no tile period in the sand layers any more (the old 4 m
// albedo/normal tile baked 44 ripples into the map and repeated visibly across the beach).
uniform sampler2D terrainDetail;
// P0-B: the reference foam pattern (ocean/FoamTexture.js: R rafts/holes, G bubbles, B mottle,
// A streaks) for the stranded foam lace on the sand, instead of the sand albedo's R/G channels.
uniform sampler2D terrainFoam;
// P20 (Wave7): per-pixel seabed cover (reference Terrain.js:219-266). R = seagrass meadow,
// G = rubble head, baked from the reference's TerrainData.js in reference coordinates
// (gen/tw_gen_terrain.h:506-572). twBedMaskMap.xy = origin/size, z = 1/size so
// uv = vec2(-xz.x, xz.y) * z - xy reproduces twTerrain::mask()'s bilinear texel centres
// (local x = -reference x; ORIGIN = -1024, SIZE = 2048).
uniform sampler2D twBedMask;
uniform vec4 twBedMaskMap;
uniform float twSeabed;          // TW_SEABED: 1 = per-pixel seabed (default), 0 = old vertex bed
uniform vec4 twWind;             // xy = wind direction (unit), z = strength
uniform float twTerrainDebug;    // 0 off; 1 = sim wetness / residue / swash bead
uniform float twWetDim;          // Wave 12: 1.0 by day, 0.45 from 18:00 (dim wet mirror/albedo at low sun)
// P11 water optics (shared with the ocean and the post pass, see applyCommonUniforms())
uniform vec3 waterAbsorption;    // 1/m
uniform vec3 waterScattering;    // 1/m

out vec4 fragColor;

float twTerrainLuma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
// 2D rotation, same convention as TerrainShading.js rot2( v, a )
vec2 twTerrainRot(vec2 v, float a)
{
    float c = cos(a), s = sin(a);
    return vec2(c * v.x - s * v.y, s * v.x + c * v.y);
}
// Mikkelsen surface-gradient bump (TerrainShading.js terrainPerturbNormal): perturb the world
// normal by a scalar height field. Tilt is limited, and the bump fades where the screen-space
// frame is degenerate or the facet disagrees with N, so CDLOD slivers do not light up as bright
// lines and a grazing facet does not swing into the tangent plane.
vec3 twTerrainPerturb(vec3 P, vec3 N, float hd, float scale)
{
    vec3 dpx = dFdx(P), dpy = dFdy(P);
    float dhdx = dFdx(hd) * scale, dhdy = dFdy(hd) * scale;
    vec3 r1 = cross(dpy, N), r2 = cross(N, dpx);
    float det = dot(dpx, r1);
    float ad = abs(det);
    vec3 grad = (r1 * dhdx + r2 * dhdy) * sign(det);
    float area = length(cross(dpx, dpy));
    float fr = area / max(length(dpx) * length(dpy), 1e-20);
    float facet = ad / max(area, 1e-20);
    float k = smoothstep(0.12, 0.35, fr) * smoothstep(0.3, 0.6, facet);
    vec3 g = grad * min(1.0, ad * 1.4 / max(length(grad), 1e-20)) * k;
    return normalize(N * max(ad, 1e-20) - g);
}

void main()
{
    vec3 Nv = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    float dist = length(eyePos - vWorld);
    float slope = 1.0 - clamp(Nv.z, 0.0, 1.0);
    vec2 xz = vWorld.xy;
    float h = vWorld.z;

    // High-frequency detail is faded out with distance; past a hundred metres it only aliases.
    float detail = exp(-dist * 0.014);
    // P11: under the surface the bed is seen at grazing angles through metres of water. Gated on
    // the eye being under water so the beach / surf views keep the sand they were calibrated with.
    if (underwater > 0.5) detail *= exp(-dist * 0.075);
    float macro = twFbm(xz * 0.035 + 4.2, 4);

    // --- P0-A: per-pixel sand, the reference's own layering (Terrain.js:169-626) --------------
    // The reference samples one tileable detail height map at five scales / rotations and builds
    // the sand from it: 0.63 m micro grain, 1.9 m pebbles + grain, 6.7 m drifts / trodden patches,
    // 47 m and 173 m macro colour bands. The old port multiplied a single 4 m tile (which baked
    // 44 nine-centimetre ripples plus grain into albedo + normal) into the 1.6 m vertex colour:
    // one visible period, no wrack band, no pebbles, no swash marks, and a wet band that was a
    // 20 % multiply instead of the reference's 0.58 darken + 1.15 saturation.
    float macroA = texture(terrainDetail, twTerrainRot(xz, 0.7) / 173.0).w;
    float macroB = texture(terrainDetail, twTerrainRot(xz, 2.1) / 47.0).w;
    float mcr = macroA * 0.6 + macroB * 0.4;
    vec4 dN = texture(terrainDetail, xz / 1.9);
    vec4 dM = texture(terrainDetail, twTerrainRot(xz, 1.3) / 6.7 + 0.21);
    vec4 dF = texture(terrainDetail, twTerrainRot(xz, 2.4) / 0.63 + 0.53);
    float grain = min(dN.z, 0.62);
    float grainF = min(dF.z, 0.62);

    float sandSplat = clamp(vMask.x, 0.0, 1.0);
    float pathSplat = clamp(vMask.y, 0.0, 1.0);
    float rockSplat = clamp(vMask.z, 0.0, 1.0);
    float rubSplat  = clamp(vMask.w, 0.0, 1.0);
    float underW = smoothstep(0.12, -0.6, h);   // seabed: 1 below the swash, 0 on land
    float landW = 1.0 - underW;

    // Three scales kept for the non-sand ground (sward / forest floor / rock): the sand material
    // below replaces them wherever the splat says sand.
    vec2 uvFine = xz * 0.25;
    vec2 uvMacro = xz * 0.03125;
    vec3 fine = texture(sandAlbedo, uvFine).rgb * (1.0 / 0.60);
    vec3 coarse = texture(sandMacro, uvMacro).rgb * (1.0 / 0.60);
    // A world-XY projection stretches on steep faces, so let rock keep its procedural colour.
    float flatness = smoothstep(0.55, 0.90, Nv.z);

    // The fourth component of the vertex colour is how much of this ground is covered by plants
    // (the ground-flora density and the stamped crown coverage, whichever is higher). Sand grain,
    // ripples and the sand normal belong to bare sand; on a sward or under a canopy they are what
    // turned the island's green hills into beige ones.
    float veg = clamp(vColor.a, 0.0, 1.0);

    // ------------------------------------------------------------------ the non-sand base
    vec3 base = vColor.rgb * (0.74 + 0.46 * macro);
    float patch = twFbm(xz * 0.52 + 17.3, 4);
    base *= 0.84 + 0.34 * patch;
    base *= mix(vec3(1.0), fine, detail * flatness * 0.80 * (1.0 - 0.90 * veg));
    base *= mix(vec3(1.0), coarse, 0.45 * flatness * (1.0 - 0.80 * veg));
    // A coarse clump noise in place of the sand grain, so the sward is not a flat wash of green.
    base *= 1.0 + (twFbm(xz * 0.35 + 61.7, 3) - 0.5) * 0.42 * veg;
    // Sub-texel grit that the 8 mm-per-texel map cannot resolve.
    base *= 1.0 + (twNoise(xz * 14.0 + 31.7) - 0.5) * 0.13 * detail;
    base *= 1.0 + (twNoise(xz * 38.0 + 71.3) - 0.5) * 0.08 * detail;

    // ------------------------------------------------------------- P0-A/B: the sand surface
    // Palette: dry coral sand, drifts of warmer / coarser sand, grain, trodden patches.
    // Constants are the reference's sRGB triplets converted to linear (srgb()):
    //   S(0.83,0.75,0.60) -> (0.656,0.523,0.319)   S(0.90,0.84,0.72) -> (0.787,0.674,0.477)
    //   S(0.84,0.72,0.55) -> (0.674,0.477,0.263)   S(0.24,0.18,0.11) -> (0.047,0.027,0.012)
    float dryK = smoothstep(0.8, 3.0, h);
    vec3 sandC = mix(vec3(0.656, 0.523, 0.319), vec3(0.787, 0.674, 0.477),
                     smoothstep(0.30, 0.72, mcr + dryK * 0.20));
    sandC = mix(sandC, vec3(0.674, 0.477, 0.263),
                smoothstep(0.55, 0.80, dM.w + (macroB - 0.5) * 0.6) * 0.45);
    sandC *= ((dM.w - 0.5) * 0.16 + 1.0) * ((dN.w - 0.5) * 0.10 + 1.0);
    sandC *= ((grain - 0.45) * 0.30 + 0.97) * ((grainF - 0.45) * 0.20 + 1.0);
    // disturbed / trodden patches: slightly darker, coarser sand (footfall, crabs, wind scour)
    float trod = smoothstep(0.52, 0.70, dN.y + (dM.y - 0.5) * 0.6) * dryK;
    sandC *= 1.0 - trod * 0.07;

    // The high-water band collects shell grit, coral bits and dried seaweed (wrack line): a dark
    // organic band at hw 1.15..2.1 m with pebbles/shells and wrack patches. On the beach camera
    // the foreground sits at h ~1.3-1.7 m, i.e. exactly on this band; the reference's foreground
    // is full of dark specks and debris there, the old port was an empty beige sheet.
    float hw = h + (dM.w - 0.5) * 0.5;
    float wrackBand = smoothstep(1.15, 1.40, hw) * smoothstep(2.1, 1.7, hw);
    float pebDensity = smoothstep(0.62, 0.85, macroB + dM.w * 0.3) * 0.20
                     + wrackBand * smoothstep(0.30, 0.60, dM.y);
    float pebW = smoothstep(0.66, 0.80, dN.z) * clamp(pebDensity, 0.0, 1.0)
               * smoothstep(0.60, 0.90, sandSplat) * landW
               * (1.0 - smoothstep(12.0, 35.0, dist));
    // shell grit / coral bits (pale), the odd pinkish fragment, dark stones
    vec3 pebCol = mix(mix(vec3(0.711, 0.638, 0.507), vec3(0.571, 0.367, 0.319),
                          smoothstep(0.45, 0.75, dM.x)),
                      vec3(0.1065, 0.0889, 0.0733), smoothstep(0.74, 0.82, dM.y));
    sandC = mix(sandC, pebCol, pebW * 0.75);
    float wrack = wrackBand * smoothstep(0.58, 0.72, dN.y) * smoothstep(0.40, 0.60, macroB);
    sandC = mix(sandC, vec3(0.0469, 0.0272, 0.0117), wrack * 0.80);

    // ---- swash: the wet band follows the running water level ---------------------------------
    // waterLevel moves up and down the beach every few seconds, so the tide line and the wet
    // sand it leaves behind move with it instead of sitting on the z = 0 contour.
    // P8: the shore simulation's wetness channel replaces the depth-keyed band where it exists.
    // It is saturated while the sheet covers the sand and dries over ~28 s (ShoreSim dryTime).
    vec4 si = twShoreStateAt(xz);
    float aboveWater = h - twSwashLevel(xz, h);
    float swashWet = 1.0 - smoothstep(-0.04, 0.30, aboveWater);
    // P0-A/wet: the shore sim's wetness channel is the reference's field (ShoreSim.js:237) and is
    // now actually bound (m1-ocean2's 21:18 uniform fix), so it reads ~1 up to the swash front.
    // This port runs the run-up at TW_SWASHGAIN 1.7x the reference, so the wet front sits higher
    // than the reference's on the same beach face: the reference's beach profile (rows 60-65% ~182
    // luma, 65-70% ~197, dry 201, i.e. the wet/dry hand-over at h ~0.7-0.8 m) is only reached if
    // si.y is faded out over h 0.50..0.74 m here. Keep the field itself untouched (the ocean reads
    // it too); terrain only caps its contribution above the damp band.
    float simWet = clamp(si.y, 0.0, 1.0) * (1.0 - smoothstep(0.50, 0.74, h));
    float wet = clamp(max(simWet * 1.05, swashWet), 0.0, 1.0) * landW;
    // The higher damp band: sand below the berm dries in mottled patches even when the swash has
    // not reached it (Terrain.js:555-558). dampMottle breaks the band into wet/dry fingers and
    // is what turns the hard line into a broad, uneven damp-to-dry transition.
    float dampMottle = smoothstep(0.30, 0.70, dM.w + (dN.y - 0.45) * 0.6 + (macroB - 0.5) * 0.4);
    float damp = smoothstep(1.45, 0.55, h + dM.w * 0.3) * mix(0.14, 0.40, dampMottle)
               * sandSplat * landW;
    float mottle = smoothstep(0.25, 0.75, dM.w + (dN.y - 0.45) * 0.5);
    float dryEdge = smoothstep(0.0, 0.6, wet) * smoothstep(1.0, 0.6, wet);
    float wetK = max(wet, damp) * (1.0 - dryEdge * mottle * 0.6);
    // Backwash rills along the fall line: 3.2 m down the slope, 0.3 m across, static. Read from
    // the detail fbm channel (textureLod inside the branch: no derivative requirement).
    float rillK = smoothstep(0.2, 0.9, wet) * smoothstep(0.05, 0.6, h) * sandSplat;
    vec2 slopeDir = normalize(Nv.xz + vec2(1e-4, 0.0));
    float rill = 0.5;
    if (rillK > 0.0)
        rill = textureLod(terrainDetail, vec2(dot(xz, slopeDir) / 3.2,
                                              dot(xz, vec2(-slopeDir.y, slopeDir.x)) / 0.3),
                          0.5).w;
    // Wind ripples on the dry sand, wavelength ~10.5 cm, bent by the fbm, faded by fwidth where a
    // pixel spans a crest, dropped on paths and trodden patches. Crests are finer, cleaner sand so
    // the albedo carries a small ripple too. This is an analytic phase, not a baked tile: there is
    // no repeating period, and the visible crests follow the wind. The reference gates them at
    // h 1.5..2.2 m (Terrain.js:381), but its sun-facing swashFilm stills show the ripple bed on
    // the damp lower beach as well (h ~0.6-1.2 m, 5-12 m up the beach); start at ~0.75 m and fade
    // under the wet sheet so the beach camera's dry foreground and the film view both hold.
    vec2 wd = normalize(twWind.xy + vec2(1e-4, 0.0));
    float ph1 = dot(xz, wd) * (6.2832 / 0.105) + dM.w * 24.0 + dN.w * 7.0 + macroB * 30.0;
    float fade1 = 1.0 - smoothstep(0.6, 2.2, fwidth(ph1));
    float rip1 = pow(sin(ph1) * 0.5 + 0.5, 1.6);
    float windK = fade1 * smoothstep(1.50, 2.20, h) * (1.0 - pathSplat) * (1.0 - trod * 0.7)
                * smoothstep(0.20, 0.50, macroB + dM.w * 0.3)
                * (1.0 - wetK * 0.85);
    sandC *= (rip1 - 0.5) * 0.12 * windK + 1.0;
    // +4 % calibration against m1-light's final Environment SH9 (reference-exact clear-sky + cloud
    // ambient, landed in the 21:18+ exe): the reference palette then rendered the dry sand 4.3
    // sRGB levels below the reference at the beach camera (212.8,195.8,163.5 vs 217.1,200.0,166.8).
    // The ambient is final, so the albedo carries the difference: x1.04 neutral put dry sand at
    // 216.0,200.0,168.9; the small red/blue trim warms it the last 2 sRGB levels (measured dry
    // 217.1,200.0,166.8 = ref, R/B 1.30 = ref 1.30). Same factor on wet/pebble/wrack tones.
    sandC *= vec3(1.055, 1.040, 1.012);
    // Terrain.js:564-590: wet sand is darker in albedo (wetDarken 0.58, saturation 1.15, a cool
    // (0.97, 0.98, 1.0) tint) and the draining film rills modulate it by +-12.5 %.
    // Shore3: 0.58 -> 0.53. The reference's wetDarken 0.58 is kept as the base, but the port's wet
    // sand is seen through the now-continuous swash film (scene copy -> film -> eye) and rendered
    // ~+12 sRGB brighter/warmer than ref-beach's neutral 175-180 wet band; 0.53 puts the exposed
    // wet edge and the film-refracted sand at the reference level.
    // Evening/night: the wider swash film over-brightened the low-sun foreground; deepen the wet
    // albedo a little and damp the sky mirror (twWetDim 1.0 day -> 0.45 from 18:00; 16.2 h unchanged).
    float wetNight = 1.0 - twWetDim;
    vec3 wetC = mix(vec3(twTerrainLuma(sandC)), sandC, 1.15) * 0.53 * vec3(0.97, 0.98, 1.0)
              * (1.0 - 0.24 * wetNight)
              * ((rill - 0.5) * 0.15 * rillK + 1.0);
    sandC = mix(sandC, wetC, wetK);

    // Swash marks: thin wavy lines of lighter grit left at the limits of earlier uprushes
    // (Terrain.js:569-575). 0.13 m spacing, fwidth-faded, only on the low beach and only in
    // patches where the swash reached; this is what breaks the wet-to-dry edge into lines.
    float sl = (h + dM.w * 0.18 + dN.w * 0.05) / 0.13;
    float slD = abs(fract(sl) - 0.5);
    float slW = fwidth(sl) + 1e-4;
    float swashLine = smoothstep(slW * 1.5 + 0.04, 0.0, slD)
                    * smoothstep(0.2, 0.4, h) * smoothstep(1.6, 1.2, h)
                    * smoothstep(0.45, 0.65, dM.y + (macroB - 0.5) * 0.4)
                    * sandSplat * (1.0 - smoothstep(0.8, 2.0, slW * 10.0));
    sandC = mix(sandC * (1.0 - swashLine * 0.3), vec3(0.787, 0.748, 0.674),
                swashLine * smoothstep(0.6, 0.75, dF.z) * 0.5);

    // ---- P20 (Wave7): per-pixel seabed (reference Terrain.js:219-266) ------------------------
    // The reference's seabed is its own material, not the beach: coral bed sand darkening with
    // depth, shell-hash megaripple fields, seagrass meadows (blade streaks leaning with the surge,
    // ragged edges, thinner patches inside), turfy rubble heads with pink coralline crusts, and a
    // coral reef flat. Its masks are the reference TerrainData.js planes that the terrain cache
    // already carries (gen/tw_gen_terrain.h:506-572); before this only a 1.6 m vertex mix used
    // them, so every seagrass / rubble patch was a blurred blob and the pier foreground had none
    // of the reference's dark patches. Here they are sampled per pixel and shaded with the
    // reference's own palette (sRGB triplets converted to linear, as in the beach palette above).
    // The whole block is gated on underW / twSeabed, so land pixels (and TW_SEABED=0, the fallback
    // to the old vertex-colour bed) pay nothing.
    vec3 bedC = base;
    float bedK = 0.0;
    float bedSeaW = 0.0, bedRubW = 0.0, bedReefW = 0.0;
    vec2 bedMaskDbg = vec2(0.0);
    {
        // swell direction: reference WORLD.swellDir (-0.12,-1).normalize() in the local frame
        // (local x = -reference x, so sw_local = (-sw_ref.x, sw_ref.y)).
        const vec2 kSwell = vec2(0.1191, -0.9929);
        float ph2 = dot(xz, kSwell) * (6.2832 / 0.75) + dM.w * 16.0 + macroB * 24.0;
        float fade2 = 1.0 - smoothstep(0.5, 2.0, fwidth(ph2));
        float rip2 = pow(sin(ph2) * 0.5 + 0.5, 1.4);
        if (underW > 0.001 && twSeabed > 0.001)
        {
            float depthB = max(-h, 0.0);
            vec2 bedUV = vec2(-xz.x, xz.y) * twBedMaskMap.z - twBedMaskMap.xy;
            vec2 bedMask = clamp(texture(twBedMask, bedUV).rg * twSeabed, 0.0, 1.0);
            bedMaskDbg = bedMask;
            // reef footprint (reference WORLD.reef: center (-78, 58) -> local (78, 58), radius 58)
            float reefD = length(xz - vec2(78.0, 58.0));
            float reefW = 1.0 - smoothstep(29.0, 66.7, reefD + (mcr - 0.5) * 30.0);

            // bed sand: coral sand darkening to the deeper shelf (Terrain.js:393-394); the sRGB
            // constants S(0.84,0.78,0.64) / S(0.72,0.70,0.58) in linear light.
            vec3 under = mix(vec3(0.672, 0.572, 0.369), vec3(0.480, 0.450, 0.300),
                             smoothstep(1.0, 9.0, depthB));
            under *= ((dM.w - 0.5) * 0.14 + 1.0) * ((grain - 0.45) * 0.25 + 1.0);
            // P11 shallow-shelf calibration, kept: the port's above-water copy of the first ~2 m
            // of water is seen at grazing through a water surface whose Fresnel / in-scatter was
            // calibrated against a darker coral-sand bed. Bare reference sand (0.672,0.572,0.369)
            // there over-brightened the waterline / pier foreground (+30..+49 G in the waterline
            // fg, +15 G in the pier fg). Blend toward the calibrated shallow tone
            // (0.400,0.378,0.332) (ratios 0.61/0.67/0.92) below 1.5 m and hand back to the
            // reference's bright coral sand by 4 m, where the aerial / tLowSun lagoon reads.
            under *= mix(vec3(1.0), vec3(0.61, 0.60, 0.76), 1.0 - smoothstep(1.5, 4.0, depthB));
            // megaripple fields (~0.75 m) across the swell: troughs collect darker shell hash;
            // not in the swash zone or the first metre of depth (Terrain.js:395-398)
            float fieldW = smoothstep(0.42, 0.62, macroB + (dM.w - 0.5) * 0.35)
                         * smoothstep(0.9, 2.0, depthB) * (1.0 - reefW);
            under *= (rip2 - 0.55) * 0.22 * fieldW * fade2 + 1.0;

            // seagrass meadows: ragged edges (three noise scales threshold the soft splat edge),
            // blade streaks leaning with the wave surge, epiphyte tips / thinner patches inside
            // (Terrain.js:400-411)
            float clumps = (dM.w - 0.5) * 0.5 + (dN.y - 0.45) * 0.4 + (macroB - 0.5) * 0.3;
            float seaW = smoothstep(0.3, 0.55, bedMask.r + clumps) * underW
                       * smoothstep(0.3, 0.9, depthB);
            vec2 swPerp = vec2(-kSwell.y, kSwell.x);
            float blades = texture(terrainDetail, vec2(dot(xz, kSwell) / 2.6,
                                                       dot(xz, swPerp) / 0.35)).y;
            vec3 meadow = mix(vec3(0.0134, 0.0220, 0.0060), vec3(0.0592, 0.0684, 0.0196),
                              smoothstep(0.35, 0.75, blades));
            meadow = mix(meadow, vec3(0.0469, 0.0331, 0.0116),
                         smoothstep(0.55, 0.8, dM.y + (macroB - 0.5) * 0.4) * 0.5);
            meadow = mix(under, meadow,
                         smoothstep(0.3, 0.85, bedMask.r + clumps * 0.5) * 0.35 + 0.65);
            meadow = mix(meadow, mix(meadow, under, 0.45),
                         smoothstep(0.58, 0.8, macroB + (dM.w - 0.5) * 0.4));
            under = mix(under, meadow, seaW);

            // rubble heads: coral rubble / rock turfed with algae, pink coralline crusts
            // (Terrain.js:412-417)
            float rubW = smoothstep(0.3, 0.6, bedMask.g + (dN.x - 0.5) * 0.4
                                                   + (dM.w - 0.5) * 0.3) * underW;
            vec3 rubble = mix(vec3(0.0331, 0.0296, 0.0196), vec3(0.1066, 0.0891, 0.0550),
                              smoothstep(0.3, 0.7, dN.x));
            rubble = mix(rubble, vec3(0.0331, 0.0469, 0.0100),
                         smoothstep(0.5, 0.7, dF.y) * 0.6);
            rubble = mix(rubble, vec3(0.2958, 0.1193, 0.1626),
                         smoothstep(0.62, 0.74, dM.x) * 0.6);
            under = mix(under, rubble, rubW);

            // reef flat: coral rubble and pink crusts toward the reef (Terrain.js:418-419)
            under = mix(under, mix(vec3(0.274, 0.214, 0.163), vec3(0.319, 0.155, 0.179),
                                   smoothstep(0.45, 0.7, dM.x)),
                        reefW * 0.7 * smoothstep(0.4, 0.6, dN.x));

            // damp sand below the berm (Terrain.js:255-259): the reference's wet-sand albedo
            // (wetDarken 0.58, saturation 1.15, cool tint) folded in by wetK. sandW is the
            // reference's loose-sand splat (the seabed is loose sand almost everywhere except
            // rock), and under water wetK is the mix(0.22, 0.5, dampMottle) band; by ~2 m depth
            // the sand reads dry. This replaces the old flat 0.80 `underWet` darkening.
            float bedSandW = smoothstep(0.30, 0.72,
                                        sandSplat + (dM.z - 0.5) * 0.5 + (mcr - 0.5) * 0.35);
            float bedWetK = smoothstep(1.7, 0.5, h + dM.w * 0.3) * bedSandW
                          * mix(0.22, 0.5, dampMottle);
            vec3 wetBed = mix(vec3(twTerrainLuma(under)), under, 1.15) * 0.58
                        * vec3(0.97, 0.98, 1.0);
            bedC = mix(under, wetBed, bedWetK);
            bedK = underW * clamp(twSeabed, 0.0, 1.0);
            bedSeaW = seaW; bedRubW = rubW; bedReefW = reefW;
        }
    }

    // ---- micro relief for the surface-gradient bump (Terrain.js:592-608) --------------------
    // Height in metres: sand grain + pebble bumps + wind ripples + rills, damped where wet.
    float windR = rip1 * 0.005 * windK;
    float hd = (grain * 0.004 + grainF * 0.003 + pebW * 0.004 + windR + rill * 0.006 * rillK)
             * (1.0 - wetK * 0.6);

    // Blend the per-pixel sand over the baked base where the splat says sand. `veg` suppresses it
    // on sward / forest floor, path keeps its existing tint (the path material is a separate
    // pass), and the seabed keeps the calibrated P11/P18 bed look.
    float sandMatW = sandSplat * landW * (1.0 - smoothstep(0.15, 0.55, veg)) * (1.0 - pathSplat * 0.8);
    base = mix(base, sandC, sandMatW);
    // P20: below the swash the per-pixel seabed replaces the baked / vertex-colour bed
    // (reference: sand = mix(sand, under, underW)). bedK = 0 on land and when TW_SEABED=0, which
    // keeps the old vertex bed and its underWet darkening exactly as they were.
    base = mix(base, bedC, bedK);

    // Rock carries its own relief noise. Without it a steep bank is a flat wash of one colour and
    // reads as a mud slide rather than a rock face -- the sand grain that textures everything else
    // is switched off wherever plants cover the ground.
    vec3 rock = vec3(0.165, 0.156, 0.148)
              * (0.62 + 0.52 * twFbm(xz * 2.30 + 11.7, 4))
              * (0.80 + 0.40 * twFbm(xz * 0.55 + 43.1, 3));
    base = mix(base, rock, smoothstep(0.30, 0.66, slope) * (1.0 - 0.55 * veg));

    // P18: inside the geometric grass field the ground is only seen between the blades -- the
    // reference paints it with its "sward base" (Terrain.js:459-465): the meadow tone x0.4 mixed
    // 40 % toward the dark meadow soil, handed over to the open lawn over GRASS_FADE (62..87 m).
    // Without it the near sward is the full sunlit lawn colour and the 10:00 valley foreground
    // renders ~1.5x the reference's dark olive tall grass. The window here is 35..60 m rather than
    // the reference's 62..87 because this camera's foreground (8-36 m) is what the valley shot
    // samples; the wider window also darkened the 15:30 village grass at 60-90 m, which the
    // reference keeps bright (see round29/REPORT29.md section 6).
    {
        float fieldK = (1.0 - smoothstep(35.0, 60.0, dist))
                     * smoothstep(2.5, 4.5, vWorld.z)
                     * smoothstep(0.45, 0.90, veg);
        vec3 swardBase = mix(base * 0.40, vec3(0.024, 0.015, 0.006), 0.40);
        base = mix(base, swardBase, fieldK * 0.95);
    }

    // Sand gets its relief from the surface-gradient bump above; the other ground keeps the
    // vertex normal (the old 4 m sand normal map is no longer sampled -- it carried the ripples
    // and the repeat). The bump is gated the same way the old normal was.
    vec3 N = Nv;
    if (detail * flatness * (1.0 - 0.85 * veg) > 0.001)
    {
        vec3 Np = twTerrainPerturb(vWorld, Nv, hd, 1.0);
        N = normalize(mix(Nv, Np, detail * flatness * (1.0 - 0.85 * veg)));
    }

    // Waterline extras: the sheet's film, the foam line riding the swash front and the foam left
    // on the sand when the water drains away (ShoreSim.js:shoreSimSandFoam).
    float swashOnly = mix(1.0, 1.0 - smoothstep(0.5, 2.0, -aboveWater), underwater);
    // P8/P11: keep the old bed wet darkening for the non-sand (seabed) pixels; the sand material
    // above now carries the reference's 0.58 wet darkening itself.
    float underWet = clamp(max(1.0 - smoothstep(-0.04, 0.30, aboveWater), si.y * 0.82), 0.0, 1.0);
    base *= mix(1.0, 0.80, underWet * (1.0 - sandMatW) * (1.0 - bedK));
    // A draining film is never a flat wash: the backwash rills creep down the beach. Static in
    // world space (Terrain.js:564-567: stretched 3.2 m down the slope, 0.3 m across). The
    // reference's rill comes from the stretched detail fbm (the `rill` term in wetC above); the
    // old second noise here varied along the shore normal with a 1.8 m lattice, which read as
    // regular brown bands parallel to the waterline from the swashAbove camera -- replaced by a
    // single fall-line streak term at half the old amplitude.
    // Shore3: the fall-line streak term is kept very light. It is NOT in the reference's terrain
    // shader and at +-20 % over the whole wetK (= max(wet, damp)) band it was painting the dry
    // sand with radial fan stripes converging on the beach vanishing point (the user's "放射状扇形
    // 沙纹"). The reference confines its rill to the draining film (rillK gated on wet, 12.5 %);
    // the damp band beyond the swash front is left smooth.
    float drain = twNoise(vec2(vWorld.x * 3.3, vWorld.y * 0.31));
    float drainK = 1.0 + (drain - 0.5) * 0.05 * wetK * swashOnly;
    base *= drainK;
    // Wet sand is darker but glossier, and holds a thin film right at the edge.
    float film = smoothstep(0.10, -0.02, aboveWater) * smoothstep(-0.25, 0.0, aboveWater);
    float wetRough = mix(0.88, mix(0.42, 0.16, wet), wetK);

    // Foam left on the sand when the water drains away: thin bubble lines / single bubbles where
    // the draining film gathered its foam, popping patch by patch as it dries. Static in world
    // space; the next uprush washes it away. Lace now comes from the reference's foam pattern
    // (R rafts, G bubbles, A streaks); detail R adds the patchiness. Plus the swash front's own
    // foam line (twSwashEdgeFoam) painted on the low beach.
    float bead = twSwashEdgeFoam(xz, h);
    if (si.z > 0.01 || bead > 0.01)
    {
        float laceM = texture(terrainFoam, xz * 0.47 + 0.31).b;      // large mottle
        float laceT = texture(terrainFoam, xz * 1.31 + 0.77).r;      // raft contours
        float laceB = texture(terrainFoam, xz * 2.30 + 0.13).g;      // fine bubbles
        float keep = smoothstep(0.30, 0.38, si.z);
        float lw = si.z * 0.10 + 0.05;
        float strand = (1.0 - smoothstep(lw, lw + 0.06, laceT)) * (laceM * 0.6 + 0.4);
        float lines = max(strand * smoothstep(0.02, 0.25, si.z) * keep,
                          laceM * keep * 0.55 + laceB * keep * smoothstep(0.05, 0.3, si.z) * 0.35);
        float sandFoam = lines * 0.55 + bead * (0.55 + 0.45 * laceM);
        base = mix(base, vec3(0.76, 0.80, 0.80), clamp(sandFoam, 0.0, 0.92));
    }

    // --- caustics: the sand under water is focused into a moving web ----------------------
    float depth = twSwashLevel(xz, h) - h;
    if (depth > 0.0)
    {
        // the pixel's own footprint on the bed and its distance, so the fine web is filtered into
        // the swell-scale focusing where it would otherwise alias (twCausticsUnderwater). Above the
        // surface the P10 caustics are used unchanged: that is what the five static views were
        // calibrated with.
        float fp = length(fwidth(vWorld.xy));
        float caus = (underwater > 0.5) ? twCausticsUnderwater(vWorld.xy, depth, fp, dist)
                                        : twCaustics(vWorld.xy, depth);
        // The light that gets focused onto the seabed has already been filtered by the water
        // column, so it arrives teal and dim with depth.
        vec3 waterTint = mix(vec3(0.76, 0.90, 0.95), vec3(0.44, 0.66, 0.82),
                             smoothstep(0.4, 5.0, depth));
        // P20: above water the refracted bed is already attenuated by ocean.frag's
        // UnderwaterLighting copy (att, 0.85 trim); the reference's own opaque copy is never
        // albedo-tinted by the water column. Applying the full tint here too double-counted it and
        // left the 3-6 m lagoon sand 20-25 % dark (aerial / tLowSun G). Above water keep the full
        // tint over the shallow shelf the waterline / pier foreground sees at grazing (where it is
        // the port-side compensation for the grazing water surface) and fade to 15 % by 4.2 m;
        // the underwater eye keeps the full tint (there is no refraction in front of it). The
        // deep reduction only runs with the per-pixel seabed on, so TW_SEABED=0 restores the old
        // terrain exactly.
        float tintDeep = mix(1.0, 0.15, smoothstep(1.8, 4.2, depth));
        float tintK = smoothstep(0.0, 1.2, depth)
                    * (underwater > 0.5 ? 1.0
                                        : mix(1.0, tintDeep, clamp(twSeabed, 0.0, 1.0)));
        base *= mix(vec3(1.0), waterTint, tintK);
        base *= mix(1.0, caus, smoothstep(0.0, 0.55, depth) * 1.0);
        // A little of the focused light also scatters back out of the bed as a glow, which is what
        // makes the caustics read as light on sand rather than as a texture painted onto it.
        base += vec3(0.10, 0.16, 0.15) * pow(max(caus - 1.0, 0.0), 1.6)
              * smoothstep(0.0, 0.40, depth) * exp(-depth * 0.35);
    }

    float ndl = max(dot(N, sunDir), 0.0);
    // The direct-to-ambient ratio is what makes a beach read as sunlit. At the previous settings
    // sky light contributed nearly 40% of the total, which is an overcast ratio: the sand came out
    // flat and the palm shadows were a slightly darker version of the sand. On a clear day the sky
    // is closer to a fifth, and the shadow is unmistakable.
    // Ambient is the sky's own irradiance / PI (reference engine/render/wgsl/lighting.js:49, fed by
    // the atmosphere readback), so "the sky is bright" also lights the sand: the old hand mix of
    // skyHorizon*0.52 + skyZenith*0.34 belonged to a sky that was no longer drawn.
    vec3 ambient = twSkyAmbient(N);
    // village9 e3: night-only ambient: lift near sand/field, lower the far bank (twNight==0 day bit-exact).
    // Low-eye gate keeps the high aerial camera (95 m) unchanged; far band ends before the distant
    // island seen from pier/aerial.
    {
        float nLowEye = 1.0 - smoothstep(25.0, 45.0, eyePos.z);
        float nVillage = smoothstep(-95.0, -110.0, vWorld.y);   // village-side lawn, not pier's far shore
        float nAmbGain = 1.0 + 0.35 * (1.0 - smoothstep(22.0, 34.0, dist))
                             - 0.35 * smoothstep(36.0, 50.0, dist)
                               * mix(1.0 - smoothstep(70.0, 110.0, dist), 1.0, nVillage);
        ambient *= mix(1.0, nAmbGain, twNight * nLowEye);
    }
    float sh = sampleShadow(vWorld, N, ndl);
    // The reference never puts the cloud deck on the terrain's direct light: the only shadow a
    // ground fragment sees is the sun shadow map (Terrain.js terrainSunShadowAt). A cloud shadow
    // appears in exactly two places -- the light the ground bounces back up (GroundBounce.js:148)
    // and the water surface (WaterMaterial.js:240). Multiplying the direct term by the deck here
    // was a second, much stronger cloud shadow than the reference has, and it is most of the
    // 20-30 % the sand and the boardwalk sat below the reference before P4.
    float cs = twCloudShadow(vWorld);
    // A shadowed patch of sand still sees the whole sky -- only the sun is blocked. The old 0.66
    // multiplied the sky term by the sun shadow, which (with sky light at ~1/5 of the total on a
    // clear day) left a shadow at ~13 % of the lit level: the beach's shadows read as black holes
    // instead of the blue-grey they are in the reference. The small residual dip keeps a contact
    // darkening without turning the shadow into a cast shadow of the whole hemisphere.
    vec3 lit = ambient * mix(0.92, 1.0, sh) + sunColor * ndl * TW_INV_PI * sh;
    // Ground bounce. Bare sand is the brightest surface on the island and it throws a warm fill
    // onto every bank, dune face and bank-facing slope that looks away from the sun. This is the
    // one ground term the cloud deck does attenuate, exactly as in GroundBounce.js:148.
    lit += twGroundBounce(N) * cs;
    // --- P11: UnderwaterLighting (src/ocean/UnderwaterLighting.js:219-257) ----------------------
    // Sunlight reaching a submerged surface has crossed the water column: Beer-Lambert along the
    // REFRACTED sun path (Snell, eta = 1/1.333), so the red goes first as the bed gets deeper and
    // the caustics above are already focused onto it (base * caust, above). The ambient term takes a
    // longer, more diffuse path (1.2x depth) and a little in-scattered blue, exactly the reference's
    // hookAmbientModulation. Gated on the eye being under water: above the surface the same bed is
    // seen through the water surface's own refraction model (ocean.frag), which already carries the
    // absorption, and the P2-P10 shots must not change.
    if (underwater > 0.5 && depth > 0.0)
    {
        vec3 sigT = waterAbsorption + waterScattering;
        vec3 Ls = -refract(-sunDir, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
        float mu = max(Ls.z, 0.15);
        float under = smoothstep(0.0, 0.08, depth);
        vec3 sunAtt = exp(-sigT * depth / mu);
        vec3 ambAtt = exp(-sigT * depth * 1.2) * 0.85
                    + vec3(0.0, 0.02, 0.04) * exp(-depth * 0.1);
        vec3 attenuated = ambient * ambAtt * mix(0.66, 1.0, sh)
                        + sunColor * ndl * TW_INV_PI * sh * sunAtt;
        lit = mix(lit, attenuated, under);
    }
    vec3 color = base * lit;

    vec3 H = normalize(sunDir + V);
    // --- the wet-sand mirror --------------------------------------------------------------
    // The film is a dielectric water layer: a weak Fresnel colour that rises to a full mirror at
    // grazing, reflecting the sky that is actually drawn (twSkyDome -- the same LUT the sea and the
    // dome use), and a GGX sun glint at the film's roughness. Looking down the beach the waterline
    // is seen at a degree or two, so this is where the reference's bright wet band comes from.
    float NdV = max(dot(N, V), 1e-3);
    vec3 R = reflect(-V, N);
    vec3 skyRefl = twSkyDome(normalize(vec3(R.x, R.y, max(R.z, 0.02))));
    float Fw = (0.02 + 0.98 * pow(1.0 - NdV, 5.0)) * mix(1.0, 0.62, wetRough);
    color += skyRefl * Fw * wetK * 0.70 * mix(1.0, drainK, 0.85) * swashOnly * twWetDim;
    {
        float a2r = wetRough * wetRough;
        float NdH = max(dot(N, H), 0.0);
        float VdH = max(dot(V, H), 0.0);
        float dd = NdH * NdH * (a2r * a2r - 1.0) + 1.0;
        float Dg = a2r * a2r / (3.14159265 * dd * dd);
        float Fs = 0.02 + 0.98 * pow(1.0 - VdH, 5.0);
        color += sunColor * (Dg * Fs * ndl * 0.25 / max(4.0 * NdV, 0.05)) * sh * wetK;
    }
    color += sunColor * pow(max(dot(N, H), 0.0), 260.0) * film * 0.55 * sh;

    // M2 N1: local lights (pier lanterns, the fish-stand lantern, the flashlight) light the sand;
    // the wet-sand film is glossier, so the GGX lobe tightens with wetK.
    color += twLocalLights(vWorld, N, V, base, mix(0.62, 0.28, wetK));
    color = twFog(color, vWorld, fogDensity);
    if (twTerrainDebug > 0.5)
    {
        if (twTerrainDebug < 1.5) color = vec3(si.y, si.z, bead);
        else if (twTerrainDebug < 2.5) color = vec3(wetK);
        else if (twTerrainDebug < 3.5) color = vec3(clamp(aboveWater * 2.0 + 0.5, 0.0, 1.0));
        else if (twTerrainDebug < 4.5) color = vec3(vColor.a);          // plant/forest cover alpha
        else if (twTerrainDebug < 5.5) color = vColor.rgb;              // raw terrain albedo
        else if (twTerrainDebug < 6.5) color = sandC;                   // per-pixel sand albedo
        else if (twTerrainDebug < 7.5) color = wetC;                    // wet sand albedo
        else if (twTerrainDebug < 8.5) color = vec3(windK, swashLine, pebW);
        else if (twTerrainDebug < 9.5) color = vec3(wetK, wet, damp);
        else if (twTerrainDebug < 10.5) color = vec3(step(0.9, h), step(1.5, h), step(2.2, h));
        else if (twTerrainDebug < 11.5) color = vec3(step(0.5, fade1) * step(0.9, h),
                                                     step(0.5, fade1) * step(1.5, h),
                                                     step(0.05, windK));
        else if (twTerrainDebug < 12.5) color = vec3(step(0.05, wrack), step(0.05, swashLine), step(0.05, pebW));
        else if (twTerrainDebug < 13.5) color = vec3(bedSeaW, bedRubW, bedReefW);  // 13: seabed cover weights
        else if (twTerrainDebug < 14.5) color = vec3(bedMaskDbg, bedK);            // 14: raw masks R/G, bedK
        else color = bedC;                                                         // 15: seabed albedo
    }
    fragColor = vec4(color, 1.0);
}
