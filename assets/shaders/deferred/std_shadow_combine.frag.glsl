#pragma import_defines(VERSE_SHADOW_BAND_PCF, VERSE_SHADOW_POSSION_PCF)
#pragma import_defines(VERSE_SHADOW_VSM, VERSE_SHADOW_ESM, VERSE_SHADOW_EVSM)
#include "../shadowing.module.glsl"
#include "../shadowing_cascade.module.glsl"
#include "../normal_encoding.module.glsl"

uniform sampler2D ColorBuffer, NormalBuffer, DepthBuffer;
uniform sampler2D EmissionBuffer;  // added here so that it also feeds the bloom extraction
uniform mat4 GBufferMatrices[4];  // w2v, v2w, v2p, p2v
VERSE_FS_IN vec4 texCoord0;
VERSE_FS_OUT vec4 fragData;

void main()
{
    vec2 uv0 = texCoord0.xy;
    vec4 colorData = VERSE_TEX2D(ColorBuffer, uv0);
    vec4 normalAlpha = VERSE_TEX2D(NormalBuffer, uv0);
    float depthValue = VERSE_TEX2D(DepthBuffer, uv0).r * 2.0 - 1.0;
    
    // Rebuild world vertex attributes
    vec4 vecInProj = vec4(uv0.x * 2.0 - 1.0, uv0.y * 2.0 - 1.0, depthValue, 1.0);
    vec4 eyeVertex = GBufferMatrices[3] * vecInProj;
    vec3 eyeNormal = decode_normal_octahedral(normalAlpha.rg);  // octahedral, see std_gbuffer.frag.glsl
    vec3 eyeLightDir = getEyeSpaceLightDirection(GBufferMatrices[0]);

    // Compute shadow and combine with color
#ifndef VERSE_NO_CSM_SHADOW
    // Select the cascade covering this pixel by its view distance and blend to the next one
    // near its far edge (shadowing_cascade.module.glsl, shared with the forward renderer)
    float shadow = getShadowForCascades(eyeVertex, eyeNormal, eyeLightDir);

    // Shadows only affect the direct lighting result; ambient occlusion of the indirect
    // (IBL) term has already been applied by the lighting stage
    colorData.rgb *= shadow;

    // Contact shadows recover what the shadow map can not resolve at a contact point (the
    // shadow of an object on the ground starts a few texels away from it), so they belong to the
    // direct light as well. They are combined with the same factor the shadow map produced
    vec3 eyePos = eyeVertex.xyz / eyeVertex.w;
    float contactShadow = getContactShadowValue(
        DepthBuffer, GBufferMatrices[2], GBufferMatrices[3], eyePos, eyeNormal, eyeLightDir);
    colorData.rgb *= contactShadow;
#endif  // VERSE_NO_CSM_SHADOW

    // Emissive material is self-lit and must not be shadowed, so it is added after the shadow
    // has been applied. Doing it here (instead of in the tone mapping stage) also makes emissive
    // objects part of CombinedBuffer, which is what the bloom extraction and the auto-exposure
    // read, so that they actually glow
    vec4 emission = VERSE_TEX2D(EmissionBuffer, uv0);
    colorData.rgb += emission.rgb * emission.a;
    fragData = colorData;
    VERSE_FS_FINAL(fragData);
}
