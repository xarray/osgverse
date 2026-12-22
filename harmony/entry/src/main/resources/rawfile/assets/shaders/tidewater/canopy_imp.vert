#version 330

// Far canopy: one camera-facing quad per tree / shrub, shaded from the octahedral impostor atlas
// baked by bake_canopy.mjs (Impostors.js, runtime material). The quad is fitted to the plant's
// projected extent, sways with the wind like the near crown, and is collapsed while the near
// geometry is still in charge.
//
//   osg_Vertex            : plant base (world)
//   osg_MultiTexCoord0    : quad corner (-1..1), quad corner, shrub flag
//   osg_Color             : scale, yaw, plant height, seed
//   iDat                  : vertical scale

uniform mat4 osg_ModelViewProjectionMatrix;

in vec3 osg_Vertex;
in vec3 osg_MultiTexCoord0;
in vec4 osg_Color;
in vec4 iDat;

out vec3 vWorld;
out vec4 vImp;                 // crown sway xyz, effective scale
out vec4 vIPos4;
out vec4 vIDat;
out float vShrub;

void main()
{
    vec3 base = osg_Vertex;
    float sy = iDat.x;
    float s0 = osg_Color.x;
    float H = osg_Color.z;
    float seed = osg_Color.w;
    bool g1 = osg_MultiTexCoord0.z > 0.5;
    vec4 grp = g1 ? vegShrub : vegTree;      // centreY, radius, rh, hv

    // LOD window: from the near plant's hand-over distance outwards, else collapsed
    float d = length(eyePos - base);
    float nearD = g1 ? canopyNear.y : canopyNear.x;
    float vis = (d >= nearD * (1.0 - VEG_LOD_BAND * 0.5)) ? 1.0 : 0.0;

    // far away the forest is thinned out: fewer, proportionally larger crowns keep the canopy closed
    float thin = smoothstep(VEG_THIN.x, VEG_THIN.y, d);
    float keep = (fract(seed * 91.7) < thin * VEG_THIN_FRACTION) ? 0.0 : 1.0;
    // Wave 12 (veg4): the reference's hillside forest reads as a closed canopy of full crowns; in
    // this port the far impostor crowns at 120-300 m sat at the bare baked size and left visible
    // gaps between trees (palms/aerial/tLowSun hills). Let the far crowns fill out with distance
    // (never at the 65 m near hand-over, so the LOD seam stays matched).
    float fill = smoothstep(80.0, 180.0, d);
    float grow = (thin * VEG_THIN_GROW + 1.0) * (1.0 + 0.10 * fill);
    float s = s0 * grow;

    vec3 C = base + vec3(0.0, 0.0, grp.x * s * sy);

    // sway of the whole crown (matches the near plants' trunk sway amplitude)
    float w = twWind.z;
    vec2 wdir = twWind.xy;
    float g = twCanopyGust(base.xy, wdir);
    float ph0 = seed * 6.2832;
    float sway = (w * w * 0.009 * (g * 0.8 + 0.3) + sin(time * 0.9 + ph0) * w * 0.0045 * (g + 0.4))
               * H * 0.45;
    vec3 swayV = vec3(wdir.x, wdir.y, 0.0) * sway;
    vec3 Cs = C + swayV;

    vImp = vec4(swayV, s);
    vIPos4 = vec4(base, s0);
    vIDat = vec4(osg_Color.y, sy, H, seed);
    vShrub = g1 ? 1.0 : 0.0;

    vec3 toCam = normalize(eyePos - Cs);
    vec3 right = normalize(cross(vec3(0.0, 0.0, 1.0), toCam) + vec3(1e-4, 0.0, 0.0));
    vec3 up = cross(toCam, right);
    float k = s * vis * keep;
    float ty = abs(toCam.z);
    float halfW = grp.z * k;
    float halfH = (grp.w * sy * sqrt(max(1.0 - ty * ty, 0.0)) + grp.z * ty) * k;
    vec3 p = Cs + right * (osg_MultiTexCoord0.x * halfW) + up * (osg_MultiTexCoord0.y * halfH);
    vWorld = p;
    gl_Position = osg_ModelViewProjectionMatrix * vec4(p, 1.0);
}
