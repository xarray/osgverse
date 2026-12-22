#version 460 core
// Minimal two-sided headlight shading for the GPU-driven Fragments batches.
in vec3 vNormalEye;
in vec4 vColor;

uniform vec3 uLightDir;

out vec4 fragData;

void main()
{
    float dTerm = abs(dot(normalize(vNormalEye), normalize(uLightDir)));
    float shade = 0.35 + 0.65 * dTerm;
    fragData = vec4(vColor.rgb * shade, vColor.a);
}
