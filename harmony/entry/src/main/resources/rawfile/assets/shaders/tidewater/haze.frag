#version 330

// AirHaze (M2): screen-space crepuscular rays, quarter resolution, single additive HDR output.
//
// Port of the reference's src/post/AirHaze.js god-rays half (the "SS_TAPS" radial blur of the sun's
// sky glow, masked by cloud transmittance and occluders). The reference runs a 16-step volumetric
// march through the CSM/terrain/cloud shadows at half res plus a three-pass 8-tap radial blur at
// quarter res. The port keeps the screen-space half, which is what actually draws the visible light
// shafts through palms, the pier, terrain silhouettes and cloud gaps:
//   source(uv) = sky? * sunGlow(direction) * cloudTransmittance(direction)
//   rays(uv)   = weighted gather of source along the segment uv -> sunUV
//   out        = sunColor * hazePhase(viewDir) * rays * (1 - exp(-sigma * 300 * density)) * shafts
//                * ssFade * 3.5
// `sky?` is the normal-depth pass (0 = sky), so a palm frond, pier post, hill or the sea blocks the
// samples behind it and the radial gather turns those silhouettes into streaks. The cloud
// transmittance comes from cloudt.frag, so cloud gaps carve the rays as well.
//
// ssFade follows AirHaze.js update(): the light has to be in view (fades over the last ~30 % to the
// frame edge), low in the sky (strong at golden hour, gone above ~0.75 elevation) and the camera in
// air (a lens under water gets nothing; the waterline splitting is handled in beauty.frag).
uniform sampler2D hazeDepth;         // sceneNormalDepth: a = view distance, 0 = sky
uniform sampler2D hazeCloudT;        // cloudt.frag: r = cloud transmittance toward the sun
uniform vec4 twPost;                 // y = sun-shaft strength (panel "Sun shafts", TW_SHAFTS)
uniform float twAirHaze;             // TW_AIRHAZE: 1 = on, 0 = god rays off
uniform vec3 sunScreen;              // xy = screen uv of the sun, z = 1 when it is in the frame
uniform vec2 projParams;             // (tan(fovY/2) * aspect, tan(fovY/2))
uniform mat4 twViewInv;              // camera -> world
uniform float twWaterAtCam;          // water surface height at the camera

in vec2 vUV;
out vec4 fragColor;

const float HZ_PI = 3.14159265358979;

vec3 hazeDir(vec2 uv)
{
    vec3 ray = vec3((uv * 2.0 - 1.0) * projParams, -1.0);
    vec3 w = (twViewInv * vec4(ray, 0.0)).xyz;
    float l = length(w);
    return (l > 1e-6) ? w / l : vec3(0.0, 0.0, 1.0);
}

// AirHaze.js hazePhase: Cornette-Shanks with g = 0.62 (the reference's softer coastal lobe), 70 %
// forward + 30 % isotropic.
float hazePhase(float cosT)
{
    float g = 0.62;
    float g2 = g * g;
    float cs = 3.0 * (1.0 - g2) / (8.0 * HZ_PI * (2.0 + g2)) * (cosT * cosT + 1.0)
             / pow(max(1.0 + g2 - cosT * 2.0 * g, 1e-4), 1.5);
    return cs * 0.7 + 0.3 / (4.0 * HZ_PI);
}

// interleaved gradient noise: a per-pixel offset on the tap positions. No temporal resolve in the
// port, so this is only a static spatial dither; the quarter-res bilinear upsample smooths it.
float hzIgn(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

void main()
{
    vec3 dirPix = hazeDir(vUV);

    // AirHaze.js update(): fade out as the sun leaves the frame / climbs, and for a lens in water.
    float edge = max(abs(sunScreen.x - 0.5), abs(sunScreen.y - 0.5));
    float inAir = smoothstep(0.0, 0.02, eyePos.z - twWaterAtCam);
    float fade = sunScreen.z * (1.0 - smoothstep(0.6, 1.15, edge))
               * (1.0 - smoothstep(0.3, 0.75, sunDir.z)) * inAir;
    vec3 result = vec3(0.0);

    if (fade > 0.001 && twPost.y > 0.001 && twAirHaze > 0.5)
    {
        float density = fogDensity;
        float k = 1.0 - exp(-1.5e-4 * 300.0 * density);   // AirHaze.js:412, marine sigma * 300 m
        float phase = hazePhase(dot(dirPix, sunDir));
        vec3 Ep = sunColor * phase;

        const int N = 32;
        vec2 delta = sunScreen.xy - vUV;
        float jit = hzIgn(gl_FragCoord.xy);
        float acc = 0.0;
        float wsum = 0.0;
        float w = 1.0;
        for (int i = 0; i < N; ++i)
        {
            // gather from the pixel toward the sun (weights decay toward the sun, like the
            // reference's per-pass decay^tap)
            float t = (float(i) + jit) / float(N);
            vec2 su = vUV + delta * (0.95 * t);
            float inside = (su.x >= 0.0 && su.x <= 1.0 && su.y >= 0.0 && su.y <= 1.0) ? 1.0 : 0.0;
            float open = (inside > 0.5 && texture(hazeDepth, su).a <= 0.0) ? 1.0 : 0.0;
            vec3 sd = hazeDir(su);
            float c = dot(sd, sunDir);
            float glow = exp((c - 1.0) * 600.0) + 0.25 * exp((c - 1.0) * 50.0);
            float ct = texture(hazeCloudT, su).r;
            acc += open * glow * ct * w;
            wsum += w;
            w *= 0.96;
        }
        float rays = acc / max(wsum, 1e-6);
        result = Ep * rays * k * twPost.y * fade * 3.5;   // AirHaze.js:413 (SS_GAIN = 3.5)
    }
    fragColor = vec4(result, 1.0);
}
