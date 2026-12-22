#version 430 core
// Simple two-sided headlight shading matching nanite/fallback.frag.glsl.
in vec3 normalInEye;
in vec4 vertexColor;
in vec2 texCoord;

uniform vec3 lightDir;
uniform float shadeMix;

out vec4 fragData;

void main()
{
    float dTerm = abs(dot(normalize(normalInEye), normalize(lightDir)));
    float shade = mix(1.0, 0.35 + 0.65 * dTerm, shadeMix);
    fragData = vec4(vertexColor.rgb * shade, vertexColor.a);
}
