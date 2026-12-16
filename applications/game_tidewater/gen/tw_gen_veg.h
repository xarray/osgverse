// tw_gen_veg.h
// Faithful C++17 port of Tidewater's CPU vegetation scatter:
//   reference/src/world/vegetation/Scatter.js      -- VegSite / Occupancy / scatterVegetation /
//                                                     buildGrassMask (the bake that is being ported)
//   reference/src/world/terrain/DetailTextures.js  -- the procedural 512^2 RGBA detail texture the
//                                                     scatter samples for its land-cover "macro" fbm
//   reference/src/util/Noise.js                    -- Noise2D / mulberry32 (tw_gen_math.h)
//
// API:
//   twGen::VegResult generateVegetation( const TerrainResult& terrain, int seed = 99 );
//
// The bake definition (the reference app's own call site, see tmp/m2/forest4/bake_veg_village.mjs):
//   TerrainData( 7 ) -> Village( terrain ) (flattens 14 house pads + the plaza into the heightmap)
//   -> VegSite( terrain, villageObstacles( village ) ) -- 32 footprints + 3 boardwalk polylines
//   -> scatterVegetation( site, 99 ) -> buildGrassMask( site )
//   * footprints/paths are the village's, so hasVillage is true (the demo's branch); the old
//     reference/tools_gen_veg.mjs bake used rows `footprints: [], paths: terrain.paths` instead,
//     which is the "no village object" branch and a different 65k random sequence;
//   * the 15 pad-flatten calls are exported verbatim from the reference Village (vegVillage::kPads)
//     and applied to the generated heights + rock before site construction;
//   * footprints + path segments are exported verbatim (vegVillage::kFootprints / kSegments).
//
// Numerical discipline: every JS number is a double here and doubles are narrowed only where the
// JS pipeline stores into a Float32Array / Uint8Array (detail-texture gradients, terrain heights
// and rock, the final 44-byte records). Math.round is floor(x+0.5), Math.hypot is std::hypot.
// mulberry32 is consumed in exactly the reference order -- the call order decides every plant.
//
// The reference site samples Float32 height and rock fields. TerrainResult exposes only
// centimetre-quantised heights and uint8 masks, so this port re-runs the canonical seed-7
// generator to recover the exact 1 m Float32 fields (identical to the JS Float32Arrays) and takes
// the uint8 masks from the passed TerrainResult -- which is why the argument must be the seed-7
// terrain. Nothing here reads a baked file.

#ifndef TW_GEN_VEG_H
#define TW_GEN_VEG_H

