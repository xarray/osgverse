#version 330

// TAAU display (Wave 7): reconstruct the output image from the render-resolution resolved history.
//
// This is the "U" half of the true TAAU. taa.frag now runs at the *render* resolution
// (g_renderW x g_renderH = 2048x1014 at renderScale 0.8): jitter in render pixels, 3x3 variance
// clamp over render pixels, depth reprojection, render-res ping-pong history. This pass reads the
// history that the resolve wrote this frame and reconstructs the output (2560x1267) with a
// separable Lanczos-2 kernel (support +-2 render pixels -> 4x4 = 16 texel weights) plus a deringing
// clamp, instead of letting the final pass bilinearly upscale beauty and running TAA at output
// resolution (the Wave 6 chain, kept behind TW_TAAU=0).
//
// Kernel choice: the reference's TemporalUpscale.js reconstructs the current frame at the output
// pixel with a Lanczos-2 kernel over the 3x3 input taps; here the history is already accumulated at
// render resolution, so the full support is used (4x4). A Lanczos-3 6x6 variant was also measured
// (tmp/m2/taa2.md): it was sharper and had better RMSE on some views but rang on high-contrast
// detail (railings, trees) and lost SSIM on 9/10 views; Lanczos-2 is closer to the reference's
// softness and cheaper (16 vs 36 fetches). Rendered pixels outside the 4x4 range cannot overshoot
// the local min/max (deringing, like the reference's aabb clamp).
//
// At TW_RENDERSCALE=1 the mapping lands exactly on texel centres, where L(+-1)=L(+-2)=0, so the
// pass is the identity and the chain reduces to TAA.
//
// The +-1 LSB output dither is applied here, after the reconstruction (the final pass wrote to a
// half-float target without dither, exactly as in the output-resolution chain), so the 8-bit
// output stays banding-free without feeding noise into the history.
uniform sampler2D taaA;        // resolved even-frame history (render res)
uniform sampler2D taaB;        // resolved odd-frame history
uniform float twTaaWhich;      // 0 = read taaA, 1 = read taaB
uniform vec2 resolution;       // output pixel size
uniform vec2 srcSize;          // resolved history size (render resolution)

in vec2 vUV;
out vec4 fragColor;

const float TAAU_PI = 3.14159265358979;

// Lanczos-2: sinc(x) * sinc(x / 2), support |x| < 2.
float lanczos2(float x)
{
    x = abs(x);
    if (x < 1e-5) return 1.0;
    if (x >= 2.0) return 0.0;
    float a = TAAU_PI * x;
    float b = a * 0.5;
    return (sin(a) / a) * (sin(b) / b);
}

// Same per-pixel integer hash as post.frag's output dither (and taa_display.frag).
float postHash(vec2 p)
{
    uvec2 q = uvec2(p);
    uint x = q.x * 1664525u + q.y * 1013904223u + 2654435761u;
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu; x ^= x >> 16u;
    return float(x >> 8u) / 16777216.0;
}

void main()
{
    ivec2 isrc = ivec2(srcSize);
    ivec2 hi = isrc - ivec2(1);

    // Output pixel centre in render texel-centre coordinates (render texel i is centred at i).
    vec2 p = vUV * srcSize - 0.5;
    vec2 b = floor(p);
    vec2 f = p - b;
    ivec2 ib = ivec2(b);
    bool even = (twTaaWhich < 0.5);

    vec3 sum = vec3(0.0);
    float wsum = 0.0;
    vec3 mn = vec3(1e9), mx = vec3(-1e9);
    for (int j = 0; j < 4; ++j)
    {
        int ty = clamp(ib.y + j - 1, 0, hi.y);
        float wy = lanczos2(float(j - 1) - f.y);
        for (int i = 0; i < 4; ++i)
        {
            int tx = clamp(ib.x + i - 1, 0, hi.x);
            float w = wy * lanczos2(float(i - 1) - f.x);
            vec3 c = even ? texelFetch(taaA, ivec2(tx, ty), 0).rgb
                          : texelFetch(taaB, ivec2(tx, ty), 0).rgb;
            sum += c * w;
            wsum += w;
            mn = min(mn, c);
            mx = max(mx, c);
        }
    }
    // Normalise by the effective weight sum (clamped edge taps repeat; the negative lobes can make
    // the plain sum drift from 1 at the borders), then dering: the reconstructed value cannot leave
    // the 4x4 neighbourhood's range.
    vec3 c = clamp(sum / max(wsum, 1e-4), mn, mx);
    c += (postHash(vUV * resolution) - 0.5) / 255.0;
    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
