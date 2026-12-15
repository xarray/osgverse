#version 330

// Clip-space quad: the vertices already are the NDC corners, so no matrices are involved.
in vec3 osg_Vertex;
out vec2 vUV;

void main()
{
    vUV = osg_Vertex.xy * 0.5 + 0.5;
    gl_Position = vec4(osg_Vertex.xy, 0.0, 1.0);
}
