#version 330

// M1 Wave 5: procedural rock material, following reference world/terrain/TerrainShading.js
// terrainRockSurface(): weathered volcanic rock with layered strata, rain stains, lichen on dry
// upper faces, moss on ledges, a black splash zone, intertidal algae / barnacles, submerged
// coralline crusts, and drift sand / soil darkening at the contact with the ground. The reference
// samples the terrain detail texture triplanar; this shader builds the same three scales from the
// shared procedural fbm (twFbm) evaluated on the three projection planes, so no new asset is
// needed. Lighting uses the shared sampleShadow / twSkyAmbient / twGroundBounce / twCloudShadow /
// twLocalLights / twFog so rocks sit in the same sun, cloud, hill, lamp and haze as the terrain.
//
// vParams.x = per-rock seed, .y = ground contact (0..1), .z = sand splat (0..1), .w = cavity AO.
// vColor.rgb = per-rock tone tint baked at build time.
//
// Wave 7 ("TW_WETROCK", uniform twWetRock; 0 = Wave-5 behaviour): the wet / half-tide rocks were
// too black and dead-flat. The damp band now reaches ~1.4 m, keeps the rock readable (0.55 -> 0.68)
// with an algae film, and gets a real wet film: a tight sun glint, a broad sheen, a fresnel sky
// reflection, plus a moving band of thin foam lace at the swash waterline and a little splash foam
// licking the low faces (reference: wet rock has specular sheen + a waterline foam/foam-edge).

in vec3 vWorld;
in vec3 vNormal;
in vec3 vTint;
in vec4 vParams;

uniform float twWetRock;

out vec4 fragColor;

