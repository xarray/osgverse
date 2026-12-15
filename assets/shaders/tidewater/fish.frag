#version 330

// M2 (N3): fish shading, ported from reference/src/world/fish/FishMaterial.js (surface()):
// counter-shaded skin (baked per-vertex colour in vColor), overlapping scales in rows (colour,
// free-margin shadow, relief bump), the species markings (silver lateral band, grunt stripes,
// sergeant bars, yellowtail stripe + spots, jack dorsal stripe, grouper bars, ...), the lateral
// line, gill-cover creases, lips / maxilla / nostrils, the painted eye, the glossy eye dome, fin
// ray striping with translucency, rays (disc mottle) and the turtle shell, then the reference's
// guanine metal layer, iridescent grazing sheen and wet specular on the port's forward light
// paths: underwater (Beer-Lambert along the refracted sun ray + caustics + depth-tinted ambient,
// the same budget as terrain.frag / reef.frag / the previous fish shader) and above water (sun +
// sky; used by leaping mullet and, with TW_FISHABOVE=1, the bay fish seen through the surface).
//
// LOD cross-fade (reference LODFade.js): both levels of the switch band are drawn; this stage
// discards the complementary Bayer-4x4 cells (incoming keeps t < fade, outgoing keeps t >= fade)
// and the far fade-out keeps t < fade. TW_FISHLOD=0 disables it (single level, no far fade).
// TW_FISHMAT=0 restores the previous flat shading for A/B.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;   // baked linear counter-shaded skin (back / flank / belly / fin colour / eye)
in vec4 vData;    // u, part(+jaw), side/girth/ray, height fraction / ray coord
in vec4 vLocal;   // rest model frame: x lateral, y along body (+snout .. -tail), z up; w = pattern
in vec4 vInfo;    // seed, length (m), LOD cross-fade share, outgoing flag

uniform vec3 waterAbsorption;   // 1/m
uniform vec3 waterScattering;   // 1/m
uniform float fishMat;          // 1 = M2 material, 0 = previous flat path
uniform float fishLod;          // 1 = cross-fade dither on, 0 = hard LOD
// Per-species material table (one entry per pattern id; set from TwFishMat in fish.inc):
//   A = metal, irid, scales, scaleVis          B = lateral, arch, eyeY, eyeR
//   C = zEye, zOp, zMouth, body (local z)       D = mouthY, mouthTip
uniform vec4 fishTblA[21];
uniform vec4 fishTblB[21];
uniform vec4 fishTblC[21];
uniform vec4 fishTblD[21];

out vec4 fragColor;

