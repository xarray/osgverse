// Plain (non-instanced) vertex shader for the forward-only Fragments/BIM instancing example.
VERSE_VS_OUT vec3 eyeNormal;

void main()
{
    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;
    eyeNormal = normalize(VERSE_MATRIX_N * osg_Normal);
}
