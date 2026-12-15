#version 330

// P15: the wake sheet. It is a thin decal built on the CPU over the cells of the WakeSim foam
// field that still carry foam; each corner has been placed on the water surface, so the whole
// sheet follows the swell without touching the ocean material. UV = the foam-field cell.

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec2 osg_MultiTexCoord0;
in vec4 osg_Color;

out vec3 vWorld;
out vec2 vUV;
out float vStrength;

void main()
{
    vWorld = osg_Vertex;
    vUV = osg_MultiTexCoord0;
    vStrength = osg_Color.a;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
