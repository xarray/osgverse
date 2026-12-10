#include "Ctl1Shader.h"
#include <pipeline/ShaderLibrary.h>
#include <osg/CopyOp>
#include <osg/Geode>
#include <osg/NodeVisitor>
#include <osg/Notify>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Uniform>

using namespace osgVerse;

// The CTL1 tile vertices are already in world space (X = ox + x, Y = -(oz + z),
// Z = elevation) and the tiles are assembled with an identity model matrix, so
// the object-space vertex is the world position. This avoids reconstructing it
// from osg_ViewMatrixInverse, which is not reliable on the pipeline's RTT slave
// cameras (the same reason the TAA reprojection uses PrevWorldToClip instead).
static const char* s_ctlVertDefs =
    "VERSE_VS_OUT vec3 vCtlWorldPos;\n"
    "VERSE_VS_OUT vec3 vCtlEyePos;\n";

static const char* s_ctlVertMain =
    "vCtlWorldPos = vertex.xyz;\n"
    "vCtlEyePos = (VERSE_MATRIX_MV * vertex).xyz;\n";

// Shared hash/noise helpers (the GM28 subset of client/src/world/materials.js).
// Injected at VERSE_SRCIPT_DEF, i.e. before main() and before the MRT outputs.
// Both the ground and the building variants need these: the building facade
// shader uses ctlHash12/ctlFbm for window occupancy and roof weathering.
static const char* s_ctlNoiseDefs =
    "float ctlHash12(vec2 p)\n"
    "{\n"
    "    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);\n"
    "    p3 += dot(p3, p3.yzx + 33.33);\n"
    "    return fract((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "float ctlNoise(vec2 p)\n"
    "{\n"
    "    vec2 i = floor(p), f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    return mix(mix(ctlHash12(i), ctlHash12(i + vec2(1.0, 0.0)), f.x),\n"
    "               mix(ctlHash12(i + vec2(0.0, 1.0)), ctlHash12(i + vec2(1.0, 1.0)), f.x), f.y);\n"
    "}\n"
    "float ctlFbm(vec2 p)\n"
    "{ return ctlNoise(p) * 0.6 + ctlNoise(p * 2.7) * 0.25 + ctlNoise(p * 7.1) * 0.15; }\n"
    "float ctlRidge(vec2 p)\n"
    "{ return 1.0 - abs(ctlNoise(p) * 2.0 - 1.0); }\n"
    "float ctlStreak(vec2 g, float along, float across, float seed)\n"
    "{\n"
    "    float sA = ctlNoise(vec2(g.x * along, g.y * across) + seed);\n"
    "    float sB = ctlNoise(vec2(g.x * across, g.y * along) + seed + 19.7);\n"
    "    return mix(sA, sB, smoothstep(0.38, 0.62, ctlNoise(g * 0.0075 + 41.0)));\n"
    "}\n";

static const char* s_ctlFragDefs =
    "VERSE_FS_IN vec3 vCtlWorldPos;\n"
    "VERSE_FS_IN vec3 vCtlEyePos;\n"
    "uniform float ctlPomScale;\n"
    "// Parallax occlusion mapping against the height packed in ShininessMap.a.\n"
    "// The GBuffer samples only .rgb of that texture (AO/roughness/metallic), so\n"
    "// alpha is free: no new sampler or texture unit is needed. The loop bound is\n"
    "// constant for GLSL 1.20 / GLES2 and exits early on the layer hit.\n"
    "vec2 ctlParallaxOcclusion(vec2 uv, vec3 viewTS)\n"
    "{\n"
    "    float n = mix(14.0, 5.0, clamp(abs(viewTS.z), 0.0, 1.0));\n"
    "    float layerDepth = 1.0 / n;\n"
    "    vec2 deltaUV = (viewTS.xy / max(abs(viewTS.z), 0.12)) * ctlPomScale / n;\n"
    "    vec2 curUV = uv;\n"
    "    float curDepth = 0.0;\n"
    "    float h = 1.0 - VERSE_TEX2D(ShininessMap, curUV).a;\n"
    "    for (int i = 0; i < 14; ++i)\n"
    "    {\n"
    "        if (curDepth >= h) break;\n"
    "        curUV -= deltaUV;\n"
    "        curDepth += layerDepth;\n"
    "        h = 1.0 - VERSE_TEX2D(ShininessMap, curUV).a;\n"
    "    }\n"
    "    vec2 prevUV = curUV + deltaUV;\n"
    "    float afterDepth = h - curDepth;\n"
    "    float beforeDepth = (1.0 - VERSE_TEX2D(ShininessMap, prevUV).a) - curDepth + layerDepth;\n"
    "    float w = afterDepth / max(afterDepth - beforeDepth, 1e-5);\n"
    "    return mix(curUV, prevUV, clamp(w, 0.0, 1.0));\n"
    "}\n"
    "uniform float ctlBumpScale;\n"
    "uniform float ctlPomNormalEnabled;\n"
    "uniform float ctlPuddleStrength;\n"
    "vec2 ctlHeightGrad(vec2 uv)\n"
    "{\n"
    "    float e = 1.0 / 256.0;\n"
    "    float l = VERSE_TEX2D(ShininessMap, uv - vec2(e, 0.0)).a;\n"
    "    float r = VERSE_TEX2D(ShininessMap, uv + vec2(e, 0.0)).a;\n"
    "    float d = VERSE_TEX2D(ShininessMap, uv - vec2(0.0, e)).a;\n"
    "    float u = VERSE_TEX2D(ShininessMap, uv + vec2(0.0, e)).a;\n"
    "    return vec2(r - l, u - d);\n"
    "}\n";

