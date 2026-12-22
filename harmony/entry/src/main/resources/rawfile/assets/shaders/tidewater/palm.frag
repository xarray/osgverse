#version 330

// Palm / young palm / broadleaf / pandanus foliage. Material id rides on the texture
// coordinate's z:
//   0 palm bark, 1 coconut frond, 2 old broad-leaf strip (TW_BROADLEAF=0), 3 banana
//   (pseudostem + torn blades), 4 pandanus strap, 5 coconut, 6 monstera, 7 elephant ear,
//   8 heliconia leaf, 9 heliconia bract, 10 strelitzia leaf, 11 bird-of-paradise flower part,
//   12 far palm trunk, 13 far palm frond (TW_PALMFAR low-poly LOD).
//
// Colour and translucency are the reference's (VegMaterials.js):
//   * the sRGB palette is linearised exactly like VegNodes.C();
//   * the coconut frond mask is vegPlantMask's frond branch (95 narrow leaflets per side,
//     irregular gaps, torn runs, split tips, widening when sub-pixel) and its colour is
//     vegPlantAlbedo's frond branch;
//   * the trunk is a port of vegPalmBark (ring scars, fissures, weathering, lichen, damp base,
//     fibre boot under the crown); M1 Wave 5 also returns its relief height so the trunk normal
//     is the reference's finite-difference height bump (rings/fissures/roots/fibres), faded
//     10-32 m, instead of only the old relief texture;
//   * banana: vegPlantMask part 3 (torn strips, ragged edge, shredded dead leaves) and the
//     vegPlantAlbedo part 3 branches (pseudostem sheaths + blade with midrib / veins / dry edges);
//   * monstera / elephant ear / heliconia / strelitzia: vegBroadShape (outline, monstera slits +
//     fenestrations, paddle tears, bract / flower shapes), vegBroadAlbedo and vegBroadStem
//     (VegMaterials.js:100-253);
//   * translucency is vegTranslucency: tint * back * forward * strength, multiplied by the
//     shadowed sun colour, never added unshadowed.
//
// Distance LOD (reference Vegetation.js:86-92): BANANA_FADE [100,120] m, BROAD_FADE [85,105] m,
// and the near/far palm cross-fade at 112-128 m (PALM_NEAR 120, VEG_LOD_BAND 0.12). The fade is
// a screen-space Bayer dither evaluated against the real eye distance, so a plant built for one
// review camera still disappears at the reference distance from another view.

uniform sampler2D barkNormal;
uniform sampler2D frondAlbedo;   // pandanus strap path samples the old frond map
uniform sampler2D leafBroad;     // old broad strips (TW_BROADLEAF=0)

uniform float shadowDisable;
uniform float palmLod;           // 1: near/far palm dither active (TW_PALMFAR)
uniform vec2 lodFade;            // (start, end) of the near/far palm dither band, metres

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in float vHeight;
in vec3 vUv;

out vec4 fragColor;

