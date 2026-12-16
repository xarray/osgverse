// tw_gen_reef.h
// Faithful C++17 port of the reference Tidewater reef: reference/src/world/Reef.js (placement,
// layers, height field, bay / meadow scatter) and reference/src/world/reef/ReefGeometry.js (the
// 40 procedural organism generators), baked into the port's TWREEF01 byte stream at runtime.
//
// API:
//   twGen::ReefResult r = twGen::generateReef( 7, "build/gen_assets/reef/twreef.bin" );
//     r.chunks / r.vertices / r.triangles   the TWREEF01 header counts
//     r.instances / r.instancesBaked        placed / baked instance counts
//     r.twreef                              the byte stream reef.inc loads (see below)
//     r.kindStats                           per model-kind vertex/triangle table (diagnostics)
//   dumpPath == 0 skips the file write; otherwise the same bytes are written there.
//
// TWREEF01 layout (identical to reference/tools_gen_reef.mjs, which is the ground truth):
//   0    char[8] 'TWREEF01'
//   8    uint32  chunk count
//   12   uint32  vertex count
//   16   chunk table, 32 bytes each: float[4] bbox centre xyz + radius (informational),
//        uint32 first index, uint32 index count, uint32 pad[2]
//   ...  vertices, 13 floats each: position xyz, normal xyz, linear albedo rgb,
//        heightFraction, occlusion, surface id, colony seed
//   ...  uint32 indices (12 m chunks of baked instances in the local x/y grid)
//
// The terrain is generated in place from gen/tw_gen_terrain.h (TerrainGenerator, float heights,
// so the sampling matches TerrainData.js exactly). The port frame is z-up with local x = -ref x,
// y = ref z, z = ref y; the reference is three.js (x east, y up, z south).
//
// The bake camera and cull policy are the ones documented in reference/tools_gen_reef.mjs --
// BAKE_* below are duplicated there and must stay in sync. Ordering, RNG draw order and all
// expressions are copied from the JavaScript line by line: do not 'optimise' the arithmetic.
//
#ifndef TW_GEN_REEF_H
#define TW_GEN_REEF_H

