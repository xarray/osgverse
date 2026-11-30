#pragma import_defines(VERSE_SHADOW_BAND_PCF, VERSE_SHADOW_POSSION_PCF)
#pragma import_defines(VERSE_SHADOW_VSM, VERSE_SHADOW_ESM, VERSE_SHADOW_EVSM)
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
VERSE_FS_IN vec4 texCoord0;
VERSE_FS_OUT vec4 fragData;

// VSM min-variance / EVSM epsilon and ESM shape parameters, configured by
// ShadowModule::setShadowESMExponents(). The fields have different semantic roles per
// technique but only one technique is active at a time, so a single vector is enough:
//   .x  VSM / EVSM epsilon (the minimum variance floor of ChebyshevUpperBound)
//   .y  ESM over-darkening factor (multiplier on the receiver-side exp value)
//   .z  ESM depth scale (depth multiplied by this before being negated)
//   .w  reserved
uniform vec4 ShadowESMExponents;

// EVSM warp exponents: cast and combine apply WarpDepth() with these two exponents; defaults
// (0.33, 15.0) reproduce the original hardcoded values. fp16 storage clips the exponent at
// ~5.54, so the second channel has to stay below that on platforms with half-float shadow maps
uniform vec2 ShadowEVSMExponents;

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
// The 3rd macro param is `recDepth` rather than `z` because the C preprocessor would
// otherwise replace every `z` token in the body, including `ShadowESMExponents.z`, with
// the caller's 3rd argument (`depth`), producing the invalid swizzle `ShadowESMExponents.depth`
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_ESM(map, uv, recDepth, ShadowESMExponents.y, ShadowESMExponents.z, pb)
#endif
#ifdef VERSE_SHADOW_EVSM
#   undef GET_SHADOW
#   define GET_SHADOW(map, uv, recDepth, bias, pb) getShadowValue_EVSM(map, uv, recDepth, ShadowEVSMExponents.x, ShadowEVSMExponents.y, ShadowESMExponents.x, pb)
#endif

float getCascadeShadowValue(in sampler2D shadowMap, in mat4 shadowMatrix, in vec4 eyeVertex,
                            in vec3 eyeNormal, in vec3 eyeLightDir, in int cascade)
{
    // The lookup position is first offset along the receiver normal, so both the UV and the
    // depth below are read from the same (slightly shifted) surface point
    vec4 lookupVertex = getShadowLookupVertex(eyeVertex, eyeNormal, getShadowTexelSize(cascade));
    vec4 lightProjVec = shadowMatrix * lookupVertex;
    vec2 lightProjUV = (lightProjVec.xy / lightProjVec.w) * 0.5 + vec2(0.5);
    if (any(lessThan(lightProjUV, vec2(0.0))) || any(greaterThan(lightProjUV, vec2(1.0))))
        return 1.0;  // outside of this cascade: treated as unshadowed

    float texelDepthDelta = getShadowBiasScale(cascade);
    float depth = lightProjVec.z / lightProjVec.w;  // real depth in light space
    // Per-cascade Poisson disk radius: the world-unit radius (ShadowPoissonRadius) becomes
    // more texels on the coarse distant cascades, keeping the penumbra width stable in the
    // world space. It is clamped to bound the sparseness of the fixed 16-tap estimate
    g_poissonRadiusUV = (ShadowPoissonRadius > 0.0) ?
        min(ShadowPoissonRadius / max(getShadowTexelSize(cascade), 1e-6), 12.0) * InvShadowMapSize.x : 0.0;
    // PCSS inputs of this cascade (see getShadowValue_PossionPCF): the blocker search uses the
    // raw light size (a wider search finds distant blockers, up to a sparseness bound), and
    // the near/range pair converts normalized light-space depths into distances from the light
    g_poissonSearchUV = (ShadowPoissonRadius > 0.0) ?
        min(ShadowPoissonRadius / max(getShadowTexelSize(cascade), 1e-6), 24.0) * InvShadowMapSize.x : 0.0;
    g_cascadeZNear = ShadowCascadeZNear;
    g_cascadeZRange = getShadowCascadeZRange(cascade);
    g_cascadeTexelWorld = getShadowTexelSize(cascade);
    // Receiver-plane depth bias: the surface rarely faces the shadow map squarely, so its
    // light-space depth changes across the filter kernel. Projecting the receiver depth onto
    // the surface plane at every tap removes the acne of grazing surfaces without the
    // peter-panning of a single large constant bias; the worst-case fractional sampling
    // error of the projection and a small fixed part are added to the scalar bias
    vec2 planeBias = getReceiverPlaneBias(
        shadowMatrix, lookupVertex, lightProjVec, InvShadowMapSize, texelDepthDelta);
    float bias = getShadowDepthBias(eyeNormal, eyeLightDir, texelDepthDelta)
               + abs(planeBias.x) + abs(planeBias.y) + ShadowPlaneBiasParams.x;
    return GET_SHADOW(shadowMap, lightProjUV.xy, depth, bias, planeBias).z;
}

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
    // Select the cascade covering this pixel by its view distance. Shadow maps of different
    // cascades have different resolutions, so multiplying all overlapping cascades (as it was
    // done before) would always degrade the result to the coarsest one
    float viewDepth = -(eyeVertex.z / eyeVertex.w);
    int numCascades = int(CascadeInfo.x), cascadeID = -1;
    float cascadeNear = 0.0, cascadeFar = 0.0;
    for (int i = 0; i < VERSE_MAX_SHADOWS; ++i)
    {
        if (i >= numCascades) break;
        if (viewDepth < CascadeFarDepths[i])
        { cascadeID = i; cascadeFar = CascadeFarDepths[i]; break; }
        cascadeNear = CascadeFarDepths[i];
    }

    // Compute shadow and combine with color
