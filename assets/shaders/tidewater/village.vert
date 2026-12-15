#version 330

// TWV village (M1-E): world-space merged geometry (the reference batch is pre-transformed), so the
// vertex stage only forwards the attributes the PBR village material needs. texcoord0.xy is the
// reference's UV in metres (u along the grain / up-slope), texcoord0.z is the chunk material id
// 0..6; texcoord1 is the reconstructed reference vdata (seed, a, b, c) from village.inc.

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;
in vec4 osg_MultiTexCoord1;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec3 vUv;
out vec4 vData;

void main()
{
    vWorld = osg_Vertex;
    vNormal = osg_Normal;
    vColor = osg_Color;
    vUv = osg_MultiTexCoord0.xyz;
    vData = osg_MultiTexCoord1;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
