#version 330

// AirHaze (M2) support pass: cloud transmittance toward the sun for every view direction.
//
// AirHaze.js's god-ray source and LensFlare.js's visibility both multiply the sun glow by
// `cloudsSunTransmittance(cloudsSampleView(dir).a)`: the fraction of the sun that reaches the pixel
// through the cloud deck, so thick cloud gaps carve the crepuscular rays and a cloud in front of the
// sun dims the flare. The reference reads its temporal cloud history for this; the port has no cloud
// view target, so this does the same 6-probe optical depth the ground cloud shadow already uses
// (twCloudDensityProbe along the ray through the deck, AirHaze/SkyProClouds' multi-scatter curve)
// and writes it as a small direction map (1/8 of the render size) that the god-ray pass and the
// final flare both sample. Cheap: 1/8 resolution, 6 probes per pixel.
uniform vec2 projParams;             // (tan(fovY/2) * aspect, tan(fovY/2))
uniform mat4 twViewInv;              // camera -> world

in vec2 vUV;
out vec4 fragColor;

// SkyProClouds.js: `T * smoothstep(0.004, 0.04, T)` -- no sun through the cut-off remainder of thick
// cloud. T is the deck's transmittance along the light, with the reference's 0.8 / 0.2 multi-scatter
// split.
float cloudSunTransmittance(vec3 dir)
{
    if (twCloudCover <= 0.001 || dir.z <= 0.012) return 1.0;
    float ly = max(dir.z, 0.012);
    float t0 = max((twCloudShell.x - eyePos.z) / ly, 0.0);
    float t1 = (twCloudShell.x + twCloudShell.y - eyePos.z) / ly;
    if (t1 <= t0 + 1.0) return 1.0;
    const int N = 6;
    float stepLen = (t1 - t0) / float(N);
    float tau = 0.0;
    for (int i = 0; i < N; ++i)
    {
        vec3 p = eyePos + dir * (t0 + (float(i) + 0.5) * stepLen);
        tau += twCloudDensityProbe(p) * stepLen * CLOUD_EXTINCTION;
        if (tau > 12.0) break;
    }
    float T = exp(-tau) * 0.8 + exp(-tau * 0.25) * 0.2;
    return T * smoothstep(0.004, 0.04, T);
}

void main()
{
    vec3 ray = vec3((vUV * 2.0 - 1.0) * projParams, -1.0);
    vec3 w = (twViewInv * vec4(ray, 0.0)).xyz;
    float l = length(w);
    vec3 dir = (l > 1e-6) ? w / l : vec3(0.0, 0.0, 1.0);
    fragColor = vec4(vec3(cloudSunTransmittance(dir)), 1.0);
}
