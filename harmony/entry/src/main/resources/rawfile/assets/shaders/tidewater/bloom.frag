#version 330

// Physically-motivated bloom, ported from the reference's PostFX.js:321-390 (_buildBloom):
// five 13-tap downsamples (the first one a Karis average so single bright glints cannot
// flicker), then four 3x3 tent upsamples that accumulate each level. The chain is driven by
// post_process.inc: the first downsample reads the composed beauty (AO + haze + underwater,
// post-exposure HDR), so the sun is spread into a smooth glow instead of being copied by a
// single 16-tap ring (which is what produced the 16 sun ghosts).
//
// One shader, three operations (uniform bloomOp):
//   0 = first downsample (Karis average, weighted groups of four, tonemap undone)
//   1 = 13-tap downsample
//   2 = 3x3 tent upsample + the next larger downsample level (bloomBase)
uniform sampler2D bloomSrc;
uniform sampler2D bloomBase;
uniform int bloomOp;

in vec2 vUV;
out vec4 fragColor;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// Karis average: c / (luma(c) + 1); applied to each group of four in the first downsample so a
// 2500-nit sun disc cannot dominate the whole blur. The result is un-tonemapped at the end.
vec3 karis(vec3 c) { return c / (luma(c) + 1.0); }

vec3 bTap(vec2 uv, vec2 texel, float x, float y)
{
    return textureLod(bloomSrc, uv + texel * vec2(x, y), 0.0).rgb;
}

void main()
{
    vec2 uv = vUV;
    vec2 texel = 1.0 / vec2(textureSize(bloomSrc, 0));
    if (bloomOp == 2)
    {
        // 3x3 tent around the smaller level, added onto the next larger downsample.
        vec3 s = bTap(uv, texel, 0.0, 0.0) * 4.0
               + (bTap(uv, texel, -1.0, 0.0) + bTap(uv, texel, 1.0, 0.0)
                + bTap(uv, texel, 0.0, -1.0) + bTap(uv, texel, 0.0, 1.0)) * 2.0
               + (bTap(uv, texel, -1.0, -1.0) + bTap(uv, texel, 1.0, -1.0)
                + bTap(uv, texel, -1.0, 1.0) + bTap(uv, texel, 1.0, 1.0));
        s /= 16.0;
        vec3 base = textureLod(bloomBase, uv, 0.0).rgb;
        fragColor = vec4(base + s, 1.0);
        return;
    }

    // 13-tap downsample: a 4x4 box with the outer ring split so it stays rotationally even.
    vec3 a = bTap(uv, texel, -2.0, -2.0); vec3 b = bTap(uv, texel, 0.0, -2.0); vec3 c = bTap(uv, texel, 2.0, -2.0);
    vec3 d = bTap(uv, texel, -2.0, 0.0);  vec3 e = bTap(uv, texel, 0.0, 0.0);  vec3 f = bTap(uv, texel, 2.0, 0.0);
    vec3 g = bTap(uv, texel, -2.0, 2.0);  vec3 h = bTap(uv, texel, 0.0, 2.0);  vec3 i = bTap(uv, texel, 2.0, 2.0);
    vec3 j = bTap(uv, texel, -1.0, -1.0); vec3 k = bTap(uv, texel, 1.0, -1.0);
    vec3 l = bTap(uv, texel, -1.0, 1.0);  vec3 m = bTap(uv, texel, 1.0, 1.0);

    if (bloomOp == 0)
    {
        // weighted groups of four (Karis average): the sun's firefly cannot leak into the blur
        vec3 g0 = karis((j + k + l + m) * 0.25) * 0.5;
        vec3 g1 = karis((a + b + d + e) * 0.25) * 0.125;
        vec3 g2 = karis((b + c + e + f) * 0.25) * 0.125;
        vec3 g3 = karis((d + e + g + h) * 0.25) * 0.125;
        vec3 g4 = karis((e + f + h + i) * 0.25) * 0.125;
        vec3 s = g0 + g1 + g2 + g3 + g4;
        fragColor = vec4(s / max(1.0 - luma(s), 0.02), 1.0);
        return;
    }

    vec3 s = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625
           + (j + k + l + m) * 0.125;
    fragColor = vec4(s, 1.0);
}
