#version 330

// M2 air motes: gaussian speck cut at its core; the cut tails' energy is folded into the core
// (1 / 0.65), exactly like the reference's AirMotes surface. Premultiplied alpha (blend
// ONE, ONE_MINUS_SRC_ALPHA): the colour is radiance * a.

in vec4 vCol;
in vec2 vCorner;

out vec4 fragColor;

void main()
{
    float g = exp(dot(vCorner, vCorner) * -3.5);
    float a = min(vCol.a * g / 0.65, 1.0);
    if (g < 0.35 || a < 0.003) discard;
    fragColor = vec4(vCol.rgb * a, a);
}
