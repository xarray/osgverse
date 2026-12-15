// ============================================================================ physical atmosphere
//
// A direct port of the reference project's sky: src/sky/Atmosphere.js (Hillaire 2020, "A Scalable
// and Production Ready Sky and Atmosphere Rendering Technique"). The reference builds three LUTs
// with compute shaders -- transmittance (256x64), multiple scattering (32x32) and sky view
// (192x108) -- and every sky query (sky shader, environment cube, water reflection, aerial haze) is
// a bilinear lookup in the sky-view LUT. This file runs the same three kernels on the CPU once and
// uploads the sky-view LUT as a GL texture; the shaders then use the reference's own sampling warp
// (see twSkyDome() in shaderlib.inc).
//
// Why the CPU: the local build is a single-shot C++ demo that already ships all of its bakes as raw
// files. The static LUTs (transmittance, multi-scatter) do not depend on the sun or the camera, and
// the sky-view LUT only has to be rebuilt when the sun actually moves (the reference rebuilds it on
// the same condition). 192x108x32 samples is well under a millisecond-scale cost in C++.
//
// Every constant below is copied from Atmosphere.js, not tuned:
//   Rayleigh coefficients  5.802e-3, 13.558e-3, 33.1e-3 /km   (line 64)
//   Mie scattering         3.996e-3 /km, extinction 4.440e-3   (lines 65-66)
//   ozone absorption       0.650e-3, 1.881e-3, 0.085e-3 /km    (line 67)
//   scale heights          8 km Rayleigh, 1.2 km Mie           (lines 60-61)
//   ozone profile          max(0, 1 - |h-25|/15)               (line 62)
//   planet / atmosphere    6360 / 6460 km                      (lines 21-22)
//   SUN_ILLUMINANCE        11.0 scene units                    (line 24)
//   ground albedo          (0.06, 0.08, 0.10)                  (line 115)
//   mie G                  0.8                                 (line 113)
//   LUT sizes              256x64, 32x32, 192x108              (lines 27-29)
//   view height            RG + quantise(cameraY + 0.5)        (lines 471-477)
#ifndef TW_ATMOSPHERE_INC
#define TW_ATMOSPHERE_INC

