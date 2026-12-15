// tw_gen_village.h
// Faithful C++17 runtime generator for the reference Tidewater village (MIT, dgreenheck).
//
// API:
//   twGen::VillageResult r = twGen::generateVillage( int seed = 7 );
//   r.bin       -- the TWV1 merged-geometry asset (same format village.inc loads)
//   r.chunks    -- number of chunks (7)
//   r.vertices  -- total vertices in the file
//   r.triangles -- total triangles
//
// This is a line-by-line port of the reference's own CPU generation:
//   reference/src/world/Village.js            layout, pads, plaza, beach / village props, assemble
//   reference/src/world/village/GeoBuilder.js primitives + merged per-material batches
//   reference/src/world/village/Buildings.js  houses A-N, huts S1-S3, sheds, boathouse
//   reference/src/world/Props.js              prop emitters + instanced barrels/crates/traps
//   reference/src/world/village/Boardwalk.js  the two plank side paths
//   reference/src/world/TerrainData.js        the island height field (via tw_gen_terrain.h)
// reference/tools_gen_village.mjs is the oracle: it runs the real JS modules and writes
// build/ref/twvillage.bin; tools/village_check.cpp diffs this generator against it.
//
// Random order: the reference seeds the village rand with mulberry32(90210) and builds the pier,
// the main boardwalk and the market plaza before the houses. Those are not part of this asset
// (the demo has its own pier / boardwalk), but they advance the stream; PRELUDE_DRAWS and
// STALL_DRAWS below are exactly how many values they consume, measured from the oracle, so the
// houses/props are generated from the same state as on the reference page.
//
// Everything is computed in double precision except where the reference itself quantizes:
// GeoBuilder parts are Float32Array (stored float here), the terrain heights are Float32Array
// (stored float here), and the final file is float32.
//
// Two reference behaviours that matter for bit-level agreement are reproduced explicitly:
//   * GeoBuilder caches primitive Parts (box/cyl/lathe/torus/quad) in a module-level Map keyed by
//     the parameters rounded to Number.toFixed(4/3/...). Two posts whose sizes differ by <1e-4
//     therefore share the FIRST geometry; the port keeps the same cache (see partCache()).
//   * JavaScript evaluates call arguments left to right and options objects after the positional
//     arguments. C++ argument evaluation order is unspecified, so every site that draws random
//     values in more than one argument position hoists them into ordered statements.
//
// VALIDATION (reference/tools_gen_village.mjs oracle, build/ref/twvillage.bin):
//   7 chunks, 127185 vertices, 75073 triangles, 6497196 bytes -- identical structure per chunk;
//   0 differing index entries of 225219; max per-vertex float difference 2.93e-5 (positions
//   1.53e-5, normals <1e-15, tints exact, uvs 2.93e-5); generation time ~0.9 s.
//   The reference asset documented in village.inc has 75072 triangles (6.2 MiB); this bake has
//   one additional boundary triangle whose centroid the footprint test includes.

#ifndef TW_GEN_VILLAGE_H
#define TW_GEN_VILLAGE_H

