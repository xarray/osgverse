#version 330

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
layout(location = 4) in vec4 aReefData;   // t, occlusion, surface type, per-colony seed

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec4 vData;

void main()
{
    // The baked mesh is already in world space (the reference's instance transform, per-colony
    // warp and distance grow are applied at bake time), so no matrix but the MVP is needed.
    vWorld = osg_Vertex;
    vNormal = normalize(osg_Normal);
    vColor = osg_Color;
    vData = aReefData;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