#include "tw_gen_math.h"
#include "tw_gen_terrain.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace twGen
{
namespace reef
{
    // ------------------------------------------------------------------ constants (Reef.js)
    static constexpr double TAU = PI * 2.0;
    static constexpr double MAX_TOP = -0.6;   // nothing rises above this (m)
    static constexpr double HF_CELL = 0.25;   // height field resolution (m)
    // the bay floor outside the reef region that gets its own scatter (placeBay)
    static constexpr double BAY_X0 = -200, BAY_X1 = 135, BAY_Z0 = -48, BAY_Z1 = 175;
    static constexpr double PIER_X = 55, PIER_ZSTART = -64, PIER_ZEND = 40;
    static constexpr double PIER_HEADW = 14, PIER_HEADD = 7;
    // WORLD.reef
    static constexpr double REEF_CX = -78, REEF_CY = 0, REEF_CZ = 58;

    // Bake policy (duplicated in reference/tools_gen_reef.mjs BAKE).
    // M2 coverage extension: the base selection is still the reference bench's underwater review
    // camera, but TURN is widened from 24 m to 36 m so the baked reef closes the ring around the
    // review camera (the reference streams 45 m in every direction; the old bake only covered the
    // 24 m disc plus the 45 m forward cone, so turning or swimming 30 m left empty seabed).
    // BAKE_BAY_* is a second, whole-bay layer: the shallow scatter between the beach/pier and the
    // reef (rubble, seagrass, bay rocks ...) that every above-water view sees through the water.
    // It is baked at each instance's lowest LOD (the reference draws those at LOD2/3 from 20-90 m
    // anyway); the review-camera items keep the LOD the cull picked.
    static constexpr double BAKE_EYE_X = -70, BAKE_EYE_Y = -2.5, BAKE_EYE_Z = 50;
    static constexpr double BAKE_YAW = PI * 0.8, BAKE_PITCH = 0.25;
    static constexpr double BAKE_FOV = 60.0 * PI / 180.0, BAKE_ASPECT = 16.0 / 9.0;
    static constexpr double BAKE_RANGE = 45.0, BAKE_TURN = 36.0, BAKE_CHUNK = 12.0;
    // Bay foreground box (reference frame: x east, z south). Covers the pier and the shallows in
    // front of the beach camera; the reef block itself is ref x [-115..-45], z [26..95].
    static constexpr double BAKE_BAY_X0 = -25.0, BAKE_BAY_X1 = 95.0;
    static constexpr double BAKE_BAY_Z0 = -25.0, BAKE_BAY_Z1 = 75.0;

    // ------------------------------------------------------------------ small vector / quaternion
    struct V3
    {
        double x = 0, y = 0, z = 0;
        V3() = default;
        V3( double a, double b, double c ) : x( a ), y( b ), z( c ) {}
        V3& set( double a, double b, double c ) { x = a; y = b; z = c; return *this; }
        V3& copy( const V3& v ) { x = v.x; y = v.y; z = v.z; return *this; }
        V3 clone() const { return V3( x, y, z ); }
        V3& add( const V3& v ) { x += v.x; y += v.y; z += v.z; return *this; }
        V3& sub( const V3& v ) { x -= v.x; y -= v.y; z -= v.z; return *this; }
        V3& subVectors( const V3& a, const V3& b ) { x = a.x - b.x; y = a.y - b.y; z = a.z - b.z; return *this; }
        V3& multiplyScalar( double s ) { x *= s; y *= s; z *= s; return *this; }
        V3& addScaledVector( const V3& v, double s ) { x += v.x * s; y += v.y * s; z += v.z * s; return *this; }
        V3& negate() { x = -x; y = -y; z = -z; return *this; }
        double dot( const V3& v ) const { return x * v.x + y * v.y + z * v.z; }
        double lengthSq() const { return x * x + y * y + z * z; }
        double length() const { return std::sqrt( lengthSq() ); }
        double distanceTo( const V3& v ) const { const double dx = x - v.x, dy = y - v.y, dz = z - v.z; return std::sqrt( dx * dx + dy * dy + dz * dz ); }
        V3& normalize() { const double l = length(); return divideScalar( l != 0 ? l : 1 ); }
        V3& divideScalar( double s ) { return multiplyScalar( 1.0 / s ); }
        V3& crossVectors( const V3& a, const V3& b )
        {
            const double ax = a.x, ay = a.y, az = a.z, bx = b.x, by = b.y, bz = b.z;
            x = ay * bz - az * by; y = az * bx - ax * bz; z = ax * by - ay * bx; return *this;
        }
        V3& cross( const V3& v ) { return crossVectors( *this, v ); }
        V3& lerp( const V3& v, double a )
        { x += ( v.x - x ) * a; y += ( v.y - y ) * a; z += ( v.z - z ) * a; return *this; }
    };
    static const V3 UP( 0, 1, 0 ), XAXIS( 1, 0, 0 );

    struct Quat
    {
        double x = 0, y = 0, z = 0, w = 1;
        Quat() = default;
        Quat( double a, double b, double c, double d ) : x( a ), y( b ), z( c ), w( d ) {}
        Quat& copy( const Quat& q ) { x = q.x; y = q.y; z = q.z; w = q.w; return *this; }
        double lengthSq() const { return x * x + y * y + z * z + w * w; }
        Quat& normalize()
        {
            double l = std::sqrt( lengthSq() );
            if ( l == 0 ) { x = y = z = 0; w = 1; } else { l = 1 / l; x *= l; y *= l; z *= l; w *= l; }
            return *this;
        }
        Quat& setFromAxisAngle( const V3& axis, double angle )
        {
            const double h = angle / 2, s = std::sin( h );
            x = axis.x * s; y = axis.y * s; z = axis.z * s; w = std::cos( h ); return *this;
        }
        Quat& setFromUnitVectors( const V3& vFrom, const V3& vTo )
        {
            double r = vFrom.dot( vTo ) + 1;
            if ( r < 2.220446049250313e-16 )
            {
                r = 0;
                if ( std::abs( vFrom.x ) > std::abs( vFrom.z ) ) { x = -vFrom.y; y = vFrom.x; z = 0; w = r; }
                else { x = 0; y = -vFrom.z; z = vFrom.y; w = r; }
            }
            else
            {
                x = vFrom.y * vTo.z - vFrom.z * vTo.y;
                y = vFrom.z * vTo.x - vFrom.x * vTo.z;
                z = vFrom.x * vTo.y - vFrom.y * vTo.x;
                w = r;
            }
            return normalize();
        }
        Quat& multiplyQuaternions( const Quat& a, const Quat& b )
        {
            const double ax = a.x, ay = a.y, az = a.z, aw = a.w;
            const double bx = b.x, by = b.y, bz = b.z, bw = b.w;
            x = ax * bw + aw * bx + ay * bz - az * by;
            y = ay * bw + aw * by + az * bx - ax * bz;
            z = az * bw + aw * bz + ax * by - ay * bx;
            w = aw * bw - ax * bx - ay * by - az * bz;
            return *this;
        }
        Quat& multiply( const Quat& q ) { return multiplyQuaternions( *this, q ); }
        // WGSL rotateQ( q, v ) = v + cross( q.xyz, cross( q.xyz, v ) + v * q.w ) * 2
        V3 rotate( const V3& v ) const
        {
            const double cx = y * v.z - z * v.y, cy = z * v.x - x * v.z, cz = x * v.y - y * v.x;
            const double ix = cx + v.x * w, iy = cy + v.y * w, iz = cz + v.z * w;
            return V3( v.x + ( y * iz - z * iy ) * 2, v.y + ( z * ix - x * iz ) * 2, v.z + ( x * iy - y * ix ) * 2 );
        }
    };

    // three.js Color with ColorManagement disabled: components are sRGB-encoded bytes.
    struct Color
    {
        double r = 1, g = 1, b = 1;
        void setHex( int hex )
        {
            r = ( ( hex >> 16 ) & 255 ) / 255.0; g = ( ( hex >> 8 ) & 255 ) / 255.0; b = ( hex & 255 ) / 255.0;
        }
        int getHex() const
        {
            const int ri = (int)jsRound( clampD( r, 0, 1 ) * 255 );
            const int gi = (int)jsRound( clampD( g, 0, 1 ) * 255 );
            const int bi = (int)jsRound( clampD( b, 0, 1 ) * 255 );
            return ( ri << 16 ) | ( gi << 8 ) | bi;
        }
        void getHSL( double& h, double& s, double& l ) const
        {
            const double mx = std::max( r, std::max( g, b ) ), mn = std::min( r, std::min( g, b ) );
            l = ( mn + mx ) / 2;
            if ( mn == mx ) { h = 0; s = 0; return; }
            const double delta = mx - mn;
            s = l <= 0.5 ? delta / ( mx + mn ) : delta / ( 2 - mx - mn );
            if ( mx == r ) h = ( g - b ) / delta + ( g < b ? 6 : 0 );
            else if ( mx == g ) h = ( b - r ) / delta + 2;
            else h = ( r - g ) / delta + 4;
            h /= 6;
        }
        static double hue2rgb( double p, double q, double t )
        {
            if ( t < 0 ) t += 1;
            if ( t > 1 ) t -= 1;
            if ( t < 1.0 / 6 ) return p + ( q - p ) * 6 * t;
            if ( t < 1.0 / 2 ) return q;
            if ( t < 2.0 / 3 ) return p + ( q - p ) * 6 * ( 2.0 / 3 - t );
            return p;
        }
        void setHSL( double h, double s, double l )
        {
            h = std::fmod( std::fmod( h, 1.0 ) + 1.0, 1.0 );
            s = clampD( s, 0, 1 ); l = clampD( l, 0, 1 );
            if ( s == 0 ) { r = g = b = l; return; }
            const double p = l <= 0.5 ? l * ( 1 + s ) : l + s - l * s;
            const double q = 2 * l - p;
            r = hue2rgb( q, p, h + 1.0 / 3 ); g = hue2rgb( q, p, h ); b = hue2rgb( q, p, h - 1.0 / 3 );
        }
        void offsetHSL( double h, double s, double l )
        {
            double hh, ss, ll; getHSL( hh, ss, ll );
            setHSL( hh + h, ss + s, ll + l );
        }
    };

    // ------------------------------------------------------------------ random helpers
    inline double randRange( Mulberry32& rng, double a, double b ) { return a + ( b - a ) * rng.next(); }
    inline double rand01( Mulberry32& rng ) { return rng.next(); }
    // three.js style Math.sign on 0 returning 0
    inline double jsSign( double x ) { return x > 0 ? 1.0 : ( x < 0 ? -1.0 : 0.0 ); }

    // ------------------------------------------------------------------ geometry builder
    struct Geo
    {
        std::vector<float> pos, nrm, dat;
        std::vector<uint32_t> idx;
        double radius = 0, top = 0;
        int nv() const { return (int)( pos.size() / 3 ); }
        int nt() const { return (int)( idx.size() / 3 ); }
    };

    struct MeshBuilder
    {
        std::vector<double> position, normal, data;
        std::vector<uint32_t> index;
        int count() const { return (int)( position.size() / 3 ); }
        int vertex( const V3& p, const V3& n, double d0 = 0, double d1 = 1, double d2 = 0, double d3 = 0 )
        {
            position.push_back( p.x ); position.push_back( p.y ); position.push_back( p.z );
            normal.push_back( n.x ); normal.push_back( n.y ); normal.push_back( n.z );
            data.push_back( d0 ); data.push_back( d1 ); data.push_back( d2 ); data.push_back( d3 );
            return count() - 1;
        }
        void tri( int a, int b, int c ) { index.push_back( (uint32_t)a ); index.push_back( (uint32_t)b ); index.push_back( (uint32_t)c ); }
        void quad( int a, int b, int c, int d ) { tri( a, b, c ); tri( a, c, d ); }
        void backfaces( int firstVertex, int firstIndex )
        {
            const int nv = count(), ni = (int)index.size();
            std::vector<int> map( (size_t)std::max( 0, nv - firstVertex ) );
            for ( int v = firstVertex; v < nv; v ++ )
            {
                map[ (size_t)( v - firstVertex ) ] = count();
                const double px = position[ (size_t)v * 3 ], py = position[ (size_t)v * 3 + 1 ], pz = position[ (size_t)v * 3 + 2 ];
                const double nx = -normal[ (size_t)v * 3 ], ny = -normal[ (size_t)v * 3 + 1 ], nz = -normal[ (size_t)v * 3 + 2 ];
                vertex( V3( px, py, pz ), V3( nx, ny, nz ),
                        data[ (size_t)v * 4 ], data[ (size_t)v * 4 + 1 ], data[ (size_t)v * 4 + 2 ], data[ (size_t)v * 4 + 3 ] );
            }
            for ( int i = firstIndex; i < ni; i += 3 )
                tri( map[ (size_t)( index[ (size_t)i ] - firstVertex ) ], map[ (size_t)( index[ (size_t)i + 2 ] - firstVertex ) ], map[ (size_t)( index[ (size_t)i + 1 ] - firstVertex ) ] );
        }
        Geo build( bool normals = false, double aoRadius = -1, double aoStrength = 1, bool aoGround = true );
    };

    inline void computeVertexNormals( MeshBuilder& b )
    {
        const int nv = b.count();
        double* nrm = b.normal.data();
        for ( int i = 0; i < nv * 3; i ++ ) nrm[ i ] = 0;
        const int ni = (int)b.index.size();
        for ( int i = 0; i < ni; i += 3 )
        {
            const int a = (int)b.index[ i ], bb = (int)b.index[ i + 1 ], c = (int)b.index[ i + 2 ];
            const double* P = b.position.data();
            const double pax = P[ a * 3 ], pay = P[ a * 3 + 1 ], paz = P[ a * 3 + 2 ];
            const double cbx = P[ c * 3 ] - P[ bb * 3 ], cby = P[ c * 3 + 1 ] - P[ bb * 3 + 1 ], cbz = P[ c * 3 + 2 ] - P[ bb * 3 + 2 ];
            const double abx = pax - P[ bb * 3 ], aby = pay - P[ bb * 3 + 1 ], abz = paz - P[ bb * 3 + 2 ];
            const double nx = cby * abz - cbz * aby, ny = cbz * abx - cbx * abz, nz = cbx * aby - cby * abx;
            nrm[ a * 3 ] += nx; nrm[ a * 3 + 1 ] += ny; nrm[ a * 3 + 2 ] += nz;
            nrm[ bb * 3 ] += nx; nrm[ bb * 3 + 1 ] += ny; nrm[ bb * 3 + 2 ] += nz;
            nrm[ c * 3 ] += nx; nrm[ c * 3 + 1 ] += ny; nrm[ c * 3 + 2 ] += nz;
        }
        for ( int i = 0; i < nv; i ++ )
        {
            V3 v( nrm[ i * 3 ], nrm[ i * 3 + 1 ], nrm[ i * 3 + 2 ] );
            v.normalize();
            nrm[ i * 3 ] = v.x; nrm[ i * 3 + 1 ] = v.y; nrm[ i * 3 + 2 ] = v.z;
        }
    }

    // Flat-ish normals of the last `sheet()` grid from its vertex grid (three.js sheet() in
    // ReefGeometry.js overwrites the placeholder normals with central differences).
    inline void smoothNormals( MeshBuilder& b, int first = 0, int firstIndex = 0 )
    {
        const int nv = b.count(), ni = (int)b.index.size();
        double* N = b.normal.data();
        for ( int v = first; v < nv; v ++ ) N[ v * 3 ] = N[ v * 3 + 1 ] = N[ v * 3 + 2 ] = 0;
        const double* P = b.position.data();
        for ( int i = firstIndex; i < ni; i += 3 )
        {
            const int i0 = (int)b.index[ i ], i1 = (int)b.index[ i + 1 ], i2 = (int)b.index[ i + 2 ];
            const double ax = P[ i0 * 3 ], ay = P[ i0 * 3 + 1 ], az = P[ i0 * 3 + 2 ];
            const double cx = P[ i1 * 3 ] - ax, cy = P[ i1 * 3 + 1 ] - ay, cz = P[ i1 * 3 + 2 ] - az;
            const double dx = P[ i2 * 3 ] - ax, dy = P[ i2 * 3 + 1 ] - ay, dz = P[ i2 * 3 + 2 ] - az;
            const double nx = cy * dz - cz * dy, ny = cz * dx - cx * dz, nz = cx * dy - cy * dx;
            N[ i0 * 3 ] += nx; N[ i0 * 3 + 1 ] += ny; N[ i0 * 3 + 2 ] += nz;
            N[ i1 * 3 ] += nx; N[ i1 * 3 + 1 ] += ny; N[ i1 * 3 + 2 ] += nz;
            N[ i2 * 3 ] += nx; N[ i2 * 3 + 1 ] += ny; N[ i2 * 3 + 2 ] += nz;
        }
        for ( int v = first; v < nv; v ++ )
        {
            V3 vv( N[ v * 3 ], N[ v * 3 + 1 ], N[ v * 3 + 2 ] );
            vv.normalize();
            N[ v * 3 ] = vv.x; N[ v * 3 + 1 ] = vv.y; N[ v * 3 + 2 ] = vv.z;
        }
    }

    // Ambient occlusion from the model itself (ReefGeometry.bakeOcclusion: Bunnell, GPU Gems 2).
    inline void bakeOcclusion( Geo& g, double radius, double strength = 1.0, bool ground = true )
    {
        const int nt = g.nt(), nv = g.nv();
        std::vector<double> cx( nt ), cy( nt ), cz( nt ), ex( nt ), ey( nt ), ez( nt ), ea( nt );
        const double cell = radius;
        // the JS version keys a Map on integer cell coordinates; a sorted vector of (key, tri) has
        // the same membership (accumulation order differs only in the last bits)
        std::vector<std::pair<int64_t, int>> gridEntry;
        gridEntry.reserve( (size_t)nt );
        const auto keyOf = []( int64_t i, int64_t j, int64_t k ) { return ( i + 512 ) * 1048576 + ( j + 512 ) * 1024 + ( k + 512 ); };
        const float* P = g.pos.data();
        const uint32_t* I = g.idx.data();
        for ( int t = 0; t < nt; t ++ )
        {
            const size_t a = (size_t)I[ t * 3 ] * 3, b = (size_t)I[ t * 3 + 1 ] * 3, c = (size_t)I[ t * 3 + 2 ] * 3;
            const double ux = P[ b ] - P[ a ], uy = P[ b + 1 ] - P[ a + 1 ], uz = P[ b + 2 ] - P[ a + 2 ];
            const double vx = P[ c ] - P[ a ], vy = P[ c + 1 ] - P[ a + 1 ], vz = P[ c + 2 ] - P[ a + 2 ];
            double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            const double l = std::sqrt( nx * nx + ny * ny + nz * nz ) + 1e-9;
            ea[ t ] = l * 0.5;
            nx /= l; ny /= l; nz /= l;
            ex[ t ] = nx; ey[ t ] = ny; ez[ t ] = nz;
            cx[ t ] = ( (double)P[ a ] + P[ b ] + P[ c ] ) / 3;
            cy[ t ] = ( (double)P[ a + 1 ] + P[ b + 1 ] + P[ c + 1 ] ) / 3;
            cz[ t ] = ( (double)P[ a + 2 ] + P[ b + 2 ] + P[ c + 2 ] ) / 3;
            gridEntry.push_back( { keyOf( (int64_t)std::floor( cx[ t ] / cell ), (int64_t)std::floor( cy[ t ] / cell ), (int64_t)std::floor( cz[ t ] / cell ) ), t } );
        }
        std::sort( gridEntry.begin(), gridEntry.end() );
        const double r2 = radius * radius;
        std::vector<float>& dat = g.dat;
        for ( int v = 0; v < nv; v ++ )
        {
            const double px = P[ v * 3 ], py = P[ v * 3 + 1 ], pz = P[ v * 3 + 2 ];
            const double nx = g.nrm[ (size_t)v * 3 ], ny = g.nrm[ (size_t)v * 3 + 1 ], nz = g.nrm[ (size_t)v * 3 + 2 ];
            const double qx = px + nx * radius * 0.02, qy = py + ny * radius * 0.02, qz = pz + nz * radius * 0.02;
            const int64_t gi = (int64_t)std::floor( qx / cell ), gj = (int64_t)std::floor( qy / cell ), gk = (int64_t)std::floor( qz / cell );
            double occ = 0;
            for ( int64_t i = gi - 1; i <= gi + 1; i ++ )
            for ( int64_t j = gj - 1; j <= gj + 1; j ++ )
            for ( int64_t k = gk - 1; k <= gk + 1; k ++ )
            {
                const int64_t key = keyOf( i, j, k );
                auto it = std::lower_bound( gridEntry.begin(), gridEntry.end(), std::make_pair( key, (int)-1 ) );
                for ( ; it != gridEntry.end() && it->first == key; ++ it )
                {
                    const int t = it->second;
                    const double dx = cx[ t ] - qx, dy = cy[ t ] - qy, dz = cz[ t ] - qz;
                    const double d2 = dx * dx + dy * dy + dz * dz;
                    if ( d2 > r2 || d2 < 1e-10 ) continue;
                    const double d = std::sqrt( d2 );
                    const double cr = ( dx * nx + dy * ny + dz * nz ) / d;
                    if ( cr <= 0.05 ) continue;
                    const double ce = std::abs( dx * ex[ t ] + dy * ey[ t ] + dz * ez[ t ] ) / d;
                    const double A = ea[ t ];
                    occ += cr * std::min( 1.0, 4 * ce + 0.25 ) * A / ( PI * d2 + A ) * ( 1 - d2 / r2 );
                }
            }
            if ( ground && ny < 0.9 )
            {
                const double h = std::max( py, 0.002 );
                occ += std::max( 0.0, -ny * 0.8 + 0.35 ) * std::exp( -h / ( radius * 0.6 ) ) * 0.6;
            }
            dat[ (size_t)v * 4 + 1 ] *= clampD( 1 - occ * strength, 0.05, 1 );
        }
    }

    inline Geo MeshBuilder::build( bool normals, double aoRadius, double aoStrength, bool aoGround )
    {
        Geo g;
        const int nv = count();
        g.pos.resize( position.size() );
        g.nrm.resize( normal.size() );
        g.dat.resize( data.size() );
        for ( size_t i = 0; i < position.size(); i ++ ) g.pos[ i ] = (float)position[ i ];
        for ( size_t i = 0; i < normal.size(); i ++ ) g.nrm[ i ] = (float)normal[ i ];
        for ( size_t i = 0; i < data.size(); i ++ ) g.dat[ i ] = (float)data[ i ];
        g.idx = index;
        if ( normals ) computeVertexNormals( *this );
        g.nrm.assign( normal.begin(), normal.end() );
        if ( aoRadius > 0 ) bakeOcclusion( g, aoRadius, aoStrength, aoGround );
        // bbox (computeBoundingBox / the radius + top buildKinds() reads)
        double mnx = 1e30, mny = 1e30, mnz = 1e30, mxx = -1e30, mxy = -1e30, mxz = -1e30;
        for ( int v = 0; v < nv; v ++ )
        {
            const double x = g.pos[ (size_t)v * 3 ], y = g.pos[ (size_t)v * 3 + 1 ], z = g.pos[ (size_t)v * 3 + 2 ];
            mnx = std::min( mnx, x ); mny = std::min( mny, y ); mnz = std::min( mnz, z );
            mxx = std::max( mxx, x ); mxy = std::max( mxy, y ); mxz = std::max( mxz, z );
        }
        g.radius = std::max( std::max( mxx, -mnx ), std::max( std::max( mxz, -mnz ), mxy ) );
        g.top = mxy;
        return g;
    }

    // ------------------------------------------------------------------ shape primitives
    inline V3 perpendicular( const V3& v, V3& out )
    {
        out.crossVectors( v, std::abs( v.y ) < 0.9 ? UP : XAXIS );
        return out.normalize();
    }
    inline V3 perpendicular( const V3& v ) { V3 o; return perpendicular( v, o ); }
    inline V3 randomUnitVector( Mulberry32& rng, V3& out )
    {
        const double z = rng.next() * 2 - 1, a = rng.next() * TAU, r = std::sqrt( 1 - z * z );
        return out.set( r * std::cos( a ), z, r * std::sin( a ) );
    }
    inline V3 randomUnitVector( Mulberry32& rng ) { V3 o; return randomUnitVector( rng, o ); }

    // Sum of random plane waves: smooth 3D noise in about [-1, 1] for deforming shapes.
    struct WaveNoise
    {
        std::vector<double> w;
        double norm = 1;
        double operator()( double x, double y, double z ) const
        {
            double s = 0;
            for ( size_t i = 0; i < w.size(); i += 5 )
                s += std::sin( x * w[ i ] + y * w[ i + 1 ] + z * w[ i + 2 ] + w[ i + 3 ] ) * w[ i + 4 ];
            return s * norm;
        }
    };
    inline WaveNoise makeWaveNoise( Mulberry32& rng, int count, double fMin, double fMax )
    {
        WaveNoise wn;
        double norm = 0;
        for ( int i = 0; i < count; i ++ )
        {
            const V3 d = randomUnitVector( rng ).multiplyScalar( randRange( rng, fMin, fMax ) );
            const double a = 1 / ( 1 + i * 0.5 );
            norm += a * a;
            wn.w.push_back( d.x ); wn.w.push_back( d.y ); wn.w.push_back( d.z );
            wn.w.push_back( rng.next() * TAU ); wn.w.push_back( a );
        }
        wn.norm = 1 / std::sqrt( norm * 0.5 );
        return wn;
    }

    // Indexed icosphere (unit radius, outward winding), cached per detail like the JS Map.
    struct Ico
    {
        std::vector<V3> verts;
        std::vector<std::array<int, 3>> faces;
    };
    inline const Ico& icosphere( int detail )
    {
        static std::array<Ico, 6> cache;
        static std::array<bool, 6> built = { false, false, false, false, false, false };
        if ( detail < 0 ) detail = 0;
        if ( detail > 5 ) detail = 5;
        if ( built[ detail ] ) return cache[ detail ];
        const double t = ( 1 + std::sqrt( 5 ) ) / 2;
        const double raw[12][3] = {
            { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t },
            { 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 }
        };
        for ( int i = 0; i < 12; i ++ ) cache[ detail ].verts.push_back( V3( raw[ i ][ 0 ], raw[ i ][ 1 ], raw[ i ][ 2 ] ).normalize() );
        int faces[20][3] = {
            { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 },
            { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 },
            { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 }
        };
        std::vector<std::array<int, 3>> fl;
        fl.reserve( 20 );
        for ( int i = 0; i < 20; i ++ ) fl.push_back( { faces[ i ][ 0 ], faces[ i ][ 1 ], faces[ i ][ 2 ] } );
        for ( int d = 0; d < detail; d ++ )
        {
            std::map<std::pair<int, int>, int> midCache;
            const auto mid = [&]( int a, int b ) -> int
            {
                const std::pair<int, int> key = a < b ? std::make_pair( a, b ) : std::make_pair( b, a );
                auto it = midCache.find( key );
                if ( it != midCache.end() ) return it->second;
                const int m = (int)cache[ detail ].verts.size();
                V3 v( cache[ detail ].verts[ a ].x + cache[ detail ].verts[ b ].x,
                      cache[ detail ].verts[ a ].y + cache[ detail ].verts[ b ].y,
                      cache[ detail ].verts[ a ].z + cache[ detail ].verts[ b ].z );
                cache[ detail ].verts.push_back( v.normalize() );
                midCache[ key ] = m;
                return m;
            };
            std::vector<std::array<int, 3>> next;
            next.reserve( fl.size() * 4 );
            for ( const auto& f : fl )
            {
                const int ab = mid( f[ 0 ], f[ 1 ] ), bc = mid( f[ 1 ], f[ 2 ] ), ca = mid( f[ 2 ], f[ 0 ] );
                next.push_back( { f[ 0 ], ab, ca } ); next.push_back( { f[ 1 ], bc, ab } );
                next.push_back( { f[ 2 ], ca, bc } ); next.push_back( { ab, bc, ca } );
            }
            fl.swap( next );
        }
        for ( auto& f : fl )
        {
            const V3& v0 = cache[ detail ].verts[ f[ 0 ] ];
            V3 e1, e2, fn;
            e1.subVectors( cache[ detail ].verts[ f[ 1 ] ], v0 );
            e2.subVectors( cache[ detail ].verts[ f[ 2 ] ], v0 );
            fn.crossVectors( e1, e2 );
            if ( fn.dot( v0 ) < 0 ) std::swap( f[ 1 ], f[ 2 ] );
        }
        cache[ detail ].faces = fl;
        built[ detail ] = true;
        return cache[ detail ];
    }

    // Deformed icosphere. fn( dir, out ) writes the position and returns the data triple.
    using BlobFn = std::function<std::array<double, 3>( const V3&, V3& )>;
    inline void blob( MeshBuilder& b, int detail, const BlobFn& fn )
    {
        const Ico& ico = icosphere( detail );
        const int base = b.count();
        V3 out;
        for ( const V3& v : ico.verts )
        {
            const std::array<double, 3> d = fn( v, out );
            b.vertex( out, v, d[ 0 ], 1, d[ 1 ], d[ 2 ] );
        }
        for ( const auto& f : ico.faces ) b.tri( base + f[ 0 ], base + f[ 1 ], base + f[ 2 ] );
    }

    // Grid sheet over (u, v) in [0,1]^2: fn writes the position and returns the data triple.
    using SheetFn = std::function<std::array<double, 3>( double, double, V3& )>;
    inline void sheet( MeshBuilder& b, int nu, int nv, const SheetFn& fn, bool twoSided = true )
    {
        const int first = b.count(), firstIndex = (int)b.index.size();
        V3 out;
        for ( int j = 0; j <= nv; j ++ ) for ( int i = 0; i <= nu; i ++ )
        {
            const std::array<double, 3> d = fn( (double)i / nu, (double)j / nv, out );
            b.vertex( out, UP, d[ 0 ], 1, d[ 1 ], d[ 2 ] );
        }
        for ( int j = 0; j < nv; j ++ ) for ( int i = 0; i < nu; i ++ )
        {
            const int a = first + j * ( nu + 1 ) + i;
            b.quad( a, a + 1, a + nu + 2, a + nu + 1 );
        }
        // flat-ish normals from the grid (the front side faces +cross(du, dv))
        const auto at = [&]( int i, int j ) {
            const int ii = std::max( 0, std::min( nu, i ) ), jj = std::max( 0, std::min( nv, j ) );
            return first + jj * ( nu + 1 ) + ii;
        };
        for ( int j = 0; j <= nv; j ++ ) for ( int i = 0; i <= nu; i ++ )
        {
            const int a = at( i - 1, j ), c = at( i + 1, j ), d = at( i, j - 1 ), e = at( i, j + 1 );
            const double* Pp = b.position.data();
            const double tx = Pp[ c * 3 ] - Pp[ a * 3 ], ty = Pp[ c * 3 + 1 ] - Pp[ a * 3 + 1 ], tz = Pp[ c * 3 + 2 ] - Pp[ a * 3 + 2 ];
            const double px = Pp[ e * 3 ] - Pp[ d * 3 ], py = Pp[ e * 3 + 1 ] - Pp[ d * 3 + 1 ], pz = Pp[ e * 3 + 2 ] - Pp[ d * 3 + 2 ];
            V3 n( ty * pz - tz * py, tz * px - tx * pz, tx * py - ty * px );
            n.normalize();
            const int v = at( i, j );
            b.normal[ (size_t)v * 3 ] = n.x; b.normal[ (size_t)v * 3 + 1 ] = n.y; b.normal[ (size_t)v * 3 + 2 ] = n.z;
        }
        if ( twoSided ) b.backfaces( first, firstIndex );
    }

    // Surface of revolution around +y (ReefGeometry.lathe).
    struct LathePoint { double r, y; double d0 = 0, d1 = 0, d2 = 0; };
    using LatheRadial = std::function<double( double phi, int i )>;
    inline void lathe( MeshBuilder& b, const std::vector<LathePoint>& profile, int segments,
                       const LatheRadial& radial = LatheRadial(), double ox = 0, double oz = 0 )
    {
        const int base = b.count(), np = (int)profile.size();
        for ( int i = 0; i < np; i ++ )
        {
            const LathePoint& pr = profile[ (size_t)i ];
            for ( int j = 0; j < segments; j ++ )
            {
                const double phi = ( (double)j / segments ) * TAU;
                const double k = radial ? radial( phi, i ) : 1;
                V3 p( ox + pr.r * k * std::cos( phi ), pr.y, oz - pr.r * k * std::sin( phi ) );
                b.vertex( p, UP, pr.d0, 1, pr.d1, pr.d2 );
            }
        }
        for ( int i = 0; i < np - 1; i ++ )
        {
            for ( int j = 0; j < segments; j ++ )
            {
                const int a = base + i * segments + j, a1 = base + i * segments + ( j + 1 ) % segments;
                b.tri( a, a1, a + segments );
                b.tri( a1, a1 + segments, a + segments );
            }
        }
    }

    // Breadth-first branching: grow( spec, queue ) appends children (ReefGeometry.branch).
    template <typename Spec, typename Grow>
    inline void branch( std::vector<Spec> roots, int budget, Grow grow )
    {
        std::vector<Spec> queue = std::move( roots );
        size_t head = 0;
        int made = 0;
        while ( head < queue.size() && made < budget )
        {
            const Spec spec = queue[ head ++ ];
            made ++;
            grow( spec, queue );
        }
    }

    // Points of a gently curving path from p along dir; bend( i, d ) may modify dir per step.
    using BendFn = std::function<void( int, V3& )>;
    inline std::vector<V3> path( const V3& p, const V3& dir, double length, int steps, const BendFn& bend )
    {
        std::vector<V3> pts;
        pts.push_back( p.clone() );
        V3 d = dir.clone().normalize();
        const double step = length / steps;
        for ( int i = 1; i <= steps; i ++ )
        {
            if ( bend ) bend( i, d );
            d.normalize();
            V3 n = pts[ (size_t)i - 1 ].clone().addScaledVector( d, step );
            pts.push_back( n );
        }
        return pts;
    }

    // Tapered (optionally elliptical) tube along a polyline with an optional rounded end cap.
    struct TubeOpts
    {
        int sides = 6;
        bool cap = false;
        double capLength = 0.95;
        double ellipse = 1.0;
        double twist = 0.0;
        bool hasAxis = false;
        V3 axis;
        std::function<V3( int )> axisFn;
        std::function<std::array<double, 3>( int, double )> data; // ( i, t ) -> [ d0, d2, d3 ]
    };
    struct TubeFrame { std::vector<V3> T, N, B; double length = 1; };
    inline TubeFrame tube( MeshBuilder& b, const std::vector<V3>& points, const std::vector<double>& radii, const TubeOpts& o )
    {
        const int sides = o.sides, n = (int)points.size();
        const double ellipse = o.ellipse;
        std::vector<double> s( (size_t)n, 0.0 );
        for ( int i = 1; i < n; i ++ ) s[ (size_t)i ] = s[ (size_t)i - 1 ] + points[ (size_t)i ].distanceTo( points[ (size_t)i - 1 ] );
        const double L = s[ (size_t)n - 1 ] != 0 ? s[ (size_t)n - 1 ] : 1;
        TubeFrame F;
        F.T.resize( (size_t)n ); F.N.resize( (size_t)n ); F.B.resize( (size_t)n );
        for ( int i = 0; i < n; i ++ )
        {
            const V3& a = points[ (size_t)std::max( 0, i - 1 )];
            const V3& c = points[ (size_t)std::min( n - 1, i + 1 )];
            F.T[ (size_t)i ].subVectors( c, a ).normalize();
        }
        V3 prev;
        bool hasPrev = false;
        for ( int i = 0; i < n; i ++ )
        {
            V3 hint;
            if ( o.axisFn ) hint = o.axisFn( i );
            else if ( o.hasAxis ) hint = o.axis;
            else if ( hasPrev ) hint = prev;
            else hint = perpendicular( F.T[ (size_t)i ] );
            V3 nn = hint.clone().addScaledVector( F.T[ (size_t)i ], -hint.dot( F.T[ (size_t)i ] ) );
            if ( nn.lengthSq() < 1e-8 ) perpendicular( F.T[ (size_t)i ], nn );
            nn.normalize();
            F.N[ (size_t)i ] = nn;
            F.B[ (size_t)i ].crossVectors( F.T[ (size_t)i ], nn );
            prev = nn; hasPrev = true;
        }
        const int base = b.count();
        const double tw = o.twist;
        for ( int i = 0; i < n; i ++ )
        {
            const double r = radii[ (size_t)i ];
            const int i0 = std::max( 0, i - 1 ), i1 = std::min( n - 1, i + 1 );
            const double slope = ( radii[ (size_t)i0 ] - radii[ (size_t)i1 ] ) / std::max( 1e-5, s[ (size_t)i1 ] - s[ (size_t)i0 ] );
            const std::array<double, 3> d = o.data ? o.data( i, s[ (size_t)i ] / L ) : std::array<double, 3>{ s[ (size_t)i ] / L, 0, 0 };
            for ( int j = 0; j < sides; j ++ )
            {
                const double a = ( (double)j / sides ) * TAU + tw * i;
                const double ca = std::cos( a ), sa = std::sin( a );
                V3 p = points[ (size_t)i ].clone().addScaledVector( F.N[ (size_t)i ], ca * r ).addScaledVector( F.B[ (size_t)i ], sa * r * ellipse );
                V3 nn = F.N[ (size_t)i ].clone().multiplyScalar( ca * ellipse ).addScaledVector( F.B[ (size_t)i ], sa );
                nn.normalize().addScaledVector( F.T[ (size_t)i ], slope ).normalize();
                b.vertex( p, nn, d[ 0 ], 1, d[ 1 ], d[ 2 ] );
            }
        }
        for ( int i = 0; i < n - 1; i ++ )
        {
            for ( int j = 0; j < sides; j ++ )
            {
                const int a = base + i * sides + j, a1 = base + i * sides + ( j + 1 ) % sides;
                b.tri( a, a1, a + sides );
                b.tri( a1, a1 + sides, a + sides );
            }
        }
        if ( o.cap )
        {
            const int i = n - 1;
            const double r = radii[ (size_t)i ];
            const std::array<double, 3> d = o.data ? o.data( i, 1 ) : std::array<double, 3>{ 1, 0, 0 };
            const int ring = base + i * sides;
            const int mid = b.count();
            const double capLength = o.capLength;
            for ( int j = 0; j < sides; j ++ )
            {
                const double a = ( (double)j / sides ) * TAU + tw * i;
                const double ca = std::cos( a ), sa = std::sin( a );
                V3 p = points[ (size_t)i ].clone().addScaledVector( F.T[ (size_t)i ], r * capLength * 0.63 )
                    .addScaledVector( F.N[ (size_t)i ], ca * r * 0.75 ).addScaledVector( F.B[ (size_t)i ], sa * r * 0.75 * ellipse );
                V3 nn = F.N[ (size_t)i ].clone().multiplyScalar( ca * ellipse ).addScaledVector( F.B[ (size_t)i ], sa );
                nn.normalize().multiplyScalar( 0.7 ).addScaledVector( F.T[ (size_t)i ], 0.72 ).normalize();
                b.vertex( p, nn, d[ 0 ], 1, d[ 1 ], d[ 2 ] );
            }
            for ( int j = 0; j < sides; j ++ )
            {
                const int j1 = ( j + 1 ) % sides;
                b.tri( ring + j, ring + j1, mid + j );
                b.tri( ring + j1, mid + j1, mid + j );
            }
            V3 tipP = points[ (size_t)i ].clone().addScaledVector( F.T[ (size_t)i ], r * capLength );
            const int tip = b.vertex( tipP, F.T[ (size_t)i ], d[ 0 ], 1, d[ 1 ], d[ 2 ] );
            for ( int j = 0; j < sides; j ++ ) b.tri( mid + j, mid + ( j + 1 ) % sides, tip );
        }
        F.length = L;
        return F;
    }

    inline V3 applyAxisAngle( const V3& v, const V3& axis, double angle )
    { Quat q; q.setFromAxisAngle( axis, angle ); return q.rotate( v ); }

    // ---------------------------------------------------------------------------
    // Massive forms
    // ---------------------------------------------------------------------------
    // Distance along the ray from the origin in direction d to the far side of the union of
    // ellipsoidal lumps [ cx, cy, cz, ax, ay, az ] (the model is star-shaped around the origin).
    inline double lumpRadius( const V3& d, const std::vector<double>& lumps, double fallback )
    {
        double best = fallback;
        for ( size_t i = 0; i + 5 < lumps.size(); i += 6 )
        {
            const double cx = lumps[ i ], cy = lumps[ i + 1 ], cz = lumps[ i + 2 ];
            const double ax = lumps[ i + 3 ], ay = lumps[ i + 4 ], az = lumps[ i + 5 ];
            const double dx = d.x / ax, dy = d.y / ay, dz = d.z / az;
            const double ox = cx / ax, oy = cy / ay, oz = cz / az;
            const double A = dx * dx + dy * dy + dz * dz;
            const double B = -2 * ( dx * ox + dy * oy + dz * oz );
            const double C = ox * ox + oy * oy + oz * oz - 1;
            const double disc = B * B - 4 * A * C;
            if ( disc < 0 ) continue;
            const double t = ( -B + std::sqrt( disc ) ) / ( 2 * A );
            if ( t > best ) best = t;
        }
        return best;
    }

    // Massive forms on the seabed: a union of ellipsoidal lumps with bumps on top (~1 m wide).
    inline Geo createMound( Mulberry32& rng, int lod, const char* style )
    {
        struct SDef
        {
            int n0, n1; double spread; double size0, size1, flat0, flat1, lift, bumps;
            double bumpF0, bumpF1, fine, undercut; bool ridged; bool hasIco; int ico[4];
        };
        SDef S;
        const std::string st( style );
        if ( st == "rock" ) S = { 4, 7, 0.24, 0.18, 0.32, 0.55, 0.85, 0.12, 0.1, 5, 11, 0.04, 0.35, true, false, { 3, 2, 1, 1 } };
        else if ( st == "slab" ) S = { 10, 16, 0.4, 0.12, 0.22, 0.3, 0.55, 0.02, 0.06, 5, 11, 0.03, 0.1, false, true, { 4, 3, 2, 1 } };
        else if ( st == "boulder" ) S = { 3, 6, 0.18, 0.24, 0.38, 0.6, 0.9, 0.08, 0.06, 3, 7, 0.012, 0.25, false, false, { 3, 2, 1, 1 } };
        else if ( st == "knobby" ) S = { 7, 12, 0.26, 0.12, 0.2, 0.8, 1.0, 0.1, 0.03, 8, 14, 0.01, 0.1, false, false, { 3, 2, 1, 1 } };
        else S = { 1, 2, 0.05, 0.45, 0.5, 0.7, 0.95, 0.04, 0.02, 3, 5, 0.004, 0.05, false, false, { 3, 2, 1, 1 } }; // smooth
        std::vector<double> lumps;
        const int n = S.n0 + (int)std::floor( rng.next() * ( S.n1 - S.n0 + 1 ) );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, r = std::sqrt( rng.next() ) * S.spread * ( i == 0 ? 0.3 : 1 );
            const double size = randRange( rng, S.size0, S.size1 ) * ( i == 0 ? 1.15 : 1 );
            const double fl = randRange( rng, S.flat0, S.flat1 );
            lumps.push_back( std::cos( a ) * r );
            lumps.push_back( S.lift + randRange( rng, -0.05, 0.06 ) );
            lumps.push_back( std::sin( a ) * r );
            lumps.push_back( size * randRange( rng, 0.85, 1.2 ) );
            lumps.push_back( size * fl * 1.6 );
            lumps.push_back( size * randRange( rng, 0.85, 1.2 ) );
        }
        const WaveNoise bump = makeWaveNoise( rng, 7, S.bumpF0, S.bumpF1 );
        const WaveNoise fine = makeWaveNoise( rng, 8, 14, 26 );
        MeshBuilder b;
        double H = 0;
        V3 tmp;
        const int icoLod = S.hasIco ? S.ico[ lod < 0 ? 0 : ( lod > 3 ? 3 : lod ) ] : ( lod == 0 ? 3 : ( lod == 1 ? 2 : 1 ) );
        blob( b, icoLod, [&]( const V3& d, V3& out ) -> std::array<double, 3>
        {
            tmp.set( d.x, d.y >= 0 ? d.y : d.y * 0.3, d.z ).normalize();
            double r = lumpRadius( tmp, lumps, 0.12 );
            const double bv = bump( d.x, d.y, d.z );
            r *= 1 + S.bumps * ( S.ridged ? 0.6 - 1.6 * bv * bv : bv ) + ( lod == 0 ? S.fine * fine( d.x, d.y, d.z ) : 0 );
            out.copy( tmp ).multiplyScalar( r );
            const double nearBase = 1 - smoothstep( 0.0, 0.14, out.y );
            out.x *= 1 - S.undercut * nearBase * 0.5;
            out.z *= 1 - S.undercut * nearBase * 0.5;
            if ( d.y < 0 ) out.y = std::max( out.y, -0.05 );
            H = std::max( H, out.y );
            return { 0.0, 0.0, bump( d.x * 0.5, d.y * 0.5, d.z * 0.5 ) * 0.5 + 0.5 };
        } );
        for ( int v = 0; v < b.count(); v ++ ) b.data[ (size_t)v * 4 ] = clampD( b.position[ (size_t)v * 3 + 1 ] / H, 0, 1 );
        smoothNormals( b );
        return b.build( false, 0.16, 0.55, true );
    }

    // Lobed / columnar star coral: a clump of columns with swollen, rounded tops.
    inline Geo createLobes( Mulberry32& rng, int lod )
    {
        if ( lod == 2 ) return createMound( rng, 2, "knobby" );
        MeshBuilder b;
        const int segs = lod == 0 ? 11 : 6;
        const int n = 5 + (int)std::floor( rng.next() * 5 );
        struct Col { double x, z, rad, h, w; };
        std::vector<Col> cols;
        for ( int i = 0; i < n * 8 && (int)cols.size() < n; i ++ )
        {
            const double a = rng.next() * TAU, r = std::sqrt( rng.next() ) * 0.36;
            const double x = std::cos( a ) * r, z = std::sin( a ) * r;
            const double rad = randRange( rng, 0.07, 0.12 );
            bool hit = false;
            for ( const Col& c : cols )
                if ( std::sqrt( ( c.x - x ) * ( c.x - x ) + ( c.z - z ) * ( c.z - z ) ) < ( c.rad + rad ) * 0.8 ) { hit = true; break; }
            if ( hit ) continue;
            cols.push_back( { x, z, rad, randRange( rng, 0.18, 0.3 ) + 0.28 * ( 1 - r / 0.36 ), rng.next() } );
        }
        double H = 0;
        for ( const Col& c : cols ) H = std::max( H, c.h + c.rad );
        for ( const Col& c : cols )
        {
            const double lean = 0.25 / std::max( 0.1, std::sqrt( c.x * c.x + c.z * c.z ) + 0.1 );
            const double lx = c.x * lean * 0.3, lz = c.z * lean * 0.3;
            std::vector<LathePoint> prof;
            const int rings = lod == 0 ? 5 : 3;
            for ( int i = 0; i <= rings; i ++ )
            {
                const double t = (double)i / rings;
                LathePoint lp;
                lp.r = c.rad * ( 1.25 - 0.25 * smoothstep( 0, 0.4, t ) + 0.12 * smoothstep( 0.6, 0.95, t ) );
                lp.y = -0.03 + t * c.h;
                lp.d2 = c.w;
                prof.push_back( lp );
            }
            const int capRings = lod == 0 ? 3 : 2;
            for ( int i = 1; i <= capRings; i ++ )
            {
                const double a = ( (double)i / capRings ) * PI * 0.5;
                LathePoint lp;
                lp.r = c.rad * 1.12 * std::cos( a ) + 0.001;
                lp.y = c.h + c.rad * 0.9 * std::sin( a );
                lp.d2 = c.w;
                prof.push_back( lp );
            }
            const int first = b.count(), firstIndex = (int)b.index.size();
            const WaveNoise bumpy = makeWaveNoise( rng, 4, 8, 16 );
            lathe( b, prof, segs, [&]( double phi, int i ) { return 1 + 0.06 * bumpy( std::cos( phi ), i * 0.3, std::sin( phi ) ); }, c.x, c.z );
            for ( int v = first; v < b.count(); v ++ )
            {
                const double y = b.position[ (size_t)v * 3 + 1 ];
                const double k = clampD( y / c.h, 0, 1.2 );
                b.position[ (size_t)v * 3 ] += lx * k * 0.3;
                b.position[ (size_t)v * 3 + 2 ] += lz * k * 0.3;
                b.data[ (size_t)v * 4 ] = clampD( y / H, 0, 1 );
            }
            smoothNormals( b, first, firstIndex );
        }
        // fused base
        {
            const int first = b.count(), firstIndex = (int)b.index.size();
            const WaveNoise bn = makeWaveNoise( rng, 4, 2, 4 );
            blob( b, lod == 0 ? 2 : 1, [&]( const V3& d, V3& out ) -> std::array<double, 3>
            {
                const double r = 0.44 * ( 1 + 0.12 * bn( d.x, d.y, d.z ) );
                out.set( d.x * r, std::max( d.y >= 0 ? d.y * 0.16 : d.y * 0.02, -0.03 ), d.z * r );
                return { out.y / H, 0.0, 0.0 };
            } );
            smoothNormals( b, first, firstIndex );
        }
        return b.build( false, 0.14, 1.3 );
    }

    // Brain coral: a hemispherical to flattened dome with a slightly flared living margin.
    inline Geo createDome( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int segs = ( lod == 0 ) ? 30 : ( lod == 1 ? 12 : 7 );
        const int rings = ( lod == 0 ) ? 10 : ( lod == 1 ? 5 : 2 );
        const double H = randRange( rng, 0.42, 0.58 );
        const WaveNoise n = makeWaveNoise( rng, 5, 1.5, 3.5 );
        std::vector<LathePoint> prof;
        prof.push_back( { 0.5, -0.03, 0, 0, 0 } );
        prof.push_back( { 0.515, 0.0, 0, 0, 0 } );
        for ( int i = 1; i <= rings; i ++ )
        {
            const double a = ( (double)i / rings ) * PI * 0.5;
            const double c = std::pow( std::cos( a ), 0.8 ), s = std::pow( std::sin( a ), 1.15 );
            LathePoint lp; lp.r = 0.5 * c + 1e-3; lp.y = H * s;
            prof.push_back( lp );
        }
        const int first = b.count();
        lathe( b, prof, segs, [&]( double phi, int ) { return 1 + 0.05 * n( std::cos( phi ), 0, std::sin( phi ) ); } );
        for ( int v = first; v < b.count(); v ++ )
        {
            const double x = b.position[ (size_t)v * 3 ], y = b.position[ (size_t)v * 3 + 1 ], z = b.position[ (size_t)v * 3 + 2 ];
            b.position[ (size_t)v * 3 + 1 ] = y * ( 1 + 0.08 * n( x * 2, 0.5, z * 2 ) );
            b.data[ (size_t)v * 4 ] = clampD( y / H, 0, 1 );
        }
        smoothNormals( b );
        return b.build( false, 0.1, 0.6, true );
    }

    // Pillar coral: upright cylinders with rounded tops from a common encrusting base.
    inline Geo createPillars( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int segs = ( lod == 0 ) ? 12 : ( lod == 1 ? 7 : 5 );
        const int n = 3 + (int)std::floor( rng.next() * 4 );
        for ( int k = 0; k < n; k ++ )
        {
            const double a = ( (double)k / n ) * TAU + rng.next() * 0.8;
            const double r = k == 0 ? 0.0 : randRange( rng, 0.1, 0.22 );
            const double x = std::cos( a ) * r, z = std::sin( a ) * r;
            const double rad = randRange( rng, 0.05, 0.085 );
            const double h = k == 0 ? randRange( rng, 0.75, 1.0 ) : randRange( rng, 0.3, 0.8 );
            std::vector<LathePoint> prof;
            const int rings = ( lod == 0 ) ? 8 : ( lod == 1 ? 4 : 2 );
            for ( int i = 0; i <= rings; i ++ )
            {
                const double t = (double)i / rings;
                LathePoint lp;
                lp.r = rad * ( 1.3 - 0.3 * smoothstep( 0, 0.2, t ) + 0.05 * std::sin( t * 9 + k ) );
                lp.y = -0.02 + t * h;
                lp.d2 = (double)k / n;
                prof.push_back( lp );
            }
            const int capN = lod == 2 ? 1 : 3;
            for ( int i = 1; i <= capN; i ++ )
            {
                const double q = ( (double)i / capN ) * PI * 0.5;
                LathePoint lp; lp.r = rad * std::cos( q ) + 1e-3; lp.y = h + rad * 0.8 * std::sin( q ); lp.d2 = (double)k / n;
                prof.push_back( lp );
            }
            const int first = b.count(), fi = (int)b.index.size();
            lathe( b, prof, segs, LatheRadial(), x, z );
            for ( int v = first; v < b.count(); v ++ ) b.data[ (size_t)v * 4 ] = clampD( b.position[ (size_t)v * 3 + 1 ], 0, 1 );
            smoothNormals( b, first, fi );
        }
        return b.build( false, 0.12, 1.0, true );
    }

    // ---------------------------------------------------------------------------
    // Branching and plating corals
    // ---------------------------------------------------------------------------
    // Elkhorn coral: a stout trunk dividing into thick branches flattening into palmate blades.
    inline Geo createElkhorn( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 8 : ( lod == 1 ? 5 : 4 );
        const int rings = ( lod == 0 ) ? 4 : ( lod == 1 ? 2 : 1 );
        const V3 trunkTop( randRange( rng, -0.03, 0.03 ), randRange( rng, 0.12, 0.18 ), randRange( rng, -0.03, 0.03 ) );
        {
            std::vector<V3> pts = { V3( 0, -0.03, 0 ), V3( 0, 0.06, 0 ), trunkTop };
            std::vector<double> radii = { 0.11, 0.08, 0.065 };
            TubeOpts o; o.sides = sides; o.ellipse = 0.8;
            o.data = []( int, double t ) { return std::array<double, 3>{ t * 0.15, 0.0, 0.0 }; };
            tube( b, pts, radii, o );
        }
        struct Spec { V3 p, dir; double w, len; int depth; double t0; };
        std::vector<Spec> roots;
        const int n = 3 + (int)std::floor( rng.next() * 2 );
        const double a0 = rng.next() * TAU;
        for ( int i = 0; i < n; i ++ )
        {
            const double az = a0 + ( (double)i / n ) * TAU + randRange( rng, -0.3, 0.3 );
            const double el = randRange( rng, 0.35, 0.75 );
            const V3 dir( std::cos( az ) * std::cos( el ), std::sin( el ), std::sin( az ) * std::cos( el ) );
            roots.push_back( { trunkTop.clone().addScaledVector( dir, -0.02 ), dir, 0.055, randRange( rng, 0.2, 0.3 ), 0, 0.15 } );
        }
        const int maxDepth = lod == 2 ? 1 : 2;
        branch( roots, 40, [&]( const Spec& s, std::vector<Spec>& queue )
        {
            V3 side; side.crossVectors( s.dir, UP );
            if ( side.lengthSq() < 1e-4 ) side.set( 1, 0, 0 );
            side.normalize();
            const std::vector<V3> pts = path( s.p, s.dir, s.len, rings, [&]( int, V3& d )
            {
                d.y -= 0.03;
                d.addScaledVector( side, ( rng.next() - 0.5 ) * 0.12 );
            } );
            const bool last = s.depth >= maxDepth;
            const double wEnd = s.w * ( last ? 1.6 : 1.35 );
            std::vector<double> radii( pts.size() );
            for ( size_t i = 0; i < pts.size(); i ++ ) radii[ i ] = s.w + ( wEnd - s.w ) * ( (double)i / rings );
            const double flat = clampD( 0.55 - s.depth * 0.12, 0.3, 0.55 );
            const double t1 = std::min( 1.0, s.t0 + s.len / 0.75 );
            const double wv = rng.next();
            TubeOpts o; o.sides = sides; o.ellipse = flat; o.cap = last; o.capLength = 0.4; o.hasAxis = true; o.axis = side;
            o.data = [&]( int, double t ) { return std::array<double, 3>{ s.t0 + ( t1 - s.t0 ) * t, ( last && t > 0.9 ) ? 1.0 : 0.0, wv }; };
            tube( b, pts, radii, o );
            if ( last ) return;
            const V3 end = pts.back();
            const V3 dir = end.clone().sub( pts[ pts.size() - 2 ] ).normalize();
            const int k = rng.next() < 0.3 ? 3 : 2;
            const double fan = randRange( rng, 0.9, 1.4 );
            for ( int c = 0; c < k; c ++ )
            {
                const double spread = ( ( (double)c / ( k - 1 ) ) - 0.5 ) * fan;
                V3 d = applyAxisAngle( dir, UP, spread ).addScaledVector( UP, randRange( rng, 0.0, 0.25 ) ).normalize();
                queue.push_back( { end.clone().addScaledVector( dir, -s.w * 0.4 ), d, wEnd * randRange( rng, 0.62, 0.75 ),
                                   s.len * randRange( rng, 0.75, 1.05 ), s.depth + 1, t1 } );
            }
        } );
        smoothNormals( b );
        return b.build( false, 0.18, 1.1, true );
    }

    // Staghorn coral: upright antler-like cylindrical branches that fork repeatedly.
    inline Geo createStaghorn( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 5 : ( lod == 1 ? 4 : 3 );
        const int rings = ( lod == 0 ) ? 3 : ( lod == 1 ? 2 : 1 );
        const double thick = ( lod == 0 ) ? 1.0 : ( lod == 1 ? 1.15 : 1.9 );
        const int budget = ( lod == 0 ) ? 56 : ( lod == 1 ? 30 : 14 );
        struct Spec { V3 p, dir; double r, len; int depth; double t0; };
        std::vector<Spec> roots;
        const int n = 4 + (int)std::floor( rng.next() * 3 );
        for ( int i = 0; i < n; i ++ )
        {
            const double az = ( (double)i / n ) * TAU + rng.next() * 0.9;
            const double el = randRange( rng, 0.55, 1.2 );
            const V3 dir( std::cos( az ) * std::cos( el ), std::sin( el ), std::sin( az ) * std::cos( el ) );
            const double off = randRange( rng, 0, 0.12 );
            roots.push_back( { V3( std::cos( az ) * off, -0.02, std::sin( az ) * off ), dir, 0.016, randRange( rng, 0.18, 0.3 ), 0, 0.0 } );
        }
        branch( roots, budget, [&]( const Spec& s, std::vector<Spec>& queue )
        {
            const std::vector<V3> pts = path( s.p, s.dir, s.len, rings, [&]( int, V3& d )
            {
                d.y += 0.12;
                d.x += ( rng.next() - 0.5 ) * 0.25;
                d.z += ( rng.next() - 0.5 ) * 0.25;
            } );
            const bool last = s.depth >= 3 || s.len < 0.07;
            const double rEnd = std::max( 0.0075, s.r * 0.78 );
            std::vector<double> radii( pts.size() );
            for ( size_t i = 0; i < pts.size(); i ++ ) radii[ i ] = ( s.r + ( rEnd - s.r ) * ( (double)i / rings ) ) * thick;
            const double t1 = std::min( 1.0, s.t0 + s.len / 0.55 );
            TubeOpts o; o.sides = sides; o.cap = last;
            o.data = [&]( int, double t ) { return std::array<double, 3>{ s.t0 + ( t1 - s.t0 ) * t, ( last && t > 0.8 ) ? 1.0 : 0.0, rng.next() }; };
            tube( b, pts, radii, o );
            if ( last ) return;
            const V3 dir = pts.back().clone().sub( pts[ pts.size() - 2 ] ).normalize();
            queue.push_back( { pts.back().clone(), dir, rEnd, s.len * randRange( rng, 0.7, 0.95 ), s.depth + 1, t1 } );
            const int laterals = s.depth < 2 ? 2 : 1;
            for ( int c = 0; c < laterals; c ++ )
            {
                const double f = randRange( rng, 0.35, 0.85 );
                const int i = std::min( rings - 1, (int)std::floor( f * rings ) );
                V3 p = pts[ (size_t)i ].clone().lerp( pts[ (size_t)i + 1 ], f * rings - i );
                V3 side = perpendicular( dir );
                side = applyAxisAngle( side, dir, rng.next() * TAU );
                V3 d = dir.clone().multiplyScalar( 0.6 ).addScaledVector( side, 0.8 ).addScaledVector( UP, 0.25 ).normalize();
                queue.push_back( { p, d, s.r * 0.8, s.len * randRange( rng, 0.5, 0.8 ), s.depth + 1, s.t0 + ( t1 - s.t0 ) * f } );
            }
        } );
        return b.build( false, 0.12, 1.4, true );
    }

    // Finger coral: a clump of stubby fingers with blunt, swollen tips.
    inline Geo createFingers( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 6 : ( lod == 1 ? 4 : 3 );
        const int rings = ( lod == 0 ) ? 3 : 1;
        const int n = ( lod == 0 ) ? 28 : ( lod == 1 ? 14 : 7 );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, r = std::sqrt( rng.next() ) * 0.15;
            const double el = 1.45 - ( r / 0.15 ) * 0.55 + randRange( rng, -0.15, 0.15 );
            const V3 dir( std::cos( a ) * std::cos( el ), std::sin( el ), std::sin( a ) * std::cos( el ) );
            const V3 p( std::cos( a ) * r, -0.01, std::sin( a ) * r );
            const double len = randRange( rng, 0.08, 0.17 ) * ( 1.15 - r * 2.5 );
            const std::vector<V3> pts = path( p, dir, len, rings, [&]( int, V3& d )
            {
                d.x += ( rng.next() - 0.5 ) * 0.25;
                d.z += ( rng.next() - 0.5 ) * 0.25;
                d.y += 0.05;
            } );
            const double rad = randRange( rng, 0.012, 0.018 ) * ( lod == 2 ? 1.4 : 1 );
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t k = 0; k < pts.size(); k ++ ) radii[ k ] = rad * ( 1 + 0.3 * ( (double)k / rings ) );
            TubeOpts o; o.sides = sides; o.cap = true;
            o.data = [&]( int, double t ) { return std::array<double, 3>{ t, t > 0.75 ? 1.0 : 0.0, w }; };
            tube( b, pts, radii, o );
        }
        return b.build( false, 0.06, 1.2, true );
    }

    // Blade fire coral: thin upright blades with lobed upper edges in honeycomb-like rows.
    inline Geo createBlades( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int n = ( lod == 0 ) ? 9 : ( lod == 1 ? 6 : 4 );
        const int nu = ( lod == 0 ) ? 6 : ( lod == 1 ? 4 : 2 );
        const int nv = ( lod == 0 ) ? 3 : 1;
        for ( int k = 0; k < n; k ++ )
        {
            const double cx = randRange( rng, -0.16, 0.16 ), cz = randRange( rng, -0.16, 0.16 );
            const double yaw = ( std::floor( rng.next() * 3 ) / 3 ) * PI + randRange( rng, -0.2, 0.2 );
            const double w = randRange( rng, 0.1, 0.18 ), h = randRange( rng, 0.08, 0.2 ), th = 0.011;
            const WaveNoise lobe = makeWaveNoise( rng, 3, 10, 25 );
            const WaveNoise wave = makeWaveNoise( rng, 2, 15, 30 );
            const double bend = randRange( rng, -0.03, 0.03 );
            const double ca = std::cos( yaw ), sa = std::sin( yaw );
            const double r = rng.next();
            const auto at = [&]( double u, double v, double s, V3& out ) -> std::array<double, 3>
            {
                const double x = ( u - 0.5 ) * w;
                const double e = std::abs( u - 0.5 ) * 2;
                const double top = h * ( 0.85 + 0.15 * lobe( x, 0, 0 ) ) * ( 0.4 + 0.6 * std::sqrt( std::max( 0.0, 1 - std::pow( e, 3 ) ) ) );
                const double y = v * top;
                const double zz = s * th * ( 1 - 0.6 * v ) * ( 1 - 0.5 * e * e ) + bend * e * e + 0.012 * wave( x * 3, y * 3, 0 ) * v;
                out.set( cx + x * ca - zz * sa, y - 0.01, cz + x * sa + zz * ca );
                return { v, v > 0.8 ? 1.0 : 0.0, r };
            };
            const int first = b.count(), fi = (int)b.index.size();
            sheet( b, nu, nv, [&]( double u, double v, V3& out ) { return at( u, v, 1, out ); }, false );
            sheet( b, nu, nv, [&]( double u, double v, V3& out ) { return at( 1 - u, v, -1, out ); }, false );
            std::vector<int> rim;
            for ( int i = 0; i <= nu; i ++ )
            {
                const double u = (double)i / nu;
                V3 pa, pb;
                at( u, 1, 1, pa );
                at( u, 1, -1, pb );
                rim.push_back( b.vertex( pa, UP, 1, 1, 1, r ) );
                rim.push_back( b.vertex( pb, UP, 1, 1, 1, r ) );
            }
            for ( int i = 0; i < nu; i ++ ) b.quad( rim[ (size_t)i * 2 ], rim[ (size_t)i * 2 + 2 ], rim[ (size_t)i * 2 + 3 ], rim[ (size_t)i * 2 + 1 ] );
            smoothNormals( b, first, fi );
        }
        return b.build( false, 0.05, 0.6, true );
    }

    // Plate coral: thin, gently undulating shelves in tiers, growing from a small base.
    inline Geo createPlates( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int nr = ( lod == 0 ) ? 4 : ( lod == 1 ? 2 : 1 );
        const int na = ( lod == 0 ) ? 12 : ( lod == 1 ? 8 : 4 );
        const int n = 2 + (int)std::floor( rng.next() * 2 );
        const double az0 = rng.next() * TAU;
        std::vector<double> levels = { 0.05 };
        for ( int k = 1; k < n; k ++ ) levels.push_back( levels[ (size_t)k - 1 ] + randRange( rng, 0.09, 0.13 ) );
        const double colTop = levels[ (size_t)n - 1 ] + 0.01;
        {
            std::vector<LathePoint> col;
            col.push_back( { 0.07, -0.02, 0, 0, 0 } );
            col.push_back( { 0.05, colTop * 0.5, 0.2, 0, 0 } );
            col.push_back( { 0.04, colTop, 0.3, 0, 0 } );
            col.push_back( { 0.002, colTop + 0.015, 0.3, 0, 0 } );
            lathe( b, col, lod == 0 ? 8 : 5 );
        }
        for ( int k = 0; k < n; k ++ )
        {
            const double R = randRange( rng, 0.26, 0.38 ) * ( 1 - k * 0.18 );
            const double y0 = levels[ (size_t)k ];
            const double az = az0 + randRange( rng, -0.5, 0.5 ) + k * 0.4, span = randRange( rng, 2.0, 3.2 );
            const double tilt = randRange( rng, 0.05, 0.2 );
            const WaveNoise wave = makeWaveNoise( rng, 3, 2, 4 );
            const double r0 = rng.next();
            const auto at = [&]( double u, double v, double sgn, V3& out ) -> std::array<double, 3>
            {
                const double a = az + ( u - 0.5 ) * span;
                const double edge = 1 - 0.35 * std::pow( std::abs( u - 0.5 ) * 2, 2 );
                const double r = 0.03 + v * R * edge * ( 1 + 0.08 * wave( std::cos( a ), 0, std::sin( a ) ) );
                const double y = y0 + v * R * tilt - 0.06 * v * v * R + 0.012 * v * wave( std::cos( a ) * 2, 1, std::sin( a ) * 2 ) + sgn * 0.006 * ( 1 - v * 0.5 );
                out.set( std::cos( a ) * r, y, std::sin( a ) * r );
                return { v, sgn > 0 ? 1.0 : 0.0, r0 };
            };
            const int first = b.count(), fi = (int)b.index.size();
            sheet( b, na, nr, [&]( double u, double v, V3& out ) { return at( u, v, 1, out ); }, false );
            sheet( b, na, nr, [&]( double u, double v, V3& out ) { return at( 1 - u, v, -1, out ); }, false );
            std::vector<int> rim;
            for ( int i = 0; i <= na; i ++ )
            {
                V3 pa, pb;
                at( (double)i / na, 1, 1, pa );
                at( (double)i / na, 1, -1, pb );
                rim.push_back( b.vertex( pa, UP, 1, 1, 1, r0 ) );
                rim.push_back( b.vertex( pb, UP, 1, 1, 1, r0 ) );
            }
            for ( int i = 0; i < na; i ++ ) b.quad( rim[ (size_t)i * 2 ], rim[ (size_t)i * 2 + 2 ], rim[ (size_t)i * 2 + 3 ], rim[ (size_t)i * 2 + 1 ] );
            smoothNormals( b, first, fi );
        }
        {
            const int first = b.count(), fi = (int)b.index.size();
            blob( b, ( lod == 0 ) ? 2 : ( lod == 1 ? 1 : 0 ), [&]( const V3& d, V3& out ) -> std::array<double, 3>
            {
                out.set( d.x * 0.1, std::max( d.y >= 0 ? d.y * 0.12 : d.y * 0.02, -0.02 ), d.z * 0.1 );
                return { 0.0, 0.0, 0.0 };
            } );
            smoothNormals( b, first, fi );
        }
        return b.build( false, 0.1, 1.1, true );
    }

    // ---------------------------------------------------------------------------
    // Gorgonians (octocorals)
    // ---------------------------------------------------------------------------
    // Sea rod: a candelabra of thick, fuzzy branches forking upward from a short stem.
    inline Geo createSeaRod( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 5 : ( lod == 1 ? 4 : 3 );
        const int rings = ( lod == 0 ) ? 3 : ( lod == 1 ? 2 : 1 );
        const double thick = ( lod == 0 ) ? 1.0 : ( lod == 1 ? 1.2 : 2.0 );
        const double H = 0.85;
        const double plane = randRange( rng, 0, TAU );
        const V3 pn( std::cos( plane ), 0, std::sin( plane ) );
        struct Spec { V3 p, dir; double r, len; int depth; };
        std::vector<Spec> roots = { { V3( 0, -0.02, 0 ), V3( randRange( rng, -0.1, 0.1 ), 1, randRange( rng, -0.1, 0.1 ) ), 0.02, randRange( rng, 0.1, 0.16 ), 0 } };
        branch( roots, ( lod == 0 ) ? 36 : ( lod == 1 ? 20 : 10 ), [&]( const Spec& s, std::vector<Spec>& queue )
        {
            const std::vector<V3> pts = path( s.p, s.dir, s.len, rings, [&]( int, V3& d )
            {
                d.y += 0.08;
                d.addScaledVector( pn, ( rng.next() - 0.5 ) * 0.2 );
            } );
            const bool last = s.depth >= 5 || pts.back().y > H * 0.92;
            const double rEnd = s.r * 0.9;
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t i = 0; i < pts.size(); i ++ ) radii[ i ] = ( s.r + ( rEnd - s.r ) * (double)i / rings ) * thick;
            TubeOpts o; o.sides = sides; o.cap = last;
            o.data = [&]( int i, double ) { return std::array<double, 3>{ clampD( pts[ (size_t)i ].y / H, 0, 1 ), 0.0, w }; };
            tube( b, pts, radii, o );
            if ( last ) return;
            const V3 end = pts.back();
            const V3 dir = end.clone().sub( pts[ pts.size() - 2 ] ).normalize();
            for ( double sgn : { -1.0, 1.0 } )
            {
                const double a = sgn * randRange( rng, 0.3, 0.6 );
                V3 axis; axis.crossVectors( dir, pn ).normalize();
                if ( axis.lengthSq() < 0.1 ) axis.set( 1, 0, 0 );
                V3 d = applyAxisAngle( dir, axis, a );
                d = applyAxisAngle( d, dir, randRange( rng, -0.5, 0.5 ) );
                d.addScaledVector( UP, 0.3 ).normalize();
                queue.push_back( { end.clone(), d, std::max( 0.011, rEnd * 0.92 ), randRange( rng, 0.09, 0.19 ), s.depth + 1 } );
            }
        } );
        return b.build( false, 0.08, 1.0, true );
    }

    // Sea whips: a few long, thin, unbranched or once-forked whips.
    inline Geo createWhips( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 6 : ( lod == 1 ? 4 : 3 );
        const int rings = ( lod == 0 ) ? 10 : ( lod == 1 ? 5 : 3 );
        const int n = 3 + (int)std::floor( rng.next() * 4 );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, lean = randRange( rng, 0.05, 0.4 );
            const V3 dir( std::cos( a ) * lean, 1, std::sin( a ) * lean );
            const double curl = randRange( rng, -0.06, 0.06 );
            const std::vector<V3> pts = path( V3( 0, -0.02, 0 ), dir, randRange( rng, 0.6, 1.1 ), rings, [&]( int, V3& d )
            {
                d.x += curl;
                d.y += 0.02;
            } );
            const double r = randRange( rng, 0.006, 0.009 ) * ( lod == 2 ? 1.8 : 1 );
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t k = 0; k < pts.size(); k ++ ) radii[ k ] = r * ( 1 - 0.4 * (double)k / rings );
            TubeOpts o; o.sides = sides; o.cap = true;
            o.data = [&]( int k, double ) { return std::array<double, 3>{ clampD( pts[ (size_t)k ].y, 0, 1 ), 0.0, w }; };
            tube( b, pts, radii, o );
        }
        return b.build();
    }

    // ---------------------------------------------------------------------------
    // Sponges
    // ---------------------------------------------------------------------------
    // Giant barrel sponge: a bulging vase with knobby vertical ridges and a deep cavity.
    inline Geo createBarrel( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int segs = ( lod == 0 ) ? 48 : ( lod == 1 ? 24 : 12 );
        const int ridges = 9 + (int)std::floor( rng.next() * 6 );
        const double ph = rng.next() * TAU;
        const WaveNoise knob = makeWaveNoise( rng, 5, 8, 16 );
        const double H = randRange( rng, 0.65, 0.9 );
        const double rim = randRange( rng, 0.28, 0.34 );
        const double outer[6][2] = { { 0.16, -0.02 }, { 0.24, 0.1 }, { 0.33, 0.3 }, { 0.35, 0.5 }, { rim + 0.01, 0.75 }, { rim, 1 } };
        std::vector<LathePoint> prof;
        const int step = lod == 2 ? 2 : 1;
        for ( int i = 0; i < 6; i += step )
        {
            LathePoint lp; lp.r = outer[ i ][ 0 ]; lp.y = outer[ i ][ 1 ] * H; lp.d0 = outer[ i ][ 1 ];
            prof.push_back( lp );
        }
        if ( lod == 2 ) { LathePoint lp; lp.r = rim; lp.y = H; lp.d0 = 1; prof.push_back( lp ); }
        { LathePoint lp; lp.r = rim - 0.035; lp.y = H - 0.01; lp.d0 = 1; lp.d1 = 1; prof.push_back( lp ); }
        { LathePoint lp; lp.r = rim - 0.06; lp.y = H * 0.7; lp.d0 = 0.7; lp.d1 = 1; prof.push_back( lp ); }
        if ( lod < 2 ) { LathePoint lp; lp.r = rim - 0.1; lp.y = H * 0.35; lp.d0 = 0.35; lp.d1 = 1; prof.push_back( lp ); }
        { LathePoint lp; lp.r = 0.02; lp.y = H * 0.18; lp.d0 = 0.2; lp.d1 = 1; prof.push_back( lp ); }
        int nOuter = 0;
        for ( size_t i = 0; i < prof.size(); i ++ ) if ( prof[ i ].d1 == 1 ) { nOuter = (int)i; break; }
        lathe( b, prof, segs, [&]( double phi, int i )
        {
            if ( i >= nOuter ) return 1.0;
            const double t = prof[ (size_t)i ].y / H;
            const double rid = std::pow( std::abs( std::cos( ( phi * ridges ) / 2 + ph ) ), 2.5 );
            return 1 + ( 0.1 * rid - 0.04 ) * smoothstep( 0.05, 0.3, t ) + 0.04 * knob( std::cos( phi ), t * 2, std::sin( phi ) );
        } );
        smoothNormals( b );
        return b.build( false, 0.2, 1.2, true );
    }

    // Tube sponges: a cluster of open-ended tubes; vase() makes fewer, wider, flaring vases.
    inline Geo createTubes( Mulberry32& rng, int lod, bool vase )
    {
        MeshBuilder b;
        const int segs = ( lod == 0 ) ? 12 : ( lod == 1 ? 6 : 4 );
        const int n = vase ? 1 + (int)std::floor( rng.next() * 3 ) : 2 + (int)std::floor( rng.next() * 5 );
        for ( int k = 0; k < n; k ++ )
        {
            const double a = rng.next() * TAU, off = k == 0 ? 0.0 : randRange( rng, 0.03, 0.09 );
            const double ox = std::cos( a ) * off, oz = std::sin( a ) * off;
            const double h = vase ? randRange( rng, 0.25, 0.4 ) : randRange( rng, 0.15, 0.42 );
            const double r = vase ? randRange( rng, 0.05, 0.08 ) : randRange( rng, 0.022, 0.04 );
            const double flare = vase ? randRange( rng, 1.8, 2.6 ) : randRange( rng, 1.0, 1.25 );
            const double lean = randRange( rng, 0.05, 0.25 ), la = std::atan2( oz, ox ) + randRange( rng, -0.4, 0.4 );
            const double w = rng.next();
            const int rings = ( lod == 0 ) ? 4 : ( lod == 1 ? 2 : 1 );
            std::vector<LathePoint> prof;
            for ( int i = 0; i <= rings; i ++ )
            {
                const double t = (double)i / rings;
                LathePoint lp;
                lp.r = r * ( 0.8 + ( flare - 0.8 ) * std::pow( t, vase ? 1.6 : 1.0 ) );
                lp.y = -0.02 + t * h;
                lp.d0 = t; lp.d2 = w;
                prof.push_back( lp );
            }
            const LathePoint top = prof.back();
            const double wall = vase ? 0.006 : r * 0.28;
            if ( lod < 2 )
            {
                { LathePoint lp; lp.r = top.r - wall; lp.y = top.y - 0.004; lp.d0 = 1; lp.d1 = 1; lp.d2 = w; prof.push_back( lp ); }
                { LathePoint lp; lp.r = ( top.r - wall ) * 0.85; lp.y = top.y - h * 0.3; lp.d0 = 0.7; lp.d1 = 1; lp.d2 = w; prof.push_back( lp ); }
                { LathePoint lp; lp.r = 0.004; lp.y = top.y - h * 0.6; lp.d0 = 0.4; lp.d1 = 1; lp.d2 = w; prof.push_back( lp ); }
            }
            else
            {
                LathePoint lp; lp.r = 0.002; lp.y = top.y - h * 0.15; lp.d0 = 1; lp.d1 = 1; lp.d2 = w;
                prof.push_back( lp );
            }
            const int first = b.count(), fi = (int)b.index.size();
            const WaveNoise bumpy = makeWaveNoise( rng, 3, 10, 20 );
            lathe( b, prof, segs, [&]( double phi, int i ) { return 1 + 0.05 * bumpy( std::cos( phi ), i * 0.4, std::sin( phi ) ); }, 0, 0 );
            for ( int v = first; v < b.count(); v ++ )
            {
                const double y = std::max( 0.0, b.position[ (size_t)v * 3 + 1 ] );
                b.position[ (size_t)v * 3 ] += ox + std::cos( la ) * lean * y;
                b.position[ (size_t)v * 3 + 2 ] += oz + std::sin( la ) * lean * y;
            }
            smoothNormals( b, first, fi );
        }
        return b.build( false, 0.08, 1.2, true );
    }

    // Rope sponges: long rope-like branches arching over the reef.
    inline Geo createRopes( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 6 : ( lod == 1 ? 4 : 3 );
        const int rings = ( lod == 0 ) ? 8 : ( lod == 1 ? 4 : 2 );
        const int n = 2 + (int)std::floor( rng.next() * 4 );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU;
            const V3 dir( std::cos( a ), randRange( rng, 0.6, 1.4 ), std::sin( a ) );
            std::vector<V3> pts = path( V3( 0, -0.01, 0 ), dir, randRange( rng, 0.3, 0.6 ), rings, [&]( int, V3& d )
            {
                d.y -= 0.18;
                d.x += ( rng.next() - 0.5 ) * 0.3;
                d.z += ( rng.next() - 0.5 ) * 0.3;
            } );
            for ( V3& p : pts ) p.y = std::max( p.y, 0.01 );
            const double r = randRange( rng, 0.014, 0.022 );
            const double w = rng.next();
            std::vector<double> radii( pts.size(), r );
            TubeOpts o; o.sides = sides; o.cap = true;
            o.data = [&]( int, double t ) { return std::array<double, 3>{ t, 0.0, w }; };
            tube( b, pts, radii, o );
        }
        return b.build( false, 0.06, 1.0, true );
    }

    // ---------------------------------------------------------------------------
    // Small organisms and debris
    // ---------------------------------------------------------------------------
    // Long-spined sea urchin.
    inline Geo createUrchin( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        blob( b, lod == 0 ? 2 : 1, []( const V3& d, V3& out ) -> std::array<double, 3>
        {
            out.set( d.x * 0.045, 0.035 + d.y * ( d.y > 0 ? 0.035 : 0.02 ), d.z * 0.045 );
            return { 0.0, 0.0, 0.0 };
        } );
        smoothNormals( b );
        const int n = lod == 0 ? 56 : 18;
        V3 dir, side, side2;
        for ( int i = 0; i < n; i ++ )
        {
            randomUnitVector( rng, dir );
            dir.y = std::abs( dir.y ) * 0.9 + 0.1;
            dir.normalize();
            const double len = randRange( rng, 0.12, 0.22 ) * ( 0.6 + 0.4 * dir.y );
            const double r = 0.0032;
            const V3 base = V3( 0, 0.035, 0 ).addScaledVector( dir, 0.04 );
            perpendicular( dir, side );
            side2.crossVectors( dir, side );
            const double w = rng.next();
            std::vector<int> ids;
            for ( int k = 0; k < 3; k ++ )
            {
                const double a = ( (double)k / 3 ) * TAU;
                V3 nn = side.clone().multiplyScalar( std::cos( a ) ).addScaledVector( side2, std::sin( a ) );
                V3 p = base.clone().addScaledVector( nn, r );
                ids.push_back( b.vertex( p, nn, 0, 1, 1, w ) );
            }
            V3 tipP = base.clone().addScaledVector( dir, len );
            const int tip = b.vertex( tipP, dir, 1, 1, 1, w );
            for ( int k = 0; k < 3; k ++ ) b.tri( ids[ (size_t)k ], ids[ (size_t)( ( k + 1 ) % 3 ) ], tip );
        }
        return b.build();
    }

    // Giant Caribbean anemone: a short column crowned by thick tentacles.
    inline Geo createAnemone( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int segs = lod == 0 ? 12 : 7;
        {
            std::vector<LathePoint> prof = { { 0.045, -0.01, 0, 0, 0 }, { 0.04, 0.03, 0, 0, 0 },
                { 0.05, 0.05, 0, 0, 0 }, { 0.03, 0.058, 0, 0, 0 }, { 0.002, 0.06, 0, 0, 0 } };
            lathe( b, prof, segs );
        }
        smoothNormals( b );
        const int n = lod == 0 ? 44 : 18;
        const int sides = lod == 0 ? 4 : 3, rings = lod == 0 ? 4 : 2;
        for ( int i = 0; i < n; i ++ )
        {
            const double a = ( (double)i / n ) * TAU * 3.1 + rng.next() * 0.3;
            const int ring = i % 3;
            const double r0 = 0.018 + ( ring / 3.0 ) * 0.025;
            const double el = randRange( rng, 0.5, 1.2 ) - ( ring / 3.0 ) * 0.4;
            const V3 dir( std::cos( a ) * std::cos( el ), std::sin( el ), std::sin( a ) * std::cos( el ) );
            const V3 p( std::cos( a ) * r0, 0.055, std::sin( a ) * r0 );
            const double len = randRange( rng, 0.08, 0.14 );
            const std::vector<V3> pts = path( p, dir, len, rings, [&]( int, V3& d )
            {
                d.y -= 0.12;
                d.x += std::cos( a ) * 0.1;
                d.z += std::sin( a ) * 0.1;
            } );
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t k = 0; k < pts.size(); k ++ ) radii[ k ] = 0.0065 * ( 1 - 0.35 * (double)k / rings );
            TubeOpts o; o.sides = sides; o.cap = true;
            o.data = [&]( int, double t ) { return std::array<double, 3>{ t, 1.0, w }; };
            tube( b, pts, radii, o );
        }
        return b.build( false, 0.04, 0.8, true );
    }

    // Coral rubble: broken staghorn fragments, plate chips and pebbles on the seabed.
    inline Geo createRubble( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int n = ( lod == 0 ) ? 12 : ( lod == 1 ? 6 : 3 );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, r = std::sqrt( rng.next() ) * 0.28;
            const double x = std::cos( a ) * r, z = std::sin( a ) * r;
            const double w = rng.next();
            const double bleached = rng.next() < 0.4 ? 1 : 0;
            if ( rng.next() < 0.55 )
            {
                const double ya = rng.next() * TAU, len = randRange( rng, 0.05, 0.14 ), rad = randRange( rng, 0.008, 0.014 );
                const V3 d( std::cos( ya ), randRange( rng, -0.1, 0.25 ), std::sin( ya ) );
                const V3 p0( x, rad * 0.7, z );
                std::vector<V3> pts = { p0, p0.clone().addScaledVector( d.clone().normalize(), len ) };
                std::vector<double> radii = { rad, rad * 0.8 };
                TubeOpts o; o.sides = lod == 0 ? 5 : 3; o.cap = true;
                o.data = [&]( int, double ) { return std::array<double, 3>{ 0.0, bleached, w }; };
                tube( b, pts, radii, o );
            }
            else
            {
                const double s = randRange( rng, 0.025, 0.07 );
                const WaveNoise nz = makeWaveNoise( rng, 3, 2, 4 );
                const int first = b.count(), fi = (int)b.index.size();
                blob( b, lod == 0 ? 1 : 0, [&]( const V3& d, V3& out ) -> std::array<double, 3>
                {
                    const double k = 1 + 0.3 * nz( d.x, d.y, d.z );
                    out.set( x + d.x * s * k, std::max( 0.3 * s + d.y * s * 0.6 * k, -0.01 ), z + d.z * s * k );
                    return { 0.0, bleached * 0.5, w };
                } );
                smoothNormals( b, first, fi );
            }
        }
        return b.build( false, 0.05, 1.0, true );
    }

    // Turtle grass clump: ribbon blades, two-sided.
    inline Geo createSeagrass( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int n = ( lod == 0 ) ? 10 : ( lod == 1 ? 6 : 3 );
        const int segs = ( lod == 0 ) ? 5 : ( lod == 1 ? 3 : 2 );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, r = rng.next() * 0.05;
            const double x = std::cos( a ) * r, z = std::sin( a ) * r;
            const double yaw = rng.next() * PI;
            const double len = randRange( rng, 0.15, 0.32 ), w = randRange( rng, 0.008, 0.011 ) * ( lod == 2 ? 1.6 : 1 );
            const double ca = std::cos( yaw ), sa = std::sin( yaw );
            const double lean = randRange( rng, -0.15, 0.15 );
            const double bw = rng.next();
            const int first = b.count(), fi = (int)b.index.size();
            for ( int k = 0; k <= segs; k ++ )
            {
                const double t = (double)k / segs;
                const double y = t * len;
                const double off = lean * y * t;
                const double ww = w * ( k == segs ? 0.4 : 1 );
                const V3 nn( -sa, 0, ca );
                for ( double s : { -1.0, 1.0 } )
                {
                    V3 p( x + ca * s * ww * 0.5 - sa * off, y, z + sa * s * ww * 0.5 + ca * off );
                    b.vertex( p, nn, t, 0.6 + 0.4 * t, s, bw );
                }
            }
            for ( int k = 0; k < segs; k ++ ) b.quad( first + k * 2, first + k * 2 + 1, first + k * 2 + 3, first + k * 2 + 2 );
            b.backfaces( first, fi );
        }
        return b.build();
    }

    // ---------------------------------------------------------------------------
    // Lattice / feathery gorgonians (alpha-tested, double-sided in the reference)
    // ---------------------------------------------------------------------------
    // Common sea fan: a lobed, slightly bowed and ruffled net on a short stalk.
    inline Geo createSeaFan( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int nu = ( lod == 0 ) ? 18 : ( lod == 1 ? 10 : 6 );
        const int nv = ( lod == 0 ) ? 10 : ( lod == 1 ? 5 : 3 );
        const double H = 0.8, th = randRange( rng, 1.0, 1.25 );
        const WaveNoise lobe = makeWaveNoise( rng, 5, 2, 6 );
        const WaveNoise ruffle = makeWaveNoise( rng, 4, 3, 7 );
        const double bow = randRange( rng, -0.25, 0.25 );
        const double w = rng.next();
        const double y0 = 0.06;
        sheet( b, nu, nv, [&]( double u, double v, V3& out ) -> std::array<double, 3>
        {
            const double a = ( u - 0.5 ) * 2 * th;
            const double R = H * ( 0.88 + 0.12 * lobe( std::sin( a ), std::cos( a ), 0 ) ) * ( 1 - 0.22 * std::pow( std::abs( a ) / th, 3 ) );
            const double r = 0.02 + v * ( R - 0.02 );
            const double x = std::sin( a ) * r * 1.1, y = y0 + std::cos( a ) * r;
            const double z = bow * x * x + 0.03 * v * ruffle( x * 2, y * 2, 0 );
            out.set( x, y, z );
            return { v, 0.0, w };
        }, false );
        {
            std::vector<V3> pts = { V3( 0, -0.02, 0 ), V3( 0, y0 + 0.02, 0 ) };
            std::vector<double> radii = { 0.018, 0.012 };
            TubeOpts o; o.sides = lod == 0 ? 5 : 3;
            o.data = [&]( int, double ) { return std::array<double, 3>{ 0.0, 1.0, w }; };
            tube( b, pts, radii, o );
        }
        return b.build();
    }

    // Sea plume: a short stem forking into long, drooping feathery branches.
    inline Geo createSeaPlume( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int segs = ( lod == 0 ) ? 9 : ( lod == 1 ? 5 : 3 );
        const int n = ( ( lod == 0 ) ? 7 : ( lod == 1 ? 5 : 3 ) ) + (int)std::floor( rng.next() * 3 );
        const V3 stemTop( randRange( rng, -0.02, 0.02 ), randRange( rng, 0.08, 0.14 ), randRange( rng, -0.02, 0.02 ) );
        {
            std::vector<V3> pts = { V3( 0, -0.02, 0 ), stemTop };
            std::vector<double> radii = { 0.012, 0.008 };
            TubeOpts o; o.sides = 4;
            o.data = []( int, double ) { return std::array<double, 3>{ 0.0, 4.0, 0.0 }; };
            tube( b, pts, radii, o );
        }
        const double plane = rng.next() * TAU;
        for ( int i = 0; i < n; i ++ )
        {
            const double a = plane + ( ( (double)i / std::max( 1, n - 1 ) ) - 0.5 ) * randRange( rng, 1.4, 2.2 )
                + randRange( rng, -0.2, 0.2 ) + ( rng.next() < 0.3 ? PI : 0 );
            const double lean = randRange( rng, 0.2, 0.6 );
            const V3 dir = V3( std::cos( a ) * lean, 1, std::sin( a ) * lean ).normalize();
            const double len = randRange( rng, 0.5, 0.95 );
            const double droop = randRange( rng, 0.02, 0.08 );
            const std::vector<V3> pts = path( stemTop, dir, len, segs, [&]( int k, V3& d ) { d.y -= droop * k / segs; } );
            const double width = randRange( rng, 0.05, 0.08 );
            const double bw = rng.next();
            const double roll = rng.next() * PI;
            for ( int r = 0; r < 2; r ++ )
            {
                const int first = b.count();
                for ( int k = 0; k <= segs; k ++ )
                {
                    const double t = (double)k / segs;
                    const V3& p = pts[ (size_t)k ];
                    V3 T = pts[ (size_t)std::min( segs, k + 1 ) ].clone().sub( pts[ (size_t)std::max( 0, k - 1 ) ] ).normalize();
                    V3 side = applyAxisAngle( perpendicular( T ), T, roll + r * PI * 0.5 );
                    const double ww = width * ( r == 0 ? 1 : 0.6 ) * std::sin( std::min( 1.0, t * 6 ) * PI * 0.5 ) * ( 1 - 0.55 * t );
                    V3 nn; nn.crossVectors( T, side ).normalize();
                    for ( double s : { -1.0, 1.0 } )
                    {
                        V3 pp = p.clone().addScaledVector( side, s * ww );
                        b.vertex( pp, nn, t, 1, s, bw );
                    }
                }
                for ( int k = 0; k < segs; k ++ ) b.quad( first + k * 2, first + k * 2 + 1, first + k * 2 + 3, first + k * 2 + 2 );
            }
        }
        return b.build();
    }

    // Ribbon blade from p along dir: tapering, curving over by `lean`, both faces.
    inline void blade( MeshBuilder& b, const V3& p, const V3& dir, const V3& out, double len, double w,
                       double lean, int segs, double d2, double d3, double ao0 = 0.45 )
    {
        const int first = b.count(), fi = (int)b.index.size();
        V3 side; side.crossVectors( dir, out ).normalize();
        std::vector<V3> pts;
        for ( int k = 0; k <= segs; k ++ )
        {
            const double t = (double)k / segs;
            pts.push_back( p.clone().addScaledVector( dir, t * len ).addScaledVector( out, lean * t * t ) );
        }
        for ( int k = 0; k <= segs; k ++ )
        {
            const double t = (double)k / segs;
            V3 T = pts[ (size_t)std::min( segs, k + 1 ) ].clone().sub( pts[ (size_t)std::max( 0, k - 1 ) ] ).normalize();
            V3 nn; nn.crossVectors( side, T ).normalize();
            const double ww = w * ( k == segs ? 0.35 : 1 - 0.25 * t );
            for ( double s : { -1.0, 1.0 } )
            {
                V3 pp = pts[ (size_t)k ].clone().addScaledVector( side, s * ww * 0.5 );
                b.vertex( pp, nn, t, ao0 + ( 1 - ao0 ) * t, s, d3 );
            }
        }
        for ( int k = 0; k < segs; k ++ ) b.quad( first + k * 2, first + k * 2 + 1, first + k * 2 + 3, first + k * 2 + 2 );
        b.backfaces( first, fi );
    }

    // ---------------------------------------------------------------------------
    // Seagrass meadows and macroalgae
    // ---------------------------------------------------------------------------
    // A patch of seagrass meadow over a disc of radius 1 m at scale 1.
    inline Geo createMeadow( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int N = 140;
        struct Shoot { double x, z; bool manatee; int nb; double yaw; double blades[ 4 ][ 4 ]; };
        std::vector<Shoot> shoots;
        for ( int i = 0; i < N; i ++ )
        {
            const double a = rng.next() * TAU, r = std::sqrt( rng.next() ) * 0.97;
            const bool manatee = rng.next() < 0.2;
            const int nb = 2 + (int)std::floor( rng.next() * 3 );
            const double yaw = rng.next() * PI;
            Shoot s; s.x = std::cos( a ) * r; s.z = std::sin( a ) * r; s.manatee = manatee; s.nb = nb; s.yaw = yaw;
            for ( int k = 0; k < 4; k ++ ) for ( int j = 0; j < 4; j ++ ) s.blades[ k ][ j ] = rng.next();
            shoots.push_back( s );
        }
        const int keep = ( lod == 0 ) ? N : ( lod == 1 ? 46 : 16 );
        const int segs = ( lod == 0 ) ? 2 : 1;
        const double widen = ( lod == 0 ) ? 1.0 : ( lod == 1 ? 1.45 : 2.3 );
        const int maxBlades = ( lod == 0 ) ? 4 : ( lod == 1 ? 2 : 1 );
        V3 out, dir, base;
        for ( int i = 0; i < keep; i ++ )
        {
            const Shoot& s = shoots[ (size_t)i ];
            const int nb = std::min( s.nb, maxBlades );
            for ( int k = 0; k < nb; k ++ )
            {
                const double r1 = s.blades[ k ][ 0 ], r2 = s.blades[ k ][ 1 ], r3 = s.blades[ k ][ 2 ], r4 = s.blades[ k ][ 3 ];
                const double len = s.manatee ? 0.22 + r1 * 0.26 : 0.1 + r1 * 0.26;
                const double w = ( s.manatee ? 0.0035 : 0.008 + r2 * 0.005 ) * widen;
                const double spread = k - ( nb - 1 ) / 2.0;
                out.set( std::cos( s.yaw ), 0, std::sin( s.yaw ) );
                dir.copy( UP ).addScaledVector( out, spread * 0.14 + ( r3 - 0.5 ) * 0.1 ).normalize();
                const double spreadOr1 = spread != 0 ? spread : 1;
                const double lean = ( r4 - 0.3 ) * 0.35 * len * jsSign( spreadOr1 );
                base.set( s.x + out.x * 0.003 * spread, -0.01, s.z + out.z * 0.003 * spread );
                blade( b, base, dir, out, len, w, lean, segs, 0, r3 );
            }
        }
        return b.build();
    }

    // M2 Wave9: back-reef dark seagrass mat. A low ragged dark pad (turf / trapped sediment,
    // ~0.06-0.16 m proud of the sand, with a skirt down into the bed so no sand shows underneath)
    // plus a dense canopy of dark blades (0.26-0.72 m). The reference's own T_MEADOW lowest LOD
    // keeps only 16 sparse shoots (createMeadow, lod 2) and its bay rocks are lit tan; at the
    // pier's 15-25 m through the port's water that geometry vanishes. This mat is built to stay a
    // dark blob at that distance: a solid footprint for the refraction scene copy + a canopy that
    // lifts the silhouette off the bed. Local frame: x/z horizontal, y up.
    inline Geo createReefMeadow( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const double R = 0.62 + rng.next() * 0.38;
        const int NP = ( lod == 0 ) ? 16 : 11;
        std::vector<double> pr( (size_t)NP );
        for ( int i = 0; i < NP; i ++ ) pr[ (size_t)i ] = R * ( 0.70 + 0.40 * rng.next() );
        const double padY = 0.10 + rng.next() * 0.07;
        // ragged pad: centre -> mid ring -> rim -> buried skirt
        const int c0 = b.vertex( V3( 0, padY, 0 ), UP, 0.0, 0.92, 0.0, 0.0 );
        const int m0 = b.count();
        for ( int i = 0; i < NP; i ++ )
        {
            const double a = i * TAU / NP, rr = pr[ (size_t)i ] * 0.55;
            b.vertex( V3( std::cos( a ) * rr, padY * 0.72 + 0.015 * rng.next(), std::sin( a ) * rr ),
                      UP, 0.0, 0.9, 0.2, 0.0 );
        }
        const int r0 = b.count();
        for ( int i = 0; i < NP; i ++ )
        {
            const double a = i * TAU / NP, rr = pr[ (size_t)i ];
            V3 n; n.set( std::cos( a ) * 0.35, 1.0, std::sin( a ) * 0.35 ).normalize();
            b.vertex( V3( std::cos( a ) * rr, 0.02 + 0.012 * rng.next(), std::sin( a ) * rr ),
                      n, 0.0, 0.82, 0.4, 0.0 );
        }
        const int s0 = b.count();
        for ( int i = 0; i < NP; i ++ )
        {
            const double a = i * TAU / NP, rr = pr[ (size_t)i ] * 0.97;
            V3 n; n.set( std::cos( a ) * 0.7, 0.5, std::sin( a ) * 0.7 ).normalize();
            b.vertex( V3( std::cos( a ) * rr, -0.24, std::sin( a ) * rr ), n, 0.0, 0.6, 0.6, 0.0 );
        }
        for ( int i = 0; i < NP; i ++ )
        {
            const int j = ( i + 1 ) % NP;
            b.tri( c0, m0 + i, m0 + j );
            b.quad( m0 + i, r0 + i, r0 + j, m0 + j );
            b.quad( r0 + i, s0 + i, s0 + j, r0 + j );
        }
        // dense dark canopy: blade clumps leaning with the surge; manatee-style long blades mixed in
        const int NB = ( lod == 0 ) ? 78 : 46;
        for ( int i = 0; i < NB; i ++ )
        {
            const double a = rng.next() * TAU, rr = std::sqrt( rng.next() ) * R * 0.96;
            const bool tall = rng.next() < 0.20;
            const double len = tall ? 0.42 + rng.next() * 0.26 : 0.22 + rng.next() * 0.22;
            const double w = 0.010 + rng.next() * 0.008;
            V3 out, dir, base;
            out.set( std::cos( a ) * 0.55 + 0.35, 0, std::sin( a ) * 0.55 + 0.25 ).normalize();
            dir.copy( UP ).addScaledVector( out, ( rng.next() - 0.35 ) * 0.30 ).normalize();
            base.set( std::cos( a ) * rr, 0.03 + rng.next() * 0.05, std::sin( a ) * rr );
            blade( b, base, dir, out, len, w, ( rng.next() - 0.4 ) * 0.30 * len, 1, 0.0, rng.next() );
        }
        return b.build();
    }

    // Halimeda: chains of flat, kidney-shaped segments forking upward from a holdfast.
    inline Geo createHalimeda( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int plants = 3 + (int)std::floor( rng.next() * 3 );
        const int budget = ( lod == 0 ) ? 28 : ( lod == 1 ? 11 : 4 );
        const double grow = ( lod == 0 ) ? 1.0 : ( lod == 1 ? 1.4 : 2.2 );
        const int sides = lod == 0 ? 7 : 5;
        const double H = 0.25;
        for ( int p = 0; p < plants; p ++ )
        {
            const double a = rng.next() * TAU, r = std::sqrt( rng.next() ) * 0.13;
            const double w0 = rng.next();
            struct Spec { V3 p, dir; int n; };
            std::vector<Spec> roots = { { V3( std::cos( a ) * r, 0, std::sin( a ) * r ),
                V3( randRange( rng, -0.3, 0.3 ), 1, randRange( rng, -0.3, 0.3 ) ).normalize(), 0 } };
            branch( roots, budget, [&]( const Spec& s, std::vector<Spec>& queue )
            {
                const double size = randRange( rng, 0.011, 0.016 ) * grow * ( 1 - 0.25 * s.p.y / H );
                const V3 c = s.p.clone().addScaledVector( s.dir, size );
                const V3 face = V3( std::cos( w0 * 20 + s.n ), 0.25, std::sin( w0 * 20 + s.n ) ).normalize();
                V3 u, v;
                u.crossVectors( face, s.dir ).normalize();
                v.crossVectors( u, face ).normalize();
                const int first = b.count(), fi = (int)b.index.size();
                const double t = clampD( c.y / H, 0, 1 );
                const double w = rng.next();
                const int mid = b.vertex( c, face, t, 1, 0, w );
                for ( int k = 0; k < sides; k ++ )
                {
                    const double ang = (double)k / sides * TAU;
                    const double kidney = 1 - 0.25 * std::max( 0.0, std::cos( ang ) );
                    V3 pp = c.clone().addScaledVector( u, std::sin( ang ) * size * 1.15 ).addScaledVector( v, std::cos( ang ) * size * kidney );
                    b.vertex( pp, face, t, 0.9, 0, w );
                }
                for ( int k = 0; k < sides; k ++ ) b.tri( mid, first + 1 + k, first + 1 + ( k + 1 ) % sides );
                b.backfaces( first, fi );
                if ( c.y > H || s.n > 9 ) return;
                const int forks = ( s.n > 1 && rng.next() < 0.35 ) ? 2 : 1;
                for ( int f = 0; f < forks; f ++ )
                {
                    V3 d = s.dir.clone().add( V3( randRange( rng, -0.35, 0.35 ), 0.15, randRange( rng, -0.35, 0.35 ) ) ).normalize();
                    queue.push_back( { c.clone().addScaledVector( s.dir, size * 0.35 ), d, s.n + 1 } );
                }
            } );
        }
        return b.build();
    }

    // Shaving-brush alga: a pale stalk topped by a dense tuft of calcified filaments.
    inline Geo createPenicillus( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int n = 2 + (int)std::floor( rng.next() * 4 );
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, r = i == 0 ? 0.0 : randRange( rng, 0.03, 0.1 );
            const double x = std::cos( a ) * r, z = std::sin( a ) * r;
            const double h = randRange( rng, 0.05, 0.1 );
            const V3 lean = V3( randRange( rng, -0.15, 0.15 ), 1, randRange( rng, -0.15, 0.15 ) ).normalize();
            const V3 top = V3( x, -0.01, z ).addScaledVector( lean, h );
            const double w = rng.next();
            {
                std::vector<V3> pts = { V3( x, -0.01, z ), top };
                std::vector<double> radii = { 0.004, 0.0035 };
                TubeOpts o; o.sides = lod == 0 ? 4 : 3;
                o.data = [&]( int, double ) { return std::array<double, 3>{ 0.5, 0.0, w }; };
                tube( b, pts, radii, o );
            }
            const int first = b.count(), fi = (int)b.index.size();
            const double rr = randRange( rng, 0.014, 0.022 ) * ( lod == 2 ? 1.2 : 1 );
            blob( b, lod == 0 ? 1 : 0, [&]( const V3& d, V3& out ) -> std::array<double, 3>
            {
                out.set( top.x + d.x * rr, top.y + rr * 0.9 + d.y * rr * 1.25, top.z + d.z * rr );
                return { 1.0, 1.0, w };
            } );
            smoothNormals( b, first, fi );
        }
        return b.build();
    }

    // Sargassum: wiry branching axes with serrated lance-shaped leaves and gas bladders.
    inline Geo createSargassum( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int axes = 2 + (int)std::floor( rng.next() * 3 );
        const double H = 0.45;
        const int segs = ( lod == 0 ) ? 7 : ( lod == 1 ? 4 : 2 );
        const double leafKeep = ( lod == 0 ) ? 1.0 : ( lod == 1 ? 0.4 : 0.15 );
        const double widen = ( lod == 0 ) ? 1.0 : ( lod == 1 ? 1.5 : 2.2 );
        for ( int i = 0; i < axes; i ++ )
        {
            const double a = rng.next() * TAU, lean = randRange( rng, 0.1, 0.4 );
            const V3 dir( std::cos( a ) * lean, 1, std::sin( a ) * lean );
            const double len = randRange( rng, 0.3, 0.5 );
            const double wig = randRange( rng, 0.1, 0.25 );
            const V3 p0( randRange( rng, -0.02, 0.02 ), -0.01, randRange( rng, -0.02, 0.02 ) );
            const std::vector<V3> pts = path( p0, dir, len, segs, [&]( int, V3& d )
            {
                d.x += ( rng.next() - 0.5 ) * wig;
                d.z += ( rng.next() - 0.5 ) * wig;
            } );
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t k = 0; k < pts.size(); k ++ ) radii[ k ] = 0.0028 * widen * ( 1 - 0.3 * (double)k / segs );
            {
                TubeOpts o; o.sides = 3; o.cap = false;
                o.data = [&]( int k, double ) { return std::array<double, 3>{ clampD( pts[ (size_t)k ].y / H, 0, 1 ), 0.0, w }; };
                tube( b, pts, radii, o );
            }
            const int nl = 14;
            for ( int k = 0; k < nl; k ++ )
            {
                const double t = 0.15 + 0.85 * ( k + rng.next() ) / nl;
                const double f = t * segs;
                const int i0 = std::min( segs - 1, (int)std::floor( f ) );
                const V3 p = pts[ (size_t)i0 ].clone().lerp( pts[ (size_t)i0 + 1 ], f - i0 );
                const double ya = rng.next() * TAU, el = randRange( rng, 0.3, 1.1 );
                const double ll = randRange( rng, 0.025, 0.045 ), lw = randRange( rng, 0.005, 0.009 );
                const bool bladder = rng.next() < 0.35;
                const bool keep = rng.next() < leafKeep;
                if ( ! keep ) continue;
                const V3 ld( std::cos( ya ) * std::cos( el ), std::sin( el ), std::sin( ya ) * std::cos( el ) );
                V3 face; face.crossVectors( ld, UP ).normalize();
                if ( face.lengthSq() < 0.1 ) face.set( 1, 0, 0 );
                const double tt = clampD( p.y / H, 0, 1 );
                const double d3 = rng.next();
                blade( b, p, ld, face, ll, lw * widen, ll * 0.3, 1, 1, d3, 0.7 );
                for ( int v = b.count() - 8; v < b.count(); v ++ )
                {
                    b.data[ (size_t)v * 4 ] = tt;
                    b.data[ (size_t)v * 4 + 2 ] = 1;
                }
                if ( bladder && lod == 0 )
                {
                    const int first = b.count(), fi = (int)b.index.size();
                    const V3 c = p.clone().addScaledVector( ld, -0.004 ).addScaledVector( face, 0.006 );
                    blob( b, 0, [&]( const V3& d, V3& o ) -> std::array<double, 3>
                    {
                        o.copy( c ).addScaledVector( d, 0.0035 );
                        return { tt, 2.0, w };
                    } );
                    smoothNormals( b, first, fi );
                }
            }
        }
        return b.build();
    }

    // Lettuce coral: a dense clump of thin, upright, twisting blades.
    inline Geo createLettuce( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int n = ( lod == 0 ) ? 16 : ( lod == 1 ? 10 : 6 );
        const int nu = ( lod == 0 ) ? 6 : ( lod == 1 ? 3 : 2 );
        const int nv = ( lod == 0 ) ? 3 : 1;
        for ( int k = 0; k < n; k ++ )
        {
            const double a = rng.next() * TAU, rr = std::sqrt( rng.next() ) * 0.2;
            const double cx = std::cos( a ) * rr, cz = std::sin( a ) * rr;
            const double yaw = rng.next() * PI;
            const double w = randRange( rng, 0.08, 0.16 ), h = randRange( rng, 0.1, 0.24 ) * ( 1 - rr * 1.5 ), th = 0.005;
            const WaveNoise lobe = makeWaveNoise( rng, 3, 12, 28 );
            const double twist = randRange( rng, -0.9, 0.9 );
            const double r = rng.next();
            const auto at = [&]( double u, double v, double s, V3& out ) -> std::array<double, 3>
            {
                const double x = ( u - 0.5 ) * w;
                const double e = std::abs( u - 0.5 ) * 2;
                const double top = h * ( 0.8 + 0.2 * lobe( x, 0, 0 ) ) * ( 0.45 + 0.55 * std::sqrt( std::max( 0.0, 1 - std::pow( e, 2.5 ) ) ) );
                const double y = v * top;
                const double yw = yaw + twist * v;
                const double zz = s * th * ( 1 - 0.5 * v ) + 0.04 * e * e * v + 0.01 * lobe( x * 4, y * 4, 0 );
                const double ca = std::cos( yw ), sa = std::sin( yw );
                out.set( cx + x * ca - zz * sa, y - 0.01, cz + x * sa + zz * ca );
                return { v, v > 0.8 ? 1.0 : 0.0, r };
            };
            const int first = b.count(), fi = (int)b.index.size();
            sheet( b, nu, nv, [&]( double u, double v, V3& out ) { return at( u, v, 1, out ); }, false );
            sheet( b, nu, nv, [&]( double u, double v, V3& out ) { return at( 1 - u, v, -1, out ); }, false );
            smoothNormals( b, first, fi );
        }
        return b.build( false, 0.06, 0.8, true );
    }

    // Wall plates: broad, thin shelves spreading from a small attachment, in tiers.
    inline Geo createWallPlates( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int nr = ( lod == 0 ) ? 5 : ( lod == 1 ? 3 : 1 );
        const int na = ( lod == 0 ) ? 16 : ( lod == 1 ? 9 : 6 );
        const int n = 1 + ( rng.next() < 0.55 ? 1 : 0 );
        for ( int k = 0; k < n; k ++ )
        {
            const double R = randRange( rng, 0.4, 0.62 ) * ( 1 - k * 0.3 );
            const double y0 = 0.1 + k * randRange( rng, 0.14, 0.22 );
            const double az = rng.next() * TAU, span = randRange( rng, 2.6, 3.8 );
            const double tilt = randRange( rng, 0.0, 0.12 );
            const WaveNoise wave = makeWaveNoise( rng, 4, 2, 5 );
            const double r0 = rng.next();
            const auto at = [&]( double u, double v, double sgn, V3& out ) -> std::array<double, 3>
            {
                const double a = az + ( u - 0.5 ) * span;
                const double edge = 1 - 0.3 * std::pow( std::abs( u - 0.5 ) * 2, 2 );
                const double r = 0.03 + v * R * edge * ( 1 + 0.1 * wave( std::cos( a ), 0, std::sin( a ) ) );
                const double y = y0 + v * R * tilt - 0.08 * v * v * v * R + 0.03 * v * v * wave( std::cos( a ) * 3, 2, std::sin( a ) * 3 )
                    + sgn * 0.005 * ( 1 - v * 0.6 );
                out.set( std::cos( a ) * r, y, std::sin( a ) * r );
                return { v, sgn > 0 ? 1.0 : 0.0, r0 };
            };
            const int first = b.count(), fi = (int)b.index.size();
            sheet( b, na, nr, [&]( double u, double v, V3& out ) { return at( u, v, 1, out ); }, false );
            sheet( b, na, nr, [&]( double u, double v, V3& out ) { return at( 1 - u, v, -1, out ); }, false );
            std::vector<int> rim;
            for ( int i = 0; i <= na; i ++ )
            {
                V3 pa, pb;
                at( (double)i / na, 1, 1, pa );
                at( (double)i / na, 1, -1, pb );
                rim.push_back( b.vertex( pa, UP, 1, 1, 1, r0 ) );
                rim.push_back( b.vertex( pb, UP, 1, 1, 1, r0 ) );
            }
            for ( int i = 0; i < na; i ++ ) b.quad( rim[ (size_t)i * 2 ], rim[ (size_t)i * 2 + 2 ], rim[ (size_t)i * 2 + 3 ], rim[ (size_t)i * 2 + 1 ] );
            smoothNormals( b, first, fi );
        }
        {
            const int first = b.count(), fi = (int)b.index.size();
            std::vector<LathePoint> col = { { 0.13, -0.03, 0, 0, 0 }, { 0.1, 0.06, 0.1, 0, 0 },
                { 0.07, 0.14 + ( n - 1 ) * 0.16, 0.2, 0, 0 }, { 0.002, 0.16 + ( n - 1 ) * 0.16, 0.2, 0, 0 } };
            lathe( b, col, lod == 0 ? 9 : 6 );
            smoothNormals( b, first, fi );
        }
        return b.build( false, 0.12, 1.0, true );
    }

    // Wire coral: a single long, thin, unbranched whip coiling at its end.
    inline Geo createWireCoral( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 4 : 3;
        const int rings = ( lod == 0 ) ? 24 : ( lod == 1 ? 12 : 6 );
        const int n = rng.next() < 0.3 ? 2 : 1;
        for ( int i = 0; i < n; i ++ )
        {
            const double a = rng.next() * TAU, lean = randRange( rng, 0.3, 0.8 );
            const V3 dir( std::cos( a ) * lean, 1, std::sin( a ) * lean );
            const double len = randRange( rng, 1.1, 1.8 );
            const double coil = randRange( rng, 0.25, 0.45 ) * ( rng.next() < 0.5 ? 1 : -1 );
            const std::vector<V3> pts = path( V3( 0, -0.01, 0 ), dir, len, rings, [&]( int k, V3& d )
            {
                const double t = (double)k / rings;
                d.y += 0.02;
                if ( t > 0.45 ) { V3 r = applyAxisAngle( d, UP, coil * ( t - 0.45 ) * 2 ); d.copy( r ); }
            } );
            const double r = 0.0045 * ( lod == 2 ? 1.8 : 1 );
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t k = 0; k < pts.size(); k ++ ) radii[ k ] = r * ( 1 - 0.5 * (double)k / rings );
            TubeOpts o; o.sides = sides; o.cap = true;
            o.data = [&]( int, double t ) { return std::array<double, 3>{ t, 0.0, w }; };
            tube( b, pts, radii, o );
        }
        return b.build();
    }

    // Black coral: a bushy tree of fine branches on the deep wall.
    inline Geo createBlackCoral( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int sides = ( lod == 0 ) ? 4 : 3;
        const double H = 0.8;
        struct Spec { V3 p, dir; double r, len; int depth; };
        std::vector<Spec> roots = { { V3( 0, -0.02, 0 ), V3( randRange( rng, -0.1, 0.1 ), 1, randRange( rng, -0.1, 0.1 ) ), 0.014, randRange( rng, 0.12, 0.18 ), 0 } };
        branch( roots, ( lod == 0 ) ? 80 : ( lod == 1 ? 34 : 12 ), [&]( const Spec& s, std::vector<Spec>& queue )
        {
            const std::vector<V3> pts = path( s.p, s.dir, s.len, 2, [&]( int, V3& d )
            {
                d.y += 0.05;
                d.x += ( rng.next() - 0.5 ) * 0.25;
                d.z += ( rng.next() - 0.5 ) * 0.25;
            } );
            const bool last = s.depth >= 6 || pts[ 2 ].y > H;
            const double rEnd = s.r * 0.78;
            const double w = rng.next();
            std::vector<double> radii( pts.size() );
            for ( size_t i = 0; i < pts.size(); i ++ )
                radii[ i ] = std::max( 0.0025, s.r + ( rEnd - s.r ) * (double)i / 2 ) * ( lod == 2 ? 1.6 : 1 );
            TubeOpts o; o.sides = sides; o.cap = last;
            o.data = [&]( int i, double ) { return std::array<double, 3>{ clampD( pts[ (size_t)i ].y / H, 0, 1 ), 0.0, w }; };
            tube( b, pts, radii, o );
            if ( last ) return;
            const V3 end = pts[ 2 ];
            const V3 dir = end.clone().sub( pts[ 1 ] ).normalize();
            const int k = s.depth < 2 ? 2 : ( 2 + ( rng.next() < 0.4 ? 1 : 0 ) );
            for ( int j = 0; j < k; j ++ )
            {
                V3 d = dir.clone().add( randomUnitVector( rng ).multiplyScalar( 0.75 ) ).addScaledVector( UP, 0.35 ).normalize();
                queue.push_back( { end.clone(), d, rEnd, s.len * randRange( rng, 0.7, 0.95 ), s.depth + 1 } );
            }
        } );
        return b.build( false, 0.08, 0.8, true );
    }

    // Elephant ear sponge: a thick, upright, lobed plate from a narrow base, bowed into a cup.
    inline Geo createEarSponge( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const int nu = ( lod == 0 ) ? 12 : ( lod == 1 ? 7 : 4 );
        const int nv = ( lod == 0 ) ? 7 : ( lod == 1 ? 4 : 2 );
        const double W = randRange( rng, 0.65, 0.9 ), H = randRange( rng, 0.55, 0.75 ), th = randRange( rng, 0.025, 0.04 );
        const WaveNoise lobe = makeWaveNoise( rng, 4, 3, 8 );
        const WaveNoise ruffle = makeWaveNoise( rng, 4, 4, 9 );
        const double bow = randRange( rng, 0.3, 0.8 );
        const double r = rng.next();
        const auto at = [&]( double u, double v, double s, V3& out ) -> std::array<double, 3>
        {
            const double x0 = ( u - 0.5 ) * 2;
            const double width = W * 0.5 * ( 0.18 + 0.82 * std::sin( std::min( 1.0, v * 1.4 ) * PI * 0.5 ) );
            const double x = x0 * width;
            const double e = std::abs( x0 );
            const double top = H * ( 0.8 + 0.2 * lobe( x, 0, 0 ) ) * ( 0.55 + 0.45 * std::sqrt( std::max( 0.0, 1 - e * e ) ) );
            const double y = v * top;
            const double z = bow * x * x + 0.05 * ruffle( x * 2, y * 2, 0 ) * v + s * th * 0.5 * ( 1 - 0.4 * v );
            out.set( x, y - 0.02, z );
            return { v, 0.0, r };
        };
        const int first = b.count(), fi = (int)b.index.size();
        sheet( b, nu, nv, [&]( double u, double v, V3& out ) { return at( u, v, 1, out ); }, false );
        sheet( b, nu, nv, [&]( double u, double v, V3& out ) { return at( 1 - u, v, -1, out ); }, false );
        {
            std::vector<int> rim;
            for ( int i = 0; i <= nu; i ++ )
            {
                V3 pa, pb;
                at( (double)i / nu, 1, 1, pa );
                at( (double)i / nu, 1, -1, pb );
                rim.push_back( b.vertex( pa, UP, 1, 1, 0, r ) );
                rim.push_back( b.vertex( pb, UP, 1, 1, 0, r ) );
            }
            for ( int i = 0; i < nu; i ++ ) b.quad( rim[ (size_t)i * 2 ], rim[ (size_t)i * 2 + 2 ], rim[ (size_t)i * 2 + 3 ], rim[ (size_t)i * 2 + 1 ] );
        }
        for ( double u : { 0.0, 1.0 } )
        {
            std::vector<int> col;
            for ( int j = 0; j <= nv; j ++ )
            {
                V3 pa, pb;
                at( u, (double)j / nv, 1, pa );
                at( u, (double)j / nv, -1, pb );
                col.push_back( b.vertex( pa, UP, (double)j / nv, 1, 0, r ) );
                col.push_back( b.vertex( pb, UP, (double)j / nv, 1, 0, r ) );
            }
            for ( int j = 0; j < nv; j ++ )
            {
                if ( u == 0 ) b.quad( col[ (size_t)j * 2 ], col[ (size_t)j * 2 + 1 ], col[ (size_t)j * 2 + 3 ], col[ (size_t)j * 2 + 2 ] );
                else b.quad( col[ (size_t)j * 2 ], col[ (size_t)j * 2 + 2 ], col[ (size_t)j * 2 + 3 ], col[ (size_t)j * 2 + 1 ] );
            }
        }
        smoothNormals( b, first, fi );
        return b.build( false, 0.15, 1.0, true );
    }

    // Cushion sea star: a thick five-armed star, 0.12 m in radius.
    inline Geo createStarfish( Mulberry32& rng, int )
    {
        MeshBuilder b;
        const double w = rng.next();
        const int ct = b.vertex( V3( 0, 0.03, 0 ), UP, 0, 1, 0, w );
        std::vector<int> tips;
        for ( int i = 0; i < 10; i ++ )
        {
            const double a = (double)i / 10 * TAU + rng.next() * 0.08;
            const double r = ( i % 2 ) ? 0.045 : 0.12 * randRange( rng, 0.9, 1.05 );
            const double y = ( i % 2 ) ? 0.022 : 0.008;
            tips.push_back( b.vertex( V3( std::cos( a ) * r, y, std::sin( a ) * r ), UP, 1, 1, 0, w ) );
        }
        const int cb = b.vertex( V3( 0, 0.002, 0 ), V3( 0, -1, 0 ), 0, 1, 0, w );
        for ( int i = 0; i < 10; i ++ )
        {
            b.tri( ct, tips[ (size_t)( ( i + 1 ) % 10 ) ], tips[ (size_t)i ] );
            b.tri( cb, tips[ (size_t)i ], tips[ (size_t)( ( i + 1 ) % 10 ) ] );
        }
        smoothNormals( b );
        return b.build();
    }

    // Sea cucumber: a warty sausage lying on the sand, 0.26 m long.
    inline Geo createCucumber( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        const WaveNoise nz = makeWaveNoise( rng, 3, 3, 6 );
        const double bend = randRange( rng, -0.3, 0.3 );
        blob( b, lod == 0 ? 2 : 1, [&]( const V3& d, V3& out ) -> std::array<double, 3>
        {
            const double k = 1 + 0.12 * nz( d.x, d.y, d.z );
            out.set( d.x * 0.13, 0.028 + d.y * 0.026 * k, d.z * 0.034 * k + bend * d.x * d.x * 0.1 );
            return { 0.0, 0.0, rng.next() * 0.2 };
        } );
        smoothNormals( b );
        return b.build();
    }

    // Queen conch: a pale, knobbed spire with a flared lip, 0.2 m long.
    inline Geo createConch( Mulberry32& rng, int lod )
    {
        MeshBuilder b;
        blob( b, lod == 0 ? 2 : 1, []( const V3& d, V3& out ) -> std::array<double, 3>
        {
            const double along = d.x;
            const double spire = std::max( 0.0, -along );
            const double r = 0.05 * ( 1 - 0.75 * spire * spire ) * ( 1 + 0.12 * std::sin( std::atan2( d.z, d.y ) * 7 ) * spire );
            const double lip = std::max( 0.0, d.z ) * std::max( 0.0, 1 - std::abs( along + 0.1 ) ) * 0.035;
            out.set( along * 0.1, 0.04 + d.y * r * 0.9, d.z * ( r + lip ) );
            return { 0.0, 1.0, 0.0 };
        } );
        smoothNormals( b );
        return b.build();
    }
    struct TypeDef
    {
        const char* name; int model; int surface;
        double scale0, scale1, sy0, sy1, sxz0, sxz1;
        double lod[4]; int lodN;
        bool solid, fan, emerge, farDraw;
        bool hasFlex; double flex;
        bool hasWarm; double warm;
        double warp, align, sink, flat;
        std::vector<int> c1, c2;
    };
    struct ModelDef
    {
        const char* name; std::function<Geo( Mulberry32&, int )> gen; int variants, lods; bool soft, shadow;
    };
    struct LayerRow { int type; double w[5]; };
    struct LayerDef { const char* mode; int occ; double spacing, allow; int count; LayerRow rows[24]; };
    enum TypeId { T_SLAB = 0, T_ROCK = 1, T_BOULDER = 2, T_LOBES = 3, T_BRAIN = 4, T_BRAIN_WIDE = 5, T_STARLET = 6, T_KNOBBY = 7, T_PILLAR = 8, T_ELKHORN = 9, T_STAGHORN = 10, T_FINGER = 11, T_FIRE = 12, T_PLATE = 13, T_ROD = 14, T_WHIP = 15, T_BARREL = 16, T_TUBE = 17, T_VASE = 18, T_ROPE = 19, T_URCHIN = 20, T_ANEMONE = 21, T_RUBBLE = 22, T_GRASS = 23, T_FAN = 24, T_PLUME = 25, T_LETTUCE = 26, T_WALL_PLATE = 27, T_WIRE = 28, T_BLACK_CORAL = 29, T_EAR = 30, T_BARREL_DEEP = 31, T_FAN_DEEP = 32, T_MEADOW = 33, T_HALIMEDA = 34, T_PENICILLUS = 35, T_BAY_ROCK = 36, T_BAY_SLAB = 37, T_BAY_BOULDER = 38, T_SHORE_ROCK = 39, T_STARFISH = 40, T_CUCUMBER = 41, T_CONCH = 42, T_SARGASSUM = 43, T_REEFMEADOW = 44, T_PATCHHEAD = 45, TYPE_COUNT };
    enum ModelId { M_ROCK = 0, M_SLAB = 1, M_BOULDER = 2, M_KNOBBY = 3, M_DOME = 4, M_LOBES = 5, M_PILLARS = 6, M_ELKHORN = 7, M_STAGHORN = 8, M_FINGERS = 9, M_BLADES = 10, M_PLATES = 11, M_ROD = 12, M_WHIP = 13, M_BARREL = 14, M_TUBES = 15, M_VASE = 16, M_ROPE = 17, M_URCHIN = 18, M_ANEMONE = 19, M_RUBBLE = 20, M_GRASS = 21, M_FAN = 22, M_PLUME = 23, M_LETTUCE = 24, M_WALLPLATES = 25, M_WIRE = 26, M_BLACKCORAL = 27, M_EAR = 28, M_MEADOW = 29, M_HALIMEDA = 30, M_PENICILLUS = 31, M_SARGASSUM = 32, M_STARFISH = 33, M_CUCUMBER = 34, M_CONCH = 35, M_REEFMEADOW = 36, MODEL_COUNT };
    inline const std::vector<TypeDef>& typeTable()
    {
        static const std::vector<TypeDef> T = {
        { "slab", M_SLAB, 0, 2.2, 4.8, 0.6, 1.1, 0.75, 1.3, 1.5, 4.0, 10.0, 200.0, 4, true, false, false, false, false, 0.0, false, 0.5, 0.04, 0.6, 0.12, 0.4, {0x8e7c6a,0x867262,0x968270,0x7e6c60,0x8c786a}, {0xb07a92,0xba88a0,0xa4708a,0xc496a8,0xa87088} },
        { "rock", M_ROCK, 0, 1.0, 3.6, 0.6, 1.1, 0.8, 1.25, 3.0, 10.0, 200.0, 200.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.05, 0.3, 0.14, 0.45, {0x8c7a68,0x827060,0x947e6c,0x7a6a5c,0x887464}, {0xb07a92,0xbc8aa2,0xa06c86,0xc898ac,0xa47c92} },
        { "boulder", M_BOULDER, 1, 0.8, 2.6, 0.6, 1.1, 0.85, 1.2, 3.0, 10.0, 200.0, 200.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.1, 0.6, 0.05, 0.5, {0xae8e56,0xa4885a,0x98885a,0xb49660,0x9e8250,0x8e8456}, {0x8c9068,0x84886a,0xb4a078} },
        { "lobes", M_LOBES, 1, 0.8, 1.8, 0.8, 1.3, 0.85, 1.2, 3.5, 12.0, 200.0, 200.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.06, 0.4, 0.03, 0.6, {0xb09460,0xb89c68,0xa48a5c,0xac8e58}, {0x8e9068,0xc0ac86} },
        { "brain", M_DOME, 2, 0.35, 1.3, 0.75, 1.15, 0.85, 1.2, 6.0, 20.0, 110.0, 110.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.12, 0.7, 0.04, 0.55, {0xb89c60,0xac9258,0xc0a468,0xa0925c,0xb49660}, {0x6e6e4c,0x7a6a4c,0x646a52} },
        { "brainWide", M_DOME, 3, 0.8, 2.0, 0.6, 1.0, 0.85, 1.2, 5.0, 18.0, 160.0, 160.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.1, 0.6, 0.05, 0.5, {0x9a7650,0xa8845a,0x8c6c4e,0x9c7c56}, {0x7a8468,0x8e8c70,0xa89a74} },
        { "starlet", M_DOME, 4, 0.25, 0.8, 0.7, 1.1, 0.85, 1.2, 6.0, 20.0, 80.0, 80.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.1, 0.7, 0.05, 0.5, {0xa87858,0xb08262,0x9a7058,0xa47a5c}, {0x86624a} },
        { "knobby", M_KNOBBY, 4, 0.25, 0.85, 0.6, 1.1, 0.8, 1.25, 6.0, 20.0, 80.0, 80.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.08, 0.7, 0.05, 0.5, {0x9c8244,0x947a40,0x8c8046,0xa2884c,0x907a42}, {0x7e7640} },
        { "pillar", M_PILLARS, 9, 0.8, 1.4, 0.8, 1.2, 0.9, 1.1, 5.0, 18.0, 200.0, 200.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.0, 0.1, 0.02, 0.0, {0xb09470,0xb89c78,0xa48a68}, {0xd8c8a8} },
        { "elkhorn", M_ELKHORN, 5, 1.0, 2.4, 0.7, 1.0, 0.85, 1.2, 5.0, 18.0, 200.0, 200.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.0, 0.2, 0.03, 0.0, {0xb48440,0xac7c3a,0xa07438,0xbc8e4c,0xa87a40}, {0xd8c8a0,0xe0d2ac} },
        { "staghorn", M_STAGHORN, 5, 0.8, 1.5, 0.8, 1.2, 0.85, 1.2, 5.0, 18.0, 120.0, 120.0, 3, false, false, false, false, false, 0.0, false, 0.5, 0.0, 0.15, 0.03, 0.0, {0xb89462,0xac8a5a,0xc09c6a,0xa4885e,0xb09468}, {0xf0e8d8,0xe4dcc8} },
        { "finger", M_FINGERS, 6, 0.9, 1.9, 0.8, 1.3, 0.85, 1.2, 6.0, 20.0, 70.0, 70.0, 3, false, false, false, false, false, 0.0, false, 0.5, 0.0, 0.5, 0.02, 0.0, {0xb09a80,0xb8a084,0xa4928a,0xb0a07c}, {0xd8ccb8,0xd0c4c8} },
        { "fire", M_BLADES, 7, 0.7, 1.5, 0.8, 1.2, 0.85, 1.2, 6.0, 20.0, 70.0, 70.0, 3, false, false, false, false, false, 0.0, false, 0.5, 0.0, 0.4, 0.02, 0.0, {0xd0a858,0xc49e50,0xd4b064,0xc09a52}, {0xf4ecd4} },
        { "plate", M_PLATES, 8, 0.8, 1.8, 0.8, 1.2, 0.85, 1.2, 5.0, 18.0, 120.0, 120.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.05, 0.5, 0.02, 0.0, {0x9a7c58,0x8c7050,0xa4845e,0x927a54}, {0xd0c0a4} },
        { "rod", M_ROD, 10, 0.65, 1.6, 0.8, 1.2, 0.8, 1.2, 4.0, 16.0, 60.0, 60.0, 3, false, false, false, false, true, 0.25, false, 0.5, 0.0, 0.15, 0.01, 0.0, {0x9a7a66,0xa88a60,0x8c6c70,0xb08c62,0x947c60,0x9a7486,0xac9868,0x8a5a8c,0x7a4c7e,0xc0a062}, {0xc0b0a0,0xc8b894,0xb898c0} },
        { "whip", M_WHIP, 10, 0.6, 1.3, 0.8, 1.2, 0.8, 1.2, 5.0, 18.0, 90.0, 90.0, 3, false, false, false, false, true, 0.5, false, 0.5, 0.0, 0.1, 0.01, 0.0, {0x9a7248,0x86583e,0xa47e4a,0x7a4a58}, {0xa88c60} },
        { "barrel", M_BARREL, 11, 0.7, 1.5, 0.8, 1.2, 0.9, 1.1, 5.0, 18.0, 200.0, 200.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.06, 0.2, 0.04, 0.0, {0x8c5040,0x9a6050,0x7c5448,0x8a6258}, {0x60342a} },
        { "tube", M_TUBES, 11, 0.8, 1.6, 0.8, 1.3, 0.9, 1.1, 6.0, 20.0, 70.0, 70.0, 3, false, false, false, false, false, 0.0, false, 0.5, 0.0, 0.2, 0.02, 0.0, {0xd0b040,0x9a6040,0xd07030,0xa49656,0xc8a040,0xb08a50,0x8a5aa0}, {0x5a4020} },
        { "vase", M_VASE, 11, 0.8, 1.5, 0.8, 1.2, 0.9, 1.1, 6.0, 20.0, 70.0, 70.0, 3, false, false, false, false, false, 0.0, true, 0.0, 0.0, 0.2, 0.02, 0.0, {0xa092cc,0x9282c0,0xaa90b8}, {0x6a5a98} },
        { "rope", M_ROPE, 11, 0.8, 1.5, 0.9, 1.1, 0.9, 1.1, 6.0, 20.0, 60.0, 60.0, 3, false, false, false, false, false, 0.0, true, 0.0, 0.0, 0.5, 0.0, 0.0, {0x86407a,0x984040,0x742e66}, {0x5a2a50} },
        { "urchin", M_URCHIN, 12, 0.8, 1.2, 0.9, 1.1, 0.9, 1.1, 8.0, 30.0, 60.0, 60.0, 3, false, false, false, false, false, 0.0, true, 0.0, 0.0, 0.6, 0.0, 0.0, {0x141014,0x181418,0x100c10}, {0x2a1a2a} },
        { "anemone", M_ANEMONE, 13, 0.9, 1.5, 0.9, 1.1, 0.9, 1.1, 8.0, 30.0, 50.0, 50.0, 3, false, false, false, false, true, 0.35, false, 0.5, 0.0, 0.7, 0.0, 0.0, {0xdccca8,0xd0c0a0,0xd8c8c0}, {0xc870a4,0xa864b8,0xd890a8} },
        { "rubble", M_RUBBLE, 14, 0.8, 1.8, 0.8, 1.2, 0.8, 1.2, 6.0, 20.0, 50.0, 50.0, 3, false, false, true, false, false, 0.0, false, 0.5, 0.0, 1.0, 0.0, 0.0, {0xa09484}, {0xb07a92,0xbc8aa2,0x969460} },
        { "grass", M_GRASS, 15, 0.8, 1.3, 0.8, 1.2, 0.9, 1.1, 6.0, 20.0, 70.0, 70.0, 3, false, false, false, false, true, 0.6, true, 0.0, 0.0, 0.0, 0.0, 0.0, {0x4c662c,0x5a7032,0x42582a,0x52662e}, {0x86784a} },
        { "fan", M_FAN, 16, 0.4, 1.2, 0.85, 1.15, 0.85, 1.15, 5.0, 18.0, 130.0, 130.0, 3, false, true, false, false, true, 0.38, true, 0.0, 0.0, 0.1, 0.01, 0.0, {0x7a4a80,0x8a5890,0x6a3a62,0x9a6a92,0xa89458,0x8a7a48}, {0x5e2e60,0x6e3e70,0x7a6a40} },
        { "plume", M_PLUME, 17, 0.65, 1.6, 0.85, 1.2, 0.85, 1.15, 5.0, 18.0, 110.0, 110.0, 3, false, false, false, false, true, 0.55, true, 0.0, 0.0, 0.1, 0.01, 0.0, {0x8a8a48,0x7a7a40,0x9a8a50,0x8a7448,0x6e3e6e,0x7a4a62}, {0xaaa060,0x9a7a60} },
        { "lettuce", M_LETTUCE, 18, 0.7, 1.7, 0.8, 1.25, 0.85, 1.2, 5.0, 16.0, 90.0, 90.0, 3, false, false, false, false, false, 0.0, false, 0.5, 0.03, 0.4, 0.02, 0.0, {0x9a7a48,0xa88a50,0x8c7244,0xb09458,0x7c7048}, {0xd8cca8,0xc8b890} },
        { "wallPlate", M_WALLPLATES, 8, 0.8, 1.9, 0.8, 1.15, 0.85, 1.2, 5.0, 18.0, 160.0, 160.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.03, 0.7, 0.02, 0.0, {0x8a6e50,0x7c6448,0x94785a,0x806a54,0x9a7e56}, {0xd4c4a4,0xc8b89c} },
        { "wire", M_WIRE, 10, 0.7, 1.3, 0.9, 1.1, 0.9, 1.1, 4.0, 14.0, 70.0, 70.0, 3, false, false, false, false, true, 0.35, true, 0.2, 0.0, 0.55, 0.01, 0.0, {0x8a7a50,0x7a6a44,0x9a7a4a,0x6a6a48}, {0xa89868} },
        { "blackCoral", M_BLACKCORAL, 10, 0.6, 1.4, 0.85, 1.15, 0.85, 1.15, 4.0, 14.0, 80.0, 80.0, 3, false, false, false, false, true, 0.2, true, 0.2, 0.0, 0.4, 0.01, 0.0, {0x6a6a3a,0x7a6436,0x5a5a38,0x86703c}, {0x9a8a50} },
        { "ear", M_EAR, 11, 0.6, 1.4, 0.85, 1.2, 0.9, 1.1, 5.0, 18.0, 120.0, 120.0, 3, false, false, false, false, false, 0.0, true, 0.0, 0.0, 0.35, 0.03, 0.0, {0xc0602c,0xb8502a,0xc87034,0xa84830,0xb86a3c}, {0x6a2a1a} },
        { "barrelDeep", M_BARREL, 11, 1.2, 2.3, 0.85, 1.25, 0.9, 1.1, 5.0, 18.0, 250.0, 250.0, 3, true, false, false, false, false, 0.0, false, 0.5, 0.06, 0.25, 0.04, 0.0, {0x8c5040,0x9a6050,0x7c5448,0x8a6258,0x946a58}, {0x60342a} },
        { "fanDeep", M_FAN, 16, 0.9, 1.7, 0.85, 1.15, 0.85, 1.15, 5.0, 18.0, 160.0, 160.0, 3, false, true, false, false, true, 0.22, true, 0.0, 0.0, 0.2, 0.01, 0.0, {0x7a4a80,0x8a5890,0x9a6a92,0xa89458,0xb09a5a,0x9a4a60}, {0x5e2e60,0x6e3e70,0x7a6a40} },
        { "meadow", M_MEADOW, 15, 0.85, 1.2, 0.75, 1.2, 0.85, 1.15, 5.0, 13.0, 30.0, 30.0, 3, false, false, false, false, true, 0.55, true, 0.0, 0.0, 0.8, 0.0, 0.0, {0x6a8a3a,0x78963e,0x5e7e34,0x82983f,0x6e8838}, {0x9a8a52} },
        { "halimeda", M_HALIMEDA, 19, 0.8, 1.5, 0.8, 1.3, 0.85, 1.15, 6.0, 18.0, 50.0, 50.0, 3, false, false, false, false, true, 0.12, true, 0.0, 0.0, 0.3, 0.0, 0.0, {0x8aae4a,0x7ea444,0x9ab852,0x76a046}, {0xd8dcb0} },
        { "penicillus", M_PENICILLUS, 19, 0.8, 1.4, 0.8, 1.3, 0.9, 1.1, 8.0, 40.0, 40.0, 40.0, 2, false, false, false, false, true, 0.1, true, 0.0, 0.0, 0.2, 0.0, 0.0, {0x7a9a4a,0x88a050,0x6e8e44}, {0xd0d0b0} },
        { "bayRock", M_ROCK, 0, 0.9, 3.2, 0.5, 1.0, 0.75, 1.3, 3.0, 10.0, 400.0, 400.0, 3, true, false, false, true, false, 0.0, false, 0.5, 0.06, 0.3, 0.3, 0.45, {0x8c7a68,0x7e6e5e,0x948070,0x76685a,0x86766a}, {0x9a7e6e,0xa08a70,0x8e8466} },
        { "baySlab", M_SLAB, 0, 1.8, 4.2, 0.45, 0.8, 0.75, 1.3, 1.5, 4.0, 10.0, 400.0, 4, true, false, false, true, false, 0.0, false, 0.5, 0.04, 0.7, 0.2, 0.4, {0x8e7c6a,0x847262,0x7a6c5e,0x8c7a66}, {0x9a8870,0xa08a78,0x8a8a68} },
        { "bayBoulder", M_BOULDER, 0, 0.25, 1.1, 0.55, 1.0, 0.8, 1.25, 3.0, 10.0, 300.0, 300.0, 3, true, false, true, true, false, 0.0, false, 0.5, 0.1, 0.5, 0.35, 0.5, {0x8a7866,0x7c6c5c,0x968474,0x827262}, {0x9a8c72,0x8c8468} },
        { "shoreRock", M_ROCK, 0, 1.0, 2.8, 0.55, 1.0, 0.75, 1.3, 3.0, 10.0, 400.0, 400.0, 3, true, false, true, true, false, 0.0, false, 0.5, 0.06, 0.3, 0.25, 0.45, {0x7a6c5e,0x6e6254,0x847464,0x6a5e52,0x76685a}, {0x6e7450,0x7a7a58,0x86785a} },
        { "starfish", M_STARFISH, 13, 0.8, 1.3, 0.9, 1.1, 0.9, 1.1, 10.0, 60.0, 60.0, 60.0, 2, false, false, true, false, false, 0.0, true, 0.9, 0.0, 1.0, 0.0, 0.0, {0xd0602a,0xc8702c,0xd8803a,0xb8502a,0xc89040}, {0xe0b070} },
        { "cucumber", M_CUCUMBER, 11, 0.8, 1.4, 0.9, 1.1, 0.8, 1.2, 10.0, 60.0, 60.0, 60.0, 2, false, false, false, false, false, 0.0, true, 0.3, 0.0, 1.0, 0.05, 0.0, {0x3a2a1e,0x4a3424,0x2e2420,0x5a4a30}, {0x2a1e18} },
        { "conch", M_CONCH, 14, 0.8, 1.3, 0.9, 1.1, 0.9, 1.1, 10.0, 60.0, 60.0, 60.0, 2, false, false, true, false, false, 0.0, true, 0.5, 0.0, 1.0, 0.15, 0.0, {0xa09484}, {0xd8a090,0xe0b098} },
        { "sargassum", M_SARGASSUM, 20, 0.7, 1.5, 0.8, 1.3, 0.85, 1.15, 5.0, 16.0, 60.0, 60.0, 3, false, false, false, false, true, 0.9, true, 0.0, 0.0, 0.2, 0.0, 0.0, {0x8a6a2a,0x9a7a32,0x7a5e26,0xa08036,0x806228}, {0x6a5a26} },
        // M2 Wave9: back-reef dark seagrass mat (surface 21). Reference Reef.js:175/1065 (meadow
        // patches over the shallow shelf) + Terrain.js:240 (the meadow palette: dark olive
        // 0.012..0.07 linear). Colours are the reference's seagrass range, not the bright
        // T_MEADOW palette: the mat must read as a dark blob through the water column.
        { "reefmeadow", M_REEFMEADOW, 21, 0.80, 1.35, 0.85, 1.25, 0.85, 1.15, 5.0, 13.0, 30.0, 30.0, 2, false, false, false, false, true, 0.55, true, 0.0, 0.0, 0.8, 0.0, 0.0, {0x3a4a2a,0x44522c,0x4a5630,0x364428,0x4e5232,0x3e4a2c}, {0x26321c,0x2c3420} },
        // Dark turf-covered patch head: a low rock (0.5-0.9 m) in the same dark olive/brown family.
        { "patchhead", M_BOULDER, 21, 0.55, 1.25, 0.5, 0.9, 0.85, 1.2, 6.0, 20.0, 80.0, 80.0, 3, false, false, false, false, false, 0.0, false, 0.5, 0.08, 0.6, 0.25, 0.5, {0x464634,0x404a34,0x4e4834,0x3a4632,0x444434}, {0x283024,0x2e3426} },
        };
        return T;
    }
    inline const std::vector<ModelDef>& modelTable()
    {
        static const std::vector<ModelDef> M = {
        { "rock", []( Mulberry32& r, int l ) { return createMound( r, l, "rock" ); }, 2, 3, false, true },
        { "slab", []( Mulberry32& r, int l ) { return createMound( r, l, "slab" ); }, 2, 4, false, true },
        { "boulder", []( Mulberry32& r, int l ) { return createMound( r, l, "boulder" ); }, 1, 3, false, true },
        { "knobby", []( Mulberry32& r, int l ) { return createMound( r, l, "knobby" ); }, 1, 3, false, false },
        { "dome", []( Mulberry32& r, int l ) { return createDome( r, l ); }, 1, 3, false, true },
        { "lobes", []( Mulberry32& r, int l ) { return createLobes( r, l ); }, 1, 3, false, true },
        { "pillars", []( Mulberry32& r, int l ) { return createPillars( r, l ); }, 1, 3, false, true },
        { "elkhorn", []( Mulberry32& r, int l ) { return createElkhorn( r, l ); }, 2, 3, false, true },
        { "staghorn", []( Mulberry32& r, int l ) { return createStaghorn( r, l ); }, 2, 3, false, false },
        { "fingers", []( Mulberry32& r, int l ) { return createFingers( r, l ); }, 1, 3, false, false },
        { "blades", []( Mulberry32& r, int l ) { return createBlades( r, l ); }, 1, 2, false, false },
        { "plates", []( Mulberry32& r, int l ) { return createPlates( r, l ); }, 1, 3, false, true },
        { "rod", []( Mulberry32& r, int l ) { return createSeaRod( r, l ); }, 2, 3, false, false },
        { "whip", []( Mulberry32& r, int l ) { return createWhips( r, l ); }, 1, 3, false, false },
        { "barrel", []( Mulberry32& r, int l ) { return createBarrel( r, l ); }, 1, 3, false, true },
        { "tubes", []( Mulberry32& r, int l ) { return createTubes( r, l, false ); }, 1, 3, false, false },
        { "vase", []( Mulberry32& r, int l ) { return createTubes( r, l, true ); }, 1, 3, false, false },
        { "rope", []( Mulberry32& r, int l ) { return createRopes( r, l ); }, 1, 3, false, false },
        { "urchin", []( Mulberry32& r, int l ) { return createUrchin( r, l ); }, 1, 2, false, false },
        { "anemone", []( Mulberry32& r, int l ) { return createAnemone( r, l ); }, 1, 2, false, false },
        { "rubble", []( Mulberry32& r, int l ) { return createRubble( r, l ); }, 1, 3, false, false },
        { "grass", []( Mulberry32& r, int l ) { return createSeagrass( r, l ); }, 1, 2, false, false },
        { "fan", []( Mulberry32& r, int l ) { return createSeaFan( r, l ); }, 2, 3, true, false },
        { "plume", []( Mulberry32& r, int l ) { return createSeaPlume( r, l ); }, 2, 3, true, false },
        { "lettuce", []( Mulberry32& r, int l ) { return createLettuce( r, l ); }, 2, 3, false, false },
        { "wallPlates", []( Mulberry32& r, int l ) { return createWallPlates( r, l ); }, 2, 3, false, true },
        { "wire", []( Mulberry32& r, int l ) { return createWireCoral( r, l ); }, 2, 3, false, false },
        { "blackCoral", []( Mulberry32& r, int l ) { return createBlackCoral( r, l ); }, 1, 3, false, false },
        { "ear", []( Mulberry32& r, int l ) { return createEarSponge( r, l ); }, 2, 3, false, false },
        { "meadow", []( Mulberry32& r, int l ) { return createMeadow( r, l ); }, 3, 3, false, false },
        { "halimeda", []( Mulberry32& r, int l ) { return createHalimeda( r, l ); }, 2, 3, false, false },
        { "penicillus", []( Mulberry32& r, int l ) { return createPenicillus( r, l ); }, 1, 2, false, false },
        { "sargassum", []( Mulberry32& r, int l ) { return createSargassum( r, l ); }, 2, 3, false, false },
        { "starfish", []( Mulberry32& r, int l ) { return createStarfish( r, l ); }, 2, 2, false, false },
        { "cucumber", []( Mulberry32& r, int l ) { return createCucumber( r, l ); }, 2, 2, false, false },
        { "conch", []( Mulberry32& r, int l ) { return createConch( r, l ); }, 1, 2, false, false },
        { "reefmeadow", []( Mulberry32& r, int l ) { return createReefMeadow( r, l ); }, 2, 2, false, false },
        };
        return M;
    }
    inline const std::vector<LayerDef>& layerTable()
    {
        static const std::vector<LayerDef> L = {
        { "structure", 0, 2.0, 0.45, 12, { { 0, { 1.5, 1.2, 1.5, 1.5, 0.8 } }, { 1, { 1.8, 1.8, 1.6, 2.0, 1.2 } }, { 2, { 1.2, 3.0, 0.7, 1.8, 2.0 } }, { 3, { 0.4, 2.4, 0.4, 1.2, 1.8 } }, { 5, { 1.0, 1.5, 0.5, 1.0, 0.8 } }, { 9, { 5.0, 0.3, 0.0, 0.0, 0.0 } }, { 16, { 0.0, 0.5, 0.0, 0.1, 0.3 } }, { 31, { 0.0, 0.0, 0.0, 0.0, 1.4 } }, { 8, { 0.05, 0.2, 0.02, 0.05, 0.0 } }, { 13, { 0.0, 0.35, 0.0, 0.15, 0.4 } }, { 27, { 0.0, 0.1, 0.0, 0.0, 1.6 } }, { 30, { 0.0, 0.1, 0.0, 0.05, 0.4 } } } },
        { "colony", 1, 0.55, 0.25, 20, { { 4, { 1.2, 0.9, 0.5, 0.8, 0.5 } }, { 7, { 1.4, 0.7, 0.7, 0.7, 0.3 } }, { 6, { 0.3, 0.5, 1.0, 0.5, 0.3 } }, { 10, { 0.8, 4.0, 0.5, 1.2, 0.3 } }, { 11, { 0.5, 0.4, 2.0, 0.6, 0.0 } }, { 12, { 1.2, 0.15, 0.2, 0.2, 0.0 } }, { 13, { 0.0, 0.25, 0.0, 0.1, 0.6 } }, { 3, { 0.2, 0.8, 0.2, 0.5, 0.7 } }, { 9, { 2.5, 0.15, 0.0, 0.0, 0.0 } }, { 26, { 0.3, 0.9, 0.9, 0.6, 0.8 } }, { 27, { 0.0, 0.0, 0.0, 0.0, 1.0 } }, { 14, { 0.6, 1.0, 0.6, 0.8, 0.3 } }, { 24, { 0.8, 0.5, 0.2, 0.5, 0.2 } }, { 25, { 0.2, 0.6, 0.3, 0.4, 0.2 } }, { 17, { 0.4, 1.6, 0.2, 0.7, 1.4 } }, { 18, { 0.1, 0.8, 0.0, 0.3, 1.0 } }, { 19, { 0.2, 0.7, 0.2, 0.4, 0.8 } }, { 30, { 0.0, 0.3, 0.0, 0.1, 0.9 } }, { 21, { 0.2, 0.2, 0.15, 0.15, 0.05 } }, { 43, { 1.6, 0.15, 0.5, 0.2, 0.0 } } } },
        { "cover", 1, 0.65, 0.32, 14, { { 4, { 1.0, 1.0, 0.8, 1.0, 0.6 } }, { 5, { 0.3, 0.5, 0.2, 0.4, 0.4 } }, { 7, { 1.2, 0.8, 0.8, 0.8, 0.4 } }, { 6, { 0.3, 0.5, 0.8, 0.5, 0.4 } }, { 3, { 0.3, 1.2, 0.3, 0.8, 1.2 } }, { 26, { 0.3, 0.9, 0.6, 0.6, 0.9 } }, { 12, { 1.0, 0.2, 0.2, 0.2, 0.0 } }, { 13, { 0.0, 0.3, 0.0, 0.1, 0.8 } }, { 27, { 0.0, 0.0, 0.0, 0.0, 1.4 } }, { 17, { 0.3, 1.2, 0.2, 0.6, 1.2 } }, { 18, { 0.1, 0.6, 0.0, 0.3, 0.9 } }, { 19, { 0.2, 0.6, 0.2, 0.4, 0.6 } }, { 30, { 0.0, 0.2, 0.0, 0.1, 0.7 } }, { 43, { 1.4, 0.1, 0.4, 0.1, 0.0 } } } },
        { "forest", 4, 0.75, 0.3, 7, { { 14, { 2.2, 3.6, 1.4, 2.4, 1.2 } }, { 25, { 0.8, 2.4, 0.8, 1.4, 1.0 } }, { 15, { 0.5, 1.3, 0.6, 1.0, 1.0 } }, { 24, { 2.0, 1.2, 0.3, 0.9, 0.3 } }, { 32, { 0.0, 0.2, 0.0, 0.1, 2.2 } }, { 28, { 0.0, 0.05, 0.0, 0.0, 1.2 } }, { 29, { 0.0, 0.0, 0.0, 0.0, 0.8 } } } },
        { "small", 2, 0.4, 0.25, 15, { { 20, { 0.3, 0.15, 0.4, 0.2, 0.05 } }, { 22, { 0.5, 0.8, 1.0, 0.7, 0.4 } }, { 7, { 0.3, 0.15, 0.2, 0.15, 0.1 } }, { 4, { 0.15, 0.15, 0.1, 0.1, 0.1 } }, { 14, { 0.4, 0.6, 0.3, 0.4, 0.3 } }, { 24, { 0.3, 0.2, 0.1, 0.2, 0.2 } }, { 11, { 0.2, 0.2, 0.6, 0.2, 0.0 } }, { 6, { 0.1, 0.15, 0.3, 0.15, 0.1 } }, { 25, { 0.2, 0.3, 0.2, 0.2, 0.2 } }, { 10, { 0.2, 0.8, 0.1, 0.2, 0.0 } }, { 17, { 0.1, 0.35, 0.05, 0.15, 0.4 } }, { 26, { 0.1, 0.3, 0.3, 0.2, 0.2 } }, { 43, { 1.4, 0.1, 0.4, 0.1, 0.0 } }, { 34, { 0.3, 0.25, 1.4, 0.5, 0.2 } }, { 35, { 0.1, 0.05, 0.6, 0.2, 0.0 } } } },
        };
        return L;
    }
    inline int typeIndexByName( const char* name )
    {
        for ( int i = 0; i < TYPE_COUNT; ++i ) if ( std::strcmp( typeTable()[ (size_t)i ].name, name ) == 0 ) return i;
        return -1;
    }

    // ---------------------------------------------------------------------------
    // Terrain view (TerrainData.js sampling: same bilinear field, same -90 outside)
    struct TerrainView
    {
        const std::vector<float>* heights = nullptr;
        const std::vector<unsigned char>* seagrass = nullptr;
        int res = 2048; double texel = 1.0, origin = -1024.0;
        double heightAt( double x, double z ) const
        {
            const double fx = ( x - origin ) / texel - 0.5, fz = ( z - origin ) / texel - 0.5;
            if ( fx < 0 || fz < 0 || fx >= res - 1 || fz >= res - 1 ) return -90;
            const int i = (int)std::floor( fx ), j = (int)std::floor( fz );
            const double tx = fx - i, tz = fz - j;
            const size_t k = (size_t)j * res + i;
            const double a = ( *heights )[ k ], b = ( *heights )[ k + 1 ];
            const double c = ( *heights )[ k + res ], d = ( *heights )[ k + res + 1 ];
            return ( a * ( 1 - tx ) + b * tx ) * ( 1 - tz ) + ( c * ( 1 - tx ) + d * tx ) * tz;
        }
        void normalAt( double x, double z, V3& out ) const
        {
            const double e = texel;
            const double hx = heightAt( x + e, z ) - heightAt( x - e, z );
            const double hz = heightAt( x, z + e ) - heightAt( x, z - e );
            out.set( -hx, 2 * e, -hz ).normalize();
        }
    };

    // ---------------------------------------------------------------------------
    // The reef: Reef.js's placement, height field and layer scatter, in the reference frame
    // (x east, y up, z south). The port's z-up local frame is applied when the bake writes.
    struct Habitat
    {
        double f = 0, depth = 0, w0 = 0, w1 = 0, w2 = 0, w3 = 0, w4 = 0, u = 0, v = 0;
    };
    class ReefGen
    {
    public:
        TerrainView terrain;
        V3 center = V3( REEF_CX, REEF_CY, REEF_CZ );
        double radius = 58;
        double SWELL_X = 0, SWELL_Z = 0;
        Mulberry32 rng;
        Noise2D noise, noise2;
        double x0 = 0, z0 = 0, x1 = 0, z1 = 0, hx0 = 0, hz0 = 0;
        int hfW = 0, hfH = 0;
        std::vector<float> hf;
        std::vector<std::map<int64_t, std::vector<double>>> occ;
        double occMax[5] = { 0, 0, 0, 0, 0 };
        std::vector<std::vector<float>> fields;
        int fW = 0, fH = 0;
        int hcW = 0, hcH = 0;
        std::vector<float> hc;
        struct SkipGrid { int W = 0, H = 0; double c = 2; std::vector<float> d; } skip;
        struct Kind { Geo geo; int type = 0; int lod = 0; };
        std::vector<Kind> kinds[2];
        struct Variant { int kind0 = 0, lods = 3, proxy = -1, stamp = -1; double radius = 0, top = 0; };
        std::vector<Variant> variants[ MODEL_COUNT ];
        struct Item
        {
            int type = 0, model = 0, variant = 0, which = 0;
            double x = 0, y = 0, z = 0, s = 1, sx = 1, sy = 1, sz = 1;
            Quat q;
            int c1 = 0, c2 = 0;
            double seed = 0, flex = 0, radius = 0;
            int range = 0, lods = 3, kind0 = 0, proxy = -1, stamp = -1;
            double d0 = 0, d1 = 0, d2 = 0, dmax = 0;
        };
        std::vector<Item> items[2];
        std::vector<int> typeCounts;

        ReefGen( int seed, const TerrainView& tv ) :
            rng( 20260923u ), noise( 4242u ), noise2( 977u )
        {
            terrain = tv;
            const double sl = std::sqrt( -0.12 * -0.12 + 1.0 );
            SWELL_X = -0.12 / sl; SWELL_Z = -1.0 / sl;
            typeCounts.assign( TYPE_COUNT, 0 );
        }

        // ---- layout / height field -------------------------------------------
        void initFields()
        {
            x0 = center.x - 120; z0 = center.z - 70; x1 = center.x + 120; z1 = center.z + 115;
            hx0 = x0; hz0 = std::min( z0, BAY_Z0 );
            hfW = (int)std::ceil( ( std::max( x1, BAY_X1 ) - hx0 ) / HF_CELL );
            hfH = (int)std::ceil( ( z1 - hz0 ) / HF_CELL );
            hf.assign( (size_t)hfW * hfH, -std::numeric_limits<float>::infinity() );
            occ.resize( 5 );
            fW = (int)std::ceil( x1 - x0 ); fH = (int)std::ceil( z1 - z0 );
            fields.assign( 7, std::vector<float>() );
        }
        void frameUV( double x, double z, double& u, double& v ) const
        {
            const double dx = x - center.x, dz = z - center.z;
            u = -( dx * SWELL_X + dz * SWELL_Z );
            v = -dx * SWELL_Z + dz * SWELL_X;
        }

        // Reef framework density (0 sand .. 1 continuous reef) and zone weights.
        void habitat( double x, double z, Habitat& o ) const
        {
            const Noise2D& n = noise;
            const Noise2D& n2 = noise2;
            const double depth = -terrain.heightAt( x, z );
            double u, v; frameUV( x, z, u, v );
            const double ragged = n.fbm( x / 26, z / 26, 3 ) * 18 + n2.fbm( x / 8, z / 8, 2 ) * 4;
            const double ru = u > 0 ? u / 72 : -u / 42, rv = v / 92;
            const double main = 1 - smoothstep( 0.5, 1.0, std::sqrt( ru * ru + rv * rv ) + ragged / 90 );
            const double wv = v + n.fbm( u / 26 + 3.1, v / 26, 2 ) * 10 + n2.noise( u / 9, v / 9 ) * 2.5;
            const double period = 12 + n2.noise( v / 40, 7.7 ) * 3;
            const double ph = jsMod1( wv / period );
            const double grooveW = 0.1 + 0.07 * n.noise( u / 11 + 9, v / 11 );
            const double groove = 1 - smoothstep( grooveW, grooveW + 0.07, std::abs( ph - 0.5 ) );
            const double fore = smoothstep( 3, 14, u + ragged * 0.4 );
            const double back = smoothstep( -4, -20, u + ragged * 0.4 );
            const double patchy = smoothstep( 0.0, 0.3, n.fbm( x / 12 + 7.7, z / 12 - 3.3, 3 ) + 0.1 );
            double f = main * ( 1 - fore * groove ) * ( 1 - back * ( 1 - patchy ) );
            const double patches = smoothstep( 0.38, 0.58, n2.fbm( x / 16 - 11, z / 16 + 5, 3 ) )
                * ( 1 - main ) * ( 1 - smoothstep( 95, 130, std::sqrt( ( u * 0.9 ) * ( u * 0.9 ) + ( v * 0.7 ) * ( v * 0.7 ) ) ) );
            f = std::max( f, patches * 0.85 );
            const double dj = depth + n2.noise( x / 9 + 1.3, z / 9 ) * 0.35;
            const double deep = smoothstep( 7.5, 10.5, dj ) * ( 1 - back );
            const double band = 1 - smoothstep( 1.0, 1.4, std::sqrt( ru * ru + ( rv * 1.1 ) * ( rv * 1.1 ) ) + ragged / 90 );
            f = std::max( f, deep * band * smoothstep( -0.35, 0.05, n.fbm( x / 14 - 21, z / 14 + 4, 3 ) ) * 0.95 );
            f *= smoothstep( 1.2, 1.75, dj ) * ( 1 - smoothstep( 16, 21, dj ) );
            f *= smoothstep( 0, 14, std::min( std::min( x - x0, x1 - x ), std::min( z - z0, z1 - z ) ) );
            o.f = std::max( 0.0, std::min( 1.0, f ) );
            o.depth = depth;
            const double crest = ( 1 - smoothstep( 2.6, 4.2, dj ) ) * ( 1 - back ) * main;
            o.w0 = crest;
            o.w1 = main * ( 1 - crest ) * ( 1 - back * 0.8 ) * ( 1 - deep );
            o.w2 = main * back * ( 1 - crest * 0.5 );
            o.w3 = ( 1 - main ) * ( 1 - deep ) + 0.001;
            o.w4 = deep;
            o.u = u; o.v = v;
        }
        static double jsMod1( double x ) { const double m = std::fmod( x, 1.0 ); return ( m + 1.0 ) - std::floor( m + 1.0 ); }

        int64_t hfIndex( double x, double z ) const
        {
            const int i = (int)std::floor( ( x - hx0 ) / HF_CELL ), j = (int)std::floor( ( z - hz0 ) / HF_CELL );
            if ( i < 0 || j < 0 || i >= hfW || j >= hfH ) return -1;
            return (int64_t)j * hfW + i;
        }
        double structureAt( double x, double z ) const
        {
            const int64_t k = hfIndex( x, z );
            return k < 0 ? -std::numeric_limits<double>::infinity() : (double)hf[ (size_t)k ];
        }
        double groundAt( double x, double z ) const { return std::max( terrain.heightAt( x, z ), structureAt( x, z ) ); }
        void groundNormal( double x, double z, V3& out ) const
        {
            const double e = 0.35;
            const double hx = groundAt( x + e, z ) - groundAt( x - e, z );
            const double hz = groundAt( x, z + e ) - groundAt( x, z - e );
            out.set( -hx, 2 * e, -hz ).normalize();
        }

        // Rasterizes the low-detail model of an instance into the height field (with the same
        // per-colony warp as the vertex shader).
        void stamp( const Geo& g, const Item& it, std::vector<double>& wx, std::vector<double>& wy, std::vector<double>& wz )
        {
            const int nv = g.nv();
            wx.resize( (size_t)nv ); wy.resize( (size_t)nv ); wz.resize( (size_t)nv );
            const double warp = it.flex < 0 ? -it.flex * it.s : 0, sd = it.seed * 17;
            const double sx = it.s * it.sx, sy = it.s * it.sy, sz = it.s * it.sz;
            for ( int i = 0; i < nv; i ++ )
            {
                const double lx = g.pos[ (size_t)i * 3 ], ly = g.pos[ (size_t)i * 3 + 1 ], lz = g.pos[ (size_t)i * 3 + 2 ];
                double x = lx * sx, y = ly * sy, z = lz * sz;
                if ( warp > 0 )
                {
                    const double k = warp * ( g.dat[ (size_t)i * 4 ] * 0.8 + 0.2 );
                    const double ax = lx * 3.1 + sd, ay = ly * 3.1 + sd, az = lz * 3.1 + sd;
                    x += std::sin( ay * 1.7 + az ) * k;
                    y += std::sin( az * 1.3 + ax * 1.1 ) * 0.6 * k;
                    z += std::sin( ax * 1.9 + ay * 0.7 ) * k;
                }
                // three.js Matrix4.compose(pos, q, scale 1): the same element arithmetic the
                // reference stamp() builds, so the float32 height field rounds identically.
                const double qx = it.q.x, qy = it.q.y, qz = it.q.z, qw = it.q.w;
                const double x2 = qx + qx, y2 = qy + qy, z2 = qz + qz;
                const double xx = qx * x2, xy = qx * y2, xz = qx * z2;
                const double yy = qy * y2, yz = qy * z2, zz = qz * z2;
                const double qwx = qw * x2, qwy = qw * y2, qwz = qw * z2;
                const double e0 = 1 - ( yy + zz ), e1 = xy + qwz, e2 = xz - qwy;
                const double e4 = xy - qwz, e5 = 1 - ( xx + zz ), e6 = yz + qwx;
                const double e8 = xz + qwy, e9 = yz - qwx, e10 = 1 - ( xx + yy );
                wx[ (size_t)i ] = e0 * x + e4 * y + e8 * z + it.x;
                wy[ (size_t)i ] = e1 * x + e5 * y + e9 * z + it.y;
                wz[ (size_t)i ] = e2 * x + e6 * y + e10 * z + it.z;
            }
            const int W = hfW, H = hfH, idxN = g.nt() * 3;
            const double c = HF_CELL;
            for ( int t = 0; t < idxN; t += 3 )
            {
                const int a = (int)g.idx[ (size_t)t ], b = (int)g.idx[ (size_t)t + 1 ], d = (int)g.idx[ (size_t)t + 2 ];
                const double ax = wx[ (size_t)a ], az = wz[ (size_t)a ];
                const double bx = wx[ (size_t)b ], bz = wz[ (size_t)b ];
                const double dx = wx[ (size_t)d ], dz = wz[ (size_t)d ];
                const int i0 = std::max( 0, (int)std::floor( ( std::min( ax, std::min( bx, dx ) ) - hx0 ) / c ) );
                const int i1 = std::min( W - 1, (int)std::floor( ( std::max( ax, std::max( bx, dx ) ) - hx0 ) / c ) );
                const int j0 = std::max( 0, (int)std::floor( ( std::min( az, std::min( bz, dz ) ) - hz0 ) / c ) );
                const int j1 = std::min( H - 1, (int)std::floor( ( std::max( az, std::max( bz, dz ) ) - hz0 ) / c ) );
                const double det = ( bz - dz ) * ( ax - dx ) + ( dx - bx ) * ( az - dz );
                if ( std::abs( det ) < 1e-9 ) continue;
                for ( int j = j0; j <= j1; j ++ )
                {
                    const double pz = hz0 + ( j + 0.5 ) * c;
                    for ( int i = i0; i <= i1; i ++ )
                    {
                        const double px = hx0 + ( i + 0.5 ) * c;
                        const double l1 = ( ( bz - dz ) * ( px - dx ) + ( dx - bx ) * ( pz - dz ) ) / det;
                        const double l2 = ( ( dz - az ) * ( px - dx ) + ( ax - dx ) * ( pz - dz ) ) / det;
                        const double l3 = 1 - l1 - l2;
                        if ( l1 < -1e-4 || l2 < -1e-4 || l3 < -1e-4 ) continue;
                        const double y = l1 * wy[ (size_t)a ] + l2 * wy[ (size_t)b ] + l3 * wy[ (size_t)d ];
                        const int64_t k = (int64_t)j * W + i;
                        if ( y > hf[ (size_t)k ] ) hf[ (size_t)k ] = (float)y;
                    }
                }
            }
        }

        // ---- occupancy --------------------------------------------------------
        bool occupied( int layer, double x, double z, double r, double allow ) const
        {
            const std::map<int64_t, std::vector<double>>& map = occ[ (size_t)layer ];
            const double reach = r + occMax[ layer ];
            const int i0 = (int)std::floor( ( x - reach ) / 2 ), i1 = (int)std::floor( ( x + reach ) / 2 );
            const int j0 = (int)std::floor( ( z - reach ) / 2 ), j1 = (int)std::floor( ( z + reach ) / 2 );
            for ( int i = i0; i <= i1; i ++ ) for ( int j = j0; j <= j1; j ++ )
            {
                auto it = map.find( (int64_t)i * 65536 + j );
                if ( it == map.end() ) continue;
                const std::vector<double>& list = it->second;
                for ( size_t k = 0; k + 2 < list.size(); k += 3 )
                {
                    const double dx = list[ k ] - x, dz = list[ k + 1 ] - z, rr = list[ k + 2 ];
                    const double mn = ( rr + r ) * ( 1 - allow );
                    if ( dx * dx + dz * dz < mn * mn ) return true;
                }
            }
            return false;
        }
        void occupy( int layer, double x, double z, double r )
        {
            const int64_t key = (int64_t)std::floor( x / 2 ) * 65536 + (int64_t)std::floor( z / 2 );
            occMax[ layer ] = std::max( occMax[ layer ], r );
            std::vector<double>& list = occ[ (size_t)layer ][ key ];
            list.push_back( x ); list.push_back( z ); list.push_back( r );
        }

        int hexColor( int hex, double warm )
        {
            Color c; c.setHex( hex );
            double h, s, l; c.getHSL( h, s, l );
            c.setHSL( h + ( rng.next() - 0.5 ) * 0.04, s + ( rng.next() - 0.5 ) * 0.1, l + ( rng.next() - 0.5 ) * 0.1 );
            c.r *= 1 + 0.35 * warm; c.g *= 1 - 0.08 * warm; c.b *= 1 - 0.2 * warm;
            return c.getHex();
        }

        // Places one instance of `type` at x, z; returns true when placed.
        bool place( int type, double x, double z, int layer, double allow, bool onGround )
        {
            const TypeDef& t = typeTable()[ (size_t)type ];
            const std::vector<Variant>& models = variants[ t.model ];
            const Variant& model = models[ (size_t)std::floor( rng.next() * models.size() ) ];
            const double s0 = t.scale0 + ( t.scale1 - t.scale0 ) * std::pow( rng.next(), 1.3 );
            const double sxz = t.sxz0 + ( t.sxz1 - t.sxz0 ) * rng.next();
            double sy = t.sy0 + ( t.sy1 - t.sy0 ) * rng.next();
            double s = s0;
            const double foot = model.radius * s * 0.8;
            if ( occupied( layer, x, z, foot, allow ) ) return false;
            if ( terrain.heightAt( x, z ) > ( t.emerge ? -0.35 : MAX_TOP - 0.3 ) ) return false;
            double base = onGround ? terrain.heightAt( x, z ) : groundAt( x, z );
            const double reach = foot * ( 0.6 - 0.45 * t.align );
            for ( int k = 0; k < 5; k ++ )
            {
                const double a = k * TAU / 5 + 0.3;
                const double h = onGround ? terrain.heightAt( x + std::cos( a ) * reach, z + std::sin( a ) * reach )
                                         : groundAt( x + std::cos( a ) * reach, z + std::sin( a ) * reach );
                base = std::min( base, h );
            }
            V3 n;
            if ( onGround ) terrain.normalAt( x, z, n ); else groundNormal( x, z, n );
            V3 axis = UP.clone().lerp( n, t.align ).normalize();
            Quat q; q.setFromUnitVectors( UP, axis );
            double yaw = rng.next() * TAU;
            if ( t.fan ) yaw = std::atan2( SWELL_X, SWELL_Z ) + ( rng.next() - 0.5 ) * 0.7;
            Quat q2; q2.setFromAxisAngle( UP, yaw );
            q.multiply( q2 );
            const double tilt = axis.y;
            double top = base + model.top * s * sy * tilt - t.sink * model.top * s * sy;
            if ( top > MAX_TOP && !t.emerge )
            {
                const double room = MAX_TOP - base + t.sink * model.top * s * sy;
                const double need = model.top * s * sy * tilt;
                double f = room / need;
                if ( t.flat > 0 && sy * f >= t.sy0 * t.flat ) sy *= f;
                else
                {
                    if ( t.flat > 0 )
                    {
                        f = f * sy / ( t.sy0 * t.flat );
                        sy = t.sy0 * t.flat;
                    }
                    s *= f;
                }
                if ( s < s0 * 0.4 || s < t.scale0 * 0.4 ) return false;
                top = base + model.top * s * sy * tilt - t.sink * model.top * s * sy;
                if ( top > MAX_TOP + 0.01 ) return false;
            }
            const double y = base - t.sink * model.top * s * sy;
            const double warm = t.hasWarm ? t.warm : 0.5;
            const int c1 = hexColor( t.c1[ (size_t)std::floor( rng.next() * t.c1.size() ) ], warm );
            const int c2 = hexColor( t.c2[ (size_t)std::floor( rng.next() * t.c2.size() ) ], warm );
            Item it;
            it.type = type; it.model = t.model; it.variant = (int)( &model - models.data() );
            it.which = -1;
            it.x = x; it.y = y; it.z = z; it.s = s; it.sx = sxz; it.sy = sy; it.sz = 1.0 / sxz;
            it.q = q;
            it.c1 = c1; it.c2 = c2; it.seed = rng.next();
            it.flex = t.hasFlex ? t.flex * ( 0.8 + rng.next() * 0.4 ) : -( t.warp ) * ( 0.6 + rng.next() * 0.8 );
            it.radius = model.radius * s * std::max( std::max( sxz, 1.0 / sxz ), sy );
            it.kind0 = model.kind0; it.lods = model.lods; it.proxy = model.proxy; it.stamp = model.stamp;
            const int which = modelTable()[ (size_t)t.model ].soft ? 1 : 0;
            it.which = which;
            items[ which ].push_back( it );
            occupy( layer, x, z, foot );
            // Reef.js stamps the lowest level of detail of every solid type (model.stamp), whether or
            // not the model also has a shadow proxy.
            if ( t.solid && model.stamp >= 0 )
                stamp( kinds[ which ][ (size_t)model.stamp ].geo, it, stampX, stampY, stampZ );
            typeCounts[ (size_t)type ] ++;
            return true;
        }
        std::vector<double> stampX, stampY, stampZ;

        // The reef framework: overlapping low slabs of dead coral rock wherever the framework is dense.
        void placeFramework( long& out )
        {
            Habitat hab;
            const double step = 1.9;
            long n = 0;
            for ( double z = z0; z < z1; z += step ) for ( double x = x0; x < x1; x += step )
            {
                const double px = x + ( rng.next() - 0.5 ) * step, pz = z + ( rng.next() - 0.5 ) * step;
                habitat( px, pz, hab );
                const double f = hab.f;
                if ( f < 0.3 || rng.next() > smoothstep( 0.3, 0.7, f ) ) continue;
                if ( place( T_SLAB, px, pz, 0, 0.72, true ) ) n ++;
            }
            out = n;
        }

        // Smooth noise fields sampled on a 1 m grid over the region, evaluated lazily and cached.
        double field( int slot, double x, double z )
        {
            std::vector<float>& f = fields[ (size_t)slot ];
            if ( f.empty() ) f.assign( (size_t)fW * fH, std::numeric_limits<float>::quiet_NaN() );
            const int i = std::min( fW - 1, std::max( 0, (int)std::floor( x - x0 ) ) );
            const int j = std::min( fH - 1, std::max( 0, (int)std::floor( z - z0 ) ) );
            const size_t k = (size_t)j * fW + i;
            float v = f[ k ];
            if ( v != v )
            {
                const double a = x0 + i + 0.5, b = z0 + j + 0.5;
                switch ( slot )
                {
                case 0: v = (float)noise.fbm( a / 13 + 31, b / 13 - 7, 2 ); break;
                case 1: v = (float)noise.fbm( a / 15 - 17, b / 15 + 2, 2 ); break;
                case 2: v = (float)noise.fbm( a / 10 + 5, b / 10 + 9, 2 ); break;
                case 3: v = (float)noise.fbm( a / 7 - 3, b / 7 + 13, 2 ); break;
                case 4: v = (float)noise.fbm( a / 9 + 41, b / 9 - 17, 2 ); break;
                case 5: v = (float)noise.fbm( a / 6 - 27, b / 6 + 31, 2 ); break;
                default: v = (float)noise.fbm( a / 5 + 13, b / 5 + 57, 2 ); break;
                }
                f[ k ] = v;
            }
            return v;
        }

        // Patchiness per type: thickets, stands and forests instead of an even mix.
        double clusterWeight( int type, double x, double z, const Habitat& hab )
        {
            switch ( (TypeId)type )
            {
            case T_STAGHORN: return smoothstep( 0.05, 0.35, field( 0, x, z ) ) * 2.5 + 0.05;
            case T_ELKHORN: return smoothstep( -0.1, 0.3, field( 1, x, z ) ) * 2 + 0.1;
            case T_ROD: case T_PLUME: case T_WHIP: return smoothstep( -0.2, 0.3, field( 2, x, z ) ) * 1.6 + 0.3;
            case T_BARREL: return smoothstep( 5, 8, hab.depth );
            case T_VASE: case T_TUBE: return smoothstep( 3, 5, hab.depth ) + 0.1;
            case T_FINGER: return smoothstep( -0.1, 0.3, field( 3, x, z ) ) * 2 + 0.1;
            case T_LETTUCE: return smoothstep( 0.0, 0.3, field( 4, x, z ) ) * 2.2 + 0.05;
            case T_SARGASSUM: return smoothstep( -0.05, 0.3, field( 5, x, z ) ) * 2.5 + 0.02;
            case T_HALIMEDA: case T_PENICILLUS: return smoothstep( -0.1, 0.3, field( 6, x, z ) ) * 2 + 0.05;
            case T_WIRE: case T_BLACK_CORAL: return smoothstep( 9, 13, hab.depth );
            case T_BARREL_DEEP: return smoothstep( 8, 12, hab.depth );
            default: return 1;
            }
        }

        // Upper bound of the framework density around x, z (2 m grid, dilated).
        void buildSkipGrid()
        {
            const double c = 2;
            skip.c = c;
            skip.W = (int)std::ceil( ( x1 - x0 ) / c ) + 1;
            skip.H = (int)std::ceil( ( z1 - z0 ) / c ) + 1;
            const int W = skip.W, H = skip.H;
            std::vector<float> g( (size_t)W * H );
            Habitat hab;
            for ( int j = 0; j < H; j ++ ) for ( int i = 0; i < W; i ++ )
            {
                habitat( x0 + i * c, z0 + j * c, hab );
                g[ (size_t)j * W + i ] = (float)hab.f;
            }
            skip.d.assign( (size_t)W * H, 0.0f );
            for ( int j = 0; j < H; j ++ ) for ( int i = 0; i < W; i ++ )
            {
                float m = 0;
                for ( int b = std::max( 0, j - 2 ); b <= std::min( H - 1, j + 2 ); b ++ )
                for ( int a = std::max( 0, i - 2 ); a <= std::min( W - 1, i + 2 ); a ++ )
                    m = std::max( m, g[ (size_t)b * W + a ] );
                skip.d[ (size_t)j * W + i ] = m;
            }
        }
        // habitat() cached on a 0.5 m grid (8 values per cell: f, depth, w0..w4, u).
        void habitatCached( double x, double z, Habitat& out )
        {
            const double c = 0.5;
            if ( hcW == 0 ) { hcW = (int)std::ceil( ( x1 - x0 ) / c ); hcH = (int)std::ceil( ( z1 - z0 ) / c ); }
            if ( hc.empty() ) hc.assign( (size_t)hcW * hcH * 8, std::numeric_limits<float>::quiet_NaN() );
            const int i = std::min( hcW - 1, std::max( 0, (int)std::floor( ( x - x0 ) / c ) ) );
            const int j = std::min( hcH - 1, std::max( 0, (int)std::floor( ( z - z0 ) / c ) ) );
            const size_t k = ( (size_t)j * hcW + i ) * 8;
            if ( hc[ k ] != hc[ k ] )
            {
                habitat( x0 + ( i + 0.5 ) * c, z0 + ( j + 0.5 ) * c, out );
                hc[ k ] = (float)out.f; hc[ k + 1 ] = (float)out.depth; hc[ k + 2 ] = (float)out.w0; hc[ k + 3 ] = (float)out.w1;
                hc[ k + 4 ] = (float)out.w2; hc[ k + 5 ] = (float)out.w3; hc[ k + 6 ] = (float)out.w4; hc[ k + 7 ] = (float)out.u;
                return;
            }
            out.f = hc[ k ]; out.depth = hc[ k + 1 ]; out.w0 = hc[ k + 2 ]; out.w1 = hc[ k + 3 ];
            out.w2 = hc[ k + 4 ]; out.w3 = hc[ k + 5 ]; out.w4 = hc[ k + 6 ]; out.u = hc[ k + 7 ];
        }
        double skipAt( double x, double z ) const
        {
            const int i = (int)jsRound( ( x - x0 ) / skip.c ), j = (int)jsRound( ( z - z0 ) / skip.c );
            if ( i < 0 || j < 0 || i >= skip.W || j >= skip.H ) return 0;
            return skip.d[ (size_t)j * skip.W + i ];
        }
        // depth / exposure limits per type
        static bool suits( int type, double d )
        {
            switch ( (TypeId)type )
            {
            case T_ELKHORN: return d > 1.4 && d < 5.5;
            case T_FIRE: return d > 1.3 && d < 6;
            case T_STAGHORN: return d > 2.0;
            case T_BARREL: return d > 4.5;
            case T_PILLAR: return d > 3;
            case T_PLATE: return d > 4;
            case T_VASE: return d > 3;
            case T_PLUME: case T_WHIP: return d > 1.8;
            case T_LETTUCE: return d > 1.8;
            case T_WALL_PLATE: case T_FAN_DEEP: return d > 7;
            case T_WIRE: case T_BARREL_DEEP: return d > 8;
            case T_BLACK_CORAL: return d > 11;
            case T_EAR: return d > 5.5;
            case T_SARGASSUM: return d < 4.5;
            case T_HALIMEDA: return d < 13;
            case T_PENICILLUS: return d < 7;
            default: return true;
            }
        }

        // ---- the five scatter layers + the bay and the meadows -----------------
        void placeLayers()
        {
            const std::vector<LayerDef>& LAYERS = layerTable();
            const double W = x1 - x0, H = z1 - z0;
            Habitat hab;
            buildSkipGrid();
            long framework = 0;
            placeFramework( framework );
            for ( size_t li = 0; li < LAYERS.size(); li ++ )
            {
                const LayerDef& L = LAYERS[ li ];
                const int tries = (int)std::floor( W * H / ( L.spacing * L.spacing ) * 1.6 );
                std::vector<double> pick( (size_t)L.count );
                for ( int i = 0; i < tries; i ++ )
                {
                    const double x = x0 + rng.next() * W, z = z0 + rng.next() * H;
                    if ( skipAt( x, z ) <= 0.02 ) continue;
                    habitatCached( x, z, hab );
                    const double f = hab.f;
                    if ( f <= 0.02 ) continue;
                    const bool onRock = std::strcmp( L.mode, "structure" ) != 0
                        && structureAt( x, z ) > terrain.heightAt( x, z ) + 0.05;
                    double density;
                    if ( std::strcmp( L.mode, "structure" ) == 0 ) density = std::pow( f, 0.8 );
                    else if ( std::strcmp( L.mode, "colony" ) == 0 ) density = std::pow( f, 0.6 ) * ( onRock ? 1 : 0.7 );
                    else if ( std::strcmp( L.mode, "cover" ) == 0 ) density = onRock ? std::pow( f, 0.5 ) : 0;
                    else if ( std::strcmp( L.mode, "forest" ) == 0 )
                        density = std::pow( f, 0.7 ) * std::min( 1.0, hab.w0 + hab.w1 + hab.w4 * 0.8 + hab.w3 * 0.6 + hab.w2 * 0.25 );
                    else density = std::pow( f, 0.5 ) * 0.9 * ( onRock ? 1 : 0.7 );
                    if ( rng.next() > density ) continue;
                    double total = 0;
                    for ( int k = 0; k < L.count; k ++ )
                    {
                        double w = 0;
                        const double* hz = &hab.w0;
                        for ( int zi = 0; zi < 5; zi ++ ) w += L.rows[ k ].w[ zi ] * hz[ zi ];
                        w *= clusterWeight( L.rows[ k ].type, x, z, hab );
                        pick[ (size_t)k ] = w;
                        total += w;
                    }
                    if ( total <= 0 ) continue;
                    double r = rng.next() * total;
                    int k = 0;
                    while ( k < L.count - 1 && r > pick[ (size_t)k ] ) r -= pick[ (size_t)k ++ ];
                    const int type = L.rows[ k ].type;
                    if ( !suits( type, hab.depth ) ) continue;
                    const double allow = ( type == T_SLAB ) ? 0.6 : L.allow;
                    place( type, x, z, L.occ, allow, false );
                }
            }
            placeBay();
            placeMeadows();
            placeReefMeadow();
        }

        // Natural scatter over the bay floor and the other sandy bottoms outside the reef.
        void placeBay()
        {
            const TerrainView& T = terrain;
            const Noise2D& n = noise;
            const Noise2D& n2 = noise2;
            Habitat hab;
            const double PX = PIER_X;
            const auto inPier = []( double x, double z )
            {
                return ( std::abs( x - PIER_X ) < 3.2 && z > PIER_ZSTART - 2 && z < PIER_ZEND + 1 )
                    || ( std::abs( x - PIER_X ) < PIER_HEADW / 2 + 1.5 && z > PIER_ZEND - PIER_HEADD - 1.5 && z < PIER_ZEND + 1.5 );
            };
            const auto density = [&]( double x, double z ) -> double
            {
                const double d = -T.heightAt( x, z );
                if ( d < 0.7 || inPier( x, z ) ) return 0;
                if ( x > x0 && x < x1 && z > z0 && z < z1 )
                {
                    habitatCached( x, z, hab );
                    if ( hab.f > 0.1 ) return 0;
                }
                const double deep = smoothstep( 0.5, 3.2, d ) * ( 1 - smoothstep( 16, 22, d ) );
                const double dp = x - PX;
                const double nearPier = std::exp( -( dp * dp ) / ( 2 * 16 * 16 ) ) * smoothstep( PIER_ZSTART, PIER_ZSTART + 20, z );
                const double cluster = smoothstep( -0.12, 0.4, n.fbm( x / 30 + 17.3, z / 30 - 8.1, 3 ) + 0.3 * n2.fbm( x / 8 - 4.4, z / 8 + 2.2, 2 ) );
                return deep * cluster * ( 0.55 + 1.3 * nearPier );
            };
            const double W = BAY_X1 - BAY_X0, H = BAY_Z1 - BAY_Z0;
            const TypeId colonies[16] = { T_BRAIN, T_BRAIN, T_STARLET, T_KNOBBY, T_KNOBBY, T_TUBE, T_ROPE,
                T_ROD, T_ROD, T_FAN, T_PLUME, T_URCHIN, T_URCHIN, T_ANEMONE, T_VASE, T_FINGER };
            const auto around = [&]( double x, double z, double r0, double r1, int type, int layer, double allow )
            {
                const double a = rng.next() * TAU, r = r0 + ( r1 - r0 ) * rng.next();
                const double px = x + std::cos( a ) * r, pz = z + std::sin( a ) * r;
                if ( inPier( px, pz ) || -T.heightAt( px, pz ) < 0.45 ) return false;
                if ( !suits( type, -T.heightAt( px, pz ) ) ) return false;
                return place( type, px, pz, layer, allow, false );
            };
            const int tries = (int)std::floor( W * H / 7 );
            for ( int i = 0; i < tries; i ++ )
            {
                const double x = BAY_X0 + rng.next() * W, z = BAY_Z0 + rng.next() * H;
                const double dens = density( x, z );
                if ( dens <= 0 || rng.next() > std::pow( dens, 0.7 ) ) continue;
                const double depth = -T.heightAt( x, z );
                const bool rocky = n2.fbm( x / 22 + 3.3, z / 22 - 5.7, 2 ) > -0.12 || depth < 2.4;
                if ( rocky )
                {
                    const double pick = rng.next();
                    const int name = pick < 0.45 ? T_BAY_ROCK : ( pick < 0.65 ? T_BAY_SLAB : T_BAY_BOULDER );
                    if ( !place( name, x, z, 0, 0.35, true ) ) continue;
                    const int k = 1 + (int)std::floor( rng.next() * 4 * dens + rng.next() * 2 );
                    for ( int j = 0; j < k; j ++ ) around( x, z, 0.8, 3.5, T_BAY_BOULDER, 0, 0.4 );
                    const int nr = 2 + (int)std::floor( rng.next() * 3 );
                    for ( int j = 0; j < nr; j ++ ) around( x, z, 1.0, 4.5, T_RUBBLE, 2, 0.5 );
                    const int life = (int)std::floor( ( 1 + rng.next() * 5 ) * std::min( 1.0, depth / 3 ) );
                    for ( int j = 0; j < life; j ++ )
                        around( x, z, 0.0, 2.2, colonies[ (size_t)std::floor( rng.next() * 16 ) ], 1, 0.3 );
                }
                else if ( depth > 2.4 )
                {
                    const int k = 3 + (int)std::floor( rng.next() * 7 );
                    for ( int j = 0; j < k; j ++ ) around( x, z, 0, 1.2 + k * 0.35, T_MEADOW, 3, 0.45 );
                    for ( int j = 0; j < 2; j ++ )
                        if ( rng.next() < 0.6 ) around( x, z, 0.5, 3, rng.next() < 0.7 ? T_HALIMEDA : T_PENICILLUS, 2, 0.3 );
                    if ( rng.next() < 0.5 ) around( x, z, 0.5, 3, rng.next() < 0.6 ? T_CUCUMBER : T_CONCH, 2, 0.3 );
                }
            }
            // isolated coral heads and sponges on open sand
            for ( int i = 0, n1 = (int)std::floor( W * H / 16 ); i < n1; i ++ )
            {
                const double x = BAY_X0 + rng.next() * W, z = BAY_Z0 + rng.next() * H;
                const double dens = density( x, z );
                if ( dens <= 0 || rng.next() > dens * 0.5 ) continue;
                const TypeId list[7] = { T_BRAIN, T_STARLET, T_KNOBBY, T_BRAIN_WIDE, T_TUBE, T_FINGER, T_STAGHORN };
                const int name = list[ (size_t)std::floor( rng.next() * 7 ) ];
                if ( !suits( name, -T.heightAt( x, z ) ) ) continue;
                place( name, x, z, 1, 0.3, true );
            }
            // the shallow strip along the beaches (0.45 - 3.2 m)
            for ( int i = 0, n4 = (int)std::floor( W * H / 2.5 ); i < n4; i ++ )
            {
                const double x = BAY_X0 + rng.next() * W, z = BAY_Z0 + rng.next() * H;
                const double d = -T.heightAt( x, z );
                if ( d < 0.45 || d > 3.2 || inPier( x, z ) ) continue;
                if ( x > x0 && x < x1 && z > z0 && z < z1 )
                {
                    habitatCached( x, z, hab );
                    if ( hab.f > 0.1 ) continue;
                }
                const double cl = smoothstep( 0.02, 0.38, n2.fbm( x / 18 - 31.7, z / 18 + 12.9, 3 ) + 0.25 * n.fbm( x / 6 + 5.5, z / 6 - 1.1, 2 ) );
                if ( rng.next() > cl * 0.9 ) continue;
                const double r = rng.next();
                if ( r < 0.22 )
                {
                    if ( place( T_SHORE_ROCK, x, z, 0, 0.3, true ) )
                    {
                        for ( int j = 0, jn = 1 + (int)std::floor( rng.next() * 3 ); j < jn; j ++ ) around( x, z, 0.8, 2.8, T_BAY_BOULDER, 0, 0.4 );
                        if ( rng.next() < 0.6 ) around( x, z, 0.6, 3, T_RUBBLE, 2, 0.5 );
                        if ( d > 1.2 && rng.next() < 0.5 ) around( x, z, 0, 1.6, rng.next() < 0.5 ? T_URCHIN : T_KNOBBY, 1, 0.3 );
                    }
                }
                else if ( r < 0.45 )
                {
                    for ( int j = 0, jn = 2 + (int)std::floor( rng.next() * 3 ); j < jn; j ++ ) around( x, z, 0, 2.2, T_BAY_BOULDER, 0, 0.4 );
                }
                else if ( r < 0.65 )
                {
                    for ( int j = 0, jn = 2 + (int)std::floor( rng.next() * 3 ); j < jn; j ++ ) around( x, z, 0, 2.5, T_RUBBLE, 2, 0.5 );
                    if ( rng.next() < 0.5 ) around( x, z, 0, 2, rng.next() < 0.5 ? T_CONCH : T_STARFISH, 2, 0.3 );
                }
                else if ( r < 0.78 )
                {
                    around( x, z, 0, 1, rng.next() < 0.4 ? T_CONCH : ( rng.next() < 0.5 ? T_STARFISH : T_URCHIN ), 2, 0.3 );
                }
                else if ( r < 0.9 )
                {
                    if ( d > 1.1 )
                    {
                        const TypeId l4[4] = { T_BRAIN, T_STARLET, T_KNOBBY, T_KNOBBY };
                        for ( int j = 0, jn = 1 + (int)std::floor( rng.next() * 2 ); j < jn; j ++ )
                            around( x, z, 0, 1.4, l4[ (size_t)std::floor( rng.next() * 4 ) ], 1, 0.3 );
                    }
                    if ( d > 1.5 && rng.next() < 0.4 ) around( x, z, 0.5, 2, rng.next() < 0.6 ? T_TUBE : T_ROPE, 1, 0.3 );
                }
                else if ( d > 2.4 )
                {
                    for ( int j = 0, jn = 3 + (int)std::floor( rng.next() * 3 ); j < jn; j ++ ) around( x, z, 0, 1.8, T_MEADOW, 3, 0.45 );
                    if ( rng.next() < 0.5 ) around( x, z, 0.5, 2, T_HALIMEDA, 2, 0.3 );
                }
                else around( x, z, 0, 1.2, rng.next() < 0.5 ? T_HALIMEDA : T_PENICILLUS, 2, 0.3 );
            }
            // small life on the sand
            for ( int i = 0, n3 = (int)std::floor( W * H / 4 ); i < n3; i ++ )
            {
                const double x = BAY_X0 + rng.next() * W, z = BAY_Z0 + rng.next() * H;
                const double dens = density( x, z );
                if ( dens <= 0 || rng.next() > std::sqrt( dens ) * 0.22 ) continue;
                const double r = rng.next();
                const int name = r < 0.3 ? T_STARFISH : ( r < 0.5 ? T_CUCUMBER : ( r < 0.62 ? T_CONCH : ( r < 0.8 ? T_URCHIN : T_RUBBLE ) ) );
                place( name, x, z, 2, 0.3, name != T_URCHIN );
            }
        }

        // Seagrass meadows: patches of turtle and manatee grass on the terrain's meadow mask.
        void placeMeadows()
        {
            const TerrainView& T = terrain;
            if ( !T.seagrass || T.seagrass->empty() ) return;
            const int res = T.res;
            const auto mask = [&]( double x, double z )
            {
                const int gi = (int)std::floor( x - T.origin ), gj = (int)std::floor( z - T.origin );
                if ( gi < 0 || gj < 0 || gi >= res || gj >= res ) return 0.0;
                return ( *T.seagrass )[ (size_t)gj * res + gi ] / 255.0;
            };
            Habitat hab;
            const double step = 1.5;
            for ( double z = -40; z < 210; z += step ) for ( double x = -210; x < 130; x += step )
            {
                const double px = x + ( rng.next() - 0.5 ) * step, pz = z + ( rng.next() - 0.5 ) * step;
                const double r = rng.next(), r2 = rng.next();
                const double depth = -T.heightAt( px, pz );
                if ( depth < 2.0 || depth > 11 ) continue;
                const double g = smoothstep( 0.2, 0.65, mask( px, pz ) ) * smoothstep( 2.0, 2.8, depth ) * ( 1 - smoothstep( 9, 11, depth ) );
                const double bed = smoothstep( 0.02, 0.3, noise.fbm( px / 24 + 5.3, pz / 24 - 9.1, 3 ) ) * smoothstep( 3.0, 3.8, depth ) * ( 1 - smoothstep( 7, 9, depth ) );
                const double pier = ( std::abs( px - PIER_X ) < 4 && pz < PIER_ZEND + 3 ) ? 0 : 1;
                const double dens = std::max( g, bed * 0.9 ) * pier * ( 0.75 + 0.25 * noise2.noise( px / 5, pz / 5 ) );
                if ( r > dens ) continue;
                if ( structureAt( px, pz ) > T.heightAt( px, pz ) + 0.05 ) continue;
                if ( px > x0 && px < x1 && pz > z0 && pz < z1 )
                {
                    habitat( px, pz, hab );
                    if ( hab.f > 0.15 ) continue;
                }
                place( T_MEADOW, px, pz, 3, 0.45, true );
                if ( r2 < 0.07 )
                {
                    const int name = r2 < 0.045 ? T_HALIMEDA : ( r2 < 0.062 ? T_PENICILLUS : T_URCHIN );
                    place( name, px + ( rng.next() - 0.5 ) * 1.2, pz + ( rng.next() - 0.5 ) * 1.2, 2, 0.3, true );
                }
            }
        }

        // M2 Wave9: back-reef dark seagrass mats + dark turf patch heads in the two foregrounds
        // that look straight down onto the shallow shelf:
        //   * the pier (ref (75,4,-10), looking SE): the refracted bed it sees is the shelf at
        //     ref x 60..94, z -3..22 (depth 1.8-3.6 m). The reference there is ~500 bay items
        //     (bayBoulder / rubble / bayRock / baySlab + 54 meadow patches) covering the sand in
        //     ragged clumps about 2-4 m across; in ref-pier that reads as the dark olive blobs
        //     (ref luma <110 where item coverage >= 4; bright sand elsewhere).
        //   * the waterline (ref (5,0.02,-10), looking S): the near bed 1-3 m in front of the
        //     camera, ref x 0..16, z -9.5..5, where the reference's dark blobs are the shoreRock /
        //     bayBoulder / rubble cluster at (5..11, -9..-2).
        // A jittered 1.15 m grid with a two-scale ragged clump mask and the reference's own
        // near-pier / shallow-shelf bias: mats cluster on the sandy shelf and leave open sand
        // between the clumps (the reference's "ragged edges / open sand between the patches").
        // Occupancy layer 3 (meadow) with a low allow so the mats may overlap each other a little
        // (dense beds) while staying off the pier; T_REEFMEADOW / T_PATCHHEAD are baked into the
        // existing bay foreground layer (BAKE_BAY x -25..95, z -25..75).
        void placeReefMeadow()
        {
            const TerrainView& T = terrain;
            struct Zone { double x0, x1, z0, z1, dens; };
            // Pier only: the waterline camera sits 2 cm above the surface and is a split
            // above/below view in the port; dark mats on its near bed turned the whole lower half
            // black (waterline 46.3 -> 49.0), while the reference's waterline dark patches are
            // seen through the surface from above (small, not half a frame). That view is left to
            // the existing bay scatter.
            const Zone zones[1] = { { 65.0, 92.5, 1.5, 17.5, 0.86 } };
            const int zoneCount = (int)( sizeof( zones ) / sizeof( zones[0] ) );
            for ( int zi = 0; zi < zoneCount; zi ++ )
            {
                const Zone& Z = zones[ zi ];
                for ( double z = Z.z0; z < Z.z1; z += 1.0 )
                for ( double x = Z.x0; x < Z.x1; x += 1.0 )
                {
                    const double px = x + ( rng.next() - 0.5 ) * 1.0, pz = z + ( rng.next() - 0.5 ) * 1.0;
                    const double r = rng.next(), r2 = rng.next();
                    const double d = -T.heightAt( px, pz );
                    if ( d < 1.45 || d > 4.4 ) continue;
                    if ( ( std::abs( px - PIER_X ) < 3.2 && pz > PIER_ZSTART - 2 && pz < PIER_ZEND + 1 )
                      || ( std::abs( px - PIER_X ) < PIER_HEADW / 2 + 1.5
                           && pz > PIER_ZEND - PIER_HEADD - 1.5 && pz < PIER_ZEND + 1.5 ) )
                        continue;
                    // ragged clumps: 3-4 m beds with 1-2 m open-sand gaps (fbm is centred on 0)
                    const double cl = smoothstep( -0.38, 0.10, noise.fbm( px / 3.6 + 21.7, pz / 3.6 - 6.4, 2 )
                                               + 0.35 * noise2.fbm( px / 1.7 - 5.2, pz / 1.7 + 9.3, 2 ) );
                    // The pier's dark bed is the shelf 5-10 m ahead of the camera (flat-surface ray
                    // mapping: ref x 69..86, z 5..14); the water immediately in front (z < 1) is
                    // bright open sand in ref-pier, so the mats thin out there to a few specks.
                    const double core = 0.10 + 0.95 * std::exp( -( ( px - 78.0 ) * ( px - 78.0 ) ) / 180.0
                                                                - ( ( pz - 9.0 ) * ( pz - 9.0 ) ) / 42.0 );
                    // the reference's own shelf weighting: denser near the pier head (nearPier)
                    const double dp = px - PIER_X;
                    const double nearPier = std::exp( -( dp * dp ) / ( 2 * 16 * 16 ) );
                    const double w = Z.dens * cl * core * ( 0.80 + 0.20 * nearPier )
                                   * ( 0.82 + 0.18 * noise2.noise( px / 5.0, pz / 5.0 ) );
                    if ( r > w ) continue;
                    if ( r2 < 0.12 ) place( T_PATCHHEAD, px, pz, 3, 0.34, true );
                    else place( T_REEFMEADOW, px, pz, 3, 0.42, true );
                }
            }
        }

        // ---- models -----------------------------------------------------------
        void buildKinds()
        {
            int seed = 1;
            for ( const ModelDef& M : modelTable() )
            {
                std::vector<Kind>& list = kinds[ M.soft ? 1 : 0 ];
                const int modelIdx = (int)( &M - modelTable().data() );
                for ( int v = 0; v < M.variants; v ++ )
                {
                    const uint32_t s = (uint32_t)seed ++ * 7919u;
                    const int kind0 = (int)list.size();
                    Geo geo0;
                    for ( int l = 0; l < M.lods; l ++ )
                    {
                        Mulberry32 r( s );
                        Geo g = M.gen( r, l );
                        if ( l == 0 ) geo0 = g;
                        Kind k; k.geo = std::move( g ); k.type = modelIdx; k.lod = l;
                        list.push_back( std::move( k ) );
                    }
                    Variant model;
                    model.kind0 = kind0; model.lods = M.lods; model.proxy = -1; model.stamp = kind0 + M.lods - 1;
                    model.radius = geo0.radius; model.top = geo0.top;
                    if ( M.shadow )
                    {
                        model.proxy = (int)list.size();
                        Kind k; k.geo = list[ (size_t)( kind0 + M.lods - 1 ) ].geo; k.type = modelIdx; k.lod = -1;
                        list.push_back( std::move( k ) );
                    }
                    variants[ modelIdx ].push_back( model );
                }
            }
        }

        // Distance (whole meters) beyond which an instance isn't drawn.
        int drawDistance( const Item& it ) const
        {
            const TypeDef& t = typeTable()[ (size_t)it.type ];
            const double cap = it.which == 1 ? 40.0 : ( ( t.farDraw || it.radius > 0.5 ) ? 110.0 : 45.0 );
            return (int)std::floor( std::min( cap, t.lod[ t.lodN - 1 ] * it.radius ) );
        }

        // Per-instance culling data (Reef.buildCells).
        void finishItems()
        {
            for ( int which = 0; which < 2; which ++ )
            for ( Item& it : items[ which ] )
            {
                const TypeDef& t = typeTable()[ (size_t)it.type ];
                const double r = it.radius;
                it.range = drawDistance( it );
                it.d0 = t.lod[ 0 ] * r;
                it.d1 = t.lod[ 1 ] * r;
                it.d2 = ( t.lodN == 4 ) ? t.lod[ 2 ] * r : std::numeric_limits<double>::infinity();
                it.dmax = it.range;
            }
        }

        // ---- the bake ---------------------------------------------------------
        // 64^3 tileable noise volume (ReefNoise.js createNoiseVolume) and its trilinear
        // repeat-sampling, used to bake the per-colony mottling of the surface colour.
        struct NoiseVolume
        {
            static constexpr int N = 64, CELLS = 8, CH = 4;
            std::vector<unsigned char> data;
            NoiseVolume()
            {
                Mulberry32 r( 90210u );
                const int n = CELLS, n3 = n * n * n;
                data.assign( (size_t)N * N * N * CH, 0 );
                const auto fade = []( double t ) { return t * t * t * ( t * ( t * 6 - 15 ) + 10 ); };
                std::array<int, N> i0, i1;
                std::array<float, N> fr, fw;
                for ( int x = 0; x < N; x ++ )
                {
                    const double p = ( x + 0.5 ) * n / N;
                    const int i = (int)std::floor( p );
                    i0[ x ] = i % n; i1[ x ] = ( i + 1 ) % n;
                    fr[ x ] = (float)( p - i ); fw[ x ] = (float)fade( p - i );
                }
                std::vector<float> gx( (size_t)n3 ), gy( (size_t)n3 ), gz( (size_t)n3 );
                for ( int ch = 0; ch < CH; ch ++ )
                {
                    for ( int k = 0; k < n3; k ++ )
                    {
                        const double z = r.next() * 2 - 1, a = r.next() * PI * 2, rr = std::sqrt( 1 - z * z );
                        gx[ (size_t)k ] = (float)( rr * std::cos( a ) );
                        gy[ (size_t)k ] = (float)( rr * std::sin( a ) );
                        gz[ (size_t)k ] = (float)z;
                    }
                    const auto dot3 = [&]( int ix, int iy, int iz, double x, double y, double z )
                    {
                        const size_t k = ( (size_t)iz * n + iy ) * n + ix;
                        return (double)gx[ k ] * x + (double)gy[ k ] * y + (double)gz[ k ] * z;
                    };
                    for ( int z = 0; z < N; z ++ )
                    {
                        const int z0 = i0[ z ], z1 = i1[ z ];
                        const double fz = fr[ z ], wz = fw[ z ];
                        for ( int y = 0; y < N; y ++ )
                        {
                            const int y0 = i0[ y ], y1 = i1[ y ];
                            const double fy = fr[ y ], wy = fw[ y ];
                            for ( int x = 0; x < N; x ++ )
                            {
                                const int x0 = i0[ x ], x1 = i1[ x ];
                                const double fx = fr[ x ], wx = fw[ x ];
                                const double a = dot3( x0, y0, z0, fx, fy, fz ), b = dot3( x1, y0, z0, fx - 1, fy, fz );
                                const double c = dot3( x0, y1, z0, fx, fy - 1, fz ), d = dot3( x1, y1, z0, fx - 1, fy - 1, fz );
                                const double e = dot3( x0, y0, z1, fx, fy, fz - 1 ), f = dot3( x1, y0, z1, fx - 1, fy, fz - 1 );
                                const double g = dot3( x0, y1, z1, fx, fy - 1, fz - 1 ), h = dot3( x1, y1, z1, fx - 1, fy - 1, fz - 1 );
                                const double ab = a + ( b - a ) * wx, cd = c + ( d - c ) * wx;
                                const double ef = e + ( f - e ) * wx, gh = g + ( h - g ) * wx;
                                const double lo = ab + ( cd - ab ) * wy, hi = ef + ( gh - ef ) * wy;
                                const double v = lo + ( hi - lo ) * wz;
                                int q = (int)jsRound( ( v * 0.55 + 0.5 ) * 255 );
                                if ( q < 0 ) q = 0; if ( q > 255 ) q = 255;
                                data[ ( ( (size_t)z * N + y ) * N + x ) * 4 + ch ] = (unsigned char)q;
                            }
                        }
                    }
                }
            }
            void sample( double x, double y, double z, double out[4] ) const
            {
                const double tx = x * N, ty = y * N, tz = z * N;
                const double fx = tx - std::floor( tx ), fy = ty - std::floor( ty ), fz = tz - std::floor( tz );
                const int i0x = ( ( (int)std::floor( tx ) % N ) + N ) % N, i0y = ( ( (int)std::floor( ty ) % N ) + N ) % N;
                const int i0z = ( ( (int)std::floor( tz ) % N ) + N ) % N;
                const int i1x = ( i0x + 1 ) % N, i1y = ( i0y + 1 ) % N, i1z = ( i0z + 1 ) % N;
                const auto g = [&]( int i, int j, int k, double o[4] )
                {
                    const size_t b = ( ( (size_t)k * N + j ) * N + i ) * 4;
                    for ( int c = 0; c < 4; c ++ ) o[ c ] = data[ b + c ];
                };
                double v000[4], v100[4], v010[4], v110[4], v001[4], v101[4], v011[4], v111[4];
                g( i0x, i0y, i0z, v000 ); g( i1x, i0y, i0z, v100 ); g( i0x, i1y, i0z, v010 ); g( i1x, i1y, i0z, v110 );
                g( i0x, i0y, i1z, v001 ); g( i1x, i0y, i1z, v101 ); g( i0x, i1y, i1z, v011 ); g( i1x, i1y, i1z, v111 );
                for ( int c = 0; c < 4; c ++ )
                {
                    const double a0 = v000[ c ] + ( v100[ c ] - v000[ c ] ) * fx, a1 = v010[ c ] + ( v110[ c ] - v010[ c ] ) * fx;
                    const double a2 = v001[ c ] + ( v101[ c ] - v001[ c ] ) * fx, a3 = v011[ c ] + ( v111[ c ] - v011[ c ] ) * fx;
                    const double b0 = a0 + ( a1 - a0 ) * fy, b1 = a2 + ( a3 - a2 ) * fy;
                    out[ c ] = ( ( b0 + ( b1 - b0 ) * fz ) / 255 - 0.5 ) * 2.55;
                }
            }
        };

        static void hexLin( int h, double out[3] )
        {
            out[0] = std::pow( ( ( h >> 16 ) & 255 ) / 255.0, 2.2 );
            out[1] = std::pow( ( ( h >> 8 ) & 255 ) / 255.0, 2.2 );
            out[2] = std::pow( ( h & 255 ) / 255.0, 2.2 );
        }
        // The reference HARD_SURFACE branch at the distant-pixel limit (see the JS harness).
        static void bakeAlbedo( int c1H, int c2H, int stype, double t, double ao, double part, double rnd,
                                const double A[4], const double B[4], double up, double out[3] )
        {
            double c1[3], c2[3]; hexLin( c1H, c1 ); hexLin( c2H, c2 );
            const double k = A[0] * 0.18, bf = 1 + B[0] * 0.12;
            double base[3] = { c1[0] * ( 1 + k ) * bf, c1[1] * ( 1 + k * 0.5 ) * bf, c1[2] * ( 1 - k * 0.5 ) * bf };
            const auto mix3 = []( const double a[3], const double b[3], double w, double o[3] )
            { for ( int i = 0; i < 3; i ++ ) o[ i ] = a[ i ] + ( b[ i ] - a[ i ] ) * w; };
            double c[3] = { base[0], base[1], base[2] };
            switch ( stype )
            {
            case 0:
            {
                double tA[3], tB[3], turf[3];
                hexLin( 0x6a5c44, tA ); hexLin( 0x86744e, tB );
                mix3( tA, tB, smoothstep( -0.4, 0.4, B[0] ), turf );
                mix3( base, turf, clampD( smoothstep( -0.3, 0.3, A[0] + up * 0.3 ) * 0.7, 0, 1 ), c );
                double c2s[3] = { c2[0] * 0.88, c2[1] * 0.88, c2[2] * 0.88 };
                mix3( c, c2s, 0.4 * smoothstep( 0.05, 0.3, A[1] * 0.7 + B[1] * 0.5 ), c );
                break;
            }
            case 1:
            {
                double tone[3]; mix3( base, c2, smoothstep( 0.0, 0.3, A[0] + B[0] * 0.4 ) * 0.7, tone );
                double lo[3] = { tone[0] * 0.7, tone[1] * 0.7, tone[2] * 0.7 };
                double hi[3] = { tone[0] * 1.12, tone[1] * 1.12, tone[2] * 1.12 };
                mix3( lo, hi, 0.5, c );
                break;
            }
            case 2: case 3:
            {
                const double wide = stype == 3 ? 0.08 : 0.0;
                double lo[3] = { base[0] * ( 0.85 - wide ), base[1] * ( 0.85 - wide ), base[2] * ( 0.85 - wide ) };
                double hi[3] = { base[0] * ( 1.15 + wide ), base[1] * ( 1.15 + wide ), base[2] * ( 1.15 + wide ) };
                mix3( lo, hi, 0.55, c );
                break;
            }
            case 4:
                mix3( base, c2, smoothstep( 0.1, 0.4, A[0] ) * 0.5, c );
                c[0] *= 0.9; c[1] *= 0.9; c[2] *= 0.9;
                break;
            case 5:
                mix3( base, c2, smoothstep( 0.7, 1.0, t ) * 0.6, c );
                c[0] *= 0.95 + 0.05 * B[0]; c[1] *= 0.95 + 0.05 * B[0]; c[2] *= 0.95 + 0.05 * B[0];
                break;
            case 6: mix3( base, c2, smoothstep( 0.6, 1.0, t ) * 0.6, c ); break;
            case 7: mix3( base, c2, 0.5 + 0.35 * clampD( part, 0, 1 ), c ); break;
            case 8:
            {
                const double m = 0.55 + 0.45 * part;
                double lo[3] = { base[0] * m, base[1] * m, base[2] * m };
                mix3( lo, c2, 0.6 * t, c );
                break;
            }
            case 9: mix3( base, c2, smoothstep( 0.6, 1.0, t ) * 0.5, c ); break;
            case 10:
                mix3( base, c2, smoothstep( 0.6, 1.0, t ) * 0.5, c );
                c[0] *= 0.95 + 0.05 * B[0]; c[1] *= 0.95 + 0.05 * B[0]; c[2] *= 0.95 + 0.05 * B[0];
                break;
            case 11:
                mix3( base, c2, 0.25 + 0.2 * A[0], c );
                c[0] *= 0.9 + 0.1 * A[1]; c[1] *= 0.9 + 0.1 * A[1]; c[2] *= 0.9 + 0.1 * A[1];
                break;
            case 12: c[0] = base[0]; c[1] = base[1]; c[2] = base[2]; break;
            case 13: mix3( base, c2, 0.35 + 0.35 * clampD( part, 0, 1 ), c ); break;
            case 14: mix3( c1, c2, 0.5 + 0.5 * A[0], c ); break;
            case 15: mix3( c1, c2, smoothstep( 0.7, 1.0, t ) * 0.6, c ); break;
            case 16: case 17:
                mix3( c1, c2, 0.35 + 0.3 * clampD( part, 0, 1 ), c );
                c[0] *= 0.85 + 0.25 * rnd; c[1] *= 0.85 + 0.25 * rnd; c[2] *= 0.85 + 0.25 * rnd;
                break;
            case 18: mix3( base, c2, 0.35 + 0.4 * clampD( part, 0, 1 ), c ); break;
            case 19: mix3( base, c2, 0.3 + 0.2 * A[0], c ); break;
            case 20: mix3( base, c2, 0.25 + 0.2 * clampD( part, 0, 1 ), c ); break;
            default: break;
            }
            const double aoK = 0.6 + 0.4 * clampD( ao, 0, 1 );
            out[0] = c[0] * aoK; out[1] = c[1] * aoK; out[2] = c[2] * aoK;
        }

        // ---- fish floor grid -------------------------------------------------------------
        // fish.inc (twFishFloor / twFishLoad) reads this byte stream:
        //   0  char[6] "TWHF01"           (only the first 6 bytes are compared)
        //   8  float   x0                 reference-frame x of grid node (0, 0)
        //   12 float   z0                 reference-frame z of grid node (0, 0)
        //   16 uint32  W                  nodes along x
        //   20 uint32  H                  nodes along z
        //   24 float   cell               node spacing (m)
        //   28 4 bytes pad
        //   32 W*H float32 heights, row-major, h[j*W + i] = node (i, j), metres above sea level
        // The sampler maps the port's local (x, y) back to the reference frame rx = -x, rz = y,
        // takes fi = (rx - x0)/cell, fj = (rz - z0)/cell, bilinearly interpolates inside
        // [0, W-1] x [0, H-1], and uses max(terrain seabed, grid). So the grid only has to carry
        // the top of the solid reef framework -- which is exactly the height field Reef.js keeps
        // for its own fish (Reef.floorHeightAt -> groundAt), already rasterized here from every
        // placed solid instance's lowest-LOD triangles (per 0.25 m cell, max height). Cells with
        // no framework are HF_EMPTY, far below any seabed, so the max() falls back to the terrain.
        static constexpr double HF_X0 = -160.0, HF_Z0 = -24.0, HF_CELL_OUT = 0.25;
        static constexpr int HF_W = 640, HF_H = 640;   // 160 m x 160 m, covers the reef + margin
        static constexpr float HF_EMPTY = -1000.0f;

        void buildHeightFieldGrid( std::vector<unsigned char>& out ) const
        {
            out.assign( 32 + (size_t)HF_W * HF_H * 4, 0 );
            std::memcpy( out.data(), "TWHF01", 6 );
            const float x0f = (float)HF_X0, z0f = (float)HF_Z0, cellf = (float)HF_CELL_OUT;
            const uint32_t w = (uint32_t)HF_W, h = (uint32_t)HF_H;
            std::memcpy( out.data() + 8, &x0f, 4 );
            std::memcpy( out.data() + 12, &z0f, 4 );
            std::memcpy( out.data() + 16, &w, 4 );
            std::memcpy( out.data() + 20, &h, 4 );
            std::memcpy( out.data() + 24, &cellf, 4 );
            for ( int j = 0; j < HF_H; j ++ )
                for ( int i = 0; i < HF_W; i ++ )
                {
                    const double x = HF_X0 + i * HF_CELL_OUT, z = HF_Z0 + j * HF_CELL_OUT;
                    const int64_t k = hfIndex( x, z );
                    // the reef height field starts at -infinity; never write that out (a bilinear
                    // fetch next to it would become NaN), use the empty sentinel instead
                    float v = ( k >= 0 ) ? hf[ (size_t)k ] : HF_EMPTY;
                    if ( !( v > HF_EMPTY + 1.0f ) ) v = HF_EMPTY;
                    std::memcpy( out.data() + 32 + ( (size_t)j * HF_W + i ) * 4, &v, 4 );
                }
        }

        struct KindStat { int which, index, lod, type; long nv, nt; double sum[4]; };
        struct BakedRef { int which, item, kind; long v0; };

        // Reef.cull() at the review camera: pick the baked instances and their LOD.
        // extended = false reproduces the original single-camera bake exactly (the oracle that
        // tools/reef_check.cpp compares against reference/tools_gen_reef.mjs); extended = true adds
        // the bay-foreground layer (see BAKE_BAY_* above) for the above-water views.
        void bake( std::vector<unsigned char>& out, std::vector<KindStat>& stats,
                   int& nChunkOut, long& nvOut, long& ntOut, long& nBakedOut,
                   long* nBaseOut = 0, bool extended = true )
        {
            // ---- the bake camera (reference bench `underwater` review camera)
            const double yaw = BAKE_YAW, pitch = BAKE_PITCH, cp = std::cos( pitch ), sp = std::sin( pitch );
            const V3 EYE( BAKE_EYE_X, BAKE_EYE_Y, BAKE_EYE_Z );
            const V3 F( -std::sin( yaw ) * cp, sp, -std::cos( yaw ) * cp );
            const V3 R( std::cos( yaw ), 0, -std::sin( yaw ) );
            V3 U; U.crossVectors( R, F ).normalize();
            const double halfV = BAKE_FOV / 2, halfH = std::atan( std::tan( halfV ) * BAKE_ASPECT );
            const double sv = std::sin( halfV ), cv = std::cos( halfV ), sh = std::sin( halfH ), ch = std::cos( halfH );
            struct Plane { V3 n; double d; };
            Plane planes[4];
            {
                const V3 c[4] = {
                    V3( F.x * sh - R.x * ch, F.y * sh - R.y * ch, F.z * sh - R.z * ch ),
                    V3( F.x * sh + R.x * ch, F.y * sh + R.y * ch, F.z * sh + R.z * ch ),
                    V3( F.x * sv + U.x * cv, F.y * sv + U.y * cv, F.z * sv + U.z * cv ),
                    V3( F.x * sv - U.x * cv, F.y * sv - U.y * cv, F.z * sv - U.z * cv )
                };
                for ( int i = 0; i < 4; i ++ )
                {
                    planes[ i ].n = c[ i ].clone().normalize();
                    planes[ i ].d = -planes[ i ].n.dot( EYE );
                }
            }
            const auto boxInFrustum = [&]( double mnx, double mny, double mnz, double mxx, double mxy, double mxz )
            {
                for ( int i = 0; i < 4; i ++ )
                {
                    const V3& n = planes[ i ].n;
                    const double px = n.x > 0 ? mxx : mnx, py = n.y > 0 ? mxy : mny, pz = n.z > 0 ? mxz : mnz;
                    if ( n.x * px + n.y * py + n.z * pz + planes[ i ].d < 0 ) return false;
                }
                return true;
            };

            // ---- per-kind diagnostics (vertex/triangle counts + checksums)
            stats.clear();
            for ( int which = 0; which < 2; which ++ )
            {
                for ( size_t k = 0; k < kinds[ which ].size(); k ++ )
                {
                    const Kind& K = kinds[ which ][ k ];
                    KindStat s;
                    s.which = which; s.index = (int)k; s.lod = K.lod; s.type = K.type;
                    s.nv = K.geo.nv(); s.nt = K.geo.nt();
                    for ( int c = 0; c < 4; c ++ ) s.sum[ c ] = 0;
                    for ( int v = 0; v < s.nv; v ++ )
                    {
                        s.sum[0] += K.geo.pos[ (size_t)v * 3 ];
                        s.sum[1] += K.geo.pos[ (size_t)v * 3 + 1 ];
                        s.sum[2] += K.geo.pos[ (size_t)v * 3 + 2 ];
                        s.sum[3] += K.geo.dat[ (size_t)v * 4 ] + K.geo.dat[ (size_t)v * 4 + 1 ]
                                   + K.geo.dat[ (size_t)v * 4 + 2 ] + K.geo.dat[ (size_t)v * 4 + 3 ];
                    }
                    stats.push_back( s );
                }
            }

            // ---- pass A: the instance list and its vertex budget
            std::vector<BakedRef> baked;
            long totalVerts = 0, totalTris = 0, nBase = 0;
            const double turn = extended ? BAKE_TURN : 24.0;
            for ( int which = 0; which < 2; which ++ )
            {
                const std::vector<Item>& list = items[ which ];
                for ( int i = 0; i < (int)list.size(); i ++ )
                {
                    const Item& it = list[ (size_t)i ];
                    const double r = it.radius;
                    const double dy = it.y + r * 0.4;
                    const double dx = it.x - EYE.x, ddy = dy - EYE.y, dz = it.z - EYE.z;
                    const double d = std::sqrt( dx * dx + ddy * ddy + dz * dz );
                    const double dm = std::min( it.dmax, BAKE_RANGE );
                    const bool isNear = d <= turn;
                    int lod = -1;
                    bool reviewSel = false;
                    if ( d <= dm || isNear )
                    {
                        bool inView = isNear;
                        if ( !inView )
                        {
                            const double pad = r + 1;
                            inView = boxInFrustum( it.x - pad, dy - r - 0.5, it.z - pad,
                                                   it.x + pad, dy + r + 0.5, it.z + pad );
                        }
                        if ( inView )
                        {
                            lod = std::min( d < it.d0 ? 0 : ( d < it.d1 ? 1 : ( d < it.d2 ? 2 : 3 ) ), it.lods - 1 );
                            reviewSel = true;
                        }
                    }
                    if ( lod < 0 && extended
                         && it.x >= BAKE_BAY_X0 && it.x <= BAKE_BAY_X1
                         && it.z >= BAKE_BAY_Z0 && it.z <= BAKE_BAY_Z1 )
                        lod = it.lods - 1;          // bay foreground layer: lowest LOD, any distance
                    if ( lod < 0 ) continue;
                    if ( reviewSel ) nBase ++;
                    const int kind = it.kind0 + lod;
                    BakedRef b; b.which = which; b.item = i; b.kind = kind; b.v0 = totalVerts;
                    baked.push_back( b );
                    totalVerts += kinds[ which ][ (size_t)kind ].geo.nv();
                    totalTris += kinds[ which ][ (size_t)kind ].geo.nt();
                }
            }
            nBakedOut = (long)baked.size();
            if ( nBaseOut ) *nBaseOut = nBase;

            // ---- pass B: vertices (instance order) and per-chunk index buffers
            std::vector<float> verts( (size_t)totalVerts * 13 );
            std::map<std::pair<int, int>, std::vector<uint32_t>> chunks;
            NoiseVolume vol;
            long vi = 0;
            for ( const BakedRef& b : baked )
            {
                const Item& it = items[ b.which ][ (size_t)b.item ];
                const Geo& g = kinds[ b.which ][ (size_t)b.kind ].geo;
                const int surf = typeTable()[ (size_t)it.type ].surface;
                const double s = it.s, sx = it.sx, sy = it.sy, sz = it.sz;
                const int cvx = (int)std::floor( ( -it.x ) / BAKE_CHUNK );
                const int cvy = (int)std::floor( it.z / BAKE_CHUNK );
                std::vector<uint32_t>& idx = chunks[ std::make_pair( cvx, cvy ) ];
                const int nv = g.nv();
                for ( int v = 0; v < nv; v ++ )
                {
                    const double lx = g.pos[ (size_t)v * 3 ], ly = g.pos[ (size_t)v * 3 + 1 ], lz = g.pos[ (size_t)v * 3 + 2 ];
                    const double d0 = g.dat[ (size_t)v * 4 ], d1 = g.dat[ (size_t)v * 4 + 1 ];
                    const double d2 = g.dat[ (size_t)v * 4 + 2 ], d3 = g.dat[ (size_t)v * 4 + 3 ];
                    double px = lx * sx * s, py = ly * sy * s, pz = lz * sz * s;
                    const double locX = px, locY = py, locZ = pz;
                    if ( it.flex < 0 )
                    {
                        const double wx = lx * 3.1 + it.seed * 17, wy = ly * 3.1 + it.seed * 17, wz = lz * 3.1 + it.seed * 17;
                        const double amp = -it.flex * s * ( d0 * 0.8 + 0.2 );
                        px += std::sin( wy * 1.7 + wz ) * amp;
                        py += std::sin( wz * 1.3 + wx * 1.1 ) * 0.6 * amp;
                        pz += std::sin( wx * 1.9 + wy * 0.7 ) * amp;
                    }
                    const V3 w = it.q.rotate( V3( px, py, pz ) );
                    const V3 nIn = it.q.rotate( V3( g.nrm[ (size_t)v * 3 ] / ( sx * s ),
                                                  g.nrm[ (size_t)v * 3 + 1 ] / ( sy * s ),
                                                  g.nrm[ (size_t)v * 3 + 2 ] / ( sz * s ) ) );
                    const double nl = std::sqrt( nIn.x * nIn.x + nIn.y * nIn.y + nIn.z * nIn.z );
                    const double il = nl != 0 ? 1.0 / nl : 1.0;
                    const double up = std::max( 0.0, nIn.y * il );
                    const double Pn[3] = { locX + it.seed * 17, locY + it.seed * 17, locZ + it.seed * 17 };
                    double A[4], B[4];
                    vol.sample( Pn[0] * 0.4, Pn[1] * 0.4, Pn[2] * 0.4, A );
                    vol.sample( Pn[0] * 1.25 + 0.37, Pn[1] * 1.25 + 0.37, Pn[2] * 1.25 + 0.37, B );
                    double alb[3];
                    bakeAlbedo( it.c1, it.c2, surf, d0, d1, d2, d3, A, B, up, alb );
                    const double wx3 = w.x + it.x, wy3 = w.y + it.y, wz3 = w.z + it.z;
                    const size_t o = (size_t)vi * 13;
                    // reference -> port frame: local = (-x, z, y)
                    verts[ o ] = (float)( -wx3 ); verts[ o + 1 ] = (float)wz3; verts[ o + 2 ] = (float)wy3;
                    verts[ o + 3 ] = (float)( -nIn.x * il ); verts[ o + 4 ] = (float)( nIn.z * il ); verts[ o + 5 ] = (float)( nIn.y * il );
                    verts[ o + 6 ] = (float)alb[0]; verts[ o + 7 ] = (float)alb[1]; verts[ o + 8 ] = (float)alb[2];
                    verts[ o + 9 ] = (float)d0; verts[ o + 10 ] = (float)d1; verts[ o + 11 ] = (float)surf;
                    verts[ o + 12 ] = (float)it.seed;
                    vi ++;
                }
                for ( int t = 0; t < g.nt() * 3; t ++ ) idx.push_back( (uint32_t)( b.v0 + g.idx[ (size_t)t ] ) );
            }
            if ( vi != totalVerts ) { totalVerts = vi; }

            // ---- chunk table: (ix, iy) order, index buffers concatenated in that order
            struct ChunkOut { int ix, iy; uint32_t start, count; float cx, cy, cz, rad; };
            std::vector<ChunkOut> chunkList;
            chunkList.reserve( chunks.size() );
            uint32_t cursor = 0;
            double bmin[3] = { 1e30, 1e30, 1e30 }, bmax[3] = { -1e30, -1e30, -1e30 };
            for ( int i = 0; i < (int)totalVerts; i ++ )
                for ( int c = 0; c < 3; c ++ )
                {
                    const double v = verts[ (size_t)i * 13 + c ];
                    bmin[ c ] = std::min( bmin[ c ], v ); bmax[ c ] = std::max( bmax[ c ], v );
                }
            for ( auto& entry : chunks )
            {
                ChunkOut co;
                co.ix = entry.first.first; co.iy = entry.first.second;
                co.start = cursor; co.count = (uint32_t)entry.second.size();
                cursor += co.count;
                double mnx = 1e30, mny = 1e30, mnz = 1e30, mxx = -1e30, mxy = -1e30, mxz = -1e30;
                for ( size_t k = 0; k + 2 < entry.second.size(); k += 3 )
                    for ( int e = 0; e < 3; e ++ )
                    {
                        const size_t o = (size_t)entry.second[ k + (size_t)e ] * 13;
                        const double vx = verts[ o ], vy = verts[ o + 1 ], vz = verts[ o + 2 ];
                        mnx = std::min( mnx, vx ); mny = std::min( mny, vy ); mnz = std::min( mnz, vz );
                        mxx = std::max( mxx, vx ); mxy = std::max( mxy, vy ); mxz = std::max( mxz, vz );
                    }
                co.cx = (float)( ( mnx + mxx ) * 0.5 ); co.cy = (float)( ( mny + mxy ) * 0.5 ); co.cz = (float)( ( mnz + mxz ) * 0.5 );
                co.rad = (float)( 0.5 * std::sqrt( ( mxx - mnx ) * ( mxx - mnx ) + ( mxy - mny ) * ( mxy - mny ) + ( mxz - mnz ) * ( mxz - mnz ) ) );
                chunkList.push_back( co );
            }
            const int nChunk = (int)chunkList.size();
            const size_t chunkBytes = 16 + (size_t)nChunk * 32;
            const size_t vBytes = (size_t)totalVerts * 13 * 4;
            const size_t nIndex = cursor;
            out.assign( chunkBytes + vBytes + nIndex * 4, 0 );
            std::memcpy( out.data(), "TWREEF01", 8 );
            const auto wrU32 = [&]( size_t o, uint32_t v ) { std::memcpy( out.data() + o, &v, 4 ); };
            const auto wrF32 = [&]( size_t o, float v ) { std::memcpy( out.data() + o, &v, 4 ); };
            wrU32( 8, (uint32_t)nChunk );
            wrU32( 12, (uint32_t)totalVerts );
            for ( int c = 0; c < nChunk; c ++ )
            {
                const ChunkOut& co = chunkList[ (size_t)c ];
                const size_t o = 16 + (size_t)c * 32;
                wrF32( o, co.cx ); wrF32( o + 4, co.cy ); wrF32( o + 8, co.cz ); wrF32( o + 12, co.rad );
                wrU32( o + 16, co.start ); wrU32( o + 20, co.count );
            }
            for ( size_t i = 0; i < (size_t)totalVerts * 13; i ++ ) wrF32( chunkBytes + i * 4, verts[ i ] );
            size_t io = chunkBytes + vBytes;
            for ( auto& entry : chunks )
                for ( uint32_t v : entry.second ) { wrU32( io, v ); io += 4; }
            nChunkOut = nChunk; nvOut = totalVerts; ntOut = totalTris;
            (void)bmin; (void)bmax;
        }
    }; // class ReefGen
} // namespace reef

