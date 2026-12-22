#pragma import_defines(VERSE_SHADOW_BAND_PCF, VERSE_SHADOW_POSSION_PCF)
#pragma import_defines(VERSE_SHADOW_VSM, VERSE_SHADOW_ESM, VERSE_SHADOW_EVSM, VERSE_SHADOW_DEBUGCOLOR)
#include "../shadowing.module.glsl"
#include "../normal_encoding.module.glsl"

uniform sampler2D ColorBuffer, NormalBuffer, DepthBuffer;
uniform sampler2D EmissionBuffer;  // added here so that it also feeds the bloom extraction
uniform sampler2D ShadowMap0, ShadowMap1, ShadowMap2, ShadowMap3;
uniform sampler2D RandomTexture;
uniform mat4 ShadowSpaceMatrices[VERSE_MAX_SHADOWS];
uniform mat4 GBufferMatrices[4];  // w2v, v2w, v2p, p2v
uniform vec2 InvShadowMapSize;
uniform vec2 CascadeInfo;  // (number of cascades, ratio of the blending band)
uniform vec4 CascadeFarDepths;  // far view distance of each cascade
uniform vec4 ShadowESMExponents;
uniform vec2 ShadowEVSMExponents;
VERSE_FS_IN vec4 texCoord0;

#if defined(VERSE_GLES3) || defined(VERSE_FS_MRT)
layout(location = 0) VERSE_FS_OUT vec4 fragData;
layout(location = 1) VERSE_FS_OUT vec4 dbgDepth;
#endif

#define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue(map, uv, recDepth, bias, pb)
#ifdef VERSE_SHADOW_POSSION_PCF
#   undef GET_SHADOW
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_PossionPCF(map, RandomTexture, uv, recDepth, InvShadowMapSize, bias, pb)
#endif
#ifdef VERSE_SHADOW_BAND_PCF
#   undef GET_SHADOW
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_BandPCF(map, uv, recDepth, InvShadowMapSize, bias, pb)
#endif
#ifdef VERSE_SHADOW_VSM
#   undef GET_SHADOW
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_VSM(map, uv, recDepth, ShadowESMExponents.x, pb)
#endif
#ifdef VERSE_SHADOW_ESM
#   undef GET_SHADOW
// See the matching comment in std_shadow_combine.frag.glsl for why `recDepth` instead of `z`
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_ESM(map, uv, recDepth, ShadowESMExponents.y, ShadowESMExponents.z, pb)
#endif
#ifdef VERSE_SHADOW_EVSM
#   undef GET_SHADOW
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_EVSM(map, uv, recDepth, ShadowEVSMExponents.x, ShadowEVSMExponents.y, ShadowESMExponents.x, pb)
#endif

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
#ifdef VERSE_SHADOW_DEBUGCOLOR
    vec3 shadowColors[VERSE_MAX_SHADOWS], debugShadowColor = vec3(1, 1, 1);
    shadowColors[0] = vec3(1, 0, 0); shadowColors[1] = vec3(0, 1, 0);
    shadowColors[2] = vec3(0, 0, 1); shadowColors[3] = vec3(1, 1, 0);
#endif
    // Select the cascade by view distance, the same way as the pipeline shadow shader does.
    // Cascaded blending is not applied here, so that the debug data of one cascade is not
    // mixed with another one
    float viewDepth = -(eyeVertex.z / eyeVertex.w);
    int numCascades = int(CascadeInfo.x), cascadeID = -1;
    for (int i = 0; i < VERSE_MAX_SHADOWS; ++i)
    {
        if (i >= numCascades) break;
        if (viewDepth < CascadeFarDepths[i]) { cascadeID = i; break; }
    }

    float shadow = 1.0; vec3 debugValue = vec3(0.0, 0.0, 0.0);
    for (int i = 0; i < VERSE_MAX_SHADOWS; ++i)
    {
        if (i != cascadeID) continue;
        vec4 lookupVertex = getShadowLookupVertex(
            eyeVertex, eyeNormal, getShadowTexelSize(i));
        vec4 lightProjVec = ShadowSpaceMatrices[i] * lookupVertex;
        vec2 lightProjUV = (lightProjVec.xy / lightProjVec.w) * 0.5 + vec2(0.5);
        if (any(lessThan(lightProjUV, vec2(0.0))) || any(greaterThan(lightProjUV, vec2(1.0)))) continue;
        
        float texelDepthDelta = getShadowBiasScale(i);
        float depth = lightProjVec.z / lightProjVec.w;  // real depth in light space
        // The same per-cascade Poisson disk radius and PCSS inputs as the pipeline shadow
        // combining shader
        g_poissonRadiusUV = (ShadowPoissonRadius > 0.0) ?
            min(ShadowPoissonRadius / max(getShadowTexelSize(i), 1e-6), 12.0) * InvShadowMapSize.x : 0.0;
        g_poissonSearchUV = (ShadowPoissonRadius > 0.0) ?
            min(ShadowPoissonRadius / max(getShadowTexelSize(i), 1e-6), 24.0) * InvShadowMapSize.x : 0.0;
        g_cascadeZNear = ShadowCascadeZNear;
        g_cascadeZRange = getShadowCascadeZRange(i);
        g_cascadeTexelWorld = getShadowTexelSize(i);
        // The same receiver-plane depth bias as the pipeline shadow combining shader, so that
        // both variants produce identical results
        vec2 planeBias = getReceiverPlaneBias(
            ShadowSpaceMatrices[i], lookupVertex, lightProjVec, InvShadowMapSize, texelDepthDelta);
        float bias = getShadowDepthBias(eyeNormal, eyeLightDir, texelDepthDelta)
                   + abs(planeBias.x) + abs(planeBias.y) + ShadowPlaneBiasParams.x;
        vec3 shadowValue = vec3(1.0);
        if (i == 0) shadowValue = GET_SHADOW(ShadowMap0, lightProjUV.xy, depth, bias, planeBias);
        else if (i == 1) shadowValue = GET_SHADOW(ShadowMap1, lightProjUV.xy, depth, bias, planeBias);
        else if (i == 2) shadowValue = GET_SHADOW(ShadowMap2, lightProjUV.xy, depth, bias, planeBias);
        else if (i == 3) shadowValue = GET_SHADOW(ShadowMap3, lightProjUV.xy, depth, bias, planeBias);

        if (length(debugValue) == 0.0) debugValue = vec3(
            (shadowValue.x - shadowValue.y) * 10.0, (abs(shadowValue.x - shadowValue.y) < 0.01) ? 1.0 : 0.0, 0.0);
        shadow = shadowValue.z;
#ifdef VERSE_SHADOW_DEBUGCOLOR
        if (shadowValue.z < 0.5) debugShadowColor = shadowColors[i];
#endif
    }
    
#ifdef VERSE_SHADOW_DEBUGCOLOR
    colorData.rgb *= debugShadowColor;
#else
    colorData.rgb *= shadow;
#endif

    // Emissive material is added after the shadow (it is self-lit), the same way the release
    // shadow combining shader does it, so that both variants look identical
    vec4 emission = VERSE_TEX2D(EmissionBuffer, uv0);
    colorData.rgb += emission.rgb * emission.a;

#if defined(VERSE_GLES3) || defined(VERSE_FS_MRT)
    fragData/*ColorBuffer*/ = colorData;
    dbgDepth/*DebugDepthBuffer*/ = vec4(debugValue, 1.0);
#else
    gl_FragData[0]/*ColorBuffer*/ = colorData;
    gl_FragData[1]/*DebugDepthBuffer*/ = vec4(debugValue, 1.0);
#endif
}