// NM24 equivalent: vCtlWorldPos is the object-space world position of the tile
// vertices (tiles are assembled with identity model matrices). The mask covers
// x/y in [-32768, 32768] m at 512 m per texel, matching the client's floor(xz/512)
// indexing. A set texel means a near tile of that cell is resident, so the far
// city/ground fragment must be discarded instead of z-fighting with it.
static const char* s_ctlFarMaskFragDefs =
    "VERSE_FS_IN vec3 vCtlWorldPos;\n"
    "uniform sampler2D ctlFarNearMask;\n"
    "bool ctlFarHidden(vec2 xz)\n"
    "{\n"
    "    vec2 cell = floor(xz / 512.0) + vec2(64.0);\n"
    "    vec2 uv = clamp((cell + 0.5) / 128.0, 0.0, 1.0);\n"
    "    return VERSE_TEX2D(ctlFarNearMask, uv).r > 0.5;\n"
    "}\n";

static const char* s_ctlFarMaskFragMain =
    "if (ctlFarHidden(vCtlWorldPos.xy)) discard;\n";

// FRAGMENT func(0): right after diffuse/normal/emission/specular/metalRough have
// been sampled and before the alpha discard. Only diffuse.rgb is touched, so the
// existing GT13 lot colour and GM28 grain textures remain the base albedo.
static const char* s_ctlFragMain =
    "vec2 ctlUseUV = uv0;\n"
    "{\n"
    "    vec2 gG = vec2(dot(vCtlWorldPos.xy, vec2(0.8744, 0.4853)),\n"
    "                   dot(vCtlWorldPos.xy, vec2(-0.4853, 0.8744)));\n"
    "    float fw = max(fwidth(vCtlWorldPos.x), fwidth(vCtlWorldPos.y));\n"
    "    float gNear = 1.0 - smoothstep(0.06, 0.30, fw);\n"
    "    float gMid = 1.0 - smoothstep(0.22, 1.10, fw);\n"
    "    float pomFade = 1.0 - smoothstep(0.15, 0.80, fw);\n"
    "    if (ctlPomScale > 0.0 && pomFade > 0.01)\n"
    "    {\n"
    "        vec3 viewEye = normalize(-vCtlEyePos);\n"
    "        vec3 viewTS = vec3(dot(viewEye, eyeTangent), dot(viewEye, eyeBinormal),\n"
    "                           dot(viewEye, eyeNormal));\n"
    "        vec2 pomUV = ctlParallaxOcclusion(uv0, viewTS);\n"
    "        ctlUseUV = mix(uv0, pomUV, pomFade);\n"
    "        diffuse = VERSE_TEX2D(DiffuseMap, ctlUseUV) * color;\n"
    "        metalRough = VERSE_TEX2D(ShininessMap, ctlUseUV).rgb;\n"
    "    }\n"
    "    float wheel = smoothstep(0.60, 0.86, ctlStreak(gG, 0.02, 0.62, 7.1)) * gMid;\n"
    "    diffuse.rgb *= 1.0 + wheel * 0.30;\n"
    "    float oilLine = smoothstep(0.72, 0.93, ctlStreak(gG, 0.035, 0.55, 3.7)) * gMid;\n"
    "    diffuse.rgb *= 1.0 - oilLine * 0.18;\n"
    "    float ob = ctlFbm(vCtlWorldPos.xy * 0.55 + 13.0) * 0.65 +\n"
    "               ctlNoise(vCtlWorldPos.xy * 1.9 + 5.0) * 0.35;\n"
    "    diffuse.rgb *= 1.0 - smoothstep(0.70, 0.84, ob) * 0.30 * gMid;\n"
    "    vec2 q = ctlNoise(gG * 0.0075 + 41.0) > 0.5 ? gG.yx : gG;\n"
    "    vec2 sc = floor(q / vec2(26.0, 9.0)), sf = q - sc * vec2(26.0, 9.0);\n"
    "    float sh = ctlHash12(sc + 71.3);\n"
    "    float aaY = fwidth(q.y) + 1e-3;\n"
    "    if (sh < 0.17 && gMid > 0.02)\n"
    "    {\n"
    "        float L = 4.0 + 10.0 * ctlHash12(sc + 3.7);\n"
    "        float x0 = ctlHash12(sc + 9.1) * (26.0 - L);\n"
    "        float t = clamp((sf.x - x0) / L, 0.0, 1.0);\n"
    "        float inL = smoothstep(0.0, 0.06, t) * (1.0 - smoothstep(0.65, 1.0, t)) *\n"
    "                    step(x0, sf.x) * step(sf.x, x0 + L);\n"
    "        float y0 = 1.6 + ctlHash12(sc + 13.3) * 5.0 +\n"
    "                   (ctlHash12(sc + 5.5) - 0.5) * 1.4 * t * t;\n"
    "        float w = 0.10 + 0.05 * ctlHash12(sc + 17.7);\n"
    "        float tyre = max(1.0 - smoothstep(w - aaY, w + aaY, abs(sf.y - y0)),\n"
    "                         1.0 - smoothstep(w - aaY, w + aaY, abs(sf.y - y0 - 1.6)));\n"
    "        float skid = tyre * inL * (0.55 + 0.45 * ctlNoise(q * vec2(0.9, 4.0) + 7.0)) * gMid;\n"
    "        diffuse.rgb = mix(diffuse.rgb, diffuse.rgb * vec3(0.40, 0.38, 0.37), skid * 0.78);\n"
    "    }\n"
    "    float aged = smoothstep(0.52, 0.88, ctlFbm(vCtlWorldPos.xy * 0.021 + 5.3));\n"
    "    if (aged > 0.01 && gNear > 0.01)\n"
    "    {\n"
    "        vec2 wq = vCtlWorldPos.xy + vec2(ctlFbm(vCtlWorldPos.xy * 0.055 + 3.0),\n"
    "                                        ctlFbm(vCtlWorldPos.xy * 0.055 + 17.0)) * 4.6;\n"
    "        float sealer = smoothstep(0.962, 0.999, ctlRidge(wq * 0.26 + 8.8)) * aged * gNear;\n"
    "        float hair = smoothstep(0.975, 1.0, ctlRidge(wq * 0.95 + 21.0)) * aged * gNear;\n"
    "        diffuse.rgb = mix(diffuse.rgb, vec3(0.052, 0.049, 0.047),\n"
    "                          clamp(sealer * 0.85 + hair * 0.40, 0.0, 0.60));\n"
    "    }\n"
    "}\n";

