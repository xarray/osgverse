#version 330

// P14/M2: the whale's water marks. Reference WhaleWater.js emits analytic patches with a signed
// strength -- foam > 0 (churned white water) and slick < 0 (the flat "fluke print" left where the
// flukes went under) -- and WaterMaterial blends both into the surface. This build draws them as a
// blended decal layer: vCol.r carries the kind (1 foam, 0 slick, see whale.inc wakeBuild).
// Foam: the reference's foam pattern sampled twice, lumps/streaks spreading and fading.
// Slick: a calm, dark, slightly glossy mirror patch (smoothed water reflects the sky; the darkening
// is what makes the fluke print read from above).
//
// Wave 7 ("TW_WHALESLICK", uniform slickNew; 0 = old flat slick): the slick used to be a 6-vertex
// flat quad -- a hard-edged flat disc pasted over the swell. Now whale.inc builds a 9x7 grid that
// follows the local water height and is stretched along the whale's heading; this shader shapes it
// into a natural fluke print: irregular noisy edge, a calm sky-reflecting water film (fresnel), a
// sun glint, and foam lace on the rim / trailing edge where the flukes broke the surface, fading
// in quickly and out over the last third of its life.

in vec3 vWorld;
in vec2 vUV;
in vec4 vCol;

uniform sampler2D whaleFoam;   // unit 26, reference foam pattern
uniform float slickNew;

out vec4 fragColor;

void main()
{
    float r = length(vUV - 0.5) * 2.0;
    if (vCol.r < 0.5)
    {
        if (slickNew < 0.5)
        {
            // ---- old flat slick ("fluke print")
            if (r > 1.0) discard;
            float rim = 1.0 - smoothstep(0.5, 1.0, r);
            vec3 V = normalize(eyePos - vWorld);
            float fres = pow(1.0 - clamp(V.z, 0.0, 1.0), 3.0);
            vec3 refl = mix(vec3(0.040, 0.068, 0.086), vec3(0.20, 0.27, 0.31), 0.30 + 0.70 * fres);
            float a = rim * vCol.a * 0.60;
            if (a < 0.004) discard;
            fragColor = vec4(refl * a + sunColor * 0.010 * a, a);   // premultiplied
            return;
        }
        // ---- Wave 7: elongated fluke-print water film
        vec2 uv = vUV * 2.0 - 1.0;                 // u along the heading, v across
        float ageN = clamp(vCol.z, 0.0, 1.0);      // 0 at birth, 1 at the end of life
        vec3 P = vWorld;
        // slow world-space foam pattern: breaks the outline into lobes and pulls streaks along
        float n1 = texture(whaleFoam, P.xy * 0.080 + vec2(time * 0.006, 0.0)).r;
        float n2 = texture(whaleFoam, P.xy * 0.215 + vec2(-time * 0.011, time * 0.007)).g;
        float n3 = texture(whaleFoam, vec2(P.x * 0.30 + P.y * 0.10, P.y * 0.050 - P.x * 0.060) + vec2(0.0, time * 0.004)).r;
        float rr = length(vec2(uv.x * 0.94, uv.y * 1.08));
        float edge = rr + (n1 - 0.5) * 0.36 + (n2 - 0.5) * 0.16;
        float mask = 1.0 - smoothstep(0.60, 1.02, edge);
        // foam lace: a band on the rim plus the disturbed trailing edge (uv.x > 0.3 = behind the flukes)
        float rim = smoothstep(0.50, 0.90, edge) * (1.0 - smoothstep(0.92, 1.10, edge));
        float trail = smoothstep(0.25, 0.95, uv.x + (n2 - 0.5) * 0.40);
        float lace = smoothstep(0.50, 0.84, n2 * 0.55 + n3 * 0.55);
        float foamK = clamp(lace * (rim * 1.0 + trail * 0.72) + trail * rim * 0.22, 0.0, 1.0);
        // calm water film: dark, reflecting the sky with a strong fresnel term (the fluke print
        // reads as a smoother, slightly darker mirror patch against the textured sea)
        vec3 V = normalize(eyePos - vWorld);
        float fres = pow(1.0 - clamp(V.z, 0.0, 1.0), 4.0);
        vec3 skyUp = twSkyAmbient(vec3(0.0, 0.0, 1.0));
        vec3 skyR = mix(vec3(0.060, 0.095, 0.120), skyUp * 0.62, 0.50 + 0.50 * fres);
        vec3 calm = skyR * (0.52 + 0.62 * fres) + vec3(0.010, 0.017, 0.022);
        // sun glint on the smooth film
        vec3 R = reflect(-V, vec3(0.0, 0.0, 1.0));
        float glint = pow(max(dot(R, normalize(sunDir)), 0.0), 22.0);
        calm += sunColor * glint * 0.22;
        vec3 foamC = vec3(0.86, 0.90, 0.93) * (0.36 + 0.42 * max(sunDir.z, 0.0)) + sunColor * 0.012;
        vec3 col = mix(calm, foamC, foamK * 0.86);
        // fade in quickly, out over the last third; the thin rim goes first
        float tIn = smoothstep(0.0, 0.06, ageN);
        float tOut = 1.0 - smoothstep(0.64, 1.0, ageN);
        float a = mask * tIn * tOut * vCol.a * 0.84;
        a *= mix(1.0, 0.55, smoothstep(0.55, 1.0, rr));
        if (a < 0.004) discard;
        fragColor = vec4(col * a, a);   // premultiplied
        return;
    }
    // ---- foam patch
    if (r > 1.0) discard;
    float core = 1.0 - smoothstep(0.20, 1.0, r);
    vec2 q = vWorld.xy * 0.62 + vec2(time * 0.011, -time * 0.008);
    vec2 q2 = vWorld.xy * 1.55 + vec2(-time * 0.02, time * 0.013);
    float fn1 = texture(whaleFoam, q).r;
    float fn2 = texture(whaleFoam, q2).g;
    float lumps = smoothstep(0.52, 0.95, fn1 * 0.60 + fn2 * 0.40 + (1.0 - r) * 0.12);
    float fa = core * vCol.a * lumps * 0.45;
    if (fa < 0.004) discard;
    vec3 fcol = vec3(0.86, 0.90, 0.93) * (0.34 + 0.42 * max(sunDir.z, 0.0))
             + sunColor * 0.012;
    fragColor = vec4(fcol * fa, fa);   // premultiplied (blend ONE, ONE_MINUS_SRC_ALPHA)
}
