#version 330

// The lip sheet's shading: Breakers.js's output shader, ported to this file's GLSL library.
//
// The jet is clear glassy water while it is in the air: a dielectric Fresnel surface reflecting the
// sky (the same sky the sea reflects, so the sheet and the sea behind it belong to one moment), a
// turquoise glow when backlit (light through the thin sheet), and streaks running down the curtain
// stretched ~8x along the flow. Only the leading edge tears into aerated fingers; once the lip has
// landed the curtain is a falling mass of whitewater that dissolves into the splash-up. The lace
// pattern is the baked SurfFoam texture (density / bubbles / mottle / streaks).
//
// Premultiplied alpha over the water (blend ONE / ONE-MINUS-SRC-ALPHA): the sheet is drawn after
// the ocean, never writes depth, and is shaded in the same HDR units as the sea.

uniform sampler2D brkLace;      // (R density, G bubbles, B mottle, A streaks), repeat
// twSheet (the panel's "Lip sheet") is declared in the shared GLSL library.
uniform float twBrkDebug;       // 1 = magenta where a curtain is drawn, 2 = fade/curtain ramp

in vec4 vLip;                   // (pv, b, along, curtain length)
in vec3 vLipN;
in vec3 vWorld;
in float vFade;
in float vCurtain;

out vec4 fragColor;

const float PI = 3.14159265359;

// exact unpolarised dielectric Fresnel (the same as ocean.frag's fresnelDielectric)
float lipFresnel(float cosI, float eta)
{
    float c = clamp(cosI, 0.0, 1.0);
    float g2 = eta * eta - 1.0 + c * c;
    if (g2 < 0.0) return 1.0;
    float g = sqrt(g2);
    float a = (g - c) / (g + c);
    float b = (c * (g + c) - 1.0) / (c * (g - c) + 1.0);
    return 0.5 * a * a * (b * b + 1.0);
}

