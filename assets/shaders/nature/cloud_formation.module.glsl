// Seeded volumetric cloud formation ray-marching, adapted from the cloud-lab
// experiment. A per-seed ellipsoid recipe is baked on the CPU into a coarse distance
// scaffold, an eroded density field (RG8) and a lighting cache (RGBA8); this module
// resolves advected domain warping, boundary erosion, multiple scattering and sun shafts.
// Coordinates inside the module are cloud-lab kilometres (x right, y up, z forward); the
// caller converts from the osgVerse world (Z up) with an axis swap.

#ifndef CLOUD_FORMATION_MODULE
#define CLOUD_FORMATION_MODULE

#if defined(VERSE_GLES3)
precision highp sampler3D;
#endif

uniform sampler2D CloudSceneDepth;
uniform sampler3D CloudCellsVolume, CloudFormVolume, CloudFieldVolume, CloudLightVolume;
uniform mat4 CameraToWorld, ScreenToCamera;
uniform vec3 WorldCameraPos, WorldSunDir, SunColor, CloudAmbient, CloudFadeColor;
uniform vec3 CloudFormSpan, CloudFormOrigin, CloudFormOffset, CloudFormOriginWorld, CloudFlow;
uniform float CloudExtinction, CloudAlbedo, CloudErosion, CloudScattering, CloudHaze, CloudRays,
              CloudFormScale, CloudTime, CloudFadeStart, CloudFadeEnd, CloudMaxDistance;
uniform int CloudUseDepth, CloudFormTiling, CloudFormQuality;
uniform float CloudKind;

#if defined(VERSE_GLES3) || (__VERSION__ >= 130)
#define CL_TEX3D(t, u) texture(t, u)
#define CL_TEX3DLOD(t, u, l) textureLod(t, u, l)
#else
#define CL_TEX3D(t, u) texture3D(t, u)
#define CL_TEX3DLOD(t, u, l) texture3D(t, u)
#endif

const vec3 CL_UP = vec3(0.0, 1.0, 0.0);

bool clBlanket() { return CloudKind == 5 || CloudKind == 7; }

float clStrength()
{
    if (CloudKind == 3) return 0.132;
    if (CloudKind == 2) return 0.55;
    if (CloudKind == 4) return 0.305;
    return 1.0;
}

float clSat(float v) { return clamp(v, 0.0, 1.0); }

vec4 clNoise3(vec3 p) { return CL_TEX3DLOD(CloudCellsVolume, p + CloudFormOffset, 0.0); }
vec3 clCoord(vec3 p) { return (p - CloudFormOrigin) / CloudFormSpan + 0.5; }
vec3 clWorld(vec3 uv) { return (uv - 0.5) * CloudFormSpan + CloudFormOrigin; }
float clMask(float d) { return smoothstep(-0.018, 0.181, d); }
float clCell(vec4 a) { return dot(a.gba, vec3(0.64, 0.265, 0.095)) - 0.485; }

float clMirror(float x, float halfSpan)
{
    float period = 2.0 * halfSpan;
    float q = (x + halfSpan) / period;
    float f = floor(q);
    float t = q - f;
    float s = mod(f, 2.0) < 0.5 ? t : 1.0 - t;
    return (s * 2.0 - 1.0) * halfSpan;
}

// World (Z up) <-> formation (Y up) conversions
vec3 clWorldToLocal(vec3 w)
{
    vec3 d = (w - CloudFormOriginWorld) / max(CloudFormScale, 1.0);
    return vec3(d.x, d.z, d.y);
}

vec3 clLocalToWorld(vec3 p)
{
    return CloudFormOriginWorld + CloudFormScale * vec3(p.x, p.z, p.y);
}

vec3 clWorldDirToLocal(vec3 d) { return vec3(d.x, d.z, d.y); }

vec3 clTile(vec3 p)
{
    if (CloudFormTiling > 1 && !clBlanket())
    {
        p.x = clMirror(p.x, CloudFormSpan.x * 0.5);
        p.z = clMirror(p.z, CloudFormSpan.z * 0.5);
    }
    return p;
}

vec3 clRayDirection(vec2 uv)
{
    vec4 clip = vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    vec4 view = ScreenToCamera * clip;
    view.xyz /= max(view.w, 1e-6);
    return normalize((CameraToWorld * vec4(view.xyz, 0.0)).xyz);
}

