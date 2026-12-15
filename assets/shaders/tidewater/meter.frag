#version 330

// Auto-exposure meter -- the local stand-in for the reference's "Auto Exposure" compute kernel
// (src/post/PostFX.js:392-454). It renders ONE texel and writes the eye-adaptation target; the
// temporal smoothing itself runs on the CPU (twUpdateExposure in post_process.inc).
//
// M1: the input is now the composed beauty's 1/16 downsample (bloom level D3, the same level the
// reference meters: PostFX.js:388 `this.meterRT = D[3]`, 685 `meterKernel.dispatch`), and the
// shader walks every texel of that level exactly like the reference kernel:
//   * geometric (log2) mean, centre weighted: w = max(1 - length(uvc*(1,1.4))*1.2, 0.15)
//   * target luminance 0.25 (refLum)
//   * partial adaptation: ratio^0.8 when the scene must get brighter, plain ratio when darker
//   * clamp to [0.6, mix(6.0, 2.0, night)] -- the reference's night cap (PostFX.js:445): the eye
//     only partly compensates, at night at most one extra stop
//   * underwater cap of 0.92 (port-only: the local medium has no TAAU temporal resolve)
//
// The previous revision metered the raw scene at 32x32 cells (no AO / underwater), so the exposure
// target was wrong whenever the medium or the contact shadows changed the frame.
uniform sampler2D sceneHDR;    // bloom level D3 = composed beauty at 1/16 resolution
uniform float adaptedValue;    // CPU adaptation state for this frame (twUpdateExposure)
// twNight (0 = day, 1 = full night) now comes from the shared shaderlib block injected by createProgram().
// `underwater` comes from the shared shaderlib block injected by createProgram().

out vec4 fragColor;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main()
{
    ivec2 size = textureSize(sceneHDR, 0);
    float logAvg = 0.0, wsum = 0.0;
    for (int y = 0; y < size.y; ++y)
    {
        for (int x = 0; x < size.x; ++x)
        {
            vec3 c = texelFetch(sceneHDR, ivec2(x, y), 0).rgb;
            float l = log2(max(luma(c), 1e-4));
            vec2 uvc = (vec2(float(x), float(y)) + 0.5) / vec2(size) - 0.5;
            float w = max(1.0 - length(uvc * vec2(1.0, 1.4)) * 1.2, 0.15);
            logAvg += l * w;
            wsum += w;
        }
    }
    float avg = exp2(logAvg / max(wsum, 1e-4));
    float ratio = 0.25 / max(avg, 1e-3);
    float partial = (ratio > 1.0) ? pow(ratio, 0.8) : ratio;
    float maxClamp = mix(6.0, 2.0, clamp(twNight, 0.0, 1.0));
    float target = clamp(partial, 0.60, maxClamp);
    if (underwater > 0.5) target = min(target, 0.92);

    // r = the smoothed multiplier the final pass applies (CPU state), g = metered average,
    // b = this frame's instantaneous target (for TW_METERLOG and for the CPU filter's next step).
    fragColor = vec4(adaptedValue, avg, target, 1.0);
}
