#version 330

// Spray.js's sprite fragment path: soft premultiplied sprites, per kind.
//   * drops / ligaments: a gaussian streak (a ligament is slightly sharper and beaded)
//   * dense spray: noise streaked along the motion, eroded from the edges inward and more as it
//     ages -- it tears into strands and fragments instead of shrinking, never a cotton-wool disc
//   * mist: a soft low-frequency veil that drifts and thins
// The forward-scattered sun is passed in separately so the thin torn parts glow when backlit.

in vec2 vUV;
in vec4 vCol;
in vec4 vMisc;     // kind+fraction, life fraction, seed, half-size
in vec3 vFwd;
in vec3 vWorld;

out vec4 fragColor;

uniform float sprayDebug;

void main()
{
    float kind = vMisc.x;
    float t = clamp(vMisc.y, 0.0, 1.0);
    float seed = vMisc.z;
    float r2 = dot(vUV, vUV);
    if (r2 > 1.0) discard;

    if (sprayDebug > 0.5)
    {
        float kk = vMisc.x;
        vec3 c = (kk < 0.5) ? vec3(1.0, 0.0, 0.0)
               : ((kk < 1.5) ? vec3(0.0, 1.0, 0.0)
               : ((kk < 2.5) ? vec3(1.0, 1.0, 0.0) : vec3(0.2, 0.4, 1.0)));
        fragColor = vec4(c, 1.0);
        return;
    }

    bool isDrop = kind < 0.5;
    bool isMist = kind > 0.5 && kind < 1.5;
    bool isLig = kind > 1.5 && kind < 2.5;

    float shape;
    if (isDrop)
    {
        shape = max(exp(r2 * -3.5) - 0.03, 0.0);
    }
    else if (isLig)
    {
        shape = max(exp(r2 * -4.5) * (sin(vUV.y * 5.0 + seed * 40.0) * 0.2 + 0.9) - 0.03, 0.0);
    }
    else if (isMist)
    {
        float n1 = twNoise(vUV * 0.9 + seed * 7.3);
        float n2 = twNoise(vUV * 1.7 + seed * 13.1);
        float veil = smoothstep(0.25, 0.85, n1 * 0.7 + n2 * 0.3 + (1.0 - r2) * 0.35 - 0.1);
        shape = veil * sqrt(max(1.0 - r2, 0.0)) * (1.0 - t * 0.4);
    }
    else
    {
        float env = clamp(1.0 - r2, 0.0, 1.0);
        float fib = twNoise(vec2(vUV.x * 0.55, vUV.y * 0.28) + seed * 11.0);
        float fine = twNoise(vec2(vUV.x * 1.2, vUV.y * 0.6) + seed * 23.0);
        float field = fib * 0.6 + fine * 0.4 + (env - 0.55) * 0.75 - smoothstep(0.8, 1.0, r2);
        float erode = mix(0.26, 0.7, t);
        float dens = clamp((field - erode) * 3.0, 0.0, 1.0);
        float torn = smoothstep(erode - 0.04, erode + 0.2, field) * (dens * 0.45 + 0.55);
        shape = torn * (1.0 - smoothstep(0.15, 0.6, t)) + dens * env * 0.6;
    }

    // thin parts glow with the forward-scattered sun; thick spray shades it
    float a = vCol.a * shape;
    if (a < 0.002) discard;
    vec3 col = vCol.rgb + vFwd * (1.0 - t) * shape;
    col = twFog(col, vWorld, fogDensity);
    fragColor = vec4(col * a, a);   // premultiplied
}
