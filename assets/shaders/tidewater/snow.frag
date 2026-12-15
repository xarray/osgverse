#version 330

// P14 marine snow: tiny opaque discs, lit by the light that reaches their depth (sun + sky, decayed
// with the water's extinction), slightly greenish-white like organic matter. The depth write is what
// lets the post pass's underwater medium attenuate each speck at its own distance.

in float vFade;
in float vDepth;
in vec2 vCorner;

uniform vec3 waterAbsorption;
uniform vec3 waterScattering;

out vec4 fragColor;

void main()
{
    float r = length(vCorner) * 2.0;
    if (r > 1.0 || vFade < 0.02) discard;
    vec3 sigT = waterAbsorption + waterScattering;
    vec3 light = (twSkyAmbient(vec3(0.0, 0.0, 1.0)) * 1.25 + sunColor * (0.1 * TW_INV_PI))
               * exp(-sigT * vDepth);
    vec3 col = light * vec3(0.90, 1.00, 0.95) * mix(1.30, 0.80, r) * 1.05;
    fragColor = vec4(col, 1.0);
}
