#version 330

// Far canopy fragment: Impostors.js runtime surface. The view ray is re-projected onto the plane
// of each of the three frames around the view direction (barycentric blend) -- exact for any view
// direction, non-uniform instance scale included.
//
// The atlas was baked in the reference's Y-up plant frame, so every world vector is swapped into
// (x, z, y) on the way in and the normal is swapped back on the way out.

in vec3 vWorld;
in vec4 vImp;
in vec4 vIPos4;
in vec4 vIDat;
in float vShrub;

uniform sampler2D vegImpA;
uniform sampler2D vegImpB;
uniform float shadowDisable;

out vec4 fragColor;

vec3 twToYUp(vec3 v) { return vec3(v.x, v.z, v.y); }
vec3 twFromYUp(vec3 v) { return vec3(v.x, v.z, v.y); }

vec3 vegOctDecode(vec2 uv)
{
    float x = (uv.x - uv.y) * 0.5, z = (uv.x + uv.y) * 0.5;
    return normalize(vec3(x, 1.0 - abs(x) - abs(z), z));
}
vec2 vegOctEncode(vec3 d)
{
    vec3 p = d / (abs(d.x) + abs(d.y) + abs(d.z));
    return vec2(p.x + p.z, p.z - p.x);
}

// Runtime colour of an impostor fragment, same palette as the near canopy. A local copy of
// vegImpostorColor (shaderlib) with the reference's 0.85 saturation: the shared helper still
// desaturates the palette to 0.70 (P13), and the impostor has to match the near crowns after the
// 0.85 restoration in canopy.frag. Luma is preserved by desaturation, so the chroma is put back
// by 0.85 / 0.70.
vec3 twImpColor(float seed, float cr, float leaf, float bright, bool isGroup1)
{
    vec3 lc = vegCanopyLeafColor(seed, cr, isGroup1);
    lc = mix(vec3(twLuma(lc)), lc, 0.85 / 0.70);
    lc *= (bright * 1.4);
    // limbs and twigs seen through the crown gaps are in the crown's shade
    vec3 barkC = mix(twSrgbHex(0x1c1a13), twSrgbHex(0x2e2b20), (bright - 0.4) / 0.5);
    vec3 c = mix(barkC, lc, smoothstep(0.05, 0.55, leaf));
    // far crowns keep their green through the haze
    c = mix(vec3(twLuma(c)), c, 1.25);
    // Wave 14 (forest5): the forest read 10-20% too green against the reference in the forest
    // views (village/aerial/tLowSun): the reference's hillside canopy is a browner olive
    // (R/G ~0.9, B/G ~0.65) than this build's leaf paint - the green channel ran 10-20% high
    // wherever crowns covered the slope. A small warm shift on the crown albedo only (not a
    // scene-wide grade, and the near canopy gets the same factor so the LOD hand-over matches).
    return max(c * vec3(1.14, 0.94, 1.14), vec3(0.0));
}

// one frame: the frame's direction, the view ray re-projected on its plane
void vegImpSample(vec2 ij, vec3 O, vec3 D, float variant, float Rf, out vec4 A, out vec4 B)
{
    vec3 d = vegOctDecode(ij / (vegOctN - 1.0) * 2.0 - 1.0);
    vec3 right = normalize(cross(vec3(0.0, 1.0, 0.0), d));
    vec3 up = cross(d, right);
    float t = -dot(O, d) / dot(D, d);
    vec3 P = O + D * t;
    float a = dot(P, right) / Rf, b = dot(P, up) / Rf;
    float cu = variant * vegOctN + ij.x + (a * 0.5 + 0.5);
    float cv = ij.y + (b * 0.5 + 0.5);
    float k = (abs(a) < 1.0 && abs(b) < 1.0) ? 1.0 : 0.0;
    vec2 st = vec2(cu / vegCells, cv / vegOctN);
    A = texture(vegImpA, st) * k;
    B = texture(vegImpB, st) * k;
}

