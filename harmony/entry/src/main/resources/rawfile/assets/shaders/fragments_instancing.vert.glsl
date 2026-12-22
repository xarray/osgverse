// Instanced vertex shader for the forward-only Fragments/BIM instancing example.
// Per-instance TRS comes from the osg_Instance* attributes bound by the
// osgdb_bim FragmentsInstancing layer (same layout as glTF EXT_mesh_gpu_instancing).
VERSE_VS_IN vec3 osg_InstanceTranslation;
VERSE_VS_IN vec4 osg_InstanceRotation;
VERSE_VS_IN vec3 osg_InstanceScale;

VERSE_VS_OUT vec3 eyeNormal;

vec3 fragmentsRotateByQuat(in vec3 v, in vec4 q)
{
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

void main()
{
    vec3 p = fragmentsRotateByQuat(osg_Vertex.xyz, osg_InstanceRotation) * osg_InstanceScale
           + osg_InstanceTranslation;
    vec3 n = fragmentsRotateByQuat(osg_Normal, osg_InstanceRotation)
           / max(osg_InstanceScale, vec3(1e-6));
    gl_Position = VERSE_MATRIX_MVP * vec4(p, 1.0);
    eyeNormal = normalize(VERSE_MATRIX_N * n);
}
