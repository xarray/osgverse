#version 330

// Alpha-cutout shadow caster, fragment stage (M1 shadows). Reproduces the foliage alpha masks of
// palm.frag (procedural coconut-frond leaflets, broad-leaf / pandanus texture alpha), fern.frag
// (procedural rounded pinnae) and canopy.frag's vegCanopyMask leaf-atlas coverage threshold,
// discards below the cut-off, then writes the same colour-depth the depth-only cascade program
// writes (gl_FragCoord.z + shadowSlopeScale * slope in R). See shadow_alpha.vert for the modes
// and the reference hooks (VegMaterials.js:505, 722).

in vec4 vColor;
in vec3 vUv;
in vec4 vIDat;

uniform int twShadowAlphaMode;
uniform float twPalmShadowThin;
uniform sampler2D leafBroad;
uniform sampler2D frondAlbedo;
uniform sampler2D leafCluster;
// Inherited from the cascade camera's StateSet (the depth-only program declares the same uniform):
// cascade 0 applies the reference depthBiasSlopeScale 1.5, the far cascades 0.
uniform float shadowSlopeScale;

out vec4 fragColor;

float saHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// M1 Wave 5: the same outlines as palm.frag vegBroadShape, for the cut-out shadow of the
// reference broadleaf plants (monstera slits / fenestrations, paddle tears, bract & flower
// shapes). Kept in sync with palm.frag (this pass cannot sample a mask texture for them).
struct SaBroad { float w; float cut; };
SaBroad saBroadShape(float part, float y, float x, float age, float W, float fseed, float seed)
{
    float ax = abs(x);
    float w = 0.0;
    float cut = 0.0;
    float rag = 1.0 - (twNoise(vec2(y * 38.0 + ((x > 0.0) ? 17.0 : 0.0), fseed * 31.0)) * 0.05
                     + age * age * 0.12 * twNoise(vec2(y * 11.0, fseed * 7.0 + x)));
    if (part < 6.5)
    {
        float yb = 0.16;
        float g = (y - yb) / (1.0 - yb);
        if (y >= yb)
            w = pow(max(sin(3.14159 * min(1.0, 0.4 + 0.6 * g)), 0.0), 0.8)
              * (1.0 - 0.15 * smoothstep(0.8, 1.0, g));
        else
        {
            float q = (yb - y) / yb;
            w = sqrt(max(1.0 - q * q * q, 0.0)) * 0.96;
            cut = (ax < 0.3 * (1.0 - y / yb)) ? 1.0 : 0.0;
        }
        w *= rag;
        float matK = smoothstep(0.28, 0.45, age);
        if (matK > 0.0 && y > yb * 0.4 && y < 0.93)
        {
            float L = W / 0.47;
            float X = ax * W;
            float Y = (y - yb) * L;
            float p = (Y - 0.55 * X) / (L * 0.8 / 5.5) + fseed * 0.37;
            float k = floor(p + 0.5);
            float e = abs(p - k);
            float hk = saHash12(vec2(k + ((x > 0.0) ? 50.0 : 0.0), fseed * 19.3));
            float r = ax / max(w, 0.05);
            float depth = mix(0.42, 0.75, hk) + (1.0 - matK) * 0.4;
            float slit = (e < 0.035 + 0.1 * smoothstep(depth, 1.0, r) && r > depth - 0.03) ? 1.0 : 0.0;
            float r0 = 0.14;
            float r1 = depth - 0.1;
            float qh = (r - r0) / max(r1 - r0, 0.05);
            float nh = (hk > 0.45) ? 2.0 : 1.0;
            float qq = fract(qh * nh);
            float hole = (qh > 0.0 && qh < 1.0 && e < 0.16 * pow(sin(3.14159 * qq), 0.6) * matK
                          && hk > 0.12) ? 1.0 : 0.0;
            cut = max(cut, max(slit, hole));
        }
    }
    else if (part < 7.5)
    {
        float yb = 0.3;
        float g = (y - yb) / (1.0 - yb);
        if (y >= yb)
            w = pow(max(sin(3.14159 * min(1.0, 0.5 + 0.5 * g)), 0.0), 0.85);
        else
        {
            float q = (yb - y) / yb;
            w = sqrt(max(1.0 - pow(q, 1.6), 0.0)) * 0.98;
            cut = (y < 0.1 && ax < 0.2 * (1.0 - y / 0.1)) ? 1.0 : 0.0;
        }
        w *= rag;
    }
    else if (part < 8.5 || (part > 9.5 && part < 10.5))
    {
        w = pow(max(sin(3.14159 * min(y * 1.02, 1.0)), 0.0), 0.5)
          * (1.0 - 0.3 * smoothstep(0.75, 1.0, y)) * rag;
        float xl = y * 22.0 + ax * 1.2 + sin(y * 31.0 + fseed * 10.0) * 0.3;
        float k = floor(xl);
        float r1 = saHash12(vec2(k + ((x > 0.0) ? 40.0 : 0.0), fseed * 7.7));
        float r2 = saHash12(vec2(k + 0.5, fseed * 3.3 + seed));
        float fx = abs(fract(xl) - 0.5);
        cut = (r1 < ((part > 9.5) ? 0.2 : 0.12) + age * 0.45
               && ax / max(w, 0.05) > mix(0.25, 0.8, r2) && fx > 0.44) ? 1.0 : 0.0;
    }
    else if (part < 9.5)
    {
        w = sin(3.14159 * min(1.0, 0.15 + y * 0.9)) * (1.0 - 0.4 * smoothstep(0.7, 1.0, y));
    }
    else
    {
        w = sin(3.14159 * min(1.0, 0.1 + y * 0.9)) * (1.0 - 0.5 * smoothstep(0.6, 1.0, y));
    }
    if (part < 7.5)
    {
        float dmg = twNoise(vec2(y * 26.0 + fseed * 17.0, x * 11.0 + seed * 9.0));
        cut = max(cut, (dmg > 0.95 - age * 0.08) ? 1.0 : 0.0);
    }
    SaBroad o;
    o.w = w;
    o.cut = cut;
    return o;
}

