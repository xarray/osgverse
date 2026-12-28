#version 330

// Near canopy fragment: a port of VegMaterials.createCanopyMaterial (surface + CANOPY_MASK).
// The palette, the species split, the per-card random, the exposure (crown AO), the coverage
// threshold that compensates mip loss, the edge-on thinning and the viewer-bent normal are the
// reference's; only the lighting model is this scene's (it has no PBR specular for foliage).

in vec3 vWorld;
in vec3 vNormal;
in vec4 vMat;      // part, exposure, colour random, card random
in vec3 vUv;
in vec4 vIDat;     // yaw, sy (negative: shrub), H, seed
in vec3 vIPos;
in float vHf;

uniform sampler2D leafCluster;
uniform float shadowDisable;
uniform vec3 canopyTint;       // Wave 15: crown albedo trim (was hard-coded 1.14/0.94/1.14)
uniform vec4 canopyLowSun;     // x = additive low-sun gain, yz = sunDir.z ramp
uniform float canopyNoHill;    // 0..1: drop the terrain heightfield shadow from this crown
uniform vec4 canopyHiSun;      // Wave 16: x high-sun crown shade, yz sunDir.z ramp, w noise mix
uniform vec4 canopyWarmFill;   // Wave 16: x low-sun ambient gain, yz sunDir.z band, w additive gain
uniform float canopyWarmGamma; // Wave 16: low-sun shadow-lift gamma (0 = off)

out vec4 fragColor;

