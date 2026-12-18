// Simple core-profile vertex shader for the no-compute nanite fallback path.
// All instances of a fixed cut share one geometry; per-instance transforms come from
// the instanceMatrices uniform array (up to 64 instances). With a single instance the
// regular OSG model-view-projection path is used.
uniform mat4 instanceMatrices[64];
uniform int useInstancing;

VERSE_VS_OUT vec3 normalInEye;
VERSE_VS_OUT vec4 vertexColor;
VERSE_VS_OUT vec2 texCoord;

void main()
{
    normalInEye = VERSE_MATRIX_N * osg_Normal;
    vertexColor = osg_Color;
    texCoord = osg_MultiTexCoord0.st;

#if (__VERSION__ >= 140)
    if (useInstancing != 0)
    {
        mat4 instanceMatrix = instanceMatrices[gl_InstanceID];
        gl_Position = VERSE_MATRIX_P * VERSE_MATRIX_MV * instanceMatrix * vec4(osg_Vertex.xyz, 1.0);
        normalInEye = mat3(VERSE_MATRIX_MV * instanceMatrix) * osg_Normal;
        return;
    }
#endif
    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;
}
