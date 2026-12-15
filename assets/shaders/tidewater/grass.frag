#version 330

// Ground flora fragment: a port of the reference GrassField.js surface (grass, sea oats, beach
// creeper, flowers). Palette, root AO, two-tone blades, wind sheen and translucency are the
// reference's; the meadow tone is GrassField.vegMeadowTone with its detail-texture fbm replaced
// by the scene's value noise (same 173 m / 47 m scales). No post grade.

in vec3 vWorld;
in vec3 vNormal;
in vec3 vRoot;
in vec4 vData;                // hf, kind, tier, duneF
in vec3 vAux;                 // across, rnd, wind sheen

out vec4 fragColor;

// linear colour of an sRGB hex (VegNodes.C / GrassField.srgb); the reference's MEADOW tones are
// srgb(0.13,0.2,0.05) .. srgb(0.62,0.54,0.33) -> these hexes.
vec3 hexLin(int h)
{
    vec3 c = vec3(float((h >> 16) & 255), float((h >> 8) & 255), float(h & 255)) / 255.0;
    return mix(c * 0.0773993808, pow(c * 0.9478672986 + 0.0521327014, vec3(2.4)),
               step(vec3(0.04045), c));
}
float grassHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// GrassField.vegMeadowTone: the terrain's MEADOW tone at 173 m / 47 m scales, mostly fresh green
// with olive, sun-bleached yellow and a few straw-dry patches; darker lush green in damp patches.
vec3 meadowTone(vec2 xz, out float dry, out float lush)
{
    float mA = twNoise(xz * (1.0 / 173.0) + vec2(3.7, 1.1));
    float mB = twNoise(xz * (1.0 / 47.0) + vec2(9.1, 4.3));
    float m = mA * 0.55 + mB * 0.45;
    float olive = smoothstep(0.52, 0.60, m);
    float yellow = smoothstep(0.60, 0.67, m);
    float straw = smoothstep(0.66, 0.73, m + (mB - 0.5) * 0.2);
    float lushK = smoothstep(0.46, 0.37, mB * 0.7 + mA * 0.3);
    vec3 c = mix(hexLin(0x40521a), hexLin(0x5c5e24), olive);     // green -> olive
    c = mix(c, hexLin(0x807533), yellow * 0.8);                  // -> yellow
    c = mix(c, hexLin(0x9e8a54), straw * 0.55);                  // -> straw
    c = mix(c, hexLin(0x21330d), lushK * 0.75);                  // -> lush
    dry = olive * 0.4 + yellow * 0.6;
    lush = lushK;
    return c;
}

void main()
{
    float hf = vData.x;
    float kind = vData.y;
    float duneF = vData.w;
    float across = vAux.x;
    float rnd = vAux.y;
    float gust = vAux.z;
    float r = grassHash12(vRoot.xz * 1.37 + 0.51);
    float r2 = grassHash12(vRoot.xz * 2.11 + 7.3);
    float centre = (kind > 2.5 && abs(across) < 0.5) ? 1.0 : 0.0;

    // ---- albedo (reference GrassField surface)
    float dryTone, lushTone;
    vec3 tone = meadowTone(vRoot.xz, dryTone, lushTone) * (rnd * 0.34 + 0.83);
    vec3 duneBase = mix(hexLin(0x5d6232), hexLin(0x7f8a40), rnd);
    vec3 duneTip = mix(hexLin(0xb8ab6c), hexLin(0x9aa452), rnd);
    vec3 lushBase = mix(tone * 0.5, hexLin(0x2b2114), 0.3);
    float tipDry = dryTone * 0.4 + smoothstep(0.8, 1.0, rnd) * 0.35;
    vec3 lushTip = mix(tone * vec3(1.25, 1.25, 1.05), hexLin(0x9e8a54),
                       tipDry * smoothstep(0.55, 1.0, hf));
    vec3 gBase = mix(lushBase, duneBase, duneF);
    vec3 gTip = mix(lushTip, duneTip, duneF);
    vec3 grass0 = mix(gBase, gTip, smoothstep(0.05, 0.95, hf));
    // a share of the blades is dead / straw coloured (more in the dry patches)
    float dk = fract(rnd * 13.7 + r * 3.1);
    float dryBlade = dk < dryTone * 0.3 + 0.07 ? 1.0 : 0.0;
    grass0 = mix(grass0, mix(hexLin(0x9e8a54), hexLin(0x2b2114) * 1.8, rnd * 0.6)
                         * (smoothstep(0.0, 0.5, hf) * 0.4 + 0.6),
                 dryBlade * (1.0 - duneF));
    // pale midrib
    grass0 *= pow(1.0 - abs(across), 6.0) * smoothstep(0.05, 0.4, hf) * 0.18 + 1.0;
    // wind sheen: blades flattened by a gust show their paler undersides
    vec3 grass = mix(grass0, grass0 * vec3(1.3, 1.28, 1.1) + vec3(0.03, 0.03, 0.015),
                     gust * smoothstep(0.15, 0.9, hf) * 0.6);

    vec3 oatStalk = mix(hexLin(0x9c9a62), hexLin(0xc2b27a), hf);
    vec3 oatHead = mix(hexLin(0xc9b27a), hexLin(0xa8905a), rnd);
    vec3 vine = mix(mix(hexLin(0x2e5219), hexLin(0x4a7328), rnd), hexLin(0x7a8f4a), centre * 0.3)
              * (hf < 0.075 ? vec3(1.25, 1.05, 0.8) : vec3(1.0));
    vec3 flower = mix(hexLin(0xb8479c), hexLin(0xf2e8ee), smoothstep(0.35, 0.9, centre));

    vec3 c = grass;
    if (kind > 3.5) c = flower;
    else if (kind > 2.5) c = vine;
    else if (kind > 1.5) c = oatHead;
    else if (kind > 0.5) c = oatStalk;

    // self-shadowing of the sward: dark at the base of the clump (reference ao 0.32 -> 1)
    float ao = mix(0.32, 1.0, smoothstep(0.0, 0.75, hf));
    vec3 albedo = c * (kind < 2.5 ? ao : 1.0);

    // ---- lighting (same terms as the other foliage; ground bounce included)
    vec3 N = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 skyIrr = twSkyAmbient(N);
    // sampleShadow() already includes the cloud shadow (M1 twCloudInShadow=1): do not multiply it
    // in twice. M2 N1: sunColor is the key light (moon after sunset); no (1 - nightK) zeroing.
    float sh = sampleShadow(vWorld, N, ndl);
    vec3 sunL = sunColor * sh;
    vec3 color = albedo * (skyIrr * mix(0.92, 1.0, sh)
                           + sunColor * ndl * TW_INV_PI * sh
                           + twGroundBounce(N));
    color += twLocalDiffuse(vWorld, N, albedo);

    // thin blades glow when back-lit; the shadowed sun colour keeps grass in shade from glowing
    float back = pow(clamp(dot(-V, sunDir), 0.0, 1.0), 4.0);
    color += albedo * vec3(1.1, 1.3, 0.6) * (back * 0.3 * smoothstep(0.2, 1.0, hf)) * sunL;

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