#include "tw_gen_terrain.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace twGen
{
    // ==================================================================== RULES (Scatter.js)
    namespace vegRules
    {
        constexpr double minHeight = 1.8;        // wet sand / water below
        constexpr double villageRadius = 100;    // palms inside it are capped
        constexpr int villagePalms = 10;
        constexpr double pathClear = 12;         // big plants: around the pier path x = 55
        constexpr double pathX = 55, pathZ0 = -130, pathZ1 = -40;
        constexpr double spawnClear = 5;
        constexpr double obstacleClear = 2;      // around footprints and boardwalks
    }

    // ============================================== procedural detail texture (DetailTextures.js)
    namespace vegdetail
    {
        constexpr int S = 512;

        // periodic gradient noise over a P x P lattice (precomputed gradients), roughly [-1, 1]
        struct Noise
        {
            int P;
            std::vector<float> gx, gy; // Float32Array in JS

            Noise( int p, int seed ) : P( p ), gx( (size_t)p * p ), gy( (size_t)p * p )
            {
                for ( int j = 0; j < P; ++j ) for ( int i = 0; i < P; ++i )
                {
                    const double a = hash2( i, j, seed ) * 6.2831853;
                    gx[(size_t)j * P + i] = (float)std::cos( a );
                    gy[(size_t)j * P + i] = (float)std::sin( a );
                }
            }

            double operator () ( double x, double y ) const
            {
                const double xi = std::floor( x ), yi = std::floor( y );
                const double xf = x - xi, yf = y - yi;
                int x0 = (int)std::fmod( xi, (double)P ); if ( x0 < 0 ) x0 += P; // ((xi % P) + P) % P
                int y0 = (int)std::fmod( yi, (double)P ); if ( y0 < 0 ) y0 += P;
                const int x1 = ( x0 + 1 == P ) ? 0 : x0 + 1;
                const int y1 = ( y0 + 1 == P ) ? 0 : y0 + 1;
                const size_t k00 = (size_t)y0 * P + x0, k10 = (size_t)y0 * P + x1;
                const size_t k01 = (size_t)y1 * P + x0, k11 = (size_t)y1 * P + x1;
                const double a = (double)gx[k00] * xf + (double)gy[k00] * yf;
                const double b = (double)gx[k10] * ( xf - 1 ) + (double)gy[k10] * yf;
                const double c = (double)gx[k01] * xf + (double)gy[k01] * ( yf - 1 );
                const double d = (double)gx[k11] * ( xf - 1 ) + (double)gy[k11] * ( yf - 1 );
                const double u = xf * xf * xf * ( xf * ( xf * 6 - 15 ) + 10 );
                const double v = yf * yf * yf * ( yf * ( yf * 6 - 15 ) + 10 );
                return ( a + ( b - a ) * u + ( c - a + ( a - b - c + d ) * u ) * v ) * 1.414;
            }
        };

        struct Fbm
        {
            std::vector<Noise> oct;

            Fbm( int P, int octaves, int seed )
            {
                for ( int o = 0; o < octaves; ++o ) oct.emplace_back( P << o, seed + o * 17 );
            }

            double operator () ( double x, double y ) const
            {
                double s = 0, amp = 1, norm = 0, f = 1;
                for ( size_t o = 0; o < oct.size(); ++o )
                {
                    s += oct[o]( x * f, y * f ) * amp;
                    norm += amp;
                    amp *= 0.5;
                    f *= 2;
                }
                return s / norm;
            }
        };

        // periodic Voronoi over P x P cells; feature points stored with a 2-cell apron
        struct Worley
        {
            int P, Q;
            std::vector<float> px, py, pid; // Float32Array in JS

            struct Out { double f1 = 0, edge = 0, id = 0, dx = 0, dy = 0; };

            Worley( int p, int seed ) : P( p ), Q( p + 4 ),
                                        px( (size_t)( p + 4 ) * ( p + 4 ) ), py( px.size() ), pid( px.size() )
            {
                for ( int j = 0; j < Q; ++j ) for ( int i = 0; i < Q; ++i )
                {
                    const int wi = ( i - 2 + P ) % P, wj = ( j - 2 + P ) % P;
                    const size_t k = (size_t)j * Q + i;
                    px[k] = (float)( hash2( wi, wj, seed ) + i - 2 );
                    py[k] = (float)( hash2( wi, wj, seed + 1 ) + j - 2 );
                    pid[k] = (float)hash2( wi, wj, seed + 2 );
                }
            }

            Out operator () ( double x, double y, int R = 2 ) const
            {
                const double xi = std::floor( x ), yi = std::floor( y );
                double f1 = 99, id = 0;
                long kn = 0;
                for ( int j = -1; j <= 1; ++j )
                {
                    const long row = (long)( ( yi + j + 2 ) * Q + 2 + xi );
                    for ( int i = -1; i <= 1; ++i )
                    {
                        const long k = row + i;
                        const double dx = (double)px[k] - x, dy = (double)py[k] - y;
                        const double d = dx * dx + dy * dy;
                        if ( d < f1 ) { f1 = d; id = pid[k]; kn = k; }
                    }
                }

                double edge = 99;
                if ( R > 1 )
                {
                    const double ax = px[kn], ay = py[kn];
                    for ( int j = -2; j <= 2; ++j )
                    {
                        const long row = (long)( ( yi + j + 2 ) * Q + 2 + xi );
                        for ( int i = -2; i <= 2; ++i )
                        {
                            const long k = row + i;
                            if ( k == kn ) continue;
                            const double bx = px[k], by = py[k];
                            const double ex = bx - ax, ey = by - ay;
                            const double el = std::sqrt( ex * ex + ey * ey );
                            const double e = ( ( ax + bx ) * 0.5 - x ) * ex / el
                                           + ( ( ay + by ) * 0.5 - y ) * ey / el;
                            if ( e < edge ) edge = e;
                        }
                    }
                }

                Out o;
                o.f1 = std::sqrt( f1 ); o.edge = edge; o.id = id;
                o.dx = x - px[kn]; o.dy = y - py[kn];
                return o;
            }
        };

        struct Texture { std::vector<unsigned char> data; };

        inline Texture build()
        {
            const Fbm warpA( 4, 2, 11 ), warpB( 4, 2, 23 );
            const Worley rockCells( 7, 101 ), rockChips( 23, 211 );
            const Fbm rockGrain( 16, 3, 307 );
            const Worley leafCells( 26, 401 ), stoneCells( 12, 601 );
            const Fbm soilFbm( 10, 3, 503 );
            const Noise grainA( 180, 701 ), grainB( 90, 709 );
            const Worley pebbles( 18, 801 );
            const Fbm macro( 4, 5, 907 );

            Texture t;
            t.data.resize( (size_t)S * S * 4 );
            for ( int j = 0; j < S; ++j )
            {
                const double v = (double)j / S;
                for ( int i = 0; i < S; ++i )
                {
                    const double u = (double)i / S;
                    const size_t o = ( (size_t)j * S + i ) * 4;

                    // ---- rock
                    double wu = u + warpA( u * 4, v * 4 ) * 0.035;
                    double wv = v + warpB( u * 4, v * 4 ) * 0.035;
                    wu -= std::floor( wu );
                    wv -= std::floor( wv );
                    Worley::Out w = rockCells( wu * 7, wv * 7 );
                    const double ta = w.id * 40.0;
                    const double bevel = smoothstep( 0.0, 0.2, w.edge );
                    const double facet = ( ( w.dx * std::cos( ta ) + w.dy * std::sin( ta ) ) * 0.5
                                         + ( w.id - 0.5 ) * 0.22 ) * bevel;
                    const double joint = smoothstep( 0.0, 0.1 + 0.08 * w.id, w.edge );
                    const Worley::Out chips = rockChips( wu * 23, wv * 23, 2 );
                    const double tb = chips.id * 40.0;
                    const double chipB = smoothstep( 0.0, 0.14, chips.edge );
                    const double chip = ( ( chips.dx * std::cos( tb ) + chips.dy * std::sin( tb ) ) * 0.22
                                        + ( chips.id - 0.5 ) * 0.1 ) * chipB;
                    const double rg = rockGrain( u * 16, v * 16 );
                    double r = ( 0.45 + facet + chip * 0.6 + 0.16 * rg ) * ( 0.66 + 0.34 * joint )
                             * ( 0.94 + 0.06 * chipB );

                    // ---- soil / litter
                    w = leafCells( u * 26, v * 26, 1 );
                    const double leaf = w.id < 0.6
                        ? ( 1 - smoothstep( 0.1 + 0.15 * w.id, 0.45, w.f1 ) ) * ( 0.4 + 0.6 * w.id ) : 0;
                    const double clump = soilFbm( u * 10, v * 10 );
                    const Worley::Out st = stoneCells( u * 12, v * 12, 1 );
                    const double stone = st.id < 0.15 ? ( 1 - smoothstep( 0.06, 0.28, st.f1 ) ) : 0;
                    double g = 0.34 + 0.3 * clump + 0.26 * leaf + 0.45 * stone;

                    // ---- sand
                    const double grain = grainA( u * 180, v * 180 ) * 0.55 + grainB( u * 90, v * 90 ) * 0.45;
                    const Worley::Out pw = pebbles( u * 18, v * 18, 1 );
                    const double ratio = pw.f1 / ( 0.14 + 0.12 * pw.id * 5 );
                    const double pebble = pw.id < 0.2 ? std::max( 0.0, 1 - std::pow( ratio, 2.0 ) ) : 0;
                    double b = 0.45 + 0.2 * grain + 0.5 * std::sqrt( pebble );

                    // ---- generic fbm
                    double a = 0.5 + 0.55 * macro( u * 4, v * 4 );

                    r = r < 0 ? 0 : ( r > 1 ? 1 : r );
                    g = g < 0 ? 0 : ( g > 1 ? 1 : g );
                    b = b < 0 ? 0 : ( b > 1 ? 1 : b );
                    a = a < 0 ? 0 : ( a > 1 ? 1 : a );

                    // Uint8Array stores truncate toward zero
                    t.data[o] = (unsigned char)( r * 255 );
                    t.data[o + 1] = (unsigned char)( g * 255 );
                    t.data[o + 2] = (unsigned char)( b * 255 );
                    t.data[o + 3] = (unsigned char)( a * 255 );
                }
            }
            return t;
        }

        inline const Texture& get()
        {
            static const Texture tex = build();
            return tex;
        }

        // bilinear sample of one channel of the repeating detail texture at uv
        inline double sample( const Texture& tex, double u, double v, int c )
        {
            const double Sd = (double)S;
            const double x = u * Sd - 0.5, y = v * Sd - 0.5;
            const double xiD = std::floor( x ), yiD = std::floor( y );
            const double tx = x - xiD, ty = y - yiD;
            int xi = (int)xiD, yi = (int)yiD;
            int x0 = xi % S; if ( x0 < 0 ) x0 += S;
            int y0 = yi % S; if ( y0 < 0 ) y0 += S;
            const int x1 = ( x0 + 1 ) % S, y1 = ( y0 + 1 ) % S;
            const int a = tex.data[( (size_t)y0 * S + x0 ) * 4 + c];
            const int b = tex.data[( (size_t)y0 * S + x1 ) * 4 + c];
            const int e = tex.data[( (size_t)y1 * S + x0 ) * 4 + c];
            const int f = tex.data[( (size_t)y1 * S + x1 ) * 4 + c];
            return ( ( (double)a * ( 1 - tx ) + (double)b * tx ) * ( 1 - ty )
                   + ( (double)e * ( 1 - tx ) + (double)f * tx ) * ty ) / 255;
        }
    } // namespace vegdetail

    // ==================================================================== records
    // JS objects keep doubles; the records are narrowed to float only when packed for VegResult.
    struct VegRec
    {
        double x = 0, y = 0, z = 0, s = 1, sy = 1, yaw = 0, la = 0, l = 0, H = 0, seed = 0;
    };

    struct VegCover
    {
        double h = 0, ny = 0, slope = 0, macro = 0, mA = 0, mB = 0;
        double gully = 0, forest = 0, rock = 0, bare = 0, sand = 0, path = 0, scarp = 0;
    };

    // ==================================================================== village obstacles
    // The reference app builds its Village before Vegetation: the village flattens the house pads
    // into TerrainData, then Vegetation feeds VegSite the village footprints + boardwalk polylines
    // instead of the terrain footpaths. Exported verbatim from the reference (bake_veg_village.mjs).
    namespace vegVillage
    {
        struct Footprint { double x, z, r; };
        struct Segment { double x0, z0, x1, z1, hw; };
        struct Pad { double x, z, radius, height, falloff; };

        static const Footprint kFootprints[] = {
            { 41.500000000000000, -111.00000000000000, 6.0000000000000000 },
            { 13.500000000000000, -106.50000000000000, 6.3470712993434653 },
            { 26.500000000000000, -112.00000000000000, 5.7822183814040109 },
            { 62.500000000000000, -106.00000000000000, 6.9854668376768458 },
            { 79.000000000000000, -110.50000000000000, 6.1254107822777391 },
            { 96.000000000000000, -115.50000000000000, 5.8774009099144422 },
            { -3.0000000000000000, -125.00000000000000, 6.0153619241621179 },
            { 16.500000000000000, -130.00000000000000, 6.7908263203000629 },
            { 57.500000000000000, -128.50000000000000, 6.4603886792339624 },
            { 75.500000000000000, -132.50000000000000, 4.3468295701936404 },
            { 96.500000000000000, -135.00000000000000, 6.2644304369257000 },
            { 3.5000000000000000, -151.00000000000000, 6.2918120870983918 },
            { 30.500000000000000, -149.00000000000000, 7.1007936008093457 },
            { 55.000000000000000, -152.50000000000000, 5.7396356140913873 },
            { 78.500000000000000, -156.00000000000000, 6.1254107822777391 },
            { 67.799999999999997, -64.599999999999994, 5.0059481689626182 },
            { 79.799999999999997, -70.400000000000006, 5.0190046219457969 },
            { 37.200000000000003, -72.400000000000006, 4.9182520563948007 },
            { 21.500000000000000, -119.50000000000000, 1.8747548783981962 },
            { 68.000000000000000, -124.00000000000000, 1.8747548783981962 },
            { 89.000000000000000, -146.00000000000000, 1.8747548783981962 },
            { 43.500000000000000, -155.50000000000000, 1.8747548783981962 },
            { 92.500000000000000, -57.500000000000000, 5.5000000000000000 },
            { 40.200000000000003, -113.20000000000000, 3.2808652046684816 },
            { 20.799999999999997, -57.200000000000003, 2.3999999999999999 },
            { 17.899999999999999, -59.799999999999997, 2.3999999999999999 },
            { 63.500000000000000, -55.600000000000001, 2.3999999999999999 },
            { 84.599999999999994, -53.200000000000003, 2.3999999999999999 },
            { 102.50000000000000, -49.799999999999997, 4.0000000000000000 },
            { 41.799999999999997, -64.200000000000003, 2.2000000000000002 },
            { 74.599999999999994, -58.600000000000001, 2.2000000000000002 },
            { 86.400000000000006, -64.000000000000000, 2.2000000000000002 },
        };
        static const Segment kSegments[] = {
            { 55.000000000000000, -65.209999999999994, 54.952169660893738, -66.211449206017946, 0.90000000000000002 },
            { 54.952169660893738, -66.211449206017946, 54.919264091987685, -67.213500203422228, 0.90000000000000002 },
            { 54.919264091987685, -67.213500203422228, 54.889074226256469, -68.215630293586017, 0.90000000000000002 },
            { 54.889074226256469, -68.215630293586017, 54.849042745775662, -69.217399049721791, 0.90000000000000002 },
            { 54.849042745775662, -69.217399049721791, 54.787854432921421, -70.218135544499845, 0.90000000000000002 },
            { 54.787854432921421, -70.218135544499845, 54.696715889293522, -71.216394240875445, 0.90000000000000002 },
            { 54.696715889293522, -71.216394240875445, 54.570346314869504, -72.211009804052367, 0.90000000000000002 },
            { 54.570346314869504, -72.211009804052367, 54.420446970031406, -73.202275447458632, 0.90000000000000002 },
            { 54.420446970031406, -73.202275447458632, 54.254600140467360, -74.191037302429905, 0.90000000000000002 },
            { 54.254600140467360, -74.191037302429905, 54.073883330918406, -75.177254185089609, 0.90000000000000002 },
            { 54.073883330918406, -75.177254185089609, 53.878907008871586, -76.160775091983552, 0.90000000000000002 },
            { 53.878907008871586, -76.160775091983552, 53.669926583264434, -77.141373915539006, 0.90000000000000002 },
            { 53.669926583264434, -77.141373915539006, 53.446883650031772, -78.118832252323756, 0.90000000000000002 },
            { 53.446883650031772, -78.118832252323756, 53.209424542979896, -79.092936610562816, 0.90000000000000002 },
            { 53.209424542979896, -79.092936610562816, 52.956948950080218, -80.063255384563021, 0.90000000000000002 },
            { 52.956948950080218, -80.063255384563021, 52.688558817909907, -81.029246193269344, 0.90000000000000002 },
            { 52.688558817909907, -81.029246193269344, 52.402988637858094, -81.990284499023204, 0.90000000000000002 },
            { 52.402988637858094, -81.990284499023204, 52.094769407010922, -82.944203603090330, 0.90000000000000002 },
            { 52.094769407010922, -82.944203603090330, 51.762397175890975, -83.890091799861409, 0.90000000000000002 },
            { 51.762397175890975, -83.890091799861409, 51.410266506560909, -84.828855605828082, 0.90000000000000002 },
            { 51.410266506560909, -84.828855605828082, 51.042325113993165, -85.761501029724599, 0.90000000000000002 },
            { 51.042325113993165, -85.761501029724599, 50.662132705605089, -86.689233496727496, 0.90000000000000002 },
            { 50.662132705605089, -86.689233496727496, 50.273035319680865, -87.613265003006660, 0.90000000000000002 },
            { 50.273035319680865, -87.613265003006660, 49.878242356505069, -88.534877070428536, 0.90000000000000002 },
            { 49.878242356505069, -88.534877070428536, 49.480918263173884, -89.455449403784144, 0.90000000000000002 },
            { 49.480918263173884, -89.455449403784144, 49.084363489233446, -90.376304667446036, 0.90000000000000002 },
            { 49.084363489233446, -90.376304667446036, 48.692057255832964, -91.298909483682536, 0.90000000000000002 },
            { 48.692057255832964, -91.298909483682536, 48.307142317569486, -92.224627691436041, 0.90000000000000002 },
            { 48.307142317569486, -92.224627691436041, 47.918078136014863, -93.148676567119296, 0.90000000000000002 },
            { 47.918078136014863, -93.148676567119296, 47.521427319675240, -94.069500769389435, 0.90000000000000002 },
            { 47.521427319675240, -94.069500769389435, 47.120036647105294, -94.988256864293874, 0.90000000000000002 },
            { 47.120036647105294, -94.988256864293874, 46.716805030756298, -95.906163892455695, 0.90000000000000002 },
            { 46.716805030756298, -95.906163892455695, 46.314698655625172, -96.824638795799686, 0.90000000000000002 },
            { 46.314698655625172, -96.824638795799686, 45.916966016254591, -97.745010299811270, 0.90000000000000002 },
            { 45.916966016254591, -97.745010299811270, 45.527185534312295, -98.668648771018468, 0.90000000000000002 },
            { 45.527185534312295, -98.668648771018468, 45.149223390338207, -99.597387968560582, 0.90000000000000002 },
            { 45.149223390338207, -99.597387968560582, 44.787810004365319, -100.53252504848683, 0.90000000000000002 },
            { 44.787810004365319, -100.53252504848683, 44.445679477736057, -101.47495223430415, 0.90000000000000002 },
            { 44.445679477736057, -101.47495223430415, 44.120608155021003, -102.42331697582955, 0.90000000000000002 },
            { 44.120608155021003, -102.42331697582955, 43.809073867697869, -103.37625228790741, 0.90000000000000002 },
            { 43.809073867697869, -103.37625228790741, 43.506587725476066, -104.33213000903285, 0.90000000000000002 },
            { 43.506587725476066, -104.33213000903285, 43.207935299637484, -105.28918591192469, 0.90000000000000002 },
            { 43.207935299637484, -105.28918591192469, 42.907547478995312, -106.24570453912264, 0.90000000000000002 },
            { 42.907547478995312, -106.24570453912264, 42.600000000000023, -107.20000000000002, 0.90000000000000002 },
            { 42.600000000000023, -107.20000000000002, 42.600000000000023, -107.20000000000002, 0.90000000000000002 },
            { 36.799999999999997, -110.59999999999999, 35.825197561346172, -110.34349585769242, 0.55000000000000004 },
            { 35.825197561346172, -110.34349585769242, 34.848601541928410, -110.09387883606898, 0.55000000000000004 },
            { 34.848601541928410, -110.09387883606898, 33.872978853300637, -109.84049863889010, 0.55000000000000004 },
            { 33.872978853300637, -109.84049863889010, 32.901234102266429, -109.57268506938675, 0.55000000000000004 },
            { 32.901234102266429, -109.57268506938675, 31.936797234773337, -109.27972374264071, 0.55000000000000004 },
            { 31.936797234773337, -109.27972374264071, 30.982490490717396, -108.95527408035923, 0.55000000000000004 },
            { 30.982490490717396, -108.95527408035923, 30.036473745922969, -108.60732388216601, 0.55000000000000004 },
            { 30.036473745922969, -108.60732388216601, 29.095195762817511, -108.24671552582952, 0.55000000000000004 },
            { 29.095195762817511, -108.24671552582952, 28.154651479274261, -107.88419232330767, 0.55000000000000004 },
            { 28.154651479274261, -107.88419232330767, 27.399999999999991, -107.59999999999998, 0.55000000000000004 },
            { 46.799999999999997, -97.799999999999997, 47.805024515836386, -97.907139616553238, 0.55000000000000004 },
            { 47.805024515836386, -97.907139616553238, 48.809747996463869, -98.017047351601008, 0.55000000000000004 },
            { 48.809747996463869, -98.017047351601008, 49.814418142191350, -98.127418191284576, 0.55000000000000004 },
            { 49.814418142191350, -98.127418191284576, 50.819293160369980, -98.235916246862956, 0.55000000000000004 },
            { 50.819293160369980, -98.235916246862956, 51.824599005675999, -98.340330116207426, 0.55000000000000004 },
            { 51.824599005675999, -98.340330116207426, 52.830510837594915, -98.438708214169381, 0.55000000000000004 },
            { 52.830510837594915, -98.438708214169381, 53.837139984346081, -98.529472257214763, 0.55000000000000004 },
            { 53.837139984346081, -98.529472257214763, 54.844446795172416, -98.612615920012956, 0.55000000000000004 },
            { 54.844446795172416, -98.612615920012956, 55.852190946340635, -98.689939097228489, 0.55000000000000004 },
            { 55.852190946340635, -98.689939097228489, 56.860261219795227, -98.763111780637161, 0.55000000000000004 },
            { 56.860261219795227, -98.763111780637161, 57.868523181702493, -98.833594652171016, 0.55000000000000004 },
            { 57.868523181702493, -98.833594652171016, 58.876876242231106, -98.902725462313541, 0.55000000000000004 },
            { 58.876876242231106, -98.902725462313541, 59.885233351207887, -98.971782359659116, 0.55000000000000004 },
            { 59.885233351207887, -98.971782359659116, 60.893510510530930, -99.042040440819093, 0.55000000000000004 },
            { 60.893510510530930, -99.042040440819093, 61.700000000000017, -99.099999999999966, 0.55000000000000004 },
        };
        static const Pad kPads[] = {
            { 13.625697817653366, -105.45755093235344, 5.0130138977091923, 3.1009454605807538, 3.5000000000000000 },
            { 26.460042653015414, -111.50159914684869, 4.0845078940332522, 3.4564889355470636, 3.5000000000000000 },
            { 62.390183241688490, -104.90549541819418, 5.6150729063673248, 3.6268499896694508, 3.5000000000000000 },
            { 78.829921905245470, -109.56534849185128, 4.8719251962384513, 3.4837002661247349, 3.5000000000000000 },
            { 95.852239896669332, -115.02233175543719, 4.1897300677553453, 3.5600614062652522, 3.5000000000000000 },
            { -2.7926818580731743, -124.07289742313593, 4.7432533126077780, 4.7099500481541625, 3.5000000000000000 },
            { 16.609816758311510, -128.90549541819416, 5.4088159097779203, 4.6159820029509016, 3.5000000000000000 },
            { 57.450020830729322, -127.50124973960503, 4.9861498055439926, 4.6641391549255173, 3.5000000000000000 },
            { 75.400665334602465, -132.00996671107939, 4.1897300677553453, 4.5576965500488624, 3.5000000000000000 },
            { 96.201161767414689, -134.09822635282168, 4.9381569615527248, 4.5334559546558211, 3.5000000000000000 },
            { 3.6790295734258240, -150.01615630721187, 4.9861498055439926, 6.3951893716036485, 3.5000000000000000 },
            { 30.545987734314629, -147.85091987733986, 5.7122546133750944, 6.3356901535051735, 3.5000000000000000 },
            { 54.970017996760276, -152.00089973003239, 4.1948684188300893, 6.7261624189822351, 3.5000000000000000 },
            { 78.292681858073180, -155.07289742313591, 4.8719251962384513, 6.4798912287468688, 3.5000000000000000 },
            { 41.500000000000000, -111.00000000000000, 5.5000000000000000, 3.6993102884292601, 4.0000000000000000 },
        };

        // TerrainData.flatten() (reference/src/world/TerrainData.js): flatten a circular pad,
        // lowering heights toward the pad height and fading the rock mask out under it.
        inline void applyPad( std::vector<float>& heights, std::vector<float>& rock, int res, double texel,
                              double origin, const Pad& p )
        {
            const double r = p.radius + p.falloff;
            const int i0 = (int)std::max( 0.0, std::floor( ( p.x - r - origin ) / texel ) );
            const int i1 = (int)std::min( (double)res - 1, std::ceil( ( p.x + r - origin ) / texel ) );
            const int j0 = (int)std::max( 0.0, std::floor( ( p.z - r - origin ) / texel ) );
            const int j1 = (int)std::min( (double)res - 1, std::ceil( ( p.z + r - origin ) / texel ) );
            for ( int j = j0; j <= j1; ++j )
                for ( int i = i0; i <= i1; ++i )
                {
                    const double px = origin + ( i + 0.5 ) * texel, pz = origin + ( j + 0.5 ) * texel;
                    const double d = std::hypot( px - p.x, pz - p.z );
                    const double t = 1.0 - smoothstep( p.radius, r, d );
                    const size_t k = (size_t)j * res + i;
                    heights[k] = (float)lerp( heights[k], p.height, t );
                    rock[k] = (float)( rock[k] * ( 1.0 - t ) );
                }
        }
    }

    // ==================================================================== VegSite (Scatter.js)
    struct VegSite
    {
        // terrain view: Float32 height / rock, uint8 masks (1 m grid)
        double size = 2048.0, texel = 1.0, origin = -1024.0;
        int res = 2048;
        const float* heightArr = nullptr;
        const float* rockArr = nullptr;
        const unsigned char* sandArr = nullptr;
        const unsigned char* pathArr = nullptr;
        const unsigned char* gullyArr = nullptr;
        const unsigned char* scarpArr = nullptr;
        bool hasScarp = false;

        Noise2D noise, noise2;
        double villageX = 40, villageZ = -118;  // WORLD.village.center
        double spawnX = 18, spawnZ = -60;       // WORLD.spawn.position
        bool hasVillage = false;

        struct Segment { double x0, z0, x1, z1, hw; };
        std::vector<Segment> segments;
        double bx0 = 0, bz0 = 0, bx1 = 0, bz1 = 0;

        VegSite( const TerrainGenerator& gen, const TerrainResult& terrain ) :
            heightArr( gen.heights.data() ), rockArr( gen.rock.data() ),
            sandArr( terrain.mask[1].data() ), pathArr( terrain.mask[2].data() ),
            gullyArr( terrain.mask[3].data() ), scarpArr( terrain.mask[6].data() ),
            hasScarp( !terrain.mask[6].empty() ),
            noise( 1234u ), noise2( 1234u * 7u + 3u )
        {
            size = gen.size; res = gen.res; texel = gen.texel; origin = gen.origin;
            // obstacles: the reference Village's footprints + boardwalk polylines (see vegVillage).
            // This is the demo's hasVillage=true branch -- the old terrain-paths-only bake is what
            // the reference's "no village object" branch produced.
            // bounds for a cheap early out (grown from footprints + segments, as setObstacles does)
            bx0 = bz0 = std::numeric_limits<double>::infinity();
            bx1 = bz1 = -std::numeric_limits<double>::infinity();
            hasVillage = true;
            for ( size_t i = 0; i < sizeof( vegVillage::kFootprints ) / sizeof( vegVillage::kFootprints[0] ); ++i )
            {
                const vegVillage::Footprint& f = vegVillage::kFootprints[i];
                grow( f.x, f.z, f.r );
            }
            for ( size_t i = 0; i < sizeof( vegVillage::kSegments ) / sizeof( vegVillage::kSegments[0] ); ++i )
            {
                const vegVillage::Segment& s = vegVillage::kSegments[i];
                Segment g;
                g.x0 = s.x0; g.z0 = s.z0; g.x1 = s.x1; g.z1 = s.z1; g.hw = s.hw;
                segments.push_back( g );
            }
            for ( size_t i = 0; i < segments.size(); ++i )
            {
                grow( segments[i].x0, segments[i].z0, segments[i].hw );
                grow( segments[i].x1, segments[i].z1, segments[i].hw );
            }
        }

        void grow( double x, double z, double r )
        {
            bx0 = std::min( bx0, x - r ); bx1 = std::max( bx1, x + r );
            bz0 = std::min( bz0, z - r ); bz1 = std::max( bz1, z + r );
        }

        // ------------------------------------------------ bilinear queries on the terrain
        double heightAt( double x, double z ) const
        {
            const double fx = ( x - origin ) / texel - 0.5, fz = ( z - origin ) / texel - 0.5;
            if ( fx < 0 || fz < 0 || fx >= res - 1 || fz >= res - 1 ) return -90;
            const int i = (int)std::floor( fx ), j = (int)std::floor( fz );
            const double tx = fx - i, tz = fz - j;
            const size_t k = (size_t)j * res + i;
            const double a = heightArr[k], b = heightArr[k + 1];
            const double c = heightArr[k + res], d = heightArr[k + res + 1];
            return ( a * ( 1 - tx ) + b * tx ) * ( 1 - tz ) + ( c * ( 1 - tx ) + d * tx ) * tz;
        }

        double height( double x, double z ) const { return heightAt( x, z ); }

        void normalAt( double x, double z, double& nx, double& ny, double& nz ) const
        {
            const double e = texel;
            const double hx = heightAt( x + e, z ) - heightAt( x - e, z );
            const double hz = heightAt( x, z + e ) - heightAt( x, z - e );
            nx = -hx; ny = 2 * e; nz = -hz;
            double len = std::sqrt( nx * nx + ny * ny + nz * nz ); // three.js Vector3.normalize
            if ( len == 0 ) len = 1;
            nx /= len; ny /= len; nz /= len;
        }

        double normalY( double x, double z ) const
        {
            double nx, ny, nz;
            normalAt( x, z, nx, ny, nz );
            return ny;
        }

        // bilinear sample of a terrain mask array (Float32 0..1 or Uint8 0..255)
        template <typename T>
        double maskAt( const T* arr, double x, double z, double scale ) const
        {
            const double fx = ( x - origin ) / texel - 0.5, fz = ( z - origin ) / texel - 0.5;
            if ( fx < 0 || fz < 0 || fx >= res - 1 || fz >= res - 1 ) return 0;
            const int i = (int)std::floor( fx ), j = (int)std::floor( fz );
            const double tx = fx - i, tz = fz - j;
            const size_t k = (size_t)j * res + i;
            return ( ( (double)arr[k] * ( 1 - tx ) + (double)arr[k + 1] * tx ) * ( 1 - tz )
                   + ( (double)arr[k + res] * ( 1 - tx ) + (double)arr[k + res + 1] * tx ) * tz ) * scale;
        }

        double rock( double x, double z ) const { return maskAt( rockArr, x, z, 1 ); }

        double detailAt( double u, double v, int c ) const
        {
            return vegdetail::sample( vegdetail::get(), u, v, c );
        }

        double villageDist( double x, double z ) const { return std::hypot( x - villageX, z - villageZ ); }
        double spawnDist( double x, double z ) const { return std::hypot( x - spawnX, z - spawnZ ); }

        double pathDist( double x, double z ) const
        {
            const double cz = clampD( z, vegRules::pathZ0, vegRules::pathZ1 );
            return std::hypot( x - vegRules::pathX, z - cz );
        }

        bool inBay( double x, double z ) const
        {
            return std::abs( x - 10 ) < 235 && z > -245 && z < -30;
        }

        // distance from (x, z) to the nearest footpath edge (negative inside a path)
        double pathDistance( double x, double z ) const
        {
            double best = std::numeric_limits<double>::infinity();
            const std::vector<PathDef>& P = pathData();
            for ( size_t i = 0; i < P.size(); ++i )
                best = std::min( best, polylineDistance( P[i].pts, x, z ) - P[i].w );
            return best;
        }

        // distance from (x, z) to the nearest footprint / boardwalk edge (large if far away)
        double obstacleDist( double x, double z ) const
        {
            const double pad = 25;
            if ( x < bx0 - pad || x > bx1 + pad || z < bz0 - pad || z > bz1 + pad ) return 1e9;
            double d = 1e9;
            for ( size_t i = 0; i < sizeof( vegVillage::kFootprints ) / sizeof( vegVillage::kFootprints[0] ); ++i )
            {
                const vegVillage::Footprint& f = vegVillage::kFootprints[i];
                d = std::min( d, std::hypot( x - f.x, z - f.z ) - f.r );
            }
            for ( size_t i = 0; i < segments.size(); ++i )
            {
                const Segment& g = segments[i];
                const double dx = g.x1 - g.x0, dz = g.z1 - g.z0;
                double l2 = dx * dx + dz * dz;
                if ( l2 == 0 ) l2 = 1;
                const double t = clampD( ( ( x - g.x0 ) * dx + ( z - g.z0 ) * dz ) / l2, 0, 1 );
                d = std::min( d, std::hypot( x - g.x0 - dx * t, z - g.z0 - dz * t ) - g.hw );
            }
            return d;
        }

        // ground height under a trunk (lowest point of the footprint so nothing floats)
        double groundY( double x, double z, double r ) const
        {
            double h = heightAt( x, z );
            if ( r > 0 )
            {
                h = std::min( h, heightAt( x + r, z ) );
                h = std::min( h, heightAt( x - r, z ) );
                h = std::min( h, heightAt( x, z + r ) );
                h = std::min( h, heightAt( x, z - r ) );
            }
            return h;
        }

        void downhill( double x, double z, double& dx, double& dz ) const
        {
            double nx, ny, nz;
            normalAt( x, z, nx, ny, nz );
            const double l = std::hypot( nx, nz );
            if ( l > 1e-4 ) { dx = nx / l; dz = nz / l; }
            else { dx = 0; dz = 1; }
        }

        // Land cover at (x, z), matching Terrain.js / Scatter.js cover()
        void cover( double x, double z, VegCover& out ) const
        {
            const double h = heightAt( x, z );
            const double ny = normalY( x, z );
            const double slope = 1 - ny;
            static const double c07 = std::cos( 0.7 ), s07 = std::sin( 0.7 );
            static const double c21 = std::cos( 2.1 ), s21 = std::sin( 2.1 );
            const double ax = x * c07 - z * s07, az = x * s07 + z * c07;
            const double bx = x * c21 - z * s21, bz = x * s21 + z * c21;
            const double mA = detailAt( ax / 173, az / 173, 3 );
            const double mB = detailAt( bx / 47, bz / 47, 3 );
            const double macro = mA * 0.6 + mB * 0.4;
            const double gully = maskAt( gullyArr, x, z, 1.0 / 255 ) * smoothstep( -0.5, 0.5, h );
            const double forest = clampD( smoothstep( 9, 24, h + ( macro - 0.5 ) * 18 )
                                        + smoothstep( 0.18, 0.36, slope ) + gully * 0.6, 0, 1 );
            const double rk = rock( x, z );
            out.h = h; out.ny = ny; out.slope = slope; out.macro = macro; out.mA = mA; out.mB = mB;
            out.gully = gully; out.forest = forest; out.rock = rk;
            out.bare = std::max( rk * 1.4, smoothstep( 0.42, 0.55, slope ) );
            out.sand = maskAt( sandArr, x, z, 1.0 / 255 );
            out.path = maskAt( pathArr, x, z, 1.0 / 255 );
            out.scarp = hasScarp ? maskAt( scarpArr, x, z, 1.0 / 255 ) : 0;
        }

        struct AllowedOpts
        {
            double minH = vegRules::minHeight, maxBare = 0.35, clear = 0;
            double maxSand = 0.5, maxPath = 0.3;
            bool big = false;
        };

        // Common exclusion test; returns true if a plant of radius "clear" may stand at (x, z).
        // The options are always supplied explicitly: a default argument of AllowedOpts() would
        // force its default member initializers to be evaluated before this enclosing class is
        // complete, which GCC rejects ("... required before the end of its enclosing class").
        bool allowed( double x, double z, const VegCover& c, const AllowedOpts& o ) const
        {
            if ( c.h < o.minH || c.bare > o.maxBare || c.sand > o.maxSand || c.path > o.maxPath ) return false;
            if ( c.scarp > 0.3 ) return false;
            if ( spawnDist( x, z ) < vegRules::spawnClear + o.clear ) return false;
            if ( pathDist( x, z ) < ( o.big ? vegRules::pathClear : vegRules::pathClear * 0.5 ) ) return false;
            if ( obstacleDist( x, z ) < vegRules::obstacleClear + o.clear ) return false;
            if ( pathDistance( x, z ) < 0.6 + o.clear * 0.5 ) return false;
            return true;
        }

        // Open meadow slopes away from the village (the headlands)
        double headland( double x, double z, const VegCover& c, bool sandOk ) const
        {
            if ( c.h < 2.3 || c.h > 80 || c.bare > 0.45 || c.path > 0.3 ) return 0;
            const double dv = villageDist( x, z );
            const double away = smoothstep( vegRules::villageRadius + 5, vegRules::villageRadius + 40, dv );
            if ( away <= 0 ) return 0;
            const double exposed = smoothstep( 18, 55, c.h ) * ( 1 - c.gully );
            const double shelter = 1 - 0.6 * exposed + 0.5 * c.gully;
            return away * shelter * ( sandOk ? 1 : 1 - smoothstep( 0.35, 0.7, c.sand ) )
                 * ( 1 - smoothstep( 0.25, 0.45, c.rock ) );
        }
    };

    // ============================================== spatial hash of placed plants (Occupancy)
    struct Occupancy
    {
        double cell;
        std::unordered_map<long long, std::vector<std::array<double, 4> > > map;

        explicit Occupancy( double c = 4 ) : cell( c ) {}

        static long long key( int i, int j ) { return ( (long long)( i + 32768 ) ) * 65536 + ( j + 32768 ); }

        void add( double x, double z, double r )
        {
            const int i = (int)std::floor( x / cell ), j = (int)std::floor( z / cell );
            std::vector<std::array<double, 4> >& a = map[key( i, j )];
            a.push_back( { { x, z, r, 0.0 } } );
        }

        // true if a circle (x, z, r) is free
        bool free( double x, double z, double r, double spacing = 1 ) const
        {
            const double reach = r + 8;
            const double c = cell;
            const int i0 = (int)std::floor( ( x - reach ) / c ), i1 = (int)std::floor( ( x + reach ) / c );
            const int j0 = (int)std::floor( ( z - reach ) / c ), j1 = (int)std::floor( ( z + reach ) / c );
            for ( int j = j0; j <= j1; ++j ) for ( int i = i0; i <= i1; ++i )
            {
                std::unordered_map<long long, std::vector<std::array<double, 4> > >::const_iterator it =
                    map.find( key( i, j ) );
                if ( it == map.end() ) continue;
                const std::vector<std::array<double, 4> >& a = it->second;
                for ( size_t k = 0; k < a.size(); ++k )
                {
                    const double dx = a[k][0] - x, dz = a[k][1] - z;
                    const double d = ( a[k][2] + r ) * spacing;
                    if ( dx * dx + dz * dz < d * d ) return false;
                }
            }
            return true;
        }
    };

    // Jittered-grid dart throwing over a rectangle.
    template <typename Fn>
    inline void vegScatter( Mulberry32& rand, double x0, double z0, double x1, double z1,
                            double step, Fn fn )
    {
        for ( double z = z0; z < z1; z += step )
        {
            for ( double x = x0; x < x1; x += step )
            {
                // argument evaluation order is source order in JS: x first, then z
                const double fx = x + rand.next() * step;
                const double fz = z + rand.next() * step;
                fn( fx, fz );
            }
        }
    }

    // ==================================================================== scatterVegetation
    struct ScatterOut
    {
        std::vector<VegRec> palms, trees, bananas, shrubs, youngPalms;
        std::vector<VegRec> ferns, monsteras, elephantEars, heliconias, strelitzias;
        int villagePalms = 0;
    };

    inline ScatterOut scatterVegetation( VegSite& site, int seed = 99 )
    {
        Mulberry32 rand( (uint32_t)seed );
        Occupancy occ( 4 );
        Occupancy occT( 6 );
        const Noise2D& N = site.noise;
        const Noise2D& N2 = site.noise2;
        ScatterOut out;
        VegCover c;

        // island bounds; the headlands either side of the bay reach south to z ~ +320 (HZ1)
        const double X0 = -660, X1 = 660, Z0 = -900, Z1 = -20, HZ1 = 320;

        // --- broadleaf trees: a closed canopy on the forest ground --------------------------------
        vegScatter( rand, X0, Z0, X1, HZ1, 4.6, [&]( double x, double z )
        {
            site.cover( x, z, c );
            if ( c.h < 3 ) return;
            const double clump = N.fbm( x / 60, z / 60, 3 ) * 0.6 + N2.fbm( x / 17, z / 17, 2 ) * 0.4;
            double p = c.forest > 0.5 ? 0.9
                : smoothstep( 0.15, 0.5, c.forest ) * 0.38 * smoothstep( -0.25, 0.2, clump ) + 0.008;
            if ( z > Z1 ) p = c.forest > 0.5 ? 0.45 * smoothstep( -0.2, 0.2, clump ) : p;
            if ( c.forest <= 0.5 )
                p += site.headland( x, z, c, false )
                   * ( 0.9 * smoothstep( -0.2, 0.2, clump ) + 0.1 );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 3; ao.maxBare = 0.3; ao.clear = 5; ao.big = true;
            if ( !site.allowed( x, z, c, ao ) ) return;
            const bool sub = c.forest > 0.5 && rand.next() < 0.3;
            double s = sub ? 0.55 + rand.next() * 0.2 : 0.8 + rand.next() * 0.5;
            s = s * ( c.forest > 0.5 ? 1 : 0.85 ) * ( rand.next() < 0.08 ? 1.3 : 1 );
            const double syBase = 0.78 + rand.next() * 0.34;
            const double syExtra = ( rand.next() < 0.1 ) ? 0.25 : 0; // sequenced: JS + is left-to-right
            const double sy = syBase + syExtra;
            const double r = 2.5 * s;
            if ( !occT.free( x, z, r, 1 ) ) return;
            occT.add( x, z, r );
            occ.add( x, z, 0.5 * s );
            const double yaw = rand.next() * TAU;
            VegRec rec;
            rec.x = x;
            rec.y = site.groundY( x, z, 0.6 ) - 0.15;
            rec.z = z; rec.s = s; rec.sy = sy; rec.yaw = yaw;
            rec.la = yaw; rec.l = sy; rec.H = 12.5 * s * sy;
            rec.seed = rand.next();
            out.trees.push_back( rec );
        } );

        // --- coconut palms along the back of the beach (groves, leaning to the sea) ---------------
        auto beachPalm = [&]( double x, double z, double h ) -> VegRec
        {
            double dhx, dhz;
            site.downhill( x, z, dhx, dhz );
            const double lx = dhx * 0.35, lz = 1 + dhz * 0.35; // mostly toward the sea (+z)
            const double la = std::atan2( lz, lx ) + ( rand.next() - 0.5 ) * 1.1;
            const double nearShore = 1 - smoothstep( 2.3, 5.5, h );
            const double lean = ( 0.1 + 0.32 * nearShore ) * ( 0.55 + 0.75 * rand.next() );
            const double s = 0.85 + rand.next() * 0.32;
            const double H = ( 7 + rand.next() * 6.5 ) * ( 0.9 + 0.2 * s );
            VegRec rec;
            rec.x = x;
            rec.y = site.groundY( x, z, 0.35 ) - 0.05;
            rec.z = z; rec.s = s;
            rec.yaw = rand.next() * TAU;
            rec.la = la; rec.l = lean; rec.H = H;
            rec.seed = rand.next();
            rec.sy = 1;
            return rec;
        };

        vegScatter( rand, -240, -230, 250, -40, 3.4, [&]( double x, double z )
        {
            if ( !site.inBay( x, z ) ) return;
            if ( site.villageDist( x, z ) < vegRules::villageRadius ) return;
            site.cover( x, z, c );
            const double grove = N.fbm( x / 48, z / 48, 3 ) + 0.4 * N2.fbm( x / 17, z / 17, 2 );
            const double band = smoothstep( 1.95, 2.35, c.h ) * ( 1 - smoothstep( 5.2, 7.2, c.h ) );
            const double p = 0.5 * smoothstep( -0.28, 0.22, grove ) * band;
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao;
            ao.minH = 2.0; ao.maxBare = 0.2; ao.clear = 3; ao.big = true; ao.maxSand = 1.01; ao.maxPath = 0.5;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.9 ) return;
            if ( !occ.free( x, z, 1.95, 1 ) || !occT.free( x, z, 1.5, 1 ) ) return;
            occ.add( x, z, 1.95 );
            out.palms.push_back( beachPalm( x, z, c.h ) );
        } );

        // --- a few palms inside the village radius -----------------------------------------------
        struct VCand { double x, z, h, r; };
        std::vector<VCand> vc;
        vegScatter( rand, -70, -220, 150, -60, 3.5, [&]( double x, double z )
        {
            if ( site.villageDist( x, z ) >= vegRules::villageRadius ) return;
            if ( !site.hasVillage && z < -106 ) return; // unknown houses: stay on the beach edge
            site.cover( x, z, c );
            if ( c.h < 2.05 || c.h > 14 || c.bare > 0.2 || c.ny < 0.9 ) return;
            if ( site.pathDist( x, z ) < vegRules::pathClear
              || site.spawnDist( x, z ) < vegRules::spawnClear + 3 ) return;
            const double od = site.obstacleDist( x, z );
            if ( od < 3.5 ) return;
            const double between = site.hasVillage ? smoothstep( 4.5, 6, od ) * ( 1 - smoothstep( 10, 16, od ) ) : 0;
            const double beach = smoothstep( 2.0, 2.3, c.h ) * ( 1 - smoothstep( 3.6, 4.4, c.h ) );
            VCand v;
            v.x = x; v.z = z; v.h = c.h;
            v.r = rand.next() * ( 0.25 + std::max( between, beach ) );
            vc.push_back( v );
        } );
        std::stable_sort( vc.begin(), vc.end(), []( const VCand& a, const VCand& b ) { return a.r > b.r; } );

        int village = 0;
        for ( size_t i = 0; i < vc.size(); ++i )
        {
            if ( village >= vegRules::villagePalms ) break;
            const VCand& v = vc[i];
            if ( !occ.free( v.x, v.z, 5.5, 1 ) || !occT.free( v.x, v.z, 3, 1 ) ) continue;
            occ.add( v.x, v.z, 5.5 );
            out.palms.push_back( beachPalm( v.x, v.z, v.h ) );
            ++village;
        }
        out.villagePalms = village;

        // --- palms scattered over the valley and the forest edge ---------------------------------
        vegScatter( rand, X0, Z0, X1, Z1, 12, [&]( double x, double z )
        {
            site.cover( x, z, c );
            const double patch = N2.fbm( x / 110 + 3.3, z / 110 - 1.7, 3 );
            const double p = ( 0.04 + 0.4 * smoothstep( 0.0, 0.45, patch ) )
                           * ( 1 - smoothstep( 60, 160, c.h ) );
            if ( rand.next() > p ) return;
            if ( site.villageDist( x, z ) < vegRules::villageRadius ) return;
            VegSite::AllowedOpts ao; ao.minH = 6; ao.maxBare = 0.2; ao.clear = 3; ao.big = true;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.8 ) return;
            if ( !occ.free( x, z, 2.0, 1 ) || !occT.free( x, z, 1.2, 1 ) ) return;
            occ.add( x, z, 2.0 );
            double dhx, dhz;
            site.downhill( x, z, dhx, dhz );
            const double s = 0.8 + rand.next() * 0.35;
            VegRec rec;
            rec.x = x;
            rec.y = site.groundY( x, z, 0.35 ) - 0.05;
            rec.z = z; rec.s = s;
            rec.yaw = rand.next() * TAU;
            rec.la = std::atan2( dhz, dhx ) + ( rand.next() - 0.5 ) * 1.5;
            rec.l = 0.03 + rand.next() * 0.12;
            rec.H = ( 8 + rand.next() * 7 ) * s;
            rec.seed = rand.next();
            rec.sy = 1;
            out.palms.push_back( rec );
        } );

        // lean clustered palms away from each other (natural "fan" groups)
        for ( size_t i = 0; i < out.palms.size(); ++i )
        {
            VegRec& p = out.palms[i];
            double ax = 0, az = 0;
            for ( size_t j = 0; j < out.palms.size(); ++j )
            {
                const VegRec& q = out.palms[j];
                if ( i == j ) continue;
                const double dx = p.x - q.x, dz = p.z - q.z;
                const double d2 = dx * dx + dz * dz;
                if ( d2 < 25 && d2 > 1e-6 )
                {
                    const double d = std::sqrt( d2 );
                    ax += dx / d * ( 5 - d );
                    az += dz / d * ( 5 - d );
                }
            }
            if ( ax != 0 || az != 0 )
            {
                const double cx = std::cos( p.la ), cz = std::sin( p.la );
                const double mag = std::hypot( ax, az );
                const double w = std::min( 1.0, mag / 3 );
                p.la = std::atan2( cz * ( 1 - w ) + az / mag * w, cx * ( 1 - w ) + ax / mag * w );
                p.l = std::max( p.l, 0.14 + 0.1 * w );
            }
        }

        // --- shrubs ------------------------------------------------------------------------------
        vegScatter( rand, X0, Z0, X1, HZ1, 3.0, [&]( double x, double z )
        {
            site.cover( x, z, c );
            if ( c.h < 2.3 ) return;
            const double thicket = N.fbm( x / 26 + 11.3, z / 26 - 4.1, 3 ) * 0.7
                                 + N2.fbm( x / 9, z / 9, 2 ) * 0.3;
            const double edge = smoothstep( 0.2, 0.45, c.forest ) * ( 1 - smoothstep( 0.75, 0.95, c.forest ) );
            const bool bay = site.inBay( x, z ) && c.h < 5.5;
            double p = edge * 0.75 + c.gully * 0.5 + ( c.forest > 0.9 ? 0.12 : 0 ) + ( bay ? 0.08 : 0.03 );
            const double open = site.headland( x, z, c, true );
            p += open * ( 0.32 + 0.45 * ( 1 - smoothstep( 3.5, 9, c.h ) ) )
               * ( 1 - smoothstep( 0.5, 0.8, c.forest ) );
            p *= smoothstep( -0.2, 0.25, thicket );
            if ( site.villageDist( x, z ) < vegRules::villageRadius ) p *= 0.35;
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 2.3; ao.maxBare = 0.4; ao.clear = 1.2;
            if ( !site.allowed( x, z, c, ao ) ) return;
            const double s = ( 0.75 + rand.next() * 0.8 ) * ( open > 0.3 ? 1.35 : 1 );
            const double sy = 0.65 + rand.next() * 0.65;
            if ( !occ.free( x, z, 0.85 * s, 1 ) ) return;
            occ.add( x, z, 0.85 * s );
            const double yaw = rand.next() * TAU;
            VegRec rec;
            rec.x = x;
            rec.y = site.groundY( x, z, 0.3 ) - 0.08 * s;
            rec.z = z; rec.s = s; rec.sy = sy; rec.yaw = yaw;
            rec.la = yaw; rec.l = -sy; rec.H = 1.6 * s * sy;
            rec.seed = rand.next();
            out.shrubs.push_back( rec );
        } );

        // --- banana groves on the lower slopes around the village --------------------------------
        vegScatter( rand, -280, -420, 360, -40, 4.2, [&]( double x, double z )
        {
            const double dv = site.villageDist( x, z );
            if ( dv > 330 ) return;
            site.cover( x, z, c );
            const double grove = N2.fbm( x / 38 - 5.1, z / 38 + 2.2, 3 );
            const double p = 0.75 * smoothstep( 0.12, 0.38, grove ) * ( 1 - smoothstep( 220, 330, dv ) )
                           * ( 1 - smoothstep( 0.8, 1, c.forest ) * 0.6 );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 3.4; ao.maxBare = 0.2; ao.clear = 1.5;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.82 ) return;
            const double s = 0.8 + rand.next() * 0.45;
            if ( !occ.free( x, z, 1.1 * s, 1 ) ) return;
            occ.add( x, z, 1.1 * s );
            VegRec rec;
            rec.x = x;
            rec.y = site.groundY( x, z, 0.2 ) - 0.05;
            rec.z = z; rec.s = s;
            rec.yaw = rand.next() * TAU;
            rec.la = rand.next() * TAU;
            rec.l = rand.next() * 0.08;
            rec.H = 1.8 * s * ( 0.8 + rand.next() * 0.5 );
            rec.seed = rand.next();
            rec.sy = 1;
            out.bananas.push_back( rec );
        } );

        // --- young palms: grove edges, forest edge, the back of the beach ------------------------
        vegScatter( rand, X0, Z0, X1, Z1, 6.5, [&]( double x, double z )
        {
            site.cover( x, z, c );
            if ( c.h < 2.3 || c.h > 120 ) return;
            const double grove = N.fbm( x / 48, z / 48, 3 );
            const double p = ( site.inBay( x, z ) ? 0.22 : 0.1 )
                           * smoothstep( -0.3, 0.2, grove ) * ( 1 - c.forest * 0.6 );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 2.3; ao.maxBare = 0.2; ao.clear = 1.5;
            if ( !site.allowed( x, z, c, ao ) ) return;
            const double s = 0.7 + rand.next() * 0.6;
            if ( !occ.free( x, z, 1.1 * s, 1 ) ) return;
            occ.add( x, z, 1.1 * s );
            VegRec rec;
            rec.x = x;
            rec.y = c.h - 0.05;
            rec.z = z; rec.s = s;
            rec.yaw = rand.next() * TAU;
            rec.la = rand.next() * TAU;
            rec.l = rand.next() * 0.1;
            rec.H = 0.35 * s;
            rec.seed = rand.next();
            rec.sy = 1;
            out.youngPalms.push_back( rec );
        } );

        // --- ferns: forest floor, gullies, the shady foot of the forest edge ---------------------
        vegScatter( rand, X0, Z0, X1, Z1, 2.2, [&]( double x, double z )
        {
            site.cover( x, z, c );
            if ( c.h < 4 ) return;
            const double fn = N2.fbm( x / 28 - 9.9, z / 28 + 3.7, 3 );
            const double p = ( 0.08 + 0.72 * smoothstep( 0.3, 0.8, c.forest ) + c.gully * 0.4 )
                           * smoothstep( -0.35, 0.2, fn );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 4; ao.maxBare = 0.45; ao.clear = 0.5;
            if ( !site.allowed( x, z, c, ao ) ) return;
            const double s = 0.75 + rand.next() * 0.7;
            if ( !occ.free( x, z, 0.5 * s, 1 ) ) return;
            occ.add( x, z, 0.5 * s );
            VegRec rec;
            rec.x = x;
            rec.y = c.h - 0.03;
            rec.z = z; rec.s = s;
            rec.yaw = rand.next() * TAU;
            rec.la = 0; rec.l = 0; rec.H = 0.05;
            rec.seed = rand.next();
            rec.sy = 1;
            out.ferns.push_back( rec );
        } );

        // --- monstera: clumps on the shaded forest floor -----------------------------------------
        vegScatter( rand, X0, Z0, X1, Z1, 3.2, [&]( double x, double z )
        {
            site.cover( x, z, c );
            if ( c.h < 3.5 ) return;
            const double clump = N2.fbm( x / 22 + 7.7, z / 22 - 1.3, 3 );
            const double dv = site.villageDist( x, z );
            const double garden = dv < 95 ? 0.18 * smoothstep( 0.3, 0.7, c.forest + 0.4 ) : 0;
            const double p = ( 0.5 * smoothstep( 0.35, 0.75, c.forest ) + c.gully * 0.35 + garden )
                           * smoothstep( 0.0, 0.35, clump );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 3.5; ao.maxBare = 0.35; ao.clear = 1.0; ao.maxSand = 0.15;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.75 ) return;
            const double sc = 0.8 + rand.next() * 0.6;
            if ( !occ.free( x, z, 0.9 * sc, 1 ) ) return;
            occ.add( x, z, 0.9 * sc );
            VegRec rec;
            rec.x = x;
            rec.y = c.h - 0.04;
            rec.z = z; rec.s = sc;
            rec.yaw = rand.next() * TAU;
            rec.la = rand.next() * TAU;
            rec.l = rand.next() * 0.05;
            rec.H = 0.02;
            rec.seed = rand.next();
            rec.sy = 1;
            out.monsteras.push_back( rec );
        } );

        // --- elephant ears: damp ground ----------------------------------------------------------
        vegScatter( rand, X0, Z0, X1, Z1, 3.6, [&]( double x, double z )
        {
            site.cover( x, z, c );
            if ( c.h < 2.6 ) return;
            const double clump = N.fbm( x / 30 - 3.1, z / 30 + 8.4, 3 );
            const double damp = c.gully * 0.8 + smoothstep( 7, 3, c.h ) * 0.25
                              + smoothstep( 0.25, 0.5, c.forest ) * ( 1 - smoothstep( 0.7, 0.95, c.forest ) ) * 0.25;
            const double p = damp * smoothstep( 0.05, 0.4, clump );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 2.6; ao.maxBare = 0.3; ao.clear = 1.0; ao.maxSand = 0.15;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.8 ) return;
            const double sc = 0.95 + rand.next() * 0.55;
            if ( !occ.free( x, z, 1.1 * sc, 1 ) ) return;
            occ.add( x, z, 1.1 * sc );
            VegRec rec;
            rec.x = x;
            rec.y = c.h - 0.04;
            rec.z = z; rec.s = sc;
            rec.yaw = rand.next() * TAU;
            rec.la = rand.next() * TAU;
            rec.l = rand.next() * 0.05;
            rec.H = 0.02;
            rec.seed = rand.next();
            rec.sy = 1;
            out.elephantEars.push_back( rec );
        } );

        // --- heliconia: colour around the village and at the sunny forest edge -------------------
        vegScatter( rand, X0, Z0, X1, Z1, 3.4, [&]( double x, double z )
        {
            const double dv = site.villageDist( x, z );
            site.cover( x, z, c );
            if ( c.h < 3 ) return;
            const double edge = smoothstep( 0.2, 0.45, c.forest ) * ( 1 - smoothstep( 0.7, 0.9, c.forest ) );
            const double od = site.obstacleDist( x, z );
            const double village = dv < 110 ? smoothstep( 16, 4, od ) * 0.45 + 0.04 : 0;
            const double p = ( edge * 0.12 + village )
                           * smoothstep( -0.1, 0.3, N2.fbm( x / 18 + 2.2, z / 18 - 6.6, 2 ) );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 3; ao.maxBare = 0.3; ao.clear = 1.2; ao.maxSand = 0.25;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.8 ) return;
            const double sc = 0.85 + rand.next() * 0.35;
            if ( !occ.free( x, z, 0.9 * sc, 1 ) ) return;
            occ.add( x, z, 0.9 * sc );
            VegRec rec;
            rec.x = x;
            rec.y = c.h - 0.04;
            rec.z = z; rec.s = sc;
            rec.yaw = rand.next() * TAU;
            rec.la = rand.next() * TAU;
            rec.l = rand.next() * 0.04;
            rec.H = 0.02;
            rec.seed = rand.next();
            rec.sy = 1;
            out.heliconias.push_back( rec );
        } );

        // --- bird of paradise: planted beside the village houses --------------------------------
        vegScatter( rand, X0, Z0, X1, Z1, 3.0, [&]( double x, double z )
        {
            if ( site.villageDist( x, z ) > 105 ) return;
            site.cover( x, z, c );
            if ( c.h < 3 ) return;
            const double od = site.obstacleDist( x, z );
            const double p = smoothstep( 10, 3.5, od ) * 0.35
                           * smoothstep( -0.2, 0.3, N.fbm( x / 14 - 4.4, z / 14 + 6.6, 2 ) );
            if ( rand.next() > p ) return;
            VegSite::AllowedOpts ao; ao.minH = 3; ao.maxBare = 0.3; ao.clear = 0.8; ao.maxSand = 0.25;
            if ( !site.allowed( x, z, c, ao ) || c.ny < 0.85 ) return;
            const double sc = 0.85 + rand.next() * 0.3;
            if ( !occ.free( x, z, 0.7 * sc, 1 ) ) return;
            occ.add( x, z, 0.7 * sc );
            VegRec rec;
            rec.x = x;
            rec.y = c.h - 0.03;
            rec.z = z; rec.s = sc;
            rec.yaw = rand.next() * TAU;
            rec.la = rand.next() * TAU;
            rec.l = rand.next() * 0.03;
            rec.H = 0.02;
            rec.seed = rand.next();
            rec.sy = 1;
            out.strelitzias.push_back( rec );
        } );

        return out;
    }

    // ==================================================================== buildGrassMask
    struct GrassMask
    {
        int res = 0;
        double texel = 0;
        std::vector<unsigned char> data;
    };

    // RGBA density mask over the whole terrain at 2 m: R dune grass, G tall meadow grass,
    // B sea oats, A beach creeper.
    inline GrassMask buildGrassMask( VegSite& site )
    {
        const double GRASS_MASK_TEXEL = 2;
        GrassMask gm;
        gm.res = (int)jsRound( site.size / GRASS_MASK_TEXEL );
        gm.texel = site.size / gm.res;
        const int res = gm.res;
        const double texel = gm.texel;
        gm.data.assign( (size_t)res * res * 4, 0 );
        std::vector<unsigned char>& data = gm.data;
        const Noise2D& N = site.noise;
        const Noise2D& N2 = site.noise2;
        VegCover c;

        for ( int j = 1; j < res - 1; ++j )
        {
            const double z = site.origin + ( j + 0.5 ) * texel;
            if ( z > 0 || z < -950 ) continue;
            for ( int i = 1; i < res - 1; ++i )
            {
                const size_t k = (size_t)j * res + i;
                const double x = site.origin + ( i + 0.5 ) * texel;
                if ( site.heightAt( x, z ) < 1.7 ) continue;
                if ( site.rock( x, z ) > 0.45 ) continue;
                site.cover( x, z, c );
                if ( c.bare > 0.5 ) continue;
                // exclusions (+2 m so bilinear filtering of the texels never bleeds inside)
                const double sd = site.spawnDist( x, z );
                if ( sd < vegRules::spawnClear + 2 ) continue;
                const double od = site.obstacleDist( x, z );
                if ( od < vegRules::obstacleClear + 1 ) continue;
                const double keep = smoothstep( vegRules::spawnClear + 2, vegRules::spawnClear + 4, sd )
                                  * smoothstep( vegRules::obstacleClear + 1, vegRules::obstacleClear + 3.5, od )
                                  * ( 1 - smoothstep( 0.2, 0.5, c.path ) )
                                  * ( 1 - smoothstep( 0.25, 0.45, c.bare ) );
                const bool bay = site.inBay( x, z );
                const double clump = N.noise( x / 7.5, z / 7.5 ) * 0.65 + N2.noise( x / 19, z / 19 ) * 0.35;

                // tall meadow grass on the open ground, thinning into the forest; trodden near houses
                const double house = site.hasVillage
                    ? 1 - 0.55 * ( 1 - smoothstep( 3, 9, od ) )
                    : ( 1 - 0.85 * ( 1 - smoothstep( vegRules::villageRadius - 6,
                                                     vegRules::villageRadius + 4,
                                                     site.villageDist( x, z ) ) ) );
                const double meadow = smoothstep( 2.5, 4.5, c.h )
                                    * ( 1 - smoothstep( 0.45, 0.85, c.forest ) )
                                    * ( 1 - smoothstep( 0.3, 0.7, c.sand ) ) * house
                                    * ( 0.75 + 0.25 * smoothstep( -0.4, 0.3, clump ) );

                double dune = 0, oats = 0, vine = 0;
                if ( bay )
                {
                    const double lobe = N.noise( x / 16 + 4.4, z / 16 - 2.2 ) * 0.6
                                      + N2.noise( x / 6 - 1.7, z / 6 + 8.1 ) * 0.4;
                    double e = c.h - ( 2.15 - lobe * 0.4 ); // > 0 behind the edge
                    double belowScarp = 0;
                    if ( c.scarp < 0.3 && site.hasScarp )
                    {
                        double gx = site.height( x + 8, z ) - site.height( x - 8, z );
                        double gz = site.height( x, z + 8 ) - site.height( x, z - 8 );
                        const double gl = std::hypot( gx, gz );
                        if ( gl > 1e-3 )
                        {
                            gx /= gl; gz /= gl;
                            for ( double d = 1; d <= 34; d += 1.5 )
                                belowScarp = std::max( belowScarp,
                                    site.maskAt( site.scarpArr, x + gx * d, z + gz * d, 1.0 / 255 ) );
                        }
                        belowScarp = smoothstep( 0.3, 0.5, belowScarp );
                    }

                    const double onFace = smoothstep( 0.3, 0.5, c.scarp );
                    e = e * ( 1 - belowScarp ) - 2 * belowScarp;
                    const double main = smoothstep( 0.0, 0.35, e );
                    const double ahead = smoothstep( -0.45, -0.1, e ) * ( 1 - main )
                                       * smoothstep( 0.35, 0.6, N.noise( x / 2.6 + 9.3, z / 2.6 - 4.1 ) );
                    const double inland = 1 - smoothstep( 4.8, 6.5, c.h );
                    const double patch = N2.noise( x / 4.2 + 5.5, z / 4.2 - 3.3 ) * 0.6
                                       + N.noise( x / 11 - 7.1, z / 11 + 1.9 ) * 0.4;
                    const double clumpD = ( 0.3 + 0.7 * smoothstep( -0.45, 0.25, patch ) )
                                        * ( 0.6 + 0.4 * smoothstep( -0.35, 0.35, clump ) );
                    dune = std::max( main * clumpD, ahead * 0.85 ) * inland
                         * ( 1 - smoothstep( 0.4, 0.8, c.forest ) );
                    // the face: sparse tufts hanging on (more near the lip)
                    dune = dune * ( 1 - onFace )
                         + onFace * 0.18 * smoothstep( 0.7, 1.0, c.scarp ) * smoothstep( 0.0, 0.4, patch );
                    // sea oats: fore-dune tufts just behind the edge
                    oats = smoothstep( 0.0, 0.25, e ) * ( 1 - smoothstep( 1.4, 2.2, e ) )
                         * smoothstep( 0.0, 0.45, N.noise( x / 13 + 3.1, z / 13 - 7.7 ) );
                    // creepers (beach morning glory)
                    vine = smoothstep( -0.6, -0.15, e ) * ( 1 - smoothstep( 1.2, 2.0, e ) )
                         * smoothstep( -0.15, 0.3, N2.noise( x / 9 - 2.3, z / 9 + 5.3 ) );
                    vine = std::max( vine * ( 1 - onFace ),
                                     onFace * 0.6 * smoothstep( 0.0, 0.35, N2.noise( x / 3.5 + 1.1, z / 3.5 - 2.9 ) ) );
                }

                const size_t o = k * 4;
                data[o] = (unsigned char)jsRound( 255 * clampD( dune * keep, 0, 1 ) );
                data[o + 1] = (unsigned char)jsRound( 255 * clampD( meadow * keep * ( 1 - dune ), 0, 1 ) );
                data[o + 2] = (unsigned char)jsRound( 255 * clampD( oats * keep, 0, 1 ) );
                data[o + 3] = (unsigned char)jsRound( 255 * clampD( vine * keep, 0, 1 ) );
            }
        }
        return gm;
    }

    // ==================================================================== public result
    struct VegResult
    {
        std::vector<int> type;                    // one type id per record (0..9)
        std::vector<std::array<float, 10> > rec;  // x, y, z, s, sy, yaw, la, l, H, seed
        int grassRes = 0;
        float grassOrigin = 0;
        float grassTexel = 1;
        std::vector<unsigned char> grass;         // grassRes * grassRes RGBA8
    };

    inline VegResult generateVegetation( const TerrainResult& terrain, int seed = 99, int terrainSeed = 7 )
    {
        // The reference site samples Float32 height / rock, which TerrainResult does not carry
        // (it is quantised to centimetres / uint8). Re-run the generator for those two fields with
        // the same seed the caller used for the terrain; the uint8 masks come from the passed
        // TerrainResult.
        TerrainGenerator gen( terrainSeed );
        gen.generate();

        // The reference app builds its Village first, which flattens the house pads into
        // TerrainData; the scatter then samples the flattened heights and rock mask (see vegVillage).
        for ( size_t i = 0; i < sizeof( vegVillage::kPads ) / sizeof( vegVillage::kPads[0] ); ++i )
            vegVillage::applyPad( gen.heights, gen.rock, gen.res, gen.texel, gen.origin, vegVillage::kPads[i] );

        VegSite site( gen, terrain );
        ScatterOut scatter = scatterVegetation( site, seed );
        GrassMask gm = buildGrassMask( site );

        VegResult result;
        result.grassRes = gm.res;
        result.grassOrigin = (float)site.origin;
        result.grassTexel = (float)gm.texel;
        result.grass = std::move( gm.data );

        struct Group { int type; const std::vector<VegRec>* list; };
        const Group groups[10] = {
            { 0, &scatter.palms }, { 1, &scatter.trees }, { 2, &scatter.bananas },
            { 3, &scatter.shrubs }, { 4, &scatter.youngPalms }, { 5, &scatter.ferns },
            { 6, &scatter.monsteras }, { 7, &scatter.elephantEars }, { 8, &scatter.heliconias },
            { 9, &scatter.strelitzias }
        };
        for ( int g = 0; g < 10; ++g )
        {
            const std::vector<VegRec>& list = *groups[g].list;
            for ( size_t i = 0; i < list.size(); ++i )
            {
                const VegRec& p = list[i];
                std::array<float, 10> f = { {
                    (float)p.x, (float)p.y, (float)p.z, (float)p.s, (float)p.sy,
                    (float)p.yaw, (float)p.la, (float)p.l, (float)p.H, (float)p.seed } };
                result.type.push_back( groups[g].type );
                result.rec.push_back( f );
            }
        }
        return result;
    }

} // namespace twGen

#endif