// ------------------------------------------------------------------------- helpers
float fishHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float fishVnoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    vec2 w = f * f * (3.0 - 2.0 * f);
    float a = fishHash(i), b = fishHash(i + vec2(1.0, 0.0));
    float c = fishHash(i + vec2(0.0, 1.0)), d = fishHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, w.x), mix(c, d, w.x), w.y);
}
// smoothstep with arbitrary edge order (the reference WGSL uses descending edges in places;
// GLSL leaves those undefined, so everything goes through this)
float fss(float a, float b, float x)
{
    float t = clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
float fishBand(float x, float center, float width, float soft)
{
    return 1.0 - fss(width, width + soft, abs(x - center));
}
// posterior edge of the gill cover (local z) at height fraction h: convex backward, sweeping
// forward under the throat
float fishOpercleEdge(float zOp, float h)
{
    return zOp - 0.028 * (1.0 - h * h) + (1.0 - fss(-1.0, -0.35, h)) * 0.07;
}
float fishOpercleMask(float h)
{
    return fss(-0.98, -0.9, h) * (1.0 - fss(0.45, 0.62, h));
}
// eye colour: pupil, iris with radial streaks, dark rim (reference fishEyeCol; iris = linear RGB)
vec3 fishEyeCol(float r, float ang, vec3 irisC)
{
    float streak = sin(ang * 26.0) * 0.5 + 0.5;
    float irisL = dot(irisC, vec3(0.3, 0.59, 0.11));
    vec3 iris = irisC * min(1.0, 0.36 / max(irisL, 1e-3)) * mix(0.6, 1.05, streak)
              * (fss(0.55, 0.72, r) * 0.45 + 0.5);
    float ring = fss(0.8, 0.97, r);
    vec3 e = mix(iris, vec3(0.025, 0.025, 0.028), ring);
    e = mix(e, vec3(0.004, 0.005, 0.007), 1.0 - fss(0.5, 0.56, r));
    return e;
}
// linear iris colour of each pattern id (FishSpecies.js SPECIES[*].iris)
vec3 fishIris(float pattern)
{
    int p = int(pattern + 0.5);
    if (p == 0) return vec3(0.6867, 0.6867, 0.5271);   // silverside  d8d8c0
    if (p == 1) return vec3(0.0685, 0.1441, 0.3139);   // chromis     4a6a98
    if (p == 2) return vec3(0.5776, 0.3564, 0.0509);   // grunt       c8a040
    if (p == 3) return vec3(0.6867, 0.3915, 0.0284);   // yellowtail  d8a830
    if (p == 4) return vec3(0.0232, 0.0423, 0.1878);   // tang        2a3a78
    if (p == 5) return vec3(0.5271, 0.4342, 0.1170);   // sergeant    c0b060
    if (p == 6) return vec3(0.6308, 0.1441, 0.0509);   // wrasse      d06a40
    if (p == 7) return vec3(0.6308, 0.2747, 0.0284);   // parrot      d09030
    if (p == 8) return vec3(0.6308, 0.3564, 0.0144);   // angel       d0a020
    if (p == 9) return vec3(0.4781, 0.5271, 0.4342);   // barracuda   b8c0b0
    if (p == 11) return vec3(0.3185, 0.2542, 0.1170);  // grouper     9a8a60
    if (p == 14) return vec3(0.5776, 0.4781, 0.2747);  // mullet      c8b890
    if (p == 15) return vec3(0.6308, 0.6867, 0.5776);  // needlefish  d0d8c8
    if (p == 16) return vec3(0.5776, 0.5271, 0.3564);  // jack        c8c0a0
    if (p == 17) return vec3(0.5271, 0.5271, 0.4342);  // tarpon      c0c0b0
    if (p == 18) return vec3(0.1170, 0.1170, 0.0509);  // stingray    606040
    if (p == 19) return vec3(0.0509, 0.0509, 0.0509);  // eagleRay    404040
    if (p == 20) return vec3(0.0284, 0.0144, 0.0056);  // turtle      302010
    return vec3(0.6, 0.55, 0.4);
}
// Bayer 4x4 ordered-dither threshold in (0, 1); the pattern shifts every frame
float fishBayer4(vec2 pixel, float frame)
{
    ivec2 p = ivec2(pixel) + ivec2(int(frame) * 3, (int(frame) >> 2));
    int x0 = p.x & 1, x1 = (p.x >> 1) & 1, y0 = p.y & 1, y1 = (p.y >> 1) & 1;
    int v = ((x0 ^ y0) << 3) | (y0 << 2) | ((x1 ^ y1) << 1) | y1;
    return (float(v) + 0.5) / 16.0;
}
// Mikkelsen bump mapping (reference perturbNormalByHeight): dhdx / dhdy = dFdx / dFdy of the
// height in metres.
vec3 perturbNormalByHeight(vec3 P, vec3 N, float dhdx, float dhdy, float strength)
{
    vec3 dPdx = dFdx(P), dPdy = dFdy(P);
    vec3 r1 = cross(dPdy, N);
    vec3 r2 = cross(N, dPdx);
    float det = dot(dPdx, r1);
    vec3 grad = sign(det) * (dhdx * r1 + dhdy * r2) * strength;
    return normalize(abs(det) * N - grad);
}

void main()
{
    // ---- LOD cross-fade dither (reference lodFadeVisible) ------------------------------------
    if (fishLod > 0.5)
    {
        float t = fishBayer4(gl_FragCoord.xy, floor(time * 60.0));
        float fade = vInfo.z;
        bool outgoing = vInfo.w > 0.5;
        if (outgoing) { if (t < fade) discard; }
        else { if (t >= fade) discard; }
    }

    float depth = max(waterLevel - vWorld.z, 0.0);
    float dist = length(eyePos - vWorld);
    vec3 Ng = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);

    // ---- TW_FISHMAT=0: the previous flat path (A/B) -------------------------------------------
    if (fishMat < 0.5)
    {
        vec3 sigT = waterAbsorption + waterScattering;
        vec3 Ls = -refract(-sunDir, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
        float mu = max(Ls.z, 0.15);
        vec3 sunAtt = exp(-sigT * depth / mu);
        vec3 ambAtt = exp(-sigT * depth * 1.2) * 0.85 + vec3(0.0, 0.02, 0.04) * exp(-depth * 0.1);
        float ndl = max(dot(Ng, sunDir), 0.0);
        vec3 ambient = twSkyAmbient(Ng);
        float fp = length(fwidth(vWorld.xy));
        float caus = twCausticsUnderwater(vWorld.xy, max(depth, 1e-3), fp, dist);
        float sheen = pow(1.0 - max(dot(Ng, V), 0.0), 3.0) * 0.25;
        vec3 lit = ambient * ambAtt * (0.75 + 0.25 * clamp(Ng.z, 0.0, 1.0))
                 + sunColor * (ndl * TW_INV_PI + sheen * 0.35) * sunAtt * caus;
        vec3 color = vColor.rgb * lit;
        color = twFog(color, vWorld, fogDensity);
        fragColor = vec4(color, 1.0);
        return;
    }

    // ---- material inputs ---------------------------------------------------------------------
    float pattern = floor(vLocal.w + 0.5);
    int pat = int(pattern + 0.5);
    pat = clamp(pat, 0, 20);
    float seed = vInfo.x;
    float L = vInfo.y;
    vec4 TA = fishTblA[pat];
    vec4 TB = fishTblB[pat];
    vec4 TC = fishTblC[pat];
    vec4 TD = fishTblD[pat];
    float metalK = TA.x, iridK = TA.y, scales = TA.z, scaleVis = TA.w;
    float lateral = TB.x, arch = TB.y, eyeY = TB.z, eyeR = TB.w;
    float zEye = TC.x, zOp = TC.y, zMouth = TC.z, body = TC.w;
    float mouthY = TD.x, mouthTip = TD.y;

    float u = vData.x;
    float part = floor(vData.y + 0.01);
    float sd = vData.z;           // body: girth arc; fins: along the ray; eye: disc x; turtle: X
    float h = vData.w;            // body: height fraction; fins: ray coord; eye: disc y; turtle: Y
    float t = vData.z;            // reference names: fins t = along the ray, w = across the rays
    float w = vData.w;
    vec3 p = vLocal.xyz;          // x lateral, y along body, z up
    float z = p.y, y = p.z;
    float fwH = fwidth(vData.w);
    float fwW = fwH;
    float px = length(fwidth(vWorld));

    bool isBody = (part < 0.5);
    bool isFin = (part > 0.5 && part < 7.5);
    bool isEye = (part > 7.5 && part < 8.5);
    bool isMouth = (part > 8.5 && part < 9.5);
    bool isDisc = (part > 14.5 && part < 15.5);
    bool isWhip = (part > 15.5 && part < 16.5);
    bool isShell = (part > 16.5 && part < 17.5);
    bool isSkin = (part > 17.5 && part < 18.5);
    bool isFlipper = (part > 18.5);
    float bodyK = isBody ? 1.0 : 0.0;

    // ---- scales (rows of overlapping arcs; free-margin shadow + exposed field) ---------------
    float ss = max(scales, 0.004);
    float warp = (sin(z * 23.0 + sd * 31.0) * 0.35 + sin(z * 41.0 - sd * 17.0) * 0.25)
               * mix(1.0, 0.3, fss(0.015, 0.045, scales));
    float sa = (0.5 - z) / ss + warp;
    float sb = sd / (ss * 0.8) + warp * 0.6;
    float rowI = floor(sb);
    float fb = fract(sb) * 2.0 - 1.0;
    float sf = fract(sa + rowI * 0.5 + fb * fb * 0.32);
    float sfade = (1.0 - fss(0.25, 0.7, px / (ss * L))) * (scales > 0.001 ? 1.0 : 0.0);

    float rough = 0.4, metalness = 0.0, transl = 0.0, specA = 0.5;
    vec3 c = vColor.rgb;

    // ---- counter-shading / guanine weight (the base gradient is baked in vColor) -------------
    float tBack = fss(0.2, 0.75, h);
    float tBelly = 1.0 - fss(-0.7, -0.1, h);
    float silver = 1.0 - tBack * 0.75;
    metalness = metalK * silver * bodyK;
    rough = 0.4;
    {
        float scaleShade = fss(0.3, 0.9, sf) * sfade * scaleVis;
        float pocket = fss(0.88, 0.97, sf) * (1.0 - fss(0.97, 1.0, sf)) * sfade * scaleVis;
        float cellK = (fishHash(vec2(floor(sa + floor(sb) * 0.5), floor(sb))) - 0.5) * 0.1 * sfade * scaleVis;
        c *= mix(1.0, 0.96 + scaleShade * 0.07 - pocket * mix(0.14, 0.06, metalK) + cellK, bodyK);
    }
    float n1 = fishVnoise(vec2(z, y) * 38.0 + seed * 17.0);
    float n2 = fishVnoise(vec2(z, sd) * 11.0 + seed * 5.0);
    c *= mix(1.0, n1 * 0.14 + 0.93, bodyK);
    c *= mix(1.0, n2 * 0.2 + 0.9, bodyK);
    rough = mix(rough, rough * mix(0.8, 1.25, n2), bodyK);

    // ---- fins: ray-striped membranes, darker toward the edge (base gradient is baked) --------
    if (isFin && part != 7.0)
    {
        float rd = abs(fract(w + 0.5) - 0.5);
        float rayW = (part > 1.5 && part < 2.5) ? 0.10 : 0.06;   // spiny dorsal
        float ray = (1.0 - fss(rayW, fwW * 1.2 + rayW + 0.04, rd)) * (1.0 - fss(0.2, 0.6, fwW));
        c *= mix(0.9, 1.08, ray);
        transl = mix(0.8, 0.55, ray) * (fss(0.0, 0.3, t) * 0.4 + 0.6);
        if (part == 5.0 || part == 6.0) { c *= mix(0.9, 1.06, fss(0.2, 1.0, t)); transl *= 0.45; }
        rough = 0.4;
    }

    // ---- species markings --------------------------------------------------------------------
    if (pat == 0)
    {
        // silverside: silver lateral band with a dark upper edge
        float bandK = fishBand(h, 0.02, 0.1, fwH + 0.05) * bodyK;
        c = mix(c, vec3(0.78, 0.82, 0.84), bandK * 0.8);
        c = mix(c, vec3(0.12, 0.2, 0.2), fishBand(h, 0.14, 0.015, fwH + 0.02) * bodyK * 0.6);
        metalness += bandK * 0.25;
    }
    else if (pat == 1)
    {
        // chromis: dark margins on the tail lobes, azure line from the snout through the eye
        if (part > 3.5 && part < 4.5)
            c = mix(c, vec3(0.01, 0.015, 0.03), fss(5.5, 7.5, abs(w - 8.0)));
        float lineK = fishBand(y - (z - zEye) * 0.35, eyeY + 0.015, 0.004, 0.003)
                    * fss(zEye - 0.02, zEye + 0.05, z) * bodyK;
        c = mix(c, vec3(0.3, 0.6, 0.95), lineK * 0.7);
    }
    else if (pat == 2)
    {
        // French grunt: yellow with oblique blue-silver stripes; bluestriped grunt: straight blue
        float blue = fract(seed * 3.7) < 0.4 ? 1.0 : 0.0;
        float above = fss(0.35, 0.45, h);
        float slope = mix(mix(0.45, 0.0, above), 0.0, blue);
        float sv = sin((y - z * slope) * mix(150.0, 190.0, blue));
        float stripe = fss(0.45, 0.8, sv) * bodyK * (1.0 - tBelly * 0.7);
        vec3 lineC = mix(vec3(0.52, 0.6, 0.7), vec3(0.12, 0.26, 0.55), blue);
        c = mix(c, lineC, stripe * mix(0.7, 0.9, blue));
    }
    else if (pat == 3)
    {
        // yellowtail: yellow stripe from the snout widening into the tail, yellow spots
        float wS = mix(0.006, 0.035, fss(0.1, -0.25, z));
        float stripe = fishBand(y - 0.004, 0.0, wS, 0.004) * bodyK;
        vec2 qq = vec2(z, y) * 70.0;
        vec2 cell = floor(qq);
        vec2 jj = (vec2(fishHash(cell + 3.1), fishHash(cell + 7.7)) - 0.5) * 0.5;
        float rr = fishHash(cell + 1.3) * 0.14 + 0.1;
        float spots = (1.0 - fss(rr, rr + 0.12, length(fract(qq) - 0.5 - jj)))
                    * step(0.4, fishHash(cell + seed)) * tBack * bodyK;
        c = mix(c, vec3(0.85, 0.62, 0.05), max(stripe, spots * 0.8));
        if (part > 3.5 && part < 4.5) c = mix(c, vec3(0.86, 0.66, 0.06), 1.0);
    }
    else if (pat == 4)
    {
        // tang: fine dark wavy lines, pale scalpel at the tail base
        float lines = fss(0.75, 0.95, sin(y * 170.0 + z * 30.0 + n1 * 3.0)) * 0.3 * bodyK;
        c *= 1.0 - lines;
        float spine = (1.0 - fss(0.01, 0.02, length(vec2(z + 0.27, y * 1.5)))) * bodyK;
        c = mix(c, vec3(0.85, 0.8, 0.55), spine);
    }
    else if (pat == 5)
    {
        // sergeant major: five black bars from behind the head to the tail stalk + a dark spot at
        // the pectoral base
        float barsP = fss(0.45, 0.7, sin((z - 0.215) * 52.0 + 1.57)) * fss(-0.29, -0.24, z)
                    * (1.0 - fss(0.225, 0.26, z));
        float sixth = fishBand(z, -0.33, 0.012, 0.01) * 0.4;
        float bars = max(barsP, sixth) * (1.0 - tBelly * 0.8);
        float barsK = isBody ? 0.92 : (isFin ? 0.4 : 0.0);
        c = mix(c, vec3(0.02, 0.02, 0.03), bars * barsK);
        float pecSpot = (1.0 - fss(0.012, 0.02, length(vec2(z - zOp + 0.03, y + 0.005)))) * bodyK;
        c = mix(c, vec3(0.03, 0.035, 0.05), pecSpot * 0.8);
    }
    else if (pat == 6)
    {
        // bluehead wrasse: yellow initial phase with a dark midlateral stripe; blue-headed males
        float male = fract(seed * 7.1) < 0.15 ? 1.0 : 0.0;
        float stripe = fishBand(h, 0.05, 0.1, fwH + 0.04) * bodyK * fss(0.25, 0.1, z);
        vec3 female = mix(c, vec3(0.04, 0.04, 0.03), stripe * 0.9);
        float head = fss(0.12, 0.17, z);
        float collar = fishBand(z, 0.13, 0.012, 0.006);
        vec3 maleC = mix(mix(vec3(0.1, 0.42, 0.28), vec3(0.05, 0.14, 0.62), head),
                         vec3(0.02, 0.02, 0.02), collar * bodyK);
        c = mix(female, maleC, male);
    }
    else if (pat == 7)
    {
        // parrotfish: green with pink/orange marks, yellow spot on the gill cover (stoplight) or
        // blue-green with orange-pink mouth marks (queen)
        float queen = fract(seed * 4.3) < 0.4 ? 1.0 : 0.0;
        vec3 base = mix(vec3(0.1, 0.42, 0.26), vec3(0.06, 0.34, 0.42), queen);
        c = mix(c, base * mix(0.8, 1.1, fss(0.3, 0.9, sf) * sfade * scaleVis), bodyK * 0.75);
        float mark = fishBand(y - (z - 0.3) * 0.4, -0.03, 0.008, 0.008) * fss(0.18, 0.35, z) * bodyK;
        c = mix(c, mix(vec3(0.85, 0.45, 0.32), vec3(0.75, 0.42, 0.28), queen), mark);
        float spot = (1.0 - fss(0.01, 0.02, length(vec2(z - zOp - 0.02, y - 0.05)))) * bodyK;
        c = mix(c, vec3(0.88, 0.72, 0.12), spot * (1.0 - queen));
    }
    else if (pat == 8)
    {
        // French angelfish: black with yellow scale rims, yellow face and eye ring
        float rims = fss(0.72, 0.95, sf) * max(sfade, 0.35) * bodyK;
        c = mix(c, vec3(0.62, 0.48, 0.06), rims * 0.6);
        float face = fss(0.4, 0.43, z) * bodyK;
        c = mix(c, vec3(0.55, 0.45, 0.2), face * 0.6);
        float er0 = length(vec2(z - zEye, y - eyeY)) / eyeR;
        float ringA = fss(1.05, 1.2, er0) * (1.0 - fss(1.45, 1.65, er0)) * bodyK;
        c = mix(c, vec3(0.7, 0.52, 0.06), ringA * 0.85);
    }
    else if (pat == 9)
    {
        // barracuda: dark oblique bars on the upper flank, black blotches on the lower rear flank
        float bars = fss(0.35, 0.8, sin(z * 58.0 + h * 1.5 + n1)) * fss(0.2, 0.55, h) * bodyK;
        c *= 1.0 - bars * 0.45;
        float bl = fss(0.6, 0.78, n2) * fss(0.1, -0.25, z) * (1.0 - fss(-0.3, 0.2, h)) * bodyK;
        c = mix(c, vec3(0.03, 0.03, 0.035), bl * 0.9);
        if (part > 3.5 && part < 4.5)
            c = mix(c, vec3(0.75, 0.78, 0.8), fss(0.85, 1.0, t) * fss(5.0, 7.0, abs(w - 8.0)));
    }
    else if (pat == 11)
    {
        // Nassau grouper: dark brown bars, a band through the eye, a black saddle on the tail stalk
        float zz = 0.5 - z;
        float wob = (n2 - 0.5) * 0.03;
        float bars = fss(0.2, 0.6, sin((zz + wob) * 34.0 - 1.2)) * fss(0.3, 0.38, zz)
                   * fss(0.86, 0.78, zz) * (1.0 - tBelly * 0.85);
        float stripe = fishBand(y - eyeY - (z - zEye) * 0.25, 0.0, 0.008, 0.006)
                     * fss(zEye - 0.08, zEye, z) * fss(0.5, 0.45, z);
        float saddle = fss(0.4, 0.7, h) * fishBand(zz, 0.8, 0.025, 0.01);
        float spots = fss(0.72, 0.85, fishVnoise(vec2(z, y) * 160.0 + seed * 3.0))
                    * fss(zEye - 0.12, zEye, z);
        float dark = max(max(bars * 0.85, stripe * 0.85), max(saddle, spots * 0.7)) * bodyK;
        c = mix(c, vec3(0.13, 0.085, 0.05), dark);
        float pale = fss(0.86, 0.93, fishVnoise(vec2(z, y) * 150.0 + 9.0)) * bodyK * 0.2;
        c = mix(c, vec3(0.85, 0.8, 0.72), pale);
    }
    else if (pat == 14)
    {
        // mullet: faint dark stripes along the scale rows of the upper flank
        float lines = fss(0.7, 0.95, sin(sd * 280.0)) * fss(-0.1, 0.3, h) * bodyK * 0.25;
        c *= 1.0 - lines;
    }
    else if (pat == 15)
    {
        // needlefish: dark blue lateral stripe, dark beak
        float stripe = fishBand(h, 0.0, 0.06, fwH + 0.05) * bodyK;
        c = mix(c, vec3(0.12, 0.25, 0.45), stripe * 0.6);
        c = mix(c, vec3(0.12, 0.16, 0.16), fss(0.32, 0.36, z) * bodyK * 0.7);
    }
    else if (pat == 16)
    {
        // bar jack: black stripe along the dorsal base into the lower tail lobe, electric blue
        float top = fishBand(h, 0.82, 0.06, fwH + 0.05) * fss(0.2, 0.05, z) * bodyK;
        float blue = fishBand(h, 0.68, 0.05, fwH + 0.05) * fss(0.2, 0.05, z) * bodyK;
        c = mix(c, vec3(0.15, 0.45, 0.9), blue * 0.5);
        c = mix(c, vec3(0.02, 0.03, 0.05), top * 0.85);
        if (part > 3.5 && part < 4.5)
            c = mix(c, vec3(0.02, 0.03, 0.05), fss(7.5, 5.5, w) * fss(0.1, 0.3, t) * 0.8);
    }
    else if (pat == 17)
    {
        // tarpon: huge scales with dark edges
        float rims = fss(0.8, 0.97, sf) * sfade * bodyK;
        c *= 1.0 - rims * 0.35;
    }

    // ---- lateral line (a row of pores along a dark line) -------------------------------------
    {
        float hl = lateral + arch * (1.0 - fss(0.12, 0.55, u));
        float lineK = fishBand(h, hl, fwH * 0.5 + 0.012, fwH + 0.008) * bodyK
                    * fss(0.18, 0.25, u) * (1.0 - fss(0.8, 0.9, u));
        c *= 1.0 - lineK * 0.3;
    }

    // ---- gill cover edge / preopercle (dark creases) -----------------------------------------
    {
        float zE = fishOpercleEdge(zOp, h);
        float dOp = z - zE;
        float onOp = fishOpercleMask(h) * bodyK;
        float crease = (1.0 - fss(0.0015, 0.004, abs(dOp))) * onOp;
        c *= 1.0 - crease * 0.45;
        float pre = (1.0 - fss(0.001, 0.003, abs(dOp - 0.04))) * onOp * (1.0 - fss(0.2, 0.6, h));
        c *= 1.0 - pre * 0.2;
    }

    // ---- lips, upper jaw bone edge, nostrils --------------------------------------------------
    {
        float hz = zMouth;
        float hy = mouthY;
        float tipY = mouthTip;
        float mt = clamp((z - hz) / max(0.5 - hz, 1e-3), 0.0, 1.0);
        float yLip = mix(hy, tipY, mt);
        float lips = (1.0 - fss(0.0015, 0.0035, abs(y - yLip))) * step(hz - 0.004, z) * bodyK;
        c *= 1.0 - lips * 0.55;
        float maxZ = hz + 0.006 - (y - hy) * 0.35;
        float maxilla = (1.0 - fss(0.001, 0.0025, abs(z - maxZ))) * fss(hy - 0.002, hy + 0.002, y)
                      * fss(hy + 0.04, hy + 0.025, y) * bodyK;
        c *= 1.0 - maxilla * 0.3;
        float nostril = (1.0 - fss(0.1, 0.2, length(vec2(z - zEye - eyeR * 1.7, y - eyeY - eyeR * 0.25)) / eyeR))
                      * bodyK;
        c *= 1.0 - nostril * 0.6;
    }

    // ---- painted eye (under the dome where there is one) -------------------------------------
    {
        float er = length(vec2(z - zEye, y - eyeY)) / eyeR;
        float painted = (1.0 - fss(0.95, 1.1, er)) * bodyK;
        c = mix(c, fishEyeCol(er, atan(y - eyeY, z - zEye), fishIris(pattern)), painted);
        metalness *= 1.0 - painted;
    }

    // ---- eye dome / mouth / rays / turtle ----------------------------------------------------
    if (isEye)
    {
        float r = length(vec2(t, w));
        c = fishEyeCol(r, atan(w, t), fishIris(pattern));
        c = mix(c, c * 0.6, fss(0.93, 1.0, r));
        rough = 0.04;
        specA = 1.0;
        metalness = 0.0;
    }
    else if (isMouth)
    {
        vec3 lip = (pat == 2) ? vec3(0.6, 0.08, 0.06) : vec3(0.5, 0.3, 0.3);
        c = mix(lip, vec3(0.03, 0.012, 0.012), fss(0.05, 0.85, t));
        metalness = 0.0;
        rough = 0.35;
    }
    else if (isDisc || isWhip)
    {
        // rays: sandy finely mottled back (stingray) or black with white rings (eagle ray)
        float top = h > 0.0 ? 1.0 : 0.0;
        float mottle = fishVnoise(vec2(p.x, p.y) * 60.0) * 0.25 + n2 * 0.2 + 0.7;
        vec3 dorsal = c * mottle;
        if (pat == 19)
        {
            vec2 qq = vec2(p.x, p.y) * 20.0;
            vec2 cell = floor(qq);
            vec2 jit = (vec2(fishHash(cell + 1.7), fishHash(cell + 5.3)) - 0.5) * 0.4;
            float rad = fishHash(cell + 9.1) * 0.14 + 0.12;
            float ring = abs(length(fract(qq) - 0.5 - jit) - rad);
            float spots = (1.0 - fss(0.035, 0.075, ring)) * step(0.45, fishHash(cell));
            dorsal = mix(dorsal, vec3(0.75, 0.78, 0.8), spots * 0.85);
        }
        c = mix(c, dorsal, top);
        metalness = 0.0;
        rough = 0.55;
        specA = 0.35;
    }
    else if (isShell)
    {
        // green turtle shell: scutes with dark seams and radiating olive / brown / amber streaks
        float X = t, Y = w;
        float ax = abs(X);
        float rr = length(vec2(X, Y));
        float yc = Y + ax * ax * 0.25;
        float dYv = min(min(abs(yc + 0.42), abs(yc + 0.02)), min(abs(yc - 0.36), abs(yc - 2.0)));
        float dYc = min(min(abs(yc + 0.58), abs(yc + 0.22)), min(abs(yc - 0.14), abs(yc - 0.5)));
        float dY = (ax < 0.3) ? dYv : dYc;
        float dX = abs(ax - 0.3);
        float marg = rr > 0.84 ? 1.0 : 0.0;
        float angle = atan(Y, X);
        float dM = min(abs(rr - 0.84), abs(fract(angle * 3.8197) - 0.5) * 0.25);
        float seam = min(mix(min(dY, dX), dM, marg), abs(rr - 0.84));
        float streak = sin(atan(yc - (floor(yc * 2.8) + 0.5) / 2.8, X - sign(X) * 0.55) * 11.0 + n2 * 6.0) * 0.5 + 0.5;
        float blotch = fss(0.45, 0.8, fishVnoise(vec2(X, Y) * 9.0));
        vec3 shell = c * (0.72 + 0.55 * (streak * 0.55 + blotch * 0.45));
        shell = mix(shell, vec3(0.2, 0.14, 0.06), fss(0.6, 0.9, n1) * 0.4);
        shell *= mix(0.45, 1.0, fss(0.003, 0.012, seam));
        c = shell;
        metalness = 0.0;
        rough = 0.35;
    }
    else if (isSkin || isFlipper)
    {
        // scaly grey-brown skin with pale scale margins
        vec2 qq = vec2(p.x + p.y, p.z) * 55.0;
        float rowS = floor(qq.y);
        vec2 q2 = qq + vec2(rowS * 0.5, 0.0);
        vec2 ff = fract(q2) - 0.5;
        float scale = fss(0.32, 0.47, max(abs(ff.x), abs(ff.y)));
        float tone = fishHash(floor(q2)) * 0.35 + 0.8;
        c *= tone * mix(0.78, 1.05, scale * 0.45);
        metalness = 0.0;
        rough = 0.5;
    }

    // ---- iridescent sheen on silvery skin at grazing angles ----------------------------------
    float cosV = clamp(abs(dot(Ng, V)), 0.0, 1.0);
    float irid = iridK * bodyK * silver * (1.0 - cosV);
    vec3 hueA = vec3(0.55, 0.95, 0.8), hueB = vec3(0.95, 0.6, 1.0);
    c = mix(c, c * mix(hueA, hueB, cosV) * 1.25, irid * 0.6);

    // ---- relief: scales / gill cover / fin rays, bump normal ---------------------------------
    vec3 N = Ng;
    {
        float bumpH = 0.0;
        if (isBody)
        {
            float sc = fss(0.0, 0.9, sf) * (1.0 - fss(0.9, 1.0, sf)) * sfade * scaleVis;
            float zE = fishOpercleEdge(zOp, h);
            float op = fss(-0.004, 0.004, z - zE) * fishOpercleMask(h);
            bumpH = (sc * 0.0016 + op * 0.0025) * L;
        }
        else if (isFin)
        {
            float rd = abs(fract(w + 0.5) - 0.5);
            float ray = (1.0 - fss(0.0, 0.25, rd)) * 0.0004;
            bumpH = ray * L;
        }
        if (bumpH != 0.0)
            N = perturbNormalByHeight(vWorld, Ng, dFdx(bumpH), dFdy(bumpH), 1.0);
    }

    // ---- lighting -----------------------------------------------------------------------------
    // underwater: Beer-Lambert along the refracted sun ray + caustics + depth-tinted ambient (the
    // port's underwater budget, same as terrain / reef); above water (leaping fish, TW_FISHABOVE):
    // the scene's sun + sky. `under` = the camera is under the surface AND the fragment is below it.
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 ambient = twSkyAmbient(N);
    float eyeUnder = (underwater > 0.5) ? 1.0 : 0.0;
    float below = (vWorld.z < waterLevel) ? 1.0 : 0.0;
    float under = eyeUnder * below;
    vec3 sigT = waterAbsorption + waterScattering;
    vec3 Ls = -refract(-sunDir, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
    float mu = max(Ls.z, 0.15);
    vec3 sunAtt = exp(-sigT * depth / mu);
    vec3 ambAtt = exp(-sigT * depth * 1.2) * 0.85 + vec3(0.0, 0.02, 0.04) * exp(-depth * 0.1);
    float fp = length(fwidth(vWorld.xy));
    float caus = 1.0;
    if (under > 0.5) caus = twCausticsUnderwater(vWorld.xy, max(depth, 1e-3), fp, dist);
    vec3 sunL = sunColor * mix(vec3(1.0), sunAtt * caus, under);
    vec3 ambL = ambient * mix(vec3(1.0), ambAtt, under);
    float upK = 0.75 + 0.25 * clamp(N.z, 0.0, 1.0);

    float NdV = max(dot(N, V), 0.0);
    float NdL = max(ndl, 0.0);
    // diffuse (the previous shader's underwater budget, kept so the fish do not shift against the
    // calibrated reef / seabed): ambient * depth-tint * up-facing factor + sun * N.L / pi
    vec3 lit = ambL * upK * 0.86 + sunL * NdL * TW_INV_PI;
    vec3 color = c * lit * mix(1.0, 0.72, clamp(metalness * 1.6, 0.0, 1.0));

    // wet / guanine specular: GGX (alpha = rough^2), F0 dielectric 0.04 blended toward the albedo
    // on silvery (guanine) skin; the eye dome is glossy (rough 0.04, spec 1)
    {
        vec3 F0 = mix(vec3(0.04), c * 1.6 + 0.05, clamp(metalness * 1.6, 0.0, 1.0));
        float alpha = max(rough * rough, 0.002);
        float a2 = alpha * alpha;
        vec3 H = normalize(sunDir + V);
        float NdH = max(dot(N, H), 0.0);
        float VdH = max(dot(V, H), 0.0);
        float dd = NdH * NdH * (a2 - 1.0) + 1.0;
        float D = a2 / (3.14159265 * dd * dd + 1e-5);
        float k = (rough + 1.0); k = k * k / 8.0;
        float G1L = NdL / (NdL * (1.0 - k) + k);
        float G1V = NdV / (NdV * (1.0 - k) + k);
        vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdH, 5.0);
        vec3 specL = sunL * (D * G1L * G1V * F / max(4.0 * NdL * NdV, 1e-3)) * NdL;
        color += specL * specA * 0.55;
        // environment sheen: the sky / water ambient reflected at grazing angles (wet skin)
        float fres = pow(1.0 - NdV, 5.0);
        color += ambL * (F0 + (1.0 - F0) * fres) * (0.35 + 0.65 * clamp(metalness * 2.0, 0.0, 1.0)) * 0.55;
    }

    // translucent fins / thin tissue lit from behind (reference translucency = albedo * transl * 0.5)
    {
        float back = pow(max(dot(-N, sunDir), 0.0), 1.5) * 0.8 + 0.2;
        color += sunL * c * transl * 0.5 * back;
    }

    // a little in-scatter / rim on the body at grazing angles (the old fish sheen, kept modest)
    {
        float sheen = pow(1.0 - NdV, 3.0);
        color += sunL * (0.035 + 0.10 * clamp(metalness * 2.0, 0.0, 1.0)) * sheen;
    }

    // M2 local lights / flashlight (shaderlib twLocalLights, added by m2-night; zero in daylight
    // with no local lights, so the daytime calibration is unchanged)
    color += twLocalLights(vWorld, N, V, c, rough);

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