// ============================================================================ helpers
// linear colour of an sRGB hex (VegNodes.C / three's Color)
vec3 twHex(int h)
{
    vec3 c = vec3(float((h >> 16) & 255), float((h >> 8) & 255), float(h & 255)) / 255.0;
    return mix(c * 0.0773993808, pow(c * 0.9478672986 + 0.0521327014, vec3(2.4)),
               step(vec3(0.04045), c));
}
float twHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Port of VegMaterials.vegPalmBark: albedo + relief height (m) for the trunk bump.
// y: height along the stem (m), a: 0..1 around, H: stem height.
vec3 vegPalmBark(float y, float a, float H, float seed, float iv, out float hd)
{
    float A = a * 6.2832;
    float ca = cos(A), sa = sin(A);
    float yn = y / max(H, 0.1);
    // rings: phase grows faster toward the crown, jittered per ring band and around the trunk
    float wob = (twNoise(vec2(ca * 1.3 + y * 0.35, sa * 1.3 + seed * 9.0)) - 0.5) * 0.7
              + sin(A * 2.0 + y * 1.1 + seed * 5.0) * 0.1;
    float phase = y * mix(8.5, 11.0, iv) + pow(yn, 2.2) * H * 5.5
                + twNoise(vec2(y * 0.8, seed * 7.3)) * 3.2
                + twNoise(vec2(y * 3.1, seed * 2.9)) * 0.9 + wob;
    float k0 = floor(phase);
    float phaseR = phase + (twNoise(vec2(a * 38.0, k0 * 2.3 + seed * 5.0)) - 0.5) * 0.22;
    float k = floor(phaseR);
    float fr = phaseR - k;
    float rk = twHash12(vec2(k, seed * 13.7));
    float gw = mix(0.05, 0.14, rk);
    float groove = (smoothstep(gw, 0.0, fr) + smoothstep(1.0 - gw * 0.6, 1.0, fr))
                 * mix(0.45, 1.0, twHash12(vec2(k * 1.3, seed * 3.1)));
    float ridge = smoothstep(0.07, 0.15, fr) * smoothstep(0.45, 0.16, fr);
    float amp = smoothstep(0.28, 0.6, twNoise(vec2(ca * 1.8 + k * 3.17, sa * 1.8 + k * 1.71 + seed * 11.0))) * 0.75 + 0.25;
    // short broken vertical fissures
    float nf = twNoise(vec2(a * 54.0, y * 1.6 + seed * 41.0));
    float nf2 = twNoise(vec2(a * 110.0, y * 3.4 + seed * 29.0));
    float segA = smoothstep(0.45, 0.62, twNoise(vec2(a * 30.0, y * 4.5 + seed * 9.0)));
    float segB = smoothstep(0.5, 0.66, twNoise(vec2(a * 60.0 + 3.7, y * 9.0 + seed * 21.0)));
    float crack = max(smoothstep(0.09, 0.0, abs(nf - 0.5)) * segA,
                      smoothstep(0.06, 0.0, abs(nf2 - 0.5)) * segB * 0.7);
    float plate = twNoise(vec2(a * 24.0, y * 3.5 + seed * 17.0));
    float blotch = twNoise(vec2(a * 6.0, y * 0.4 + seed * 13.0));
    // grey-brown bark weathering to silver-grey, per palm
    vec3 bark = mix(twHex(0x5e554a), twHex(0xa49a88),
                    clamp(blotch * 0.55 + plate * 0.25 + (iv - 0.5) * 0.5 + yn * 0.15, 0.0, 1.0));
    // warmer tan on some trees and in patches, dark weathered blotches
    bark = mix(bark, bark * vec3(1.12, 1.0, 0.82),
               clamp((twNoise(vec2(a * 4.0, y * 0.25 + seed * 31.0)) - 0.4) * 2.0, 0.0, 1.0) * iv);
    bark *= mix(1.0, 0.72, smoothstep(0.6, 0.8, twNoise(vec2(a * 5.0, y * 0.7 + seed * 43.0))));
    // fine mottling and pale sun-bleached patches
    float mott = twNoise(vec2(a * 90.0, y * 80.0 + seed * 7.0)) * 0.6
               + twNoise(vec2(a * 35.0, y * 30.0 + seed * 3.0)) * 0.4;
    bark *= (mott * 0.45 + 0.78) * (plate * 0.25 + 0.88);
    bark = mix(bark, twHex(0xb3ad9f),
               smoothstep(0.55, 0.75, twNoise(vec2(a * 8.0, y * 1.3 + seed * 61.0))) * 0.35 * (1.0 - yn * 0.5));
    bark *= mix(1.0, 0.7, groove * amp) * (ridge * amp * 0.1 + 1.0) * mix(1.0, 0.5, crack);
    // lichen: pale grey-green crusts and white spots; darker rain streaks
    float lic = smoothstep(0.6, 0.72, twNoise(vec2(a * 9.0, y * 2.1 + seed * 23.0))
                           + (twNoise(vec2(a * 31.0, y * 7.0)) - 0.5) * 0.3) * smoothstep(0.9, 0.2, yn);
    bark = mix(bark, mix(twHex(0x8e917f), twHex(0xa9a799), plate), lic * 0.5);
    float streak = smoothstep(0.62, 0.8, twNoise(vec2(a * 16.0, y * 0.12 + seed * 5.0))) * smoothstep(1.0, 0.6, yn);
    bark *= 1.0 - streak * 0.28;
    // damp, dark base (sand and soil splash) and the mass of exposed roots at the ground
    float baseK = smoothstep(1.4, 0.2, y + (blotch - 0.5) * 0.8);
    bark = mix(bark, bark * vec3(0.62, 0.56, 0.48), baseK);
    float rootN = twNoise(vec2(a * 26.0, y * 2.2 + seed * 19.0));
    float roots = smoothstep(0.42, 0.05, y) * smoothstep(0.35, 0.6, rootN);
    bark = mix(bark, mix(twHex(0x3a2e22), twHex(0x5e4a36), rootN),
               smoothstep(0.5, 0.0, y) * 0.85);
    // fibrous old frond bases (boot) under the crown: criss-cross fibre mat, brown
    float boot = smoothstep(H - 1.0, H - 0.35, y + (blotch - 0.5) * 0.3);
    float fib = sin(A * 34.0 + y * 30.0) * sin(A * 34.0 - y * 30.0) * 0.5 + 0.5;
    bark = mix(bark, mix(twHex(0x4d3722), twHex(0x8a744c), fib * 0.6 + plate * 0.4), boot);
    // relief height (reference VegBark.hd, metres): ring ridges / grooves, fissures, plates,
    // mottling, roots and the fibre mat under the crown
    hd = (ridge * amp * 0.004 - groove * amp * 0.008 - crack * 0.006
          + plate * 0.004 + mott * 0.004 + roots * 0.01) * (1.0 - boot) + boot * fib * 0.004;
    return bark;
}