#include "tw_gen_math.h"
#include "tw_gen_terrain.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace twGen
{

struct VillageResult
{
    std::vector<unsigned char> bin;
    int chunks = 0;
    long vertices = 0;
    long triangles = 0;
};

namespace village
{

using namespace twGen;

// reference-tunable random-stream skips (see the header comment)
static const uint32_t VILLAGE_SEED = 90210u;
static const int PRELUDE_DRAWS = 16514;  // pier + main boardwalk + plaza, after _layout()
static const int STALL_DRAWS = 85;       // market stall (geometry dropped, stream kept)

// ============================================================================ math
// three.js shim subset. Column-major 4x4 elements like three.js; identical formulas/order.

inline double jsSqrt( double x ) { return std::sqrt( x ); }
inline double jsHypot2( double a, double b ) { return std::sqrt( a * a + b * b ); }
// JS v || 1.0 fallback: C++ || returns bool, so this must be an explicit conditional.
inline double jsOr1( double v ) { return ( v != 0.0 ) ? v : 1.0; }

struct V3
{
    double x = 0, y = 0, z = 0;
    V3() {}
    V3( double ax, double ay, double az ) : x( ax ), y( ay ), z( az ) {}
    V3& set( double ax, double ay, double az ) { x = ax; y = ay; z = az; return *this; }
    V3& copy( const V3& v ) { x = v.x; y = v.y; z = v.z; return *this; }
    V3 clone() const { return V3( x, y, z ); }
    V3& add( const V3& v ) { x += v.x; y += v.y; z += v.z; return *this; }
    V3& sub( const V3& v ) { x -= v.x; y -= v.y; z -= v.z; return *this; }
    V3& addVectors( const V3& a, const V3& b ) { x = a.x + b.x; y = a.y + b.y; z = a.z + b.z; return *this; }
    V3& subVectors( const V3& a, const V3& b ) { x = a.x - b.x; y = a.y - b.y; z = a.z - b.z; return *this; }
    V3& addScaledVector( const V3& v, double s ) { x += v.x * s; y += v.y * s; z += v.z * s; return *this; }
    V3& multiplyScalar( double s ) { x *= s; y *= s; z *= s; return *this; }
    V3& divideScalar( double s ) { return multiplyScalar( 1.0 / s ); }
    V3& negate() { x = -x; y = -y; z = -z; return *this; }
    V3& setY( double v ) { y = v; return *this; }
    double dot( const V3& v ) const { return x * v.x + y * v.y + z * v.z; }
    double lengthSq() const { return x * x + y * y + z * z; }
    double length() const { return std::sqrt( x * x + y * y + z * z ); }
    double distanceToSquared( const V3& v ) const
    {
        const double dx = x - v.x, dy = y - v.y, dz = z - v.z;
        return dx * dx + dy * dy + dz * dz;
    }
    double distanceTo( const V3& v ) const { return std::sqrt( distanceToSquared( v ) ); }
    V3& cross( const V3& v ) { return crossVectors( *this, v ); }
    V3& crossVectors( const V3& a, const V3& b )
    {
        const double ax = a.x, ay = a.y, az = a.z, bx = b.x, by = b.y, bz = b.z;
        x = ay * bz - az * by; y = az * bx - ax * bz; z = ax * by - ay * bx;
        return *this;
    }
    V3& normalize()
    {
        const double l = jsOr1( std::sqrt( x * x + y * y + z * z ) );
        return divideScalar( l );
    }
    V3& setLength( double l )
    {
        return multiplyScalar( l / jsOr1( std::sqrt( x * x + y * y + z * z ) ) );
    }
    bool operator==( const V3& v ) const { return x == v.x && y == v.y && z == v.z; }
    V3& fromArray( const double* a, int o = 0 ) { x = a[ o ]; y = a[ o + 1 ]; z = a[ o + 2 ]; return *this; }
    double* toArray( double* a = nullptr, int o = 0 ) const
    {
        static double tmp[3];
        if ( !a ) a = tmp;
        a[ o ] = x; a[ o + 1 ] = y; a[ o + 2 ] = z;
        return a;
    }
    V3& applyMatrix4( const struct M4& m );
};

struct M4
{
    double e[16];
    M4() { identity(); }
    M4& identity()
    {
        for ( int i = 0; i < 16; ++i ) e[i] = ( i % 5 ) ? 0.0 : 1.0;
        return *this;
    }
    M4 clone() const { M4 m; for ( int i = 0; i < 16; ++i ) m.e[i] = e[i]; return m; }
    M4& copy( const M4& m ) { for ( int i = 0; i < 16; ++i ) e[i] = m.e[i]; return *this; }
    // row-major arguments, like three.js Matrix4.set
    M4& set( double n11, double n12, double n13, double n14, double n21, double n22, double n23,
             double n24, double n31, double n32, double n33, double n34, double n41, double n42,
             double n43, double n44 )
    {
        e[0] = n11; e[4] = n12; e[8] = n13; e[12] = n14;
        e[1] = n21; e[5] = n22; e[9] = n23; e[13] = n24;
        e[2] = n31; e[6] = n32; e[10] = n33; e[14] = n34;
        e[3] = n41; e[7] = n42; e[11] = n43; e[15] = n44;
        return *this;
    }
    M4& multiplyMatrices( const M4& a, const M4& b )
    {
        const double* ae = a.e; const double* be = b.e; double* te = e;
        const double a11 = ae[0], a12 = ae[4], a13 = ae[8], a14 = ae[12];
        const double a21 = ae[1], a22 = ae[5], a23 = ae[9], a24 = ae[13];
        const double a31 = ae[2], a32 = ae[6], a33 = ae[10], a34 = ae[14];
        const double a41 = ae[3], a42 = ae[7], a43 = ae[11], a44 = ae[15];
        const double b11 = be[0], b12 = be[4], b13 = be[8], b14 = be[12];
        const double b21 = be[1], b22 = be[5], b23 = be[9], b24 = be[13];
        const double b31 = be[2], b32 = be[6], b33 = be[10], b34 = be[14];
        const double b41 = be[3], b42 = be[7], b43 = be[11], b44 = be[15];
        te[0] = a11 * b11 + a12 * b21 + a13 * b31 + a14 * b41;
        te[4] = a11 * b12 + a12 * b22 + a13 * b32 + a14 * b42;
        te[8] = a11 * b13 + a12 * b23 + a13 * b33 + a14 * b43;
        te[12] = a11 * b14 + a12 * b24 + a13 * b34 + a14 * b44;
        te[1] = a21 * b11 + a22 * b21 + a23 * b31 + a24 * b41;
        te[5] = a21 * b12 + a22 * b22 + a23 * b32 + a24 * b42;
        te[9] = a21 * b13 + a22 * b23 + a23 * b33 + a24 * b43;
        te[13] = a21 * b14 + a22 * b24 + a23 * b34 + a24 * b44;
        te[2] = a31 * b11 + a32 * b21 + a33 * b31 + a34 * b41;
        te[6] = a31 * b12 + a32 * b22 + a33 * b32 + a34 * b42;
        te[10] = a31 * b13 + a32 * b23 + a33 * b33 + a34 * b43;
        te[14] = a31 * b14 + a32 * b24 + a33 * b34 + a34 * b44;
        te[3] = a41 * b11 + a42 * b21 + a43 * b31 + a44 * b41;
        te[7] = a41 * b12 + a42 * b22 + a43 * b32 + a44 * b42;
        te[11] = a41 * b13 + a42 * b23 + a43 * b33 + a44 * b43;
        te[15] = a41 * b14 + a42 * b24 + a43 * b34 + a44 * b44;
        return *this;
    }
    M4& multiply( const M4& m ) { return multiplyMatrices( *this, m ); }
    M4& premultiply( const M4& m ) { return multiplyMatrices( m, *this ); }
    double determinant() const
    {
        const double* m = e;
        const double n11 = m[0], n12 = m[4], n13 = m[8], n14 = m[12];
        const double n21 = m[1], n22 = m[5], n23 = m[9], n24 = m[13];
        const double n31 = m[2], n32 = m[6], n33 = m[10], n34 = m[14];
        const double n41 = m[3], n42 = m[7], n43 = m[11], n44 = m[15];
        const double s0 = n33 * n44 - n34 * n43, s1 = n32 * n44 - n34 * n42;
        const double s2 = n32 * n43 - n33 * n42, s3 = n31 * n44 - n34 * n41;
        const double s4 = n31 * n43 - n33 * n41, s5 = n31 * n42 - n32 * n41;
        return n11 * ( n22 * s0 - n23 * s1 + n24 * s2 ) - n12 * ( n21 * s0 - n23 * s3 + n24 * s4 ) +
               n13 * ( n21 * s1 - n22 * s3 + n24 * s5 ) - n14 * ( n21 * s2 - n22 * s4 + n23 * s5 );
    }
    M4& setPosition( double x, double y, double z ) { e[12] = x; e[13] = y; e[14] = z; return *this; }
    M4& makeBasis( const V3& x, const V3& y, const V3& z )
    {
        return set( x.x, y.x, z.x, 0, x.y, y.y, z.y, 0, x.z, y.z, z.z, 0, 0, 0, 0, 1 );
    }
    M4& makeTranslation( double x, double y, double z )
    {
        return set( 1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1 );
    }
    M4& invert()
    {
        const double* m = e;
        const double a00 = m[0], a01 = m[1], a02 = m[2], a03 = m[3];
        const double a10 = m[4], a11 = m[5], a12 = m[6], a13 = m[7];
        const double a20 = m[8], a21 = m[9], a22 = m[10], a23 = m[11];
        const double a30 = m[12], a31 = m[13], a32 = m[14], a33 = m[15];
        const double b00 = a00 * a11 - a01 * a10, b01 = a00 * a12 - a02 * a10;
        const double b02 = a00 * a13 - a03 * a10, b03 = a01 * a12 - a02 * a11;
        const double b04 = a01 * a13 - a03 * a11, b05 = a02 * a13 - a03 * a12;
        const double b06 = a20 * a31 - a21 * a30, b07 = a20 * a32 - a22 * a30;
        const double b08 = a20 * a33 - a23 * a30, b09 = a21 * a32 - a22 * a31;
        const double b10 = a21 * a33 - a23 * a31, b11 = a22 * a33 - a23 * a32;
        const double det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
        if ( det == 0.0 ) return set( 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 );
        const double id = 1.0 / det;
        double* o = e;
        o[0] = ( a11 * b11 - a12 * b10 + a13 * b09 ) * id;
        o[1] = ( a02 * b10 - a01 * b11 - a03 * b09 ) * id;
        o[2] = ( a31 * b05 - a32 * b04 + a33 * b03 ) * id;
        o[3] = ( a22 * b04 - a21 * b05 - a23 * b03 ) * id;
        o[4] = ( a12 * b08 - a10 * b11 - a13 * b07 ) * id;
        o[5] = ( a00 * b11 - a02 * b08 + a03 * b07 ) * id;
        o[6] = ( a32 * b02 - a30 * b05 - a33 * b01 ) * id;
        o[7] = ( a20 * b05 - a22 * b02 + a23 * b01 ) * id;
        o[8] = ( a10 * b10 - a11 * b08 + a13 * b06 ) * id;
        o[9] = ( a01 * b08 - a00 * b10 - a03 * b06 ) * id;
        o[10] = ( a30 * b04 - a31 * b02 + a33 * b00 ) * id;
        o[11] = ( a21 * b02 - a20 * b04 - a23 * b00 ) * id;
        o[12] = ( a11 * b07 - a10 * b09 - a12 * b06 ) * id;
        o[13] = ( a00 * b09 - a01 * b07 + a02 * b06 ) * id;
        o[14] = ( a31 * b01 - a30 * b03 - a32 * b00 ) * id;
        o[15] = ( a20 * b03 - a21 * b01 + a22 * b00 ) * id;
        return *this;
    }
    M4& compose( const V3& position, double qx, double qy, double qz, double qw,
                 double sx, double sy, double sz )
    {
        const double x = qx, y = qy, z = qz, w = qw;
        const double x2 = x + x, y2 = y + y, z2 = z + z;
        const double xx = x * x2, xy = x * y2, xz = x * z2;
        const double yy = y * y2, yz = y * z2, zz = z * z2;
        const double wx = w * x2, wy = w * y2, wz = w * z2;
        e[0] = ( 1 - ( yy + zz ) ) * sx; e[1] = ( xy + wz ) * sx; e[2] = ( xz - wy ) * sx; e[3] = 0;
        e[4] = ( xy - wz ) * sy; e[5] = ( 1 - ( xx + zz ) ) * sy; e[6] = ( yz + wx ) * sy; e[7] = 0;
        e[8] = ( xz + wy ) * sz; e[9] = ( yz - wx ) * sz; e[10] = ( 1 - ( xx + yy ) ) * sz; e[11] = 0;
        e[12] = position.x; e[13] = position.y; e[14] = position.z; e[15] = 1;
        return *this;
    }
};

inline V3& V3::applyMatrix4( const M4& m )
{
    const double x = this->x, y = this->y, z = this->z;
    const double w = 1.0 / ( m.e[3] * x + m.e[7] * y + m.e[11] * z + m.e[15] );
    this->x = ( m.e[0] * x + m.e[4] * y + m.e[8] * z + m.e[12] ) * w;
    this->y = ( m.e[1] * x + m.e[5] * y + m.e[9] * z + m.e[13] ) * w;
    this->z = ( m.e[2] * x + m.e[6] * y + m.e[10] * z + m.e[14] ) * w;
    return *this;
}

struct M3
{
    double e[9];
    M3() { for ( int i = 0; i < 9; ++i ) e[i] = ( i % 4 ) ? 0.0 : 1.0; }
    M3& set( double n11, double n12, double n13, double n21, double n22, double n23, double n31,
             double n32, double n33 )
    {
        e[0] = n11; e[1] = n21; e[2] = n31;
        e[3] = n12; e[4] = n22; e[5] = n32;
        e[6] = n13; e[7] = n23; e[8] = n33;
        return *this;
    }
    M3& setFromMatrix4( const M4& m )
    {
        const double* me = m.e;
        return set( me[0], me[4], me[8], me[1], me[5], me[9], me[2], me[6], me[10] );
    }
    M3& invert()
    {
        double* e = this->e;
        const double n11 = e[0], n21 = e[1], n31 = e[2], n12 = e[3], n22 = e[4], n32 = e[5];
        const double n13 = e[6], n23 = e[7], n33 = e[8];
        const double t11 = n33 * n22 - n32 * n23, t12 = n32 * n13 - n33 * n12;
        const double t13 = n23 * n12 - n22 * n13;
        const double det = n11 * t11 + n21 * t12 + n31 * t13;
        if ( det == 0.0 ) return set( 0, 0, 0, 0, 0, 0, 0, 0, 0 );
        const double id = 1.0 / det;
        e[0] = t11 * id; e[1] = ( n31 * n23 - n33 * n21 ) * id; e[2] = ( n32 * n21 - n31 * n22 ) * id;
        e[3] = t12 * id; e[4] = ( n33 * n11 - n31 * n13 ) * id; e[5] = ( n31 * n12 - n32 * n11 ) * id;
        e[6] = t13 * id; e[7] = ( n21 * n13 - n23 * n11 ) * id; e[8] = ( n22 * n11 - n21 * n12 ) * id;
        return *this;
    }
    M3& transpose()
    {
        std::swap( e[1], e[3] ); std::swap( e[2], e[6] ); std::swap( e[5], e[7] );
        return *this;
    }
    M3& getNormalMatrix( const M4& m ) { return setFromMatrix4( m ).invert().transpose(); }
};

// Quaternion + Euler (order 'YXZ' only, which is all the village uses)
struct Quat
{
    double x = 0, y = 0, z = 0, w = 1;
    void setFromEulerYXZ( double ex, double ey, double ez )
    {
        const double c1 = std::cos( ex / 2 ), c2 = std::cos( ey / 2 ), c3 = std::cos( ez / 2 );
        const double s1 = std::sin( ex / 2 ), s2 = std::sin( ey / 2 ), s3 = std::sin( ez / 2 );
        x = s1 * c2 * c3 + c1 * s2 * s3;
        y = c1 * s2 * c3 - s1 * c2 * s3;
        z = c1 * c2 * s3 - s1 * s2 * c3;
        w = c1 * c2 * c3 + s1 * s2 * s3;
    }
    void setFromUnitVectors( const V3& from, const V3& to )
    {
        double r = from.dot( to ) + 1.0;
        if ( r < 1e-8 )  // Number.EPSILON in the reference; only exactly opposite vectors hit this
        {
            r = 0.0;
            if ( std::abs( from.x ) > std::abs( from.z ) ) { x = -from.y; y = from.x; z = 0; }
            else { x = 0; y = -from.z; z = from.y; }
        }
        else
        {
            x = from.y * to.z - from.z * to.y;
            y = from.z * to.x - from.x * to.z;
            z = from.x * to.y - from.y * to.x;
        }
        w = r;
        const double l = jsOr1( std::sqrt( x * x + y * y + z * z + w * w ) );
        x /= l; y /= l; z /= l; w /= l;
    }
};

// GeoBuilder.mat4(): Euler(rx, ry, rz, 'YXZ') + translate + unit scale
inline M4 mat4( double x = 0, double y = 0, double z = 0, double ry = 0, double rx = 0, double rz = 0 )
{
    Quat q; q.setFromEulerYXZ( rx, ry, rz );
    M4 m; m.compose( V3( x, y, z ), q.x, q.y, q.z, q.w, 1, 1, 1 );
    return m;
}

// Transform from an options object { rx, ry, rz, sx, sy, sz } (GeoBuilder.optMat)
inline M4 optMat( double x, double y, double z, double rx, double ry, double rz, double sx = 1,
                  double sy = 1, double sz = 1 )
{
    Quat q; q.setFromEulerYXZ( rx, ry, rz );
    M4 m; m.compose( V3( x, y, z ), q.x, q.y, q.z, q.w, sx, sy, sz );
    return m;
}

// ------------------------------------------------------------------ color helpers
// reference Color.setHex with ColorManagement enabled: sRGB hex -> linear working space
inline double srgbToLinear( double c )
{
    return ( c < 0.04045 ) ? c * 0.0773993808 : std::pow( c * 0.9478672986 + 0.0521327014, 2.4 );
}
inline std::array<double, 3> lin( uint32_t hex )
{
    const double r = (double)( ( hex >> 16 ) & 255 ) / 255.0;
    const double g = (double)( ( hex >> 8 ) & 255 ) / 255.0;
    const double b = (double)( hex & 255 ) / 255.0;
    return { srgbToLinear( r ), srgbToLinear( g ), srgbToLinear( b ) };
}
inline std::array<double, 4> WOOD( double seed, double weather = 0.7, double paint = 0, double pattern = 0 )
{
    return { seed, paint, pattern, weather };
}
inline std::array<double, 4> HARD( double seed, double rust = 0, double metal = 0, double rough = 0.5 )
{
    return { seed, rust, metal, rough };
}

// ============================================================================ Rand
// reference Props.Rand wrapping mulberry32
struct Rand
{
    Mulberry32 base;
    long draws = 0;   // diagnostics: number of values pulled (must match the JS stream)
    explicit Rand( uint32_t seed ) : base( seed ) {}
    double next()
    {
        ++draws;
        return base.next();
    }
    double range( double a, double b ) { return a + ( b - a ) * next(); }
    double intRange( double a, double b ) { return std::floor( range( a, b + 1 ) ); }
    int pickIndex( size_t n ) { return (int)std::floor( next() * (double)n ) % (int)n; }
    bool chance( double p ) { return next() < p; }
};

// ============================================================================ Part / primitives
// GeoBuilder.Part: Float32Array positions / normals / uvs (the reference quantizes here, so the
// port does too) plus the triangle list, all in the part's local space.

struct Part
{
    std::vector<float> p, n, uv;
    std::vector<unsigned> idx;
    size_t vcount() const { return p.size() / 3; }
};

// UV conventions shared with VillageMaterials / the demo's wood.frag
static const double END_GRAIN_U = 1000.0;
static const double CAP_U = 2000.0;

inline double wrapScale( double C, double P )
{
    return ( P > 0 ) ? std::max( 1.0, (double)jsRound( C / P ) ) * P / C : 1.0;
}
// The reference caches every primitive Part in a module-level Map keyed by its parameters rounded
// with Number.toFixed (box 4 decimals, lathe profile 3, ...). Reusing the cache is observable: two
// otherwise identical boxes whose sizes differ below 1e-4 get the SAME first geometry. The port
// must do the same or every slightly-different post/beam splits from the reference by ~1e-5.
inline std::string fixedN( double v, int n )
{
    char buf[64];
    std::snprintf( buf, sizeof( buf ), "%.*f", n, v );
    return std::string( buf );
}
inline std::unordered_map<std::string, Part>& partCache()
{
    static std::unordered_map<std::string, Part> cache;
    return cache;
}
inline Part cachedPart( const std::string& key, const std::function<Part()>& fn )
{
    std::unordered_map<std::string, Part>& c = partCache();
    auto it = c.find( key );
    if ( it != c.end() ) return it->second;
    Part p = fn();
    c.emplace( key, p );
    return p;
}

inline double wrapPeriod( const std::string& key )
{
    if ( key == "wood" || key == "hard" || key == "thatch" ) return 1.0;
    if ( key == "stone" ) return 2.0;
    if ( key == "roofMetal" ) return 0.84;
    if ( key == "roofMetalSwap" ) return 1.68;
    return 0.0;
}

// Axis aligned box centered at the origin. grain: 0=x 1=y 2=z -1=longest; skip: bitmask of faces.
inline Part boxPartRaw( double sx, double sy, double sz, int grain, int skip )
{
    const double s[3] = { sx, sy, sz };
    int g = grain;
    if ( g < 0 ) g = ( sx >= sy && sx >= sz ) ? 0 : ( ( sy >= sz ) ? 1 : 2 );
    Part part;
    const int corners[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for ( int k = 0; k < 3; ++k )
    {
        for ( int si = 0; si < 2; ++si )
        {
            const double sign = ( si == 0 ) ? 1.0 : -1.0;
            if ( skip & ( 1 << ( k * 2 + si ) ) ) continue;
            const int a = ( k + 1 ) % 3, b = ( k + 2 ) % 3;
            int ua = a, va = b;
            if ( g == b ) { ua = b; va = a; }
            const size_t base = part.p.size() / 3;
            const double endOff = ( k == g ) ? END_GRAIN_U : 0.0;
            for ( int c = 0; c < 4; ++c )
            {
                double v[3] = { 0, 0, 0 };
                v[k] = sign * s[k] / 2;
                v[a] = corners[c][0] * s[a] / 2;
                v[b] = corners[c][1] * s[b] / 2;
                part.p.push_back( (float)v[0] ); part.p.push_back( (float)v[1] ); part.p.push_back( (float)v[2] );
                double nn[3] = { 0, 0, 0 };
                nn[k] = sign;
                part.n.push_back( (float)nn[0] ); part.n.push_back( (float)nn[1] ); part.n.push_back( (float)nn[2] );
                part.uv.push_back( (float)( v[ua] + s[ua] / 2 + endOff ) );
                part.uv.push_back( (float)( v[va] + s[va] / 2 ) );
            }
            if ( sign > 0 ) { part.idx.push_back( (unsigned)base ); part.idx.push_back( (unsigned)base + 1 ); part.idx.push_back( (unsigned)base + 2 );
                             part.idx.push_back( (unsigned)base ); part.idx.push_back( (unsigned)base + 2 ); part.idx.push_back( (unsigned)base + 3 ); }
            else { part.idx.push_back( (unsigned)base ); part.idx.push_back( (unsigned)base + 2 ); part.idx.push_back( (unsigned)base + 1 );
                   part.idx.push_back( (unsigned)base ); part.idx.push_back( (unsigned)base + 3 ); part.idx.push_back( (unsigned)base + 2 ); }
        }
    }
    return part;
}

// cached: box geometry keyed by its size rounded to 4 decimals (GeoBuilder.boxPart's partCache)
inline Part boxPart( double sx, double sy, double sz, int grain = -1, int skip = 0 )
{
    const std::string key = "b" + fixedN( sx, 4 ) + "," + fixedN( sy, 4 ) + "," + fixedN( sz, 4 ) +
                            "," + std::to_string( grain ) + "," + std::to_string( skip );
    return cachedPart( key, [&]() { return boxPartRaw( sx, sy, sz, grain, skip ); } );
}

// Generic parametric grid; fn fills p/n/uv, winding is chosen per quad against the vertex normals.
inline Part gridPart( int cols, int rows,
                      const std::function<void( int, int, double*, double*, double* )>& fn )
{
    Part part;
    for ( int j = 0; j <= rows; ++j )
        for ( int i = 0; i <= cols; ++i )
        {
            double p[3], n[3], uv[2];
            fn( i, j, p, n, uv );
            part.p.push_back( (float)p[0] ); part.p.push_back( (float)p[1] ); part.p.push_back( (float)p[2] );
            part.n.push_back( (float)n[0] ); part.n.push_back( (float)n[1] ); part.n.push_back( (float)n[2] );
            part.uv.push_back( (float)uv[0] ); part.uv.push_back( (float)uv[1] );
        }
    const int W = cols + 1;
    for ( int j = 0; j < rows; ++j )
        for ( int i = 0; i < cols; ++i )
        {
            const int a = j * W + i, b = a + 1, c = a + W, d = c + 1;
            V3 A( part.p[a * 3], part.p[a * 3 + 1], part.p[a * 3 + 2] );
            V3 B( part.p[b * 3], part.p[b * 3 + 1], part.p[b * 3 + 2] );
            V3 C( part.p[d * 3], part.p[d * 3 + 1], part.p[d * 3 + 2] );
            V3 D( part.p[c * 3], part.p[c * 3 + 1], part.p[c * 3 + 2] );
            const V3 e1 = B.clone().sub( A ), e2 = C.clone().sub( A ), e3 = D.clone().sub( A );
            const V3 fn1 = e1.clone().cross( e2 ).add( e2.clone().cross( e3 ) );
            const double ns = part.n[a * 3] + part.n[b * 3] + part.n[c * 3] + part.n[d * 3];
            const double nsy = part.n[a * 3 + 1] + part.n[b * 3 + 1] + part.n[c * 3 + 1] + part.n[d * 3 + 1];
            const double nsz = part.n[a * 3 + 2] + part.n[b * 3 + 2] + part.n[c * 3 + 2] + part.n[d * 3 + 2];
            const double dot = fn1.x * ns + fn1.y * nsy + fn1.z * nsz;
            if ( dot >= 0 ) { part.idx.push_back( a ); part.idx.push_back( b ); part.idx.push_back( d );
                              part.idx.push_back( a ); part.idx.push_back( d ); part.idx.push_back( c ); }
            else { part.idx.push_back( a ); part.idx.push_back( d ); part.idx.push_back( b );
                   part.idx.push_back( a ); part.idx.push_back( c ); part.idx.push_back( d ); }
        }
    return part;
}

// Cylinder / cone along +y from y=0 to y=h. uv: u along the axis (m), v around the circumference.
inline Part cylPartRaw( double rTop, double rBot, double h, int segs, bool capTop, bool capBot,
                        bool swapUV, double period )
{
    Part part;
    const double slope = ( rBot - rTop ) / h;
    const double nl = std::sqrt( 1.0 + slope * slope );
    const double rAvg = ( rTop + rBot ) / 2;
    const double ws = wrapScale( PI * 2 * rAvg, period );
    for ( int i = 0; i <= segs; ++i )
    {
        const double t = (double)i / segs * PI * 2;
        const double c = std::cos( t ), s = std::sin( t );
        for ( int j = 0; j < 2; ++j )
        {
            const double r = j ? rTop : rBot, y = j ? h : 0;
            part.p.push_back( (float)( c * r ) ); part.p.push_back( (float)y ); part.p.push_back( (float)( s * r ) );
            part.n.push_back( (float)( c / nl ) ); part.n.push_back( (float)( slope / nl ) ); part.n.push_back( (float)( s / nl ) );
            const double U = y, V = t * rAvg * ws;
            if ( swapUV ) { part.uv.push_back( (float)V ); part.uv.push_back( (float)U ); }
            else { part.uv.push_back( (float)U ); part.uv.push_back( (float)V ); }
        }
    }
    for ( int i = 0; i < segs; ++i )
    {
        const unsigned a = (unsigned)( i * 2 ), b = a + 1, c = a + 2, d = a + 3;
        part.idx.push_back( a ); part.idx.push_back( b ); part.idx.push_back( c );
        part.idx.push_back( b ); part.idx.push_back( d ); part.idx.push_back( c );
    }
    auto cap = [&]( double y, double r, bool up )
    {
        if ( r <= 0 ) return;
        const unsigned base = (unsigned)( part.p.size() / 3 );
        part.p.push_back( 0 ); part.p.push_back( (float)y ); part.p.push_back( 0 );
        part.n.push_back( 0 ); part.n.push_back( up ? 1.0f : -1.0f ); part.n.push_back( 0 );
        part.uv.push_back( (float)CAP_U ); part.uv.push_back( 0 );
        for ( int i = 0; i <= segs; ++i )
        {
            const double t = (double)i / segs * PI * 2;
            part.p.push_back( (float)( std::cos( t ) * r ) ); part.p.push_back( (float)y ); part.p.push_back( (float)( std::sin( t ) * r ) );
            part.n.push_back( 0 ); part.n.push_back( up ? 1.0f : -1.0f ); part.n.push_back( 0 );
            part.uv.push_back( (float)( std::cos( t ) * r + CAP_U ) ); part.uv.push_back( (float)( std::sin( t ) * r ) );
        }
        for ( int i = 0; i < segs; ++i )
        {
            if ( up ) { part.idx.push_back( base ); part.idx.push_back( base + 2 + i ); part.idx.push_back( base + 1 + i ); }
            else { part.idx.push_back( base ); part.idx.push_back( base + 1 + i ); part.idx.push_back( base + 2 + i ); }
        }
    };
    if ( capTop ) cap( h, rTop, true );
    if ( capBot ) cap( 0, rBot, false );
    return part;
}

// cached (GeoBuilder.cylPart)
inline Part cylPart( double rTop, double rBot, double h, int segs = 8, bool capTop = true,
                     bool capBot = false, bool swapUV = false, double period = 0 )
{
    const std::string key = "c" + fixedN( rTop, 4 ) + "," + fixedN( rBot, 4 ) + "," + fixedN( h, 4 ) +
                            "," + std::to_string( segs ) + ( capTop ? ",1" : ",0" ) +
                            ( capBot ? ",1" : ",0" ) + ( swapUV ? ",1" : ",0" ) + "," + fixedN( period, 4 );
    return cachedPart( key, [&]() { return cylPartRaw( rTop, rBot, h, segs, capTop, capBot, swapUV, period ); } );
}

// Surface of revolution around +y; profile: {r, y} bottom to top. A repeated point creases.
inline Part lathePartRaw( const std::vector<std::array<double, 2>>& profile, int segs,
                          double rRef, double period )
{
    const int m = (int)profile.size();
    double rr0 = rRef;
    if ( rr0 < 0 ) { rr0 = profile[0][0]; for ( int i = 1; i < m; ++i ) rr0 = std::max( rr0, profile[i][0] ); }
    const double rr = rr0 * wrapScale( PI * 2 * rr0, period );
    std::vector<std::array<double, 2>> pn( m );
    auto segN = [&]( int i ) -> std::array<double, 2>
    {
        const double dr = profile[i + 1][0] - profile[i][0], dy = profile[i + 1][1] - profile[i][1];
        const double l = jsOr1( std::sqrt( dr * dr + dy * dy ) );
        return { dy / l, -dr / l };
    };
    auto same = [&]( int a, int b )
    {
        return a >= 0 && b < m && profile[a][0] == profile[b][0] && profile[a][1] == profile[b][1];
    };
    for ( int i = 0; i < m; ++i )
    {
        double nr = 0, ny = 0;
        if ( same( i, i + 1 ) )
        {
            if ( i > 0 ) { const auto s = segN( i - 1 ); nr = s[0]; ny = s[1]; }
        }
        else if ( same( i - 1, i ) )
        {
            if ( i < m - 1 ) { const auto s = segN( i ); nr = s[0]; ny = s[1]; }
        }
        else
        {
            if ( i < m - 1 ) { const auto s = segN( i ); nr += s[0]; ny += s[1]; }
            if ( i > 0 ) { const auto s = segN( i - 1 ); nr += s[0]; ny += s[1]; }
        }
        const double l = jsOr1( std::sqrt( nr * nr + ny * ny ) );
        pn[i] = { nr / l, ny / l };
    }
    std::vector<double> len( m, 0.0 );
    for ( int i = 1; i < m; ++i )
        len[i] = len[i - 1] + std::sqrt( std::pow( profile[i][0] - profile[i - 1][0], 2 ) +
                                         std::pow( profile[i][1] - profile[i - 1][1], 2 ) );
    return gridPart( m - 1, segs, [&]( int i, int j, double* p, double* n, double* uv )
    {
        const double t = (double)j / segs * PI * 2;
        const double c = std::cos( t ), s = std::sin( t );
        const double r = profile[i][0], y = profile[i][1];
        const double nr = pn[i][0], ny = pn[i][1];
        p[0] = c * r; p[1] = y; p[2] = s * r;
        n[0] = c * nr; n[1] = ny; n[2] = s * nr;
        uv[0] = len[i]; uv[1] = t * rr;
    } );
}

// cached (GeoBuilder.lathePart)
inline Part lathePart( const std::vector<std::array<double, 2>>& profile, int segs = 12,
                       double rRef = -1.0, double period = 0 )
{
    std::string key = "l";
    for ( const auto& q : profile ) key += fixedN( q[0], 3 ) + ":" + fixedN( q[1], 3 ) + ",";
    key += "|" + std::to_string( segs ) + "|" + fixedN( rRef, 4 ) + "|" + fixedN( period, 4 );
    return cachedPart( key, [&]() { return lathePartRaw( profile, segs, rRef, period ); } );
}

// Torus lying in the XZ plane (axis +y); arc < 2pi gives an open ring.
inline Part torusPartRaw( double R, double r, int radial, int tubular, double arc )
{
    if ( arc < 0 ) arc = PI * 2;
    return gridPart( tubular, radial, [&]( int i, int j, double* p, double* n, double* uv )
    {
        const double phi = (double)i / tubular * arc, psi = (double)j / radial * PI * 2;
        const double cp = std::cos( phi ), sp = std::sin( phi ), cs = std::cos( psi ), ss = std::sin( psi );
        p[0] = ( R + r * cs ) * cp; p[1] = r * ss; p[2] = ( R + r * cs ) * sp;
        n[0] = cs * cp; n[1] = ss; n[2] = cs * sp;
        uv[0] = phi * R; uv[1] = psi * r;
    } );
}

// cached (GeoBuilder.torusPart); arc is defaulted (2pi) before hashing
inline Part torusPart( double R, double r, int radial = 6, int tubular = 16, double arc = -1.0 )
{
    const double a = ( arc < 0 ) ? PI * 2 : arc;
    const std::string key = "t" + fixedN( R, 4 ) + "," + fixedN( r, 4 ) + "," + std::to_string( radial ) +
                            "," + std::to_string( tubular ) + "," + fixedN( a, 3 );
    return cachedPart( key, [&]() { return torusPartRaw( R, r, radial, tubular, a ); } );
}

// Tube along a polyline. uv: u along the length, v around.
inline Part tubePart( const std::vector<V3>& points, double radius, int radial = 5 )
{
    const int m = (int)points.size();
    std::vector<V3> T( m ), N( m ), Bn( m );
    for ( int i = 0; i < m; ++i )
    {
        const V3& a = points[std::max( 0, i - 1 )];
        const V3& b = points[std::min( m - 1, i + 1 )];
        T[i] = b.clone().sub( a ).normalize();
    }
    V3 n0 = ( std::abs( T[0].y ) < 0.9 ) ? V3( 0, 1, 0 ) : V3( 1, 0, 0 );
    n0 = n0.sub( T[0].clone().multiplyScalar( n0.dot( T[0] ) ) ).normalize();
    N[0] = n0; Bn[0] = T[0].clone().cross( n0 );
    for ( int i = 1; i < m; ++i )
    {
        const V3& prev = N[i - 1];
        V3 nn = prev.clone().sub( T[i].clone().multiplyScalar( prev.dot( T[i] ) ) );
        if ( nn.lengthSq() < 1e-8 ) nn.copy( prev );
        nn.normalize();
        N[i] = nn; Bn[i] = T[i].clone().cross( nn );
    }
    std::vector<double> len( m, 0.0 );
    for ( int i = 1; i < m; ++i ) len[i] = len[i - 1] + points[i].distanceTo( points[i - 1] );
    return gridPart( radial, m - 1, [&]( int i, int j, double* p, double* n, double* uv )
    {
        const double t = (double)i / radial * PI * 2;
        const double c = std::cos( t ), s = std::sin( t );
        const double nx = N[j].x * c + Bn[j].x * s;
        const double ny = N[j].y * c + Bn[j].y * s;
        const double nz = N[j].z * c + Bn[j].z * s;
        const V3& P = points[j];
        p[0] = P.x + nx * radius; p[1] = P.y + ny * radius; p[2] = P.z + nz * radius;
        n[0] = nx; n[1] = ny; n[2] = nz;
        uv[0] = len[j]; uv[1] = t * radius;
    } );
}

// Single quad in the XY plane facing +z, centered, normalized 0..1 uvs (window panes).
inline Part quad01PartRaw( double w, double h )
{
    Part part;
    const double P[12] = { -w / 2, -h / 2, 0, w / 2, -h / 2, 0, w / 2, h / 2, 0, -w / 2, h / 2, 0 };
    const double N[12] = { 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
    const double U[8] = { 0, 0, 1, 0, 1, 1, 0, 1 };
    for ( int i = 0; i < 12; ++i ) { part.p.push_back( (float)P[i] ); part.n.push_back( (float)N[i] ); }
    for ( int i = 0; i < 8; ++i ) part.uv.push_back( (float)U[i] );
    const unsigned I[6] = { 0, 1, 2, 0, 2, 3 };
    for ( int i = 0; i < 6; ++i ) part.idx.push_back( I[i] );
    return part;
}

// Flip triangles whose geometric normal disagrees with the average vertex normal.
inline Part& fixWinding( Part& part )
{
    for ( size_t t = 0; t + 2 < part.idx.size(); t += 3 )
    {
        const unsigned i0 = part.idx[t], i1 = part.idx[t + 1], i2 = part.idx[t + 2];
        V3 a( part.p[i0 * 3], part.p[i0 * 3 + 1], part.p[i0 * 3 + 2] );
        V3 b( part.p[i1 * 3], part.p[i1 * 3 + 1], part.p[i1 * 3 + 2] );
        V3 c( part.p[i2 * 3], part.p[i2 * 3 + 1], part.p[i2 * 3 + 2] );
        b.sub( a ); c.sub( a ); b.cross( c );
        const double nx = part.n[i0 * 3] + part.n[i1 * 3] + part.n[i2 * 3];
        const double ny = part.n[i0 * 3 + 1] + part.n[i1 * 3 + 1] + part.n[i2 * 3 + 1];
        const double nz = part.n[i0 * 3 + 2] + part.n[i1 * 3 + 2] + part.n[i2 * 3 + 2];
        if ( b.x * nx + b.y * ny + b.z * nz < 0 ) { part.idx[t + 1] = i2; part.idx[t + 2] = i1; }
    }
    return part;
}

// cached (GeoBuilder.quad01Part)
inline Part quad01Part( double w, double h )
{
    const std::string key = "q" + fixedN( w, 3 ) + "," + fixedN( h, 3 );
    return cachedPart( key, [&]() { return quad01PartRaw( w, h ); } );
}

// Convex planar polygon extruded by thickness against its normal. uDir: in-plane u direction.
inline Part slabPart( std::vector<V3> pts, double thickness, const V3* uDir = nullptr,
                      const V3* upHint = nullptr )
{
    const int m = (int)pts.size();
    V3 nrm;
    for ( int i = 0; i < m; ++i )
    {
        const V3& a = pts[i]; const V3& b = pts[( i + 1 ) % m];
        nrm.x += ( a.y - b.y ) * ( a.z + b.z );
        nrm.y += ( a.z - b.z ) * ( a.x + b.x );
        nrm.z += ( a.x - b.x ) * ( a.y + b.y );
    }
    nrm.normalize();
    if ( upHint && nrm.dot( *upHint ) < 0 )
    {
        std::reverse( pts.begin(), pts.end() );
        nrm.negate();
    }
    V3 u = uDir ? uDir->clone() : pts[1].clone().sub( pts[0] );
    u.sub( nrm.clone().multiplyScalar( u.dot( nrm ) ) ).normalize();
    const V3 v = nrm.clone().cross( u );
    const V3 off = nrm.clone().multiplyScalar( -thickness );
    Part part;
    double uMin = 1e30, vMin = 1e30;
    for ( const V3& q : pts ) { uMin = std::min( uMin, q.dot( u ) ); vMin = std::min( vMin, q.dot( v ) ); }
    const V3 o = u.clone().multiplyScalar( uMin ).add( v.clone().multiplyScalar( vMin ) );
    unsigned base = 0;
    for ( const V3& q : pts )
    {
        part.p.push_back( (float)q.x ); part.p.push_back( (float)q.y ); part.p.push_back( (float)q.z );
        part.n.push_back( (float)nrm.x ); part.n.push_back( (float)nrm.y ); part.n.push_back( (float)nrm.z );
        const V3 d = q.clone().sub( o );
        part.uv.push_back( (float)d.dot( u ) ); part.uv.push_back( (float)d.dot( v ) );
    }
    for ( int i = 1; i < m - 1; ++i ) { part.idx.push_back( base ); part.idx.push_back( base + i ); part.idx.push_back( base + i + 1 ); }
    if ( thickness > 0 )
    {
        base = (unsigned)( part.p.size() / 3 );
        for ( const V3& q : pts )
        {
            part.p.push_back( (float)( q.x + off.x ) ); part.p.push_back( (float)( q.y + off.y ) ); part.p.push_back( (float)( q.z + off.z ) );
            part.n.push_back( (float)-nrm.x ); part.n.push_back( (float)-nrm.y ); part.n.push_back( (float)-nrm.z );
            const V3 d = q.clone().sub( o );
            part.uv.push_back( (float)d.dot( u ) ); part.uv.push_back( (float)d.dot( v ) );
        }
        for ( int i = 1; i < m - 1; ++i ) { part.idx.push_back( base ); part.idx.push_back( base + i + 1 ); part.idx.push_back( base + i ); }
        for ( int i = 0; i < m; ++i )
        {
            const V3& a = pts[i]; const V3& b = pts[( i + 1 ) % m];
            const V3 e = b.clone().sub( a );
            const double L = e.length();
            const V3 sn = e.clone().cross( nrm ).normalize();
            base = (unsigned)( part.p.size() / 3 );
            const double P[12] = { a.x, a.y, a.z, b.x, b.y, b.z, b.x + off.x, b.y + off.y, b.z + off.z, a.x + off.x, a.y + off.y, a.z + off.z };
            for ( int k = 0; k < 12; ++k ) part.p.push_back( (float)P[k] );
            for ( int k = 0; k < 4; ++k ) { part.n.push_back( (float)sn.x ); part.n.push_back( (float)sn.y ); part.n.push_back( (float)sn.z ); }
            const double UV[8] = { 0, 0, 0, L, thickness, L, thickness, 0 };
            for ( int k = 0; k < 8; ++k ) part.uv.push_back( (float)UV[k] );
            part.idx.push_back( base ); part.idx.push_back( base + 2 ); part.idx.push_back( base + 1 );
            part.idx.push_back( base ); part.idx.push_back( base + 3 ); part.idx.push_back( base + 2 );
        }
    }
    fixWinding( part );
    return part;
}

// Catmull-Rom sampled sagging rope between two points (GeoBuilder.sagPoints).
inline std::vector<V3> sagPoints( const V3& a, const V3& b, double sag, int n = 8 )
{
    std::vector<V3> pts;
    for ( int i = 0; i <= n; ++i )
    {
        const double t = (double)i / n;
        pts.push_back( V3( a.x + ( b.x - a.x ) * t,
                           a.y + ( b.y - a.y ) * t - sag * 4 * t * ( 1 - t ),
                           a.z + ( b.z - a.z ) * t ) );
    }
    return pts;
}

// ============================================================================ Batch / Builder
// Tint: a constant colour, or a function of the local part position (reference supports both).
struct Tint
{
    std::array<double, 3> c = { 1.0, 1.0, 1.0 };
    std::function<std::array<double, 3>( double, double, double, size_t )> fn;
    Tint() {}
    Tint( double r, double g, double b ) { c = { r, g, b }; }
    Tint( const std::array<double, 3>& a ) : c( a ) {}
    Tint( std::function<std::array<double, 3>( double, double, double, size_t )> f ) : fn( std::move( f ) ) {}
};
inline Tint TINT1() { return Tint( 1.0, 1.0, 1.0 ); }

struct Batch
{
    std::vector<double> pos, nrm, uv, tint;
    // Per-vertex material parameters (the reference's vdata: seed / paint / pattern / weather etc.,
    // already remapped to the post-_assemble layout -- see remapData() in assemble()). 4 floats per
    // vertex; the reference keeps this next to pos/nrm/uv/tint and the materials read it directly.
    std::vector<float> data;
    std::vector<unsigned> idx;
    size_t vcount = 0;

    void add( const Part& part, const M4& m, const Tint& tintv, const std::array<double, 4>& d = { 0, 0, 0, 0 } )
    {
        M3 m3; m3.getNormalMatrix( m );
        const double* e = m.e; const double* ne = m3.e;
        const std::vector<float>& P = part.p;
        const std::vector<float>& N = part.n;
        const std::vector<float>& U = part.uv;
        const size_t base = vcount;
        const size_t nv = P.size() / 3;
        for ( size_t i = 0; i < nv; ++i )
        {
            const double x = P[i * 3], y = P[i * 3 + 1], z = P[i * 3 + 2];
            pos.push_back( e[0] * x + e[4] * y + e[8] * z + e[12] );
            pos.push_back( e[1] * x + e[5] * y + e[9] * z + e[13] );
            pos.push_back( e[2] * x + e[6] * y + e[10] * z + e[14] );
            const double nx = N[i * 3], ny = N[i * 3 + 1], nz = N[i * 3 + 2];
            const double tx = ne[0] * nx + ne[3] * ny + ne[6] * nz;
            const double ty = ne[1] * nx + ne[4] * ny + ne[7] * nz;
            const double tz = ne[2] * nx + ne[5] * ny + ne[8] * nz;
            const double l = jsOr1( std::sqrt( tx * tx + ty * ty + tz * tz ) );
            nrm.push_back( tx / l ); nrm.push_back( ty / l ); nrm.push_back( tz / l );
            uv.push_back( U[i * 2] ); uv.push_back( U[i * 2 + 1] );
            const std::array<double, 3> t = tintv.fn ? tintv.fn( x, y, z, i ) : tintv.c;
            tint.push_back( t[0] ); tint.push_back( t[1] ); tint.push_back( t[2] );
            data.push_back( (float)d[0] ); data.push_back( (float)d[1] );
            data.push_back( (float)d[2] ); data.push_back( (float)d[3] );
        }
        const bool flip = m.determinant() < 0;
        const std::vector<unsigned>& I = part.idx;
        for ( size_t k = 0; k < I.size(); k += 3 )
        {
            if ( flip ) { idx.push_back( (unsigned)( base + I[k] ) ); idx.push_back( (unsigned)( base + I[k + 2] ) ); idx.push_back( (unsigned)( base + I[k + 1] ) ); }
            else { idx.push_back( (unsigned)( base + I[k] ) ); idx.push_back( (unsigned)( base + I[k + 1] ) ); idx.push_back( (unsigned)( base + I[k + 2] ) ); }
        }
        vcount += nv;
    }

    // Stamp another batch (a prop prototype) into this one with a tint multiplier.
    void addBatch( const Batch& src, const M4& m, const std::array<double, 3>* tintMul = nullptr,
                   double seedOffset = 0.0 )
    {
        M3 m3; m3.getNormalMatrix( m );
        const double* e = m.e; const double* ne = m3.e;
        const size_t base = vcount;
        const size_t nv = src.vcount;
        for ( size_t i = 0; i < nv; ++i )
        {
            const double x = src.pos[i * 3], y = src.pos[i * 3 + 1], z = src.pos[i * 3 + 2];
            pos.push_back( e[0] * x + e[4] * y + e[8] * z + e[12] );
            pos.push_back( e[1] * x + e[5] * y + e[9] * z + e[13] );
            pos.push_back( e[2] * x + e[6] * y + e[10] * z + e[14] );
            const double nx = src.nrm[i * 3], ny = src.nrm[i * 3 + 1], nz = src.nrm[i * 3 + 2];
            const double tx = ne[0] * nx + ne[3] * ny + ne[6] * nz;
            const double ty = ne[1] * nx + ne[4] * ny + ne[7] * nz;
            const double tz = ne[2] * nx + ne[5] * ny + ne[8] * nz;
            const double l = jsOr1( std::sqrt( tx * tx + ty * ty + tz * tz ) );
            nrm.push_back( tx / l ); nrm.push_back( ty / l ); nrm.push_back( tz / l );
            uv.push_back( src.uv[i * 2] ); uv.push_back( src.uv[i * 2 + 1] );
            if ( tintMul )
            {
                tint.push_back( src.tint[i * 3] * ( *tintMul )[0] );
                tint.push_back( src.tint[i * 3 + 1] * ( *tintMul )[1] );
                tint.push_back( src.tint[i * 3 + 2] * ( *tintMul )[2] );
            }
            else
            {
                tint.push_back( src.tint[i * 3] ); tint.push_back( src.tint[i * 3 + 1] ); tint.push_back( src.tint[i * 3 + 2] );
            }
            // reference addBatch(): every copy gets its own seed so instances do not look identical
            if ( i * 4 + 3 < src.data.size() )
            {
                data.push_back( src.data[i * 4] + (float)seedOffset );
                data.push_back( src.data[i * 4 + 1] ); data.push_back( src.data[i * 4 + 2] );
                data.push_back( src.data[i * 4 + 3] );
            }
            else
            {
                data.push_back( (float)seedOffset ); data.push_back( 0.0f ); data.push_back( 0.0f ); data.push_back( 0.0f );
            }
        }
        const bool flip = m.determinant() < 0;
        for ( size_t k = 0; k < src.idx.size(); k += 3 )
        {
            if ( flip ) { idx.push_back( (unsigned)( base + src.idx[k] ) ); idx.push_back( (unsigned)( base + src.idx[k + 2] ) ); idx.push_back( (unsigned)( base + src.idx[k + 1] ) ); }
            else { idx.push_back( (unsigned)( base + src.idx[k] ) ); idx.push_back( (unsigned)( base + src.idx[k + 1] ) ); idx.push_back( (unsigned)( base + src.idx[k + 2] ) ); }
        }
        vcount += nv;
    }
};

// Options bag for the Builder emitters (mirrors the reference's options object).
struct Opt
{
    double rx = 0, ry = 0, rz = 0, sx = 1, sy = 1, sz = 1;
    int grain = -1, skip = 0, segs = -1, radial = -1, tubular = -1;   // -1 = emitter default
    bool capTop = true, capBot = false, swapUV = false;
    double arc = -1.0;
    double rRef = -1.0;
    double roll = 0.0, extend = 0.0;
    Tint tint;
    std::array<double, 4> data = { 0, 0, 0, 0 };
    bool hasUDir = false, hasUp = false;
    V3 uDir, up;
};

struct Builder
{
    std::vector<std::pair<std::string, Batch>> batches;
    M4 frame;
    std::vector<M4> stack;

    Batch& batch( const std::string& key )
    {
        for ( auto& kv : batches ) if ( kv.first == key ) return kv.second;
        batches.push_back( std::make_pair( key, Batch() ) );
        return batches.back().second;
    }
    Batch* find( const std::string& key )
    {
        for ( auto& kv : batches ) if ( kv.first == key ) return &kv.second;
        return nullptr;
    }
    void push( const M4& m ) { stack.push_back( frame ); frame = frame.clone().multiply( m ); }
    void pushAt( double x, double y, double z, double ry = 0, double rx = 0, double rz = 0 ) { push( mat4( x, y, z, ry, rx, rz ) ); }
    void pop() { frame = stack.back(); stack.pop_back(); }
    V3 toWorld( double x, double y, double z ) const { V3 v( x, y, z ); return v.applyMatrix4( frame ); }

    M4 localMat( const Opt& o, double x, double y, double z ) const
    {
        return optMat( x, y, z, o.rx, o.ry, o.rz, o.sx, o.sy, o.sz );
    }
    void add( const std::string& key, const Part& part, const M4& local, const Tint& tint,
              const std::array<double, 4>& data = { 0, 0, 0, 0 } )
    {
        M4 m4 = frame.clone().multiply( local );
        batch( key ).add( part, m4, tint, data );
    }
    void box( const std::string& key, double x, double y, double z, double sx, double sy, double sz, const Opt& o = Opt() )
    {
        Part part = boxPart( sx, sy, sz, o.grain, o.skip );
        add( key, part, localMat( o, x, y, z ), o.tint, o.data );
    }
    void cyl( const std::string& key, double x, double y, double z, double rTop, double rBot, double h, const Opt& o = Opt() )
    {
        const int segs = ( o.segs < 0 ) ? 8 : o.segs;
        const bool capTop = o.capTop;
        const bool capBot = o.capBot;
        const bool swap = o.swapUV;
        const double period = wrapPeriod( ( key == "roofMetal" && swap ) ? "roofMetalSwap" : key );
        Part part = cylPart( rTop, rBot, h, segs, capTop, capBot, swap, period );
        add( key, part, localMat( o, x, y, z ), o.tint, o.data );
    }
    void lathe( const std::string& key, double x, double y, double z,
                const std::vector<std::array<double, 2>>& profile, const Opt& o = Opt() )
    {
        Part part = lathePart( profile, ( o.segs < 0 ) ? 12 : o.segs, o.rRef, wrapPeriod( key ) );
        add( key, part, localMat( o, x, y, z ), o.tint, o.data );
    }
    void torus( const std::string& key, double x, double y, double z, double R, double r, const Opt& o = Opt() )
    {
        Part part = torusPart( R, r, ( o.radial < 0 ) ? 6 : o.radial, ( o.tubular < 0 ) ? 16 : o.tubular, o.arc );
        // reference: rope torus / tube carry the rope radius in vdata.y (remapped to 2 + radius)
        std::array<double, 4> d = o.data;
        if ( key == "rope" ) d[1] = r;
        add( key, part, localMat( o, x, y, z ), o.tint, d );
    }
    void part( const std::string& key, const Part& p, double x, double y, double z, const Opt& o = Opt() )
    {
        add( key, p, localMat( o, x, y, z ), o.tint, o.data );
    }
    // rectangular beam between two local points; w = width (horizontal), h = height (vertical-ish)
    void beam( const std::string& key, const V3& p0, const V3& p1, double w, double h, const Opt& o = Opt() )
    {
        V3 a = p1.clone().sub( p0 );
        const double L = a.length();
        if ( L < 1e-5 ) return;
        a.divideScalar( L );
        const V3 up = ( std::abs( a.y ) > 0.98 ) ? V3( 1, 0, 0 ) : V3( 0, 1, 0 );
        V3 c; c.crossVectors( a, up ).normalize();
        V3 b; b.crossVectors( c, a ).normalize();
        if ( o.roll )
        {
            const double cr = std::cos( o.roll ), sr = std::sin( o.roll );
            const V3 by = b.clone(), bz = c.clone();
            b.copy( by ).multiplyScalar( cr ).addScaledVector( bz, sr );
            c.copy( bz ).multiplyScalar( cr ).addScaledVector( by, -sr );
        }
        M4 m; m.makeBasis( a, b, c );
        m.setPosition( ( p0.x + p1.x ) / 2, ( p0.y + p1.y ) / 2, ( p0.z + p1.z ) / 2 );
        Part part = boxPart( L + o.extend, h, w, 0, o.skip );
        add( key, part, m, o.tint, o.data );
    }
    // round rod between two local points
    void rod( const std::string& key, const V3& p0, const V3& p1, double r0, double r1, const Opt& o = Opt() )
    {
        V3 a = p1.clone().sub( p0 );
        const double L = a.length();
        if ( L < 1e-5 ) return;
        a.divideScalar( L );
        Quat q; q.setFromUnitVectors( V3( 0, 1, 0 ), a );
        M4 m; m.compose( p0, q.x, q.y, q.z, q.w, 1, 1, 1 );
        const int segs = ( o.segs < 0 ) ? 6 : o.segs;
        Part part = cylPart( r1, r0, L, segs, o.capTop, o.capBot, false, wrapPeriod( key ) );
        add( key, part, m, o.tint, o.data );
    }
    void tube( const std::string& key, const std::vector<V3>& points, double radius, const Opt& o = Opt() )
    {
        Part part = tubePart( points, radius, o.radial );
        std::array<double, 4> d = o.data;
        if ( key == "rope" ) d[1] = radius;
        add( key, part, M4(), o.tint, d );
    }
    void slab( const std::string& key, const std::vector<V3>& pts, double thickness, const Opt& o = Opt() )
    {
        Part part = slabPart( pts, thickness, o.hasUDir ? &o.uDir : nullptr, o.hasUp ? &o.up : nullptr );
        add( key, part, M4(), o.tint, o.data );
    }
};

// ============================================================================ prop palette
namespace props
{
inline std::array<double, 3> arr( const std::array<double, 3>& a ) { return a; }

static const std::array<double, 3> C_iron = lin( 0x1d1c1b );
static const std::array<double, 3> C_galv = lin( 0x9aa0a2 );
static const std::array<double, 3> C_rubber = lin( 0x141414 );
static const std::array<double, 3> C_brass = lin( 0xb08d4a );
static const std::array<double, 3> C_rope = lin( 0xb49a6c );
static const std::array<double, 3> C_ropeDark = lin( 0x7d6a4a );
static const std::array<double, 3> C_ropeBlue = lin( 0x3e6f8e );
static const std::array<double, 3> C_white = lin( 0xf2efe6 );
static const std::array<double, 3> C_orange = lin( 0xe8622a );
static const std::array<double, 3> C_red = lin( 0xc23b2e );
static const std::array<double, 3> C_yellow = lin( 0xf0c23a );
static const std::array<double, 3> C_green = lin( 0x3f7f55 );
static const std::array<double, 3> C_blue = lin( 0x2f6fa8 );
static const std::array<double, 3> C_black = lin( 0x202020 );
static const std::array<double, 3> C_glassWarm = lin( 0xfff0d0 );
static const std::array<double, 3> C_straw = lin( 0xc9b27a );
static const std::array<double, 3> WHITE1 = { 1.0, 1.0, 1.0 };

// ---- mooring / furniture / gear emitters (Props.js) -------------------------------------
inline void ropeCoil( Builder& B, double x, double y, double z, double r0 = 0.09, double r1 = 0.32,
                      double turns = 5, double seed = 0.5, const std::array<double, 3>& tint = C_rope )
{
    std::vector<V3> pts;
    const int n = (int)( turns * 12 );
    for ( int i = 0; i <= n; ++i )
    {
        const double t = (double)i / n;
        const double a = t * turns * PI * 2;
        const double r = r0 + ( r1 - r0 ) * t;
        pts.push_back( V3( x + std::cos( a ) * r, y + 0.02 + std::sin( a * 3.1 ) * 0.004, z + std::sin( a ) * r ) );
    }
    const V3 last = pts.back();
    pts.push_back( V3( last.x + 0.25, y + 0.02, last.z + 0.3 ) );
    Opt o; o.radial = 4; o.tint = tint;
    B.tube( "rope", pts, 0.02, o );
    std::vector<V3> pts2;
    for ( int i = 0; i <= 24; ++i )
    {
        const double a = (double)i / 24 * PI * 4 + 1.3;
        const double r = r0 + 0.05 + ( r1 - r0 - 0.1 ) * i / 24;
        pts2.push_back( V3( x + std::cos( a ) * r, y + 0.055, z + std::sin( a ) * r ) );
    }
    Opt o2; o2.radial = 4; o2.tint = tint;
    B.tube( "rope", pts2, 0.02, o2 );
}

inline std::array<double, 3> lantern( Builder& B, double x, double y, double z, double seed = 0.5,
                                      double scale = 1 )
{
    const double s = scale;
    const std::array<double, 3> t = C_iron;
    const std::array<double, 4> d = HARD( seed, 0.35, 0.5, 0.45 );
    Opt o; o.tint = t; o.data = d;
    o.rx = PI / 2; o.radial = 3; o.tubular = 6;
    B.torus( "hard", x, y - 0.02 * s, z, 0.02 * s, 0.005 * s, o );
    Opt o2; o2.tint = t; o2.data = d; o2.segs = 6; o2.capTop = true; o2.capBot = true;
    B.cyl( "hard", x, y - 0.13 * s, z, 0.02 * s, 0.12 * s, 0.1 * s, o2 );
    Opt o3; o3.tint = t; o3.data = d; o3.segs = 6; o3.capBot = true;
    B.cyl( "hard", x, y - 0.155 * s, z, 0.125 * s, 0.125 * s, 0.025 * s, o3 );
    const double gy = y - 0.355 * s;
    Opt o4; o4.tint = C_glassWarm; o4.data = { seed, 1, 1, 0 }; o4.segs = 6; o4.capTop = false;
    B.cyl( "glass", x, gy, z, 0.085 * s, 0.075 * s, 0.2 * s, o4 );
    Opt o5; o5.tint = t; o5.data = d; o5.skip = 12;
    for ( int i = 0; i < 4; ++i )
    {
        const double a = (double)i / 4 * PI * 2 + PI / 4;
        B.box( "hard", x + std::cos( a ) * 0.085 * s, gy + 0.1 * s, z + std::sin( a ) * 0.085 * s,
               0.014 * s, 0.2 * s, 0.014 * s, o5 );
    }
    Opt o6; o6.tint = t; o6.data = d; o6.segs = 6; o6.capBot = true;
    B.cyl( "hard", x, gy - 0.04 * s, z, 0.1 * s, 0.07 * s, 0.04 * s, o6 );
    return { x, gy + 0.1 * s, z };
}

inline V3 wallLantern( Builder& B, double x, double y, double z, double seed = 0.5 )
{
    const std::array<double, 3> t = C_iron;
    const std::array<double, 4> d = HARD( seed, 0.3, 0.5, 0.45 );
    Opt o; o.tint = t; o.data = d;
    B.box( "hard", x, y, z + 0.01, 0.08, 0.16, 0.02, o );
    Opt o2; o2.tint = t; o2.data = d; o2.segs = 5;
    B.rod( "hard", V3( x, y + 0.02, z + 0.01 ), V3( x, y + 0.05, z + 0.2 ), 0.01, 0.01, o2 );
    const std::array<double, 3> c = lantern( B, x, y + 0.05, z + 0.2, seed, 0.75 );
    return B.toWorld( c[0], c[1], c[2] );
}

inline V3 lampPost( Builder& B, double x, double y, double z, double armYaw, double h = 3.2,
                    double seed = 0.5 )
{
    const std::array<double, 4> wd = WOOD( seed, 0.75, 0.62, 0 );
    const std::array<double, 3> pc = lin( 0xd6cfbd );
    Opt o; o.grain = 1; o.tint = pc; o.data = wd;
    B.box( "wood", x, y + h / 2, z, 0.14, h, 0.14, o );
    Opt o1; o1.grain = 0; o1.tint = pc; o1.data = wd;
    B.box( "wood", x, y + h + 0.03, z, 0.18, 0.06, 0.18, o1 );
    B.pushAt( x, y, z, armYaw );
    const std::array<double, 3> t = C_iron;
    const std::array<double, 4> d = HARD( seed, 0.35, 0.5, 0.45 );
    const double ay = h - 0.18;
    Opt o2; o2.tint = t; o2.data = d;
    B.box( "hard", 0, ay, 0.35, 0.035, 0.035, 0.62, o2 );
    Opt o3; o3.tint = t; o3.data = d; o3.segs = 5;
    B.rod( "hard", V3( 0, ay - 0.35, 0.075 ), V3( 0, ay - 0.01, 0.4 ), 0.012, 0.012, o3 );
    Opt o4; o4.tint = t; o4.data = d; o4.ry = PI / 2; o4.rz = PI / 2; o4.radial = 3; o4.tubular = 8;
    B.torus( "hard", 0, ay - 0.08, 0.2, 0.08, 0.008, o4 );
    const std::array<double, 3> c = lantern( B, 0, ay - 0.02, 0.6, seed );
    const V3 w = B.toWorld( c[0], c[1], c[2] );
    B.pop();
    return w;
}

inline V3 pathLight( Builder& B, double x, double y, double z, double seed = 0.5 )
{
    const std::array<double, 4> wd = WOOD( seed, 0.8, 0, 0 );
    Opt o; o.grain = 1; o.tint = TINT1(); o.data = wd;
    B.box( "wood", x, y + 0.55, z, 0.12, 1.1, 0.12, o );
    Opt o1; o1.grain = 0; o1.tint = TINT1(); o1.data = wd;
    B.box( "wood", x, y + 1.12, z, 0.16, 0.04, 0.16, o1 );
    const std::array<double, 3> t = C_iron;
    const std::array<double, 4> d = HARD( seed, 0.35, 0.5, 0.45 );
    const double gy = y + 1.14;
    Opt o2; o2.tint = t; o2.data = d; o2.segs = 8; o2.capBot = true;
    B.cyl( "hard", x, gy, z, 0.07, 0.07, 0.03, o2 );
    Opt o3; o3.tint = C_glassWarm; o3.data = { seed, 1, 1, 0 }; o3.segs = 8; o3.capTop = false;
    B.cyl( "glass", x, gy + 0.03, z, 0.06, 0.06, 0.15, o3 );
    Opt o4; o4.tint = t; o4.data = d; o4.segs = 8; o4.capBot = true;
    B.cyl( "hard", x, gy + 0.18, z, 0.015, 0.1, 0.07, o4 );
    return B.toWorld( x, gy + 0.1, z );
}

inline void bench( Builder& B, double x, double y, double z, double ry = 0, double len = 1.6,
                   double seed = 0.5, const std::array<double, 3>* paint = nullptr )
{
    B.pushAt( x, y, z, ry );
    const std::array<double, 3> tint = paint ? *paint : WHITE1;
    auto wd = [&]( double s ) { return WOOD( s, 0.8, paint ? 0.55 : 0, 0 ); };
    for ( int i = 0; i < 3; ++i )
    {
        Opt o; o.grain = 0; o.tint = tint; o.data = wd( seed + i * 0.1 );
        B.box( "wood", 0, 0.44, -0.13 + i * 0.13, len, 0.04, 0.11, o );
    }
    const double sides[2] = { -len / 2 + 0.15, len / 2 - 0.15 };
    for ( double sx : sides )
    {
        Opt o; o.grain = 1; o.tint = tint; o.data = wd( seed + 0.5 );
        B.box( "wood", sx, 0.21, -0.13, 0.07, 0.42, 0.07, o );
        Opt o2; o2.grain = 1; o2.tint = tint; o2.data = wd( seed + 0.6 );
        B.box( "wood", sx, 0.21, 0.13, 0.07, 0.42, 0.07, o2 );
        Opt o3; o3.grain = 2; o3.tint = tint; o3.data = wd( seed + 0.7 );
        B.box( "wood", sx, 0.4, 0, 0.06, 0.05, 0.4, o3 );
        Opt o4; o4.tint = tint; o4.data = wd( seed + 0.8 );
        B.beam( "wood", V3( sx, 0.42, -0.2 ), V3( sx, 0.9, -0.28 ), 0.06, 0.05, o4 );
    }
    Opt o5; o5.grain = 0; o5.rx = -0.16; o5.tint = tint; o5.data = wd( seed + 0.3 );
    B.box( "wood", 0, 0.68, -0.245, len, 0.1, 0.03, o5 );
    Opt o6; o6.grain = 0; o6.rx = -0.16; o6.tint = tint; o6.data = wd( seed + 0.4 );
    B.box( "wood", 0, 0.84, -0.27, len, 0.1, 0.03, o6 );
    B.pop();
}

inline void bucket( Builder& B, double x, double y, double z,
                    const std::array<double, 3>& tint = C_blue, double seed = 0.5 )
{
    const std::vector<std::array<double, 2>> prof = {
        { 0.0, 0.0 }, { 0.1, 0.0 }, { 0.1, 0.0 }, { 0.135, 0.28 },
        { 0.142, 0.295 }, { 0.13, 0.29 }, { 0.095, 0.03 }, { 0.0, 0.03 }
    };
    Opt o; o.segs = 12; o.tint = tint; o.data = HARD( seed, 0, 0, 0.5 );
    B.lathe( "hard", x, y, z, prof, o );
    Opt o2; o2.rz = PI / 2; o2.arc = PI; o2.radial = 4; o2.tubular = 10;
    o2.tint = C_galv; o2.data = HARD( seed, 0.2, 0.8, 0.4 );
    B.torus( "hard", x, y + 0.29, z, 0.14, 0.006, o2 );
}

// Fisherman's float. kind 0: egg float, 1: lobster spar buoy, 2: round float
inline void buoy( Builder& B, double x, double y, double z, const std::array<double, 3>& colA,
                  const std::array<double, 3>& colB, int kind = 0, double seed = 0.5,
                  double o_ry = 0, double o_rx = 0, double o_rz = 0 )
{
    B.pushAt( x, y, z, o_ry, o_rx, o_rz );
    const std::array<double, 4> d = HARD( seed, 0, 0, 0.42 );
    if ( kind == 0 )
    {
        const std::vector<std::array<double, 2>> prof = {
            { 0.0, 0.0 }, { 0.08, 0.025 }, { 0.125, 0.12 }, { 0.1, 0.25 }, { 0.04, 0.305 }, { 0.0, 0.31 }
        };
        Opt o; o.segs = 8; o.data = d;
        o.tint = Tint( std::function<std::array<double, 3>( double, double, double, size_t )>(
            [colA, colB]( double, double py, double, size_t ) { return py > 0.15 ? colA : colB; } ) );
        B.lathe( "hard", 0, 0, 0, prof, o );
        Opt o2; o2.rx = PI / 2; o2.radial = 3; o2.tubular = 6; o2.tint = C_black; o2.data = d;
        B.torus( "hard", 0, 0.335, 0, 0.025, 0.008, o2 );
    }
    else if ( kind == 1 )
    {
        const std::vector<std::array<double, 2>> prof = {
            { 0.0, 0.0 }, { 0.05, 0.0 }, { 0.09, 0.08 }, { 0.09, 0.32 }, { 0.05, 0.4 }, { 0.0, 0.4 }
        };
        Opt o; o.segs = 8; o.data = d;
        o.tint = Tint( std::function<std::array<double, 3>( double, double, double, size_t )>(
            [colA, colB]( double, double py, double, size_t ) { return ( py > 0.14 && py < 0.26 ) ? colB : colA; } ) );
        B.lathe( "hard", 0, 0, 0, prof, o );
        Opt o2; o2.segs = 5; o2.data = WOOD( seed, 0.8, 0, 0 );
        B.cyl( "wood", 0, 0.38, 0, 0.012, 0.014, 0.5, o2 );
        Opt o3; o3.segs = 5; o3.data = WOOD( seed, 0.8, 0, 0 );
        B.cyl( "wood", 0, -0.12, 0, 0.014, 0.012, 0.14, o3 );
    }
    else
    {
        const std::vector<std::array<double, 2>> prof = { { 0.0, 0.0 }, { 0.08, 0.03 }, { 0.09, 0.12 }, { 0.0, 0.2 } };
        Opt o; o.segs = 7; o.tint = colA; o.data = d;
        B.lathe( "hard", 0, 0, 0, prof, o );
    }
    B.pop();
}

// a string of floats hanging from two points
inline void buoyString( Builder& B, const std::array<double, 3>& a, const std::array<double, 3>& b,
                        int count, Rand& rand, double sag = 0.25 )
{
    const std::vector<V3> pts = sagPoints( V3( a[0], a[1], a[2] ), V3( b[0], b[1], b[2] ), sag, 10 );
    Opt o; o.radial = 4; o.tint = C_rope; o.data = { rand.next(), 0, 0, 0 };
    B.tube( "rope", pts, 0.01, o );
    const std::array<std::array<double, 3>, 2> pal[6] = {
        { C_orange, C_white }, { C_red, C_white }, { C_yellow, C_black },
        { C_white, C_blue }, { C_green, C_yellow }, { C_orange, C_orange } };
    for ( int i = 0; i < count; ++i )
    {
        const double t = ( (double)i + 0.5 ) / count;
        const int pi = (int)jsRound( t * 10 );
        const V3& p = pts[pi];
        const int k = rand.pickIndex( 6 );
        const int kind = rand.chance( 0.5 ) ? 0 : 2;
        // JS draws the seed before the rz; C++ function-argument order is unspecified
        const double seed = rand.next();
        const double rz = rand.range( -0.15, 0.15 );
        buoy( B, p.x, p.y - 0.34, p.z, pal[k][0], pal[k][1], kind, seed, 0, 0, rz );
    }
}

// oar lying from p0 (grip) to p1 (blade tip)
inline void oar( Builder& B, const std::array<double, 3>& p0, const std::array<double, 3>& p1,
                 double seed = 0.5, const std::array<double, 3>* bladeTint = nullptr )
{
    V3 v( p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] );
    const double L = v.length();
    v.divideScalar( L );
    const double bs = L - 0.55;
    const std::array<double, 3> pb = { p0[0] + v.x * bs, p0[1] + v.y * bs, p0[2] + v.z * bs };
    Opt o; o.segs = 6; o.data = WOOD( seed, 0.55, 0, 0 );
    B.rod( "wood", V3( p0[0], p0[1], p0[2] ), V3( pb[0], pb[1], pb[2] ), 0.022, 0.024, o );
    Opt o2; o2.tint = bladeTint ? *bladeTint : WHITE1;
    o2.data = WOOD( seed + 0.2, 0.5, bladeTint ? 0.6 : 0, 0 );
    B.beam( "wood", V3( pb[0], pb[1], pb[2] ), V3( p1[0], p1[1], p1[2] ), 0.14, 0.018, o2 );
}

// ------------------------------------------------------------------ rowboat
struct HullSection { double halfB, sheer, keel, z; };
inline HullSection hullSection( double t, double L, double Bm, double D )
{
    const double f = ( t < 0.42 ) ? 0.7 + 0.3 * std::sin( PI / 2 * t / 0.42 )
                                  : std::pow( std::cos( PI / 2 * ( t - 0.42 ) / 0.58 ), 0.85 );
    HullSection s;
    s.halfB = Bm / 2 * f;
    s.sheer = D + 0.09 * std::pow( 2 * t - 1, 2 ) + 0.1 * t * t;
    s.keel = 0.05 * std::pow( std::max( 0.0, 0.45 - t ) / 0.45, 2 ) +
             0.42 * std::pow( std::max( 0.0, t - 0.62 ) / 0.38, 2.2 );
    s.z = ( t - 0.5 ) * L;
    return s;
}

struct RowboatOpt
{
    double length = 4.1, beam = 1.38, depth = 0.52, seed = 0.5, rx = 0, rz = 0;
    bool upsideDown = false, oars = true, interior = true;
    std::array<double, 3> hull = lin( 0x2f7f8f ), bottom = lin( 0x8f3a2a ), trim = C_white;
};

inline void rowboat( Builder& B, double x, double y, double z, double ry, const RowboatOpt& o )
{
    const double L = o.length, Bm = o.beam, D = o.depth;
    const double seed = o.seed;
    const std::array<double, 3> hullCol = o.hull;
    const std::array<double, 3> bottomCol = o.bottom;
    const std::array<double, 3> trimCol = o.trim;
    const bool upside = o.upsideDown;
    B.pushAt( x, y, z, ry, o.rx, ( upside ? PI : 0 ) + o.rz );
    if ( upside ) B.push( mat4( 0, -( D + 0.035 ), 0 ) );

    const int NT = 16, NS = 10;
    auto secPoint = [&]( double t, double s ) -> std::array<double, 3>
    {
        const HullSection S = hullSection( t, L, Bm, D );
        const double a = std::abs( s );
        const double ang = a * PI / 2;
        const double xx = S.halfB * ( ( s < 0 ) ? -1.0 : 1.0 ) * std::pow( std::sin( ang ), 0.85 );
        const double yy = S.keel + ( S.sheer - S.keel ) * ( 1 - std::pow( std::cos( ang ), 1.25 ) );
        return { xx, yy, S.z };
    };
    struct SV { double p[3], n[3]; double s, t; };
    std::vector<SV> outer, inner;
    const double eps = 1e-3;
    auto buildSurface = [&]( double inset, std::vector<SV>& list )
    {
        for ( int j = 0; j <= NS; ++j )
            for ( int i = 0; i <= NT; ++i )
            {
                const double t = 0.02 + 0.96 * i / NT, s = -1 + 2.0 * j / NS;
                const std::array<double, 3> p = secPoint( t, s );
                const std::array<double, 3> pt = secPoint( std::min( 1.0, t + eps ), s );
                const std::array<double, 3> pt2 = secPoint( std::max( 0.0, t - eps ), s );
                const std::array<double, 3> ps = secPoint( t, std::min( 1.0, s + eps ) );
                const std::array<double, 3> ps2 = secPoint( t, std::max( -1.0, s - eps ) );
                V3 dt( pt[0] - pt2[0], pt[1] - pt2[1], pt[2] - pt2[2] );
                V3 ds( ps[0] - ps2[0], ps[1] - ps2[1], ps[2] - ps2[2] );
                V3 n = dt.clone().cross( ds ).normalize();
                const double cx = p[0], cy = p[1] - D * 0.9;
                if ( n.x * cx + n.y * cy < 0 ) n.negate();
                SV v;
                v.p[0] = p[0] - n.x * inset; v.p[1] = p[1] - n.y * inset; v.p[2] = p[2] - n.z * inset;
                v.n[0] = n.x; v.n[1] = n.y; v.n[2] = n.z; v.s = s; v.t = t;
                list.push_back( v );
            }
    };
    buildSurface( 0, outer );
    auto girth = [&]( int j ) { return std::abs( -1 + 2.0 * j / NS ) * ( Bm * 0.5 + D ) * 0.9; };
    auto hullPart = [&]( const std::vector<SV>& list, bool flip )
    {
        return gridPart( NT, NS, [&]( int i, int j, double* p, double* n, double* uv )
        {
            const SV& v = list[j * ( NT + 1 ) + i];
            p[0] = v.p[0]; p[1] = v.p[1]; p[2] = v.p[2];
            n[0] = flip ? -v.n[0] : v.n[0];
            n[1] = flip ? -v.n[1] : v.n[1];
            n[2] = flip ? -v.n[2] : v.n[2];
            uv[0] = v.t * L;
            uv[1] = girth( j );
        } );
    };
    const double waterline = D * 0.42;
    {
        Opt o1; o1.tint = Tint( std::function<std::array<double, 3>( double, double, double, size_t )>(
            [bottomCol, hullCol, waterline]( double, double py, double, size_t )
            { return py < waterline ? bottomCol : hullCol; } ) );
        o1.data = WOOD( seed, 0.5, 0.7, 1 );
    B.add( "wood", hullPart( outer, false ), M4(), o1.tint, o1.data );
    }
    if ( ! upside || o.interior )
    {
        buildSurface( 0.03, inner );
        Opt o2; o2.tint = lin( 0xd8d2c0 ); o2.data = WOOD( seed + 0.3, 0.55, 0.6, 5 );
    B.add( "wood", hullPart( inner, true ), M4(), o2.tint, o2.data );
    }
    for ( int sideI = 0; sideI < 2; ++sideI )
    {
        const double side = ( sideI == 0 ) ? -1.0 : 1.0;
        std::vector<V3> pts;
        for ( int i = 0; i <= NT; ++i )
        {
            const double t = 0.02 + 0.96 * i / NT;
            const std::array<double, 3> p = secPoint( t, side );
            pts.push_back( V3( p[0] - side * 0.012, p[1] + 0.01, p[2] ) );
        }
        Opt o3; o3.radial = 4; o3.tint = trimCol; o3.data = WOOD( seed + 0.1, 0.6, 0.65, 0 );
        B.tube( "wood", pts, 0.028, o3 );
    }
    std::vector<V3> keelPts;
    for ( int i = 0; i <= NT; ++i )
    {
        const double t = 0.02 + 0.96 * i / NT;
        const std::array<double, 3> p = secPoint( t, 0 );
        keelPts.push_back( V3( 0, p[1] - 0.015, p[2] ) );
    }
    {
        Opt o4; o4.radial = 4; o4.tint = bottomCol; o4.data = WOOD( seed + 0.2, 0.6, 0.6, 0 );
        B.tube( "wood", keelPts, 0.028, o4 );
    }
    std::vector<V3> tr;
    for ( int j = 0; j <= 10; ++j )
    {
        const std::array<double, 3> p = secPoint( 0.02, -1 + 2.0 * j / 10 );
        tr.push_back( V3( p[0], p[1], p[2] ) );
    }
    {
        const V3 uDir( 1, 0, 0 ), up( 0, 0, -1 );
        Opt o5; o5.hasUDir = true; o5.uDir = uDir; o5.hasUp = true; o5.up = up;
        o5.tint = hullCol; o5.data = WOOD( seed + 0.4, 0.55, 0.7, 6 );
        B.slab( "wood", tr, 0.035, o5 );
    }
    if ( ! upside )
    {
        const double ts[2] = { 0.3, 0.62 };
        for ( double t : ts )
        {
            const HullSection S = hullSection( t, L, Bm, D );
            Opt o6; o6.grain = 0; o6.tint = trimCol; o6.data = WOOD( seed + t, 0.6, 0.6, 0 );
            B.box( "wood", 0, S.sheer - 0.17, S.z, S.halfB * 1.85, 0.035, 0.22, o6 );
        }
        if ( o.oars )
        {
            oar( B, { -0.3, D * 0.55, -1.2 }, { -0.35, D * 0.4, 1.35 }, seed + 0.1 );
            oar( B, { 0.32, D * 0.55, -1.1 }, { 0.28, D * 0.45, 1.4 }, seed + 0.7 );
        }
    }
    if ( upside ) B.pop();
    B.pop();
}

// Derelict hull half buried in the sand.
inline void wreck( Builder& B, double x, double y, double z, double ry, Rand& rand,
                   double length = 7.5, double beam = 2.6, double depth = 1.3,
                   double o_rx = 0, double o_rz = 0 )
{
    const double L = length, Bm = beam, D = depth;
    B.pushAt( x, y, z, ry, o_rx, o_rz );
    auto wd = [&]() { const double s = rand.next(); const double w = rand.range( 0.9, 1.0 ); return WOOD( s, w ); };
    const std::array<double, 3> tone = { 0.78, 0.74, 0.7 };
    std::vector<V3> keel;
    for ( int i = 0; i <= 10; ++i )
    {
        const double t = (double)i / 10;
        keel.push_back( V3( 0, 0.12 * std::pow( 2 * t - 1, 4 ) + ( t > 0.85 ? ( t - 0.85 ) * 3.5 : 0 ),
                            ( t - 0.5 ) * L ) );
    }
    {
        Opt o; o.radial = 5; o.tint = tone; o.data = wd();
        B.tube( "wood", keel, 0.1, o );
    }
    const int nr = 11;
    for ( int i = 1; i < nr; ++i )
    {
        const double t = (double)i / nr;
        const double half = Bm / 2 * std::pow( std::sin( PI * ( 0.08 + 0.84 * t ) ), 0.7 );
        const double zz = ( t - 0.5 ) * L;
        for ( int sideI = 0; sideI < 2; ++sideI )
        {
            const double side = ( sideI == 0 ) ? -1.0 : 1.0;
            if ( rand.chance( 0.18 ) ) continue;
            const double keep = rand.chance( 0.35 ) ? rand.range( 0.35, 0.8 ) : 1.0;
            std::vector<V3> pts;
            for ( int k = 0; k <= 6; ++k )
            {
                const double a = (double)k / 6 * keep;
                const double ang = a * PI / 2;
                pts.push_back( V3( side * half * std::sin( ang ),
                                   D * ( 1 - std::cos( ang ) ) * 1.05 + 0.05,
                                   zz + rand.range( -0.02, 0.02 ) ) );
            }
            Opt o; o.radial = 4; o.tint = tone; o.data = wd();
            B.tube( "wood", pts, 0.055, o );
        }
    }
    for ( int k = 0; k < 3; ++k )
    {
        const double a = ( 0.25 + k * 0.14 ) * PI / 2;
        const double t0 = 0.2 + rand.range( 0, 0.1 ), t1 = 0.55 + rand.range( 0, 0.2 );
        const std::array<double, 3> p0 = { Bm / 2 * 0.95 * std::sin( a ) + 0.05,
                                           D * ( 1 - std::cos( a ) ) + 0.05, ( t0 - 0.5 ) * L };
        const std::array<double, 3> p1 = { Bm / 2 * 0.95 * std::sin( a ) + 0.05,
                                           D * ( 1 - std::cos( a ) ) + 0.05, ( t1 - 0.5 ) * L };
        Opt o; o.roll = -a; o.tint = tone; o.data = wd();
        B.beam( "wood", V3( p0[0], p0[1], p0[2] ), V3( p1[0], p1[1], p1[2] ), 0.035, 0.2, o );
    }
    B.pop();
}

// Net drying rack: two T-posts with a pole and a draped net. Local frame along x.
inline void netRack( Builder& B, double x, double gy, double z, double ry, double len = 3.2,
                     const std::array<double, 3>& netTint = lin( 0x3f6f5f ), double seed = 0.5,
                     const std::function<double( double, double )>& groundFn = nullptr )
{
    B.pushAt( x, 0, z, ry );
    const double h = 1.95;
    const std::array<double, 4> wd = WOOD( seed, 0.85, 0, 0 );
    for ( int si = 0; si < 2; ++si )
    {
        const double sx = ( si == 0 ) ? -len / 2 : len / 2;
        const double g = groundFn ? groundFn( sx, 0 ) : gy;
        Opt o; o.segs = 6; o.data = wd;
        B.cyl( "wood", sx, g - 0.4, 0, 0.055, 0.065, h + 0.45, o );
        Opt o2; o2.grain = 2; o2.data = wd;
        B.box( "wood", sx, g + h - 0.02, 0, 0.08, 0.08, 0.6, o2 );
    }
    const double gm = groundFn ? ( groundFn( -len / 2, 0 ) + groundFn( len / 2, 0 ) ) / 2 : gy;
    {
        Opt o; o.segs = 6; o.data = WOOD( seed + 0.3, 0.8, 0, 0 );
        B.rod( "wood", V3( -len / 2 - 0.2, gm + h + 0.05, 0 ), V3( len / 2 + 0.2, gm + h + 0.05, 0 ),
               0.04, 0.04, o );
    }
    const int NX = 18, NY = 12;
    const double top = gm + h + 0.09;
    const double drop = h - 0.35;
    Part part = gridPart( NX, NY, [&]( int i, int j, double* p, double* n, double* uv )
    {
        const double u = (double)i / NX, v = (double)j / NY;
        const double xx = ( u - 0.5 ) * ( len - 0.3 );
        const double side = ( v < 0.5 ) ? 1.0 : -1.0;
        const double a = std::abs( v - 0.5 ) * 2;
        const double fold = std::sin( u * 23 + v * 3 ) * 0.04 + std::sin( u * 7.3 ) * 0.05;
        const double yy = top - a * drop + std::sin( u * PI ) * a * 0.1;
        const double zz = side * ( 0.04 + a * 0.22 + fold * a );
        p[0] = xx; p[1] = yy; p[2] = zz;
        n[0] = 0; n[1] = 0.2; n[2] = side;
        uv[0] = xx; uv[1] = v * drop * 2;
    } );
    B.add( "net", part, M4(), Tint( netTint ) );
    for ( int sideI = 0; sideI < 2; ++sideI )
    {
        const double side = ( sideI == 0 ) ? -1.0 : 1.0;
        for ( int i = 0; i < 5; ++i )
        {
            const double xx = ( ( i + 0.5 ) / 5 - 0.5 ) * ( len - 0.4 );
            buoy( B, xx, top - drop - 0.06, side * 0.27, C_orange, C_orange, 2, seed + i * 0.1,
                  0, side * 0.2, 0 );
        }
    }
    B.pop();
}

// A-frame fish drying rack with rows of split, salted fish hung by the tail.
inline void fishTwine( Builder& B, const std::array<double, 3>& a, const std::array<double, 3>& b,
                       double seed = 0.5, double loop = 0.018 )
{
    Opt o; o.radial = 3; o.tint = C_rope; o.data = { seed, 0, 0, 0 };
    B.tube( "rope", { V3( a[0], a[1], a[2] ), V3( b[0], b[1] + loop * 0.5, b[2] ) }, 0.0035, o );
    std::vector<V3> pts;
    for ( int i = 0; i <= 8; ++i )
    {
        const double t = (double)i / 8 * PI * 2;
        pts.push_back( V3( b[0] + std::cos( t ) * loop, b[1] + std::sin( t * 2 ) * 0.003,
                           b[2] + std::sin( t ) * loop * 0.6 ) );
    }
    Opt o2; o2.radial = 3; o2.tint = C_rope; o2.data = { seed, 0, 0, 0 };
    B.tube( "rope", pts, 0.003, o2 );
}

inline void fishRack( Builder& B, double x, double gy, double z, double ry, double len = 2.6,
                     double seed = 0.5, Rand* rand = nullptr )
{
    B.pushAt( x, gy, z, ry );
    const std::array<double, 4> wd = WOOD( seed, 0.9, 0, 0 );
    for ( int si = 0; si < 2; ++si )
    {
        const double sx = ( si == 0 ) ? -len / 2 : len / 2;
        Opt o; o.segs = 5; o.data = wd;
        B.rod( "wood", V3( sx, -0.2, -0.7 ), V3( sx, 2.05, 0.05 ), 0.035, 0.03, o );
        Opt o2; o2.segs = 5; o2.data = wd;
        B.rod( "wood", V3( sx, -0.2, 0.7 ), V3( sx, 2.05, -0.05 ), 0.035, 0.03, o2 );
    }
    const std::array<int, 4> kinds = { 0, 1, 2, 1 };  // jack, mullet, redSnapper, mullet (display only)
    Rand fr( (uint32_t)(uint64_t)std::floor( seed * 4294967296.0 ) );
    const double rows[3][2] = { { 1.95, 0 }, { 1.25, -0.36 }, { 1.25, 0.36 } };
    for ( int r = 0; r < 3; ++r )
    {
        const double py = rows[r][0], pz = rows[r][1];
        Opt o; o.segs = 5; o.data = WOOD( seed + py, 0.85, 0, 0 );
        B.rod( "wood", V3( -len / 2 - 0.15, py, pz ), V3( len / 2 + 0.15, py, pz ), 0.025, 0.025, o );
        const int n = (int)std::floor( len / 0.22 );
        for ( int i = 0; i < n; ++i )
        {
            if ( rand && rand->chance( 0.4 ) ) continue;
            const double l = ( rand ? rand->range( 0.3, 0.42 ) : 0.36 ) * 1.35;
            const double xx = -len / 2 + 0.15 + i * ( len - 0.3 ) / ( n - 1 ) + fr.range( -0.03, 0.03 );
            const double drop = fr.range( 0.05, 0.1 );
            const double s = seed + i * 0.07 + py;
            (void)kinds; (void)l;
            fishTwine( B, { xx, py - 0.02, pz }, { xx, py - drop, pz }, s, 0.012 );
            // fish(...) is a separate instanced mesh (not part of this asset), but the reference
            // still evaluates its options: ry / sag / curl each draw from the local Rand
            (void)fr.range( -0.25, 0.25 );
            (void)fr.range( -0.25, 0.25 );
            (void)fr.range( -0.35, 0.1 );
        }
    }
    B.pop();
}

// Fence along a local polyline of {x, z} points. style: picket | rail
inline void fence( Builder& B, const std::vector<std::array<double, 2>>& pts,
                   const std::function<double( double, double )>& groundFn, const std::string& style,
                   const std::array<double, 3>& tint, double seed )
{
    const bool painted = ( style == "picket" );
    for ( size_t s = 0; s + 1 < pts.size(); ++s )
    {
        const double x0 = pts[s][0], z0 = pts[s][1], x1 = pts[s + 1][0], z1 = pts[s + 1][1];
        const double L = jsHypot2( x1 - x0, z1 - z0 );
        const int n = (int)std::max( 1.0, jsRound( L / 2.0 ) );
        const double yaw = std::atan2( x1 - x0, z1 - z0 );
        for ( int i = 0; i <= n; ++i )
        {
            if ( s > 0 && i == 0 ) continue;
            const double t = (double)i / n;
            const double px = x0 + ( x1 - x0 ) * t, pz = z0 + ( z1 - z0 ) * t;
            const double g = groundFn( px, pz );
            Opt o; o.grain = 1; o.tint = painted ? Tint( tint ) : TINT1();
            o.data = WOOD( seed + i * 0.1, 0.8, painted ? 0.5 : 0, 0 );
            B.box( "wood", px, g + 0.42, pz, 0.09, 1.1, 0.09, o );
        }
        for ( int i = 0; i < n; ++i )
        {
            const double ta = (double)i / n, tb = (double)( i + 1 ) / n;
            const double ax = x0 + ( x1 - x0 ) * ta, az = z0 + ( z1 - z0 ) * ta;
            const double bx = x0 + ( x1 - x0 ) * tb, bz = z0 + ( z1 - z0 ) * tb;
            const double ga = groundFn( ax, az ), gb = groundFn( bx, bz );
            const double rys[2] = { painted ? 0.25 : 0.35, painted ? 0.7 : 0.78 };
            for ( double ry : rys )
            {
                Opt o; o.tint = painted ? Tint( tint ) : TINT1();
                o.data = WOOD( seed + ry + i, 0.8, painted ? 0.45 : 0, 0 );
                B.beam( "wood", V3( ax, ga + ry, az ), V3( bx, gb + ry, bz ), 0.03, 0.08, o );
            }
            if ( painted )
            {
                const double L2 = jsHypot2( bx - ax, bz - az );
                const int np = (int)std::floor( L2 / 0.14 );
                for ( int k = 0; k < np; ++k )
                {
                    const double tt = ( k + 0.5 ) / np;
                    const double px = ax + ( bx - ax ) * tt, pz = az + ( bz - az ) * tt;
                    const double g = ga + ( gb - ga ) * tt;
                    const double h = 0.9 + ( ( k * 7 + i * 3 ) % 5 ) * 0.012;
                    Opt o; o.grain = 1; o.ry = yaw + PI / 2; o.tint = tint;
                    o.data = WOOD( seed + k * 0.37, 0.8, 0.45, 0 );
                    B.box( "wood", px, g + h / 2 - 0.05, pz, 0.075, h, 0.022, o );
                    Opt o2; o2.grain = 1; o2.ry = yaw + PI / 2; o2.rz = PI / 4; o2.tint = tint;
                    o2.data = WOOD( seed + k * 0.37, 0.8, 0.45, 0 );
                    B.box( "wood", px, g + h - 0.03, pz, 0.053, 0.053, 0.022, o2 );
                }
            }
        }
    }
}

// Water tank on a timber stand. Returns height of the stand top.
inline double waterTank( Builder& B, double x, double gy, double z, double seed = 0.5,
                         bool galvanized = true )
{
    const std::array<double, 4> wd = WOOD( seed, 0.85, 0, 0 );
    const double h = 1.7, s = 0.62;
    for ( int sx = -1; sx <= 1; sx += 2 )
        for ( int sz = -1; sz <= 1; sz += 2 )
        {
            Opt o; o.grain = 1; o.data = wd;
            B.box( "wood", x + sx * s, gy + h / 2 - 0.2, z + sz * s, 0.12, h + 0.4, 0.12, o );
        }
    for ( int sz = -1; sz <= 1; sz += 2 )
    {
        Opt o; o.data = wd;
        B.beam( "wood", V3( x - s, gy + 0.3, z + sz * s ), V3( x + s, gy + h - 0.2, z + sz * s ), 0.04, 0.12, o );
    }
    for ( int i = 0; i < 9; ++i )
    {
        Opt o; o.grain = 0; o.data = WOOD( seed + i * 0.1, 0.85, 0, 0 );
        B.box( "wood", x, gy + h + 0.02, z - 0.7 + i * 0.175, 1.5, 0.045, 0.16, o );
    }
    const double ty = gy + h + 0.045;
    if ( galvanized )
    {
        Opt o; o.segs = 20; o.capTop = false; o.swapUV = true; o.tint = C_galv; o.data = { seed, 0.55, 1, 0 };
        B.cyl( "roofMetal", x, ty, z, 0.6, 0.6, 1.25, o );
        Opt o2; o2.segs = 20; o2.swapUV = false; o2.tint = C_galv; o2.data = { seed + 0.5, 0.6, 1, 0 };
        B.cyl( "roofMetal", x, ty + 1.25, z, 0.08, 0.62, 0.22, o2 );
    }
    else
    {
        Opt o; o.segs = 20; o.capTop = false; o.tint = lin( 0x2a2e2c ); o.data = HARD( seed, 0, 0, 0.55 );
        B.cyl( "hard", x, ty, z, 0.6, 0.6, 1.25, o );
        Opt o2; o2.segs = 20; o2.tint = lin( 0x2a2e2c ); o2.data = HARD( seed, 0, 0, 0.55 );
        B.cyl( "hard", x, ty + 1.25, z, 0.1, 0.6, 0.15, o2 );
    }
    Opt o3; o3.segs = 6; o3.tint = C_galv; o3.data = HARD( seed, 0.4, 0.8, 0.4 );
    B.rod( "hard", V3( x + 0.5, ty + 0.1, z ), V3( x + 0.8, ty + 0.1, z ), 0.03, 0.03, o3 );
    B.rod( "hard", V3( x + 0.8, ty + 0.1, z ), V3( x + 0.8, gy + 0.6, z ), 0.03, 0.03, o3 );
    return ty;
}

// stack of firewood logs against something; local frame along x
inline void woodpile( Builder& B, double x, double gy, double z, double ry, Rand& rand )
{
    B.pushAt( x, gy, z, ry );
    for ( int row = 0; row < 4; ++row )
    {
        const int n = 6 - ( row > 2 ? 1 : 0 );
        for ( int i = 0; i < n; ++i )
        {
            const double r = rand.range( 0.055, 0.075 );
            const double xx = -0.5 + i * 0.16 + ( row % 2 ) * 0.08;
            const double hlen = 0.5 + rand.range( -0.05, 0.05 );  // positional before options
            Opt o; o.segs = 7; o.capTop = true; o.capBot = true; o.rx = PI / 2; o.ry = rand.range( -0.05, 0.05 );
            o.tint = { 1.05, 0.95, 0.85 }; o.data = WOOD( rand.next(), 0.35, 0, 0 );
            B.cyl( "wood", xx, r + row * 0.13, -0.25, r, r, hlen, o );
        }
    }
    B.pop();
}

// Pennant flag on a pole (the flag material orients the cloth on the GPU; the geometry is here).
inline void flagPole( Builder& B, double x, double gy, double z, double h = 5,
                      const std::array<double, 3>& flagTint = C_red, double seed = 0.5 )
{
    {
        Opt o; o.segs = 7; o.tint = C_white; o.data = WOOD( seed, 0.6, 0.6, 0 );
        B.cyl( "wood", x, gy - 0.3, z, 0.035, 0.06, h + 0.3, o );
    }
    {
        const std::vector<std::array<double, 2>> prof = { { 0, 0 }, { 0.05, 0.02 }, { 0.05, 0.06 }, { 0, 0.09 } };
        Opt o; o.segs = 8; o.tint = C_brass; o.data = HARD( seed, 0.2, 0.9, 0.35 );
        B.lathe( "hard", x, gy + h, z, prof, o );
    }
    const V3 w = B.toWorld( x, 0, z );
    const double L = 1.3, H = 0.55;
    const Part part = gridPart( 10, 3, [&]( int i, int j, double* p, double* n, double* uv )
    {
        const double a = (double)i / 10 * L;
        const double hh = H * ( 1 - 0.75 * i / 10 );
        const double yy = gy + h - 0.1 - ( (double)j / 3 - 0.5 ) * hh - H / 2;
        p[0] = a; p[1] = yy; p[2] = 0;
        n[0] = 0; n[1] = 0; n[2] = 1;
        uv[0] = a; uv[1] = (double)j / 3 * hh;
    } );
    M4 inv = B.frame.clone(); inv.invert();
    M4 m = inv.multiply( M4().makeTranslation( w.x, 0, w.z ) );
    B.add( "flag", part, m, Tint( flagTint ) );
}

// Laundry line between two local points with a few hanging cloths.
inline void laundryLine( Builder& B, const std::array<double, 3>& a, const std::array<double, 3>& b,
                         Rand& rand, const std::vector<std::array<double, 3>>& colors )
{
    const std::vector<V3> pts = sagPoints( V3( a[0], a[1], a[2] ), V3( b[0], b[1], b[2] ), 0.18, 10 );
    {
        Opt o; o.radial = 3; o.tint = C_white; o.data = { rand.next(), 0, 0, 0 };
        B.tube( "rope", pts, 0.006, o );
    }
    V3 dir( b[0] - a[0], 0, b[2] - a[2] ); dir.normalize();
    const double yaw = std::atan2( dir.x, dir.z ) - PI / 2;
    const int n = (int)rand.intRange( 3, 5 );
    for ( int i = 0; i < n; ++i )
    {
        const double t = ( (double)i + 0.7 ) / ( n + 0.6 );
        const V3& p = pts[(int)jsRound( t * 10 )];
        const double w = rand.range( 0.4, 0.75 ), h = rand.range( 0.45, 0.8 );
        const Part part = gridPart( 3, 4, [&]( int ii, int jj, double* pp, double* nn, double* uv )
        {
            const double x = ( (double)ii / 3 - 0.5 ) * w, y = -(double)jj / 4 * h;
            pp[0] = x; pp[1] = y; pp[2] = std::sin( ii * 1.9 + jj ) * 0.02;
            nn[0] = 0; nn[1] = 0; nn[2] = 1;
            uv[0] = x + w / 2; uv[1] = -y;
        } );
        const M4 m = mat4( p.x, p.y + 0.01, p.z, yaw );
        rand.next();  // cs
        const int ci = rand.pickIndex( colors.size() );
        B.add( "cloth", part, m, Tint( colors[ci] ) );
    }
}

// ---- instanced repeated props (barrels, crates, lobster traps) --------------------------
inline void buildBarrelProto( Builder& B )
{
    std::vector<std::array<double, 2>> prof;
    for ( int i = 0; i <= 6; ++i )
    {
        const double y = (double)i / 6 * 0.88;
        prof.push_back( { 0.25 + 0.035 * std::sin( PI * y / 0.88 ), y } );
    }
    {
        Opt o; o.segs = 14; o.rRef = 0.27; o.tint = TINT1(); o.data = WOOD( 0.3, 0.55, 0, 5 );
        B.lathe( "wood", 0, 0, 0, prof, o );
    }
    {
        Opt o; o.segs = 14; o.capTop = true; o.tint = { 0.95, 0.9, 0.85 }; o.data = WOOD( 0.7, 0.6, 0, 6 );
        B.cyl( "wood", 0, 0.82, 0, 0.255, 0.255, 0.01, o );
    }
    const double ys[4] = { 0.08, 0.26, 0.62, 0.8 };
    for ( double y : ys )
    {
        const double r = 0.25 + 0.035 * std::sin( PI * y / 0.88 ) + 0.004;
        Opt o; o.segs = 14; o.capTop = false; o.tint = C_iron; o.data = HARD( 0.4, 0.45, 0.45, 0.55 );
        B.cyl( "hard", 0, y - 0.025, 0, r, r, 0.05, o );
    }
}

inline void buildCrateProto( Builder& B )
{
    const double w = 0.62, d = 0.42, h = 0.4;
    auto wd = []( double s ) { return WOOD( s, 0.65, 0, 0 ); };
    for ( int sx = -1; sx <= 1; sx += 2 )
        for ( int sz = -1; sz <= 1; sz += 2 )
        {
            Opt o; o.grain = 1; o.data = wd( 0.1 + sx * 0.2 + sz * 0.3 );
            B.box( "wood", sx * ( w / 2 - 0.02 ), h / 2, sz * ( d / 2 - 0.02 ), 0.04, h, 0.04, o );
        }
    for ( int i = 0; i < 3; ++i )
    {
        const double y = 0.07 + i * 0.13;
        for ( int sz = -1; sz <= 1; sz += 2 )
        {
            Opt o; o.grain = 0; o.data = wd( 0.2 + i * 0.1 + sz * 0.05 );
            B.box( "wood", 0, y, sz * ( d / 2 - 0.005 ), w - 0.02, 0.09, 0.012, o );
        }
        for ( int sx = -1; sx <= 1; sx += 2 )
        {
            Opt o; o.grain = 2; o.data = wd( 0.5 + i * 0.1 + sx * 0.05 );
            B.box( "wood", sx * ( w / 2 - 0.005 ), y, 0, 0.012, 0.09, d - 0.02, o );
        }
    }
    {
        Opt o; o.grain = 0; o.data = wd( 0.8 );
        B.box( "wood", 0, 0.015, 0, w - 0.03, 0.02, d - 0.03, o );
    }
    for ( int i = 0; i < 3; ++i )
    {
        Opt o; o.grain = 0; o.skip = 8; o.data = wd( 0.9 + i * 0.1 );
        B.box( "wood", 0, h - 0.01, -d / 2 + 0.08 + i * 0.13, w, 0.018, 0.09, o );
    }
}

inline void buildTrapProto( Builder& B )
{
    const double L = 0.9, W = 0.5, R = 0.25;
    auto wd = []( double s ) { return WOOD( s, 0.8, 0, 0 ); };
    for ( int sz = -1; sz <= 1; sz += 2 )
    {
        Opt o; o.grain = 0; o.data = wd( 0.1 + sz * 0.1 );
        B.box( "wood", 0, 0.025, sz * ( W / 2 - 0.02 ), L, 0.05, 0.04, o );
    }
    for ( int i = 0; i < 5; ++i )
    {
        Opt o; o.grain = 0; o.data = wd( 0.3 + i * 0.05 );
        B.box( "wood", 0, 0.052, -W / 2 + 0.06 + i * 0.095, L - 0.04, 0.012, 0.06, o );
    }
    const double sxs[3] = { -L / 2 + 0.03, 0.0, L / 2 - 0.03 };
    for ( double sx : sxs )
    {
        Opt o; o.rx = -PI / 2; o.rz = PI / 2; o.arc = PI; o.radial = 3; o.tubular = 8;
        o.tint = { 0.9, 0.85, 0.8 }; o.data = wd( 0.6 + sx );
        B.torus( "wood", sx, 0.05, 0, R - 0.01, 0.014, o );
    }
    for ( int i = 0; i < 7; ++i )
    {
        const double a = ( (double)i + 0.5 ) / 7 * PI;
        const double yy = 0.05 + std::sin( a ) * ( R - 0.005 ), zz = std::cos( a ) * ( R - 0.005 );
        Opt o; o.grain = 0; o.rx = -( a - PI / 2 ); o.data = wd( 0.7 + i * 0.05 );
        B.box( "wood", 0, yy, zz, L - 0.02, 0.012, 0.045, o );
    }
    const double ends[2] = { -L / 2 + 0.03, L / 2 - 0.03 };
    for ( double sx : ends )
    {
        std::vector<V3> pts;
        for ( int i = 0; i <= 10; ++i )
        {
            const double a = (double)i / 10 * PI;
            pts.push_back( V3( sx, 0.05 + std::sin( a ) * ( R - 0.01 ), std::cos( a ) * ( R - 0.01 ) ) );
        }
        const V3 uDir( 0, 0, 1 ), up( 1, 0, 0 );
        Opt o; o.hasUDir = true; o.uDir = uDir;
        B.add( "net", slabPart( pts, 0.0, &uDir, &up ), M4(), Tint( lin( 0x4a6a58 ) ) );
    }
    {
        const std::vector<V3> pts = sagPoints( V3( -0.1, 0.05 + R, 0 ), V3( 0.1, 0.05 + R, 0 ), -0.12, 6 );
        Opt o; o.radial = 4; o.tint = C_ropeBlue; o.data = { 0.3, 0, 0, 0 };
        B.tube( "rope", pts, 0.01, o );
    }
}

// Each prototype is built once into its own Builder; every add() stamps a transformed copy
// straight into the merged static batches of the target builder (reference InstancedProps).
struct InstancedProps
{
    Builder& target;
    std::vector<std::pair<std::string, Batch>> protos[3];  // barrel, crate, trap
    int counts[3] = { 0, 0, 0 };

    explicit InstancedProps( Builder& B ) : target( B )
    {
        Builder a; buildBarrelProto( a ); protos[0] = a.batches;
        Builder b; buildCrateProto( b ); protos[1] = b.batches;
        Builder c; buildTrapProto( c ); protos[2] = c.batches;
    }
    void add( const std::string& type, double x, double y, double z, double ry,
              const std::array<double, 3>* color = nullptr, double rx = 0, double rz = 0 )
    {
        const int idx = ( type == "barrel" ) ? 0 : ( type == "crate" ) ? 1 : 2;
        const M4 m = mat4( x, y, z, ry, rx, rz );
        // reference InstancedProps.add: a per-instance seed offset so every copy looks different
        const double n = (double)counts[idx]++;
        const double seedOffset = std::fmod( n * 0.6180339887 + (double)type.size() * 0.137, 1.0 ) * 7.0;
        for ( const auto& kv : protos[idx] )
            target.batch( kv.first ).addBatch( kv.second, m, color, seedOffset );
    }
};

}  // namespace props

// ============================================================================ height field
// Bilinear sampler + pad flattening over the reference TerrainData grid (Float32 heights).
// (tw_gen_terrain.h produces the exact same grid; heightAt matches TerrainData.heightAt.)
struct HeightField
{
    std::vector<float> heights;
    static const int RES = 2048;
    static constexpr double SIZE = 2048.0;
    static constexpr double ORIGIN = -1024.0;
    static constexpr double TEXEL = 1.0;

    HeightField() {}
    explicit HeightField( std::vector<float>&& h ) : heights( std::move( h ) ) {}

    double heightAt( double x, double z ) const
    {
        const double fx = ( x - ORIGIN ) / TEXEL - 0.5, fz = ( z - ORIGIN ) / TEXEL - 0.5;
        if ( fx < 0 || fz < 0 || fx >= RES - 1 || fz >= RES - 1 ) return -90.0;
        const int i = (int)std::floor( fx ), j = (int)std::floor( fz );
        const double tx = fx - i, tz = fz - j;
        const size_t k = (size_t)j * RES + i;
        const double a = heights[k], b = heights[k + 1];
        const double c = heights[k + RES], d = heights[k + RES + 1];
        return ( a * ( 1 - tx ) + b * tx ) * ( 1 - tz ) + ( c * ( 1 - tx ) + d * tx ) * tz;
    }

    void flatten( double x, double z, double radius, double height, double falloff = 4 )
    {
        const double r = radius + falloff;
        const int i0 = (int)std::max( 0.0, std::floor( ( x - r - ORIGIN ) / TEXEL ) );
        const int i1 = (int)std::min( (double)RES - 1, std::ceil( ( x + r - ORIGIN ) / TEXEL ) );
        const int j0 = (int)std::max( 0.0, std::floor( ( z - r - ORIGIN ) / TEXEL ) );
        const int j1 = (int)std::min( (double)RES - 1, std::ceil( ( z + r - ORIGIN ) / TEXEL ) );
        for ( int j = j0; j <= j1; ++j )
            for ( int i = i0; i <= i1; ++i )
            {
                const double px = ORIGIN + ( i + 0.5 ) * TEXEL, pz = ORIGIN + ( j + 0.5 ) * TEXEL;
                const double d = jsHypot2( px - x, pz - z );
                const double t = 1.0 - smoothstep( radius, r, d );
                const size_t k = (size_t)j * RES + i;
                heights[k] = (float)lerp( heights[k], height, t );
            }
    }
};


// ============================================================================ Catmull-Rom
// three.js Curve / CatmullRomCurve3 subset used by Boardwalk.js (centripetal parameterization,
// 200-division arc-length table, numeric tangents).
struct CatmullRomCurve3
{
    std::vector<V3> points;
    bool closed = false;
    std::string curveType = "centripetal";
    double tension = 0.5;
    std::vector<double> cacheArcLengths;
    bool needsUpdate = true;

    V3 getPoint( double t ) const
    {
        const int l = (int)points.size();
        const double p = ( l - ( closed ? 0 : 1 ) ) * t;
        int i = (int)std::floor( p );
        double w = p - i;
        if ( closed ) i += ( i > 0 ) ? 0 : ( (int)std::floor( std::abs( (double)i ) / l ) + 1 ) * l;
        else if ( w == 0.0 && i == l - 1 ) { i = l - 2; w = 1.0; }
        V3 p0, p3;
        if ( closed || i > 0 ) p0 = points[( ( i - 1 ) % l + l ) % l];
        else p0 = points[0].clone().sub( points[1] ).add( points[0] );
        const V3& p1 = points[i % l];
        const V3& p2 = points[( i + 1 ) % l];
        if ( closed || i + 2 < l ) p3 = points[( i + 2 ) % l];
        else p3 = points[l - 1].clone().sub( points[l - 2] ).add( points[l - 1] );
        double px[4], py[4], pz[4];
        if ( curveType == "centripetal" || curveType == "chordal" )
        {
            const double pw = ( curveType == "chordal" ) ? 0.5 : 0.25;
            double dt0 = std::pow( p0.distanceToSquared( p1 ), pw );
            double dt1 = std::pow( p1.distanceToSquared( p2 ), pw );
            double dt2 = std::pow( p2.distanceToSquared( p3 ), pw );
            if ( dt1 < 1e-4 ) dt1 = 1.0;
            if ( dt0 < 1e-4 ) dt0 = dt1;
            if ( dt2 < 1e-4 ) dt2 = dt1;
            auto nonuniformCR = []( double* out, double x0, double x1, double x2, double x3,
                                    double d0, double d1, double d2 )
            {
                double t1 = ( x1 - x0 ) / d0 - ( x2 - x0 ) / ( d0 + d1 ) + ( x2 - x1 ) / d1;
                double t2 = ( x2 - x1 ) / d1 - ( x3 - x1 ) / ( d1 + d2 ) + ( x3 - x2 ) / d2;
                t1 *= d1; t2 *= d1;
                out[0] = x1; out[1] = t1;
                out[2] = -3 * x1 + 3 * x2 - 2 * t1 - t2;
                out[3] = 2 * x1 - 2 * x2 + t1 + t2;
            };
            nonuniformCR( px, p0.x, p1.x, p2.x, p3.x, dt0, dt1, dt2 );
            nonuniformCR( py, p0.y, p1.y, p2.y, p3.y, dt0, dt1, dt2 );
            nonuniformCR( pz, p0.z, p1.z, p2.z, p3.z, dt0, dt1, dt2 );
        }
        else
        {
            auto uniformCR = [&]( double* out, double x0, double x1, double x2, double x3 )
            {
                const double t0 = tension * ( x2 - x0 ), t1 = tension * ( x3 - x1 );
                out[0] = x1; out[1] = t0;
                out[2] = -3 * x1 + 3 * x2 - 2 * t0 - t1;
                out[3] = 2 * x1 - 2 * x2 + t0 + t1;
            };
            uniformCR( px, p0.x, p1.x, p2.x, p3.x );
            uniformCR( py, p0.y, p1.y, p2.y, p3.y );
            uniformCR( pz, p0.z, p1.z, p2.z, p3.z );
        }
        auto evalPoly = []( const double* c, double tt ) { return c[0] + tt * ( c[1] + tt * ( c[2] + tt * c[3] ) ); };
        return V3( evalPoly( px, w ), evalPoly( py, w ), evalPoly( pz, w ) );
    }
    const std::vector<double>& getLengths( int divisions = 200 )
    {
        if ( !cacheArcLengths.empty() && (int)cacheArcLengths.size() == divisions + 1 && !needsUpdate )
            return cacheArcLengths;
        needsUpdate = false;
        cacheArcLengths.clear();
        cacheArcLengths.push_back( 0.0 );
        V3 last = getPoint( 0 );
        double sum = 0.0;
        for ( int p = 1; p <= divisions; ++p )
        {
            const V3 cur = getPoint( (double)p / divisions );
            sum += cur.distanceTo( last );
            cacheArcLengths.push_back( sum );
            last = cur;
        }
        return cacheArcLengths;
    }
    double getUtoTmapping( double u, double distance = -1.0 )
    {
        const std::vector<double>& L = getLengths();
        const int n = (int)L.size();
        const double target = ( distance >= 0.0 ) ? distance : u * L[n - 1];
        int lo = 0, hi = n - 1;
        while ( lo <= hi )
        {
            const int i = (int)std::floor( lo + ( hi - lo ) / 2.0 );
            const double c = L[i] - target;
            if ( c < 0 ) lo = i + 1;
            else if ( c > 0 ) hi = i - 1;
            else { hi = i; break; }
        }
        const int i = hi;
        if ( L[i] == target ) return (double)i / ( n - 1 );
        const double before = L[i], after = L[i + 1];
        return ( i + ( target - before ) / ( after - before ) ) / ( n - 1 );
    }
    V3 getTangent( double t ) const
    {
        const double delta = 0.0001;
        const double t1 = std::max( 0.0, t - delta ), t2 = std::min( 1.0, t + delta );
        const V3 a = getPoint( t1 ), b = getPoint( t2 );
        return b.clone().sub( a ).normalize();
    }
    V3 getPointAt( double u ) { return getPoint( getUtoTmapping( u ) ); }
    V3 getTangentAt( double u ) { return getTangent( getUtoTmapping( u ) ); }
    double getLength() { const std::vector<double>& l = getLengths(); return l.back(); }
};

// ============================================================================ Buildings.js
namespace bld
{
using namespace props;

// terrain sampling helpers, reference frameFns(): local (lx, lz) -> world, and ground height
struct Frame
{
    double x, z, yaw, cy, sy;
    Frame( double ax, double az, double ayaw ) : x( ax ), z( az ), yaw( ayaw ),
        cy( std::cos( ayaw ) ), sy( std::sin( ayaw ) ) {}
    void toW( double lx, double lz, double& wx, double& wz ) const
    {
        wx = x + lx * cy + lz * sy;
        wz = z - lx * sy + lz * cy;
    }
};

// shared state passed through the building emitters
struct Ctx
{
    Builder& B;
    struct HeightField& terrain;
    Rand& rand;
    InstancedProps& inst;
    std::vector<V3>* lights;
    std::vector<V3>* checks;
};

inline double linspaceStep( double a, double b, int n, int i ) { return a + ( b - a ) * i / ( n - 1 ); }
inline std::vector<double> linspace( double a, double b, int n )
{
    std::vector<double> out;
    if ( n <= 1 ) { out.push_back( ( a + b ) / 2 ); return out; }
    for ( int i = 0; i < n; ++i ) out.push_back( a + ( b - a ) * i / ( n - 1 ) );
    return out;
}

// pentagonal gable end in the local XY plane (base along x), extruded by t along z
inline Part gableEndPart( double base, double hSide, double hApex, double t )
{
    std::vector<V3> pts = {
        V3( -base / 2, 0, t / 2 ), V3( base / 2, 0, t / 2 ), V3( base / 2, hSide, t / 2 ),
        V3( 0, hApex, t / 2 ), V3( -base / 2, hSide, t / 2 )
    };
    const V3 uDir( 1, 0, 0 ), up( 0, 0, 1 );
    return slabPart( pts, t, &uDir, &up );
}

struct WindowStyle
{
    std::array<double, 3> trim, accent, curtain;
    double paint = 0.7, trimPaint = 0.86, weather = 0.6;
    std::string shutters = "louver";
    bool doorGlass = false;
    double litChance = 0.6;
    bool closed = false;
    int closedPattern = 3;
    std::array<double, 3> stepTint;
    bool hasStepTint = false;
    double stepPaint = 0;
};

inline bool windowUnit( Builder& B, Rand& rand, double cx, double sillY, double ww, double wh,
                        const WindowStyle& st, double* litX = nullptr, double* litY = nullptr )
{
    const double tw = 0.085, tp = 0.035;
    const std::array<double, 3> trim = st.trim;
    auto td = [&]() { return std::array<double, 4>{ rand.next(), st.trimPaint, 0, st.weather }; };
    { Opt o; o.grain = 1; o.skip = 44; o.tint = trim; o.data = td();
      B.box( "wood", cx - ww / 2 - tw / 2, sillY + wh / 2, tp / 2, tw, wh + 0.02, tp, o ); }
    { Opt o; o.grain = 1; o.skip = 44; o.tint = trim; o.data = td();
      B.box( "wood", cx + ww / 2 + tw / 2, sillY + wh / 2, tp / 2, tw, wh + 0.02, tp, o ); }
    { Opt o; o.grain = 0; o.skip = 32; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY + wh + 0.06, tp / 2 + 0.004, ww + 2 * tw + 0.05, 0.12, tp + 0.008, o ); }
    { Opt o; o.grain = 0; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY + wh + 0.13, 0.04, ww + 2 * tw + 0.1, 0.025, 0.075, o ); }
    { Opt o; o.grain = 0; o.rx = 0.1; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY - 0.025, 0.045, ww + 2 * tw + 0.08, 0.045, 0.09, o ); }

    if ( st.closed )
    {
        for ( int si = -1; si <= 1; si += 2 )
        {
            Opt o; o.grain = 0; o.tint = st.accent;
            o.data = { rand.next(), st.paint, (double)st.closedPattern, st.weather };
            B.box( "wood", cx + si * ww / 4, sillY + wh / 2, 0.018, ww / 2 - 0.006, wh, 0.03, o );
        }
        return false;
    }
    { Opt o; o.grain = 0; o.skip = 35; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY + 0.03, 0.012, ww, 0.06, 0.024, o ); }
    { Opt o; o.grain = 0; o.skip = 35; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY + wh - 0.03, 0.012, ww, 0.06, 0.024, o ); }
    { Opt o; o.grain = 0; o.skip = 35; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY + wh / 2, 0.016, ww, 0.045, 0.03, o ); }
    { Opt o; o.grain = 1; o.skip = 44; o.tint = trim; o.data = td();
      B.box( "wood", cx - ww / 2 + 0.025, sillY + wh / 2, 0.012, 0.05, wh, 0.024, o ); }
    { Opt o; o.grain = 1; o.skip = 44; o.tint = trim; o.data = td();
      B.box( "wood", cx + ww / 2 - 0.025, sillY + wh / 2, 0.012, 0.05, wh, 0.024, o ); }
    { Opt o; o.grain = 1; o.skip = 44; o.tint = trim; o.data = td();
      B.box( "wood", cx, sillY + wh / 2, 0.01, 0.022, wh - 0.1, 0.018, o ); }
    const int lit = rand.chance( st.litChance ) ? 1 : 0;
    { Opt o; o.tint = st.curtain; o.data = { rand.next(), 0, (double)lit, 0 };
      B.part( "glass", quad01Part( ww - 0.05, wh - 0.05 ), cx, sillY + wh / 2, 0.004, o ); }

    if ( st.shutters == "louver" || st.shutters == "board" )
    {
        const double sw = ww / 2 + 0.03, sh = wh + 0.05;
        const int pat = ( st.shutters == "louver" ) ? 4 : 3;
        for ( int si = -1; si <= 1; si += 2 )
        {
            const double s = si;
            const double hx = cx + s * ( ww / 2 + tw );
            const double openv = rand.range( 0.02, 0.45 );
            B.pushAt( hx, 0, 0.03, -s * openv );
            { Opt o; o.grain = 0; o.tint = st.accent; o.data = { rand.next(), st.paint, (double)pat, st.weather };
              B.box( "wood", s * ( sw / 2 + 0.01 ), sillY + wh / 2, 0.016, sw, sh, 0.028, o ); }
            if ( pat == 4 )
            {
                const double yys[2] = { sillY + wh / 2 - sh / 2 + 0.035, sillY + wh / 2 + sh / 2 - 0.035 };
                for ( double yy : yys )
                {
                    Opt o; o.grain = 0; o.skip = 32; o.tint = st.accent;
                    o.data = { rand.next(), st.paint, 0, st.weather };
                    B.box( "wood", s * ( sw / 2 + 0.01 ), yy, 0.033, sw, 0.06, 0.012, o );
                }
                const double xxs[2] = { 0.03, sw - 0.03 };
                for ( double xx : xxs )
                {
                    Opt o; o.grain = 1; o.skip = 44; o.tint = st.accent;
                    o.data = { rand.next(), st.paint, 0, st.weather };
                    B.box( "wood", s * ( xx + 0.01 ), sillY + wh / 2, 0.033, 0.055, sh - 0.12, 0.012, o );
                }
            }
            B.pop();
        }
    }
    else if ( st.shutters == "bahama" )
    {
        const double bw = ww + 2 * tw + 0.08, bh = wh + 0.12;
        const double hy = sillY + wh + 0.14;
        const double ang = rand.range( 0.45, 0.75 );
        B.pushAt( cx, hy, 0.05, 0, -ang );
        { Opt o; o.grain = 0; o.tint = st.accent; o.data = { rand.next(), st.paint, 4, st.weather };
          B.box( "wood", 0, -bh / 2, 0.015, bw, bh, 0.03, o ); }
        { Opt o; o.grain = 0; o.tint = st.accent; o.data = { rand.next(), st.paint, 0, st.weather };
          B.box( "wood", 0, -bh + 0.03, 0.035, bw, 0.06, 0.015, o ); }
        B.pop();
        const double tipY = hy - std::cos( ang ) * bh, tipZ = 0.05 + std::sin( ang ) * bh;
        for ( int si = -1; si <= 1; si += 2 )
        {
            const double s = si;
            Opt o; o.segs = 4; o.data = WOOD( rand.next(), 0.8 );
            B.rod( "wood", V3( cx + s * ( bw / 2 - 0.08 ), sillY - 0.02, 0.07 ),
                   V3( cx + s * ( bw / 2 - 0.08 ), tipY + 0.02, tipZ - 0.02 ), 0.012, 0.012, o );
        }
    }
    if ( lit )
    {
        if ( litX ) *litX = cx;
        if ( litY ) *litY = sillY + wh / 2;
    }
    return lit != 0;
}

