#version 330

// Deliberately ignores osg_ModelViewProjectionMatrix. If this paints the screen
// magenta the vertex attribute IS delivered and the culprit is the MVP uniform.
// Terrain spans roughly +/-1300 in world XY, so scale it into clip space directly.
in vec3 osg_Vertex;

void main()
{
    gl_Position = vec4(osg_Vertex.xy * 0.001, 0.0, 1.0);
}
