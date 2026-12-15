// tw_gen_terrain.h
// Faithful C++17 port of reference/src/world/TerrainData.js (Tidewater).
//
// API:
//   twGen::TerrainResult generateTerrain( int seed = 7 );
//
// Every intermediate grid is stored in a Float32Array in the JS pipeline, so every grid here is
// std::vector<float>; all arithmetic happens in double and is narrowed only where JS narrows.
// The pass order is the JS order: gridA -> gridB -> upsample -> detail -> features -> scarp ->
// seabed -> masks -> boxBlur(rock) -> fadeBorder.

#ifndef TW_GEN_TERRAIN_H
#define TW_GEN_TERRAIN_H

#include "tw_gen_math.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace twGen
{
    [[maybe_unused]] static constexpr int   RES  = 2048;
    [[maybe_unused]] static constexpr double SIZE = 2048.0;
    [[maybe_unused]] static constexpr double ORIGIN = -1024.0;

    // volcanic plugs on the summit ridge: [x, z, radius, height above the envelope]
    static constexpr double PLUGS[3][4] = {
        { -42, -505, 72, 62 },
        { 152, -466, 46, 38 },
        { -238, -458, 40, 26 }
    };

    class TerrainGenerator
    {
    public:
        Noise2D noise, noise2, noise3;
        double size = SIZE;
        int res = RES;
        double texel = 1.0;
        double origin = ORIGIN;

        std::vector<float> heights;       // Float32Array in JS
        std::vector<float> rock;          // Float32Array
        std::vector<unsigned char> sand, path, gully, seagrass, rubble, scarp;
        std::vector<std::array<float, 5>> rockSites;

        explicit TerrainGenerator( int seed ) :
            noise( (uint32_t)seed ),
            noise2( (uint32_t)( seed * 31 + 5 ) ),
            noise3( (uint32_t)( seed * 131 + 17 ) )
        {
            texel = size / res;
            origin = -size / 2.0;
        }

        // ---------------------------------------------------------------- helpers
        static double ellipseDist( double x, double z, double cx, double cz, double rx, double rz )
        {
            const double dx = ( x - cx ) / rx, dz = ( z - cz ) / rz;
            return ( std::sqrt( dx * dx + dz * dz ) - 1 ) * std::min( rx, rz );
        }

        static double smin( double a, double b, double k )
        {
            const double h = clampD( 0.5 + 0.5 * ( b - a ) / k, 0, 1 );
            return lerp( b, a, h ) - k * h * ( 1 - h );
        }

        // central bay: the beach and its underwater profile stay smooth (the surf is tuned for it)
        static double beachZoneAt( double x, double z )
        {
            return ( 1 - smoothstep( 120, 205, std::abs( x - 10 ) ) )
                 * ( 1 - smoothstep( 40, 140, z + 40 ) )
                 * smoothstep( -260, -120, z );
        }

        struct Fields { double wx = 0, wz = 0, f170 = 0, und = 0, deep = 0, E = 0, gx = 0, gz = 0; };
        struct BaseOut { double h = 0, rock = 0, d = 0, bz = 0, carve = 0; };

        // signed coast distance (m): > 0 water, < 0 land
        double coast( double x, double z, const Fields& F, double bz ) const
        {
            const double dBody = ellipseDist( x, z, 0, -442, 565, 400 );
            const double dW = ellipseDist( x, z, -272, -25, 92, 205 );
            const double dE = ellipseDist( x, z, 288, -12, 108, 228 );
            double d = smin( dBody, smin( dW, dE, 40 ), 75 );
            d += F.f170 * 34 * ( 1 - 0.9 * bz );
            if ( bz < 1 ) d += noise.fbm( x / 38, z / 38, 3 ) * 7 * ( 1 - bz );
            d += F.und * 5 * bz; // gentle beach undulation
            return d;
        }

        // grid B profile at a point
        void base( double x, double z, const Fields& F, BaseOut& out )
        {
            const double bz = beachZoneAt( x, z );
            const double d = coast( x, z, F, bz );

            // rocky headlands and outer coast
            const double headland = std::max(
                1 - smoothstep( 60, 140, std::hypot( ( x + 272 ) * 0.9, ( z + 25 ) * 0.45 ) ),
                1 - smoothstep( 60, 150, std::hypot( ( x - 288 ) * 0.9, ( z + 12 ) * 0.45 ) ) );
            const double rm = std::max( headland, 1 - bz * 1.4 );
            double rockv = 0;
            if ( rm > 0.35 )
                rockv = smoothstep( 0.35, 0.75, clampD( rm * ( 0.55 + 0.45 * noise2.fbm( x / 60, z / 60, 3 ) ), 0, 1 ) );

            double h = 0;
            double carve = 0;

            if ( d >= 0 )
            {
                double depth;
                if ( d < 70 ) depth = d * 0.05;
                else if ( d < 260 ) depth = 3.5 + ( d - 70 ) * 0.06;
                else if ( d < 700 ) depth = 14.9 + ( d - 260 ) * 0.07;
                else depth = 45.7 + ( d - 700 ) * 0.05;
                depth = std::min( depth, 85.0 );
                depth *= lerp( 1, 2.4, rockv * ( 1 - smoothstep( 150, 400, d ) ) );

                // seabed variation (ripples skipped far offshore where nobody can see them)
                const double sandRipple = d < 420
                    ? noise.fbm( x / 45, z / 45, 3 ) * 0.6 * ( 1 - smoothstep( 380, 420, d ) ) : 0;
                const double deepVar = F.deep * 6 * smoothstep( 60, 400, d );
                h = -depth + sandRipple * smoothstep( 8, 40, d ) + deepVar;

                // rocky seabed near cliffs
                if ( rockv > 0 && d < 300 )
                    h += rockv * noise2.ridged( x / 25, z / 25, 4 ) * 5
                       * smoothstep( 0, 20, d ) * ( 1 - smoothstep( 120, 300, d ) );

                // coral reef platform
                const double rd = std::hypot( x - REEF_X, z - REEF_Z );
                const double reefMask = 1 - smoothstep( REEF_RADIUS * 0.35, REEF_RADIUS, rd );
                if ( reefMask > 0 )
                {
                    const double bumps = noise2.ridged( x / 11, z / 11, 4 ) * 2.8
                                       + noise.fbm( x / 5, z / 5, 2 ) * 0.5;
                    h += reefMask * ( 1.2 + bumps );
                    h = std::min( h, -1.4 );
                }

                // keep the swim/boat channel along the pier sandy
                const double pierMask = ( 1 - smoothstep( 6, 16, std::abs( x - PIER_X - 4 ) ) )
                                      * smoothstep( -60, -20, z );
                if ( pierMask > 0 ) h = lerp( h, -depth + sandRipple * 0.3, pierMask * 0.8 );
            }
            else
            {
                const double e = -d;
                double beach;
                if ( e < 38 ) beach = e * 0.068;
                else if ( e < 70 ) beach = 2.584 + ( e - 38 ) * 0.03;
                else if ( e < 230 ) beach = 3.544 + ( e - 70 ) * 0.075;
                else beach = 15.544 + ( e - 230 ) * 0.04;

                const double dunes = ( e > 25 && e < 240 )
                    ? smoothstep( 25, 60, e ) * ( 1 - smoothstep( 120, 240, e ) )
                      * noise2.fbm( x / 30, z / 30, 3 ) * 0.9 : 0;
                h = beach + dunes;

                // sea cliffs on the rocky coast
                const double cliffZone = rockv * ( 1 - smoothstep( 90, 170, e ) );
                if ( cliffZone > 0 )
                {
                    const double cliff = std::min( e * 1.6, 18 + noise2.ridged( x / 70, z / 70, 4 ) * 22 )
                                       + noise2.fbm( x / 12, z / 12, 3 ) * 2.5;
                    h = lerp( h, std::max( h, cliff ), cliffZone );
                }

                // the massif, carved by slope-aligned erosion noise; the village valley stays open
                const double bay = 1 - smoothstep( 120, 230,
                    std::abs( x - 22 - ( z + 100 ) * 0.08 + noise.noise( z / 120, 3.7 ) * 30 ) );
                const double open = bay
                    * ( 1 - smoothstep( 70, 340, e + noise.noise( x / 80, z / 80 ) * 30 ) );
                if ( F.E > 0.01 && open < 1 )
                {
                    double m = F.E;
                    const double slope = std::sqrt( F.gx * F.gx + F.gz * F.gz );
                    if ( slope > 0.005 )
                    {
                        // meandering: warp the lookup a little so the gullies do not run dead straight
                        const double mx = x + noise.noise( x / 45, z / 45 ) * 14;
                        const double mz = z + noise.noise( x / 45 + 9.1, z / 45 - 4.3 ) * 14;
                        carve = erosionNoise( mx, mz, F.gx, F.gz, 5, 160, std::min( 30.0, 0.16 * F.E ) );
                        m += carve;
                    }

                    // volcanic plugs: sheer rock towers crowning the summit ridge
                    for ( int p = 0; p < 3; ++p )
                    {
                        const double px = PLUGS[p][0], pz = PLUGS[p][1];
                        const double R = PLUGS[p][2], H = PLUGS[p][3];
                        const double dx = x - px, dz = z - pz;
                        const double r2 = dx * dx + dz * dz;
                        if ( r2 > R * R * 1.8 ) continue;
                        const double a = std::atan2( dz, dx );
                        const double ca = std::cos( a ), sa = std::sin( a );
                        // lobed outline with vertical fluting (columnar jointing)
                        const double flute = std::abs( noise2.noise( ca * 4.5 + px * 0.1, sa * 4.5 ) ) * 0.14;
                        const double rr = R * ( 1 + 0.2 * noise.noise( ca * 1.3 + px, sa * 1.3 + pz )
                                               + 0.08 * noise2.noise( x / 17, z / 17 ) - flute );
                        const double u = std::sqrt( r2 ) / rr;
                        // sheer walls, a talus apron at the foot and a craggy crown
                        const double wall = smoothstep( 1.0, 0.72, u );
                        const double apron = ( 1 - smoothstep( 0.9, 1.3, u ) ) * 0.12;
                        const double crown = 1 - 0.35 * u * u + noise2.ridged( x / 19, z / 19, 3 ) * 0.35 - 0.15;
                        m += H * ( wall * crown + apron );
                    }

                    // where the massif meets the sea it drops as a sea cliff
                    const double S = 2.4 - 1.9 * bz;
                    m *= 1 - open;
                    m -= softRamp( m - e * S - noise2.fbm( x / 9, z / 9, 2 ) * 1.5 * ( 1 - bz ), 3 );
                    h = h + softRamp( m - h, 6 );
                }
            }

            out.h = h; out.rock = rockv; out.d = d; out.bz = bz; out.carve = carve;
        }

        // ---------------------------------------------------------------- 1 m passes
        // 1 m relief on land: micro undulation and rock outcrops breaking through the slopes
        void detail( std::vector<float>& H, const std::vector<float>& D,
                     const std::vector<float>& R0, const std::vector<float>& BZ )
        {
            const double o = origin;
            for ( int j = 1; j < res - 1; ++j )
            {
                const double z = o + j + 0.5;
                if ( z > 320 || z < -900 ) continue;
                for ( int i = 1; i < res - 1; ++i )
                {
                    const int k = j * res + i;
                    const double h = H[k];
                    if ( h < -6 ) continue;
                    const double x = o + i + 0.5;
                    const double d = D[k];
                    const double e = -d;
                    const double bz = BZ[k];
                    // keep the bay beach, its dunes and the village smooth
                    const double vd = std::hypot( x - VILLAGE_X, z - VILLAGE_Z );
                    const double calm = std::max( bz * ( 1 - smoothstep( 70, 130, e ) ),
                                                  1 - smoothstep( 105, 150, vd ) );
                    const double wild = 1 - calm;
                    if ( wild <= 0.01 ) continue;
                    const double gx = (double)H[k + 1] - (double)H[k - 1];
                    const double gz = (double)H[k + res] - (double)H[k - res];
                    const double slope = std::sqrt( gx * gx + gz * gz ) * 0.5;

                    // soft undulation on land (creep, root mounds)
                    double add = 0;
                    if ( e > 4 ) add += noise3.fbm( x / 17, z / 17, 2 ) * 0.28 * smoothstep( 4, 30, e );

                    const double r0 = R0[k];

                    // crags: broken, sharp-crested rock along the rocky waterline
                    if ( r0 > 0.35 && e > -25 && e < 40 )
                    {
                        const double crag = ( noise2.ridged( x / 11 + 1.3, z / 11 - 4.4, 3 ) - 0.45 ) * 1.6
                                          + ( noise3.ridged( x / 4.3 + 8.8, z / 4.3, 2 ) - 0.45 ) * 0.5;
                        add += crag * smoothstep( 0.35, 0.7, r0 ) * smoothstep( -3, 1.5, h )
                             * ( 1 - smoothstep( 15, 38, e ) );
                    }

                    // layered cliffs: steep rocky ground steps into ledges and risers (lava flows)
                    const double layered = smoothstep( 0.45, 0.9, slope ) * r0
                        * ( 1 - smoothstep( 60, 140, e ) ) * smoothstep( 1, 5, h )
                        * smoothstep( -0.1, 0.35, noise3.noise( x / 53 + 4.1, z / 53 ) );
                    if ( layered > 0.02 )
                    {
                        // big, irregular ledges (6-11 m lifts) rather than fine steps that read as noise
                        const double warp = noise2.noise( x / 41, z / 41 ) * 5 + noise3.noise( x / 17, z / 17 ) * 1.5;
                        const double step = 6 + 5 * ( 0.5 + 0.5 * noise3.noise( x / 97, z / 97 ) );
                        const double t = ( h + warp ) / step;
                        const double f = std::floor( t ), fr = t - f;
                        const double ledge = ( f + smoothstep( 0.25, 0.9, fr ) ) * step - warp;
                        add += ( ledge - h ) * 0.3 * layered;
                    }

                    // rock outcrops: blocky bumps on steeper ground and around the rocky coast
                    const double want = std::max( smoothstep( 0.35, 0.8, slope ), r0 * 0.8 );
                    if ( want > 0.05 )
                    {
                        // steep walls, a gently domed top and joints splitting the outcrop into blocks
                        const double rid = noise2.fbm( x / 24 + 3.1, z / 24 - 7.7, 3 )
                                         + noise3.noise( x / 6.3, z / 6.3 ) * 0.08;
                        const double wall = smoothstep( 0.3, 0.36, rid );
                        if ( wall > 0 )
                        {
                            const double dome = smoothstep( 0.36, 0.6, rid );
                            const double joint = 1 - smoothstep( 0.03, 0.09,
                                std::abs( noise3.noise( x / 4.6 + 7.3, z / 4.6 - 1.9 ) ) );
                            add += want * ( 1.5 + 1.5 * r0 ) * ( wall * 0.7 + dome * 0.45 )
                                 * ( 1 - 0.3 * joint * wall );
                        }
                    }

                    H[k] = (float)( h + add * wild );
                }
            }
        }

        // discrete features: sea stacks, wave-cut rock platforms, beach cusps / bars, dune ridges, paths
        void features( std::vector<float>& H, const std::vector<float>& D,
                       std::vector<float>& R0, const std::vector<float>& BZ )
        {
            const double o = origin;

            // ---- sea stacks: steep columns with a rubble skirt
            for ( const Vec4& st : seaStacks() )
            {
                const double sx = st.x, sz = st.z, r = st.r, hgt = st.h;
                const double R = r * 2.4;
                const int i0 = std::max( 1, (int)std::floor( sx - R - o ) );
                const int i1 = std::min( res - 2, (int)std::ceil( sx + R - o ) );
                const int j0 = std::max( 1, (int)std::floor( sz - R - o ) );
                const int j1 = std::min( res - 2, (int)std::ceil( sz + R - o ) );
                for ( int j = j0; j <= j1; ++j ) for ( int i = i0; i <= i1; ++i )
                {
                    const double x = o + i + 0.5, z = o + j + 0.5;
                    const double dx = x - sx, dz = z - sz;
                    const double a = std::atan2( dz, dx );
                    const double rr = r * ( 1 + 0.22 * noise3.noise( std::cos( a ) * 1.7 + sx,
                                                                  std::sin( a ) * 1.7 + sz )
                                          + 0.08 * noise2.noise( x / 2.5, z / 2.5 ) );
                    const double u = std::hypot( dx, dz ) / rr;
                    const int k = j * res + i;
                    // column: near vertical faces, rounded shoulder, craggy top
                    const double col = smoothstep( 1.0, 0.82, u );
                    const double top = hgt * ( 1 - 0.25 * u * u ) + noise2.ridged( x / 6, z / 6, 3 ) * 2.2;
                    const double skirt = ( 1 - smoothstep( 0.9, 2.4, u ) )
                                       * ( 1.6 + noise2.ridged( x / 4, z / 4, 2 ) * 1.4 );
                    const double base0 = H[k];
                    double h = base0 + skirt;
                    h = lerp( h, std::max( h, top ), col );
                    H[k] = (float)h;
                    R0[k] = (float)std::max( (double)R0[k], 1 - smoothstep( 1.6, 2.4, u ) );
                }
                rockSites.push_back( { (float)sx, (float)sz, (float)r, (float)hgt, 0.0f } );
            }

            // ---- rocky coast: wave-cut platform just below the cliffs with tide pools
            for ( int j = 1; j < res - 1; ++j )
            {
                const double z = o + j + 0.5;
                if ( z > 330 || z < -880 ) continue;
                for ( int i = 1; i < res - 1; ++i )
                {
                    const int k = j * res + i;
                    const double d = D[k];
                    if ( d < -4 || d > 26 ) continue;
                    const double r0 = R0[k];
                    if ( r0 < 0.3 ) continue;
                    const double x = o + i + 0.5;
                    const double width = 9 + 12 * ( 0.5 + 0.5 * noise3.fbm( x / 45, z / 45, 2 ) );
                    const double inside = ( 1 - smoothstep( width * 0.7, width, d ) )
                                        * smoothstep( 0.3, 0.6, r0 );
                    if ( inside <= 0 ) continue;
                    const double pool = smoothstep( 0.2, 0.45, noise2.noise( x / 3.1, z / 3.1 ) ) * 0.35;
                    const double shelf = -0.35 + 0.35 * noise.fbm( x / 7, z / 7, 2 )
                                       + noise2.ridged( x / 3, z / 3, 2 ) * 0.25 - pool;
                    const double h = H[k];
                    if ( shelf > h )
                    {
                        H[k] = (float)lerp( h, shelf, inside );
                        R0[k] = (float)std::max( (double)R0[k], inside );
                    }
                }
            }

            // ---- the bay beach: cusps in the swash zone, a longshore bar, a berm crest and dune ridges
            {
                const int i0 = (int)std::floor( -200 - o ), i1 = (int)std::ceil( 230 - o );
                const int j0 = (int)std::floor( -170 - o ), j1 = (int)std::ceil( 160 - o );
                for ( int j = j0; j <= j1; ++j ) for ( int i = i0; i <= i1; ++i )
                {
                    const int k = j * res + i;
                    const double bz = BZ[k];
                    if ( bz < 0.05 ) continue;
                    const double x = o + i + 0.5, z = o + j + 0.5;
                    const double d = D[k];
                    const double h = H[k];
                    double add = 0;
                    if ( d < 0 )
                    {
                        const double e = -d;
                        // beach cusps: horns and embayments ~24 m apart in the upper swash
                        const double cusp = std::sin( ( x + noise.noise( x / 60, 3.3 ) * 9 )
                                                      * ( 2 * PI / 24 ) );
                        add += cusp * 0.09 * smoothstep( 4, 12, e ) * ( 1 - smoothstep( 20, 32, e ) );
                        // berm crest at the top of the swash
                        add += 0.14 * std::exp( - ( ( e - 38 ) / 5 ) * ( ( e - 38 ) / 5 ) );
                        // dune ridges behind the beach, away from the village and the pier foot
                        const double vd = std::hypot( ( x - VILLAGE_X ) * 0.8, z - VILLAGE_Z );
                        const double away = smoothstep( 85, 125, vd )
                                          * smoothstep( 14, 30, std::abs( x - PIER_X ) );
                        if ( away > 0 && e > 40 && e < 130 )
                        {
                            const double rid = 1 - std::abs( noise2.noise( x / 34, e / 15 + 11.3 ) );
                            const double hummock = noise3.fbm( x / 9, z / 9, 2 );
                            add += away * smoothstep( 44, 60, e ) * ( 1 - smoothstep( 95, 128, e ) )
                                 * ( rid * rid * 1.3 + hummock * 0.35 );
                        }
                    }
                    else
                    {
                        // longshore bar and trough (roughly zero mean over the profile)
                        const double b1 = ( d - 44 ) / 10, b2 = ( d - 26 ) / 9;
                        const double bar = std::exp( -b1 * b1 ) * 0.28 - std::exp( -b2 * b2 ) * 0.31;
                        add += bar * ( 0.7 + 0.3 * noise.noise( x / 50, 7.7 ) )
                             * smoothstep( 5, 15, d );
                    }
                    H[k] = (float)( h + add * bz );
                }
            }

            // ---- footpaths: worn, slightly sunken
            for ( const PathDef& p : pathData() )
            {
                double x0 = INFINITY, x1 = -INFINITY, z0 = INFINITY, z1 = -INFINITY;
                for ( const std::array<double, 2>& q : p.pts )
                {
                    x0 = std::min( x0, q[0] ); x1 = std::max( x1, q[0] );
                    z0 = std::min( z0, q[1] ); z1 = std::max( z1, q[1] );
                }
                const double Rp = p.w * 2 + 2;
                const int i0 = (int)std::floor( x0 - Rp - o ), i1 = (int)std::ceil( x1 + Rp - o );
                const int j0 = (int)std::floor( z0 - Rp - o ), j1 = (int)std::ceil( z1 + Rp - o );
                for ( int j = j0; j <= j1; ++j ) for ( int i = i0; i <= i1; ++i )
                {
                    const double x = o + i + 0.5, z = o + j + 0.5;
                    const double dist = polylineDistance( p.pts, x, z );
                    const double w = p.w * ( 1 + 0.25 * noise2.noise( x / 6, z / 6 ) );
                    const double m = 1 - smoothstep( w * 0.6, w * 1.9, dist );
                    if ( m <= 0 ) continue;
                    const int k = j * res + i;
                    const int v = (int)jsRound( m * 255 );
                    if ( v > (int)path[k] ) path[k] = (unsigned char)v;
                    // sink up to 8 cm (none on the beach where it would disturb the swash)
                    const double sink = 0.08 * ( 1 - smoothstep( w * 0.4, w * 1.2, dist ) )
                                      * smoothstep( 1.5, 3, (double)H[k] );
                    H[k] = (float)( (double)H[k] - sink );
                }
            }
        }

        // Eroded embankment behind the bay beach
        void scarpPass( std::vector<float>& H, const std::vector<float>& D,
                        const std::vector<float>& R0, const std::vector<float>& BZ )
        {
            const double o = origin;
            const int i0 = (int)std::floor( -200 - o ), i1 = (int)std::ceil( 230 - o );
            const int j0 = (int)std::floor( -190 - o ), j1 = (int)std::ceil( 0 - o );
            for ( int j = j0; j <= j1; ++j ) for ( int i = i0; i <= i1; ++i )
            {
                const int k = j * res + i;
                const double bz = BZ[k];
                if ( bz < 0.3 ) continue;
                const double e = -(double)D[k];
                if ( e < 36 || e > 95 ) continue;
                const double x = o + i + 0.5, z = o + j + 0.5;

                // gaps: village core, pier foot, footpaths, rock
                const double vd = std::hypot( ( x - VILLAGE_X ) * 0.8, z - VILLAGE_Z );
                double gap = smoothstep( 45, 70, vd ) * smoothstep( 10, 22, std::abs( x - PIER_X ) )
                           * ( 1 - smoothstep( 0.15, 0.4, (double)R0[k] ) );
                for ( const PathDef& p : pathData() )
                {
                    const double dist = polylineDistance( p.pts, x, z );
                    gap *= smoothstep( p.w + 1.5, p.w + 6, dist );
                }

                const double Hs = ( 0.5 + 0.7 * smoothstep( -0.4, 0.4, noise3.noise( x / 38, 4.1 ) ) )
                                * gap * smoothstep( 0.3, 0.7, bz );
                if ( Hs < 0.02 ) continue;
                // slumped stretches: lower, wider, gentler faces
                const double slump = smoothstep( 0.15, 0.6, noise.noise( x / 23, 9.1 ) );
                const double w = 1.1 + slump * 1.8;
                const double hs = Hs * ( 1 - slump * 0.35 );
                const double eS = std::max( 44 + w * 0.5,
                    49 + noise.noise( x / 45, 1.7 ) * 5 + noise2.noise( x / 11, z / 11 ) * 1.5 );
                const double t = e - eS;
                const double face = smoothstep( -w * 0.5, w * 0.5, t );
                const double back = 1 - smoothstep( 6, 24 + noise2.noise( x / 30, 3.3 ) * 6, t );
                // fallen chunks and slumped sand at the toe
                const double toe = smoothstep( -4.5, -2.5, t )
                                 * ( 1 - smoothstep( -w * 0.5 - 0.4, -w * 0.5 + 0.3, t ) );
                const double chunks = toe * std::max( 0.0, noise3.noise( x / 1.4, z / 1.4 )
                                                      + noise2.noise( x / 3.1, z / 3.1 ) * 0.5 )
                                    * 0.22 * hs;
                H[k] = (float)( (double)H[k] + hs * face * back + chunks );

                const double faceM = smoothstep( -w * 0.5 - 0.35, -w * 0.5 + 0.25, t )
                                   * ( 1 - smoothstep( w * 0.5 - 0.1, w * 0.5 + 0.7, t ) );
                const double up = 0.55 + 0.45 * smoothstep( -w * 0.5, w * 0.5, t );
                const double m = std::max( faceM * up * smoothstep( 0.12, 0.35, hs ),
                                           toe * smoothstep( 0.02, 0.1, chunks ) * 0.3 );
                const int mv = (int)jsRound( clampD( m, 0, 1 ) * 255 );
                if ( mv > (int)scarp[k] ) scarp[k] = (unsigned char)mv;
            }
        }

        // Shallow seabed biomes: seagrass meadows and dark rubble / rock heads, 1.5 - 12 m deep
        void seabed( std::vector<float>& H, const std::vector<float>& R0 )
        {
            const double o = origin;
            for ( int j = 1; j < res - 1; ++j )
            {
                const double z = o + j + 0.5;
                if ( z < -900 || z > 420 ) continue;
                for ( int i = 1; i < res - 1; ++i )
                {
                    const int k = j * res + i;
                    const double h = H[k];
                    if ( h > -1.2 || h < -14 ) continue;
                    const double x = o + i + 0.5;
                    const double depth = -h;
                    const double r0 = R0[k];

                    // exclusions (with ragged edges): reef core, the sandy swim / boat channel along the pier
                    const double rag = noise2.noise( x / 9, z / 9 ) * 5 + noise3.noise( x / 3.1, z / 3.1 ) * 1.5;
                    const double reef = 1 - smoothstep( REEF_RADIUS * 0.6, REEF_RADIUS * 0.8,
                                                       std::hypot( x - REEF_X, z - REEF_Z ) + rag * 2 );
                    const double channel = ( 1 - smoothstep( 9, 13, std::abs( x - PIER_X - 4 ) + rag ) )
                                         * smoothstep( -70, -55, z )
                                         * ( 1 - smoothstep( 45, 60, z + rag * 2 ) );
                    const double keep = ( 1 - reef ) * ( 1 - channel );
                    if ( keep <= 0 ) continue;

                    // seagrass: warped large-scale field with ragged margins, favouring 3 - 8 m
                    const double wx = x + noise3.fbm( x / 60, z / 60, 2 ) * 26;
                    const double wz = z + noise3.fbm( x / 60 + 3.7, z / 60 - 8.1, 2 ) * 26;
                    const double dj = depth + noise.noise( x / 23 + 5.5, z / 23 ) * 1.1
                                    + noise3.noise( x / 7, z / 7 ) * 0.3;
                    const double win = smoothstep( 1.7, 2.8, dj )
                                     * ( 1 - smoothstep( 8.5, 12.5, dj ) )
                                     * smoothstep( 1.2, 1.6, depth );
                    const double f = noise.fbm( wx / 85, wz / 85, 3 )
                                   + noise2.noise( x / 17, z / 17 ) * 0.22
                                   + noise3.noise( x / 6, z / 6 ) * 0.08
                                   + 0.12 * ( 1 - std::abs( depth - 5.5 ) / 4 ) - 0.2 * r0;
                    double g = smoothstep( 0.1, 0.3, f ) * win * keep;
                    if ( g > 0 )
                    {
                        // blowouts: sand holes scoured inside the meadows
                        const double hole = smoothstep( 0.42, 0.62,
                            noise2.noise( x / 7.5 + 4.4, z / 7.5 ) + noise3.noise( x / 2.7, z / 2.7 ) * 0.15 );
                        g *= 1 - hole * 0.95;
                        seagrass[k] = (unsigned char)jsRound( g * 255 );
                        H[k] = (float)( h + 0.12 * g * smoothstep( 2.2, 3.2, depth ) );
                    }

                    // rubble heads: sparse knobbly patches, more of them toward the rocky coasts
                    const double rw = smoothstep( 1.8, 3.0, depth )
                                    * ( 1 - smoothstep( 11, 14, depth ) ) * keep;
                    if ( rw > 0 )
                    {
                        const double b = noise3.noise( x / 13 + 9.1, z / 13 - 2.2 )
                                       + noise.noise( x / 4.3, z / 4.3 ) * 0.3 + r0 * 0.35;
                        const double m = smoothstep( 0.52, 0.66, b ) * rw * ( 1 - g * 0.6 );
                        if ( m > 0 )
                        {
                            rubble[k] = (unsigned char)jsRound( m * 255 );
                            const double knob = 0.5 + 0.5 * noise2.ridged( x / 2.3, z / 2.3, 2 );
                            H[k] = (float)( (double)H[k] + 0.38 * m * knob * smoothstep( 2.4, 3.4, depth ) );
                        }
                    }
                }
            }
        }

        // rock / sand / gully masks from the final shape
        void masks( const std::vector<float>& H, const std::vector<float>& D,
                    const std::vector<float>& R0, const std::vector<float>& BZ,
                    const std::vector<float>& CV )
        {
            const double o = origin;
            for ( int j = 1; j < res - 1; ++j )
            {
                const double z = o + j + 0.5;
                for ( int i = 1; i < res - 1; ++i )
                {
                    const int k = j * res + i;
                    const double h = H[k];
                    const double d = D[k];
                    const double r0 = R0[k];
                    if ( h < -14 )
                    {
                        rock[k] = (float)( r0 * ( 1 - smoothstep( 80, 260, d ) ) );
                        sand[k] = 255;
                        continue;
                    }

                    const double x = o + i + 0.5;
                    const double gx = (double)H[k + 1] - (double)H[k - 1];
                    const double gz = (double)H[k + res] - (double)H[k - res];
                    const double slope = std::sqrt( gx * gx + gz * gz ) * 0.5;
                    const double bz = BZ[k];
                    const double nz = noise2.noise( x / 23, z / 23 ) * 0.5
                                    + noise3.noise( x / 7, z / 7 ) * 0.25;

                    // bare rock: steep faces, the rocky coast band, the seabed below cliffs
                    const double seaCliff = d < 0 ? r0 * ( 1 - smoothstep( 6, 38, -d ) ) : 0;
                    const double s0 = 1.45 - 0.75 * seaCliff + nz * 0.35;
                    double steep = smoothstep( s0, s0 + 0.35, slope );
                    // gully floors keep their soil and plants; spurs and faces between them go bare
                    if ( steep > 0 && j > 5 && i > 5 && j < res - 6 && i < res - 6 )
                    {
                        const double cav = ( (double)H[k + 5] + (double)H[k - 5]
                                           + (double)H[k + 5 * res] + (double)H[k - 5 * res] - 4 * h ) / 25;
                        steep *= 1 - 0.85 * smoothstep( 0.01, 0.08, cav );
                    }
                    const double coastMask = d < 0
                        ? r0 * ( 1 - smoothstep( 2, 16 + nz * 12, -d ) )
                        : r0 * ( 1 - smoothstep( 80, 260, d ) );
                    double rk = std::max( steep, coastMask * ( 0.75 + nz * 0.5 ) );
                    // rounded outcrops (detail pass bumps): convex and steep-ish
                    if ( j > 3 && i > 3 && j < res - 4 && i < res - 4 )
                    {
                        const double lap = ( (double)H[k + 3] + (double)H[k - 3]
                                           + (double)H[k + 3 * res] + (double)H[k - 3 * res] - 4 * h ) / 9;
                        rk = std::max( rk, smoothstep( 0.55, 0.9, slope )
                                           * smoothstep( -0.12, -0.3, lap ) * ( 1 - bz ) * 0.8 );
                    }
                    rock[k] = (float)clampD( rk * ( 1 - (double)scarp[k] / 255 ), 0, 1 );

                    // loose sand: the bay beach and dunes, small coves, the seabed
                    double sd;
                    if ( d >= 0 ) sd = 1 - smoothstep( 0.4, 0.8, rk );
                    else
                    {
                        const double e = -d;
                        // the beach proper runs just past the berm crest; behind it sandy soil grades
                        const double beach = bz * ( 1 - smoothstep( 36 + nz * 10, 50 + nz * 14, e ) );
                        const double backBeach = bz * 0.45
                                               * ( 1 - smoothstep( 60 + nz * 20, 100 + nz * 20, e ) );
                        const double vd = std::hypot( ( x - VILLAGE_X ) * 0.8, z - VILLAGE_Z );
                        const double away = smoothstep( 80, 120, vd )
                                          * smoothstep( 14, 30, std::abs( x - PIER_X ) );
                        const double dune = bz * away
                                          * ( 1 - smoothstep( 4.5 + nz * 2, 7 + nz * 2, h ) )
                                          * ( 1 - smoothstep( 110, 140, e ) );
                        const double cove = ( 1 - smoothstep( 6, 16, e ) )
                                          * ( 1 - smoothstep( 0.25, 0.5, rk ) )
                                          * ( 1 - smoothstep( 1.8, 3.2, h ) )
                                          * ( 1 - smoothstep( 0.12, 0.3, slope ) );
                        sd = std::max( std::max( beach, backBeach ), std::max( dune, cove ) )
                           * ( 1 - smoothstep( 0.3, 0.6, slope ) );
                    }

                    sand[k] = (unsigned char)jsRound( clampD( sd, 0, 1 ) * 255 );
                    gully[k] = (unsigned char)jsRound( smoothstep( 4, 18, -(double)CV[k] ) * 255 );
                }
            }
        }

        void fadeBorder( std::vector<float>& H, int i, int j )
        {
            const double e = std::min( std::min( i, j ), std::min( res - 1 - i, res - 1 - j ) ) * texel;
            const double t = smoothstep( 0, 120, e );
            const int k = j * res + i;
            H[k] = (float)lerp( -90, (double)H[k], t );
        }

        // ---------------------------------------------------------------- generation
        void generate()
        {
            const double o = origin;
            const size_t N = (size_t)res * res;
            heights.assign( N, 0.f );
            rock.assign( N, 0.f );
            sand.assign( N, 0 ); path.assign( N, 0 ); gully.assign( N, 0 );
            seagrass.assign( N, 0 ); rubble.assign( N, 0 ); scarp.assign( N, 0 );
            rockSites.clear();

            // ---- grid A: 8 m
            const int NA = 256;
            const double TA = size / NA;
            const size_t NA2 = (size_t)NA * NA;
            std::vector<float> Awx( NA2, 0.f ), Awz( NA2, 0.f );
            std::vector<float> Af170( NA2, 0.f ), Aund( NA2, 0.f ), Adeep( NA2, 0.f ), AE( NA2, 0.f );
            for ( int j = 0; j < NA; ++j )
            {
                const double z = o + ( j + 0.5 ) * TA;
                for ( int i = 0; i < NA; ++i )
                {
                    const double x = o + ( i + 0.5 ) * TA;
                    const int k = j * NA + i;
                    const double ox = noise.fbm( x / 300, z / 300, 3 ) * 60;
                    const double oz = noise.fbm( x / 300 + 7.1, z / 300 - 3.3, 3 ) * 60;
                    const double wx = x + ox, wz = z + oz;
                    Awx[k] = (float)ox; Awz[k] = (float)oz;
                    Af170[k] = (float)noise.fbm( wx / 170, wz / 170, 4 );
                    Aund[k] = (float)noise.fbm( x / 260, z / 90, 2 );
                    Adeep[k] = (float)noise.fbm( x / 220, z / 220, 4 );
                    // massif envelope only over the island body
                    if ( ellipseDist( x, z, 0, -442, 640, 470 ) < 0
                      || ellipseDist( x, z, -272, -25, 160, 280 ) < 0
                      || ellipseDist( x, z, 288, -12, 170, 300 ) < 0 )
                    {
                        AE[k] = (float)ridgeEnvelope(
                            wx + noise3.fbm( x / 130, z / 130, 2 ) * 28,
                            wz + noise3.fbm( x / 130 + 5.2, z / 130 - 1.7, 2 ) * 28 );
                    }
                }
            }

            // envelope gradient
            std::vector<float> Agx( NA2, 0.f ), Agz( NA2, 0.f );
            for ( int j = 1; j < NA - 1; ++j ) for ( int i = 1; i < NA - 1; ++i )
            {
                const int k = j * NA + i;
                Agx[k] = (float)( ( (double)AE[k + 1] - (double)AE[k - 1] ) / ( 2 * TA ) );
                Agz[k] = (float)( ( (double)AE[k + NA] - (double)AE[k - NA] ) / ( 2 * TA ) );
            }

            // ---- grid B: 2 m
            const int NB = res / 2;
            const double TB = size / NB;
            const size_t NB2 = (size_t)NB * NB;
            std::vector<float> Bh( NB2, 0.f ), Brock( NB2, 0.f ), Bd( NB2, 0.f );
            std::vector<float> Bbz( NB2, 0.f ), Bcarve( NB2, 0.f );
            Fields F;
            BaseOut out;
            for ( int j = 0; j < NB; ++j )
            {
                const double z = o + ( j + 0.5 ) * TB;
                for ( int i = 0; i < NB; ++i )
                {
                    const double x = o + ( i + 0.5 ) * TB;
                    F.wx = x + sampleGrid( Awx.data(), NA, o, TA, x, z );
                    F.wz = z + sampleGrid( Awz.data(), NA, o, TA, x, z );
                    F.f170 = sampleGrid( Af170.data(), NA, o, TA, x, z );
                    F.und = sampleGrid( Aund.data(), NA, o, TA, x, z );
                    F.deep = sampleGrid( Adeep.data(), NA, o, TA, x, z );
                    F.E = sampleGrid( AE.data(), NA, o, TA, x, z );
                    if ( F.E > 0.01 )
                    {
                        F.gx = sampleGrid( Agx.data(), NA, o, TA, x, z );
                        F.gz = sampleGrid( Agz.data(), NA, o, TA, x, z );
                    }

                    base( x, z, F, out );
                    const int k = j * NB + i;
                    Bh[k] = (float)out.h; Brock[k] = (float)out.rock; Bd[k] = (float)out.d;
                    Bbz[k] = (float)out.bz; Bcarve[k] = (float)out.carve;
                }
            }

            // ---- grid C: 1 m
            std::vector<float> H = upsample2( Bh, NB, true );
            std::vector<float> D = upsample2( Bd, NB, false );
            std::vector<float> R0 = upsample2( Brock, NB, false );
            std::vector<float> BZ = upsample2( Bbz, NB, false );
            std::vector<float> CV = upsample2( Bcarve, NB, false );
            heights = H;

            detail( H, D, R0, BZ );
            features( H, D, R0, BZ );
            scarpPass( H, D, R0, BZ );
            seabed( H, R0 );
            masks( H, D, R0, BZ, CV );
            // soften the 1 m masks so material transitions never show the texel grid
            rock = boxBlur( rock, res, res, 1 );

            // fade to deep ocean floor at the domain border
            for ( int j = 0; j < res; ++j )
            {
                if ( std::min( j, res - 1 - j ) > 121 )
                {
                    for ( int i = 0; i < 122; ++i ) fadeBorder( H, i, j );
                    for ( int i = res - 122; i < res; ++i ) fadeBorder( H, i, j );
                }
                else
                {
                    for ( int i = 0; i < res; ++i ) fadeBorder( H, i, j );
                }
            }

            heights = H;
        }
    };

    struct TerrainResult
    {
        std::vector<short> heightCm;              // 2048*2048, centimetres, row-major j*res+i
        std::vector<unsigned char> mask[7];       // rock, sand, path, gully, seagrass, rubble, scarp
        float minH = 0, maxH = 0;                 // metres
        std::vector<std::array<float, 5>> rockSites; // x, z, r, h, kind (0=stack, 1=outcrop)
    };

    inline TerrainResult generateTerrain( int seed = 7 )
    {
        TerrainGenerator gen( seed );
        gen.generate();

        const size_t n = (size_t)RES * RES;
        TerrainResult result;
        result.heightCm.resize( n );
        float mn = 1e30f, mx = -1e30f;
        for ( size_t i = 0; i < n; ++i )
        {
            const double h = (double)gen.heights[i];
            if ( (float)h < mn ) mn = (float)h;
            if ( (float)h > mx ) mx = (float)h;
            int cm = (int)jsRound( h * 100 );
            if ( cm < -32768 ) cm = -32768;
            if ( cm > 32767 ) cm = 32767;
            result.heightCm[i] = (short)cm;
        }
        result.minH = mn;
        result.maxH = mx;

        // mask plane order must match the binary layout: rock, sand, path, gully, seagrass, rubble, scarp
        const std::vector<float>* rockSrc = &gen.rock;
        std::vector<unsigned char> rockPlane( n );
        for ( size_t i = 0; i < n; ++i )
        {
            // The rock field is a 0..1 float like every other mask (sand/path/... are already
            // packed 0..255); it used to be jsRound()'d without the *255, so the cached plane held
            // only 0/1 and twTerrain::mask(MASK_ROCK) never exceeded 0.004 -- the reference rock
            // splat (and Rocks.js' rockMask) was effectively dead. Pack it in the same 0..255
            // domain as the other planes.
            int v = (int)jsRound( (double)(*rockSrc)[i] * 255.0 );
            if ( v < 0 ) v = 0;
            if ( v > 255 ) v = 255;
            rockPlane[i] = (unsigned char)v;
        }
        result.mask[0] = rockPlane;
        result.mask[1] = gen.sand;
        result.mask[2] = gen.path;
        result.mask[3] = gen.gully;
        result.mask[4] = gen.seagrass;
        result.mask[5] = gen.rubble;
        result.mask[6] = gen.scarp;
        result.rockSites = gen.rockSites;
        return result;
    }
}

#endif
