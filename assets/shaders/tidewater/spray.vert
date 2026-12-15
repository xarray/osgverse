#version 330

// Camera-facing sprite for one spray particle (Spray.js's sprite vertex path). The particle state
// lives in three RGBA32F textures written by spray.inc every frame; the quad is the same four
// corners for every instance, expanded here with gl_InstanceID.
//
// Clear water (drops, ligaments) is drawn as a motion-blurred streak along its velocity, kept at
// least ~1.3 px wide so a sub-pixel drop is a faint streak instead of a lost speck. Dense spray is
// a torn, streaked sheet; mist is a soft veil stretched along its drift.

uniform sampler2D sprayPos;    // xyz, age
uniform sampler2D sprayVel;    // xyz, radius
uniform sampler2D sprayInfo;   // kind, life, seed, water level
uniform float sprayTexW;
uniform float sprayPixelScale;   // world size of one pixel at 1 m (precomputed on the CPU)
uniform mat4 twProj;
uniform vec2 twResolution;
uniform mat4 osg_ModelViewProjectionMatrix;
uniform float sprayDebug;    // 1 = small sprites coloured by kind

in vec3 osg_Vertex;
out vec2 vUV;
out vec4 vCol;
out vec4 vMisc;     // kind, life fraction, seed, half-size
out vec3 vFwd;
out vec3 vWorld;

const float PI = 3.14159265359;

float sprayFresnel(float cosI, float eta)
{
    float c = clamp(cosI, 0.0, 1.0);
    float g2 = eta * eta - 1.0 + c * c;
    if (g2 < 0.0) return 1.0;
    float g = sqrt(g2);
    float a = (g - c) / (g + c);
    float b = (c * (g + c) - 1.0) / (c * (g - c) + 1.0);
    return 0.5 * a * a * (b * b + 1.0);
}
float sprayPhaseHG(float cosT, float g)
{
    float g2 = g * g;
    return ((1.0 - g2) / (4.0 * PI)) / pow(max(1.0 + g2 - cosT * 2.0 * g, 1e-4), 1.5);
}
float sprayByKind(float kind, float a, float b, float c, float d, float e)
{
    return (kind < 0.5) ? a : ((kind < 1.5) ? b : ((kind < 2.5) ? c : ((kind < 3.5) ? d : e)));
}