// Baked contact AO is packed in ground vertex colour alpha by Ctl1Tile. Keep
// it above the std_gbuffer discard threshold (see GroundAOField clamp) and
// multiply diffuse only, so alpha still works as the material opacity source.
static const char* s_ctlAoFragMain =
    "{ diffuse.rgb *= color.a; }\n";

// Sidewalk/plaza material: world-space slab joints plus per-slab tone and
// soft wear. Everything is fwidth()-faded so distant paving keeps its average
// colour instead of turning into a shimmering grid (the RS30 rule).
static const char* s_ctlSidewalkFragMain =
    "{\n"
    "    vec2 slab = vCtlWorldPos.xy / vec2(1.20, 0.90);\n"
    "    vec2 cell = fract(slab);\n"
    "    vec2 aa = max(fwidth(slab), vec2(0.004));\n"
    "    float fw = max(aa.x, aa.y);\n"
    "    float fade = 1.0 - smoothstep(0.14, 0.70, fw);\n"
    "    float seamX = 1.0 - smoothstep(0.0, 0.055 + aa.x, min(cell.x, 1.0 - cell.x));\n"
    "    float seamY = 1.0 - smoothstep(0.0, 0.055 + aa.y, min(cell.y, 1.0 - cell.y));\n"
    "    float seam = max(seamX, seamY) * fade;\n"
    "    float tone = 0.88 + 0.20 * ctlHash12(floor(slab) + 7.3);\n"
    "    float wear = ctlFbm(vCtlWorldPos.xy * 0.32 + 17.0) * 0.70 +\n"
    "                 ctlNoise(vCtlWorldPos.xy * 1.7 + 3.0) * 0.30;\n"
    "    float scuff = smoothstep(0.52, 0.82, wear) * fade;\n"
    "    diffuse.rgb *= 1.0 + (tone - 1.0) * fade;\n"
    "    diffuse.rgb *= 1.0 - seam * 0.42 - scuff * 0.18;\n"
    "}\n";