inline void doorUnit( Builder& B, Rand& rand, double cx, double floorY, const WindowStyle& st )
{
    const double dw = 0.92, dh = 2.08, tw = 0.09;
    const std::array<double, 3> trim = st.trim;
    auto td = [&]() { return std::array<double, 4>{ rand.next(), st.trimPaint, 0, st.weather }; };
    { Opt o; o.grain = 1; o.tint = st.accent; o.data = { rand.next(), st.paint, 3, st.weather };
      B.box( "wood", cx, floorY + dh / 2, 0.012, dw, dh, 0.045, o ); }
    { Opt o; o.grain = 1; o.tint = trim; o.data = td();
      B.box( "wood", cx - dw / 2 - tw / 2, floorY + dh / 2 + 0.02, 0.02, tw, dh + 0.04, 0.04, o ); }
    { Opt o; o.grain = 1; o.tint = trim; o.data = td();
      B.box( "wood", cx + dw / 2 + tw / 2, floorY + dh / 2 + 0.02, 0.02, tw, dh + 0.04, 0.04, o ); }
    { Opt o; o.grain = 0; o.tint = trim; o.data = td();
      B.box( "wood", cx, floorY + dh + 0.1, 0.024, dw + 2 * tw + 0.06, 0.14, 0.048, o ); }
    { Opt o; o.grain = 0; o.tint = trim; o.data = td();
      B.box( "wood", cx, floorY + dh + 0.18, 0.045, dw + 2 * tw + 0.12, 0.025, 0.09, o ); }
    { Opt o; o.grain = 0; o.data = WOOD( rand.next(), 0.7 );
      B.box( "wood", cx, floorY + 0.015, 0.05, dw + 0.12, 0.03, 0.1, o ); }
    if ( st.doorGlass )
    {
        { Opt o; o.grain = 0; o.tint = trim; o.data = td();
          B.box( "wood", cx, floorY + 1.55, 0.04, 0.56, 0.5, 0.012, o ); }
        { Opt o; o.tint = st.curtain; o.data = { rand.next(), 0, rand.chance( 0.5 ) ? 1.0 : 0.0, 0 };
          B.part( "glass", quad01Part( 0.46, 0.4 ), cx, floorY + 1.55, 0.047, o ); }
        { Opt o; o.grain = 1; o.tint = trim; o.data = td();
          B.box( "wood", cx, floorY + 1.55, 0.049, 0.02, 0.4, 0.006, o ); }
    }
    const std::vector<std::array<double, 2>> prof = {
        { 0, 0 }, { 0.012, 0 }, { 0.012, 0.03 }, { 0.028, 0.045 }, { 0.0, 0.065 }
    };
    Opt o; o.segs = 8; o.rx = PI / 2; o.tint = C_brass; o.data = HARD( rand.next(), 0.1, 0.9, 0.35 );
    B.lathe( "hard", cx + dw / 2 - 0.1, floorY + 0.98, 0.035, prof, o );
}

