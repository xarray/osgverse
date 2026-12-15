#version 330

// The thrown lip: Breakers.js's 20-point ribbon (Thuerey et al. 2007), one strip per station pair
// and wave parity. The crest state comes from the CPU crest finder (breakers.inc) through an
// RGBA32F texture, so the root of the sheet lies exactly on the crest of the analytic water surface.
//
// k = 0,1      the back of the crest (the cap, which fades in at the crest so there is no seam)
// k = 2..19    the ballistic curtain: out of the crest horizontally by Xi*q*pv and down by
//              Yi*(fl*fl). The curtain is the overhang -- it hangs over the hollow face and falls
//              in front of it; nothing here is draped on the water surface.
//
// NV = 20 is duplicated here as the literal 19 / 17 (breakers.inc::NV and NV-3).

uniform sampler2D brkCrest;
uniform float brkSpacing;
uniform float twBrkDebug;
uniform float twBrkPush;       // m toward the eye (depth relief against the folded water surface)
uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec4 aStation;      // (x, y, nx, ny): this station, normal toward the sea
in vec4 aMeta;         // (seg, slot, side, k)

out vec4 vLip;         // (pv, b, along, curtain length in m)
out vec3 vLipN;        // outward normal of the curtain
out vec3 vWorld;
out float vFade;
out float vCurtain;

void main()
{
    int seg = int(aMeta.x);
    int slot = int(aMeta.y);
    int side = int(aMeta.z);
    float k = aMeta.w;
    int st = seg + side;
    int ot = seg + (1 - side);
    int row = slot * 4;

    vec4 c0 = texelFetch(brkCrest, ivec2(st, row + 0), 0);
    vec4 c1 = texelFetch(brkCrest, ivec2(st, row + 1), 0);
    vec4 c2 = texelFetch(brkCrest, ivec2(st, row + 2), 0);
    float mOther = texelFetch(brkCrest, ivec2(ot, row + 2), 0).w;
    float bOther = texelFetch(brkCrest, ivec2(ot, row + 0), 0).w;
    // both ends of a segment must be the same crest of the same wave, or the quad is a sliver
    bool valid = c2.w > 0.5 && abs(mOther - c2.w) < 0.5 && c0.w < 1.25 && bOther < 1.25;

    vec3 root = c0.xyz;
    float b = c0.w;
    vec3 back = c1.xyz;
    float H = c1.w;
    vec3 d3 = vec3(c2.x, c2.y, 0.0);       // shoreward (the direction the wave travels)
    float trough = c2.z;

    float q = clamp(b / 0.9, 0.0, 1.35);
    // A slight exaggeration of the thrown sheet (1.2x) keeps a real overhang readable from the
    // beach at 30-60 m, where the reference's own lip is only a dozen pixels. It is documented as
    // an artistic deviation in REPORT20.
    float Xi = max(H * 0.8, 0.05) * 1.2;
    float Yi = max(root.z - trough, 0.05) * 1.2;
    float pv = (k < 0.5) ? -1.0 : ((k < 1.5) ? -0.45 : (k - 2.0) / 17.0);
    float xl = Xi * q * max(pv, 0.0);
    float fl = xl / Xi;
    float yl = -Yi * (fl * fl);            // ballistic: the jet leaves the crest horizontally
    vec3 onLip = root + d3 * xl + vec3(0.0, 0.0, yl);
    vec3 onCap = mix(root, back, max(-pv, 0.0)) + vec3(0.0, 0.0, 0.012);
    vec3 P = (pv < 0.0) ? onCap : onLip;

    // outward normal of the curtain (upper surface of the sheet)
    float slope = Yi * 2.0 * xl / (Xi * Xi);
    vLipN = normalize(vec3(0.0, 0.0, 1.0) + d3 * slope);
    float along = dot(aStation.xy, vec2(-c2.y, c2.x));
    vLip = vec4(pv, b, along, Xi * q + Yi * q * q);

    // the cap fades in over the crest; the whole sheet fades out once it has become whitewater
    float capA = smoothstep(-1.0, -0.1, pv);
    vFade = capA * smoothstep(0.02, 0.12, q) * (1.0 - smoothstep(1.0, 1.2, b));
    vCurtain = smoothstep(0.02, 0.12, q) * (1.0 - smoothstep(1.0, 1.2, b));
    vWorld = valid ? P : vec3(0.0, 0.0, -1.0e5);
    // P9: the water surface still carries the P6 static fold (twShoreCurl), i.e. the analytic
    // surface itself curls forward over the hollow. The real lip hangs in the air just in front of
    // that face, so it is drawn a few decimetres toward the eye: without this the folded surface
    // wins the depth test along the whole curtain and the ribbon is never visible.
    vec3 Pe = P + normalize(eyePos - P) * twBrkPush;
    gl_Position = valid ? osg_ModelViewProjectionMatrix * vec4(Pe, 1.0)
                        : vec4(0.0, 0.0, 2.0, 1.0);   // outside the clip volume
}