// Grass/soil material: metre-scale dry/lush patches plus a mild grain, all in
// world space so neighbouring tiles line up. The fwidth fade is wider than the
// paving rule because the patches are low frequency and survive further away.
static const char* s_ctlGroundPatchFragMain =
    "{\n"
    "    vec2 pp = vCtlWorldPos.xy;\n"
    "    float fw = max(fwidth(pp.x), fwidth(pp.y));\n"
    "    float fade = 1.0 - smoothstep(1.2, 4.5, fw);\n"
    "    float broad = ctlFbm(pp * 0.035 + 27.0) * 0.68 +\n"
    "                  ctlNoise(pp * 0.13 + 11.0) * 0.32;\n"
    "    float dry = smoothstep(0.52, 0.82, broad);\n"
    "    float lush = 1.0 - smoothstep(0.30, 0.58, broad);\n"
    "    float grain = ctlNoise(pp * 1.15 + 5.0) - 0.5;\n"
    "    diffuse.rgb *= 1.0 + (lush * 0.12 - dry * 0.18) * fade;\n"
    "    diffuse.rgb *= 1.0 + grain * 0.10 * fade;\n"
    "    metalRough.g = clamp(metalRough.g + dry * 0.06, 0.0, 1.0);\n"
    "}\n";

// CTL1 ground has no normal map bound. With tangents supplied, the default
// white NormalMap would decode to (1,1,1) and break lighting, so reset it to
// a flat tangent-space normal for every ground variant.
static const char* s_ctlGroundNormalNeutral =
    "{ normalValue = vec4(0.5, 0.5, 1.0, 1.0); }\n";

// Asphalt recipe: repair patches, wet oil stains and bump derived from the
// POM height field packed in ShininessMap.a (no new sampler or texture unit).
static const char* s_ctlAsphaltRecipeFragMain =
    "{\n"
    "    vec2 pp = vCtlWorldPos.xy;\n"
    "    float fw = max(fwidth(pp.x), fwidth(pp.y));\n"
    "    float fade = 1.0 - smoothstep(0.25, 1.20, fw);\n"
    "    vec2 patchCell = pp / vec2(11.0, 7.0);\n"
    "    vec2 pid = floor(patchCell), pf = fract(patchCell);\n"
    "    if (ctlHash12(pid + 53.0) < 0.24)\n"
    "    {\n"
    "        float pad = 0.10 + 0.10 * ctlHash12(pid + 2.7);\n"
    "        float inside = step(pad, pf.x) * step(pf.x, 1.0 - pad) *\n"
    "                       step(pad, pf.y) * step(pf.y, 1.0 - pad);\n"
    "        float edge = 1.0 - smoothstep(0.0, 0.025 + fwidth(pf.x),\n"
    "                                      min(min(pf.x, 1.0 - pf.x), min(pf.y, 1.0 - pf.y)));\n"
    "        float mottled = 0.55 + 0.45 * ctlNoise(pp * 0.7 + pid);\n"
    "        diffuse.rgb = mix(diffuse.rgb, diffuse.rgb * vec3(0.46, 0.44, 0.42),\n"
    "                          inside * mottled * 0.55 * fade);\n"
    "        diffuse.rgb *= 1.0 - edge * 0.24 * fade;\n"
    "    }\n"
    "    float wet = smoothstep(0.63, 0.86, ctlFbm(pp * 0.11 + 61.0)) * fade;\n"
    "    diffuse.rgb *= 1.0 - wet * 0.26;\n"
    "    metalRough.g = clamp(metalRough.g - wet * 0.35, 0.05, 1.0);\n"
    "    if (ctlPomNormalEnabled > 0.5 && ctlBumpScale > 0.0 && fade > 0.01)\n"
    "    {\n"
    "        vec2 grad = ctlHeightGrad(ctlUseUV);\n"
    "        vec3 tsN = normalize(vec3(-grad * ctlBumpScale, 1.0));\n"
    "        normalValue = vec4(tsN * 0.5 + 0.5, 1.0);\n"
    "    }\n"
    "}\n";

