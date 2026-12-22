#version 330

// P15: lobster boat. The mesh is the reference's own merged geometry (BoatModel.js / HullBuilder /
// Wheelhouse / DeckGear / Running, pulled out of the running page): every vertex carries the
// reference's linear albedo (color) and its aux = (roughness, metalness, pattern, animation)
// attributes, so the fragment stage only has to light it. The boat rides on a MatrixTransform, so
// the fragment shader needs the model matrix to reconstruct a world position: boatM is fed per
// mesh from boat.inc (one mat4 per draw).
//
// M2 N9: aux is now forwarded (texcoord 1 -> osg_MultiTexCoord1) and the model-space position as
// vLocal, which is what BoatMaterials.js reads for the hull's antifouling / boot stripe / cove paint
// and for the wood grain + pattern ids. osg_MultiTexCoord0 is the reference's uv in metres.

uniform mat4 osg_ModelViewProjectionMatrix;
uniform mat4 boatM;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec2 osg_MultiTexCoord0;
in vec4 osg_MultiTexCoord1;
in vec4 osg_Color;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out vec2 vUV;
out vec4 vAux;
out vec3 vLocal;

void main()
{
    vec4 wp = boatM * vec4(osg_Vertex, 1.0);
    vWorld = wp.xyz;
    vNormal = normalize(mat3(boatM) * osg_Normal);
    vColor = osg_Color;
    vUV = osg_MultiTexCoord0;
    vAux = osg_MultiTexCoord1;
    vLocal = osg_Vertex;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(osg_Vertex, 1.0);
}