void main()
{
    bool g1 = vShrub > 0.5;
    vec4 grp = g1 ? vegShrub : vegTree;
    vec3 base = vIPos4.xyz;
    float si = vImp.w;
    float sy = abs(vIDat.y);
    float yaw = vIDat.x;
    float seed = vIDat.w;
    float cyw = cos(yaw), syw = sin(yaw);

    vec3 C = base + vec3(0.0, 0.0, grp.x * si * sy) + vImp.xyz;

    // world -> plant-local (unstretched, centred): rotate by -yaw, divide by the scale
    vec3 Ow = twToYUp(eyePos - C);
    vec3 Dw = twToYUp(vWorld - eyePos);
    vec3 scl = vec3(si, si * sy, si);
    vec3 O = vec3(Ow.x * cyw - Ow.z * syw, Ow.y, Ow.x * syw + Ow.z * cyw) / scl;
    vec3 D = vec3(Dw.x * cyw - Dw.z * syw, Dw.y, Dw.x * syw + Dw.z * cyw) / scl;
    vec3 vdir = normalize(O);
    vec3 vd = normalize(vec3(vdir.x, max(vdir.y, 0.02), vdir.z));
    vec2 gg = (vegOctEncode(vd) * 0.5 + 0.5) * (vegOctN - 1.0);
    vec2 gi = floor(clamp(gg, vec2(0.0), vec2(vegOctN - 1.001)));
    vec2 fr = gg - gi;
    bool upper = fr.x + fr.y > 1.0;
    vec2 i0 = upper ? gi + 1.0 : gi;
    vec2 i1 = upper ? gi + vec2(0.0, 1.0) : gi + vec2(1.0, 0.0);
    vec2 i2 = upper ? gi + vec2(1.0, 0.0) : gi + vec2(0.0, 1.0);
    float w0 = upper ? fr.x + fr.y - 1.0 : 1.0 - fr.x - fr.y;
    float w1 = upper ? 1.0 - fr.x : fr.x;
    float w2 = upper ? 1.0 - fr.y : fr.y;

    float variant = (g1 ? vegShrubVariantBase : 0.0) + vegVariantOf(seed, g1);

    vec4 vA = vec4(0.0), vB = vec4(0.0);
    if (length(eyePos - base) < VEG_BLEND_DIST)
    {
        vec4 a0, b0, a1, b1, a2, b2;
        vegImpSample(i0, O, D, variant, grp.y, a0, b0);
        vegImpSample(i1, O, D, variant, grp.y, a1, b1);
        vegImpSample(i2, O, D, variant, grp.y, a2, b2);
        vA = a0 * w0 + a1 * w1 + a2 * w2;
        vB = b0 * w0 + b1 * w1 + b2 * w2;
    }
    else
    {
        vec2 iMax = (w0 >= max(w1, w2)) ? i0 : ((w1 >= w2) ? i1 : i2);
        vegImpSample(iMax, O, D, variant, grp.y, vA, vB);
    }

    // cross-fade from the near geometry (incoming level of the band around nearDist)
    float nd = g1 ? canopyNear.y : canopyNear.x;
    float fade = smoothstep(nd * (1.0 - VEG_LOD_BAND * 0.5),
                            nd * (1.0 + VEG_LOD_BAND * 0.5), length(eyePos - base));
    if (!(vA.w > 0.42 && twBayer4(gl_FragCoord.xy) < fade)) discard;

    float cov = max(vA.w, 1e-3);
    float bright = vA.x / cov;
    float leaf = vA.y / cov;
    float cr = vA.z / cov;
    // exposure (baked crown AO): the inside and underside of the crown in deep shade
    float ex = vB.w / cov;
    vec3 albedo = twImpColor(seed, cr, leaf, bright, g1)
                * mix(0.26, 1.0, ex * ex) * (bright * 0.6 + 0.7) * canopyGain;

    // B is written where A has coverage: un-premultiply the filtered edges by A's coverage
    vec3 nl = vB.xyz / max(vA.w, 1e-3) * 2.0 - 1.0;
    vec3 ns = vec3(nl.x, nl.y / sy, nl.z);
    vec3 nw = normalize(vec3(ns.x * cyw + ns.z * syw, ns.y, ns.z * cyw - ns.x * syw));
    vec3 V = normalize(eyePos - vWorld);
    vec3 N = normalize(twFromYUp(nw) + V * 0.12);

    // ---- lighting (this scene's model, same terms as the near canopy)
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 skyIrr = twSkyAmbient(N);
    vec3 ambient = skyIrr * mix(0.45, 1.0, ex);
    // sampleShadow() already includes the cloud shadow (M1 twCloudInShadow=1): no double * cs.
    float sh = sampleShadow(vWorld, N, ndl);
    sh = mix(sh, 1.0, clamp(shadowDisable, 0.0, 1.0));
    // M2 N1: sunColor is the key light (moon after sunset); no (1 - nightK) zeroing.
    vec3 sunL = sunColor * sh;
    vec3 color = albedo * (ambient * mix(0.88, 1.0, sh)
                           + sunColor * ndl * TW_INV_PI * sh
                           + twGroundBounce(N));
    color += twLocalDiffuse(vWorld, N, albedo) * mix(0.45, 1.0, ex);
    color += albedo * skyIrr * 0.55 * (1.0 - sh);
    {
        float back = clamp(dot(-N, sunDir), 0.0, 1.0);
        float fwd = pow(clamp(dot(-V, sunDir), 0.0, 1.0), 3.0) * 0.7 + 0.3;
        vec3 tint = albedo * vec3(1.25, 1.45, 0.55) + vec3(0.012, 0.018, 0.0);
        color += tint * (back * fwd * 0.35) * sunL;
    }

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