// Puddles: the mask is generated from the terrain heightfield on the CPU and
// delivered in texCoord1.y, so no new sampler/texture unit is needed. Lowering
// roughness and nudging metallic lets the existing PBR/IBL path produce a weak
// reflection; ctlPuddleStrength is raised for night scenes by the app.
static const char* s_ctlPuddleFragMain =
    "{\n"
    "    float pm = clamp(texCoord1.y, 0.0, 1.0);\n"
    "    if (pm > 0.01)\n"
    "    {\n"
    "        pm *= 0.85 + 0.15 * ctlFbm(vCtlWorldPos.xy * 2.3 + 91.0);\n"
    "        metalRough.g = clamp(metalRough.g - pm * ctlPuddleStrength * 0.80, 0.035, 1.0);\n"
    "        metalRough.b = clamp(metalRough.b + pm * ctlPuddleStrength * 0.12, 0.0, 1.0);\n"
    "    }\n"
    "}\n";

// Building facade/roof material, injected into FRAGMENT func(0). The params
// arrive through the standard texCoord0/texCoord1 vec4 varyings (see
// Ctl1Tile.cpp): uv0=(u, v, style|memb, faceKind), uv1=(winW, floorH, wallLen,
// seed). faceKind 0=wall, 1=roof, 2=court floor, 3=court wall. Everything is
// derived from world-space metres and fwidth()-faded so distant buildings keep
// their average colour instead of shimmering (the client's RS30 rule).
static const char* s_ctlBuildingDefs =
    "float ctlBWin(vec2 cell, float style, float seed)\n"
    "{\n"
    "    float s = style;\n"
    "    vec4 box = vec4(0.20, 0.80, 0.30, 0.88);\n"
    "    if (s > 2.5 && s < 3.5) box = vec4(0.05, 0.95, 0.08, 0.96);\n"
    "    else if (s > 5.5 && s < 7.5) box = vec4(0.10, 0.90, 0.14, 0.92);\n"
    "    else if (s > 14.5) box = vec4(0.10, 0.90, 0.16, 0.94);\n"
    "    else if (s > 13.5) box = vec4(0.30, 0.70, 0.28, 0.80);\n"
    "    vec2 a = max(vec2(fwidth(cell.x), fwidth(cell.y)), vec2(1e-4));\n"
    "    float cu = 1.0 - smoothstep(box.x - a.x, box.x + a.x, cell.x);\n"
    "    float cd = smoothstep(box.y - a.x, box.y + a.x, cell.x);\n"
    "    float cl = 1.0 - smoothstep(box.z - a.y, box.z + a.y, cell.y);\n"
    "    float ch = smoothstep(box.w - a.y, box.w + a.y, cell.y);\n"
    "    return cu * cd * cl * ch;\n"
    "}\n"
    "vec3 ctlBRoof(vec2 rp, float memb, vec3 base, float seed)\n"
    "{\n"
    "    float wear = ctlFbm(rp * 0.13 + seed * 0.019);\n"
    "    vec3 c = base;\n"
    "    if (memb < 0.5 || (memb > 1.5 && memb < 2.5))\n"
    "        c *= 0.72 + 0.36 * wear;                       // aged silver / EPDM\n"
    "    else if (memb < 1.5)\n"
    "        c *= 0.52 + 0.22 * wear;                       // tar\n"
    "    else if (memb < 3.5)\n"
    "        c *= 0.62 + 0.42 * ctlNoise(rp * 11.0);        // gravel / pavers\n"
    "    else if (memb < 4.5)\n"
    "    {\n"
    "        vec2 g = fract(rp / 0.6);\n"
    "        float seam = max(1.0 - smoothstep(0.0, 0.05, min(g.x, 1.0-g.x)),\n"
    "                         1.0 - smoothstep(0.0, 0.05, min(g.y, 1.0-g.y)));\n"
    "        c *= (0.80 + 0.28 * ctlHash12(floor(rp / 0.6) + seed)) * (1.0 - 0.30 * seam);\n"
    "    }\n"
    "    else if (memb < 5.5)\n"
    "        c = mix(c * 1.25, vec3(0.20, 0.28, 0.12), 0.65 + 0.25 * ctlFbm(rp * 0.8));\n"
    "    else\n"
    "    {\n"
    "        float course = fract(rp.y / 0.34);\n"
    "        c *= 0.55 + 0.30 * ctlHash12(vec2(floor(rp.y / 0.34), seed));\n"
    "        c *= 1.0 - 0.35 * (1.0 - smoothstep(0.0, 0.08, min(course, 1.0-course)));\n"
    "    }\n"
    "    // 0.914 m roll seams shared by membranes 1-4, faded by screen derivative\n"
    "    if (memb > 0.5 && memb < 4.5)\n"
    "    {\n"
    "        float aa = fwidth(rp.y) + 1e-4;\n"
    "        float seam = 1.0 - smoothstep(0.045 - aa, 0.045 + aa,\n"
    "                                      abs(fract(rp.y / 0.914) - 0.5) * 2.0);\n"
    "        c *= 1.0 - 0.10 * seam;\n"
    "    }\n"
    "    return c;\n"
    "}\n";

