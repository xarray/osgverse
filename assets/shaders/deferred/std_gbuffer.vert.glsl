#pragma import_defines(VERSE_INSTANCING)
VERSE_VS_IN vec4 osg_Tangent;
#ifdef VERSE_INSTANCING
VERSE_VS_IN vec3 osg_InstanceTranslation;
VERSE_VS_IN vec4 osg_InstanceRotation;
VERSE_VS_IN vec3 osg_InstanceScale;
// Rotate v by quaternion q, then apply per-instance scale and translation
vec3 instanceTransform(in vec3 v)
{
    vec3 r = v + 2.0 * cross(osg_InstanceRotation.xyz,
             cross(osg_InstanceRotation.xyz, v) + osg_InstanceRotation.w * v);
    return r * osg_InstanceScale + osg_InstanceTranslation;
}
vec3 instanceTransformNormal(in vec3 n)
{
    return n + 2.0 * cross(osg_InstanceRotation.xyz,
            cross(osg_InstanceRotation.xyz, n) + osg_InstanceRotation.w * n);
}
#endif
VERSE_SRCIPT_DEF
#ifdef VERSE_VRMODE
VERSE_VS_OUT vec4 texCoord0_gs, texCoord1_gs, color_gs;
VERSE_VS_OUT vec3 eyeNormal_gs, eyeTangent_gs, eyeBinormal_gs;
#else
VERSE_VS_OUT vec4 texCoord0, texCoord1, color;
VERSE_VS_OUT vec3 eyeNormal, eyeTangent, eyeBinormal;
// Per-pixel screen positions of the same world point in this and the previous frame, for the
// velocity output of the G-Buffer (see std_gbuffer.frag.glsl). Only the non-VR path outputs
// them: the multiview geometry shader path would need a per-eye reprojection, which temporal
// accumulation does not support yet
VERSE_VS_OUT vec4 clipPosNow, clipPosPrev;
#endif
// Previous frame's world-to-clip matrix (previous view-projection composed with the current
// inverse view), recorded by the deferred callback from the same SceneView that draws this
// geometry and delivered through that SceneView's local state set. Do NOT rebuild the world
// position with osg_ViewMatrixInverse here (its value may not match the view matrix of the
// actual draw for the pipeline's RTT slave cameras), and do not rely on uniforms set on the
// stage camera's own StateSet: they never reach the program of an input stage's draw
uniform mat4 PrevWorldToClip;

// A model is not required to provide a tangent: its attribute then reads back as zero, and
// normalize() would turn it into NaN, which spreads into the lighting and blackens the whole
// object. Such a zero is kept as zero by the inversesqrt() guard below, and the fragment shader
// detects it (see std_gbuffer.frag.glsl) to give up normal mapping instead of using a broken TBN
void createEyeTangentFrame(in vec3 objectNormal, in vec4 objectTangent,
                           out vec3 eyeTangent, out vec3 eyeBinormal)
{
    vec3 t = VERSE_MATRIX_N * objectTangent.xyz;
    vec3 b = VERSE_MATRIX_N * (cross(objectNormal, objectTangent.xyz) * objectTangent.w);
    eyeTangent = t * inversesqrt(max(dot(t, t), 1e-12));
    eyeBinormal = b * inversesqrt(max(dot(b, b), 1e-12));
}

void main()
{
    vec4 vertex = osg_Vertex;
    vec3 normal = osg_Normal;
#ifdef VERSE_INSTANCING
    vertex.xyz = instanceTransform(vertex.xyz);
    normal = instanceTransformNormal(normal);
#endif
#ifdef VERSE_VRMODE
    eyeNormal_gs = normalize(VERSE_MATRIX_N * normal);
    createEyeTangentFrame(normal, osg_Tangent, eyeTangent_gs, eyeBinormal_gs);
    texCoord0_gs = osg_MultiTexCoord0;
    texCoord1_gs = osg_MultiTexCoord1;
    color_gs = osg_Color;
    gl_Position = osg_ViewMatrixInverse * VERSE_MATRIX_MV * vertex;
#else
    eyeNormal = normalize(VERSE_MATRIX_N * normal);
    createEyeTangentFrame(normal, osg_Tangent, eyeTangent, eyeBinormal);
    texCoord0 = osg_MultiTexCoord0;
    texCoord1 = osg_MultiTexCoord1;
    color = osg_Color;
    clipPosNow = VERSE_MATRIX_MVP * vertex;
    // Both clip positions are linear in the world position of the vertex, so the perspective-
    // correct varying interpolation yields the exact per-pixel clip positions; the fragment
    // shader only has to divide by w
    clipPosPrev = PrevWorldToClip * (VERSE_MATRIX_MV * vertex);
    gl_Position = VERSE_MATRIX_MVP * vertex;
#endif
    VERSE_SCRIPT_FUNC(0);
}
