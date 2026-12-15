#version 330

// M2 contact shadow blobs (reference wildlife/ShadowBlobs.js). One instanced quad; per-instance
// record in uniform arrays (no BIND_PER_INSTANCE in this OSG build):
//   aBlob = (world x, world y, ground z, radius)       -- shader world: x, y horizontal, z up
//   bBlob = (height above ground, darkness, dh/dx, dh/dz)
// The quad covers the occlusion blob under the body plus the sun shadow stretched away from the
// key light; its world height follows the terrain slope and is lifted 1.2 cm off the ground.

uniform mat4 osg_ModelViewProjectionMatrix;

uniform vec4 aBlob[160];
uniform vec4 bBlob[160];

in vec3 osg_Vertex;

out vec2 vBlobUV;
out vec4 vBlobInfo;
out vec3 vBlobWorld;

void main()
{
    int id = gl_InstanceID;
    vec4 r0 = aBlob[id];
    vec4 r1 = bBlob[id];

    vec3 L = sunDir;                       // key light, z-up world
    float lh = max(length(L.xy), 1e-3);
    vec2 dir = -L.xy / lh;                 // shadow stretches away from the light
    float reach = min(r1.x * lh / max(L.z, 0.12), r0.w * 4.0);
    vec2 p = osg_Vertex.xz;                // quad local: x = sideways, y = along the shadow
    vec2 side = vec2(dir.y, -dir.x);
    float s = r0.w * 1.6;
    float along = p.y * (s + reach * 0.5) + reach * 0.5;
    vec2 xz = r0.xy + dir * along + side * (p.x * s);
    vBlobUV = vec2(along, p.x * s);
    vBlobInfo = vec4(r0.w, reach, r1.y, r1.x);
    float ox = xz.x - r0.x, oz = xz.y - r0.y;
    vec3 wp = vec3(xz.x, xz.y, r0.z + ox * r1.z + oz * r1.w + 0.012);
    vBlobWorld = wp;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(wp, 1.0);
}
