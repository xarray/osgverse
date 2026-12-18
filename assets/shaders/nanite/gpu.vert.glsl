#version 430 core
// Vertex shader for the GPU-driven nanite fallback path.
// Vertices come from one merged buffer per fixed cut level; the chunk range and
// transform are supplied by the multi-draw indirect commands and uniforms.
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoord;
layout(location = 3) in vec4 aColor;

uniform mat4 uViewProjection;
uniform mat4 uViewMatrix;
uniform mat4 uInstanceMatrix;

out vec3 normalInEye;
out vec4 vertexColor;
out vec2 texCoord;

void main()
{
    vec4 worldPos = uInstanceMatrix * vec4(aPosition, 1.0);
    gl_Position = uViewProjection * worldPos;
    normalInEye = mat3(uViewMatrix) * mat3(uInstanceMatrix) * aNormal;
    vertexColor = aColor;
    texCoord = aTexCoord;
}
