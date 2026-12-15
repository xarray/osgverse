#version 330

// TAA display pass: copies the resolved history of this frame to the back buffer and re-applies the
// +-1 LSB output dither that the TAA path skips in the final pass (the final pass writes to a
// half-float target, so dithering there would just be averaged into the history; adding it here,
// after the resolve, keeps the 8-bit output banding-free without feeding noise into the
// accumulation). The two ping-pong history targets are both bound; twTaaWhich selects the one the
// TAA resolve wrote this frame, so no texture rebinding is needed per frame.
uniform sampler2D taaA;        // resolved even-frame history
uniform sampler2D taaB;        // resolved odd-frame history
uniform float twTaaWhich;      // 0 = read taaA, 1 = read taaB
uniform vec2 resolution;

in vec2 vUV;
out vec4 fragColor;

// Same per-pixel integer hash as post.frag's output dither.
float postHash(vec2 p)
{
    uvec2 q = uvec2(p);
    uint x = q.x * 1664525u + q.y * 1013904223u + 2654435761u;
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu; x ^= x >> 16u;
    return float(x >> 8u) / 16777216.0;
}

void main()
{
    vec3 c = (twTaaWhich < 0.5) ? textureLod(taaA, vUV, 0.0).rgb
                                : textureLod(taaB, vUV, 0.0).rgb;
    c += (postHash(vUV * resolution) - 0.5) / 255.0;
    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
