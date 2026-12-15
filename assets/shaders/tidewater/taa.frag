#version 330

// TAA resolve (native resolution, display-referred): the final pass writes its ACES + sRGB image
// into an RGBA16F target; this pass blends it with the reprojected history.
//
// Where it sits and why: the reference runs its TAAU before bloom on linear HDR and then tones
// maps the resolved result. The port has no TAAU and a full post chain (beauty -> bloom -> meter ->
// final) already calibrated against the reference, so the temporal resolve is placed *after* the
// final pass instead: history is the composed display image (flare, droplets, grade, ACES, sRGB
// included), which isolates TAA from the exposure meter, the bloom chain and the underwater medium
// and makes TW_TAA=0 a byte-exact fallback to the FXAA path.
//
// Two chain configurations (Wave 7, TW_TAAU):
//   TW_TAAU=0 (default, Wave 6): this resolve runs at the *output* resolution; the final pass has
//     already bilinearly upsampled beauty to 2560x1267. TAA at output resolution — not a TAAU.
//   TW_TAAU=1 (true TAAU, opt-in; see tmp/m2/taa2.md): the final pass, this resolve and the
//     ping-pong history all run at the *render* resolution (g_renderW x g_renderH = 2048x1014 at
//     renderScale 0.8) and taau_display.frag reconstructs 2560x1267 with a Lanczos-2 (4x4 +
//     deringing) kernel. The jitter below is already in render pixels and reprojection already uses
//     the unjittered previous view-projection, so this shader is identical in both modes; only its
//     `resolution` uniform and the pass sizes change.
//
// Reprojection uses the camera only: the current pixel's world position is reconstructed from the
// normal-depth pass (a = Euclidean view distance) and projected with the previous frame's
// *unjittered* view-projection (the reference's STATIC_VELOCITY_WGSL / CameraVelocity.js does the
// same: motion vectors carry the camera, not objects; the port has no velocity buffer). Object
// motion (boat, birds, fish, whale) is therefore handled by the clamp, not by reprojection.
//
// History: RGB = resolved display colour (sRGB, 0..1); A = 1 (unused). No previous-depth buffer is
// kept, so disocclusion is handled by the variance clamp + the clamp-drop rule: when the history
// had to be clamped far, its accumulated weight is dropped and the new frame takes over.
//
// Tried and reverted: storing the previous view distance in history alpha and dropping the history
// unless the current surface depth is supported by the previous frame's 3x3 depth history. On the
// drive chase shot it did not fix the one visible object-motion artifact (a flying gull is a thin,
// slow mover against the sky: its previous depth is found 1-2 px away, so it still counts as
// "supported" and is still diluted by the sky history), and it changed the verified static
// output. A real fix needs a velocity buffer or the reference's luma-history lock/instability
// logic, neither of which fits this pass; see tmp/m2/taa.md section 8.
uniform sampler2D curTex;             // this frame's final image (display-referred; output or render res)
uniform sampler2D histTex;            // previous resolved frame (ping-pong target)
uniform sampler2D sceneNormalDepth;   // rgb = view normal * 0.5 + 0.5, a = view distance (0 = sky)
uniform vec2 resolution;              // output size in pixels
uniform vec2 projParams;              // (tan(fovY/2) * aspect, tan(fovY/2))
uniform mat4 twViewInv;               // current camera -> world
uniform mat4 twPrevViewProj;          // previous frame's *unjittered* view-projection
uniform float twTaaReset;             // 1 on the first frame (history invalid)
uniform float twTaaWeight;            // history weight at rest (TW_TAA_WEIGHT, default 0.96)
uniform float twTaaSigma;             // variance-clip half width in sigmas (TW_TAA_SIGMA, default 2)

in vec2 vUV;
out vec4 fragColor;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// Same reconstruction as beauty.frag/post.frag: Euclidean view distance -> view-space position.
vec3 viewPosition(vec2 uv, float dist)
{
    vec3 ray = vec3((uv * 2.0 - 1.0) * projParams, -1.0);
    return ray / length(ray) * dist;
}

