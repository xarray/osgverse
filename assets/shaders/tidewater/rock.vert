#version 330

// M1 Wave 5: scattered rocks (Rocks.js / terrain/RockGeometry.js). World-space geometry: the
// instance transform is baked per vertex. vParams = (seed, contact, sand splat, cavity AO).
uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec3 vTint;
out vec4 vParams;

void main()
{
    vWorld = osg_Vertex;
    vNormal = osg_Normal;
    vTint = osg_Color.rgb;
    vParams = osg_MultiTexCoord0;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
