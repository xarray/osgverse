#version 330

// P10 gulls: src/world/Gulls.js flight, ported to the local Z-up frame. Every bird is one instance
// of the same mesh; the per-bird parameters arrive as uniform arrays indexed by gl_InstanceID
// (this OSG build has no BIND_PER_INSTANCE vertex attributes).
//
// Model frame: x = span (left/right), y = forward, z = up. World: z is up.

in vec3 osg_Vertex;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;   // (side, span, -, -)

uniform mat4 osg_ModelViewProjectionMatrix;

uniform vec4 aInst[64];       // cx, cz, turnRadius, height
uniform vec4 bInst[64];       // phase, speed, flapSeed, turnDir
uniform float gullScale;

out vec4 vColor;
out vec3 vWorld;

const float TAU = 6.28318530718;

void main()
{
    int id = gl_InstanceID;
    vec4 A = aInst[id];
    vec4 B = bInst[id];
    float side = osg_MultiTexCoord0.x;     // -1 left wing, 1 right wing, 0 body
    float span = osg_MultiTexCoord0.y;     // 0 shoulder .. 1 tip

    float t = time;
    float R = A.z, dir = B.w;
    float th = B.x + t * B.y / R * dir;
    vec3 stP = vec3(A.x + cos(th) * R, A.y + sin(th) * R,
                    A.w + sin(th * 2.0 + B.z) * 3.0);

    // flight direction (tangent) and the bank into the turn
    vec3 fwd = vec3(-sin(th) * dir, cos(th) * dir, 0.0);
    float bank = dir * -0.45;

    // flapping bursts: a slow gate turns wing beats (3 Hz) on and off; gliding otherwise
    float gate = smoothstep(0.55, 0.8, sin(t * 0.23 + B.z) * 0.5 + 0.5);
    float beat = sin(t * 19.477876 + B.z * 7.0);
    float lift = gate * beat * 0.55 + 0.08;

    vec3 p = osg_Vertex * gullScale;
    // wing: rotate about the body (forward) axis at the shoulder, the outer wing bends further
    float ang = lift * (span * 0.6 + 0.4) + span * span * ((1.0 - gate) * -0.18);
    float ax = abs(p.x);
    float z2 = p.z + ax * sin(ang);
    float x2 = p.x * cos(ang);
    if (abs(side) > 0.5) { p.x = x2; p.z = z2; }

    // bank (roll around the flight axis)
    float cb = cos(bank), sb = sin(bank);
    vec3 rolled = vec3(p.x * cb - p.z * sb, p.y, p.x * sb + p.z * cb);

    // orient along the flight direction: right = fwd rotated -90 deg about up
    vec3 right = vec3(fwd.y, -fwd.x, 0.0);
    vec3 world = stP + right * rolled.x + fwd * rolled.y + vec3(0.0, 0.0, rolled.z);

    vWorld = world;
    vColor = osg_Color;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(world, 1.0);
}
