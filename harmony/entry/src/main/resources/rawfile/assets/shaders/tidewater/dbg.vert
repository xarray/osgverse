#version 330

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;

out vec3 vWorld;
out vec4 vColor;

void main()
{
    vWorld = osg_Vertex;
    vColor = osg_Color;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