// ============================================================================ broadleaf shape
// Port of VegMaterials.js:100-182. part: 6 monstera, 7 elephant ear, 8 heliconia leaf,
// 9 heliconia bract, 10 strelitzia leaf, 11 bird-of-paradise flower part.
// y along the midrib (0 back of the basal lobes .. 1 tip), x across in units of the half-width W.
struct BroadShape { float w; float cut; };

BroadShape vegBroadShape(float part, float y, float x, float age, float W, float fseed, float seed)
{
    float ax = abs(x);
    float w = 0.0;
    float cut = 0.0;
    // ragged, slightly irregular margin on every leaf (more on old ones)
    float rag = 1.0 - (twNoise(vec2(y * 38.0 + ((x > 0.0) ? 17.0 : 0.0), fseed * 31.0)) * 0.05
                     + age * age * 0.12 * twNoise(vec2(y * 11.0, fseed * 7.0 + x)));
    if (part < 6.5)
    {
        // monstera: cordate blade, basal lobes behind the petiole, V sinus; mature leaves are split
        // from the margin between the primary veins, with a row of holes (fenestrations) inside
        float yb = 0.16;
        float g = (y - yb) / (1.0 - yb);
        if (y >= yb)
        {
            w = pow(max(sin(3.14159 * min(1.0, 0.4 + 0.6 * g)), 0.0), 0.8)
              * (1.0 - 0.15 * smoothstep(0.8, 1.0, g));
        }
        else
        {
            float q = (yb - y) / yb;
            w = sqrt(max(1.0 - q * q * q, 0.0)) * 0.96;
            cut = (ax < 0.3 * (1.0 - y / yb)) ? 1.0 : 0.0;
        }
        w *= rag;
        float matK = smoothstep(0.28, 0.45, age);
        if (matK > 0.0 && y > yb * 0.4 && y < 0.93)
        {
            float L = W / 0.47;
            float X = ax * W;
            float Y = (y - yb) * L;
            float p = (Y - 0.55 * X) / (L * 0.8 / 5.5) + fseed * 0.37;
            float k = floor(p + 0.5);
            float e = abs(p - k);                      // 0 on the gap between two primary veins
            float hk = twHash12(vec2(k + ((x > 0.0) ? 50.0 : 0.0), fseed * 19.3));
            float r = ax / max(w, 0.05);
            float depth = mix(0.42, 0.75, hk) + (1.0 - matK) * 0.4;
            // slits widen toward the margin, their inner end rounded
            float slit = (e < 0.035 + 0.1 * smoothstep(depth, 1.0, r) && r > depth - 0.03) ? 1.0 : 0.0;
            // fenestrations: one or two elongated holes along the gap line, inside the slit
            float r0 = 0.14;
            float r1 = depth - 0.1;
            float qh = (r - r0) / max(r1 - r0, 0.05);
            float nh = (hk > 0.45) ? 2.0 : 1.0;
            float qq = fract(qh * nh);
            float hole = (qh > 0.0 && qh < 1.0 && e < 0.16 * pow(sin(3.14159 * qq), 0.6) * matK
                          && hk > 0.12) ? 1.0 : 0.0;
            cut = max(cut, max(slit, hole));
        }
    }
    else if (part < 7.5)
    {
        // elephant ear: peltate blade (petiole joins inside it), rounded basal lobes, acute tip
        float yb = 0.3;
        float g = (y - yb) / (1.0 - yb);
        if (y >= yb)
        {
            w = pow(max(sin(3.14159 * min(1.0, 0.5 + 0.5 * g)), 0.0), 0.85);
        }
        else
        {
            float q = (yb - y) / yb;
            w = sqrt(max(1.0 - pow(q, 1.6), 0.0)) * 0.98;
            cut = (y < 0.1 && ax < 0.2 * (1.0 - y / 0.1)) ? 1.0 : 0.0;
        }
        w *= rag;
    }
    else if (part < 8.5 || (part > 9.5 && part < 10.5))
    {
        // heliconia / bird of paradise: paddle blade, torn along the lateral veins (more on old)
        w = pow(max(sin(3.14159 * min(y * 1.02, 1.0)), 0.0), 0.5)
          * (1.0 - 0.3 * smoothstep(0.75, 1.0, y)) * rag;
        float xl = y * 22.0 + ax * 1.2 + sin(y * 31.0 + fseed * 10.0) * 0.3;
        float k = floor(xl);
        float r1 = twHash12(vec2(k + ((x > 0.0) ? 40.0 : 0.0), fseed * 7.7));
        float r2 = twHash12(vec2(k + 0.5, fseed * 3.3 + seed));
        float fx = abs(fract(xl) - 0.5);
        cut = (r1 < ((part > 9.5) ? 0.2 : 0.12) + age * 0.45
               && ax / max(w, 0.05) > mix(0.25, 0.8, r2) && fx > 0.44) ? 1.0 : 0.0;
    }
    else if (part < 9.5)
    {
        // bract: boat-shaped, pointed
        w = sin(3.14159 * min(1.0, 0.15 + y * 0.9)) * (1.0 - 0.4 * smoothstep(0.7, 1.0, y));
    }
    else
    {
        // bird of paradise flower pieces: pointed
        w = sin(3.14159 * min(1.0, 0.1 + y * 0.9)) * (1.0 - 0.5 * smoothstep(0.6, 1.0, y));
    }
    if (part < 7.5)
    {
        float dmg = twNoise(vec2(y * 26.0 + fseed * 17.0, x * 11.0 + seed * 9.0));
        cut = max(cut, (dmg > 0.95 - age * 0.08) ? 1.0 : 0.0);
    }
    BroadShape o;
    o.w = w;
    o.cut = cut;
    return o;
}

