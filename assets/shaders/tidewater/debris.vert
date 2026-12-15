#version 330

// M1 Wave 5: shoreline / village debris (reference world/Debris.js + debris/*). One merged
// geometry, per-vertex kind in osg_MultiTexCoord0 = (u, v, kind, param); osg_MultiTexCoord1 =
// (seed, size, style, extra); colour rgb = tint, a = baked contact AO.
uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;
in vec4 osg_MultiTexCoord1;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec4 vUv;
out vec4 vInfo;

void main()
{
    vWorld = osg_Vertex;
    vNormal = osg_Normal;
    vColor = osg_Color;
    vUv = osg_MultiTexCoord0;
    vInfo = osg_MultiTexCoord1;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
