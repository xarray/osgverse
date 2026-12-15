#version 330

// M2 N9: lobster boat shading. The reference (BoatMaterials.js) is a PBR set with procedural
// hull paint (antifouling / boot stripe / cove), varnished teak / teak-and-holly sole, metal /
// plastic / rope fittings, emissive navigation + instrument lights and a transparent glass radar
// dome. The P15 port only did vColor albedo + rough (metal/pattern were dropped, no shadow, no
// emissive, no clearcoat). This file restores the material split; it is one shader with a
// `boatKind` uniform because every bucket is its own mesh:
//   0 hull      antifouling / boot stripe / white topsides / cove stripe painted by hull height,
//               clearcoat on the gelcoat, salt scum + algae + streaks + scuffs
//   1 gelcoat   white fibreglass deck / lining / house / console; pattern 1 non-skid (matte),
//               2 wheelhouse interior panels, 3 headliner
//   2 wood      varnished teak / mahogany grain from the reference's uv, pattern 1 plain (brass /
//               paint), 2 teak-and-holly sole
//   3 fittings  stainless / bronze / painted metal / plastic / rope / fabric: per-vertex rough +
//               metal, plus light pattern tweaks
//   4 trap      vinyl-coated wire traps (the reference alpha-tests the netting; kept opaque here)
//   5 glow      nav lights / radar / chart plotter / gauges / flood / cabin dome / LCD: the
//               reference's emissive formulas (`vColor * (night * K + base)`), with a simple
//               animated radar sweep; albedo = vColor * 0.06 like the reference
//   6 glass     radar dome: transparent high-reflection dielectric (the wheelhouse "windows" are
//               open holes in the baked gelcoat walls in both the reference and this port, so the
//               cabin interior + its emissive instruments show through them)
// Every opaque part now receives the cascaded sun shadow (+ cloud shadow, folded in sampleShadow)
// and the night agent's local lights (twLocalLights: cabin dome / instruments / nav lights /
// flashlight). `TW_BOATMAT=0` (twBoatMat < 0.5) restores the P15 shading verbatim.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec2 vUV;
in vec4 vAux;
in vec3 vLocal;

uniform vec3 waterAbsorption;    // 1/m
uniform vec3 waterScattering;    // 1/m
uniform float twBoatMat;         // 1 = M2 N9 materials, 0 = P15 fallback
uniform float boatKind;          // 0 hull, 1 gelcoat, 2 wood, 3 fittings, 4 trap, 5 glow, 6 glass

out vec4 fragColor;