static const char* s_ctlBuildingFragMain =
    "{\n"
    "    float kind = texCoord0.w;\n"
    "    float style = texCoord0.z;\n"
    "    float seed = texCoord1.w;\n"
    "    if (kind > 0.5 && kind < 1.5)\n"
    "    {\n"
    "        diffuse.rgb = ctlBRoof(texCoord0.xy, style, diffuse.rgb, seed);\n"
    "    }\n"
    "    else if (kind > 0.5 && kind < 3.5)\n"
    "    {\n"
    "        diffuse.rgb *= 0.80 + 0.25 * ctlFbm(texCoord0.xy * 0.6 + seed);\n"
    "    }\n"
    "    else if (kind > 3.5)\n"
    "    {\n"
    "        // Facade detail: keep the authored colour\n"
    "    }\n"
    "    else\n"
    "    {\n"
    "        float winW = texCoord1.x, floorH = texCoord1.y, wallLen = texCoord1.z;\n"
    "        float bayN = max(1.0, floor((wallLen - 0.44) / winW));\n"
    "        float sideM = (wallLen - bayN * winW) * 0.5;\n"
    "        vec2 cell = vec2((texCoord0.x - sideM) / winW, texCoord0.y / floorH);\n"
    "        float inBay = step(0.0, cell.x) * step(cell.x, bayN);\n"
    "        float mask = ctlBWin(fract(cell), style, seed) * inBay;\n"
    "        vec2 id = vec2(floor(cell.x), floor(cell.y)) + seed;\n"
    "        float occ = step(0.62, ctlHash12(id * 1.7 + 9.3));\n"
    "        float blind = step(0.55, ctlHash12(id * 2.3 + 4.1));\n"
    "        vec3 glass = mix(vec3(0.055, 0.070, 0.082), vec3(0.16, 0.18, 0.20), occ);\n"
    "        glass = mix(glass, vec3(0.34, 0.33, 0.30), blind * 0.70);\n"
    "        float aa = min(fwidth(cell.x), fwidth(cell.y));\n"
    "        float fade = 1.0 - smoothstep(0.18, 0.45, aa);\n"
    "        mask *= fade;\n"
    "        diffuse.rgb = mix(diffuse.rgb, glass, mask * 0.88);\n"
    "    }\n"
    "}\n";

Ctl1ShaderManager* Ctl1ShaderManager::instance()
{
    static osg::ref_ptr<Ctl1ShaderManager> s_instance = new Ctl1ShaderManager;
    return s_instance.get();
}

void Ctl1ShaderManager::setBaseGbufferProgram(osg::Program* program)
{
    if (_base.get() == program) return;
    _base = program;
    _programs.clear();  // clones from the old base may carry stale shader sources
}