#include <osg/Image>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/Vec3>
#include <osg/Notify>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace twAtmo
{
const double RG = 6360.0;                 // planet radius, km   Atmosphere.js:21
const double RT = 6460.0;                 // top of atmosphere, km Atmosphere.js:22
const double SUN_ILLUMINANCE = 11.0;      // Atmosphere.js:24
const double GROUND_ALBEDO[3] = { 0.06, 0.08, 0.10 };   // Atmosphere.js:115
const double MIE_G = 0.8;                 // Atmosphere.js:113
const double LOG_STEP = 0.01980262729617971;  // log(1.02), Atmosphere.js:30

const int TRANS_W = 256, TRANS_H = 64;    // Atmosphere.js:27
const int MS_RES = 32;                    // Atmosphere.js:28
const int SV_W = 192, SV_H = 108;         // Atmosphere.js:29

// Texture unit for the sky-view LUT. Units 0-25 and 30 are taken by the scene materials
// (textures.inc TU_* and the ocean's scene copy), so 26 is the first free one.
const int TEX_UNIT = 26;

const double PI = 3.14159265358979323846;

struct C3
{
    double r, g, b;
    C3() : r(0), g(0), b(0) {}
    C3(double a, double d, double c) : r(a), g(d), b(c) {}
    explicit C3(double a) : r(a), g(a), b(a) {}
};
inline C3 operator+(const C3& a, const C3& b) { return C3(a.r + b.r, a.g + b.g, a.b + b.b); }
inline C3 operator-(const C3& a, const C3& b) { return C3(a.r - b.r, a.g - b.g, a.b - b.b); }
inline C3 operator*(const C3& a, const C3& b) { return C3(a.r * b.r, a.g * b.g, a.b * b.b); }
inline C3 operator*(const C3& a, double s) { return C3(a.r * s, a.g * s, a.b * s); }
inline C3 operator*(double s, const C3& a) { return a * s; }
inline C3 operator/(const C3& a, double s) { return a * (1.0 / s); }
inline C3 operator/(const C3& a, const C3& b) { return C3(a.r / b.r, a.g / b.g, a.b / b.b); }
inline C3& operator+=(C3& a, const C3& b) { a.r += b.r; a.g += b.g; a.b += b.b; return a; }
inline C3& operator*=(C3& a, const C3& b) { a.r *= b.r; a.g *= b.g; a.b *= b.b; return a; }
inline C3 cexp(const C3& a) { return C3(std::exp(a.r), std::exp(a.g), std::exp(a.b)); }
inline C3 cmax(const C3& a, const C3& b)
{
    return C3(std::max(a.r, b.r), std::max(a.g, b.g), std::max(a.b, b.b));
}
inline double maxComp(const C3& a) { return std::max(a.r, std::max(a.g, a.b)); }
inline bool finite3(const C3& a)
{
    return std::isfinite(a.r) && std::isfinite(a.g) && std::isfinite(a.b);
}

struct V3
{
    double x, y, z;
    V3() : x(0), y(0), z(0) {}
    V3(double a, double b, double c) : x(a), y(b), z(c) {}
};
inline V3 operator+(const V3& a, const V3& b) { return V3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline V3 operator-(const V3& a, const V3& b) { return V3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline V3 operator*(const V3& a, double s) { return V3(a.x * s, a.y * s, a.z * s); }
inline double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double length(const V3& a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(const V3& a)
{
    const double l = length(a);
    return (l > 1e-12) ? a * (1.0 / l) : V3(0, 1, 0);
}

struct Medium
{
    C3 rayScat;
    double mieScat;
    C3 extinction;
    C3 scattering;
};

// Atmosphere.js:59-71
inline Medium medium(double hKm)
{
    const double rayDensity = std::exp(-hKm / 8.0);
    const double mieDensity = std::exp(-hKm / 1.2);
    const double ozoneDensity = std::max(0.0, 1.0 - std::fabs(hKm - 25.0) / 15.0);
    Medium m;
    m.rayScat = C3(5.802e-3, 13.558e-3, 33.1e-3) * rayDensity;
    m.mieScat = 3.996e-3 * mieDensity;
    const double mieExt = 4.440e-3 * mieDensity;
    const C3 ozoneAbs(0.650e-3 * ozoneDensity, 1.881e-3 * ozoneDensity, 0.085e-3 * ozoneDensity);
    m.extinction = m.rayScat + C3(mieExt) + ozoneAbs;
    m.scattering = m.rayScat + C3(m.mieScat);
    return m;
}

// Atmosphere.js:88-96 -- nearest positive ray/sphere intersection, -1 when there is none.
// The WGSL select chain returns t0 when t0 > 0, else t1 when t1 > 0, else -1: t1-first would return
// the planet's *far* side for a downward ray (8000 km through the ground) and overflow the density.
inline double raySphereNearest(const V3& ro, const V3& rd, double radius)
{
    const double b = dot(ro, rd);
    const double c = dot(ro, ro) - radius * radius;
    const double disc = b * b - c;
    if (disc < 0.0) return -1.0;
    const double sq = std::sqrt(std::max(disc, 0.0));
    const double t0 = -b - sq;
    const double t1 = -b + sq;
    if (t0 > 0.0) return t0;
    if (t1 > 0.0) return t1;
    return -1.0;
}

struct Data
{
    std::vector<float> trans;     // TRANS_W x TRANS_H, rgba (a unused)
    std::vector<float> multi;     // MS_RES x MS_RES
    std::vector<float> sky;       // SV_W x SV_H
    V3 sunDir;                    // the real sun, reference Y-up
    double viewHeightKm = RG + 0.004;
    bool staticReady = false;
    bool valid = false;

    // Values read back by the reference from its GPU kernels (Atmosphere.js:514-523) and consumed
    // by App.applyAtmosphereReadback(): these drive sun colour, ambient and fog there too.
    C3 sunTransmittance;          // irradiance transmittance at the sun direction
    C3 skyIrradiance;             // cosine-weighted hemisphere mean of the sky radiance (E / PI)
    C3 horizon;                   // average sky radiance just above the horizon
    C3 zenith;                    // sky radiance straight up
    // M1 Environment SH9: cosine-convolved irradiance / PI of the CLEAR sky (the cloud deck's share
    // is added analytically in twSkyAmbient), in the port's local z-up frame with the basis
    // Y0=1, Y1=up, Y2=x, Y3=y, Y4=x*up, Y5=y*up, Y6=3up^2-1, Y7=x*y, Y8=x^2-y^2 (see twSkyAmbient).
    // Reference: src/sky/Environment.js:171-248 (9 coefficients read by hookEnvDiffuse).
    C3 envSH[9];
};

static Data g_data;
static osg::ref_ptr<osg::Texture2D> g_skyViewTex;
static osg::ref_ptr<osg::Image> g_skyViewImage;

// ---------------------------------------------------------------- LUT sampling (Atmosphere.js:74-85)
inline void transmittanceUV(double r, double mu, double& u, double& v)
{
    const double H = std::sqrt(RT * RT - RG * RG);
    const double rho = std::sqrt(std::max(r * r - RG * RG, 0.0));
    const double disc = r * r * (mu * mu - 1.0) + RT * RT;
    const double d = std::max(0.0, -r * mu + std::sqrt(std::max(disc, 0.0)));
    const double dMin = RT - r;
    const double dMax = rho + H;
    const double xMu = (d - dMin) / (dMax - dMin);
    const double xR = rho / H;
    u = (xMu + 0.5 / TRANS_W) * (double(TRANS_W) / (TRANS_W + 1));
    v = (xR + 0.5 / TRANS_H) * (double(TRANS_H) / (TRANS_H + 1));
}

inline C3 bilinear(const std::vector<float>& tex, int w, int h, double u, double v)
{
    // normalized (u,v) -> texel coords at texel centres, clamped, like smpLinearClamp
    const double x = std::min(double(w) - 1.0, std::max(0.0, u * w - 0.5));
    const double y = std::min(double(h) - 1.0, std::max(0.0, v * h - 0.5));
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const double fx = x - x0, fy = y - y0;
    C3 out;
    const float* p00 = &tex[(size_t(y0) * w + x0) * 4];
    const float* p10 = &tex[(size_t(y0) * w + x1) * 4];
    const float* p01 = &tex[(size_t(y1) * w + x0) * 4];
    const float* p11 = &tex[(size_t(y1) * w + x1) * 4];
    double c0, c1, c2;
    {
        const double a = p00[0] * (1 - fx) + p10[0] * fx;
        const double b = p01[0] * (1 - fx) + p11[0] * fx;
        c0 = a * (1 - fy) + b * fy;
    }
    {
        const double a = p00[1] * (1 - fx) + p10[1] * fx;
        const double b = p01[1] * (1 - fx) + p11[1] * fx;
        c1 = a * (1 - fy) + b * fy;
    }
    {
        const double a = p00[2] * (1 - fx) + p10[2] * fx;
        const double b = p01[2] * (1 - fx) + p11[2] * fx;
        c2 = a * (1 - fy) + b * fy;
    }
    out.r = c0; out.g = c1; out.b = c2;
    return out;
}

inline C3 sampleTransmittance(double r, double mu)
{
    double u, v;
    transmittanceUV(r, mu, u, v);
    return bilinear(g_data.trans, TRANS_W, TRANS_H, u, v);
}

// Atmosphere.js:182-186
inline C3 sampleMultiScatter(double r, double cosSun)
{
    const double u = cosSun * 0.5 + 0.5;
    const double v = (r - RG) / (RT - RG);
    const double su = u * double(MS_RES - 1) / MS_RES + 0.5 / MS_RES;
    const double sv = v * double(MS_RES - 1) / MS_RES + 0.5 / MS_RES;
    return bilinear(g_data.multi, MS_RES, MS_RES, su, sv);
}

// ---------------------------------------------------------------- static LUTs (Atmosphere.js:224-338)
static void buildTransmittance()
{
    g_data.trans.assign(size_t(TRANS_W) * TRANS_H * 4, 0.0f);
    int bad = 0;
    const double H = std::sqrt(RT * RT - RG * RG);
    for (int py = 0; py < TRANS_H; ++py)
    {
        for (int px = 0; px < TRANS_W; ++px)
        {
            const double ux = (px + 0.5) / TRANS_W;
            const double uy = (py + 0.5) / TRANS_H;
            const double xMu = (ux - 0.5 / TRANS_W) * (double(TRANS_W) / (TRANS_W - 1));
            const double xR = (uy - 0.5 / TRANS_H) * (double(TRANS_H) / (TRANS_H - 1));
            const double rho = xR * H;
            const double r = std::sqrt(rho * rho + RG * RG);
            const double dMin = RT - r;
            const double dMax = rho + H;
            const double d = dMin + xMu * (dMax - dMin);
            double mu = (d == 0.0) ? 1.0
                                   : (H * H - rho * rho - d * d) / (2.0 * r * d);
            mu = std::min(1.0, std::max(-1.0, mu));

            const V3 ro(0.0, r, 0.0);
            const V3 rd(std::sqrt(std::max(1.0 - mu * mu, 0.0)), mu, 0.0);
            const double tMax = raySphereNearest(ro, rd, RT);
            const int steps = 40;
            const double dt = tMax / steps;
            C3 od;
            for (int i = 0; i < steps; ++i)
            {
                const double t = (i + 0.5) * dt;
                const V3 p = ro + rd * t;
                const double h = length(p) - RG;
                od += medium(h).extinction * dt;
            }
            const C3 T = cexp(C3(-od.r, -od.g, -od.b));
            if (!finite3(T)) ++bad;
            float* dst = &g_data.trans[(size_t(py) * TRANS_W + px) * 4];
            dst[0] = (float)T.r; dst[1] = (float)T.g; dst[2] = (float)T.b; dst[3] = 1.0f;
        }
    }
    if (bad) OSG_NOTICE << "[Tidewater] atmosphere: transmittance non-finite texels " << bad << std::endl;
}

static void buildMultiScatter()
{
    g_data.multi.assign(size_t(MS_RES) * MS_RES * 4, 0.0f);
    int bad = 0, badTsun = 0;
    const int SQ = 8;
    const double isoPhase = 1.0 / (4.0 * PI);
    for (int py = 0; py < MS_RES; ++py)
    {
        for (int px = 0; px < MS_RES; ++px)
        {
            const double uvx = ((px + 0.5) / MS_RES - 0.5 / MS_RES) * (double(MS_RES) / (MS_RES - 1));
            const double uvy = ((py + 0.5) / MS_RES - 0.5 / MS_RES) * (double(MS_RES) / (MS_RES - 1));
            const double cosSun = uvx * 2.0 - 1.0;
            const double r = RG + std::min(0.999, std::max(0.001, uvy)) * (RT - RG);
            const V3 sunDir = normalize(V3(0.0, cosSun, -std::sqrt(std::max(1.0 - cosSun * cosSun, 0.0))));
            const V3 ro(0.0, r, 0.0);

            C3 Lsum, fmsSum;
            for (int i = 0; i < SQ * SQ; ++i)
            {
                const double ii = (i % SQ + 0.5) / SQ;
                const double jj = (i / SQ + 0.5) / SQ;
                const double theta = ii * 2.0 * PI;
                const double phi = std::acos(1.0 - jj * 2.0);
                const V3 rd(std::cos(theta) * std::sin(phi), std::cos(phi), std::sin(theta) * std::sin(phi));

                const double tBottom = raySphereNearest(ro, rd, RG);
                const double tTop = raySphereNearest(ro, rd, RT);
                const bool hitGround = tBottom > 0.0;
                const double tMax = hitGround ? tBottom : tTop;
                const int steps = 20;
                const double dt = tMax / steps;
                C3 throughput(1.0, 1.0, 1.0);
                    C3 L, fms;
                for (int s = 0; s < steps; ++s)
                {
                    const double t = (s + 0.3) * dt;
                    const V3 p = ro + rd * t;
                    const double pr = length(p);
                    const Medium m = medium(pr - RG);
                    const V3 up = p * (1.0 / pr);
                    const double cosSunP = dot(up, sunDir);
                    const C3 Tsun = sampleTransmittance(pr, cosSunP);
                    if (!finite3(Tsun)) ++badTsun;
                    const double shadowT = raySphereNearest(p, sunDir, RG);
                    const double earthShadow = (shadowT > 0.0) ? 0.0 : 1.0;
                    const C3 S = Tsun * (m.scattering * (earthShadow * isoPhase));
                    const C3 Tstep = cexp(C3(-m.extinction.r * dt, -m.extinction.g * dt, -m.extinction.b * dt));
                    const C3 ext = cmax(m.extinction, C3(1e-6));
                    L += throughput * ((S - S * Tstep) / ext);
                    fms += throughput * ((m.scattering - m.scattering * Tstep) / ext);
                    throughput *= Tstep;
                }
                if (hitGround)
                {
                    const V3 p = ro + rd * tMax;
                    const V3 up = normalize(p);
                    const double cosS = dot(up, sunDir);
                    const C3 Tsun = sampleTransmittance(RG, cosS);
                    L += Tsun * (throughput * (std::max(cosS, 0.0) * (1.0 / PI)))
                       * C3(GROUND_ALBEDO[0], GROUND_ALBEDO[1], GROUND_ALBEDO[2]);
                }
                Lsum += L * (4.0 * PI / double(SQ * SQ));                fmsSum += fms * (4.0 * PI / double(SQ * SQ));
            }
            const C3 Lin = Lsum * isoPhase;
            const C3 fmsAvg = fmsSum * isoPhase;
            // fmsAvg can reach 1 for a very thick low-altitude path; 1/(1-fms) then has no
            // multiple-scattering series left to sum. The reference shader would produce inf there
            // too but its sky-view step multiplies by an earth-shadow factor that can be 0, and
            // inf*0 = NaN on the GPU as well; clamping keeps the LUT finite.
            C3 denom = C3(1.0) - fmsAvg;
            if (denom.r < 1e-3) denom.r = 1e-3;
            if (denom.g < 1e-3) denom.g = 1e-3;
            if (denom.b < 1e-3) denom.b = 1e-3;
            C3 Lms = Lin / denom;
            if (!finite3(Lms)) { Lms = C3(0.0); ++bad; }
            float* dst = &g_data.multi[(size_t(py) * MS_RES + px) * 4];
            dst[0] = (float)Lms.r; dst[1] = (float)Lms.g; dst[2] = (float)Lms.b; dst[3] = 1.0f;
        }
    }
    if (bad) OSG_NOTICE << "[Tidewater] atmosphere: multi-scatter non-finite texels " << bad
                        << " (bad Tsun " << badTsun << ")" << std::endl;
    g_data.staticReady = true;
}

// ---------------------------------------------------------------- sky-view LUT (Atmosphere.js:341-428)
static void buildSkyView()
{
    g_data.sky.assign(size_t(SV_W) * SV_H * 4, 0.0f);
    int bad = 0;

    const double viewH = g_data.viewHeightKm;
    const double vHorizon = std::sqrt(std::max(viewH * viewH - RG * RG, 0.0));
    const double beta = std::acos(vHorizon / viewH);
    const double zenithHorizonAngle = PI - beta;

    const double sunCosZ = g_data.sunDir.y;
    const double sunSinZ = std::sqrt(std::max(1.0 - sunCosZ * sunCosZ, 0.0));
    const V3 sunDir(sunSinZ, sunCosZ, 0.0);

    for (int py = 0; py < SV_H; ++py)
    {
        for (int px = 0; px < SV_W; ++px)
        {
            const double uvx = (px + 0.5) / SV_W;
            const double uvy = (py + 0.5) / SV_H;
            const double u = (uvx - 0.5 / SV_W) * (double(SV_W) / (SV_W - 1));
            const double v = (uvy - 0.5 / SV_H) * (double(SV_H) / (SV_H - 1));

            double vzA;
            if (v < 0.5)
            {
                double c = v * 2.0;
                c = 1.0 - c;
                c = c * c;
                c = 1.0 - c;
                vzA = zenithHorizonAngle * c;
            }
            else
            {
                double c = v * 2.0 - 1.0;
                c = c * c;
                vzA = zenithHorizonAngle + beta * c;
            }

            const double cosViewZenith = std::cos(vzA);
            const double sinViewZenith = std::sin(vzA);
            const double cu = u * u;
            const double lightViewCos = -(cu * 2.0 - 1.0);
            const double lightViewSin = std::sqrt(std::max(1.0 - lightViewCos * lightViewCos, 0.0));

            const V3 rd(sinViewZenith * lightViewCos, cosViewZenith, sinViewZenith * lightViewSin);
            const V3 ro(0.0, viewH, 0.0);

            const double tBottom = raySphereNearest(ro, rd, RG);
            const double tTop = raySphereNearest(ro, rd, RT);
            const double tMax = (tBottom > 0.0) ? tBottom : tTop;
            const int steps = 32;
            const double cosTheta = dot(rd, sunDir);
            const double rayPhase = 3.0 / (16.0 * PI) * (cosTheta * cosTheta + 1.0);
            const double g = MIE_G;
            const double g2 = g * g;
            // Cornette-Shanks
            const double miePhase = 3.0 / (8.0 * PI) * ((1.0 - g2) * (cosTheta * cosTheta + 1.0))
                                  / ((g2 + 2.0) * std::pow(std::max(g2 + 1.0 - g * cosTheta * 2.0, 1e-4), 1.5));

            C3 throughput(1.0, 1.0, 1.0);
            C3 L;
            for (int i = 0; i < steps; ++i)
            {
                const double t0 = double(i) / steps;
                const double t1 = double(i + 1) / steps;
                const double ta = t0 * t0 * tMax;
                const double tb = t1 * t1 * tMax;
                const double t = ta + (tb - ta) * 0.3;
                const double dt = tb - ta;
                const V3 p = ro + rd * t;
                const double pr = length(p);
                const Medium m = medium(pr - RG);
                const V3 up = p * (1.0 / pr);
                const double cosSunP = dot(up, sunDir);
                const C3 Tsun = sampleTransmittance(pr, cosSunP);
                const double shadowT = raySphereNearest(p, sunDir, RG);
                const double earthShadow = (shadowT > 0.0) ? 0.0 : 1.0;
                const C3 ms = sampleMultiScatter(pr, cosSunP);
                const C3 phaseScat = m.rayScat * rayPhase + C3(m.mieScat * miePhase);
                const C3 S = Tsun * (phaseScat * earthShadow) + ms * m.scattering;
                const C3 Tstep = cexp(C3(-m.extinction.r * dt, -m.extinction.g * dt, -m.extinction.b * dt));
                const C3 ext = cmax(m.extinction, C3(1e-6));
                L += throughput * ((S - S * Tstep) / ext);
                throughput *= Tstep;
            }
            const C3 out = L * SUN_ILLUMINANCE;
            float* dst = &g_data.sky[(size_t(py) * SV_W + px) * 4];
            if (!finite3(out)) { ++bad; dst[0] = dst[1] = dst[2] = 0.0f; dst[3] = 1.0f; continue; }
            dst[0] = (float)out.r; dst[1] = (float)out.g; dst[2] = (float)out.b; dst[3] = 1.0f;
        }
    }
    if (bad) OSG_NOTICE << "[Tidewater] atmosphere: sky-view non-finite texels " << bad << std::endl;
}

// Atmosphere.js:197-216 -- bilinear lookup in the sky-view LUT for a reference-Y-up direction.
static C3 skyLuminance(const V3& dir)
{
    const double viewH = g_data.viewHeightKm;
    const double vHorizon = std::sqrt(std::max(viewH * viewH - RG * RG, 0.0));
    const double beta = std::acos(vHorizon / viewH);
    const double zenithHorizonAngle = PI - beta;
    const double viewZenithAngle = std::acos(std::min(1.0, std::max(-1.0, dir.y)));

    const double vCoordA = (1.0 - std::sqrt(std::max(1.0 - viewZenithAngle / zenithHorizonAngle, 0.0))) * 0.5;
    const double vCoordB = std::sqrt(std::max((viewZenithAngle - zenithHorizonAngle) / beta, 0.0)) * 0.5 + 0.5;
    const double v = (viewZenithAngle < zenithHorizonAngle) ? vCoordA : vCoordB;

    const double sunHx = g_data.sunDir.x, sunHz = g_data.sunDir.z;
    const double sl = std::max(std::sqrt(sunHx * sunHx + sunHz * sunHz), 1e-12);
    const double dhx = dir.x, dhz = dir.z;
    const double dl = std::max(std::sqrt(dhx * dhx + dhz * dhz), 1e-12);
    const double lightViewCos = (sunHx / sl) * (dhx / dl) + (sunHz / sl) * (dhz / dl);
    const double u = std::sqrt(std::min(1.0, std::max(0.0, lightViewCos * -0.5 + 0.5)));

    const double su = u * double(SV_W - 1) / SV_W + 0.5 / SV_W;
    const double sv = v * double(SV_H - 1) / SV_H + 0.5 / SV_H;
    return bilinear(g_data.sky, SV_W, SV_H, su, sv);
}

// ---------------------------------------------------------------- derived readbacks (Atmosphere.js:431-465)
static void buildDerived()
{
    const Data& D = g_data;
    // Sun transmittance at sea level for the current sun direction.
    g_data.sunTransmittance = sampleTransmittance(RG + 0.001, D.sunDir.y);

    // Cosine-weighted hemisphere integral of the sky radiance, N = 16 (Atmosphere.js:442-452).
    C3 sum;
    const int N = 16;
    for (int i = 0; i < N * N; ++i)
    {
        const double a = (i % N + 0.5) / N;
        const double b = (i / N + 0.5) / N;
        const double r = std::sqrt(b);
        const double phi = a * 2.0 * PI;
        const V3 dir(r * std::cos(phi), std::sqrt(std::max(1.0 - b, 0.0)), r * std::sin(phi));
        sum += skyLuminance(dir);
    }
    g_data.skyIrradiance = sum / double(N * N);

    // Horizon colour: average around the horizon at y = 0.03 (Atmosphere.js:456-462).
    C3 hs;
    for (int i = 0; i < 16; ++i)
    {
        const double phi = i * (2.0 * PI / 16.0);
        hs += skyLuminance(normalize(V3(std::cos(phi), 0.03, std::sin(phi))));
    }
    g_data.horizon = hs / 16.0;
    g_data.zenith = skyLuminance(V3(0.0, 1.0, 0.0));

    // ---- M1: Environment SH9 of the clear sky ------------------------------------------------
    // Environment.js integrates the rendered sky+cloud cube with a 32^2-per-face SH kernel and folds
    // the cosine lobe (A = 1, 2/3, 1/4) into the stored coefficients; hookEnvDiffuse then evaluates
    // the 9-term polynomial. The port has no cube pass, but it does have the same sky-view LUT that
    // the dome samples, so the clear-sky half is integrated here on the CPU over the upper hemisphere
    // (Fibonacci, 512 directions, uniform in solid angle; the below-horizon half is ~0 in the
    // reference cube: its env SH down is ~0.005). The cloud deck's contribution is added in
    // twSkyAmbient() from the reference's Environment SH readbacks (see the comment there).
    // Basis is evaluated in the port's local z-up frame; a local direction d maps to the reference's
    // Y-up frame as (-d.x, d.z, d.y), the same mapping twSkyDome() uses for the LUT.
    {
        C3 acc[9];
        const int SH_N = 512;
        const double w = (2.0 * PI) / double(SH_N);
        for (int i = 0; i < SH_N; ++i)
        {
            const double z = (i + 0.5) / double(SH_N);
            const double r = std::sqrt(std::max(1.0 - z * z, 0.0));
            const double phi = double(i) * 2.399963229728653;
            const V3 dl(r * std::cos(phi), r * std::sin(phi), z);
            const V3 dr(-dl.x, dl.z, dl.y);
            const C3 L = skyLuminance(dr);
            const double Y[9] = { 0.282095,
                                  0.488603 * dl.z, 0.488603 * dl.x, 0.488603 * dl.y,
                                  1.092548 * dl.x * dl.z, 1.092548 * dl.y * dl.z,
                                  0.315392 * (3.0 * dl.z * dl.z - 1.0),
                                  1.092548 * dl.x * dl.y,
                                  0.546274 * (dl.x * dl.x - dl.y * dl.y) };
            for (int k = 0; k < 9; ++k) acc[k] += L * (Y[k] * w);
        }
        const double A[9] = { 1.0, 0.6666667, 0.6666667, 0.6666667,
                              0.25, 0.25, 0.25, 0.25, 0.25 };
        for (int k = 0; k < 9; ++k)
        {
            g_data.envSH[k] = acc[k] * A[k];
            if (!finite3(g_data.envSH[k])) g_data.envSH[k] = C3(0, 0, 0);
        }
    }
    if (!finite3(g_data.skyIrradiance)) g_data.skyIrradiance = C3(0, 0, 0);
    if (!finite3(g_data.horizon)) g_data.horizon = C3(0, 0, 0);
    if (!finite3(g_data.zenith)) g_data.zenith = C3(0, 0, 0);
    if (!finite3(g_data.sunTransmittance)) g_data.sunTransmittance = C3(0, 0, 0);
}

// ---------------------------------------------------------------- texture upload
static osg::Texture2D* texture()
{
    if (!g_skyViewTex)
    {
        g_skyViewTex = new osg::Texture2D;
        g_skyViewTex->setTextureSize(SV_W, SV_H);
        g_skyViewTex->setInternalFormat(GL_RGBA16F_ARB);
        g_skyViewTex->setSourceFormat(GL_RGBA);
        g_skyViewTex->setSourceType(GL_FLOAT);
        g_skyViewTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        g_skyViewTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        g_skyViewTex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
        g_skyViewTex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
        // Same NPOT trap as the HDR target: without this OSG uploads 192x108 as 128x64 and the
        // shader's (u,v) no longer address the LUT it was generated for.
        g_skyViewTex->setResizeNonPowerOfTwoHint(false);
        g_skyViewTex->setUnRefImageDataAfterApply(false);
    }
    return g_skyViewTex.get();
}

static void uploadSkyView()
{
    osg::Texture2D* tex = texture();
    // A fresh osg::Image each rebuild: osg::Texture only re-uploads when its image object changes
    // (or dirtyTextureObject() is called), and swapping the object is the one path that cannot be
    // skipped by a stale internal "already applied" flag.
    g_skyViewImage = new osg::Image;
    g_skyViewImage->allocateImage(SV_W, SV_H, 1, GL_RGBA, GL_FLOAT);
    g_skyViewImage->setInternalTextureFormat(GL_RGBA16F_ARB);
    if (g_skyViewImage->data())
        std::memcpy(g_skyViewImage->data(), g_data.sky.data(),
                    size_t(SV_W) * SV_H * 4 * sizeof(float));
    tex->setImage(g_skyViewImage.get());
    tex->setTextureSize(SV_W, SV_H);
    tex->dirtyTextureObject();
    // TW_DUMPLUT=<path.png>: write the LUT itself, so a shading artifact can be told apart from a
    // LUT-generation artifact instead of being guessed at through the dome.
    if (const char* dp = std::getenv("TW_DUMPLUT"))
    {
        osg::ref_ptr<osg::Image> img = new osg::Image;
        img->allocateImage(SV_W, SV_H, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        unsigned char* d = img->data();
        for (int i = 0; i < SV_W * SV_H; ++i)
        {
            for (int c = 0; c < 3; ++c)
            {
                float v = std::max(g_data.sky[(size_t)i * 4 + c], 0.0f);
                v = std::pow(v, 1.0f / 2.2f);
                d[(size_t)i * 4 + c] = (unsigned char)(std::min(255.0f, v * 255.0f));
            }
            d[(size_t)i * 4 + 3] = 255;
        }
        if (osgDB::writeImageFile(*img, dp))
            OSG_NOTICE << "[Tidewater] sky-view LUT dumped: " << dp << std::endl;
    }
}

// ---------------------------------------------------------------- driver
static double sunAngle(const V3& a, const V3& b)
{
    double d = dot(a, b);
    d = std::min(1.0, std::max(-1.0, d));
    return std::acos(d);
}

// Rebuild everything for a reference-Y-up sun direction and a camera height (m). The reference
// quantises the height the same way (Atmosphere.js:471-477) so the sky does not flicker while the
// camera bobs.
static void generate(const V3& sunDirRef, double cameraY)
{
    g_data.sunDir = normalize(sunDirRef);

    const double y = std::max(0.5, cameraY + 0.5);
    const double yq = (y < 100.0)
        ? std::round(y / 2.0) * 2.0
        : std::exp(std::round(std::log(y) / LOG_STEP) * LOG_STEP);
    g_data.viewHeightKm = RG + std::max(0.001, yq / 1000.0);

    if (!g_data.staticReady)
    {
        buildTransmittance();
        buildMultiScatter();
    }
    buildSkyView();
    buildDerived();
    uploadSkyView();
    g_data.valid = true;

    // Clear-sky SH9 evaluated at the zenith (for verification against the reference Environment SH).
    // Local z-up basis: Y0=0.282095, Y1(up)=0.488603, Y6(up)=0.315392*(3-1)=0.630784, Y8(up)=0.
    const C3 eUp = g_data.envSH[0] * 0.282095 + g_data.envSH[1] * 0.488603
                 + g_data.envSH[6] * 0.630784;
    OSG_NOTICE << "[Tidewater] atmosphere: sun(" << g_data.sunDir.x << "," << g_data.sunDir.y
               << "," << g_data.sunDir.z << ") viewH=" << g_data.viewHeightKm
               << "  sunT=(" << g_data.sunTransmittance.r << "," << g_data.sunTransmittance.g
               << "," << g_data.sunTransmittance.b << ")"
               << "  E/pi=(" << g_data.skyIrradiance.r << "," << g_data.skyIrradiance.g
               << "," << g_data.skyIrradiance.b << ")"
               << "  horizon=(" << g_data.horizon.r << "," << g_data.horizon.g
               << "," << g_data.horizon.b << ")"
               << "  envSHup=(" << eUp.r << "," << eUp.g << "," << eUp.b << ")" << std::endl;
}

// localSunDir is the scene's z-up direction toward the sun; the reference's atmosphere is Y-up, and
// the world mapping is P_local = (-x_ref, z_ref, y_ref), so the reference direction is the inverse.
static void ensure(const osg::Vec3& localSunDir, float cameraY)
{
    const V3 ref(-localSunDir.x(), localSunDir.z(), localSunDir.y());
    if (!g_data.valid || sunAngle(ref, g_data.sunDir) > 0.004)
    {
        generate(ref, cameraY);
        return;
    }
    // the view height changes with the camera; quantised, so only crossing a 2 m step rebuilds
    const double y = std::max(0.5, double(cameraY) + 0.5);
    const double yq = (y < 100.0)
        ? std::round(y / 2.0) * 2.0
        : std::exp(std::round(std::log(y) / LOG_STEP) * LOG_STEP);
    const double vh = RG + std::max(0.001, yq / 1000.0);
    if (std::fabs(vh - g_data.viewHeightKm) > 1e-9)
    {
        g_data.viewHeightKm = vh;
        buildSkyView();
        buildDerived();
        uploadSkyView();
    }
}

inline const Data& data() { return g_data; }

} // namespace twAtmo

#endif