void main()
{
    if (twShadowAlphaMode == 1)
    {
        // ---- palm.frag mask (coconut frond; banana tears; reference broadleaf outline; old
        // strip / strap map alpha; bark opaque)
        float matId = vUv.z;
        bool isFrond = (matId > 0.5 && matId < 1.5) || (matId > 12.5 && matId < 13.5);
        bool isOldBroad = matId > 1.5 && matId < 2.5;
        bool isBanana = matId > 2.5 && matId < 3.5;
        bool isStrap = matId > 3.5 && matId < 4.5;
        bool isRefBroad = matId > 5.5 && matId < 11.5;
        float fwS = fwidth(vUv.x);
        float alpha = 1.0;
        if (isFrond)
        {
            float s = vUv.x;
            float t = vUv.y;
            float fseed = vColor.x;
            float age = vColor.y;
            float Ll = vColor.z;
            float N = 95.0;
            float x = s * N + (twNoise(vec2(s * 7.0, fseed * 23.0 + vColor.w * 3.0)) - 0.5) * 2.2;
            float k = floor(x);
            float r1 = saHash12(vec2(k, fseed * 91.7));
            float r2 = saHash12(vec2(k * 1.37 + 3.1, fseed * 17.3 + 5.0));
            float fx = fract(x) - 0.5 - (r1 - 0.5) * 0.35;
            float tEnd = mix(0.72, 1.0, r2) * ((r1 < 0.06) ? 0.45 : 1.0);
            float tt = t / tEnd;
            float hw = pow(max(1.0 - tt, 0.0), 0.6) * 0.22 * twPalmShadowThin
                     * (smoothstep(0.0, 0.1, tt) * 0.4 + 0.6);
            float split = (r2 > 0.9 && tt > mix(0.35, 0.7, r1) && abs(fx) < hw * 0.3) ? 1.0 : 0.0;
            float torn = (twNoise(vec2(k * 0.21, fseed * 37.0)) > 0.83 - age * 0.2 && s > 0.3) ? 1.0 : 0.0;
            // forest9: the sub-texel widening is what actually fills the pinna gaps in the cascade
            // maps (fwS*N*0.6 saturates the 0.5 cap in all three cascades -> solid paddle shadows,
            // the swashAbove dark sheet). twPalmShadowThin now thins the widening as well as the
            // leaflet half-width so the crown keeps a comb silhouette at distance.
            float hwE = max(hw, min(fwS * (N * 0.6) * twPalmShadowThin,
                                    0.5 * twPalmShadowThin) * ((tt < 1.0) ? 1.0 : 0.0));
            float leaf = (abs(fx) < hwE && tt < 1.0 && s > 0.06 && split < 0.5 && torn < 0.5) ? 1.0 : 0.0;
            float rachis = (t * Ll < 0.026) ? 1.0 : 0.0;
            alpha = max(leaf, rachis);
        }
        else if (isBanana)
        {
            // banana: stem opaque; blade tore along the veins like palm.frag bananaMask
            float s = vUv.x, t = vUv.y;
            if (s < 0.0) alpha = 1.0;
            else
            {
                float age = vColor.x;
                float fseed = vColor.z;
                float seed = fseed;
                float x = s * 13.0 + sin(s * 31.0 + fseed * 10.0) * 0.35;
                float k = floor(x);
                float r1 = saHash12(vec2(k, fseed * 7.7));
                float r2 = saHash12(vec2(k + 0.5, fseed * 3.3 + seed));
                float fx = abs(fract(x) - 0.5);
                float dead = step(0.8, age);
                float tear = (r1 < mix(0.45 + age * 0.6, 0.95, dead)
                              && t > mix(0.12, 0.75, r2) * mix(1.0, 0.4, dead)
                              && fx > mix(0.45, 0.37, r2) - dead * 0.12) ? 1.0 : 0.0;
                float edge = step(t, 0.985 - twNoise(vec2(s * 60.0, fseed * 9.0)) * 0.07);
                alpha = (1.0 - tear) * edge;
            }
        }
        else if (isRefBroad)
        {
            float s = vUv.x, t = vUv.y;
            if (s < 0.0) alpha = 1.0;      // petiole / stem tubes are kept whole
            else
            {
                float age = vColor.x;
                float W = vColor.y;
                float fseed = vColor.z;
                SaBroad sh = saBroadShape(matId, s, t, age, W, fseed, fseed);
                alpha = (abs(t) < sh.w && sh.cut < 0.5) ? 1.0 : 0.0;
            }
        }
        else if (isOldBroad) alpha = texture(leafBroad, vUv.xy).a;
        else if (isStrap) alpha = texture(frondAlbedo, vUv.xy).a;
        if (alpha < 0.45) discard;
    }
    else if (twShadowAlphaMode == 2)
    {
        // ---- fern.frag mask: rounded pinnae, 26 per side
        float s = vUv.x;
        float t = vUv.y;
        float fseed = vUv.z;
        float fwS = fwidth(s);
        float pinN = 26.0;
        float x = s * pinN;
        float k = floor(x);
        float r2 = saHash12(vec2(k, fseed * 31.1));
        float fx = fract(x) - 0.5;
        float tt = t / mix(0.8, 1.0, r2);
        float hw = sqrt(max(1.0 - tt * tt, 0.0)) * 0.34;
        float hwE = max(hw, min(fwS * (pinN * 0.6), 0.5) * ((tt < 1.0) ? 1.0 : 0.0));
        float leaf = (abs(fx) < hwE && tt < 1.0 && s > 0.04) ? 1.0 : 0.0;
        float rachis = (t < 0.035) ? 1.0 : 0.0;
        if (max(leaf, rachis) < 0.5) discard;
    }
    else if (twShadowAlphaMode == 3)
    {
        // ---- canopy.frag leaf-atlas coverage (vegCanopyMask, minus the view-space edge-on
        // thinning and LOD dither: the light-space silhouette is what the shadow map needs and a
        // screen-space Bayer pattern would print noise into the shadow). Bark (trunk/limbs) is
        // opaque in the reference mask too.
        float part = vColor.x;
        bool isBark = part < 0.5 || part > 4.5;
        if (!isBark)
        {
            float seed = vIDat.w;
            vec4 L = vegLeafSample(leafCluster, vUv.xy, vegLeafTile(seed, part > 2.5));
            if (L.x <= vegCoverageThreshold(vUv.xy)) discard;
        }
    }

    // Same colour-depth encoding as the depth-only cascade program: window depth plus the
    // reference's depthBiasSlopeScale * slope.
    float slope = max(abs(dFdx(gl_FragCoord.z)), abs(dFdy(gl_FragCoord.z)));
    fragColor = vec4(gl_FragCoord.z + shadowSlopeScale * slope, 0.0, 0.0, 1.0);
}
