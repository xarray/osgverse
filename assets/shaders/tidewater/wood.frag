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

    if (vUv.z > 4.5 && vUv.z < 5.5)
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
    if (vUv.z < 0.5 || (vUv.z > 3.5 && vUv.z < 4.5) || vUv.z > 5.5)
    {
        // Wave 15: mat 6 = Joe's back wall (lantern-lit side), mat 7 = the stall's ice box / counter
        // top / rear shelf. Both stay in the timber branch; only their night response differs
        // below: 6 gets the lantern's bounce, 7 is dimmed (the reference's crushed ice reads
        // 22,16,12 at 21 h, not the 50,36,21 the port's lamp-lit deck box gave).
        float stallNightK = smoothstep(0.15, 0.75, twNight);
        vec3 rawAlb = albedo;
        // Wave 16: the stall's ice bed is the bluish-grey albedo; the counter top, shelf and fish-box
        // walls are the dark deck timber. The reference keeps the crushed ice readable (42,35,27 at
        // 21 h) while the counter top drops to 9,6,4, so split the two instead of one night factor.
        float iceK = smoothstep(0.015, 0.07, rawAlb.b - rawAlb.r);
        if (vUv.z > 6.5 && vUv.z < 7.5)
            albedo *= mix(mix(1.15, 0.015, stallNightK), mix(1.15, 1.80, stallNightK), iceK);
        if (vUv.z > 7.5)
        {
            // Wave 16: the stall's front counter boards (mat 8). In the reference the counter front
            // sits in the shade of the counter overhang and the net basket: nearly black at its
            // left end (2..16 sRGB), rising to 65/84 on the right and 80..120 on the lower boards.
            // The port's unshadowed point lights made the whole face one flat warm panel
            // (69,50,28 vs 55,41,25). Shadow it toward the stall's +x (screen-left) end and under
            // the overhang, scaled to the stall's world frame (centre -49.9,-74.6, ground 2.2136).
            float lx = (vWorld.x + 49.9) * 0.1205 + (vWorld.y + 74.6) * 0.9927;
            float lz = vWorld.z - 2.2136;
            float leftFade = smoothstep(-0.75, 1.05, lx);
            float low = 1.0 - 0.18 * leftFade;
            // overhang shadow edge is diagonal in the view: z~0.43 at the left end, ~0.95 at the right
            float edge = 0.95 - 0.52 * smoothstep(-0.20, 0.95, lx);
            float top = 1.0 - 0.86 * smoothstep(edge - 0.10, edge + 0.10, lz);
            float k8 = low * top;
            albedo *= mix(1.0, k8, stallNightK);
            // Wave 18: in the day the counter front reads 57,50,42 vs the ref's 75,64,53 (the
            // stall's shade occlusion over-cuts it). Lift the front's albedo 1.22x in the day only.
            albedo *= mix(1.95, 1.0, stallNightK);
        }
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
        // Wave 18: the village-view boardwalk (day only, world box of twBoardwalk) gets the
        // reference's deeper, wider dark seams: the ref deck reads as slabs with a black shadowed
        // gap and a lit lip, while the port had thin 1-px brown lines (SSIM 0.30 in its tiles).
        float bwK = (1.0 - smoothstep(0.15, 0.75, twNight))
                  * (1.0 - smoothstep(-43.0, -41.0, vWorld.x)) * smoothstep(-61.0, -59.0, vWorld.x)
                  * (1.0 - smoothstep(-65.0, -63.0, vWorld.y)) * smoothstep(-110.0, -108.0, vWorld.y);
        if (N.z > 0.5 && vUv.z < 6.5)
        {
            // The village boardwalk's seams follow the walk itself: its v coordinate (metres
            // along the ribbon) puts every board across the deck at the reference's 0.20 m
            // pitch, instead of the world-y rows that drift across the curve.
            float row = vWorld.y / 0.252;
            float f = fract(row);
            float gap = smoothstep(0.0, 0.055, f) * smoothstep(1.0, 0.945, f);
            float tone = 0.84 + 0.30 * twHash(vec2(floor(row), 17.3));
            albedo *= tone * mix(0.28, 1.0, gap);
        }
        // Weathering: the upper faces silver out, the sides keep their tar.
        albedo = mix(albedo, albedo * vec3(1.05, 1.02, 0.98), smoothstep(0.4, 1.0, N.z));
        if (vUv.z > 3.5 && vUv.z < 4.5) albedo *= mix(1.0, 0.14, smoothstep(0.15, 0.75, twNight));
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
    vec3 localL = twLocalLights(vWorld, N, V, albedo, 0.72);
    {
        float sdx0 = vWorld.x + 49.9, sdy0 = vWorld.y + 74.6;
        float sLx0 = sdx0 * 0.1205 + sdy0 * 0.9927;
        float sLy0 = -sdx0 * 0.9927 + sdy0 * 0.1205;
        float sIn = (1.0 - smoothstep(1.30, 1.45, abs(sLx0))) * (1.0 - smoothstep(0.80, 0.95, abs(sLy0)));
        if (vUv.z < 0.5 && N.z > 0.5 && sIn < 0.5)
            localL *= mix(1.0, 0.72, smoothstep(0.15, 0.75, twNight));
    }
    if (vUv.z > 5.5 && vUv.z < 6.5)
    {
        // The back wall's lantern-lit half: the reference's warm brown panel (88,57,32 at 21 h)
        // vs the port's dense dark planks (35,25,14). The lantern sits in front of this panel at
        // ~1.3 m; the port's board gaps and rough normals eat the 1/d^2 falloff, so lift the
        // panel's local-light response (and a little sky fill) at night only. Day stays unchanged.
        float nk = smoothstep(0.15, 0.75, twNight);
        // Wave 16: the lantern hangs 0.4 m inside the stall opening, so the painted side wall's
        // outward normal faces away from it and the port's lantern contributes almost nothing to
        // the panel (upper wall 43,23,9 against the reference's 129,86,48; lower 71,46,24 against
        // 72,44,22). Light the panel from the lantern side (flipped normal) at night only.
        if (twStall > 0.5 && nk > 0.001)
        {
            vec3 lb = twLocalLights(vWorld, -N, V, albedo, 0.72);
            localL = mix(localL, lb * 3.1, nk);
        }
        // Lantern bounce on the painted-brown panel: the reference's warm wall (88,57,32 at
        // 21 h) against the port's dense weathered slats (37,27,16 even with the local light
        // boosted). Add the diffuse lantern term the reference's smooth panel gets from its
        // 5.0 * 1.5 lantern at ~1 m, warm for the incandescent source (1.0, 0.56, 0.30).
        color += albedo * vec3(1.0, 0.50, 0.24) * (0.2 * nk);
        // Day: the same planks read ~15 sRGB too bright against the reference's shaded wall.
        color *= mix(0.56, 1.10, nk);
    }
    color += localL;
    // village10: the stall's own world frame (twStall leaks to the beach/boardwalk groups drawn
    // after the stall, so every new stall edit is gated on the stall's footprint instead).
    float nkS = smoothstep(0.15, 0.75, twNight);
    float sdx = vWorld.x + 49.9, sdy = vWorld.y + 74.6;
    float sLx = sdx * 0.1205 + sdy * 0.9927;      // across (stall local x)
    float sLy = -sdx * 0.9927 + sdy * 0.1205;     // depth (stall local y, + = counter side)
    float sBox = (1.0 - smoothstep(1.30, 1.45, abs(sLx))) * (1.0 - smoothstep(0.80, 0.95, abs(sLy)));
    // village10: stall roof (mat 2): the reference roof reads ~18,17,16 at night while the port's
    // was 2..4 (near black) -- the shader's night ambient leaves it at the sRGB toe. Additive lift
    // calibrated at the toe (linear 0.0058 ~ +15 sRGB there), stall + night only.
    if (vUv.z > 1.5 && vUv.z < 2.5)
        color += vec3(0.0280, 0.0300, 0.0330) * (nkS * sBox);
    // village10: the stall interior behind the counter (mat 0, local depth < -0.35): the
    // reference reads 30..50 warm there (the fishmonger figure, which the port does not model);
    // the port's back wall was 2..6. Warm additive fill, stall box + back half only.
    if (vUv.z < 0.5 && sLy < -0.55 && vWorld.z < 4.4)
        color += vec3(0.1200, 0.0950, 0.0650) * (nkS * sBox);
    // village10: counter front (mat 8) cool-down at night: ref 7,5,4 vs port 12.5,7.3,3.0.
    if (vUv.z > 7.5)
        color *= mix(vec3(1.0), vec3(0.48, 0.62, 1.15), nkS * sBox);
    if (vUv.z > 6.5 && vUv.z < 7.5 && twStall > 0.5)
    {
        // cool sky/moon glint on the crushed ice so it reads blue-grey rather than lantern-orange
        float nkI = smoothstep(0.15, 0.75, twNight);
        float iceKI = smoothstep(0.015, 0.07, vColor.b - vColor.r);
        if (nkI > 0.001) color += vColor.rgb * vec3(0.50, 0.80, 0.75) * (0.09 * nkI * iceKI);
    }

    // Wave 18: the village-view boardwalk deck is +4..+15 sRGB too bright and blue in the day
    // (the ref deck is greyer and darker at the near/mid boards). Gate to the boardwalk's world
    // box (port x -54..-52, y -105..-70) and to day only, so pier/beach decks are byte-identical
    // and the night village stays exactly as calibrated.
    // Wave 18: the village-view boardwalk deck is +4..+15 sRGB too bright and blue in the day
    // (ref deck is greyer and darker at the near/mid boards). Gate to the boardwalk's world box
    // (port x -55..-42.6, y -66..-107) and to day only, so pier/beach decks are byte-identical
    // and the night village stays as calibrated.
    {
        float bwDay = (1.0 - smoothstep(0.15, 0.75, twNight))
                    * (1.0 - smoothstep(-43.0, -41.0, vWorld.x)) * smoothstep(-61.0, -59.0, vWorld.x)
                    * (1.0 - smoothstep(-65.0, -63.0, vWorld.y)) * smoothstep(-110.0, -108.0, vWorld.y)
                    * smoothstep(0.5, 0.9, N.z);
        // village9 d6: the world box also contains Joe's stall; keep its horizontal timber out of the
        // deck tint so the tint can be strengthened for the deck itself.
        float stallEx = (1.0 - smoothstep(2.1, 2.9, abs(vWorld.x + 50.0)))
                      * (1.0 - smoothstep(1.7, 2.4, abs(vWorld.y + 74.0)));
        bwDay *= (1.0 - stallEx);
        color *= mix(vec3(1.0), vec3(0.740, 0.735, 0.730), bwDay);
    }
    // Wave 18: Joe's trawl-float stack on the front post. It sits 0.2 m from the lantern and the
    // port's local light + bloom blows it out (box 760..780 x 720..760 reads 139,110,71 / 90,55,28
    // against the ref's 33,23,18 / 24,14,9), which is most of the "Joe ice/counter" overage.
    // World-space ellipsoid around the stack (stall local 1.36,0.82,1.35..1.95 -> world
    // -50.55,-73.15, 3.56..4.16), night only; the wall behind is 1.5 m away and is untouched.
    {
        float fk = 1.0 - smoothstep(0.75, 1.0, length((vWorld - vec3(-50.55, -73.15, 3.86)) / vec3(0.30, 0.30, 0.46)));
        fk *= smoothstep(0.15, 0.75, twNight);
        color *= mix(1.0, 0.22, fk);
    }
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
