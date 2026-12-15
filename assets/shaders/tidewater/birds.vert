#version 330

// M2 birds: the 33 birds (gulls / terns / pelicans / frigatebirds) are skinned on the CPU into one
// dynamic mesh (see birds.inc), so the vertex stage only forwards world position and albedo.
// Normals are derived in the fragment stage from the screen-space derivatives (like bird.frag):
// the wings are single-sided thin sheets that move every frame.

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec4 osg_Color;

out vec4 vColor;
out vec3 vWorld;

void main()
{
    vWorld = osg_Vertex;
    vColor = osg_Color;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
