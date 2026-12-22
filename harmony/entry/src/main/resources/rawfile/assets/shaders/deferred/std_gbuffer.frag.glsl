#include "../normal_encoding.module.glsl"

uniform sampler2D DiffuseMap, NormalMap, SpecularMap, ShininessMap;
uniform sampler2D AmbientMap, EmissiveMap, ReflectionMap;
VERSE_FS_IN vec4 texCoord0, texCoord1, color;
VERSE_FS_IN vec3 eyeNormal, eyeTangent, eyeBinormal;
#ifndef VERSE_VRMODE
VERSE_FS_IN vec4 clipPosNow, clipPosPrev;
#endif
VERSE_SRCIPT_DEF

#if defined(VERSE_GLES3) || defined(VERSE_FS_MRT)
layout(location = 0) VERSE_FS_OUT vec4 fragData0;
layout(location = 1) VERSE_FS_OUT vec4 fragData1;
layout(location = 2) VERSE_FS_OUT vec4 fragData2;
layout(location = 3) VERSE_FS_OUT vec4 fragData3;
// VelocityBuffer exists only when the pipeline declares it (desktop builds, see
// PipelineStandard.cpp); on GLES3 the MRT is already full, so the output is not declared there
#if defined(VERSE_FS_MRT) && !defined(VERSE_GLES3)
layout(location = 4) VERSE_FS_OUT vec4 fragData4;
#endif
#endif

void main()
{
    vec2 uv0 = texCoord0.xy, uv1 = texCoord1.xy;
    vec4 diffuse = VERSE_TEX2D(DiffuseMap, uv0) * color;
    vec4 normalValue = VERSE_TEX2D(NormalMap, uv0);
    vec4 emission = VERSE_TEX2D(EmissiveMap, uv1);
    vec3 specular = VERSE_TEX2D(SpecularMap, uv0).rgb;
    vec3 metalRough = VERSE_TEX2D(ShininessMap, uv0).rgb;

    VERSE_SCRIPT_FUNC(0);
    if (diffuse.a < 0.1) discard;

    // Compute eye-space normal. Normal mapping needs the tangent frame built by the vertex
    // shader: a model without tangents gets zeros there, in which case the normal map is given up
    // and the geometry normal is used directly
    vec3 eyeNormal2 = eyeNormal;
    if (normalValue.a > 0.1 &&
        dot(eyeTangent, eyeTangent) > 1e-4 && dot(eyeBinormal, eyeBinormal) > 1e-4)
    {
        vec3 tsNormal = normalize(2.0 * normalValue.rgb - vec3(1.0));
        eyeNormal2 = normalize(mat3(eyeTangent, eyeBinormal, eyeNormal) * tsNormal);
    }

    // MRT output. The eye-space normal is stored octahedrally encoded in .rg (see
    // normal_encoding.module.glsl), .a keeps the material AO and .b is reserved
    VERSE_SCRIPT_FUNC(1);
    vec2 octNormal = encode_normal_octahedral(eyeNormal2) * 0.5 + 0.5;
#if defined(VERSE_GLES3) || defined(VERSE_FS_MRT)
    fragData0/*NormalBuffer*/ = vec4(octNormal, 0.0, metalRough.r);
    fragData1/*DiffuseMetallicBuffer*/ = vec4(diffuse.rgb, metalRough.b);
    fragData2/*SpecularRoughnessBuffer*/ = vec4(specular, metalRough.g);
    fragData3/*EmissionBuffer*/ = vec4(emission);
#if defined(VERSE_FS_MRT) && !defined(VERSE_GLES3) && !defined(VERSE_VRMODE)
    // VelocityBuffer: the per-pixel UV displacement (current - previous). It is recorded for
    // future motion-vector consumers; the current TAA resolve (std_taa.frag.glsl) reprojects
    // with the previous view-projection matrix and the depth buffer instead, so no pass
    // samples this buffer yet (see the note in PipelineStandard.cpp about its half precision).
    // Both clip positions come from varyings of the same world point, so a background pixel
    // or a first frame (identity matrix) simply reports a large motion
    vec2 uvNow = (clipPosNow.xy / clipPosNow.w) * 0.5 + 0.5;
    vec2 uvPrev = (clipPosPrev.xy / clipPosPrev.w) * 0.5 + 0.5;
    fragData4 = vec4(uvNow - uvPrev, 0.0, 1.0);
#endif
#else
    gl_FragData[0]/*NormalBuffer*/ = vec4(octNormal, 0.0, metalRough.r);
    gl_FragData[1]/*DiffuseMetallicBuffer*/ = vec4(diffuse.rgb, metalRough.b);
    gl_FragData[2]/*SpecularRoughnessBuffer*/ = vec4(specular, metalRough.g);
    gl_FragData[3]/*EmissionBuffer*/ = vec4(emission);
#endif
}