osg::Program* Ctl1ShaderManager::getOrCreateProgram(unsigned int detailMask)
{
    if (!_base.valid()) return NULL;

    unsigned int key = _smokeTest ? (detailMask | 0x80000000u) : detailMask;
    std::map<unsigned int, osg::ref_ptr<osg::Program> >::iterator itr = _programs.find(key);
    if (itr != _programs.end()) return itr->second.get();

    osg::ref_ptr<osg::Object> cloned = _base->clone(osg::CopyOp::DEEP_COPY_ALL);
    ScriptableProgram* sp = dynamic_cast<ScriptableProgram*>(cloned.get());
    if (!sp)
    {
        OSG_WARN << "[Ctl1Shader] Base GBuffer program is not a ScriptableProgram, "
                   "custom ground materials disabled" << std::endl;
        return NULL;
    }
    osg::ref_ptr<ScriptableProgram> prog = sp;
    prog->setName(_smokeTest ? "Ctl1SmokeGBuffer" : "Ctl1GroundGBuffer");

    if (detailMask & DETAIL_FAR_MASK)
    {
        prog->setName("Ctl1FarMaskedGBuffer");
        prog->addDefinitions(osg::Shader::VERTEX, s_ctlVertDefs);
        prog->addSegment(osg::Shader::VERTEX, 0, s_ctlVertMain);
        prog->addDefinitions(osg::Shader::FRAGMENT, s_ctlFarMaskFragDefs);
        prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlFarMaskFragMain);
        _programs[key] = prog.get();
        return prog.get();
    }

    if (_smokeTest)
    {
        prog->addSegment(osg::Shader::FRAGMENT, 1, "diffuse.rgb = vec3(1.0, 0.0, 0.0);");
    }
    else
    {
        // Shared by ground and building: ctlHash12/ctlNoise/ctlFbm/ctlRidge.
        // Without this the building program fails to compile (C1503 undefined
        // variable ctlFbm at ctlBRoof/fragMain), falls back to an invalid
        // program and renders every roof solid black.
        prog->addDefinitions(osg::Shader::FRAGMENT, s_ctlNoiseDefs);
        if (detailMask & DETAIL_BUILDING)
        {
            // Building geometry carries all parameters in its texCoord0/1
            // attributes, so no worldPos/eyePos varying is needed here.
            prog->addDefinitions(osg::Shader::FRAGMENT, s_ctlBuildingDefs);
            prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlBuildingFragMain);
            prog->setName("Ctl1BuildingGBuffer");
        }
        else if (detailMask != DETAIL_NONE)
        {
            prog->addDefinitions(osg::Shader::VERTEX, s_ctlVertDefs);
            prog->addDefinitions(osg::Shader::FRAGMENT, s_ctlFragDefs);
            prog->addSegment(osg::Shader::VERTEX, 0, s_ctlVertMain);
            prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlGroundNormalNeutral);
            if (detailMask & DETAIL_ALL)
                prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlFragMain);
            if (detailMask & DETAIL_AO)
                prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlAoFragMain);
            if (detailMask & DETAIL_SIDEWALK)
                prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlSidewalkFragMain);
            if (detailMask & DETAIL_GROUND_PATCH)
                prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlGroundPatchFragMain);
            if (detailMask & DETAIL_ASPHALT_RECIPE)
                prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlAsphaltRecipeFragMain);
            if (detailMask & DETAIL_PUDDLE)
                prog->addSegment(osg::Shader::FRAGMENT, 0, s_ctlPuddleFragMain);
        }
    }

    _programs[key] = prog.get();
    return prog.get();
}

// The retrofit visitor walks every drawable in a geode. Only these names are
// baked ground geometry with a colour-alpha channel prepared by Ctl1Tile;
// attaching the ground variant to furniture/far city/water breaks their MRT
// outputs (bright green fragments in the deferred buffers).
static bool isCtl1GroundName(const std::string& name)
{
    static const char* s_names[] =
    {
        "terrain", "asphalt", "sidewalk", "curb", "paintW", "paintY", "paintG",
        "grass", "grassU", "path", "brick", "gutter", "busred", "warn", "warnIron",
        "plaza", "gravel", "apron", "rsteel", "rbal", "rtop", "rtopA", "rwall", NULL
    };
    for (int i = 0; s_names[i] != NULL; ++i)
        if (name == s_names[i]) return true;
    return false;
}

