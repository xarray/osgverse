#version 330

// P10 crabs. Small, close to the sand and lit by the same sun/sky/haze as the beach; a shadow blob
// is faked by darkening the underside in the vertex-side albedo (the crab is a few pixels, a real
// shadow map is not worth a cascade).

in vec4 vColor;
in vec3 vWorld;

out vec4 fragColor;

void main()
{
    vec3 N = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
    vec3 V = normalize(eyePos - vWorld);
    if (dot(N, V) < 0.0) N = -N;
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 color = vColor.rgb * (twSkyAmbient(N) * 0.9 + sunColor * ndl * TW_INV_PI);
    color += twGroundBounce(N) * 0.7;
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