#ifndef VERSE_NO_CSM_SHADOW
    float shadow = 1.0;
    if (cascadeID >= 0)
    {
        // Blend to the next cascade (or fade out for the last one) near the far edge of the
        // selected cascade, to avoid a visible transition between cascades
        float fadeStart = mix(cascadeNear, cascadeFar, 1.0 - CascadeInfo.y);
        float blend = clamp((viewDepth - fadeStart) / max(cascadeFar - fadeStart, 0.0001), 0.0, 1.0);
        bool needNext = (blend > 0.0) && (cascadeID < numCascades - 1);
        float shadowThis = 1.0, shadowNext = 1.0;

        if (cascadeID == 0)
        {
            shadowThis = getCascadeShadowValue(
                ShadowMap0, ShadowSpaceMatrices[0], eyeVertex, eyeNormal, eyeLightDir, 0);
            if (needNext) shadowNext = getCascadeShadowValue(
                ShadowMap1, ShadowSpaceMatrices[1], eyeVertex, eyeNormal, eyeLightDir, 1);
        }
        else if (cascadeID == 1)
        {
            shadowThis = getCascadeShadowValue(
                ShadowMap1, ShadowSpaceMatrices[1], eyeVertex, eyeNormal, eyeLightDir, 1);
            if (needNext) shadowNext = getCascadeShadowValue(
                ShadowMap2, ShadowSpaceMatrices[2], eyeVertex, eyeNormal, eyeLightDir, 2);
        }
        else if (cascadeID == 2)
        {
            shadowThis = getCascadeShadowValue(
                ShadowMap2, ShadowSpaceMatrices[2], eyeVertex, eyeNormal, eyeLightDir, 2);
            if (needNext) shadowNext = getCascadeShadowValue(
                ShadowMap3, ShadowSpaceMatrices[3], eyeVertex, eyeNormal, eyeLightDir, 3);
        }
        else
            shadowThis = getCascadeShadowValue(
                ShadowMap3, ShadowSpaceMatrices[3], eyeVertex, eyeNormal, eyeLightDir, 3);
        shadow = mix(shadowThis, shadowNext, blend);
    }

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