void main()
{
    int i = gl_InstanceID;
    int tw = int(sprayTexW);
    ivec2 q = ivec2(i % tw, i / tw);
    vec4 pa = texelFetch(sprayPos, q, 0);
    vec4 va = texelFetch(sprayVel, q, 0);
    vec4 ia = texelFetch(sprayInfo, q, 0);

    float age = pa.w;
    float life = ia.y;
    float kind = ia.x;
    // defensive: a stale/garbage slot must never become a screen-filling billboard
    bool isDrop = kind > -0.5 && kind < 0.5;
    bool isMist = kind > 0.5 && kind < 1.5;
    bool isLig = kind > 1.5 && kind < 2.5;
    bool isSpray = kind > 2.5 && kind < 3.5;
    bool water = isDrop || isLig;
    bool alive = (life > 0.001) && (age >= 0.0) && (age < life) && (isDrop || isMist || isLig || isSpray);

    vec3 p = pa.xyz;
    vec3 vel = va.xyz;
    float r0 = va.w;
    vec3 toCam = eyePos - p;
    float dist = max(length(toCam), 0.05);
    vec3 Vd = toCam / dist;
    alive = alive && dist < 500.0 && r0 > 0.0 && r0 < 3.0 && abs(p.x) < 4000.0 && abs(p.y) < 4000.0;

    // pixel footprint at this distance (drops are never smaller than ~1.3 px)
    float p11 = max(twProj[1][1], 1e-3);
    float pixel = dist * sprayPixelScale;
    if (sprayPixelScale <= 0.0) pixel = dist * 2.0 / (p11 * max(twResolution.y, 1.0));
    float tAge = age / max(life, 1e-3);
    float r = isDrop ? max(r0, pixel * 1.3) : r0;
    r = max(r, pixel * 0.9);

    // motion blur along the velocity projected on the view plane
    vec3 vPerp = vel - Vd * dot(vel, Vd);
    float speed = length(vPerp);
    float stretch = speed * sprayByKind(kind, 1.0 / 40.0, 0.0, 1.0 / 40.0, 1.0 / 30.0, 1.0 / 60.0);
    float elong = isLig ? r * 2.0 : 0.0;

    vec3 camRight = normalize(cross(vec3(0.0, 0.0, 1.0), Vd) + vec3(1e-5, 0.0, 0.0));
    vec3 camUp = cross(Vd, camRight);

    vec3 axisY, axisX;
    if (water && speed > 1e-3)
    {
        axisY = vPerp / speed;                       // streak along the motion
        axisX = normalize(cross(axisY, Vd));
    }
    else if (isMist && speed > 0.3)
    {
        axisY = normalize(vPerp);
        axisX = normalize(cross(axisY, Vd));
    }
    else
    {
        // dense spray / still mist: a slowly turning camera-facing quad
        float rot = fract(ia.z) * 6.283 + age * (fract(ia.z) - 0.5);
        axisX = camRight * cos(rot) + camUp * sin(rot);
        axisY = camUp * cos(rot) - camRight * sin(rot);
    }
    float sheetLen = (isDrop || isLig) ? 0.0 : r * clamp(speed * 0.08, 0.0, 0.8);
    float mistLen = isMist ? r * clamp((speed - 0.3) * 0.35, 0.0, 1.4) : 0.0;
    float halfY = r + stretch * 0.5 + elong + sheetLen + mistLen;
    float halfX = r * (isLig ? 0.8 : 1.0);
    if (!water) halfX = r * 1.05;
    halfY = min(halfY, 4.0);
    halfX = min(halfX, 3.0);
    if (sprayDebug > 0.5)
    {
        halfX = min(halfX, 0.35);
        halfY = min(halfY, 0.35);
    }

    vec2 corner = osg_Vertex.xy;
    vec3 world = p + axisX * (corner.x * halfX) + axisY * (corner.y * halfY);

    // coverage that conserves the water's cross-section (a drop's projected area spread over the
    // drawn streak); dense spray/mist lose it to the clamp like the reference
    float kShape = isLig ? 4.5 : 3.5;
    float cover = water ? clamp(min(r * (r + elong) * kShape / (halfX * halfY), 1.0), 0.0, 1.0)
                        : 1.0;

    // ---- lighting (per particle)
    vec3 L = sunDir;
    float cosT = dot(-Vd, L);        // 1 = looking toward the sun through the particle
    float cosA = dot(Vd, L);
    vec3 sun = sunColor;
    vec3 cWater = skyIrradiance * 0.9 + sun * (sprayPhaseHG(cosT, 0.85) * 1.2 + 0.12);
    float lambert = (sqrt(max(1.0 - cosA * cosA, 0.0))
                   + (PI - acos(clamp(cosA, -1.0, 1.0))) * cosA) / PI;
    vec3 cSpray = sun * ((lambert * 0.65 + 0.35) / PI) + skyIrradiance * 1.15;
    vec3 fSpray = sun * (sprayPhaseHG(cosT, 0.6) * 0.9);
    vec3 cMist = sun * (0.25 / PI) + skyIrradiance * 0.9;
    vec3 fMist = sun * sprayPhaseHG(cosT, 0.75);
    vec3 col, fwd;
    if (water) { col = cWater * 1.35; fwd = vec3(0.0); }
    else if (isMist) { col = cMist; fwd = fMist; }
    else { col = cSpray; fwd = fSpray; }

    // opacity over the particle's life
    float t = age / max(life, 1e-3);
    float fadeIn = smoothstep(0.0, sprayByKind(kind, 0.02, 0.2, 0.02, 0.12, 0.02), t);
    float fadeOut = 1.0 - smoothstep(sprayByKind(kind, 0.8, 0.45, 0.8, 0.7, 0.5), 1.0, t);
    float baseA = sprayByKind(kind, 0.55, 0.06, 0.8, 0.66, 0.22);
    float distFade = smoothstep(320.0, 320.0 * 0.55, dist) * (water ? smoothstep(0.6, 3.0, dist) : 1.0);
    float a = baseA * fadeIn * fadeOut * cover * distFade;

    vUV = corner;
    vMisc = vec4(kind + clamp(t, 0.0, 1.0) * 0.45, t, fract(ia.z), r);
    vCol = vec4(col, a);
    vFwd = vec4(fwd, 0.0).xyz;
    vWorld = world;
    gl_Position = alive ? osg_ModelViewProjectionMatrix * vec4(world, 1.0)
                        : vec4(0.0, 0.0, 2.0, 1.0);
}
