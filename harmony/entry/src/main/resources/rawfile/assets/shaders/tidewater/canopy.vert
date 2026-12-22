#version 330

// Near canopy: the reference project's own tree / shrub crown geometry (PlantGeometry.js,
// baked by bake_canopy.mjs) with its attribute layout.
//   osg_Vertex / osg_Normal : world position / normal (the instance transform is applied on the CPU)
//   osg_Color               : aMat  (part, canopy exposure, colour random, card random)
//   osg_MultiTexCoord0      : card uv
//   aVeg                    : (height fraction, branch flex, flutter weight, phase)
//   iDat                    : (yaw, vertical scale -- negative for shrubs --, plant height, seed)
//   iPos                    : (base xyz, scale)
// Wind is a port of VegMaterials.canopyDeform; the gust field is a cheap travelling noise instead
// of the reference's detail-texture fetch (same shape, same amplitude).

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec3 osg_MultiTexCoord0;
in vec4 aVeg;
in vec4 iDat;
in vec4 iPos;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vMat;
out vec3 vUv;
out vec4 vIDat;
out vec3 vIPos;
out float vHf;

void main()
{
    float hf = aVeg.x, flex = aVeg.y, flut = aVeg.z, ph = aVeg.w;
    vec3 base = iPos.xyz;
    float sc = iPos.w;
    float Hh = iDat.z;
    float seed = iDat.w;

    float w = twWind.z;                                   // 0.03 .. 2.5
    vec2 wdir = twWind.xy;
    float g = twCanopyGust(base.xy, wdir);                // 0..1 travelling gust front
    float ph0 = seed * 6.2832;
    float h2 = hf * hf;
    float sway = (w * w * 0.009 * (g * 0.8 + 0.3) + sin(time * 0.9 + ph0) * w * 0.0045 * (g + 0.4))
               * Hh * h2;
    float swayP = sin(time * 0.67 + ph0 * 1.3) * w * 0.002 * Hh * h2;
    float branch = sin(time * (ph + 1.7) + ph * 20.0 + ph0) * flex * w * sc * 0.07 * (g + 0.5)
                 - flex * w * w * sc * 0.04 * (g + 0.3);
    float flutter = sin(time * 9.5 + ph * 50.0 + osg_Vertex.x * 1.9 + osg_Vertex.y * 2.3)
                  * flut * sc * (w * 0.035 + 0.005);
    vec3 n = normalize(osg_Normal);
    vec3 pos = osg_Vertex + vec3(wdir.x, wdir.y, 0.0) * sway
             + vec3(-wdir.y, wdir.x, 0.0) * swayP + vec3(0.0, 0.0, 1.0) * branch + n * flutter;

    // near LOD: the crown hands over to its impostor at canopyNear (shrubs have their own, closer
    // distance). Outside the window the vertices collapse onto the plant base.
    float dCam = length(eyePos - base);
    float nearD = (iDat.y < 0.0) ? canopyNear.y : canopyNear.x;
    float nearK = (dCam < nearD * (1.0 + VEG_LOD_BAND * 0.5)) ? 1.0 : 0.0;

    vWorld = base + (pos - base) * nearK;
    vNormal = n;
    vMat = osg_Color;
    vUv = osg_MultiTexCoord0.xyz;
    vIDat = iDat;
    vIPos = base;
    vHf = hf;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(vWorld, 1.0);
}
