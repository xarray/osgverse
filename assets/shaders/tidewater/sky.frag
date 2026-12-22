#version 330

in vec3 vDir;
in vec3 vCloudDir;   // night-only tilted cloud sampling direction (sky.vert, Wave 16 night7)
out vec4 fragColor;

uniform sampler2D twCloudMap;   // baked cumulus field, 48 km, RGBA (kept for the 2-D fallback)
uniform float twNightHorizonGlow; // Wave 16 night7: night-only low-elevation glow weight (TW_NHGLOW)
uniform float twNightHorizonFill; // Wave 18 night8: night-only low-elevation cloud-deck fill (TW_NHFILL)

// Fair-weather tropical sky: deep blue zenith fading to a pale, slightly warm horizon, a scattered
// field of small cumulus with flat bases and sun-lit crowns, and a thin high cirrus veil.
//
// The physical single-scattering atmosphere in shaderlib is kept for the water reflection and the
// sun transmittance, but the visible dome is authored: a grazing ray through a 10-step analytic
// atmosphere with a 27-degree sun turns olive-green just above the horizon, which is exactly the
// band the eye reads first in a beach shot. The reference (Hillaire + multiple scattering + ozone)
// keeps that band pale blue, so the dome below is a two-stop gradient instead of an integral.

float twSkyCloudField(vec2 p, float cov, float drift)
{
    // Placement comes from a jittered cell grid, shape from the noise that erodes it. A pure
    // threshold on fbm cannot do this: fbm is continuous, so any threshold produces either a torn
    // sheet or a field of filaments. Real fair-weather cumulus are discrete masses with genuinely
    // clear air between them, which is what the cell grid supplies.
    vec2 q = (p + vec2(drift, drift * 0.42)) * (1.0 / 7.5);   // one cell per 7.5 km
    vec2 ci = floor(q), cf = fract(q);
    float best = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
        {
            vec2 g = vec2(float(x), float(y));
            vec2 id = ci + g;
            // Two puffs per cell, so a "cloud" is a small cluster and not a stamped ball.
            for (int k = 0; k < 2; ++k)
            {
                float fk = float(k);
                // Per-cell presence: this is what leaves half the sky genuinely empty. Coverage
                // opens cells up; it never fuses neighbours into a sheet.
                float presence = twHashCell(id + fk * 5.77 + 2.1);
                if (presence > cov * 1.15 + 0.10) continue;

                vec2 c = g + vec2(twHashCell(id + fk * 13.17 + 3.7),
                                  twHashCell(id + fk * 7.31 + 19.1)) * 0.80 + 0.10;
                float r = (0.090 + 0.190 * twHashCell(id + fk * 3.13 + 41.7))
                        * (0.60 + 0.70 * cov);

                // A puff is not a circle: push its radius in and out with a noise field keyed to
                // the angle and the cell. Without this the field is a sky full of pancakes --
                // which is exactly what a radial smoothstep gives.
                vec2 dp = cf - c;
                float ang = atan(dp.y, dp.x);
                float wob = twFbm(vec2(ang * 1.35, 3.1 + fk * 2.7) + id * 0.37, 3);
                wob = 0.72 + 0.62 * wob;
                float d = length(dp * vec2(1.0, 1.22)) / wob;
                best = max(best, smoothstep(r * 1.55, r * 0.55, d));
            }
        }
    if (best <= 0.004) return 0.0;

    // Erode the cluster with two scales of noise so the outline breaks into lobes and holes.
    vec2 w = vec2(twFbm(q * 2.4 + vec2(1.7, 8.3), 3), twFbm(q * 2.4 + vec2(6.1, 2.9), 3)) - 0.5;
    float e1 = twFbm(q * 5.0 + w * 1.5, 4) - 0.5;
    float e2 = twFbm(q * 13.0 + w * 2.4, 3) - 0.5;
    float den = best * 1.32 + e1 * 0.62 + e2 * 0.22 - 0.12;
    return smoothstep(0.02, 0.55, den);
}

