#pragma import_defines(VERSE_INSTANCING)
VERSE_SRCIPT_DEF
#ifdef VERSE_INSTANCING
VERSE_VS_IN vec3 osg_InstanceTranslation;
VERSE_VS_IN vec4 osg_InstanceRotation;
VERSE_VS_IN vec3 osg_InstanceScale;
vec3 instanceTransform(in vec3 v)
{
    vec3 r = v + 2.0 * cross(osg_InstanceRotation.xyz,
             cross(osg_InstanceRotation.xyz, v) + osg_InstanceRotation.w * v);
    return r * osg_InstanceScale + osg_InstanceTranslation;
}
#endif
#ifdef VERSE_VRMODE
VERSE_VS_OUT vec4 texCoord0_gs, lightProjVec_gs;
#else
VERSE_VS_OUT vec4 texCoord0, lightProjVec;
#endif

void main()
{
    vec4 vertex = osg_Vertex;
#ifdef VERSE_INSTANCING
    vertex.xyz = instanceTransform(vertex.xyz);
#endif
#ifdef VERSE_VRMODE
    texCoord0_gs = osg_MultiTexCoord0;
    lightProjVec_gs = VERSE_MATRIX_MV * vertex;
    gl_Position = lightProjVec_gs;
#else
    texCoord0 = osg_MultiTexCoord0;
    lightProjVec = VERSE_MATRIX_MVP * vertex;
    gl_Position = lightProjVec;
#endif
}