void main()
{
    vec2 uv = vUV;
    ivec2 ip = ivec2(gl_FragCoord.xy);
    ivec2 hi = ivec2(resolution) - 1;
    vec3 cur = texelFetch(curTex, clamp(ip, ivec2(0), hi), 0).rgb;

    // ---- current-frame 3x3 neighbourhood: mean/sigma and extent (display sRGB space) ----------
    // Per-channel variance box intersected with the 3x3 min/max, like FSR2 RectifyHistory. The
    // sigma width is what keeps a real edge (large variance) from being clamped away while a
    // newly revealed flat surface (variance ~0) drops the old history immediately.
    vec3 sum = vec3(0.0), sum2 = vec3(0.0);
    vec3 mn = vec3(1e9), mx = vec3(-1e9);
    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec3 c = texelFetch(curTex, clamp(ip + ivec2(i, j), ivec2(0), hi), 0).rgb;
            sum += c;
            sum2 += c * c;
            mn = min(mn, c);
            mx = max(mx, c);
        }
    }
    vec3 mean = sum / 9.0;
    vec3 sigma = sqrt(max(sum2 / 9.0 - mean * mean, vec3(0.0)));

    // ---- reprojection through the scene depth (camera motion only) ----------------------------
    vec4 probe = texture(sceneNormalDepth, uv);
    float curD = probe.a;                       // 0 = sky / no geometry
    vec2 prevUV = uv;
    float velPx = 0.0;                          // output pixels per frame
    bool haveHistory = (twTaaReset < 0.5);
    bool inFrame = false;
    if (haveHistory)
    {
        vec3 wp;
        bool ok = true;
        if (curD > 0.0 && curD < 25000.0)
        {
            wp = (twViewInv * vec4(viewPosition(uv, curD), 1.0)).xyz;
        }
        else if (curD <= 0.0)
        {
            // Sky: reproject a far point along the world ray, like the motion blur does, so a
            // panning camera does not smear the sky against the history.
            vec3 ray = vec3((uv * 2.0 - 1.0) * projParams, -1.0);
            vec3 dirW = normalize((twViewInv * vec4(ray, 0.0)).xyz);
            vec3 eyeW = (twViewInv * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
            wp = eyeW + dirW * 5000.0;
        }
        else
        {
            ok = false;
        }
        if (ok)
        {
            vec4 pc = twPrevViewProj * vec4(wp, 1.0);
            if (pc.w > 1e-4)
            {
                vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
                inFrame = (puv.x >= 0.0 && puv.x <= 1.0 && puv.y >= 0.0 && puv.y <= 1.0);
                if (inFrame)
                {
                    prevUV = puv;
                    velPx = length((uv - puv) * resolution);
                }
            }
        }
    }

    // ---- history lookup + clamp --------------------------------------------------------------
    vec3 hist = texture(histTex, prevUV).rgb;
    // Motion tightens the box (FSR2 boxMotion): moving pixels should not hold on to old detail.
    float boxScale = twTaaSigma * mix(1.0, 0.5, clamp(velPx / 16.0, 0.0, 1.0));
    vec3 boxMin = max(mn, mean - sigma * boxScale);
    vec3 boxMax = min(mx, mean + sigma * boxScale);
    vec3 clamped = clamp(hist, boxMin, boxMax);

    // A clamp drops the accumulated history weight (FSR2 RectifyHistory): the further the clamp
    // had to move the history, the faster the new frame takes over. This is what keeps moving
    // objects / revealed background from ghosting without a velocity buffer.
    float clampDist = length(clamped - hist);
    float curDist = length(cur - hist) + 1e-4;
    float clampRatio = clamp(clampDist / curDist, 0.0, 1.0);

    float wh = twTaaWeight;
    wh *= exp(-velPx / 24.0);                   // fast camera motion -> shorter history
    wh *= mix(1.0, 0.15, clampRatio);           // clamped history -> drop its weight
    wh = clamp(wh, 0.0, 0.98);
    if (!haveHistory || !inFrame) wh = 0.0;

    vec3 outCol = mix(cur, clamped, wh);

    fragColor = vec4(clamp(outCol, 0.0, 1.0), 1.0);
}