// Straight stair out along +z from (cx, topY, zs) down to the terrain.
struct StairResult { double g = 0, run = 0; int n = 1; };
inline StairResult stairRun( Ctx& ctx, const Frame& fr, double cx, double zs, double topY,
                             double width, const WindowStyle& st )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    const double tread = 0.28, maxRise = 0.2;
    auto gAt = [&]( double lx, double lz ) { double wx, wz; fr.toW( lx, lz, wx, wz ); return ctx.terrain.heightAt( wx, wz ); };
    double g = gAt( cx, zs + 0.8 );
    int n = (int)std::max( 1.0, std::ceil( ( topY - g ) / maxRise ) );
    g = gAt( cx, zs + n * tread );
    n = (int)std::max( 1.0, std::ceil( ( topY - g ) / maxRise ) );
    g = std::min( g, gAt( cx, zs + n * tread ) );
    const double rh = ( topY - g ) / n;
    for ( int k = 1; k < n; ++k )
    {
        const double top = topY - k * rh;
        const double zc = zs + ( k - 0.5 ) * tread;
        Opt o; o.grain = 0; o.tint = st.hasStepTint ? Tint( st.stepTint ) : TINT1();
        o.data = WOOD( rand.next(), 0.75, st.stepPaint, 0 );
        B.box( "wood", cx, top - 0.02, zc, width, 0.04, tread + 0.02, o );
    }
    const double run = n * tread;
    for ( int si = -1; si <= 1; si += 2 )
    {
        const double sx = cx + si * ( width / 2 + 0.025 );
        { Opt o; o.tint = st.trim; o.data = WOOD( rand.next(), 0.75, st.trimPaint * 0.8, 0 );
          B.beam( "wood", V3( sx, topY - 0.1, zs - 0.02 ), V3( sx, g - 0.02, zs + run + 0.05 ), 0.05, 0.24, o ); }
        if ( n >= 5 )
        {
            { Opt o; o.grain = 1; o.tint = st.trim; o.data = WOOD( rand.next(), 0.75, st.trimPaint, 0 );
              B.box( "wood", sx, g + 0.5, zs + run - 0.1, 0.07, 1.0 + 0.3, 0.07, o ); }
            { Opt o; o.tint = st.trim; o.data = WOOD( rand.next(), 0.75, st.trimPaint, 0 );
              B.beam( "wood", V3( sx, topY + 0.9, zs + 0.05 ), V3( sx, g + 0.95, zs + run - 0.1 ), 0.06, 0.05, o ); }
        }
    }
    return { g, run, n };
}

