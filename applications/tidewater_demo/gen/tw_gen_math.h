// tw_gen_math.h
// Faithful C++17 port of Tidewater's terrain math.
//
// Reference JavaScript (verbatim source of truth):
//   reference/src/util/Noise.js               -- mulberry32 / Noise2D
//   reference/src/world/terrain/TerrainNoise.js -- softRamp / erosionNoise / sampleGrid /
//                                                 upsample2 / boxBlur / hash2 / sincos
//   reference/src/world/terrain/IslandShape.js  -- ridgeEnvelope / SEA_STACKS / PATHS /
//                                                 polylineDistance
//   reference/src/world/WorldLayout.js          -- WORLD constants
//
// Numeric discipline: everything that JS computes as a JS number is computed here as double,
// in exactly the same operation order; the only places values are narrowed are the Float32Array
// / Uint8Array stores the JS pipeline performs, and those are reproduced explicitly.

#ifndef TW_GEN_MATH_H
#define TW_GEN_MATH_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace twGen
{
    constexpr double PI = 3.14159265358979323846; // Math.PI
    constexpr double TAU = PI * 2.0;

    inline double clampD( double x, double a, double b ) { return std::min( b, std::max( a, x ) ); }
    inline double lerp( double a, double b, double t ) { return a + ( b - a ) * t; }

    inline double smoothstep( double a, double b, double x )
    {
        const double t = std::min( 1.0, std::max( 0.0, ( x - a ) / ( b - a ) ) );
        return t * t * ( 3 - 2 * t );
    }

    // Math.round: floor( x + 0.5 ) (V8 semantics, including the negative half cases we never hit)
    inline double jsRound( double x ) { return std::floor( x + 0.5 ); }

    inline double clamp01( double x ) { return clampD( x, 0.0, 1.0 ); }

    // ------------------------------------------------------------------ mulberry32
    struct Mulberry32
    {
        uint32_t a;
        explicit Mulberry32( uint32_t seed ) : a( seed ) {}

        double next()
        {
            a = a + 0x6D2B79F5u;
            uint32_t t = a;
            t = ( t ^ ( t >> 15 ) ) * ( t | 1u );
            t = t ^ ( t + ( t ^ ( t >> 7 ) ) * ( t | 61u ) );
            return (double)( t ^ ( t >> 14 ) ) / 4294967296.0;
        }
    };

    // ------------------------------------------------------------------ Noise2D
    struct Noise2D
    {
        std::array<uint8_t, 512> perm;
        std::array<float, 512> grad; // Float32Array in JS

        explicit Noise2D( uint32_t seed )
        {
            Mulberry32 rand( seed );
            uint8_t p[256];
            for ( int i = 0; i < 256; ++i ) p[i] = (uint8_t)i;
            for ( int i = 255; i > 0; --i )
            {
                const int j = (int)std::floor( rand.next() * ( i + 1 ) );
                const uint8_t t = p[i]; p[i] = p[j]; p[j] = t;
            }
            for ( int i = 0; i < 512; ++i ) perm[i] = p[i & 255];
            for ( int i = 0; i < 256; ++i )
            {
                const double a = ( rand.next() * PI ) * 2.0;
                grad[i * 2] = (float)std::cos( a );
                grad[i * 2 + 1] = (float)std::sin( a );
            }
        }

        // gradient noise, roughly in [-1, 1]
        double noise( double x, double y ) const
        {
            const double xi = std::floor( x ), yi = std::floor( y );
            const double xf = x - xi, yf = y - yi;
            const int X = ( (int)xi ) & 255, Y = ( (int)yi ) & 255;
            const uint8_t* pm = perm.data();
            const float* g = grad.data();
            const int h00 = pm[X + pm[Y]], h10 = pm[X + 1 + pm[Y]];
            const int h01 = pm[X + pm[Y + 1]], h11 = pm[X + 1 + pm[Y + 1]];
            const double d00 = (double)g[h00 * 2] * xf + (double)g[h00 * 2 + 1] * yf;
            const double d10 = (double)g[h10 * 2] * ( xf - 1 ) + (double)g[h10 * 2 + 1] * yf;
            const double d01 = (double)g[h01 * 2] * xf + (double)g[h01 * 2 + 1] * ( yf - 1 );
            const double d11 = (double)g[h11 * 2] * ( xf - 1 ) + (double)g[h11 * 2 + 1] * ( yf - 1 );
            const double u = xf * xf * xf * ( xf * ( xf * 6 - 15 ) + 10 );
            const double v = yf * yf * yf * ( yf * ( yf * 6 - 15 ) + 10 );
            const double a = d00 + ( d10 - d00 ) * u;
            const double b = d01 + ( d11 - d01 ) * u;
            return ( a + ( b - a ) * v ) * 1.414;
        }

        double fbm( double x, double y, int octaves = 5, double lacunarity = 2.0, double gain = 0.5 ) const
        {
            double sum = 0, amp = 1, freq = 1, norm = 0;
            for ( int i = 0; i < octaves; ++i )
            {
                sum += noise( x * freq + i * 17.13, y * freq - i * 9.71 ) * amp;
                norm += amp;
                amp *= gain;
                freq *= lacunarity;
            }
            return sum / norm;
        }

        double ridged( double x, double y, int octaves = 5 ) const
        {
            double sum = 0, amp = 0.5, freq = 1, prev = 1;
            for ( int i = 0; i < octaves; ++i )
            {
                double n = 1 - std::abs( noise( x * freq + i * 31.7, y * freq + i * 11.3 ) );
                n *= n;
                sum += n * amp * prev;
                prev = n;
                amp *= 0.5;
                freq *= 2.03;
            }
            return sum;
        }
    };

    // ------------------------------------------------------------------ integer hash
    // integer lattice hash -> [0, 1): Math.imul semantics via uint32 wrap-around
    inline double hash2( int i, int j, int s )
    {
        uint32_t h = (uint32_t)i * 374761393u;
        h += (uint32_t)j * 668265263u;
        h += (uint32_t)s * 1274126177u;
        h = ( h ^ ( h >> 13 ) ) * 1274126177u;
        h ^= h >> 16;
        return (double)h / 4294967296.0;
    }

    // 0 below 0, quadratic fillet up to 2k, then linear (x - k)
    inline double softRamp( double x, double k )
    {
        return x <= 0 ? 0.0 : ( x < 2 * k ? x * x / ( 4 * k ) : x - k );
    }

    // cos / sin with ~1e-4 absolute error (range reduced polynomial); JS stores into _sc[0], _sc[1]
    inline void sincosT( double a, double& rc, double& rs )
    {
        a -= TAU * std::floor( a / TAU + 0.5 ); // Math.round( a / TAU )
        const double h = a * 0.5;
        const double h2 = h * h;
        const double s = h * ( 1 - h2 * ( 1.0 / 6 - h2 * ( 1.0 / 120 - h2 * ( 1.0 / 5040 - h2 / 362880 ) ) ) );
        const double c = 1 - h2 * ( 0.5 - h2 * ( 1.0 / 24 - h2 * ( 1.0 / 720 - h2 / 40320 ) ) );
        rc = 1 - 2 * s * s;
        rs = 2 * s * c;
    }

    // ------------------------------------------------------------------ erosion noise
    struct ErosionParams
    {
        static constexpr int octaves = 5;
        static constexpr double cell = 160;
        static constexpr double amp = 36;
        static constexpr double gain = 0.5;
        static constexpr double lac = 2;
        static constexpr double slope = 1.1;
        static constexpr double branch = 1.0;
        static constexpr double maxSlope = 0.9;
    };

    inline double erosionNoise( double x, double z, double gx, double gz,
                               int octaves = ErosionParams::octaves,
                               double cell0 = ErosionParams::cell,
                               double amp0 = ErosionParams::amp )
    {
        double h = 0, hx = 0, hz = 0;
        double a = amp0, cs = cell0;
        const double R2 = 1.5625;
        for ( int o = 0; o < octaves; ++o )
        {
            double sx = gx + hx * ErosionParams::branch, sz = gz + hz * ErosionParams::branch;
            const double sl = std::sqrt( sx * sx + sz * sz );
            if ( sl > ErosionParams::maxSlope )
            {
                sx *= ErosionParams::maxSlope / sl;
                sz *= ErosionParams::maxSlope / sl;
            }

            const double dx = sz * ErosionParams::slope, dz = -sx * ErosionParams::slope;
            const double px = x / cs, pz = z / cs;
            const double ix = std::floor( px ), iz = std::floor( pz );
            const double fx = px - ix, fz = pz - iz;
            double v = 0, vx = 0, vz = 0, wt = 0;
            for ( int j = -1; j <= 1; ++j ) for ( int i = -1; i <= 1; ++i )
            {
                const int cx = (int)( ix + i ), cz = (int)( iz + j );
                const double ox = fx - i - 0.25 - hash2( cx, cz, 11 + o ) * 0.5;
                const double oz = fz - j - 0.25 - hash2( cx, cz, 57 + o ) * 0.5;
                const double d2 = ox * ox + oz * oz;
                if ( d2 >= R2 ) continue;
                const double q = 1 - d2 / R2;
                const double w = q * q * q;
                double sc, ss;
                sincosT( ( ox * dx + oz * dz ) * TAU, sc, ss );
                v += sc * w;
                vx -= ss * dx * w;
                vz -= ss * dz * w;
                wt += w;
            }

            if ( wt > 1e-6 ) { v /= wt; vx /= wt; vz /= wt; }
            else v = 1;

            const double vm = std::exp( -3.4 * ( dx * dx + dz * dz ) );
            h += a * ( v - vm );
            hx += a * vx * TAU / cs;
            hz += a * vz * TAU / cs;
            a *= ErosionParams::gain;
            cs /= ErosionParams::lac;
        }
        return h * 0.5;
    }

    // ------------------------------------------------------------------ resampling
    // bilinear sample of a grid whose texel centres are at o + (i + 0.5) * t
    inline double sampleGrid( const float* g, int n, double o, double t, double x, double z )
    {
        double fx = ( x - o ) / t - 0.5, fz = ( z - o ) / t - 0.5;
        fx = fx < 0 ? 0 : ( fx > n - 1.001 ? n - 1.001 : fx );
        fz = fz < 0 ? 0 : ( fz > n - 1.001 ? n - 1.001 : fz );
        const int i = (int)fx, j = (int)fz;
        const double tx = fx - i, tz = fz - j;
        const long k = (long)j * n + i;
        return ( (double)g[k] * ( 1 - tx ) + (double)g[k + 1] * tx ) * ( 1 - tz )
             + ( (double)g[k + n] * ( 1 - tx ) + (double)g[k + n + 1] * tx ) * tz;
    }

    inline void catmullW( double t, double w[4] )
    {
        const double t2 = t * t, t3 = t2 * t;
        w[0] = -0.5 * t3 + t2 - 0.5 * t;
        w[1] = 1.5 * t3 - 2.5 * t2 + 1;
        w[2] = -1.5 * t3 + 2 * t2 + 0.5 * t;
        w[3] = 0.5 * t3 - 0.5 * t2;
    }

    inline void linearW( double t, double w[4] )
    {
        w[0] = 0; w[1] = 1 - t; w[2] = t; w[3] = 0;
    }

    // Upsample an n x n grid by 2 (texel centres aligned as in sampleGrid) with Catmull-Rom
    // (interpolating) or bilinear filtering. Separable; result is a Float32Array in JS.
    inline std::vector<float> upsample2( const std::vector<float>& src, int n, bool cubic )
    {
        const int m = n * 2;
        std::vector<float> tmp( (size_t)m * n );
        std::vector<float> out( (size_t)m * m );
        double W0[4], W1[4];
        if ( cubic ) { catmullW( 0.75, W0 ); catmullW( 0.25, W1 ); }
        else { linearW( 0.75, W0 ); linearW( 0.25, W1 ); }
        auto clampI = [n]( int i ) -> int { return i < 0 ? 0 : ( i >= n ? n - 1 : i ); };
        for ( int j = 0; j < n; ++j )
        {
            const long row = (long)j * n;
            for ( int i = 0; i < m; ++i )
            {
                const int base = ( i & 1 ) ? ( ( i - 1 ) >> 1 ) : ( ( i >> 1 ) - 1 );
                const double* w = ( i & 1 ) ? W1 : W0;
                const double v = (double)src[row + clampI( base - 1 )] * w[0]
                               + (double)src[row + clampI( base )] * w[1]
                               + (double)src[row + clampI( base + 1 )] * w[2]
                               + (double)src[row + clampI( base + 2 )] * w[3];
                tmp[(size_t)j * m + i] = (float)v;
            }
        }
        for ( int j = 0; j < m; ++j )
        {
            const int base = ( j & 1 ) ? ( ( j - 1 ) >> 1 ) : ( ( j >> 1 ) - 1 );
            const double* w = ( j & 1 ) ? W1 : W0;
            const long r0 = (long)clampI( base - 1 ) * m, r1 = (long)clampI( base ) * m;
            const long r2 = (long)clampI( base + 1 ) * m, r3 = (long)clampI( base + 2 ) * m;
            const long oo = (long)j * m;
            for ( int i = 0; i < m; ++i )
            {
                const double v = (double)tmp[r0 + i] * w[0] + (double)tmp[r1 + i] * w[1]
                               + (double)tmp[r2 + i] * w[2] + (double)tmp[r3 + i] * w[3];
                out[oo + i] = (float)v;
            }
        }
        return out;
    }

    // separable box blur (radius r texels), in place via a temp buffer
    inline std::vector<float> boxBlur( const std::vector<float>& src, int w, int h, int r )
    {
        std::vector<float> tmp( (size_t)w * h );
        std::vector<float> out( (size_t)w * h );
        const double inv = 1.0 / ( 2 * r + 1 );
        for ( int j = 0; j < h; ++j )
        {
            const long o = (long)j * w;
            double acc = 0;
            for ( int k = -r; k <= r; ++k ) acc += (double)src[o + std::min( w - 1, std::max( 0, k ) )];
            for ( int i = 0; i < w; ++i )
            {
                tmp[o + i] = (float)( acc * inv );
                acc += (double)src[o + std::min( w - 1, i + r + 1 )] - (double)src[o + std::max( 0, i - r )];
            }
        }
        for ( int i = 0; i < w; ++i )
        {
            double acc = 0;
            for ( int k = -r; k <= r; ++k ) acc += (double)tmp[std::min( h - 1, std::max( 0, k ) ) * (long)w + i];
            for ( int j = 0; j < h; ++j )
            {
                out[(long)j * w + i] = (float)( acc * inv );
                acc += (double)tmp[std::min( h - 1, j + r + 1 ) * (long)w + i]
                     - (double)tmp[std::max( 0, j - r ) * (long)w + i];
            }
        }
        return out;
    }

    // ------------------------------------------------------------------ island shape
    struct RidgePoint { double x, z, h, w; };

    inline std::vector<std::vector<RidgePoint>> buildRidges()
    {
        std::vector<std::vector<RidgePoint>> R;
        auto add = [&R]( std::vector<RidgePoint> poly )
        {
            for ( RidgePoint& p : poly ) if ( p.w < 0 ) p.w = 2.5 * p.h + 50;
            R.push_back( poly );
        };
        // main east-west divide with the summit north of the bay
        add( { { -480, -360, 40, -1 }, { -380, -410, 110, -1 }, { -250, -460, 150, -1 },
               { -120, -495, 178, -1 }, { -35, -510, 215, -1 }, { 50, -495, 176, -1 },
               { 150, -470, 168, -1 }, { 270, -430, 124, -1 }, { 400, -360, 60, -1 },
               { 470, -320, 25, -1 } } );
        // west headland spur
        add( { { -250, -460, 140, -1 }, { -262, -340, 100, -1 }, { -272, -200, 66, -1 },
               { -278, -70, 48, 120 }, { -274, 60, 36, 100 }, { -264, 165, 20, 70 } } );
        // east headland spur
        add( { { 150, -470, 155, -1 }, { 240, -340, 108, -1 }, { 284, -190, 70, -1 },
               { 294, -50, 50, 125 }, { 294, 80, 36, 105 }, { 290, 190, 18, 70 } } );
        // central spur behind the village
        add( { { -35, -505, 195, -1 }, { -15, -410, 138, -1 }, { 8, -330, 80, 180 },
               { 22, -275, 38, 110 } } );
        // minor spurs framing the valley
        add( { { -150, -485, 160, -1 }, { -135, -370, 104, -1 }, { -118, -280, 44, 120 } } );
        add( { { 105, -485, 162, -1 }, { 140, -370, 110, -1 }, { 162, -275, 42, 120 } } );
        // north spurs
        add( { { -110, -500, 170, -1 }, { -160, -640, 110, -1 }, { -200, -770, 38, -1 } } );
        add( { { 50, -495, 168, -1 }, { 115, -630, 112, -1 }, { 165, -765, 38, -1 } } );
        add( { { -380, -410, 100, -1 }, { -440, -560, 56, -1 } } );
        add( { { 270, -430, 115, -1 }, { 390, -550, 52, -1 } } );
        return R;
    }

    inline const std::vector<std::vector<RidgePoint>>& ridgeData()
    {
        static const std::vector<std::vector<RidgePoint>> R = buildRidges();
        return R;
    }

    // smooth envelope height of the ridge skeleton at (x, z)
    inline double ridgeEnvelope( double x, double z )
    {
        static const double P = 6.0;
        static const double CREST = 0.07;
        static const double CREST_N = std::sqrt( 1 + CREST * CREST ) - CREST;
        const std::vector<std::vector<RidgePoint>>& R = ridgeData();
        double sum = 0;
        for ( size_t r = 0; r < R.size(); ++r )
        {
            const std::vector<RidgePoint>& pts = R[r];
            double best = 0;
            for ( size_t k = 0; k + 1 < pts.size(); ++k )
            {
                const RidgePoint& a = pts[k];
                const RidgePoint& b = pts[k + 1];
                const double abx = b.x - a.x, abz = b.z - a.z;
                double t = ( ( x - a.x ) * abx + ( z - a.z ) * abz ) / ( abx * abx + abz * abz );
                t = t < 0 ? 0 : ( t > 1 ? 1 : t );
                const double dx = x - ( a.x + abx * t ), dz = z - ( a.z + abz * t );
                const double Wd = a.w + ( b.w - a.w ) * t;
                const double u0 = std::sqrt( dx * dx + dz * dz ) / Wd;
                if ( u0 >= 1 ) continue;
                const double u = ( std::sqrt( u0 * u0 + CREST * CREST ) - CREST ) / CREST_N;
                const double q = 1 - u;
                const double v = ( a.h + ( b.h - a.h ) * t ) * q * q * ( 1 + 0.5 * u );
                if ( v > best ) best = v;
            }
            if ( best > 0 )
            {
                const double b2 = best * best;
                sum += b2 * b2 * b2;
            }
        }
        return sum > 0 ? std::pow( sum, 1.0 / P ) : 0.0;
    }

    // Sea stacks off the headland tips: [x, z, radius, height]
    struct Vec4 { double x, z, r, h; };

    inline const std::vector<Vec4>& seaStacks()
    {
        static const std::vector<Vec4> S = {
            { -272, 216, 9, 17 }, { -300, 196, 6, 11 }, { -244, 240, 5.5, 8 },
            { -316, 152, 7, 13 }, { -286, 238, 4, 6 },
            { 298, 252, 10, 19 }, { 262, 246, 6, 10 }, { 328, 228, 7, 12 },
            { 322, 186, 5, 9 }, { 280, 272, 4.5, 7 }
        };
        return S;
    }

    // Footpaths (x, z polylines) with half widths. Worn into the ground (darkened + slightly sunken).
    struct PathDef
    {
        double w;
        std::vector<std::array<double, 2>> pts;
    };

    inline const std::vector<PathDef>& pathData()
    {
        static const std::vector<PathDef> P = {
            // beach at the spawn up to the front row and on to the plaza
            { 1.1, { { 21, -56 }, { 20, -68 }, { 18.5, -80 }, { 16.5, -92 }, { 15.5, -100 },
                     { 20, -102.5 }, { 28, -104.5 }, { 35.5, -108.5 } } },
            // plaza north up the valley and onto the central spur (hiking trail)
            { 0.6, { { 42, -116.5 }, { 45.5, -126 }, { 48, -138 }, { 49, -150 }, { 49.5, -162 },
                     { 47, -175 }, { 41, -188 }, { 36, -199 }, { 31, -212 }, { 33, -224 },
                     { 26, -236 }, { 20, -247 }, { 24, -258 }, { 16, -270 }, { 11, -283 },
                     { 15, -296 }, { 8, -309 }, { 4, -322 } } },
            // east: boathouse up to the boardwalk
            { 0.9, { { 88, -62 }, { 80, -72 }, { 70, -80 }, { 60, -86 }, { 54.5, -90 } } },
            // west: along the back of the beach to the western grove
            { 0.8, { { 18, -62 }, { 5, -68 }, { -12, -73 }, { -30, -77 }, { -50, -80 },
                     { -72, -84 } } }
        };
        return P;
    }

    // distance from (x, z) to a polyline (the arc length of the closest point is not needed here)
    inline double polylineDistance( const std::vector<std::array<double, 2>>& pts, double x, double z )
    {
        double best = std::numeric_limits<double>::infinity();
        for ( size_t k = 0; k + 1 < pts.size(); ++k )
        {
            const std::array<double, 2>& a = pts[k];
            const std::array<double, 2>& b = pts[k + 1];
            const double abx = b[0] - a[0], abz = b[1] - a[1];
            const double len2 = abx * abx + abz * abz;
            double t = ( ( x - a[0] ) * abx + ( z - a[1] ) * abz ) / len2;
            t = t < 0 ? 0 : ( t > 1 ? 1 : t );
            const double dx = x - ( a[0] + abx * t ), dz = z - ( a[1] + abz * t );
            const double d = dx * dx + dz * dz;
            if ( d < best ) best = d;
        }
        return std::sqrt( best );
    }

    // ------------------------------------------------------------------ WorldLayout constants
    constexpr double WORLD_TERRAIN_SIZE = 2048.0;
    constexpr int WORLD_TERRAIN_RES = 2048;
    constexpr double VILLAGE_X = 40.0;
    constexpr double VILLAGE_Z = -118.0;
    constexpr double VILLAGE_RADIUS = 95.0;
    constexpr double REEF_X = -78.0;
    constexpr double REEF_Z = 58.0;
    constexpr double REEF_RADIUS = 58.0;
    constexpr double PIER_X = 55.0;
}

#endif
