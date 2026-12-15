#version 330

// P10 shorebirds. Derivative normals: a 0.16 m bird whose wings and legs move every frame, lit by
// the same sun/sky/haze as the sand it stands on.

in vec4 vColor;
in vec3 vWorld;

out vec4 fragColor;

void main()
{
    vec3 N = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
    vec3 V = normalize(eyePos - vWorld);
    if (dot(N, V) < 0.0) N = -N;
    float ndl = max(dot(N, sunDir), 0.0);
    vec3 color = vColor.rgb * (twSkyAmbient(N) * 0.85 + sunColor * ndl * TW_INV_PI);
    color += twGroundBounce(N) * 0.5;
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
