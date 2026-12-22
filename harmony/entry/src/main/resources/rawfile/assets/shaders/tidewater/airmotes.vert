#version 330

// M2 air motes: port of reference src/fx/AirMotes.js (dust / pollen / salt aerosol / seed tufts /
// four gnat swarms around the camera). Positions are procedural in a 12 m box that wraps around
// the camera -- hash of the instance index, wind drift wrapped to the box, a slow two-octave swirl;
// gnats hold station at a world-fixed swarm home and dart in loops. Each speck is a camera-facing
// quad (built in view space, so no view uniform is needed) at least ~1.2 px wide with opacity =
// the real particle's coverage; lit per particle through a Henyey-Greenstein forward-scattering
// phase (they light up when backlit against a dark background, and stay faint from the side).

uniform mat4 osg_ModelViewMatrix;
uniform mat4 osg_ProjectionMatrix;

uniform vec3 moteCamPos;      // camera eye, local world
uniform float moteBox;        // 12 m
uniform float moteEle;        // ground height above sea at the camera (m)
uniform vec4 moteWind;        // xy = wind direction, z = wind strength (0.03 .. 2.5)
uniform float moteP11;        // projection(1,1)
uniform float moteResY;       // render height (px)
uniform float moteIntensity;

in vec3 aMote;                // x = instance id + 0.5, yz = quad corner (-1..1)

out vec4 vCol;
out vec2 vCorner;

vec3 airHash3(float n)
{
    return fract(sin(vec3(n, n + 17.13, n + 43.71)) * vec3(43758.5453, 22578.1459, 19642.3490));
}

// Henyey-Greenstein phase (1/sr)
float airPhaseHG(float cosT, float g)
{
    return ((1.0 - g * g) / (4.0 * 3.14159265)) / pow(max(1.0 + g * g - cosT * 2.0 * g, 1e-4), 1.5);
}

