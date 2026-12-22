#version 330

// The impostor cells were rendered with the palm shader under this exact sun, so they arrive as
// radiance in the HDR range, shadows and all. Nothing is lit here: the billboard only cuts out
// the leaflet gaps, dithers the cross-fade against the mesh and adds fog.

uniform sampler2D imp0;
uniform sampler2D imp1;
uniform sampler2D imp2;
uniform sampler2D imp3;
uniform float lodNear;

in vec2 vUv;
in vec3 vWorld;
in float vVariant;

out vec4 fragColor;

void main()
{
    vec4 c;
    if (vVariant < 0.5)      c = texture(imp0, vUv);
    else if (vVariant < 1.5) c = texture(imp1, vUv);
    else if (vVariant < 2.5) c = texture(imp2, vUv);
    else                     c = texture(imp3, vUv);

    if (c.a < 0.45) discard;

    // Complementary half of the dithered cross-fade: the mesh keeps the pixels where the Bayer
    // threshold is above the fade value, the billboard keeps the rest.
    float d = length(eyePos - vWorld);
    float fade = smoothstep(lodNear * 0.78, lodNear, d);
    if (twBayer4(gl_FragCoord.xy) > fade) discard;

    // The billboard is captured at 512 px for a 13.8 m cell; at 100 m it covers ~120 px, so a
    // little extra haze keeps it from reading sharper than the mesh it replaced.
    vec3 color = twFog(c.rgb, vWorld, fogDensity * 1.15);

    fragColor = vec4(color, 1.0);
}
