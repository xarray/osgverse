#version 330

// P14: churned white water on the surface around the whale (simplified WhaleWater.js). The patches are
// horizontal quads whose four corners each sit on the local ocean height, so they follow the swell.

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec2 osg_MultiTexCoord0;
in vec4 osg_Color;

out vec3 vWorld;
out vec2 vUV;
out vec4 vCol;

void main()
{
    vWorld = osg_Vertex;
    vUV = osg_MultiTexCoord0;
    vCol = osg_Color;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
