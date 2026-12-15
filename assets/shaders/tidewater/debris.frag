#version 330

// M1 Wave 5: natural + wooden shoreline debris, following reference world/debris/NatureMaterial.js
// and debris/DebrisShapes.js. One material for every item; the per-vertex kind picks the
// procedural surface:
//   kind 0 stone (cove stones, pebbles, pumice)     param = palette 0 basalt .. 1 limestone
//   kind 1 coconut / husk                            param < 1.5 age; >= 1.5 husk
//   kind 2 seaweed / sargassum mat                   param = dryness
//   kind 3 shell (clam / turban)                      param = hue (+1 turban)
//   kind 4 coral rubble                               param = bleach; vInfo.z >= 1 head
//   kind 5 fallen palm frond                          param = dryness
//   kind 6 driftwood log / branch                     param = bark remnants
//   kind 7 loose board / plank                        param = paint; vColor.rgb = paint tint
//   kind 8 hard bits: rope (0), float (1), bottle (2)  vColor.rgb = base colour
// Lighting is the shared one (sampleShadow, twSkyAmbient, twGroundBounce, twCloudShadow,
// twLocalLights, twFog), so debris receives sun/cloud/lamp shadows and the haze like the sand.
//
// vUv = (u, v, kind, param); vInfo = (seed, size, style, extra); vColor.rgb = tint, a = AO.
//
// Wave 7 ("TW_WETROCK", uniform twWetRock; 0 = Wave-5 behaviour): intertidal stones / shells were
// darkened too hard with no sheen. The wet film is now lighter (0.72 -> 0.86), glossier and lit:
// a tight glint + broad wet sheen + fresnel sky reflection, plus a moving foam-lace line at the
// swash waterline so the stones read as washed by the same water as the rock shader.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec4 vUv;
in vec4 vInfo;

uniform float twWetRock;

out vec4 fragColor;