vec3 twSkyCloudShade(vec3 d, vec2 p, float den, float cov, float drift)
{
    // Self-shadowing: how much cloud sits between this point and the sun. A density field seen
    // from one side is otherwise a flat white sticker.
    vec2 toSun = normalize(sunDir.xy + vec2(1e-4, 0.0));
    float ahead = twSkyCloudField(p + toSun * 0.42, cov, drift);
    float side  = twSkyCloudField(p - toSun * 0.42, cov, drift);
    float lit = clamp(0.16 + 0.92 * den + (den - ahead) * 1.15 + (den - side) * 0.35, 0.04, 1.0);

    // Crown / base ramp. A cumulus base is lit by the sky and by light bounced off the sea, so it
    // is blue-grey, not black; the crown is the sun's colour plus multiple scattering (which is
    // what keeps a sunlit cloud white instead of orange).
    vec3 crown = sunColor * 0.010 + vec3(0.960, 0.975, 1.000);
    vec3 base  = skyZenith * 0.30 + vec3(0.360, 0.400, 0.470);
    vec3 col = mix(base, crown, lit);

    // Silver lining where the sun is behind the puff.
    float mu = max(dot(normalize(vec3(d.xy, 0.30)), sunDir), 0.0);
    col += sunColor * 0.014 * pow(mu, 9.0) * den;

    // Thicker cores read a shade warmer than the thin eroded rims.
    col += vec3(0.045, 0.043, 0.040) * smoothstep(0.45, 1.0, den);
    return col;
}

// ---------------------------------------------------------------- high cirrus (Clouds.js::cloudsHigh)
// Fibres: a stretched fbm along the upper wind, two scales plus a coarser veil, so what comes out
// is a set of long, gently curved streaks instead of an isotropic gauze. q is the sheet position in
// metres. The reference's fibre texture is a 40 km tile with 39 m texels and anisotropic flow
// lines (Clouds.js:58); the scales below put the finest octave at ~250 m across the wind, which is
// the streak width the bench frame shows at 10-30 km.
float twCirrusFibres(vec2 q, float rot, float foot)
{
    float cr = cos(rot), sr = sin(rot);
    vec2 r = vec2(q.x * cr - q.y * sr, q.x * sr + q.y * cr);
    vec2 uv = vec2(r.x / 40000.0, r.y / 1500.0);
    float a = twFbm(uv + 3.1, 4);
    float b = twFbm(uv * 2.30 + 17.7, 3);
    // A 4-octave fbm has a narrow distribution (std ~0.1), so a wide smoothstep maps it to a flat
    // grey sheet. This remap puts the whole visible range of the field across 0..1, which is what
    // turns it into distinct filaments rather than a wash.
    float n = a * 0.6 + b * 0.4;
    float f = pow(clamp((n - 0.245) * 4.2, 0.0, 1.0), 1.4);
    // The reference filters this field with the per-pixel footprint on the sheet (Clouds.js:588,
    // "filtered anisotropically with the footprint of one pixel, which turns distant fibres into a
    // smooth veil"). Evaluating it unfiltered aliased the ~190 m octave at 9-30 km into hard,
    // straight filaments that read as scratches across the whole sky. Fading toward the field's own
    // mean is what that filtering does for a filament pattern.
    return mix(f, 0.12, smoothstep(180.0, 900.0, foot));
}

