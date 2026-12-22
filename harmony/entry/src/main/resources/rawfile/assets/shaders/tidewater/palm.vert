#version 330

// Palm / young palm / reference broadleaf / pandanus foliage, vertex stage (M1 Wave 5).
//
// Wind is a port of VegNodes.vegPlantDeform's plant motion (reference Wind: travelling gust in
// [0,1], wind direction from twWind, stem sway of ~0.15 m at the crown, frond / leaf tip bend of
// 0.4-0.7 m at the reference Breezy wind 7 m/s, small normal-direction flutter). It rides on the
// existing attributes:
//   colour.a = wind height fraction aVeg.y (0 at the plant base .. 1 at a frond/leaf tip;
//              the banana / broadleaf builders encode s0 + (1-s0) * s like the reference).
// Trunks (material 0 / far 12) use the small stem amplitude; everything else (fronds 1/13, old
// strips 2, banana 3, strap 4, broadleaf 6..11) uses the crown bend.
//
// Material ids: 0 trunk, 1 palm frond, 2 old broad strip, 3 banana, 4 pandanus strap,
// 5 coconut, 6..11 reference broadleaf parts, 12 far trunk, 13 far frond.
// LOD: TW_PALMFAR (palmLod = 1) makes near palms / young palms (0/1) dither out and the low-poly
// far copies (12/13) dither in over lodFade = (112, 128) m, complementary screen-door patterns
// evaluated in palm.frag; vertices outside the band are collapsed here to save the raster.
// The old impostor switch (lodNear, TW_BILLBOARDS=1) still retires the near mesh per vertex.

uniform mat4 osg_ModelViewProjectionMatrix;
uniform vec3 lodCenter;
uniform float lodNear;
uniform float palmLod;
uniform vec2 lodFade;
uniform float palmWind;
uniform vec4 twWind;          // xy wind direction, z wind strength (0.03..2.5)

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
out float vHeight;
out vec3 vUv;

void collapse()
{
    vWorld = vec3(0.0);
    vNormal = vec3(0.0, 0.0, 1.0);
    vColor = vec4(0.0);
    vHeight = 0.0;
    vUv = vec3(0.0);
    gl_Position = vec4(0.0, 0.0, 4.0, 1.0);   // clipped: outside the far plane
}

void main()
{
    float matId = osg_MultiTexCoord0.z;
    bool isFar = matId > 11.5 && matId < 13.5;
    bool isTrunk = matId < 0.5 || (matId > 11.5 && matId < 12.5);
    bool isNut = matId > 4.5 && matId < 5.5;
    vec3 p = osg_Vertex;
    float h = osg_Color.a;

    // near/far selection (per vertex: the merged palm mesh has no per-palm base, and at the
    // switch distance the crown is only a few metres wide, so the dither in palm.frag does the
    // actual cross-fade while the vertex stage keeps a slightly wider band alive)
    float dEye = length(eyePos - p);
    if (lodNear > 0.0 && dEye >= lodNear) { collapse(); return; }
    if (palmLod > 0.5)
    {
        if (isFar && dEye < lodFade.x - 2.0) { collapse(); return; }
        if (!isFar && (matId < 1.5 || isNut) && dEye > lodFade.y + 4.0) { collapse(); return; }
    }
    else if (isFar) { collapse(); return; }

    // ---- wind (VegNodes.vegPlantDeform approximation; world-space, deterministic in time)
    float w = max(twWind.z, 0.03);
    vec2 wdir = normalize(twWind.xy + vec2(1e-4, 0.0));
    vec2 wperp = vec2(-wdir.y, wdir.x);
    float phase = p.x * 0.045 + p.y * 0.04;
    // travelling gust: the reference samples a detail fbm at (xz - windDir * t); two sines of the
    // world position travelling downwind give the same slow warm/cool patches on the belt
    float g = 0.55 + 0.45 * sin(dot(p.xy, vec2(0.052, 0.031)) - time * 1.35 + 0.7);
    float pw = max(palmWind, 0.0);
    float h2 = h * h;
    if (isTrunk)
    {
        // stem sway: reference ~0.1-0.2 m at the crown (H * (w^2 * 0.014 * (g*0.9+0.3) +
        // sin * w * 0.0065 * (g+0.45)) at H ~ 8-12 m)
        float a = ((0.06 + 0.06 * (g * 0.9 + 0.3)) + sin(time * 0.83 + phase) * 0.045 * (g + 0.45))
                * h2 * pw * (w / 0.7);
        p.xy += wdir * a + wperp * (sin(time * 0.61 + phase * 1.7) * 0.02 * h2 * pw * (w / 0.7));
    }
    else
    {
        // frond / leaf bend about the crown: 4.5 * s^2 * (w^2*0.16*(g*0.8+0.35) +
        // sin(t*0.83 + phase) * w * 0.075 * (g+0.3)) metres, i.e. 0.1..0.7 m at the tip
        float amp = 4.5 * (w * w * 0.16 * (g * 0.8 + 0.35)
                         + sin(time * 0.83 + phase) * w * 0.075 * (g + 0.3)) * pw;
        p.xy += wdir * (amp * h2) + wperp * (sin(time * 0.61 + phase * 1.7) * 0.0028 * h2 * pw);
        p.z -= amp * h2 * 0.22;                         // the tip droops as it streams downwind
        // leaflet / blade flutter along the leaf normal (reference flut term)
        float s = clamp(osg_MultiTexCoord0.x, 0.0, 1.0);
        float flut = sin(time * (3.0 + 4.0 * s) + phase * 9.0 + s * 9.0) * 0.045 * s * h * pw;
        p += normalize(osg_Normal) * flut;
    }

    vWorld = p;
    vNormal = normalize(osg_Normal);
    vColor = osg_Color;
    vHeight = h;
    vUv = osg_MultiTexCoord0.xyz;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(p, 1.0);
}
