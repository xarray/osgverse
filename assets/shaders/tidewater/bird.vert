#version 330

// P10 shorebirds: sanderlings. Model frame x = lateral, y = forward, z = up. Per-vertex role comes
// in texcoord0 (side, param, role): role 1 = wing (param 0 shoulder .. 1 tip), role 2 = leg
// (side -1/+1, param 0 hip .. 1 foot), role 3 = head (param 0 neck .. 1 bill, pivot at the neck).
// Per-bird state is in uniform arrays (no per-instance vertex attributes in this OSG build).

in vec3 osg_Vertex;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

uniform mat4 osg_ModelViewProjectionMatrix;

uniform vec4 aInst[64];   // x, y (world), z, scale
uniform vec4 bInst[64];   // yaw, legPhase, flap 0..1, headPeck 0..1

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

    vec3 p = osg_Vertex;
    float phase = B.y, flap = B.z, peck = B.w;
    float fold = 1.0 - flap;

    if (role > 0.5 && role < 1.5)
    {
        // wing: fold down against the body; during a flush extend and beat
        float beat = sin(time * 38.0 + side * 1.7) * flap;
        float ang = -side * (fold * 1.15 - beat * 0.55);
        // pivot at the shoulder (x = 0, z = 0.056)
        float rx = p.x, rz = p.z - 0.056;
        p.x = rx * cos(ang) - rz * sin(ang);
        p.z = 0.056 + rx * sin(ang) + rz * cos(ang);
        p.y -= fold * prm * 0.012;   // folded wing tucks back along the body
    }
    else if (role > 1.5 && role < 2.5)
    {
        // legs: blur of tiny steps; in flight they trail backwards
        float sw = sin(phase + (side > 0.0 ? 0.0 : 3.14159265)) * 0.55;
        p.y += sin(sw) * prm * 0.016 - flap * prm * 0.020;
        p.z += flap * prm * 0.018;
    }
    else if (role > 2.5)
    {
        // head: peck about the neck pivot, plus a small forward lean
        float a = -peck * 1.05;
        float ry = p.y - 0.030, rz = p.z - 0.075;
        p.y = 0.030 + ry * cos(a) - rz * sin(a);
        p.z = 0.075 + ry * sin(a) + rz * cos(a);
    }

    // to world: scale, yaw about up, translate
    vec3 q = p * A.w;
    float cy = cos(B.x), sy = sin(B.x);
    vec3 w = vec3(q.x * cy - q.y * sy, q.x * sy + q.y * cy, q.z);
    vWorld = w + vec3(A.x, A.y, A.z);
    vColor = osg_Color;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(vWorld, 1.0);
}
