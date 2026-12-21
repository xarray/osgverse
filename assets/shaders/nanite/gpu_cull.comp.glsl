#version 430 core
// GPU-driven chunk culling and fixed-cut level selection.
// One invocation per (instance, level, chunk) writes one DrawElementsIndirectCommand:
// visible chunks at their selected level get a valid command, everything else gets count=0.
layout(local_size_x = 64) in;

layout(std430, binding = 0) readonly buffer ChunkBounds { vec4 chunkBounds[]; };
layout(std430, binding = 1) readonly buffer ChunkLevels { uvec4 chunkLevels[]; };
layout(std430, binding = 2) readonly buffer InstanceOffsets { vec4 instanceOffsets[]; };
layout(std430, binding = 3) writeonly buffer DrawCommands { uint drawCommands[]; };
layout(std430, binding = 4) buffer Stats { uint stats[]; };

uniform mat4 uViewProjection;
uniform vec3 uEye;
uniform float uProjScale;
uniform float uZnear;
uniform float uViewportHeight;
uniform float uPixelError;
uniform int uFixedLevel;
uniform int uLevelCount;
uniform int uChunkCount;
uniform int uInstanceCount;
uniform int uFrustumCulling;
uniform float uLevelErrors[32];

void main()
{
    uint gid = gl_GlobalInvocationID.x;
    uint total = uint(uLevelCount) * uint(uInstanceCount) * uint(uChunkCount);
    if (gid >= total) return;

    uint chunk = gid % uint(uChunkCount);
    uint rest = gid / uint(uChunkCount);
    uint level = rest % uint(uLevelCount);
    uint inst = rest / uint(uLevelCount);

    uint cmd = gid * 5u;
    uvec4 desc = chunkLevels[level * uint(uChunkCount) + chunk];
    vec4 cb = chunkBounds[chunk];
    uint count = desc.y;
    bool visible = (count > 0u);

    vec3 center = cb.xyz + instanceOffsets[inst].xyz;
    float radius = cb.w;
    if (visible && uFrustumCulling != 0)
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
        for (int i = 0; i < 6; ++i)
        {
            vec3 n = planes[i].xyz;
            float len = max(length(n), 1e-8);
            if ((dot(n, center) + planes[i].w) / len < -radius)
            {
                visible = false;
                break;
            }
        }
    }

    int selected = 0;
    if (uFixedLevel >= 0)
        selected = clamp(uFixedLevel, 0, uLevelCount - 1);
    else if (visible)
    {
        float dist = max(length(center - uEye) - radius, uZnear);
        float errorBudget = (uPixelError / uViewportHeight) * dist * 2.0 / max(uProjScale, 1e-6);
        for (int k = 1; k < uLevelCount; ++k)
        {
            if (uLevelErrors[k] <= errorBudget * 1.00001) selected = k;
            else break;
        }
    }

    bool emitCommand = visible && (int(level) == selected);
    if (emitCommand)
    {
        drawCommands[cmd + 0u] = count;
        drawCommands[cmd + 1u] = 1u;
        drawCommands[cmd + 2u] = desc.x;   // firstIndex
        drawCommands[cmd + 3u] = desc.z;   // baseVertex
        drawCommands[cmd + 4u] = 0u;
        atomicAdd(stats[level], 1u);
        atomicAdd(stats[uint(uLevelCount) + level], count / 3u);
        atomicAdd(stats[2u * uint(uLevelCount) + level], desc.w);
        atomicOr(stats[3u * uint(uLevelCount) + chunk], 1u);
    }
    else
    {
        drawCommands[cmd + 0u] = 0u;
        drawCommands[cmd + 1u] = 0u;
        drawCommands[cmd + 2u] = 0u;
        drawCommands[cmd + 3u] = 0u;
        drawCommands[cmd + 4u] = 0u;
    }
}
