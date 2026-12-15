#version 330

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec3 vUv;

out vec4 fragColor;

// 0 on the pier / boardwalk / beach props; 1 on Joe's stall body (props.inc buildFishStand). The
// stall's counter front and back wall sit in the stall's own shade, where the port's shared fill
// (blue sky + the bright sand bounce) reads ~1.6x the reference (counter 0.21 vs 0.13 sRGB).
// Gated so the pier/beach pixels are byte-identical.
uniform float twStall;

void main()
{
    vec3 N = normalize(vNormal);
    vec3 albedo = vColor.rgb;
    vec3 V = normalize(eyePos - vWorld);

    if (vUv.z > 4.5)
    {
        // Netting (material 5): a thin sheet. It is a shadow caster, and a surface 4 mm thick that
        // both casts and receives the same shadow map breaks into a triangular acne pattern, which
        // at the stall's 2-5 m is far more visible than the shadow it is supposed to receive. So
        // the net takes direct sun unshadowed and keeps the ambient/ground bounce terms.
        float ndlN = max(dot(N, sunDir), 0.0);
        vec3 c = albedo * (twSkyAmbient(N) + sunColor * ndlN * TW_INV_PI);
        // M1-E (agreed with m1-light): twGroundBounce is irradiance/PI, so it multiplies the
        // albedo like the reference's `hookBounce * diffuseColor`; adding it as radiance put a
        // white fill on dark down-facing planks.
        c += albedo * twGroundBounce(N) * twCloudShadow(vWorld);
        c += twLocalLights(vWorld, N, V, albedo, 0.85);
        fragColor = vec4(twFog(c, vWorld, fogDensity), 1.0);
        return;
    }

    if (vUv.z > 2.5 && vUv.z < 3.5)
    {
        // Lantern glass (material 3): the pier / plaza / boardwalk / T-head lanterns and path
        // lights. The reference draws these with the village glass material (kind = lantern):
        // pale warm glass by day, and at night the glass itself is the light -- glassEmissive =
        // (1.0, 0.64, 0.30) * 6 * flicker * nightOn (VillageMaterials.js) with the lantern's warm
        // local light on top. The port previously shaded them as timber, so the pier arch lantern
        // at the bottom-left of the night village view was a dark brown lamp with only a weak
        // local-light response instead of the reference's bright lantern (and the path lights /
        // pier lamps read as unlit posts).
        float ndlG = max(dot(N, sunDir), 0.0);
        float shG = sampleShadow(vWorld, N, ndlG);
        vec3 dayGlass = vec3(0.90, 0.80, 0.62)
                      * (twSkyAmbient(N) + sunColor * ndlG * TW_INV_PI * shG);
        float nightOn = smoothstep(0.15, 0.75, twNight);
        float flicker = sin(time * 9.0 + 1.3) * sin(time * 5.3 + 0.7) * 0.12 + 0.9;
        vec3 glow = vec3(1.0, 0.64, 0.30) * 6.0 * flicker;
        vec3 c = mix(dayGlass, glow, nightOn);
        fragColor = vec4(twFog(c, vWorld, fogDensity), 1.0);
        return;
    }

    // mat 4 = the pier entrance-arch piles (props_detail.inc twPierDetail::add): the reference's
    // arch post is dark weathered wood; the port's flat grey post matches the day frame but under
    // the arch lantern reads 1.8x too bright (night-village (0,1245) 207,185,148 vs 118,92,58).
    // Shade it as timber and darken at night only, so the daylight post stays byte-identical.
    if (vUv.z < 0.5 || (vUv.z > 3.5 && vUv.z < 4.5))
    {
        // Timber. Rings run with the board, so the noise is stretched along u and tight across v.
        float grain = twFbm(vec2(vUv.x * 0.55, vUv.y * 22.0), 4);
        float rings = 0.5 + 0.5 * sin(vUv.y * 78.0 + grain * 9.0);
        float fibre = twFbm(vec2(vUv.x * 0.35, vUv.y * 120.0), 2);
        albedo *= 0.80 + 0.28 * grain;
        albedo *= 0.93 + 0.12 * rings;
        albedo *= 0.95 + 0.10 * fibre;

        if (twStall > 0.5)
        {
            // Joe's stall body: the reference's StallKit walls are the weathered Poly-Haven
            // planks -- heavy grain, sparse dark knots and grey weathering streaks over dark
            // timber. Mean-preserving (the flat plank() tints in props_scene carry the tone),
            // so this only adds the board texture the reference has and the port lacked.
            float gS = twFbm(vec2(vUv.x * 1.7 + 3.1, vUv.y * 30.0), 4);
            float ringS = 0.5 + 0.5 * sin(vUv.y * 60.0 + gS * 8.0 + vUv.x * 0.9);
            albedo *= 0.72 + 0.56 * gS;
            albedo *= 0.86 + 0.28 * ringS;
            vec2 kc = floor(vUv.xy * 2.8);
            vec2 kf = fract(vUv.xy * 2.8) - 0.5;
            vec2 ko = (vec2(twHash(kc + 3.1), twHash(kc + 7.7)) - 0.5) * 0.55;
            float kd = length((kf - ko) * vec2(1.0, 1.5));
            float knot = (1.0 - smoothstep(0.03, 0.12, kd)) * step(0.74, twHash(kc + 1.3));
            albedo *= 1.0 - 0.6 * knot;
            albedo *= 0.85 + 0.30 * twFbm(vec2(vUv.x * 0.32, vUv.y * 9.0), 2);
        }

        // Deck planks are painted, not modelled: one plane avoids each board shadowing the next at
        // a 27-degree sun. Plank width 25 cm with a 6 mm gap, tone per board from the row index.
        if (N.z > 0.5)
        {
            float row = vWorld.y / 0.252;
            float f = fract(row);
            float gap = smoothstep(0.0, 0.055, f) * smoothstep(1.0, 0.945, f);
            float tone = 0.84 + 0.30 * twHash(vec2(floor(row), 17.3));
            albedo *= tone * mix(0.28, 1.0, gap);
        }
        // Weathering: the upper faces silver out, the sides keep their tar.
        albedo = mix(albedo, albedo * vec3(1.05, 1.02, 0.98), smoothstep(0.4, 1.0, N.z));
        if (vUv.z > 3.5) albedo *= mix(1.0, 0.52, smoothstep(0.15, 0.75, twNight));
    }
    else if (vUv.z < 1.5)
    {
        // Painted boards: faint brush streaks, no grain.
        float n = twFbm(vec2(vUv.x * 0.9, vUv.y * 9.0), 3);
        albedo *= 0.92 + 0.16 * n;
        if (twStall > 0.5)
        {
            // stall posts / corner battens: the reference's dark nailed planks (weathered_planks),
            // so grain along the post with the weathering streaks; mean-preserving.
            float gS = twFbm(vec2(vUv.x * 2.4 + 1.3, vUv.y * 26.0), 3);
            albedo *= 0.74 + 0.52 * gS;
            albedo *= 0.90 + 0.20 * twFbm(vec2(vUv.x * 0.4, vUv.y * 8.0), 2);
        }
    }
    else
    {
        // Corrugated roof: stripes across the sheets, a little rust in the valleys.
        // 34 rad/m reads as broad bands at 2560 on the stall (the reference's stall roof ribs are
        // ~0.09 m); only the stall uses mat 2 here, and the tighter pitch is gated on twStall.
        float s = 0.5 + 0.5 * sin(vUv.y * mix(34.0, 70.0, twStall));
        float rust = smoothstep(0.55, 0.95, twFbm(vWorld.xy * 0.65 + 4.1, 3));
        albedo *= 0.86 + 0.22 * s;
        albedo = mix(albedo, vec3(0.20, 0.085, 0.045), rust * 0.45);
    }

    float ndl = max(dot(N, sunDir), 0.0);
    vec3 skyIrr = twSkyAmbient(N);
    vec3 ambient = skyIrr;

    float sh = sampleShadow(vWorld, N, ndl);
    // No cloud shadow on direct light: the reference's planks are shadowed only by the sun shadow
    // map, and the deck reaches them through the ground bounce below (GroundBounce.js:148).
    // Joe's stall local occlusion (twStall): vertical faces that face away from the sun (the
    // counter front) or face it but are roof-shadowed (the back wall seen through the counter) get
    // their sky fill slightly and their warm sand bounce strongly cut. Open-shade side walls
    // (grazing sun, ndl ~0.24) are untouched.
    float sideV = 1.0 - smoothstep(0.55, 0.90, abs(N.z));
    float occ = sideV * twStall * max(1.0 - smoothstep(0.02, 0.12, ndl),
                                      smoothstep(0.08, 0.24, ndl) * (1.0 - smoothstep(0.15, 0.60, sh)));
    vec3 color = albedo * (ambient * mix(0.92, 1.0, sh) * mix(1.0, 0.58, occ)
                           + sunColor * ndl * TW_INV_PI * sh);
    // M1-E (agreed with m1-light): ground bounce is irradiance/PI -> multiply the albedo
    // (reference lighting.js: `acc.indirectDiffuse += hookBounce(P,N) * diffuseColor`).
    color += albedo * twGroundBounce(N) * twCloudShadow(vWorld) * mix(1.0, 0.14, occ);
    color += twLocalLights(vWorld, N, V, albedo, 0.72);

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
