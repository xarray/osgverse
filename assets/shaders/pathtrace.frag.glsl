// osgVerse GPU path tracer: the tracing kernel of PipelinePathTracing.
// Data layout (uploaded by PipelinePathTracing.cpp as RGBA32F texture buffers):
//   PTNodeTex: 2 texels per BVH node: (bmin.xyz, leftChild|firstTriIdx), (bmax.xyz, code)
//              code = numprims + 1 (> 0) -> leaf; code = -(rightChild + 1) (< 0) -> internal
//   PTTriTex:  3 texels per triangle: (v0.xyz, materialIndex), (e1.xyz, _), (e2.xyz, _)
//   PTNormTex: 3 texels per triangle: (n0.xyz, _), (n1.xyz, _), (n2.xyz, _)
//   PTUVTex:   3 texels per triangle: (uv0.xy, _, _), (uv1.xy, _, _), (uv2.xy, _, _)
//   PTMatTex:  3 texels per material: (albedo.rgb, roughness), (radiance.rgb, metallic),
//              (atlasOffset.xy, atlasScale.xy) - scale.x == 0 means no diffuse texture
//              radiance is the full emissive radiance (rgb * intensity, zero for non-lights)
//   PTLightTex: 1 texel per emissive triangle: (triIdx, area, cumulativeArea, materialIndex)
// The accumulation chains two stages: this pass adds one sample to the previous one of
// the other stage, so the display pass divides by PTSampleCount (2 samples per frame).
// Diffuse bounces use next-event estimation (sun + emissive triangle list), so emission
// is added on a hit only when the previous bounce was specular or the camera ray itself.

uniform samplerBuffer PTNodeTex;
uniform samplerBuffer PTTriTex;
uniform samplerBuffer PTNormTex;
uniform samplerBuffer PTUVTex;
uniform samplerBuffer PTMatTex;
uniform samplerBuffer PTLightTex;
uniform sampler2D PTAccum;
uniform sampler2D PTTexAtlas;   // all diffuse textures packed by the CPU extractor

uniform vec3 PTCamPos;
uniform mat3 PTCamBasis;      // columns: right, up, forward (unit vectors)
uniform float PTTanHalfFov;
uniform float PTAspect;
uniform int PTFrameCount;
uniform int PTMaxBounces;
uniform vec3 PTSkyColor;
uniform vec3 PTSunDir;        // normalized, pointing from the scene to the sun
uniform vec3 PTSunRadiance;
uniform int PTNumLights;
uniform float PTLightTotalArea;

VERSE_FS_IN vec4 texCoord0;
VERSE_FS_OUT vec4 fragData;

const float PT_INF = 1.0e30;
const float PT_EPSILON = 1.0e-4;
const float PT_INV_PI = 0.3183099;

