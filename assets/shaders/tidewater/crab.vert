#version 330

// P10 crabs: ghost crabs (species 0) and hermit crabs (species 1). Model frame x = lateral,
// y = forward, z = up. Per-vertex role in texcoord0.z: 0 carapace, 1 claw, 2 eyes, 3 leg
// (side uv.x, phase uv.y), 4 shell. Per-crab state in uniform arrays indexed by gl_InstanceID.

in vec3 osg_Vertex;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

uniform mat4 osg_ModelViewProjectionMatrix;

uniform vec4 aInst[64];   // x, y (world ground), z, scale
uniform vec4 bInst[64];   // bodyYaw, phase, lift, species

out vec4 vColor;
out vec3 vWorld;

void main()
{
    int id = gl_InstanceID;
    vec4 A = aInst[id];
    vec4 B = bInst[id];
    float side = osg_MultiTexCoord0.x;
    float prm = osg_MultiTexCoord0.y;
    float role = osg_MultiTexCoord0.z;
    float species = B.w;

    vec3 p = osg_Vertex;
    // legs: sideways scuttle, alternating tripod
    if (role > 2.5 && role < 3.5)
    {
        float sw = sin(B.y + prm * 3.0);
        p.x += side * sw * 0.0035;
        p.z += abs(sw) * 0.0025;
    }
    else if (role > 0.5 && role < 1.5)
    {
        // claws: a small feed twitch
        p.y += sin(B.y * 0.7) * 0.003;
    }
    // species shaping: a ghost crab has no shell; a hermit carries it and hides behind it
    if (role > 3.5) p *= (species > 0.5) ? 1.0 : 0.0;
    if (role < 0.5) p *= (species > 0.5) ? 0.35 : 1.0;

    // lift the body with the gait (a crab stands on the tips of its legs while running)
    p.z += B.z * 0.004;

    vec3 q = p * A.w;
    float cy = cos(B.x), sy = sin(B.x);
    vec3 w = vec3(q.x * cy - q.y * sy, q.x * sy + q.y * cy, q.z);
    vWorld = w + vec3(A.x, A.y, A.z);
    // hermit shells are a touch warmer; ghost crabs have a pale speckled carapace
    vColor = osg_Color;
    vColor.rgb *= (species > 0.5) ? vec3(1.02, 0.98, 0.92) : vec3(0.98, 0.96, 0.90);
    gl_Position = osg_ModelViewProjectionMatrix * vec4(vWorld, 1.0);
}
