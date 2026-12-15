#version 330

// ============================================================================ GPU water query (P10)
//
// The reference's src/ocean/WaterQuery.js computes, per query point, the height of the SAME surface
// the water mesh draws (FFT cascades + shore cross-section + swash sheet), its normal by finite
// differences (e = 0.35 m) and the sea floor under it. The CPU physics then reads those back a
// frame or two later. This is that kernel here: 64 points -> one 8x8 RGBA32F target.
//
// The height module below is a line-for-line copy of ocean.vert's displacement block; it has to
// stay one, or the swimmer will float above or sink through the sea that is on screen.
//
// Output: (height, nx, nz, sea floor), exactly the reference's vec4f layout.

in vec3 osg_Vertex;

out vec4 fragColor;

uniform sampler2D HeightMap;         // R32F bathymetry, sea level = 0
uniform vec2  mapCenter;
uniform float mapSize;
uniform sampler2DArray WaveTex;      // (Dx, Dy, Dz, foam), one 128^2 slice per cascade
uniform float cascadeSize[4];

uniform vec2 wqPoints[64];
uniform int  wqCount;
uniform int  wqDebug;      // 1 = raw (un-solved) surface at the query point, for CPU/GPU bisection

float qSeaBed(vec2 xz)
{
    vec2 uv = clamp((xz - mapCenter) / mapSize + 0.5, vec2(0.002), vec2(0.998));
    return textureLod(HeightMap, uv, 0.0).r;
}

// WaterSurface.attenuationModule, as ocean.vert has it.
float qCascadeAtten(int i, float depth)
{
    float d0 = min(40.0, cascadeSize[i] * 0.08);
    float floorAmt = (i == 0) ? 0.0 : ((i == 1) ? 0.05 : ((i == 2) ? 0.25 : 0.50));
    float a = smoothstep(0.0, d0, depth);
    return mix(floorAmt * smoothstep(0.0, 0.6, depth), 1.0, a);
}

// WaterQuery.js samples the cascades with explicit levels: 0 for the three short ones, 2 for the
// last (the 7 m tile is below the resolution this query cares about). The CPU mirror uses 4x4 box
// averages for that level, which is what the mip chain holds.
vec4 qSampleWave(int i, vec2 xz)
{
    float level = (i == 3) ? 2.0 : 0.0;
    return textureLod(WaveTex, vec3(xz / cascadeSize[i], float(i)), level);
}

// ocean.vert lines 96..146: FFT displacement + depth clamp, then the analytic shore section, then
// the swash sheet weighted out over 7 m of depth. Returns the surface height in d.z and the total
// horizontal displacement in d.xy.
vec3 qSurfaceAtLag(vec2 lag, out float floorH, out float depthW)
{
    floorH = qSeaBed(lag);
    depthW = max(0.0, -floorH);

    vec3 disp = vec3(0.0);
    for (int i = 0; i < 4; ++i)
    {
        float att = qCascadeAtten(i, depthW);
        if (att <= 0.0) continue;
        disp += qSampleWave(i, lag).xyz * att;
    }
    float shoal = smoothstep(0.0, 2.6, depthW);

    float hGeom = disp.z;
    float crestCap = 0.05 + 0.75 * depthW;
    hGeom = clamp(hGeom, -0.85 * depthW, crestCap);
    hGeom *= smoothstep(0.0, 0.55, depthW);

    // Direction up the beach and the beach slope, both from the bed texture (e = 3 m), as in the
    // ocean vertex shader.
    const float e = 3.0;
    float hl = qSeaBed(lag - vec2(e, 0.0)), hr = qSeaBed(lag + vec2(e, 0.0));
    float hd = qSeaBed(lag - vec2(0.0, e)), hu = qSeaBed(lag + vec2(0.0, e));
    float beachSlope = length(vec2(hr - hl, hu - hd)) / (2.0 * e);

    ShoreWave sw = twShoreEvaluate(lag, depthW, floorH, beachSlope);
    float swashWeight = 1.0 - smoothstep(0.0, 7.0, depthW);
    float swash = twSwashSheetLevel(lag, floorH);
    // WaterSurface.js:198-209: the mesh takes a smooth max of the wave height and the sheet level,
    // and the sheet lies on the sand (no horizontal wave motion). Kept identical to ocean.vert.
    float yW = hGeom + sw.disp.z;
    float k = 0.04;
    float hmx = clamp((swash - yW) / k * 0.5 + 0.5, 0.0, 1.0) * swashWeight;
    float y = mix(yW, swash, hmx) + hmx * (1.0 - hmx) * k;
    return vec3((disp.xy * shoal + sw.disp.xy) * (1.0 - hmx), y);
}