struct PorchSpec
{
    double depth = 0, width = 0, offset = 0, stairX = 0;
    bool hasWidth = false, hasStairX = false;
    std::string rail = "balusters";
};
struct AnnexSpec
{
    double w = 0, d = 2.2, x = 0;
    bool hasW = false, hasWall = false;
    std::array<double, 3> wall;
};
struct HouseSpec
{
    std::string name;
    double x = 0, z = 0, yaw = 0, w = 0, d = 0;
    int stories = 1;
    bool hasStoryH = false; double storyH = 0;
    std::string roof = "gable", roofMat = "metal";
    bool hasRoofColor = false; std::array<double, 3> roofColor;
    bool galv = false, hasRust = false; double rust = 0;
    std::array<double, 3> wall, trim, accent;
    int siding = 1;
    bool hasPorch = false; PorchSpec porch;
    double paint = 0.7; bool hasPaint = false;
    bool stovepipe = false;
    int buoys = 0; bool hasBuoys = false;
    bool hasPorchPaint = false; std::array<double, 3> porchPaint;
    std::string shutters = "louver"; bool hasShutters = false;
    double thatchAge = 0.4; bool hasThatchAge = false;
    bool hasAnnex = false; AnnexSpec annex;
    double weather = 0.6; bool hasWeather = false;
    std::string foundation = "posts";
    double stoneStyle = 1; bool hasStoneStyle = false;
    bool hasFloorY = false; double floorY = 0;
    bool doorGlass = false;
    double clearance = 0.55;
    int chimney = 0; bool hasChimney = false;
    bool antenna = false;
    bool gutter = false;
    int woodpile = 0;
    int tank = 0;           // +1 / -1: water tank on that side (world space)
    double doorX = 0; bool hasDoorX = false;
    double litChance = 0.6; bool hasLitChance = false;
    bool hasCurtain = false; std::array<double, 3> curtain;
    bool rimRaw = false;
    bool fewWindows = false;
    double closedChance = 0.12; bool hasClosedChance = false;
    bool porchBench = true, hasPorchBench = false;
    bool hasRailNet = false; std::array<double, 3> railNet;
    bool noVent = false;
    bool lantern = true, hasLantern = false;
    bool hasPlaster = false; std::array<double, 3> plaster;
};
struct Footprint { double x = 0, z = 0, r = 0; };

inline void benchLow( Builder& B, Rand& rand, double x, double y, double z, const WindowStyle& st );

