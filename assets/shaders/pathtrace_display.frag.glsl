// osgVerse GPU path tracer: display pass of PipelinePathTracing. It averages the
// accumulated radiance by PTSampleCount (2 samples per rendered frame, see
// pathtrace.frag.glsl), applies a simple exposure + ACES tone mapping and writes
// the final sRGB image to the screen.

uniform sampler2D AccumBuffer;
uniform int PTSampleCount;     // total samples accumulated so far (independent of
                               // the trace stages' PTFrameCount reset counter)
uniform float PTExposure;      // linear exposure multiplier, 1.0 by default

VERSE_FS_IN vec4 texCoord0;
VERSE_FS_OUT vec4 fragData;

vec3 acesTonemap(vec3 x)
{
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main()
{
    vec3 accum = VERSE_TEX2D(AccumBuffer, texCoord0.xy).rgb;
    vec3 color = accum / float(max(PTSampleCount, 1));
    color = acesTonemap(color * PTExposure);
    color = pow(color, vec3(1.0 / 2.2));
    fragData = vec4(color, 1.0);
    VERSE_FS_FINAL(fragData);
}
