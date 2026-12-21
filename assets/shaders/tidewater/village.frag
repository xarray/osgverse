#version 330

// ============================================================================ village material (M1-E)
//
// GLSL port of the reference's shared village PBR materials
// (reference/src/world/village/VillageMaterials.js):
//
//   mat 0  wood (+ glass, pattern 9)   woodA/N, paintN, grime      woodA A = paint-chip field
//   mat 1  hard (+ rope)               hardA/N, rope, grime        rope: R shade, G AO, BA normal
//   mat 2  corrugated metal roof       roofA/N, hardN              R rust, G rust hue, B fade, A grime
//   mat 3  palm thatch                 thatchA/N, grime            A = tip mask
//   mat 4  stone / plaster             stoneA/N, paintN, grime     A = plaster-survival field
//   mat 5  fabric (laundry)            net, grime
//   mat 6  nets                        net                          R coverage, G shade, BA normal
//
// The 14 maps are bound from village_materials.inc (linear RGBA8, repeat, mip+aniso, no flip).
// TWV1 carries pos/nrm/tint/uv (metres) but not the reference's per-vertex vdata; village.inc
// reconstructs the reference vdata (seed, paint, pattern, weather / rust, galv / rope radius /
// thatch age / stone style / net mesh size) from the chunk id + palette tint + building and
// passes it in texcoord 1 -> vData. Where that heuristic is approximate it degrades to the
// reference's "plain painted board" / default age paths, never to garbage.
//
// Lighting is the reference's standard PBR path (engine/render/wgsl/lighting.js: Lambert diffuse +
// GGX direct + sky environment specular with DFG/multiscatter + ground bounce, all with AO), built
// on the same common uniforms every other material here reads (sunColor, twSkyAmbient,
// sampleShadow, twGroundBounce, twCloudShadow, twFog) so the village sits in the same light as the
// sand and the boardwalk. Direct sun is not multiplied by the cloud deck, matching wood.frag /
// terrain.frag (the reference only takes the deck out of the ground bounce).
//
// `vlgMaps == 0` (asset drop missing, or TW_VLG_NOMAPS=1): the old procedural wood.frag look, keyed
// by the raw chunk material id, so a checkout without the 45 MB village maps still renders the
// village exactly as it did before this change.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec3 vUv;      // xy = UV in metres (u along the grain / up-slope), z = material id 0..6
in vec4 vData;    // per-material vdata (see village.inc twVillageVData)

out vec4 fragColor;

uniform sampler2D vlgWoodA;
uniform sampler2D vlgWoodN;
uniform sampler2D vlgPaintN;
uniform sampler2D vlgGrime;
uniform sampler2D vlgRoofA;
uniform sampler2D vlgRoofN;
uniform sampler2D vlgHardN;
uniform sampler2D vlgThatchA;
uniform sampler2D vlgThatchN;
uniform sampler2D vlgHardA;
uniform sampler2D vlgRope;
uniform sampler2D vlgStoneA;
uniform sampler2D vlgStoneN;
uniform sampler2D vlgNet;
uniform float vlgMaps;   // 1 = baked maps loaded, 0 = procedural fallback
// twNight comes from the shared shaderlib block (GLSL_COMMON) injected by createProgram().

const float VLG_PI = 3.14159265359;
const float VLG_TAU = 6.28318530718;

// ------------------------------------------------------------------ small helpers
float vlgHash21(float x, float y) { return fract(sin(x * 12.9898 + y * 78.233) * 43758.5453); }
float vlgLuminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
// baked normal (RG = xy of a unit normal) -> surface slope (-dh/du, -dh/dv)
vec2 vlgSlopeOf(vec4 t)
{
    vec2 xy = t.xy * 2.0 - 1.0;
    return xy / sqrt(max(1.0 - dot(xy, xy), 0.04));
}
float vlgBand01(float p, float k) { return step(k - 0.5, p) * step(p, k + 0.5); }

// three.js / reference perturbNormalByMap: tangent frame from the mesh UV derivatives. `s` is the
// packed slope (nx/nz, ny/nz); the reference's vlmNormalFromSlope is exactly this call with
// normalize(vec3(s, 1)).
vec3 vlgPerturbNormal(vec3 P, vec3 N, vec2 uv, vec2 s)
{
    vec3 dp1 = dFdx(P);
    vec3 dp2 = dFdy(P);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
    vec3 mapN = normalize(vec3(s, 1.0));
    return normalize(T * mapN.x * invmax + B * mapN.y * invmax + N * mapN.z);
}