float clSceneDistance(vec2 uv, vec3 originWorld, vec3 dirWorld)
{
    if (CloudUseDepth <= 0)
    {
        if (dirWorld.z < -1e-5 && originWorld.z > 0.0)
            return -originWorld.z / dirWorld.z;
        return 1.0e12;
    }
    float depth = VERSE_TEX2D(CloudSceneDepth, uv).r;
    if (depth >= 0.99999) return 1.0e12;
    vec4 clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 view = ScreenToCamera * clip;
    view.xyz /= max(view.w, 1e-6);
    vec3 world = (CameraToWorld * vec4(view.xyz, 1.0)).xyz;
    return max(0.0, length(world - originWorld));
}

vec3 clAdvect(vec3 p)
{
    float h = clCoord(p).y;
    float t = CloudTime * 0.018;
    vec3 q = p;
    float drift = clBlanket() ? t * 1.6 : sin(t) * 0.84;
    q.x -= CloudFlow.x * drift * (0.1 + h * h);
    float spin = CloudFlow.z * (CloudKind == 6 ? 0.74 : 0.23) * sin(t * 0.86) * (0.4 + 0.7 * h);
    if (CloudKind == 6) spin += 0.074 * sin(0.007 * CloudTime + p.y * 0.25);
    float cs = cos(spin), sn = sin(spin);
    q.xz = mat2(cs, -sn, sn, cs) * q.xz;
    vec4 w = clNoise3(q * 0.126 + CloudTime * vec3(-0.0011, -0.00053, 0.00034));
    float billow = sin(t * 1.27 + 0.54 * q.x + 0.75 * q.z) - sin(0.54 * q.x + 0.75 * q.z);
    float layer = CloudKind == 3 ? 0.33 : (CloudKind == 4 ? -0.52 : 1.0);
    q.y -= layer * CloudFlow.y * (0.22 * sin(t * 1.67) * (0.5 + w.r) + 0.142 * billow)
           * smoothstep(0.05, 0.52, h);
    q += clStrength() * (0.174 + 0.21 * CloudFlow.z * sin(0.68 * t)) * (w.rgb - 0.5);
    q.x += 0.09 * sin(0.017 * CloudTime + 0.8 * p.y);
    if (clBlanket()) q.y += 0.34 * sin(q.x * 0.43 + q.z * 0.13 + CloudTime * 0.002);
    vec3 edge = abs(clCoord(p) - 0.5);
    float wall = clBlanket() ? edge.y : max(max(edge.x, edge.y), edge.z);
    return mix(q, p, smoothstep(0.396, 0.499, wall));
}

float clBoundary(vec3 p, float d, bool fine)
{
    vec3 scroll = CloudTime * vec3(-0.0031, -0.0018, 0.00048);
    if (CloudKind == 2)
    {
        p.y -= 0.24 * sin(0.75 * p.x + 0.48 * p.z + CloudFormOffset.z * 4.0)
               + 0.13 * p.x - 0.019 * p.x * p.x;
        p *= vec3(0.082, 1.73, 0.62);
    }
    vec4 a = clNoise3(p * 1.48 + scroll);
    vec4 b = clNoise3(p * 3.84 + 0.047 * (a.brg - 0.5) + scroll * 1.72);
    float ripple = 0.207 * clCell(a) + 0.101 * (a.r - 0.5) + 0.096 * clCell(b);
    if (fine)
    {
        vec4 c = clNoise3(p * 9.5 + 0.052 * (b.rab - 0.5) + scroll * 2.96);
        ripple += 0.052 * clCell(c) + 0.029 * (c.r - 0.5);
    }
    return d + CloudErosion * ripple * clStrength();
}

float clForwardPhase(float mu, float g)
{
    float d = 1.0 + g * g - 2.0 * g * mu;
    return (1.0 - g * g) / (d * sqrt(d));
}