struct ReefResult
{
    int chunks = 0;
    long vertices = 0;
    long triangles = 0;
    long instances = 0;       // every placed instance (hard + soft)
    long instancesBaked = 0;  // the instances the bake writes (review camera + bay foreground layer)
    long instancesBakedBase = 0;   // the review-camera selection alone (reference cull result)
    long instancesBakedBay = 0;    // extra bay-foreground instances (extended bake only)
    bool extended = true;          // whether the bay-foreground layer was baked
    std::vector<unsigned char> twreef;   // TWREEF01, directly writable for reef.inc
    struct KindStat { int which, index, lod, type; long nv, nt; double sum[4]; };
    std::vector<KindStat> kindStats;     // per model kind (diagnostics: same table as the JS bake)
    std::vector<long> typeCounts;        // placed instances per type (TYPE_COUNT entries)
    // fish.inc floor grid TWHF01 (layout in ReefGen::buildHeightFieldGrid): the top of the solid
    // reef framework on a 0.25 m grid over the reef, reference frame, metres above sea level.
    std::vector<unsigned char> hf;
    int hfW = 0, hfH = 0;
    float hfX0 = 0, hfZ0 = 0, hfCell = 0;
    long hfStructureCells = 0;           // cells whose framework top is above the empty sentinel
    float hfMaxHeight = 0;
    double hfMs = 0;
    double genSeconds = 0;
};

