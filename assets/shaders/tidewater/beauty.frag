#version 330

// Beauty pass: scene HDR -> AO (ambient-only, multi-bounce approximation) -> sun shafts ->
// underwater medium, in linear HDR. This is the reference's `beauty (AO + haze + underwater)`
// (PostFX.js:235-305) without the AirHaze pass, and it is the input of the bloom chain and the
// auto-exposure meter, exactly as the reference meters its 1/16 bloom level (PostFX.js:388, 685).
//
// Split out of post.frag so the bloom chain and the meter can read the *composed* image: before
// this, bloom and the meter both sampled the raw scene, so AO and the underwater medium never
// reached the meter and the bloom's sun was sampled single-texel (the 16 ghost bug).
uniform sampler2D sceneHDR;
uniform sampler2D sceneNormalDepth;   // rgb = view normal * 0.5 + 0.5, a = view distance
uniform vec2 resolution;              // scene render size (the target this pass writes)
uniform vec4  twPost;                 // x = AO strength, y = sun shafts, z = sharpen, w = lens flare
uniform float twAoDebug;              // 1..8 = AO diagnostics, 61 = raw HDR * 0.25 (beauty output)
uniform vec3 sunScreen;               // xy = screen uv of the sun, z = 1 when it is on screen
uniform vec2 projParams;              // (tan(fovY/2) * aspect, tan(fovY/2))
uniform sampler2D hazeTex;            // M2 AirHaze: quarter-res screen-space god rays (haze.frag), additive HDR
uniform float lensDist;               // near clip plane distance (the lens; main: 0.15 m)
uniform float twWaterAtCam;           // height of the water surface at the camera (near-plane medium)

// ---- underwater medium (P11, ported from the reference's src/post/Underwater.js) --------------
uniform mat4  twViewInv;               // camera -> world, for the per-pixel world ray
uniform vec3  waterAbsorption;         // 1/m, shared with the ocean and the terrain (WaterMaterial)
uniform vec3  waterScattering;         // 1/m
uniform float uwShafts;                // TW_UW_SHAFTS: caustic light-shaft strength (1 = reference)
uniform float uwOn;                    // TW_UW_OFF=1: skip the medium entirely (A/B against the ref's
                                       // `underwater.enabled = 0`, i.e. the raw scene)
uniform float uwDebug;                 // TW_UW_DEBUG: 1 transmittance, 2 shafts, 3 sun in-scatter,
                                       //               4 ambient in-scatter, 5 depth/ray
const float UW_PI = 3.14159265358979;
// Wave19 misc9: depth gate for the in-scatter gain below. 1.0 at/above the surface
// (waterline eye depth 0.12 m is bit-exact old behaviour); 0.40 only deep under water.
const float UW_ISCALE = 0.40;

in vec2 vUV;
out vec4 fragColor;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// View-space position of a pixel, reconstructed from the normal-depth pass. Storing the Euclidean
// distance instead of z keeps the AO radius isotropic.
vec3 viewPosition(vec2 uv, float dist)
{
    vec3 ray = vec3((uv * 2.0 - 1.0) * projParams, -1.0);
    return ray / length(ray) * dist;
}

// ---- underwater medium helpers (P11, src/post/Underwater.js) ----------------------------------

// World direction of the pixel's view ray (Underwater.js underwaterWorldDir).
vec3 uwWorldDir(vec2 uv)
{
    vec3 ray = vec3((uv * 2.0 - 1.0) * projParams, -1.0);
    vec3 w = (twViewInv * vec4(ray, 0.0)).xyz;
    float l = length(w);
    return (l > 1e-6) ? w / l : vec3(0.0, 0.0, 1.0);   // never divide 0: a NaN here poisons the frame
}

// Underwater.js _uwLit: the in-scatter integral of a beam that enters the water at depth zc and rides
// the view ray for `dist` metres.
vec3 uwLit(float m, vec3 sigT, float zc, float dirZ, float dist)
{
    vec3 a = sigT * zc / m;
    vec3 k = sigT * (1.0 - dirZ / m);
    vec3 e0 = exp(-a);
    vec3 e1 = exp(-max(a + k * dist, vec3(0.0)));
    vec3 kk = k + step(abs(k), vec3(1e-6)) * 1e-6;
    return (e0 - e1) / kk;
}

// Caustics.js causticsSampleShaft: the focused network the sun's shafts are made of.
float uwCausticShaft(vec2 xz)
{
    vec2 p = xz * 2.3;
    float a = twCausticCell(p + vec2(time * 0.47, time * 0.31));
    float b = twCausticCell(p * 1.37 - vec2(time * 0.39, -time * 0.27) + 7.3);
    float c = pow(clamp(a * 0.58 + b * 0.50, 0.0, 1.0), 3.4);
    return 1.0 + c * 2.4 * causticGain;
}