vec3 clScatter(vec3 p, float mu, float k, float phase)
{
    vec3 uv = clCoord(p);
    vec3 sun = vec3(WorldSunDir.x, WorldSunDir.z, WorldSunDir.y);
    vec3 dir = sun / CloudFormSpan;
    vec3 nearP = p + 0.035 * sun;
    float d = CL_TEX3DLOD(CloudFieldVolume, clCoord(nearP), 0.0).r - 0.5;
    if (CloudFormQuality > 0 && abs(d) < 0.28) d = clBoundary(nearP, d, false);
    float k1 = clMask(d);
    float k2 = CL_TEX3DLOD(CloudFieldVolume, uv + 0.128 * dir, 0.0).g;
    vec4 cache = CL_TEX3DLOD(CloudLightVolume, uv + 0.205 * dir, 0.0);
    float tau = (0.014 * k + 0.063 * k1 + 0.128 * k2) * CloudExtinction
              + (1.0 / max(0.022, cache.r) - 1.0) / 0.24;
    float h = clSat((p.y + 0.22) / max(CloudFormOrigin.y * 2.2, 0.001));
    vec4 aperture = CL_TEX3DLOD(CloudLightVolume, uv, 0.0);
    float openSky = aperture.g;
    float beam = phase * exp(-tau);
    float multiple = (0.406 + 0.103 * mu) * exp(-0.32 * tau)
                   + (0.221 + 0.02 * mu) * exp(-0.094 * tau) + 0.068 * exp(-0.034 * tau);
    vec4 local = CL_TEX3DLOD(CloudLightVolume, uv, 2.0);
    vec4 wide = CL_TEX3DLOD(CloudLightVolume, uv + CL_UP * 0.042, 3.6);
    float indirect = local.b * 0.31 + wide.b * 0.52;
    vec3 direct = SunColor;
    vec3 sky = CloudAmbient;
    vec3 bounce = CloudAmbient * vec3(0.42, 0.33, 0.29);
    vec3 fill = sky * (0.038 + 0.095 * h + (0.16 + 0.34 * h) * openSky)
              + bounce * (0.245 + 0.19 * (1.0 - h));
    float baseLight = CloudKind == 4 ? 1.06 : (CloudKind == 6 ? 0.73 : 0.24);
    fill += aperture.a * baseLight * (bounce * 0.76 + direct * 0.041 + sky * 0.092);
    vec3 reflected = direct * (multiple + indirect) + fill;
    float back = smoothstep(0.03, 0.91, -mu);
    float relief = mix(0.42, 1.0, openSky);
    float shoulder = mix(1.0, 0.49 * relief + 0.06, back);
    return (direct * beam + CloudScattering * reflected) * shoulder;
}

// Box intersection in formation km coordinates (cloud-lab intersect())
vec2 clIntersectBox(vec3 p, vec3 rd)
{
    vec3 r = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), rd)) / max(abs(rd), vec3(1e-6));
    vec3 box = CloudFormSpan;
    if (clBlanket()) box.xz = vec2(140.0);
    vec3 a = (CloudFormOrigin - 0.5 * box - p) * r;
    vec3 b = (CloudFormOrigin + 0.5 * box - p) * r;
    vec3 lo = min(a, b), hi = max(a, b);
    return vec2(max(0.0, max(lo.x, max(lo.y, lo.z))), min(hi.x, min(hi.y, hi.z)));
}

// Bounds of the march. Tiled formations repeat horizontally, so only the altitude slab
// and the distance limit bound the ray; a single formation uses the box intersection.
vec2 clBounds(vec3 eye, vec3 rd, float limit)
{
    if (CloudFormTiling > 1 && !clBlanket())
    {
        float y0 = CloudFormOrigin.y - CloudFormSpan.y * 0.5;
        float y1 = CloudFormOrigin.y + CloudFormSpan.y * 0.5;
        if (abs(rd.y) < 1e-5)
        {
            if (eye.y < y0 || eye.y > y1) return vec2(1.0, 0.0);
            return vec2(0.0, limit);
        }
        float ta = (y0 - eye.y) / rd.y, tb = (y1 - eye.y) / rd.y;
        return vec2(max(min(ta, tb), 0.0), min(max(ta, tb), limit));
    }
    vec2 b = clIntersectBox(eye, rd);
    b.y = min(b.y, limit);
    return b;
}