// The cascade + cloud sun visibility of sampleShadow(), without the heightfield hill shadow.
// The reference's materialSunModulation (TerrainGPU.js:121) only reaches the terrain material;
// foliage keeps the shadow-map + cloud modulation. The port folds the hill shadow into every
// sampleShadow() caller, which at the 17.6 h low sun put the sunlit hillside behind the ridge
// into darkness. Kept local so the canopy can blend it in without touching the shared helper.
float twCanopyShadowNoHill(vec3 wp, vec3 N, float ndl)
{
    float s = 1.0;
    if (twShadowOn >= 0.5)
    {
        float d = length(wp - eyePos);
        float legacyBias = clamp(0.0018 * tan(acos(clamp(ndl, 0.03, 1.0))), 0.0006, 0.0045);
        float refBias = step(0.5, twShadowRefBias);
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
    s *= mix(1.0, twCloudShadow(wp), step(0.5, twCloudInShadow));
    return s;
}

void main()
{
    float part = vMat.x;
    float aoIn = vMat.y;
    float cr = vMat.z;
    float seed = vIDat.w;
    bool isBark = part < 0.5 || part > 4.5;
    bool isShrub = part > 2.5;
    // Wave 15 (forest6): the olive trim is a high-sun calibration. At the low-sun tLowSun camera
    // (sunDir.z ~ 0.14) and at night the crowns keep the Wave 14 tint, so the evening hillside
    // (which is already too dark) and the night views are not darkened further.
    float lowK0 = 1.0 - smoothstep(canopyLowSun.y, canopyLowSun.z, sunDir.z);
    float calm = clamp(1.0 - twNight, 0.0, 1.0) * (1.0 - lowK0);
    vec3 crownTint = mix(vec3(1.14, 0.94, 1.14), canopyTint, calm);
    float spT = vegTreeSpecies(seed);
    float spS = vegShrubSpecies(seed);

    // ---- leaf cluster, sampled once and shared by the mask and the colour
    vec4 L = vegLeafSample(leafCluster, vUv.xy, vegLeafTile(seed, isShrub));

    // ---- mask (CANOPY_MASK)
    float nearD = (vIDat.y < 0.0) ? canopyNear.y : canopyNear.x;
    float fade = smoothstep(nearD * (1.0 - VEG_LOD_BAND * 0.5),
                            nearD * (1.0 + VEG_LOD_BAND * 0.5), length(eyePos - vIPos));
    vec3 V = normalize(eyePos - vWorld);
    vec3 fn = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
    if (dot(fn, V) < 0.0) fn = -fn;
    // cards seen edge-on thin out: no sliver lines through the crown
    float facing = abs(dot(fn, V));
    float thr = vegCoverageThreshold(vUv.xy) + (1.0 - smoothstep(0.08, 0.35, facing)) * 0.45;
    if (!(isBark || L.x > thr) || twBayer4(gl_FragCoord.xy) >= fade) discard;

    // ---- albedo
    float bright = L.y * 1.4;
    float cell = L.z;
    vec3 c = vegCanopyLeafColor(seed, cr, isShrub) * bright;
    // The shared helper (shaderlib, owned by the sky/post package) still carries the P13
    // desaturation 0.70; the reference's vegCanopyLeafColor is 0.85. Desaturation preserves luma,
    // so putting the chroma back by 0.85 / 0.70 here restores the reference palette exactly
    // without touching the shared helper.
    c = mix(vec3(twLuma(c)), c, 0.85 / 0.70);
    // species details: red-veined old leaves (sea grape), variegation (croton), flowers (hibiscus)
    bool shrub0 = isShrub && spS < 0.5, shrub1 = isShrub && spS == 1.0, shrub2 = isShrub && spS > 1.5;
    c = mix(c, twSrgbHex(0x7a3a22), smoothstep(0.86, 0.98, cell) * 0.55 * (shrub0 ? 1.0 : 0.0));
    vec3 vari = (fract(cell * 7.3) > 0.5) ? twSrgbHex(0x9a8a30) : twSrgbHex(0x7a3a22);
    c = mix(c, vari, smoothstep(0.72, 0.9, cell) * 0.55 * (shrub1 ? 1.0 : 0.0));
    if (shrub2 && cell > 0.92) c = twSrgbHex(0xb3261e);
    // trees: a few old leaves turning red / yellow before they drop (sea almond)
    float treeK = isShrub ? 0.0 : 1.0;
    float old = step(0.984, fract(cell * 3.7));
    c = mix(c, mix(twSrgbHex(0x8a7a3a), twSrgbHex(0x7e3e22), step(0.992, fract(cell * 3.7))),
            old * treeK * 0.6);
    // sunlit outer / upper leaves brighter and a little yellow-green
    float outer = smoothstep(0.62, 1.0, aoIn);
    c = mix(c, c * vec3(1.16, 1.22, 0.92), outer * 0.7);
    vec3 albedo = c * mix(0.55, 1.0, aoIn);

    if (isBark)
    {
        vec2 st = vUv.xy;
        float n2 = twNoise(vec2(st.x * 6.0, st.y * 0.7));
        vec3 bark = vegBarkColor(twNoise(vec2(st.x * 30.0, st.y * 2.5 + seed * 40.0)), n2);
        // moss and epiphytes on the humid lower trunk and the upper sides of the limbs
        float moss = smoothstep(0.45, 0.7, twNoise(vec2(st.x * 9.0, st.y * 1.3 + seed * 11.0))
                                       + (0.35 - vHf) * 0.6) * 0.7;
        bark = mix(bark, mix(twSrgbHex(0x2c3a18), twSrgbHex(0x44552a), n2), moss);
        albedo = bark;
    }
    albedo *= canopyGain;
    // Wave 14 (forest5): same warm shift as the far crowns in canopy_imp.frag (keeps the LOD
    // hand-over matched); see the note there.
    albedo *= crownTint;
    // Wave 16 (forest7): same high-sun closed-canopy shade as canopy_imp.frag (keeps the near/far
    // hand-over matched). High sun only, off at night.
    {
        float hiK = smoothstep(canopyHiSun.y, canopyHiSun.z, sunDir.z)
                  * clamp(1.0 - twNight, 0.0, 1.0);
        if (hiK > 0.0)
        {
            float hiNoise = twNoise(vWorld.xy * 0.085 + vec2(11.3, 5.7));
            float hiPatch = mix(1.0, 0.35 + 1.3 * hiNoise, canopyHiSun.w);
            float hiDeep = 1.0 - smoothstep(0.62, 1.0, aoIn);
            albedo *= 1.0 - hiK * canopyHiSun.x * hiPatch * (0.62 + 0.38 * hiDeep);
        }
    }

    // ---- lighting
    vec3 geoN = normalize(vNormal);
    // leaves: canopy (spherical) normals, never flipped on back faces, bent towards the viewer so
    // they are never shaded at grazing angles (no white Fresnel sheen when backlit)
    vec3 N = isBark ? fn : normalize(geoN + V * 0.7);
    float ao = isBark ? (smoothstep(0.0, 0.75, vHf) * 0.45 + 0.4) : mix(0.35, 1.0, aoIn);

    float ndl = max(dot(N, sunDir), 0.0);
    vec3 skyIrr = twSkyAmbient(N);
    vec3 ambient = skyIrr * ao;
    // sampleShadow() already folds in the cloud shadow (M1 twCloudInShadow=1): the same direct
    // modulation reaches every material, so it is not multiplied in twice here.
    float sh = sampleShadow(vWorld, N, ndl);
    if (canopyNoHill > 0.001)
        sh = mix(sh, twCanopyShadowNoHill(vWorld, N, ndl), clamp(canopyNoHill, 0.0, 1.0));
    sh = mix(sh, 1.0, clamp(shadowDisable, 0.0, 1.0));
    // The shadowed key colour: translucency is multiplied by it (reference lighting multiplies
    // the translucency term by the same light colour as the diffuse term, so leaves in shadow
    // or under a cloud do not glow). M2 N1: sunColor is the key light and already carries the
    // moon colour after sunset, so the direct term is the moon's at night; the old
    // (1 - nightK) factor zeroed the moon key and left the canopy with ambient only.
    vec3 sunL = sunColor * sh;
    // Wave 15 (forest6): sunset-weighted direct gain. The 17.6 h hillside catches a low, warm
    // sun the port's Lambert term under-reads; lifting only the direct (ndl-weighted) term keeps
    // the dense shade dark (an unshadowed additive fill flattened the crown contrast and cost
    // SSIM). 1.0 at TOD 15.0-16.2, up to 1 + gain at the 7.9 deg tLowSun camera.
    // Wave 20 (forest10): the low-sun direct gain is a SUN effect; keep it off the moon (night).
    float lowK = (1.0 - smoothstep(canopyLowSun.y, canopyLowSun.z, sunDir.z))
              * clamp(1.0 - twNight, 0.0, 1.0);
    vec3 sunLow = vec3(1.0) + lowK * canopyLowSun.x * vec3(1.03, 0.97, 1.03);
    // Wave 16 (forest7): warm grazing-sun fill (see canopy_imp.frag); same band + night gating.
    float lowWarmK = smoothstep(canopyWarmFill.y, canopyWarmFill.z, sunDir.z)
                   * (1.0 - smoothstep(0.25, 0.42, sunDir.z))
                   * clamp(1.0 - twNight, 0.0, 1.0);
    ambient *= 1.0 + lowWarmK * canopyWarmFill.x * vec3(1.06, 0.98, 0.90);
    vec3 color = albedo * (ambient * mix(0.88, 1.0, sh)
                           + sunColor * ndl * TW_INV_PI * sh * sunLow
                           + twGroundBounce(N) * ao);
    // additive warm fill: sharp ndl weighting (only the sun-facing leaves light up)
    color += albedo * vec3(1.05, 0.96, 0.88) * (lowWarmK * canopyWarmFill.w * ndl * ndl);
    // local lights: Lambert only (the reference's LOCAL_LIGHTS_CHEAP for heavy-overdraw foliage)
    color += twLocalDiffuse(vWorld, N, albedo) * ao;
    // light that entered a leaf somewhere else and left here
    color += albedo * skyIrr * 0.55 * (1.0 - sh) * ao;

    if (!isBark)
    {
        // backlit leaves glow (VegNodes.vegTranslucency, strength 0.5) * the shadowed sun colour
        float back = clamp(dot(-N, sunDir), 0.0, 1.0);
        float fwd = pow(clamp(dot(-V, sunDir), 0.0, 1.0), 3.0) * 0.7 + 0.3;
        vec3 tint = albedo * vec3(1.25, 1.45, 0.55) + vec3(0.012, 0.018, 0.0);
        color += tint * (back * fwd * 0.5 * (aoIn * 0.6 + 0.4)) * sunL * sunLow;
    }

    // Wave 16 (forest7): low-sun shadow lift (see canopy_imp.frag); same band + night gating.
    color = pow(max(color, vec3(0.0)), vec3(1.0 - lowWarmK * canopyWarmGamma));
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
