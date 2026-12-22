#version 330

// M2 birds: same sky / sun / haze as the shorebirds (bird.frag), plus a little ground bounce on the
// underside. vColor is the species' linear albedo (white gulls, grey terns, brown pelicans, black
// frigatebirds); the derivative normal makes the folded and beating wings read as surfaces.
// Cloud shadow is folded into the direct term through the shared sky model: the birds are far
// above the ground bounce and the shadow cascades only cover the near field, so the sun term is
// attenuated by twCloudShadow at the bird's position (cheap enough for a few thousand pixels).

in vec4 vColor;
in vec3 vWorld;

out vec4 fragColor;

void main()
{
    vec3 N = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
    vec3 V = normalize(eyePos - vWorld);
    if (dot(N, V) < 0.0) N = -N;
    float ndl = max(dot(N, sunDir), 0.0);
    float cs = twCloudShadow(vWorld);
    vec3 color = vColor.rgb * (twSkyAmbient(N) * 0.85 + sunColor * ndl * TW_INV_PI * cs);
    color += twGroundBounce(N) * 0.5 * (vColor.rgb + 0.15);
    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
