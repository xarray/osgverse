#version 330

// Fern fronds: the reference's PlantGeometry.buildFern (9 arching pinnate fronds) shaded by the
// reference plant-leaf material (VegMaterials.vegPlantDeform + plantModule fern branch). This
// replaces the old leaf-cluster cards (which cast square shadows and read as flat dark patches).
//
//   position : world vertex of the frond grid (reference addFrond)
//   normal   : grid normal oriented to the frond's upper side
//   colour   : (root xyz, plant scale)       -- root anchors the wind and the 42-58 m fade
//   uv       : (s along the rachis, t across the leaflet, fseed)
//
// Wind is VegNodes.vegPlantDeform for crown parts: s^2 gust bend + bounce + leaflet flutter,
// length preserving about the plant base. Distance fade is UNDER_FERN_FADE [42, 58] m: the whole
// plant shrinks onto its base exactly like vegLodScale/vegPlantDeform, so ferns are gone past 58 m
// (the reference understory query only loads them within 66 m).

uniform mat4 osg_ModelViewProjectionMatrix;
uniform vec4 twWind;          // xy = wind direction, z = strength (0.03 .. 2.5)

in vec3 osg_Vertex;
in vec3 osg_Normal;
in vec4 osg_Color;
in vec4 osg_MultiTexCoord0;

out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;              // root xyz, fseed
out vec3 vUv;                 // s, t, fseed

float fernHash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

void main()
{
    vec3 root = osg_Color.xyz;
    float scale = max(osg_Color.w, 0.2);
    float s = osg_MultiTexCoord0.x;
    float fseed = osg_MultiTexCoord0.z;
    vec3 p = osg_Vertex;
    vec3 N0 = normalize(osg_Normal);

    float w = twWind.z;
    vec2 wdir = twWind.xy;
    vec2 gp = root.xz - wdir * time * 2.2;
    float gn = twNoise(gp / 140.0) * 0.62 + twNoise(gp / 61.0 + 0.37) * 0.38;
    float g = smoothstep(0.46, 0.6, gn);
    float ph = fract(fseed * 7.31);                       // per-frond phase
    float ph0 = fernHash12(root.xz * 0.73 + 5.1) * 6.2832; // per-plant phase

    // VegNodes.vegPlantDeform, crown part: s^2 gust bend + slow bounce + leaflet flutter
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

    // UNDER_FERN_FADE [42, 58]: shrink the plant onto its root (gone at 58 m)
    float d = length(eyePos - root);
    float fade = 1.0 - smoothstep(42.0, 58.0, d);
    vec3 q = root + o2 * fade;

    vWorld = q;
    vNormal = N0;
    vColor = vec4(root, fseed);
    vUv = vec3(s, osg_MultiTexCoord0.y, fseed);
    gl_Position = osg_ModelViewProjectionMatrix * vec4(q, 1.0);
}
