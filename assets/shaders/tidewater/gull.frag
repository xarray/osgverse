#version 330

// P10 gulls. A gull is 1.3 m across at 30-150 m: it is a handful of pixels, so the normal is taken
// from the screen-space derivatives of the deformed world position (the wing bends every frame and
// would need a normal per vertex otherwise), and the shading is the same sun + sky ambient + haze
// as the rest of the scene. The reference's gulls are unlit-flat by comparison; this keeps them in
// the same air as the water.

in vec4 vColor;
in vec3 vWorld;

out vec4 fragColor;

void main()
{
    vec3 N = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
    vec3 V = normalize(eyePos - vWorld);
    if (dot(N, V) < 0.0) N = -N;
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 color = vColor.rgb * (twSkyAmbient(N) * 1.05 + sunColor * ndl * TW_INV_PI);
    // a gull is a bright white bird under a bright sky; without this lift a bird seen against the
    // sky at 5-10 px reads as a dark speck instead of the reference's white fleck
    color += vColor.rgb * 0.06;
    // the white underside catches a little bounce off the water
    color += twGroundBounce(N) * 0.35;
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
