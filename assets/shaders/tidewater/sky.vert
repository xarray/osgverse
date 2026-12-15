#version 330

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;

out vec3 vDir;

void main()
{
    vDir = osg_Vertex;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
