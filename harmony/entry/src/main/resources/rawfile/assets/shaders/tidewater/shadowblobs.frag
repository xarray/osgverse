#version 330

// M2 contact shadow blobs: premultiplied black (rgb = 0, alpha = occlusion), blended with
// GL_ONE / GL_ONE_MINUS_SRC_ALPHA, so it darkens what is under it and leaves the rest untouched.
// AO sits right under the body and fades out as the body rises (a flying gull only casts the
// stretched sun shadow); the sun term is off when the real sun is below the horizon, and the
// whole blob sits at 40 % strength at night, exactly like ShadowBlobs.js.

in vec2 vBlobUV;
in vec4 vBlobInfo;   // radius, reach, darkness, height
in vec3 vBlobWorld;

out vec4 fragColor;

void main()
{
    float r = max(vBlobInfo.x, 1e-4);
    float reach = vBlobInfo.y;
    float dark = vBlobInfo.z;
    float height = vBlobInfo.w;
    vec2 q = vBlobUV / r;
    float aoK = 1.0 - smoothstep(0.5, 2.2, height);
    float ao = exp(dot(q, q) * -2.2) * 0.55 * aoK;
    float t = clamp(vBlobUV.x / max(reach, 1e-3), 0.0, 1.0);
    vec2 c = vec2(vBlobUV.x - reach * t, vBlobUV.y) / r;
    float sun = exp(dot(c, c) * -1.6) * 0.6 * step(0.0, twRealSunDir.z);
    float camD = length(vBlobWorld - eyePos);
    float distFade = 1.0 - smoothstep(55.0, 80.0, camD);
    float a = max(ao, sun) * dark * ((1.0 - twNight) * 0.6 + 0.4) * distFade;
    if (a < 0.002) discard;
    fragColor = vec4(0.0, 0.0, 0.0, min(a, 0.85));
}
