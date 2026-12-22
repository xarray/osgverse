#version 330

// P10 floating barrel. Same lighting as wood.frag minus the shadow fetch: the barrel is a metre
// above the water in the sun and never inside a caster's shadow, and skipping sampleShadow() keeps
// the shadow units free for the materials that need them.
in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;

out vec4 fragColor;

void main()
{
    vec3 N = normalize(vNormal);
    vec3 albedo = vColor.rgb;
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 ambient = twSkyAmbient(N);
    vec3 color = albedo * (ambient * 0.85 + sunColor * ndl * TW_INV_PI);
    color += twGroundBounce(N) * twCloudShadow(vWorld) * 0.6;
    // wet lower staves: darker, a little gloss on the top hoop
    float wet = smoothstep(0.12, -0.25, vWorld.z);          // world z is height here
    color *= mix(1.0, 0.72, wet);
    vec3 V = normalize(eyePos - vWorld);
    float spec = pow(max(dot(reflect(-sunDir, N), V), 0.0), 24.0) * 0.10;
    color += sunColor * spec * TW_INV_PI;
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
