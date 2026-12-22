#version 330

// Ground flora: a port of the reference GrassField.js vertex stage (grass, sea oats, beach creeper,
// flowers). References are to reference/src/world/vegetation/GrassField.js.
//
//   position : world vertex
//   normal   : blade normal (reference PatchBuilder.blade)
//   colour   : (root xyz, height fraction) -- the root lets a blade shrink about its base for the
//              LOD tier fade, and anchors the wind displacement (length preserving, as the
//              reference does with o0 / |o0|).
//   uv       : (across -1/0/1, kind*4 + tier, duneF)
//              kind 0 grass, 1 sea-oat stalk, 2 sea-oat panicle, 3 creeper leaf, 4 flower
//
// Reference tier fade: tier 2 (11-17 m), tier 1 (36-45 m), tier 0 per-blade cut (62-87 m); oats
// fade 36-45 m, creeper / flowers 11-17 m. The remaining blades are widened in the reference to
// keep coverage; here the tier-0 blades are simply built at a wider base (see createGrass).

uniform mat4 osg_ModelViewProjectionMatrix;
uniform vec4 twWind;          // xy = wind direction, z = strength (0.03 .. 2.5)

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec3 vRoot;
out vec4 vData;               // hf, kind, tier, duneF
out vec3 vAux;                // across, per-blade random, wind sheen

float grassHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    vec3 p = osg_Vertex;
    vec3 root = osg_Color.xyz;
    float hf = osg_Color.w;
    float across = osg_MultiTexCoord0.x;
    float kt = osg_MultiTexCoord0.y;
    float duneF = clamp(osg_MultiTexCoord0.z, 0.0, 1.0);
    float kind = floor(kt / 4.0 + 0.01);
    float tier = kt - kind * 4.0;
    // per-blade random from the blade base (it includes the clump's per-blade offset)
    float rnd = grassHash12(root.xz * 4.3 + 11.7);
    float rPer = grassHash12(root.xz * 1.37 + 0.51);
    float r2 = grassHash12(root.xz * 2.11 + 7.3);

    // ---- LOD tier fade: shrink the blade about its root (reference vegGrassTierFade + sizeK)
#ifdef TW_GRASSLODQ
    // Wave19 det9 A/B: quantise the LOD distance to a 1/8 m grid. d = length(root.xz - eyePos.xz)
    // in this z-up port is really (rootX-eyeX, groundZ-eyeZ) -- see tmp/m2/det9.md. The 1/8 m step
    // turns the tier fade into a staircase, which removed the sub-pixel coverage flicker at the
    // village 960x540 review view (x3 identical; 0.71% pixels differ from baseline, meanAbsRGB
    // 0.0073). Default is off (tunables.inc); the earlier eye-snap (1/64 m) form was a no-op at
    // the review cameras because eyePos.xz = (eye.x, eye.z) is already integral there.
    float d = length(root.xz - eyePos.xz);
    d = floor(d * 8.0 + 0.5) * 0.125;
#else
    float d = length(root.xz - eyePos.xz);
#endif
    float f2 = 1.0 - smoothstep(11.0, 17.0, d);
    float f1 = 1.0 - smoothstep(36.0, 45.0, d);
    float cut = mix(67.0, 87.0, fract(rnd * 7.13 + r2));
    float f0 = 1.0 - smoothstep(cut - 5.0, cut, d);
    float own;
    if (kind < 0.5) own = tier > 1.5 ? f2 : (tier > 0.5 ? f1 : f0);
    else if (kind < 2.5) own = f1;      // sea oats
    else own = f2;                      // creeper / flowers are near-only in the reference
#ifdef TW_GRASSOWNCUT
    // Wave19 det9: a blade faded below 2% of its height is invisible anyway, but its sliver is
    // still rasterised and can win/lose MSAA samples at random. Collapse it to a degenerate point.
    if (own < 0.02) own = 0.0;
#endif

    // ---- wind: travelling gust field + flutter, length preserving about the root
    float w = twWind.z;
    vec2 wdir = twWind.xy;
    vec2 wperp = vec2(-wdir.y, wdir.x);
    vec2 gp = root.xz - wdir * time * 2.2;
    float gn = twNoise(gp / 140.0) * 0.62 + twNoise(gp / 61.0 + 0.37) * 0.38;
    float g = smoothstep(0.46, 0.6, gn);
    float ph = rPer * 6.2832;
    float bendAmt = w * (g * 0.55 + 0.22) + sin(time * 1.9 + ph + root.x * 0.2) * w * 0.1;
    float flut = sin(time * 7.3 + ph * 3.0 + rnd * 20.0) * (w * 0.06 + 0.015);
    float stiff = kind < 0.5 ? 1.0 : (kind < 2.5 ? 0.8 : 0.08);
    float hf2 = hf * hf;
    vec3 o = p - root;
    float oL = length(o);
    vec3 disp = (vec3(wdir.x, wdir.y, 0.0) * (bendAmt * hf2 * stiff)
               + vec3(wperp.x, wperp.y, 0.0) * (flut * hf2 * stiff)) * (oL + 1e-4);
    vec3 o2 = normalize(o + disp + vec3(0.0, 0.0, 1e-5)) * oL;
    vec3 q = root + o2 * own;

    // ---- lighting normal: blade normal bent towards up, rounded across the blade
    vec3 nR = normalize(osg_Normal);
    vec3 sideDir = normalize(cross(nR, vec3(0.0, 0.0, 1.0)) + vec3(1e-5, 0.0, 0.0));
    vec3 N = normalize(nR * 0.5 + vec3(0.0, 0.0, 1.0) + sideDir * (across * 0.35));

    vWorld = q;
    vNormal = N;
    vRoot = root;
    vData = vec4(hf, kind, tier, duneF);
    vAux = vec3(across, rnd, clamp(g * w * 0.6, 0.0, 1.0) * stiff);
    gl_Position = osg_ModelViewProjectionMatrix * vec4(q, 1.0);
}