float qHeightAtXZ(vec2 p)
{
    vec2 lag = p;
    float floorH = 0.0, depthW = 0.0;
    vec3 d = vec3(0.0);
    for (int it = 0; it < 3; ++it)
    {
        d = qSurfaceAtLag(lag, floorH, depthW);
        lag = p - d.xy;
    }
    d = qSurfaceAtLag(lag, floorH, depthW);
    return d.z;
}

void main()
{
    int i = int(gl_FragCoord.x) + int(gl_FragCoord.y) * 8;
    if (i >= wqCount) { fragColor = vec4(0.0); return; }
    vec2 p = wqPoints[i];

    if (wqDebug == 1)
    {
        float fl = 0.0, dw = 0.0;
        vec3 d = qSurfaceAtLag(p, fl, dw);
        fragColor = vec4(d.z, d.x, d.y, fl);
        return;
    }
    if (wqDebug == 2)
    {
        vec2 dir; float exposure, along, s, tShore;
        twShorePhase(p, dir, exposure, along, s, tShore);
        fragColor = vec4(s, along, exposure, tShore);
        return;
    }
    if (wqDebug == 4)
    {
        float fl = qSeaBed(p);
        float d = max(0.0, -fl);
        vec2 dir; float exposure, along, s, tShore;
        twShorePhase(p, dir, exposure, along, s, tShore);
        float c = sqrt(clamp(d, 0.3, 25.0) * SHORE_G);
        float lam = c * max(twPeriod, 0.5);
        float m = floor(s + 0.5);
        float u = s - m;
        float A0 = twShoreAmp(m, along);
        float An = twShoreAmp(m + sign(u), along);
        float A = mix(A0, An, smoothstep(0.32, 0.5, abs(u)) * 0.5);
        const float e = 3.0;
        float hl = qSeaBed(p - vec2(e, 0.0)), hr = qSeaBed(p + vec2(e, 0.0));
        float hd = qSeaBed(p - vec2(0.0, e)), hu = qSeaBed(p + vec2(0.0, e));
        float beachSlope = length(vec2(hr - hl, hu - hd)) / (2.0 * e);
        float dB = clamp(d + (-u * lam) * beachSlope, 0.02, 30.0);
        fragColor = vec4(u, beachSlope, dB, A);
        return;
    }
    if (wqDebug == 3)
    {
        float fl = qSeaBed(p);
        float dw = max(0.0, -fl);
        vec3 disp = vec3(0.0);
        for (int c = 0; c < 4; ++c)
        {
            float att = qCascadeAtten(c, dw);
            if (att <= 0.0) continue;
            disp += qSampleWave(c, p).xyz * att;
        }
        float shoal = smoothstep(0.0, 2.6, dw);
        float hGeom = clamp(disp.z, -0.85 * dw, 0.05 + 0.75 * dw) * smoothstep(0.0, 0.55, dw);
        const float e = 3.0;
        float hl = qSeaBed(p - vec2(e, 0.0)), hr = qSeaBed(p + vec2(e, 0.0));
        float hd = qSeaBed(p - vec2(0.0, e)), hu = qSeaBed(p + vec2(0.0, e));
        float beachSlope = length(vec2(hr - hl, hu - hd)) / (2.0 * e);
        ShoreWave sw = twShoreEvaluate(p, dw, fl, beachSlope);
        float w = 1.0 - smoothstep(0.0, 7.0, dw);
        float swash = twSwashSheetLevel(p, fl);
        fragColor = vec4(hGeom, sw.disp.z, swash * w, disp.z);
        return;
    }

    float h = qHeightAtXZ(p);
    const float e = 0.35;
    float hx = qHeightAtXZ(p + vec2(e, 0.0));
    float hz = qHeightAtXZ(p + vec2(0.0, e));
    vec3 n = normalize(vec3((h - hx) / e, (h - hz) / e, 1.0));
    float floorH = qSeaBed(p);
    fragColor = vec4(h, n.x, n.y, floorH);
}
