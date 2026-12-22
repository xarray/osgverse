#version 330

// M2 (N3): fish vertex stage. The school mesh is rebuilt in world space every frame (swim wave,
// orientation, floor constraints) in fish.inc; this stage forwards the world position / normal /
// baked linear skin colour, the reference's aData, the rest local position + species pattern, and
// the per-fish (seed, length, LOD cross-fade share / outgoing) info to fish.frag. The per-species
// material table is passed as fishTbl* uniform arrays (see fish.inc / TwFishMat).

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
layout(location = 4) in vec4 aData;    // u, part(+jaw), side/girth/ray, height/ray coord
layout(location = 5) in vec4 aLocal;   // rest model frame x lateral, y along body, z up; w = pattern id
layout(location = 6) in vec4 aInfo;    // seed, length (m), LOD fade share, outgoing flag

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec4 vData;
out vec4 vLocal;
out vec4 vInfo;

void main()
{
    vWorld = osg_Vertex;
    vNormal = normalize(osg_Normal);
    vColor = osg_Color;
    vData = aData;
    vLocal = aLocal;
    vInfo = aInfo;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
