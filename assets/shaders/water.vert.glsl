VERSE_VS_OUT vec3 vWorld;
VERSE_VS_OUT float vDist;

void main()
{
    // Water quad is authored in world coordinates (no model transform).
    vWorld = osg_Vertex.xyz;
    vec4 mv = VERSE_MATRIX_MV * osg_Vertex;
    vDist = -mv.z;
    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;
}
