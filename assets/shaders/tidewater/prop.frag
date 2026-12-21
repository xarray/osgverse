#version 330

// Scanned props / painted signs. Same lighting as wood.frag (sun shadow map, sky ambient, ground
// bounce attenuated by the cloud shadow, haze) so a scanned crate sits in the same light as the
// procedural timber next to it -- the difference is only where the albedo comes from.

in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
in vec3 vUv;

out vec4 fragColor;

uniform sampler2D propAtlas;
uniform sampler2D signAtlas;

// The two raw atlases keep the source pixels: the albedo JPEGs and signs.png are sRGB-encoded, and
// twLoadRawRGBA uploads them as plain RGBA8 (textures.inc, no sRGB internal format). The reference
// samples both atlases as rgba8unorm-srgb (StallKit.js), so decode them to linear here before the
// albedo multiplies; the chipped-ground / chalk / enamel constants below are linear, because they
// were copied from the reference shader after the same decode. (whale.frag does the pow(2.2)
// approximation; this uses the exact sRGB transfer the GPU would apply.)
vec3 twPropSrgbToLinear(vec3 c)
{
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main()
{
    vec3 N = normalize(vNormal);
    vec3 albedo = vColor.rgb;
    float rough = 0.85;
    vec3 V = normalize(eyePos - vWorld);

    const float K_PROP = 0.0, K_SIGN = 1.0, K_CHALK = 2.0, K_DIAL = 3.0;

    if (vUv.z < K_PROP + 0.5)
    {
        // the photoscanned albedo, cell already selected by the baked uv (sRGB -> linear)
        albedo *= twPropSrgbToLinear(texture(propAtlas, vUv.xy).rgb);
    }
    else
    {
        // The reference samples the sign/chalk/dial atlas with explicit zero gradients
        // (StallKit.js: textureSampleGrad( skSigns, smpLinearClamp, uv2, 0, ... )), so the
        // hand-painted lettering never mips down into the green ground coat at 10 px tall. A
        // plain texture() here mip-averaged the thin cream strokes with the dark board and the
        // "JOE'S FRESH FISH" legend read as dark green smudge; LOD 0 keeps it legible.
        vec4 paint = textureLod(signAtlas, vUv.xy, 0.0);
        paint.rgb = twPropSrgbToLinear(paint.rgb);
        if (vUv.z < K_SIGN + 0.5)
        {
            // the board was painted over: a dark green ground coat under cream lettering, worn
            // through where the timber shows (StallKit.js:251-259)
            float wear = twFbm(vUv.xy * 90.0, 3);
            float chips = smoothstep(0.66, 0.78, wear);
            vec3 ground = vec3(0.030, 0.062, 0.068) * mix(0.8, 1.15, wear);
            float letters = paint.a * (1.0 - chips * 0.8) * mix(0.82, 1.0, twNoise(vUv.xy * 400.0));
            albedo = mix(ground, paint.rgb * 0.86, letters);
            rough = 0.62;
        }
        else if (vUv.z < K_CHALK + 0.5)
        {
            float dust = twFbm(vUv.xy * 18.0, 3);
            albedo = mix(vec3(0.028, 0.034, 0.031) + dust * 0.035, vec3(0.72, 0.72, 0.68), paint.a);
            rough = 0.9;
        }
        else
        {
            float crazing = twFbm(vUv.xy * 90.0, 2);
            albedo = mix(vec3(0.72, 0.68, 0.58), paint.rgb, paint.a) * mix(0.92, 1.0, crazing);
            rough = 0.22;
        }
    }

    float ndl = max(dot(N, sunDir), 0.0);
    vec3 ambient = twSkyAmbient(N);

    float sh = sampleShadow(vWorld, N, ndl);
    vec3 color = albedo * (ambient * mix(0.92, 1.0, sh) + sunColor * ndl * TW_INV_PI * sh);
    // The reference's GroundBounce hook returns irradiance / PI and lighting.js multiplies it by the
    // diffuse colour (acc.indirectDiffuse += hookBounce(P,N) * diffuseColor). The old line added it
    // as radiance -- up to 0.6*sunColor of white light on a dark prop, independent of its albedo.
    // M1 also gives twGroundBounce a view factor, so vertical faces now get half of it.
    color += albedo * twGroundBounce(N) * twCloudShadow(vWorld);
    vec3 localL = twLocalLights(vWorld, N, V, albedo, rough);
    if (vUv.z > K_PROP + 0.5 && vUv.z < K_SIGN + 0.5)
    {
        // Wave 15: Joe's painted sign hangs just under the eave, above/behind the lantern. The
        // reference's board reads 17,12,9 at 21 h (the lantern's warm specular grazing the
        // painted green ground is shadowed by the roof in the reference); the port's shadowless
        // local light lit it to 52,44,30. Keep the sign dominant in daylight, kill most of the
        // night local specular/diffuse so it reads as the dark board with dim lettering.
        localL *= mix(1.0, 0.10, smoothstep(0.15, 0.75, twNight));
        color *= mix(0.94, 0.80, smoothstep(0.15, 0.75, twNight));
    }
    color += localL;

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