// ------------------------------------------------------------------ buildHouse
// reference Buildings.buildHouse: one cottage / two-storey house / stilt hut, local +z = front.
inline Footprint buildHouse( Ctx& ctx, const HouseSpec& s )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    struct HeightField& terrain = ctx.terrain;
    const double x = s.x, z = s.z, yaw = s.yaw, w = s.w, d = s.d;
    const Frame fr( x, z, yaw );
    auto toW = [&]( double lx, double lz, double& wx, double& wz ) { fr.toW( lx, lz, wx, wz ); };
    auto gAt = [&]( double lx, double lz ) { double wx, wz; fr.toW( lx, lz, wx, wz ); return terrain.heightAt( wx, wz ); };
    auto worldPt = [&]( double lx, double ly, double lz ) { double wx, wz; fr.toW( lx, lz, wx, wz ); return V3( wx, ly, wz ); };

    const int stories = s.stories;
    const double storyH = s.hasStoryH ? s.storyH : ( stories > 1 ? 2.75 : 2.95 );
    const double H = stories * storyH;
    const double t = 0.14;
    const bool hasPorch = s.hasPorch;
    const double pd = hasPorch ? s.porch.depth : 0;
    const double pw = hasPorch ? std::min( w, s.porch.hasWidth ? s.porch.width : w ) : 0;
    const double pcx = hasPorch ? s.porch.offset : 0;
    const double annexD = s.hasAnnex ? s.annex.d : 0;

    double gMin = 1e30, gMax = -1e30;
    for ( int i = 0; i <= 4; ++i )
        for ( int j = 0; j <= 6; ++j )
        {
            const double g = gAt( ( (double)i / 4 - 0.5 ) * w, -d / 2 - annexD + (double)j / 6 * ( d + pd + annexD ) );
            gMin = std::min( gMin, g ); gMax = std::max( gMax, g );
        }
    const double floorY = s.hasFloorY ? s.floorY : ( gMax + s.clearance );
    const double yE = floorY + H;

    WindowStyle st;
    st.trim = s.trim; st.accent = s.accent; st.curtain = s.hasCurtain ? s.curtain : lin( 0xd8c8a8 );
    st.paint = s.hasPaint ? s.paint : 0.7;
    st.trimPaint = std::min( 1.0, st.paint + 0.16 );
    st.weather = s.hasWeather ? s.weather : 0.6;
    st.shutters = s.shutters;
    st.doorGlass = s.doorGlass;
    st.litChance = s.litChance;
    st.stepTint = s.porchPaint;
    st.hasStepTint = s.hasPorchPaint;
    st.stepPaint = s.hasPorchPaint ? 0.5 : 0;
    auto wallData = [&]() { return std::array<double, 4>{ rand.next(), st.paint, (double)s.siding, st.weather }; };
    auto trimData = [&]() { return std::array<double, 4>{ rand.next(), st.trimPaint, 0, st.weather }; };
    const int gableSiding = ( s.siding == 1 ) ? 2 : 1;

    B.pushAt( x, 0, z, yaw );

    // ------------------------------------------------------------------ foundation
    const double rimH = 0.24;
    const std::string fnd = s.foundation;
    if ( fnd == "stone" )
    {
        const double bot = gMin - 0.35, top = floorY - rimH + 0.03;
        const double hh = top - bot, sT = 0.32;
        const std::array<double, 3> tint = s.hasPlaster ? s.plaster : lin( 0xe6dfcf );
        auto sd = [&]() { return std::array<double, 4>{ rand.next(), s.stoneStyle, 0, 0 }; };
        { Opt o; o.grain = 0; o.tint = tint; o.data = sd();
          B.box( "stone", 0, bot + hh / 2, d / 2 - sT / 2 + 0.03, w + 0.06, hh, sT, o ); }
        { Opt o; o.grain = 0; o.tint = tint; o.data = sd();
          B.box( "stone", 0, bot + hh / 2, -d / 2 + sT / 2 - 0.03, w + 0.06, hh, sT, o ); }
        { Opt o; o.grain = 2; o.tint = tint; o.data = sd();
          B.box( "stone", w / 2 - sT / 2 + 0.03, bot + hh / 2, 0, sT, hh, d - 2 * sT + 0.06, o ); }
        { Opt o; o.grain = 2; o.tint = tint; o.data = sd();
          B.box( "stone", -w / 2 + sT / 2 - 0.03, bot + hh / 2, 0, sT, hh, d - 2 * sT + 0.06, o ); }
    }
    else
    {
        const bool stilts = ( fnd == "stilts" );
        const int nx = (int)std::max( 2.0, std::ceil( w / 2.1 ) + 1.0 );
        const int nz = (int)std::max( 2.0, std::ceil( d / 2.1 ) + 1.0 );
        const std::vector<double> xs = linspace( -w / 2 + 0.14, w / 2 - 0.14, nx );
        const std::vector<double> zs = linspace( -d / 2 + 0.14, d / 2 - 0.14, nz );
        struct P { double lx, lz; bool edge; };
        std::vector<P> pts;
        for ( int i = 0; i < nx; ++i ) for ( int j = 0; j < nz; ++j )
        {
            const bool edge = ( i == 0 || j == 0 || i == nx - 1 || j == nz - 1 );
            if ( !edge && !stilts && ( ( i + j ) % 2 ) ) continue;
            pts.push_back( { xs[i], zs[j], edge } );
        }
        for ( const P& p : pts )
        {
            const double g = gAt( p.lx, p.lz );
            const double top = floorY - rimH + 0.02;
            if ( stilts )
            {
                const double bottom = g - 0.9;
                Opt o; o.segs = 8; o.rx = rand.range( -0.015, 0.015 ); o.rz = rand.range( -0.015, 0.015 );
                const double wseed = rand.next(); const double wweather = rand.range( 0.75, 1 );
                o.tint = { 0.95, 0.92, 0.9 }; o.data = WOOD( wseed, wweather );
                B.cyl( "wood", p.lx, bottom, p.lz, 0.1, 0.12, top - bottom, o );
            }
            else if ( p.edge || s.clearance > 0.3 )
            {
                const double bottom = g - 0.3;
                { Opt o; o.grain = 1; o.data = WOOD( rand.next(), 0.85 );
                  B.box( "wood", p.lx, ( bottom + top ) / 2, p.lz, 0.16, top - bottom, 0.16, o ); }
                { Opt o; o.grain = 0; o.tint = lin( 0xcfc8b8 ); o.data = { rand.next(), 0, 0, 0 };
                  B.box( "stone", p.lx, g - 0.06, p.lz, 0.34, 0.26, 0.34, o ); }
            }
        }
        if ( stilts )
        {
            const double tall = floorY - gMin;
            if ( tall > 1.2 )
            {
                const double yT = floorY - rimH - 0.15;
                const double edges[4][4] = {
                    { xs[0], zs[0], xs[nx - 1], zs[0] }, { xs[0], zs[nz - 1], xs[nx - 1], zs[nz - 1] },
                    { xs[0], zs[0], xs[0], zs[nz - 1] }, { xs[nx - 1], zs[0], xs[nx - 1], zs[nz - 1] } };
                for ( const auto& e : edges )
                {
                    const double ax = e[0], az = e[1], bx = e[2], bz = e[3];
                    const double ga = gAt( ax, az ), gb = gAt( bx, bz );
                    const double yB = std::max( ga, gb ) + 0.35;
                    if ( yT - yB < 0.8 ) continue;
                    const double nxv = ( az == bz ) ? 0.0 : ( ( ax < 0 ) ? -1.0 : 1.0 );
                    const double nzv = ( az == bz ) ? ( ( az < 0 ) ? -1.0 : 1.0 ) : 0.0;
                    const double o = 0.13;
                    { Opt oo; oo.data = WOOD( rand.next(), 0.9 );
                      B.beam( "wood", V3( ax + nxv * o, yT, az + nzv * o ), V3( bx + nxv * o, yB, bz + nzv * o ), 0.045, 0.16, oo ); }
                    { Opt oo; oo.data = WOOD( rand.next(), 0.9 );
                      B.beam( "wood", V3( ax + nxv * o * 1.4, yB, az + nzv * o * 1.4 ), V3( bx + nxv * o * 1.4, yT, bz + nzv * o * 1.4 ), 0.045, 0.16, oo ); }
                }
            }
        }
    }

    // rim band + floor edge
    const double rimY = floorY - rimH / 2;
    const Tint rimTint = s.rimRaw ? TINT1() : Tint( st.trim );
    auto rimData = [&]() { return std::array<double, 4>{ rand.next(), s.rimRaw ? 0.0 : st.trimPaint, 0, st.weather }; };
    { Opt o; o.grain = 0; o.tint = rimTint; o.data = rimData(); B.box( "wood", 0, rimY, d / 2 + 0.01, w + 0.08, rimH, 0.06, o ); }
    { Opt o; o.grain = 0; o.tint = rimTint; o.data = rimData(); B.box( "wood", 0, rimY, -d / 2 - 0.01, w + 0.08, rimH, 0.06, o ); }
    { Opt o; o.grain = 2; o.tint = rimTint; o.data = rimData(); B.box( "wood", w / 2 + 0.01, rimY, 0, 0.06, rimH, d + 0.02, o ); }
    { Opt o; o.grain = 2; o.tint = rimTint; o.data = rimData(); B.box( "wood", -w / 2 - 0.01, rimY, 0, 0.06, rimH, d + 0.02, o ); }

    // ------------------------------------------------------------------ walls & trim
    const double wy = floorY + H / 2;
    { Opt o; o.grain = 0; o.tint = s.wall; o.data = wallData(); B.box( "wood", 0, wy, d / 2 - t / 2, w, H, t, o ); }
    { Opt o; o.grain = 0; o.tint = s.wall; o.data = wallData(); B.box( "wood", 0, wy, -d / 2 + t / 2, w, H, t, o ); }
    { Opt o; o.grain = 2; o.tint = s.wall; o.data = wallData(); B.box( "wood", w / 2 - t / 2, wy, 0, t, H, d - 2 * t, o ); }
    { Opt o; o.grain = 2; o.tint = s.wall; o.data = wallData(); B.box( "wood", -w / 2 + t / 2, wy, 0, t, H, d - 2 * t, o ); }
    for ( int sx = -1; sx <= 1; sx += 2 ) for ( int sz = -1; sz <= 1; sz += 2 )
    {
        Opt o; o.grain = 1; o.tint = st.trim; o.data = trimData();
        B.box( "wood", sx * ( w / 2 - 0.05 ), wy, sz * ( d / 2 - 0.05 ), 0.135, H + 0.01, 0.135, o );
    }
    auto band = [&]( double y, double h, double proud )
    {
        { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData(); B.box( "wood", 0, y, d / 2 + proud / 2, w + 0.02, h, proud, o ); }
        { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData(); B.box( "wood", 0, y, -d / 2 - proud / 2, w + 0.02, h, proud, o ); }
        { Opt o; o.grain = 2; o.tint = st.trim; o.data = trimData(); B.box( "wood", w / 2 + proud / 2, y, 0, proud, h, d + 0.02, o ); }
        { Opt o; o.grain = 2; o.tint = st.trim; o.data = trimData(); B.box( "wood", -w / 2 - proud / 2, y, 0, proud, h, d + 0.02, o ); }
    };
    band( yE - 0.1, 0.2, 0.025 );
    if ( stories > 1 ) band( floorY + storyH, 0.16, 0.03 );

    // ------------------------------------------------------------------ roof
    const std::string roofType = s.roof;
    const bool isThatch = ( s.roofMat == "thatch" );
    const double a = isThatch ? 0.68 : 0.44;
    const double ta = std::tan( a );
    const double r0 = 0.12;
    const double T = isThatch ? 0.28 : 0.06;
    const double ovE = isThatch ? 0.6 : 0.45;
    const double ovR = isThatch ? 0.45 : 0.32;
    const std::string roofKey = isThatch ? "thatch" : "roofMetal";
    const Tint roofTint = isThatch ? TINT1() : Tint( s.hasRoofColor ? s.roofColor : lin( 0xa5452f ) );
    auto roofData = [&]() { return isThatch ? std::array<double, 4>{ rand.next(), s.thatchAge, 0, 0 }
                                            : std::array<double, 4>{ rand.next(), s.rust, s.galv ? 1.0 : 0.0, 0 }; };
    auto roofSlab = [&]( const std::vector<V3>& pts, V3 uDir )
    {
        uDir.normalize();
        Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
        o.tint = roofTint; o.data = roofData();
        B.slab( roofKey, pts, T, o );
    };
    const double Tv = T / std::cos( a );
    double roofTop = yE;
    struct Ridge { double y, ta, yF, zf, xe; bool hasZf, hasXe; std::string axis; } ridge;
    bool hasRidge = false;

    auto fascia = [&]( double ax, double ay, double az, double bx, double by, double bz )
    {
        if ( isThatch ) return;
        Opt o; o.tint = st.trim; o.data = trimData();
        B.beam( "wood", V3( ax, ay - 0.1, az ), V3( bx, by - 0.1, bz ), 0.032, 0.2, o );
    };
    auto rafterTails = [&]( double zWall, double zEdge, double sign, double yWallTop, double yEdgeTop,
                            double x0, double x1 )
    {
        const int n = (int)std::floor( ( x1 - x0 ) / 0.6 );
        for ( int i = 0; i <= n; ++i )
        {
            const double px = x0 + ( x1 - x0 ) * i / (double)std::max( 1, n );
            Opt o; o.data = WOOD( rand.next(), 0.7 );
            B.beam( "wood", V3( px, yWallTop - Tv - 0.055, zWall - sign * 0.08 ),
                   V3( px, yEdgeTop - Tv - 0.055, zEdge - sign * 0.05 ), 0.05, 0.1, o );
        }
    };
    auto gableEnd = [&]( double cx, double cz, double ry, double base ) -> double
    {
        const double hSide = r0 - 0.03;
        const double hApex = r0 + ( base / 2 ) * ta - 0.03;
        Opt o; o.ry = ry; o.tint = s.wall; o.data = { rand.next(), st.paint, (double)gableSiding, st.weather };
        B.part( "wood", gableEndPart( base, hSide, hApex, t ), cx, yE, cz, o );
        return hApex;
    };
    auto gableVent = [&]( double cz, double dir, double yBase, double ry )
    {
        B.pushAt( 0, 0, cz, ry );
        const double vy = yBase + 0.45;
        { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData(); B.box( "wood", 0, vy, 0.02, 0.5, 0.5, 0.04, o ); }
        { Opt o; o.grain = 0; o.tint = st.accent; o.data = { rand.next(), st.paint, 4, st.weather };
          B.box( "wood", 0, vy, 0.03, 0.38, 0.38, 0.03, o ); }
        B.pop();
    };
    auto ridgeCap = [&]( const V3& p0, const V3& p1, const V3& across )
    {
        if ( isThatch )
        {
            Opt o; o.segs = 8; o.tint = { 0.9, 0.88, 0.85 }; o.data = { rand.next(), s.thatchAge + 0.2, 0, 0 };
            B.rod( "thatch", V3( p0.x, p0.y - 0.06, p0.z ), V3( p1.x, p1.y - 0.06, p1.z ), 0.2, 0.2, o );
            return;
        }
        const double wc = 0.2, drop = wc * std::tan( a * 0.85 );
        for ( int sgi = -1; sgi <= 1; sgi += 2 )
        {
            const double sg = sgi;
            const V3 o = across.clone().multiplyScalar( sg * wc );
            std::vector<V3> pts = {
                V3( p0.x, p0.y + 0.02, p0.z ), V3( p1.x, p1.y + 0.02, p1.z ),
                V3( p1.x + o.x, p1.y + 0.02 - drop, p1.z + o.z ),
                V3( p0.x + o.x, p0.y + 0.02 - drop, p0.z + o.z ) };
            V3 uDir = o.clone().normalize().negate(); uDir.setY( 0.3 );
            Opt oo; oo.hasUDir = true; oo.uDir = uDir; oo.hasUp = true; oo.up = V3( 0, 1, 0 );
            oo.tint = roofTint; oo.data = { rand.next(), s.rust + 0.2, s.galv ? 1.0 : 0.0, 0 };
            B.slab( "roofMetal", pts, 0.01, oo );
        }
    };
    const bool hasPorchEave = hasPorch && stories == 1 && roofType != "gableFront";

    if ( roofType == "gable" )
    {
        const double X = w / 2 + ovR;
        const double yR = yE + r0 + ( d / 2 ) * ta;
        const double zf = d / 2 + ovE, yF = yE + r0 - ovE * ta;
        roofSlab( { V3( -X, yF, zf ), V3( X, yF, zf ), V3( X, yR, 0 ), V3( -X, yR, 0 ) }, V3( 0, yR - yF, -zf ) );
        roofSlab( { V3( X, yF, -zf ), V3( -X, yF, -zf ), V3( -X, yR, 0 ), V3( X, yR, 0 ) }, V3( 0, yR - yF, zf ) );
        ridgeCap( V3( -X, yR, 0 ), V3( X, yR, 0 ), V3( 0, 0, 1 ) );
        for ( int sx = -1; sx <= 1; sx += 2 )
        {
            gableEnd( sx * ( w / 2 - t / 2 ), 0, PI / 2, d );
            fascia( sx * ( X - 0.016 ), yF, zf, sx * ( X - 0.016 ), yR, 0 );
            fascia( sx * ( X - 0.016 ), yF, -zf, sx * ( X - 0.016 ), yR, 0 );
        }
        fascia( -X, yF, zf - 0.016, X, yF, zf - 0.016 );
        fascia( -X, yF, -zf + 0.016, X, yF, -zf + 0.016 );
        if ( !isThatch )
        {
            rafterTails( d / 2, zf, 1, yE + r0, yF, -w / 2 + 0.1, w / 2 - 0.1 );
            rafterTails( -d / 2, -zf, -1, yE + r0, yF, -w / 2 + 0.1, w / 2 - 0.1 );
        }
        roofTop = yR + 0.2;
        ridge = { yR, ta, yF, zf, 0, true, false, "x" };
        hasRidge = true;
    }
    else if ( roofType == "gableFront" )
    {
        const double Z = d / 2 + ovR;
        const double yR = yE + r0 + ( w / 2 ) * ta;
        const double xe = w / 2 + ovE, yF = yE + r0 - ovE * ta;
        roofSlab( { V3( xe, yF, Z ), V3( xe, yF, -Z ), V3( 0, yR, -Z ), V3( 0, yR, Z ) }, V3( -xe, yR - yF, 0 ) );
        roofSlab( { V3( -xe, yF, -Z ), V3( -xe, yF, Z ), V3( 0, yR, Z ), V3( 0, yR, -Z ) }, V3( xe, yR - yF, 0 ) );
        ridgeCap( V3( 0, yR, -Z ), V3( 0, yR, Z ), V3( 1, 0, 0 ) );
        for ( int szi = -1; szi <= 1; szi += 2 )
        {
            const double sz = szi;
            const double hA = gableEnd( 0, sz * ( d / 2 - t / 2 ), sz > 0 ? 0 : PI, w );
            if ( hA > 1.0 && !s.noVent ) gableVent( sz * ( d / 2 ), sz, yE, sz > 0 ? 0 : PI );
            fascia( xe, yF, sz * ( Z - 0.016 ), 0, yR, sz * ( Z - 0.016 ) );
            fascia( -xe, yF, sz * ( Z - 0.016 ), 0, yR, sz * ( Z - 0.016 ) );
        }
        fascia( xe - 0.016, yF, -Z, xe - 0.016, yF, Z );
        fascia( -xe + 0.016, yF, -Z, -xe + 0.016, yF, Z );
        // (the reference's gableFront branch has no rafter tails -- only gable and hip do)
        roofTop = yR + 0.2;
        ridge = { yR, ta, yF, 0, xe, false, true, "z" };
        hasRidge = true;
    }
    else
    {
        const double ov = ovE;
        const double yR = yE + r0 + ( d / 2 ) * ta;
        const double ye = yE + r0 - ov * ta;
        const double XE = w / 2 + ov, ZE = d / 2 + ov, XR = std::max( 0.0, ( w - d ) / 2 );
        if ( XR > 0.02 )
        {
            roofSlab( { V3( -XE, ye, ZE ), V3( XE, ye, ZE ), V3( XR, yR, 0 ), V3( -XR, yR, 0 ) }, V3( 0, yR - ye, -ZE ) );
            roofSlab( { V3( XE, ye, -ZE ), V3( -XE, ye, -ZE ), V3( -XR, yR, 0 ), V3( XR, yR, 0 ) }, V3( 0, yR - ye, ZE ) );
            ridgeCap( V3( -XR, yR, 0 ), V3( XR, yR, 0 ), V3( 0, 0, 1 ) );
        }
        else
        {
            roofSlab( { V3( -XE, ye, ZE ), V3( XE, ye, ZE ), V3( 0, yR, 0 ) }, V3( 0, yR - ye, -ZE ) );
            roofSlab( { V3( XE, ye, -ZE ), V3( -XE, ye, -ZE ), V3( 0, yR, 0 ) }, V3( 0, yR - ye, ZE ) );
        }
        roofSlab( { V3( XE, ye, ZE ), V3( XE, ye, -ZE ), V3( XR, yR, 0 ) }, V3( -XE + XR, yR - ye, 0 ) );
        roofSlab( { V3( -XE, ye, -ZE ), V3( -XE, ye, ZE ), V3( -XR, yR, 0 ) }, V3( XE - XR, yR - ye, 0 ) );
        for ( int sxi = -1; sxi <= 1; sxi += 2 ) for ( int szi = -1; szi <= 1; szi += 2 )
        {
            const double sx = sxi, sz = szi;
            const double p0[3] = { sx * XE, ye + 0.02, sz * ZE };
            const double p1[3] = { sx * XR, yR + 0.02, 0 };
            if ( isThatch )
            {
                Opt o; o.segs = 6; o.tint = { 0.9, 0.88, 0.85 }; o.data = { rand.next(), s.thatchAge + 0.2, 0, 0 };
                B.rod( "thatch", V3( p0[0], p0[1] - 0.05, p0[2] ), V3( p1[0], p1[1] - 0.05, p1[2] ), 0.14, 0.17, o );
            }
            else
            {
                Opt o; o.segs = 6; o.tint = roofTint; o.data = { rand.next(), s.rust + 0.2, s.galv ? 1.0 : 0.0, 0 };
                B.rod( "roofMetal", V3( p0[0], p0[1], p0[2] ), V3( p1[0], p1[1], p1[2] ), 0.045, 0.045, o );
            }
        }
        fascia( -XE, ye, ZE - 0.016, XE, ye, ZE - 0.016 );
        fascia( -XE, ye, -ZE + 0.016, XE, ye, -ZE + 0.016 );
        fascia( XE - 0.016, ye, -ZE, XE - 0.016, ye, ZE );
        fascia( -XE + 0.016, ye, -ZE, -XE + 0.016, ye, ZE );
        if ( !isThatch )
        {
            rafterTails( d / 2, ZE, 1, yE + r0, ye, -w / 2 + 0.1, w / 2 - 0.1 );
            rafterTails( -d / 2, -ZE, -1, yE + r0, ye, -w / 2 + 0.1, w / 2 - 0.1 );
        }
        roofTop = yR + 0.2;
        ridge = { yR, ta, ye, ZE, 0, true, false, "x" };
        hasRidge = true;
    }

    // thatch eave fringe
    if ( isThatch )
    {
        auto fringe = [&]( double ax, double az, double bx, double bz, double yTop, double outX, double outZ )
        {
            const double L = jsHypot2( bx - ax, bz - az );
            const int n = (int)std::max( 4.0, jsRound( L / 0.05 ) );
            Part part = gridPart( n, 1, [&]( int i, int j, double* p, double* nrmv, double* uv )
            {
                const double tt = (double)i / n;
                const double r = std::fmod( std::abs( std::sin( i * 12.9898 + ax * 78.233 + az * 37.719 ) * 43758.5453 ), 1.0 );
                const double hang = 0.04 + 0.16 * r * r * ( i % 2 ? 1.0 : 0.6 );
                const double px = ax + ( bx - ax ) * tt, pz = az + ( bz - az ) * tt;
                const double yy = ( j == 0 ) ? yTop - T * 0.95 - hang : yTop - T * 0.3;
                const double o = ( j == 0 ) ? 0.05 : 0.0;
                p[0] = px + outX * o; p[1] = yy; p[2] = pz + outZ * o;
                nrmv[0] = outX; nrmv[1] = 0.2; nrmv[2] = outZ;
                uv[0] = ( j == 0 ) ? -hang : 0.2; uv[1] = tt * L;
            } );
            Opt o; o.tint = { 0.95, 0.92, 0.88 }; o.data = { rand.next(), s.thatchAge + 0.1, 0, 0 };
            B.add( "thatch", part, M4(), o.tint, o.data );
        };
        if ( roofType == "gable" )
        {
            const double X = w / 2 + ovR, zf = d / 2 + ovE, yF = yE + r0 - ovE * ta;
            fringe( -X, zf, X, zf, yF, 0, 1 );
            fringe( X, -zf, -X, -zf, yF, 0, -1 );
        }
        else if ( roofType == "gableFront" )
        {
            const double Z = d / 2 + ovR, xe = w / 2 + ovE, yF = yE + r0 - ovE * ta;
            fringe( xe, Z, xe, -Z, yF, 1, 0 );
            fringe( -xe, -Z, -xe, Z, yF, -1, 0 );
        }
        else
        {
            const double XE = w / 2 + ovE, ZE = d / 2 + ovE, ye = yE + r0 - ovE * ta;
            fringe( -XE, ZE, XE, ZE, ye, 0, 1 );
            fringe( XE, -ZE, -XE, -ZE, ye, 0, -1 );
            fringe( XE, ZE, XE, -ZE, ye, 1, 0 );
            fringe( -XE, -ZE, -XE, ZE, ye, -1, 0 );
        }
    }



    // ------------------------------------------------------------------ openings
    const double winW = 0.86, winH = 1.2;
    const double doorX = s.hasDoorX ? s.doorX : 0;
    std::vector<V3> litWindows;
    auto slots = [&]( double L, const std::vector<double>& avoid, double spacing = 1.9 )
    {
        const int n = (int)std::max( 1.0, std::floor( ( L - 0.9 ) / spacing ) );
        std::vector<double> out;
        for ( int i = 0; i < n; ++i )
        {
            const double px = -L / 2 + L * ( i + 0.5 ) / n;
            bool ok = true;
            for ( double q : avoid ) if ( std::abs( px - q ) <= 1.05 ) { ok = false; break; }
            if ( ok ) out.push_back( px );
        }
        return out;
    };
    struct Wall { double L, fx, fz, ry; bool front; };
    const Wall walls[4] = {
        { w, 0, d / 2, 0, true }, { w, 0, -d / 2, PI, false },
        { d, w / 2, 0, PI / 2, false }, { d, -w / 2, 0, -PI / 2, false }
    };
    const double chimZ = ( roofType == "gableFront" ) ? -d * 0.25 : 0;
    for ( int wi = 0; wi < 4; ++wi )
    {
        const Wall& wl = walls[wi];
        B.pushAt( wl.fx, 0, wl.fz, wl.ry );
        for ( int sIdx = 0; sIdx < stories; ++sIdx )
        {
            const double baseY = floorY + sIdx * storyH;
            std::vector<double> xs;
            if ( wl.front ) xs = ( sIdx == 0 ) ? slots( wl.L, { doorX } ) : slots( wl.L, {} );
            else if ( wi == 1 ) xs = slots( wl.L, {}, 2.3 );
            else
            {
                std::vector<double> avoid;
                if ( wi == 2 && s.chimney == 1 ) avoid.push_back( -chimZ );
                else if ( wi == 3 && s.chimney == -1 ) avoid.push_back( chimZ );
                xs = slots( wl.L, avoid, 2.2 );
            }
            if ( !wl.front && s.fewWindows && xs.size() > 1 )
                xs = { xs[(int)std::floor( rand.next() * (double)xs.size() )] };
            for ( double px : xs )
            {
                const bool closed = rand.chance( s.closedChance );
                WindowStyle ws = st;
                ws.closed = closed;
                ws.closedPattern = ( st.shutters == "louver" ) ? 4 : 3;
                double lx = 0, ly = 0;
                const bool lit = windowUnit( B, rand, px, baseY + 0.88, winW, winH, ws, &lx, &ly );
                if ( lit && wl.front ) litWindows.push_back( B.toWorld( lx, ly, 0.35 ) );
            }
        }
        if ( wl.front )
        {
            doorUnit( B, rand, doorX, floorY, st );
            if ( s.lantern )
            {
                const V3 lw = wallLantern( B, doorX + 0.78, floorY + 1.95, 0.0, rand.next() );
                if ( ctx.lights ) ctx.lights->push_back( lw );
            }
        }
        B.pop();
    }

    // ------------------------------------------------------------------ porch or stoop
    const bool hasPorchPaint = s.hasPorchPaint;
    const Tint porchPaint = hasPorchPaint ? Tint( s.porchPaint ) : TINT1();
    if ( hasPorch )
    {
        const double porchY = floorY - 0.05;
        const double pz0 = d / 2, pz1 = d / 2 + pd;
        const double xL = pcx - pw / 2, xR = pcx + pw / 2;
        const int np = (int)std::max( 2.0, std::floor( pd / 0.145 ) );
        for ( int i = 0; i < np; ++i )
        {
            const double zc = pz0 + 0.01 + ( i + 0.5 ) * ( pd - 0.01 ) / np;
            // JS evaluates the positional args before the options object, so the x offset is
            // drawn before ry / data
            const double xoff = rand.range( -0.012, 0.012 );
            Opt o; o.grain = 0; o.ry = rand.range( -0.004, 0.004 ); o.tint = porchPaint;
            const double wseed = rand.next(); const double wweather = rand.range( 0.55, 0.9 );
            o.data = WOOD( wseed, wweather, hasPorchPaint ? 0.68 : 0, 0 );
            B.box( "wood", pcx + xoff, porchY - 0.02, zc, pw + 0.06, 0.04, 0.13, o );
        }
        { Opt o; o.grain = 0; o.tint = rimTint; o.data = rimData();
          B.box( "wood", pcx, porchY - 0.15, pz1 - 0.03, pw + 0.08, 0.22, 0.06, o ); }
        for ( int sxi = 0; sxi < 2; ++sxi )
        {
            const double sx = sxi ? xR : xL;
            Opt o; o.grain = 2; o.tint = rimTint; o.data = rimData();
            B.box( "wood", sx + ( sx < pcx ? 0.03 : -0.03 ), porchY - 0.15, ( pz0 + pz1 ) / 2,
                   0.06, 0.22, pd, o );
        }
        {
            const std::vector<double> postX = linspace( xL + 0.1, xR - 0.1,
                (int)std::max( 2.0, std::ceil( pw / 2.2 ) + 1.0 ) );
            for ( double px : postX )
            {
                const double g = gAt( px, pz1 - 0.12 );
                const double top = porchY - 0.26;
                if ( top - g > 0.05 )
                {
                    Opt o; o.grain = 1; o.data = WOOD( rand.next(), 0.85 );
                    B.box( "wood", px, ( top + g - 0.3 ) / 2, pz1 - 0.12, 0.14, top - g + 0.3, 0.14, o );
                }
            }
        }
        const double pp = 0.26;
        const double Tp = isThatch ? 0.24 : 0.06;
        double yAtt;
        if ( stories > 1 ) yAtt = floorY + storyH - 0.02;
        else if ( !hasPorchEave ) yAtt = yE - 0.03;
        else
        {
            const double ovF = ovE;
            const double eaveEdgeTop = yE + r0 - ovF * ta;
            const double fasciaBot = eaveEdgeTop - ( isThatch ? T / std::cos( a ) + 0.16 : 0.22 );
            yAtt = std::min( yE - 0.03, fasciaBot - 0.03 + ovF * std::tan( pp ) );
        }
        const double zEnd = pz1 + 0.32;
        const double yEnd = yAtt - ( zEnd - pz0 ) * std::tan( pp );
        const double beamZ = pz1 - 0.12;
        const double beamTop = yAtt - ( beamZ - pz0 ) * std::tan( pp ) - Tp / std::cos( pp ) - 0.005;
        const double beamH = 0.18;
        const double postTop = beamTop - beamH;
        const double roofX0 = xL - 0.22, roofX1 = xR + 0.22;
        const std::string porchKey = isThatch ? "thatch" : "roofMetal";
        {
            V3 uDir( 0, yAtt - yEnd, pz0 - zEnd ); uDir.normalize();
            Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
            o.tint = roofTint; o.data = roofData();
            B.slab( porchKey, { V3( roofX0, yEnd, zEnd ), V3( roofX1, yEnd, zEnd ),
                                V3( roofX1, yAtt, pz0 ), V3( roofX0, yAtt, pz0 ) }, Tp, o );
        }
        if ( !isThatch )
        {
            { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData();
              B.box( "wood", pcx, yEnd - 0.1, zEnd - 0.016, roofX1 - roofX0, 0.18, 0.032, o ); }
            { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData();
              B.box( "wood", pcx, yAtt - 0.02, pz0 + 0.03, roofX1 - roofX0, 0.06, 0.05, o ); }
        }
        else
        {
            const int n = (int)jsRound( ( roofX1 - roofX0 ) / 0.07 );
            Part part = gridPart( n, 1, [&]( int i, int j, double* p, double* nrmv, double* uv )
            {
                const double tt = (double)i / n;
                const double r = std::fmod( std::abs( std::sin( i * 12.9898 + roofX0 * 78.233 ) * 43758.5453 ), 1.0 );
                const double hang = 0.04 + 0.13 * r * r * ( i % 2 ? 1.0 : 0.6 );
                const double px = roofX0 + ( roofX1 - roofX0 ) * tt;
                const double yy = ( j == 0 ) ? yEnd - Tp - hang : yEnd - Tp * 0.3;
                p[0] = px; p[1] = yy; p[2] = zEnd + ( ( j == 0 ) ? 0.04 : 0.0 );
                nrmv[0] = 0; nrmv[1] = 0.2; nrmv[2] = 1;
                uv[0] = ( j == 0 ) ? -hang : 0.2; uv[1] = px;
            } );
            rand.next();
            B.add( "thatch", part, M4(), Tint( { 0.95, 0.92, 0.88 } ) );
        }
        { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData();
          B.box( "wood", pcx, beamTop - beamH / 2, beamZ, pw + 0.1, beamH, 0.12, o ); }
        {
            const std::vector<double> postXs = linspace( xL + 0.08, xR - 0.08,
                (int)std::max( 2.0, std::ceil( pw / 2.6 ) + 1.0 ) );
            for ( double px : postXs )
            {
                { Opt o; o.grain = 1; o.tint = st.trim; o.data = trimData();
                  B.box( "wood", px, ( porchY + postTop ) / 2, beamZ, 0.12, postTop - porchY, 0.12, o ); }
                { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData();
                  B.box( "wood", px, porchY + 0.05, beamZ, 0.16, 0.1, 0.16, o ); }
                { Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData();
                  B.box( "wood", px, postTop - 0.03, beamZ, 0.16, 0.06, 0.16, o ); }
                for ( int sgi = -1; sgi <= 1; sgi += 2 )
                {
                    const double sg = sgi;
                    if ( ( px <= xL + 0.1 && sg < 0 ) || ( px >= xR - 0.1 && sg > 0 ) ) continue;
                    Opt o; o.tint = st.trim; o.data = trimData();
                    B.beam( "wood", V3( px + sg * 0.04, postTop - 0.34, beamZ ),
                           V3( px + sg * 0.36, postTop - 0.02, beamZ ), 0.05, 0.06, o );
                }
            }
        }
        const double stairX = s.porch.hasStairX ? s.porch.stairX : doorX;
        const std::string railStyle = s.porch.rail;
        auto railSeg = [&]( double ax, double az, double bx, double bz )
        {
            const double L = jsHypot2( bx - ax, bz - az );
            if ( L < 0.2 ) return;
            { Opt o; o.tint = st.trim; o.data = trimData();
              B.beam( "wood", V3( ax, porchY + 0.86, az ), V3( bx, porchY + 0.86, bz ), 0.1, 0.045, o ); }
            { Opt o; o.tint = st.trim; o.data = trimData();
              B.beam( "wood", V3( ax, porchY + 0.13, az ), V3( bx, porchY + 0.13, bz ), 0.07, 0.045, o ); }
            const double dx = ( bx - ax ) / L, dz = ( bz - az ) / L;
            if ( railStyle == "balusters" )
            {
                const int n = (int)std::floor( L / 0.12 );
                for ( int i = 1; i < n; ++i )
                {
                    const double tt = (double)i / n;
                    Opt o; o.grain = 1; o.skip = 12; o.tint = st.trim; o.data = trimData();
                    B.box( "wood", ax + dx * L * tt, porchY + 0.495, az + dz * L * tt, 0.034, 0.71, 0.034, o );
                }
            }
            else
            {
                const int nb = (int)std::max( 1.0, jsRound( L / 1.1 ) );
                for ( int i = 0; i < nb; ++i )
                {
                    const double t0 = (double)i / nb, t1 = (double)( i + 1 ) / nb;
                    const double p0x = ax + dx * L * t0, p0z = az + dz * L * t0;
                    const double p1x = ax + dx * L * t1, p1z = az + dz * L * t1;
                    { Opt o; o.tint = st.trim; o.data = trimData();
                      B.beam( "wood", V3( p0x, porchY + 0.16, p0z ), V3( p1x, porchY + 0.83, p1z ), 0.035, 0.07, o ); }
                    { Opt o; o.tint = st.trim; o.data = trimData();
                      B.beam( "wood", V3( p0x, porchY + 0.83, p0z ), V3( p1x, porchY + 0.16, p1z ), 0.03, 0.07, o ); }
                }
            }
        };
        const double gapL = stairX - 0.68, gapR = stairX + 0.68;
        if ( s.hasRailNet && gapL - xL > 1.0 )
        {
            const double nx0 = xL + 0.2, nx1 = gapL - 0.12;
            const double L = nx1 - nx0;
            Part netPart = gridPart( 10, 8, [&]( int i, int j, double* p, double* nrmv, double* uv )
            {
                const double u = (double)i / 10, v = (double)j / 8;
                const double xx = nx0 + u * L;
                const double fold = std::sin( u * 17 + v * 2 ) * 0.035;
                const bool inside = v < 0.35;
                const double tt = inside ? ( 0.35 - v ) / 0.35 : ( v - 0.35 ) / 0.65;
                const double yy = porchY + 0.9 - tt * ( inside ? 0.35 : 0.78 ) - std::sin( u * PI ) * 0.06 * tt;
                const double zz = beamZ + ( inside ? -0.05 - tt * 0.05 : 0.06 + tt * 0.1 ) + fold * tt;
                p[0] = xx; p[1] = yy; p[2] = zz;
                nrmv[0] = 0; nrmv[1] = 0.3; nrmv[2] = inside ? -1.0 : 1.0;
                uv[0] = u * L; uv[1] = v * 1.2;
            } );
            rand.next();
            B.add( "net", netPart, M4(), Tint( s.railNet ) );
        }
        railSeg( xL + 0.08, beamZ, gapL, beamZ );
        railSeg( gapR, beamZ, xR - 0.08, beamZ );
        railSeg( xL + 0.08, pz0 + 0.08, xL + 0.08, beamZ );
        railSeg( xR - 0.08, pz0 + 0.08, xR - 0.08, beamZ );
        for ( int gi = 0; gi < 2; ++gi )
        {
            const double gx = gi ? gapR : gapL;
            Opt o; o.grain = 1; o.tint = st.trim; o.data = trimData();
            B.box( "wood", gx, porchY + 0.5, beamZ, 0.1, 1.0, 0.1, o );
        }
        const StairResult sr = stairRun( ctx, fr, stairX, pz1, porchY, 1.2, st );
        roofTop = std::max( roofTop, yAtt );
        if ( s.porchBench )
        {
            const double bx = ( stairX > pcx ) ? xL + 1.1 : xR - 1.1;
            benchLow( B, rand, bx, porchY, pz0 + 0.45, st );
        }
    }
    else
    {
        // front stoop with steps
        const double stoopY = floorY - 0.04;
        const double sw = 1.5, sd = 1.0;
        const int np = 7;
        for ( int i = 0; i < np; ++i )
        {
            Opt o; o.grain = 0; o.data = WOOD( rand.next(), 0.8 );
            B.box( "wood", doorX, stoopY - 0.02, d / 2 + 0.02 + ( i + 0.5 ) * sd / np,
                   sw, 0.04, sd / np - 0.012, o );
        }
        const double gS = gAt( doorX, d / 2 + sd );
        for ( int sxi = -1; sxi <= 1; sxi += 2 )
        {
            Opt o; o.grain = 1; o.data = WOOD( rand.next(), 0.85 );
            B.box( "wood", doorX + sxi * ( sw / 2 - 0.06 ), ( stoopY + gS - 0.3 ) / 2, d / 2 + sd - 0.06,
                   0.12, stoopY - gS + 0.3, 0.12, o );
        }
        stairRun( ctx, fr, doorX, d / 2 + sd, stoopY, 1.1, st );
        const double hy = floorY + 2.5;
        {
            V3 uDir( 0, 0.22, -0.75 ); uDir.normalize();
            Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
            o.tint = roofTint; o.data = roofData();
            B.slab( roofKey, { V3( doorX - 0.85, hy - 0.22, d / 2 + 0.75 ), V3( doorX + 0.85, hy - 0.22, d / 2 + 0.75 ),
                                V3( doorX + 0.85, hy, d / 2 ), V3( doorX - 0.85, hy, d / 2 ) },
                    isThatch ? 0.14 : 0.04, o );
        }
        for ( int sxi = -1; sxi <= 1; sxi += 2 )
        {
            Opt o; o.tint = st.trim; o.data = trimData();
            B.beam( "wood", V3( doorX + sxi * 0.75, hy - 0.5, d / 2 + 0.02 ),
                   V3( doorX + sxi * 0.75, hy - 0.2, d / 2 + 0.65 ), 0.05, 0.07, o );
        }
    }

    // ------------------------------------------------------------------ extras
    if ( s.stovepipe && hasRidge )
    {
        const double px = ( ridge.axis == "x" ) ? w * 0.22 : -w * 0.22;
        const double pz = ( ridge.axis == "x" ) ? -d * 0.22 : d * 0.18;
        const double surf = ( ridge.axis == "x" ) ? ridge.y - std::abs( pz ) * ridge.ta
                                                  : ridge.y - std::abs( px ) * ridge.ta;
        const std::array<double, 4> hd = HARD( rand.next(), 0.75, 0.6, 0.55 );
        { Opt o; o.segs = 10; o.capTop = false; o.tint = lin( 0x3a3632 ); o.data = hd;
          B.cyl( "hard", px, surf - 0.3, pz, 0.08, 0.08, ridge.y - surf + 1.0, o ); }
        { Opt o; o.segs = 10; o.capBot = true; o.tint = lin( 0x3a3632 ); o.data = hd;
          B.cyl( "hard", px, ridge.y + 0.72, pz, 0.02, 0.2, 0.14, o ); }
        { Opt o; o.segs = 10; o.tint = lin( 0x3a3632 ); o.data = hd;
          B.cyl( "hard", px, surf - 0.02, pz, 0.1, 0.2, 0.08, o ); }
    }
    if ( s.hasChimney )
    {
        const double sx = s.chimney;
        const double cxl = sx * ( w / 2 + 0.36 ), czl = ( roofType == "gableFront" ) ? -d * 0.25 : 0;
        const double g = gAt( cxl, czl );
        const double top = ( roofType == "gable" ) ? ( ridge.y + 0.7 ) : ( ridge.y + 0.3 );
        const double hh = top - ( g - 0.3 );
        { Opt o; o.grain = 0; o.tint = lin( 0xd8d0c0 ); o.data = { rand.next(), 2, 0, 0 };
          B.box( "stone", cxl, g - 0.3 + hh / 2, czl, 0.72, hh, 0.82, o ); }
        { Opt o; o.grain = 0; o.tint = lin( 0xc8c0b0 ); o.data = { rand.next(), 0, 0, 0 };
          B.box( "stone", cxl, top + 0.04, czl, 0.84, 0.08, 0.94, o ); }
        { Opt o; o.segs = 8; o.tint = lin( 0xa86a4a ); o.data = { rand.next(), 1, 0, 0 };
          B.cyl( "stone", cxl, top + 0.08, czl, 0.1, 0.12, 0.3, o ); }
    }
    if ( s.antenna && hasRidge )
    {
        const double ax = ( ridge.axis == "x" ) ? -w * 0.3 : 0;
        const double az = ( ridge.axis == "x" ) ? 0 : -d * 0.3;
        const std::array<double, 4> hd = HARD( rand.next(), 0.5, 0.8, 0.4 );
        { Opt o; o.segs = 6; o.tint = C_galv; o.data = hd;
          B.rod( "hard", V3( ax, ridge.y - 0.1, az ), V3( ax, ridge.y + 2.4, az ), 0.025, 0.02, o ); }
        const double hys[3] = { 2.2, 1.9, 1.6 }, lens[3] = { 1.2, 1.0, 0.8 };
        for ( int i = 0; i < 3; ++i )
        {
            Opt o; o.segs = 4; o.tint = C_galv; o.data = hd;
            B.rod( "hard", V3( ax, ridge.y + hys[i], az - lens[i] / 2 ),
                   V3( ax, ridge.y + hys[i], az + lens[i] / 2 ), 0.008, 0.008, o );
        }
        { Opt o; o.segs = 4; o.tint = C_galv; o.data = hd;
          B.rod( "hard", V3( ax, ridge.y + 2.25, az ), V3( ax + 0.9, ridge.y + 2.25, az ), 0.012, 0.012, o ); }
    }
    if ( s.gutter && !isThatch && hasRidge && ridge.axis == "x" )
    {
        const double zf = ridge.zf + 0.06, yg = ridge.yF - 0.12;
        const double X = w / 2 + ovR;
        const std::array<double, 4> hd = HARD( rand.next(), 0.55, 0.8, 0.4 );
        { Opt o; o.segs = 8; o.capTop = true; o.tint = C_galv; o.data = hd;
          B.rod( "hard", V3( -X + 0.1, yg, -zf ), V3( X - 0.1, yg, -zf ), 0.06, 0.06, o ); }
        const double dx = X - 0.25;
        { Opt o; o.segs = 6; o.tint = C_galv; o.data = hd;
          B.rod( "hard", V3( dx, yg, -zf ), V3( dx, gAt( dx, -zf ) + 0.95, -zf ), 0.04, 0.04, o ); }
        double bpx, bpz; toW( dx, -zf - 0.05, bpx, bpz );
        const double by = gAt( dx, -zf - 0.05 ) - 0.02;
        const double bry = rand.range( 0, 6 );
        const std::array<double, 3> tone = { 0.9, 0.85, 0.8 };
        ctx.inst.add( "barrel", bpx, by, bpz, bry, &tone );
    }
    if ( s.hasAnnex )
    {
        const AnnexSpec& an = s.annex;
        const double aw = std::min( w - 0.6, an.hasW ? an.w : w * 0.62 ), ad = annexD, ax = an.x;
        const double za0 = -d / 2, za1 = -d / 2 - ad;
        const double pa = 0.3, Ta = isThatch ? 0.22 : 0.05;
        double yAtt;
        if ( stories > 1 ) yAtt = floorY + storyH - 0.02;
        else if ( roofType == "gableFront" ) yAtt = yE - 0.03;
        else
        {
            const double eaveEdgeTop = yE + r0 - ovE * ta;
            const double fasciaBot = eaveEdgeTop - ( isThatch ? T / std::cos( a ) + 0.16 : 0.22 );
            yAtt = std::min( yE - 0.03, fasciaBot - 0.03 + ovE * std::tan( pa ) );
        }
        const double zEnd = za1 - 0.3;
        const double yEnd = yAtt - ( za0 - zEnd ) * std::tan( pa );
        const double cutV = Ta / std::cos( pa ) + 0.01;
        const double yBackTop = yAtt - ( za0 - za1 ) * std::tan( pa ) - cutV;
        const double Ha = yBackTop - floorY;
        const std::array<double, 3> aColor = an.hasWall ? an.wall : s.wall;
        const double aPaint = std::max( 0.3, st.paint - 0.12 );
        auto aData = [&]() { return std::array<double, 4>{ rand.next(), aPaint, (double)s.siding,
                                                            std::min( 1.0, st.weather + 0.1 ) }; };
        { Opt o; o.grain = 0; o.tint = aColor; o.data = aData();
          B.box( "wood", ax, floorY + Ha / 2, za1 + t / 2, aw, Ha, t, o ); }
        for ( int sxi = -1; sxi <= 1; sxi += 2 )
        {
            const double sx = sxi;
            const double xo = ax + sx * aw / 2;
            std::vector<V3> pts = { V3( xo, floorY, za0 - 0.01 ), V3( xo, floorY, za1 ),
                                    V3( xo, yBackTop, za1 ), V3( xo, yAtt - cutV, za0 - 0.01 ) };
            Opt o; o.hasUp = true; o.up = V3( sx, 0, 0 ); o.hasUDir = true; o.uDir = V3( 0, 0, -sx );
            o.tint = aColor; o.data = aData();
            B.slab( "wood", pts, t, o );
            { Opt oo; oo.grain = 1; oo.tint = st.trim; oo.data = trimData();
              B.box( "wood", xo - sx * 0.05, floorY + Ha / 2, za1 + 0.05, 0.13, Ha + 0.01, 0.13, oo ); }
            const double lx = ax + sx * ( aw / 2 - 0.12 ), lz = za1 + 0.12;
            const double g = gAt( lx, lz );
            { Opt oo; oo.grain = 1; oo.data = WOOD( rand.next(), 0.85 );
              B.box( "wood", lx, ( g - 0.3 + floorY - rimH ) / 2, lz, 0.15, floorY - rimH - g + 0.3, 0.15, oo ); }
            { Opt oo; oo.grain = 2; oo.tint = rimTint; oo.data = rimData();
              B.box( "wood", xo + sx * 0.02, rimY, ( za0 + za1 ) / 2, 0.06, rimH, ad, oo ); }
        }
        { Opt o; o.grain = 0; o.tint = rimTint; o.data = rimData();
          B.box( "wood", ax, rimY, za1 - 0.02, aw + 0.08, rimH, 0.06, o ); }
        { Opt o; o.tint = st.trim; o.data = trimData();
          B.box( "wood", ax, yBackTop - 0.08, za1 - 0.012, aw, 0.16, 0.025, o ); }
        const double rx0 = ax - aw / 2 - 0.22, rx1 = ax + aw / 2 + 0.22;
        {
            V3 uDir( 0, yAtt - yEnd, za0 - zEnd ); uDir.normalize();
            Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
            o.tint = roofTint; o.data = roofData();
            B.slab( roofKey, { V3( rx0, yEnd, zEnd ), V3( rx1, yEnd, zEnd ),
                                V3( rx1, yAtt, za0 ), V3( rx0, yAtt, za0 ) }, Ta, o );
        }
        if ( !isThatch )
        {
            Opt o; o.grain = 0; o.tint = st.trim; o.data = trimData();
            B.box( "wood", ax, yEnd - 0.09, zEnd + 0.016, rx1 - rx0, 0.16, 0.03, o );
        }
        B.pushAt( ax, 0, za1, PI );
        WindowStyle ws = st; ws.closed = rand.chance( 0.25 ); ws.closedPattern = 3;
        windowUnit( B, rand, 0, floorY + 1.0, 0.7, 0.85, ws );
        B.pop();
    }
    if ( s.hasBuoys )
    {
        const double side = s.buoys;
        B.pushAt( side * ( w / 2 + 0.02 ), 0, 0, side * PI / 2 );
        buoyString( B, { -d / 2 + 0.5, floorY + 2.3, 0.05 }, { d / 2 - 0.9, floorY + 2.3, 0.05 },
                    (int)std::max( 3.0, std::floor( d / 0.8 ) ), rand, 0.3 );
        B.pop();
    }
    B.pop();

    // extras placed in world space
    if ( s.tank )
    {
        double tpx, tpz; toW( s.tank * ( w / 2 + 1.25 ), -d / 4, tpx, tpz );
        const double g = terrain.heightAt( tpx, tpz );
        const double tseed = rand.next(); const bool galvanized = rand.chance( 0.6 );
        waterTank( B, tpx, g, tpz, tseed, galvanized );
    }
    if ( s.woodpile )
    {
        const double lx = -s.woodpile * ( w / 2 + 0.45 ), lz = -d / 4;
        double wpx, wpz; toW( lx, lz, wpx, wpz );
        woodpile( B, wpx, terrain.heightAt( wpx, wpz ), wpz, yaw + PI / 2, rand );
    }
    Footprint fp;
    fp.x = x; fp.z = z;
    fp.r = jsHypot2( w, d + std::max( pd, annexD ) * 2 ) / 2 + 0.8;
    return fp;
}