// Generates the reef from a terrain seed and bakes it into TWREEF01.
// extended = true (runtime default): review camera + bay foreground layer (M2 coverage).
// extended = false: the original review-camera-only bake, used by tools/reef_check.cpp as the
// reference/tools_gen_reef.mjs oracle.
inline ReefResult generateReef( int seed = 7, const char* dumpPath = 0, bool extended = true )
{
    ReefResult result;
    TerrainGenerator gen( seed );
    gen.generate();
    reef::TerrainView tv;
    tv.heights = &gen.heights;
    tv.seagrass = &gen.seagrass;
    tv.res = RES; tv.texel = gen.texel; tv.origin = gen.origin;

    reef::ReefGen rg( seed, tv );
    rg.buildKinds();
    rg.initFields();
    rg.placeLayers();
    rg.finishItems();
    result.instances = (long)rg.items[0].size() + (long)rg.items[1].size();
    result.typeCounts.assign( rg.typeCounts.begin(), rg.typeCounts.end() );

    std::vector<reef::ReefGen::KindStat> ks;
    long nBase = 0;
    rg.bake( result.twreef, ks, result.chunks, result.vertices, result.triangles, result.instancesBaked, &nBase, extended );
    result.instancesBakedBase = nBase;
    result.instancesBakedBay = result.instancesBaked - nBase;
    result.extended = extended;
    result.kindStats.clear();
    result.kindStats.reserve( ks.size() );
    for ( const auto& k : ks )
    {
        ReefResult::KindStat s;
        s.which = k.which; s.index = k.index; s.lod = k.lod; s.type = k.type;
        s.nv = k.nv; s.nt = k.nt;
        for ( int c = 0; c < 4; c ++ ) s.sum[ c ] = k.sum[ c ];
        result.kindStats.push_back( s );
    }

    // ---- fish floor grid (does not touch the TWREEF01 bake) --------------------------------
    const auto hfStart = std::chrono::high_resolution_clock::now();
    rg.buildHeightFieldGrid( result.hf );
    result.hfMs = std::chrono::duration<double, std::milli>(
        std::chrono::high_resolution_clock::now() - hfStart ).count();
    result.hfW = reef::ReefGen::HF_W; result.hfH = reef::ReefGen::HF_H;
    result.hfX0 = (float)reef::ReefGen::HF_X0; result.hfZ0 = (float)reef::ReefGen::HF_Z0;
    result.hfCell = (float)reef::ReefGen::HF_CELL_OUT;
    {
        const float* h = (const float*)( result.hf.data() + 32 );
        for ( int j = 0; j < result.hfH; j ++ ) for ( int i = 0; i < result.hfW; i ++ )
        {
            const float v = h[ (size_t)j * result.hfW + i ];
            if ( v > reef::ReefGen::HF_EMPTY + 1.0f )
            {
                result.hfStructureCells ++;
                if ( v > result.hfMaxHeight ) result.hfMaxHeight = v;
            }
        }
    }

    if ( dumpPath && dumpPath[0] )
    {
        FILE* fp = std::fopen( dumpPath, "wb" );
        if ( fp )
        {
            std::fwrite( result.twreef.data(), 1, result.twreef.size(), fp );
            std::fclose( fp );
        }
        // the fish floor grid goes next to the reef bake (fish.inc asks for "twreef_hf.bin")
        std::string dir( dumpPath );
        const size_t slash = dir.find_last_of( "/\\" );
        const std::string hfPath = ( slash == std::string::npos ? std::string() : dir.substr( 0, slash + 1 ) ) + "twreef_hf.bin";
        fp = std::fopen( hfPath.c_str(), "wb" );
        if ( fp )
        {
            std::fwrite( result.hf.data(), 1, result.hf.size(), fp );
            std::fclose( fp );
        }
    }
    return result;
}
// Convenience: only the fish floor grid (runs the same generator; twreef is not written).
inline std::vector<unsigned char> generateReefHeightField( int seed = 7, const char* dumpPath = 0 )
{
    ReefResult r = generateReef( seed, 0 );
    if ( dumpPath && dumpPath[0] )
    {
        FILE* fp = std::fopen( dumpPath, "wb" );
        if ( fp ) { std::fwrite( r.hf.data(), 1, r.hf.size(), fp ); std::fclose( fp ); }
    }
    return r.hf;
}
} // namespace twGen

#endif // TW_GEN_REEF_H
