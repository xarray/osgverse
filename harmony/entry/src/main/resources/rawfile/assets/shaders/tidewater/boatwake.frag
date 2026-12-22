#version 330

// P15: the wake. The foam field in the texture is (r = foam, g = aeration), produced by the ported
// WakeSim.js generation / decay / break-up formulas. This shader turns it into white water lit like
// the surface around it, with the turquoise aeration tint in the middle of the churn and the
// reference's own foam pattern (ocean/FoamTexture.js bake) for the lace. A second, coarser sample of
// the field adds the mottling that the 1 m cells cannot carry.
//
// Not here: the reference's Kelvin-wave displacement/slope (its wake is a real linear free-surface
// simulation) and its water-column aeration. This is white water on top of the P2-P14 ocean; see
// REPORT26 搂6.

in vec3 vWorld;
in vec2 vUV;
in float vStrength;

uniform sampler2D boatWakeTex;   // unit 26: the ported foam field
uniform sampler2D boatFoam;      // unit 27: the reference foam pattern, fixed in the water

out vec4 fragColor;

void main()
{
    vec4 s = texture(boatWakeTex, vUV);
    vec4 s2 = texture(boatWakeTex, vUV * 0.37 + vec2(0.31, 0.67));
    float foam = s.r * 2.0 * (0.75 + 0.5 * s2.r);
    float aer = s.g;
    // lace: the reference's foam pattern, fixed in the water, tears the body foam into the
    // strands and gaps a real wake has
    float n1 = texture(boatFoam, vWorld.xy * 0.42 + vec2(time * 0.004, -time * 0.003)).r;
    float n2 = texture(boatFoam, vWorld.xy * 1.15 + vec2(-time * 0.007, time * 0.005)).g;
    float n3 = texture(boatFoam, vWorld.xy * 0.11 + vec2(0.23, -time * 0.002)).b;
    float patch = smoothstep(0.25, 0.85, n1 * 0.35 + n3 * 0.65);
    float lace = 0.28 + 0.72 * patch + 0.35 * (n2 - 0.5);
    // churn: bubbles rising through the churn, a slower scale than the lace -> the white water
    // itself moves between frames, not only the water it sits on
    float churn = texture(boatFoam, vWorld.xy * 0.85 + vec2(time * 0.028, -time * 0.021)).r
                * texture(boatFoam, vWorld.xy * 1.7 - vec2(time * 0.035, time * 0.019)).g;
    float alpha = smoothstep(0.03, 0.28, foam) * vStrength * lace * (0.62 + 1.5 * churn);
    alpha = clamp(alpha, 0.0, 0.88);
    if (alpha < 0.004) discard;

    vec3 N = vec3(0.0, 0.0, 1.0);
    vec3 V = normalize(eyePos - vWorld);
    vec3 amb = twSkyAmbient(N);
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 white = vec3(0.88, 0.92, 0.94) * (amb * 1.25 + sunColor * (ndl * TW_INV_PI) * 1.6);
    float fres = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    white *= 1.0 + 0.30 * fres;
    vec3 milk = vec3(0.42, 0.70, 0.70) * (amb * 0.95 + sunColor * (ndl * TW_INV_PI) * 0.75);
    vec3 color = mix(white, milk, clamp(aer * 0.8, 0.0, 0.7) * (1.0 - foam * 0.5));
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, alpha);
}