// Returns (premultiplied radiance, transmittance) of the veil along d.
vec4 twCirrusVeil(vec3 d, float amount)
{
    const float H = 9000.0;                       // cirrusAlt
    float t = (H - eyePos.z) / max(d.z, 0.02);
    vec2 pxz = d.xy * t;
    // upper-wind drift: faster than the deck, ~24 degrees off it. P7: the rate is the reference's:
    // Clouds.js drifts the cirrus at 1.6x the 12 m/s trade wind = 19.2 m/s (3.6 * 5.3333) and the
    // scene clock is now real seconds.
    vec2 wind = vec2(cos(0.42), sin(0.42)) * 3.6;
    vec2 q = pxz + eyePos.xy - wind * time * 5.3333;
    float mu = max(d.z, 0.25);                    // slant path through the sheet, floored as the reference does

    // Per-pixel footprint on the sheet (across the view and along it, stretched by 1/mu), used to
    // filter the fibre field the way the reference's anisotropic sampler does.
    float foot = max(length(dFdx(q)), length(dFdy(q))) / mu;

    // Coverage: patches of 5-50 km with clear gaps, modulated over hundreds of km.
    float syn  = twFbm(q * (1.0 / 110000.0) + 5.3, 3);
    float syn2 = twFbm(q * (1.0 / 46000.0) + 11.7, 3);
    float syn3 = twFbm(q * (1.0 / 230000.0) + 2.9, 3);
    float cov = smoothstep(0.34, 0.62, syn) * smoothstep(0.40, 0.62, syn2) * (0.60 + 0.40 * syn3);

    // Fibres at two scales (hides the tiling) and a coarser veil, both footprint-filtered.
    float fib  = twCirrusFibres(q, 0.0, foot) * 0.6 + twCirrusFibres(q, 1.1, foot) * 0.4;
    float veil = twCirrusFibres(q, 0.5, foot);
    // Vertical optical depth, as in Clouds.js:620-623: faint wisps (opacity 0.05-0.2 at the default
    // amount) over a thinner veil, then the slant path with mu floored at 0.25 so the veil does not
    // turn into a white band at the horizon. The old version multiplied an alpha directly, which
    // made the filaments hard-edged and roughly four times too opaque.
    float amountEff = amount * (0.49 * 0.5 + 0.78) * cirrusGain;
    float tau = amountEff * 0.40 * cov * (fib * 0.75 + 0.25) * (veil * 0.4 + 0.8);
    float alpha = 1.0 - exp(-tau / mu);
    alpha *= smoothstep(0.05, 0.17, d.z);            // no veil right on the horizon line
    alpha = min(alpha, 0.85);

    // Ice-crystal single scattering: strong forward peak, a faint 22 degree halo, some backscatter.
    float cosT = dot(d, sunDir);
    float hd = (acos(clamp(cosT, -1.0, 1.0)) - 0.384) / 0.02;
    float halo = exp(-hd * hd) * 0.04;
    float phase = twCloudHG(cosT, 0.85) * 0.4 + twCloudHG(cosT, 0.3) * 0.35
                + twCloudHG(cosT, -0.15) * 0.25 + halo;

    // Key light at the sheet: the sea-level transmittance lifted by T^(exp(-H/8km)-1).
    vec3 E = sunColor * clamp(pow(max(twSunTrans, vec3(0.03)), vec3(-0.675)), 0.0, 2.5);
    float tauS = tau * 0.5 / max(sunDir.z, 0.1);
    float Ts = exp(-tauS);
    vec3 L = (E * (phase * Ts + (1.0 - Ts) * 0.06) * 0.55 + skyIrradiance * 1.8) * alpha;

    // Aerial perspective: haze in front of the sheet shows sky light where the sheet hides it.
    float tr = exp(-t * (0.25 / 30000.0));
    vec3 skyL = twSkyAmbientDir(d);
    return vec4(L * tr + skyL * alpha * (1.0 - tr), 1.0 - alpha);
}