vec3 clIntegrate(vec3 eye, vec3 rd, float mu, float jitter, float tSceneKm,
                 out float transmittance, out float startDistance, out vec3 frontLocal)
{
    float limit = max(length(CloudFormOrigin - eye) + 0.54 * length(CloudFormSpan), 1.0);
    if (clBlanket()) limit = 42.0;
    if (CloudFormTiling > 1 && !clBlanket())
        limit = min(limit, max(CloudMaxDistance / max(CloudFormScale, 1.0), 1.0));

    vec2 bounds = clBounds(eye, rd, limit);
    bounds.y = min(bounds.y, tSceneKm);
    transmittance = 1.0;
    startDistance = 0.0;
    frontLocal = eye;
    if (bounds.y <= bounds.x) return vec3(0.0);

    startDistance = bounds.x * CloudFormScale;
    frontLocal = eye + rd * (bounds.x + (bounds.y - bounds.x) * 0.5);

    vec3 sun = vec3(WorldSunDir.x, WorldSunDir.z, WorldSunDir.y);
    float phase = 0.22 + 0.335 * clForwardPhase(mu, 0.64)
                + 0.043 * clForwardPhase(mu, 0.89) + 0.13 * clForwardPhase(mu, -0.28);
    float T = 1.0;
    vec3 sum = vec3(0.0);
    float t = bounds.x;
    float stepSize = CloudFormQuality == 2 ? 0.023 : (CloudFormQuality == 1 ? 0.045 : 0.062);
    float first = 0.0;
    int maxSteps = CloudFormQuality == 2 ? 1024 : (CloudFormQuality == 1 ? 512 : 256);

    for (int i = 0; i < 1024; ++i)
    {
        if (i >= maxSteps || t >= bounds.y || T < 0.004) break;
        float ds = stepSize * (0.55 + 0.45 * smoothstep(0.0, 0.72, t) + 0.04 * t);
        if (clBlanket()) ds += max(0.0, t - 6.0) * 0.019;
        vec3 p = clAdvect(clTile(eye + (t + jitter * ds) * rd));
        float d = CL_TEX3DLOD(CloudFieldVolume, clCoord(p), 0.0).r - 0.5;
        float skirt = 0.15 * clStrength() * min(1.48, CloudErosion * 0.74);
        if (d < -skirt - 0.016) { t += ds; continue; }
        if (d < 0.39) d = clBoundary(p, d, CloudFormQuality > 0);
        float k = clMask(d);
        if (k > 0.0002)
        {
            vec3 light = clScatter(p, mu, k, phase);
            float localK = k;
            if (t < 1.4)
            {
                vec4 eddy = clNoise3(p * 0.93 - CloudTime * 0.001);
                float wet = smoothstep(0.12, 0.84, 0.62 * eddy.r + 0.38 * eddy.b);
                float nearFade = smoothstep(0.16, 1.4, t);
                localK *= mix(0.024 + 0.14 * wet, 1.0, nearFade);
                light *= mix(0.54 + wet * 0.87, 1.0, nearFade);
            }
            float w = T * (1.0 - exp(-localK * CloudExtinction * ds));
            first += w * t;
            sum += w * light;
            T -= w;
        }
        t += ds;
    }
    T *= smoothstep(0.004, 0.008, T);
    transmittance = T;

    float travel = first + T * limit;
    float fog = 1.0 - exp(-0.0062 * CloudHaze * travel);
    if (clBlanket()) fog = 1.0 - (1.0 - fog) * (1.0 - smoothstep(7.0, 38.0, travel));
    vec3 air = CloudFadeColor;
    vec3 rad = mix(sum, air * (1.0 - T), fog);

    // Sample the actual sun visibility along the camera ray in unoccupied air
    float len = min(23.0, travel);
    if (len > 0.0 && CloudRays > 0.0)
    {
        float occluded = 0.0;
        int n = CloudFormQuality == 2 ? 28 : (CloudFormQuality == 1 ? 16 : 13);
        for (int i = 0; i < 28; ++i)
        {
            if (i >= n) break;
            vec3 q = eye + len * ((float(i) + jitter) / float(n)) * rd;
            vec2 interval = clIntersectBox(q, sun);
            if (interval.x >= interval.y) continue;
            vec3 uv = clCoord(clAdvect(clTile(q + sun * interval.x)));
            float visibility = CL_TEX3DLOD(CloudLightVolume, uv, 0.0).r;
            occluded += (1.0 - visibility * visibility) * exp(-0.093 * interval.x);
        }
        float pathLen = occluded * len / float(n);
        float strength = CloudRays * CloudHaze * pathLen;
        float forward = pow(max(0.0, mu), 8.0);
        float att = exp(-min(1.37, strength * (0.079 + forward * 0.103) * (0.66 + 0.34 * T)));
        rad *= att;
        rad += SunColor * CloudRays * CloudHaze * (0.0003 + 0.0056 * forward)
               * max(0.0, len - pathLen) * exp(-0.086 * pathLen);
        T *= mix(1.0, att, 0.5);
        transmittance = T;
    }
    return rad;
}

void cloudFormationRaymarch(vec2 uv, out vec3 scattered, out float transmittance,
                            out float startDistance, out vec3 frontWorld)
{
    vec3 dirWorld = clRayDirection(uv);
    vec3 eye = clWorldToLocal(WorldCameraPos);
    vec3 rd = clWorldDirToLocal(dirWorld);
    float mu = clamp(dot(WorldSunDir, dirWorld), -1.0, 1.0);
    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));

    float sceneDistance = clSceneDistance(uv, WorldCameraPos, dirWorld);
    float tSceneKm = sceneDistance / max(CloudFormScale, 1.0);
    vec3 frontLocal;
    scattered = clIntegrate(eye, rd, mu, jitter, tSceneKm,
                            transmittance, startDistance, frontLocal);
    frontWorld = clLocalToWorld(frontLocal);
}

#endif