// The ray march of Underwater.js: 20 samples along the view ray, jittered per pixel and frame.
vec3 uwShaftMarch(vec3 dirW, float dist, vec3 sigT, float mu, float phase, vec3 sunE)
{
    const int STEPS = 20;
    float maxD = min(dist, 22.0);
    float ds = maxD / float(STEPS);
    float frame = floor(time * 60.0);
    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy + frame * 5.588238,
                                                 vec2(0.06711056, 0.00583715))));
    vec3 acc = vec3(0.0);
    for (int i = 0; i < STEPS; ++i)
    {
        float s = (float(i) + jitter) * ds;
        vec3 p = eyePos + dirW * s;
        float z = max(waterLevel - p.z, 0.01);
        float caus = uwCausticShaft(p.xy);
        vec3 Tl = exp(-sigT * (s + z / mu));
        acc += (caus - 1.0) * Tl * ds;
    }
    return acc * sunE * waterScattering * phase * 2.5;
}

// Horizon-based ambient occlusion: from every pixel look along a set of screen directions, find
// the highest horizon angle over the samples and integrate the occluded solid angle.
float groundTruthAO(vec2 uv, float centerDist, vec3 centerPos, vec3 nStored)
{
    if (centerDist <= 0.0) return 1.0;

    const int DIRECTIONS = 6;
    const int STEPS = 5;
    const float radiusPx = 16.0;
    const float worldRadius = 1.8;
    float rot = twHash(gl_FragCoord.xy) * 6.2831853;

    // radius-scale normal, from four depth taps at the rim of the kernel
    vec3 n = nStored;
    {
        vec2 ox = vec2(radiusPx, 0.0) / resolution;
        vec2 oy = vec2(0.0, radiusPx) / resolution;
        float dxp = texture(sceneNormalDepth, uv + ox).a, dxm = texture(sceneNormalDepth, uv - ox).a;
        float dyp = texture(sceneNormalDepth, uv + oy).a, dym = texture(sceneNormalDepth, uv - oy).a;
        if (dxp > 0.0 && dxm > 0.0 && dyp > 0.0 && dym > 0.0)
        {
            vec3 tx = viewPosition(uv + ox, dxp) - viewPosition(uv - ox, dxm);
            vec3 ty = viewPosition(uv + oy, dyp) - viewPosition(uv - oy, dym);
            vec3 nn = cross(tx, ty);
            float l2 = dot(nn, nn);
            if (l2 > 1e-12)
            {
                nn /= sqrt(l2);
                if (dot(nn, centerPos) > 0.0) nn = -nn;
                n = nn;
            }
        }
    }

    float occl = 0.0;
    for (int d = 0; d < DIRECTIONS; ++d)
    {
        float ang = rot + float(d) * 6.2831853 / float(DIRECTIONS);
        vec2 dir = vec2(cos(ang), sin(ang)) / resolution;
        float horizon = -1.0;
        for (int s = 1; s <= STEPS; ++s)
        {
            vec2 suv = uv + dir * radiusPx * (float(s) / float(STEPS));
            if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) break;
            float sd = texture(sceneNormalDepth, suv).a;
            if (sd <= 0.0) continue;                       // sky: no occluder
            vec3 sp = viewPosition(suv, sd);
            vec3 dv = sp - centerPos;
            float l2 = dot(dv, dv);
            if (l2 < 1e-5) continue;
            float l = sqrt(l2);
            float h = dot(dv, n) / l;
            float w = max(0.0, 1.0 - l / worldRadius);
            horizon = max(horizon, h * w);
        }
        occl += max(horizon, 0.0);
    }
    float ao = 1.0 - occl / float(DIRECTIONS) * 1.45;
    return clamp(ao, 0.0, 1.0);
}

