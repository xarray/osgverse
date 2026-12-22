#version 330

// P10 water query probe: the vertex side is just the NDC quad (the camera uses identity matrices).
in vec3 osg_Vertex;

void main()
{
    gl_Position = vec4(osg_Vertex.xy, 0.0, 1.0);
}