vec3 rdSrgb(float r, float g, float b)
{
    vec3 c = vec3(r, g, b);
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

// triplanar fbm: one twFbm per projection plane, blended with the sharp normal weights the
// reference uses (terrainTriWeights: |N|^4 normalised).
float rdTriFbm(vec3 p, vec3 w, float k, int oct)
{
    return w.x * twFbm(p.yz * k, oct)
         + w.y * twFbm(p.xz * k + vec2(0.37, 0.71), oct)
         + w.z * twFbm(p.xy * k + vec2(0.13, 0.53), oct);
}

// Mikkelsen surface-gradient bump (same as terrainPerturbNormal): tilt N by the gradient of a
// scalar height field, clamped at grazing angles and faded on degenerate screen footprints.
vec3 rdPerturb(vec3 p, vec3 N, float hd)
{
    vec3 dpx = dFdx(p), dpy = dFdy(p);
    float dhdx = dFdx(hd), dhdy = dFdy(hd);
    vec3 r1 = cross(dpy, N);
    vec3 r2 = cross(N, dpx);
    float det = dot(dpx, r1);
    float ad = abs(det);
    vec3 grad = (r1 * dhdx + r2 * dhdy) * sign(det);
    float area = length(cross(dpx, dpy));
    float fr = area / max(length(dpx) * length(dpy), 1e-20);
    float facet = ad / max(area, 1e-20);
    float k = smoothstep(0.12, 0.35, fr) * smoothstep(0.30, 0.60, facet);
    vec3 g = grad * min(1.0, ad * 1.4 / max(length(grad), 1e-20)) * k;
    return normalize(N * max(ad, 1e-20) - g);
}

void main()
{
    vec3 N = normalize(vNormal);
    vec3 p = vWorld;
    float h = p.z;
    float seed = vParams.x;
    float contact = vParams.y;
    float sand = vParams.z;
    float cavAo = vParams.w;

    // rock palette (TerrainShading.js PALETTE, sRGB picked from photo references -> linear)
    const vec3 rockDark   = vec3(0.01938, 0.01812, 0.01574);   // srgb(0.15,0.145,0.135)
    const vec3 rockMid    = vec3(0.07306, 0.06569, 0.05619);   // srgb(0.30,0.285,0.265)
    const vec3 rockLight  = vec3(0.19515, 0.17391, 0.14608);   // srgb(0.48,0.455,0.42)
    const vec3 rockWarm   = vec3(0.16203, 0.11193, 0.07227);   // srgb(0.44,0.37,0.30)
    const vec3 lichenPale = vec3(0.44799, 0.44799, 0.36625);   // srgb(0.70,0.70,0.64)
    const vec3 lichenOrng = vec3(0.57000, 0.21360, 0.03310);   // srgb(0.78,0.50,0.20)
    const vec3 blackZone  = vec3(0.00620, 0.00620, 0.00540);   // srgb(0.075,0.075,0.07)
    const vec3 barnacle   = vec3(0.57000, 0.53600, 0.44799);   // srgb(0.78,0.76,0.70)
    const vec3 algae      = vec3(0.03310, 0.05950, 0.01000);   // srgb(0.20,0.27,0.10)
    const vec3 coralline  = vec3(0.34190, 0.16203, 0.17900);   // srgb(0.62,0.44,0.46)
    const vec3 mossC      = vec3(0.02950, 0.06840, 0.00700);   // srgb(0.19,0.29,0.08)
    const vec3 mossDry    = vec3(0.07306, 0.09470, 0.01680);   // srgb(0.30,0.34,0.14)

    // triplanar weights, sharp (|N|^4)
    vec3 a = abs(N);
    vec3 w = a * a; w = w * w;
    w /= max(w.x + w.y + w.z, 1e-5);

    // big blocks (~12 m), plates (~3.5 m), grain (~0.9 m)
    float big  = rdTriFbm(p, w, 1.0 / 12.0, 3);
    float mid  = rdTriFbm(p + vec3(2.3, 1.7, 5.1), w, 1.0 / 3.6, 2);
    float fine = rdTriFbm(p + vec3(9.1, 4.3, 2.7), w, 1.0 / 0.9, 1);
    float hr = big * 0.45 + mid * 0.35 + (fine * 0.5 + 0.5) * 0.2;

    float steep = 1.0 - smoothstep(0.55, 0.85, N.z);
    // layered lava flows / bedding: irregular bands along the height, warped by the plates
    float bandY = p.z + mid * 2.5 + (seed - 0.5) * 6.0;
    float strata = twFbm(vec2(bandY / 7.0, seed * 0.37 + 0.13), 2);
    float tone = hr * 0.9 + (seed - 0.5) * 0.35 + (strata - 0.5) * 0.8 * steep;

    vec3 col = mix(rockDark, rockMid, smoothstep(0.10, 0.50, tone));
    col = mix(col, rockLight, smoothstep(0.50, 0.85, tone));
    col = mix(col, rockWarm, smoothstep(0.62, 0.80, mid + (seed - 0.5) * 0.3) * 0.18);
    // joints between the big blocks, fainter between plates
    col *= (smoothstep(0.05, 0.25, big) * 0.35 + 0.65) * (smoothstep(0.05, 0.25, mid) * 0.15 + 0.85);
    // rain streaks running down steep faces
    vec2 sUV = vec2((abs(N.x) > abs(N.y) ? p.y : p.x) / 3.1, p.z / 23.0);
    float stainS = twFbm(sUV + vec2(seed * 3.0), 3);
    float stain = smoothstep(0.52, 0.72, stainS) * steep;
    col *= (1.0 - stain * 0.38) * (1.0 + smoothstep(0.35, 0.20, stainS) * steep * 0.12);

    // lichens on the dry upper faces
    float dry = smoothstep(2.6, 4.0, h);
    float lichen = smoothstep(0.58, 0.72, mid) * smoothstep(0.20, 0.70, N.z) * dry * smoothstep(0.35, 0.60, big);
    col = mix(col, lichenPale, lichen * 0.42);
    col = mix(col, lichenOrng, smoothstep(0.80, 0.88, mid) * dry * smoothstep(0.5, 0.8, N.z) * 0.28);

    // moss on ledges and tops above the beach
    float moss = max(smoothstep(0.62, 0.90, N.z + (big - 0.5) * 0.5 + (seed - 0.5) * 0.3),
                     smoothstep(0.55, 0.70, strata) * steep * 0.8)
               * smoothstep(2.5, 5.0, h) * 0.55;
    col = mix(col, mix(mossC, mossDry, mid), moss * 0.9);

    // shoreline zonation: black splash zone, then barnacles and algae in the intertidal
    float splash = smoothstep(0.5, 1.0, h) * smoothstep(2.8, 1.8, h + mid * 1.2);
    col = mix(col, blackZone, splash * 0.55);
    col = mix(col, rockLight, smoothstep(0.35, 0.95, N.z) * smoothstep(1.5, 3.0, h) * 0.30);
    float inter = smoothstep(-0.7, -0.2, h) * smoothstep(0.7, 0.2, h);
    col = mix(col, algae, inter * smoothstep(0.4, 0.6, mid) * 0.60);
    float barn = smoothstep(0.62, 0.72, fine) * inter;
    col = mix(col, barnacle, barn * 0.70);
    float sub = smoothstep(-0.3, -1.2, h);
    col = mix(col, mix(algae, coralline, smoothstep(0.45, 0.7, mid)), sub * 0.55);

    // wet below the swash line: dark, glossy
    float wetOld = smoothstep(1.0, 0.25, h + mid * 0.3);
    // Wave 7: broader damp band, a film of algae, far less black; the foam line sits at the swash
    float wetNew = smoothstep(1.45, 0.52, h + (mid - 0.5) * 0.40);
    float wl = 0.34 + 0.15 * sin(time * 0.85 + p.x * 0.33 + p.y * 0.27) + (mid - 0.5) * 0.30;
    float band = 1.0 - smoothstep(0.02, 0.19, abs(h - wl));
    float fn = twFbm(vec2(p.x * 1.9 + p.y * 1.37, time * 0.42), 2);
    float f2 = twFbm(vec2(p.x * 4.7 + p.y * 3.1 + time * 0.22, time * 0.31), 2);
    float foamK = band * smoothstep(0.52, 0.80, fn * 0.72 + f2 * 0.28) * smoothstep(1.9, 0.9, h);
    foamK += smoothstep(0.8, 0.25, h) * smoothstep(0.60, 0.84, fn + (fine - 0.5) * 0.3) * 0.20;
    foamK = clamp(foamK * 0.62, 0.0, 0.60) * (1.0 - contact);
    vec3 foamCol = vec3(0.82, 0.86, 0.87);
    vec3 wetCol = mix(col, col * vec3(0.68, 0.73, 0.68) + algae * 0.10, wetNew * 0.74);
    col = mix(col, wetCol, twWetRock);
    col = mix(col, foamCol, foamK * twWetRock);

    float wet = mix(wetOld, wetNew, twWetRock);

    // sand / soil drifted against the base (reference contact term) and contact AO
    vec3 drift = mix(rdSrgb(0.33, 0.27, 0.18), rdSrgb(0.80, 0.72, 0.56), sand);
    col = mix(col, drift, contact * 0.80);
    float roughW5 = mix(mix(0.88, 0.80, steep), 0.45, wetOld);
    roughW5 = mix(roughW5, 0.90, contact);
    float roughW7 = mix(mix(0.86, 0.78, steep), 0.26, wetNew);
    roughW7 = mix(roughW7, 0.72, foamK);
    roughW7 = mix(roughW7, 0.88, contact);
    float rough = mix(roughW5, roughW7, twWetRock);

    // micro relief: chunky plates + grain, perturbed normal
    float hd = (big * 0.25 + mid * 0.07 + fine * 0.02 * (1.0 - wet * 0.6)) * (1.0 - contact * 0.5);
    vec3 Nb = rdPerturb(p, N, hd);

    float ndl = max(dot(Nb, sunDir), 0.0);
    vec3 amb = twSkyAmbient(Nb);
    float sh = sampleShadow(vWorld, Nb, ndl);
    vec3 lit = amb * mix(0.92, 1.0, sh) + sunColor * ndl * TW_INV_PI * sh;
    lit += twGroundBounce(Nb) * twCloudShadow(vWorld);

    float ao = cavAo * (1.0 - contact * 0.35) * (smoothstep(0.0, 0.35, hr) * 0.35 + 0.65);
    vec3 albedo = col * vTint;
    vec3 color = albedo * ao * lit;

    // wet sheen: a little sun glint on the intertidal band (Wave 5) / a real wet film (Wave 7)
    vec3 V = normalize(eyePos - vWorld);
    vec3 H = normalize(sunDir + V);
    float ndh = max(dot(Nb, H), 0.0);
    float wetKOld = wetOld * (1.0 - contact);
    float wetKNew = wetNew * (1.0 - contact) * (1.0 - foamK * 0.75);
    float specOld = pow(ndh, 48.0) * wetKOld * 0.35;
    float specNew = pow(ndh, 140.0) * 0.90 * wetKNew + pow(ndh, 18.0) * 0.18 * wetKNew;
    float spec = mix(specOld, specNew, twWetRock);
    color += sunColor * spec * sh;
    // fresnel sky mirror on the wet film (bright rim at grazing angles) + a little foam ambient
    float fresW = pow(1.0 - max(dot(Nb, V), 0.0), 5.0);
    vec3 Rw = reflect(-V, Nb);
    color += twSkyAmbient(Rw) * fresW * wetKNew * 0.30 * twWetRock * (0.45 + 0.55 * sh);
    color += foamCol * foamK * twWetRock * 0.040;

    color += twLocalLights(vWorld, Nb, V, albedo * ao, mix(rough, 0.45, wet));

    color = twFog(color, vWorld, fogDensity);
    fragColor = vec4(color, 1.0);
}