inline void benchLow( Builder& B, Rand& rand, double x, double y, double z, const WindowStyle& st )
{
    auto wd = [&]() { return WOOD( rand.next(), 0.8, st.trimPaint * 0.8, 0 ); };
    for ( int i = 0; i < 2; ++i )
    {
        Opt o; o.grain = 0; o.tint = st.accent; o.data = wd();
        B.box( "wood", x, y + 0.43, z - 0.06 + i * 0.13, 1.3, 0.035, 0.11, o );
    }
    const double sxs[2] = { -0.55, 0.55 };
    for ( double sx : sxs )
    {
        Opt o; o.grain = 1; o.tint = st.accent; o.data = wd();
        B.box( "wood", x + sx, y + 0.21, z, 0.06, 0.42, 0.3, o );
    }
    { Opt o; o.grain = 0; o.rx = -0.12; o.tint = st.accent; o.data = wd();
      B.box( "wood", x, y + 0.72, z - 0.17, 1.3, 0.12, 0.03, o ); }
    for ( double sx : sxs )
    {
        Opt o; o.grain = 1; o.rx = -0.12; o.tint = st.accent; o.data = wd();
        B.box( "wood", x + sx, y + 0.6, z - 0.15, 0.05, 0.36, 0.03, o );
    }
}

// ------------------------------------------------------------------ boathouse
struct BoathouseSpec
{
    double x = 92.5, z = -57.5, yaw = -0.08;
    std::array<double, 3> wall; bool hasWall = false;
    std::array<double, 3> roofColor; bool hasRoofColor = false;
    double paint = 0.58;
    double w = 5.4, d = 7.2;
};
inline Footprint buildBoathouse( Ctx& ctx, const BoathouseSpec& s )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    struct HeightField& terrain = ctx.terrain;
    const double x = s.x, z = s.z, yaw = s.yaw;
    const double w = s.w, d = s.d;
    const Frame fr( x, z, yaw );
    auto toW = [&]( double lx, double lz, double& wx, double& wz ) { fr.toW( lx, lz, wx, wz ); };
    auto gAt = [&]( double lx, double lz ) { double wx, wz; fr.toW( lx, lz, wx, wz ); return terrain.heightAt( wx, wz ); };
    double gMin = 1e30, gMax = -1e30;
    for ( int i = 0; i <= 4; ++i ) for ( int j = 0; j <= 4; ++j )
    {
        const double g = gAt( ( (double)i / 4 - 0.5 ) * w, ( (double)j / 4 - 0.5 ) * d );
        gMin = std::min( gMin, g ); gMax = std::max( gMax, g );
    }
    const double base = gMax;
    const double yE = base + 2.7;
    const std::array<double, 3> wall = s.hasWall ? s.wall : lin( 0x9fb9b0 );
    const double paint = s.paint;
    auto wdat = [&]( int pat ) { return std::array<double, 4>{ rand.next(), paint, (double)pat, 0.8 }; };
    B.pushAt( x, 0, z, yaw );

    // posts
    const double postXs[2] = { -w / 2 + 0.09, w / 2 - 0.09 };
    const std::vector<double> postZs = linspace( -d / 2 + 0.09, d / 2 - 0.09, 4 );
    for ( double px : postXs ) for ( double pz : postZs )
    {
        const double g = gAt( px, pz );
        Opt o; o.grain = 1; o.data = WOOD( rand.next(), 0.9 );
        B.box( "wood", px, ( g - 0.5 + yE ) / 2, pz, 0.18, yE - g + 0.5, 0.18, o );
    }
    // walls: back + sides, open front
    const double wallBot = gMin - 0.15;
    const double hW = yE - wallBot;
    { Opt o; o.grain = 0; o.tint = wall; o.data = wdat( 2 );
      B.box( "wood", 0, wallBot + hW / 2, -d / 2 + 0.05, w, hW, 0.08, o ); }
    for ( int sxi = -1; sxi <= 1; sxi += 2 )
    {
        Opt o; o.grain = 2; o.tint = wall; o.data = wdat( 2 );
        B.box( "wood", sxi * ( w / 2 - 0.05 ), wallBot + hW / 2, 0, 0.08, hW, d - 0.1, o );
    }
    { Opt o; o.grain = 0; o.data = WOOD( rand.next(), 0.85 );
      B.box( "wood", 0, yE - 0.14, d / 2 - 0.09, w, 0.28, 0.16, o ); }
    // gable roof, ridge along z
    const double a = 0.5, ta = std::tan( a ), r0 = 0.1;
    const double yR = yE + r0 + ( w / 2 ) * ta;
    const double ov = 0.4, Z = d / 2 + 0.45;
    const double xe = w / 2 + ov, yF = yE + r0 - ov * ta;
    auto rd = [&]() { return std::array<double, 4>{ rand.next(), 0.75, 0, 0 }; };
    const std::array<double, 3> rt = s.hasRoofColor ? s.roofColor : lin( 0x6d7f86 );
    {
        V3 uDir( -xe, yR - yF, 0 ); uDir.normalize();
        Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
        o.tint = rt; o.data = rd();
        B.slab( "roofMetal", { V3( xe, yF, Z ), V3( xe, yF, -Z ), V3( 0, yR, -Z ), V3( 0, yR, Z ) }, 0.05, o );
    }
    {
        V3 uDir( xe, yR - yF, 0 ); uDir.normalize();
        Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
        o.tint = rt; o.data = rd();
        B.slab( "roofMetal", { V3( -xe, yF, -Z ), V3( -xe, yF, Z ), V3( 0, yR, Z ), V3( 0, yR, -Z ) }, 0.05, o );
    }
    for ( int szi = -1; szi <= 1; szi += 2 )
    {
        Opt o; o.ry = ( szi > 0 ) ? 0.0 : PI; o.tint = wall; o.data = wdat( 2 );
        B.part( "wood", gableEndPart( w, r0 - 0.03, r0 + ( w / 2 ) * ta - 0.03, 0.08 ),
                0, yE, szi * ( d / 2 - 0.05 ), o );
    }
    // ridge beam + rafters
    { Opt o; o.grain = 2; o.data = WOOD( rand.next(), 0.8 );
      B.box( "wood", 0, yR - 0.14, 0, 0.1, 0.18, d + 0.8, o ); }
    {
        const std::vector<double> pzs = linspace( -d / 2 + 0.3, d / 2 - 0.3, 5 );
        for ( double pz : pzs )
        {
            for ( int sxi = -1; sxi <= 1; sxi += 2 )
            {
                Opt o; o.data = WOOD( rand.next(), 0.75 );
                B.beam( "wood", V3( 0, yR - 0.12, pz ), V3( sxi * ( w / 2 + ov - 0.05 ), yF - 0.1, pz ), 0.05, 0.12, o );
            }
            { Opt o; o.grain = 0; o.data = WOOD( rand.next(), 0.8 );
              B.box( "wood", 0, yE - 0.05, pz, w - 0.1, 0.1, 0.07, o ); }
        }
    }
    // inside: rowboat on a cradle, oars, workbench, fish, net, lantern
    const double gIn = gAt( 0.3, 0 );
    {
        RowboatOpt ro; ro.seed = rand.next(); ro.hull = lin( 0xd9d2bf ); ro.bottom = lin( 0x2f5f7a );
        ro.trim = lin( 0x2f5f7a ); ro.length = 4.2;
        rowboat( B, 0.35, gIn + 0.28, 0.1, 0, ro );
    }
    const double cradles[2] = { -1.1, 1.2 };
    for ( double pz : cradles )
    {
        Opt o; o.grain = 0; o.data = WOOD( rand.next(), 0.9 );
        B.box( "wood", 0.35, gIn + 0.12, pz, 1.1, 0.24, 0.14, o );
    }
    const std::array<double, 3> oarBlade = lin( 0xc23b2e );
    oar( B, { -w / 2 + 0.12, gAt( -w / 2 + 0.2, -1.5 ) + 0.4, -1.6 },
         { -w / 2 + 0.12, gAt( -w / 2 + 0.2, -1.5 ) + 2.55, -1.35 }, rand.next(), &oarBlade );
    oar( B, { -w / 2 + 0.12, gAt( -w / 2 + 0.2, -1.0 ) + 0.4, -0.9 },
         { -w / 2 + 0.12, gAt( -w / 2 + 0.2, -1.0 ) + 2.55, -0.7 }, rand.next(), &oarBlade );
    const double bx = w / 2 - 0.45;
    const double gB = gAt( bx, -1.5 );
    for ( int i = 0; i < 3; ++i )
    {
        Opt o; o.grain = 2; o.data = WOOD( rand.next(), 0.7 );
        B.box( "wood", bx - 0.2 + i * 0.2, gB + 0.9, -1.5, 0.19, 0.05, 2.0, o );
    }
    const double legZs[2] = { -2.4, -0.6 };
    for ( double pz : legZs ) for ( int lxi = 0; lxi < 2; ++lxi )
    {
        const double px = bx + ( lxi ? 0.25 : -0.25 );
        Opt o; o.grain = 1; o.data = WOOD( rand.next(), 0.8 );
        B.box( "wood", px, gB + 0.43, pz, 0.07, 0.9, 0.07, o );
    }
    bucket( B, bx, gB + 0.925, -2.1, lin( 0xd8d8d0 ), rand.next() );
    rand.next();  // fish( ... seed: rand.next() ) -- the fish mesh is not part of this asset
    // net hanging on the left wall
    {
        const Part netPart = gridPart( 10, 8, [&]( int i, int j, double* p, double* n, double* uv )
        {
            const double u = (double)i / 10, v = (double)j / 8;
            const double pz = -0.2 + u * 2.4;
            const double sag = std::sin( u * PI ) * 0.35 * v;
            p[0] = -w / 2 + 0.16 + std::sin( u * 12 + v * 3 ) * 0.03;
            p[1] = yE - 0.35 - v * 1.6 + sag * 0.3;
            p[2] = pz + std::sin( v * 5 ) * 0.05;
            n[0] = 1; n[1] = 0; n[2] = 0;
            uv[0] = u * 2.4; uv[1] = v * 1.6;
        } );
        B.add( "net", netPart, M4(), Tint( lin( 0x4f7a6a ) ) );
    }
    const std::array<double, 3> lp = lantern( B, 0, yR - 0.25, 0.8, rand.next() );
    if ( ctx.lights ) ctx.lights->push_back( B.toWorld( lp[0], lp[1], lp[2] ) );
    // slipway rails
    const double slipXs[2] = { -0.55, 1.25 };
    for ( double sx : slipXs )
    {
        const double zA = d / 2 - 0.3, zB = d / 2 + 6.5;
        const double gA = gAt( sx, zA ), gBv = gAt( sx, zB );
        { Opt o; o.data = WOOD( rand.next(), 0.95 );
          B.beam( "wood", V3( sx, gA + 0.04, zA ), V3( sx, gBv + 0.02, zB ), 0.14, 0.12, o ); }
        const std::vector<double> pzs = linspace( zA + 0.5, zB - 0.3, 5 );
        for ( double pz : pzs )
        {
            const double gg = gAt( sx, pz );
            Opt o; o.grain = 0; o.data = WOOD( rand.next(), 0.95 );
            B.box( "wood", sx + 0.35, gg - 0.02, pz, 1.1, 0.09, 0.16, o );
        }
    }
    B.pop();
    {
        double fx, fz; toW( -w / 2 - 0.6, d / 2 - 0.3, fx, fz );
        const double fg = gAt( -w / 2 - 0.6, d / 2 - 0.3 );
        flagPole( B, fx, fg, fz, 5.5, lin( 0x2f6fb0 ), rand.next() );
    }
    Footprint fp; fp.x = x; fp.z = z; fp.r = jsHypot2( w, d ) / 2 + 1;
    return fp;
}

// ------------------------------------------------------------------ shed
struct ShedSpec
{
    double x = 0, z = 0, yaw = 0;
    std::array<double, 3> wall; bool hasWall = false;
    std::array<double, 3> door; bool hasDoor = false;
    bool galv = false;
    double w = 1.9, d = 1.7;
    double paint = 0.45;
};
inline Footprint buildShed( Ctx& ctx, const ShedSpec& s )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    struct HeightField& terrain = ctx.terrain;
    const double x = s.x, z = s.z, yaw = s.yaw;
    const double w = s.w, d = s.d;
    const Frame fr( x, z, yaw );
    auto toW = [&]( double lx, double lz, double& wx, double& wz ) { fr.toW( lx, lz, wx, wz ); };
    auto gAt = [&]( double lx, double lz ) { double wx, wz; fr.toW( lx, lz, wx, wz ); return terrain.heightAt( wx, wz ); };
    double gMin = 1e30, gMax = -1e30;
    const double cs[5][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 }, { 0, 0 } };
    for ( const auto& c : cs )
    {
        const double g = gAt( c[0] * w / 2, c[1] * d / 2 );
        gMin = std::min( gMin, g ); gMax = std::max( gMax, g );
    }
    const double base = gMax + 0.22;
    const double hF = 2.3, hB = 1.95, t = 0.05;
    const std::array<double, 3> col = s.hasWall ? s.wall : lin( 0x9aa7a0 );
    const double paint = s.paint;
    auto wd = [&]( int pat ) { return std::array<double, 4>{ rand.next(), paint, (double)pat, 0.9 }; };
    B.pushAt( x, 0, z, yaw );
    for ( int sxi = -1; sxi <= 1; sxi += 2 ) for ( int szi = -1; szi <= 1; szi += 2 )
    {
        const double px = sxi * ( w / 2 - 0.05 ), pz = szi * ( d / 2 - 0.05 );
        const double g = gAt( px, pz );
        const double top = base + ( ( szi > 0 ) ? hF : hB );
        Opt o; o.grain = 1; o.data = WOOD( rand.next(), 0.9 );
        B.box( "wood", px, ( g - 0.3 + top ) / 2, pz, 0.1, top - g + 0.3, 0.1, o );
    }
    const double skirt = base - gMin + 0.1;
    { Opt o; o.grain = 0; o.tint = col; o.data = wd( 2 );
      B.box( "wood", 0, base - skirt / 2 + hF / 2, d / 2 - t / 2, w, hF + skirt, t, o ); }
    { Opt o; o.grain = 0; o.tint = col; o.data = wd( 2 );
      B.box( "wood", 0, base - skirt / 2 + hB / 2, -d / 2 + t / 2, w, hB + skirt, t, o ); }
    for ( int sxi = -1; sxi <= 1; sxi += 2 )
    {
        const double sx = sxi;
        const double xo = sx * w / 2;
        std::vector<V3> pts = { V3( xo, base - skirt, d / 2 - t ), V3( xo, base - skirt, -d / 2 + t ),
                                V3( xo, base + hB, -d / 2 + t ), V3( xo, base + hF, d / 2 - t ) };
        Opt o; o.hasUp = true; o.up = V3( sx, 0, 0 ); o.hasUDir = true; o.uDir = V3( 0, 0, -sx );
        o.tint = col; o.data = wd( 2 );
        B.slab( "wood", pts, t, o );
    }
    const std::array<double, 3> dc = s.hasDoor ? s.door : lin( 0x2d7f7a );
    { Opt o; o.grain = 1; o.tint = dc; o.data = { rand.next(), 0.55, 3, 0.8 };
      B.box( "wood", 0.15, base + 0.92, d / 2 + 0.012, 0.8, 1.8, 0.03, o ); }
    { Opt o; o.tint = dc; o.data = { rand.next(), 0.55, 0, 0.8 };
      B.beam( "wood", V3( -0.2, base + 0.25, d / 2 + 0.035 ), V3( 0.5, base + 1.55, d / 2 + 0.035 ), 0.02, 0.1, o ); }
    const double hys[2] = { 0.3, 1.5 };
    for ( double hy : hys )
    {
        Opt o; o.tint = C_iron; o.data = HARD( rand.next(), 0.8, 0.5, 0.6 );
        B.box( "hard", -0.13, base + hy, d / 2 + 0.03, 0.25, 0.04, 0.01, o );
    }
    {
        std::vector<V3> rf = { V3( -w / 2 - 0.2, base + hB + 0.02, -d / 2 - 0.25 ),
                               V3( w / 2 + 0.2, base + hB + 0.02, -d / 2 - 0.25 ),
                               V3( w / 2 + 0.2, base + hF + 0.08, d / 2 + 0.3 ),
                               V3( -w / 2 - 0.2, base + hF + 0.08, d / 2 + 0.3 ) };
        V3 uDir( 0, hF - hB, d + 0.55 ); uDir.normalize();
        Opt o; o.hasUDir = true; o.uDir = uDir; o.hasUp = true; o.up = V3( 0, 1, 0 );
        o.tint = lin( 0x8a5a40 );
        o.data = { rand.next(), 0.8, s.galv ? 1.0 : 0.0, 0 };
        B.slab( "roofMetal", rf, 0.04, o );
    }
    B.pop();
    Footprint fp; fp.x = x; fp.z = z; fp.r = jsHypot2( w, d ) / 2 + 0.6;
    return fp;
}

}  // namespace bld


// ============================================================================ layout
struct LayoutSpecs
{
    std::vector<bld::HouseSpec> houses;
    std::vector<bld::ShedSpec> sheds;
    bld::BoathouseSpec boathouse;
};

inline LayoutSpecs layout( Rand& rand )
{
    using S = bld::HouseSpec;
    using A = std::array<double, 3>;
    const A turquoise = lin( 0x5dbcb0 ), coral = lin( 0xec8b76 ), cream = lin( 0xefe2c2 ), sky = lin( 0x8cc2e0 );
    const A yellow = lin( 0xf0cf7c ), mint = lin( 0xa9dcbf ), pink = lin( 0xf2b3aa ), white = lin( 0xf1ede2 );
    const A lavender = lin( 0xbdb3da ), sea = lin( 0x6aa6b8 );
    const A twhite = lin( 0xf3efe6 ), tcream = lin( 0xe9dfc6 ), tnavy = lin( 0x2e4f73 ), tteal = lin( 0x2d7f7a );
    const A tred = lin( 0xa8463a ), tgreen = lin( 0x4c7d4c ), tyellow = lin( 0xe0b545 ), tblue = lin( 0x3f79ae );
    const A rred = lin( 0xa64a35 ), rgreen = lin( 0x5f8a6a ), rblue = lin( 0x4f7898 ), rteal = lin( 0x3f8a86 );
    const A rrust = lin( 0x8a5a40 ), rgrey = lin( 0x8c9296 );
    const A curtains[5] = { lin( 0xe8d6b0 ), lin( 0xd98c7a ), lin( 0x9cc0d8 ), lin( 0xf0e8d8 ), lin( 0xc9d89a ) };
    auto curtain = [&]() { return curtains[rand.pickIndex( 5 )]; };
    std::vector<S> list;
    auto house = [&]( const char* name, double x, double z, double yaw, double w, double d ) -> S&
    {
        S s; s.name = name; s.x = x; s.z = z; s.yaw = yaw; s.w = w; s.d = d;
        list.push_back( s );
        return list.back();
    };
    {
        S& s = house( "A", 13.5, -106.5, 0.12, 6.2, 5.0 );
        s.roof = "gable"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rred;
        s.wall = turquoise; s.trim = twhite; s.accent = tnavy; s.siding = 1;
        s.hasPorch = true; s.porch = { 2.1, 0, 0, 0, false, false, "balusters" };
        s.paint = 0.62; s.hasPaint = true; s.stovepipe = true;
        s.buoys = -1; s.hasBuoys = true; s.hasPorchPaint = true; s.porchPaint = lin( 0x8a9aa0 );
    }
    {
        S& s = house( "B", 26.5, -112.0, -0.08, 5.2, 4.5 );
        s.roof = "hip"; s.roofMat = "thatch"; s.wall = coral; s.trim = tcream; s.accent = tteal; s.siding = 2;
        s.shutters = "bahama"; s.paint = 0.55; s.hasPaint = true;
        s.thatchAge = 0.35; s.hasThatchAge = true;
        s.hasAnnex = true; s.annex.w = 3.0; s.annex.hasW = true; s.annex.d = 2.0;
        s.annex.hasWall = true; s.annex.wall = lin( 0xefe2c2 );
    }
    {
        S& s = house( "C", 62.5, -106.0, -0.1, 7.0, 5.8 );
        s.stories = 2; s.roof = "gableFront"; s.roofMat = "metal"; s.galv = true; s.rust = 0.55; s.hasRust = true;
        s.wall = cream; s.trim = twhite; s.accent = tblue; s.siding = 1;
        s.hasPorch = true; s.porch = { 2.2, 0, 0, 0, false, false, "x" };
        s.paint = 0.7; s.hasPaint = true; s.antenna = true; s.tank = 1; s.doorGlass = true;
    }
    {
        S& s = house( "D", 79.0, -110.5, -0.18, 6.0, 5.0 );
        s.roof = "gable"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rgreen;
        s.wall = sky; s.trim = twhite; s.accent = tyellow; s.siding = 2;
        s.hasPorch = true; s.porch.depth = 1.9; s.porch.hasWidth = true; s.porch.width = 4.4;
        s.porch.offset = -0.6; s.porch.rail = "balusters";
        s.hasDoorX = true; s.doorX = -0.6; s.paint = 0.66; s.hasPaint = true; s.gutter = true; s.woodpile = 1;
    }
    {
        S& s = house( "E", 96.0, -115.5, -0.3, 5.4, 4.6 );
        s.roof = "hip"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rteal;
        s.wall = yellow; s.trim = twhite; s.accent = tgreen; s.siding = 1;
        s.shutters = "louver"; s.paint = 0.58; s.hasPaint = true;
        s.buoys = 1; s.hasBuoys = true;
        s.hasAnnex = true; s.annex.w = 3.2; s.annex.hasW = true; s.annex.d = 2.0;
    }
    {
        S& s = house( "F", -3.0, -125.0, 0.22, 5.6, 5.0 );
        s.roof = "gableFront"; s.roofMat = "thatch"; s.wall = mint; s.trim = twhite; s.accent = tred; s.siding = 2;
        s.hasPorch = true; s.porch = { 1.9, 0, 0, 0, false, false, "x" };
        s.paint = 0.5; s.hasPaint = true; s.thatchAge = 0.55; s.hasThatchAge = true;
        s.shutters = "board";
    }
    {
        S& s = house( "G", 16.5, -130.0, 0.1, 6.6, 5.6 );
        s.stories = 2; s.roof = "gable"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rblue;
        s.wall = pink; s.trim = twhite; s.accent = tteal; s.siding = 1;
        s.hasPorch = true; s.porch = { 2.2, 0, 0, 0, false, false, "balusters" };
        s.paint = 0.72; s.hasPaint = true; s.chimney = -1; s.hasChimney = true; s.doorGlass = true;
    }
    {
        S& s = house( "H", 57.5, -128.5, -0.05, 6.0, 5.2 );
        s.roof = "gableFront"; s.roofMat = "thatch"; s.wall = turquoise; s.trim = tcream; s.accent = tyellow; s.siding = 2;
        s.hasPorch = true; s.porch = { 2.0, 0, 0, 0, false, false, "x" };
        s.paint = 0.55; s.hasPaint = true; s.thatchAge = 0.3; s.hasThatchAge = true;
        s.shutters = "board"; s.woodpile = -1;
        s.hasAnnex = true; s.annex.w = 3.4; s.annex.hasW = true; s.annex.d = 2.2; s.annex.x = 0.6;
        s.annex.hasWall = true; s.annex.wall = lin( 0x8cc2e0 );
    }
    {
        S& s = house( "I", 75.5, -132.5, -0.2, 5.4, 4.6 );
        s.roof = "gable"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rred;
        s.rust = 0.6; s.hasRust = true; s.wall = cream; s.trim = tred; s.accent = tred; s.siding = 1;
        s.paint = 0.6; s.hasPaint = true; s.tank = -1; s.stovepipe = true;
    }
    {
        S& s = house( "J", 96.5, -135.0, -0.32, 6.2, 5.0 );
        s.roof = "hip"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rgrey;
        s.galv = true; s.rust = 0.7; s.hasRust = true; s.wall = sky; s.trim = twhite; s.accent = tnavy; s.siding = 2;
        s.hasPorch = true; s.porch = { 1.9, 0, 0, 0, false, false, "balusters" };
        s.paint = 0.6; s.hasPaint = true;
        s.hasAnnex = true; s.annex.w = 3.6; s.annex.hasW = true; s.annex.d = 2.0; s.annex.x = -0.8;
    }
    {
        S& s = house( "K", 3.5, -151.0, 0.18, 6.0, 5.2 );
        s.roof = "gable"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rgreen;
        s.wall = yellow; s.trim = twhite; s.accent = tblue; s.siding = 1;
        s.hasPorch = true; s.porch = { 2.0, 0, 0, 0, false, false, "x" };
        s.paint = 0.64; s.hasPaint = true; s.gutter = true;
    }
    {
        S& s = house( "L", 30.5, -149.0, 0.04, 7.4, 5.6 );
        s.stories = 2; s.roof = "hip"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rred;
        s.wall = white; s.trim = twhite; s.accent = tgreen; s.siding = 1;
        s.hasPorch = true; s.porch = { 2.3, 0, 0, 0, false, false, "balusters" };
        s.paint = 0.78; s.hasPaint = true; s.antenna = true; s.chimney = 1; s.hasChimney = true; s.doorGlass = true;
    }
    {
        S& s = house( "M", 55.0, -152.5, -0.06, 5.2, 4.8 );
        s.roof = "gableFront"; s.roofMat = "thatch"; s.wall = coral; s.trim = twhite; s.accent = tteal; s.siding = 1;
        s.paint = 0.52; s.hasPaint = true; s.thatchAge = 0.45; s.hasThatchAge = true;
        s.shutters = "bahama";
        s.hasAnnex = true; s.annex.w = 3.0; s.annex.hasW = true; s.annex.d = 1.8;
    }
    {
        S& s = house( "N", 78.5, -156.0, -0.22, 6.0, 5.0 );
        s.roof = "gable"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rteal;
        s.wall = lavender; s.trim = twhite; s.accent = tnavy; s.siding = 2;
        s.hasPorch = true; s.porch = { 1.9, 0, 0, 0, false, false, "balusters" };
        s.paint = 0.62; s.hasPaint = true; s.tank = 1;
    }
    // stilt huts: S1 is built by props.inc in the demo and its triangles are filtered out of the
    // asset, but it is still generated to keep the reference random stream identical.
    {
        S& s = house( "S1", 67.8, -64.6, 0.05, 4.0, 4.2 );
        s.floorY = 3.0; s.hasFloorY = true; s.foundation = "stilts";
        s.roof = "gableFront"; s.roofMat = "metal"; s.hasRoofColor = true; s.roofColor = rrust;
        s.rust = 0.8; s.hasRust = true; s.wall = sea; s.trim = twhite; s.accent = tred; s.siding = 2;
        s.paint = 0.52; s.hasPaint = true; s.weather = 0.85; s.hasWeather = true;
        s.hasPorch = true; s.porch = { 1.6, 0, 0, 0, false, false, "x" };
        s.shutters = "board"; s.closedChance = 0.3; s.hasClosedChance = true;
        s.fewWindows = true; s.rimRaw = true; s.buoys = 1; s.hasBuoys = true;
        s.hasPorchBench = true; s.porchBench = false;
        s.hasRailNet = true; s.railNet = lin( 0x3f6f5f );
    }
    {
        S& s = house( "S2", 79.8, -70.4, -0.12, 4.4, 4.0 );
        s.floorY = 3.05; s.hasFloorY = true; s.foundation = "stilts";
        s.roof = "gableFront"; s.roofMat = "thatch"; s.thatchAge = 0.6; s.hasThatchAge = true;
        s.wall = coral; s.trim = tcream; s.accent = tteal; s.siding = 2;
        s.paint = 0.48; s.hasPaint = true; s.weather = 0.9; s.hasWeather = true;
        s.hasPorch = true; s.porch = { 1.6, 0, 0, 0, false, false, "x" };
        s.shutters = "board"; s.closedChance = 0.25; s.hasClosedChance = true;
        s.fewWindows = true; s.rimRaw = true;
        s.hasPorchBench = true; s.porchBench = false;
        s.hasRailNet = true; s.railNet = lin( 0x9a4a38 );
    }
    {
        S& s = house( "S3", 37.2, -72.4, 0.18, 4.0, 4.0 );
        s.floorY = 3.15; s.hasFloorY = true; s.foundation = "stilts";
        s.roof = "gable"; s.roofMat = "thatch"; s.thatchAge = 0.5; s.hasThatchAge = true;
        s.wall = yellow; s.trim = twhite; s.accent = tblue; s.siding = 2;
        s.paint = 0.5; s.hasPaint = true; s.weather = 0.85; s.hasWeather = true;
        s.hasPorch = true; s.porch = { 1.6, 0, 0, 0, false, false, "x" };
        s.shutters = "board"; s.closedChance = 0.2; s.hasClosedChance = true;
        s.fewWindows = true; s.rimRaw = true; s.buoys = -1; s.hasBuoys = true;
        s.hasPorchBench = true; s.porchBench = false;
    }
    // reference dressing loop: curtain, then foundation / stone style rolls (houses only)
    for ( size_t i = 0; i < list.size(); ++i )
    {
        S& s = list[i];
        s.curtain = curtain(); s.hasCurtain = true;
        if ( i < 14 )
        {
            s.foundation = rand.chance( 0.5 ) ? "stone" : "posts";
            if ( s.foundation == "stone" ) { s.stoneStyle = rand.chance( 0.6 ) ? 1.0 : 0.0; s.hasStoneStyle = true; }
        }
    }
    LayoutSpecs specs;
    specs.houses = list;
    {
        bld::ShedSpec s;
        s.x = 21.5; s.z = -119.5; s.yaw = 0.1; s.hasWall = true; s.wall = lin( 0xb9c9b0 );
        s.hasDoor = true; s.door = lin( 0xa8463a ); specs.sheds.push_back( s );
        s = bld::ShedSpec(); s.x = 68.0; s.z = -124.0; s.yaw = -0.2; s.hasWall = true; s.wall = lin( 0xd8b8a0 );
        s.hasDoor = true; s.door = lin( 0x2d7f7a ); s.galv = true; specs.sheds.push_back( s );
        s = bld::ShedSpec(); s.x = 89.0; s.z = -146.0; s.yaw = -0.3; s.hasWall = true; s.wall = lin( 0xa8c4d4 );
        s.hasDoor = true; s.door = lin( 0xe0b545 ); specs.sheds.push_back( s );
        s = bld::ShedSpec(); s.x = 43.5; s.z = -155.5; s.yaw = 0.0; s.hasWall = true; s.wall = lin( 0xe8d8a8 );
        s.hasDoor = true; s.door = lin( 0x3f79ae ); specs.sheds.push_back( s );
    }
    specs.boathouse.x = 92.5; specs.boathouse.z = -57.5; specs.boathouse.yaw = -0.08;
    specs.boathouse.hasWall = true; specs.boathouse.wall = lin( 0x8fb3a8 ); specs.boathouse.paint = 0.58;
    return specs;
}
using namespace props;

// ------------------------------------------------------------------ pads / plaza / props
inline void flattenPads( const LayoutSpecs& specs, HeightField& terrain )
{
    for ( const bld::HouseSpec& s : specs.houses )
    {
        if ( s.foundation == "stilts" ) continue;
        const double pd = s.hasPorch ? s.porch.depth : 1.0;
        const double cy = std::cos( s.yaw ), sy = std::sin( s.yaw );
        const double cz = pd / 2;
        const double cx = s.x + cz * sy, czw = s.z + cz * cy;
        double sum = 0; int n = 0;
        for ( int i = -2; i <= 2; ++i ) for ( int j = -2; j <= 2; ++j )
        {
            sum += terrain.heightAt( cx + i * s.w / 5, czw + j * ( s.d + pd ) / 5 );
            ++n;
        }
        terrain.flatten( cx, czw, jsHypot2( s.w, s.d + pd ) / 2 + 0.3, sum / n, 3.5 );
    }
    const double px = 41.5, pz = -111.0;
    double sum = 0; int n = 0;
    for ( int i = -2; i <= 2; ++i ) for ( int j = -2; j <= 2; ++j ) { sum += terrain.heightAt( px + i, pz + j ); ++n; }
    terrain.flatten( px, pz, 5.5, sum / n, 4 );
}