// sRGB hex -> linear (the reference's col(0x...) and the generator's C(0x...) both linearise)
vec3 srgb(float r, float g, float b)
{
    vec3 c = vec3(r, g, b) / 255.0;
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main()
{
    vec3 N = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    float ndv = dot(N, V);
    if (ndv < 0.0) { N = -N; ndv = -ndv; }
    ndv = max(ndv, 1e-4);

    vec3 albedo = max(vColor.rgb, vec3(0.0));
    float rough = clamp(vColor.a, 0.04, 1.0);
    float metal = 0.0;
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 amb = twSkyAmbient(N);

    // above the water: sun + sky; below: the same attenuation the reef/fish/whale use
    float sub = smoothstep(waterLevel + 0.02, waterLevel - 0.35, vWorld.z);
    vec3 sigT = waterAbsorption + waterScattering;
    float depth = max(waterLevel - vWorld.z, 0.0);
    vec3 sunAtt = exp(-sigT * depth / max(sunDir.z, 0.15));
    vec3 ambAtt = exp(-sigT * depth * 1.2) * 0.85 + vec3(0.0, 0.02, 0.04) * exp(-depth * 0.1);

    // ------------------------------------------------------------ P15 fallback (TW_BOATMAT=0)
    if (twBoatMat < 0.5)
    {
        vec3 lit = amb * (0.55 + 0.45 * clamp(N.z, 0.0, 1.0)) + sunColor * (ndl * TW_INV_PI);
        vec3 litSub = amb * ambAtt + sunColor * (ndl * TW_INV_PI) * sunAtt;
        float gloss = 1.0 - rough;
        vec3 H = normalize(sunDir + V);
        float specPow = mix(8.0, 380.0, gloss * gloss);
        float spec = pow(max(dot(N, H), 0.0), specPow) * (0.04 + 0.9 * gloss * gloss);
        vec3 specCol = vec3(1.0);
        float fres = 0.04 + 0.96 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
        vec3 color = albedo * mix(litSub, lit, sub)
                   + sunColor * spec * specCol * mix(0.5, 1.0, sub) * (0.35 + 0.65 * ndl)
                   + amb * fres * mix(0.15, 0.05, rough) * (metal > 0.5 ? 1.6 : 0.5);
        color += twLocalLights(vWorld, N, V, albedo, rough);
        color = twFog(color, vWorld, fogDensity);
        fragColor = vec4(color, 1.0);
        return;
    }

    // reference boat frame: local = (-x_ref, z_ref, y_ref), so ref = (-local.x, local.z, local.y)
    vec3 p = vec3(-vLocal.x, vLocal.z, vLocal.y);
    float pattern = vAux.z;
    float roughAux = clamp(vAux.x, 0.04, 1.0);

    // ------------------------------------------------------------ boat-glass (radar dome)
    if (boatKind > 5.5)
    {
        // physical( color 0xa9bec4, roughness 0.03..0.38, ior 1.5, transparent, opacity 0.16..0.38 )
        vec3 Ng = N;
        vec3 Vg = V;
        float f = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);
        vec3 R = reflect(-Vg, Ng);
        vec3 refl = twSkyAmbientDir(normalize(vec3(R.xy, max(R.z, 0.02))));
        vec3 H = normalize(sunDir + Vg);
        float sh = sampleShadow(vWorld, Ng, max(dot(Ng, sunDir), 0.0));
        float glint = pow(max(dot(Ng, H), 0.0), 620.0) * 4.0 * sh;
        float haze = twFbm(vec2(vUV.x * 3.0, vUV.y * 9.0) + vec2(1.7, 4.3), 3);
        float salt = clamp(haze * 0.8 + 0.1, 0.0, 1.0);
        float alpha = clamp(0.16 + salt * 0.20 + f * 0.5, 0.12, 0.85);
        vec3 tint = srgb(169.0, 190.0, 196.0);
        vec3 col = refl * (0.45 + 0.9 * f) + sunColor * glint
                 + tint * (amb * 0.35 + sunColor * max(dot(Ng, sunDir), 0.0) * TW_INV_PI * 0.25);
        col += twLocalLights(vWorld, Ng, Vg, tint * 0.5, 0.15);
        col = twFog(col, vWorld, fogDensity);
        fragColor = vec4(col, alpha);
        return;
    }

    // ------------------------------------------------------------ material split
    float clearcoat = 0.0;
    vec3 emissive = vec3(0.0);

    if (boatKind < 0.5)
    {
        // ---- hull: BoatMaterials.js createHull -- painted by height in the boat frame
        float tS = clamp((p.z + 3.9) / 8.2, 0.0, 1.0);
        float sheer = pow(tS, 2.2) * 0.62 + 0.98 + pow(max(1.0 - tS / 0.2, 0.0), 2.0) * 0.04;
        float boot = p.y - smoothstep(0.8, 4.3, p.z) * 0.06;
        float aaB = fwidth(boot) + 1e-4;
        float aboveBottom = smoothstep(-aaB, aaB, boot - 0.05);
        float aboveStripe = smoothstep(-aaB, aaB, boot - 0.15);
        float below = sheer - p.y;
        float aaS = fwidth(below) + 1e-4;
        float cove = smoothstep(-aaS, aaS, below - 0.1) * (1.0 - smoothstep(-aaS, aaS, below - 0.122));

        float n1 = twFbm(vec2(p.z * 0.9, p.y * 2.4) + vec2(p.x * 0.9, 3.1), 3);
        float streakN = twFbm(vec2(p.z * 7.0, p.y * 0.45) + vec2(p.x * 7.0, 1.3), 2);
        float scuffN = twFbm(vec2(p.z * 2.2, p.y * 34.0) + vec2(p.x * 2.2, 5.7), 2);

        vec3 c = mix(srgb(122.0, 29.0, 21.0), srgb(15.0, 26.0, 48.0), aboveBottom);
        c = mix(c, srgb(242.0, 239.0, 230.0), aboveStripe);
        c = mix(c, srgb(15.0, 26.0, 48.0), cove);

        // waterline scum on the white, algae on the antifouling just below the boot top
        float scum = (1.0 - smoothstep(0.16, n1 * 0.09 + 0.42, boot)) * aboveStripe
                   * clamp(n1 * 0.6 + 0.7, 0.0, 1.0);
        c = mix(c, srgb(139.0, 123.0, 87.0), scum * 0.32);
        float algae = smoothstep(-0.35, 0.03, boot) * (1.0 - aboveBottom)
                    * clamp(n1 + 0.45, 0.0, 1.0);
        c = mix(c, srgb(44.0, 58.0, 31.0), algae * 0.45);

        // faint vertical weathering streaks under the gunwale
        float streak = smoothstep(0.3, 0.75, streakN) * smoothstep(0.05, 0.2, below)
                     * (1.0 - smoothstep(0.4, 0.95, below)) * aboveStripe;
        c = mix(c, srgb(162.0, 149.0, 121.0), streak * 0.2);

        // scuffs where the traps come over the rail (starboard, aft of the wheelhouse)
        float side = smoothstep(-0.2, 0.2, -p.x) * (1.0 - smoothstep(-0.6, 0.2, p.z))
                   * smoothstep(-3.7, -2.8, p.z);
        float scuff = smoothstep(0.45, 0.8, scuffN) * smoothstep(0.13, 0.18, below)
                    * (1.0 - smoothstep(0.45, 0.7, below)) * (side * 0.8 + 0.2);
        c = mix(c, srgb(95.0, 94.0, 89.0), scuff * 0.55);

        albedo = c;
        rough = clamp(mix(mix(0.75, 0.35, aboveBottom), 0.2, aboveStripe) + scum * 0.25
                      + scuff * 0.3, 0.05, 1.0);
        clearcoat = aboveBottom * (1.0 - scum * 0.5) * (1.0 - scuff * 0.6);
        metal = 0.0;
    }
    else if (boatKind < 1.5)
    {
        // ---- gelcoat: white fibreglass; pattern 1 non-skid, 2 wheelhouse interior, 3 headliner
        float grip = step(abs(pattern - 1.0), 0.5);
        float panel = step(abs(pattern - 2.0), 0.5);
        float head = step(abs(pattern - 3.0), 0.5);
        float grime = twFbm(vec2(p.x * 1.7, p.z * 1.7) + vec2(p.y * 1.7, 2.3), 3);
        float lowDirt = 1.0 - smoothstep(0.38, 1.15, p.y);
        albedo *= 1.0 - (0.16 * grime + 0.10 * lowDirt) * (1.0 - grip);
        if (grip > 0.5) rough = clamp(0.72 + 0.10 * grime, 0.3, 0.95);
        else rough = clamp(roughAux + grime * 0.18 + lowDirt * 0.12, 0.15, 0.95);
        if (panel > 0.5)
        {
            // warm, yellowed off-white paint; interior sees mostly ambient (the cabin dome / the
            // instrument glow are local lights), so a slightly lower albedo keeps it from glowing
            albedo *= vec3(0.86, 0.83, 0.76) * (0.9 + 0.1 * twFbm(vec2(p.x * 3.0, p.y * 3.0), 2));
            rough = clamp(rough * 0.85 + 0.12, 0.2, 0.9);
        }
        if (head > 0.5) { albedo *= 0.88; rough = 0.8; }
        metal = 0.0;
    }
    else if (boatKind < 2.5)
    {
        // ---- wood: varnished teak / mahogany, grain follows uv.x; pattern 1 plain, 2 teak+holly
        float plain = step(abs(pattern - 1.0), 0.5);
        float sole = step(abs(pattern - 2.0), 0.5);
        float g1 = twFbm(vec2(vUV.x * 0.8, vUV.y * 30.0) + vec2(0.37, 0.0), 2);
        float g2 = twFbm(vec2(vUV.x * 10.0, vUV.y * 170.0) + vec2(5.1, 0.0), 2);
        float rings = sin(vUV.y * 150.0 + g1 * 5.0 + vUV.x * 0.6) * 0.5 + 0.5;
        float grain = clamp(rings * 0.45 + g2 * 0.22 + g1 * 0.22 + 0.28, 0.0, 1.0);
        vec3 wood = mix(srgb(74.0, 35.0, 15.0), srgb(156.0, 91.0, 43.0), grain);

        float pv = vUV.y / 0.1;
        float pf = abs(fract(pv) - 0.5);
        float aaP = fwidth(pv) + 1e-4;
        float holly = smoothstep(0.5 - 0.06 - aaP, 0.5 - 0.06, pf);
        float caulk = smoothstep(0.5 - 0.012 - aaP, 0.5 - 0.012, pf);
        vec3 teak = mix(srgb(107.0, 63.0, 29.0), srgb(168.0, 116.0, 69.0), grain);
        float tone = 0.85 + 0.25 * twHash(vec2(floor(pv), 7.0));
        teak *= tone;
        teak = mix(teak, srgb(217.0, 201.0, 166.0), holly * (1.0 - caulk));
        teak = mix(teak, srgb(28.0, 20.0, 14.0), caulk);
        wood = mix(wood, teak, sole);

        albedo = mix(wood, vec3(1.0), plain) * albedo;   // vColor is ~white for the wood bucket
        rough = clamp(roughAux + g2 * 0.04 * (1.0 - plain), 0.08, 1.0);
        if (sole > 0.5) rough = clamp(0.45 + 0.25 * twNoise(vec2(p.x * 1.3, p.z * 1.3)), 0.2, 0.9);
        clearcoat = 0.75 * (1.0 - sole * 0.7);
        metal = 0.0;
    }
    else if (boatKind < 4.5)
    {
        // ---- fittings / trap: per-vertex rough + metal. The reference adds procedural detail for
        // interior patterns 4..9 (wrinkle paint, pages, chart, photo, label, fabric); here only the
        // roughness / tone response is kept.
        metal = clamp(vAux.y, 0.0, 1.0);
        rough = clamp(roughAux + (1.0 - metal) * 0.04, 0.05, 1.0);
        if (pattern > 3.5 && pattern < 4.5)
            rough = clamp(rough + 0.10 * (twFbm(vec2(p.x * 2.0, p.z * 2.0) + p.y, 2) - 0.5), 0.1, 1.0);
        if (pattern > 8.5) rough = 0.68;
        if (boatKind > 3.5)
        {
            // trap: painted wire; the reference alpha-tests the net, the port keeps the solid panel
            rough = 0.62;
            metal = 0.0;
        }
    }
    else
    {
        // ---- glow: nav lights / radar / chart / gauges / flood / cabin dome / LCD
        float mode = pattern;
        float night = twNight;
        vec3 vc = vColor.rgb;
        float m0 = step(abs(mode - 0.0), 0.5);   // nav light
        float m1 = step(abs(mode - 1.0), 0.5);   // radar PPI
        float m2 = step(abs(mode - 2.0), 0.5);   // chart plotter
        float m3 = step(abs(mode - 3.0), 0.5);   // gauge dial
        float m4 = step(abs(mode - 4.0), 0.5);   // flood / spot
        float m5 = step(abs(mode - 5.0), 0.5);   // cabin dome
        float m6 = step(abs(mode - 6.0), 0.5);   // LCD
        // BoatMaterials.js:553-556: nav = vColor * (night*7+1.5), flood = * (night*9+0.02),
        // dome = * (night*2.2+0.02), lcd = * (night*0.5+0.45)
        emissive += vc * m0 * (night * 7.0 + 1.5);
        emissive += vc * m4 * (night * 9.0 + 0.02);
        emissive += vc * m5 * (night * 2.2 + 0.02);
        emissive += vc * m6 * (night * 0.5 + 0.45);
        float back = night * 1.5 + 0.55;
        emissive += vc * (m1 + m2 + m3) * back * 0.65;

        if (m1 > 0.5)
        {
            // radar: head-up PPI with a 24 rpm sweep (reference: 2.513 rad/s, trail exp(-5 da))
            vec2 q = (vUV - 0.5) * 2.0;
            float r = length(q);
            float ang = atan(q.x, q.y);
            float da = fract((time * 2.513 - ang) / 6.2831853);
            float trail = exp(-da * 5.0);
            float beam = smoothstep(0.0, 0.01, da);
            float ringD = abs(fract(r * 3.0 + 0.5) - 0.5);
            float ring = 1.0 - smoothstep(0.012, 0.03, ringD);
            float landN = twFbm(q * 2.3 + vec2(1.7, 0.4) + 0.5, 3);
            float land = smoothstep(0.18, 0.4, landN + q.x * 0.35) * smoothstep(0.3, 0.45, r);
            float inside = 1.0 - smoothstep(0.96, 0.99, r);
            float echoes = land * (trail * 0.75 + 0.25);
            vec3 radar = (vec3(0.0, 0.012, 0.04)
                        + vec3(0.05, 0.22, 0.28) * (ring * 0.5)
                        + vec3(1.0, 0.72, 0.12) * echoes
                        + vec3(0.15, 0.9, 0.35) * (beam * 0.8 + trail * 0.08))
                        * inside + vec3(0.01, 0.015, 0.02);
            emissive = mix(emissive, radar * 1.3 * (night * 1.6 + 0.45), m1);
        }
        if (m3 > 0.5)
        {
            // gauge: backlit ticks + an orange needle (reference: 24 ticks, slow needle sweep)
            vec2 gq = (vUV - 0.5) * 2.0;
            float gr = length(gq);
            float ga = atan(gq.x, gq.y);
            float tickF = abs(fract(ga / 6.2831853 * 24.0) - 0.5);
            float ticks = (1.0 - smoothstep(0.08, 0.15, tickF)) * smoothstep(0.72, 0.76, gr)
                        * (1.0 - smoothstep(0.86, 0.9, gr)) * (1.0 - smoothstep(2.3, 2.4, abs(ga)));
            float needleA = sin(time * 0.7 + p.x * 13.0) * 0.06 + p.x * 3.7 + 0.3;
            vec2 nd = vec2(sin(needleA), cos(needleA));
            float along = dot(gq, nd);
            float perp = length(gq - nd * along);
            float needle = (1.0 - smoothstep(0.025, 0.045, perp)) * step(-0.1, along)
                         * (1.0 - smoothstep(0.68, 0.72, along));
            vec3 gauge = (vec3(0.9, 0.95, 1.0) * ticks + vec3(1.0, 0.45, 0.08) * needle)
                       * (night * 1.4 + 0.25) + vec3(0.004);
            emissive = mix(emissive, gauge, m3);
        }
        albedo = vc * 0.06;
        rough = 0.3;
        metal = 0.0;
    }

    // ------------------------------------------------------------ shading
    // the cascaded sun shadow + cloud shadow (sampleShadow folds twCloudShadow in)
    float sh = sampleShadow(vWorld, N, ndl);
    vec3 sunL = sunColor * sh;

    float gloss = 1.0 - rough;
    vec3 H = normalize(sunDir + V);
    float ndh = max(dot(N, H), 0.0);
    float specPow = mix(8.0, 420.0, gloss * gloss);
    float spec = pow(ndh, specPow) * (0.04 + 0.9 * gloss * gloss);
    vec3 specCol = mix(vec3(1.0), albedo, metal);
    vec3 diffCol = albedo * (1.0 - metal * 0.6);

    // clearcoat: a much sharper second lobe + a little sky mirror over the gelcoat (hull, varnish)
    float cc = 0.0;
    if (clearcoat > 0.001)
    {
        float ccPow = mix(64.0, 700.0, clearcoat);
        cc = pow(ndh, ccPow) * 1.25 * clearcoat;
    }

    float fres = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);
    vec3 R = reflect(-V, N);
    vec3 envR = twSkyAmbientDir(normalize(vec3(R.xy, max(R.z, 0.03))));
    // sky mirror on smooth non-metals and metals (the reference's IBL specular stand-in)
    vec3 reflTint = mix(vec3(1.0), albedo, metal);
    vec3 envRefl = envR * fres * reflTint * (gloss * gloss) * mix(0.55, 1.5, metal);

    vec3 ambLit = amb * (0.55 + 0.45 * clamp(N.z, 0.0, 1.0));
    vec3 lit = ambLit + sunL * (ndl * TW_INV_PI);
    vec3 litSub = amb * ambAtt + sunL * (ndl * TW_INV_PI) * sunAtt;

    vec3 color = diffCol * mix(litSub, lit, sub)
               + sunL * spec * specCol * mix(0.5, 1.0, sub) * (0.35 + 0.65 * ndl)
               + envRefl * mix(0.25, 1.0, sub)
               + sunL * cc * vec3(1.0) * ndl * mix(0.6, 1.0, sub)
               + envR * fres * clearcoat * 0.08 * (1.0 - rough) * mix(0.3, 1.0, sub);
    // the boat's own cabin / nav lights and the flashlight (and the wet hull's glint); the metal
    // gets a little less diffuse so the local highlights read as reflections
    color += twLocalLights(vWorld, N, V, albedo * (1.0 - metal * 0.5), rough);
    color += emissive;
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
