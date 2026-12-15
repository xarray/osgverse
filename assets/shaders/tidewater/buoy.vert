#version 330

// P10 floating barrel: plain world-space geometry, one instance, no instancing.
uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;

void main()
{
    vWorld = osg_Vertex;
    vNormal = osg_Normal;
    vColor = osg_Color;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
