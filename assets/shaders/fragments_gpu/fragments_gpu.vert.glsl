#version 460 core
// Vertex shader for the GPU-driven Fragments batches: vertices are in prototype
// local space, the compacted instance TRS/color record is fetched by the absolute
// instance index (baseInstance + gl_InstanceID).
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;

layout(std430, binding = 0) readonly buffer VisibleInstances { vec4 visibleData[]; };

uniform mat4 uModelView;
uniform mat4 uProjection;

out vec3 vNormalEye;
out vec4 vColor;

vec3 rotateByQuat(in vec3 v, in vec4 q)
{
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

void main()
{
    uint instanceIndex = uint(gl_BaseInstance + gl_InstanceID);
    uint base = instanceIndex * 4u;
    vec4 t = visibleData[base + 0u];
    vec4 q = visibleData[base + 1u];
    vec4 s = visibleData[base + 2u];
    vColor = visibleData[base + 3u];

    vec3 p = rotateByQuat(aPosition, q) * s.xyz + t.xyz;
    vec3 n = rotateByQuat(aNormal, q) / max(s.xyz, vec3(1e-6));
    vec4 eyePos = uModelView * vec4(p, 1.0);
    gl_Position = uProjection * eyePos;
    vNormalEye = normalize(mat3(uModelView) * n);
}