// Port of VegMaterials.js:184-243. x: across in units of W; hGround unused here (no splashed
// soil: the merged mesh has no per-plant ground height on the vertex, reference uses P.y-base.y).
vec3 vegBroadAlbedo(float part, float y, float x, float age, float W, float fseed, float seed,
                    float iv, float hGround)
{
    float ax = abs(x);
    float fr = twHash12(vec2(fseed * 51.3, seed * 17.9));
    float n1 = twNoise(vec2(y * 9.0 + fseed * 13.0, x * 4.0));
    float n2 = twNoise(vec2(y * 37.0 + fseed * 3.0, x * 17.0 + seed * 5.0));
    vec3 c = vec3(0.0);
    if (part < 6.5)
    {
        // monstera: deep glossy green, juvenile leaves lighter yellow-green, old ones yellowing
        vec3 g = mix(twHex(0x223b15), twHex(0x324f1d), iv * 0.6 + fr * 0.4);
        g = mix(twHex(0x4f6f28), g, smoothstep(0.1, 0.35, age));
        g = mix(g, twHex(0x9a913e), smoothstep(0.85, 0.97, age) * (0.6 + 0.4 * n1));
        c = g * (n1 * 0.16 + 0.92);
        // primary veins a touch paler, midrib pale
        float L = W / 0.47;
        float p = ((y - 0.16) * L - 0.55 * ax * W) / (L * 0.8 / 5.5) + fseed * 0.37;
        float rib = smoothstep(0.1, 0.0, abs(fract(p) - 0.5)) * step(0.16, y);
        c = c * (1.0 + rib * 0.12);
        c = mix(c, twHex(0x80994a), smoothstep(0.03, 0.0, ax * W) * 0.7);
    }
    else if (part < 7.5)
    {
        // elephant ear: mid green, pale veins radiating from where the petiole joins
        vec3 g = mix(twHex(0x33581e), twHex(0x4a7128), iv * 0.6 + fr * 0.4);
        g = mix(g, twHex(0x98913f), smoothstep(0.85, 0.97, age) * (0.6 + 0.4 * n1));
        float ang = atan(ax * W, (y - 0.3) * W / 0.4);
        float vein = smoothstep(0.1, 0.0, abs(fract(ang * 2.6) - 0.5) - 0.38) * 0.7;
        c = g * (n1 * 0.14 + 0.93);
        c = mix(c, twHex(0x7f9658), vein * 0.35 + smoothstep(0.025, 0.0, ax * W) * step(0.3, y) * 0.5);
    }
    else if (part > 10.5)
    {
        // bird of paradise flower: beak green-grey with a purple-red keel, orange sepals, blue tongue
        vec3 beak = mix(mix(twHex(0x5b6b4a), twHex(0x6b2f3a), smoothstep(0.3, 0.9, ax) * 0.7),
                        twHex(0xc0703a), smoothstep(0.8, 1.0, y) * 0.4);
        vec3 sepal = mix(twHex(0xe0741c), twHex(0xf09a2a), n1);
        vec3 tongue = mix(twHex(0x2c3f9a), twHex(0x4058b8), n1);
        return (age > 0.75) ? tongue : ((age > 0.25) ? sepal : beak);
    }
    else if (part > 9.5)
    {
        // bird of paradise leaf: glaucous grey-green, pale midrib
        vec3 g = mix(twHex(0x3e5a36), twHex(0x4f6a43), iv * 0.6 + fr * 0.4);
        g = mix(g, twHex(0x8f8a4a), smoothstep(0.8, 0.95, age));
        c = g * (n1 * 0.1 + 0.95);
        c = mix(c, twHex(0xa3a878), smoothstep(0.015, 0.0, ax * W) * 0.6);
    }
    else if (part < 8.5)
    {
        vec3 g = mix(twHex(0x365d20), twHex(0x4b7229), iv * 0.6 + fr * 0.4);
        g = mix(g, twHex(0x8f8a3a), smoothstep(0.8, 0.95, age));
        c = g * ((sin(y * 180.0 + ax * 30.0) * 0.5 + 0.5) * 0.06 + 0.95) * (n1 * 0.12 + 0.94);
        c = mix(c, twHex(0xaab86e), smoothstep(0.02, 0.0, ax * W) * 0.7);
    }
    else
    {
        // heliconia bract: scarlet, yellow lip, green tip on the youngest (top) bracts
        c = mix(twHex(0x8e1a12), twHex(0xbd2a1a), n1 * 0.6 + fr * 0.4);
        c = mix(c, twHex(0xe3bd38), smoothstep(0.62, 0.9, ax));
        c = mix(c, twHex(0x6c8a2e), smoothstep(0.8, 1.0, y) * smoothstep(0.6, 1.0, age) * 0.7);
        return c;
    }
    // weathering: browned dry margins and tips, fungal spots, splashed soil on low leaves
    float edge = smoothstep(0.8, 1.0, ax + n2 * 0.25 - 0.1) * (0.25 + age * 0.9);
    c = mix(c, mix(twHex(0x7b6639), twHex(0x5a4528), n2), clamp(edge, 0.0, 1.0) * 0.85);
    float spot = twNoise(vec2(y * 14.0 + fseed * 9.0, x * 6.0 + seed * 3.0));
    c = mix(c, twHex(0x5e5433), smoothstep(0.86, 0.93, spot) * 0.5 * (0.4 + age));
    c = mix(c, twHex(0x6c5c45), smoothstep(0.55, 0.0, hGround) * smoothstep(0.5, 0.75, n2) * 0.5);
    // dead leaves: brown and papery
    c = mix(c, mix(twHex(0x6e5634), twHex(0x8f7a4e), n1), smoothstep(0.93, 0.99, age));
    return c;
}

