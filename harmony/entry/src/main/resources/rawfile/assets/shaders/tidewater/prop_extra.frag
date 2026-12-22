#version 330

// M1 Wave 7: procedural shoreline props (see prop_extra.vert for the attribute layout).
//   kind 0 board / narrow hull   u = arc length (m), v = 0..1 around (0 deck centre, 0.235 gunwale,
//                                0.5 keel, 0.765 gunwale, 1 deck centre); vColor.rgb = hull colour;
//                                vInfo.z = stripe palette (0 red/cream, 1 navy/pale blue, 2 green/cream)
//   kind 1 paddle / oar          param 0 = varnished wooden shaft, 1 = painted blade (vColor.rgb)
//   kind 2 washed-up float       u = 0..1 around, v = pole; vColor.rgb = base; vInfo.z = stripe palette
//   kind 3 fin / skeg            dark glass/plastic
// Lighting uses the shared sampleShadow / twSkyAmbient / twGroundBounce / twCloudShadow /
// twLocalLights / twFog (same sun, cloud shadow, hill shadow, lamps and haze as rocks/debris),
// plus a gloss term (sun glint + sky fresnel) for the gelcoat / paint / plastic.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec4 vUv;
in vec4 vInfo;

out vec4 fragColor;

vec3 peSrgb(float r, float g, float b)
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
    float len = max(vInfo.y, 0.05);
    float style = vInfo.z;

    // world-space weathering (mottling, fine scuffs, grit)
    float n1 = twFbm(p.xz * 2.7 + vec2(seed * 9.1, seed * 4.7), 2);
    float n2 = twFbm(p.xz * 13.0 + vec2(seed * 17.3, 2.1), 2);
    float n3 = twNoise(p.xz * 47.0 + vec2(seed * 5.3, 7.7));

    vec3 col = vec3(0.4);
    float rough = 0.50;
    float gloss = 0.6;
    float specPow = 48.0;

    if (kind < 0.5)
    {
        // ---- board / narrow hull: gelcoat with deck stripes, worn paint, grimy dark bottom
        float v = vUv.y;
        float sv = min(v, 1.0 - v);
        vec3 hull = vColor.rgb;
        float wear = smoothstep(0.42, 0.72, n1 + (n2 - 0.5) * 0.6);
        vec3 base = hull * (0.74 + 0.30 * n1 + 0.10 * n2);

        vec3 stripeC = style < 0.5 ? peSrgb(0.74, 0.66, 0.44)
                     : (style < 1.5 ? peSrgb(0.44, 0.58, 0.64) : peSrgb(0.74, 0.72, 0.58));
        float centerStripe = style < 1.5 ? (1.0 - smoothstep(0.012, 0.030, sv)) : 0.0;
        float railStripe = 1.0 - smoothstep(0.018, 0.034, abs(sv - 0.228));
        float paint = clamp(centerStripe * 0.92 + railStripe * 0.80, 0.0, 1.0);
        paint *= 1.0 - smoothstep(0.48, 0.74, wear * 0.8 + n3 * 0.35);

        float deck = 1.0 - smoothstep(0.13, 0.19, sv);
        base = mix(base, base * 1.05 + vec3(0.004), deck * 0.6);
        if (style > 1.5) base *= 0.48;   // the green hull is a dark, bottom-painted upturned shell
        base = mix(base, stripeC * (0.72 + 0.20 * n1), paint * 0.86);

        vec3 bottomC = style < 0.5 ? peSrgb(0.10, 0.12, 0.18)
                     : (style < 1.5 ? peSrgb(0.06, 0.08, 0.12) : peSrgb(0.05, 0.07, 0.07));
        float bottomK = smoothstep(0.38, 0.47, sv);
        base = mix(base, bottomC * (0.85 + 0.3 * n2), bottomK * 0.94);
        // sand-scoured lower edge and a few pale scratches
        base = mix(base, peSrgb(0.52, 0.46, 0.34) * (0.8 + 0.3 * n1),
                   smoothstep(0.46, 0.20, sv) * smoothstep(0.60, 0.85, n2) * 0.28);
        col = base;
        rough = mix(0.30, 0.52, bottomK * 0.6 + wear * 0.3);
        gloss = 0.85 - bottomK * 0.25;
        specPow = 56.0;
    }
    else if (kind < 1.5)
    {
        // ---- paddle: varnished wood shaft (param 0), painted red blade (param 1)
        float u = vUv.x;
        if (param < 0.5)
        {
            float grain = twFbm(vec2(u * 2.2 + seed * 7.0, vUv.y * 5.0 + n1), 3);
            vec3 wood = mix(peSrgb(0.34, 0.22, 0.11), peSrgb(0.58, 0.42, 0.24), grain);
            wood *= 0.86 + 0.28 * n2;
            col = wood;
            rough = 0.34;
            gloss = 0.40;
            specPow = 40.0;
        }
        else
        {
            vec3 paintC = vColor.rgb * (0.82 + 0.30 * n1);
            float edge = abs(vUv.y - 0.5) * 2.0;
            float worn = smoothstep(0.70, 0.92, n2 * 0.7 + edge * 0.35 + n3 * 0.2);
            paintC = mix(paintC, peSrgb(0.50, 0.36, 0.20) * (0.85 + 0.25 * n1), worn * 0.45);
            col = paintC;
            rough = 0.38;
            gloss = 0.45;
            specPow = 44.0;
        }
    }
    else if (kind < 2.5)
    {
        // ---- washed-up float: striped plastic / foam, sun-faded and grimy
        vec3 baseC = vColor.rgb * (0.82 + 0.28 * n1);
        vec3 stripeC = style < 0.5 ? peSrgb(0.92, 0.90, 0.84)
                     : (style < 1.5 ? peSrgb(0.90, 0.84, 0.66) : peSrgb(0.86, 0.70, 0.20));
        float band = step(0.5, fract(vUv.x * 2.0 + 0.25 + 0.1 * sin(seed * 9.0)));
        vec3 c = mix(baseC, stripeC * (0.82 + 0.22 * n1), band * 0.85);
        c *= 0.86 + 0.26 * n2;
        c = mix(c, peSrgb(0.22, 0.18, 0.12), smoothstep(0.62, 0.90, n3) * 0.35);
        col = c;
        rough = 0.36;
        gloss = 0.60;
        specPow = 36.0;
    }
    else
    {
        // ---- fin / skeg: dark glass/plastic, scuffed
        col = peSrgb(0.055, 0.06, 0.07) * (0.8 + 0.5 * n1);
        col = mix(col, peSrgb(0.20, 0.22, 0.24), smoothstep(0.72, 0.92, n2) * 0.5);
        rough = 0.30;
        gloss = 0.80;
        specPow = 60.0;
    }

    // ---- shared lighting (sun shadow + cloud/hill modulation, sky ambient, ground bounce)
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 amb = twSkyAmbient(N);
    float sh = sampleShadow(vWorld, N, ndl);
    vec3 lit = amb * mix(0.92, 1.0, sh) + sunColor * ndl * TW_INV_PI * sh;
    lit += twGroundBounce(N) * twCloudShadow(vWorld);

    float ao = vColor.a;
    vec3 albedo = col * ao;
    vec3 V = normalize(eyePos - vWorld);
    vec3 color = albedo * lit;

    // gloss: sun highlight + sky fresnel reflection (damp/hazy at the swash line)
    vec3 H = normalize(sunDir + V);
    float ndh = max(dot(N, H), 0.0);
    float fres = pow(1.0 - max(dot(N, V), 0.0), 5.0);
    vec3 R = reflect(-V, N);
    float wetK = smoothstep(1.25, 0.65, p.z) * gloss;
    // (the sun sits almost opposite the review cameras: a strong flat-top glint washed the hulls
    // out to pale grey; keep only a tight, low sparkle so the paint / hull colour reads)
    color += sunColor * (pow(ndh, specPow) * 0.055 + fres * 0.02) * gloss * (0.35 + 0.65 * sh);
    color += twSkyAmbient(R) * fres * (0.04 + 0.10 * gloss) * (0.65 + 0.35 * sh);
    color += sunColor * pow(ndh, 240.0) * wetK * 0.6;

    color += twLocalLights(vWorld, N, V, albedo, rough);
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
