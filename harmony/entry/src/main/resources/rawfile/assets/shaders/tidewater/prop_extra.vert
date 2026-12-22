#version 330

// M1 Wave 7: shoreline props that are not natural debris -- the beached boards/hulls, the oar and
// the washed-up floats in the reference's -View swashAbove foreground (Props.js rowboat/oar and
// DebrisShapes.floatBuoy). Same attribute layout as debris.vert so one mesh stays one draw.
//   osg_MultiTexCoord0 = (u, v, kind, param); osg_MultiTexCoord1 = (seed, size, style, extra);
//   colour rgb = base tint (linear), a = baked contact AO.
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
