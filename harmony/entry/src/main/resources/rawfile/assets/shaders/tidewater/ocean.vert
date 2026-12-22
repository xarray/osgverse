#version 330

uniform mat4 osg_ModelViewProjectionMatrix;

uniform sampler2D HeightMap;
uniform sampler2DArray WaveTex;      // (Dx, Dy, Dz, persistent foam)
uniform float cascadeSize[4];

uniform vec2 mapCenter;
uniform float mapSize;

in vec3 osg_Vertex;

out vec3 vWorld;
out vec2 vLagXZ;         // the UNDISPLACED mesh position: the FFT is sampled here, so the pattern
                         // does not swim as the surface is pushed around
out float vHeight;       // total surface height above the still-water level (crest translucency)
out float vFoam;         // persistent whitecap foam, summed over the cascades
out float vDepthW;
out vec2 vShoreDir;
out float vBeachSlope;
// Surf zone, straight out of twShoreEvaluate: the whitewater coverage, the clear glassy face of a
// plunging wave (foam is kept off it), how far through the plunge the wave at this vertex is, and
// the section's own normal (the only thing that knows the face is a wall).
out float vShoreFoam;
out float vFace;
out float vBreakB;
out vec3 vShoreN;
out float vShoreEnv;

float seaBed(vec2 xz)
{
    vec2 uv = clamp((xz - mapCenter) / mapSize + 0.5, vec2(0.002), vec2(0.998));
    return textureLod(HeightMap, uv, 0.0).r;             // metres, sea level = 0
}

// WaterSurface.attenuationModule: how much of each cascade survives at this depth. Long waves feel
// the bottom first and vanish; the short ones persist until the water is a few centimetres deep.
// d0 = min(40, size * 0.08), floor = [0, 0.05, 0.25].
float cascadeAtten(int i, float depth)
{
    float d0 = min(40.0, cascadeSize[i] * 0.08);
    float floorAmt = (i == 0) ? 0.0 : ((i == 1) ? 0.05 : ((i == 2) ? 0.25 : 0.50));
    float a = smoothstep(0.0, d0, depth);
    return mix(floorAmt * smoothstep(0.0, 0.6, depth), 1.0, a);
}

vec4 sampleWave(int i, vec2 xz)
{
    // Vertex band-limit. The polar mesh goes from 1.15 m rings near the camera to ~300 m at the
    // horizon; sampling the 7 m cascade at LOD 0 out there is pure aliasing. The reference does
    // exactly this (WaterSurface.js:128): level = max(log2(spacing/texel)+0.7, 0).
    float r = length(xz);
    float spacing = (r < 437.0) ? 1.15 : 0.0463 * r;
    float level = max(log2(spacing / (cascadeSize[i] / 256.0)) + 0.7, 0.0);
    return textureLod(WaveTex, vec3(xz / cascadeSize[i], float(i)), level);
}

