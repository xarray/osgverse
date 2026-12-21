#version 330

// Alpha-cutout shadow caster, vertex stage (M1 shadows; reference VegMaterials shadow hooks).
//
// The depth-only cascade program has no alpha test, so a cut-out foliage card rendered there
// becomes a solid quad: a crown of cards casts a black rectangle and the sand under the palm belt
// turns into one hard shadow slab. The reference renders its shadow cascades with each material's
// own vertex deformation and `shadow: 'return vegPlantMask(in)' / vegCanopyMask(...)` discard hook
// (VegMaterials.js:505, 722; Vegetation.js:157-201 castShadow). This program is the port's
// equivalent: the shadow pass renders shadow twins of the palm/broadleaf, fern and near-canopy
// geometry with this program, which reproduces the same vertex motion (so the leaf shadow tracks
// the swaying fronds) and lets the fragment stage cut the same masks out of the depth.
//
// Modes (uniform twShadowAlphaMode, one program, both halves of the veg library injected):
//   1  palms / young palms / bananas / monsteras / elephant ears / heliconia / strelitzias
//      (palm.vert sway; palm.frag procedural coconut-frond mask + leafBroad / frondAlbedo alpha)
//   2  ferns (fern.vert wind + 42-58 m fade; fern.frag procedural pinnae mask)
//   3  near canopy crowns (canopy.vert wind + near-LOD collapse; canopy.frag leaf-atlas tile mask)
//
// The target is the same R32F colour-depth the depth-only program writes (gl_FragCoord.z in R).

uniform mat4 osg_ModelViewProjectionMatrix;
uniform int twShadowAlphaMode;
uniform float twPalmShadowDist;

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;
in vec4 aVeg;
in vec4 iDat;
in vec4 iPos;

out vec4 vColor;
out vec3 vUv;
out vec4 vIDat;

float saHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    vec3 p = osg_Vertex;
    vColor = osg_Color;
    vUv = osg_MultiTexCoord0.xyz;
    vIDat = iDat;

    if (twShadowAlphaMode == 1)
    {
        // palm.vert (M1 Wave 5 vegPlantDeform-style wind): same gust / stem / frond bend / flutter
        // so the leaf shadow stays attached to the swaying leaf. TW_PALMWIND is applied on the
        // visible material only (this state set has no palmWind uniform; default gain 1).
        float matId = osg_MultiTexCoord0.z;
        float dEye = length(eyePos - p);
        // the visible material dithers near palms out over 112-128 m, broadleaf over 85-105 /
        // 100-120 m; a faded plant must not keep casting a shadow (cascade 2 reaches 420 m)
        if ((matId < 1.5 && dEye > twPalmShadowDist)
            || (matId > 2.5 && matId < 3.5 && dEye > 122.0)
            || (matId > 5.5 && matId < 11.5 && dEye > 107.0))
        {
            gl_Position = vec4(0.0, 0.0, 4.0, 1.0);
            return;
        }
        float h = osg_Color.a;
        float w = max(twWind.z, 0.03);
        vec2 wdir = normalize(twWind.xy + vec2(1e-4, 0.0));
        vec2 wperp = vec2(-wdir.y, wdir.x);
        float phase = p.x * 0.045 + p.y * 0.04;
        float g = 0.55 + 0.45 * sin(dot(p.xy, vec2(0.052, 0.031)) - time * 1.35 + 0.7);
        float h2 = h * h;
        if (matId < 0.5)
        {
            float a = ((0.06 + 0.06 * (g * 0.9 + 0.3)) + sin(time * 0.83 + phase) * 0.045 * (g + 0.45))
                    * h2 * (w / 0.7);
            p.xy += wdir * a + wperp * (sin(time * 0.61 + phase * 1.7) * 0.02 * h2 * (w / 0.7));
        }
        else
        {
            float amp = 4.5 * (w * w * 0.16 * (g * 0.8 + 0.35)
                             + sin(time * 0.83 + phase) * w * 0.075 * (g + 0.3));
            p.xy += wdir * (amp * h2) + wperp * (sin(time * 0.61 + phase * 1.7) * 0.0028 * h2);
            p.z -= amp * h2 * 0.22;
            float s = clamp(osg_MultiTexCoord0.x, 0.0, 1.0);
            float flut = sin(time * (3.0 + 4.0 * s) + phase * 9.0 + s * 9.0) * 0.045 * s * h;
            p += normalize(osg_Normal) * flut;
        }
    }
    else if (twShadowAlphaMode == 2)
    {
        // fern.vert: crown-part wind (s^2 gust bend + bounce + leaflet flutter) and the
        // UNDER_FERN_FADE [42, 58] shrink to the root. Identical to fern.vert so the shadow of a
        // frond stays attached to the frond.
        vec3 root = osg_Color.xyz;
        float scale = max(osg_Color.w, 0.2);
        float s = osg_MultiTexCoord0.x;
        float fseed = osg_MultiTexCoord0.z;
        vec3 N0 = normalize(osg_Normal);
        float w = twWind.z;
        vec2 wdir = twWind.xy;
        vec2 gp = root.xz - wdir * time * 2.2;
        float gn = twNoise(gp / 140.0) * 0.62 + twNoise(gp / 61.0 + 0.37) * 0.38;
        float g = smoothstep(0.46, 0.6, gn);
        float ph = fract(fseed * 7.31);
        float ph0 = saHash12(root.xz * 0.73 + 5.1) * 6.2832;
        float s2 = s * s;
        float bend = s2 * scale * 4.5 * (w * w * 0.16 * (g * 0.8 + 0.35)
                   + sin(time * (ph * 0.5 + 1.3) + ph * 23.0 + ph0) * w * 0.075 * (g + 0.3));
        float bounce = sin(time * (ph + 2.1) + ph * 41.0) * s2 * w * scale * 0.1;
        float flutter = 0.6 * scale * (sin(time * (ph * 5.0 + 11.0) + ph * 60.0 + s * 9.0) * (w * 0.045 + 0.008)
                      + sin(time * 23.0 + ph * 13.0 + s * 17.0) * (max(w - 1.0, 0.0) * 0.05));
        vec3 o = p - root;
        float oL = length(o);
        vec3 disp = vec3(wdir.x, wdir.y, 0.0) * bend + vec3(0.0, 0.0, 1.0) * (bounce - bend * 0.3)
                  + N0 * flutter;
        vec3 o2 = normalize(o + disp + vec3(0.0, 0.0, 1e-5)) * oL;
        float d = length(eyePos - root);
        float fade = 1.0 - smoothstep(42.0, 58.0, d);
        p = root + o2 * fade;
    }
    else if (twShadowAlphaMode == 3)
    {
        // canopy.vert: crown wind + the near-LOD collapse (a crown handed over to its impostor must
        // not keep casting its near-geometry shadow).
        float hf = aVeg.x, flex = aVeg.y, flut = aVeg.z, ph = aVeg.w;
        vec3 base = iPos.xyz;
        float sc = iPos.w;
        float Hh = iDat.z;
        float seed = iDat.w;
        float w = twWind.z;
        vec2 wdir = twWind.xy;
        float g = twCanopyGust(base.xy, wdir);
        float ph0 = seed * 6.2832;
        float h2 = hf * hf;
        float sway = (w * w * 0.009 * (g * 0.8 + 0.3) + sin(time * 0.9 + ph0) * w * 0.0045 * (g + 0.4))
                   * Hh * h2;
        float swayP = sin(time * 0.67 + ph0 * 1.3) * w * 0.002 * Hh * h2;
        float branch = sin(time * (ph + 1.7) + ph * 20.0 + ph0) * flex * w * sc * 0.07 * (g + 0.5)
                     - flex * w * w * sc * 0.04 * (g + 0.3);
        float flutter = sin(time * 9.5 + ph * 50.0 + osg_Vertex.x * 1.9 + osg_Vertex.y * 2.3)
                      * flut * sc * (w * 0.035 + 0.005);
        vec3 n = normalize(osg_Normal);
        vec3 pos = osg_Vertex + vec3(wdir.x, wdir.y, 0.0) * sway
                 + vec3(-wdir.y, wdir.x, 0.0) * swayP + vec3(0.0, 0.0, 1.0) * branch + n * flutter;
        float dCam = length(eyePos - base);
        float nearD = (iDat.y < 0.0) ? canopyNear.y : canopyNear.x;
        float nearK = (dCam < nearD * (1.0 + VEG_LOD_BAND * 0.5)) ? 1.0 : 0.0;
        p = base + (pos - base) * nearK;
    }

    gl_Position = osg_ModelViewProjectionMatrix * vec4(p, 1.0);
}