inline void plaza( bld::Ctx& ctx )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    HeightField& terrain = ctx.terrain;
    auto g = [&]( double x, double z ) { return terrain.heightAt( x, z ); };
    const std::array<double, 3> p1 = lin( 0x4f8fa0 ), p2 = lin( 0xb05a45 );
    bench( B, 36.2, g( 36.2, -108.2 ), -108.2, 0.9, 1.6, rand.next(), &p1 );
    bench( B, 45.8, g( 45.8, -108.6 ), -108.6, -0.85, 1.6, rand.next(), &p2 );
    const V3 lw = lampPost( B, 44.3, g( 44.3, -106.2 ), -106.2, -2.4, 3.3, rand.next() );
    if ( ctx.lights ) ctx.lights->push_back( lw );
    const double bx[2] = { 37.4, 38.1 }, bz[2] = { -115.6, -116.1 };
    for ( int i = 0; i < 2; ++i )
    {
        const double x = bx[i], z = bz[i];
        const double ry = rand.range( 0, 6 );
        std::array<double, 3> tone = { rand.range( 0.85, 1.05 ), 0.92, 0.85 };
        ctx.inst.add( "barrel", x, g( x, z ) - 0.02, z, ry, &tone );
    }
}

// Village._beachProps
inline void beachProps( bld::Ctx& ctx )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    HeightField& terrain = ctx.terrain;
    auto g = [&]( double x, double z ) { return terrain.heightAt( x, z ); };
    const double BX = -26;
    struct Boat { double x, z, ry, rz; bool up; std::array<double, 3> hull, bottom; };
    const Boat boats[3] = {
        { 46.8 + BX, -57.2, 0.35, 0, true, lin( 0x2f8f9a ), lin( 0xa0402e ) },
        { 43.9 + BX, -59.8, 0.55, 0, true, lin( 0xe9e4d6 ), lin( 0x2e5f86 ) },
        { 63.5, -55.6, -0.35, 0.14, false, lin( 0xd8c35a ), lin( 0x3e6f5a ) } };
    for ( const Boat& b : boats )
    {
        const double gy = g( b.x, b.z );
        RowboatOpt ro; ro.upsideDown = b.up; ro.seed = rand.next(); ro.hull = b.hull;
        ro.bottom = b.bottom; ro.trim = C_white; ro.rz = b.rz;
        rowboat( B, b.x, gy + ( b.up ? 0.0 : 0.05 ), b.z, b.ry, ro );
    }
    {
        const double bx = 84.6, bz = -53.2, gy = g( bx, bz );
        RowboatOpt ro; ro.seed = rand.next(); ro.hull = lin( 0xd0e4ea ); ro.bottom = lin( 0xb04a30 );
        ro.trim = lin( 0x2f5f7a ); ro.rz = -0.16; ro.oars = false;
        rowboat( B, bx, gy + 0.03, bz, 0.45, ro );
        const double wx = 102.5, wz = -49.8;
        wreck( B, wx, g( wx, wz ) - 0.12, wz, 0.95, rand, 7.5, 3.1, 1.05, 0, 0.22 );
    }
    {
        const std::array<double, 3> red = lin( 0xc23b2e );
        oar( B, { 48.1 + BX, g( 48.1 + BX, -55.7 ) + 0.03, -55.7 }, { 49.6 + BX, g( 49.6 + BX, -57.9 ) + 0.05, -57.9 }, rand.next(), &red );
        oar( B, { 48.4 + BX, g( 48.4 + BX, -55.4 ) + 0.03, -55.4 }, { 49.9 + BX, g( 49.9 + BX, -57.6 ) + 0.06, -57.6 }, rand.next(), &red );
    }
    struct Rack { double x, z, ry; std::array<double, 3> tint; };
    const Rack racks[3] = { { 41.8, -64.2, 0.25, lin( 0x3f6f5f ) }, { 74.6, -58.6, -0.12, lin( 0x2f5f8a ) },
                            { 86.4, -64.0, 0.3, lin( 0xb0553a ) } };
    for ( const Rack& r : racks )
    {
        const double cy = std::cos( r.ry ), sy = std::sin( r.ry );
        const double x = r.x, z = r.z;
        netRack( B, x, g( x, z ), z, r.ry, 3.2, r.tint, rand.next(),
                 [&]( double lx, double lz ) { return g( x + lx * cy + lz * sy, z - lx * sy + lz * cy ); } );
    }
    fishRack( B, 73.8, g( 73.8, -69.5 ), -69.5, 0.2, 2.6, rand.next(), &rand );
    const double X = 55.0;  // PIER.x
    struct Item { const char* type; double x, z, ry, stack; };
    const Item cluster[] = {
        { "barrel", X + 2.4, -62.4, 0.4, 0 }, { "barrel", X + 3.05, -62.9, 1.9, 0 }, { "crate", X + 2.6, -61.2, 0.1, 0 },
        { "crate", X + 2.65, -61.25, 0.4, 0.4 }, { "trap", X - 2.6, -61.0, 0.05, 0 }, { "trap", X - 2.65, -61.6, 0.08, 0 },
        { "trap", X - 2.6, -61.3, 0.2, 0.31 }, { "crate", X - 3.4, -62.4, 0.6, 0 },
        { "trap", 64.5, -61.6, 0.3, 0 }, { "trap", 65.3, -61.2, 0.15, 0 }, { "trap", 64.9, -61.4, 0.5, 0.31 },
        { "trap", 64.6, -61.5, 1.9, 0.62 }, { "barrel", 71.3, -62.3, 0.1, 0 }, { "crate", 71.1, -61.2, 0.3, 0 },
        { "crate", 71.9, -61.4, 1.3, 0 }, { "trap", 83.2, -67.4, 0.4, 0 }, { "trap", 83.9, -67.9, 0.2, 0 },
        { "barrel", 82.6, -68.9, 0.7, 0 }, { "crate", 88.0, -53.0, 0.2, 0 }, { "crate", 88.1, -53.0, 0.6, 0.4 },
        { "barrel", 89.0, -52.2, 0.3, 0 }, { "trap", 34.6, -68.6, 0.3, 0 }, { "trap", 35.3, -68.2, 0.1, 0 },
        { "crate", 39.6, -68.9, 0.5, 0 } };
    for ( const Item& it : cluster )
    {
        const double gy = g( it.x, it.z );
        const double y = gy + it.stack - 0.02;
        std::array<double, 3> tone = { rand.range( 0.82, 1.08 ), rand.range( 0.84, 1.02 ), rand.range( 0.8, 0.98 ) };
        ctx.inst.add( it.type, it.x, y, it.z, it.ry, &tone );
    }
    const std::array<std::array<double, 3>, 2> pal[4] = { { C_orange, C_white }, { C_red, C_white },
        { C_yellow, C_black }, { C_white, C_blue } };
    const double buoyPts[5][2] = { { 60.8, -60.3 }, { 61.3, -60.9 }, { 66.2, -58.4 }, { 89.6, -51.2 }, { 45.2, -62.3 } };
    for ( const auto& p : buoyPts )
    {
        const int pi = rand.pickIndex( 4 );
        const std::array<double, 3>& ca = pal[pi][0];
        const std::array<double, 3>& cb = pal[pi][1];
        const int kind = rand.chance( 0.5 ) ? 0 : 2;
        const double seed = rand.next();
        const double ry = rand.range( 0, 6 );
        buoy( B, p[0], g( p[0], p[1] ) - 0.02, p[1], ca, cb, kind, seed, ry, 0, 1.4 );
    }
    ropeCoil( B, 59.6, g( 59.6, -59.2 ), -59.2, 0.08, 0.34, 5, rand.next() );
    ropeCoil( B, 90.4, g( 90.4, -52.4 ), -52.4, 0.08, 0.28, 4, rand.next(), C_ropeBlue );
    for ( int i = 0; i < 5; ++i )
    {
        const double x = 57.8 + i * 1.6, z = -67.8 - i * 0.25;
        Opt o; o.segs = 6; o.data = WOOD( rand.next(), 0.95 );
        B.cyl( "wood", x, g( x, z ) - 0.4, z, 0.06, 0.07, 1.65, o );
        if ( i > 0 )
        {
            const double px = 57.8 + ( i - 1 ) * 1.6, pz = -67.8 - ( i - 1 ) * 0.25;
            Opt o2; o2.radial = 4; o2.tint = C_rope; o2.data = { rand.next(), 0, 0, 0 };
            B.tube( "rope", { V3( px, g( px, pz ) + 1.15, pz ),
                              V3( ( px + x ) / 2, ( g( px, pz ) + g( x, z ) ) / 2 + 0.95, ( pz + z ) / 2 ),
                              V3( x, g( x, z ) + 1.15, z ) }, 0.014, o2 );
        }
    }
}

// Village._villageProps
inline void villageProps( bld::Ctx& ctx )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    HeightField& terrain = ctx.terrain;
    auto g = [&]( double x, double z ) { return terrain.heightAt( x, z ); };
    auto fenceAt = [&]( const std::vector<std::array<double, 2>>& pts, const std::string& style,
                        const std::array<double, 3>& tint )
    {
        fence( B, pts, g, style, tint, rand.next() );
    };
    fenceAt( { { 5.2, -101.5 }, { 5.6, -108.5 }, { 9.0, -111.2 } }, "picket", lin( 0xf3efe6 ) );
    fenceAt( { { 21.5, -124.0 }, { 23.6, -131.5 }, { 22.8, -135.5 } }, "rail", lin( 0xf3efe6 ) );
    fenceAt( { { 70.0, -102.5 }, { 72.5, -106.0 } }, "picket", lin( 0xe9dfc6 ) );
    fenceAt( { { 86.5, -150.0 }, { 87.8, -158.5 } }, "rail", lin( 0xf3efe6 ) );
    const std::vector<std::array<double, 3>> cloth = { lin( 0xf2f0ea ), lin( 0xd9534a ), lin( 0x4f8fc0 ),
        lin( 0xf0c850 ), lin( 0x7fbf9f ), lin( 0xe89ab0 ) };
    auto pole = [&]( double x, double z ) -> std::array<double, 3>
    {
        Opt o; o.segs = 6; o.data = WOOD( rand.next(), 0.9 );
        B.cyl( "wood", x, g( x, z ) - 0.3, z, 0.04, 0.05, 2.5, o );
        return { x, g( x, z ) + 2.1, z };
    };
    // the reference evaluates each pair of pole() calls left to right (each draws one value)
    { const std::array<double, 3> a = pole( 7.8, -112.8 ); const std::array<double, 3> b = pole( 12.6, -114.6 );
      laundryLine( B, a, b, rand, cloth ); }
    { const std::array<double, 3> a = pole( 21.0, -136.8 ); const std::array<double, 3> b = pole( 25.2, -137.6 );
      laundryLine( B, a, b, rand, cloth ); }
    { const std::array<double, 3> a = pole( 83.2, -138.2 ); const std::array<double, 3> b = pole( 87.4, -140.0 );
      laundryLine( B, a, b, rand, cloth ); }
    fishRack( B, 67.0, g( 67.0, -118.5 ), -118.5, -0.25, 2.4, rand.next(), &rand );
    netRack( B, 5.5, g( 5.5, -136.5 ), -136.5, 0.35, 3.0, lin( 0x6a5a8a ), rand.next(),
             [&]( double lx, double lz )
             { return g( 5.5 + lx * std::cos( 0.35 ) + lz * std::sin( 0.35 ),
                         -136.5 - lx * std::sin( 0.35 ) + lz * std::cos( 0.35 ) ); } );
    struct Item { const char* type; double x, z, ry, stack; };
    const Item clutter[] = {
        { "barrel", 20.4, -105.2, 0.3, 0 }, { "crate", 21.2, -104.6, 0.8, 0 }, { "crate", 21.25, -104.65, 1.1, 0.4 },
        { "trap", 69.2, -110.8, 0.2, 0 }, { "trap", 69.3, -111.4, 0.1, 0 }, { "trap", 69.25, -111.1, 0.3, 0.31 },
        { "barrel", 86.6, -118.8, 0.2, 0 }, { "crate", 85.9, -119.6, 0.4, 0 },
        { "crate", 64.6, -134.2, 0.3, 0 }, { "barrel", 63.9, -133.4, 1.0, 0 },
        { "trap", 47.9, -150.2, 0.6, 0 }, { "trap", 48.2, -150.8, 0.4, 0 },
        { "barrel", 25.4, -157.4, 0.5, 0 }, { "barrel", 26.1, -157.8, 1.5, 0 },
        { "crate", 9.8, -145.4, 0.2, 0 }, { "crate", 91.6, -128.5, 0.9, 0 } };
    for ( const Item& it : clutter )
    {
        const double gy = g( it.x, it.z );
        std::array<double, 3> tone = { rand.range( 0.82, 1.08 ), rand.range( 0.84, 1.02 ), rand.range( 0.8, 0.98 ) };
        ctx.inst.add( it.type, it.x, gy + it.stack - 0.02, it.z, it.ry, &tone );
    }
    {
        RowboatOpt ro; ro.upsideDown = true; ro.seed = rand.next(); ro.hull = lin( 0xc9463a );
        ro.bottom = lin( 0x2d2d2d ); ro.trim = C_white;
        rowboat( B, 88.2, g( 88.2, -124.5 ) + 0.55, -124.5, 1.2, ro );
    }
    const double offs[2] = { -1.2, 1.2 };
    for ( double o : offs )
    {
        const double px = 88.2 + o * std::sin( 1.2 ), pz = -124.5 + o * std::cos( 1.2 );
        { Opt oo; oo.grain = 0; oo.ry = 1.2 + PI / 2; oo.data = WOOD( rand.next(), 0.85 );
          B.box( "wood", px, g( px, pz ) + 0.26, pz, 1.1, 0.07, 0.09, oo ); }
        for ( int si = 0; si < 2; ++si )
        {
            const double s = si ? 0.4 : -0.4;
            const double lx = px + s * std::cos( 1.2 + PI / 2 ), lz = pz - s * std::sin( 1.2 + PI / 2 );
            Opt oo; oo.grain = 1; oo.data = WOOD( rand.next(), 0.85 );
            B.box( "wood", lx, g( lx, lz ) + 0.08, lz, 0.07, 0.5, 0.07, oo );
        }
    }
    bucket( B, 86.9, g( 86.9, -122.6 ), -122.6, C_blue, rand.next() );
    const double pl[3][2] = { { 33.5, -125.5 }, { 48.0, -130.5 }, { 42.0, -142.0 } };
    for ( const auto& p : pl )
    {
        const V3 w = pathLight( B, p[0], g( p[0], p[1] ) - 0.25, p[1], rand.next() );
        if ( ctx.lights ) ctx.lights->push_back( w );
    }
}


// ------------------------------------------------------------------ Boardwalk.js
inline void buildBoardwalk( bld::Ctx& ctx, const std::vector<std::array<double, 2>>& pts,
                            double width = 1.8, double lift = 0.26, double startY = -1e9,
                            bool hasStartY = false, double lightEvery = 60 )
{
    Builder& B = ctx.B;
    Rand& rand = ctx.rand;
    HeightField& terrain = ctx.terrain;
    CatmullRomCurve3 curve;
    for ( const auto& p : pts ) curve.points.push_back( V3( p[0], 0, p[1] ) );
    curve.closed = false; curve.curveType = "centripetal";
    const double L = curve.getLength();
    const double pitch = 0.2;
    const int n = (int)std::floor( L / pitch );

    struct Sample { V3 p, tan; double nx, nz, g, gLow, yaw; };
    std::vector<Sample> S;
    for ( int i = 0; i <= n; ++i )
    {
        const double t = (double)i / n;
        const V3 p = curve.getPointAt( t );
        V3 tan = curve.getTangentAt( t );
        tan.y = 0;
        tan.normalize();
        const double nx = -tan.z, nz = tan.x;
        double g = -1e30, gLow = 1e30;
        const double offs[5] = { -width / 2 - 0.1, -width / 4, 0, width / 4, width / 2 + 0.1 };
        for ( double o : offs )
        {
            const double h = terrain.heightAt( p.x + nx * o, p.z + nz * o );
            g = std::max( g, h ); gLow = std::min( gLow, h );
        }
        Sample s; s.p = p; s.tan = tan; s.nx = nx; s.nz = nz; s.g = g; s.gLow = gLow;
        s.yaw = std::atan2( tan.x, tan.z );
        S.push_back( s );
    }
    std::vector<double> raw( n + 1 );
    for ( int i = 0; i <= n; ++i )
    {
        double m = -1e30;
        for ( int k = std::max( 0, i - 4 ); k <= std::min( n, i + 4 ); ++k ) m = std::max( m, S[k].g );
        raw[i] = m + lift;
    }
    std::vector<double> deck = raw;
    for ( int pass = 0; pass < 3; ++pass )
    {
        std::vector<double> nd = deck;
        for ( int i = 0; i <= n; ++i )
        {
            double sum = 0; int c = 0;
            for ( int k = std::max( 0, i - 6 ); k <= std::min( n, i + 6 ); ++k ) { sum += deck[k]; ++c; }
            nd[i] = std::max( sum / c, S[i].g + 0.12 );
        }
        deck = nd;
    }
    if ( hasStartY )
    {
        for ( int i = 0; i <= std::min( n, 12 ); ++i )
        {
            const double k = (double)i / 12;
            deck[i] = std::max( S[i].g + 0.1, startY * ( 1 - k ) + deck[i] * k );
        }
    }
    // planks
    for ( int i = 0; i <= n; ++i )
    {
        const Sample& s = S[i];
        const double a = deck[std::max( 0, i - 1 )], b = deck[std::min( n, i + 1 )];
        const double slope = ( b - a ) / ( pitch * ( std::min( n, i + 1 ) - std::max( 0, i - 1 ) ) );
        const bool newer = rand.chance( 0.05 );
        const double px = s.p.x + rand.range( -0.02, 0.02 ) * s.nx;
        const double py = deck[i] - 0.021 - rand.range( 0, 0.005 );
        const double pz = s.p.z + rand.range( -0.02, 0.02 ) * s.nz;
        const double sx = width + rand.range( -0.04, 0.03 );
        const double ry = s.yaw + rand.range( -0.01, 0.01 );
        std::array<double, 3> tint;
        if ( newer ) tint = { 1.06, 1.0, 0.93 };
        else
        {
            const double k = rand.range( 0.86, 1.08 ), w = rand.range( -0.01, 0.04 );
            tint = { k * ( 1 + w ), k, k * ( 1 - w ) };
        }
        const double seed = rand.next();
        const double weather = newer ? 0.35 : rand.range( 0.6, 1.0 );
        Opt o; o.grain = 0; o.skip = 8; o.ry = ry; o.rx = -std::atan( slope );
        o.tint = tint; o.data = WOOD( seed, weather, 0, 7 );
        B.box( "wood", px, py, pz, sx, 0.042, 0.182, o );
    }
    const int seg = 6;
    for ( int i = 0; i < n; i += seg )
    {
        const int j = std::min( n, i + seg );
        const double offs[2] = { -width / 2 + 0.18, width / 2 - 0.18 };
        for ( double o : offs )
        {
            const Sample& a = S[i]; const Sample& b = S[j];
            Opt oo; oo.extend = 0.06; oo.data = WOOD( rand.next(), 0.85 );
            B.beam( "wood", V3( a.p.x + a.nx * o, deck[i] - 0.042 - 0.07, a.p.z + a.nz * o ),
                   V3( b.p.x + b.nx * o, deck[j] - 0.042 - 0.07, b.p.z + b.nz * o ), 0.08, 0.14, oo );
        }
    }
    for ( int i = 0; i <= n; i += 9 )
    {
        const Sample& s = S[i];
        const double offs[2] = { -width / 2 + 0.18, width / 2 - 0.18 };
        for ( double o : offs )
        {
            const double px = s.p.x + s.nx * o, pz = s.p.z + s.nz * o;
            const double g = terrain.heightAt( px, pz );
            const double top = deck[i] - 0.18;
            if ( top - g > -0.05 )
            {
                Opt oo; oo.grain = 1; oo.ry = s.yaw; oo.data = WOOD( rand.next(), 0.9 );
                B.box( "wood", px, ( top + g - 0.3 ) / 2, pz, 0.11, top - g + 0.3, 0.11, oo );
            }
        }
    }
    for ( int i = 0; i < n; i += seg )
    {
        const int j = std::min( n, i + seg );
        for ( int sgi = -1; sgi <= 1; sgi += 2 )
        {
            const double o = sgi * ( width / 2 + 0.01 );
            const Sample& a = S[i]; const Sample& b = S[j];
            Opt oo; oo.extend = 0.03; oo.data = WOOD( rand.next(), 0.8 );
            B.beam( "wood", V3( a.p.x + a.nx * o, deck[i] - 0.1, a.p.z + a.nz * o ),
                   V3( b.p.x + b.nx * o, deck[j] - 0.1, b.p.z + b.nz * o ), 0.03, 0.12, oo );
        }
    }
    // path lights
    const double every = lightEvery;
    double side = 1;
    for ( int i = (int)std::floor( every * 0.4 ); i < n - 10; i += (int)every )
    {
        const Sample& s = S[i];
        const double o = side * ( width / 2 + 0.2 );
        const double px = s.p.x + s.nx * o, pz = s.p.z + s.nz * o;
        const double g = terrain.heightAt( px, pz );
        const V3 w = pathLight( B, px, g - 0.25, pz, rand.next() );
        if ( ctx.lights ) ctx.lights->push_back( w );
        side = -side;
    }
}

// ============================================================================ assemble + export
// reference Village._assemble: fold the small emitter keys into the bigger materials, keep the
// triangles inside a building footprint + 3.2 m, then write the TWV1 asset.
struct ChunkDef { const char* name; int mat; std::vector<std::string> keys; };

inline VillageResult assemble( Builder& B, const std::vector<bld::Footprint>& footprints )
{
    const double GRASS = 3.2;
    auto inside = [&]( double x, double z )
    {
        for ( const bld::Footprint& f : footprints )
        {
            const double dx = x - f.x, dz = z - f.z, r = f.r + GRASS;
            if ( dx * dx + dz * dz < r * r ) return true;
        }
        return false;
    };
    const ChunkDef chunks[7] = {
        { "wood", 0, { "wood", "glass" } },
        { "hard", 1, { "hard", "rope" } },
        { "roofMetal", 2, { "roofMetal" } },
        { "thatch", 3, { "thatch" } },
        { "stone", 4, { "stone" } },
        { "fabric", 5, { "cloth", "flag" } },
        { "nets", 6, { "net" } } };

    struct Desc { std::string name; int mat; unsigned vOff, vCount, idxOff, idxCount; };
    std::vector<Desc> descs;
    std::vector<std::vector<float>> chunkVerts;
    std::vector<std::vector<float>> chunkData;   // 4 floats per vertex, post-_assemble layout
    std::vector<std::vector<unsigned>> chunkIdx;
    unsigned totalV = 0, totalIdx = 0;
    // Reference _assemble(): fold the emitter keys into the material batches and remap their raw
    // vdata to the layout the shaders read. A raw vdata of all zeros means "the emitter never set
    // one" (the C++ port only carries data where the reference passes it); the loader then falls
    // back to its palette heuristic for that vertex, so a missing site degrades gracefully.
    auto remapData = []( const std::string& key, const Batch& b, size_t ii ) -> std::array<double, 4>
    {
        std::array<double, 4> d = { 0, 0, 0, 0 };
        if ( ii * 4 + 3 < b.data.size() )
            d = { b.data[ii * 4], b.data[ii * 4 + 1], b.data[ii * 4 + 2], b.data[ii * 4 + 3] };
        if ( d[0] == 0 && d[1] == 0 && d[2] == 0 && d[3] == 0 ) return d;
        if ( key == "glass" ) return { d[0], d[1], 9.0, d[2] };                 // wood glass: pattern 9
        if ( key == "rope" ) return { d[0], 0.0, 0.0, 2.0 + d[1] };             // hard rope: w = 2+radius
        if ( key == "cloth" ) return { d[0], d[1], 0.0, 0.0 };                  // fabric
        if ( key == "flag" ) return { d[0], d[1], d[2] + 10000.0, d[3] };
        if ( key == "net" ) return { d[0], d[1], std::max( 0.02, d[2] ), 0.0 }; // nets: mesh size
        return d;
    };
    for ( const ChunkDef& c : chunks )
    {
        std::vector<float> verts;
        std::vector<float> dats;
        std::vector<unsigned> idxs;  // chunk-local vertex numbers
        for ( const std::string& key : c.keys )
        {
            Batch* b = B.find( key );
            if ( !b || b->vcount == 0 ) continue;
            std::vector<int> remap( b->vcount, -1 );
            const std::vector<double>& pos = b->pos;
            const std::vector<double>& nrm = b->nrm;
            const std::vector<double>& uv = b->uv;
            const std::vector<double>& tint = b->tint;
            for ( size_t k = 0; k + 2 < b->idx.size(); k += 3 )
            {
                const unsigned i0 = b->idx[k], i1 = b->idx[k + 1], i2 = b->idx[k + 2];
                const double cx = ( pos[i0 * 3] + pos[i1 * 3] + pos[i2 * 3] ) / 3;
                const double cz = ( pos[i0 * 3 + 2] + pos[i1 * 3 + 2] + pos[i2 * 3 + 2] ) / 3;
                if ( !inside( cx, cz ) ) continue;
                // the reference export maps (x, y, z) -> (-x, z, y) and reverses the winding
                const unsigned triIdx[3] = { i0, i2, i1 };
                for ( int t = 0; t < 3; ++t )
                {
                    const unsigned ii = triIdx[t];
                    int& m = remap[ii];
                    if ( m < 0 )
                    {
                        m = (int)( verts.size() / 11 );
                        // fold the end-grain (+1000) / cap (+2000) uv offsets back to a local range
                        double u = uv[ii * 2];
                        if ( u > 1500 ) u -= 2000; else if ( u >= 1000 ) u -= 1000;
                        verts.push_back( (float)( -pos[ii * 3] ) );
                        verts.push_back( (float)( pos[ii * 3 + 2] ) );
                        verts.push_back( (float)( pos[ii * 3 + 1] ) );
                        verts.push_back( (float)( -nrm[ii * 3] ) );
                        verts.push_back( (float)( nrm[ii * 3 + 2] ) );
                        verts.push_back( (float)( nrm[ii * 3 + 1] ) );
                        verts.push_back( (float)( tint[ii * 3] ) );
                        verts.push_back( (float)( tint[ii * 3 + 1] ) );
                        verts.push_back( (float)( tint[ii * 3 + 2] ) );
                        verts.push_back( (float)u );
                        verts.push_back( (float)( uv[ii * 2 + 1] ) );
                        const std::array<double, 4> vd = remapData( key, *b, ii );
                        dats.push_back( (float)vd[0] ); dats.push_back( (float)vd[1] );
                        dats.push_back( (float)vd[2] ); dats.push_back( (float)vd[3] );
                    }
                    idxs.push_back( (unsigned)m );
                }
            }
        }
        if ( verts.empty() || idxs.empty() ) continue;
        Desc d;
        d.name = c.name; d.mat = c.mat;
        d.vOff = totalV; d.vCount = (unsigned)( verts.size() / 11 );
        d.idxOff = totalIdx; d.idxCount = (unsigned)idxs.size();
        totalV += d.vCount; totalIdx += d.idxCount;
        descs.push_back( d );
        chunkVerts.push_back( std::move( verts ) );
        chunkData.push_back( std::move( dats ) );
        chunkIdx.push_back( std::move( idxs ) );
    }

    std::vector<unsigned char> bin;
    bin.reserve( 16 + descs.size() * 32 + (size_t)totalV * 60 + (size_t)totalIdx * 4 + 8 );
    auto u8 = [&]( unsigned v ) { bin.push_back( (unsigned char)( v & 255 ) ); };
    auto u32 = [&]( unsigned v ) { u8( v ); u8( v >> 8 ); u8( v >> 16 ); u8( v >> 24 ); };
    auto f32 = [&]( float f ) { unsigned u; std::memcpy( &u, &f, 4 ); u32( u ); };

    bin.push_back( 'T' ); bin.push_back( 'W' ); bin.push_back( 'V' ); bin.push_back( '1' );
    u32( (unsigned)descs.size() ); u32( totalV ); u32( totalIdx );
    for ( const Desc& d : descs )
    {
        u8( (unsigned)d.name.size() );
        for ( char ch : d.name ) bin.push_back( (unsigned char)ch );
        u8( (unsigned)d.mat );
        u32( d.vOff ); u32( d.vCount ); u32( d.idxOff ); u32( d.idxCount );
    }
    for ( const std::vector<float>& verts : chunkVerts )
        for ( float v : verts ) f32( v );
    for ( size_t ci = 0; ci < chunkIdx.size(); ++ci )
    {
        const unsigned baseV = descs[ci].vOff;
        for ( unsigned m : chunkIdx[ci] ) u32( baseV + m );
    }
    // TWV1 trailer: the reference's real per-vertex vdata (seed / paint / pattern / weather /
    // rust / galv / age / style / rope radius ...). Appended after the index block so the file is
    // still a valid TWV1 for readers that ignore trailing bytes (reference/tools_gen_village.mjs
    // oracle, tools/village_check.cpp). village.inc uses it when present and falls back to its
    // palette heuristic per vertex when the data is zeros or the trailer is absent.
    bin.push_back( 'V' ); bin.push_back( 'D' ); bin.push_back( 'A' ); bin.push_back( '1' );
    u32( totalV );
    for ( const std::vector<float>& dats : chunkData )
        for ( float v : dats ) f32( v );

    VillageResult res;
    res.bin = std::move( bin );
    res.chunks = (int)descs.size();
    res.vertices = (long)totalV;
    res.triangles = (long)( totalIdx / 3 );
    return res;
}

}  // namespace village

// runtime entry point: builds the island height field (same seed), generates the village and
// returns the TWV1 asset bytes.
inline VillageResult generateVillage( int seed = 7 )
{
    using namespace village;
    std::vector<float> heights;
    {
        twGen::TerrainGenerator gen( seed );
        gen.generate();
        heights = std::move( gen.heights );
    }
    HeightField terrain( std::move( heights ) );
    Rand rand( VILLAGE_SEED );
    Builder B;
    props::InstancedProps inst( B );
    std::vector<V3> lights, checks;
    bld::Ctx ctx = { B, terrain, rand, inst, &lights, &checks };

    LayoutSpecs specs = layout( rand );
    flattenPads( specs, terrain );
    for ( int i = 0; i < PRELUDE_DRAWS; ++i ) rand.next();

    std::vector<bld::Footprint> footprints;
    for ( const bld::HouseSpec& h : specs.houses )
    {
        const bld::Footprint fp = bld::buildHouse( ctx, h );
        if ( h.name != "S1" ) footprints.push_back( fp );
    }
    for ( const bld::ShedSpec& sh : specs.sheds )
        footprints.push_back( bld::buildShed( ctx, sh ) );
    buildBoardwalk( ctx, { { 36.8, -110.6 }, { 32.0, -109.3 }, { 27.4, -107.6 } }, 1.1, 0.2, -1e9, false, 1e9 );
    buildBoardwalk( ctx, { { 46.8, -97.8 }, { 53.5, -98.5 }, { 61.7, -99.1 } }, 1.1, 0.2, -1e9, false, 1e9 );
    footprints.push_back( bld::buildBoathouse( ctx, specs.boathouse ) );
    for ( int i = 0; i < STALL_DRAWS; ++i ) rand.next();
    beachProps( ctx );
    villageProps( ctx );
    return assemble( B, footprints );
}

}  // namespace twGen

#endif  // TW_GEN_VILLAGE_H
