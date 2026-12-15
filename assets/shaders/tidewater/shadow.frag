#version 330

in vec4 vColor;
out vec4 fragColor;

void main()
{
    // Fake contact occlusion: black, with the per-vertex alpha giving a soft radial falloff.
    fragColor = vec4(0.02, 0.015, 0.01, clamp(vColor.a, 0.0, 1.0));
}