// ---------------------------------------------------------------- RNG (PCG hash)
uint ptHashSeed;
uint pcgHash(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand1() { return float(pcgHash(ptHashSeed)) * (1.0 / 4294967296.0); }
vec2 rand2() { return vec2(rand1(), rand1()); }

vec3 cosineSampleHemisphere(const vec3 n)
{
    vec2 r = rand2();
    float phi = 6.2831853 * r.x;
    float sinTheta = sqrt(r.y), cosTheta = sqrt(1.0 - r.y);
    vec3 t = (abs(n.z) < 0.999) ? normalize(cross(vec3(0.0, 0.0, 1.0), n)) : vec3(1.0, 0.0, 0.0);
    vec3 b = cross(n, t);
    return normalize(t * (sinTheta * cos(phi)) + b * (sinTheta * sin(phi)) + n * cosTheta);
}

vec3 ggxSampleHalfVector(const vec3 n, float roughness)
{
    float a = roughness * roughness;
    vec2 r = rand2();
    float phi = 6.2831853 * r.x;
    float cosTheta = sqrt((1.0 - r.y) / (1.0 + (a * a - 1.0) * r.y));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    vec3 t = (abs(n.z) < 0.999) ? normalize(cross(vec3(0.0, 0.0, 1.0), n)) : vec3(1.0, 0.0, 0.0);
    vec3 b = cross(n, t);
    return normalize(t * (sinTheta * cos(phi)) + b * (sinTheta * sin(phi)) + n * cosTheta);
}

// ---------------------------------------------------------------- ray/BVH
struct PathRay { vec3 origin; vec3 dir; };
struct PathHit { float t; vec3 normal; vec3 pos; vec2 uv; int matIdx; };

bool intersectAABB(const vec3 bmin, const vec3 bmax, const vec3 ro, const vec3 rinv, out float t0)
{
    vec3 t1 = (bmin - ro) * rinv;
    vec3 t2 = (bmax - ro) * rinv;
    vec3 tsm = min(t1, t2), tbg = max(t1, t2);
    float tmin = max(max(tsm.x, tsm.y), tsm.z);
    float tmax = min(min(tbg.x, tbg.y), tbg.z);
    t0 = tmin;
    return tmax >= max(tmin, 0.0);
}

bool intersectTriangle(const PathRay r, const vec3 v0, const vec3 e1, const vec3 e2,
                       out float t, out float bu, out float bv)
{
    vec3 pvec = cross(r.dir, e2);
    float det = dot(e1, pvec);
    if (abs(det) < 1.0e-9) return false;
    float invDet = 1.0 / det;
    vec3 tvec = r.origin - v0;
    float u = dot(tvec, pvec) * invDet;
    if (u < 0.0 || u > 1.0) return false;
    vec3 qvec = cross(tvec, e1);
    float v = dot(r.dir, qvec) * invDet;
    if (v < 0.0 || u + v > 1.0) return false;
    t = dot(e2, qvec) * invDet;
    bu = u; bv = v;
    return t > PT_EPSILON;
}

vec3 triangleNormalGeometric(const vec3 e1, const vec3 e2) { return normalize(cross(e1, e2)); }

bool traceScene(const PathRay r, out PathHit hit)
{
    hit.t = PT_INF; hit.matIdx = -1; hit.normal = vec3(0.0); hit.pos = vec3(0.0); hit.uv = vec2(0.0);
    vec3 rinv = 1.0 / r.dir;
    int stack[64]; int sp = 0;   // SBVH of a 100k-triangle scene needs > 24 entries
    stack[sp++] = 0;
    bool found = false;
    while (sp > 0)
    {
        int ni = stack[--sp];
        vec4 n0 = texelFetch(PTNodeTex, ni * 2 + 0);
        vec4 n1 = texelFetch(PTNodeTex, ni * 2 + 1);
        float tBox;
        if (!intersectAABB(n0.xyz, n1.xyz, r.origin, rinv, tBox)) continue;
        if (tBox > hit.t) continue;
        int code = int(n1.w);
        if (code > 0)
        {   // leaf: n0.w = first triangle of this leaf, code = numprims + 1
            int first = int(n0.w);
            for (int i = 0; i < code - 1; ++i)
            {
                int ti = first + i;
                vec4 a = texelFetch(PTTriTex, ti * 3 + 0);
                vec4 b = texelFetch(PTTriTex, ti * 3 + 1);
                vec4 c = texelFetch(PTTriTex, ti * 3 + 2);
                float t, bu, bv;
                if (intersectTriangle(r, a.xyz, b.xyz, c.xyz, t, bu, bv) && t < hit.t)
                {
                    hit.t = t; hit.matIdx = int(a.w);
                    hit.pos = r.origin + r.dir * t;
                    vec4 ua = texelFetch(PTUVTex, ti * 3 + 0);
                    vec4 ub = texelFetch(PTUVTex, ti * 3 + 1);
                    vec4 uc = texelFetch(PTUVTex, ti * 3 + 2);
                    hit.uv = ua.xy * (1.0 - bu - bv) + ub.xy * bu + uc.xy * bv;
                    vec4 na = texelFetch(PTNormTex, ti * 3 + 0);
                    vec4 nb = texelFetch(PTNormTex, ti * 3 + 1);
                    vec4 nc = texelFetch(PTNormTex, ti * 3 + 2);
                    vec3 sn = normalize(na.xyz + nb.xyz + nc.xyz);
                    if (dot(sn, sn) < 0.5) sn = triangleNormalGeometric(b.xyz, c.xyz);
                    hit.normal = (dot(sn, r.dir) > 0.0) ? -sn : sn;
                    found = true;
                }
            }
        }
        else if (sp < 62) { stack[sp++] = int(n0.w); stack[sp++] = -code - 1; }
    }
    return found;
}

bool traceShadow(const PathRay r, float maxT)
{
    vec3 rinv = 1.0 / r.dir;
    int stack[64]; int sp = 0;
    stack[sp++] = 0;
    while (sp > 0)
    {
        int ni = stack[--sp];
        vec4 n0 = texelFetch(PTNodeTex, ni * 2 + 0);
        vec4 n1 = texelFetch(PTNodeTex, ni * 2 + 1);
        float tBox;
        if (!intersectAABB(n0.xyz, n1.xyz, r.origin, rinv, tBox)) continue;
        if (tBox > maxT) continue;
        int code = int(n1.w);
        if (code > 0)
        {
            int first = int(n0.w);
            for (int i = 0; i < code - 1; ++i)
            {
                int ti = first + i;
                vec4 a = texelFetch(PTTriTex, ti * 3 + 0);
                vec4 b = texelFetch(PTTriTex, ti * 3 + 1);
                vec4 c = texelFetch(PTTriTex, ti * 3 + 2);
                float t, bu, bv;
                if (intersectTriangle(r, a.xyz, b.xyz, c.xyz, t, bu, bv) && t < maxT) return true;
            }
        }
        else if (sp < 62) { stack[sp++] = int(n0.w); stack[sp++] = -code - 1; }
    }
    return false;
}

// ---------------------------------------------------------------- lighting
vec3 sampleSunNEE(const PathHit hit, const vec3 n)
{
    if (dot(PTSunRadiance, vec3(1.0)) <= 0.0) return vec3(0.0);
    if (dot(n, PTSunDir) <= 0.0) return vec3(0.0);
    PathRay sr; sr.origin = hit.pos + n * PT_EPSILON; sr.dir = PTSunDir;
    if (traceShadow(sr, PT_INF)) return vec3(0.0);
    return PTSunRadiance * dot(n, PTSunDir) * PT_INV_PI;
}

// Contribution of one uniformly-sampled emissive triangle, weighted by albedo/PI
vec3 sampleAreaLightsNEE(const PathHit hit, const vec3 n)
{
    if (PTNumLights <= 0 || PTLightTotalArea <= 0.0) return vec3(0.0);
    float xi = rand1() * PTLightTotalArea;
    int chosen = 0;
    for (int i = 0; i < PTNumLights; ++i)
    {
        vec4 l = texelFetch(PTLightTex, i);
        if (l.z >= xi) { chosen = i; break; }
    }
    vec4 li = texelFetch(PTLightTex, chosen);
    int triIdx = int(li.x); int lightMat = int(li.w);

    vec4 a = texelFetch(PTTriTex, triIdx * 3 + 0);
    vec4 b = texelFetch(PTTriTex, triIdx * 3 + 1);
    vec4 c = texelFetch(PTTriTex, triIdx * 3 + 2);
    vec2 r = rand2();
    float sq1 = sqrt(r.x);
    float u = 1.0 - sq1, v = r.y * sq1;
    vec3 p = a.xyz + b.xyz * u + c.xyz * v;
    vec3 ln = triangleNormalGeometric(b.xyz, c.xyz);

    vec3 toLight = p - hit.pos;
    float dist2 = dot(toLight, toLight);
    float dist = sqrt(dist2);
    toLight /= dist;
    float cosL = dot(-toLight, ln);
    float cosS = dot(n, toLight);
    if (cosL <= 0.0 || cosS <= 0.0) return vec3(0.0);

    PathRay sr; sr.origin = hit.pos + n * PT_EPSILON; sr.dir = toLight;
    if (traceShadow(sr, dist - 2.0 * PT_EPSILON)) return vec3(0.0);

    // pdf of triangle+point sampling = (A_tri/A_total) * (1/A_tri) = 1/A_total
    vec4 le = texelFetch(PTMatTex, lightMat * 3 + 1);
    return le.rgb * (cosL * cosS * PTLightTotalArea / max(dist2, 1.0e-6)) * PT_INV_PI;
}

// ---------------------------------------------------------------- path tracing
vec3 tracePath(const PathRay camRay)
{
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    bool prevSpecular = true;
    PathRay ray = camRay;

    for (int bounce = 0; bounce < 16; ++bounce)
    {
        if (bounce > PTMaxBounces) break;
        PathHit hit;
        if (!traceScene(ray, hit))
        {
            radiance += throughput * PTSkyColor;
            break;
        }

        vec4 m0 = texelFetch(PTMatTex, hit.matIdx * 3 + 0);
        vec4 m1 = texelFetch(PTMatTex, hit.matIdx * 3 + 1);
        vec4 mt = texelFetch(PTMatTex, hit.matIdx * 3 + 2);
        vec3 albedo = m0.rgb; float roughness = clamp(m0.w, 0.05, 1.0);
        vec3 emission = m1.rgb; float metallic = m1.w;
        if (mt.z > 0.0)
        {   // diffuse texture from the CPU-packed atlas; repeat wrap via fract()
            vec2 tuv = fract(hit.uv) * mt.zw + mt.xy;
            albedo = pow(texture(PTTexAtlas, tuv).rgb, vec3(2.2));
        }

        if (emission.r + emission.g + emission.b > 0.0)
        {
            if (prevSpecular) radiance += throughput * emission;
            break;  // NEE has already accounted diffuse paths reaching a light
        }

        if (metallic > 0.5)
        {   // GGX specular reflection: lights and sky reach metals via BSDF sampling
            vec3 h = ggxSampleHalfVector(hit.normal, roughness);
            vec3 refl = reflect(ray.dir, h);
            if (dot(refl, hit.normal) <= 0.0) refl = reflect(ray.dir, hit.normal);
            throughput *= albedo;
            ray.origin = hit.pos + hit.normal * PT_EPSILON;
            ray.dir = normalize(refl);
            prevSpecular = true;
        }
        else
        {   // Lambert diffuse with next-event estimation
            radiance += throughput * albedo * sampleSunNEE(hit, hit.normal);
            radiance += throughput * albedo * sampleAreaLightsNEE(hit, hit.normal);
            throughput *= albedo;
            ray.origin = hit.pos + hit.normal * PT_EPSILON;
            ray.dir = cosineSampleHemisphere(hit.normal);
            prevSpecular = false;
        }

        // Russian roulette after the third bounce
        if (bounce > 2)
        {
            float p = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.95);
            if (rand1() > p) break;
            throughput /= p;
        }
    }
    return radiance;
}

void main()
{
    vec2 uv = texCoord0.xy;
    vec3 dir = normalize(PTCamBasis * vec3((uv.x - 0.5) * PTTanHalfFov * PTAspect * 2.0,
                                           (uv.y - 0.5) * PTTanHalfFov * 2.0, 1.0));

    ptHashSeed = uint(gl_FragCoord.x) * 1973u + uint(gl_FragCoord.y) * 9277u
               + uint(max(PTFrameCount, 0)) * 26699u + 1u;

    vec3 sampleColor = tracePath(PathRay(PTCamPos, dir));

    vec3 accum = VERSE_TEX2D(PTAccum, texCoord0.xy).rgb;
    if (PTFrameCount <= 0) accum = sampleColor;
    else accum += sampleColor;
    fragData = vec4(accum, 1.0);
    VERSE_FS_FINAL(fragData);
}