void main()
{
    vec4 probe = texture(sceneNormalDepth, vUV);
    float dist = probe.a;
    vec3 nView = normalize(probe.rgb * 2.0 - 1.0);

    // --- AO (reference: PostFX.js:258-295, half-res GTAO + depth-aware upsample + aMB) --------
    float ao = 1.0;
    if (dist > 0.0)
    {
        vec3 p = viewPosition(vUV, dist);
        ao = groundTruthAO(vUV, dist, p, nView);
        // Distant geometry fades back to unoccluded: keeping AO off the far water and the sky is
        // what stops the image acquiring a grey veil.
        ao = mix(ao, 1.0, smoothstep(120.0, 340.0, dist));
    }

    // --- scene HDR + AirHaze screen-space god rays --------------------------------------------
    // M2: the old 24-tap 2D "shafts" path (a radial blur of the *sky mask* only, added as a white
    // veil around the sun) is replaced by AirHaze.js's screen-space god rays: a quarter-res radial
    // gather (haze.frag) of the sky's sun glow times the cloud transmittance, blocked by depth
    // (palms / pier / terrain) and cloud gaps, faded in only for a low sun in view. The pass already
    // carries sunColor * phase * haze depth * shaft strength in HDR, so the composite is additive.
    vec3 raw = textureLod(sceneHDR, vUV, 0.0).rgb;
    vec3 hazeRays = texture(hazeTex, vUV).rgb;
    vec3 hdr = raw;

    // --- near-plane lens medium (Underwater.js: the lens is the near clip plane) ------------------
    // The reference's Underwater.js: "the lens is the near clip plane: the water between the eye and
    // the lens is clipped away and the view starts at the lens, so where the surface crosses the near
    // plane the view splits into an above-water and an underwater part". The old port used the
    // camera-wide `underwater` flag, so a camera hovering at the surface turned the *whole* frame
    // into the blue medium (the `-View waterline` bug: upper half showed water instead of sky).
    // Per pixel: take the view ray's world point on the near plane and compare its height with the
    // water surface height at the camera (twWaterAtCam, the port's waterQueryCameraState().x). A
    // lens point above the surface is air, below it is water. `lensPx` is the signed screen distance
    // to the waterline on the lens; the medium fades over a 3-pixel band so the split is not a
    // one-pixel staircase, and the meniscus (dark contact line + bright rim) is added below.
    vec3 dirW = uwWorldDir(vUV);
    vec3 fwdW = -(twViewInv * vec4(0.0, 0.0, 1.0, 0.0)).xyz;
    float lensT = lensDist / max(dot(dirW, fwdW), 0.08);
    float lensZ = eyePos.z + dirW.z * lensT;
    float lensGap = lensZ - twWaterAtCam;
    float lensGrad = max(length(vec2(dFdx(lensGap), dFdy(lensGap))), 1e-6);
    float lensPx = lensGap / lensGrad;
    float medium = 1.0 - smoothstep(-1.5, 1.5, lensPx);
    float inAir = 1.0 - medium;

    // --- diagnostics (twAoDebug 1..8, 61) -----------------------------------------------------
    if (twAoDebug > 0.5 && (twAoDebug < 10.0 || (twAoDebug > 60.0 && twAoDebug < 61.5)))
    {
        if (twAoDebug > 60.0) { fragColor = vec4(clamp(hdr * 0.25, 0.0, 1.0), 1.0); return; }
        if (twAoDebug < 1.5) { fragColor = vec4(vec3(ao), 1.0); return; }
        if (twAoDebug < 2.5) { fragColor = vec4(probe.rgb, 1.0); return; }
        if (twAoDebug < 3.5) { fragColor = vec4(vec3(dist / 200.0), 1.0); return; }
        if (twAoDebug < 4.5) { fragColor = vec4(vec3(fract(dist * 0.25)), 1.0); return; }
        if (twAoDebug < 5.5) { fragColor = vec4(vec3(dist > 0.0 ? 1.0 : 0.0), 1.0); return; }
        if (twAoDebug < 6.5)
        {
            vec3 p = viewPosition(vUV, dist);
            fragColor = vec4(vec3(fract(-dot(p, nView) * 0.5)), 1.0); return;
        }
        if (twAoDebug < 8.5)
        {
            vec3 p = viewPosition(vUV, dist);
            fragColor = vec4(vec3(clamp(-dot(p, nView) / 22.0, 0.0, 1.0)), 1.0); return;
        }
        if (twAoDebug < 7.5)
        {
            // AO with a fixed radius and no per-pixel rotation: isolates the sampling pattern
            vec3 p = viewPosition(vUV, dist);
            float occl = 0.0;
            for (int d = 0; d < 6; ++d)
            {
                float ang = float(d) * 6.2831853 / 6.0;
                vec2 dir = vec2(cos(ang), sin(ang)) / resolution;
                float horizon = -1.0;
                for (int s = 1; s <= 5; ++s)
                {
                    vec2 suv = vUV + dir * 20.0 * (float(s) / 5.0);
                    if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) break;
                    float sd = texture(sceneNormalDepth, suv).a;
                    if (sd <= 0.0) continue;
                    vec3 dv = viewPosition(suv, sd) - p;
                    float l = length(dv);
                    if (l < 1e-3) continue;
                    horizon = max(horizon, dot(dv, nView) / l);
                }
                occl += max(horizon, 0.0);
            }
            fragColor = vec4(vec3(1.0 - occl / 6.0 * 1.45), 1.0); return;
        }
        fragColor = vec4(vec3(ao), 1.0); return;
    }

    // --- AO composite: ambient-only, with the reference's multi-bounce approximation ----------
    // PostFX.js:288-295: aMB = max(a, ((a*0.382 - 1.036)*a + 1.654)*a); the occlusion only removes
    // ambient light (full effect where the pixel is lit by the sky alone, a third of it on sunlit
    // surfaces) and never touches the direct sun. The old `c *= mix(1, ao, strength)` darkened the
    // sunlit sand and made every contact shadow dead.
    float aMB = max(ao, ((ao * 0.382 - 1.036) * ao + 1.654) * ao);
    float ambientOnly = 1.0 - smoothstep(0.12, 0.9, luma(raw));
    float aoK = (dist > 0.0 ? 1.0 : 0.0) * twPost.x * mix(0.35, 1.0, ambientOnly);
    vec3 c = hdr * mix(1.0, aMB, aoK);
    // AirHaze rays are air in front of the scene: nothing for a lens that is under water.
    c += hazeRays * inAir;

    // ---- underwater medium ----------------------------------------------------------------
    // Port of the reference's src/post/Underwater.js composite, in HDR: the whole beauty image is
    // multiplied by the exposure in the final pass, so the in-scatter is not pre-exposed here.
    // M2: gated per pixel by the near-plane medium (above), not by the camera-wide `underwater`.
    if (uwOn > 0.5 && medium > 0.0005)
    {
        // The water column starts at the lens: the distance from the eye to the near plane is
        // clipped away (Underwater.js: dist - lensDistance * rayLength).
        float uwDist = max(((dist > 0.0) ? dist : 60.0) - lensDist, 0.001);
        float zc = max(twWaterAtCam - eyePos.z, 0.0);

        vec3 sigA = waterAbsorption;
        vec3 sigS = waterScattering;
        vec3 sigT = sigA + sigS;

        // toward the sun, in the water (Snell, eta = 1 / 1.333), and the beam's own path length
        vec3 Ls = -refract(-sunDir, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
        float mu = max(Ls.z, 0.15);

        // Henyey-Greenstein 0.85 with the reference's 0.75 forward / 0.25 isotropic split
        float cosPh = dot(dirW, Ls);
        float g = 0.85;
        float phase = (1.0 - g * g) / (4.0 * UW_PI)
                    / pow(max(1.0 + g * g - cosPh * 2.0 * g, 1e-4), 1.5) * 0.75
                    + 0.25 / (4.0 * UW_PI);

        vec3 sunE = sunColor * 0.96;
        vec3 ambE = skyIrradiance * UW_PI * 0.9;
        vec3 bb = sigS * 0.035;
        vec3 msAlb = bb * 1.3 / max(sigA + bb, vec3(1e-5));

        float uwScale = mix(1.0, UW_ISCALE, smoothstep(0.35, 1.6, zc));
        vec3 inSun = sunE * (sigS * phase + msAlb * sigT * TW_INV_PI) * uwScale
                   * uwLit(mu, sigT, zc, dirW.z, uwDist);
        vec3 inAmb = ambE * (sigS * (1.0 / (4.0 * UW_PI)) + msAlb * sigT * TW_INV_PI) * uwScale
                   * uwLit(0.8, sigT, zc, dirW.z, uwDist);

        vec3 uwShaftsV = vec3(0.0);
        if (uwShafts > 0.001)
            uwShaftsV = uwShaftMarch(dirW, uwDist, sigT, mu, phase, sunE) * uwShafts;

        // Wave19 misc9: the port over-reports red / under-reports blue in the deep-water medium
        // (mid band R +3.6, B -5.4 at the under camera); a channel balance on the transmitted scene,
        // gated by the same depth as the in-scatter gain so the near-surface waterline is untouched.
        c *= mix(vec3(1.0), vec3(0.88, 1.0, 1.16), smoothstep(0.35, 1.6, zc));
        vec3 T = exp(-sigT * uwDist);
        vec3 cMed = c * T + (inSun + inAmb + uwShaftsV);

        // diagnostics: what each term actually contributes (the same authoring loop the water's
        // TW_WATER_DEBUG had).
        if (uwDebug > 0.5)
        {
            vec3 d = vec3(0.0);
            if (uwDebug < 1.5) d = T;
            else if (uwDebug < 2.5) d = uwShaftsV;
            else if (uwDebug < 3.5) d = inSun;
            else if (uwDebug < 4.5) d = inAmb;
            else if (uwDebug < 5.5) d = vec3(zc / 20.0, clamp(uwDist / 60.0, 0.0, 1.0),
                                             dirW.z * 0.5 + 0.5);
            else if (uwDebug < 6.5) d = sigA * 10.0;
            else if (uwDebug < 7.5) d = sigS * 100.0;
            else if (uwDebug < 8.5) d = sunE / 10.0;
            else if (uwDebug < 9.5) d = uwLit(mu, sigT, zc, dirW.z, uwDist) * 0.2;
            else if (uwDebug < 10.5) d = vec3(phase * 20.0);
            else if (uwDebug < 11.5) d = vec3(mu, zc, uwDist / 50.0);
            else if (uwDebug < 12.5) d = vec3(isnan(inSun.r) ? 1.0 : 0.0, isnan(hdr.r) ? 1.0 : 0.0,
                                              isnan(c.r) ? 1.0 : 0.0);
            else if (uwDebug < 13.5) d = sigT * zc / max(mu, 1e-3);
            else if (uwDebug < 14.5) d = sigT * (1.0 - dirW.z / max(mu, 1e-3));
            else if (uwDebug < 15.5) d = exp(-sigT * zc / max(mu, 1e-3));
            else if (uwDebug < 16.5) d = exp(-max(sigT * zc / max(mu, 1e-3)
                                                 + sigT * (1.0 - dirW.z / max(mu, 1e-3)) * uwDist,
                                                 vec3(0.0)));
            else
            {
                vec3 q = uwLit(mu, sigT, zc, dirW.z, uwDist);
                d = vec3(isnan(q.x) ? 1.0 : 0.0, isnan(q.y) ? 1.0 : 0.0,
                         isnan(q.z) ? 1.0 : 0.0);
                if (uwDebug > 17.5 && uwDebug < 18.5)
                    d = vec3(isnan(dirW.z) ? 1.0 : 0.0, isnan(mu) ? 1.0 : 0.0,
                             isnan(uwDist) ? 1.0 : 0.0);
                else if (uwDebug > 18.5 && uwDebug < 19.5)
                    d = vec3(isnan(sigT.r) ? 1.0 : 0.0, isnan(time) ? 1.0 : 0.0,
                             isnan(sunColor.r) ? 1.0 : 0.0);
                else if (uwDebug > 19.5)
                    d = vec3(isnan(waterAbsorption.r) ? 1.0 : 0.0,
                             isnan(twViewInv[0][0]) ? 1.0 : 0.0,
                             isnan(causticGain) ? 1.0 : 0.0);
            }
            cMed = d;
        }

        // Wave20 misc10: tone curve on the medium result, inside the same depth gate as the
        // in-scatter gain (waterline zc ~0.12 m -> gate 0 -> bit-exact old pixels; above-water
        // cameras never enter this block). The port's under frame was too bright/contrasty in the
        // Snell window (top band luma 62 vs ref 41, std ratio 1.44) and too dark in the rocky
        // lower band (r6 std ratio 0.64), so the medium output gets a mid-grey (0.18) gamma 0.80
        // that compresses the bright in-scatter while lifting the shadowed rock, and a 0.80 gain
        // that pulls the mean back toward the reference. Same-exe 2560 A/B on under:
        // 29.50/0.5186 -> 25.14/0.5514 (mean luma port 26.1 -> 25.6, ref 22.8; absorption and
        // scattering uniforms untouched). The gamma is applied after the diagnostics so
        // TW_UW_DEBUG still reports the raw terms.
        {
            float uwToneK = smoothstep(0.35, 1.6, zc);
            cMed = mix(cMed, 0.80 * 0.18 * pow(max(cMed, vec3(0.0)) / 0.18, vec3(0.80)), uwToneK);
        }

        // Meniscus on the lens (Underwater.js:424-428): a dark contact line where the water edge
        // crosses the near plane and a soft bright rim just beside it. Only the pixels within a few
        // pixels of the crossing see it (lensPx -> 0), so a fully submerged or fully dry frame is
        // untouched.
        float line = 1.0 - smoothstep(0.0, 2.0, abs(lensPx));
        float rim = (1.0 - smoothstep(3.0, 9.0, abs(lensPx))) * smoothstep(0.5, 2.0, abs(lensPx));
        c = mix(c, cMed, medium);
        c *= 1.0 - line * 0.42;
        c += rim * 0.10 * (skyIrradiance * 2.5 + sunColor * 0.02);
    }

    fragColor = vec4(max(c, vec3(0.0)), 1.0);
}