void main()
{
    vec3 p = osg_Vertex;
    vec2 lag = p.xy;

    float seaFloor = seaBed(p.xy);
    float depthW = max(0.0, -seaFloor);
    // Waves have to be flattened where the water is thin. A 0.8 m swell on a 1:15 beach would
    // otherwise run metres up the sand and the tide line would look like a jagged polygon.
    float shoal = smoothstep(0.0, 2.6, depthW);

    // Direction straight up the beach: the surface gradient of the seabed. That is what a wave
    // feels as it runs out of water, and it is also the direction the foam front travels.
    vec2 shoreDir = vec2(1.0, 0.0);
    {
        const float e = 3.0;
        float hl = seaBed(p.xy - vec2(e, 0.0)), hr = seaBed(p.xy + vec2(e, 0.0));
        float hd = seaBed(p.xy - vec2(0.0, e)), hu = seaBed(p.xy + vec2(0.0, e));
        vec2 g = vec2(hr - hl, hu - hd);
        float gl = length(g);
        if (gl > 1e-5) shoreDir = g / gl;
    }

    // How steeply the beach climbs here, in metres of rise per metre of run. The shore model needs
    // it to know how much deeper the water is under a crest that is still a wavelength offshore.
    float beachSlope = 0.0;
    {
        const float e = 3.0;
        float hl = seaBed(p.xy - vec2(e, 0.0)), hr = seaBed(p.xy + vec2(e, 0.0));
        float hd = seaBed(p.xy - vec2(0.0, e)), hu = seaBed(p.xy + vec2(0.0, e));
        beachSlope = length(vec2(hr - hl, hu - hd)) / (2.0 * e);
    }

    // --- displacement ---------------------------------------------------------------------
    // Tessendorf: the surface is displaced horizontally towards the crest (which is what makes
    // crests sharp and troughs flat) and vertically by the height field. Choppiness is applied
    // when the spectrum is packed, so the derivative texture describes the same surface.
    vec3 disp = vec3(0.0);
    float foam = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float att = cascadeAtten(i, depthW);
        if (att <= 0.0) continue;
        vec4 s = sampleWave(i, lag);
        disp += s.xyz * att;
        // WaterSurface.foamWeights: how much each cascade contributes to the whitecap coverage.
        foam += s.w * ((i == 0) ? 0.35 : ((i == 1) ? 0.45 : ((i == 2) ? 0.50 : 0.25))) * att;
    }

    // Only the horizontal displacement needs flattening near the shore -- that is what used to
    // make the tide line a jagged polygon. Killing the wave height there as well removed the surf
    // entirely: no crest, no fold, nothing to break.
    disp.xy *= shoal;

    // The *crest height* used for break detection must not be flattened, because that is what
    // decides whether a wave breaks at all, and it has to be strongest exactly at the water's edge.
    // Water depth already limits a wave, so use the depth itself: a crest cannot stand much taller
    // than ~0.75x the local depth (beyond that it breaks) and a trough cannot punch through the bed.
    float hGeom = disp.z;
    {
        float crestCap = 0.05 + 0.75 * depthW;
        hGeom = clamp(hGeom, -0.85 * depthW, crestCap);
        // Only the last half metre of film has to disappear, or the run-up line turns into spikes.
        hGeom *= smoothstep(0.0, 0.55, depthW);
    }

    // The vertical displacement itself. Without this the surface is a flat sheet whose normals
    // carry the swell but whose silhouette does not -- the sea reads as a printed pattern rather
    // than as water with height, which is exactly what "no volume" looks like.
    p.z += hGeom;
    p.xy += disp.xy;

    // --- breaking ------------------------------------------------------------------------
    // Out of water a swell stops being a sine and starts being a wall. This used to be faked here
    // with a lift keyed off the crest and a push up the beach; it is now the analytic cross-section
    // from the shore model (shaderlib.inc), which knows where the wave is in its life -- shoaling,
    // plunging, or the bore that follows -- and returns the displacement, the normal and the
    // whitewater that go with it.
    ShoreWave sw = twShoreEvaluate(lag, depthW, seaFloor, beachSlope);
    p += sw.disp;
    float waveH = p.z;                       // FFT + shore wave height (reference total.y)

    // Swash (WaterSurface.js:198-223): the run-up sheet on the sand is a SMOOTH MAX of the wave
    // height and the sheet level, not an addition to it. The sheet lies on the sand: where it is
    // the surface it is the sheet that is seen (no horizontal wave motion, the ground's own
    // normal, no plunging face / roller). The old port added swashLevel to the wave height, so
    // wherever the wave trough dipped -- the whole uprush band -- the film sank under the sand and
    // was z-buffer-lost: only the last metre of run-up ever showed, which is why the wet film
    // read ~20-40 px high instead of the reference's 150-200 px mirror band.
    float swashWeight = 1.0 - smoothstep(0.0, 7.0, depthW);
    // the sheet's own level (ground + film thickness where the run-up covers; -1e4 elsewhere), NOT
    // twSwashLevel (which returns the mean level in open water and would flatten the surf troughs).
    float swash = twSwashSheetLevel(lag, seaFloor);
    float hmx = 0.0;
    if (swashWeight > 0.0)
    {
        const float k = 0.04;
        hmx = clamp((swash - p.z) / k * 0.5 + 0.5, 0.0, 1.0) * swashWeight;
        p.z = mix(p.z, swash, hmx) + hmx * (1.0 - hmx) * k;
        // the sheet lies on the sand: kill the horizontal wave motion
        p.xy = lag + (p.xy - lag) * (1.0 - hmx);
        // the ground's own normal (uphill = +shoreDir; surface normal = (-grad, 1))
        vec3 groundN = normalize(vec3(-shoreDir.x * beachSlope, -shoreDir.y * beachSlope, 1.0));
        sw.nrm = normalize(mix(sw.nrm, groundN, hmx));
        // the sheet is not the wave: no clear plunging face / roller relief under it
        sw.face *= (1.0 - hmx);
        sw.roller *= (1.0 - hmx);
        sw.env = max(sw.env, hmx);
    }

    vWorld = p;
    vLagXZ = lag;
    // wave height, not the sheet level: the sheet must not pick up the crest translucency / spray
    // of the wave it replaced (reference: o.height = total.y)
    vHeight = waveH;
    vFoam = foam;
    vDepthW = depthW;
    vShoreDir = shoreDir;
    vBeachSlope = beachSlope;
    vShoreFoam = sw.foam;
    vFace = sw.face;
    vBreakB = sw.b;
    vShoreN = sw.nrm;
    vShoreEnv = clamp(sw.env, 0.0, 1.0);
    gl_Position = osg_ModelViewProjectionMatrix * vec4(p, 1.0);
}