// ------------------------------------------------------------------ reference PBR lighting
// (engine/render/wgsl/lighting.js: F_Schlick, V_GGX_SmithCorrelated, D_GGX, BRDF_GGX, DFGApprox,
// multiscatter; direct + environment + ground bounce, AO applied to the indirect terms only)
vec3 vlgFresnel(vec3 f0, float f90, float vh)
{
    float f = exp2((-5.55473 * vh - 6.98316) * vh);
    return f0 * (1.0 - f) + f90 * f;
}
float vlgD_GGX(float alpha, float nh)
{
    float a2 = alpha * alpha;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    return TW_INV_PI * a2 / (d * d);
}
float vlgV_Smith(float alpha, float nl, float nv)
{
    float a2 = alpha * alpha;
    float gv = nl * sqrt(a2 + (1.0 - a2) * nv * nv);
    float gl = nv * sqrt(a2 + (1.0 - a2) * nl * nl);
    return 0.5 / max(gv + gl, 1e-5);
}
vec3 vlgBRDF_GGX(vec3 L, vec3 V, vec3 N, vec3 f0, float f90, float rough)
{
    float alpha = rough * rough;
    vec3 H = normalize(L + V);
    float nl = clamp(dot(N, L), 0.0, 1.0);
    float nv = clamp(dot(N, V), 0.0, 1.0);
    float nh = clamp(dot(N, H), 0.0, 1.0);
    float vh = clamp(dot(V, H), 0.0, 1.0);
    return vlgFresnel(f0, f90, vh) * vlgV_Smith(alpha, nl, nv) * vlgD_GGX(alpha, nh);
}
// analytical split-sum DFG (Karis)
vec2 vlgDFG(float nv, float rough)
{
    vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = rough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

// One shaded surface. The reference's standard() material with specularIntensity = 1,
// envMapIntensity = 1, no sheen/clearcoat/transmission.
struct VlgSurface
{
    vec3 albedo;
    vec3 normal;
    float rough;
    float metal;
    float ao;
    vec3 emissive;
};

vec3 vlgShade(VlgSurface s, vec3 N, vec3 V)
{
    float rough = clamp(s.rough, 0.03, 1.0);
    vec3 diffuseColor = s.albedo * (1.0 - s.metal);
    vec3 specF0 = mix(vec3(0.04), s.albedo, s.metal);
    float specF90 = 1.0;   // mix(specularIntensity=1, 1, metalness)
    float ndl = clamp(dot(N, sunDir), 0.0, 1.0);

    // sun: shadowed by the cascade map (no cloud deck on direct light, as in wood.frag/terrain.frag)
    float sh = sampleShadow(vWorld, N, ndl);
    // Local ambient occlusion for the forward-shaded village (the shared lighting has no SSAO
    // here): a vertical face that faces the sun but sits in its shadow -- a porch back wall, the
    // wall under a deep eave, the inside of the market stall -- has its sky view blocked by the
    // same roof the sun shadow comes from. The reference's porch interior reads ~0.31 sRGB vs the
    // port's 0.42; its warm ground bounce is what the reference's roof blocks. Dim the sky fill a
    // little and the ground bounce hard on those faces only, so open-shade walls (S3's back side,
    // hill-shaded ground) keep their calibrated fill.
    float sideV = 1.0 - smoothstep(0.55, 0.90, abs(N.z));
    float occl = sideV * smoothstep(0.10, 0.24, ndl) * (1.0 - smoothstep(0.15, 0.60, sh));
    vec3 lightColor = sunColor * sh;
    vec3 irradiance = lightColor * ndl;
    vec3 color = irradiance * diffuseColor * TW_INV_PI;
    color += irradiance * vlgBRDF_GGX(sunDir, V, N, specF0, specF90, rough);

    // environment specular: the reference's hookEnvSpecular (mix(horizon*0.6, skyIrradiance*PI, R.y))
    vec3 R = reflect(-V, N);
    vec3 Rr = normalize(mix(R, N, rough * rough));
    // Night: the port's shared night sky is a stronger blue fill than the reference's, and the
    // metal roofs mirror it at the zenith. The C porch awning (near-horizontal galvanised sheet,
    // R almost straight up) read 23,39,64 sRGB against the reference's 5,5,8, while the main roof
    // (R closer to the horizon, plus rust) already matched. Damp the zenith end of the env
    // reflection (and the multiscatter env) at night only: daylight is untouched (twNight = 0),
    // and the tank / galvanised roofs keep their sky reflection down there too. The horizon term
    // is left alone because the main roofs and the sand's bounce are calibrated on it.
    float nightK = clamp(twNight, 0.0, 1.0);
    vec3 zenithRad = skyIrradiance * VLG_PI * mix(1.0, 0.16, nightK);
    vec3 radiance = mix(horizonColor * 0.6, zenithRad, clamp(Rr.z * 0.5 + 0.5, 0.0, 1.0));
    vec3 envIrr = twSkyAmbient(N) * VLG_PI * mix(1.0, 0.55, nightK);   // hookEnvDiffuse(N) * PI

    // multiscatter specular energy compensation (Fdez-Aguera; as three's computeMultiscattering)
    float nv = clamp(dot(N, V), 0.0, 1.0);
    vec2 fab = vlgDFG(nv, rough);
    vec3 single = specF0 * fab.x + specF90 * fab.y;
    float ess = fab.x + fab.y;
    float ems = 1.0 - ess;
    vec3 favg = specF0 + (1.0 - specF0) * 0.047619;
    vec3 fms = single * favg / max(1.0 - ems * favg, 1e-4);
    vec3 totalScatter = single + fms * ems;
    vec3 diffuseMS = diffuseColor * (1.0 - max(max(totalScatter.r, totalScatter.g), totalScatter.b));

    // indirect: environment diffuse + ground bounce (the reference's hookBounce * diffuseColor)
    vec3 bounce = twGroundBounce(N) * twCloudShadow(vWorld) * mix(1.0, 0.10, occl);
    vec3 indirectDiffuse = diffuseMS * twSkyAmbient(N) * mix(1.0, 0.82, occl) + bounce * diffuseColor;
    vec3 indirectSpecular = (radiance * single + fms * ems * envIrr * TW_INV_PI) * mix(1.0, 0.7, occl);

    // ambient occlusion: diffuse uses ao, specular uses the Lagarde specular occlusion
    float specAO = clamp(pow(nv + s.ao, exp2(-16.0 * rough - 1.0)) - 1.0 + s.ao, 0.0, 1.0);
    indirectDiffuse *= s.ao;
    indirectSpecular *= specAO;

    color += indirectDiffuse + indirectSpecular;
    // M2 N1: local lights (lanterns / lit windows / flashlight) on top of the sun + sky + bounce.
    color += twLocalLights(vWorld, N, V, diffuseColor, rough);
    color += s.emissive;
    return color;
}

// tidal zone (VillageMaterials.js vlmTidal): algae / barnacles / wet darkening near sea level.
// The port's frame is z-up, so the reference's `y` is our P.z and its horizontal plane (x, z) is
// our (x, y).
struct VlgTidal { vec3 col; float rough; float wet; };
VlgTidal vlgTidal(vec3 P, vec3 col, float rough)
{
    vec2 q = vec2(P.x + P.y * 0.7, P.z);
    vec4 Gt = texture(vlgGrime, q * vec2(0.6, 1.2));
    float y = P.z + (Gt.a - 0.5) * 0.3;
    float wet = 1.0 - smoothstep(0.3, 0.75, y);
    float damp = (1.0 - smoothstep(0.7, 1.5, y)) * 0.4;
    vec3 algae = mix(vec3(0.028, 0.042, 0.02), vec3(0.11, 0.105, 0.05), Gt.a * 0.6 + Gt.r * 0.4);
    vec4 Gb = texture(vlgGrime, q * 3.1);
    float barn = Gb.b * smoothstep(-1.6, -0.35, y) * (1.0 - smoothstep(0.25, 0.6, y));
    vec3 c = col * (1.0 - damp);
    c = mix(c, algae, wet);
    c = mix(c, vec3(0.52, 0.5, 0.44), barn * 0.9);
    float r = mix(rough, 0.3, wet * 0.9);
    r = mix(r, 0.55, damp);
    r = mix(r, 0.9, barn);
    VlgTidal o; o.col = c; o.rough = r; o.wet = wet;
    return o;
}

// ============================================================================ WOOD (+ GLASS)
// vdata: x seed, y paint (0 raw, 0.3 heavily worn .. 1 fresh), z pattern, w weathering (0..1 silver)
// patterns: 0 plain, 1 lap siding, 2 board & batten, 3 vertical tongue & groove, 4 louvers,
//           5 planks along u (staves, clinker), 6 horizontal planks, 7 nailed deck plank,
//           9 glass (y = kind 0 window/1 lantern, w = lit 0/1)
void vlgWood(out VlgSurface s, vec3 Ng, vec2 uv0, vec4 data)
{
    vec3 aTint = vColor.rgb;
    float seed = data.x, paint = data.y, pattern = data.z, weather = data.w;
    vec2 uvS = uv0;
    vec2 fw = fwidth(uvS);
    float px = max(fw.x, fw.y);
    float near = 1.0 - smoothstep(0.0012, 0.005, px);

    float mLap = vlgBand01(pattern, 1.0);
    float mBB = vlgBand01(pattern, 2.0);
    float mTG = vlgBand01(pattern, 3.0);
    float mLv = vlgBand01(pattern, 4.0);
    float mPk = vlgBand01(pattern, 5.0);
    float mHz = vlgBand01(pattern, 6.0);
    float mNail = step(6.5, pattern);
    float isVert = mBB + mTG;
    vec2 g = mix(uvS, uvS.yx, isVert);   // g.x along the grain
    float isGlass = step(8.5, pattern);

    // every board of siding / planking gets its own piece of the wood texture
    float boardIdx = floor(uvS.y / 0.2) * mLap + floor(uvS.y / 0.16) * mHz
                   + floor(uvS.x / 0.42) * mBB + floor(uvS.x / 0.14) * mTG
                   + floor(uvS.y / 0.105) * mPk;
    float pieceSeed = seed * 131.0 + boardIdx * 7.13;
    vec2 off = vec2(vlgHash21(pieceSeed, 1.7), vlgHash21(pieceSeed, 9.2));
    vec2 tuv = g * vec2(0.5, 1.0) + off;

    vec4 A = texture(vlgWoodA, tuv);
    vec4 N = texture(vlgWoodN, tuv);
    vec4 D = texture(vlgWoodN, tuv * vec2(3.0, 4.0) + vec2(0.37, 0.61));

    // grime / salt / macro variation in mesh space
    vec4 Gm = texture(vlgGrime, uvS * 0.5 + off.yx * 0.5);
    float macroV = texture(vlgGrime, uvS * 0.07 + vec2(seed * 0.37, seed * 0.71)).a;
    float hasPaint = step(0.001, paint);
    // raw timber weathers along the grain: the same grime map stretched ~15x along the board
    vec4 Gs = texture(vlgGrime, g * vec2(0.035, 0.55) + off * 0.5);
    float rawK = 1.0 - hasPaint;

    // raw timber colour: the baked map is fully weathered silver; less weathered pieces shift warm
    float wW = clamp(weather + (macroV - 0.5) * 0.35, 0.0, 1.0);
    // wood exposed under chipped paint stayed protected until recently: lighter and warmer. Keep it
    // warmer than the silvered raw timber (0.6 -> 0.42) so paint chips read as aged wood instead of
    // blue-grey patches on warm paints (the yellow stilt hut's bare patches especially).
    float wWx = wW * mix(1.0, 0.25, hasPaint);
    vec3 sideCol = mix(A.rgb * vec3(1.26, 1.02, 0.78) * 1.04, A.rgb, smoothstep(0.12, 0.6, wWx));
    vec3 woodTone = mix(aTint, vec3(1.2), hasPaint);
    float boardTone = (vlgHash21(pieceSeed, 3.3) - 0.5) * 0.16 + (Gs.a - 0.5) * 0.14;
    vec3 wood = sideCol * woodTone * (macroV * 0.2 + 0.9) * (1.0 + boardTone * rawK);

    // paint film: chips follow the baked chip field; the film has thickness at the chip edges
    float chip = A.a;
    float lapEdge = (1.0 - smoothstep(0.0, 0.18, fract(uvS.y / 0.2))) * mLap;
    float lowWall = (1.0 - smoothstep(0.0, 0.7, uvS.y)) * (mLap + mBB + mTG);
    float thr = clamp(0.395 - (paint - 0.4) * 0.32 + lapEdge * 0.05 + lowWall * 0.05, 0.15, 0.55);
    float painted = smoothstep(thr - 0.012, thr + 0.012, chip) * hasPaint;
    const float e = 1.0 / 1024.0;
    float cX = texture(vlgWoodA, tuv + vec2(e, 0.0)).a - texture(vlgWoodA, tuv - vec2(e, 0.0)).a;
    float cY = texture(vlgWoodA, tuv + vec2(0.0, e)).a - texture(vlgWoodA, tuv - vec2(0.0, e)).a;
    float edge = (1.0 - smoothstep(0.0, 0.025, abs(chip - thr))) * hasPaint * near;
    vec2 edgeSlope = vec2(cX, cY) * edge * -9.0;
    vec4 P = texture(vlgPaintN, g * vec2(1.0, 2.0) + off * 3.7);

    float fade = clamp(Gm.a * 0.55 + wW * 0.25 + macroV * 0.2, 0.0, 1.0);
    // white / cream paints: the reference's neutral chalk (pale, slightly blue); saturated
    // mid-tone paints (the yellow walls): the hue-preserving chalk, because the neutral mix
    // turned them green/desaturated under the blue sky fill.
    // low-chroma bright tints only: cream/white walls, not the turquoise/teal mid-row houses
    float chroma = max(max(aTint.r, aTint.g), aTint.b) - min(min(aTint.r, aTint.g), aTint.b);
    float bright = smoothstep(0.55, 0.85, vlgLuminance(aTint)) * (1.0 - smoothstep(0.28, 0.42, chroma));
    vec3 chalk = mix(aTint * 0.74 + vec3(0.15, 0.145, 0.135),
                     aTint * 0.64 + vec3(0.27, 0.265, 0.25), bright);
    // bright paints (white trim, cream siding) never stay white out here: dusty, yellowed, grey
    vec3 aged = mix(aTint, aTint * vec3(0.95, 0.92, 0.86),
                    smoothstep(0.45, 0.8, vlgLuminance(aTint)) * (0.6 + Gm.a * 0.4));
    // every painted board gets its own tone/piece of the paint film, like the raw planking does;
    // this is what makes the clapboard rows read at distance instead of one flat wall of colour
    float boardPaint = (vlgHash21(pieceSeed, 5.7) - 0.5) * 0.14;
    vec3 paintCol = mix(aged, chalk, fade * mix(0.36, 0.5, bright)) * ((P.b - 0.5) * 0.16 + 1.0)
                  * (1.0 + boardPaint) * vec3(1.035, 1.0, 0.945);
    // The big cream house (C) is the reference's brightest wall but the port's grazing-sun front
    // sits in a broad tree shadow the reference does not have there; lift the bright lap-siding
    // paint (~+0.09 sRGB in the C wall patch) while leaving the white trim (pattern 0, already
    // matched at 0.76 vs 0.74) and the gable (pattern 2, matched) alone.
    // Wave 13: 0.36 -> 0.47: the C wall patch still sat at 0.759 vs the reference's 0.786 (the
    // port's front is under a broad tree shadow the reference does not have, veg-scope); +1.47/1.36
    // is ~+8.8% linear = the remaining -0.027 sRGB. White trim (pattern 0) and the gable (2) are
    // still untouched; the other cream lap wall (I) is a small back-row house.
    // Wave 18: the tall mid-row cream lap house (house L, world centre -30.5,-149) is +19/+17/+18
    // sRGB too bright in the day against the reference. The 0.47 day lift was calibrated on C, so
    // take it back on L only (an 11 m radius around its footprint); C and the others stay put.
    float vlgHouseL = 1.0 - smoothstep(7.0, 11.0, length(vec2(vWorld.x + 30.5, vWorld.y + 149.0)));
    // 1 in daylight, 0 at night: the 0.47 lift must stay for the night wall response.
    float vlgDayK = 1.0 - smoothstep(0.15, 0.75, twNight);
    paintCol *= 1.0 + 0.47 * bright * mLap * (1.0 - vlgHouseL * vlgDayK);
    // Even without the lift L's cream lap wall reads 112,101,90 against the ref's 94,88,78: the
    // house's siding is a greyer, darker blue-grey in the reference. Take the L lap paint down
    // another 30% linear in the day (night keeps its calibrated lift untouched).
    paintCol *= 1.0 - 0.30 * vlgHouseL * bright * mLap * vlgDayK;
    // Wave 14: the cream/white lap walls (C, the tall mid-row house) read ~10-15 sRGB too dark at
    // 21 h away from their window glow (C upper wall by the lit window 101,83,70 vs 116,99,87;
    // its far lap wall 9,9,13 vs 17,19,24). A night-only lift on the same low-chroma bright lap
    // paint: the dark left hut (saturated yellow) and the teal right row keep their calibrated
    // values, and twNight=0 leaves daylight untouched (a global vertical-face ambient lift was
    // tried in tmp/m2/night5 and lost 0.05 RMSE: it over-brightened the left hut +2.3.
    // Wave 16: the C house far wall (10,12,14 vs 13,17,22) and its eave band (8,9,12 vs 10,11,15)
    // still sat low with 0.95; the tall mid-row cream lap house (19,20,23 vs 34,31,31) wants more
    // too. Raise the same low-chroma bright-lap night lift; daylight (twNight=0) is untouched.
    paintCol *= 1.0 + 2.2 * bright * mLap * clamp(twNight, 0.0, 1.0);
    // Yellow walls: under the blue sky fill their G/B run a little high (G +0.03); pull those two
    // channels back on the warm-yellow hue only so coral/pink/turquoise walls keep their match.
    float yel = smoothstep(0.30, 0.40, aTint.g - aTint.b)
              * smoothstep(0.12, 0.20, aTint.r - aTint.g) * (1.0 - smoothstep(0.30, 0.40, aTint.r - aTint.g));
    paintCol.g *= 1.0 - 0.075 * yel;
    paintCol.b *= 1.0 - 0.065 * yel;

    // ---- siding / plank patterns (shading and slope in mesh space)
    float fvLap = fract(uvS.y / 0.2);
    float lapFade = 1.0 - smoothstep(0.02, 0.07, fw.y);
    // deeper seam shadow + a stronger lip normal: the lap lines have to survive the 0.8 internal
    // resolution + TAA upsample, where 1-2 px relief is averaged away
    float lapShade = mix(0.92, mix(0.34, 1.05, smoothstep(0.0, 0.11, fvLap)) - fvLap * 0.05, lapFade);
    float lapSy = mix(0.0, mix(-3.3, -0.16, step(0.09, fvLap)), lapFade);

    float fuBB = fract(uvS.x / 0.42);
    float bbFade = 1.0 - smoothstep(0.03, 0.09, fw.x);
    float inBatten = step(fuBB, 0.12);
    float bbShade = mix(0.95, mix(1.0, 0.7, (1.0 - smoothstep(0.12, 0.2, fuBB)) * (1.0 - inBatten))
                              * (inBatten * 0.06 + 1.0), bbFade);
    float bbSx = mix(mix(-2.0, 0.0, step(0.015, fuBB)), 2.0, step(abs(fuBB - 0.112), 0.012) * step(0.015, fuBB)) * bbFade;

    float fuTG = fract(uvS.x / 0.14);
    float tgFade = 1.0 - smoothstep(0.015, 0.05, fw.x);
    float tgShade = mix(0.96, mix(0.6, 1.0, smoothstep(0.0, 0.06, fuTG)), tgFade);
    float tgSx = mix(mix(-1.0, 0.0, step(0.03, fuTG)), 1.0, step(fuTG, 0.06) * step(0.03, fuTG)) * tgFade;

    float fvLv = fract(uvS.y / 0.07);
    float lvFade = 1.0 - smoothstep(0.008, 0.03, fw.y);
    float lvShade = mix(0.8, mix(0.42, 1.05, smoothstep(0.0, 0.8, fvLv)), lvFade);
    float lvSy = mix(0.0, mix(1.2, -1.0, step(0.85, fvLv)), lvFade);

    float fvPk = fract(uvS.y / 0.105);
    float pkFade = 1.0 - smoothstep(0.012, 0.04, fw.y);
    float pkShade = mix(0.95, mix(0.58, 1.0, smoothstep(0.0, 0.07, fvPk)), pkFade);
    float pkSy = mix(mix(-1.0, 0.0, step(0.035, fvPk)), 1.0, step(fvPk, 0.07) * step(0.035, fvPk)) * pkFade;

    float fvHz = fract(uvS.y / 0.16);
    float hzFade = 1.0 - smoothstep(0.015, 0.05, fw.y);
    float hzShade = mix(0.95, mix(0.5, 1.0, smoothstep(0.0, 0.05, fvHz)), hzFade);

    float shade = 1.0
        + mLap * (lapShade - 1.0) + mBB * (bbShade - 1.0) + mTG * (tgShade - 1.0)
        + mLv * (lvShade - 1.0) + mPk * (pkShade - 1.0) + mHz * (hzShade - 1.0);

    // nail heads with rust bleed on deck planks
    float nu = (fract((uvS.x - 0.1) / 0.8 + 0.5) - 0.5) * 0.8;
    float nv = min(abs(uvS.y - 0.045), abs(uvS.y - 0.155));
    float nearN = 1.0 - smoothstep(0.0015, 0.004, px);
    float nail = (1.0 - smoothstep(0.0045, 0.0075, length(vec2(nu, nv)))) * mNail * nearN;
    float stain = (1.0 - smoothstep(0.0, 0.05, length(vec2(nu * 0.3, nv * 1.4)))) * mNail;

    // ---- colour
    vec3 col = mix(wood * (stain * -0.4 + 1.0), paintCol, painted);
    col = mix(col, vec3(0.04, 0.032, 0.028), nail);
    float dirt = mix(0.22, 0.5, wW);
    vec4 Gd = mix(Gm, Gs, rawK);
    col = col * (1.0 - Gd.r * dirt * mix(0.75, 0.35, rawK));
    col = mix(col, vec3(0.62, 0.61, 0.57), Gd.g * mix(0.28, 0.16, rawK) * (painted * 0.5 + 0.5));
    col = col * (1.0 - Gm.b * 0.3 * hasPaint);
    float isWall = mLap + mBB + mTG;
    // splash-back along the bottom of walls: sand/soil thrown up by rain + green mildew
    float splashH = 0.55 + (Gm.a - 0.5) * 0.5 + (macroV - 0.5) * 0.3;
    float splash = (1.0 - smoothstep(0.0, splashH, uvS.y)) * isWall;
    col = col * (1.0 - splash * 0.5);
    col = mix(col, col * vec3(0.78, 0.9, 0.62), splash * smoothstep(0.4, 0.7, Gm.a + Gm.b * 0.5) * 0.7);
    float ao = mix(N.a, mix(1.0, N.a, 0.35) * P.a, painted);
    col = col * shade * mix(1.0, ao, 0.5);

    // ---- world-space weathering
    float upF = clamp(Ng.z, 0.0, 1.0);        // reference sat(Ng.y); z-up here
    float sideF = 1.0 - abs(Ng.z);
    // rain and rust streaks running down vertical faces
    vec4 sqA = texture(vlgGrime, vec2((vWorld.x + vWorld.y) * 2.3 + seed * 5.0, vWorld.z * 0.12));
    vec4 sqB = texture(vlgGrime, vec2((vWorld.x - vWorld.y) * 5.1, vWorld.z * 0.3 + 0.37));
    float streak = sideF * sideF * clamp(smoothstep(0.45, 0.85, sqB.r) + smoothstep(0.6, 0.7, sqA.a) * 0.35, 0.0, 1.0)
                 * (0.45 + wW * 0.55);
    float rustS = streak * smoothstep(0.5, 0.6, sqA.a);
    col = col * (1.0 - streak * 0.32);
    col = mix(col, col * vec3(1.04, 0.78, 0.6), rustS * 0.7);
    // bird droppings: sparse splats on upward faces above head height
    vec2 bq = vWorld.xy / 0.3;
    vec2 bc = floor(bq);
    float bh = vlgHash21(bc.x + seed, bc.y);
    vec2 bo = fract(bq) - 0.5 - (vec2(vlgHash21(bc.x + 3.1, bc.y), vlgHash21(bc.x, bc.y + 7.7)) - 0.5) * 0.45;
    float bd = length(bo * vec2(1.0, 1.35)) + (Gm.a - 0.5) * 0.08;
    float dropK = step(0.93, bh) * smoothstep(0.75, 0.95, upF) * step(2.6, vWorld.z) * (1.0 - smoothstep(0.1, 0.15, bd));
    float dropCore = dropK * (1.0 - smoothstep(0.02, 0.07, bd));
    col = mix(col, mix(vec3(0.62, 0.61, 0.56), vec3(0.8, 0.79, 0.74), dropCore), dropK * 0.6);

    // ---- normal (grain space -> mesh space) + analytic pattern relief
    vec2 sWood = (vlgSlopeOf(N) + vlgSlopeOf(D) * near * 0.5) * 1.25;
    vec2 sPaint = vlgSlopeOf(N) * 0.35 + vlgSlopeOf(P) * 1.5;
    vec2 sG = (mix(sWood, sPaint, painted) + edgeSlope) * (1.0 - dropK * 0.7);
    vec2 sM = mix(sG, sG.yx, isVert);
    vec2 sPat = vec2(mBB * bbSx + mTG * tgSx, mLap * lapSy + mLv * lvSy + mPk * pkSy);
    // ---- roughness: satin-ish paint vs dry raw timber; grime and salt dull it
    float roughRaw = N.b + wW * 0.03;
    float roughPaint = mix(0.4, 0.7, P.b) + fade * 0.12;
    float rough = mix(roughRaw, roughPaint, painted) + Gm.r * 0.06 + Gm.g * 0.08 - nail * 0.3
                + streak * 0.05 - dropCore * 0.2;
    VlgTidal td = vlgTidal(vWorld, col, rough);

    // ---- glass (windows and lantern glass share the wood batch in the reference as well)
    vec2 uvm = uv0;
    vec4 Gl = texture(vlgGrime, uvm * 0.45 + vec2(seed * 3.7, seed * 1.3));
    float edgeD = min(min(uvm.x, 1.0 - uvm.x), min(uvm.y, 1.0 - uvm.y));
    float frameDirt = 1.0 - smoothstep(0.0, 0.07, edgeD);
    float curtain = (1.0 - smoothstep(0.18, 0.3, uvm.x) + smoothstep(0.7, 0.82, uvm.x)) * step(0.35, seed);
    float folds = 0.5 + 0.5 * sin(uvm.x * 70.0 + seed * 20.0);
    vec3 interior = vec3(0.022, 0.019, 0.015) * (Gl.a * 0.8 + 0.6);
    vec3 winCol = mix(interior, aTint * 0.22 * (folds * 0.4 + 0.6), curtain);
    winCol = winCol + vec3(0.065, 0.058, 0.048) * Gl.g + vec3(0.035, 0.03, 0.024) * (Gl.b + frameDirt);
    float isLantern = 0.0;   // the heuristic does not tell windows from lantern glass; all default to window
    vec3 glassCol = mix(winCol, aTint * 0.55 * (1.0 - Gl.b * 0.25), isLantern);
    float glassRough = mix(0.035 + Gl.r * 0.22 + Gl.g * 0.18 + Gl.b * 0.1 + frameDirt * 0.25,
                           0.32 + Gl.r * 0.15, isLantern);
    float nightOn = smoothstep(0.15, 0.75, twNight);
    // Wave 14: the reference's window cores are a paler warm white (C upper window 241,218,185 vs
    // the port's 233,207,171): pull the glow a little whiter (G 0.56->0.60, B 0.24->0.29) and +3%.
    vec3 warm = vec3(1.0, 0.60, 0.29);
    float center = 1.0 - smoothstep(0.1, 0.75, abs(uvm.x - 0.5) * 1.4 + abs(uvm.y - 0.62));
    vec3 winGlow = mix(warm * (center * 0.6 + 0.5), (aTint * 0.5 + warm * 0.5) * (folds * 0.3 + 0.45), curtain)
                 * (vlgHash21(seed, 3.1) * 0.5 + 0.75) * 3.4 * (1.0 - Gl.r * 0.25);
    float flicker = sin(time * 9.0 + seed * 40.0) * sin(time * 5.3 + seed * 13.0) * 0.12 + 0.9;
    vec3 lanternGlow = vec3(1.0, 0.64, 0.3) * 6.0 * flicker;
    vec3 glassEmissive = mix(winGlow, lanternGlow, isLantern) * nightOn * max(weather, isLantern);

    s.albedo = mix(td.col, glassCol, isGlass);
    s.rough = clamp(mix(td.rough, glassRough, isGlass), 0.03, 1.0);
    s.ao = mix(ao, 1.0, isGlass);
    s.metal = 0.0;
    s.emissive = glassEmissive * isGlass;
    s.normal = vlgPerturbNormal(vWorld, Ng, uvm, (sM + sPat) * (1.0 - isGlass));
}

// ============================================================================ CORRUGATED METAL ROOF
// uv: u = distance up-slope from the eave (m), v = along the eave (m)
// vdata: x seed, y rust amount, z galvanized (1) / painted (0)
void vlgRoofMetal(out VlgSurface s, vec3 Ng, vec2 uvm, vec4 data)
{
    vec3 aTint = vColor.rgb;
    float seed = data.x, rustAmt = data.y, galv = data.z;
    vec2 fw = fwidth(uvm);
    float near = 1.0 - smoothstep(0.0015, 0.006, max(fw.x, fw.y));
    float sheetF = uvm.y / 0.84 + floor(seed * 13.0);
    float sheetId = floor(sheetF);
    float sheetR = vlgHash21(sheetId, seed * 91.0);
    vec2 tuv = vec2(sheetF, uvm.x / 1.68 + sheetR * 5.37);
    vec4 M = texture(vlgRoofA, tuv);
    vec4 N = texture(vlgRoofN, tuv);
    vec4 macroV = texture(vlgRoofA, tuv * vec2(0.13, 0.09) + vec2(seed, seed * 1.7));

    // The water tanks are cylinders of the same material (Props.js:855 waterTank): their UVs run
    // around the circumference in u, so the roof's eave band / sheet seams / macro rust blooms do
    // not apply and turned half of C's dark galvanised tank rust-brown in the village view. Keep
    // the tank as dark ribbed galvanised iron with only a little rust at the top.
    float cyl = 1.0 - smoothstep(0.30, 0.60, abs(Ng.z));
    // the eave rust band reaches further up the slope than the reference's 0.9 m so it survives the
    // 0.8 internal resolution (the whole lean-to roof is only ~16 px tall in the village view)
    float eave = 1.0 - smoothstep(0.0, mix(1.25, 0.55, cyl), uvm.x);
    float replaced = step(0.86, sheetR) * (1.0 - cyl);
    float rustIn = clamp(rustAmt + 0.15 + replaced * 0.2 + (macroV.r - 0.4) * 0.5, 0.0, 1.0);
    // rust channel quantiles: 50% 0.25, 70% 0.31, 90% 0.42 -> rust 0.4 ~10%, 0.6 ~25%, 0.8 ~45%
    float thr = mix(0.60, 0.22, rustIn) - eave * 0.26;
    float rust = smoothstep(thr - 0.04, thr + 0.04, M.r);
    // broad rust blooms over the whole sheet (the macro field is the same rust channel at 1/8
    // scale): the reference's roofs are blotched with rust well above the eave, not just at it
    rust = max(rust, smoothstep(0.40, 0.56, macroV.r) * 0.9 * (1.0 - 0.9 * cyl));
    rust *= 1.0 - 0.55 * cyl;
    float fade = clamp(M.b * 0.7 + macroV.b * 0.3, 0.0, 1.0);

    vec3 paintCol = mix(aTint, aTint * 0.85 + vec3(0.12, 0.105, 0.075), fade * 0.45) * (sheetR * 0.14 + 0.95);
    vec3 patchCol = paintCol * vec3(0.72, 0.68, 0.66) + vec3(0.03, 0.025, 0.02);
    // the reference's galvanised base is (0.34,0.35,0.35); the port's roof needed the brighter
    // warm grey to match the C roof, but on the tank cylinders (cyl) that bright base plus the
    // lowered roughness made the shade side reflect the sky ~0.1 sRGB too bright. Darken and
    // roughen the cylinders only.
    vec3 galvCol = mix(vec3(0.54, 0.53, 0.48), vec3(0.35, 0.36, 0.37), cyl) * (fade * 0.35 + 0.80);
    vec3 base = mix(mix(paintCol, patchCol, replaced), galvCol, galv);
    vec3 rustCol = mix(vec3(0.20, 0.075, 0.028), vec3(0.64, 0.29, 0.10), M.g);
    vec3 col = mix(base, rustCol, rust);
    col = col * (1.0 - M.a * 0.45);
    col = col * mix(1.0, N.a, 0.55);
    // sheet overlap lines: a dark seam every 0.84 m along the eave
    float seamD = min(fract(sheetF), 1.0 - fract(sheetF));
    col = col * (1.0 - (1.0 - smoothstep(0.0, 0.055, seamD)) * 0.32 * (1.0 - cyl));

    // texture X runs along the eave (mesh v), texture Y up the slope (mesh u)
    vec2 sT = vlgSlopeOf(N);
    vec4 Hd = texture(vlgHardN, uvm * 1.7);
    // stronger rib slope: the roof is seen at a grazing angle, so the mip-averaged normal has to be
    // amplified to keep the corrugation readable at the default render scale
    vec2 sl = vec2(sT.y, sT.x) * 1.6 + vlgSlopeOf(Hd) * (rust * 0.8 + 0.2) * near;

    s.albedo = col;
    s.normal = vlgPerturbNormal(vWorld, Ng, uvm, sl);
    s.metal = mix(mix(0.04, 0.48, galv), 0.0, rust) * mix(1.0, 0.72, cyl);
    s.rough = clamp(mix(mix(0.55, 0.34, galv) + (N.b - 0.5) * 0.4 + fade * 0.15, 0.9, rust)
                    + M.a * 0.08 + cyl * 0.18, 0.05, 1.0);
    s.ao = N.a;
    s.emissive = vec3(0.0);
}

// ============================================================================ PALM THATCH
// uv: u = distance up-slope from the eave (m), v = along the eave (m)
// vdata: x seed, y age (0 golden .. 1 grey)
void vlgThatch(out VlgSurface s, vec3 Ng, vec2 uvm, vec4 data)
{
    float seed = data.x, age = data.y;
    vec2 tuv = vec2(uvm.y + vlgHash21(seed, 1.3) * 7.0, uvm.x);
    vec4 A = texture(vlgThatchA, tuv);
    vec4 N = texture(vlgThatchN, tuv);
    // macro variation: patches of newer / older thatch and rain streaks down the slope
    vec4 Gm = texture(vlgGrime, vec2(tuv.x * 0.23, tuv.y * 0.19) + seed);
    vec4 Gs = texture(vlgGrime, vec2(tuv.x * 0.5, tuv.y * 0.25) + seed * 1.7);

    float lum = dot(A.rgb, vec3(0.3, 0.59, 0.11));
    vec3 greyed = vec3(lum) * vec3(0.95, 0.9, 0.8);
    float ageL = clamp(age + (Gm.a - 0.5) * 0.9, 0.0, 1.0);
    vec3 col = mix(A.rgb, greyed, ageL * 0.8) * (Gm.a * 0.35 + 0.82) * (1.0 - ageL * 0.2);
    // the reference's thatch is a warmer olive-brown than the baked map's cool tan (S3 roof patch
    // reads 0.38,0.34,0.27 vs the port's 0.36,0.36,0.30)
    col *= vec3(1.13, 0.92, 0.80);
    col = col * (1.0 - Gs.r * 0.25) * (1.0 - Gs.b * 0.35);
    col = col * mix(1.0, N.a, 0.55);
    vec2 sT = vlgSlopeOf(N);

    s.albedo = col;
    s.normal = vlgPerturbNormal(vWorld, Ng, uvm, vec2(sT.y, sT.x));
    s.rough = N.b;
    s.metal = 0.0;
    s.ao = N.a;
    s.emissive = vec3(0.0);
}

// ============================================================================ HARD SURFACES + ROPE
// vdata: x seed, y rust (0..1), z metalness, w roughness; rope: w = 2 + rope radius
void vlgHard(out VlgSurface s, vec3 Ng, vec2 uv0, vec4 data)
{
    vec3 aTint = vColor.rgb;
    float seed = data.x, rustAmt = data.y;
    float isRope = step(1.5, data.w);
    vec2 off = vec2(vlgHash21(seed, 2.3), vlgHash21(seed, 8.9));
    vec2 tuv = uv0 + off;
    vec4 HA = texture(vlgHardA, tuv);
    vec4 HN = texture(vlgHardN, tuv);
    float hasRust = step(0.001, rustAmt);
    float thr = mix(0.95, 0.3, rustAmt);
    float rust = smoothstep(thr - 0.06, thr + 0.06, HA.r) * hasRust;
    vec3 base = aTint * (1.0 - HA.b * 0.2) * ((HA.r - 0.5) * 0.1 + 1.0);
    base = mix(base, vec3(0.3, 0.3, 0.29), HA.g * 0.55 * hasRust * (1.0 - rust));
    vec3 rustCol = mix(vec3(0.12, 0.045, 0.02), vec3(0.4, 0.17, 0.06), smoothstep(0.3, 0.9, HA.r));
    vec3 hardCol = mix(base, rustCol, rust) * mix(1.0, HN.a, 0.5);
    float hardRough = mix(clamp(data.w + (HN.b - 0.5) * 0.35 - HA.g * 0.15 * hasRust, 0.04, 1.0), 0.88, rust);
    vec2 hardS = vlgSlopeOf(HN) * (rust * 0.8 + 0.25);

    // rope: uvs normalised by the circumference so the three strands wrap seamlessly
    float ropeR = max(data.w - 2.0, 0.004);
    vec4 R = texture(vlgRope, uv0 / (ropeR * VLG_TAU) + vec2(data.x * 3.1, 0.0));
    vec3 ropeCol = aTint * mix(0.45, 1.25, R.r) * mix(1.0, R.g, 0.6);
    vec2 rn = R.ba * 2.0 - 1.0;
    vec2 ropeS = rn / sqrt(max(1.0 - dot(rn, rn), 0.04));

    VlgTidal td = vlgTidal(vWorld, mix(hardCol, ropeCol, isRope), mix(hardRough, 0.93, isRope));
    s.albedo = td.col;
    s.normal = vlgPerturbNormal(vWorld, Ng, uv0, mix(hardS, ropeS, isRope));
    s.rough = td.rough;
    s.metal = data.z * (1.0 - max(rust, td.wet)) * (1.0 - isRope);
    s.ao = mix(HN.a, R.g, isRope);
    s.emissive = vec3(0.0);
}

// ============================================================================ STONE
// uv in metres (u horizontal, v vertical from the bottom of the piece).
// vdata: x seed, y style (0 coursed rubble, 1 plaster over stone, 2 small rubble); tint = plaster colour
void vlgStone(out VlgSurface s, vec3 Ng, vec2 uv0, vec4 data)
{
    vec3 aTint = vColor.rgb;
    float seed = data.x, style = data.y;
    vec2 uvS = uv0;
    float isRubble = step(1.5, style);
    float isPlaster = vlgBand01(style, 1.0);
    vec2 off = vec2(vlgHash21(seed, 4.1), vlgHash21(seed, 7.7));
    vec2 tuv = uvS * mix(0.5, 0.8, isRubble) + off;
    vec4 A = texture(vlgStoneA, tuv);
    vec4 N = texture(vlgStoneN, tuv);
    // lime plaster: trowel marks from the paint film set, stains / dust from the grime map
    vec2 puv = uvS + off * 3.0;
    vec4 PN = texture(vlgPaintN, puv * vec2(0.7, 1.4));
    vec4 PA = texture(vlgGrime, puv * 0.5);

    // plaster survives where the baked plaster field is high; the plaster edge has thickness
    float pf = A.a + (PA.a - 0.5) * 0.12;
    float pm = smoothstep(0.3, 0.33, pf) * isPlaster;
    const float e = 1.0 / 1024.0;
    float gX = texture(vlgStoneA, tuv + vec2(e, 0.0)).a - texture(vlgStoneA, tuv - vec2(e, 0.0)).a;
    float gY = texture(vlgStoneA, tuv + vec2(0.0, e)).a - texture(vlgStoneA, tuv - vec2(0.0, e)).a;
    float pEdge = (1.0 - smoothstep(0.0, 0.03, abs(pf - 0.315))) * isPlaster;

    vec3 stoneCol = A.rgb * mix(vec3(1.0), aTint * 1.1, 0.15);
    vec3 plasterCol = aTint * (1.0 - PA.r * 0.3) * (1.0 - PA.b * 0.25) * ((PA.a - 0.5) * 0.16 + 1.0);
    plasterCol = plasterCol * mix(1.0, PN.a, 0.6) * ((PN.b - 0.5) * 0.12 + 1.0);
    vec3 col = mix(stoneCol * mix(1.0, N.a, 0.5), plasterCol, pm);
    // sand dust and splash dirt near the ground
    float low = 1.0 - smoothstep(0.05, 0.75, uvS.y);
    float dust = low * smoothstep(0.25, 0.7, PA.a) * 0.8;
    col = mix(col, vec3(0.46, 0.4, 0.3), dust);
    col = col * (1.0 - low * 0.18);

    vec2 sl = mix(vlgSlopeOf(N), vlgSlopeOf(PN) * 2.5, pm) + vec2(gX, gY) * pEdge * -6.0;
    s.albedo = col;
    s.normal = vlgPerturbNormal(vWorld, Ng, uv0, sl);
    s.rough = clamp(mix(N.b, PN.b * 0.3 + 0.66, pm) + dust * 0.05, 0.05, 1.0);
    s.metal = 0.0;
    s.ao = mix(N.a, PN.a, pm);
    s.emissive = vec3(0.0);
}

// ============================================================================ FABRIC (laundry)
void vlgFabric(out VlgSurface s, vec3 Ng, vec2 uvm, vec4 data)
{
    vec3 aTint = vColor.rgb;
    float seed = data.x;
    // cloth: woven canvas, sun faded
    float weave = (0.5 + 0.5 * sin(uvm.x * 900.0)) * (0.5 + 0.5 * sin(uvm.y * 900.0));
    float wf = 1.0 - smoothstep(0.0005, 0.002, fwidth(uvm.x));
    float fadeN = texture(vlgGrime, uvm * 0.8 + seed).a;
    vec3 clothCol = mix(aTint, aTint * 0.6 + vec3(0.3), fadeN * 0.5) * (weave * 0.12 * wf + 0.94);

    s.albedo = clothCol;
    s.normal = Ng;
    s.rough = 0.88;
    s.metal = 0.0;
    s.ao = 1.0;
    s.emissive = vec3(0.0);
}

// ============================================================================ NETS
// vdata: x seed, z mesh size (m); uv in metres. Reference nets are a blended knotted veil; the
// opaque forward pass approximates the coverage with a screen-space dither of the net map's R
// channel (close: strands read as cutouts; far: the mip average gives the ~0.4 veil).
void vlgNetMaterial(out VlgSurface s, vec3 Ng, vec2 uvm, vec4 data)
{
    vec3 aTint = vColor.rgb;
    float tile = max(data.z, 0.02) * 4.0;
    vec2 nuv = uvm / tile;
    vec4 Nt = texture(vlgNet, nuv);
    vec2 fwn = fwidth(nuv);
    float far = smoothstep(0.05, 0.1, max(fwn.x, fwn.y));
    vec2 nn = Nt.ba * 2.0 - 1.0;
    vec2 netS = nn / sqrt(max(1.0 - dot(nn, nn), 0.04)) * (1.0 - far);

    s.albedo = aTint * mix(0.5, 1.05, Nt.g) * mix(1.0, 0.85, far);
    s.normal = vlgPerturbNormal(vWorld, Ng, uvm, netS);
    s.rough = 0.9;
    s.metal = 0.0;
    s.ao = 1.0;
    s.emissive = vec3(0.0);
}

// ============================================================================ PROCEDURAL FALLBACK
// The pre-M1-E village look (wood.frag at the time of the split), keyed by the raw chunk id so a
// build without the village map drop keeps the old appearance. Returns the final colour (fog
// included) because it also has to reproduce wood.frag's unshadowed netting exception.
vec3 vlgFallback(vec3 N)
{
    vec3 albedo = vColor.rgb;
    if (vUv.z > 5.5)
    {
        // Netting: same unshadowed direct sun as the old wood.frag branch (thin sheet, shadow acne)
        float ndlN = max(dot(N, sunDir), 0.0);
        vec3 c = albedo * (twSkyAmbient(N) + sunColor * ndlN * TW_INV_PI);
        // ground bounce is irradiance/PI, so it multiplies the albedo (reference lighting.js:
        // `acc.indirectDiffuse += hookBounce(P,N) * diffuseColor`; same fix as wood.frag).
        c += albedo * twGroundBounce(N) * twCloudShadow(vWorld);
        return twFog(c, vWorld, fogDensity);
    }
    if (vUv.z < 0.5 || (vUv.z > 2.5 && vUv.z < 3.5))
    {
        // timber (mat 0) and thatch (mat 3, which the old mapping folded into timber)
        float grain = twFbm(vec2(vUv.x * 0.55, vUv.y * 22.0), 4);
        float rings = 0.5 + 0.5 * sin(vUv.y * 78.0 + grain * 9.0);
        float fibre = twFbm(vec2(vUv.x * 0.35, vUv.y * 120.0), 2);
        albedo *= 0.80 + 0.28 * grain;
        albedo *= 0.93 + 0.12 * rings;
        albedo *= 0.95 + 0.10 * fibre;
        if (N.z > 0.5)
        {
            float row = vWorld.y / 0.252;
            float f = fract(row);
            float gap = smoothstep(0.0, 0.055, f) * smoothstep(1.0, 0.945, f);
            float tone = 0.84 + 0.30 * twHash(vec2(floor(row), 17.3));
            albedo *= tone * mix(0.28, 1.0, gap);
        }
        albedo = mix(albedo, albedo * vec3(1.05, 1.02, 0.98), smoothstep(0.4, 1.0, N.z));
    }
    else if (vUv.z < 1.5 || (vUv.z > 3.5 && vUv.z < 5.5))
    {
        // painted boards (mat 1 hard, mat 4 stone, mat 5 fabric all folded here before)
        float n = twFbm(vec2(vUv.x * 0.9, vUv.y * 9.0), 3);
        albedo *= 0.92 + 0.16 * n;
    }
    else
    {
        // corrugated roof (mat 2)
        float s = 0.5 + 0.5 * sin(vUv.y * 34.0);
        float rust = smoothstep(0.55, 0.95, twFbm(vWorld.xy * 0.65 + 4.1, 3));
        albedo *= 0.86 + 0.22 * s;
        albedo = mix(albedo, vec3(0.20, 0.085, 0.045), rust * 0.45);
    }
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 ambient = twSkyAmbient(N);
    float sh = sampleShadow(vWorld, N, ndl);
    vec3 color = albedo * (ambient * mix(0.92, 1.0, sh) + sunColor * ndl * TW_INV_PI * sh);
    // ground bounce is irradiance/PI -> multiply the albedo (see the net branch above).
    color += albedo * twGroundBounce(N) * twCloudShadow(vWorld);
    return twFog(color, vWorld, fogDensity);
}

void main()
{
    vec3 Ng = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    vec3 N = Ng;

    if (vlgMaps < 0.5)
    {
        fragColor = vec4(vlgFallback(Ng), 1.0);
        return;
    }

    int mat = int(vUv.z + 0.5);
    VlgSurface s;
    s.albedo = vColor.rgb;
    s.normal = Ng;
    s.rough = 0.85;
    s.metal = 0.0;
    s.ao = 1.0;
    s.emissive = vec3(0.0);

    if (mat == 0) vlgWood(s, Ng, vUv.xy, vData);
    else if (mat == 1) vlgHard(s, Ng, vUv.xy, vData);
    else if (mat == 2) vlgRoofMetal(s, Ng, vUv.xy, vData);
    else if (mat == 3) vlgThatch(s, Ng, vUv.xy, vData);
    else if (mat == 4) vlgStone(s, Ng, vUv.xy, vData);
    else if (mat == 5) vlgFabric(s, Ng, vUv.xy, vData);
    else if (mat == 6) vlgNetMaterial(s, Ng, vUv.xy, vData);

    // nets: stochastic coverage cutout (see vlgNetMaterial).
    if (mat == 6)
    {
        float tile = max(vData.z, 0.02) * 4.0;
        vec2 nuv = vUv.xy / tile;
        vec4 Nt = texture(vlgNet, nuv);
        vec2 fwn = fwidth(nuv);
        float far = smoothstep(0.05, 0.1, max(fwn.x, fwn.y));
        // interleaved gradient noise (Jimenez): stable per pixel, no temporal churn
        vec2 sc = gl_FragCoord.xy;
        float ign = fract(fract(sc.x * 0.06711056 + sc.y * 0.00583715) * 52.9829189);
        float alpha = Nt.r * 0.95;
        float cut = mix(alpha, alpha * 1.3, far);
        if (cut < ign * 0.92 + 0.04) discard;
    }

    N = s.normal;
    vec3 color = vlgShade(s, N, V);
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