// Port of VegMaterials.js:245-252.
vec3 vegBroadStem(float part, float a, float f, float seed, float age)
{
    float n = twNoise(vec2(a * 6.0, f * 30.0 + seed * 11.0));
    if (part < 6.5) return mix(twHex(0x4a6a2a), twHex(0x5c7c33), n) * mix(1.0, 0.8, smoothstep(0.7, 1.0, age));
    if (part < 7.5) return mix(twHex(0x566a34), twHex(0x5d4a3c), n * 0.5);
    if (part < 8.5) return mix(mix(twHex(0x4a6b2e), twHex(0x61773a), n), twHex(0x5a4a30),
                               smoothstep(0.6, 0.8, twNoise(vec2(a * 3.0, f * 8.0 + seed * 5.0))) * 0.6);
    if (part > 9.5) return mix(twHex(0x55664a), twHex(0x6d7658), n);
    return twHex(0x8e1a12);
}

// Port of VegMaterials.js:309-322 (banana mask) and 393-422 (banana albedo). Vertex colours for
// material 3: vColor = (age, W, leaf seed, wind height). s < 0 is the pseudostem sheath.
float bananaMask(float s, float t, float age, float fseed, float seed)
{
    float x = s * 13.0 + sin(s * 31.0 + fseed * 10.0) * 0.35;
    float k = floor(x);
    float r1 = twHash12(vec2(k, fseed * 7.7));
    float r2 = twHash12(vec2(k + 0.5, fseed * 3.3 + seed));
    float fx = abs(fract(x) - 0.5);
    float dead = step(0.8, age);
    // wind-torn strips: tears start at the margin and run in along the veins; dead leaves shredded
    float tear = (r1 < mix(0.45 + age * 0.6, 0.95, dead)
                  && t > mix(0.12, 0.75, r2) * mix(1.0, 0.4, dead)
                  && fx > mix(0.45, 0.37, r2) - dead * 0.12) ? 1.0 : 0.0;
    float edge = step(t, 0.985 - twNoise(vec2(s * 60.0, fseed * 9.0)) * 0.07);
    return (1.0 - tear) * edge;
}

vec3 bananaAlbedo(float s, float t, float age, float fseed, float seed, float iv)
{
    if (s < 0.0)
    {
        // pseudostem: overlapping sheaths (vertical streaks), brown / purple-black blotches, dry
        // brown sheath fibre peeling low down
        float f = (s + 1.0) * 2.0;
        float a = t;
        float streakS = twNoise(vec2(a * 26.0, f * 3.0 + fseed * 7.0));
        float blotch = twNoise(vec2(a * 9.0, f * 6.0 + fseed * 13.0));
        vec3 gS = mix(twHex(0x55672e), twHex(0x6e7d3a), streakS * 0.7 + iv * 0.3);
        gS = mix(gS, twHex(0x3a2a28), smoothstep(0.6, 0.8, blotch) * 0.6);
        float dry = smoothstep(0.45, 0.7, twNoise(vec2(a * 14.0 + 3.0, f * 2.5 + fseed * 19.0)))
                  * smoothstep(0.8, 0.2, f);
        return mix(gS, mix(twHex(0x6a5233), twHex(0x8e7a52), streakS), dry * 0.9);
    }
    // blade: muted green (per plant and leaf), paler midrib, faint lateral veins; dried, browned
    // margins and torn strip edges; old leaves yellowing; dead ones brown and papery
    float lf = twHash12(vec2(fseed * 23.1, seed * 3.7));
    vec3 base = mix(twHex(0x3f5f24), twHex(0x55742d), iv * 0.55 + lf * 0.45);
    base = mix(base, twHex(0x7c7d35), smoothstep(0.35, 0.6, age) * 0.55);
    float vein = (sin(s * 260.0) * 0.5 + 0.5) * 0.07;
    float mott = twNoise(vec2(s * 11.0 + fseed * 3.0, t * 4.0));
    vec3 c = base * (vein + 0.94) * (mott * 0.14 + 0.93);
    c = mix(c, twHex(0xa9b06e), smoothstep(0.05, 0.0, t) * 0.75);        // midrib
    float xs = s * 13.0 + sin(s * 31.0 + fseed * 10.0) * 0.35;
    float stripEdge = smoothstep(0.36, 0.47, abs(fract(xs) - 0.5)) * smoothstep(0.4, 0.8, t) * (0.3 + age);
    float dryEdge = smoothstep(0.72, 1.0, t + (twNoise(vec2(s * 25.0, fseed * 4.0)) - 0.5) * 0.3)
                  * (0.45 + age * 0.8);
    vec3 brownC = mix(twHex(0x6b5531), twHex(0x8f7a48), mott);
    c = mix(c, brownC, clamp(max(dryEdge, stripEdge * 0.6), 0.0, 1.0) * 0.85);
    vec3 deadC = mix(twHex(0x5e4a2c), twHex(0x86704a),
                     twNoise(vec2(s * 18.0, t * 3.0 + fseed * 5.0)));
    c = mix(c, deadC, smoothstep(0.85, 0.95, age));
    return c;
}