void main()
{
    const float NG = 48.0;     // gnat count (4 swarms x 12)
    const float NGS = 96.0;    // + 48 seeds
    float id = aMote.x - 0.5;
    vec3 h = airHash3(id * 0.7131 + 0.37);
    vec3 h2 = airHash3(id * 1.3917 + 5.1);
    vec3 h3 = airHash3(id * 2.1733 + 11.7);
    float isGnat = step(id, NG - 0.5);
    float isSeed = step(NG - 0.5, id) * step(id, NGS - 0.5);
    float B = moteBox;
    float t = time;
    vec3 L = sunDir;

    // ---- where: wrapped around the camera; gnats: a swarm home fixed in the world (no drift)
    float sid = floor(id / 12.0);
    vec3 hs = airHash3(sid * 3.917 + 1.3);
    vec2 home = mix(h.xz, hs.xz, isGnat);
    vec2 windV = moteWind.xy * (moteWind.z * 10.0 * 0.25);      // near the ground: 0.25 x the 10 m wind
    vec2 drift = windV * t;
    vec2 d = mix(drift, vec2(0.0), isGnat);
    vec2 local = (fract(home + (d - moteCamPos.xy) / B) - 0.5) * B;
    vec2 xz0 = moteCamPos.xy + local;
    float hA = moteEle;

    // ---- motion: slow swirl (two octaves, random phases) + wind; gnats dart in loops
    float ph = h3.x * 6.2832;
    vec3 w1 = h2 * 0.5 + 0.35;
    vec3 w2 = h2.zxy * 1.4 + 1.5;
    vec3 A1 = vec3(0.45, 0.22, 0.45) * mix(1.0, 1.6, isSeed);
    vec3 A2 = vec3(0.07, 0.05, 0.07);
    vec3 a1 = w1 * t + ph;
    vec3 a2 = w2 * t + ph + 1.0;
    vec3 swirl = sin(a1) * A1 + sin(a2) * A2;
    vec3 gw = h2 * 2.2 + 1.8;
    vec3 gA = vec3(0.3, 0.2, 0.3) * (h3.x * 0.6 + 0.6);
    vec3 g1 = gw * t + ph;
    vec3 g2 = gw.zxy * (t * 1.7) + ph + 2.0;
    vec3 gnatOff = (h - 0.5) * vec3(0.9, 0.6, 0.9) + sin(g1) * gA + sin(g2) * (gA * 0.45);
    vec3 off = mix(swirl, gnatOff, isGnat);

    // height above the ground (or the sea): mostly low down, seeds and gnats in the first metres
    float ground = max(moteEle, 0.25);
    float yMote = pow(h.y, 1.8) * 6.5 + 0.2;
    float ySeed = h.y * 2.5 + 0.3;
    float yGnat = hs.y * 1.4 + 0.8;
    float y = ground + mix(mix(yMote, ySeed, isSeed), yGnat, isGnat);
    // local z-up world: (x, y_horizontal, z_up); the swirl offsets are (x, y_horizontal, up)
    vec3 p = vec3(xz0.x, xz0.y, y) + off;

    // ---- how many live here: most over the beach and the plants, very few far out over the sea;
    // gnats only inland over the vegetation, in a few places (per world tile)
    float land = smoothstep(0.3, 1.5, hA);
    float shore = smoothstep(-7.0, -2.0, hA);
    float day = 1.0 - 0.75 * (1.0 - smoothstep(-0.08, 0.12, sunDir.z));
    vec2 tile = floor(xz0 / B);
    float tileHash = fract(sin(dot(tile, vec2(12.9898, 78.233)) + sid * 7.31) * 43758.5453);
    float dMote = max(max(land * 0.85, shore), 0.06) * day;
    float dSeed = land * day;
    float dGnat = smoothstep(1.5, 4.0, hA) * step(tileHash, 0.3) * (1.0 - (1.0 - smoothstep(-0.08, 0.12, sunDir.z)));
    float density = mix(mix(dMote, dSeed, isSeed), dGnat, isGnat);
    float keep = clamp((density - mix(h3.y, 0.5, isGnat)) * 8.0, 0.0, 1.0);

    // ---- what: salt aerosol near the surf / over the sea, dust and pollen over the land
    float salt = smoothstep(0.8, -0.5, hA);
    float rMote = mix(0.00015, 0.0005, h2.x * h2.x) * mix(1.0, 0.6, salt) * mix(1.0, 2.2, step(0.96, h2.y));
    float r = mix(mix(rMote, mix(0.0025, 0.0045, h2.x), isSeed), mix(0.0008, 0.0011, h2.x), isGnat);

    // ---- lighting (per particle): forward-scattering phase
    vec3 toCam = moteCamPos - p;
    float dist = max(length(toCam), 0.05);
    vec3 Vd = toCam / dist;
    float cosT = -dot(Vd, L);       // 1 = looking toward the sun through the particle
    vec3 sun = sunColor;
    float phDust = airPhaseHG(cosT, 0.93) * 0.22 + airPhaseHG(cosT, 0.7) * 0.43 + airPhaseHG(cosT, 0.15) * 0.35;
    float phSalt = airPhaseHG(cosT, 0.93) * 0.35 + airPhaseHG(cosT, 0.75) * 0.5 + airPhaseHG(cosT, 0.2) * 0.15;
    float phMote = mix(phDust, phSalt, salt);
    vec3 albMote = mix(vec3(0.95, 0.85, 0.66), vec3(1.0), salt);
    vec3 cMote = albMote * (sun * phMote + skyIrradiance * 0.2);
    vec3 cSeed = sun * (airPhaseHG(cosT, 0.55) * 0.8 + 0.05) + skyIrradiance * 0.35;
    vec3 cGnat = sun * (airPhaseHG(cosT, 0.9) * 0.12) + skyIrradiance * 0.02;
    vec3 col = mix(mix(cMote, cSeed, isSeed), cGnat, isGnat);

    // ---- footprint: at least ~1.2 px wide, opacity = the real particle's coverage of it
    float pixel = dist * 2.0 / (moteP11 * moteResY);
    float size = max(r, pixel * 1.2);
    float rs = r / size;
    float cover = min(rs * rs * 28.0, 1.0);
    float edge = smoothstep(B * 0.5, B * 0.36, max(abs(p.x - moteCamPos.x), abs(p.y - moteCamPos.y)));
    float fade = edge * smoothstep(B * 0.5, B * 0.3, dist) * smoothstep(0.12, 0.5, dist)
               * smoothstep(0.25, 0.9, p.z - waterLevel);
    float a = cover * fade * keep * moteIntensity;

    // camera-facing quad in view space
    vec4 pv = osg_ModelViewMatrix * vec4(p, 1.0);
    vec4 pos = osg_ProjectionMatrix * (pv + vec4(aMote.y * size, aMote.z * size, 0.0, 0.0));
    vCol = vec4(col, a);
    vCorner = aMote.yz;
    gl_Position = (a > 2e-4) ? pos : vec4(2.0, 2.0, 2.0, 1.0);
}
