#version 330

// Fern fronds: the reference plant-leaf material's fern branch (VegMaterials.vegPlantMask /
// vegPlantAlbedo part 2 / vegTranslucency). Rounded pinnae (N = 26 per side) cut out on (s, t),
// the reference's two-colour fern palette, duller underside, and translucency multiplied by the
// shadowed sun colour (sunColor * shadow * cloud * (1 - night)) so shaded ferns do not glow.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;               // root xyz, fseed
in vec3 vUv;                  // s, t, fseed

out vec4 fragColor;

vec3 hexLin(int h)
{
    vec3 c = vec3(float((h >> 16) & 255), float((h >> 8) & 255), float(h & 255)) / 255.0;
    return mix(c * 0.0773993808, pow(c * 0.9478672986 + 0.0521327014, vec3(2.4)),
               step(vec3(0.04045), c));
}
float fernHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    float s = vUv.x;
    float t = vUv.y;
    float fseed = vUv.z;
    float rootX = vColor.x, rootY = vColor.y;
    float fwS = fwidth(s);       // uniform control flow, before the branches

    // ---- reference vegPlantMask, fern branch: rounded pinnae, 26 per side
    // (pinN, not N: the lighting section below uses N for the shading normal)
    float pinN = 26.0;
    float x = s * pinN;
    float k = floor(x);
    float r2 = fernHash12(vec2(k, fseed * 31.1));
    float fx = fract(x) - 0.5;
    float tt = t / mix(0.8, 1.0, r2);
    float hw = sqrt(max(1.0 - tt * tt, 0.0)) * 0.34;
    // sub-pixel pinnae widen instead of aliasing
    float hwE = max(hw, min(fwS * (pinN * 0.6), 0.5) * ((tt < 1.0) ? 1.0 : 0.0));
    float leaf = (abs(fx) < hwE && tt < 1.0 && s > 0.04) ? 1.0 : 0.0;
    // rachis: reference `t * Ll < 0.006` with Ll = 0.2*Lf*... (0.15-0.25 m) -> t < ~0.035
    float rachis = (t < 0.035) ? 1.0 : 0.0;
    if (max(leaf, rachis) < 0.5) discard;

    // ---- reference vegPlantAlbedo, fern branch
    float iv = fernHash12(vec2(rootX * 0.371 + rootY * 0.173 + 4.1, 3.7));
    vec3 c = mix(hexLin(0x345c20), hexLin(0x55802c), smoothstep(0.1, 1.0, s) * 0.6 + iv * 0.4);
    vec3 albedo = c * mix(0.85, 1.1, fernHash12(vec2(floor(s * 26.0), fseed)));

    // the underside of fronds is duller and a little bluer than the upper side
    if (!gl_FrontFacing) albedo *= vec3(0.74, 0.8, 0.84);

    // ---- lighting (same terms as palm.frag / canopy.frag)
    vec3 Nraw = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    vec3 N = normalize(Nraw + V * 0.15);       // leaves bend slightly towards the viewer
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 skyIrr = twSkyAmbient(N);
    // sampleShadow() already folds in twCloudShadow (M1: twCloudInShadow=1, reference direct
    // modulation), so cloud shadows are not multiplied in a second time here. M2 N1: sunColor is
    // the key light (moon after sunset); no (1 - nightK) zeroing.
    float sh = sampleShadow(vWorld, N, ndl);
    vec3 sunL = sunColor * sh;
    vec3 color = albedo * (skyIrr * mix(0.92, 1.0, sh)
                           + sunColor * ndl * TW_INV_PI * sh
                           + twGroundBounce(N));
    color += twLocalDiffuse(vWorld, N, albedo);

    // vegTranslucency (strength 0.3 = reference plant-leaf material), multiplied by the shadowed
    // sun colour: a fern in the crown's shade does not glow
    float back = clamp(dot(-Nraw, sunDir), 0.0, 1.0);
    float fwd = pow(clamp(dot(-V, sunDir), 0.0, 1.0), 3.0) * 0.7 + 0.3;
    vec3 tint = albedo * vec3(1.25, 1.45, 0.55) + vec3(0.012, 0.018, 0.0);
    color += tint * (back * fwd * 0.3) * sunL;

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