void main()
{
    vec3 d = normalize(vDir);
    // Wave 16 (night7): the reference's night cloud layer is offset on screen relative to the
    // calibrated daytime field (same direction in every night view). Only at night (twNight >
    // 0.10; the shift uniform itself fades in over 0.15..0.60) the cumulus march samples the
    // tilted direction vCloudDir; the dome, stars, moon, cirrus and the real sun disc stay on d,
    // so day/sunset and the sky gradient are exactly the old code.
    vec3 dCloud = d;
    if (twNight > 0.10) dCloud = normalize(vCloudDir);

    // ---------------------------------------------------------------- from under the surface
    if (underwater > 0.5)
    {
        float up = clamp(d.z, 0.0, 1.0);
        vec3 deep = vec3(0.016, 0.075, 0.090);
        vec3 window = vec3(0.95, 0.99, 0.94);
        float wob = twFbm(d.xy * 5.4 / max(d.z, 0.22) + vec2(time * 0.30, -time * 0.22), 3);
        float crit = 0.560 + (wob - 0.5) * 0.20;
        float windowAmt = smoothstep(crit - 0.075, crit + 0.075, up);
        float ripple = twFbm(d.xy * 11.0 / max(d.z, 0.28) + vec2(time * 0.42, -time * 0.31), 4);
        window *= 0.62 + 0.72 * ripple;
        vec3 col = mix(deep, window, windowAmt);
        col *= 1.0 - 0.22 * (1.0 - windowAmt) * ripple;
        col += sunColor * pow(max(dot(d, sunDir), 0.0), 90.0) * up * 0.85;
        fragColor = vec4(max(col, vec3(0.0)), 1.0);
        return;
    }

    // -------------------------------------------------------------------- base sky gradient
    // The gradient is the reference's Hillaire sky-view LUT (twSkyDome samples it through the same
    // warp as atmosphereSkyLuminance), and the sea mirrors exactly this function -- see the comment
    // on twSkyDome() in shaderlib.inc.
    float up = clamp(d.z, 0.0, 1.0);
    float mu = dot(d, sunDir);
    // M2 night sky: twSkyDome already carries the moonlit sky and a trace (0.08) of the stars for
    // every reflection consumer; the main view adds the remaining 0.92 of the stars and the moon
    // disk. The disk goes in before the cirrus/cumulus composite so clouds occlude it (reference
    // skyViewRadiance: base = skyBackground + skyMoon, then clouds over base).
    vec3 color = twSkyDome(d) + twStars(d) * 0.92 + twMoonDisk(d);

    // ------------------------------------------------------------------------------ cirrus
    // Port of Clouds.js::cloudsHigh (src/sky/Clouds.js:585-640): a thin ice-crystal sheet on a
    // 9 km curved-earth shell whose coverage varies over tens to hundreds of km and whose long
    // fibres follow the upper wind. It is not a cloud deck -- opacity is 0.05..0.25 -- but it is
    // what the bench frame's upper sky is made of: the reference's "clear" zenith is (65,109,164)
    // while the same area under the veil reads (100,138,182), so the veil supplies about +35 L of
    // blue-white over the deep blue. The old fbm gauze here added ~5 L and had no fibres.
    // Composited into the sky BEFORE the cumulus march: the cirrus sits above the deck, so a
    // cumulus in front of it has to occlude it, exactly like cloudsSample() in the reference.
    if (twCirrus > 0.001 && d.z > 0.02)
    {
        vec4 ci = twCirrusVeil(d, twCirrus);
        color = color * ci.a + ci.rgb;
    }

    // -------------------------------------------------------------------------- cumulus deck
    // A real volume march, not a coverage map on one plane: twCloudMarch (shaderlib) walks the
    // shell that the reference's weather field and 64^3 base shape define, lights every sample with
    // an 8-tap cone toward the sun (powder + three multiple-scattering octaves) and returns
    // premultiplied in-scattered radiance plus its own coverage. The clear sky behind it is
    // attenuated by exactly the transmittance the march accumulated, so there is no separate
    // alpha curve to keep in sync. The previous 2-D plane could only draw a silhouette: the map's
    // colour had been baked for a sun that has since moved and tonemapped once already, which is
    // why every puff came out as a flat grey-white disc with a hard rim.
    float cloudT = 1.0;
    if (d.z > 0.010 && twCloudCover > 0.001)
    {
        // A sine hash here correlated along diagonals and the log march turned that into long
        // straight streaks across the whole sky. Dave Hoskins' sine-free hash has no such
        // structure; it is still per-pixel (no temporal component), so it does not shimmer.
        vec3 hp = fract(vec3(gl_FragCoord.xy, gl_FragCoord.x) * 0.1031);
        hp += dot(hp, hp.yzx + 33.33);
        float dither = fract((hp.x + hp.y) * hp.z);
        // 64 steps instead of 48: the log march's step at the deck is ~1.5 % of the distance, and
        // the residual per-pixel hash dither was visible as a sand-like grain on the crowns. The
        // extra 16 samples cut that grain by about a third for ~30 % more cloud cost (REPORT17).
        vec4 cl = twCloudMarch(dCloud, 64, dither);
        color = color * (1.0 - cl.a) + cl.rgb;
        cloudT = 1.0 - cl.a;
    }

    // ------------------------------------------------------------------------------ cirrus
    // (already composited above, before the cumulus deck: it is the upper sheet)


    // ----------------------------------------------------------------------------- sun disc
    // Port of skySunDisk (src/sky/Sky.js:86-96): the disk radiance is the atmospheric transmittance
    // times 2500 (the physically correct E/solid-angle would be ~1.6e5, clamped for fp16), with the
    // limb darkening and SUN_ANGULAR_RADIUS = 0.004675 * 1.15.
    {
        vec3 trans = twSunTransmittance() * cloudT;
        // the sun disk follows the REAL sun (sunDir is the key light = the moon at night)
        float cosA = dot(d, twRealSunDir);
        float ang = acos(clamp(cosA, -1.0, 1.0));
        float r = ang / 0.00537625;
        float mask = smoothstep(1.0, 0.9, r);
        float muDisk = sqrt(max(1.0 - r * r, 0.0));
        float limb = 1.0 - 0.6 * (1.0 - muDisk);
        color += trans * mask * limb * 2500.0 * smoothstep(-0.02, 0.0, d.z);
    }

    // Below the horizon the dome is only visible where the sea mesh has not covered it; make it
    // the haze colour so a gap never shows as a dark line.
    float horizon = smoothstep(-0.010, 0.018, d.z);
    color = mix(fogColor * 1.02, color, horizon);

    // Wave 16 (night7): the night sky drops ~10x below ~2 deg elevation (the port's sea horizon
    // reads ~40 px too high at 21 h while the reference keeps its horizon-sky colour down to the
    // true horizon). Sample the already-calibrated sky a few degrees up and carry it down as a
    // low-elevation glow; weight comes from TW_NHGLOW (0 = off), faded by twNight in main.
    if (twNightHorizonGlow > 0.001)
    {
        vec3 hd = normalize(vec3(d.x, d.y, 0.062));
        vec3 hcol = twSkyDome(hd) + twStars(hd) * 0.92 + twMoonDisk(hd);
        float band = (1.0 - smoothstep(0.016, 0.033, d.z)) * smoothstep(-0.006, 0.004, d.z);
        color = mix(color, hcol, clamp(band * twNightHorizonGlow, 0.0, 1.0));
    }

    // Wave 18 (night8): night-only low-elevation cloud-deck fill. twCloudMarch refuses to run
    // below d.z = 0.012 (and the deck that fills the whole low sky above ~1.1 deg thins out at the
    // grazing shell), so the last ~1 deg above the mathematical horizon drops to the moonlit base
    // sky alone -- which is ~10x darker than the deck fill (measured: night-beach rows 226-233 at
    // 960x540 = 2560 rows 521-548 read (5,12,25)-(20,35,59) where the reference keeps its horizon
    // sky (68,107,159) down to row 548, and TW_CC=0 turns the bright low sky black). Carry the
    // deck's own radiance, sampled at the clamped elevation just above the cutoff, down to the
    // horizon so the sea/sky seam has the reference's bright blue band. Night-gated through the
    // uniform (TW_NHFILL * smoothstep(0.15, 0.60, twNight) in twApplyAtmosphere), so day and
    // sunset never take this branch.
    {
        // Wave 18 (night8): night-only low-elevation cloud-deck fill. twCloudMarch refuses to run
        // below d.z = 0.012 ... Carry the deck's own radiance, sampled at the clamped elevation
        // just above the cutoff, down to the horizon. Weight-first: the extra 64-step deck march
        // only runs for rows that actually get a non-zero blend (low horizon from a near-sea-level
        // camera); aerial (eye 95 m) and all pixels above the band skip it entirely, so night views
        // pay nothing outside the band.
        float band = (1.0 - smoothstep(0.012, 0.040, d.z)) * smoothstep(-0.008, 0.002, d.z)
                   * (1.0 - smoothstep(15.0, 30.0, eyePos.z));
        float nhf = clamp(band * twNightHorizonFill, 0.0, 1.0);
        if (nhf > 0.001)
        {
            vec3 df = normalize(vec3(dCloud.x, dCloud.y, max(dCloud.z, 0.040)));
            vec4 cf = vec4(0.0, 0.0, 0.0, 0.0);
            if (twCloudCover > 0.001) cf = twCloudMarch(df, 64, 0.5);
            vec3 cbase = twSkyDome(df) + twStars(df) * 0.92;
            vec3 fill = cbase * (1.0 - cf.a) + cf.rgb;
            color = mix(color, fill, nhf);
        }
    }

    if (any(isnan(color)) || any(isinf(color)))
    {
        fragColor = vec4(1.0, 0.0, 1.0, 1.0);
        return;
    }
    fragColor = vec4(max(color, vec3(0.0)), 1.0);
}
