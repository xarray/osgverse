// Preetham daylight sky + sun disk, ported from three.js' Sky (the client's
// day preset uses the same model) and adapted to the osgVerse Z-up world.
// Output is linear HDR: the pipeline's exposure and tone mapping stages finish
// the image, so no gamma is applied here.
uniform vec3 sunDir;        // unit vector TOWARDS the sun (world, Z up)
uniform float turbidity;
uniform float rayleigh;
uniform float mieCoefficient;
uniform float mieDirectionalG;
uniform float skyGain;
uniform vec3 groundColor;   // lower hemisphere stand-in (city/ground bounce)
uniform float night;        // 0 by day, 1 at night (city sky glow amount)
uniform vec3 glowLow;       // horizon sky glow radiance
uniform vec3 glowHigh;      // zenith sky glow radiance

VERSE_FS_IN vec3 vSkyDir;
VERSE_FS_OUT vec4 fragData;

const float PI = 3.141592653589793;
const vec3 UP = vec3(0.0, 0.0, 1.0);
// Atmospheric depths in metres (three.js Sky.js: 8.4 km Rayleigh, 1.25 km Mie).
// Without them the optical depth is ~1 and the whole dome renders black.
const float RAYLEIGH_ZENITH_LENGTH = 8.4E3;
const float MIE_ZENITH_LENGTH = 1.25E3;
const vec3 TOTAL_RAYLEIGH = vec3(5.804542996261093E-6, 1.3562911419845635E-5, 3.0265902468824876E-5);
const vec3 MIE_CONST = vec3(1.8399918514433978E14, 2.7798023919660528E14, 4.0790479543861094E14);
const float CUTOFF_ANGLE = 1.6110731556870734;
const float STEEPNESS = 1.5;
const float SUN_EE = 1000.0;
const float SUN_ANGULAR_COS = 0.999956676946448443553574619906976478926848692873900859324;

float sunIntensity(float zenithAngleCos)
{
    zenithAngleCos = clamp(zenithAngleCos, -1.0, 1.0);
    return SUN_EE * max(0.0, 1.0 - pow(2.718281828459045, -((CUTOFF_ANGLE - acos(zenithAngleCos)) / STEEPNESS)));
}

vec3 totalMie(float T)
{
    float c = (0.2 * T) * 10E-18;
    return 0.434 * c * MIE_CONST;
}

float rayleighPhase(float cosTheta)
{
    return (3.0 / (16.0 * PI)) * (1.0 + pow(cosTheta, 2.0));
}

float hgPhase(float cosTheta, float g)
{
    float g2 = pow(g, 2.0);
    float inv = 1.0 / pow(max(1.0 - 2.0 * g * cosTheta + g2, 0.0001), 1.5);
    return (1.0 / (4.0 * PI)) * ((1.0 - g2) * inv);
}

void main()
{
    vec3 direction = normalize(vSkyDir);
    vec3 sun = normalize(sunDir);

    float zenithAngle = acos(max(0.0, dot(UP, direction)));
    float inverse = 1.0 / (cos(zenithAngle) +
                           0.15 * pow(93.885 - ((zenithAngle * 180.0) / PI), -1.253));
    float sR = RAYLEIGH_ZENITH_LENGTH * inverse;
    float sM = MIE_ZENITH_LENGTH * inverse;

    vec3 betaR = TOTAL_RAYLEIGH * rayleigh;
    vec3 betaM = totalMie(turbidity) * mieCoefficient;
    vec3 Fex = exp(-(betaR * sR + betaM * sM));

    float cosTheta = dot(direction, sun);
    float rPhase = rayleighPhase(cosTheta * 0.5 + 0.5);
    vec3 betaRTheta = betaR * rPhase;
    float mPhase = hgPhase(cosTheta, mieDirectionalG);
    vec3 betaMTheta = betaM * mPhase;

    float sunE = sunIntensity(dot(sun, UP));
    vec3 ratio = (betaRTheta + betaMTheta) / max(betaR + betaM, vec3(1e-12));
    vec3 Lin = pow(sunE * ratio * (1.0 - Fex), vec3(1.5));
    Lin *= mix(vec3(1.0), pow(sunE * ratio * Fex, vec3(0.5)),
               clamp(pow(1.0 - dot(UP, sun), 5.0), 0.0, 1.0));

    vec3 L0 = vec3(0.1) * Fex;
    float sundisk = smoothstep(SUN_ANGULAR_COS, SUN_ANGULAR_COS + 0.00002, cosTheta);
    L0 += (sunE * 19000.0 * Fex) * sundisk;

    vec3 color = (Lin + L0) * 0.04 + vec3(0.0, 0.0003, 0.00075);
    color = pow(color, vec3(1.0 / 1.2));  // Preetham's own display curve

    // A little forward-scatter halo so the sun is visible through bloom-off frames.
    float halo = pow(clamp(cosTheta, 0.0, 1.0), 900.0) * 0.5
               + pow(clamp(cosTheta, 0.0, 1.0), 60.0) * 0.02;
    color += vec3(1.0, 0.93, 0.82) * halo;

    // Below the horizon the analytic dome keeps the horizon radiance all the
    // way to the nadir; replace it with the city's own bounce colour so the
    // lower hemisphere does not light metal and paint like a bright sky.
    float below = smoothstep(0.0, -0.10, direction.z);
    color = mix(color, groundColor, below);

    color *= skyGain;
    // N11 city sky glow: light-polluted horizon brighter than the zenith.
    if (night > 0.0)
    {
        float h = exp(-max(direction.z, 0.0) * 2.2);
        color += mix(glowHigh, glowLow, h) * night;
    }
    fragData = vec4(max(color, vec3(0.0)), 1.0);
    VERSE_FS_FINAL(fragData);
}
