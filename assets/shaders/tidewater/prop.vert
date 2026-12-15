#version 330

// Scanned props (props.bin from the reference's Poly Haven set), the hand-painted stall sign and
// the price chalkboard. The atlas UVs are baked into the OBJ (/round16/tools/bake_props.py), so a
// vertex only has to say *which* texture it belongs to in texcoord.z:
//   0  prop albedo atlas (2048^2, 4x4 cells of 512)
//   1  sign atlas: painted board + lettering (signs.png, alpha = the paint)
//   2  sign atlas: chalkboard slate + chalk
//   3  sign atlas: the scale's enamel dial

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec3 vUv;

void main()
{
    vWorld = osg_Vertex;
    vNormal = osg_Normal;
    vColor = osg_Color;
    vUv = osg_MultiTexCoord0.xyz;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