void main()
{
    if (twBrkDebug > 0.5)
    {
        if (twBrkDebug < 1.5)
        {
            fragColor = vec4(0.75, 0.0, 0.85, 1.0);   // every rasterized strip, no fade test
            return;
        }
        fragColor = vec4(vCurtain, vFade, vLip.x, 1.0);   // debug channel readout
        return;
    }
    if (vFade <= 0.002) discard;

    float v = vLip.x;
    float b = vLip.y;
    float a = vLip.z;
    float len = vLip.w;

    vec3 V = normalize(eyePos - vWorld);
    vec3 Nw = normalize(vLipN);
    vec3 N0 = gl_FrontFacing ? Nw : -Nw;
    float t = time;

    // streaks and ripples running DOWN the curtain: the lace pattern stretched ~8x along the jet
    // and moving with it. The along-crest coordinate is warped by three incommensurate sines
    // (slope kept below 1 so it never folds): the streak spacing drifts, no fixed period.
    float flowS = v * len - t * 1.1;
    float aw = a + sin(a * 0.23 + 1.7) * 1.6 + sin(a * 0.61 + 4.2) * 0.4 + sin(a * 1.37 + 0.4) * 0.12;
    vec4 sv = texture(brkLace, vec2(aw / 0.83, flowS / 3.0));
    vec4 sbv = texture(brkLace, vec2(aw / 2.9, flowS / 9.0) + vec2(0.37, 0.61));
    float sb = sbv.z;
    float hS = sv.x * 0.02 + sv.z * 0.012;

    // surface relief from the screen-space gradient of the relief (Mikkelsen)
    vec3 dpx = dFdx(vWorld);
    vec3 dpy = dFdy(vWorld);
    vec3 r1 = cross(dpy, N0);
    vec3 r2 = cross(N0, dpx);
    float det = dot(dpx, r1);
    vec3 grad = (r1 * dFdx(hS) + r2 * dFdy(hS)) * sign(det);
    vec3 N = normalize(N0 * abs(det) - grad + N0 * 1e-9);

    float NdV = max(dot(N, V), 1e-3);
    float F = lipFresnel(NdV, 1.333);
    vec3 L = sunDir;
    vec3 sun = sunColor * sampleShadow(vWorld, N, max(dot(N, L), 0.0));

    // reflection: the sky (through the local dome + the clouds it carries) and a sun glint
    vec3 Rr = reflect(-V, N);
    vec3 R = normalize(vec3(Rr.x, Rr.y, max(Rr.z, 0.004)));
    vec3 refl = twSkyDome(R) * 0.78
              + twSkyDome(normalize(vec3(R.xy, max(R.z + 0.07, 0.004)))) * 0.22;
    {
        vec4 cr = twCloudReflection(normalize(vec3(R.xy, max(R.z, 0.012))));
        refl = refl * (1.0 - cr.a) + cr.rgb;
    }
    vec3 Hh = normalize(L + V);
    vec3 spec = sun * (pow(max(dot(N, Hh), 0.0), 180.0) * 12.0) * F;

    // light through the thin sheet: turquoise when backlit
    vec3 tint = vec3(0.16, 0.62, 0.56);
    float back = pow(clamp(dot(-V, L) * 0.5 + 0.5, 0.0, 1.0), 4.0);
    // thick and deep green at the root, thin, bright and clear toward the tip
    float thin = mix(1.5, 0.7, v) * (sv.z * 0.3 + 0.8) * (sb * 0.8 + 0.6);
    vec3 glow = (sun * tint * (back * 0.9 + 0.08) + skyIrradiance * tint * 1.4) * thin;
    float aW = F + min((1.0 - F) * mix(0.42, 0.16, v) * (sv.x * 0.5 + 0.75) * (sb * 0.7 + 0.65), 0.85);
    vec3 cW = refl * F + spec + glow * (1.0 - F) * 0.42;

    // ---- aerated leading edge / the landed curtain --------------------------------
    float flowM = v * len - t * 1.1;
    vec4 flc = texture(brkLace, vec2(aw / 1.9 + 0.53, flowM / 1.8));
    float vary = flc.z - 0.5 + sin(aw * 0.29 + b * 2.1) * 0.15;
    float tipN = sin(aw * 1.3 + t * 0.3) * 0.6 + sin(aw * 4.7 + 1.3) * 0.4;
    float edge = v + tipN * 0.03 + vary * 0.04;
    float thrown = smoothstep(0.35, 0.8, b);
    // a thin, translucent aerated rim along the leading edge
    float rim = smoothstep(0.9, 0.96, edge) * (flc.z * 0.2 + 0.2) * thrown;
    // white fingers run down the curtain ahead of the rest, so along a peeling crest the broken
    // section feathers into the clear one instead of ending on a vertical line
    float fing = (sv.w * 0.55 + sv.z * 0.2)
               * (smoothstep(0.25, 0.75, sbv.w * 0.6 + sb * 0.4) * 0.8 + 0.2) * 0.34;
    float wh = smoothstep((1.0 - v) * 0.18 + 0.9 - fing, (1.0 - v) * 0.18 + 1.0 - fing, b);
    vec4 lc = texture(brkLace, vec2(aw * 0.83 + 1.9, v * len - t * 1.3) / 0.8);
    float blot = lc.z * 0.7 + lc.y * 0.3;
    float gone = smoothstep(1.0, 1.25, b);
    float clumpW = smoothstep(gone - 0.12, gone + 0.12, blot);
    float clumps = clamp((blot - gone) * 2.5, 0.0, 1.0);
    // thin aerated filaments stretched down the curtain, more of them toward the tip
    float fil = (1.0 - smoothstep(0.02, 0.12, sv.x)) * smoothstep(0.15, 0.8, v)
              * (sv.w * 0.5 + 0.25) * (sb * 0.9 + 0.3) * thrown;
    float aer = mix(max(rim, fil), 0.95, wh);
    // aerated water is a dense scatterer: bright from every side, glowing when backlit
    vec3 foamLit = (sun * (max(dot(N, L), 0.0) * 0.5 + 0.5 + back * 1.2) / PI + skyIrradiance) * 0.9;

    float tip = 1.0 - smoothstep(0.93, 1.0, edge);
    float alpha = vFade * tip * twSheet * mix(1.0, clumpW, wh);
    float aF = aer * 0.92;
    vec3 col = foamLit * mix(1.0, clumps * 0.4 + 0.75, wh) * aF + cW * (1.0 - aF);
    float aOut = (aF + aW * (1.0 - aF)) * alpha;
    if (aOut < 0.002) discard;
    fragColor = vec4(col * alpha, aOut);   // premultiplied
}
