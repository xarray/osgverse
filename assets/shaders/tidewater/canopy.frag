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

out vec4 fragColor;

void main()
{
    float part = vMat.x;
    float aoIn = vMat.y;
    float cr = vMat.z;
    float seed = vIDat.w;
    bool isBark = part < 0.5 || part > 4.5;
    bool isShrub = part > 2.5;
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
    albedo *= vec3(1.14, 0.94, 1.14);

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
    sh = mix(sh, 1.0, clamp(shadowDisable, 0.0, 1.0));
    // The shadowed key colour: translucency is multiplied by it (reference lighting multiplies
    // the translucency term by the same light colour as the diffuse term, so leaves in shadow
    // or under a cloud do not glow). M2 N1: sunColor is the key light and already carries the
    // moon colour after sunset, so the direct term is the moon's at night; the old
    // (1 - nightK) factor zeroed the moon key and left the canopy with ambient only.
    vec3 sunL = sunColor * sh;
    vec3 color = albedo * (ambient * mix(0.88, 1.0, sh)
                           + sunColor * ndl * TW_INV_PI * sh
                           + twGroundBounce(N) * ao);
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
        color += tint * (back * fwd * 0.5 * (aoIn * 0.6 + 0.4)) * sunL;
    }

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
