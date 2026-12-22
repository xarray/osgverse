#version 330

// P14/P16: humpback shading. The baked skin albedo (reference public/models/whale/humpback_albedo.png,
// decoded and box-downsampled 4x to 1024x512) is sRGB, so it is linearised here. P16 adds the
// reference's height map as a tangent-space normal map plus a height/AO channel
// (assets/whale/whale_normal_1024x512.raw, built by round27/tools/decode_height.py from
// humpback_height.png), and a PBR response (Whale.js roughness 0.62) instead of the Lambert+Phong
// approximation: a 40 t body at 10-20 m under a 27 degree sun has a shaded underside, bright
// tubercle tops and a specular sheen along the dorsal ridge, and without the normals the back read
// as a flat dark decal on the water.
//
// Above the water the skin is lit by the sun plus sky ambient; under the water it takes the same
// light path as the reef and the fish (Beer-Lambert along the refracted sun ray, caustics,
// depth-tinted ambient) and the post pass adds the medium on top.

in vec3 vWorld;
in vec3 vNormal;
in vec2 vUV;

uniform sampler2D whaleAlbedo;      // unit 25
uniform sampler2D whaleNormalMap;   // unit 26: rgb = tangent normal * 0.5 + 0.5, a = height
uniform float whaleWater;           // sea level at the whale's position (world z)
uniform float whaleWet;             // freshness of the wet film (1 = just surfaced)
uniform float whaleHasTex;
uniform float whaleHasNormal;

uniform vec3 waterAbsorption;       // 1/m
uniform vec3 waterScattering;       // 1/m

out vec4 fragColor;

// Cotangent frame from screen-space derivatives of the world position and the uv, so the normal
// map works without a tangent attribute on the three LOD meshes (Mikkelsen's method).
mat3 twCotangentFrame(vec3 N, vec3 p, vec2 uv)
{
    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
    return mat3(T * invmax, B * invmax, N);
}

float twGGX(float NdH, float a2)
{
    float d = NdH * NdH * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * d * d, 1e-6);
}

float twSmith(float NdL, float NdV, float a2)
{
    float gv = NdL * sqrt(NdV * NdV * (1.0 - a2) + a2);
    float gl = NdV * sqrt(NdL * NdL * (1.0 - a2) + a2);
    return 0.5 / max(gv + gl, 1e-5);
}

void main()
{
    vec3 Ng = normalize(vNormal);
    vec3 V = normalize(eyePos - vWorld);
    // 0 = under the surface, 1 = in the air (Whale.js: smoothstep(-0.1, 0.2, P.y - water))
    float above = smoothstep(-0.10, 0.22, vWorld.z - whaleWater);

    vec3 albedo = vec3(0.030, 0.033, 0.038);   // Whale.js no-texture fallback
    float cavity = 1.0;
    vec3 N = Ng;
    if (whaleHasTex > 0.5)
    {
        vec3 c = texture(whaleAlbedo, vUV).rgb;
        albedo = pow(max(c, vec3(0.0)), vec3(2.2));       // rgba8unorm-srgb in the reference
    }
    if (whaleHasNormal > 0.5)
    {
        vec4 nm = texture(whaleNormalMap, vUV);
        vec3 tn = nm.xyz * 2.0 - 1.0; tn.xy *= 0.55;
        N = normalize(mix(Ng, normalize(twCotangentFrame(Ng, vWorld, vUV) * tn), 0.35));
        // the height channel: the pleats and the tubercles read darker in their troughs
        cavity = mix(0.72, 1.0, smoothstep(0.30, 0.75, nm.a));
    }

    // ---- PBR response: the reference's whale skin is roughness .62, dielectric F0 0.02
    float rough = mix(0.62, 0.55, clamp(whaleWet, 0.0, 1.0));
    float a2 = rough * rough * rough * rough;
    float NdV = max(dot(N, V), 1e-4);
    float F0 = 0.020;
    // a thin wet film reflects more at grazing angles; the sun glitter rides on the ridge normals
    float fres = F0 + (1.0 - F0) * pow(1.0 - NdV, 5.0);
    float film = mix(0.55, 1.0, clamp(whaleWet, 0.0, 1.0));

    // ---- under water
    vec3 sigT = waterAbsorption + waterScattering;
    float depth = max(waterLevel - vWorld.z, 0.0);
    float dist = length(eyePos - vWorld);
    vec3 Ls = -refract(-sunDir, vec3(0.0, 0.0, 1.0), 1.0 / 1.333);
    float mu = max(Ls.z, 0.15);
    vec3 sunAtt = exp(-sigT * depth / mu);
    vec3 ambAtt = exp(-sigT * depth * 1.2) * 0.85 + vec3(0.0, 0.02, 0.04) * exp(-depth * 0.1);
    float fp = length(fwidth(vWorld.xy));
    float caus = twCausticsUnderwater(vWorld.xy, max(depth, 1e-3), fp, dist);
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 amb = twSkyAmbient(N);
    vec3 litUnder = amb * ambAtt * (0.85 + 0.15 * clamp(N.z, 0.0, 1.0))
                  + sunColor * (ndl * TW_INV_PI) * sunAtt * caus * 0.85;
    vec3 Ns = Ng;   // specular keeps the geometric normal: the height map only perturbs the diffuse
    vec3 H = normalize(Ls + V);
    float specUnder = twGGX(max(dot(Ns, H), 0.0), a2) * twSmith(ndl, NdV, a2) * fres * film;

    // ---- in the air: sun + sky, a wet film that is glossy only while fresh
    H = normalize(sunDir + V);
    float NdH = max(dot(Ns, H), 0.0);
    float specAir = twGGX(NdH, a2) * twSmith(ndl, NdV, a2) * fres * film;
    // smoothstep on the ridge slopes keeps the sheen on the spine and off the flanks
    vec3 litAir = amb * (0.55 + 0.45 * clamp(N.z, 0.0, 1.0))
                + sunColor * (ndl * TW_INV_PI)
                + sunColor * specAir * 1.8;
    vec3 specUnderCol = sunColor * specUnder * sunAtt * 0.6;

    vec3 color = albedo * cavity * mix(litUnder, litAir, above)
               + mix(specUnderCol, sunColor * specAir * 1.8, above);
    color *= mix(1.0, 0.94, above * whaleWet);      // the thin film darkens the skin a touch
    // M2 N1: the flashlight / boat lights on the skin (attenuated along the underwater path).
    color += twLocalLights(vWorld, N, V, albedo, 0.45);
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