void main()
{
    float matId = vUv.z;
    bool isFar = matId > 11.5;
    bool isFrond = (matId > 0.5 && matId < 1.5) || (matId > 12.5 && matId < 13.5);
    bool isBark = matId < 0.5 || (matId > 11.5 && matId < 12.5);
    bool isNut = matId > 4.5 && matId < 5.5;
    bool isOldBroad = matId > 1.5 && matId < 2.5;
    bool isBanana = matId > 2.5 && matId < 3.5;
    bool isStrap = matId > 3.5 && matId < 4.5;
    bool isRefBroad = matId > 5.5 && matId < 11.5;
    bool isStem = false;
    vec4 broad = vec4(0.0);
    if (isOldBroad) broad = texture(leafBroad, vUv.xy);
    // evaluated unconditionally: derivatives in non-uniform control flow are undefined
    float fwS = fwidth(vUv.x);

    float alpha = 1.0;
    vec3 albedo = vec3(0.0);
    vec3 transTint = vec3(0.0);
    float leafMask = 0.0;
    float transStrength = 0.0;

    if (isFrond)
    {
        // ---- reference vegPlantMask, coconut frond: ~95 narrow leaflets per side
        float s = vUv.x;
        float t = vUv.y;
        float fseed = vColor.x;
        float age = vColor.y;
        float Ll = vColor.z;
        float N = 95.0;
        float x = s * N + (twNoise(vec2(s * 7.0, fseed * 23.0 + vColor.w * 3.0)) - 0.5) * 2.2;
        float k = floor(x);
        float r1 = twHash12(vec2(k, fseed * 91.7));
        float r2 = twHash12(vec2(k * 1.37 + 3.1, fseed * 17.3 + 5.0));
        float fx = fract(x) - 0.5 - (r1 - 0.5) * 0.35;
        float tEnd = mix(0.72, 1.0, r2) * ((r1 < 0.06) ? 0.45 : 1.0);
        float tt = t / tEnd;
        // Leaflet half-width as a fraction of the leaflet spacing (reference 0.22). Slimmed to
        // 0.14 so the gaps between the 95 pinnae stay open after the 0.8x render scale + TAA:
        // at the review distance the reference reads as a comb of thin green strands over sky,
        // and at the reference's 0.22 the sub-pixel gaps closed into a solid broad blade.
        float hw = pow(max(1.0 - tt, 0.0), 0.6) * 0.14 * (smoothstep(0.0, 0.1, tt) * 0.4 + 0.6);
        float split = (r2 > 0.9 && tt > mix(0.35, 0.7, r1) && abs(fx) < hw * 0.3) ? 1.0 : 0.0;
        float torn = (twNoise(vec2(k * 0.21, fseed * 37.0)) > 0.83 - age * 0.2 && s > 0.3) ? 1.0 : 0.0;
        // sub-pixel leaflets widen instead of aliasing (fronds turn solid in the distance).
        // The default frame renders at 0.8x render scale, so one fragment covers 1.25x the
        // reference's final pixel: the reference's 0.6*N widening fills the pinnae gaps at the
        // review distance here (the crown read as a broad paddle). 0.26*N with a 0.28 cap keeps
        // the gaps partially open out to ~70 m while the far palm LOD still closes up.
        float hwE = max(hw, min(fwS * (N * 0.26), 0.28) * ((tt < 1.0) ? 1.0 : 0.0));
        float leaf = (abs(fx) < hwE && tt < 1.0 && s > 0.06 && split < 0.5 && torn < 0.5) ? 1.0 : 0.0;
        float rachis = (t * Ll < 0.026) ? 1.0 : 0.0;
        alpha = max(leaf, rachis);

        // ---- reference vegPlantAlbedo, coconut frond
        float iv = twHash12(vec2(fseed * 0.71, 3.3));
        float fr = twHash12(vec2(fseed * 51.3, 17.9));
        float a = clamp(age / 0.55, 0.0, 1.0);
        vec3 g = mix(twHex(0x728c33), twHex(0x445f27), smoothstep(0.0, 0.35, a));
        g = mix(g, twHex(0x69702f), smoothstep(0.55, 1.0, a));
        // per tree: yellower or bluer greens; per frond: value
        g = mix(g, g * vec3(1.12, 1.02, 0.78), iv * 0.8);
        g = mix(g, g * vec3(0.86, 0.98, 1.08), (1.0 - iv) * 0.5);
        g *= mix(0.82, 1.1, fr);
        // leaflets: darker toward their tips, paler at the base, each a little different
        float kL = floor(s * 95.0);
        float perLeaf = twHash12(vec2(kL, fseed * 13.1));
        vec3 c = g * mix(1.08, 0.86, smoothstep(0.2, 1.0, t)) * (perLeaf * 0.22 + 0.9);
        // browned, dried tips on some leaflets (more on old fronds)
        float tipK = smoothstep(0.72, 0.97, t)
                   * step(0.55 - a * 0.35, twHash12(vec2(kL * 1.7, fseed * 5.3)));
        c = mix(c, mix(twHex(0x8c7a4a), twHex(0x6e5b39), perLeaf), tipK * 0.85);
        // hanging fronds: yellowing or dead brown, picked per frond
        float hangK = smoothstep(0.8, 0.95, age);
        float state = twHash12(vec2(fseed * 7.1, 29.3));
        vec3 yellowing = mix(twHex(0x8f8a3c), twHex(0xa08a45), perLeaf);
        vec3 deadC = mix(twHex(0x7a6440), twHex(0x5c4a30), perLeaf);
        vec3 hangC = (state > 0.62) ? deadC : ((state > 0.35) ? yellowing : c * 0.9);
        c = mix(c, hangC, hangK);
        // midrib: pale yellow on young fronds, straw on old, brown when dead
        vec3 rib = mix(mix(twHex(0xb3a660), twHex(0x98894e), a),
                       twHex(0x6f5a3a), hangK * step(0.62, state));
        albedo = (rachis > 0.5) ? rib : c;
        transTint = albedo;
        transStrength = 0.3;                    // reference plant-leaf material
        leafMask = 1.0;
    }
    else if (isBanana)
    {
        float s = vUv.x;
        float t = vUv.y;
        float age = vColor.x;
        float fseed = vColor.z;
        float seed = fseed;
        float iv = twHash12(vec2(seed * 37.1, 1.7));
        if (s < 0.0) isStem = true;
        alpha = (s < 0.0) ? 1.0 : bananaMask(s, t, age, fseed, seed);
        albedo = bananaAlbedo(s, t, age, fseed, seed, iv);
        transTint = albedo;
        transStrength = 0.3;
        leafMask = (s < 0.0) ? 0.0 : 1.0;
    }
    else if (isRefBroad)
    {
        float s = vUv.x;
        float t = vUv.y;
        float age = vColor.x;
        float W = vColor.y;
        float fseed = vColor.z;
        float seed = fseed;
        float iv = twHash12(vec2(seed * 37.1, 1.7));
        if (s < 0.0)
        {
            isStem = true;
            alpha = 1.0;
            albedo = vegBroadStem(matId, t, (s + 1.0) * 2.0, fseed, age);
            transStrength = 0.2;
        }
        else
        {
            BroadShape sh = vegBroadShape(matId, s, t, age, W, fseed, seed);
            alpha = (abs(t) < sh.w && sh.cut < 0.5) ? 1.0 : 0.0;
            albedo = vegBroadAlbedo(matId, s, t, age, W, fseed, seed, iv, 100.0);
            transTint = albedo;
            transStrength = 0.2;
            leafMask = 1.0;
        }
    }
    else if (isOldBroad)
    {
        alpha = broad.a;
        // normalise the vertex ramp against the map's own tone (per-leaf variation only)
        vec3 ref = mix(vec3(0.100, 0.260, 0.060), vec3(0.300, 0.500, 0.130),
                       clamp(vHeight, 0.0, 1.0));
        vec3 tint = clamp(vColor.rgb / ref, vec3(0.6), vec3(1.5));
        albedo = broad.rgb * tint * 0.78;
        transTint = albedo;
        transStrength = 0.2;
        leafMask = 1.0;
    }
    else if (isStrap)
    {
        vec4 frond = texture(frondAlbedo, vUv.xy);
        alpha = frond.a;
        vec3 ref = mix(vec3(0.090, 0.310, 0.055), vec3(0.350, 0.560, 0.130),
                       clamp(vHeight, 0.0, 1.0));
        vec3 tint = clamp(vColor.rgb / ref, vec3(0.6), vec3(1.5));
        albedo = frond.rgb * tint * 1.1;
        transTint = albedo;
        transStrength = 0.3;
        leafMask = 1.0;
    }
    else if (isNut)
    {
        // coconut cluster (reference vegPlantAlbedo part 5): green -> yellow -> brown husk, one
        // age per nut. A little mottling plus a dry husk on some so the six spheres read apart.
        float age = vColor.y;
        vec3 c = mix(mix(twHex(0x68762a), twHex(0x9c8a34), smoothstep(0.3, 0.7, age)),
                     twHex(0x5c4122), smoothstep(0.82, 0.95, age));
        float n = twNoise(vec2(vWorld.x * 6.0 + vWorld.y * 4.0, vWorld.z * 9.0 + vColor.x * 17.0));
        c *= n * 0.24 + 0.88;
        c = mix(c, twHex(0x7a5a2c), smoothstep(0.72, 0.95, vColor.x) * 0.4);
        albedo = c;
        transStrength = 0.0;
        leafMask = 0.0;
    }
    else
    {
        // bark / far palm trunk: relief height for the finite-difference bump, evaluated once at
        // the fragment (the reference memoises it in vegPalmBark)
        float hd0;
        albedo = vegPalmBark(vUv.y, vUv.x, vColor.x, vColor.y,
                             twHash12(vec2(vColor.y * 37.1, 1.7)), hd0);
        leafMask = 0.0;
    }
    if (alpha < 0.45) discard;

    // ---- distance LOD cross-fades (screen-door, complementary near/far for the palms)
    float dEye = length(eyePos - vWorld);
    float keep = 1.0;
    if (isFar && palmLod < 0.5) keep = 0.0;
    else if (palmLod > 0.5)
    {
        float t = smoothstep(lodFade.x, lodFade.y, dEye);
        if (matId < 1.5 || isNut) keep = 1.0 - t;     // near palm: trunk + frond + coconuts
        else if (isFar) keep = t;                     // far palm
    }
    if (isBanana) keep = 1.0 - smoothstep(100.0, 120.0, dEye);   // BANANA_FADE
    else if (isRefBroad) keep = 1.0 - smoothstep(85.0, 105.0, dEye); // BROAD_FADE
    if (keep < 0.999 && twBayer4(gl_FragCoord.xy) >= keep) discard;

    // the underside of fronds and leaves is duller and a little bluer than the waxy upper side
    if (leafMask > 0.5 && !gl_FrontFacing) albedo *= vec3(0.74, 0.8, 0.84);

    // ---- normals
    vec3 Ng = normalize(vNormal);
    vec3 N = Ng;
    if (isBark)
    {
        if (!gl_FrontFacing) Ng = -Ng;
        // reference trunk bump: finite difference of VegBark.hd along the stem axis and around
        // the trunk, faded out with distance (10-32 m)
        float fadeB = 1.0 - smoothstep(10.0, 32.0, dEye);
        if (fadeB > 0.0)
        {
            float seed = vColor.y;
            float H = vColor.x;
            float y = vUv.y;
            float a = vUv.x;
            float ivN = twHash12(vec2(seed * 37.1, 1.7));
            float e = 0.004;
            float ea = 0.0015;
            float h0, h1, h2;
            vegPalmBark(y, a, H, seed, ivN, h0);
            vegPalmBark(y + e, a, H, seed, ivN, h1);
            vegPalmBark(y, a + ea, H, seed, ivN, h2);
            float d = (h1 - h0) / e * fadeB;
            float dA = (h2 - h0) / (ea * 1.1) * fadeB;
            vec3 T = normalize(vec3(0.0, 0.0, 1.0));
            N = normalize(Ng - T * d - cross(Ng, T) * dA);
        }
    }
    else if (leafMask > 0.5)
    {
        // leaves: normals bent slightly toward the viewer to soften grazing-angle Fresnel
        vec3 V = normalize(eyePos - vWorld);
        N = normalize(Ng + V * 0.12);
    }

    // ---- lighting (same terms as terrain / canopy)
    vec3 V = normalize(eyePos - vWorld);
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 skyIrr = twSkyAmbient(N);
    float sh = sampleShadow(vWorld, N, ndl);
    sh = mix(sh, 1.0, clamp(shadowDisable, 0.0, 1.0));
    vec3 sunL = sunColor * sh;
    vec3 color = albedo * (skyIrr * mix(0.92, 1.0, sh)
                           + sunColor * ndl * TW_INV_PI * sh
                           + twGroundBounce(N));
    color += twLocalDiffuse(vWorld, N, albedo);

    // ---- thin-leaf translucency (VegNodes.vegTranslucency, strength 0.3 palm / 0.2 broad)
    if (leafMask > 0.5)
    {
        float back = clamp(dot(-N, sunDir), 0.0, 1.0);
        float fwd = pow(clamp(dot(-V, sunDir), 0.0, 1.0), 3.0) * 0.7 + 0.3;
        vec3 tintT = albedo * vec3(1.25, 1.45, 0.55) + vec3(0.012, 0.018, 0.0);
        color += tintT * (back * fwd * transStrength) * sunL;
    }

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, alpha);
}
