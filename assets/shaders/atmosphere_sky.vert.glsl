// Preetham analytic sky dome (valdrada). The dome is a unit sphere whose poles
// are on +Z, moved to the eye every frame, so the local vertex position is the
// world-space view direction.
VERSE_VS_OUT vec3 vSkyDir;

void main()
{
    vSkyDir = normalize(osg_Vertex.xyz);
    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;
}
