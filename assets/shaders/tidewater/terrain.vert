#version 330

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;   // P0-A: (sand, path, rock, rubble) splat weights

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec4 vMask;

void main()
{
    vWorld = osg_Vertex;
    // Nothing in this scene is transformed, so the model normal is already a world normal.
    // Using osg_NormalMatrix here would produce a VIEW-space normal while the fragment stage
    // lights with a world-space sun direction.
    vNormal = normalize(osg_Normal);
    vColor = osg_Color;
    vMask = osg_MultiTexCoord0;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
