#version 330

// P14: humpback whale skin. The mesh is posed on the CPU (40-frame spine chain, Whale.js _pose) and
// written in this build's world space every frame, so the vertex stage only forwards.

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec2 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec2 vUV;

void main()
{
    vWorld = osg_Vertex;
    vNormal = normalize(osg_Normal);
    vUV = osg_MultiTexCoord0;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
