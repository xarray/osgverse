#version 330

// P14 marine snow: suspended particles around the camera (reference src/fx/MarineSnow.js).
// Positions are procedural -- a hash of the instance index inside a box that wraps around the camera
// -- so there is no simulation and no CPU work per particle. The drift is the reference's slow
// current plus sinking; the orbital sway of the passing swell is approximated with two sines that
// decay with depth (the reference samples the two longest FFT cascades).
// Each particle is a camera-facing quad 3-8 mm across (a few flecks larger); the quad shrinks to
// nothing at the box edge and right in front of the lens, and it is clipped above the mean water
// surface.

uniform mat4 osg_ModelViewProjectionMatrix;
// M2: osg_ViewMatrix is only set by osgUtil::SceneView, which this osgViewer::Viewer demo does not
// use -- it stayed unbound (0), so the billboard axes were zero and every snow quad collapsed into a
// point. The snow geode has no model transform, so osg_ModelViewMatrix * p is the view-space
// position, and its rotation rows are the camera right/up axes in world space.
uniform mat4 osg_ModelViewMatrix;
uniform vec3 snowCamPos;      // camera eye, world
uniform float snowBox;        // 8 m, MarineSnow box
uniform float snowSurface;    // mean water level (world z)

in vec3 osg_Vertex;           // unused (the quad corner is in aSnow.yz)
in vec3 aSnow;                // x = instance id, yz = quad corner

out float vFade;
out float vDepth;
out vec2 vCorner;

vec3 snowHash3(float n)
{
    return fract(sin(vec3(n, n + 17.13, n + 43.71)) * vec3(43758.5453, 22578.1459, 19642.3490));
}

void main()
{
    float id = aSnow.x;
    vec3 h = snowHash3(id * 0.7131);
    vec3 h2 = snowHash3(id * 1.3917 + 5.1);
    float B = snowBox;
    vec3 drift = vec3(0.05, -0.012, 0.03) * time + (h2 - 0.5) * (time * 0.02);
    vec3 local = (fract(h + drift / B - snowCamPos / B) - 0.5) * B;
    vec3 p = snowCamPos + local;
    float depth = max(snowSurface - p.z, 0.0);
    // swell sway, decaying ~exp(-k z) with depth (local z is up)
    p.xy += vec2(sin(time * 0.50 + p.y * 0.20), cos(time * 0.43 + p.x * 0.18))
          * vec2(0.06, 0.05) * exp(-depth * 0.10);

    float size = mix(0.003, 0.008, h2.x * h2.x) + (h2.y > 0.98 ? 0.008 : 0.0);
    vec4 pv0 = osg_ModelViewMatrix * vec4(p, 1.0);
    float dist = length(local);
    float fade = smoothstep(B * 0.5, B * 0.3, dist) * smoothstep(0.08, 0.30, -pv0.z);
    fade *= smoothstep(0.0, 0.05, snowSurface - p.z);   // only below the surface

    vec3 right = vec3(osg_ModelViewMatrix[0][0], osg_ModelViewMatrix[1][0], osg_ModelViewMatrix[2][0]);
    vec3 up = vec3(osg_ModelViewMatrix[0][1], osg_ModelViewMatrix[1][1], osg_ModelViewMatrix[2][1]);
    vec3 world = p + right * (aSnow.y * size * fade) + up * (aSnow.z * size * fade);

    vFade = fade;
    vDepth = depth;
    vCorner = aSnow.yz;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(world, 1.0);
}
