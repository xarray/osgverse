#version 460 core
// GPU-driven Fragments scheduling: frustum (+ optional distance) culling, per-batch
// instance compaction and indirect draw command generation.
//
// Pass 0 (uPass == 0): one invocation per source instance. Visible instances are
//   appended to their batch's reserved output region with an atomic counter.
// Pass 1 (uPass == 1): one invocation per batch. Writes one DrawElementsIndirectCommand
//   (count, instanceCount, firstIndex, baseVertex, baseInstance) and resets the counter.
layout(local_size_x = 64) in;

struct BatchDesc
{
    uvec4 range;   // x: firstIndex, y: indexCount, z: baseVertex, w: instanceStart
    vec4 color;    // material diffuse RGBA
};

layout(std430, binding = 0) readonly buffer SourceInstances { vec4 sourceData[]; };
layout(std430, binding = 1) readonly buffer Batches { BatchDesc batches[]; };
layout(std430, binding = 2) writeonly buffer VisibleInstances { vec4 visibleData[]; };
layout(std430, binding = 3) buffer Counters { uint visibleCounts[]; };
layout(std430, binding = 4) writeonly buffer DrawCommands { uint drawCommands[]; };

uniform mat4 uViewProjection;
uniform vec3 uEye;
uniform float uMaxDistance;
uniform int uInstanceCount;
uniform int uBatchCount;
uniform int uFrustumCulling;
uniform int uPass;

void cullInstances()
{
    uint gid = gl_GlobalInvocationID.x;
    if (int(gid) >= uInstanceCount) return;

    uint base = gid * 4u;
    vec4 t = sourceData[base + 0u];   // xyz translation, w batch id
    vec4 q = sourceData[base + 1u];   // rotation quaternion
    vec4 s = sourceData[base + 2u];   // xyz scale
    vec4 sphere = sourceData[base + 3u];

    vec3 center = sphere.xyz;
    float radius = sphere.w;
    bool visible = true;
    if (uFrustumCulling != 0)
    {
        // Gribb-Hartmann frustum planes from the clip-space matrix. The uniform is an
        // OSG row-major matrix uploaded with transpose=GL_FALSE: the GLSL column vectors
        // uViewProjection[i] hold the plane vectors for clip component i.
        vec4 row0 = vec4(uViewProjection[0][0], uViewProjection[0][1],
                         uViewProjection[0][2], uViewProjection[0][3]);
        vec4 row1 = vec4(uViewProjection[1][0], uViewProjection[1][1],
                         uViewProjection[1][2], uViewProjection[1][3]);
        vec4 row2 = vec4(uViewProjection[2][0], uViewProjection[2][1],
                         uViewProjection[2][2], uViewProjection[2][3]);
        vec4 row3 = vec4(uViewProjection[3][0], uViewProjection[3][1],
                         uViewProjection[3][2], uViewProjection[3][3]);
        vec4 planes[6];
        planes[0] = row3 + row0;
        planes[1] = row3 - row0;
        planes[2] = row3 + row1;
        planes[3] = row3 - row1;
        planes[4] = row3 + row2;
        planes[5] = row3 - row2;
        float boundRadius = radius * 1.0001 + 1e-4;
        for (int i = 0; i < 6; ++i)
        {
            vec3 n = planes[i].xyz;
            float len = max(length(n), 1e-8);
            if ((dot(n, center) + planes[i].w) / len < -boundRadius)
            {
                visible = false;
                break;
            }
        }
    }
    if (visible && uMaxDistance > 0.0)
    {
        if (length(center - uEye) > uMaxDistance + radius) visible = false;
    }
    if (!visible) return;

    uint batchId = uint(t.w + 0.5);
    BatchDesc bd = batches[batchId];
    uint slot = atomicAdd(visibleCounts[batchId], 1u);
    uint outIndex = (bd.range.w + slot) * 4u;
    visibleData[outIndex + 0u] = vec4(t.xyz, 0.0);
    visibleData[outIndex + 1u] = q;
    visibleData[outIndex + 2u] = s;
    visibleData[outIndex + 3u] = bd.color;
}

void buildCommands()
{
    uint b = gl_GlobalInvocationID.x;
    if (int(b) >= uBatchCount) return;

    BatchDesc bd = batches[b];
    uint visible = visibleCounts[b];
    uint cmd = b * 5u;
    drawCommands[cmd + 0u] = bd.range.y;   // index count
    drawCommands[cmd + 1u] = visible;      // instance count
    drawCommands[cmd + 2u] = bd.range.x;   // firstIndex
    drawCommands[cmd + 3u] = bd.range.z;   // baseVertex
    drawCommands[cmd + 4u] = bd.range.w;   // baseInstance
    visibleCounts[b] = 0u;                 // reset for the next frame
}

void main()
{
    if (uPass == 0) cullInstances();
    else buildCommands();
}
