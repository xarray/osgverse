VERSE_FS_IN vec3 vWorld;
VERSE_FS_IN float vDist;
uniform float time, night, fogDensity, rv35;
uniform vec3 fogColor, sunDir, sunColor, skyAmbient;
uniform vec3 eyeWorld;

VERSE_FS_OUT vec4 fragData;

// Hash-based gradient noise (WS36): no axis-aligned lattice seams.
vec2 wsG(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    float a = fract((p3.x + p3.y) * p3.z) * 6.2831853;
    return vec2(cos(a), sin(a));
}
float wsN(vec2 p)
{
    vec2 i = floor(p), f = fract(p), u = f*f*f*(f*(f*6.0-15.0)+10.0);
    vec2 i0 = mod(i, 1024.0), i1 = mod(i + 1.0, 1024.0);
    float a = dot(wsG(i0), f);
    float b = dot(wsG(vec2(i1.x, i0.y)), f - vec2(1.0, 0.0));
    float c = dot(wsG(vec2(i0.x, i1.y)), f - vec2(0.0, 1.0));
    float d = dot(wsG(i1), f - vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y) * 0.85 + 0.5;
}
float vnoise(vec2 p) { return wsN(p); }
float fbm(vec2 p) { return wsN(p)*0.6 + wsN(p*2.3)*0.3 + wsN(p*5.1)*0.1; }

// Three rotated octaves, distance-adaptive fine-level fade.
float wsFine = 1.0;
float wH(vec2 q)
{
    const mat2 R1 = mat2(0.8090, 0.5878, -0.5878, 0.8090);
    const mat2 R2 = mat2(0.2588, -0.9659, 0.9659, 0.2588);
    const mat2 R3 = mat2(-0.5299, 0.8480, -0.8480, -0.5299);
    return wsN(R1*q*0.045 + vec2(time*0.25, time*0.17)) * 0.6
         + wsN(R2*q*0.14 - vec2(time*0.14, time*0.2)) * 0.3
         + wsN(R3*q*0.5 + vec2(time*0.05, -time*0.4)) * 0.1 * wsFine;
}

bool inCentralPark(vec2 p)
{
    // CP_PARK_IN: rotated rectangle centred (447.2, 82.2) in client XZ,
    // half-extents 2084 m / 451 m. Our world Z = -client Z.
    vec2 c = p - vec2(447.2, -82.2);
    vec2 axis0 = vec2(0.4848, 0.8746), axis1 = vec2(-0.8746, 0.4848);
    return abs(dot(c, axis0)) < 2084.0 && abs(dot(c, axis1)) < 451.0;
}

void main()
{
    vec2 p = vWorld.xy;  // Z-up world: planar coords are X,Y
    if (inCentralPark(p)) discard;

    float cur = fbm(p*0.006 + vec2(time*0.012, -time*0.008));
    float amp = 0.9 + 1.2*smoothstep(0.35, 0.75, cur);
    float e = max(0.35, vDist*0.0045);
    wsFine = 1.0 - smoothstep(0.25, 1.0, max(fwidth(p.x), fwidth(p.y)));
    float hC = wH(p), hX = wH(p + vec2(e, 0.0)), hZ = wH(p + vec2(0.0, e));
    vec3 N = normalize(vec3((hC-hX)/e*3.2*amp, (hC-hZ)/e*3.2*amp, 1.0));
    vec3 V = normalize(eyeWorld - vWorld);

    vec3 deep = mix(vec3(0.028,0.070,0.082), vec3(0.075,0.135,0.150), hC);
    deep = mix(deep, vec3(0.055,0.095,0.085), smoothstep(0.55,0.85,cur)*0.6);
    deep = mix(deep, vec3(0.012,0.028,0.045), night);
    vec3 horizonC = mix(fogColor*0.62, sunColor*0.22 + fogColor*0.42, 0.35);
    vec3 Rw = reflect(-V, N);
    vec3 skyRef = mix(skyAmbient*0.95, horizonC, pow(1.0 - max(V.z, 0.0), 2.0));
    skyRef *= (1.0 - night*0.82);
    float fres = 0.05 + 0.95*pow(1.0 - max(dot(N,V),0.0), 3.2);
    float rvK = rv35 * (1.0 - smoothstep(0.0, 0.05, night));
    float shore = (1.0 - smoothstep(0.012, 0.085, Rw.z)) * rvK;
    skyRef = mix(skyRef, horizonC*0.42, shore*0.8);
    deep = mix(deep, mix(vec3(0.028,0.052,0.046), vec3(0.055,0.090,0.078), hC), rvK);
    skyRef = mix(skyRef, vec3(dot(skyRef, vec3(0.2126,0.7152,0.0722))), 0.5*rvK);
    float fresW = 0.02 + 0.98*pow(1.0 - max(dot(N,V),0.0), 5.0);
    vec3 col = mix(deep, skyRef, clamp(mix(0.12 + fres*0.35, fresW*0.45, rvK), 0.0, 0.55));
    float glExp = mix(620.0, 70.0, smoothstep(120.0, 2600.0, vDist));
    float glAmp = mix(0.9, 0.1, smoothstep(120.0, 2600.0, vDist));
    float glint = pow(max(dot(reflect(-sunDir, N), V), 0.0), glExp);
    glint *= 0.45 + 0.7*vnoise(p*1.7 + vec2(time*0.9, -time*0.7));
    col += sunColor*glint*glAmp*(1.0 - night);
    col += vec3(0.9,0.6,0.3)*night*fres*(hC*0.7+0.3)*0.1;
    float f = 1.0 - exp(-fogDensity*fogDensity*vDist*vDist);
    col = mix(col, fogColor, clamp(f, 0.0, 1.0));
    fragData = vec4(col, 1.0);
    VERSE_FS_FINAL(fragData);
}