vec3 rdSrgb(float r, float g, float b)
{
    vec3 c = vec3(r, g, b);
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main()
{
    vec3 N = normalize(vNormal);
    vec3 p = vWorld;
    float kind = vUv.z;
    float param = vUv.w;
    float seed = vInfo.x;
    float size = vInfo.y;
    float style = vInfo.z;

    // shared world-space noise: blotches, fine mottle, grit
    float n1 = twFbm(p.xz * 3.3 + vec2(seed * 9.1, seed * 4.7), 2);
    float n2 = twFbm(p.xz * 13.0 + vec2(seed * 17.3, 2.1), 2);
    float n3 = twNoise(p.xz * 41.0 + vec2(seed * 5.3, 7.7));

    vec3 col = vec3(0.5);
    float rough = 0.82;

    if (kind < 0.5)
    {
        // ---- stone (debrisStoneSurface): basalt .. grey .. coral limestone .. ochre, pits, veins
        vec3 basalt = rdSrgb(0.15, 0.145, 0.14);
        vec3 grey = rdSrgb(0.40, 0.38, 0.35);
        vec3 lime = rdSrgb(0.76, 0.72, 0.63);
        vec3 ochre = rdSrgb(0.55, 0.40, 0.28);
        float pal = fract(param);
        vec3 c = mix(basalt, grey, smoothstep(0.12, 0.42, pal));
        c = mix(c, lime, smoothstep(0.50, 0.72, pal));
        c = mix(c, ochre, smoothstep(0.88, 0.97, pal));
        c *= 0.85 + 0.30 * fract(seed * 7.31 + 0.17);
        c *= (n1 - 0.5) * 0.55 + 1.0;
        c *= (n2 - 0.5) * 0.40 + 1.0;
        float pits = smoothstep(0.62, 0.85, n2) * smoothstep(0.45, 0.80, pal);
        c = mix(c, c * 0.55, pits * 0.6);
        float vein = smoothstep(0.03, 0.0, abs(fract(n1 * 7.0 + seed * 3.0) - 0.5))
                   * (1.0 - smoothstep(0.3, 0.5, pal));
        c = mix(c, rdSrgb(0.70, 0.68, 0.62), vein * 0.6);
        // a damp algae film on stones sitting in / near the water
        float wetOld = smoothstep(1.1, 0.2, p.z);
        float wetNew = smoothstep(1.35, 0.45, p.z);
        float wetK = mix(wetOld, wetNew, twWetRock);
        c = mix(c, rdSrgb(0.20, 0.27, 0.10), smoothstep(0.55, 0.78, n1 + n3 * 0.25) * wetK * 0.42);
        c *= mix(mix(1.0, 0.72, wetOld * 0.6), mix(1.0, 0.86, wetNew * 0.75), twWetRock);
        col = c;
        rough = 0.78 + n2 * 0.12 - mix(wetOld * 0.12, wetNew * 0.38, twWetRock);
    }
    else if (kind < 1.5)
    {
        // ---- coconut / husk: green -> brown -> grey with age; husk pieces show pale coarse fibre
        float age = min(param, 1.0);
        float inner = step(1.5, param);
        vec3 c = mix(rdSrgb(0.40, 0.42, 0.12), rdSrgb(0.37, 0.23, 0.11), smoothstep(0.18, 0.55, age));
        c = mix(c, rdSrgb(0.36, 0.32, 0.27), smoothstep(0.70, 0.95, age));
        c = mix(c, rdSrgb(0.52, 0.37, 0.21), inner);
        float fib = twFbm(vec2(vUv.x * 7.0 + seed * 3.0, vUv.y * 30.0), 2);
        c *= (fib - 0.5) * mix(0.9, 1.4, inner) + 1.0;
        c = mix(c, c * 0.62, smoothstep(0.55, 0.78, n2) * 0.6);
        // three eye spots around the stem end: small dark blotches
        c = mix(c, c * 0.45, smoothstep(0.86, 0.94, n3) * 0.7);
        col = c;
        rough = mix(0.62, 0.86, max(smoothstep(0.2, 0.6, age), inner)) + fib * 0.08;
    }
    else if (kind < 2.5)
    {
        // ---- seaweed / sargassum mat: golden olive fresh, drying to brittle black, bleached tips
        float dry = param;
        vec3 c = mix(rdSrgb(0.46, 0.30, 0.08), rdSrgb(0.26, 0.22, 0.08), smoothstep(0.35, 0.70, n2));
        c = mix(c, rdSrgb(0.12, 0.08, 0.04), smoothstep(0.50, 0.70, n1) * 0.6);
        c = mix(c, rdSrgb(0.075, 0.06, 0.045), smoothstep(0.25, 0.75, dry));
        c = mix(c, rdSrgb(0.42, 0.38, 0.29), smoothstep(0.62, 0.78, n2 + n1 * 0.2) * smoothstep(0.5, 1.0, dry) * 0.55);
        float rib = 0.5 + 0.5 * sin(vUv.y * 46.0 + n1 * 5.0);
        c *= (rib - 0.5) * 0.35 + 0.90;
        c *= (n3 - 0.5) * 0.4 + 1.0;
        col = c;
        rough = mix(0.55, 0.88, smoothstep(0.2, 0.7, dry)) - 0.05;
    }
    else if (kind < 3.5)
    {
        // ---- shell: ribbed cup / turban spiral, white/cream/pink/orange by hue, growth bands
        float turban = step(1.0, param);
        float hue = fract(param);
        vec3 base = mix(rdSrgb(0.92, 0.90, 0.84), rdSrgb(0.90, 0.80, 0.62), smoothstep(0.30, 0.50, hue));
        base = mix(base, rdSrgb(0.90, 0.64, 0.60), smoothstep(0.62, 0.72, hue));
        base = mix(base, rdSrgb(0.80, 0.52, 0.30), smoothstep(0.85, 0.95, hue));
        vec3 dark = mix(rdSrgb(0.50, 0.32, 0.20), rdSrgb(0.35, 0.30, 0.32), step(0.5, fract(seed * 4.4)));
        float ribs = 0.5 + 0.5 * sin(vUv.y * 22.0 + n1 * 3.0);
        float growth = 0.5 + 0.5 * sin(vUv.x * 38.0 + n1 * 6.0);
        float spiral = 0.5 + 0.5 * sin(vUv.x * 22.0 + vUv.y * 1.0 + n1 * 4.0);
        float bandK = mix(smoothstep(0.60, 0.90, growth) * 0.35, smoothstep(0.45, 0.75, spiral) * 0.75, turban);
        vec3 c = mix(base, dark, bandK);
        c *= (ribs * 0.12 + 0.92) * ((n1 - 0.5) * 0.20 + 1.0);
        col = c;
        rough = 0.42 + n2 * 0.20;
    }
    else if (kind < 4.5)
    {
        // ---- coral rubble: porous bleached skeleton, stained grey/algae on old pieces
        float head = step(0.5, style);
        float bleach = fract(param);
        float pit = smoothstep(0.55, 0.82, n3);
        vec3 c = mix(rdSrgb(0.50, 0.48, 0.42), rdSrgb(0.88, 0.86, 0.80), bleach);
        c = mix(c, rdSrgb(0.40, 0.42, 0.30), smoothstep(0.60, 0.75, n1) * (1.0 - bleach) * 0.6);
        float groove = (1.0 - smoothstep(0.20, 0.34, n2)) * head;
        c *= (1.0 - pit * 0.35) * (1.0 - groove * 0.4);
        col = c;
        rough = 0.88;
    }
    else if (kind < 5.5)
    {
        // ---- dry palm frond: parallel veins, olive-yellow drying to straw, brown, grey
        float dry = param;
        vec3 c = mix(rdSrgb(0.44, 0.42, 0.17), rdSrgb(0.60, 0.50, 0.30), smoothstep(0.10, 0.45, dry));
        c = mix(c, rdSrgb(0.46, 0.32, 0.16), smoothstep(0.45, 0.75, dry));
        c = mix(c, rdSrgb(0.40, 0.36, 0.30), smoothstep(0.80, 1.0, dry) * 0.7);
        c = mix(c, rdSrgb(0.24, 0.22, 0.16), smoothstep(0.55, 0.80, n1) * 0.55);
        float vein = 0.5 + 0.5 * sin(vUv.y * 95.0 + n2 * 4.0);
        c *= (vein - 0.5) * 0.28 + 0.90;
        float rib = 1.0 - smoothstep(0.055, 0.10, abs(vUv.y - 0.5));
        c = mix(c, rdSrgb(0.56, 0.50, 0.32), rib * 0.55);
        col = c;
        rough = 0.74 + dry * 0.14;
    }
    else if (kind < 6.5)
    {
        // ---- driftwood: bleached silver-grey with warm patches, open grain, checks, bark remnants
        float bark = param;
        float g1 = twFbm(vec2(vUv.x * 1.15 + seed * 11.0, vUv.y * 15.0), 3);
        // checks: a raw (near-uniform) noise so only a few percent of the surface cracks; an fbm
        // clusters around 0.5 and read as one big dark patch on every short branch.
        float g2 = twNoise(vec2(vUv.x * 3.1 + seed * 3.0, vUv.y * 7.0));
        float lines = smoothstep(0.07, 0.0, abs(fract(g1 * 3.0 + n2 * 0.6) - 0.5));
        float crack = smoothstep(0.022, 0.0, abs(g2 - 0.5)) * smoothstep(0.35, 0.65, g1);
        vec3 c = mix(rdSrgb(0.63, 0.61, 0.57), rdSrgb(0.83, 0.81, 0.77), smoothstep(0.30, 0.70, n1 + (g1 - 0.5) * 0.5));
        c = mix(c, rdSrgb(0.66, 0.57, 0.46), smoothstep(0.55, 0.80, g1) * 0.45);
        c *= ((n2 - 0.5) * 0.35 + 1.0) * (1.0 - lines * 0.35) * (1.0 - crack * 0.62);
        float barkM = smoothstep(0.55, 0.68, n1 + (g2 - 0.5) * 0.30) * smoothstep(0.42, 0.62, bark);
        c = mix(c, mix(rdSrgb(0.14, 0.10, 0.07), rdSrgb(0.27, 0.19, 0.12), g1), barkM);
        col = c;
        rough = 0.80 + crack * 0.12 - barkM * 0.08;
    }
    else if (kind < 7.5)
    {
        // ---- loose board / plank: weathered timber, optional flaking paint in the tint colour
        float grain = twFbm(vec2(vUv.x * 0.85 + seed * 5.0, vUv.y * 26.0), 3);
        float paint = smoothstep(0.28, 0.62, param + (n1 - 0.5) * 0.9);
        vec3 wood = mix(rdSrgb(0.42, 0.37, 0.30), rdSrgb(0.62, 0.58, 0.51), grain);
        wood *= (n2 - 0.5) * 0.3 + 0.95;
        vec3 c = mix(wood, vColor.rgb * (0.80 + 0.45 * grain), paint);
        col = c;
        rough = 0.78;
    }
    else
    {
        // ---- hard bits: rope / float / bottle; the tint carries the colour
        float rope = 1.0 - step(0.5, param);
        vec3 c = vColor.rgb * (0.80 + 0.40 * n1);
        float twist = 0.5 + 0.5 * sin(vUv.x * 34.0 + vUv.y * 8.0 + n2 * 4.0);
        c = mix(c, c * 0.62, rope * (1.0 - twist) * 0.55);
        c *= (n3 - 0.5) * 0.25 + 1.0;
        col = c;
        rough = mix(0.78, 0.35, step(0.5, param) * (1.0 - step(1.5, param)));
    }

    // ---- lighting (shared): sun shadow + cloud / hill modulation, sky ambient, ground bounce
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 amb = twSkyAmbient(N);
    float sh = sampleShadow(vWorld, N, ndl);
    vec3 lit = amb * mix(0.92, 1.0, sh) + sunColor * ndl * TW_INV_PI * sh;
    lit += twGroundBounce(N) * twCloudShadow(vWorld);

    float ao = vColor.a;
    vec3 albedo = col * vColor.rgb;
    // kind 8 stores its colour in vColor.rgb already; don't apply the tint twice
    if (kind > 7.5) albedo = col * ao;
    else albedo *= ao;

    vec3 V = normalize(eyePos - vWorld);
    vec3 color = albedo * lit;
    color += twLocalLights(vWorld, N, V, albedo, rough);
    // Wave 7 wet film: sun glint + fresnel sky + a moving foam-lace line at the swash waterline
    if (twWetRock > 0.5)
    {
        float wetN = smoothstep(1.35, 0.42, p.z + (n1 - 0.5) * 0.25);
        float wl = 0.34 + 0.15 * sin(time * 0.85 + p.x * 0.33 + p.y * 0.27);
        float band = 1.0 - smoothstep(0.02, 0.20, abs(p.z - wl));
        float fn = twFbm(vec2(p.x * 2.1 + p.y * 1.4, time * 0.42), 2);
        float foamK = band * smoothstep(0.54, 0.82, fn * 0.70 + n2 * 0.30) * 0.62;
        foamK = clamp(foamK, 0.0, 0.60);
        vec3 H = normalize(sunDir + V);
        float ndh = max(dot(N, H), 0.0);
        float fres = pow(1.0 - max(dot(N, V), 0.0), 5.0);
        vec3 Rw = reflect(-V, N);
        color += sunColor * (pow(ndh, 120.0) * 0.70 + pow(ndh, 16.0) * 0.12) * wetN * 0.80;
        color += twSkyAmbient(Rw) * fres * wetN * 0.28;
        vec3 foamLit = vec3(0.82, 0.86, 0.87) * (twSkyAmbient(N) * 0.9 + sunColor * max(N.z, 0.2) * TW_INV_PI * 0.8);
        color = mix(color, foamLit, foamK * 0.70);
    }
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