void osgVerse::applyCtl1GroundShader(osg::StateSet* ss, const std::string& styleName)
{
    if (!ss || !isCtl1GroundName(styleName)) return;
    Ctl1ShaderManager* manager = Ctl1ShaderManager::instance();
    if (!manager->isReady()) return;

    unsigned int mask = Ctl1ShaderManager::DETAIL_NONE;
    if (manager->isSmokeTest())
        mask = Ctl1ShaderManager::DETAIL_ALL;
    else
    {
        if (styleName == "asphalt")
        {
            mask |= Ctl1ShaderManager::DETAIL_ALL;
            if (manager->isAsphaltRecipeEnabled())
                mask |= Ctl1ShaderManager::DETAIL_ASPHALT_RECIPE;
        }
        // Plaza paving uses the same poured-slab family as sidewalk in CTL1;
        // including it makes the joints visible at intersections and open squares.
        if ((styleName == "sidewalk" || styleName == "plaza") && manager->isSidewalkDetail())
            mask |= Ctl1ShaderManager::DETAIL_SIDEWALK;
        if ((styleName == "grass" || styleName == "grassU" || styleName == "path") &&
            manager->isGroundPatchesEnabled())
            mask |= Ctl1ShaderManager::DETAIL_GROUND_PATCH;
        if (manager->isPuddlesEnabled() &&
            (styleName == "asphalt" || styleName == "terrain" ||
             styleName == "path" || styleName == "plaza"))
            mask |= Ctl1ShaderManager::DETAIL_PUDDLE;
        if (manager->isGroundAOEnabled()) mask |= Ctl1ShaderManager::DETAIL_AO;
    }

    if (mask == Ctl1ShaderManager::DETAIL_NONE) return;
    osg::Program* program = manager->getOrCreateProgram(mask);
    if (program)
    {
        ss->setAttribute(program, osg::StateAttribute::ON);
        // The smoke-test clone only injects a constant red fragment; it has no
        // CTL1 definitions, so publishing material uniforms there is wasted.
        if (!manager->isSmokeTest())
        {
            // Asphalt roughness alpha holds the height field that
            // ctlParallaxOcclusion() marches and ctlHeightGrad() derives bump from.
            ss->addUniform(new osg::Uniform("ctlPomScale", manager->getPomScale()));
            ss->addUniform(new osg::Uniform("ctlBumpScale", manager->getBumpScale()));
            ss->addUniform(new osg::Uniform("ctlPomNormalEnabled",
                manager->isPomNormalEnabled() ? 1.0f : 0.0f));
            ss->addUniform(new osg::Uniform("ctlPuddleStrength", manager->getPuddleStrength()));
        }
    }
}

void osgVerse::applyCtl1BuildingShader(osg::StateSet* ss)
{
    if (!ss) return;
    Ctl1ShaderManager* manager = Ctl1ShaderManager::instance();
    if (!manager->isReady() || manager->isSmokeTest()) return;
    osg::Program* program = manager->getOrCreateProgram(Ctl1ShaderManager::DETAIL_BUILDING);
    if (program) ss->setAttribute(program, osg::StateAttribute::ON);
}

void osgVerse::applyCtl1FarMaskShader(osg::StateSet* ss)
{
    if (!ss) return;
    Ctl1ShaderManager* manager = Ctl1ShaderManager::instance();
    if (!manager->isReady() || !manager->getNearMaskTexture()) return;
    osg::Program* program = manager->getOrCreateProgram(Ctl1ShaderManager::DETAIL_FAR_MASK);
    if (!program) return;
    ss->setAttribute(program, osg::StateAttribute::ON);
    ss->setTextureAttributeAndModes(9,
        static_cast<osg::StateAttribute*>(manager->getNearMaskTexture()), osg::StateAttribute::ON);
    ss->addUniform(new osg::Uniform("ctlFarNearMask", 9));
}

namespace osgVerse
{
    struct Ctl1ShaderRetrofitVisitor : public osg::NodeVisitor
    {
        Ctl1ShaderRetrofitVisitor() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}
        virtual void apply(osg::Geode& geode)
        {
            // Every programmatic Valdrada layer (water, bridges, elevated
            // railway, landmarks, park props, ...) owns its material. Matching
            // the namespace prefix keeps this list in sync with new layers.
            if (geode.getName().rfind("valdrada_", 0) == 0) return;
            for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
            {
                osg::Drawable* d = geode.getDrawable(i);
                if (!d) continue;
                if (d->getName() == "buildings")
                    applyCtl1BuildingShader(d->getOrCreateStateSet());
                else
                    applyCtl1GroundShader(d->getOrCreateStateSet(), d->getName());
            }
            traverse(geode);
        }
    };
}

void osgVerse::retrofitCtl1GroundShaders(osg::Node* root)
{
    if (!root || !Ctl1ShaderManager::instance()->isReady()) return;
    Ctl1ShaderRetrofitVisitor visitor;
    root->accept(visitor);
}
